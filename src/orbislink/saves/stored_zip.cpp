// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/stored_zip.h"

#include "orbislink/common/bytes.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace orbislink {

namespace {

constexpr uint32_t kLocalSignature = 0x04034b50;
constexpr uint32_t kCentralSignature = 0x02014b50;
constexpr uint32_t kEndSignature = 0x06054b50;
constexpr size_t kLocalHeaderSize = 30;
constexpr size_t kCentralHeaderSize = 46;
constexpr size_t kEndSize = 22;
// No name in a save archive comes near this; anything longer is refused.
constexpr size_t kNameMax = 1024;
// The central directory is read whole: a few entries, never megabytes.
constexpr uint64_t kCentralMax = 16ull * 1024 * 1024;
// 1980-01-01 00:00, the earliest date ZIP can write: the helper does not
// look at dates, and a fixed one makes the same files the same archive.
constexpr uint16_t kDosTime = 0;
constexpr uint16_t kDosDate = (1 << 5) | 1;
constexpr size_t kChunk = 64 * 1024;

const std::array<uint32_t, 256> &crcTable()
{
	static const std::array<uint32_t, 256> table = []() {
		std::array<uint32_t, 256> t {};
		for(uint32_t i = 0; i < 256; ++i)
		{
			uint32_t c = i;
			for(int k = 0; k < 8; ++k)
				c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : (c >> 1);
			t[i] = c;
		}
		return t;
	}();
	return table;
}

void putLE16(std::vector<uint8_t> &out, uint16_t value)
{
	out.push_back(static_cast<uint8_t>(value));
	out.push_back(static_cast<uint8_t>(value >> 8));
}

void putLE32(std::vector<uint8_t> &out, uint32_t value)
{
	for(int shift = 0; shift < 32; shift += 8)
		out.push_back(static_cast<uint8_t>(value >> shift));
}

bool fail(std::string *error, const std::string &why)
{
	if(error)
		*error = why;
	return false;
}

// The file's size and CRC, read to its end.
bool measure(const std::string &path, uint64_t *size, uint32_t *crc)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return false;
	std::vector<uint8_t> buffer(kChunk);
	uint64_t total = 0;
	uint32_t value = 0;
	while(in)
	{
		in.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
		const std::streamsize got = in.gcount();
		if(got <= 0)
			break;
		value = zipCrc32(value, buffer.data(), static_cast<size_t>(got));
		total += static_cast<uint64_t>(got);
	}
	if(in.bad())
		return false;
	*size = total;
	*crc = value;
	return true;
}

std::vector<uint8_t> localHeader(const StoredZipPlan::Item &item)
{
	std::vector<uint8_t> h;
	putLE32(h, kLocalSignature);
	putLE16(h, 20); // version needed: 2.0
	putLE16(h, 0);  // flags: none (no descriptor, not encrypted, names as they are)
	putLE16(h, 0);  // stored
	putLE16(h, kDosTime);
	putLE16(h, kDosDate);
	putLE32(h, item.crc);
	putLE32(h, item.size);
	putLE32(h, item.size);
	putLE16(h, static_cast<uint16_t>(item.name.size()));
	putLE16(h, 0); // no extra field
	h.insert(h.end(), item.name.begin(), item.name.end());
	return h;
}

std::vector<uint8_t> centralHeader(const StoredZipPlan::Item &item)
{
	std::vector<uint8_t> h;
	putLE32(h, kCentralSignature);
	putLE16(h, 20); // made by: 2.0
	putLE16(h, 20); // needed: 2.0
	putLE16(h, 0);
	putLE16(h, 0);
	putLE16(h, kDosTime);
	putLE16(h, kDosDate);
	putLE32(h, item.crc);
	putLE32(h, item.size);
	putLE32(h, item.size);
	putLE16(h, static_cast<uint16_t>(item.name.size()));
	putLE16(h, 0); // extra
	putLE16(h, 0); // comment
	putLE16(h, 0); // disk
	putLE16(h, 0); // internal attributes
	putLE32(h, 0); // external attributes
	putLE32(h, item.offset);
	h.insert(h.end(), item.name.begin(), item.name.end());
	return h;
}

bool readAt(std::ifstream &in, uint64_t offset, uint8_t *out, size_t size)
{
	in.clear();
	in.seekg(static_cast<std::streamoff>(offset));
	if(!in)
		return false;
	in.read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(size));
	return in.gcount() == static_cast<std::streamsize>(size);
}

} // namespace

