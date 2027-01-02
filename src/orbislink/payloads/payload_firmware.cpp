// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/payloads/payload_firmware.h"

#include "orbislink/common/util.h"
#include "orbislink/payloads/payload_catalog.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/update/sha256.h"

#include <algorithm>
#include <iterator>

namespace orbislink {
namespace payloads {

namespace {

// Firmwares the kit's list has had since it is compared this way, and numbers
// it never has.
constexpr uint16_t kAlwaysListed[] = { 0x0100, 0x0101, 0x0102, 0x0105, 0x0110, 0x0111, 0x0112, 0x0113, 0x0114, 0x0200,
	0x0220, 0x0225, 0x0226, 0x0230, 0x0250, 0x0270, 0x0300, 0x0310, 0x0320, 0x0321, 0x0400, 0x0402, 0x0403, 0x0450,
	0x0451, 0x0500, 0x0502, 0x0510, 0x0550 };
constexpr uint16_t kNeverListed[] = { 0x0050, 0x0199, 0x0399, 0x0599 };
// Taken only by a file changed by hand to take whatever is newer.
constexpr uint16_t kAnythingNewer = 0x1999;

uint64_t number(const std::vector<uint8_t> &file, size_t at, size_t size)
{
	uint64_t value = 0;
	while(size-- > 0)
		value = (value << 8) | file[at + size];
	return value;
}

// One part of the file's code, by place in the file.
struct Code
{
	const std::vector<uint8_t> &file;
	size_t begin;
	size_t end;

