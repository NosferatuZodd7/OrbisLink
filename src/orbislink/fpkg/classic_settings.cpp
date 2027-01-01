// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/classic_settings.h"

#include "orbislink/common/tr.h"
#include "orbislink/fpkg/classic_known_games.h"

#include <algorithm>
#include <bitset>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace orbislink::fpkg {

namespace {

namespace fs = std::filesystem;

// The games added by hand; the others are in classic_known_games.h.
const KnownGame kOwnSettings[] = {
	// Digimon Rumble Arena 2 / Battle Chronicle: with floats clamped its menus
	// turn by themselves and nothing can be chosen. Tried on a PS4, as the
	// config's first line. Also in the PS4 developer wiki's compatibility list,
	// and PCSX2 needs the like of it for the same four discs.
	{"SLUS-21067 SLES-52631 SLPS-25383 SLKA-25254", false, "--fpu-no-clamping=1\n"},
	// Digimon World 4: stops after the PS2 logo. From the same list, for the
	// American and European discs; not tried by us. Its Japanese disc is in no
	// report, and the list's speed settings for this game are left out.
	{"SLUS-20836 SLES-53405", false, "--vu1=jit-sync\n"},
};

// The version of the scripts' interface each emulator has, in tenths: "Jak
// v2" 2.2, "Rogue v1" 0.1. One that is asked for more stops.
constexpr int kJakApi = 22, kOldestApi = 1;

const KnownGame *findIn(const KnownGame *begin, const KnownGame *end, const std::string &serial)
{
	if(serial.size() != 10) // "SLUS-20946"
		return nullptr;
	const KnownGame *found = std::find_if(begin, end,
		[&](const KnownGame &g) { return std::strstr(g.serials, serial.c_str()) != nullptr; });
	return found == end ? nullptr : found;
}

const KnownGame *knownSettings(const std::string &serial)
{
	const KnownGame *own = findIn(std::begin(kOwnSettings), std::end(kOwnSettings), serial);
	return own ? own : findIn(std::begin(kKnownSettings), std::end(kKnownSettings), serial);
}

const KnownGame *knownScript(const std::string &serial)
{
	return findIn(std::begin(kKnownScripts), std::end(kKnownScripts), serial);
}

std::string lower(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string trim(const std::string &s)
{
	const size_t first = s.find_first_not_of(" \t\r\n");
	return first == std::string::npos ? std::string() : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

bool isJak(const std::string &emulatorDir)
{
	return lower(fs::u8path(emulatorDir).filename().u8string()) == "jak v2";
}

// "--gs-uprender" of "--gs-uprender=2x2"; empty for a comment.
std::string optionName(const std::string &line)
{
	const std::string t = trim(line);
	return t.rfind("--", 0) == 0 ? trim(t.substr(0, t.find('='))) : std::string();
}

// Options that add up instead of replacing each other: one of the known games
// has two address ranges, and Sony's own configs several hooks.
bool mayRepeat(const std::string &name)
{
	static const std::string range = "-range";
	return name == "--ee-hook"
		|| (name.size() > range.size() && name.compare(name.size() - range.size(), range.size(), range) == 0);
}

// Puts the option in the place of the one there is, else at `position`, which
// moves past it.
void setOption(std::vector<std::string> *config, const std::string &line, size_t *position)
{
	const std::string name = optionName(line);
	const auto same = [&](const std::string &l) { return mayRepeat(name) ? trim(l) == line : optionName(l) == name; };
	const auto first = std::find_if(config->begin(), config->end(), same);
	if(first != config->end())
	{
		*first = line;
		config->erase(std::remove_if(first + 1, config->end(), same), config->end());
		return;
	}
	config->insert(config->begin() + static_cast<std::ptrdiff_t>(*position), line);
	++*position;
}

void appendOption(std::vector<std::string> *config, const std::string &line)
{
	size_t end = config->size();
	setOption(config, line, &end);
}

void removeOption(std::vector<std::string> *config, const std::string &name)
{
	config->erase(std::remove_if(config->begin(), config->end(),
					  [&](const std::string &l) { return optionName(l) == name; }),
		config->end());
}

// The start of a long line, cut between two characters: enough to find it.
std::string shortened(const std::string &text)
{
	if(text.size() <= 80)
		return text;
	size_t shown = 60;
	while(shown > 0 && (text[shown] & 0xC0) == 0x80)
		--shown;
	return text.substr(0, shown) + "…";
}

// The line as the config wants it ("--name=value"), or empty with why.
std::string checkedLine(const std::string &text, std::string *error)
{
	const auto notOne = [&] {
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"Write one setting of the emulator on each line, such as --gs-uprender=2x2. This is not one")) + ": "
				+ shortened(text);
		return std::string();
	};
	const size_t equals = text.find('=');
	const std::string name = trim(text.substr(0, equals));
	if(name.size() < 3 || name.compare(0, 2, "--") != 0 || name[2] == '-'
		|| !std::all_of(name.begin(), name.end(),
			[](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '-' || c == '_'); }))
		return notOne();
	std::string line = name, given;
	if(equals != std::string::npos)
	{
		const std::string value = trim(text.substr(equals + 1));
		const bool quoted = value.size() >= 2 && value.front() == '"' && value.back() == '"';
		const std::string inside = quoted ? value.substr(1, value.size() - 2) : value;
		if(value.empty() || inside.find('"') != std::string::npos
			|| std::any_of(inside.begin(), inside.end(), [&](unsigned char c) { return c < 32 || c == 127; })
			|| (!quoted && (inside.find_first_of(" \t") != std::string::npos || inside.find("--") != std::string::npos)))
			return notOne();
		line += "=" + value;
		given = inside;
	}
	const std::string key = lower(name);
	if(key == "--rom" || key == "--ps2-title-id" || key == "--max-disc-num" || key.rfind("--image", 0) == 0
		|| key.rfind("--path-", 0) == 0)
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"The game would not start without the value OrbisLink gives this setting. Remove its line")) + ": " + shortened(name);
		return {};
	}
	// The PS1 emulator stops at a serial or a region of any other length.
	const size_t length = key == "--ps1-title-id" ? 9 : key == "--region" ? 4 : 0;
	if(length != 0 && given.size() != length)
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"The emulator stops at a value of this length: a serial has 9 characters (SLES12345) and a region 4 (SCEE)"))
				+ ": " + shortened(line);
		return {};
	}
	// It takes the place of the key found, so it has to be one: the emulator takes no other.
	const std::string digits = given.compare(0, 2, "0x") == 0 ? given.substr(2) : given;
	if(key == "--libcrypt"
		&& (digits.empty() || digits.size() > 4 || digits.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos
			|| std::bitset<16>(std::strtoul(digits.c_str(), nullptr, 16)).count() != 8))
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"This is not a LibCrypt key: it is a hexadecimal number with eight bits set (8EE2). Without this line, the key of "
				"the .sbi is used"))
				+ ": " + shortened(line);
		return {};
	}
	return line;
}