uint32_t zipCrc32(uint32_t crc, const uint8_t *data, size_t size)
{
	const std::array<uint32_t, 256> &table = crcTable();
	uint32_t c = crc ^ 0xFFFFFFFFu;
	for(size_t i = 0; i < size; ++i)
		c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

bool safeZipName(const std::string &name)
{
	if(name.empty() || name.size() > kNameMax || name.front() == '/')
		return false;
	for(const char c : name)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		if(u < 0x20 || u == 0x7F || c == '\\' || c == ':')
			return false;
	}
	// Each part between slashes: a plain name. A trailing slash (a folder
	// entry) leaves one empty part at the end, which is allowed.
	size_t start = 0;
	while(start <= name.size())
	{
		const size_t slash = name.find('/', start);
		const size_t end = slash == std::string::npos ? name.size() : slash;
		const std::string part = name.substr(start, end - start);
		const bool last = slash == std::string::npos;
		if(part == "." || part == ".." || (part.empty() && !(last && end == name.size() && start > 0)))
			return false;
		if(last)
			break;
		start = slash + 1;
	}
	return true;
}

bool planStoredZip(const std::vector<ZipInput> &inputs, StoredZipPlan *plan, std::string *error)
{
	plan->items.clear();
	plan->totalSize = 0;
	if(inputs.empty() || inputs.size() >= 0xFFFF)
		return fail(error, "Nothing to put in the archive.");
	std::set<std::string> names;
	uint64_t offset = 0;
	uint64_t central = 0;
	for(const ZipInput &input : inputs)
	{
		if(!safeZipName(input.name) || input.name.back() == '/')
			return fail(error, "Not a name a ZIP archive can safely carry: " + input.name);
		if(!names.insert(input.name).second)
			return fail(error, "The same name twice in one archive: " + input.name);
		uint64_t size = 0;
		uint32_t crc = 0;
		if(!measure(input.path, &size, &crc))
			return fail(error, "Could not read " + input.name + ".");
		if(size > kStoredZipMax || offset > kStoredZipMax)
			return fail(error, "Too big for a ZIP archive without ZIP64: " + input.name);
		StoredZipPlan::Item item;
		item.name = input.name;
		item.path = input.path;
		item.size = static_cast<uint32_t>(size);
		item.crc = crc;
		item.offset = static_cast<uint32_t>(offset);
		offset += kLocalHeaderSize + input.name.size() + size;
		central += kCentralHeaderSize + input.name.size();
		plan->items.push_back(item);
	}
	plan->totalSize = offset + central + kEndSize;
	if(plan->totalSize > kStoredZipMax)
		return fail(error, "Too big for a ZIP archive without ZIP64.");
	return true;
}

bool writeStoredZip(const StoredZipPlan &plan, const std::function<bool(const uint8_t *, size_t)> &sink,
	std::string *error, const std::function<void(uint64_t done)> &progress)
{
	uint64_t written = 0;
	auto emit = [&](const uint8_t *data, size_t size) {
		if(!sink(data, size))
			return false;
		written += size;
		if(progress)
			progress(written);
		return true;
	};
	const std::string stopped = "The archive could not be written to its end.";
	std::vector<uint8_t> buffer(kChunk);
	for(const StoredZipPlan::Item &item : plan.items)
	{
		if(written != item.offset)
			return fail(error, "The archive's plan does not add up.");
		const std::vector<uint8_t> header = localHeader(item);
		if(!emit(header.data(), header.size()))
			return fail(error, stopped);
		std::ifstream in(fs::u8path(item.path), std::ios::binary);
		if(!in)
			return fail(error, "Could not read " + item.name + ".");
		uint64_t left = item.size;
		uint32_t crc = 0;
		while(left > 0)
		{
			const size_t want = static_cast<size_t>(std::min<uint64_t>(left, buffer.size()));
			in.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(want));
			if(in.gcount() != static_cast<std::streamsize>(want))
				return fail(error, item.name + " changed while it was being sent.");
			crc = zipCrc32(crc, buffer.data(), want);
			if(!emit(buffer.data(), want))
				return fail(error, stopped);
			left -= want;
		}
		// Longer now, or other bytes than were measured: the header already
		// said otherwise, so the archive would lie.
		char extra = 0;
		if(crc != item.crc || in.read(&extra, 1))
			return fail(error, item.name + " changed while it was being sent.");
	}
	const uint64_t centralStart = written;
	for(const StoredZipPlan::Item &item : plan.items)
	{
		const std::vector<uint8_t> header = centralHeader(item);
		if(!emit(header.data(), header.size()))
			return fail(error, stopped);
	}
	std::vector<uint8_t> end;
	putLE32(end, kEndSignature);
	putLE16(end, 0);
	putLE16(end, 0);
	putLE16(end, static_cast<uint16_t>(plan.items.size()));
	putLE16(end, static_cast<uint16_t>(plan.items.size()));
	putLE32(end, static_cast<uint32_t>(written - centralStart));
	putLE32(end, static_cast<uint32_t>(centralStart));
	putLE16(end, 0); // no comment
	if(!emit(end.data(), end.size()))
		return fail(error, stopped);
	if(written != plan.totalSize)
		return fail(error, "The archive's plan does not add up.");
	return true;
}

