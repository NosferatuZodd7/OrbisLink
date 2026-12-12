// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/transfer/transfer_payload.h"

#include "orbislink/transfer/strict_json.h"
#include "orbislink/transfer/transfer_crypto.h"
#include "orbislink/transfer/transfer_names.h"
#include "orbislink/transfer/transfer_protocol.h"

#include <algorithm>
#include <cctype>

namespace orbislink::transfer {

namespace {

const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool isHex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

bool allHex(const std::string &text, size_t size)
{
	return text.size() == size && std::all_of(text.begin(), text.end(), isHex);
}

std::string upper(std::string text)
{
	for(char &c : text)
		c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return text;
}

bool fourDigits(const std::string &text)
{
	return text.size() == 4
		&& std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool knownTarget(int target)
{
	return target == 800 || target == 900 || target == 1000 || target == 1000000 || target == 1000100;
}

// Appended in place, so no temporary holds a key. Valid names hold no
// character JSON must escape other than these two.
void putQuoted(std::string &out, const std::string &text)
{
	out += '"';
	for(char c : text)
	{
		if(c == '"' || c == '\\')
			out += '\\';
		out += c;
	}
	out += '"';
}

const ConsoleEntry *consoleFor(const StoredRegistration &registration, const Settings &settings)
{
	for(const ConsoleEntry &console : settings.consoles)
		if(!console.hostId.empty() && upper(console.hostId) == upper(registration.hostId))
			return &console;
	return nullptr;
}

const SavedAccount *accountFor(const StoredRegistration &registration, const Settings &settings)
{
	for(const SavedAccount &account : settings.accounts)
		if(account.accountId == registration.accountId)
			return &account;
	return nullptr;
}

bool ipv4Ok(const std::string &text)
{
	int parts = 0;
	size_t at = 0;
	while(true)
	{
		size_t end = text.find('.', at);
		const std::string part = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
		if(part.empty() || part.size() > 3 || (part.size() > 1 && part[0] == '0')
			|| !std::all_of(part.begin(), part.end(), [](char c) { return c >= '0' && c <= '9'; })
			|| std::stoi(part) > 255)
			return false;
		++parts;
		if(end == std::string::npos)
			break;
		at = end + 1;
	}
	return parts == 4;
}

// The number of 1..4-hex-digit groups between colons, or -1.
int groups(const std::string &text)
{
	if(text.empty())
		return 0;
	int count = 0;
	size_t at = 0;
	while(true)
	{
		const size_t end = text.find(':', at);
		const std::string group = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
		if(group.empty() || group.size() > 4 || !std::all_of(group.begin(), group.end(), isHex))
			return -1;
		++count;
		if(end == std::string::npos)
			return count;
		at = end + 1;
	}
}

bool ipv6Ok(std::string text)
{
	if(text.find(':') == std::string::npos)
		return false;
	if(text.find('.') != std::string::npos)
	{
		// An embedded IPv4 address stands for the last two groups.
		const size_t colon = text.rfind(':');
		if(!ipv4Ok(text.substr(colon + 1)))
			return false;
		text = text.substr(0, colon + 1) + "0:0";
	}
	const size_t gap = text.find("::");
	if(gap == std::string::npos)
		return groups(text) == 8;
	if(text.find("::", gap + 1) != std::string::npos)
		return false;
	const int left = groups(text.substr(0, gap));
	const int right = groups(text.substr(gap + 2));
	return left >= 0 && right >= 0 && left + right <= 7;
}

int base64Value(char c)
{
	const char *at = std::char_traits<char>::find(kBase64, 64, c);
	return at ? static_cast<int>(at - kBase64) : -1;
}

} // namespace

bool accountIdCanonical(const std::string &text)
{
	if(text.size() != 12 || text[11] != '=' || text[10] == '=')
		return false;
	uint32_t bits = 0;
	for(size_t i = 0; i < 11; ++i)
	{
		const int v = base64Value(text[i]);
		if(v < 0)
			return false;
		if(i == 10)
			bits = static_cast<uint32_t>(v);
	}
	// 8 bytes leave the last character's two low bits unused: they must be 0.
	return (bits & 0x3) == 0;
}

bool ipLiteralOk(const std::string &text)
{
	if(text.empty() || text.find_first_of(" \t\r\n%[]") != std::string::npos)
		return false;
	return text.find(':') != std::string::npos ? ipv6Ok(text) : ipv4Ok(text);
}

bool canOffer(const StoredRegistration &registration)
{
	return accountIdCanonical(registration.accountId) && !registration.registKey.empty()
		&& registration.registKey.size() <= 16 && registration.registKey.find('\0') == std::string::npos
		&& allHex(registration.rpKeyHex, 32) && allHex(registration.hostId, 12) && knownTarget(registration.target);
}

std::string passcodeFor(const StoredRegistration &registration, const Settings &settings)
{
	const ConsoleEntry *console = consoleFor(registration, settings);
	if(console && fourDigits(console->remotePlayPin))
		return console->remotePlayPin;
	const SavedAccount *account = accountFor(registration, settings);
	if(account && fourDigits(account->remotePlayPin))
		return account->remotePlayPin;
	return std::string();
}

bool buildPayload(const StoredRegistration &registration, const Settings &settings, bool includePasscode,
	std::string *json)
{
	if(!canOffer(registration))
		return false;
	static const char hexDigits[] = "0123456789abcdef";
	const SavedAccount *account = accountFor(registration, settings);
	const ConsoleEntry *console = consoleFor(registration, settings);
	const bool ps5 = registration.target >= 1000000;

	// Built piece by piece in one buffer that never grows (the JSON text stays
	// far below the 2048-byte padded size), so no copy of the keys is left behind.
	std::string out;
	out.reserve(kPaddedPayloadSize);
	out += "{\"v\":1,\"console\":{\"name\":";
	putQuoted(out, payloadConsoleName(registration.nickname));
	out += ",\"host_id\":";
	putQuoted(out, upper(registration.hostId));
	out += ",\"ps5\":";
	out += ps5 ? "true" : "false";
	out += ",\"target\":";
	out += std::to_string(registration.target);
	out += ",\"regist_key\":\"";
	for(size_t i = 0; i < 16; ++i)
	{
		const unsigned char byte = i < registration.registKey.size()
			? static_cast<unsigned char>(registration.registKey[i]) : 0;
		out += hexDigits[byte >> 4];
		out += hexDigits[byte & 0x0F];
	}
	out += "\",\"rp_key\":\"";
	for(char c : registration.rpKeyHex)
		out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	out += "\",\"rp_key_type\":";
	out += std::to_string(registration.rpKeyType);
	out += "},\"account\":{\"name\":";
	putQuoted(out, payloadAccountName(account ? account->label : std::string()));
	out += ",\"id\":";
	putQuoted(out, registration.accountId);
	out += "}";
	if(console && ipLiteralOk(console->address))
	{
		out += ",\"address_hint\":";
		putQuoted(out, console->address);
	}
	if(includePasscode)
	{
		std::string passcode = passcodeFor(registration, settings);
		if(!passcode.empty())
		{
			out += ",\"passcode\":";
			putQuoted(out, passcode);
		}
		wipe(passcode);
	}
	out += "}";
	if(out.size() > kPaddedPayloadSize)
	{
		wipe(out);
		return false;
	}
	wipe(*json);
	json->swap(out);
	return true;
}

bool parseAnnouncement(const std::string &datagram, Announcement *out)
{
	StrictJson doc;
	if(datagram.size() > 256 || !parseStrictJson(datagram, &doc) || doc.type != StrictJson::Type::Object)
		return false;
	const StrictJson *oltr = doc.member("oltr");
	const StrictJson *name = doc.member("name");
	const StrictJson *port = doc.member("port");
	auto integer = [](const StrictJson *v) {
		return v && v->type == StrictJson::Type::Number && v->isInteger && v->fits;
	};
	if(!integer(oltr) || oltr->integer != 1 || !name || name->type != StrictJson::Type::String
		|| !deviceNameOk(name->text) || !integer(port) || port->integer < 1 || port->integer > 65535)
		return false;
	out->name = name->text;
	out->port = static_cast<uint16_t>(port->integer);
	return true;
}

} // namespace orbislink::transfer