// A comment after a setting: "--vu1=jit-sync   # black screen".
std::string withoutComment(const std::string &line)
{
	bool quoted = false;
	for(size_t i = 0; i < line.size(); ++i)
	{
		quoted = quoted != (line[i] == '"');
		if(line[i] == '#' && !quoted && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t'))
			return line.substr(0, i);
	}
	return line;
}

// What a line of the user's asks for.
std::string cleanLine(std::string raw)
{
	// A web page's spaces may be of the kind that does not break (U+00A0).
	for(size_t at; (at = raw.find("\xC2\xA0")) != std::string::npos;)
		raw.replace(at, 2, " ");
	return trim(withoutComment(raw));
}

bool applyUserLines(const std::vector<std::string> &lines, std::vector<std::string> *config, std::string *error)
{
	for(const std::string &raw : lines)
	{
		const std::string text = cleanLine(raw);
		if(text.empty())
			continue;
		const std::string line = checkedLine(text, error);
		if(line.empty())
			return false;
		appendOption(config, line);
	}
	return true;
}

// A file in the root folder of a disc image (ISO 9660): that is all it takes
// to find a PS2 game's program, and the 16:9 patches, whose file is an ISO too
// (3,700 scripts in one folder). Nothing in the image is trusted: a read past
// its end fails, and no length is followed beyond a limit.
class RootFolder
{
public:
	explicit RootFolder(const fs::path &path, uint32_t sectorSize = 2048, uint32_t dataOffset = 0)
		: file_(path, std::ios::binary), sectorSize_(sectorSize), dataOffset_(dataOffset)
	{
	}

	// The file's bytes, a sector at a time, to `sink`; false when it is not
	// there, is longer than `limit` or cannot be read whole.
	template<typename Sink>
	bool read(const std::string &name, uint32_t limit, Sink sink)
	{
		uint8_t s[2048];
		if(!sector(16, s) || std::memcmp(s, "\1CD001", 6) != 0)
			return false;
		uint32_t lba = le32(s + 156 + 2);
		uint32_t left = std::min<uint32_t>(le32(s + 156 + 10), 1u << 20);
		uint32_t size = 0;
		bool found = false;
		for(; !found && left > 0; left -= std::min<uint32_t>(left, 2048), ++lba)
		{
			if(!sector(lba, s))
				return false;
			// A record is 33 bytes, then its name; none crosses a sector.
			for(size_t at = 0; at + 34 <= sizeof s && s[at] >= 34 && at + s[at] <= sizeof s; at += s[at])
			{
				const uint8_t *record = s + at;
				const std::string entry(reinterpret_cast<const char *>(record + 33),
					std::min<size_t>(record[32], record[0] - 33u));
				if(entry.substr(0, entry.find(';')) != name)
					continue;
				found = true;
				lba = le32(record + 2) - 1; // the loop's step makes it right
				size = le32(record + 10);
				break;
			}
		}
		if(!found || size == 0 || size > limit)
			return false;
		for(uint32_t done = 0; done < size; done += 2048, ++lba)
		{
			if(!sector(lba, s) || !sink(s, std::min<uint32_t>(size - done, 2048)))
				return false;
		}
		return true;
	}

private:
	static uint32_t le32(const uint8_t *p)
	{
		return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
	}

	bool sector(uint32_t lba, uint8_t *out)
	{
		file_.clear();
		file_.seekg(static_cast<std::streamoff>(uint64_t(lba) * sectorSize_ + dataOffset_));
		file_.read(reinterpret_cast<char *>(out), 2048);
		return static_cast<bool>(file_);
	}

	std::ifstream file_;
	uint32_t sectorSize_;
	uint32_t dataOffset_;
};

// The CRC PCSX2 knows a game by, which the patches are named after: every
// 32-bit word of the game's program XORed together (ElfObject::GetCRC).
bool programCrc(const DiscInfo &disc, uint32_t *crc)
{
	if(disc.serial.size() != 10)
		return false;
	// "SLUS-20946" starts SLUS_209.46.
	const std::string name = disc.serial.substr(0, 4) + "_" + disc.serial.substr(5, 3) + "." + disc.serial.substr(8);
	*crc = 0;
	bool first = true;
	// The PS2 has 32 MB of memory: twice that is no program.
	return RootFolder(fs::u8path(disc.path), disc.sectorSize, disc.dataOffset)
		.read(name, 64u << 20, [&](const uint8_t *data, uint32_t size) {
			if(first && (size < 4 || std::memcmp(data, "\177ELF", 4) != 0))
				return false;
			first = false;
			for(uint32_t i = 0; i + 4 <= size; i += 4)
				*crc ^= uint32_t(data[i]) | (uint32_t(data[i + 1]) << 8) | (uint32_t(data[i + 2]) << 16)
					| (uint32_t(data[i + 3]) << 24);
			return true;
		});
}

// The disc's 16:9 patch from the emulator files the user downloaded.
bool widescreenPatch(const DiscInfo &disc, const EmulatorInfo &emulators, GamePatch *patch)
{
	std::error_code ec;
	const fs::path patches = fs::u8path(emulators.configsDir) / "widescreen.dat";
	uint32_t crc = 0;
	if(emulators.configsDir.empty() || disc.platform != "ps2" || !fs::is_regular_file(patches, ec)
		|| !programCrc(disc, &crc))
		return false;
	char name[16];
	std::snprintf(name, sizeof name, "%08X.LUA", static_cast<unsigned>(crc));
	std::string script;
	return RootFolder(patches).read(name, 1u << 20,
			   [&](const uint8_t *data, uint32_t size) {
				   script.append(reinterpret_cast<const char *>(data), size);
				   return true;
			   })
		&& readWidescreenScript(script, crc, patch);
}

// The two games whose script turns on a 16:9 of their own.
bool hasOwnWidescreen(const DiscInfo &disc)
{
	return disc.serial == "SCUS-97399" || disc.serial == "SCUS-97481";
}

const GamePatch *findPatch(const std::vector<GamePatch> &patches, const std::string &name)
{
	const auto at = std::find_if(patches.begin(), patches.end(),
		[&](const GamePatch &p) { return p.kind != GamePatch::Kind::Widescreen && p.name == name; });
	return at == patches.end() ? nullptr : &*at;
}

const GamePatch *findWidescreen(const std::vector<GamePatch> &patches)
{
	return !patches.empty() && patches[0].kind == GamePatch::Kind::Widescreen ? &patches[0] : nullptr;
}

std::string hexKey(uint16_t key)
{
	char text[8];
	std::snprintf(text, sizeof text, "%04X", static_cast<unsigned>(key));
	return text;
}

// A key for each disc: the PS1 emulator reads the option once after a disc goes
// in, when the game first asks where it is on the disc. A change from its menu
// starts it again with the other disc; the hook runs long before that question.
// It runs every script in scripts/, and counts the discs from 1. One without
// these functions would stop at the call: the first disc's key is left then.
std::string keyScript(const DiscInfo &disc)
{
	std::string keys;
	const auto add = [&keys](size_t number, uint16_t key) {
		if(key != 0)
			keys += (keys.empty() ? "[" : ", [") + std::to_string(number) + "]=\"" + hexKey(key) + "\"";
	};
	add(1, disc.libcrypt);
	for(size_t i = 0; i < disc.moreDiscs.size(); ++i)
		add(i + 2, disc.moreDiscs[i].libcrypt);
	return "if not (EM_GetDiscId and EM_SetSettingCli and EM_AddVsyncHook) then return end\nlocal keys = {" + keys + "}\nlocal last\n"
		"EM_AddVsyncHook(function()\n\tlocal disc = EM_GetDiscId()\n\tif disc == last then return end\n\tlast = disc\n"
		"\tif keys[disc] then EM_SetSettingCli(\"--libcrypt=\" .. keys[disc]) end\nend)\n";
}

// The emulator runs patches/<serial>_config.lua by itself, once its config
// says where patches/ is: "Jak v2" ships that line as a comment. False when
// the user put one in the emulator's folder: that one stays.
bool addScript(const DiscInfo &disc, const std::string &script, std::vector<std::string> *config, PkgRequest *request)
{
	PkgSource file;
	file.targetPath = "patches/" + disc.serial + "_config.lua";
	if(std::any_of(request->files.begin(), request->files.end(),
		   [&](const PkgSource &s) { return s.targetPath == file.targetPath; }))
		return false;
	file.data.assign(script.begin(), script.end());
	request->files.push_back(std::move(file));
	const std::string path = "--path-patches=\"/app0/patches\"";
	const auto off = std::find(config->begin(), config->end(), "#" + path);
	if(off != config->end())
		*off = path;
	else
		appendOption(config, path);
	return true;
}

} // namespace

