// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace orbislink {

// What pairing with a console's NOVA Bridge gave this PC (nova-sdk's
// docs/PROTOCOL.md §4.2): the device id and its 64-hex secret, which proves
// who this PC is at every login. Sensitive like a Remote Play registration.
struct NovaDeviceCredential
{
	std::string address;      // the console it was paired with
	std::string deviceId;
	std::string deviceSecret; // 64 lowercase hex digits; never logged
	std::string clientName;   // the name the console showed
	std::vector<std::string> grantedScopes;
	bool valid() const;
};

// Kept like the Remote Play registrations (stream/credentials.h): a JSON file
// of its own in the data folder, apart from the settings, written through a
// temporary file, readable by this user only where the system allows it, never
// in the diagnostics; the log masks "device_secret" (redactSensitive).
class NovaCredentialStore
{
public:
	explicit NovaCredentialStore(std::string path);

	static std::string defaultPath();

	// The credential for that console, or one with valid() false.
	NovaDeviceCredential load(const std::string &address) const;
	std::vector<NovaDeviceCredential> all() const;
	// Replaces the one for the same console. False when it is not valid or
	// could not be written.
	bool save(const NovaDeviceCredential &credential);
	bool forget(const std::string &address);

	const std::string &path() const { return path_; }

private:
	bool write(const std::vector<NovaDeviceCredential> &credentials) const;
	std::string path_;
};

} // namespace orbislink
