// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/pkg/sfo_parser.h"

#include "orbislink/common/bytes.h"

#include <algorithm>
#include <cstddef>

namespace orbislink {

namespace {
constexpr size_t kSfoHeaderSize = 0x14;
constexpr size_t kSfoIndexEntrySize = 0x10;
constexpr uint32_t kMaxEntries = 4096; // safeguard against corrupted files
} // namespace

std::string SfoEntry::asString() const
{
	if(format != SfoFormat::String && format != SfoFormat::StringSpecial)
		return std::string();
	size_t len = value.size();
	while(len > 0 && value[len - 1] == '\0')
		--len;
	return std::string(reinterpret_cast<const char *>(value.data()), len);
}

uint32_t SfoEntry::asUint32(uint32_t def) const
{
	if(format != SfoFormat::Uint32 || value.size() < 4)
		return def;
	return readLE32(value.data());
}

bool Sfo::parse(const uint8_t *data, size_t size, std::string *error)
{
	entries_.clear();
	auto fail = [&](const char *msg) {
		if(error)
			*error = msg;
		return false;
	};

	if(!data || size < kSfoHeaderSize)
		return fail("PARAM.SFO too small");
	if(!(data[0] == 0x00 && data[1] == 'P' && data[2] == 'S' && data[3] == 'F'))
		return fail("invalid PARAM.SFO signature");

	const uint32_t keyTableOffset = readLE32(data + 0x08);
	const uint32_t valueTableOffset = readLE32(data + 0x0C);
	const uint32_t entryCount = readLE32(data + 0x10);

	if(entryCount > kMaxEntries)
		return fail("implausible PARAM.SFO entry count");
	if(keyTableOffset > size || valueTableOffset > size)
		return fail("PARAM.SFO tables out of bounds");

	const size_t indexSize = static_cast<size_t>(entryCount) * kSfoIndexEntrySize;
	if(kSfoHeaderSize + indexSize > size)
		return fail("PARAM.SFO index out of bounds");

	for(uint32_t i = 0; i < entryCount; ++i)
	{
		const uint8_t *index = data + kSfoHeaderSize + static_cast<size_t>(i) * kSfoIndexEntrySize;
		const uint16_t keyOffset = readLE16(index + 0x00);
		const uint16_t format = readLE16(index + 0x02);
		const uint32_t valueSize = readLE32(index + 0x04);
		const uint32_t valueOffset = readLE32(index + 0x0C);

		const size_t keyStart = static_cast<size_t>(keyTableOffset) + keyOffset;
		if(keyStart >= size)
			continue; // corrupted entry: skip it without rejecting the whole file
		size_t keyLen = 0;
		while(keyStart + keyLen < size && data[keyStart + keyLen] != '\0')
			++keyLen;

		const size_t valueStart = static_cast<size_t>(valueTableOffset) + valueOffset;
		if(valueStart > size || valueSize > size || valueStart + valueSize > size)
			continue;

		SfoEntry entry;
		entry.key.assign(reinterpret_cast<const char *>(data + keyStart), keyLen);
		entry.format = static_cast<SfoFormat>(format);
		entry.value.assign(data + valueStart, data + valueStart + valueSize);
		if(!entry.key.empty())
			entries_[entry.key] = std::move(entry);
	}

	if(entries_.empty())
		return fail("PARAM.SFO has no readable entries");
	return true;
}

const SfoEntry *Sfo::find(const std::string &key) const
{
	auto it = entries_.find(key);
	return it == entries_.end() ? nullptr : &it->second;
}

std::string Sfo::stringValue(const std::string &key, const std::string &def) const
{
	const SfoEntry *entry = find(key);
	if(!entry)
		return def;
	const std::string value = entry->asString();
	return value.empty() ? def : value;
}

uint32_t Sfo::uintValue(const std::string &key, uint32_t def) const
{
	const SfoEntry *entry = find(key);
	return entry ? entry->asUint32(def) : def;
}

bool patchSfoBytes(std::vector<uint8_t> &sfo, const std::string &key, const std::vector<uint8_t> &bytes,
	std::string *error)
{
	auto fail = [&](const char *msg) {
		if(error)
			*error = msg;
		return false;
	};
	const size_t size = sfo.size();
	if(size < kSfoHeaderSize || !(sfo[0] == 0x00 && sfo[1] == 'P' && sfo[2] == 'S' && sfo[3] == 'F'))
		return fail("invalid PARAM.SFO signature");
	const uint32_t keyTable = readLE32(sfo.data() + 0x08);
	const uint32_t valueTable = readLE32(sfo.data() + 0x0C);
	const uint32_t count = readLE32(sfo.data() + 0x10);
	if(count > kMaxEntries || count > (size - kSfoHeaderSize) / kSfoIndexEntrySize)
		return fail("implausible PARAM.SFO entry count");
	if(keyTable < kSfoHeaderSize + static_cast<uint64_t>(count) * kSfoIndexEntrySize || keyTable >= valueTable
		|| valueTable > size)
		return fail("PARAM.SFO tables out of bounds");

	size_t found = 0;
	uint64_t at = 0;
	for(uint32_t i = 0; i < count; ++i)
	{
		const uint8_t *index = sfo.data() + kSfoHeaderSize + static_cast<size_t>(i) * kSfoIndexEntrySize;
		const uint64_t keyStart = static_cast<uint64_t>(keyTable) + readLE16(index + 0x00);
		const uint32_t length = readLE32(index + 0x04);
		const uint32_t room = readLE32(index + 0x08);
		const uint64_t valueStart = static_cast<uint64_t>(valueTable) + readLE32(index + 0x0C);
		if(keyStart >= valueTable || length > room || valueStart > size || room > size - valueStart)
			return fail("PARAM.SFO entry out of bounds");
		// The key with its terminator, inside the key table.
		if(key.size() + 1 > valueTable - keyStart || sfo[keyStart + key.size()] != 0
			|| key.compare(0, key.size(), reinterpret_cast<const char *>(sfo.data() + keyStart), key.size()) != 0)
			continue;
		if(++found > 1)
			return fail("PARAM.SFO has that key twice");
		if(length < bytes.size())
			return fail("PARAM.SFO value too small");
		at = valueStart;
	}
	if(found == 0)
		return fail("PARAM.SFO has no such key");
	std::copy(bytes.begin(), bytes.end(), sfo.begin() + static_cast<std::ptrdiff_t>(at));
	return true;
}

// ---------------------------------------------------------------------------
// SfoEditor

namespace {

bool sfoFail(std::string *error, const char *message)
{
	if(error)
		*error = message;
	return false;
}

void putLE32At(std::vector<uint8_t> &data, size_t at, uint32_t value)
{
	for(int i = 0; i < 4; ++i)
		data[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * i));
}

int hexDigit(char c)
{
	if(c >= '0' && c <= '9')
		return c - '0';
	if(c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if(c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

} // namespace

bool SfoEditor::load(const std::vector<uint8_t> &data, std::string *error)
{
	data_.clear();
	fields_.clear();
	const size_t size = data.size();
	if(size < kSfoHeaderSize || !(data[0] == 0x00 && data[1] == 'P' && data[2] == 'S' && data[3] == 'F'))
		return sfoFail(error, "invalid PARAM.SFO signature");
	const uint32_t keyTable = readLE32(data.data() + 0x08);
	const uint32_t valueTable = readLE32(data.data() + 0x0C);
	const uint32_t count = readLE32(data.data() + 0x10);
	if(count == 0 || count > kMaxEntries || count > (size - kSfoHeaderSize) / kSfoIndexEntrySize)
		return sfoFail(error, "implausible PARAM.SFO entry count");
	if(keyTable < kSfoHeaderSize + static_cast<uint64_t>(count) * kSfoIndexEntrySize || keyTable >= valueTable
		|| valueTable > size)
		return sfoFail(error, "PARAM.SFO tables out of bounds");

	std::vector<SfoField> fields;
	fields.reserve(count);
	for(uint32_t i = 0; i < count; ++i)
	{
		const size_t indexAt = kSfoHeaderSize + static_cast<size_t>(i) * kSfoIndexEntrySize;
		const uint8_t *index = data.data() + indexAt;
		const uint64_t keyStart = static_cast<uint64_t>(keyTable) + readLE16(index + 0x00);
		SfoField field;
		field.format = readLE16(index + 0x02);
		field.length = readLE32(index + 0x04);
		field.maxLength = readLE32(index + 0x08);
		const uint64_t valueStart = static_cast<uint64_t>(valueTable) + readLE32(index + 0x0C);
		if(keyStart >= valueTable || field.length > field.maxLength || valueStart > size
			|| field.maxLength > size - valueStart)
			return sfoFail(error, "PARAM.SFO entry out of bounds");
		// The key ends with a NUL before the value table starts.
		size_t keyLength = 0;
		while(keyStart + keyLength < valueTable && data[keyStart + keyLength] != 0)
			++keyLength;
		if(keyStart + keyLength >= valueTable || keyLength == 0)
			return sfoFail(error, "PARAM.SFO key out of bounds");
		field.key.assign(reinterpret_cast<const char *>(data.data() + keyStart), keyLength);
		field.indexOffset = indexAt;
		field.valueOffset = static_cast<size_t>(valueStart);
		for(const SfoField &other : fields)
			if(other.key == field.key)
				return sfoFail(error, "PARAM.SFO has that key twice");
		fields.push_back(std::move(field));
	}
	data_ = data;
	fields_ = std::move(fields);
	return true;
}

const SfoField *SfoEditor::field(const std::string &key) const
{
	for(const SfoField &f : fields_)
		if(f.key == key)
			return &f;
	return nullptr;
}

bool SfoEditor::getString(const std::string &key, std::string *value) const
{
	const SfoField *f = field(key);
	if(!f || (f->format != kSfoFormatUtf8 && f->format != kSfoFormatUtf8Special))
		return false;
	size_t length = 0;
	while(length < f->length && data_[f->valueOffset + length] != 0)
		++length;
	if(value)
		value->assign(reinterpret_cast<const char *>(data_.data() + f->valueOffset), length);
	return true;
}

bool SfoEditor::getInt32(const std::string &key, uint32_t *value) const
{
	const SfoField *f = field(key);
	if(!f || f->format != kSfoFormatInteger || f->length != 4)
		return false;
	if(value)
		*value = readLE32(data_.data() + f->valueOffset);
	return true;
}

bool SfoEditor::getUint64(const std::string &key, uint64_t *value) const
{
	const SfoField *f = field(key);
	if(!f || f->length != 8)
		return false;
	if(value)
		*value = readLE64(data_.data() + f->valueOffset);
	return true;
}

bool SfoEditor::getBytes(const std::string &key, std::vector<uint8_t> *value) const
{
	const SfoField *f = field(key);
	if(!f)
		return false;
	if(value)
		value->assign(data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset),
			data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset + f->length));
	return true;
}

bool SfoEditor::setString(const std::string &key, const std::string &value, std::string *error)
{
	const SfoField *f = field(key);
	if(!f)
		return sfoFail(error, "PARAM.SFO has no such key");
	if(f->format != kSfoFormatUtf8 && f->format != kSfoFormatUtf8Special)
		return sfoFail(error, "PARAM.SFO value is not text");
	if(value.find('\0') != std::string::npos)
		return sfoFail(error, "text with a NUL inside");
	const size_t needed = value.size() + (f->format == kSfoFormatUtf8 ? 1 : 0);
	if(needed > f->maxLength)
		return sfoFail(error, "PARAM.SFO value too small");
	std::fill(data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset),
		data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset + f->maxLength), uint8_t(0));
	std::copy(value.begin(), value.end(), data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset));
	putLE32At(data_, f->indexOffset + 0x04, static_cast<uint32_t>(needed));
	for(SfoField &mine : fields_)
		if(mine.key == key)
			mine.length = static_cast<uint32_t>(needed);
	return true;
}

