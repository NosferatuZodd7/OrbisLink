// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/game_patch.h"

#include "orbislink/fpkg/cue_sheet.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <set>
#include <sstream>

namespace orbislink::fpkg {

namespace {

// A game's memory: the PS2 has 32 MB, and what is below is its kernel's.
constexpr uint32_t kGameStart = 0x80000, kGameEnd = 0x02000000;

std::string trim(const std::string &s)
{
	const size_t first = s.find_first_not_of(" \t\r\n");
	return first == std::string::npos ? std::string() : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

std::string lower(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string withoutMark(const std::string &text)
{
	return text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? text.substr(3) : text;
}

// One to eight hexadecimal digits and nothing else.
bool readHex(const std::string &text, uint32_t *value)
{
	if(text.empty() || text.size() > 8
		|| !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
		return false;
	*value = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 16));
	return true;
}

// A place the game keeps `size` bytes at.
bool isInGame(uint32_t address, uint32_t size)
{
	return address >= kGameStart && address < kGameEnd && address % size == 0;
}

void noteWrite(GamePatch *patch, uint32_t address, uint32_t size, uint32_t value)
{
	for(uint32_t i = 0; i < size; ++i)
	{
		const int byte = static_cast<int>((value >> (8 * i)) & 0xFF);
		const auto at = patch->bytes.emplace(address + i, byte).first;
		if(at->second != byte)
			at->second = -1;
	}
}

// "w32(0x123450,0x3C013F40)": joinPatches() says what it is. Empty for a
// place that is not the game's.
std::string writeCall(GamePatch *patch, uint32_t address, uint32_t size, uint32_t value)
{
	if(!isInGame(address, size))
		return {};
	if(size < 4)
		value &= (1u << (8 * size)) - 1;
	noteWrite(patch, address, size, value);
	char text[64];
	std::snprintf(text, sizeof text, "w%u(0x%X,0x%X)", static_cast<unsigned>(8 * size), static_cast<unsigned>(address),
		static_cast<unsigned>(value));
	return text;
}

// A "patch=" line: when it applies (0 once, as the game starts; 1 every
// frame; 2 both; 3 as 0), where, and what.
struct Line
{
	int place = 0;
	uint32_t size = 0; // in bytes; 0 for an "extended" code, which says so itself
	uint32_t address = 0;
	uint32_t data = 0;
};

bool readLine(const std::string &text, Line *line)
{
	std::vector<std::string> field;
	std::istringstream in(text + ","); // or a last field with nothing in it goes unseen
	for(std::string f; std::getline(in, f, ',');)
		field.push_back(trim(f));
	if(field.size() != 5 || field[0].size() != 1 || field[0][0] < '0' || field[0][0] > '3' || field[1] != "EE"
		|| !readHex(field[2], &line->address) || !readHex(field[4], &line->data))
		return false;
	line->place = field[0][0] - '0';
	static const std::map<std::string, uint32_t> sizes = {{"byte", 1}, {"short", 2}, {"word", 4}, {"extended", 0}};
	const auto size = sizes.find(field[3]);
	if(size == sizes.end())
		return false;
	line->size = size->second;
	return true;
}

// An "extended" code is a cheat device's: its first digit says what it does.
// D and E are conditions, and one that fails skips the extended lines after
// it; the plain lines are never skipped.
// False when a line has no counterpart.
bool translateLines(const std::vector<Line> &lines, int place, GamePatch *patch, std::string *out)
{
	const auto isCondition = [](const Line &l) { return l.size == 0 && (l.address >> 28 == 0xD || l.address >> 28 == 0xE); };
	const bool conditions = std::any_of(lines.begin(), lines.end(),
		[&](const Line &l) { return l.place == place && isCondition(l); });
	if(conditions)
		*out += "local s=0\n";
	for(const Line &line : lines)
	{
		if(line.place != place)
			continue;
		const uint32_t code = line.address >> 28;
		std::string what;
		if(line.size != 0)
		{
			// The places 0, 2, 8 and A are views of the same memory.
			const bool view = code == 0 || code == 2 || code == 8 || code == 0xA;
			what = writeCall(patch, view ? line.address & 0x1FFFFFFF : line.address, line.size, line.data);
		}
		else if(code <= 2)
			what = writeCall(patch, line.address & 0x0FFFFFFF, 1u << code, line.data);
		else if(isCondition(line))
		{
			// D: address, then lines, size, test and value. E: the same in other places.
			const bool e = code == 0xE;
			const uint32_t address = (e ? line.data : line.address) & 0x0FFFFFFF;
			const uint32_t skipped = e ? (line.address >> 16) & 0xFF : line.data >> 24;
			const uint32_t narrow = e ? (line.address >> 24) & 0xF : (line.data >> 16) & 0xF;
			const uint32_t test = e ? line.data >> 28 : (line.data >> 20) & 0xF;
			const uint32_t value = (e ? line.address : line.data) & (narrow == 1 ? 0xFF : 0xFFFF);
			// What is asked for, the value and what follows it, by the test's number.
			static const char *const tests[][2] = {{"==", ""}, {"~=", ""}, {"<", ""}, {">", ""}, {"&", "==0"}, {"&", "~=0"}};
			if(narrow > 1 || test >= std::size(tests) || !isInGame(address, narrow == 1 ? 1 : 2))
				return false;
			char text[128];
			std::snprintf(text, sizeof text, "if not ((eeObj.ReadMem%d(0x%X)%s%u)%s) then s=%u end", narrow == 1 ? 8 : 16,
				static_cast<unsigned>(address), tests[test][0], static_cast<unsigned>(value), tests[test][1],
				static_cast<unsigned>(std::max<uint32_t>(skipped, 1)));
			what = text;
		}
		if(what.empty())
			return false;
		*out += (conditions && line.size == 0 ? "if s>0 then s=s-1 else " + what + " end" : what) + "\n";
	}
	return true;
}

bool translate(const std::vector<Line> &lines, GamePatch *patch)
{
	// As PCSX2 goes through them: 0, 2 and 3 once, then 1 and 2 every frame.
	std::string start, frame;
	if(!translateLines(lines, 0, patch, &start) || !translateLines(lines, 2, patch, &start)
		|| !translateLines(lines, 3, patch, &start) || !translateLines(lines, 1, patch, &frame)
		|| !translateLines(lines, 2, patch, &frame))
		return false;
	if(!start.empty())
		patch->script += "emuObj.AddEntryPointHook(function()\n" + start + "end)\n";
	if(!frame.empty())
		patch->script += "emuObj.AddVsyncHook(function()\n" + frame + "end)\n";
	return !patch->bytes.empty();
}

// A name that is kept and looked for again as it is, and fits the window.
bool goodName(const std::string &name)
{
	return isUtf8(name) && std::count_if(name.begin(), name.end(), [](char c) { return (c & 0xC0) != 0x80; }) <= 100;
}

// What a group is for, by its name; Own for one that is not offered.
GamePatch::Kind kindOf(const std::string &name)
{
	const std::string n = lower(name);
	const auto starts = [&](std::initializer_list<const char *> words) {
		return std::any_of(words.begin(), words.end(), [&](const char *w) { return n.rfind(w, 0) == 0; });
	};
	const auto has = [&](std::initializer_list<const char *> words) {
		return std::any_of(words.begin(), words.end(), [&](const char *w) { return n.find(w) != std::string::npos; });
	};
	// It also needs PCSX2's own picture turned to match, which has no sure counterpart.
	if(has({"interlac"}))
		return GamePatch::Kind::Own;
	if(starts({"60 fps", "60fps", "50 fps", "50/60 fps", "ntsc mode/60 fps"}))
		return GamePatch::Kind::FrameRate;
	if(n == "ntsc mode")
		return GamePatch::Kind::Ntsc;
	if(starts({"widescreen 16:9"}))
		return GamePatch::Kind::Widescreen;
	if(has({"480p", "progressive"}))
		return GamePatch::Kind::Progressive;
	if(has({"blur", "bloom", "ghost", "depth of field", "noise", "brume"}))
		return GamePatch::Kind::Blur;
	if(has({"blackbars", "black bars"}))
		return GamePatch::Kind::Bars;
	return GamePatch::Kind::Own;
}

// The place a call of the app's own scripts writes at, when it is written out.
void noteCalls(const std::string &lua, const std::string &call, uint32_t size, GamePatch *patch)
{
	for(size_t at = lua.find(call); at != std::string::npos; at = lua.find(call, at + 1))
	{
		const uint32_t address = static_cast<uint32_t>(std::strtoul(lua.c_str() + at + call.size(), nullptr, 0));
		for(uint32_t i = 0; address != 0 && i < size; ++i)
			patch->bytes[address + i] = -1;
	}
}

} // namespace

bool isPnach(const std::string &text)
{
	std::istringstream in(withoutMark(text));
	std::string first;
	while(first.empty() && std::getline(in, first))
		first = trim(first);
	// It begins with a note, a group or "gametitle="; the groups may all be in notes.
	const size_t equals = first.find_first_not_of("abcdefghijklmnopqrstuvwxyz");
	return text.find('[') != std::string::npos
		&& (first.compare(0, 2, "//") == 0 || (equals != 0 && equals != std::string::npos && first[equals] == '=')
			|| (first[0] == '[' && trim(first.substr(0, first.find("//"))).back() == ']'));
}

std::vector<GamePatch> readPnach(const std::string &text)
{
	std::vector<GamePatch> found;
	if(text.size() > kMaxPnach)
		return found;
	GamePatch patch;
	std::vector<Line> lines;
	bool sound = true;
	std::set<std::string> names;
	const auto finish = [&]() {
		const bool everyFrame = std::all_of(lines.begin(), lines.end(), [](const Line &l) { return l.place == 1; });
		if(sound && patch.kind != GamePatch::Kind::Own && names.insert(patch.name).second
			// One set only as the game starts has not been seen to last in this emulator.
			&& (patch.kind != GamePatch::Kind::FrameRate || everyFrame) && translate(lines, &patch))
			found.push_back(patch);
		patch = GamePatch();
		lines.clear();
		sound = true;
	};
	std::istringstream in(withoutMark(text));
	for(std::string raw; std::getline(in, raw);)
	{
		const std::string line = trim(raw.substr(0, raw.find("//")));
		if(line.empty())
			continue;
		if(line[0] == '[' && line.back() == ']')
		{
			finish();
			patch.name = trim(line.substr(1, line.find(']') - 1));
			patch.kind = goodName(patch.name) ? kindOf(patch.name) : GamePatch::Kind::Own;
			continue;
		}
		const size_t equals = line.find('=');
		const std::string key = trim(line.substr(0, equals));
		const std::string value = equals == std::string::npos ? std::string() : trim(line.substr(equals + 1));
		Line read;
		if(key == "patch" && readLine(value, &read))
			lines.push_back(read);
		else if(key == "description")
			patch.about = value;
		else if(key == "author")
			patch.authors = value;
		// How PCSX2 is to show the picture: a 480p one is whole without it.
		else if(key != "gsaspectratio" && key != "comment" && key != "gametitle"
			&& (key != "gsinterlacemode" || patch.kind != GamePatch::Kind::Progressive))
			sound = false; // "dpatch" too: it looks for code as it is compiled. And a name that is not closed.
	}
	finish();
	return found;
}

bool readWidescreenScript(const std::string &lua, uint32_t crc, GamePatch *patch)
{
	// Converted wrongly, though they read well: codes of 8 or 16 bits written
	// as 32, over the instruction beside them, conditions written as data, or a value
	// of too many digits cut at the wrong end (the last one).
	// Found by comparing them with PCSX2's patches for the same discs.
	static const std::set<uint32_t> wrong = {
		0x0AA95F54, 0x1ED40BF2, 0x2E93D897, 0x2F7B4DB8, 0x3DC2FE45, 0x3EE9A586, 0x3F7F970B, 0x47166C2F,
		0x4888BD62, 0x4DF3A440, 0x578ACF88, 0x5980BD69, 0x6BB8CADF, 0x6C4641BC, 0x7B0E28D0, 0x7CD1CDCD,
		0x92EA9EF0, 0x9669948F, 0xBCCCF3F3, 0xDD35AC9F, 0xE7D5481C, 0xF7DC0006,
		0x812C5A96,
	};
	if(wrong.count(crc) > 0)
		return false;
	// All of them are made alike. In one with a line that is none of these,
	// something was lost.
	static const std::set<std::string> around = {"apiRequest(1.0)", "local eeObj = getEEObject()",
		"local emuObj = getEmuObject()", "local widescreen = function()", "end", "emuObj.AddVsyncHook(widescreen)"};
	GamePatch read;
	read.kind = GamePatch::Kind::Widescreen;
	std::string frame;
	std::istringstream in(withoutMark(lua));
	for(std::string raw; std::getline(in, raw);)
	{
		const std::string line = trim(raw);
		if(line.empty() || line.compare(0, 2, "--") == 0 || around.count(line) > 0)
			continue;
		static const std::string call = "eeObj.WriteMem32(";
		const size_t comma = line.find(',');
		if(line.compare(0, call.size(), call) != 0 || comma == std::string::npos || line.back() != ')')
			return false;
		const auto number = [](const std::string &t, uint32_t *value) {
			return t.compare(0, 2, "0x") == 0 && readHex(t.substr(2), value);
		};
		uint32_t address = 0, value = 0;
		if(!number(trim(line.substr(call.size(), comma - call.size())), &address)
			|| !number(trim(line.substr(comma + 1, line.size() - comma - 2)), &value))
			return false;
		const std::string write = writeCall(&read, address, 4, value);
		if(write.empty())
			return false;
		frame += write + "\n";
	}
	// Two values for one place were two cases of a condition.
	if(frame.empty() || std::any_of(read.bytes.begin(), read.bytes.end(), [](const auto &b) { return b.second < 0; }))
		return false;
	read.script = "emuObj.AddVsyncHook(function()\n" + frame + "end)\n";
	*patch = std::move(read);
	return true;
}

GamePatch ownScript(const std::string &lua)
{
	GamePatch patch;
	patch.script = lua;
	static const std::string call = "apiRequest(";
	const size_t at = lua.find(call), end = lua.find(')', at);
	int major = 0, minor = 0;
	if(end != std::string::npos && std::sscanf(lua.c_str() + at + call.size(), "%d.%d", &major, &minor) == 2)
	{
		patch.api = 10 * major + minor;
		patch.script.erase(at, end + 1 - at);
	}
	// shortcut: emuMediaPatch names a place on the disc, not in memory, and is not counted; the games whose script
	// has it are offered no patch of the same code. One that is needs the program's own table of where it is loaded.
	noteCalls(lua, "eeInsnReplace(", 4, &patch);
	noteCalls(lua, "AddHook(", 4, &patch);
	noteCalls(lua, "WriteMem8(", 1, &patch);
	noteCalls(lua, "WriteMem16(", 2, &patch);
	noteCalls(lua, "WriteMem32(", 4, &patch);
	noteCalls(lua, "WriteMem64(", 8, &patch);
	return patch;
}

bool patchesClash(const GamePatch &a, const GamePatch &b)
{
	return std::any_of(a.bytes.begin(), a.bytes.end(), [&](const auto &byte) {
		const auto other = b.bytes.find(byte.first);
		return other != b.bytes.end() && (byte.second < 0 || byte.second != other->second);
	});
}

std::string joinPatches(const std::vector<const GamePatch *> &patches)
{
	int api = 1;
	bool translated = false;
	for(const GamePatch *patch : patches)
	{
		api = std::max(api, patch->api);
		translated = translated || patch->kind != GamePatch::Kind::Own;
	}
	std::string script = "apiRequest(" + std::to_string(api / 10) + "." + std::to_string(api % 10) + ")\n";
	// Written only when it changes: the emulator keeps the game's code
	// translated, and a write makes it look at it again.
	if(translated)
		script += "local eeObj = getEEObject()\nlocal emuObj = getEmuObject()\n"
			"local function w8(a,v) if eeObj.ReadMem8(a)~=v then eeObj.WriteMem8(a,v) end end\n"
			"local function w16(a,v) if eeObj.ReadMem16(a)~=v then eeObj.WriteMem16(a,v) end end\n"
			"local function w32(a,v) if eeObj.ReadMem32(a)~=v then eeObj.WriteMem32(a,v) end end\n";
	for(const GamePatch *patch : patches)
		script += "do\n" + patch->script + "\nend\n";
	return script;
}

} // namespace orbislink::fpkg
