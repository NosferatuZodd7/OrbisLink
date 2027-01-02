// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/nova_rules.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace orbislink {

// One capability of the Bridge's manifest after login (PROTOCOL.md §5):
// usable by this PC only when supported, available and granted.
struct NovaCapability
{
	std::string id;
	bool supported = false;
	bool available = false;
	bool granted = false;
	std::string permission; // the scope it needs, "" when none
	std::vector<std::string> limitations;
	bool usable() const { return supported && available && granted; }
};

struct NovaLinkResult
{
	bool ok = false;
	std::string code;    // the protocol's error code ("UNAUTHENTICATED", "TRANSPORT_ERROR", …), "" on success
	provider::ErrorKind kind = provider::ErrorKind::Failed; // the code's kind (PROVIDER.md §6.4)
	std::string message; // what the SDK or the Bridge said (English, for the log and the dialog)
	int64_t retryAfterMs = 0; // RATE_LIMITED, CONFLICT: how long the Bridge asks to wait
	std::string consoleCode; // BACKEND_ERROR of a Remote Play call: the console's own ("0x80FC0000"), else ""
};

struct NovaSessionInfo
{
	std::string bridgeVersion;
	// Who answered: the hello's provider, and system.getInfo's provider.id
	// and protocol major when this pairing may call it (PROVIDER.md §6.5).
	provider::NovaIdentity identity;
	std::vector<std::string> grantedScopes;
	std::vector<NovaCapability> capabilities;
};

// One disk's room as storage.getSpace answered it (PROTOCOL.md §10.6): there
// with both numbers, not there, or not read. A failed read has no numbers,
// and says why in `error` (English, for the log).
struct NovaDisk
{
	enum class State { Space, Absent, Failed };
	std::string name; // "internal", "external", "usb0" … "usb7"
	State state = State::Failed;
	int64_t freeBytes = 0;
	int64_t totalBytes = 0;
	std::string error;
};

// Which enablers (HENs) run on the console, as NOVA sees its processes (PROTOCOL.md §10.9). Unknown: it cannot tell, or
// did not say; always so for GoldHEN and HyperHEN.
struct NovaEnablers
{
	enum class Runs { Unknown, No, Yes };
	std::map<std::string, Runs> enablers; // by the names the app shows: every one it knows
	Runs kstuff = Runs::Unknown; // never No: its process may end once its work is done
	Runs toolbox = Runs::Unknown; // NOVA's own enabler
	std::vector<std::string> running() const;
};

// What the console says of itself now, by the protocol's names (PROTOCOL.md §10.10): "cpu.temperature" and "soc.temperature"
// in degrees Celsius, "cpu.load" and "fan.duty" from 0 to 1, "memory.used" and "memory.total" in bytes and of the game that
// runs, "system.uptime" in seconds. One that is missing has no reading.
using NovaReadings = std::map<std::string, double>;

// What can be asked of the console itself (PROTOCOL.md §10.11). Only when its user has just said yes.
enum class NovaPower { TurnOff, Restart };

// An entry of the queue of installs that lives on the console (PROTOCOL.md §10.12).
struct NovaInstall
{
	// Handed: the console has it, and how it ends is not known. Never to be shown as installed or failed.
	enum class State { Waiting, Installing, Installed, Handed, Failed, Cancelled };
	std::string id;
	std::string place; // "pkg" or "orbislink": novaPlaceOf()
	std::string path;  // relative to it
	int64_t size = 0;
	std::string contentId;
	std::string title;
	State state = State::Waiting;
	double progress = -1;   // 0 to 1; -1: the console does not say
	std::string reason;     // why it failed, the protocol's word
	uint32_t consoleCode = 0; // the console's own error, if it gave one
	std::string addedBy;    // the name of the device that asked
	bool over() const { return state != State::Waiting && state != State::Installing; }
};

struct NovaInstalls
{
	bool paused = false;
	std::vector<NovaInstall> rows; // in the order they run, then the ended ones, newest first
};

enum class NovaQueueAction { List, Cancel, Pause, Resume, Clear };

// The place and the path under it that a path on the console is in; false when it is in neither of the two.
bool novaPlaceOf(const std::string &path, std::string *place, std::string *under);

