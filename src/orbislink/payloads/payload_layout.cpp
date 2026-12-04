// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/payloads/payload_layout.h"

#include "orbislink/common/tr.h"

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

bool isComment(const std::string &line)
{
	const std::string t = trim(line);
	return t.empty() || t[0] == '#' || t[0] == ';';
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
	// Its types: "x.elf", "x.bin", "x.self", "x.prx"…
	for(bool again = true; again;)
	{
		again = false;
		for(const char *ext : { ".elf", ".bin", ".self", ".prx", ".sprx", ".lua", ".jar", ".js", ".so" })
		{
			const std::string e(ext);
			if(key.size() > e.size() && key.compare(key.size() - e.size(), e.size(), e) == 0)
			{
				key.resize(key.size() - e.size());
				again = true;
			}
		}
	}
	// Then a version at the end, after "-", "_", " " or ".": "-2.5b",
	// "_v1.10", " 1.0", "_v2.4b18.3" — a "v" or a dot in it, so "_30_fps"
	// stays part of the name.
	static const std::regex version(R"(^(.+?)[-_ .](v\d+(\.\d+)*[a-z]*\d*(\.\d+)*|\d+(\.\d+)+[a-z]*\d*(\.\d+)*)$)");
	std::smatch found;
	if(std::regex_match(key, found, version))
		key = found[1].str();
	return key;
}

namespace {


// GoldHEN's own plugins (GoldHEN_Plugins_Repository), then the payloads
// people keep on a PS4 and a PS5. What they do, in a line. The sources are
// the projects' own pages, as their READMEs and releases were read in
// December 2026; firmware ranges are the authors' own words.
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
	{ "etahen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "etaHEN: the PS5's homebrew enabler (FTP, the package installer, cheats, plugins)."), "" },
	{ "kstuff|kstuff-lite", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Kernel patches that let fake packages (fPKG) run, and turn on the debug settings."), "" },
	{ "elfldr|elf-loader|elfloader", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "The ELF loader: it takes payloads on port 9021."), "" },
	{ "shadowmountplus|shadowmount", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Mounts game images, and puts homebrew app folders on the home screen."), "" },
	// Ctn's original; ps5debug-NG has an entry of its own below.
	{ "ps5debug", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A debugger for PS5 cheat tools."), "" },
	// ps5-payload-dev/klogsrv README: /dev/klog to TCP 3232, PS4 and PS5.
	{ "klogsrv|klog", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Sends the kernel's log over the network."), "https://github.com/ps5-payload-dev/klogsrv" },
	{ "byepervisor", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Lifts the hypervisor's protections, on the early firmwares it works on."), "" },
	{ "titan-core|titan core|titan_core", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Starts installed PS5 fake packages on firmware up to 13.60, with "
		"kstuff-lite and ShadowMountPlus inside: load it alone, not with them or Kraken Mount. Experimental."),
		"https://github.com/devchmod/TITAN-CORE" },
	{ "gdbsrv", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "A GDB debugging server on the console."), "" },
	{ "offact", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Activates a PSN account on the console offline."), "" },
	// Pharaoh2k/ps5debug-NG README: command server on TCP 744, wire-compatible
	// with ps5debug 1.0b5, its firmware table 3.00–13.60.
	{ "ps5debug-ng|ps5debug_ng", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "ps5debug-NG: a debugger for PS5 cheat tools that works with ps5debug's clients "
		"(port 744). Its authors list firmware 3.00 to 13.60."), "https://github.com/Pharaoh2k/ps5debug-NG" },
	// aydencharles/onionHEN README: no kernel exploit; elfldr on 9021 first,
	// the user's own kstuff before it, then its own loader on 9020.
	{ "onionhen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "OnionHEN: a PS5 homebrew enabler with a Toolbox in the settings (payloads, plugins, cheats). "
		"Load your own kstuff first; afterwards it takes payloads on port 9020."),
		"https://github.com/aydencharles/onionHEN" },
	// Michele-M-Media/HYPERHEN README: built on OnionHEN, exact firmware
	// profiles only (1.00–13.60 as listed), "unsupported ... fail closed".
	{ "hyperhen", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "HyperHEN: a PS5 homebrew enabler built on OnionHEN. It runs only on the exact firmwares "
		"its page lists and refuses the others; afterwards it takes payloads on port 9020."),
		"https://github.com/Michele-M-Media/HYPERHEN" },
	// ntfargo/Relapse-Exploit README: a browser (WebKit) then kernel exploit
	// for 7.00–13.60 that leaves the ELF loader on 9021. Not a PC payload.
	{ "relapse|relapse-exploit", QT_TRANSLATE_NOOP("orbislink::PayloadsController", "Relapse: the PS5 exploit for firmware 7.00 to 13.60. It runs from the console's "
		"web browser, not from a PC, and leaves the ELF loader on port 9021. It can take several tries and may "
		"hang the console."), "https://github.com/ntfargo/Relapse-Exploit" },
};


} // namespace

const KnownPayload *knownPayload(const std::string &fileName)
{
	const std::string key = payloadKey(fileName);
	if(key.empty())
		return nullptr;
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
			start = end + 1;
		}
	}
	return nullptr;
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
		{ "etahen-payloads", "/data/etaHEN/payloads", { ".elf", ".bin" }, AutoStart::Marker, "", "" },
		{ "etahen-plugins", "/data/etaHEN/plugins", { ".plugin", ".elf" }, AutoStart::Marker, "", "" },
		{ "autoloader", "/data/ps5_autoloader", { ".elf", ".bin", ".lua", ".js", ".jar" }, AutoStart::List,
			"/data/ps5_autoloader/autoload.txt", "" },
		{ "pldmgr", "/data/pldmgr/payloads", { ".elf", ".bin" }, AutoStart::List, "/data/pldmgr/autoload.txt", "",
			true },
	};
}

std::vector<std::string> configFiles(Kind kind)
{
	if(kind == Kind::Ps4)
		return { "/data/GoldHEN/plugins.ini" };
	return { "/data/etaHEN/config.ini", "/data/ps5_autoloader/autoload.txt", "/data/pldmgr/autoload.txt",
		"/data/pldmgr/pldmgr_config.txt" };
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
