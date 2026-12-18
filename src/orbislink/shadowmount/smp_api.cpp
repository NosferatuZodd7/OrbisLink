// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/shadowmount/smp_api.h"

#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"
#include "orbislink/saves/save_vault.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace orbislink::smp {

namespace {

constexpr size_t kMaxGames = 10000;

bool startsWith(const std::string &text, const char *prefix) { return text.rfind(prefix, 0) == 0; }

bool on(const std::string &value)
{
	const std::string v = toLower(value);
	return v == "1" || v == "on" || v == "true" || v == "yes";
}

bool hasStatus(const Json &reply) { return reply.isObject() && reply["status"].isNumber(); }

} // namespace

bool isImageName(const std::string &name)
{
	const std::string lower = toLower(name);
	for(const char *extension : kImageExtensions)
	{
		const std::string ext(extension);
		if(lower.size() > ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0)
			return true;
	}
	return false;
}

UploadRefusal uploadRefusal(const Destination &destination, const std::string &name, int64_t size)
{
	// The queue's staging suffix (library/console_library.cpp, imageStagingPath).
	const size_t staged = isImageName(name) ? std::string(".orbislink-part").size() : 0;
	if(name.size() + staged > 255)
		return UploadRefusal::NameTooLong;
	if(destination.filesystem == "msdosfs" && size > (int64_t(4) << 30) - 1)
		return UploadRefusal::TooLargeForFat32;
	return UploadRefusal::None;
}

bool portRefused(uint16_t port)
{
	static const uint16_t kRefused[] = {
		9020, 9021, 9025, 9026, 9090, 50000, // payload loaders (9090: the PS4's, and PS5 package installers)
		9028, 9030,                          // etaHEN's and nexHEN's command IPC
		2323, 2159,                          // shell and debugger servers
		3232, 9081,                          // kernel logs
		1337, 2121,                          // FTP servers
		8080, 8000, 12800,                   // web server (starts ELFs), RPC, package installers
	};
	// Below 1024: well-known services (FTP on 21 among them), never ShadowMountPlus's.
	return port < 1024 || std::find(std::begin(kRefused), std::end(kRefused), port) != std::end(kRefused);
}

ApiConfig readApiConfig(std::string &ini)
{
	ApiConfig config;
	{
		std::istringstream lines(ini);
		std::string line, section;
		while(std::getline(lines, line))
		{
			line = trim(line);
			if(line.empty() || line[0] == ';' || line[0] == '#')
				continue;
			if(line.front() == '[' && line.back() == ']')
			{
				section = toLower(trim(line.substr(1, line.size() - 2)));
				continue;
			}
			const size_t equals = line.find('=');
			if(equals == std::string::npos)
				continue;
			std::string key = toLower(trim(line.substr(0, equals)));
			// 1.7beta1's flat names, outside any section.
			if(section.empty() && startsWith(key, "api_"))
				key = key.substr(4);
			else if(section != "api")
				continue;
			std::string value = trim(line.substr(equals + 1));
			if(value.size() >= 2 && value.front() == '"' && value.back() == '"')
				value = value.substr(1, value.size() - 2);
			if(key == "enabled")
				config.enabled = on(value);
			else if(key == "bind_address")
				config.bindAddress = value.substr(0, 64);
			else if(key == "port")
			{
				const int port = std::atoi(value.c_str());
				config.port = port > 0 && port < 65536 ? static_cast<uint16_t>(port) : 0;
				config.portSet = true;
			}
		}
	}
	std::fill(ini.begin(), ini.end(), '\0');
	ini.clear();
	return config;
}

bool Version::has(const std::string &capability) const
{
	return std::find(capabilities.begin(), capabilities.end(), capability) != capabilities.end();
}

bool parseVersion(const Json &reply, Version *version)
{
	if(!hasStatus(reply) || reply["status"].toInt() != 0 || !reply["api_version"].isNumber())
		return false;
	Version out;
	out.apiVersion = static_cast<int>(reply["api_version"].toInt());
	out.version = shortText(reply["shadowmount_version"].toString());
	for(const Json &item : reply["capabilities"].items())
		if(item.isString() && out.capabilities.size() < 256)
			out.capabilities.push_back(item.toString());
	*version = out;
	return true;
}

