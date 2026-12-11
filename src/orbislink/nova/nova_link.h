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

	// Opens an anonymous connection and asks for a 6-digit code, which the
	// NOVA Runtime prints in its output (that of the tool that loaded it).
	// The connection stays open for completePairing().
	NovaLinkResult beginPairing(const std::string &host, uint16_t port, const std::string &clientName,
		int timeoutMs = 5000);
	// The code the NOVA Runtime printed; on success `out` holds the credential (its
	// address is the host paired with) and the connection is closed. A wrong
	// code or RATE_LIMITED keeps the pairing (it lives on this connection).
	NovaLinkResult completePairing(const std::string &code, NovaDeviceCredential *out);
	bool pairing() const;

	// Logs in with a stored credential, reads the manifest and who answered
	// (system.getInfo when the pairing may call it), and closes.
	NovaLinkResult login(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
		NovaSessionInfo *out, int timeoutMs = 5000);

	void close();

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace orbislink
