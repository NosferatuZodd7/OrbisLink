// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_setup.h"

#include "orbislink/common/log.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/update/sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

namespace orbislink {

namespace {

constexpr const char *kReleasePrefix = "https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/";

bool isLowerHex64(const std::string &text)
{
	if(text.size() != 64)
		return false;
	for(char c : text)
		if(!std::isdigit(static_cast<unsigned char>(c)) && (c < 'a' || c > 'f'))
			return false;
	return true;
}

NovaSetupResult fail(NovaSetupError error, const std::string &detail)
{
	NovaSetupResult result;
	result.error = error;
	result.detail = detail;
	logWarning("Connect NOVA: " + detail);
	return result;
}

void stage(const NovaSetupDeps &deps, NovaSetupStage which)
{
	if(deps.stage)
		deps.stage(which);
}

bool cancelled(const NovaSetupDeps &deps)
{
	return deps.cancel && deps.cancel->load();
}

// A NOVA ELF the user picked: read whole, and only if it starts like an ELF.
NovaSetupResult readLocalElf(const std::string &path, std::vector<uint8_t> *elf)
{
	constexpr std::uintmax_t kMaxElf = 64u * 1024 * 1024;
	std::error_code error;
	const std::filesystem::path file = std::filesystem::u8path(path);
	const std::uintmax_t size = std::filesystem::file_size(file, error);
	if(error || size < 4 || size > kMaxElf)
		return fail(NovaSetupError::LocalFile, "the chosen file is missing, empty or larger than 64 MiB");
	std::ifstream in(file, std::ios::binary);
	elf->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	if(elf->size() != size)
	{
		elf->clear();
		return fail(NovaSetupError::LocalFile, "the chosen file could not be read");
	}
	if((*elf)[0] != 0x7f || (*elf)[1] != 'E' || (*elf)[2] != 'L' || (*elf)[3] != 'F')
	{
		elf->clear();
		return fail(NovaSetupError::LocalFile, "the chosen file is not an ELF");
	}
	Sha256 hash;
	hash.update(elf->data(), elf->size());
	logInfo("Connect NOVA: sending a NOVA ELF picked on this PC, SHA-256 " + hash.hex() + ", "
		+ std::to_string(elf->size()) + " bytes.");
	return NovaSetupResult();
}

// The ELF to send: the picked file, or the pinned release downloaded and
// checked; the bytes only leave here checked.
NovaSetupResult fetchElf(const NovaElfRelease &release, const NovaSetupDeps &deps, std::vector<uint8_t> *elf)
{
	if(!release.localFile.empty())
		return readLocalElf(release.localFile, elf);
	if(!release.pinned())
		return fail(NovaSetupError::NotPublished, "no NOVA-HEN release is pinned in this build");
	stage(deps, NovaSetupStage::Downloading);
	std::string why;
	if(!deps.download || !deps.download(release.url, elf, &why))
		return fail(NovaSetupError::Download, "download failed: " + why);
	Sha256 hash;
	hash.update(elf->data(), elf->size());
	const std::string got = hash.hex();
	if(got != release.sha256)
	{
		elf->clear();
		return fail(NovaSetupError::HashMismatch, "SHA-256 " + got + " is not the pinned " + release.sha256);
	}
	return NovaSetupResult();
}

NovaSetupResult setLan(const NovaSetupDeps &deps, bool enabled)
{
	std::string current;
	bool exists = false;
	std::string why;
	if(!deps.files.read || !deps.files.read(kNovaConfigPath, &current, &exists, &why))
		return fail(NovaSetupError::JailbreakInactive, "the console's FTP server did not answer: " + why);
	std::string merged;
	if(!mergeNovaLanSetting(exists ? current : std::string(), enabled, &merged, &why))
		return fail(NovaSetupError::ConfigRefused, why);
	// Already so: nothing is written (and no backup made).
	if(exists && nlohmann::json::parse(current, nullptr, false) == nlohmann::json::parse(merged, nullptr, false))
		return NovaSetupResult();
	if(exists && !deps.files.write(kNovaConfigBackupPath, current, &why))
		return fail(NovaSetupError::Files, "could not back up config.json: " + why);
	if(!deps.files.write(kNovaConfigPath, merged, &why))
		return fail(NovaSetupError::Files, "could not upload config.json: " + why);
	return NovaSetupResult();
}

// The ELF on its way, and the loader connection held open while NOVA runs:
// its output (the payload's stdout) is where the pairing code comes.
class LoaderSession
{
public:
	LoaderSession(const NovaSetupTarget &target, std::vector<uint8_t> elf)
	{
		thread_ = std::thread([this, target, elf = std::move(elf)]() {
			PayloadSender::Options options;
			options.connectTimeoutMs = target.connectTimeoutMs;
			options.listenMs = 10 * 60 * 1000; // until close(): the pairing needs the connection
			options.cancelled = [this]() { return stop_.load(); };
			options.onLine = [this, client = target.clientName](const std::string &line) {
				const std::string code = novaPairingCodeFrom(line, client);
				if(!code.empty())
				{
					std::lock_guard<std::mutex> lock(mutex_);
					code_ = code;
					changed_.notify_all();
				}
				return true;
			};
			PayloadSender::Result result = PayloadSender::send(target.host, target.loaderPort, elf, options);
			std::lock_guard<std::mutex> lock(mutex_);
			sent_ = result.sent;
			error_ = result.error;
			ended_ = true;
			changed_.notify_all();
		});
	}
	~LoaderSession() { close(); }

