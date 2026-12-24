// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_setup.h"

#include "orbislink/common/log.h"
#include "orbislink/ftp/ftp_client.h"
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

constexpr auto fail = novaSetupFail;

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
	logInfo("Connect NOVA: the NOVA ELF picked on this PC has the SHA-256 " + hash.hex() + ", "
		+ std::to_string(elf->size()) + " bytes.");
	return NovaSetupResult();
}

// The ELF to send: the picked file, else the newest release, else (only when
// GitHub cannot be reached) the one kept on this PC. Checked before it leaves here.
NovaSetupResult fetchElf(const NovaSetupTarget &target, const std::string &pickedFile, const NovaSetupDeps &deps,
	std::vector<uint8_t> *elf)
{
	if(!pickedFile.empty())
		return readLocalElf(pickedFile, elf);
	stage(deps, NovaSetupStage::Downloading);
	std::string bytes;
	NovaSetupResult result = newestNovaElf(target.console, deps.release, &bytes);
	if(result.error == NovaSetupError::Unreachable)
	{
		const NovaSetupResult kept = keptNovaElf(target.console, deps.release, &bytes);
		if(kept.ok())
			result = kept;
	}
	elf->assign(bytes.begin(), bytes.end());
	return result;
}

bool wholeJson(const std::string &text)
{
	return nlohmann::json::parse(text, nullptr, false).is_object();
}

bool isBlank(const std::string &text)
{
	return std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); });
}

