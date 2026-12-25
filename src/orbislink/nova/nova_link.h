// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/nova/nova_credentials.h"
#include "orbislink/providers/nova_rules.h"

#include <cstdint>
#include <memory>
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
	int64_t retryAfterMs = 0; // RATE_LIMITED: how long the Bridge asks to wait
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
	// NOTIFY_CONSOLE on top of the desktop's default permissions.
	NovaLinkResult beginPairing(const std::string &host, uint16_t port, const std::string &clientName,
		int timeoutMs = 5000, bool notices = false);
	// The code the person typed; on success `out` holds the credential (its
	// address is the host paired with) and the connection is closed. A wrong
	// code or RATE_LIMITED keeps the pairing (it lives on this connection).
	NovaLinkResult completePairing(const std::string &code, NovaDeviceCredential *out);
	bool pairing() const;
	bool codeOnScreen() const; // where beginPairing()'s code is; a NOVA before §10.7 always says its output

	// Logs in with a stored credential, reads the manifest and who answered
	// (system.getInfo when the pairing may call it), and closes.
	NovaLinkResult login(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		NovaSessionInfo *out, int timeoutMs = 5000);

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
	// The last lines of NOVA's log, oldest first, at most `most`; then closes.
	NovaLinkResult readLog(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, size_t most, std::vector<NovaLogLine> *out, int timeoutMs = 5000);
	// Does its one thing and closes. ok: NOVA took the notice; whether anyone saw it is not known.
	NovaLinkResult sendNotice(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		const provider::NovaIdentity &known, NovaNotice notice, bool portuguese, int timeoutMs = 5000);

	void close();

private:
	NovaLinkResult open(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		NovaSessionInfo *out, int timeoutMs);
	// open(), then whether this PC may use `capability` there.
	NovaLinkResult openFor(const char *capability, const std::string &host, uint16_t port,
		const NovaDeviceCredential &credential, const provider::NovaIdentity &known, int timeoutMs);
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace orbislink