	void close()
	{
		stop_ = true;
		if(thread_.joinable())
			thread_.join();
	}

	// The connection ended: refused, never answered, or closed by the console.
	bool ended(bool *sent, std::string *error)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(sent)
			*sent = sent_;
		if(error)
			*error = error_;
		return ended_;
	}

	// The next pairing code printed after the call, "" when none came in time.
	std::string waitForCode(int timeoutMs)
	{
		std::unique_lock<std::mutex> lock(mutex_);
		changed_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() { return !code_.empty() || ended_; });
		std::string code;
		code.swap(code_);
		return code;
	}

	void forgetCode()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		code_.clear();
	}

private:
	std::thread thread_;
	std::atomic<bool> stop_ { false };
	std::mutex mutex_;
	std::condition_variable changed_;
	std::string code_;
	bool sent_ = false;
	bool ended_ = false;
	std::string error_;
};

// Waits for the Bridge's hello after the ELF went out.
NovaSetupResult waitForBridge(const NovaSetupTarget &target, const NovaElfRelease &release, LoaderSession &loader,
	const NovaSetupDeps &deps, NovaHello *hello)
{
	stage(deps, NovaSetupStage::Starting);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(target.bridgeWaitMs);
	while(std::chrono::steady_clock::now() < deadline && !cancelled(deps))
	{
		bool sent = false;
		std::string error;
		const bool ended = loader.ended(&sent, &error);
		// On Windows a refused connect is retried for about 2 s and then
		// reported as a timeout: both mean the same to the user.
		if(ended && !sent)
			return fail(NovaSetupError::PortClosed, "loader port " + std::to_string(target.loaderPort) + ": " + error);
		*hello = probeNovaBridge(target.host, target.bridgePort, 1500);
		if(hello->found)
		{
			if(!release.version.empty() && compareNovaVersions(hello->bridgeVersion, release.version) < 0)
				return fail(NovaSetupError::OldElf, "Bridge " + hello->bridgeVersion + " is older than " + release.version);
			return NovaSetupResult();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
	}
	return fail(NovaSetupError::WrongLoader, "the loader took the ELF but no NOVA Bridge answered on port "
		+ std::to_string(target.bridgePort));
}

NovaSetupResult loginWith(const NovaSetupTarget &target, const NovaDeviceCredential &credential,
	const NovaSetupDeps &deps, const std::string &bridgeVersion)
{
	stage(deps, NovaSetupStage::LoggingIn);
	NovaLink link;
	NovaSessionInfo session;
	const NovaLinkResult logged = link.login(target.host, target.bridgePort, credential, &session);
	if(!logged.ok)
		return fail(NovaSetupError::Pairing, "login: " + logged.code + " " + logged.message);
	NovaDeviceCredential moved = credential;
	moved.address = target.host; // where it was reached now
	NovaCredentialStore(deps.credentialsPath).save(moved);
	NovaSetupResult result;
	result.bridgeVersion = session.bridgeVersion.empty() ? bridgeVersion : session.bridgeVersion;
	return result;
}

// What is running there now, before anything is sent.
NovaSetupResult checkRunning(const NovaSetupTarget &target, const NovaElfRelease &release,
	const NovaDeviceCredential &saved, const NovaSetupDeps &deps, bool *answered)
{
	stage(deps, NovaSetupStage::Checking);
	const NovaHello hello = probeNovaBridge(target.host, target.bridgePort, 1500);
	*answered = hello.found;
	if(!hello.found)
		return NovaSetupResult();
	if(!saved.valid())
		return fail(NovaSetupError::StartedElsewhere, "a NOVA Bridge " + hello.bridgeVersion
			+ " already runs and this PC is not paired with it");
	if(!release.version.empty() && compareNovaVersions(hello.bridgeVersion, release.version) < 0)
		return fail(NovaSetupError::OldElf, "Bridge " + hello.bridgeVersion + " is older than " + release.version);
	return loginWith(target, saved, deps, hello.bridgeVersion);
}

} // namespace