// Reads config.json, merges, writes, and reads again until what is there has what was asked for. So what another app wrote
// meanwhile is merged into, not undone, and at every moment the file or its backup is whole on the console.
NovaSetupResult writeConfig(const NovaSetupDeps &deps, std::optional<bool> lanEnabled, const NovaFunctions &functions)
{
	std::string before; // the last whole file seen there; "" for none
	std::string why;
	NovaSetupResult done;
	for(int tries = 0;; ++tries)
	{
		std::string current, reason;
		bool exists = false;
		if(!deps.files.read || !deps.files.read(kNovaConfigPath, &current, &exists, &reason))
			return fail(tries == 0 && !exists ? NovaSetupError::JailbreakInactive : NovaSetupError::Files,
				"could not read config.json: " + reason);
		// Missing or empty: a change that stopped halfway leaves it so, and the backup is then the file.
		const bool lost = !exists || isBlank(current) || (tries > 0 && !wholeJson(current));
		if(lost && tries == 0)
		{
			std::string backup;
			bool kept = false;
			if(!deps.files.read(kNovaConfigBackupPath, &backup, &kept, &reason))
				return fail(NovaSetupError::Files, "no config.json, and its backup could not be read: " + reason);
			before = kept && wholeJson(backup) ? backup : std::string();
		}
		if(!lost)
			before = current;
		std::string merged;
		if(!mergeNovaConfig(before, lanEnabled, functions, &merged, &reason))
			return fail(NovaSetupError::ConfigRefused, reason);
		if(!lost && nlohmann::json::parse(current, nullptr, false) == nlohmann::json::parse(merged, nullptr, false))
			return done;
		if(tries == 3)
		{
			if(lost && !before.empty() && !deps.files.write(kNovaConfigPath, before, &current, &reason))
				why += "; putting back what was there failed too: " + reason + " (it is in " + kNovaConfigBackupPath + ")";
			return fail(NovaSetupError::Files, why);
		}
		// Only a whole file replaces the backup.
		if(!lost && !deps.files.write(kNovaConfigBackupPath, current, nullptr, &reason))
			return fail(NovaSetupError::Files, "could not back up config.json: " + reason);
		if(deps.files.write(kNovaConfigPath, merged, &current, &reason))
		{
			done.wroteConfig = true;
			why = "config.json did not keep what was sent";
			continue;
		}
		why = "could not write config.json: " + reason;
		std::this_thread::sleep_for(std::chrono::milliseconds(200)); // a refusal of a moment
	}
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
NovaSetupResult waitForBridge(const NovaSetupTarget &target, const std::string &version, LoaderSession &loader,
	const NovaSetupDeps &deps, NovaHello *hello)
{
	stage(deps, NovaSetupStage::Starting);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(target.bridgeWaitMs);
	while(std::chrono::steady_clock::now() < deadline)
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
			if(!version.empty() && compareNovaVersions(hello->bridgeVersion, version) < 0)
				return fail(NovaSetupError::OldElf, "Bridge " + hello->bridgeVersion + " is older than " + version);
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
NovaSetupResult checkRunning(const NovaSetupTarget &target, const NovaDeviceCredential &saved,
	const NovaSetupDeps &deps, bool *answered)
{
	stage(deps, NovaSetupStage::Checking);
	const NovaHello hello = probeNovaBridge(target.host, target.bridgePort, 1500);
	*answered = hello.found;
	if(!hello.found)
		return NovaSetupResult();
	if(!saved.valid())
		return fail(NovaSetupError::StartedElsewhere, "a NOVA Bridge " + hello.bridgeVersion
			+ " already runs and this PC is not paired with it");
	if(target.notices)
		return fail(NovaSetupError::StillRunning, "a NOVA Bridge already runs: this PC pairs again by the code on the screen");
	return loginWith(target, saved, deps, hello.bridgeVersion);
}

} // namespace

bool mergeNovaConfig(const std::string &current, std::optional<bool> lanEnabled, const NovaFunctions &functions,
	std::string *merged, std::string *why)
{
	using nlohmann::json;
	// Every key this app writes there.
	const struct
	{
		const char *section, *name;
		std::optional<bool> value;
	} keys[] = {
		{ "bridge", "lan_enabled", lanEnabled },
		{ "features", "disk_space", functions.diskSpace ? std::optional<bool>(true) : std::nullopt },
		{ "features", "notify", functions.notices ? std::optional<bool>(true) : std::nullopt },
	};
	auto refuse = [why](const std::string &reason) {
		if(why)
			*why = reason;
		return false;
	};
	json config = json::object();
	if(!isBlank(current))
	{
		config = json::parse(current, nullptr, false);
		if(config.is_discarded() || !config.is_object())
			return refuse("config.json on the console is not a JSON object; it was left as it is");
		// Schema 1 (no schema_version) is migrated by NOVA itself: a key added
		// here would be lost in that migration.
		if(!config.contains("schema_version") || config["schema_version"] != 2)
			return refuse("config.json on the console is not schema 2; start NOVA once so it updates it");
		for(const auto &key : keys)
			if(key.value && config.contains(key.section) && !config[key.section].is_object())
				return refuse(std::string("config.json on the console has a \"") + key.section + "\" that is not an object");
	}
	json was = config;
	config["schema_version"] = 2;
	for(const auto &key : keys)
		if(key.value)
			config[key.section][key.name] = *key.value;
	const std::string text = config.dump(2) + "\n";

	// Validated before any upload: it reads back, says what was asked, and
	// everything else is untouched.
	json rest = json::parse(text, nullptr, false);
	if(rest.is_discarded() || !rest.is_object())
		return refuse("the merged config.json did not read back");
	was["schema_version"] = 2;
	for(const auto &key : keys)
	{
		if(!key.value)
			continue;
		if(!rest.contains(key.section) || rest[key.section].value(key.name, json()) != *key.value)
			return refuse("the merged config.json did not read back");
		rest[key.section].erase(key.name);
		if(!was.contains(key.section))
			was[key.section] = json::object();
		was[key.section].erase(key.name);
	}
	if(rest != was)
		return refuse("the merge would change more than what was asked");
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
	// Its size as listed, -1 when it is not; false when the console did not say. A folder that does not list is only taken for
	// one that is not there (NOVA never ran) when the folder above lists without it.
	auto listedSize = [ftp](const std::string &path, int64_t *size, std::string *why) {
		*size = -1;
		std::vector<FtpEntry> entries;
		std::string name = path.substr(path.rfind('/') + 1), folder = path.substr(0, path.rfind('/'));
		const auto listed = [&name](const FtpEntry &entry) { return entry.name == name; };
		FtpResult result = ftp->list(folder, &entries);
		if(result.ok)
		{
			if(const auto entry = std::find_if(entries.begin(), entries.end(), listed); entry != entries.end())
				*size = entry->size;
		}
		else
		{
			const std::string failure = result.message;
			name = folder.substr(folder.rfind('/') + 1);
			entries.clear();
			result = ftp->list(folder.substr(0, folder.rfind('/')) + "/", &entries);
			if(!result.ok || std::any_of(entries.begin(), entries.end(), listed))
			{
				if(why)
					*why = "could not list " + folder + ": " + failure;
				return false;
			}
		}
		return true;
	};
	NovaConsoleFiles files;
	files.read = [ftp, scratch, listedSize](const std::string &path, std::string *text, bool *exists, std::string *why) {
		text->clear();
		*exists = false;
		const std::string local = scratch();
		const FtpResult got = ftp->download(path, local);
		std::ifstream in(std::filesystem::u8path(local), std::ios::binary);
		text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		in.close();
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(local), ignored);
		std::string reason = got.message;
		int64_t size = -1;
		if(got.ok)
		{
			*exists = true;
			// A server without SIZE does not say; an empty file is then believed only when it is listed as one.
			if((!ftp->remoteSize(path, &size).ok || size < 0) && text->empty() && (!listedSize(path, &size, &reason) || size < 0))
				size = 1;
			if(size < 0 || size == static_cast<int64_t>(text->size()))
				return true;
			reason = "it did not come whole";
		}
		// Absent only when the console refuses it and does not list it either.
		else if(got.final && listedSize(path, &size, &reason) && size < 0)
			return true;
		text->clear();
		*exists = got.ok || got.final || ftp->lastAnsweredMs() >= 0;
		if(why)
			*why = reason;
		return false;
	};
	// Uploaded beside it, read back, and only then given its name: the file there is never open for writing, so nothing that
	// stops halfway cuts it, and a disk that is full, here or there, changes nothing.
	files.write = [ftp, scratch, read = files.read](const std::string &path, const std::string &text, const std::string *was,
					  std::string *why) {
		ftp->makeDirectory(path.substr(0, path.rfind('/'))); // there already: fine
		const std::string local = scratch(), part = path + ".orbislink-new", aside = path + ".orbislink-old";
		std::ofstream out(std::filesystem::u8path(local), std::ios::binary);
		out << text;
		out.close();
		std::string reason, there;
		bool exists = false;
		if(!out)
			reason = "could not write a temporary file on this PC";
		else if(const FtpResult put = ftp->upload(local, part); !put.ok)
			reason = put.message;
		else if(!read(part, &there, &exists, &reason) || there != text)
			reason = "the upload did not read back as it was sent " + reason;
		else if(was && (!read(path, &there, &exists, &reason) || there != *was))
			reason = "it is no longer what was read before " + reason;
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(local), ignored);
		if(reason.empty())
		{
			FtpResult put = ftp->rename(part, path);
			// Refused: perhaps over a file that is there. That one aside, as save_vault.cpp does.
			if(!put.ok && put.final)
			{
				ftp->removeFile(aside); // one a run that stopped here left, in the way
				if(ftp->rename(path, aside).ok)
				{
					put = ftp->rename(part, path);
					if(put.ok)
						ftp->removeFile(aside);
					else
						ftp->rename(aside, path);
				}
			}
			if(put.ok)
				return true;
			reason = put.message;
		}
		if(out)
			ftp->removeFile(part);
		if(why)
			*why = reason;
		return false;
	};
	files.remove = [ftp, listedSize](const std::string &path, std::string *why) {
		const FtpResult gone = ftp->removeFile(path);
		int64_t size = -1;
		if(gone.ok || (listedSize(path, &size, why) && size < 0))
			return true;
		if(why && size >= 0)
			*why = gone.message;
		return false;
	};
	return files;
}