// One line of NOVA's own log (diagnostics.getLogs; NOVA leaves codes, secrets
// and account ids out of it). To show on this PC only.
struct NovaLogLine
{
	std::string time; // RFC 3339, "" when the console has no clock
	std::string level; // "debug", "info", "warn" or "error"
	std::string source;
	std::string message;
};

// The notices this app may show on a console's screen: these and no others.
// Everything that reaches console.notify is one of novaNoticeText()'s fixed
// sentences, so no name of a game, file, account, address or console can.
enum class NovaNotice { TransferFinished, InstallFinished, Test };
const char *novaNoticeText(NovaNotice notice, bool portuguese);

// A user signed in on the console now (PROTOCOL.md §10.8). Name and account id are for the screen and the
// registration only, never for a log.
struct NovaRemotePlayUser
{
	enum class Account { Known, None, NotSaid }; // None: registering would fail for this user
	int userId = 0;
	std::string name; // "" when the console does not give it
	Account account = Account::NotSaid;
	std::string accountId; // Known: base64 of the 8 bytes, the form StreamRegistration takes
	bool foreground = false; // the user whose turn it is on the screen
};

// The PIN of a Remote Play registration: a secret while it lives, never for a log.
struct NovaRegistrationPin
{
	std::string pin; // 8 digits, leading zeros kept
	int expiresInS = 0;
};

// What a result of the Remote Play calls means, for the app to say in words.
enum class NovaRemotePlayOutcome
{
	Done,
	Missing,     // this NOVA has no such function: it needs a newer one
	Off,         // turned off on the console, or its kind has no such function (a PIN on a PS4)
	NotAllowed,  // this PC was paired without PAIR_REMOTE_PLAY
	NotPaired,   // the console no longer knows this PC
	Unavailable, // this firmware lacks the call, or it or the notice on the TV did not go through
	Busy,        // another device is registering: retryAfterMs
	Wait,        // too many tries: retryAfterMs
	Refused,     // the console's own call failed: consoleCode
	Ended,       // no PIN of this PC lives: it expired, or was ended
	Network,     // no answer, or the connection was lost
	Failed,      // anything else, as another provider: code and message
};
NovaRemotePlayOutcome novaRemotePlayOutcome(const NovaLinkResult &result);

// Pairing with and logging in to a console's NOVA Bridge through NOVA-SDK's
// nova::client. Every call blocks (each one time-boxed): call it off the GUI
// thread, one at a time. The secret never goes to the log.
class NovaLink
{
public:
	NovaLink();
	~NovaLink();
	NovaLink(const NovaLink &) = delete;
	NovaLink &operator=(const NovaLink &) = delete;

	// Opens an anonymous connection and asks for a 6-digit code. NOVA prints it
	// in its output (that of the tool that loaded it) or, once nobody reads that,
	// shows it on the console's screen only (PROTOCOL.md §10.7): codeOnScreen().
	// The connection stays open for completePairing(). `notices` asks for
	// NOTIFY_CONSOLE on top of the desktop's default permissions, `remotePlay` for
	// PAIR_REMOTE_PLAY, `control` for MANAGE_POWER and MANAGE_INSTALLS. The console gives these only for a code on its
	// screen, and only with features.screen_approval on (§10.4): otherwise the pairing goes
	// on without them, and the credential's grantedScopes do not name them.
	NovaLinkResult beginPairing(const std::string &host, uint16_t port, const std::string &clientName,
		int timeoutMs = 5000, bool notices = false, bool remotePlay = false, bool control = false);
	// The code the person typed; on success `out` holds the credential (its
	// address is the host paired with) and the connection is closed. A wrong
	// code or RATE_LIMITED keeps the pairing (it lives on this connection).
	NovaLinkResult completePairing(const std::string &code, NovaDeviceCredential *out);
	bool pairing() const;
	bool codeOnScreen() const; // where beginPairing()'s code is; a NOVA before §10.7 always says its output

	// Logs in with a stored credential, reads the manifest and who answered
	// (system.getInfo when the pairing may call it), and closes; with `stay`
	// the connection is left open for the next call, when it worked.
	NovaLinkResult login(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		NovaSessionInfo *out, int timeoutMs = 5000, bool stay = false);

