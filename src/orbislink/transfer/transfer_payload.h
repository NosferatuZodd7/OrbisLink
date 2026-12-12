// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// orbislink-transfer/1, what the PC sends (spec 8) and the announcements it
// reads (spec 3.3).

#include "orbislink/settings/settings_store.h"

#include <cstdint>
#include <string>

namespace orbislink::transfer {

// A Remote Play registration as OrbisLink stores it (registered-consoles.json;
// stream/credentials.h), without the stream module.
struct StoredRegistration
{
	std::string nickname;
	std::string hostId;
	std::string accountId; // base64
	std::string registKey; // the key's text
	std::string rpKeyHex;
	uint32_t rpKeyType = 0;
	int target = 0;
	bool ps5 = false;
};

// Whether spec 8.3 lets the PC offer it: an account ID (the canonical base64
// of 8 bytes), a registration key of 1..16 bytes without 0x00, a 32-hex-digit
// rp_key, a 12-hex-digit host-id and a known target.
bool canOffer(const StoredRegistration &registration);

// The 4-digit passcode the payload would carry: the console's own Remote Play
// PIN when it has 4 digits, else the account's; "" when neither has (then
// the "include the passcode" box is disabled). An 8-digit pairing PIN is never it.
std::string passcodeFor(const StoredRegistration &registration, const Settings &settings);

// The JSON text of the payload (spec 8.1, byte-exact with the vectors): the
// console's and account's names from the settings, the console's address as
// `address_hint` when it is an IP literal, and the passcode only when
// `includePasscode` and there is one. False when the registration cannot be
// offered.
bool buildPayload(const StoredRegistration &registration, const Settings &settings, bool includePasscode,
	std::string *json);

// Spec 8.2: an IPv4 address in dotted decimal without leading zeros, or an
// IPv6 address in an RFC 4291 text form, without zone, port, brackets or spaces.
bool ipLiteralOk(const std::string &text);
// The canonical base64 (RFC 4648, with padding) of exactly 8 bytes.
bool accountIdCanonical(const std::string &text);

// Spec 3.3: a TV's announcement, or false when the PC ignores the datagram.
struct Announcement
{
	std::string name;
	uint16_t port = 0;
};
bool parseAnnouncement(const std::string &datagram, Announcement *out);

} // namespace orbislink::transfer
