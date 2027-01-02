// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/settings/settings_store.h"

#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/ftp/ftp_client.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sys/stat.h>
#include <utility>
#ifdef _WIN32
#	include <direct.h>
#endif

namespace orbislink {

namespace {

// "#RRGGBB", as the colour picker writes it.
bool isThemeColor(const std::string &value)
{
	if(value.size() != 7 || value[0] != '#')
		return false;
	for(size_t i = 1; i < value.size(); ++i)
		if(!std::isxdigit(static_cast<unsigned char>(value[i])))
			return false;
	return true;
}

// Profile names are told apart ignoring case: "Racing" and "racing" in
// the same list would only confuse.
std::string foldedName(const std::string &name)
{
	std::string folded = trim(name);
	std::transform(folded.begin(), folded.end(), folded.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return folded;
}

ControllerProfile *findControllerProfile(Settings &settings, const std::string &name)
{
	const std::string wanted = foldedName(name);
	if(wanted.empty())
		return nullptr;
	for(ControllerProfile &profile : settings.controllerProfiles)
		if(foldedName(profile.name) == wanted)
			return &profile;
	return nullptr;
}

ControllerProfile *activeProfile(Settings &settings)
{
	return findControllerProfile(settings, settings.activeControllerProfile);
}

// What a phone may do and the folders it sees, as they are called in the file.
constexpr std::pair<const char *, std::vector<std::string> Settings::*> kWebLists[] = {
	{ "web_permissions", &Settings::webPermissions }, { "web_shared_folders", &Settings::webSharedFolders } };

} // namespace

const char *transferModeName(TransferMode mode)
{
	return mode == TransferMode::FtpUpload ? "ftp" : mode == TransferMode::ConsoleInstall ? "console" : "direct";
}

TransferMode transferModeFromName(const std::string &name, TransferMode fallback)
{
	if(name == "ftp")
		return TransferMode::FtpUpload;
	if(name == "direct")
		return TransferMode::DirectInstall;
	if(name == "console")
		return TransferMode::ConsoleInstall;
	return fallback;
}

std::vector<StoreSource> Settings::defaultStores()
{
	return {
		{ "prosperostore.net", "https://prosperostore.net/api/v1/", "catalog", true },
		{ "PKG-Zone", "https://api.pkg-zone.com", "hb-store", true },
	};
}

bool Settings::builtInStore(const StoreSource &source)
{
	for(const StoreSource &builtIn : defaultStores())
		if(builtIn.kind == source.kind && toLower(builtIn.url) == toLower(source.url))
			return true;
	return false;
}

std::string Settings::toJson() const
{
	Json root = Json::makeObject();
	root.set("console_name", Json::fromString(consoleName));
	root.set("console_address", Json::fromString(consoleAddress));
	Json items = Json::makeArray();
	for(const ConsoleEntry &console : consoles)
	{
		Json input = Json::makeObject();
		input.set("id", Json::fromString(console.id));
		input.set("name", Json::fromString(console.name));
		input.set("address", Json::fromString(console.address));
		input.set("type", Json::fromString(console.type));
		if(!console.accountId.empty())
			input.set("account_id", Json::fromString(console.accountId));
		if(!console.hostId.empty())
			input.set("host_id", Json::fromString(console.hostId));
		if(console.startMode == "ftp")
			input.set("start_mode", Json::fromString(console.startMode));
		if(!console.remotePlayPin.empty())
			input.set("remote_play_pin", Json::fromString(console.remotePlayPin));
		if(!console.mac.empty())
			input.set("mac", Json::fromString(console.mac));
		if(console.connectsDirectly)
			input.set("connects_directly", Json::fromBool(true));
		if(console.firmware > 0)
			input.set("firmware", Json::fromInt(console.firmware));
		if(!console.provider.empty())
			input.set("provider", Json::fromString(console.provider));
		if(console.novaAgreed)
			input.set("nova_agreed", Json::fromBool(true));
		if(console.novaNotices)
			input.set("nova_notices", Json::fromBool(true));
		if(console.novaNoticesAsked)
			input.set("nova_notices_asked", Json::fromBool(true));
		if(console.novaDiskSpace)
			input.set("nova_disk_space", Json::fromBool(*console.novaDiskSpace));
		if(console.novaDiskSpaceRuns)
			input.set("nova_disk_space_runs", Json::fromBool(true));
		if(console.novaNoToolbox)
			input.set("nova_no_toolbox", Json::fromBool(true));
		if(console.ftpPort != 0)
			input.set("ftp_port", Json::fromInt(console.ftpPort));
		if(console.installerPort != 0)
			input.set("installer_port", Json::fromInt(console.installerPort));
		if(console.ftpMaxConnections != 0)
			input.set("ftp_max_connections", Json::fromInt(console.ftpMaxConnections));
		items.push(input);
	}
	root.set("consoles", items);
	root.set("ftp_port", Json::fromInt(ftpPort));
	root.set("ftp_port_ps5", Json::fromInt(ftpPortPs5));
	root.set("klog_port", Json::fromInt(klogPort));
	root.set("installer_port", Json::fromInt(installerPort));
	root.set("default_mode", Json::fromString(transferModeName(defaultMode)));
	root.set("ftp_upload_directory", Json::fromString(ftpUploadDirectory));
	Json pinned = Json::makeArray();
	for(const std::string &folder : ftpPinnedFolders)
		pinned.push(Json::fromString(folder));
	root.set("ftp_pinned_folders", pinned);
	Json pinnedPs5 = Json::makeArray();
	for(const std::string &folder : ftpPinnedFoldersPs5)
		pinnedPs5.push(Json::fromString(folder));
	root.set("ftp_pinned_folders_ps5", pinnedPs5);
	root.set("check_already_installed", Json::fromBool(checkAlreadyInstalled));
	root.set("install_after_upload", Json::fromBool(installAfterUpload));
	root.set("delete_from_console_after_install", Json::fromBool(deleteFromConsoleAfterInstall));
	root.set("http_port", Json::fromInt(httpPort));
	root.set("http_bind_address", Json::fromString(httpBindAddress));
	root.set("restrict_to_console_ip", Json::fromBool(restrictToConsoleIp));
	root.set("web_remote_enabled", Json::fromBool(webRemoteEnabled));
	root.set("web_remote_port", Json::fromInt(webRemotePort));
	root.set("web_incoming_directory", Json::fromString(webIncomingDirectory));
	root.set("web_max_upload_mib", Json::fromInt(webMaxUploadMiB));
	for(const auto &[key, member] : kWebLists)
	{
		Json values = Json::makeArray();
		for(const std::string &value : this->*member)
			values.push(Json::fromString(value));
		root.set(key, values);
	}
	root.set("ftp_max_connections", Json::fromInt(ftpMaxConnections));
	root.set("ftp_advanced_mode", Json::fromBool(ftpAdvancedMode));
	root.set("stream_resolution", Json::fromInt(streamResolution));
	root.set("stream_fps", Json::fromInt(streamFps));
	root.set("stream_bitrate_kbps", Json::fromInt(streamBitrateKbps));
	root.set("stream_hardware_decode", Json::fromBool(streamHardwareDecode));
	root.set("stream_fullscreen_on_connect", Json::fromBool(streamFullscreenOnConnect));
	root.set("stream_aspect", Json::fromString(streamAspect));
	root.set("stream_layout", Json::fromString(streamLayout));
	root.set("stream_rumble", Json::fromBool(streamRumble));
	root.set("stream_trigger_effects", Json::fromBool(streamTriggerEffects));
	root.set("stream_haptics", Json::fromBool(streamHaptics));
	root.set("stream_touchpad_from_mouse", Json::fromBool(streamTouchpadFromMouse));
	root.set("stream_captures_folder", Json::fromString(streamCapturesFolder));
	root.set("pc_name", Json::fromString(pcName));
	root.set("stream_account_id", Json::fromString(streamAccountId));
	Json savedAccounts = Json::makeArray();
	for(const SavedAccount &account : accounts)
	{
		Json input = Json::makeObject();
		input.set("label", Json::fromString(account.label));
		input.set("account_id", Json::fromString(account.accountId));
		input.set("remote_play_pin", Json::fromString(account.remotePlayPin));
		savedAccounts.push(std::move(input));
	}
	root.set("accounts", savedAccounts);
	Json keys = Json::makeObject();
	for(const auto &pair : keyboardBindings)
		keys.set(pair.first, Json::fromInt(pair.second));
	root.set("keyboard_bindings", keys);
	Json pad = Json::makeObject();
	for(const auto &pair : padBindings)
		pad.set(pair.first, Json::fromString(pair.second));
	root.set("pad_bindings", pad);
	Json profiles = Json::makeArray();
	for(const ControllerProfile &profile : controllerProfiles)
	{
		Json item = Json::makeObject();
		item.set("name", Json::fromString(profile.name));
		Json profilePad = Json::makeObject();
		for(const auto &pair : profile.padBindings)
			profilePad.set(pair.first, Json::fromString(pair.second));
		item.set("pad_bindings", profilePad);
		// Present only when the profile carries the keyboard.
		if(profile.withKeyboard)
		{
			Json profileKeys = Json::makeObject();
			for(const auto &pair : profile.keyboardBindings)
				profileKeys.set(pair.first, Json::fromInt(pair.second));
			item.set("keyboard_bindings", profileKeys);
		}
		profiles.push(std::move(item));
	}
	root.set("controller_profiles", profiles);
	root.set("controller_profile_active", Json::fromString(activeControllerProfile));
	root.set("theme", Json::fromString(theme));
	Json colors = Json::makeObject();
	for(const auto &pair : themeColors)
		colors.set(pair.first, Json::fromString(pair.second));
	root.set("theme_colors", colors);
	Json presets = Json::makeArray();
	for(const ThemePreset &preset : themePresets)
	{
		Json item = Json::makeObject();
		item.set("name", Json::fromString(preset.name));
		item.set("theme", Json::fromString(preset.theme));
		Json presetColors = Json::makeObject();
		for(const auto &pair : preset.colors)
			presetColors.set(pair.first, Json::fromString(pair.second));
		item.set("colors", presetColors);
		presets.push(std::move(item));
	}
	root.set("theme_presets", presets);
	root.set("theme_active_preset", Json::fromString(activePreset));
	Json lastColors = Json::makeObject();
	for(const auto &pair : lastCustomColors)
		lastColors.set(pair.first, Json::fromString(pair.second));
	root.set("theme_last_custom", lastColors);
	root.set("theme_last_custom_base", Json::fromString(lastCustomTheme));
	root.set("background_image", Json::fromString(backgroundImage));
	root.set("background_blur", Json::fromInt(backgroundBlur));
	root.set("background_palette", Json::fromBool(backgroundPalette));
	Json tones = Json::makeObject();
	for(const auto &pair : backgroundTones)
		tones.set(pair.first, Json::fromString(pair.second));
	root.set("background_tones", tones);
	root.set("background_motion", Json::fromBool(backgroundMotion));
	root.set("sound_light", Json::fromBool(soundLight));
	root.set("background_animation", Json::fromString(backgroundAnimation));
	Json drawn = Json::makeObject();
	drawn.set("shown", Json::fromBool(scene.shown));
	drawn.set("sparks", Json::fromInt(scene.sparks));
	drawn.set("glow", Json::fromInt(scene.glow));
	drawn.set("speed", Json::fromInt(scene.speed));
	drawn.set("light", Json::fromBool(scene.light));
	drawn.set("theme", Json::fromString(scene.theme));
	root.set("theme_scene", drawn);
	root.set("language", Json::fromString(language));
	root.set("debug_logging", Json::fromBool(debugLogging));
	root.set("check_for_updates", Json::fromBool(checkForUpdates));
	root.set("show_sibling_tip", Json::fromBool(showSiblingTip));
	root.set("show_technical_details", Json::fromBool(showTechnicalDetails));
	root.set("first_run_done", Json::fromBool(firstRunDone));
	if(!shadowMountMoves.empty())
	{
		Json moves = Json::makeObject();
		for(const auto &console : shadowMountMoves)
		{
			Json move = Json::makeObject();
			for(const auto &pair : console.second)
				move.set(pair.first, Json::fromString(pair.second));
			moves.set(console.first, move);
		}
		root.set("shadowmount_moves", moves);
	}
	root.set("games_folder", Json::fromString(gamesFolder));
	root.set("convert_output_folder", Json::fromString(convertOutputFolder));
	if(!packwrightPath.empty())
		root.set("packwright_path", Json::fromString(packwrightPath));
	root.set("own_converter_first", Json::fromBool(ownConverterFirst));
	root.set("keep_converted_packages", Json::fromBool(keepConvertedPackages));
	root.set("auto_save_backup", Json::fromBool(autoSaveBackup));
	root.set("install_storage", Json::fromString(installStorage));
	root.set("save_vault_folder", Json::fromString(saveVaultFolder));
	root.set("save_helper_file", Json::fromString(saveHelperFile));
	root.set("nexhen_file", Json::fromString(nexHenFile));
	Json agreed = Json::makeObject();
	for(const auto &pair : payloadFetchAgreed)
		agreed.set(pair.first, Json::fromString(pair.second));
	root.set("payload_fetch_agreed_tag", agreed);
	Json autoUpdate = Json::makeObject();
	for(const auto &pair : payloadAutoUpdate)
		autoUpdate.set(pair.first, Json::fromBool(pair.second));
	root.set("payload_auto_update", autoUpdate);
	Json pins = Json::makeObject();
	for(const auto &tool : payloadPins)
	{
		Json tags = Json::makeObject();
		for(const auto &pair : tool.second)
			tags.set(pair.first, Json::fromString(pair.second));
		pins.set(tool.first, tags);
	}
	root.set("payload_pins", pins);
	Json places = Json::makeArray();
	for(const LibraryLocation &place : libraryLocations)
	{
		Json item = Json::makeObject();
		item.set("id", Json::fromString(place.id));
		item.set("name", Json::fromString(place.name));
		item.set("path", Json::fromString(place.path));
		item.set("where", Json::fromString(place.where));
		item.set("favorite", Json::fromBool(place.favorite));
		item.set("in_search", Json::fromBool(place.inSearch));
		places.push(std::move(item));
	}
	root.set("library_locations", places);
	root.set("library_locations_seeded", Json::fromBool(libraryLocationsSeeded));
	root.set("transfer_notice_seen", Json::fromBool(transferNoticeSeen));
	root.set("library_only_games", Json::fromBool(libraryOnlyGames));
	root.set("overlay_opacity", Json::fromDouble(overlayOpacity));
	root.set("console_copy_folder", Json::fromString(consoleCopyFolder));
	root.set("store_catalog_address", Json::fromString(storeCatalogAddress));
	root.set("store_local_folder", Json::fromString(storeLocalFolder));
	Json storeItems = Json::makeArray();
	for(const StoreSource &source : stores)
	{
		Json item = Json::makeObject();
		item.set("name", Json::fromString(source.name));
		item.set("url", Json::fromString(source.url));
		item.set("kind", Json::fromString(source.kind));
		item.set("enabled", Json::fromBool(source.enabled));
		storeItems.push(std::move(item));
	}
	root.set("stores", storeItems);
	Json links = Json::makeObject();
	for(const auto &pair : saveAccountLinks)
		links.set(pair.first, Json::fromString(pair.second));
	root.set("save_account_links", links);
	root.set("update_repository", Json::fromString(updateRepository));
	root.set("update_repository_default", Json::fromString(ORBISLINK_REPOSITORY_STRING));
	root.set("update_channel", Json::fromString(updateChannel));
	root.set("stable_update_told", Json::fromString(stableUpdateTold));
	root.set("stable_channel_defaulted", Json::fromBool(true));
	return root.dump();
}

Settings Settings::fromJson(const std::string &text, bool *ok)
{
	Settings settings;
	std::string error;
	const Json root = Json::parse(text, &error);
	if(!root.isObject())
	{
		if(ok)
			*ok = false;
		return settings;
	}

	settings.consoleName = root["console_name"].toString(settings.consoleName);
	settings.consoleAddress = root["console_address"].toString(settings.consoleAddress);
	if(root["consoles"].isArray())
	{
		for(const Json &input : root["consoles"].items())
		{
			if(!input.isObject())
				continue;
			std::string kind = input["type"].toString();
			if(kind != "ps4" && kind != "ps5")
				kind.clear();
			ConsoleEntry entry;
			entry.id = input["id"].toString();
			entry.name = input["name"].toString();
			entry.address = input["address"].toString();
			entry.type = kind;
			entry.accountId = input["account_id"].toString();
			entry.hostId = input["host_id"].toString();
			entry.startMode = input["start_mode"].toString() == "ftp" ? "ftp" : "";
			entry.remotePlayPin = input["remote_play_pin"].toString();
			entry.mac = input["mac"].toString();
			entry.connectsDirectly = input["connects_directly"].toLooseBool(false);
			const int64_t firmware = input["firmware"].toInt(0);
			entry.firmware = firmware > 0 && firmware <= 0xFFFF ? static_cast<int>(firmware) : 0;
			// An id is lowercase letters; anything else (or "auto") is Automatic.
			const std::string chosen = input["provider"].toString();
			if(!chosen.empty() && chosen != "auto" && chosen.size() <= 32
				&& std::all_of(chosen.begin(), chosen.end(), [](char c) { return c >= 'a' && c <= 'z'; }))
				entry.provider = chosen;
			entry.novaAgreed = input["nova_agreed"].toBool(false);
			entry.novaNotices = input["nova_notices"].toBool(false);
			entry.novaNoticesAsked = input["nova_notices_asked"].toBool(false);
			if(input["nova_disk_space"].type() == Json::Type::Bool)
				entry.novaDiskSpace = input["nova_disk_space"].toBool(false);
			entry.novaDiskSpaceRuns = input["nova_disk_space_runs"].toBool(false);
			entry.novaNoToolbox = input["nova_no_toolbox"].toBool(false);
			const auto port = [&input](const char *key) {
				const int64_t value = input[key].toInt(0);
				return static_cast<uint16_t>(value > 0 && value <= 0xFFFF ? value : 0);
			};
			entry.ftpPort = port("ftp_port");
			entry.installerPort = port("installer_port");
			if(const int64_t most = input["ftp_max_connections"].toInt(0); most > 0)
				entry.ftpMaxConnections = static_cast<int>(std::min<int64_t>(most, FtpClient::kMostAtOnce));
			settings.consoles.push_back(entry);
		}
	}
	normaliseConsoles(settings);
	settings.ftpPort = static_cast<uint16_t>(root["ftp_port"].toInt(settings.ftpPort));
	settings.ftpPortPs5 = static_cast<uint16_t>(root["ftp_port_ps5"].toInt(settings.ftpPortPs5));
	settings.klogPort = static_cast<uint16_t>(root["klog_port"].toInt(settings.klogPort));
	settings.installerPort = static_cast<uint16_t>(root["installer_port"].toInt(settings.installerPort));
	settings.defaultMode = transferModeFromName(root["default_mode"].toString(), settings.defaultMode);
	settings.ftpUploadDirectory = root["ftp_upload_directory"].toString(settings.ftpUploadDirectory);
	// Missing: the defaults. Present, even empty: what the person left.
	if(root["ftp_pinned_folders"].isArray())
	{
		settings.ftpPinnedFolders.clear();
		for(const Json &folder : root["ftp_pinned_folders"].items())
			if(folder.isString() && !folder.toString().empty())
				settings.ftpPinnedFolders.push_back(folder.toString());
	}
	if(root["ftp_pinned_folders_ps5"].isArray())
	{
		settings.ftpPinnedFoldersPs5.clear();
		for(const Json &folder : root["ftp_pinned_folders_ps5"].items())
			if(folder.isString() && !folder.toString().empty())
				settings.ftpPinnedFoldersPs5.push_back(folder.toString());
	}
	settings.checkAlreadyInstalled =
		root["check_already_installed"].toLooseBool(settings.checkAlreadyInstalled);
	settings.installAfterUpload = root["install_after_upload"].toLooseBool(settings.installAfterUpload);
	settings.deleteFromConsoleAfterInstall =
		root["delete_from_console_after_install"].toLooseBool(settings.deleteFromConsoleAfterInstall);
	settings.httpPort = static_cast<uint16_t>(root["http_port"].toInt(settings.httpPort));
	settings.httpBindAddress = root["http_bind_address"].toString(settings.httpBindAddress);
	settings.restrictToConsoleIp = root["restrict_to_console_ip"].toLooseBool(settings.restrictToConsoleIp);
	settings.webRemoteEnabled = root["web_remote_enabled"].toLooseBool(settings.webRemoteEnabled);
	{
		const int64_t port = root["web_remote_port"].toInt(settings.webRemotePort);
		settings.webRemotePort = static_cast<uint16_t>(port >= 1024 && port <= 65535 ? port : 8800);
	}
	settings.webIncomingDirectory = root["web_incoming_directory"].toString(settings.webIncomingDirectory);
	// 1 MiB to 1 TiB: a larger number from a hand-edited file would overflow
	// once made into bytes.
	settings.webMaxUploadMiB =
		std::clamp<int64_t>(root["web_max_upload_mib"].toInt(settings.webMaxUploadMiB), 1, int64_t(1024) * 1024);
	for(const auto &[key, member] : kWebLists)
		if(root[key].isArray()) // an empty one is an answer too: nothing allowed
		{
			(settings.*member).clear();
			for(const Json &value : root[key].items())
				if(value.isString() && !value.toString().empty())
					(settings.*member).push_back(value.toString());
		}
	settings.ftpMaxConnections = static_cast<int>(std::clamp<int64_t>(
		root["ftp_max_connections"].toInt(settings.ftpMaxConnections), 1, FtpClient::kMostAtOnce));
	settings.ftpAdvancedMode = root["ftp_advanced_mode"].toLooseBool(settings.ftpAdvancedMode);
	settings.streamResolution =
		static_cast<int>(root["stream_resolution"].toInt(settings.streamResolution));
	settings.streamFps = static_cast<int>(root["stream_fps"].toInt(settings.streamFps));
	settings.streamBitrateKbps =
		static_cast<int>(root["stream_bitrate_kbps"].toInt(settings.streamBitrateKbps));
	settings.streamHardwareDecode =
		root["stream_hardware_decode"].toLooseBool(settings.streamHardwareDecode);
	settings.streamFullscreenOnConnect =
		root["stream_fullscreen_on_connect"].toLooseBool(settings.streamFullscreenOnConnect);
	{
		const std::string aspect = root["stream_aspect"].toString(settings.streamAspect);
		if(aspect == "fit" || aspect == "4:3" || aspect == "fill")
			settings.streamAspect = aspect;
	}
	{
		const std::string layout = root["stream_layout"].toString(settings.streamLayout);
		if(layout == "side" || layout == "stacked" || layout == "pip")
			settings.streamLayout = layout;
	}
	settings.streamRumble = root["stream_rumble"].toLooseBool(settings.streamRumble);
	settings.streamTriggerEffects =
		root["stream_trigger_effects"].toLooseBool(settings.streamTriggerEffects);
	settings.streamHaptics = root["stream_haptics"].toLooseBool(settings.streamHaptics);
	settings.streamTouchpadFromMouse =
		root["stream_touchpad_from_mouse"].toLooseBool(settings.streamTouchpadFromMouse);
	settings.streamCapturesFolder = root["stream_captures_folder"].toString(settings.streamCapturesFolder);
	settings.pcName = root["pc_name"].toString(settings.pcName);
	settings.streamAccountId = root["stream_account_id"].toString(settings.streamAccountId);
	if(root["accounts"].isArray())
	{
		for(const Json &input : root["accounts"].items())
		{
			SavedAccount account;
			account.label = input["label"].toString();
			account.accountId = input["account_id"].toString();
			account.remotePlayPin = input["remote_play_pin"].toString();
			settings.accounts.push_back(account);
		}
	}
	normaliseAccounts(settings);
	if(root["keyboard_bindings"].isObject())
	{
		for(const auto &pair : root["keyboard_bindings"].members())
		{
			if(pair.second.isNumber())
				settings.keyboardBindings[pair.first] = static_cast<int>(pair.second.toInt());
		}
	}
	if(root["pad_bindings"].isObject())
	{
		for(const auto &pair : root["pad_bindings"].members())
			if(pair.second.isString())
				settings.padBindings[pair.first] = pair.second.toString();
	}
	if(root["controller_profiles"].isArray())
	{
		for(const Json &item : root["controller_profiles"].items())
		{
			// A profile without a name, or with one already taken, cannot be
			// told apart in the list: left out.
			if(!item.isObject())
				continue;
			ControllerProfile profile;
			profile.name = trim(item["name"].toString());
			if(profile.name.empty() || findControllerProfile(settings, profile.name))
				continue;
			if(item["pad_bindings"].isObject())
				for(const auto &pair : item["pad_bindings"].members())
					if(pair.second.isString())
						profile.padBindings[pair.first] = pair.second.toString();
			profile.withKeyboard = item["keyboard_bindings"].isObject();
			if(profile.withKeyboard)
				for(const auto &pair : item["keyboard_bindings"].members())
					if(pair.second.isNumber())
						profile.keyboardBindings[pair.first] = static_cast<int>(pair.second.toInt());
			settings.controllerProfiles.push_back(std::move(profile));
		}
	}
	{
		const ControllerProfile *active =
			findControllerProfile(settings, root["controller_profile_active"].toString());
		settings.activeControllerProfile = active ? active->name : std::string();
	}
	settings.theme = root["theme"].toString(settings.theme);
	auto readColors = [](const Json &object) {
		std::map<std::string, std::string> colors;
		if(object.isObject())
			for(const auto &pair : object.members())
				if(pair.second.isString() && isThemeColor(pair.second.toString()))
					colors[pair.first] = pair.second.toString();
		return colors;
	};
	settings.themeColors = readColors(root["theme_colors"]);
	settings.lastCustomColors = readColors(root["theme_last_custom"]);
	settings.lastCustomTheme = root["theme_last_custom_base"].toString();
	settings.backgroundImage = root["background_image"].toString();
	settings.backgroundBlur = std::clamp(static_cast<int>(root["background_blur"].toInt(settings.backgroundBlur)), 0, 100);
	settings.backgroundPalette = root["background_palette"].toBool(settings.backgroundPalette);
	settings.backgroundTones = readColors(root["background_tones"]);
	settings.backgroundMotion = root["background_motion"].toBool(settings.backgroundMotion);
	settings.soundLight = root["sound_light"].toBool(settings.soundLight);
	settings.backgroundAnimation = root["background_animation"].toString(settings.backgroundAnimation);
	const Json &drawn = root["theme_scene"];
	settings.scene.shown = drawn["shown"].toBool(settings.scene.shown);
	settings.scene.light = drawn["light"].toBool(settings.scene.light);
	if(sceneTheme(drawn["theme"].toString()))
		settings.scene.theme = drawn["theme"].toString();
	for(const auto &[name, value] : { std::pair<const char *, int *>{ "sparks", &settings.scene.sparks },
			{ "glow", &settings.scene.glow }, { "speed", &settings.scene.speed } })
		*value = std::clamp(static_cast<int>(drawn[name].toInt(*value)), 0, 200);
	settings.activePreset = root["theme_active_preset"].toString();
	if(root["theme_presets"].isArray())
	{
		for(const Json &item : root["theme_presets"].items())
		{
			if(!item.isObject() || item["name"].toString().empty())
				continue;
			ThemePreset preset;
			preset.name = item["name"].toString();
			preset.theme = item["theme"].toString("dark");
			preset.colors = readColors(item["colors"]);
			settings.themePresets.push_back(std::move(preset));
		}
	}
	settings.language = root["language"].toString(settings.language);
	// English is the default for everyone; "auto" (following the system) was
	// the old default and becomes English too.
	if(settings.language != "pt_PT")
		settings.language = "en";
	settings.debugLogging = root["debug_logging"].toLooseBool(settings.debugLogging);
	settings.checkForUpdates = root["check_for_updates"].toLooseBool(settings.checkForUpdates);
	settings.showSiblingTip = root["show_sibling_tip"].toLooseBool(settings.showSiblingTip);
	settings.showTechnicalDetails = root["show_technical_details"].toLooseBool(settings.showTechnicalDetails);
	settings.firstRunDone = root["first_run_done"].toLooseBool(settings.firstRunDone);
	if(root["shadowmount_moves"].isObject())
		for(const auto &console : root["shadowmount_moves"].members())
			if(console.second.isObject())
				for(const auto &pair : console.second.members())
					if(pair.second.isString())
						settings.shadowMountMoves[console.first][pair.first] = pair.second.toString();
	settings.gamesFolder = root["games_folder"].toString(settings.gamesFolder);
	settings.convertOutputFolder = root["convert_output_folder"].toString(settings.convertOutputFolder);
	settings.packwrightPath = root["packwright_path"].toString(settings.packwrightPath);
	settings.ownConverterFirst = root["own_converter_first"].toLooseBool(settings.ownConverterFirst);
	settings.keepConvertedPackages = root["keep_converted_packages"].toLooseBool(settings.keepConvertedPackages);
	settings.autoSaveBackup = root["auto_save_backup"].toLooseBool(settings.autoSaveBackup);
	settings.installStorage = root["install_storage"].toString(settings.installStorage);
	if(settings.installStorage != "usb" && settings.installStorage != "ext")
		settings.installStorage = "internal";
	settings.saveVaultFolder = root["save_vault_folder"].toString(settings.saveVaultFolder);
	settings.saveHelperFile = root["save_helper_file"].toString(settings.saveHelperFile);
	settings.nexHenFile = root["nexhen_file"].toString(settings.nexHenFile);
	// By exact tag. What older builds kept ("payload_fetch_agreed", by
	// version) is not read: it never counts as agreeing to a tag.
	for(const auto &pair : root["payload_fetch_agreed_tag"].members())
		if(pair.second.isString() && !pair.second.toString().empty())
			settings.payloadFetchAgreed[pair.first] = pair.second.toString();
	// Only a plain true turns it on.
	for(const auto &pair : root["payload_auto_update"].members())
		if(pair.second.toBool(false))
			settings.payloadAutoUpdate[pair.first] = true;
	// Only a SHA-256 (64 lower-case hex digits) for a tag.
	for(const auto &tool : root["payload_pins"].members())
		for(const auto &pair : tool.second.members())
		{
			const std::string hash = pair.second.toString();
			if(!pair.first.empty() && hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos)
				settings.payloadPins[tool.first][pair.first] = hash;
		}
	if(root["library_locations"].isArray())
		for(const Json &input : root["library_locations"].items())
		{
			LibraryLocation place;
			place.id = input["id"].toString();
			place.name = input["name"].toString();
			place.path = input["path"].toString();
			place.where = input["where"].toString("pc") == "console" ? "console" : "pc";
			place.favorite = input["favorite"].toLooseBool(false);
			place.inSearch = input["in_search"].toLooseBool(true);
			if(!place.id.empty() && !place.path.empty())
				settings.libraryLocations.push_back(place);
		}
	settings.libraryLocationsSeeded = root["library_locations_seeded"].toLooseBool(settings.libraryLocationsSeeded);
	settings.transferNoticeSeen = root["transfer_notice_seen"].toLooseBool(settings.transferNoticeSeen);
	settings.libraryOnlyGames = root["library_only_games"].toLooseBool(settings.libraryOnlyGames);
	settings.overlayOpacity = std::min(1.0, std::max(kOverlayMinOpacity, root["overlay_opacity"].toDouble(settings.overlayOpacity)));
	settings.consoleCopyFolder = root["console_copy_folder"].toString(settings.consoleCopyFolder);
	settings.storeCatalogAddress = root["store_catalog_address"].toString(settings.storeCatalogAddress);
	settings.storeLocalFolder = root["store_local_folder"].toString(settings.storeLocalFolder);
	if(root["stores"].isArray())
	{
		std::vector<StoreSource> stores;
		auto known = [&stores](const StoreSource &source) {
			for(const StoreSource &other : stores)
				if(other.kind == source.kind && toLower(other.url) == toLower(source.url))
					return true;
			return false;
		};
		for(const Json &input : root["stores"].items())
		{
			if(!input.isObject())
				continue;
			StoreSource source;
			source.name = trim(input["name"].toString());
			source.url = trim(input["url"].toString());
			source.kind = input["kind"].toString();
			source.enabled = input["enabled"].toLooseBool(true);
			// The catalog's address up to 1.4.4: the site moved.
			if(source.kind == "catalog" && toLower(source.url) == "https://homebrew.page/api/v1/")
			{
				source.name = "prosperostore.net";
				source.url = "https://prosperostore.net/api/v1/";
			}
			if(source.url.empty() || (source.kind != "catalog" && source.kind != "hb-store") || known(source))
				continue;
			// The catalog is the built-in one only: its mirror is set apart.
			if(source.kind == "catalog" && !Settings::builtInStore(source))
				continue;
			if(source.name.empty())
				source.name = source.url;
			stores.push_back(source);
		}
		// The built-in stores are always there, where they were or first.
		const std::vector<StoreSource> defaults = Settings::defaultStores();
		for(size_t i = 0; i < defaults.size(); ++i)
			if(!known(defaults[i]))
				stores.insert(stores.begin() + static_cast<std::ptrdiff_t>(std::min(i, stores.size())), defaults[i]);
		settings.stores = stores;
	}
	if(root["save_account_links"].isObject())
		for(const auto &pair : root["save_account_links"].members())
			if(pair.second.isString())
				settings.saveAccountLinks[pair.first] = pair.second.toString();
	{
		const std::string stored = root["update_repository"].toString(settings.updateRepository);
		const bool hasDefault = root["update_repository_default"].isString();
		const std::string savedDefault = root["update_repository_default"].toString();
		settings.updateRepository = resolveUpdateRepository(stored,
			hasDefault ? &savedDefault : nullptr, ORBISLINK_REPOSITORY_STRING);
	}
	settings.updateChannel = root["update_channel"].toString(settings.updateChannel);
	settings.stableUpdateTold = root["stable_update_told"].toString();

	// A hand-edited file cannot ask for what the console does not know:
	// chiaki only accepts these four resolution presets and two frame rates.
	if(settings.streamResolution != 360 && settings.streamResolution != 540
		&& settings.streamResolution != 720 && settings.streamResolution != 1080)
		settings.streamResolution = 720;
	if(settings.streamFps != 30 && settings.streamFps != 60)
		settings.streamFps = 60;
	if(settings.streamBitrateKbps < 0)
		settings.streamBitrateKbps = 0;
	// "escuro"/"vidro"/"claro" are the names older versions saved.
	if(settings.theme == "escuro")
		settings.theme = "dark";
	else if(settings.theme == "vidro")
		settings.theme = "glass";
	else if(settings.theme == "claro")
		settings.theme = "light";
	if(!knownTheme(settings.theme))
		settings.theme = "dark";
	if(settings.backgroundAnimation != "reduced" && settings.backgroundAnimation != "off")
		settings.backgroundAnimation = "on";
	// "estavel"/"testes" are the names older versions saved.
	if(settings.updateChannel == "testes")
		settings.updateChannel = "testing";
	if(settings.updateChannel != "stable" && settings.updateChannel != "testing")
		settings.updateChannel = "stable";
	if(!root["stable_channel_defaulted"].toBool(false))
		settings.updateChannel = "stable";
	if(ok)
		*ok = true;
	return settings;
}

std::string activeProviderChoice(const Settings &settings)
{
	for(const ConsoleEntry &console : settings.consoles)
		if(console.address == settings.consoleAddress)
			return console.provider.empty() ? "auto" : console.provider;
	return "auto";
}

bool knownTheme(const std::string &theme)
{
	return theme == "dark" || theme == "glass" || theme == "light" || theme == "orbit-graphite"
		|| theme == "orbit-indigo" || theme == "tactical" || sceneTheme(theme);
}

bool sceneTheme(const std::string &theme)
{
	return theme == "ember" || theme == "bloom";
}

void useTheme(Settings &settings, const std::string &theme)
{
	if(sceneTheme(settings.theme))
		settings.scene.theme = settings.theme;
	settings.theme = theme;
}

void normaliseConsoles(Settings &settings)
{
	std::vector<ConsoleEntry> clean;
	auto alreadyHas = [&clean](const std::string &address) {
		for(const ConsoleEntry &c : clean)
			if(c.address == address)
				return true;
		return false;
	};
	for(const ConsoleEntry &console : settings.consoles)
	{
		const std::string address = trim(console.address);
		if(address.empty() || alreadyHas(address))
			continue;
		ConsoleEntry copy = console;
		copy.address = address;
		clean.push_back(copy);
	}
	const std::string current = trim(settings.consoleAddress);
	settings.consoleAddress = current;
	if(!current.empty())
	{
		bool found = false;
		for(ConsoleEntry &c : clean)
		{
			if(c.address == current)
			{
				// The name of the console in use is the one in the settings:
				// that is the one edited in the settings dialog.
				c.name = settings.consoleName;
				found = true;
			}
		}
		if(!found)
		{
			ConsoleEntry entry;
			entry.name = settings.consoleName;
			entry.address = current;
			clean.insert(clean.begin(), entry);
		}
	}
	std::set<std::string> ids;
	for(ConsoleEntry &console : clean)
		while(console.id.size() != 8 || console.id.find_first_not_of("0123456789abcdef") != std::string::npos
			|| !ids.insert(console.id).second)
			console.id = randomToken(4);
	settings.consoles = clean;
}

Settings settingsFor(Settings settings, const std::string &address)
{
	settings.consoleAddress = address;
	for(const ConsoleEntry &console : settings.consoles)
		if(console.address == address)
		{
			settings.consoleName = console.name;
			settings.ftpPort = console.ftpPort != 0 ? console.ftpPort : console.type == "ps5" ? settings.ftpPortPs5 : settings.ftpPort;
			settings.installerPort = console.installerPort != 0 ? console.installerPort : settings.installerPort;
			settings.ftpMaxConnections = console.ftpMaxConnections != 0 ? console.ftpMaxConnections : settings.ftpMaxConnections;
			break;
		}
	return settings;
}

uint16_t ps5FirmwareOf(const Settings &settings, const std::string &address)
{
	for(const ConsoleEntry &console : settings.consoles)
		if(console.address == address && console.type == "ps5")
			return static_cast<uint16_t>(console.firmware);
	return 0;
}

void setPortsFor(Settings &settings, const std::string &address, uint16_t ftpPort, uint16_t installerPort)
{
	for(ConsoleEntry &console : settings.consoles)
		if(console.address == address)
		{
			console.ftpPort = ftpPort == (console.type == "ps5" ? settings.ftpPortPs5 : settings.ftpPort) ? 0 : ftpPort;
			console.installerPort = installerPort == settings.installerPort ? 0 : installerPort;
			return;
		}
	// Typed before there is any console.
	settings.ftpPort = ftpPort;
	settings.installerPort = installerPort;
}

void setFtpMaxConnectionsFor(Settings &settings, const std::string &address, int most)
{
	most = std::clamp(most, 1, FtpClient::kMostAtOnce);
	for(ConsoleEntry &console : settings.consoles)
		if(console.address == address)
		{
			console.ftpMaxConnections = most == settings.ftpMaxConnections ? 0 : most;
			return;
		}
	settings.ftpMaxConnections = most; // typed before there is any console
}

void normaliseAccounts(Settings &settings)
{
	std::vector<SavedAccount> clean;
	auto find = [&clean](const std::string &id) -> SavedAccount * {
		for(SavedAccount &account : clean)
			if(account.accountId == id)
				return &account;
		return nullptr;
	};
	auto add = [&](const std::string &rawId, const std::string &label, const std::string &pin) {
		const std::string id = trim(rawId);
		if(id.empty() || find(id))
			return;
		SavedAccount account;
		account.accountId = id;
		account.label = trim(label).empty() ? "PSN account " + std::to_string(clean.size() + 1) : trim(label);
		account.remotePlayPin = trim(pin);
		clean.push_back(account);
	};
	for(const SavedAccount &account : settings.accounts)
		add(account.accountId, account.label, account.remotePlayPin);
	for(const ConsoleEntry &console : settings.consoles)
		add(console.accountId, console.name, std::string());
	add(settings.streamAccountId, std::string(), std::string());
	settings.accounts = clean;
}

bool createControllerProfile(Settings &settings, const std::string &name, bool withKeyboard)
{
	ControllerProfile profile;
	profile.name = trim(name);
	if(profile.name.empty() || findControllerProfile(settings, profile.name))
		return false;
	profile.padBindings = settings.padBindings;
	profile.withKeyboard = withKeyboard;
	if(withKeyboard)
		profile.keyboardBindings = settings.keyboardBindings;
	settings.activeControllerProfile = profile.name;
	settings.controllerProfiles.push_back(std::move(profile));
	return true;
}

bool renameControllerProfile(Settings &settings, const std::string &from, const std::string &to)
{
	ControllerProfile *profile = findControllerProfile(settings, from);
	const std::string name = trim(to);
	if(!profile || name.empty())
		return false;
	// Another profile with that name; the same one only changing case is fine.
	const ControllerProfile *taken = findControllerProfile(settings, name);
	if(taken && taken != profile)
		return false;
	const bool wasActive = activeProfile(settings) == profile;
	profile->name = name;
	if(wasActive)
		settings.activeControllerProfile = name;
	return true;
}

bool deleteControllerProfile(Settings &settings, const std::string &name)
{
	ControllerProfile *profile = findControllerProfile(settings, name);
	if(!profile)
		return false;
	if(activeProfile(settings) == profile)
		settings.activeControllerProfile.clear();
	auto &list = settings.controllerProfiles;
	list.erase(list.begin() + (profile - list.data()));
	return true;
}

bool useControllerProfile(Settings &settings, const std::string &name)
{
	if(trim(name).empty())
	{
		settings.activeControllerProfile.clear();
		return true;
	}
	const ControllerProfile *profile = findControllerProfile(settings, name);
	if(!profile)
		return false;
	settings.padBindings = profile->padBindings;
	if(profile->withKeyboard)
		settings.keyboardBindings = profile->keyboardBindings;
	settings.activeControllerProfile = profile->name;
	return true;
}

void recordPadBindings(Settings &settings, const std::map<std::string, std::string> &bindings)
{
	settings.padBindings = bindings;
	if(ControllerProfile *profile = activeProfile(settings))
		profile->padBindings = bindings;
}

void recordKeyboardBindings(Settings &settings, const std::map<std::string, int> &bindings)
{
	settings.keyboardBindings = bindings;
	ControllerProfile *profile = activeProfile(settings);
	if(profile && profile->withKeyboard)
		profile->keyboardBindings = bindings;
}

void restoreControllerDefaults(Settings &settings)
{
	recordPadBindings(settings, {});
	const ControllerProfile *profile = activeProfile(settings);
	if(profile && profile->withKeyboard)
		recordKeyboardBindings(settings, {});
}

std::string resolveUpdateRepository(const std::string &stored, const std::string *storedDefault,
	const std::string &compiledDefault)
{
	// A local build knows of no repository: it has nothing to replace
	// it with, so the stored value stays.
	if(compiledDefault.empty())
		return stored;
	if(!storedDefault || stored == *storedDefault || stored.empty())
		return compiledDefault;
	return stored;
}

SettingsStore::SettingsStore(std::string path) : path_(std::move(path)) {}

namespace {

constexpr size_t kDailyCopies = 7;
const char kCopyMark[] = ".copy-"; // then the day, 2026-12-25

// The days there is a copy of, newest first; the ones after today, of a clock that was wrong, last of all.
std::vector<std::string> copyDays(const std::string &path)
{
	namespace fs = std::filesystem;
	const std::string prefix = baseName(path) + kCopyMark;
	fs::path folder = fs::u8path(path).parent_path();
	if(folder.empty())
		folder = ".";
	std::vector<std::string> days;
	std::error_code ec;
	for(fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
	{
		const std::string name = it->path().filename().u8string();
		if(startsWith(name, prefix) && name.size() == prefix.size() + 10)
			days.push_back(name.substr(prefix.size()));
	}
	std::sort(days.rbegin(), days.rend());
	std::stable_partition(days.begin(), days.end(),
		[today = localTimeText("%Y-%m-%d")](const std::string &day) { return day <= today; });
	return days;
}

void keepDailyCopy(const std::string &path, const std::string &text)
{
	namespace fs = std::filesystem;
	const std::string copy = path + kCopyMark + localTimeText("%Y-%m-%d");
	if(fileExists(copy))
		return;
	if(!writeFileReplacing(copy, text, true))
	{
		logWarning("Could not keep today's copy of the settings.");
		return;
	}
	std::error_code ignored;
#ifndef _WIN32
	fs::permissions(fs::u8path(copy), fs::status(fs::u8path(path), ignored).permissions(), ignored);
#endif
	const std::vector<std::string> days = copyDays(path);
	for(size_t i = kDailyCopies; i < days.size(); ++i)
		fs::remove(fs::u8path(path + kCopyMark + days[i]), ignored);
}

// Whether it has any of what the app always writes: other valid JSON is not the settings.
bool isSettings(const std::string &text)
{
	const Json root = Json::parse(text);
	const Json always = Json::parse(Settings().toJson());
	return std::any_of(root.members().begin(), root.members().end(), [&always](const auto &member) {
		return always.contains(member.first) && always[member.first].type() == member.second.type();
	});
}

} // namespace

bool SettingsStore::load(Settings *settings) const
{
	Settings parsed;
	std::string text;
	const auto parses = [&](const std::string &read) {
		bool ok = false;
		parsed = Settings::fromJson(read, &ok);
		text = read;
		return ok && isSettings(read);
	};
	const FileRead read = readKeptFile(path_, parses);
	bool good = read == FileRead::Ok;
	if(!good)
	{
		std::string used;
		for(const std::string &day : copyDays(path_))
		{
			const std::string copy = path_ + kCopyMark + day;
			std::string copied;
			if(readWholeFile(copy, &copied) != FileRead::Ok || !parses(copied))
				continue;
			// Put back at once: the settings are read more than once at the start.
			// With no room for another file, the copy itself takes the place.
			std::error_code ignored;
			if(read != FileRead::Unreadable && !writeFileReplacing(path_, text))
				std::filesystem::rename(std::filesystem::u8path(copy), std::filesystem::u8path(path_), ignored);
			logWarning("Using the copy of the settings from " + day + ".");
			used = day;
			good = true;
			break;
		}
		if(good || read == FileRead::Unreadable)
			noteCopyUsed(path_, used, read == FileRead::Unreadable);
	}
	if(!good)
	{
		if(read != FileRead::NotThere)
			logWarning("Unreadable settings in " + path_ + "; using the defaults.");
		return false;
	}
	if(read != FileRead::Unreadable)
		keepDailyCopy(path_, text);
	if(settings)
		*settings = parsed;
	return true;
}

bool SettingsStore::save(const Settings &settings) const
{
	const size_t slash = path_.find_last_of("/\\");
	if(slash != std::string::npos)
		ensureDirectory(path_.substr(0, slash));
	// Through a temporary file: a crash halfway through must not leave
	// the settings empty.
	if(!writeFileReplacing(path_, settings.toJson()))
	{
		logError("Could not save the settings to " + path_);
		return false;
	}
	return true;
}

std::string SettingsStore::defaultDirectory()
{
#ifdef _WIN32
	// Every path in the app is UTF-8; the narrow variable is in the ANSI code page.
	const wchar_t *appData = _wgetenv(L"APPDATA");
	if(appData && *appData)
		return joinPath(std::filesystem::path(appData).u8string(), "OrbisLink");
	return "OrbisLink";
#else
	const char *xdg = std::getenv("XDG_CONFIG_HOME");
	if(xdg && *xdg)
		return joinPath(xdg, "orbislink");
	const char *home = std::getenv("HOME");
	if(home && *home)
		return joinPath(joinPath(home, ".config"), "orbislink");
	return ".orbislink";
#endif
}

std::string SettingsStore::defaultSettingsPath()
{
	return joinPath(defaultDirectory(), "settings.json");
}

std::string SettingsStore::defaultQueuesPath() { return joinPath(defaultDirectory(), "queues.json"); }

std::string SettingsStore::defaultQueuePath() { return joinPath(defaultDirectory(), "queue.json"); }

std::string SettingsStore::defaultLogPath() { return joinPath(defaultDirectory(), "orbislink.log"); }

bool SettingsStore::ensureDirectory(const std::string &path)
{
	if(path.empty() || directoryExists(path))
		return true;
	const size_t slash = path.find_last_of("/\\");
	if(slash != std::string::npos && slash > 0)
		ensureDirectory(path.substr(0, slash));
#ifdef _WIN32
	return _wmkdir(std::filesystem::u8path(path).c_str()) == 0 || directoryExists(path);
#else
	return mkdir(path.c_str(), 0755) == 0 || directoryExists(path);
#endif
}

} // namespace orbislink
