// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/providers/console_provider.h"
#include "orbislink/providers/nova_probe.h"
#include "orbislink/settings/settings_store.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// 🟢 available, 🟡 checking, 🔴 unavailable (§5.1).
enum class ServiceState { Unknown, Checking, Available, Unavailable };

const char *serviceStateSymbol(ServiceState state);

struct ServiceStatus
{
	ServiceState state = ServiceState::Unknown;
	std::string detail; // the service's reply (e.g. "220 GoldHEN FTP")
	std::string hint;   // help text for the UI when it is 🔴
	int64_t checkedAtMs = -1;
};

// What one port of the console said when it was asked.
struct PortAnswer
{
	uint16_t port = 0;
	bool open = false;    // it took the connection
	std::string greeting; // the first line it sent on its own, if any
	// It greeted the way an FTP server does ("220 …").
	bool ftp() const { return greeting.compare(0, 3, "220") == 0; }
};

// The ports an FTP server on a jailbroken console listens on, `preferred`
// first: GoldHEN's 2121, etaHEN's 1337, the standard 21 and, on a PS5, zftpd's
// 2120. Never 9090: no FTP server is there, on a PS5 it is a package installer
// (etaHEN's shows a notification for each connection), and a PS4 that has the
// address of a saved PS5 takes payloads on it.
std::vector<uint16_t> ftpPortCandidates(uint16_t preferred, bool ps5);

// Asks every port at the same time, waiting up to `timeoutMs` for each to
// connect and up to as long again for its greeting; the answers come back in
// the order the ports were given.
std::vector<PortAnswer> askPorts(const std::string &address, const std::vector<uint16_t> &ports,
	int timeoutMs);

// Where FTP answers, from what the ports said: `preferred` when it greets as
// FTP; otherwise the first other port that does; otherwise `preferred` when
// it took the connection without a word (a single-client server busy with a
// transfer greets late); otherwise 0.
uint16_t pickFtpPort(const std::vector<PortAnswer> &answers, uint16_t preferred);

// What usually listens on a port of a jailbroken console, for the
// diagnostics ("" when nothing is known).
std::string knownPortUse(uint16_t port, bool ps5);

// The version a homebrew enabler gives right after its name in a greeting
// ("220 GoldHEN v2.4b18 …" gives "2.4b18" for "GoldHEN"); "" when the
// greeting does not name it, or names it without a version.
std::string henVersionInGreeting(const std::string &greeting, const std::string &hen);

// What an FTP greeting (its first line) says about the server behind it,
// for the console's status. Only what the greeting itself names:
//   ftpsrv (ps5-payload-dev, and the plugins built on it, port 2121):
//     "220-Welcome to ftpsrv.elf running on pid <n>" — its version is on the
//     next line, which is not read, so it has none here;
//   GoldHEN / etaHEN: their name, and the version right after it if any.
// Anything else: an empty name (the greeting is still shown as it is).
struct FtpServerInfo
{
	std::string name;
	std::string version;
};
FtpServerInfo ftpServerFromGreeting(const std::string &greeting);

// What a console said about its jailbreak, each installer in its own form.
struct JailbreakSigns
{
	bool ps5 = false;
	bool nexHen = false; // its package server's queue
	bool etaHen = false; // DPI v2's page
	bool rpi = false;    // the Remote Package Installer's is_exists
	std::string greeting;
	uint16_t ftpPort = 0; // where FTP answers
	std::vector<std::string> folders; // "GoldHEN", "etaHEN", "nexHEN", "OnionHEN" in /data
	bool onionHen = false; // its package installer's page, where DPI v2's would be
	std::vector<std::string> nova; // what its NOVA sees running; none when it says nothing
};

// Which jailbreak and which installer run: the rule of docs/PROVIDERS.md,
// "Which jailbreak runs", shared with the TV app. nexHEN's queue comes first
// because only its daemon serves it, while a greeting is a text any FTP
// server can send; the Remote Package Installer is an app any jailbreak can
// run; the folders in /data outlive a restart. What NOVA sees running names
// the jailbreak, unless another answers by its own API: then both run. It
// never chooses the installer, and says nothing with what it does not see.
provider::Jailbreak tellJailbreak(const JailbreakSigns &signs);

struct ConsoleStatus
{
	ServiceStatus remotePlay;
	ServiceStatus ftp;
	ServiceStatus installer;
	// The port FTP answered on (0 while it does not answer). When the set
	// port is silent and FTP turns up on another, this is that other port.
	uint16_t ftpPort = 0;
	// Where nexHEN's package server was found, when the set installer port is
	// silent (0 otherwise). Only on a PS5: see checkNow.
	uint16_t nexHenPort = 0;
	// What each port said the last time FTP was looked for beyond the set
	// port (empty until that happened).
	std::vector<PortAnswer> ftpSearch;
	int64_t ftpSearchAtMs = -1;
	// What each console provider found, in makeConsoleProviders' order
	// (empty until the first check).
	std::vector<provider::ProviderReport> providers;
	// Which jailbreak those reports were made for.
	provider::Jailbreak jailbreak;
	// What the NOVA Bridge's port said the last time it was asked.
	NovaHello nova;

	bool canInstallDirectly() const { return installer.state == ServiceState::Available; }
	bool canUseFtp() const { return ftp.state == ServiceState::Available; }
};

