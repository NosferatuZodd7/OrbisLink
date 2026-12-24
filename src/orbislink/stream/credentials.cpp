// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/stream/credentials.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/settings/settings_store.h"

#include <chiaki/base64.h>
#include <chiaki/common.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace orbislink {

namespace {

const char kHexDigits[] = "0123456789ABCDEF";

int hexValue(char c)
{
	if(c >= '0' && c <= '9') return c - '0';
	if(c >= 'a' && c <= 'f') return c - 'a' + 10;
	if(c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

} // namespace

std::string bytesToHex(const unsigned char *data, size_t size)
{
	std::string out;
	out.reserve(size * 2);
	for(size_t i = 0; i < size; ++i)
	{
		out.push_back(kHexDigits[(data[i] >> 4) & 0xF]);
		out.push_back(kHexDigits[data[i] & 0xF]);
	}
	return out;
}

bool hexToBytes(const std::string &hex, unsigned char *out, size_t size)
{
	if(hex.size() != size * 2)
		return false;
	for(size_t i = 0; i < size; ++i)
	{
		const int hi = hexValue(hex[i * 2]);
		const int lo = hexValue(hex[i * 2 + 1]);
		if(hi < 0 || lo < 0)
			return false;
		out[i] = static_cast<unsigned char>((hi << 4) | lo);
	}
	return true;
}

bool decodeAccountId(const std::string &base64, unsigned char out[8], std::string *error)
{
	const std::string trimmed = trim(base64);
	if(trimmed.empty())
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The PSN Account ID is missing.");
		return false;
	}
	size_t size = 8;
	const ChiakiErrorCode result =
		chiaki_base64_decode(trimmed.c_str(), trimmed.size(), out, &size);
	if(result != CHIAKI_ERR_SUCCESS || size != 8)
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The Account ID is not valid: it must be the base64 "
				"value, 8 bytes long (for example \"AbCdEfGhIjK=\").");
		return false;
	}
	return true;
}

CredentialStore::CredentialStore(std::string path) : path_(std::move(path)) {}

std::string CredentialStore::defaultPath()
{
	const std::string directory = SettingsStore::defaultDirectory();
	const std::string path = joinPath(directory, "registered-consoles.json");
	// Older versions used a Portuguese file name; carry it over once.
	const std::string legacy = joinPath(directory, "consolas-registadas.json");
	std::error_code ignored;
	if(!fileExists(path) && fileExists(legacy))
		std::filesystem::rename(std::filesystem::u8path(legacy), std::filesystem::u8path(path), ignored);
	return path;
}

std::vector<StreamCredentials> CredentialStore::all() const
{
	std::vector<StreamCredentials> out;
	std::ifstream file(std::filesystem::u8path(path_), std::ios::binary);
	if(!file)
		return out;
	std::ostringstream buffer;
	buffer << file.rdbuf();

	std::string err;
	const Json root = Json::parse(buffer.str(), &err);
	if(!root.isArray())
	{
		if(!err.empty())
			logWarning("Unreadable Remote Play credentials: " + err);
		return out;
	}

	for(const Json &entry : root.items())
	{
		StreamCredentials credentials;
		credentials.nickname = entry["nickname"].toString();
		credentials.hostId = entry["host_id"].toString();
		credentials.accountId = entry["account_id"].toString();
		credentials.registKey = entry["regist_key"].toString();
		credentials.rpKeyHex = entry["rp_key"].toString();
		credentials.rpKeyType = static_cast<uint32_t>(entry["rp_key_type"].toInt());
		credentials.target = static_cast<int>(entry["target"].toInt());
		// The target already says whether it is a PS5; the stored "ps5" may
		// come from a version that always saved it as false after registration.
		credentials.ps5 = entry["ps5"].toBool()
			|| chiaki_target_is_ps5(static_cast<ChiakiTarget>(credentials.target));
		credentials.valid = !credentials.registKey.empty() && !credentials.rpKeyHex.empty();
		if(credentials.valid)
			out.push_back(credentials);
	}
	return out;
}