NovaSetupResult connectNova(const NovaSetupTarget &target, const std::string &pickedFile, bool lanConfirmed,
	const NovaSetupDeps &deps)
{
	if(!lanConfirmed)
		return fail(NovaSetupError::LanNotConfirmed, "the unencrypted-traffic warning was not accepted");

	const NovaCredentialStore store(deps.credentialsPath);
	const NovaDeviceCredential saved = store.load(target.consoleId, target.host);
	bool answered = false;
	NovaSetupResult running = checkRunning(target, saved, deps, &answered);
	if(answered)
		return running;

	std::vector<uint8_t> elf;
	NovaSetupResult fetched = fetchElf(target, pickedFile, deps, &elf);
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything on the console was changed");
	if(!fetched.ok())
		return fetched;
	stage(deps, NovaSetupStage::EnablingLan);
	NovaSetupResult lan = writeConfig(deps, true, target.functions);
	if(!lan.ok())
		return lan;

	stage(deps, NovaSetupStage::Sending);
	LoaderSession loader(target, std::move(elf));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, fetched.release.version, loader, deps, &hello);
	if(!up.ok())
		return up;

	if(saved.valid() && !target.notices)
	{
		// Paired before (a restart): the saved pairing logs in, no new code.
		// A refusal is not a reason to pair again by itself (PROTOCOL.md L2):
		// "Remove NOVA and forget devices" then Connect NOVA does that.
		NovaSetupResult logged = loginWith(target, saved, deps, hello.bridgeVersion);
		loader.close();
		logged.release = fetched.release;
		logged.kept = fetched.kept;
		return logged;
	}

	stage(deps, NovaSetupStage::Pairing);
	NovaLink link;
	loader.forgetCode();
	const NovaLinkResult begun = link.beginPairing(target.host, target.bridgePort, target.clientName, 5000,
		target.notices);
	if(!begun.ok)
		return fail(NovaSetupError::Pairing, "pair.begin: " + begun.code + " " + begun.message);
	// On the screen: the loader closed the connection it was to be read from, and only a person can read it.
	const std::string code = link.codeOnScreen() ? std::string() : loader.waitForCode(target.codeWaitMs);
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
	fetched.bridgeVersion = hello.bridgeVersion;
	return fetched;
}