bool writeStoredZipFile(const std::vector<ZipInput> &inputs, const std::string &zipPath, std::string *error)
{
	StoredZipPlan plan;
	if(!planStoredZip(inputs, &plan, error))
		return false;
	std::ofstream out(fs::u8path(zipPath), std::ios::binary | std::ios::trunc);
	if(!out)
		return fail(error, "Could not write " + zipPath + ".");
	const bool ok = writeStoredZip(plan, [&out](const uint8_t *data, size_t size) {
		out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size));
		return static_cast<bool>(out);
	}, error);
	out.close();
	if(!ok || !out)
	{
		std::error_code ignored;
		fs::remove(fs::u8path(zipPath), ignored);
		return ok ? fail(error, "Could not write " + zipPath + ".") : false;
	}
	return true;
}

bool StoredZipReader::open(const std::string &path, std::string *error)
{
	path_ = path;
	entries_.clear();
	std::error_code sizeError;
	const uint64_t fileSize = fs::file_size(fs::u8path(path), sizeError);
	if(sizeError)
		return fail(error, "The archive could not be read.");
	if(fileSize < kEndSize || fileSize > kStoredZipMax + 1)
		return fail(error, "Not a ZIP archive of a size this reads.");
	std::ifstream in(fs::u8path(path), std::ios::binary);
	if(!in)
		return fail(error, "The archive could not be read.");

	// The end record: at the very end, or before a comment (up to 64 KiB).
	const uint64_t tail = std::min<uint64_t>(fileSize, kEndSize + 0xFFFF);
	std::vector<uint8_t> last(static_cast<size_t>(tail));
	if(!readAt(in, fileSize - tail, last.data(), last.size()))
		return fail(error, "The archive could not be read.");
	int64_t found = -1;
	for(int64_t i = static_cast<int64_t>(tail - kEndSize); i >= 0; --i)
	{
		const uint8_t *p = last.data() + i;
		if(readLE32(p) == kEndSignature && static_cast<uint64_t>(i) + kEndSize + readLE16(p + 20) == tail)
		{
			found = i;
			break;
		}
	}
	if(found < 0)
		return fail(error, "Not a ZIP archive (no end record).");
	const uint8_t *end = last.data() + found;
	const uint64_t endOffset = fileSize - tail + static_cast<uint64_t>(found);
	const uint16_t disk = readLE16(end + 4);
	const uint16_t centralDisk = readLE16(end + 6);
	const uint16_t onDisk = readLE16(end + 8);
	const uint16_t count = readLE16(end + 10);
	const uint32_t centralSize = readLE32(end + 12);
	const uint32_t centralOffset = readLE32(end + 16);
	if(disk != 0 || centralDisk != 0 || onDisk != count)
		return fail(error, "Archives in several parts are not supported.");
	if(count == 0xFFFF || centralSize == 0xFFFFFFFFu || centralOffset == 0xFFFFFFFFu)
		return fail(error, "ZIP64 archives are not supported.");
	if(static_cast<uint64_t>(centralOffset) + centralSize != endOffset || centralSize > kCentralMax)
		return fail(error, "The archive's central directory is not where it says.");

	std::vector<uint8_t> central(centralSize);
	if(centralSize > 0 && !readAt(in, centralOffset, central.data(), central.size()))
		return fail(error, "The archive's central directory could not be read.");

	struct Span
	{
		uint64_t start;
		uint64_t end;
	};
	std::vector<Span> spans;
	std::set<std::string> names;
	size_t pos = 0;
	for(uint16_t i = 0; i < count; ++i)
	{
		if(central.size() - pos < kCentralHeaderSize || readLE32(central.data() + pos) != kCentralSignature)
			return fail(error, "The archive's central directory is damaged.");
		const uint8_t *h = central.data() + pos;
		const uint16_t flags = readLE16(h + 8);
		const uint16_t method = readLE16(h + 10);
		const uint32_t crc = readLE32(h + 16);
		const uint32_t packed = readLE32(h + 20);
		const uint32_t size = readLE32(h + 24);
		const uint16_t nameSize = readLE16(h + 28);
		const uint16_t extraSize = readLE16(h + 30);
		const uint16_t commentSize = readLE16(h + 32);
		const uint16_t startDisk = readLE16(h + 34);
		const uint32_t localOffset = readLE32(h + 42);
		const size_t record = kCentralHeaderSize + nameSize + extraSize + commentSize;
		if(central.size() - pos < record)
			return fail(error, "The archive's central directory is damaged.");
		const std::string name(reinterpret_cast<const char *>(h + kCentralHeaderSize), nameSize);
		pos += record;
		if(flags & 0x0001)
			return fail(error, "Encrypted archives are not supported.");
		if(flags & 0x0008)
			return fail(error, "Archives with data descriptors are not supported.");
		if(method != 0)
			return fail(error, "The archive has compressed files; only stored ones are taken.");
		if(packed != size || size == 0xFFFFFFFFu || localOffset == 0xFFFFFFFFu || startDisk != 0)
			return fail(error, "The archive's sizes do not add up.");
		if(!safeZipName(name))
			return fail(error, "The archive has a name that would lead outside its folder.");
		if(!names.insert(name).second)
			return fail(error, "The archive has the same name twice.");

		// The local header must say the same.
		uint8_t local[kLocalHeaderSize];
		if(static_cast<uint64_t>(localOffset) + kLocalHeaderSize > centralOffset
			|| !readAt(in, localOffset, local, sizeof(local)) || readLE32(local) != kLocalSignature)
			return fail(error, "The archive's entries are not where it says.");
		const uint16_t localNameSize = readLE16(local + 26);
		const uint16_t localExtraSize = readLE16(local + 28);
		if(readLE16(local + 6) != flags || readLE16(local + 8) != method || readLE32(local + 14) != crc
			|| readLE32(local + 18) != packed || readLE32(local + 22) != size || localNameSize != nameSize)
			return fail(error, "The archive's entries disagree with its directory.");
		std::string localName(nameSize, '\0');
		if(nameSize > 0
			&& !readAt(in, static_cast<uint64_t>(localOffset) + kLocalHeaderSize,
				reinterpret_cast<uint8_t *>(&localName[0]), nameSize))
			return fail(error, "The archive could not be read.");
		if(localName != name)
			return fail(error, "The archive's entries disagree with its directory.");
		const uint64_t dataOffset = static_cast<uint64_t>(localOffset) + kLocalHeaderSize + nameSize + localExtraSize;
		const uint64_t dataEnd = dataOffset + size;
		if(dataEnd > centralOffset)
			return fail(error, "The archive's entries run into its directory.");
		spans.push_back({ localOffset, dataEnd });
		if(name.back() == '/')
		{
			if(size != 0)
				return fail(error, "The archive has a folder with data.");
			continue;
		}
		entries_.push_back({ name, size, crc, dataOffset });
	}
	if(pos != central.size())
		return fail(error, "The archive's central directory is damaged.");
	std::sort(spans.begin(), spans.end(), [](const Span &a, const Span &b) { return a.start < b.start; });
	for(size_t i = 1; i < spans.size(); ++i)
		if(spans[i].start < spans[i - 1].end)
			return fail(error, "The archive's entries overlap.");
	return true;
}

