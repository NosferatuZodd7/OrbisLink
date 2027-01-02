// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_setup.h"

#include "orbislink/common/installation.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/payload_sender.h"
#include "orbislink/net/socket_compat.h"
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
#include <optional>
#include <set>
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
NovaSetupResult fetchElf(const std::string &console, const std::string &pickedFile, const NovaSetupDeps &deps,
	std::vector<uint8_t> *elf)
{
	if(!pickedFile.empty())
		return readLocalElf(pickedFile, elf);
	stage(deps, NovaSetupStage::Downloading);
	std::string bytes;
	NovaSetupResult result = newestNovaElf(console, deps.release, &bytes);
	if(result.error == NovaSetupError::Unreachable)
	{
		const NovaSetupResult kept = keptNovaElf(console, deps.release, &bytes);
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

// Ends before its end, as half an upload; not one that is only of no use to this app.
bool cutShort(const std::string &text)
{
	try
	{
		return nlohmann::json::parse(text).is_discarded(); // never: it throws
	}
	catch(const nlohmann::json::parse_error &error)
	{
		return error.byte > text.size();
	}
	catch(const nlohmann::json::exception &)
	{
		return false;
	}
}

bool isBlank(const std::string &text)
{
	return std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); });
}

// A value of the saved copy, but for those the apps themselves set, is another in the file, or missing: NOVA writes its
// defaults over a file it cannot read, with every key.
bool settingsLost(const std::string &current, const std::string &saved)
{
	const nlohmann::json now = nlohmann::json::parse(current, nullptr, false), copy = nlohmann::json::parse(saved, nullptr, false);
	if(!now.is_object() || !copy.is_object())
		return false;
	const nlohmann::json there = now.flatten(), kept = copy.flatten();
	const std::set<std::string> ours = { "/bridge/lan_enabled", "/features/disk_space", "/features/notify",
		"/features/screen_approval", "/features/remote_play", "/features/enablers", "/features/temperatures", "/features/power",
		"/features/installs" };
	for(const auto &one : kept.items())
		if(ours.count(one.key()) == 0
			&& (!there.contains(one.key()) || there[one.key()] != one.value()))
			return true;
	return false;
}

// One of the settings the apps themselves set ("/bridge/lan_enabled") is on there.
bool isOn(const nlohmann::json &config, const char *setting)
{
	const nlohmann::json::json_pointer at(setting);
	return config.contains(at) && config.at(at) == true;
}

// Removing NOVA from another device turns it off, and one sent like that starts for the console alone. Unread is not off.
bool lanIsOff(const NovaSetupDeps &deps)
{
	std::string current, why;
	bool exists = false;
	if(!deps.files.read || !deps.files.read(kNovaConfigPath, &current, &exists, &why))
		return false;
	return !isOn(nlohmann::json::parse(current, nullptr, false), "/bridge/lan_enabled");
}