bool NovaElfRelease::pinned() const
{
	return url.rfind(kReleasePrefix, 0) == 0 && url.size() > std::string(kReleasePrefix).size()
		&& isLowerHex64(sha256);
}

bool NovaElfRelease::usable() const
{
	return pinned() || !localFile.empty();
}

NovaElfRelease pinnedNovaElf(bool ps5)
{
	// NOVA-HEN has published no release yet, so these are empty and disabled:
	// Connect NOVA asks for a file picked on this PC instead. When it does,
	// put here each asset's URL (kReleasePrefix + "<tag>/<file>.elf"), the
	// SHA-256 of that exact file and the Bridge version it reports; from then
	// on the app downloads it and sends it only if the hash matches.
	static constexpr const char *kPs4Url = "";
	static constexpr const char *kPs4Sha256 = "";
	static constexpr const char *kPs5Url = "";
	static constexpr const char *kPs5Sha256 = "";
	static constexpr const char *kBridgeVersion = "";
	NovaElfRelease release;
	release.url = ps5 ? kPs5Url : kPs4Url;
	release.sha256 = ps5 ? kPs5Sha256 : kPs4Sha256;
	release.version = kBridgeVersion;
	return release;
}

bool mergeNovaLanSetting(const std::string &current, bool lanEnabled, std::string *merged, std::string *why)
{
	using nlohmann::json;
	auto refuse = [why](const std::string &reason) {
		if(why)
			*why = reason;
		return false;
	};
	json config = json::object();
	bool blank = true;
	for(char c : current)
		blank = blank && std::isspace(static_cast<unsigned char>(c));
	if(!blank)
	{
		config = json::parse(current, nullptr, false);
		if(config.is_discarded() || !config.is_object())
			return refuse("config.json on the console is not a JSON object; it was left as it is");
		// Schema 1 (no schema_version) is migrated by NOVA itself: a key added
		// here would be lost in that migration.
		if(!config.contains("schema_version") || config["schema_version"] != 2)
			return refuse("config.json on the console is not schema 2; start NOVA once so it updates it");
		if(config.contains("bridge") && !config["bridge"].is_object())
			return refuse("config.json on the console has a \"bridge\" that is not an object");
	}
	const json before = config;
	config["schema_version"] = 2;
	config["bridge"]["lan_enabled"] = lanEnabled;
	const std::string text = config.dump(2) + "\n";

	// Validated before any upload: it reads back, says what was asked, and
	// everything else is untouched.
	json check = json::parse(text, nullptr, false);
	if(check.is_discarded() || !check.is_object() || check["bridge"]["lan_enabled"] != lanEnabled)
		return refuse("the merged config.json did not read back");
	json rest = check;
	rest["bridge"].erase("lan_enabled");
	json was = before;
	was["schema_version"] = 2;
	if(was.contains("bridge"))
		was["bridge"].erase("lan_enabled");
	else
		was["bridge"] = json::object();
	if(rest != was)
		return refuse("the merge would change more than bridge.lan_enabled");
	if(merged)
		*merged = text;
	return true;
}

std::string novaPairingCodeFrom(const std::string &line, const std::string &clientName)
{
	const std::string head = "NOVA pairing code for '" + clientName + "': ";
	const size_t at = line.find(head);
	if(at == std::string::npos)
		return std::string();
	std::string code = line.substr(at + head.size());
	while(!code.empty() && std::isspace(static_cast<unsigned char>(code.back())))
		code.pop_back();
	if(code.size() != 6)
		return std::string();
	for(char c : code)
		if(!std::isdigit(static_cast<unsigned char>(c)))
			return std::string();
	return code;
}