bool SfoEditor::setInt32(const std::string &key, uint32_t value, std::string *error)
{
	const SfoField *f = field(key);
	if(!f)
		return sfoFail(error, "PARAM.SFO has no such key");
	if(f->format != kSfoFormatInteger || f->length != 4)
		return sfoFail(error, "PARAM.SFO value is not a 32-bit integer");
	putLE32At(data_, f->valueOffset, value);
	return true;
}

bool SfoEditor::setBytes(const std::string &key, const std::vector<uint8_t> &value, std::string *error)
{
	const SfoField *f = field(key);
	if(!f)
		return sfoFail(error, "PARAM.SFO has no such key");
	if(value.size() != f->length)
		return sfoFail(error, "PARAM.SFO value has another size");
	std::copy(value.begin(), value.end(), data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset));
	return true;
}

bool SfoEditor::writeWithin(const std::string &key, size_t offset, const uint8_t *bytes, size_t size,
	std::string *error)
{
	const SfoField *f = field(key);
	if(!f)
		return sfoFail(error, "PARAM.SFO has no such key");
	if(!bytes || offset > f->length || size > f->length - offset)
		return sfoFail(error, "PARAM.SFO value too small");
	std::copy(bytes, bytes + size, data_.begin() + static_cast<std::ptrdiff_t>(f->valueOffset + offset));
	return true;
}