	// Seven bytes, the longest looked at, from here on. A jump may have led anywhere, also to before the file.
	bool holds(size_t at) const { return at >= begin && at < end && end - at >= 7; }
};

// "cmp <32-bit register>, <number>": its size, 0 for anything else.
size_t compareAt(const Code &code, size_t at, int *reg, uint32_t *with)
{
	const std::vector<uint8_t> &file = code.file;
	if(!code.holds(at))
		return 0;
	const size_t high = file[at] == 0x41 ? 1 : 0; // r8d to r15d
	size_t constant = 0;
	if(high == 0 && file[at] == 0x3D)
	{
		*reg = 0;
		constant = at + 1;
	}
	else if(file[at + high] == 0x81 && file[at + high + 1] >= 0xF8)
	{
		*reg = static_cast<int>(high * 8) + (file[at + high + 1] & 7);
		constant = at + high + 2;
	}
	else
		return 0;
	*with = static_cast<uint32_t>(number(file, constant, 4));
	return constant + 4 - at;
}

// "mov <register>, <number>": its size, 0 for anything else.
size_t moveAt(const Code &code, size_t at, int *reg)
{
	const std::vector<uint8_t> &file = code.file;
	if(!code.holds(at))
		return 0;
	const uint8_t prefix = file[at] == 0x41 || file[at] == 0x48 || file[at] == 0x49 ? file[at] : 0;
	const size_t after = prefix != 0 ? 1 : 0;
	const uint8_t what = file[at + after];
	const int high = (prefix & 1) != 0 ? 8 : 0;
	if((prefix & 8) == 0 && what >= 0xB8 && what <= 0xBF) // 32 bits
	{
		*reg = high + (what & 7);
		return after + 5;
	}
	if((prefix & 8) != 0 && what == 0xC7 && (file[at + 2] & 0xF8) == 0xC0) // 64 bits
	{
		*reg = high + (file[at + 2] & 7);
		return 7;
	}
	return 0;
}

// Where the compares that start at `at` lead when the register they look at
// holds this firmware: the first place that is not one of them, a jump, or a
// number put in another register (the compiler leaves some in between).
size_t leadsTo(const Code &code, size_t at, uint16_t firmware)
{
	const std::vector<uint8_t> &file = code.file;
	const uint32_t value = static_cast<uint32_t>(firmware) << 16;
	int looked = -1;
	uint32_t with = 0;
	for(int step = 0; step < 200 && code.holds(at); ++step)
	{
		int reg = 0;
		uint32_t next = 0;
		if(const size_t size = compareAt(code, at, &reg, &next); size != 0 && (looked < 0 || looked == reg))
		{
			looked = reg;
			with = next;
			at += size;
			continue;
		}
		if(const size_t size = moveAt(code, at, &reg); size != 0 && looked >= 0 && looked != reg)
		{
			at += size;
			continue;
		}
		const bool longJump = file[at] == 0x0F && (file[at + 1] & 0xF0) == 0x80;
		const bool always = file[at] == 0xE9 || file[at] == 0xEB;
		if(!longJump && !always && (file[at] & 0xF0) != 0x70)
			return at;
		bool jumps = always;
		if(!always)
		{
			const int condition = file[at + (longJump ? 1 : 0)] & 0xF;
			switch(condition & ~1)
			{
				case 0x2: case 0xC: jumps = value < with; break;  // below, less
				case 0x4: jumps = value == with; break;           // equal
				case 0x6: case 0xE: jumps = value <= with; break; // not above, not greater
				default: return at;
			}
			if((condition & 1) != 0)
				jumps = !jumps;
		}
		const bool wide = longJump || file[at] == 0xE9;
		const size_t size = longJump ? 6 : wide ? 5 : 2;
		const int64_t distance = wide ? static_cast<int64_t>(static_cast<int32_t>(number(file, at + size - 4, 4)))
									  : static_cast<int64_t>(static_cast<int8_t>(file[at + 1]));
		at += size;
		if(jumps)
			at = static_cast<size_t>(static_cast<int64_t>(at) + distance);
	}
	return at;
}

// 0x14220000, or the number just under it, as the two halves of a list are told apart.
bool isFirmware(uint32_t value)
{
	const uint32_t version = (value + 1) >> 16;
	return ((value & 0xFFFF) == 0 || (value & 0xFFFF) == 0xFFFF) && version >= 0x0100 && version <= 0x1999;
}

// The newest firmware of the lists in this code, into `newest` when it is
// newer. False when one of them takes anything newer: a part of it, read alone,
// looks like a whole list that ends earlier, so the file must say nothing.
bool readLists(const Code &code, uint16_t *newest)
{
	for(size_t at = code.begin; at < code.end; ++at)
	{
		int reg = 0;
		uint32_t with = 0;
		if(compareAt(code, at, &reg, &with) == 0 || !isFirmware(with))
			continue;
		const size_t refused = leadsTo(code, at, kNeverListed[0]);
		const auto known = [&code, at, refused](uint16_t firmware) { return leadsTo(code, at, firmware) != refused; };
		if(std::any_of(std::begin(kNeverListed), std::end(kNeverListed), known)
			|| !std::all_of(std::begin(kAlwaysListed), std::end(kAlwaysListed), known))
			continue;
		if(known(kAnythingNewer))
			return false;
		uint16_t last = kAnythingNewer;
		while(!known(last))
			--last;
		*newest = std::max(*newest, last);
	}
	return true;
}

} // namespace

uint16_t newestFirmware(const std::vector<uint8_t> &file)
{
	// A 64-bit little-endian ELF for x86-64, with program headers of the usual size.
	constexpr size_t kHeader = 64;
	constexpr size_t kPart = 56;
	if(file.size() < kHeader || number(file, 0, 4) != 0x464C457F || file[4] != 2 || file[5] != 1
		|| number(file, 0x12, 2) != 0x3E || number(file, 0x36, 2) != kPart)
		return 0;
	const uint64_t table = number(file, 0x20, 8);
	const uint64_t parts = number(file, 0x38, 2);
	if(table > file.size() || parts * kPart > file.size() - table)
		return 0;
	uint16_t newest = 0;
	for(uint64_t i = 0; i < parts; ++i)
	{
		const size_t part = static_cast<size_t>(table + i * kPart);
		const bool runs = number(file, part, 4) == 1 && (number(file, part + 4, 4) & 1) != 0; // PT_LOAD, PF_X
		const uint64_t begin = number(file, part + 8, 8);
		if(!runs || begin >= file.size())
			continue;
		const uint64_t size = std::min<uint64_t>(number(file, part + 32, 8), file.size() - begin);
		if(!readLists({ file, static_cast<size_t>(begin), static_cast<size_t>(begin + size) }, &newest))
			return 0;
	}
	return newest;
}

bool isKstuff(const std::string &fileName)
{
	const std::string key = payloadKey(fileName);
	return key.rfind("kstuff", 0) == 0 && key.rfind("kstuff-toggle", 0) != 0 && key.rfind("kstuff_toggle", 0) != 0;
}

// "nexHEN_PS5.elf", "titan core.elf".
static std::string keyOf(const std::string &name)
{
	std::string key = payloadKey(name);
	std::replace_if(key.begin(), key.end(), [](char c) { return c == '_' || c == ' '; }, '-');
	return key;
}

bool isNexHen(const std::string &fileName) { return keyOf(fileName) == "nexhen" || keyOf(fileName) == "nexhen-ps5"; }

bool isPs5Enabler(const std::string &fileName)
{
	const std::string key = keyOf(fileName);
	return isNexHen(fileName) || key == "etahen" || key == "onionhen" || key == "hyperhen";
}

bool nexHenNeedsKstuff14(const std::string &version) { return versionOrder(version, "1.50").value_or(0) <= 0; }

bool wrongKstuff(const std::string &fileName, const std::vector<uint8_t> &file, uint16_t firmware)
{
	if(firmware == 0 || !isKstuff(fileName))
		return false;
	if(firmware < 0x1400)
		return sha256Hex(std::string(file.begin(), file.end()))
			== "4774ca67f714d2ea2e26b7cd24f59ea949ecf51ecd3545908e84b903046df002";
	static const std::string made14 = "kelf_notf";
	return std::search(file.begin(), file.end(), made14.begin(), made14.end()) == file.end();
}

// nexHEN and a kstuff made for 14.x, on that firmware.
static bool nexHenWith14(const std::string &nexHen, const std::string &kstuff, uint16_t firmware)
{
	return isNexHen(nexHen)
		&& ((keyOf(kstuff) == "kstuff-14xx" && (firmware == 0 || firmware >= 0x1400))
			|| (keyOf(kstuff) == "kstuff-ng-p2k" && firmware >= 0x1400));
}

bool nexHenMayNeed(const std::string &one, const std::string &other, uint16_t firmware)
{
	return (nexHenWith14(one, other, firmware) && versionInName("nexHEN", one).empty())
		|| (nexHenWith14(other, one, firmware) && versionInName("nexHEN", other).empty());
}

std::vector<std::string> otherKstuffs(const std::string &fileName, const std::vector<std::string> &starting, uint16_t firmware)
{
	const auto loadsOne = [](const std::string &name) { return isKstuff(name) || isNexHen(name) || keyOf(name) == "titan-core"; };
	const auto goTogether = [firmware](const std::string &nexHen, const std::string &kstuff) {
		const std::string version = versionInName("nexHEN", nexHen);
		return nexHenWith14(nexHen, kstuff, firmware) && !version.empty() && nexHenNeedsKstuff14(version);
	};
	std::vector<std::string> others;
	if(!loadsOne(fileName))
		return others;
	for(const std::string &entry : starting)
	{
		const std::string name = entry.substr(entry.rfind('/') + 1);
		if(loadsOne(name) && toLower(name) != toLower(fileName) && !goTogether(name, fileName) && !goTogether(fileName, name))
			others.push_back(name);
	}
	return others;
}

} // namespace payloads
} // namespace orbislink
