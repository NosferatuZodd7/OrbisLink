// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/console/console_manager.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/net/http_client.h"
#include "orbislink/net/net_utils.h"
#include "orbislink/providers/nexhen_queue.h"
#include "orbislink/providers/provider_router.h"

#include <algorithm>
#include <cctype>

namespace orbislink {

namespace {

// How often FTP is looked for on the other ports while the set one is silent.
constexpr int64_t kFtpSearchEveryMs = 60 * 1000;
// How long after its last greeting a silent FTP port still counts as FTP.
constexpr int64_t kFtpSilentGraceMs = 30 * 1000;
// How often the NOVA Bridge's port is asked again.
constexpr int64_t kNovaProbeEveryMs = 60 * 1000;

bool activeConsoleIsPs5(const Settings &settings)
{
	for(const ConsoleEntry &console : settings.consoles)
		if(console.address == settings.consoleAddress)
			return console.type == "ps5";
	return false;
}

} // namespace

const char *serviceStateSymbol(ServiceState state)
{
	switch(state)
	{
		case ServiceState::Available: return "🟢";
		case ServiceState::Checking: return "🟡";
		case ServiceState::Unavailable: return "🔴";
		case ServiceState::Unknown: break;
	}
	return "🟡";
}

std::vector<uint16_t> ftpPortCandidates(uint16_t preferred, bool ps5)
{
	std::vector<uint16_t> ports;
	auto add = [&ports](uint16_t port) {
		if(port != 0 && std::find(ports.begin(), ports.end(), port) == ports.end())
			ports.push_back(port);
	};
	add(preferred);
	add(ps5 ? 1337 : 2121);
	add(ps5 ? 2121 : 1337);
	add(21);
	if(ps5)
		add(2120);
	return ports;
}

std::vector<PortAnswer> askPorts(const std::string &address, const std::vector<uint16_t> &ports,
	int timeoutMs)
{
	std::vector<PortAnswer> answers(ports.size());
	std::vector<std::thread> threads;
	threads.reserve(ports.size());
	for(size_t i = 0; i < ports.size(); ++i)
	{
		answers[i].port = ports[i];
		threads.emplace_back([&address, &answers, i, timeoutMs]() {
			std::string greeting;
			answers[i].open = tcpProbe(address, answers[i].port, timeoutMs, &greeting);
			answers[i].greeting = trim(greeting);
		});
	}
	for(std::thread &thread : threads)
		thread.join();
	return answers;
}

uint16_t pickFtpPort(const std::vector<PortAnswer> &answers, uint16_t preferred)
{
	for(const PortAnswer &answer : answers)
		if(answer.port == preferred && answer.ftp())
			return preferred;
	for(const PortAnswer &answer : answers)
		if(answer.ftp())
			return answer.port;
	for(const PortAnswer &answer : answers)
		if(answer.port == preferred && answer.open && answer.greeting.empty())
			return preferred;
	return 0;
}

std::string knownPortUse(uint16_t port, bool ps5)
{
	switch(port)
	{
		case 21: return "the standard FTP port";
		case 1337: return ps5 ? "etaHEN's FTP (in its toolbox, under Services), or OnionHEN's FTP plugin" : "FTP payloads";
		case 2120: return ps5 ? "zftpd's FTP" : std::string();
		case 2121: return ps5 ? "nexHEN's FTP, or the ftpsrv payload's" : "GoldHEN's or nexHEN's FTP";
		case 9090: return ps5 ? "nexHEN's package server, or etaHEN's DPI v1; not FTP" : "GoldHEN's or nexHEN's payload loader";
		case 12800: return ps5 ? "etaHEN's DPI v2 installer, or OnionHEN's DPI v2 plugin" : "Remote Package Installer, or nexHEN's package server";
		default: return std::string();
	}
}

std::string henVersionInGreeting(const std::string &greeting, const std::string &hen)
{
	if(hen.empty())
		return std::string();
	const size_t at = toLower(greeting).find(toLower(hen));
	if(at == std::string::npos)
		return std::string();
	size_t start = at + hen.size();
	while(start < greeting.size() && std::string(" _-:").find(greeting[start]) != std::string::npos)
		++start;
	if(start < greeting.size() && (greeting[start] == 'v' || greeting[start] == 'V'))
		++start;
	size_t end = start;
	while(end < greeting.size()
		&& (std::isalnum(static_cast<unsigned char>(greeting[end])) || greeting[end] == '.'))
		++end;
	std::string version = greeting.substr(start, end - start);
	while(!version.empty() && version.back() == '.')
		version.pop_back();
	// A version starts with a number and has a dot: "2.4b18", "2.5B".
	if(version.empty() || !std::isdigit(static_cast<unsigned char>(version.front()))
		|| version.find('.') == std::string::npos)
		return std::string();
	return version;
}

FtpServerInfo ftpServerFromGreeting(const std::string &greeting)
{
	FtpServerInfo info;
	// Only a greeting: "220 …" or the first line of a long one, "220-…".
	if(greeting.size() < 4 || greeting.compare(0, 3, "220") != 0 || (greeting[3] != ' ' && greeting[3] != '-'))
		return info;
	const std::string text = toLower(greeting.substr(4));
	// ftpsrv's own words (srv.c, ftp_greet): the file it runs as.
	if(text.find("ftpsrv.elf") != std::string::npos)
	{
		info.name = "ftpsrv";
		return info;
	}
	for(const char *hen : { "GoldHEN", "etaHEN" })
	{
		const std::string lowered = toLower(hen);
		const size_t at = text.find(lowered);
		if(at == std::string::npos)
			continue;
		// A whole word: "goldhenx" or "myetahen" are not it.
		const size_t end = at + lowered.size();
		const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
		if((at > 0 && letter(text[at - 1])) || (end < text.size() && letter(text[end])))
			continue;
		info.name = hen;
		info.version = henVersionInGreeting(greeting, hen);
		return info;
	}
	return info;
}

namespace {

provider::Jailbreak toldByTheNetwork(const JailbreakSigns &signs)
{
	using provider::JailbreakBy;
	const bool etaHen = signs.ps5 && signs.etaHen;
	const bool rpi = !signs.ps5 && signs.rpi;
	const FtpServerInfo server = ftpServerFromGreeting(signs.greeting);
	provider::Jailbreak found;
	found.installer = signs.nexHen ? "nexhen" : etaHen ? "etahen" : rpi ? "goldhen" : "";
	const auto named = [&found, &server](const std::string &name, JailbreakBy by) {
		found.name = name;
		found.by = by;
		found.version = server.name == name ? server.version : std::string();
		return found;
	};
	if(signs.nexHen)
		return named("nexHEN", JailbreakBy::Api);
	if(etaHen)
		return named("etaHEN", JailbreakBy::Api);
	if(signs.onionHen)
		return named("OnionHEN", JailbreakBy::Api);
	if(!server.name.empty() && server.name != "ftpsrv") // several jailbreaks run ftpsrv
		return named(server.name, JailbreakBy::Greeting);
	// In rest mode the port may stay open with nothing behind it. OnionHEN's
	// FTP plugin uses it too, with a greeting that names nobody.
	if(signs.ps5 && signs.ftpPort == 1337 && signs.greeting.compare(0, 3, "220") == 0
		&& std::find(signs.folders.begin(), signs.folders.end(), "OnionHEN") == signs.folders.end())
		return named("etaHEN", JailbreakBy::Port);
	std::vector<std::string> folders = signs.folders;
	// OnionHEN runs on no PS4: its folder beside GoldHEN's came with files copied from elsewhere.
	if(!signs.ps5 && std::find(folders.begin(), folders.end(), "GoldHEN") != folders.end())
		folders.erase(std::remove(folders.begin(), folders.end(), "OnionHEN"), folders.end());
	found.folders = folders;
	if(folders.size() != 1)
		return found;
	if(!rpi)
		return named(folders.front(), JailbreakBy::Folder);
	return folders.front() == "GoldHEN" ? named("GoldHEN", JailbreakBy::RpiAndFolder) : found;
}

} // namespace

provider::Jailbreak tellJailbreak(const JailbreakSigns &signs)
{
	using provider::JailbreakBy;
	provider::Jailbreak found = toldByTheNetwork(signs);
	if(signs.nova.empty())
		return found;
	std::vector<std::string> running = signs.nova;
	if(found.by == JailbreakBy::Api)
	{
		running.erase(std::remove(running.begin(), running.end(), found.name), running.end());
		running.insert(running.begin(), found.name);
	}
	else
	{
		const FtpServerInfo server = ftpServerFromGreeting(signs.greeting);
		const bool one = running.size() == 1;
		found.name = one ? running.front() : std::string();
		found.by = one ? JailbreakBy::Nova : JailbreakBy::Unknown;
		found.version = one && server.name == found.name ? server.version : std::string();
	}
	if(running.size() > 1)
		found.together = running;
	return found;
}

ProbeResult probeConsoleServices(const std::string &address, uint16_t ftpPort,
	uint16_t installerPort, int timeoutMs, const std::vector<uint16_t> &otherFtpPorts, bool ps5,
	const provider::ProviderFacts &known)
{
	ProbeResult result = probeFtp(address, ftpPort, timeoutMs, otherFtpPorts);
	if(trim(address).empty())
		return result;
	provider::consoleGreeted(address, result.ftpDetail.compare(0, 3, "220") == 0 ? result.ftpDetail : std::string());
	detectProviders(result, address, installerPort, timeoutMs, ps5, known);
	return result;
}

ProbeResult probeFtp(const std::string &address, uint16_t ftpPort, int timeoutMs,
	const std::vector<uint16_t> &otherFtpPorts)
{
	ProbeResult result;
	if(trim(address).empty())
	{
		result.ftpDetail = result.installerDetail = "no console address";
		return result;
	}

	// FTP: a connection to each port and the greeting it sends (§5.1). An
	// FTP server greets with "220"; one that takes the connection and says
	// nothing still counts on the set port (it may be busy), never on another.
	std::vector<uint16_t> ports { ftpPort };
	for(uint16_t port : otherFtpPorts)
		if(port != 0 && std::find(ports.begin(), ports.end(), port) == ports.end())
			ports.push_back(port);
	result.ftpPorts = askPorts(address, ports, timeoutMs);
	result.ftpPort = pickFtpPort(result.ftpPorts, ftpPort);
	result.ftpOk = result.ftpPort != 0;
	const uint16_t shown = result.ftpOk ? result.ftpPort : ftpPort;
	for(const PortAnswer &answer : result.ftpPorts)
		if(answer.port == shown)
			result.ftpDetail = result.ftpOk && answer.greeting.empty() ? "connected, no banner" : answer.greeting;
	return result;
}

void detectProviders(ProbeResult &result, const std::string &address, uint16_t installerPort, int timeoutMs,
	bool ps5, provider::ProviderFacts known, const std::string &choice)
{
	provider::ProviderTarget target;
	target.host = address;
	target.ps5 = ps5;
	target.installerPort = installerPort;
	target.probeTimeoutMs = timeoutMs + 1000;
	target.maxAttempts = 1;
	known.ftpOk = result.ftpOk;
	known.ftpPort = result.ftpPort;
	if(!result.ftpOk || result.ftpDetail.compare(0, 3, "220") == 0)
		known.ftpGreeting = result.ftpOk ? result.ftpDetail : std::string();
	provider::ProviderRouter router(target, choice);
	router.setFacts(known);
	result.installerOk = router.probe(&result.installerDetail);
	result.providers = router.reports();
	result.jailbreak = router.jailbreak();
}

ConsoleManager::ConsoleManager(Settings settings) : settings_(std::move(settings))
{
	status_.installer.hint =
		QT_TRANSLATE_NOOP("Messages", "Remote installer unavailable. Open Remote Package Installer on "
			"the console.");
	status_.remotePlay.hint = QT_TRANSLATE_NOOP("Messages", "Remote Play unavailable — turn the "
		"console on and check the registration.");
}

ConsoleManager::~ConsoleManager() { stop(); }

void ConsoleManager::setSettings(const Settings &settings)
{
	std::lock_guard<std::mutex> lock(mutex_);
	settings_ = settings;
}

Settings ConsoleManager::settings() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return settings_;
}