	// Both log in first: CAPABILITY_UNSUPPORTED, with nothing asked, when the
	// manifest does not offer it to this PC; PROTOCOL_ERROR when another
	// provider than `known` (empty: any) answers.
	// readDisks: every disk by name; one that fails is Failed in its own row.
	// The connection stays open for the next reading, which logs in again only
	// if it was lost or its session ended: a login makes NOVA write to the
	// console's disk. When no disk is answered at all it fails, and closes; so
	// it does when the connection is lost midway, with what was answered in `out`.
	NovaLinkResult readDisks(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, std::vector<NovaDisk> *out, int timeoutMs = 5000);
	// Which enablers run there now; keeps its connection as readDisks() does. Not more than once every 10 s.
	NovaLinkResult readEnablers(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaEnablers *out, int timeoutMs = 5000);
	// The console's sensors, keeping its connection too: a refusal leaves it open. Not more than once every 5 s, and only
	// while somebody looks.
	NovaLinkResult readSensors(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaReadings *out, int timeoutMs = 5000);
	// Once, closing its connection. ok: the console is about to be asked. An answer that was lost is never asked for again by
	// itself: the console may be going down.
	NovaLinkResult power(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaPower what, int timeoutMs = 5000);
	// The console's own queue of installs: does `action` (Cancel: of `id`), then reads the list; `out` may be null. Keeps its
	// connection, a refusal too. Not more than once every 2 s.
	NovaLinkResult installs(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaQueueAction action, const std::string &id, NovaInstalls *out,
		int timeoutMs = 5000);
	// Puts a package that is whole on the console in that queue: its place, path, size, contentId and title. After an answer
	// that was lost it may be there: installs() says.
	NovaLinkResult addInstall(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, const NovaInstall &package, std::string *id, int timeoutMs = 5000);
	// The last lines of NOVA's log, oldest first, at most `most`; then closes.
	NovaLinkResult readLog(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, size_t most, std::vector<NovaLogLine> *out, int timeoutMs = 5000);
	// Does its one thing and closes. ok: NOVA took the notice; whether anyone saw it is not known.
	NovaLinkResult sendNotice(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaNotice notice, bool portuguese, int timeoutMs = 5000);

	// Registering this PC for Remote Play with nothing typed (PROTOCOL.md §10.8; needs hardware test). On one
	// NovaLink, in this order: the users, the PIN, chiaki's registration, the end. The connection stays open in
	// between, because the PIN ends with it: close() gives it up. So does a call that fails, or one for another
	// console. The network can read the account ids and the PIN: the person is told before beginRegistration().
	// With more than one user, the one in front is proposed: the console may take no other (needs hardware test).
	// 10 s: NOVA waits a few seconds for each console call, and answers why when one hangs.
	NovaLinkResult remotePlayUsers(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, std::vector<NovaRemotePlayUser> *out, int timeoutMs = 10000);
	// Shows a notice on the TV each time: only when the person asks, never again by itself.
	NovaLinkResult beginRegistration(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaRegistrationPin *out, int timeoutMs = 10000);
	// Only once the registration has ended, well or badly, or to give up: before that it makes the console refuse
	// it. `registered`: what the console says, empty when it does not; credentials that chiaki handed over are
	// good whatever this answers. Closes.
	NovaLinkResult endRegistration(std::optional<bool> *registered, int timeoutMs = 10000);

	void close();

private:
	NovaLinkResult open(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		NovaSessionInfo *out, int timeoutMs);
	// open(), then whether this PC may use `capability` there (null: the Bridge says so itself when asked).
	NovaLinkResult openFor(const char *capability, const std::string &host, uint16_t port,
		const NovaDeviceCredential &credential, const provider::NovaIdentity &known, int timeoutMs);
	// The same, unless the connection an earlier call left open is that one.
	NovaLinkResult stayFor(const char *capability, const std::string &host, uint16_t port,
		const NovaDeviceCredential &credential, const provider::NovaIdentity &known, int timeoutMs);
	bool loggedIn() const; // on the connection an earlier call left open
	// The same, and to this console as this device: a call for another one opens its own.
	bool loggedInTo(const std::string &host, uint16_t port, const NovaDeviceCredential &credential) const;
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace orbislink
