// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A disc image for the tests: made here, none from a real disc.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace orbislink_test {

inline const char *const kPs1Cnf = "BOOT = cdrom:\\SCES_014.20;1\r\n";

inline std::vector<uint8_t> noise(size_t size, uint32_t seed)
{
	std::mt19937 random(seed);
	std::vector<uint8_t> out(size);
	for(uint8_t &b : out)
		b = static_cast<uint8_t>(random());
	return out;
}

// A 20-sector disc with SYSTEM.CNF in its root (none when `cnf` is empty),
// its sectors held as told and what is around the data filled with noise.
inline std::vector<uint8_t> disc(const std::string &cnf, uint32_t sectorSize = 2352, uint32_t dataOffset = 24, const std::string &licence = {})
{
	std::vector<uint8_t> iso(20 * 2048, 0);
	std::copy(licence.begin(), licence.end(), iso.begin() + 4 * 2048);
	uint8_t *pvd = iso.data() + 16 * 2048;
	std::memcpy(pvd, "\1CD001\1", 7);
	std::memcpy(pvd + 8, "PLAYSTATION                     ", 32);
	const auto record = [](uint8_t *at, uint32_t extent, uint32_t size, const char *name, size_t length) {
		at[0] = static_cast<uint8_t>(34 + length / 2 * 2);
		std::memcpy(at + 2, &extent, 4);
		std::memcpy(at + 10, &size, 4);
		at[32] = static_cast<uint8_t>(length);
		std::memcpy(at + 33, name, length);
	};
	record(pvd + 156, 18, 2048, "\0", 1);
	if(!cnf.empty())
		record(iso.data() + 18 * 2048, 19, static_cast<uint32_t>(cnf.size()), "SYSTEM.CNF;1", 12);
	std::copy(cnf.begin(), cnf.end(), iso.begin() + 19 * 2048);
	if(sectorSize == 2048)
		return iso;
	std::vector<uint8_t> out = noise(size_t(20) * sectorSize, 1);
	for(size_t s = 0; s < 20; ++s)
		std::copy_n(iso.begin() + static_cast<std::ptrdiff_t>(s * 2048), 2048,
			out.begin() + static_cast<std::ptrdiff_t>(s * sectorSize + dataOffset));
	return out;
}

} // namespace orbislink_test