void ConsoleManager::setAddress(const std::string &address)
{
	std::lock_guard<std::mutex> lock(mutex_);
	settings_.consoleAddress = address;
}

std::string ConsoleManager::address() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return settings_.consoleAddress;
}

ConsoleStatus ConsoleManager::status() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return status_;
}

void ConsoleManager::setListener(std::function<void(const ConsoleStatus &)> listener)
{
	std::lock_guard<std::mutex> lock(mutex_);
	listener_ = std::move(listener);
}

void ConsoleManager::setRemotePlayState(RemotePlayState state, const std::string &detail)
{
	ConsoleStatus copy;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		switch(state)
		{
			case RemotePlayState::Ready:
				status_.remotePlay.state = ServiceState::Available;
				status_.remotePlay.hint.clear();
				break;
			case RemotePlayState::Standby:
				status_.remotePlay.state = ServiceState::Unavailable;
				status_.remotePlay.hint = QT_TRANSLATE_NOOP("Messages", "The console is in rest mode — click its "
					"box to wake it.");
				break;
			case RemotePlayState::Offline:
				status_.remotePlay.state = ServiceState::Unavailable;
				status_.remotePlay.hint = QT_TRANSLATE_NOOP("Messages", "The console is off or not on the "
					"network.");
				break;
			case RemotePlayState::Direct:
				status_.remotePlay.state = ServiceState::Available;
				status_.remotePlay.hint = QT_TRANSLATE_NOOP("Messages", "It does not answer the network search, "
					"but takes a direct connection: Remote Play connects all the same.");
				break;
			case RemotePlayState::Unknown:
				status_.remotePlay.state = ServiceState::Unknown;
				break;
		}
		status_.remotePlay.detail = detail;
		status_.remotePlay.checkedAtMs = monotonicMillis();
		copy = status_;
	}
	publish(copy);
}