bool hasKnownSettings(const std::string &serial)
{
	return knownSettings(serial) || knownScript(serial);
}

std::string patchFileName(const DiscInfo &disc)
{
	uint32_t crc = 0;
	if(disc.platform != "ps2" || !programCrc(disc, &crc))
		return {};
	char name[24];
	std::snprintf(name, sizeof name, "_%08X.pnach", static_cast<unsigned>(crc));
	return disc.serial + name;
}

std::vector<GamePatch> discPatches(const DiscInfo &disc, const EmulatorInfo &emulators, const std::string &pnach)
{
	std::vector<GamePatch> wide, others;
	for(GamePatch &patch : readPnach(pnach))
		(patch.kind == GamePatch::Kind::Widescreen ? wide : others).push_back(std::move(patch));
	if(wide.empty() && !widescreenPatch(disc, emulators, &wide.emplace_back()))
		wide.clear();
	if(!wide.empty() && !hasOwnWidescreen(disc))
	{
		if(wide[0].name.empty())
			wide[0].name = "16:9"; // the scripts of the emulator files have no name
		others.insert(others.begin(), std::move(wide[0]));
	}
	return others;
}

std::string clashOf(const std::vector<GamePatch> &offered, const ClassicOptions &options)
{
	std::vector<const GamePatch *> chosen = {options.widescreen ? findWidescreen(offered) : nullptr};
	for(const std::string &name : options.patches)
		chosen.push_back(findPatch(offered, name));
	for(size_t i = 0; i < chosen.size(); ++i)
		for(size_t k = i + 1; k < chosen.size(); ++k)
			if(chosen[i] && chosen[k] && patchesClash(*chosen[i], *chosen[k]))
				return std::string(QT_TRANSLATE_NOOP("Messages",
					"These two patches change the same place in the game. Use one or the other")) + ": "
					+ chosen[i]->name + ", " + chosen[k]->name;
	return {};
}