int compareNovaVersions(const std::string &a, const std::string &b)
{
	auto numbers = [](const std::string &version) {
		std::vector<long> out;
		size_t i = 0;
		while(i < version.size() && std::isdigit(static_cast<unsigned char>(version[i])))
		{
			long n = 0;
			while(i < version.size() && std::isdigit(static_cast<unsigned char>(version[i])) && n < 1000000)
				n = n * 10 + (version[i++] - '0');
			out.push_back(n);
			if(i >= version.size() || version[i] != '.')
				break;
			++i;
		}
		return out;
	};
	std::vector<long> x = numbers(a), y = numbers(b);
	x.resize(std::max(x.size(), y.size()), 0);
	y.resize(x.size(), 0);
	return x < y ? -1 : (y < x ? 1 : 0);
}

NovaConsoleFiles novaFtpFiles(const std::string &host, uint16_t ftpPort)
{
	FtpClient::Config config;
	config.host = host;
	config.port = ftpPort;
	config.maxRetries = 1;
	auto ftp = std::make_shared<FtpClient>(config);
	// FtpClient moves files, not text: a private temporary file in between.
	auto scratch = []() {
		static std::atomic<unsigned> counter { 0 };
		return (std::filesystem::temp_directory_path()
			/ ("orbislink-nova-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-"
				+ std::to_string(counter++)))
			.u8string();
	};
	NovaConsoleFiles files;
	files.read = [ftp, scratch](const std::string &path, std::string *text, bool *exists, std::string *why) {
		const size_t slash = path.rfind('/');
		const std::string folder = path.substr(0, slash);
		const std::string name = path.substr(slash + 1);
		std::vector<FtpEntry> entries;
		// The folder itself may not be there yet (NOVA never ran): then neither is the file.
		*exists = false;
		const FtpResult listed = ftp->list(folder, &entries);
		if(!listed.ok && !ftp->probe(why))
			return false;
		for(const FtpEntry &entry : entries)
			*exists = *exists || (entry.name == name && !entry.isDirectory);
		if(!*exists)
			return true;
		const std::string local = scratch();
		const FtpResult got = ftp->download(path, local);
		std::ifstream in(std::filesystem::u8path(local), std::ios::binary);
		text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		in.close();
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(local), ignored);
		if(!got.ok && why)
			*why = got.message;
		return got.ok;
	};
	files.write = [ftp, scratch](const std::string &path, const std::string &text, std::string *why) {
		ftp->makeDirectory(path.substr(0, path.rfind('/'))); // there already: fine
		const std::string local = scratch();
		{
			std::ofstream out(std::filesystem::u8path(local), std::ios::binary);
			out << text;
			if(!out)
			{
				if(why)
					*why = "could not write a temporary file";
				return false;
			}
		}
		const FtpResult put = ftp->upload(local, path);
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(local), ignored);
		if(!put.ok && why)
			*why = put.message;
		return put.ok;
	};
	files.remove = [ftp](const std::string &path, std::string *why) {
		bool exists = false;
		const size_t slash = path.rfind('/');
		std::vector<FtpEntry> entries;
		const FtpResult listed = ftp->list(path.substr(0, slash), &entries);
		if(!listed.ok && !ftp->probe(why))
			return false;
		for(const FtpEntry &entry : entries)
			exists = exists || entry.name == path.substr(slash + 1);
		if(!exists)
			return true;
		const FtpResult gone = ftp->removeFile(path);
		if(!gone.ok && why)
			*why = gone.message;
		return gone.ok;
	};
	return files;
}

bool novaDownload(const std::string &url, std::vector<uint8_t> *bytes, std::string *why)
{
	HttpClient client(60000);
	HttpClient::FetchOptions options;
	const HttpResponse response = client.fetch(url, options);
	if(!response.transportOk || response.status != 200)
	{
		if(why)
			*why = response.transportOk ? "HTTP " + std::to_string(response.status) : response.error;
		return false;
	}
	bytes->assign(response.body.begin(), response.body.end());
	return true;
}