ConsoleStatus ConsoleManager::checkNow()
{
	Settings cfg = settings();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		status_.ftp.state = ServiceState::Checking;
		status_.installer.state = ServiceState::Checking;
	}

	ConsoleStatus result = status();
	const int64_t now = monotonicMillis();

	if(cfg.consoleAddress.empty())
	{
		result.ftp.state = ServiceState::Unavailable;
		result.ftp.detail = "no console address";
		result.installer.state = ServiceState::Unavailable;
		result.installer.detail = "no console address";
		result.ftp.checkedAtMs = result.installer.checkedAtMs = now;
		result.ftpPort = 0;
		result.providers.clear();
		result.jailbreak = provider::Jailbreak();
		result.nova = NovaHello();
	}
	else
	{
		// The NOVA Bridge, side by side with the other checks (at most 1.5 s).
		uint16_t novaPort = 0;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(lastNovaProbeMs_ < 0 || now - lastNovaProbeMs_ >= kNovaProbeEveryMs
				|| lastNovaAddress_ != cfg.consoleAddress)
			{
				novaPort = novaPort_;
				lastNovaProbeMs_ = now;
				lastNovaAddress_ = cfg.consoleAddress;
			}
		}
		NovaHello nova = result.nova;
		std::thread novaThread;
		if(novaPort != 0)
			novaThread = std::thread([&nova, &cfg, novaPort]() { nova = probeNovaBridge(cfg.consoleAddress, novaPort, 1500); });

		ProbeResult probe = probeFtp(cfg.consoleAddress, cfg.ftpPort, 2000);
		if(novaThread.joinable())
		{
			novaThread.join();
			if(nova.found != result.nova.found)
				logInfo(nova.found ? "NOVA Bridge found: " + nova.detail + " (bridge " + nova.bridgeVersion + ")"
								   : "NOVA Bridge: " + nova.detail);
		}
		result.nova = nova;

		// The set port does not greet as FTP: once a minute at most, the
		// other ports FTP servers use are asked too, and FTP is used where
		// it answers.
		const bool greeted = !probe.ftpPorts.empty() && probe.ftpPorts.front().ftp();
		bool searched = false;
		if(!greeted)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			searched = lastFtpSearchMs_ < 0 || now - lastFtpSearchMs_ >= kFtpSearchEveryMs;
			if(searched)
				lastFtpSearchMs_ = now;
		}
		if(searched)
		{
			std::vector<uint16_t> others = ftpPortCandidates(cfg.ftpPort, activeConsoleIsPs5(cfg));
			others.erase(others.begin());
			std::vector<PortAnswer> answers = probe.ftpPorts;
			const std::vector<PortAnswer> more = askPorts(cfg.consoleAddress, others, 2000);
			answers.insert(answers.end(), more.begin(), more.end());
			const uint16_t found = pickFtpPort(answers, cfg.ftpPort);
			if(found != 0 && found != cfg.ftpPort)
			{
				for(const PortAnswer &answer : answers)
					if(answer.port == found)
						probe.ftpDetail = answer.greeting;
				logInfo("FTP answers on port " + std::to_string(found) + ", not on " + std::to_string(cfg.ftpPort)
					+ " (" + probe.ftpDetail + ")");
				std::lock_guard<std::mutex> lock(mutex_);
				settings_.ftpPort = found;
			}
			probe.ftpPort = found;
			probe.ftpOk = found != 0;
			result.ftpSearch = answers;
			result.ftpSearchAtMs = now;
		}

		// Silent on the port: FTP still, but only for a while after it last
		// greeted (busy for a moment); after that it is not answering.
		bool silent = false;
		for(const PortAnswer &answer : searched ? result.ftpSearch : probe.ftpPorts)
			if(answer.port == probe.ftpPort)
				silent = !answer.ftp();
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(probe.ftpOk && !silent)
			{
				lastFtpGreetingMs_ = now;
				lastFtpGreeting_ = probe.ftpDetail;
			}
			else if(probe.ftpOk && ftpAnsweredAt_ && ftpAnsweredAt_() >= 0 && now - ftpAnsweredAt_() <= kFtpSilentGraceMs)
				; // busy with this app's own transfer: still FTP
			else if(probe.ftpOk && (lastFtpGreetingMs_ < 0 || now - lastFtpGreetingMs_ > kFtpSilentGraceMs))
			{
				probe.ftpOk = false;
				probe.ftpPort = 0;
				probe.ftpDetail = "the port takes the connection, but no FTP server answers (the console may be "
								  "in rest mode, or its FTP stopped)";
			}
		}
		result.ftpPort = probe.ftpPort;
		result.ftp.state = probe.ftpOk ? ServiceState::Available : ServiceState::Unavailable;
		result.ftp.detail = probe.ftpDetail;
		result.ftp.checkedAtMs = now;
		if(probe.ftpOk)
			result.ftpSearch.clear(); // it says why there is no FTP, and would call closed a port that answers now

		// The providers, once FTP and NOVA are known: what they found is
		// theirs to read.
		provider::ProviderFacts known;
		known.nova = nova;
		known.klogPort = cfg.klogPort;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(!probe.ftpOk)
				lastFtpGreeting_.clear();
			known.ftpGreeting = lastFtpGreeting_;
		}
		// nexHEN's package server is on 9090 on a PS5. Never asked there on
		// another console: a PS4 takes payloads on it. On a PS5 it may also be
		// etaHEN's DPI v1, which shows a notification for each connection. So
		// it is asked where nothing answers on the set port and nexHEN's is
		// the only folder in /data; and, as the set port (it may be kept from
		// another day), where it is not etaHEN that runs. And, saved as a PS5
		// or not, never where the console says otherwise (takesPs5Port).
		provider::consoleGreeted(cfg.consoleAddress, known.ftpGreeting);
		const bool ps5 = activeConsoleIsPs5(cfg);
		uint16_t nexHenPort = 0;
		int64_t againMs = 0;
		std::function<bool()> mayAsk;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(!probe.ftpOk || nexHen_.address != cfg.consoleAddress)
				nexHen_ = NexHenAsked { cfg.consoleAddress };
			nexHenPort = nexHenPort_;
			againMs = nexHen_.againMs;
			mayAsk = mayAskNexHen_;
		}
		const bool isSet = ps5 && cfg.installerPort == nexHenPort;
		const bool goesOn = isSet && result.jailbreak.installer == "nexhen" && (!mayAsk || mayAsk())
			&& provider::takesPs5Port(cfg.consoleAddress);
		detectProviders(probe, cfg.consoleAddress, isSet && !goesOn ? Settings().installerPort : cfg.installerPort, 2000, ps5,
			known, activeProviderChoice(cfg));
		const provider::Jailbreak &runs = probe.jailbreak;
		const auto is = [&runs, greets = ftpServerFromGreeting(known.ftpGreeting).name](const char *hen) {
			return greets == hen || (runs.name == hen && runs.by != provider::JailbreakBy::Port) // others' FTP is on 1337 too
				|| std::find(runs.together.begin(), runs.together.end(), hen) != runs.together.end();
		};
		// GoldHEN runs only on a PS4, whatever the console was saved as: that port is its payload loader.
		const bool mayBeThere = !is("GoldHEN") && !is("etaHEN") && (isSet || (probe.ftpOk && runs.name == "nexHEN"));
		result.nexHenPort = 0;
		if(ps5 && !goesOn && mayBeThere && runs.installer.empty() && now >= againMs && (!mayAsk || mayAsk())
			&& provider::takesPs5Port(cfg.consoleAddress)
			&& askPorts(cfg.consoleAddress, { nexHenPort }, 1000).front().open)
		{
			const HttpResponse said = HttpClient(3000).get("http://" + cfg.consoleAddress + ":" + std::to_string(nexHenPort) + "/state");
			const bool found = said.transportOk && said.status == 200 && provider::parseNexHenQueue(said.body, nullptr);
			if(found)
				detectProviders(probe, cfg.consoleAddress, nexHenPort, 2000, true, known, activeProviderChoice(cfg));
			std::lock_guard<std::mutex> lock(mutex_);
			if(found)
				nexHen_.answered = true;
			else if(!said.unreachable)
				nexHen_.againMs = INT64_MAX;
			else if(!nexHen_.answered) // it may be busy, or not nexHEN's
				nexHen_.againMs = now + nexHenSilentMs_;
			if(found && !isSet)
			{
				result.nexHenPort = nexHenPort;
				if(settings_.consoleAddress == cfg.consoleAddress && settings_.installerPort == cfg.installerPort)
					settings_.installerPort = nexHenPort;
				logInfo("nexHEN's package server answers on port " + std::to_string(nexHenPort) + ", not on "
					+ std::to_string(cfg.installerPort));
			}
		}
		result.providers = probe.providers;
		result.jailbreak = probe.jailbreak;
		result.installer.state =
			probe.installerOk ? ServiceState::Available : ServiceState::Unavailable;
		result.installer.detail = probe.installerDetail;
		result.installer.hint = probe.installerOk ? std::string() : probe.installerDetail;
		result.installer.checkedAtMs = now;
	}

	{
		std::lock_guard<std::mutex> lock(mutex_);
		status_.ftp = result.ftp;
		status_.installer = result.installer;
		status_.ftpPort = result.ftpPort;
		status_.ftpSearch = result.ftpSearch;
		status_.ftpSearchAtMs = result.ftpSearchAtMs;
		status_.providers = result.providers;
		status_.jailbreak = result.jailbreak;
		status_.nexHenPort = result.nexHenPort;
		status_.nova = result.nova;
		result = status_;
	}
	publish(result);
	return result;
}

void ConsoleManager::publish(const ConsoleStatus &status)
{
	std::function<void(const ConsoleStatus &)> listener;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		listener = listener_;
	}
	if(listener)
		listener(status);
}

void ConsoleManager::start(int intervalSeconds)
{
	if(running_.exchange(true))
		return;
	thread_ = std::thread(&ConsoleManager::loop, this, intervalSeconds > 0 ? intervalSeconds : 10);
}

void ConsoleManager::stop()
{
	if(!running_.exchange(false))
		return;
	{ std::lock_guard<std::mutex> lock(wakeupMutex_); } // not between its look at running_ and its sleep
	wakeup_.notify_all();
	if(thread_.joinable())
		thread_.join();
}

void ConsoleManager::loop(int intervalSeconds)
{
	while(running_.load())
	{
		checkNow();
		std::unique_lock<std::mutex> lock(wakeupMutex_);
		wakeup_.wait_for(lock, std::chrono::seconds(intervalSeconds),
			[this]() { return !running_.load(); });
	}
}

} // namespace orbislink