bool keysDiffer(const DiscInfo &disc)
{
	uint16_t key = disc.libcrypt;
	for(const DiscInfo &other : disc.moreDiscs)
	{
		if(key != 0 && other.libcrypt != 0 && other.libcrypt != key)
			return true;
		key = key != 0 ? key : other.libcrypt;
	}
	return false;
}

bool hasOwnKey(const std::vector<std::string> &lines)
{
	return std::any_of(lines.begin(), lines.end(),
		[](const std::string &line) { return optionName(cleanLine(line)) == "--libcrypt"; });
}

bool readUserScript(const std::string &path, std::string *script, std::string *error)
{
	constexpr size_t limit = 1u << 20;
	std::ifstream in(fs::u8path(path), std::ios::binary);
	std::string text(limit + 1, '\0');
	in.read(&text[0], static_cast<std::streamsize>(text.size()));
	text.resize(static_cast<size_t>(in.gcount()));
	// The emulator stops at a mark before the first word.
	if(text.compare(0, 3, "\xEF\xBB\xBF") == 0)
		text.erase(0, 3);
	if(text.empty() || text.size() > limit || text.find('\0') != std::string::npos)
	{
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages",
				"this is not a Lua script that can be read (a text file, 1 MB at most)")) + ": "
				+ fs::u8path(path).filename().u8string();
		return false;
	}
	*script = std::move(text);
	return true;
}