SfoAccountFormat SfoEditor::accountIdFormat() const
{
	const SfoField *f = field("ACCOUNT_ID");
	if(!f)
		return SfoAccountFormat::Missing;
	if(f->length != 8)
		return SfoAccountFormat::Unexpected;
	if(f->format == kSfoFormatInteger)
		return SfoAccountFormat::Ps4Integer;
	if(f->format == kSfoFormatUtf8Special)
		return SfoAccountFormat::Ps5Binary;
	return SfoAccountFormat::Unexpected;
}

bool SfoEditor::getAccountId(std::string *storedHex) const
{
	const SfoAccountFormat format = accountIdFormat();
	if(format != SfoAccountFormat::Ps4Integer && format != SfoAccountFormat::Ps5Binary)
		return false;
	if(storedHex)
		*storedHex = sfoBytesToHex(data_.data() + field("ACCOUNT_ID")->valueOffset, 8);
	return true;
}

bool SfoEditor::setAccountId(const std::string &storedHex, std::string *error)
{
	std::vector<uint8_t> bytes;
	if(!sfoAccountHexToBytes(storedHex, &bytes))
		return sfoFail(error, "not an Account ID: 16 hexadecimal digits are needed");
	if(std::all_of(bytes.begin(), bytes.end(), [](uint8_t b) { return b == 0; }))
		return sfoFail(error, "the all-zero Account ID belongs to no one");
	const SfoAccountFormat format = accountIdFormat();
	if(format == SfoAccountFormat::Missing)
		return sfoFail(error, "PARAM.SFO has no ACCOUNT_ID");
	if(format == SfoAccountFormat::Unexpected)
		return sfoFail(error, "PARAM.SFO ACCOUNT_ID is not 8 bytes in a known format");
	return setBytes("ACCOUNT_ID", bytes, error);
}

