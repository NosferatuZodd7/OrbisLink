// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace orbislink {

// PARAM.SFO (little-endian). Layout confirmed in
// flatz/ps4_remote_pkg_installer/sfo.c:
//   header 0x14: magic "\0PSF"(0x00), version(0x04), key_table_offset(0x08),
//                value_table_offset(0x0C), entry_count(0x10)
//   index 0x10 per entry: key_offset u16(0x00), format u16(0x02),
//                         size u32(0x04), max_size u32(0x08), value_offset u32(0x0C)
enum class SfoFormat : uint16_t {
	StringSpecial = 0x0004, // UTF-8 without terminator
	String = 0x0204,        // NUL-terminated UTF-8
	Uint32 = 0x0404,
};

struct SfoEntry
{
	std::string key;
	SfoFormat format = SfoFormat::String;
	std::vector<uint8_t> value;

	std::string asString() const;
	uint32_t asUint32(uint32_t def = 0) const;
};

class Sfo
{
public:
	// Returns false and fills in `error` if the data is not a valid PARAM.SFO.
	bool parse(const uint8_t *data, size_t size, std::string *error = nullptr);
	bool parse(const std::vector<uint8_t> &data, std::string *error = nullptr)
	{
		return parse(data.data(), data.size(), error);
	}

	const SfoEntry *find(const std::string &key) const;
	std::string stringValue(const std::string &key, const std::string &def = std::string()) const;
	uint32_t uintValue(const std::string &key, uint32_t def = 0) const;
	const std::map<std::string, SfoEntry> &entries() const { return entries_; }
	bool empty() const { return entries_.empty(); }

private:
	std::map<std::string, SfoEntry> entries_;
};

// Overwrites, in place, the first bytes of the value of `key` with `bytes`:
// the file keeps its size and every other byte. The entry's length and its
// room must both hold them, and its value must lie inside the file. Checked
// as the save helper on the console checks before it writes ACCOUNT_ID.
// False (with why, and `sfo` untouched) for a file that is not a valid
// PARAM.SFO, a key it does not have, or no room for the bytes.
bool patchSfoBytes(std::vector<uint8_t> &sfo, const std::string &key, const std::vector<uint8_t> &bytes,
	std::string *error = nullptr);

// ---------------------------------------------------------------------------
// Full, exact access to a PARAM.SFO, for editing a decrypted save's metadata.
//
// Formats seen in PARAM.SFO (index field "format"):
//   0x0204  UTF-8 text with its NUL terminator counted in the length
//   0x0004  "UTF-8 special": bytes without a terminator. PS5 saves use this
//           code for ACCOUNT_ID, where the 8 bytes are raw binary, not text
//   0x0404  a little-endian integer: 4 bytes for most keys, 8 for a PS4
//           save's ACCOUNT_ID
// Each entry has a length (bytes in use) and a max length (bytes reserved
// for it in the value table). Every setter below writes inside the
// reserved room: the file never grows or shrinks, and no other entry moves.
constexpr uint16_t kSfoFormatUtf8Special = 0x0004;
constexpr uint16_t kSfoFormatUtf8 = 0x0204;
constexpr uint16_t kSfoFormatInteger = 0x0404;

struct SfoField
{
	std::string key;
	uint16_t format = 0;
	uint32_t length = 0;    // bytes in use
	uint32_t maxLength = 0; // bytes reserved
	size_t indexOffset = 0; // where its 16-byte index entry lies in the file
	size_t valueOffset = 0; // where its value lies in the file
};

// How a save's ACCOUNT_ID is written: a PS4 save uses the integer format
// (0x0404), a PS5 save the binary one (0x0004). The 8 bytes are the same
// either way: the account number, little-endian.
enum class SfoAccountFormat
{
	Missing,
	Ps4Integer,
	Ps5Binary,
	Unexpected, // the key is there with another format or another size
};

class SfoEditor
{
public:
	// Takes a copy of `data` and reads every entry. Stricter than Sfo::parse:
	// any entry outside the file, a length over its room or a key given twice
	// rejects the whole file, since this one is about to be written.
	bool load(const std::vector<uint8_t> &data, std::string *error = nullptr);

	const std::vector<uint8_t> &data() const { return data_; }
	// In index order, as in the file.
	const std::vector<SfoField> &fields() const { return fields_; }
	const SfoField *field(const std::string &key) const;

	// Typed reads; false when the key is missing or its format does not match.
	// getString takes formats 0x0204 and 0x0004 and stops at the first NUL.
	bool getString(const std::string &key, std::string *value) const;
	bool getInt32(const std::string &key, uint32_t *value) const;
	// Any entry of exactly 8 bytes, read little-endian.
	bool getUint64(const std::string &key, uint64_t *value) const;
	// The `length` bytes in use, whatever the format.
	bool getBytes(const std::string &key, std::vector<uint8_t> *value) const;

	// Typed writes, all inside the room the entry already has.
	// setString: format 0x0204 needs value + NUL to fit, 0x0004 the value; the
	// rest of the room is zeroed and the length updated. Text with a NUL inside
	// is refused.
	bool setString(const std::string &key, const std::string &value, std::string *error = nullptr);
	// Format 0x0404 with a length of 4.
	bool setInt32(const std::string &key, uint32_t value, std::string *error = nullptr);
	// Exactly `length` bytes: the entry keeps its size.
	bool setBytes(const std::string &key, const std::vector<uint8_t> &value, std::string *error = nullptr);
	// Overwrites `size` bytes at `offset` inside the bytes in use of `key`.
	bool writeWithin(const std::string &key, size_t offset, const uint8_t *bytes, size_t size,
		std::string *error = nullptr);

	// ACCOUNT_ID, as 16 lower-case hex digits in the order param.sfo stores
	// the bytes (the form garlic::validAccountHex takes).
	SfoAccountFormat accountIdFormat() const;
	bool getAccountId(std::string *storedHex) const;
	// Refuses anything but 16 hex digits, the all-zero account, and an
	// ACCOUNT_ID that is not 8 bytes in one of the two formats. The format
	// the file has is kept.
	bool setAccountId(const std::string &storedHex, std::string *error = nullptr);

private:
	std::vector<uint8_t> data_;
	std::vector<SfoField> fields_;
};

// Account ID helpers. "Stored hex" is the 8 bytes in file order; the account
// number is those bytes read little-endian (what Apollo shows as %016lX).
bool sfoAccountHexToBytes(const std::string &storedHex, std::vector<uint8_t> *bytes);
std::string sfoBytesToHex(const uint8_t *bytes, size_t size);
std::string sfoAccountHexFromNumber(uint64_t account);
bool sfoAccountNumberFromHex(const std::string &storedHex, uint64_t *account);

} // namespace orbislink