std::vector<std::string> unknownOptions(const std::string &ps1Dir, const std::vector<std::string> &lines)
{
	std::vector<std::string> names, unknown;
	for(const std::string &line : lines)
	{
		const std::string name = optionName(cleanLine(line));
		if(!name.empty())
			names.push_back(name);
	}
	if(names.empty() || ps1Dir.empty())
		return unknown;
	std::ifstream in(fs::u8path(ps1Dir) / "eboot.bin", std::ios::binary);
	const std::string program((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const auto has = [&](const std::string &name) {
		for(size_t at = program.find(name); at != std::string::npos; at = program.find(name, at + 1))
		{
			const unsigned char next = at + name.size() < program.size()
				? static_cast<unsigned char>(program[at + name.size()]) : 0;
			if(next > 127 || (!std::isalnum(next) && next != '-' && next != '_'))
				return true;
		}
		return false;
	};
	// An encrypted program shows none of its names.
	if(!has("--image"))
		return unknown;
	std::copy_if(names.begin(), names.end(), std::back_inserter(unknown), [&](const std::string &n) { return !has(n); });
	return unknown;
}

std::string ps2EmulatorFor(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options)
{
	const auto chosen = emulators.ps2Dirs.find(options.emulator);
	if(chosen != emulators.ps2Dirs.end())
		return chosen->second;
	const KnownGame *settings = options.knownSettings ? knownSettings(disc.serial) : nullptr;
	const KnownGame *script = options.knownSettings ? knownScript(disc.serial) : nullptr;
	if((settings && settings->jakOnly) || (script && script->jakOnly))
		for(const auto &emulator : emulators.ps2Dirs)
			if(isJak(emulator.second))
				return emulator.second;
	return emulators.ps2Dir;
}

bool applyPs2Settings(const DiscInfo &disc, const EmulatorInfo &emulators, const ClassicOptions &options,
	std::vector<std::string> *config, PkgRequest *request, std::string *error, std::vector<std::string> *leftOut,
	std::vector<std::string> *notes)
{
	const bool jak = isJak(ps2EmulatorFor(disc, emulators, options));
	const KnownGame *settings = options.knownSettings ? knownSettings(disc.serial) : nullptr;
	if(settings && (jak || !settings->jakOnly))
	{
		// First in the config, where Digimon Rumble Arena 2's was tried.
		size_t top = 0;
		std::istringstream lines(settings->text);
		for(std::string line; std::getline(lines, line);)
			setOption(config, line, &top);
	}
	// Its own script first: nothing takes the place of that one.
	std::vector<const GamePatch *> parts;
	const KnownGame *script = options.knownSettings ? knownScript(disc.serial) : nullptr;
	const GamePatch own = script ? ownScript(script->text) : GamePatch();
	if(script && own.api <= (jak ? kJakApi : kOldestApi))
		parts.push_back(&own);
	else if(script)
		notes->push_back(QT_TRANSLATE_NOOP("Messages",
			"the script known to help this game needs the emulator \"Jak v2\", and was left out"));
	std::vector<GamePatch> offered;
	if(options.widescreen || !options.patches.empty())
		offered = discPatches(disc, emulators, options.pnach);
	std::vector<std::string> chosen; // by name
	const auto choose = [&](const std::string &name, const GamePatch *patch) {
		if(!patch)
			leftOut->push_back(std::string(QT_TRANSLATE_NOOP("Messages",
				"this patch was not found for this disc, and was left out")) + ": " + name);
		else if(std::any_of(parts.begin(), parts.end(), [&](const GamePatch *p) { return patchesClash(*p, *patch); }))
			leftOut->push_back(std::string(QT_TRANSLATE_NOOP("Messages",
				"this patch changes the same place in the game as another, and was left out")) + ": " + name);
		else
		{
			parts.push_back(patch);
			chosen.push_back(name);
		}
	};
	if(options.widescreen && !(script && hasOwnWidescreen(disc)))
		choose("16:9", findWidescreen(offered));
	for(const std::string &name : options.patches)
		choose(name, findPatch(offered, name));
	if(!parts.empty() && !addScript(disc, chosen.empty() ? script->text : joinPatches(parts), config, request))
		for(const std::string &name : chosen)
			leftOut->push_back(std::string(QT_TRANSLATE_NOOP("Messages",
				"the emulator's folder has a script of yours for this game, and this patch was left out")) + ": " + name);
	if(options.displayMode == "full" || options.displayMode == "4:3" || options.displayMode == "16:9")
		appendOption(config, "--host-display-mode=" + options.displayMode);
	return applyUserLines(options.configLines, config, error);
}

bool applyPs1Settings(const DiscInfo &disc, const ClassicOptions &options, std::vector<std::string> *config,
	PkgRequest *request, std::string *error, std::vector<std::string> *leftOut)
{
	uint16_t key = disc.libcrypt;
	for(const DiscInfo &other : disc.moreDiscs)
		key = key != 0 ? key : other.libcrypt;
	if(key != 0)
		appendOption(config, "--libcrypt=" + hexKey(key));
	if(keysDiffer(disc) && !hasOwnKey(options.configLines))
	{
		PkgSource file;
		file.targetPath = "scripts/orbislink-libcrypt.lua";
		const std::string text = keyScript(disc);
		file.data.assign(text.begin(), text.end());
		request->files.push_back(std::move(file));
	}
	if(options.sixtyHertz && disc.video == "PAL")
		appendOption(config, "--gpu-scanout-fps-override=60");
	if(options.skipLogos)
		appendOption(config, "--bios-hide-sce-osd=1");
	if(!options.script.empty())
	{
		PkgSource file;
		file.targetPath = "scripts/" + disc.titleId + ".lua";
		std::string text, why;
		if(!readUserScript(options.script, &text, &why))
			leftOut->push_back(why);
		else if(std::any_of(request->files.begin(), request->files.end(),
					[&](const PkgSource &s) { return s.targetPath == file.targetPath; }))
			leftOut->push_back(QT_TRANSLATE_NOOP("Messages",
				"the emulator's folder already has a script for this game: the one chosen was left out"));
		else
		{
			file.data.assign(text.begin(), text.end());
			request->files.push_back(std::move(file));
		}
	}
	const std::string stick = "--sim-analog-pad", analog = "--ctlanalog";
	if(options.pad == "stick")
		appendOption(config, stick + "=0x2020");
	else if(options.pad == "analog")
		appendOption(config, analog + "=on");
	if(!applyUserLines(options.configLines, config, error))
		return false;
	// Never both: one stands in for the analog pad the other gives. The last
	// one asked for stays.
	const auto last = std::find_if(config->rbegin(), config->rend(),
		[&](const std::string &l) { return optionName(l) == stick || optionName(l) == analog; });
	if(last != config->rend())
		removeOption(config, optionName(*last) == stick ? analog : stick);
	return true;
}

} // namespace orbislink::fpkg
