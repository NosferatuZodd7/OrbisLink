// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_credentials.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/settings/settings_store.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace orbislink {

bool NovaDeviceCredential::valid() const
{
	if(address.empty() || deviceId.empty() || deviceSecret.size() != 64)
		return false;
	for(char c : deviceSecret)
		if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return false;
	return true;
}

bool NovaDeviceCredential::isFor(const std::string &id, const std::string &where) const
{
	if(!consoleId.empty() && !id.empty())
		return consoleId == id;
	return address == where;
}

NovaCredentialStore::NovaCredentialStore(std::string path) : path_(std::move(path)) {}

std::string NovaCredentialStore::defaultPath()
{
	return joinPath(SettingsStore::defaultDirectory(), "nova-devices.json");
}

std::vector<NovaDeviceCredential> NovaCredentialStore::all() const
{
	std::vector<NovaDeviceCredential> out;
	std::ifstream file(std::filesystem::u8path(path_), std::ios::binary);
	if(!file)
		return out;
	std::ostringstream buffer;
	buffer << file.rdbuf();
	const Json root = Json::parse(buffer.str());
	if(!root.isArray())
	{
		logWarning("Unreadable NOVA Bridge credentials in " + path_);
		return out;
	}
	for(const Json &entry : root.items())
	{
		NovaDeviceCredential credential;
		credential.consoleId = entry["console_id"].toString();
		credential.address = entry["address"].toString();
		credential.deviceId = entry["device_id"].toString();
		credential.deviceSecret = entry["device_secret"].toString();
		credential.clientName = entry["client_name"].toString();
		for(const Json &scope : entry["granted_scopes"].items())
			credential.grantedScopes.push_back(scope.toString());
		if(credential.valid())
			out.push_back(credential);
	}
	return out;
}

NovaDeviceCredential NovaCredentialStore::load(const std::string &consoleId, const std::string &address) const
{
	const std::vector<NovaDeviceCredential> stored = all();
	// Its own host-id wins over an entry that only shares the address.
	for(const NovaDeviceCredential &credential : stored)
		if(!consoleId.empty() && credential.consoleId == consoleId)
			return credential;
	for(const NovaDeviceCredential &credential : stored)
		if(credential.isFor(consoleId, address))
			return credential;
	return NovaDeviceCredential();
}

bool NovaCredentialStore::save(const NovaDeviceCredential &credential)
{
	if(!credential.valid())
		return false;
	std::vector<NovaDeviceCredential> stored = all();
	stored.erase(std::remove_if(stored.begin(), stored.end(),
					 [&credential](const NovaDeviceCredential &c) {
						 return c.isFor(credential.consoleId, credential.address);
					 }),
		stored.end());
	stored.push_back(credential);
	return write(stored);
}

bool NovaCredentialStore::forget(const std::string &consoleId, const std::string &address)
{
	std::vector<NovaDeviceCredential> stored = all();
	const size_t before = stored.size();
	stored.erase(std::remove_if(stored.begin(), stored.end(),
					 [&](const NovaDeviceCredential &c) { return c.isFor(consoleId, address); }),
		stored.end());
	return stored.size() != before && write(stored);
}

bool NovaCredentialStore::write(const std::vector<NovaDeviceCredential> &credentials) const
{
	Json root = Json::makeArray();
	for(const NovaDeviceCredential &c : credentials)
	{
		Json entry = Json::makeObject();
		entry.set("console_id", Json::fromString(c.consoleId));
		entry.set("address", Json::fromString(c.address));
		entry.set("device_id", Json::fromString(c.deviceId));
		entry.set("device_secret", Json::fromString(c.deviceSecret));
		entry.set("client_name", Json::fromString(c.clientName));
		Json scopes = Json::makeArray();
		for(const std::string &scope : c.grantedScopes)
			scopes.push(Json::fromString(scope));
		entry.set("granted_scopes", scopes);
		root.push(std::move(entry));
	}
	const std::filesystem::path parent = std::filesystem::u8path(path_).parent_path();
	if(!parent.empty())
		SettingsStore::ensureDirectory(parent.u8string());
	if(!writeFileReplacing(path_, root.dump() + "\n", true))
	{
		logError("Could not save the NOVA Bridge credentials to " + path_);
		return false;
	}
	return true;
}

} // namespace orbislink