// Reads config.json, merges, writes, and reads again, at once and some seconds later, until what is there has what was
// asked for. So what another app wrote meanwhile is merged into, not undone, and at every moment the file or its backup is
// whole on the console. `look`: only whether it would have to ask, or fail; nothing is written.
NovaSetupResult writeConfig(const NovaSetupDeps &deps, std::optional<bool> lanEnabled, const NovaFunctions &functions,
	bool look = false)
{
	std::string before; // the last whole file seen there; "" for none
	std::string why;
	NovaSetupError failure = NovaSetupError::Files;
	NovaSetupResult done;
	bool brought = false; // the saved ones went in: what changes after that is not undone
	bool settled = false;
	const auto settle = [&deps]() { std::this_thread::sleep_for(std::chrono::milliseconds(deps.settleMs)); };
	for(int tries = 0;;)
	{
		std::string current, reason;
		bool exists = false;
		const auto read = [&]() { return deps.files.read && deps.files.read(kNovaConfigPath, &current, &exists, &reason); };
		bool got = read();
		if(got && exists && tries > 0 && cutShort(current)) // another app may be halfway through it
		{
			settle();
			got = read();
		}
		if(!got)
			return fail(tries == 0 && !exists ? NovaSetupError::JailbreakInactive : NovaSetupError::Files,
				"could not read config.json: " + reason);
		// Missing or empty: a change that stopped halfway leaves it so, and the backup is then the file.
		const bool lost = !exists || isBlank(current) || (tries > 0 && cutShort(current));
		if(lost && tries == 0)
		{
			std::vector<std::string> copies;
			if(deps.files.leftAside && !deps.files.leftAside(kNovaConfigPath, &copies, &reason))
				return fail(NovaSetupError::Files, "no config.json, and what is beside it could not be read: " + reason);
			copies.insert(copies.end(), { kNovaConfigBackupPath, kNovaConfigTvBackupPath });
			for(const std::string &path : copies)
			{
				std::string copy;
				bool kept = false;
				if(!deps.files.read(path, &copy, &kept, &reason))
					return fail(NovaSetupError::Files, "no config.json, and " + path + " could not be read: " + reason);
				if(kept && wholeJson(copy))
				{
					before = copy;
					break;
				}
			}
		}
		if(!lost)
			before = current;
		const std::string there = before; // or what stands in for it: one set aside may be older than the backup, and then it is asked about too
		std::string backup;
		bool kept = false;
		if((!lost || tries == 0) && !deps.files.read(kNovaConfigBackupPath, &backup, &kept, &reason))
			return fail(NovaSetupError::Files, "could not read the backup of config.json: " + reason);
		const bool differs = kept && settingsLost(there, backup);
		if(differs && !brought && deps.settings == NovaSettingsChoice::BringBack)
		{
			// But what an app turned on since that copy stays on.
			const nlohmann::json now = nlohmann::json::parse(there, nullptr, false);
			NovaFunctions on;
			on.diskSpace = isOn(now, "/features/disk_space");
			on.notices = isOn(now, "/features/notify");
			on.screenApproval = isOn(now, "/features/screen_approval");
			on.remotePlay = isOn(now, "/features/remote_play");
			on.enablers = isOn(now, "/features/enablers");
			on.temperatures = isOn(now, "/features/temperatures");
			on.power = isOn(now, "/features/power");
			on.installs = isOn(now, "/features/installs");
			const std::optional<bool> lan = isOn(now, "/bridge/lan_enabled") ? std::optional<bool>(true) : std::nullopt;
			if(!mergeNovaConfig(backup, lan, on, &before, &reason))
				return fail(NovaSetupError::ConfigRefused, reason);
		}
		std::string merged;
		if(!mergeNovaConfig(before, lanEnabled, functions, &merged, &reason))
			return fail(NovaSetupError::ConfigRefused, reason);
		if(!lost && nlohmann::json::parse(current, nullptr, false) == nlohmann::json::parse(merged, nullptr, false))
		{
			if(tries == 0 || settled)
				return done;
			done.wroteConfig = brought = true; // also when only the answer to the write was lost
			stage(deps, NovaSetupStage::Confirming);
			settle();
			settled = true;
			continue;
		}
		if(differs && tries == 0 && deps.settings == NovaSettingsChoice::Ask)
			return fail(NovaSetupError::SettingsDiffer, "config.json has not the values last saved");
		if(look)
			return done;
		if(tries == 3)
		{
			if(lost && !before.empty() && !deps.files.write(kNovaConfigPath, before, &current, &reason))
				why += "; putting back what was there failed too: " + reason + " (it is in " + kNovaConfigBackupPath + ")";
			return fail(failure, why);
		}
		// Only a whole file replaces the backup, and one that lost what the backup has, only when the user keeps it.
		if((differs ? tries == 0 && deps.settings == NovaSettingsChoice::KeepThere : !lost && backup != current)
			&& !deps.files.write(kNovaConfigBackupPath, there, nullptr, &reason))
			return fail(NovaSetupError::Files, "could not back up config.json: " + reason);
		++tries;
		settled = false;
		if(deps.files.write(kNovaConfigPath, merged, &current, &reason))
		{
			brought = true;
			failure = NovaSetupError::SettingsNotKept;
			why = "config.json did not keep what was sent";
			continue;
		}
		failure = NovaSetupError::Files;
		why = "could not write config.json: " + reason;
		std::this_thread::sleep_for(std::chrono::milliseconds(200)); // a refusal of a moment
	}
}

