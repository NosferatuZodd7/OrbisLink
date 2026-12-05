// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbislink {

// ZIP archives with nothing compressed ("stored"), the only kind the
// GarlicTransfer save helper takes and gives back. Classic ZIP only: no
// ZIP64, so no archive (and no file in it) reaches 4 GiB; no encryption, no
// data descriptors, no comment. A PS4 save is far below that.
//
// The archive is untrusted when it comes from a console: the reader takes
// nothing on faith (names, offsets, sizes, checksums), and refuses rather
// than guesses.

// CRC-32 as ZIP uses it (the reflected 0xEDB88320 polynomial). Start with
// 0 and feed the result back for the next part.
uint32_t zipCrc32(uint32_t crc, const uint8_t *data, size_t size);

// A name that stays inside the folder it is extracted to: relative, with
// '/' between parts, no "." or ".." part, no backslash, no drive letter,
// no control characters.
bool safeZipName(const std::string &name);

// The largest archive either side handles: what classic ZIP can address.
constexpr uint64_t kStoredZipMax = 0xFFFFFFFEull;

struct ZipInput
{
	std::string name; // as it is in the archive
	std::string path; // the file on this PC (UTF-8)
};

// An archive about to be written: each file's size and CRC read first (the
// local header carries both before the data), and the archive's size.
struct StoredZipPlan
{
	struct Item
	{
		std::string name;
		std::string path;
		uint32_t size = 0;
		uint32_t crc = 0;
		uint32_t offset = 0; // of its local header
	};
	std::vector<Item> items;
	uint64_t totalSize = 0;
};

// Reads every file once. False (with why) for a name that is not safe, a
// name twice, a file that cannot be read or an archive over kStoredZipMax.
bool planStoredZip(const std::vector<ZipInput> &inputs, StoredZipPlan *plan, std::string *error);

// Writes the archive to `sink` in pieces, reading each file again; a file
// that changed since the plan (its size or CRC) stops it. `sink` returning
// false stops it too (the connection dropped, a cancel). `progress` gets the
// bytes written so far.
bool writeStoredZip(const StoredZipPlan &plan, const std::function<bool(const uint8_t *, size_t)> &sink,
	std::string *error, const std::function<void(uint64_t done)> &progress = {});

// The same into a file.
bool writeStoredZipFile(const std::vector<ZipInput> &inputs, const std::string &zipPath, std::string *error);

// Reads a stored archive from a file and extracts its files one by one,
// checking each against its CRC.
class StoredZipReader
{
public:
	struct Entry
	{
		std::string name;
		uint32_t size = 0;
		uint32_t crc = 0;
		uint64_t dataOffset = 0;
	};

	// Checks the whole layout: the end record, every central directory
	// entry against its local header, that the data of each lies before the
	// central directory and that no two overlap. Folder entries ("x/") are
	// allowed and not listed.
	bool open(const std::string &path, std::string *error);
	const std::vector<Entry> &entries() const { return entries_; }
	const Entry *find(const std::string &name) const;
	// Writes the entry to `destination` (through a ".part" file renamed at
	// the end, so a failure leaves nothing that looks whole).
	bool extract(const Entry &entry, const std::string &destination, std::string *error) const;

private:
	std::string path_;
	std::vector<Entry> entries_;
};

} // namespace orbislink