const StoredZipReader::Entry *StoredZipReader::find(const std::string &name) const
{
	for(const Entry &entry : entries_)
		if(entry.name == name)
			return &entry;
	return nullptr;
}

bool StoredZipReader::extract(const Entry &entry, const std::string &destination, std::string *error) const
{
	std::ifstream in(fs::u8path(path_), std::ios::binary);
	if(!in)
		return fail(error, "The archive could not be read.");
	in.seekg(static_cast<std::streamoff>(entry.dataOffset));
	const fs::path part = fs::u8path(destination + ".part");
	std::error_code ignored;
	{
		std::ofstream out(part, std::ios::binary | std::ios::trunc);
		if(!out)
			return fail(error, "Could not write " + destination + ".");
		std::vector<uint8_t> buffer(kChunk);
		uint64_t left = entry.size;
		uint32_t crc = 0;
		while(left > 0)
		{
			const size_t want = static_cast<size_t>(std::min<uint64_t>(left, buffer.size()));
			in.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(want));
			if(in.gcount() != static_cast<std::streamsize>(want))
			{
				out.close();
				fs::remove(part, ignored);
				return fail(error, "The archive ends inside " + entry.name + ".");
			}
			crc = zipCrc32(crc, buffer.data(), want);
			out.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(want));
			left -= want;
		}
		out.close();
		if(!out)
		{
			fs::remove(part, ignored);
			return fail(error, "Could not write " + destination + ".");
		}
		if(crc != entry.crc)
		{
			fs::remove(part, ignored);
			return fail(error, entry.name + " is damaged in the archive (its CRC does not match).");
		}
	}
	std::error_code moved;
	fs::rename(part, fs::u8path(destination), moved);
	if(moved)
	{
		fs::remove(part, ignored);
		return fail(error, "Could not write " + destination + ": " + moved.message());
	}
	return true;
}

} // namespace orbislink
