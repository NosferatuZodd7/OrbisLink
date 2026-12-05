// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Synthetic saves for the save tests: PARAM.SFO files with any format and
// room per entry, PFS image headers for PS4 (version 1) and PS5 (version 2),
// sealed keys, and a temporary folder that removes itself. Nothing here is
// taken from a real save: the bytes are made up to match the published
// layouts the code reads.

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace orbislink_test {

namespace save_fs = std::filesystem;

struct RawSfoEntry
{
	std::string key;
	uint16_t format = 0x0204;
	std::vector<uint8_t> value; // the bytes in use (with a NUL for 0x0204)
	uint32_t maxLength = 0;     // 0: the same as the value
};

inline void saveFixturePut16(std::vector<uint8_t> &b, size_t at, uint16_t v)
{
	b[at] = static_cast<uint8_t>(v);
	b[at + 1] = static_cast<uint8_t>(v >> 8);
}

inline void saveFixturePut32(std::vector<uint8_t> &b, size_t at, uint32_t v)
{
	for(int i = 0; i < 4; ++i)
		b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

inline void saveFixturePut64(std::vector<uint8_t> &b, size_t at, uint64_t v)
{
	for(int i = 0; i < 8; ++i)
		b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

inline RawSfoEntry sfoText(const std::string &key, const std::string &text, uint32_t room = 0)
{
	RawSfoEntry e;
	e.key = key;
	e.format = 0x0204;
	e.value.assign(text.begin(), text.end());
	e.value.push_back(0);
	e.maxLength = room;
	return e;
}

inline RawSfoEntry sfoInt(const std::string &key, uint32_t value)
{
	RawSfoEntry e;
	e.key = key;
	e.format = 0x0404;
	e.value.resize(4);
	saveFixturePut32(e.value, 0, value);
	return e;
}

inline RawSfoEntry sfoRaw(const std::string &key, uint16_t format, const std::vector<uint8_t> &bytes, uint32_t room = 0)
{
	RawSfoEntry e;
	e.key = key;
	e.format = format;
	e.value = bytes;
	e.maxLength = room;
	return e;
}

inline std::vector<uint8_t> buildRawSfo(const std::vector<RawSfoEntry> &entries)
{
	std::vector<uint8_t> keys, values;
	std::vector<uint32_t> keyAt, valueAt, rooms;
	for(const RawSfoEntry &e : entries)
	{
		keyAt.push_back(static_cast<uint32_t>(keys.size()));
		keys.insert(keys.end(), e.key.begin(), e.key.end());
		keys.push_back(0);
		const uint32_t room = e.maxLength ? e.maxLength : static_cast<uint32_t>(e.value.size());
		valueAt.push_back(static_cast<uint32_t>(values.size()));
		values.insert(values.end(), e.value.begin(), e.value.end());
		values.resize(values.size() + (room - e.value.size()), 0);
		while(values.size() % 4)
			values.push_back(0);
		rooms.push_back(room);
	}
	while(keys.size() % 4)
		keys.push_back(0);
	const size_t keyTable = 0x14 + entries.size() * 0x10;
	const size_t valueTable = keyTable + keys.size();
	std::vector<uint8_t> sfo(valueTable + values.size(), 0);
	sfo[1] = 'P';
	sfo[2] = 'S';
	sfo[3] = 'F';
	saveFixturePut32(sfo, 0x04, 0x0101);
	saveFixturePut32(sfo, 0x08, static_cast<uint32_t>(keyTable));
	saveFixturePut32(sfo, 0x0C, static_cast<uint32_t>(valueTable));
	saveFixturePut32(sfo, 0x10, static_cast<uint32_t>(entries.size()));
	for(size_t i = 0; i < entries.size(); ++i)
	{
		const size_t at = 0x14 + i * 0x10;
		saveFixturePut16(sfo, at, static_cast<uint16_t>(keyAt[i]));
		saveFixturePut16(sfo, at + 2, entries[i].format);
		saveFixturePut32(sfo, at + 4, static_cast<uint32_t>(entries[i].value.size()));
		saveFixturePut32(sfo, at + 8, rooms[i]);
		saveFixturePut32(sfo, at + 12, valueAt[i]);
	}
	std::copy(keys.begin(), keys.end(), sfo.begin() + static_cast<std::ptrdiff_t>(keyTable));
	std::copy(values.begin(), values.end(), sfo.begin() + static_cast<std::ptrdiff_t>(valueTable));
	return sfo;
}

// A PARAMS block of 1 KiB in Apollo's layout: user id at 4, PSID HMAC at 8,
// title ids at 0x2C and 0x3C.
inline std::vector<uint8_t> saveParamsBlock(uint32_t userId, const std::string &title1, const std::string &title2)
{
	std::vector<uint8_t> p(0x400, 0);
	saveFixturePut32(p, 0x04, userId);
	for(size_t i = 0; i < 32; ++i)
		p[0x08 + i] = static_cast<uint8_t>(0xA0 + i);
	saveFixturePut32(p, 0x28, 1);
	std::copy(title1.begin(), title1.end(), p.begin() + 0x2C);
	std::copy(title2.begin(), title2.end(), p.begin() + 0x3C);
	return p;
}

// A decrypted save's param.sfo. PS4: FORMAT "obs" and ACCOUNT_ID 0x0404;
// PS5: "ppr" and 0x0004.
inline std::vector<uint8_t> saveSfo(bool ps5, const std::string &titleId, const std::vector<uint8_t> &account,
	const std::string &mainTitle = "Synthetic Ring")
{
	return buildRawSfo({ sfoRaw("ACCOUNT_ID", ps5 ? 0x0004 : 0x0404, account), sfoText("ATTRIBUTE", "", 4),
		sfoText("CATEGORY", "sd", 4), sfoText("DETAIL", "Level 99", 0x400), sfoText("FORMAT", ps5 ? "ppr" : "obs", 4),
		sfoText("MAINTITLE", mainTitle, 0x80), sfoRaw("PARAMS", 0x0004, saveParamsBlock(0x10000001, titleId, titleId)),
		sfoText("SAVEDATA_DIRECTORY", "SAVEDATA00", 0x20), sfoText("SUBTITLE", "Slot 1", 0x80),
		sfoText("TITLE_ID", titleId, 0x10) });
}

inline std::vector<uint8_t> sealedKeyBytes(uint16_t keyset)
{
	std::vector<uint8_t> k(0x60, 0);
	const char magic[] = "pfsSKKey";
	std::copy(magic, magic + 8, k.begin());
	saveFixturePut16(k, 8, keyset);
	for(size_t i = 0x10; i < 0x60; ++i)
		k[i] = static_cast<uint8_t>(i * 7);
	return k;
}

// A PFS image: superblock (version, magic 20130315, block size) and, for
// PS5, the sealed key at 0x800. `blocks` blocks of 32 KiB.
inline std::vector<uint8_t> pfsImage(uint64_t version, bool keyInside, size_t blocks = 2)
{
	const uint32_t blockSize = 0x8000;
	std::vector<uint8_t> image(blockSize * blocks, 0);
	saveFixturePut64(image, 0, version);
	saveFixturePut64(image, 8, 20130315);
	saveFixturePut32(image, 0x20, blockSize);
	if(keyInside)
	{
		const auto key = sealedKeyBytes(11);
		std::copy(key.begin(), key.end(), image.begin() + 0x800);
	}
	for(size_t i = 0x1000; i < image.size(); ++i)
		image[i] = static_cast<uint8_t>(i * 31 + 3);
	return image;
}

inline void writeBytes(const save_fs::path &path, const std::vector<uint8_t> &data)
{
	save_fs::create_directories(path.parent_path());
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
}

inline std::vector<uint8_t> readBytes(const save_fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct SaveTempDir
{
	save_fs::path path;
	SaveTempDir()
	{
		std::random_device seed;
		path = save_fs::temp_directory_path() / ("orbislink-savecore-" + std::to_string(seed()) + std::to_string(seed()));
		save_fs::create_directories(path);
	}
	~SaveTempDir()
	{
		std::error_code ignored;
		save_fs::remove_all(path, ignored);
	}
	std::string str(const std::string &name) const { return (path / name).u8string(); }
};

} // namespace orbislink_test