// What a second copy prints before it ends: its data folder is in use, or its port (NOVA-HEN before v0.1.0-dev.3).
bool saysAnotherRuns(const std::string &line)
{
	return line.find("NOVA is already running") != std::string::npos
		|| (line.find("NOVA: bridge failed: cannot listen on") != std::string::npos && line.find("in use") != std::string::npos);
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
			options.mayChange = target.mayChange;
			options.listenMs = 10 * 60 * 1000; // until close(): the pairing needs the connection
			options.cancelled = [this]() { return stop_.load(); };
			options.onLine = [this, client = target.clientName](const std::string &line) {
				if(saysAnotherRuns(line))
					anotherRuns_ = true;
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
			result_ = std::move(result);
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
	bool ended(PayloadSender::Result *result)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(ended_)
			*result = result_;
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

	// What was sent ended, as another NOVA runs there.
	bool anotherRuns() const { return anotherRuns_; }

	void forgetCode()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		code_.clear();
	}

private:
	std::thread thread_;
	std::atomic<bool> stop_ { false }, anotherRuns_ { false };
	std::mutex mutex_;
	std::condition_variable changed_;
	std::string code_;
	PayloadSender::Result result_;
	bool ended_ = false;
};

// One runs that this PC did not send: it is used, once paired with by the code on the console's screen.
NovaSetupResult runsAlready(const NovaHello &hello, bool paired)
{
	const std::string version = novaRunningName(hello);
	NovaSetupResult result = fail(paired ? NovaSetupError::StillRunning : NovaSetupError::StartedElsewhere,
		"a NOVA Bridge " + version + " already runs: this PC pairs " + (paired ? "again " : "") + "by the code on the screen");
	result.bridgeVersion = version;
	return result;
}