std::vector<Game> parseGames(const Json &reply)
{
	std::vector<Game> games;
	if(!hasStatus(reply))
		return games;
	for(const Json &item : reply["games"].items())
	{
		if(games.size() >= kMaxGames)
			break;
		Game game;
		game.titleId = item["title_id"].toString();
		if(!SaveVault::validTitleId(game.titleId))
			continue; // nothing could be asked about it
		game.name = shortText(item["title_name"].toString());
		game.version = shortText(item["version"].toString());
		game.platform = shortText(item["platform"].toString());
		game.sourceType = shortText(item["source_type"].toString());
		game.path = shortText(item["path"].toString());
		game.mounted = item["mounted"].toBool();
		game.installedPkg = item["installed_pkg"].toBool() || game.sourceType == "pkg";
		game.canUninstall = item["can_uninstall"].isBool() && item["can_uninstall"].toBool();
		game.canManageSource = item["can_manage_source"].isBool() && item["can_manage_source"].toBool();
		game.flagsSent = item.contains("can_uninstall") || item.contains("can_manage_source");
		games.push_back(game);
	}
	return games;
}

std::vector<Destination> parseDestinations(const Json &storage)
{
	std::vector<Destination> destinations;
	if(!hasStatus(storage))
		return destinations;
	for(const Json &item : storage["destinations"].items())
	{
		Destination destination;
		destination.path = item["path"].toString();
		// Markup or control characters have no place in a drive's path: such a
		// path is not offered (a window that read markup would fetch from it).
		const bool odd = std::any_of(destination.path.begin(), destination.path.end(),
			[](char c) { return c == '<' || c == '>' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
		if(odd || item["remote"].toBool() || destination.path.size() > 1024
			|| destination.path.find("..") != std::string::npos
			|| !(startsWith(destination.path, "/data/") || startsWith(destination.path, "/mnt/usb")
				|| startsWith(destination.path, "/mnt/ext")))
			continue;
		destination.filesystem = shortText(item["filesystem"].toString());
		destination.availableBytes = item["available_bytes"].isNumber() ? item["available_bytes"].toInt() : -1;
		destination.readOnly = item["read_only"].toBool();
		destinations.push_back(destination);
	}
	return destinations;
}

Settings parseSettings(const Json &reply)
{
	Settings settings;
	if(!hasStatus(reply))
		return settings;
	settings.apiEnabled = reply["api_enabled"].toBool();
	settings.lanAccess = reply["allow_lan_access"].toBool();
	settings.autoRemove = reply["auto_remove_missing_games"].toBool();
	settings.autoRemoveDelaySeconds = reply["auto_remove_missing_delay_seconds"].toInt();
	for(const Json &path : reply["scan_paths"].items())
		if(path.isString() && settings.scanPaths.size() < 64)
			settings.scanPaths.push_back(shortText(path.toString()));
	return settings;
}

bool parseJob(const Json &reply, Job *job)
{
	if(!hasStatus(reply) || !reply["state"].isString())
		return false;
	Job out;
	out.id = reply["job_id"].toInt();
	out.operation = shortText(reply["operation"].toString());
	out.state = shortText(reply["state"].toString());
	out.titleId = reply["title_id"].toString();
	out.titleName = shortText(reply["title_name"].toString());
	out.destination = shortText(reply["destination"].toString());
	out.active = reply["active"].toBool();
	out.cancellable = reply["cancellable"].toBool();
	out.percent = std::clamp(reply["progress_percent"].toDouble(), 0.0, 100.0);
	out.processedBytes = reply["processed_bytes"].toInt();
	out.totalBytes = reply["total_bytes"].toInt();
	out.resultStatus = static_cast<int>(reply["result_status"].toInt());
	out.resultError = shortText(reply["result_error"].toString());
	out.resultReason = shortText(reply["result_error_reason"].toString());
	*job = out;
	return true;
}

std::vector<std::string> parseImagePaths(const Json &reply)
{
	std::vector<std::string> paths;
	if(!hasStatus(reply))
		return paths;
	for(const Json &item : reply["images"].items())
		if(item["path"].isString() && paths.size() < 4096)
			paths.push_back(item["path"].toString());
	return paths;
}

bool jobFinished(const std::string &state)
{
	return state == "completed" || state == "failed" || state == "cancelled" || state == "idle";
}

bool jobDeleting(const std::string &state) { return state == "finalizing" || state == "deleting"; }

std::string whyNot(const Version &version, const Game &game, Action action, bool jobRunning, bool haveDestinations)
{
	if(version.apiVersion != 1)
		return QT_TRANSLATE_NOOP("Messages", "this app does not know its API version");
	switch(action)
	{
	case Action::Mount:
	case Action::Unmount:
		if(!version.has(action == Action::Mount ? "mount_game" : "unmount_game"))
			return QT_TRANSLATE_NOOP("Messages", "this version of ShadowMountPlus does not offer it");
		if(game.installedPkg)
			return QT_TRANSLATE_NOOP("Messages", "it's an installed package");
		return {};
	case Action::Uninstall:
		if(!version.has("uninstall_game"))
			return QT_TRANSLATE_NOOP("Messages", "this version of ShadowMountPlus does not offer it");
		if(!game.flagsSent)
			return QT_TRANSLATE_NOOP("Messages",
				"this version of ShadowMountPlus does not say whether it is allowed (1.7 does)");
		if(!game.canUninstall)
			return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus does not allow it for this game");
		if(jobRunning)
			return QT_TRANSLATE_NOOP("Messages", "wait for the move under way to finish");
		return {};
	case Action::Move:
		if(!version.has("move_game_source") || !version.has("storage_job_status"))
			return QT_TRANSLATE_NOOP("Messages", "this version of ShadowMountPlus does not offer it");
		if(game.installedPkg)
			return QT_TRANSLATE_NOOP("Messages", "installed as a package: only folders and images can be moved");
		if(!game.flagsSent)
			return QT_TRANSLATE_NOOP("Messages",
				"this version of ShadowMountPlus does not say whether it is allowed (1.7 does)");
		if(!game.canManageSource)
			return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus does not allow it for this game");
		if(jobRunning)
			return QT_TRANSLATE_NOOP("Messages", "wait for the move under way to finish");
		if(!haveDestinations)
			return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus lists no drive to move it to");
		return {};
	}
	return {};
}

std::string titleBody(const std::string &titleId)
{
	return SaveVault::validTitleId(titleId) ? "{\"title_id\":\"" + titleId + "\"}" : std::string();
}

std::string moveBody(const std::string &titleId, const std::string &destination)
{
	if(!SaveVault::validTitleId(titleId) || destination.empty() || destination.size() > 1024
		|| destination.find("..") != std::string::npos
		|| !(startsWith(destination, "/data/") || startsWith(destination, "/mnt/usb") || startsWith(destination, "/mnt/ext")))
		return {};
	return "{\"title_id\":\"" + titleId + "\",\"destination_dir\":\"" + Json::escape(destination) + "\"}";
}

std::string jobBody(int64_t id) { return id > 0 ? "{\"job_id\":" + std::to_string(id) + "}" : "{}"; }

std::string scanBody() { return "{\"reset_attempts\":true}"; }

std::string refusalText(long httpStatus, const std::string &reason)
{
	if(reason == "game_active")
		return QT_TRANSLATE_NOOP("Messages", "A game is running: close it fully (not just go to the home screen) and try again.");
	if(reason == "storage_busy")
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus is busy moving or copying something else: wait for it to finish.");
	if(reason == "rest_mode")
		return QT_TRANSLATE_NOOP("Messages", "The console is going into rest mode: wake it and try again.");
	switch(httpStatus)
	{
	case 403:
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus does not allow this for that game.");
	case 404:
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus no longer has that game or job: refresh the list.");
	case 409:
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus is busy: try again in a moment.");
	case 501:
		return QT_TRANSLATE_NOOP("Messages", "ShadowMountPlus does not support this on that game.");
	case 507:
		return QT_TRANSLATE_NOOP("Messages", "There is not enough free space there.");
	default:
		return {};
	}
}

std::string shortText(const std::string &text)
{
	if(text.size() <= 1024)
		return text;
	size_t cut = 1024;
	while(cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
		--cut;
	return text.substr(0, cut) + "…";
}

} // namespace orbislink::smp