StreamCredentials CredentialStore::load(const std::string &hostId, const std::string &accountId) const
{
	const std::vector<StreamCredentials> stored = all();
	if(!accountId.empty())
	{
		for(const StreamCredentials &credentials : stored)
			if(iequals(credentials.hostId, hostId) && credentials.accountId == accountId)
				return credentials;
		return {};
	}
	for(const StreamCredentials &credentials : stored)
	{
		if(iequals(credentials.hostId, hostId))
			return credentials;
	}
	// Without a host-id (the console may not have answered discovery) the
	// only registered one is used, if there is exactly one.
	if(hostId.empty() && stored.size() == 1)
		return stored.front();
	return {};
}

std::vector<StreamCredentials> CredentialStore::forHost(const std::string &hostId) const
{
	std::vector<StreamCredentials> out;
	for(const StreamCredentials &credentials : all())
		if(iequals(credentials.hostId, hostId))
			out.push_back(credentials);
	return out;
}

namespace {

bool writeAll(const std::string &path, const std::vector<StreamCredentials> &stored)
{
	Json root = Json::makeArray();
	for(const StreamCredentials &c : stored)
	{
		Json entry = Json::makeObject();
		entry.set("nickname", Json::fromString(c.nickname));
		entry.set("host_id", Json::fromString(c.hostId));
		entry.set("account_id", Json::fromString(c.accountId));
		entry.set("regist_key", Json::fromString(c.registKey));
		entry.set("rp_key", Json::fromString(c.rpKeyHex));
		entry.set("rp_key_type", Json::fromInt(c.rpKeyType));
		entry.set("target", Json::fromInt(c.target));
		entry.set("ps5", Json::fromBool(c.ps5));
		root.push(std::move(entry));
	}

	SettingsStore::ensureDirectory(SettingsStore::defaultDirectory());
	// Through a temporary file: a crash halfway through must not lose
	// every console's registration.
	if(!writeFileReplacing(path, root.dump() + "\n", true))
	{
		logError("Could not save the Remote Play credentials to " + path);
		return false;
	}
	return true;
}

} // namespace

bool CredentialStore::save(const StreamCredentials &credentials)
{
	if(credentials.registKey.empty() || credentials.rpKeyHex.empty())
		return false;

	std::vector<StreamCredentials> stored = all();
	bool replaced = false;
	for(StreamCredentials &existing : stored)
	{
		if(iequals(existing.hostId, credentials.hostId) && existing.accountId == credentials.accountId)
		{
			existing = credentials;
			replaced = true;
			break;
		}
	}
	if(!replaced)
		stored.push_back(credentials);
	return writeAll(path_, stored);
}

bool CredentialStore::adopt(const std::string &hostId, const std::string &accountId)
{
	if(hostId.empty() || accountId.empty())
		return false;
	std::vector<StreamCredentials> stored = all();
	StreamCredentials *orphan = nullptr;
	for(StreamCredentials &existing : stored)
	{
		if(!iequals(existing.hostId, hostId))
			continue;
		if(existing.accountId == accountId)
			return false;
		if(existing.accountId.empty() && !orphan)
			orphan = &existing;
	}
	if(!orphan)
		return false;
	orphan->accountId = accountId;
	return writeAll(path_, stored);
}

bool CredentialStore::forget(const std::string &hostId, const std::string &accountId)
{
	std::vector<StreamCredentials> stored = all();
	const size_t before = stored.size();
	for(size_t i = 0; i < stored.size();)
	{
		if(iequals(stored[i].hostId, hostId) && (accountId.empty() || stored[i].accountId == accountId))
			stored.erase(stored.begin() + static_cast<long>(i));
		else
			++i;
	}
	if(stored.size() == before)
		return false;
	if(stored.empty())
	{
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(path_), ignored);
		return true;
	}
	return writeAll(path_, stored);
}

} // namespace orbislink