// Waits for the Bridge's hello after the ELF went out. Another app's is as good when this PC is paired with it.
// `replacing`: an older one runs, and its hello is "not yet" until the console says that it stays.
NovaSetupResult waitForBridge(const NovaSetupTarget &target, const payloads::CatalogPayload &release,
	const NovaDeviceCredential &saved, LoaderSession &loader, const NovaSetupDeps &deps, NovaHello *hello, bool replacing = false)
{
	stage(deps, NovaSetupStage::Starting);
	const std::string &version = release.version;
	bool stays = false;
	const auto deadline = std::chrono::steady_clock::now()
		+ std::chrono::milliseconds(replacing ? target.replaceWaitMs : target.bridgeWaitMs);
	while(std::chrono::steady_clock::now() < deadline)
	{
		PayloadSender::Result sending;
		if(loader.ended(&sending) && !sending.sent)
		{
			if(sending.refused)
				return fail(NovaSetupError::AnotherConsole, sending.error);
			return fail(sending.dropped ? NovaSetupError::SendDropped : NovaSetupError::PortClosed,
				"loader port " + std::to_string(target.loaderPort) + ": " + sending.error);
		}
		const bool refused = loader.anotherRuns(); // before the look: what answers after those words is what goes on
		*hello = probeNovaBridge(target.host, target.bridgePort, 1500);
		const NovaReleaseOrder order = checkNovaRelease(hello->bridgeRelease, release.tag).order;
		stays = replacing && hello->found && order != NovaReleaseOrder::Same && order != NovaReleaseOrder::Newer;
		if(stays && refused)
			break;
		if(hello->found && !stays && loader.anotherRuns())
			return saved.valid() && !target.notices ? NovaSetupResult() : runsAlready(*hello, saved.valid());
		if(hello->found && !stays)
		{
			if(!version.empty() && compareNovaVersions(hello->bridgeVersion, version) < 0)
				return fail(NovaSetupError::OldElf, "Bridge " + hello->bridgeVersion + " is older than " + version);
			return NovaSetupResult();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
	}
	if(stays)
		return fail(NovaSetupError::NotReplaced, "NOVA " + novaRunningName(*hello) + " goes on: it did not leave for " + release.tag);
	if(loader.anotherRuns())
		return fail(NovaSetupError::AnotherRuns, "the console says that another NOVA runs, and none answers on port "
			+ std::to_string(target.bridgePort));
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

// Whether a loader takes programs there: nothing is sent, and with none nothing is downloaded either.
NovaSetupResult checkLoader(const NovaSetupTarget &target, const NovaSetupDeps &deps)
{
	const socket_t sock = connectTcp(target.host, target.loaderPort, target.connectTimeoutMs, deps.cancel);
	if(sock != ORBISLINK_INVALID_SOCKET)
		closeSocketHandle(sock);
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything was downloaded");
	return sock != ORBISLINK_INVALID_SOCKET ? NovaSetupResult()
		: fail(NovaSetupError::PortClosed, "no loader answers on port " + std::to_string(target.loaderPort));
}

// What is running there now. Looked at again before anything is sent: another app may have loaded NOVA meanwhile.
// `answered`: there is nothing to send, and the result says why. One that says nothing is asked once more: a busy NOVA can be slow.
// `room` decides first about one that runs: a good result when it leaves for the one sent, a failure when that one is not to be
// sent, and none when the one that runs is used as it is.
NovaSetupResult checkRunning(const NovaSetupTarget &target, const NovaDeviceCredential &saved,
	const NovaSetupDeps &deps, bool *answered,
	const std::function<std::optional<NovaSetupResult>(const NovaHello &)> &room = nullptr)
{
	if(std::string why; target.mayChange && !target.mayChange(&why))
	{
		*answered = true;
		return fail(NovaSetupError::AnotherConsole, why);
	}
	NovaHello hello;
	bool taken = false;
	for(int look = 0; look < 2 && !hello.found && !hello.refused; ++look)
	{
		hello = probeNovaBridge(target.host, target.bridgePort, target.helloWaitMs);
		taken = taken || hello.taken;
	}
	*answered = !hello.refused;
	if(hello.refused)
		return NovaSetupResult();
	if(!hello.found) // with no loader either it is the console or its jailbreak that is off: that has its own words
	{
		const NovaSetupResult loader = checkLoader(target, deps);
		if(!loader.ok())
			return loader;
		// Never taken on a console that is awake: it drops what comes to closed ports. Safe to go on, as the system takes the
		// connections of a NOVA that runs even when it is busy; should one run all the same, the new one sees its lock, says so
		// and ends (LoaderSession::anotherRuns()).
		*answered = taken;
		return taken ? fail(NovaSetupError::Unclear, hello.detail) : NovaSetupResult();
	}
	if(room)
		if(const std::optional<NovaSetupResult> said = room(hello))
		{
			*answered = !said->ok();
			return *said;
		}
	if(!saved.valid() || target.notices)
		return runsAlready(hello, saved.valid());
	return loginWith(target, saved, deps, hello.bridgeVersion);
}

} // namespace

bool mergeNovaConfig(const std::string &current, std::optional<bool> lanEnabled, const NovaFunctions &functions,
	std::string *merged, std::string *why)
{
	using nlohmann::json;
	// Every key this app writes there.
	struct
	{
		const char *section, *name;
		std::optional<bool> value;
	} keys[] = {
		{ "bridge", "lan_enabled", lanEnabled },
		{ "features", "disk_space", functions.diskSpace ? std::optional<bool>(true) : std::nullopt },
		{ "features", "notify", functions.notices ? std::optional<bool>(true) : std::nullopt },
		{ "features", "screen_approval", functions.screenApproval ? std::optional<bool>(true) : std::nullopt },
		{ "features", "remote_play", functions.remotePlay ? std::optional<bool>(true) : std::nullopt },
		{ "features", "enablers", functions.enablers ? std::optional<bool>(true) : std::nullopt },
		{ "features", "temperatures", functions.temperatures ? std::optional<bool>(true) : std::nullopt },
		{ "features", "power", functions.power ? std::optional<bool>(true) : std::nullopt },
		{ "features", "installs", functions.installs ? std::optional<bool>(true) : std::nullopt },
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
		for(auto &key : keys)
			if(key.value && config.contains(key.section) && !config[key.section].is_object())
			{
				if(key.name != std::string("enablers") && key.name != std::string("temperatures"))
					return refuse(std::string("config.json on the console has a \"") + key.section + "\" that is not an object");
				key.value.reset(); // they go with a Connect, and nobody chose them: no reason to refuse one
			}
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

NovaConsoleFiles novaFtpFiles(const std::string &host, uint16_t ftpPort, std::function<bool(std::string *why)> mayChange)
{
	FtpClient::Config config;
	config.mayChange = std::move(mayChange);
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
	// False when the console did not say. A folder that does not list is only taken for one that is not there (NOVA never ran)
	// when the folder above lists without it.
	auto listed = [ftp](const std::string &folder, std::vector<FtpEntry> *entries, std::string *why) {
		entries->clear();
		const FtpResult result = ftp->list(folder, entries);
		if(result.ok)
			return true;
		std::vector<FtpEntry> above;
		const std::string name = folder.substr(folder.rfind('/') + 1);
		entries->clear();
		if(ftp->list(folder.substr(0, folder.rfind('/')) + "/", &above).ok
			&& std::none_of(above.begin(), above.end(), [&name](const FtpEntry &entry) { return entry.name == name; }))
			return true;
		if(why)
			*why = "could not list " + folder + ": " + result.message;
		return false;
	};
	// Its size as listed, -1 when it is not.
	auto listedSize = [listed](const std::string &path, int64_t *size, std::string *why) {
		*size = -1;
		std::vector<FtpEntry> entries;
		if(!listed(path.substr(0, path.rfind('/')), &entries, why))
			return false;
		for(const FtpEntry &entry : entries)
			if(entry.name == path.substr(path.rfind('/') + 1))
				*size = entry.size;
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
		// A name of this installation's: another app that writes in the same second never sends into this one's.
		const std::string local = scratch(), part = path + ".orbislink-" + installationId() + "-new";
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
			const FtpResult put = ftp->renameOver(part, path);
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
	files.leftAside = [listed](const std::string &path, std::vector<std::string> *paths, std::string *why) {
		const std::string folder = path.substr(0, path.rfind('/')), mark = ".orbislink-", name = path.substr(folder.size() + 1) + mark;
		std::vector<FtpEntry> entries;
		if(!listed(folder, &entries, why))
			return false;
		std::vector<std::pair<int, std::string>> found; // this app's own first, the newest of them before the others
		for(const FtpEntry &entry : entries)
			if(!entry.isDirectory && startsWith(entry.name, name) && endsWith(entry.name, "-old")
				&& entry.name.find(mark, name.size()) == std::string::npos) // not the backup's own
				found.emplace_back(-lastAside({ entry }, path), entry.path);
		std::sort(found.begin(), found.end());
		for(const auto &one : found)
			paths->push_back(one.second);
		return true;
	};
	return files;
}

namespace {

// `runs`: one runs, and nothing took its place yet.
NovaSetupResult sendNova(const NovaSetupTarget &target, const std::string &pickedFile, bool agreed,
	const NovaSetupDeps &deps, bool *runs)
{
	if(!agreed)
		return fail(NovaSetupError::NotAgreed, "the user has not said yes to sending NOVA to this console");

	const NovaCredentialStore store(deps.credentialsPath);
	const NovaDeviceCredential saved = store.load(target.consoleId, target.host);
	std::string tag; // of the release to send, once it is known
	const auto room = [&](const NovaHello &hello) -> std::optional<NovaSetupResult> {
		const auto stays = [runs](NovaSetupResult result) {
			*runs = true;
			return result;
		};
		if(!pickedFile.empty())
			return stays(fail(NovaSetupError::FileUnknown, "NOVA " + novaRunningName(hello) + " runs, and a picked file has no release"));
		if(checkNovaRelease(hello.bridgeRelease, tag).kind != NovaReleaseKind::Release)
			return std::nullopt;
		if(tag.empty())
		{
			const NovaSetupResult newest = newestNovaRelease(target.console, deps.release);
			if(cancelled(deps))
				return stays(fail(NovaSetupError::Cancelled, "cancelled before anything was downloaded"));
			tag = newest.error == NovaSetupError::Unreachable ? keptNovaTag(target.console, deps.release.keptFolder) : newest.release.tag;
			if(tag.empty() && saved.valid()) // a PC that is not paired pairs with the one that runs
				return stays(newest);
		}
		if(checkNovaRelease(hello.bridgeRelease, tag).order != NovaReleaseOrder::Older)
			return std::nullopt;
		if(!hello.replaceable)
			return stays(fail(NovaSetupError::RestartFirst, "NOVA " + hello.bridgeRelease + " runs and cannot be replaced by " + tag));
		if(target.inUse && target.inUse())
			return stays(fail(NovaSetupError::InUse, "the app has something open with that console: NOVA was not replaced"));
		return stays(NovaSetupResult());
	};
	const auto look = [&](bool *answered) {
		*runs = false;
		return checkRunning(target, saved, deps, answered, room);
	};
	bool answered = false;
	stage(deps, NovaSetupStage::Checking);
	NovaSetupResult running = look(&answered);
	if(answered)
		return running;
	if(const NovaSetupResult loader = checkLoader(target, deps); !loader.ok())
		return loader;

	std::vector<uint8_t> elf;
	NovaSetupResult fetched = fetchElf(target.console, pickedFile, deps, &elf);
	if(fetched.ok() && !cancelled(deps))
	{
		tag = fetched.release.tag;
		running = look(&answered);
		if(answered)
			return running;
	}
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything on the console was changed");
	if(!fetched.ok())
		return fetched;
	stage(deps, NovaSetupStage::EnablingLan);
	NovaSetupResult lan = writeConfig(deps, true, target.functions);
	if(!lan.ok())
		return lan;
	running = look(&answered); // FTP takes its time too
	if(answered)
		return running;

	stage(deps, NovaSetupStage::Sending);
	fetched.replaced = *runs;
	LoaderSession loader(target, std::move(elf));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, fetched.release, saved, loader, deps, &hello, fetched.replaced);
	*runs = *runs && (up.error == NovaSetupError::NotReplaced || up.error == NovaSetupError::PortClosed
		|| up.error == NovaSetupError::SendDropped);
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
		logged.replaced = fetched.replaced;
		return logged;
	}

	stage(deps, NovaSetupStage::Pairing);
	NovaLink link;
	loader.forgetCode();
	const NovaLinkResult begun = link.beginPairing(target.host, target.bridgePort, target.clientName, 5000,
		target.notices);
	if(!begun.ok && !loader.anotherRuns())
		return fail(NovaSetupError::NoCode, "pair.begin: " + begun.code + " " + begun.message);
	// On the screen: the loader closed the connection it was to be read from, and only a person can read it.
	const std::string code = !begun.ok || link.codeOnScreen() ? std::string() : loader.waitForCode(target.codeWaitMs);
	if(code.empty() && loader.anotherRuns()) // said only now: the hello was the other one's
		return runsAlready(hello, saved.valid());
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

} // namespace

NovaSetupResult connectNova(const NovaSetupTarget &target, const std::string &pickedFile, bool agreed,
	const NovaSetupDeps &deps)
{
	bool runs = false;
	NovaSetupResult result = sendNova(target, pickedFile, agreed, deps, &runs);
	result.stays = runs && !result.ok();
	return result;
}

NovaSetupResult lookForNova(const NovaSetupTarget &target, const NovaSetupDeps &deps)
{
	stage(deps, NovaSetupStage::Checking);
	bool answered = false;
	const NovaSetupResult running = checkRunning(target,
		NovaCredentialStore(deps.credentialsPath).load(target.consoleId, target.host), deps, &answered);
	return answered ? running : fail(NovaSetupError::NotRunning, "no NOVA answers on port " + std::to_string(target.bridgePort));
}

NovaSetupResult sendNovaToolbox(const NovaSetupTarget &target, bool whileUnknown, const NovaSetupDeps &deps)
{
	const NovaDeviceCredential saved = NovaCredentialStore(deps.credentialsPath).load(target.consoleId, target.host);
	if(!saved.valid())
		return fail(NovaSetupError::Pairing, "this PC is not paired with NOVA on that console");
	// A good result with `runs` unset: it may go.
	bool runs = false;
	const auto look = [&]() -> NovaSetupResult {
		if(std::string why; target.mayChange && !target.mayChange(&why))
			return fail(NovaSetupError::AnotherConsole, why);
		NovaEnablers told;
		const NovaLinkResult read = NovaLink().readEnablers(target.host, target.bridgePort, saved, {}, &told);
		if(!read.ok)
			logWarning("Connect NOVA: which enablers run: " + read.code + " " + read.message); // not known, then
		runs = told.toolbox == NovaEnablers::Runs::Yes;
		const std::vector<std::string> others = told.running();
		if(!runs && !others.empty())
		{
			NovaSetupResult result = fail(NovaSetupError::OtherEnabler, others.front() + " runs on the console");
			result.other = others.front();
			return result;
		}
		// GoldHEN is a PS4's, and HyperHEN never shows: the toolbox looks for it by itself.
		bool known = !told.enablers.empty();
		for(const auto &[name, state] : told.enablers)
			known = known && (state != NovaEnablers::Runs::Unknown || name == "GoldHEN" || name == "HyperHEN");
		if(!runs && !known && !whileUnknown)
			return fail(NovaSetupError::EnablerUnknown, "NOVA does not say whether another enabler runs");
		return NovaSetupResult();
	};
	stage(deps, NovaSetupStage::Checking);
	if(const NovaSetupResult now = look(); runs || !now.ok())
		return now;
	if(const NovaSetupResult loader = checkLoader(target, deps); !loader.ok())
		return loader;
	std::vector<uint8_t> elf;
	NovaSetupResult fetched = fetchElf(kNovaToolbox, std::string(), deps, &elf);
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything was sent to the console");
	if(!fetched.ok())
		return fetched;
	if(const NovaSetupResult now = look(); runs || !now.ok())
		return now;

	stage(deps, NovaSetupStage::Sending);
	std::string said; // its one line: that it started, or why not
	PayloadSender::Options options;
	options.connectTimeoutMs = target.connectTimeoutMs;
	options.mayChange = target.mayChange;
	options.listenMs = target.bridgeWaitMs;
	options.onLine = [&said](const std::string &line) {
		if(!startsWith(line, "NOVA toolbox"))
			return true;
		said = line;
		return false;
	};
	const PayloadSender::Result sent = PayloadSender::send(target.host, target.loaderPort, elf, options);
	if(!sent.sent)
		return fail(sent.refused ? NovaSetupError::AnotherConsole : sent.dropped ? NovaSetupError::SendDropped : NovaSetupError::PortClosed,
			sent.error);
	logInfo("Connect NOVA: the toolbox " + fetched.release.tag + " says: " + (said.empty() ? "nothing" : said));
	if(said.find(": not started.") != std::string::npos && said.find("already running") == std::string::npos)
	{
		NovaSetupResult result = fail(NovaSetupError::ToolboxRefused, said);
		if(const size_t other = said.find("Another enabler is running: "); other != std::string::npos)
		{
			result.error = NovaSetupError::OtherEnabler;
			result.other = trim(said.substr(other + 28));
			while(endsWith(result.other, "."))
				result.other.pop_back();
			// It names what runs there: a program, and these two have others' names.
			if(startsWith(result.other, "hen_"))
				result.other = "etaHEN";
			else if(startsWith(result.other, "onion_"))
				result.other = "OnionHEN";
		}
		return result;
	}
	// NOVA finds it by itself within seconds, and only a login after that says that the queue is there.
	stage(deps, NovaSetupStage::Starting);
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(target.bridgeWaitMs);
	while(std::chrono::steady_clock::now() < deadline)
	{
		NovaEnablers told;
		if(NovaLink().readEnablers(target.host, target.bridgePort, saved, {}, &told).ok && told.toolbox == NovaEnablers::Runs::Yes)
			return fetched;
		if(said.empty() && sent.closedByConsole)
			break; // it ended, and said nothing
		std::this_thread::sleep_for(std::chrono::milliseconds(1000));
	}
	return said.empty() ? fail(NovaSetupError::ToolboxRefused, "the toolbox did not say that it started") : fetched;
}

NovaSetupResult reconnectNova(const NovaSetupTarget &target, const NovaSetupDeps &deps)
{
	const NovaDeviceCredential saved = NovaCredentialStore(deps.credentialsPath).load(target.consoleId, target.host);
	if(!saved.valid())
		return fail(NovaSetupError::Pairing, "this PC is not paired with NOVA on that console");
	stage(deps, NovaSetupStage::Checking);
	std::string elf;
	NovaSetupResult fetched = keptNovaElf(target.console, deps.release, &elf);
	bool answered = false;
	NovaSetupResult running = checkRunning(target, saved, deps, &answered);
	if(answered)
		return running;
	if(cancelled(deps))
		return fail(NovaSetupError::Cancelled, "cancelled before anything was sent to the console");
	if(!fetched.ok())
		return fetched;
	if(lanIsOff(deps))
		return fail(NovaSetupError::LanOff, "bridge.lan_enabled is not on in config.json");
	const NovaSetupResult written = setNovaFunctions(target.functions, deps);
	if(!written.ok())
		return written;
	if(written.wroteConfig && lanIsOff(deps))
		return fail(NovaSetupError::LanOff, "bridge.lan_enabled was turned off meanwhile");
	running = checkRunning(target, saved, deps, &answered); // FTP takes its time, as in connectNova()
	if(answered)
		return running;
	stage(deps, NovaSetupStage::Sending);
	LoaderSession loader(target, std::vector<uint8_t>(elf.begin(), elf.end()));
	NovaHello hello;
	NovaSetupResult up = waitForBridge(target, fetched.release, saved, loader, deps, &hello);
	if(!up.ok())
		return up;
	NovaSetupResult logged = loginWith(target, saved, deps, hello.bridgeVersion);
	loader.close();
	logged.release = fetched.release;
	return logged;
}

NovaSetupResult setNovaFunctions(const NovaFunctions &functions, const NovaSetupDeps &deps)
{
	if(!functions.any())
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
	// Its question, and whether it can go on at all, come before anything is removed.
	if(NovaSetupResult lan = writeConfig(deps, false, NovaFunctions(), true); !lan.ok())
		return lan;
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
