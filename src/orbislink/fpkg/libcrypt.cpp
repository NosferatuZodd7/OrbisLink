// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/fpkg/libcrypt.h"

#include <array>

namespace orbislink::fpkg {

namespace {

// A bit of the key each, the highest first: 1 when the sector, and the one 5
// after it, are not like the others. Counted as the disc does, from two
// seconds (150 sectors) before its data.
constexpr std::array<uint32_t, 16> kSectors = {14105, 14231, 14485, 14579, 14649, 14899, 15056, 15130, 15242, 15312,
	15378, 15628, 15919, 16031, 16101, 16167};
constexpr uint32_t kBeforeData = 150;

int ones(uint16_t key)
{
	int n = 0;
	for(; key != 0; key = static_cast<uint16_t>(key & (key - 1)))
		++n;
	return n;
}

// The Q part of a sector's subchannel (12 bytes) has its checksum at its end.
bool isSound(const uint8_t *q)
{
	uint16_t crc = 0;
	for(int i = 0; i < 10; ++i)
	{
		crc = static_cast<uint16_t>(crc ^ (q[i] << 8));
		for(int bit = 0; bit < 8; ++bit)
			crc = static_cast<uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
	}
	return static_cast<uint16_t>(~crc) == ((q[10] << 8) | q[11]);
}

// Whether it says it is that sector: one that gives the disc's own number (2)
// or a track's (3) says no place.
bool isAt(const uint8_t *q, uint32_t sector)
{
	const auto decimal = [](uint8_t b) { return static_cast<uint32_t>((b >> 4) * 10 + (b & 15)); };
	return (q[0] & 15) != 1 || (decimal(q[7]) * 60 + decimal(q[8])) * 75 + decimal(q[9]) == sector;
}

} // namespace

uint16_t libcryptOfSbi(const std::string &sbi)
{
	if(sbi.compare(0, 4, std::string("SBI\0", 4)) != 0)
		return 0;
	const auto at = [&](size_t i) { return static_cast<uint32_t>(static_cast<uint8_t>(sbi[i])); };
	const auto decimal = [&](size_t i) { return (at(i) >> 4) * 10 + (at(i) & 15); };
	uint16_t key = 0;
	for(size_t pos = 4; pos < sbi.size();)
	{
		// Minute, second, sector, then what kind of entry it is: all of the
		// Q part, or 3 bytes of it.
		if(pos + 4 > sbi.size() || at(pos + 3) < 1 || at(pos + 3) > 3)
			return 0;
		const uint32_t sector = (decimal(pos) * 60 + decimal(pos + 1)) * 75 + decimal(pos + 2);
		pos += 4 + (at(pos + 3) == 1 ? 10 : 3);
		if(pos > sbi.size())
			return 0;
		for(size_t i = 0; i < kSectors.size(); ++i)
			if(sector == kSectors[i] || sector == kSectors[i] + 5)
				key = static_cast<uint16_t>(key | (0x8000 >> i));
	}
	// The emulator stops at a key with any other number of them.
	return ones(key) == 8 ? key : 0;
}

bool libcryptOfSubchannel(const std::function<bool(uint32_t sector, uint8_t *out)> &read, uint16_t *key)
{
	// Kept a part after the other (P, then Q), or as the disc has it: one bit
	// of each part in every byte.
	for(const bool mixed : {false, true})
	{
		const auto sound = [&](uint32_t sector, bool *is) {
			uint8_t all[96];
			if(!read(sector - kBeforeData, all))
				return false;
			uint8_t q[12] = {};
			for(size_t i = 0; mixed && i < sizeof all; ++i)
				q[i / 8] = static_cast<uint8_t>(q[i / 8] | (((all[i] >> 6) & 1) << (7 - i % 8)));
			const uint8_t *const part = mixed ? q : all + 12;
			*is = isSound(part) && isAt(part, sector);
			return true;
		};
		uint16_t found = 0;
		bool readable = true;
		for(size_t i = 0; readable && i < kSectors.size(); ++i)
		{
			bool first = false, next = false, sixth = false;
			if(!sound(kSectors[i], &first) || !sound(kSectors[i] + 1, &next) || !sound(kSectors[i] + 5, &sixth))
				return false;
			readable = next; // the one between them is like any other, or the file begins elsewhere
			if(!first || !sixth)
				found = static_cast<uint16_t>(found | (0x8000 >> i));
		}
		if(readable && (found == 0 || ones(found) == 8))
		{
			*key = found;
			return true;
		}
	}
	return false;
}

} // namespace orbislink::fpkg