NovaSetupResult connectNova(const NovaSetupTarget &target, const NovaElfRelease &release, bool lanConfirmed,
	const NovaSetupDeps &deps)
{
	if(!release.usable())
		return fail(NovaSetupError::NotPublished, "no NOVA-HEN release is pinned in this build and no file was chosen");
	if(!lanConfirmed)
		return fail(NovaSetupError::LanNotConfirmed, "the unencrypted-traffic warning was not accepted");

	const NovaCredentialStore store(deps.credentialsPath);
	const NovaDeviceCredential saved = store.load(target.consoleId, target.host);
	bool answered = false;
	NovaSetupResult running = checkRunning(target, release, saved, deps, &answered);
	if(answered)
		return running;

	std::vector<uint8_t> elf;
	NovaSetupResult fetched = fetchElf(release, deps, &elf);
	if(!fetched.ok())
		return fetched;
	stage(deps, NovaSetupStage::EnablingLan);
	NovaSetupResult lan = setLan(deps, true);
	if(!lan.ok() || cancelled(deps))
		return lan;

	stage(deps, NovaSetupStage::Sending);
	LoaderSession loader(target, std::move(elf));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, release, loader, deps, &hello);
	if(!up.ok())
		return up;

	if(saved.valid())
	{
		// Paired before (a restart): the saved pairing logs in, no new code.
		// A refusal is not a reason to pair again by itself (PROTOCOL.md L2):
		// "Remove NOVA and forget devices" then Connect NOVA does that.
		NovaSetupResult logged = loginWith(target, saved, deps, hello.bridgeVersion);
		loader.close();
		return logged;
	}

	stage(deps, NovaSetupStage::Pairing);
	NovaLink link;
	loader.forgetCode();
	const NovaLinkResult begun = link.beginPairing(target.host, target.bridgePort, target.clientName);
	if(!begun.ok)
		return fail(NovaSetupError::Pairing, "pair.begin: " + begun.code + " " + begun.message);
	const std::string code = loader.waitForCode(target.codeWaitMs);
	if(code.empty())
		return fail(NovaSetupError::NoCode, "no pairing code on the loader connection");
	NovaDeviceCredential credential;
	const NovaLinkResult paired = link.completePairing(code, &credential);
	loader.close(); // L3: the code channel closes once it is used
	if(!paired.ok)
		return fail(NovaSetupError::Pairing, "pair.complete: " + paired.code + " " + paired.message);
	credential.consoleId = target.consoleId;
	if(!NovaCredentialStore(deps.credentialsPath).save(credential))
		return fail(NovaSetupError::Files, "could not save the pairing on this PC");
	logInfo("Connect NOVA: paired with the NOVA Bridge " + hello.bridgeVersion + " through the loader's output.");
	NovaSetupResult result;
	result.bridgeVersion = hello.bridgeVersion;
	return result;
}

NovaSetupResult reconnectNova(const NovaSetupTarget &target, const NovaElfRelease &release,
	const NovaSetupDeps &deps)
{
	const NovaDeviceCredential saved = NovaCredentialStore(deps.credentialsPath).load(target.consoleId, target.host);
	if(!saved.valid())
		return fail(NovaSetupError::Pairing, "this PC is not paired with NOVA on that console");
	bool answered = false;
	NovaSetupResult running = checkRunning(target, release, saved, deps, &answered);
	if(answered)
		return running;
	std::vector<uint8_t> elf;
	NovaSetupResult fetched = fetchElf(release, deps, &elf);
	if(!fetched.ok())
		return fetched;
	stage(deps, NovaSetupStage::Sending);
	LoaderSession loader(target, std::move(elf));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, release, loader, deps, &hello);
	if(!up.ok())
		return up;
	NovaSetupResult logged = loginWith(target, saved, deps, hello.bridgeVersion);
	loader.close();
	return logged;
}

NovaSetupResult removeNova(const NovaSetupTarget &target, bool confirmed, const NovaSetupDeps &deps)
{
	if(!confirmed)
		return fail(NovaSetupError::NotConfirmed, "removing NOVA was not confirmed");
	stage(deps, NovaSetupStage::Removing);
	std::string why;
	if(!deps.files.remove || !deps.files.remove(kNovaDevicesPath, &why))
		return fail(NovaSetupError::JailbreakInactive, "could not delete devices.json: " + why);
	NovaSetupResult lan = setLan(deps, false);
	if(!lan.ok())
		return lan;
	NovaCredentialStore(deps.credentialsPath).forget(target.consoleId, target.host);
	logInfo("Connect NOVA: devices removed on the console and LAN access turned off.");
	return NovaSetupResult();
}

} // namespace orbislink
