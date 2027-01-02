// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/payloads/payload_layout.h"

#include "orbislink/common/json.h"
#include "orbislink/common/tr.h"
#include "orbislink/common/util.h"

#include <algorithm>
#include <cctype>
#include <regex>

namespace orbislink {
namespace payloads {

namespace {

struct Lines
{
	std::vector<std::string> items;
	bool crlf = false;
};

Lines splitLines(const std::string &text)
{
	Lines lines;
	lines.crlf = text.find("\r\n") != std::string::npos;
	size_t start = 0;
	while(start < text.size())
	{
		size_t end = text.find('\n', start);
		if(end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		lines.items.push_back(line);
		start = end + 1;
	}
	return lines;
}

std::string joinLines(const Lines &lines)
{
	std::string out;
	const char *eol = lines.crlf ? "\r\n" : "\n";
	for(const std::string &line : lines.items)
	{
		out += line;
		out += eol;
	}
	return out;
}

std::string trim(const std::string &text)
{
	size_t begin = 0;
	size_t end = text.size();
	while(begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
		++begin;
	while(end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
		--end;
	return text.substr(begin, end - begin);
}

bool isDelay(const std::string &line)
{
	const std::string t = trim(line);
	if(t.size() < 2 || t[0] != '!')
		return false;
	return std::all_of(t.begin() + 1, t.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

// Not a payload: a comment, or an instruction to the autoloader ("@sync").
bool isComment(const std::string &line)
{
	const std::string t = trim(line);
	return t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '@';
}

// A plugins.ini line: the path and its value ("" when the line has none,
// which older GoldHEN reads as on).
struct PluginLine
{
	std::string path;
	std::string value;
};

bool parsePluginLine(const std::string &line, PluginLine *out)
{
	const std::string t = trim(line);
	if(t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[')
		return false;
	const size_t eq = t.rfind('=');
	if(eq == std::string::npos)
	{
		out->path = t;
		out->value.clear();
	}
	else
	{
		out->path = trim(t.substr(0, eq));
		out->value = trim(t.substr(eq + 1));
		std::transform(out->value.begin(), out->value.end(), out->value.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	}
	return !out->path.empty();
}

bool sectionHeader(const std::string &line, std::string *name)
{
	const std::string t = trim(line);
	if(t.size() < 2 || t.front() != '[' || t.back() != ']')
		return false;
	*name = trim(t.substr(1, t.size() - 2));
	return true;
}

} // namespace

std::string lowerExtension(const std::string &fileName)
{
	const size_t dot = fileName.rfind('.');
	if(dot == std::string::npos || dot == 0)
		return std::string();
	std::string ext = fileName.substr(dot);
	std::transform(ext.begin(), ext.end(), ext.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return ext;
}

std::string payloadKey(const std::string &fileName)
{
	std::string key = fileName;
	std::transform(key.begin(), key.end(), key.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	// The rule is in words, for the TV app too, in tests/fixtures/payload_names.tsv. No \d and \s: they differ by language.
	// What a copy gets, from a browser or from this app ("x (2)"), from Windows ("x - Copy", "x - Cópia", "x - Copia")
	// or from a Linux desktop ("x (copy)"); the accent in either case, and apart from its letter as macOS writes it.
	static const std::string word = "(copy|copia|c(\xC3\xB3|\xC3\x93|o\xCC\x81)pia)";
	static const std::regex copy("^(.*[^ ])( *\\(([0-9]+|" + word + ")\\)| - " + word + ")$");
	// A version at the end, after "-", "_", " " or ".": "-2.5b",
	// "_v1.10", " 1.0", "_v2.4b18.3" — a "v" or a dot in it, so "_30_fps"
	// stays part of the name.
	static const std::regex version(
		R"(^(.*?[^ ])[-_ .](v[0-9]+(\.[0-9]+)*[a-z]*[0-9]*(\.[0-9]+)*|[0-9]+(\.[0-9]+)+[a-z]*[0-9]*(\.[0-9]+)*)$)");
	// In any order: "x (1)_v0.1.elf", "x.elf (1).elf", "x_v0.1 - Copy (2)".
	for(size_t before = 0; before != key.size();)
	{
		before = key.size();
		for(const std::string ext : { ".elf", ".bin", ".self", ".prx", ".sprx", ".plugin", ".lua", ".jar", ".js", ".so" })
			if(key.size() > ext.size() && endsWith(key, ext))
				key.resize(key.size() - ext.size());
		std::smatch found;
		if(std::regex_match(key, found, copy) || std::regex_match(key, found, version))
			key = found[1].str();
	}
	return key;
}

namespace {


// GoldHEN's own plugins (GoldHEN_Plugins_Repository), then the payloads
// people keep on a PS4 and a PS5. What they do, in a line. The sources are
// the projects' own pages, as their READMEs and releases were read in
// December 2026 (etaHEN's, kstuff-ng's and OnionHEN's on 1 January 2027);
// firmware ranges are the authors' own words.
const KnownPayload kKnown[] = {
	{ "afr", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Redirects a game's files to /data/, for mods (Application File Redirector)."), "" },
	{ "button_swap", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Swaps the X and O buttons, as on consoles of Asian regions."), "" },
	{ "force_1080p_display", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Tells games the console is connected to a 1080p display."), "" },
	{ "force_30_fps", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Makes any game run at 30 FPS."), "" },
	{ "fliprate_remover", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Removes the frame-rate limit of games that set it with sceVideoOutSetFlipRate."), "" },
	{ "frame_logger", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Logs frame-time statistics."), "" },
	{ "gamepad_helper", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Dead zones, touchpad button, button mapping and vibration strength of your own."), "" },
	{ "game_patch", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Applies GoldHEN's game patches (/data/GoldHEN/patches) before a game starts."), "" },
	{ "no_share_watermark", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Removes the watermark, and the video and screenshot blocks, of games."), "" },
	{ "goldhen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "GoldHEN itself: the PS4's homebrew enabler, loaded again at every boot."), "" },
	{ "ps4debug", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A debugger for PS4 cheat and trainer tools (PS4 Cheater, Reaper…)."), "" },
	{ "ftp|ftp-server|ftps4|ftpsrv", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "An FTP server on the console, to reach its files from a PC."), "" },
	{ "app2usb", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Moves installed games to a USB drive, linked back so they still start."), "" },
	{ "app-dumper|app_dumper|dumper|ps5-app-dumper", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Copies installed games out of the console (to a USB drive)."), "" },
	{ "backup|db-backup", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Backs up the console's system databases to a USB drive."), "" },
	{ "restore|db-restore", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Puts back the system databases a backup payload saved."), "" },
	{ "disable-updates|disable_updates|block-updates", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Stops the console from downloading system updates."), "" },
	{ "enable-updates|enable_updates", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Lets the console download system updates again."), "" },
	{ "history-blocker|history_blocker", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Stops the web browser from keeping its history."), "" },
	{ "kernel-dumper|kernel_dumper", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Copies the console's kernel to a USB drive."), "" },
	{ "module-dumper|module_dumper", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Copies the system's modules to a USB drive."), "" },
	{ "fan-threshold|fan_threshold|fan threshold|fan-control", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Sets the temperature at which the fan speeds up."), "" },
	{ "todex", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Makes the console report itself as a test kit (DEX)."), "" },
	{ "mira", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Mira: an older homebrew enabler, with plugins of its own."), "" },
	{ "hen|vtx-hen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "HEN: an older homebrew enabler."), "" },
	{ "disable-aslr|disable_aslr", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Turns off address space randomisation, for debugging."), "" },
	{ "exit-idu|exit_idu", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Takes the console out of its demo (kiosk) mode."), "" },
	{ "etahen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "etaHEN: a PS5 homebrew enabler (FTP, package installer, cheats, plugins). "
		"3.0 Beta is for firmware 14.00 to 14.42: on 13.60 and below, its author says to stay on 2.5B."), "" },
	{ "kstuff|kstuff-lite", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Kernel patches that let fake packages (fPKG) run, and turn on the debug settings."), "" },
	// EchoStretch/kstuff-ng README and v1.06 notes; its own files are named kstuff.elf and, in 1.06, kstuff-14xx.elf.
	{ "kstuff-ng", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "kstuff-ng: kernel patches that let fake packages (fPKG) run. In version 1.06 this is the "
		"file for firmware 13.60 and older; firmware 14.00 to 14.42 needs kstuff-14xx. Load only one kstuff."), "" },
	{ "kstuff-14xx", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "kstuff-ng for firmware 14.00 to 14.42 only: on 13.60 and older, take "
		"kstuff-ng. Load only one kstuff."), "" },
	// Pharaoh2k/kstuff-ng-p2k README and v1.06.5 notes.
	{ "kstuff-ng-p2k", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Pharaoh2k's build of kstuff-ng: one file for firmware 1.00 to 14.42. "
		"Load only one kstuff."), "" },
	{ "elfldr|elf-loader|elfloader", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "The ELF loader: it takes payloads on port 9021."), "" },
	{ "shadowmountplus|shadowmount", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Mounts game images, and puts homebrew app folders on the home screen."), "" },
	// quer3q/kraken-mount README.
	{ "kraken-mount|krakenmount", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Kraken Mount: mounts game folders, images and packages, each with a home-screen "
		"tile. Do not run it beside ShadowMountPlus."), "https://github.com/quer3q/kraken-mount" },
	{ "pldmgr|payload-manager|ps5-payload-manager", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Payload Manager: keeps payloads on the PS5, runs them and starts "
		"the chosen ones by itself, from its page on port 8084."), "" },
	// Ctn's original; ps5debug-NG has an entry of its own below.
	{ "ps5debug", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A debugger for PS5 cheat tools."), "" },
	// ps5-payload-dev/klogsrv README: /dev/klog to TCP 3232, PS4 and PS5.
	{ "klogsrv|klog", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Sends the kernel's log over the network."), "https://github.com/ps5-payload-dev/klogsrv" },
	// An exploit: named only, never linked or explained (project rule).
	{ "byepervisor", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Byepervisor: a hypervisor jailbreak. OrbisLink does not provide or link to jailbreaks."), "" },
	{ "titan-core|titan core|titan_core", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Starts installed PS5 fake packages on firmware up to 13.60, with "
		"kstuff-lite and ShadowMountPlus inside: load it alone, not with them or Kraken Mount. Experimental."),
		"https://github.com/devchmod/TITAN-CORE" },
	{ "gdbsrv", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A GDB debugging server on the console."), "" },
	// Account activators: no link to an author's page, and a question before one is sent.
	{ "offact", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Activates a PSN account on the console offline."), "",
		QT_TRANSLATE_NOOP("orbislink::PayloadsController", "By its name, which is all the app goes by here, this file is OffAct. "
			"If the console's current user has no Account ID, it writes one in the console's registry, offline. This cannot be "
			"undone from the app. Its README says that it enables neither Remote Play nor exporting or importing saves. It is "
			"not needed when the account is already activated.") },
	{ "aio-activator|ps5-account-activator", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "An account activator: writes "
		"an Account ID and a fake PSN sign-in for the console's current user. Not needed when the account is already "
		"activated."), "",
		QT_TRANSLATE_NOOP("orbislink::PayloadsController", "By its name, which is all the app goes by here, this file is an "
			"account activator. If the console's current user has no Account ID, it writes one, offline. Unless that account is "
			"already marked as signed in, it also writes a fake PSN sign-in: it overwrites the user's auth.dat and config.dat "
			"without keeping a copy, and changes settings in the console's registry, including the first user's when another "
			"is the current one. This cannot be undone from the app. It is not needed when the account is already activated.") },
	{ "np-fake-signin", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Writes a fake PSN sign-in for the console's current "
		"user. Not needed when the account is already activated."), "",
		QT_TRANSLATE_NOOP("orbislink::PayloadsController", "By its name, which is all the app goes by here, this file writes a "
			"fake PSN sign-in. Unless the current user's account is already marked as signed in, it overwrites the user's "
			"auth.dat and config.dat without keeping a copy, and changes settings in the console's registry, including the "
			"first user's when another is the current one. This cannot be undone from the app. It is not needed when the "
			"account is already activated.") },
	// Pharaoh2k/ps5debug-NG README: command server on TCP 744, wire-compatible
	// with ps5debug 1.0b5, its firmware table 3.00–14.42.
	{ "ps5debug-ng|ps5debug_ng", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "ps5debug-NG: a debugger for PS5 cheat tools that works with ps5debug's clients "
		"(port 744). Its authors list firmware 3.00 to 14.42."), "https://github.com/Pharaoh2k/ps5debug-NG" },
	// aydencharles/onionHEN README and releases: no kernel exploit; elfldr on
	// 9021 first, and the user's own kstuff before it.
	{ "onionhen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "OnionHEN: a PS5 homebrew enabler with a Toolbox in the settings (payloads, plugins, cheats). "
		"Load your own kstuff first; its author lists firmware 4.03 to 14.42."),
		"https://github.com/aydencharles/onionHEN" },
	// ItsJokerZz/nexHEN README; "nexHEN-PS5.elf" is its release's own name. Its docs say 14.00 to 14.42 too, but the
	// kstuff-ng inside 1.50 has nothing of the part made for 14.x (wrongKstuff()); 2.00 has both.
	{ "nexhen|nexhen-ps5|nexhen_ps5|nexhen-ps4", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "nexHEN: a homebrew enabler for the PS5 and the PS4, with a toolbox in the settings "
		"(payloads, plugins, cheats, FTP, package installer). On a PS5 it loads its own kstuff. Only version 1.50 and older, on firmware "
		"14.00 to 14.42, need kstuff-14xx too: from 2.00 on it has the one for that firmware."), "https://github.com/ItsJokerZz/nexHEN" },
	// Described in a line, with no link: it carries firmware-library loaders
	// and a hypervisor exploit, and its page gives exploit steps.
	{ "hyperhen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "HyperHEN: a PS5 homebrew enabler built on OnionHEN."), "" },
	// An exploit: named only, never linked or explained (project rule).
	{ "relapse|relapse-exploit", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Relapse: a PS5 jailbreak. OrbisLink does not provide or link to jailbreaks."), "" },
};


} // namespace

const KnownPayload *knownPayload(const std::string &fileName)
{
	const std::string key = payloadKey(fileName);
	if(key.empty())
		return nullptr;
	// Or the longest name before a version with words after it ("kstuff-ng_v1.06-beta"), which payloadKey() leaves there.
	static const std::regex version("^[-_ .](v[0-9]|[0-9]+\\.[0-9])");
	const KnownPayload *best = nullptr;
	size_t longest = 0;
	for(const KnownPayload &entry : kKnown)
	{
		const std::string keys = entry.keys;
		size_t start = 0;
		while(start <= keys.size())
		{
			size_t end = keys.find('|', start);
			if(end == std::string::npos)
				end = keys.size();
			if(keys.compare(start, end - start, key) == 0)
				return &entry;
			if(end - start > longest && key.compare(0, end - start, keys, start, end - start) == 0
				&& std::regex_search(key.substr(end - start), version))
			{
				best = &entry;
				longest = end - start;
			}
			start = end + 1;
		}
	}
	return best;
}

std::vector<Folder> folders(Kind kind)
{
	if(kind == Kind::Ps4)
		return {
			{ "goldhen-payloads", "/data/GoldHEN/payloads", { ".bin" }, AutoStart::None, "", "goldhen.bin" },
			{ "payload-library", "/data/payloads", { ".bin", ".elf" }, AutoStart::None, "", "" },
			{ "goldhen-plugins", "/data/GoldHEN/plugins", { ".prx" }, AutoStart::Ini, "/data/GoldHEN/plugins.ini", "" },
		};
	return {
		{ "etahen-payloads", "/data/etaHEN/payloads", { ".elf", ".bin" }, AutoStart::Marker, "", "", false, "etaHEN" },
		{ "etahen-plugins", "/data/etaHEN/plugins", { ".plugin", ".elf" }, AutoStart::Marker, "", "", false, "etaHEN" },
		{ "nexhen-payloads", "/data/nexHEN/payloads", { ".elf", ".self" }, AutoStart::None, "", "", false, "nexHEN" },
		{ "nexhen-plugins", "/data/nexHEN/plugins", { ".prx", ".sprx", ".elf", ".self" }, AutoStart::None, "", "", false,
			"nexHEN" },
		{ "onionhen-payloads", "/data/OnionHEN/payloads", { ".elf" }, AutoStart::Marker, "", "", false, "OnionHEN" },
		{ "onionhen-plugins", "/data/OnionHEN/plugins", { ".elf" }, AutoStart::Marker, "", "", false, "OnionHEN" },
		{ "autoloader", "/data/ps5_autoloader", { ".elf", ".bin", ".lua", ".js", ".jar" }, AutoStart::List,
			"/data/ps5_autoloader/autoload.txt", "" },
		{ "pldmgr", "/data/pldmgr/payloads", { ".elf", ".bin" }, AutoStart::List, "/data/pldmgr/autoload.txt", "",
			true },
	};
}

std::vector<ConfigFile> configFiles(Kind kind)
{
	if(kind == Kind::Ps4)
		return { { "/data/GoldHEN/plugins.ini", "" } };
	return { { "/data/etaHEN/config.ini", "etaHEN" }, { "/data/nexHEN/config.ini", "nexHEN" },
		{ "/data/nexHEN/payloads.ini", "nexHEN" }, { "/data/nexHEN/plugins.ini", "nexHEN" },
		{ "/data/OnionHEN/config.ini", "OnionHEN" }, { "/data/ps5_autoloader/autoload.txt", "" },
		{ "/data/pldmgr/autoload.txt", "" }, { "/data/pldmgr/pldmgr_config.txt", "" } };
}

bool shownFor(const std::string &enabler, const std::string &running, bool exists, bool hasFiles)
{
	// Not known which runs: an empty folder may still be the running one's.
	return enabler.empty() || enabler == running || hasFiles || (running.empty() && exists);
}

uint16_t loaderPort(Kind kind, const std::string &fileName)
{
	if(kind == Kind::Ps4)
		return 9090;
	const std::string ext = lowerExtension(fileName);
	if(ext == ".bin")
		return 9020;
	if(ext == ".lua")
		return 9026;
	if(ext == ".jar")
		return 9025;
	if(ext == ".js")
		return 50000;
	return 9021;
}

bool sendable(Kind kind, const std::string &fileName)
{
	const std::string ext = lowerExtension(fileName);
	if(kind == Kind::Ps4)
		return ext == ".bin" || ext == ".elf";
	return ext == ".elf" || ext == ".bin" || ext == ".self" || ext == ".lua" || ext == ".js" || ext == ".jar";
}

uint16_t ownPort(const std::string &fileName)
{
	// What their authors' READMEs give (December 2026).
	static const struct { const char *name; uint16_t port; } kPorts[] = { { "ftpsrv", 2121 }, { "zftpd", 2120 },
		{ "klogsrv", 3232 }, { "garlic-savemgr", 8082 }, { "pldmgr", 8084 },
		{ "payload-manager", 8084 }, { "ps5-payload-manager", 8084 } };
	std::string name = fileName;
	std::transform(name.begin(), name.end(), name.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	for(const auto &known : kPorts)
	{
		const std::string key = known.name;
		// The whole name, then a version, a maker or the extension.
		if(name.compare(0, key.size(), key) == 0
			&& (name.size() == key.size() || !std::isalnum(static_cast<unsigned char>(name[key.size()]))))
			return known.port;
	}
	return 0;
}

std::vector<std::string> autoloadEntries(const std::string &text)
{
	std::vector<std::string> entries;
	for(const std::string &line : splitLines(text).items)
		if(!isComment(line) && !isDelay(line))
			entries.push_back(trim(line));
	return entries;
}

bool autoloadListed(const std::string &text, const std::string &name)
{
	const std::vector<std::string> entries = autoloadEntries(text);
	return std::find(entries.begin(), entries.end(), name) != entries.end();
}

std::string autoloadSet(const std::string &text, const std::string &name, bool listed)
{
	Lines lines = splitLines(text);
	if(listed)
	{
		if(autoloadListed(text, name))
			return text;
		// A blank last line stays last.
		while(!lines.items.empty() && trim(lines.items.back()).empty())
			lines.items.pop_back();
		lines.items.push_back(name);
		return joinLines(lines);
	}
	std::vector<std::string> kept;
	for(const std::string &line : lines.items)
	{
		if(!isComment(line) && !isDelay(line) && trim(line) == name)
		{
			// Its wait goes with it.
			if(!kept.empty() && isDelay(kept.back()))
				kept.pop_back();
			continue;
		}
		kept.push_back(line);
	}
	if(kept.size() == lines.items.size())
		return text;
	lines.items = kept;
	return joinLines(lines);
}

std::string autoloadRename(const std::string &text, const std::string &from, const std::string &to)
{
	Lines lines = splitLines(text);
	bool changed = false;
	for(std::string &line : lines.items)
		if(!isComment(line) && !isDelay(line) && trim(line) == from)
		{
			line = to;
			changed = true;
		}
	return changed ? joinLines(lines) : text;
}

bool holdsSlots(const std::string &folderName) { return folderName == "repo" || folderName == "local"; }

Slot readSlot(const std::vector<std::string> &files, const std::string &meta)
{
	const Json details = Json::parse(meta);
	Slot slot { details["filename"].toString(), details["name"].toString(), details["version"].toString() };
	if(slot.file.empty() || std::find(files.begin(), files.end(), slot.file) == files.end())
	{
		const auto found = std::find_if(files.begin(), files.end(), [](const std::string &file) {
			const std::string ext = lowerExtension(file);
			return file[0] != '.' && (ext == ".elf" || ext == ".bin");
		});
		slot.file = found == files.end() ? std::string() : *found;
	}
	return slot;
}

bool slotListed(const std::string &text, const std::string &key, const std::string &path)
{
	return autoloadListed(text, key) || autoloadListed(text, path)
		|| autoloadListed(text, path.substr(path.rfind('/') + 1));
}

bool isManagerInfo(const std::string &body)
{
	const Json info = Json::parse(body);
	return info["ok"].toBool() && info["version"].isString() && info["api"].isNumber();
}

bool pluginEnabled(const std::string &ini, const std::string &path)
{
	std::string section;
	for(const std::string &line : splitLines(ini).items)
	{
		std::string name;
		if(sectionHeader(line, &name))
		{
			section = name;
			continue;
		}
		PluginLine plugin;
		if(section == "default" && parsePluginLine(line, &plugin) && plugin.path == path)
			return plugin.value.empty() || plugin.value == "true" || plugin.value == "1";
	}
	return false;
}

std::string pluginSet(const std::string &ini, const std::string &path, bool enabled)
{
	Lines lines = splitLines(ini);
	const std::string wanted = path + (enabled ? "=true" : "=false");
	std::string section;
	int defaultStart = -1;
	int defaultEnd = -1; // one past its last non-blank line
	for(size_t i = 0; i < lines.items.size(); ++i)
	{
		std::string name;
		if(sectionHeader(lines.items[i], &name))
		{
			section = name;
			if(name == "default")
				defaultStart = defaultEnd = static_cast<int>(i) + 1;
			continue;
		}
		if(section != "default")
			continue;
		if(!trim(lines.items[i]).empty())
			defaultEnd = static_cast<int>(i) + 1;
		PluginLine plugin;
		if(parsePluginLine(lines.items[i], &plugin) && plugin.path == path)
		{
			if(trim(lines.items[i]) == wanted)
				return ini;
			lines.items[i] = wanted;
			return joinLines(lines);
		}
	}
	if(!enabled)
		return ini;
	if(defaultStart < 0)
	{
		// No "[default]" yet: it goes first, so it reads as the file's start.
		std::vector<std::string> head = { "[default]", wanted };
		if(!lines.items.empty())
			head.emplace_back();
		lines.items.insert(lines.items.begin(), head.begin(), head.end());
	}
	else
		lines.items.insert(lines.items.begin() + defaultEnd, wanted);
	return joinLines(lines);
}

std::string pluginRename(const std::string &ini, const std::string &from, const std::string &to)
{
	Lines lines = splitLines(ini);
	bool changed = false;
	for(std::string &line : lines.items)
	{
		PluginLine plugin;
		if(parsePluginLine(line, &plugin) && plugin.path == from)
		{
			line = to + (plugin.value.empty() ? std::string() : "=" + plugin.value);
			changed = true;
		}
	}
	return changed ? joinLines(lines) : ini;
}

std::string pluginRemove(const std::string &ini, const std::string &path)
{
	Lines lines = splitLines(ini);
	std::vector<std::string> kept;
	for(const std::string &line : lines.items)
	{
		PluginLine plugin;
		if(parsePluginLine(line, &plugin) && plugin.path == path)
			continue;
		kept.push_back(line);
	}
	if(kept.size() == lines.items.size())
		return ini;
	lines.items = kept;
	return joinLines(lines);
}

} // namespace payloads
} // namespace orbislink