// Result of a one-off check, without touching the manager's state: used to
// confirm an address the user is still typing in the settings, before
// saving it.
struct ProbeResult
{
	bool ftpOk = false;
	bool installerOk = false;
	std::string ftpDetail;       // FTP's greeting (e.g. "220 GoldHEN FTP")
	std::string installerDetail; // reply (or error) from the remote installer
	// The port FTP answered on (0 when it did not), and what each port asked
	// for it said.
	uint16_t ftpPort = 0;
	std::vector<PortAnswer> ftpPorts;
	std::vector<provider::ProviderReport> providers; // in makeConsoleProviders' order
	provider::Jailbreak jailbreak;
	bool anyOk() const { return ftpOk || installerOk; }
	bool allOk() const { return ftpOk && installerOk; }
};

// Connects to the console and returns what answered: probeFtp, then
// detectProviders. `timeoutMs` is the FTP limit. `known`: what the other
// checks found (NOVA's hello, the Logs page's port, the last greeting for an
// FTP server too busy to greet now).
ProbeResult probeConsoleServices(const std::string &address, uint16_t ftpPort,
	uint16_t installerPort, int timeoutMs = 2000, const std::vector<uint16_t> &otherFtpPorts = {},
	bool ps5 = false, const provider::ProviderFacts &known = {});

// FTP: looked for on `ftpPort` and, at the same time, on `otherFtpPorts`.
ProbeResult probeFtp(const std::string &address, uint16_t ftpPort, int timeoutMs,
	const std::vector<uint16_t> &otherFtpPorts = {});

// Every console provider knocks on its own ports, side by side (each request
// gets one second more than `timeoutMs`), with FTP's facts from `result`.
// The installer answers when a provider installs (`choice`: "auto" or the
// one chosen for the console): `installerDetail` says which, or why none does.
void detectProviders(ProbeResult &result, const std::string &address, uint16_t installerPort, int timeoutMs,
	bool ps5, provider::ProviderFacts known, const std::string &choice = "auto");

// Remote Play state as chiaki-ng reports it.
// Direct: it does not answer the network search, but has taken a direct
// connection before (some PS4s never answer the search).
enum class RemotePlayState { Unknown, Ready, Standby, Offline, Direct };

// Console profile and periodic service checks.
//
// Remote Play itself is chiaki-ng's: its state comes in here through
// setRemotePlayState(), called by the session wrapper. The confirmed Remote
// Play ports (987/UDP PS4 discovery, 9302/UDP PS5 discovery, 9295/TCP control
// and registration, 9296/UDP stream, 9297/UDP senkusha) are in
// docs/validation.md.
class ConsoleManager
{
public:
	explicit ConsoleManager(Settings settings);
	~ConsoleManager();

	void setSettings(const Settings &settings);
	Settings settings() const;
	void setAddress(const std::string &address);
	std::string address() const;

	// Periodic check (every 10 s while the app is open).
	void start(int intervalSeconds = 10);
	void stop();
	bool running() const { return running_.load(); }

	// Synchronous check, used before each queue task.
	ConsoleStatus checkNow();
	ConsoleStatus status() const;

	void setRemotePlayState(RemotePlayState state, const std::string &detail = std::string());
	void setListener(std::function<void(const ConsoleStatus &)> listener);

	// Where the NOVA Bridge is asked for (its default port; tests use another).
	void setNovaPort(uint16_t port)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		novaPort_ = port;
	}

	// The NOVA Bridge is asked at the next check, without waiting for its minute.
	void askNovaAgain()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		lastNovaProbeMs_ = -1;
	}

	// Where nexHEN's package server is looked for on a PS5, and how long until
	// one that takes the connection and says nothing is asked again (tests use
	// others).
	void setNexHenPort(uint16_t port, int64_t silentMs)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		nexHenPort_ = port;
		nexHenSilentMs_ = silentMs;
	}

	// Whether the console saved at that address is the one there now, asked
	// from the checking thread before anything connects to that port.
	void setMayAskNexHen(std::function<bool()> mayAsk)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		mayAskNexHen_ = std::move(mayAsk);
	}

	// When this app's own FTP client last got an answer (a transfer
	// keeping the server busy): also keeps a silent port counted as FTP.
	void setFtpAnsweredAt(std::function<int64_t()> answeredAt)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		ftpAnsweredAt_ = std::move(answeredAt);
	}

private:
	void loop(int intervalSeconds);
	void publish(const ConsoleStatus &status);

	mutable std::mutex mutex_;
	Settings settings_;
	ConsoleStatus status_;
	// When FTP was last looked for on the other ports: at most once a
	// minute while the set port does not greet.
	int64_t lastFtpSearchMs_ = -1;
	// When FTP last greeted. A port that takes the connection and says
	// nothing counts as FTP only shortly after that (a server busy for a
	// moment); for longer it is a console in rest mode, whose port stays
	// open with nothing behind it.
	int64_t lastFtpGreetingMs_ = -1;
	std::string lastFtpGreeting_;
	// What nexHenPort_ said, until FTP stops: a console that restarts may run
	// something else.
	struct NexHenAsked
	{
		std::string address;
		bool answered = false; // as nexHEN's
		int64_t againMs = 0;   // not asked before; INT64_MAX once something else answered
	};
	NexHenAsked nexHen_;
	uint16_t nexHenPort_ = 9090;
	int64_t nexHenSilentMs_ = 60 * 1000;
	std::function<bool()> mayAskNexHen_;
	std::function<int64_t()> ftpAnsweredAt_;
	uint16_t novaPort_ = kNovaBridgePort;
	// The NOVA Bridge is asked at most once a minute, and again when the
	// address changes.
	int64_t lastNovaProbeMs_ = -1;
	std::string lastNovaAddress_;
	std::function<void(const ConsoleStatus &)> listener_;

	std::atomic<bool> running_ { false };
	std::condition_variable wakeup_;
	std::mutex wakeupMutex_;
	std::thread thread_;
};

} // namespace orbislink