NovaSetupResult reconnectNova(const NovaSetupTarget &target, const NovaSetupDeps &deps)
{
	const NovaDeviceCredential saved = NovaCredentialStore(deps.credentialsPath).load(target.consoleId, target.host);
	if(!saved.valid())
		return fail(NovaSetupError::Pairing, "this PC is not paired with NOVA on that console");
	bool answered = false;
	NovaSetupResult running = checkRunning(target, saved, deps, &answered);
	if(answered)
		return running;
	std::string elf;
	NovaSetupResult fetched = keptNovaElf(target.console, deps.release, &elf);
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything was sent to the console");
	if(!fetched.ok())
		return fetched;
	const NovaSetupResult written = setNovaFunctions(target.functions, deps);
	if(!written.ok())
		return written;
	stage(deps, NovaSetupStage::Sending);
	LoaderSession loader(target, std::vector<uint8_t>(elf.begin(), elf.end()));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, fetched.release.version, loader, deps, &hello);
	if(!up.ok())
		return up;
	NovaSetupResult logged = loginWith(target, saved, deps, hello.bridgeVersion);
	loader.close();
	logged.release = fetched.release;
	return logged;
}

NovaSetupResult setNovaFunctions(const NovaFunctions &functions, const NovaSetupDeps &deps)
{
	if(!functions.diskSpace && !functions.notices)
		return NovaSetupResult();
	stage(deps, NovaSetupStage::TurningOn);
	NovaSetupResult result = writeConfig(deps, std::nullopt, functions);
	if(result.ok())
		logInfo("Connect NOVA: its functions were set in config.json; NOVA reads them as it starts.");
	return result;
}

NovaSetupResult removeNova(const NovaSetupTarget &target, bool confirmed, const NovaSetupDeps &deps)
{
	if(!confirmed)
		return fail(NovaSetupError::NotConfirmed, "removing NOVA was not confirmed");
	stage(deps, NovaSetupStage::Removing);
	std::string why;
	if(!deps.files.remove || !deps.files.remove(kNovaDevicesPath, &why))
		return fail(NovaSetupError::JailbreakInactive, "could not delete devices.json: " + why);
	NovaSetupResult lan = writeConfig(deps, false, NovaFunctions());
	if(!lan.ok())
		return lan;
	NovaCredentialStore(deps.credentialsPath).forget(target.consoleId, target.host);
	logInfo("Connect NOVA: devices removed on the console and LAN access turned off.");
	return NovaSetupResult();
}

} // namespace orbislink