bool sfoAccountHexToBytes(const std::string &storedHex, std::vector<uint8_t> *bytes)
{
	if(storedHex.size() != 16)
		return false;
	std::vector<uint8_t> out;
	out.reserve(8);
	for(size_t i = 0; i < 16; i += 2)
	{
		const int high = hexDigit(storedHex[i]);
		const int low = hexDigit(storedHex[i + 1]);
		if(high < 0 || low < 0)
			return false;
		out.push_back(static_cast<uint8_t>(high << 4 | low));
	}
	if(bytes)
		*bytes = std::move(out);
	return true;
}

std::string sfoBytesToHex(const uint8_t *bytes, size_t size)
{
	static const char digits[] = "0123456789abcdef";
	std::string hex;
	hex.reserve(size * 2);
	for(size_t i = 0; i < size; ++i)
	{
		hex.push_back(digits[bytes[i] >> 4]);
		hex.push_back(digits[bytes[i] & 0x0F]);
	}
	return hex;
}

std::string sfoAccountHexFromNumber(uint64_t account)
{
	uint8_t bytes[8];
	for(int i = 0; i < 8; ++i)
		bytes[i] = static_cast<uint8_t>(account >> (8 * i));
	return sfoBytesToHex(bytes, sizeof(bytes));
}

bool sfoAccountNumberFromHex(const std::string &storedHex, uint64_t *account)
{
	std::vector<uint8_t> bytes;
	if(!sfoAccountHexToBytes(storedHex, &bytes))
		return false;
	if(account)
		*account = readLE64(bytes.data());
	return true;
}

} // namespace orbislink
