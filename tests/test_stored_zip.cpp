// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/saves/stored_zip.h"

#include "test_support.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace orbislink;
namespace fs = std::filesystem;

namespace {

struct Folder
{
	fs::path path;
	Folder()
	{
		path = fs::temp_directory_path() / ("orbislink-zip-" + std::to_string(std::rand()));
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~Folder()
	{
		std::error_code ignored;
		fs::remove_all(path, ignored);
	}
};

void writeText(const fs::path &path, const std::string &text)
{
	std::ofstream(path, std::ios::binary) << text;
}

std::string readText(const fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void putLE16(std::string &out, uint16_t value)
{
	out.push_back(static_cast<char>(value & 0xFF));
	out.push_back(static_cast<char>(value >> 8));
}

void putLE32(std::string &out, uint32_t value)
{
	for(int shift = 0; shift < 32; shift += 8)
		out.push_back(static_cast<char>((value >> shift) & 0xFF));
}

// A one-entry archive written by hand, to give the reader what the writer
// never makes.
std::string handMade(const std::string &name, const std::string &data, uint16_t method = 0, uint16_t flags = 0,
	uint32_t crc = 0xFFFFFFFFu)
{
	if(crc == 0xFFFFFFFFu)
		crc = zipCrc32(0, reinterpret_cast<const uint8_t *>(data.data()), data.size());
	std::string zip;
	putLE32(zip, 0x04034b50);
	putLE16(zip, 20);
	putLE16(zip, flags);
	putLE16(zip, method);
	putLE16(zip, 0);
	putLE16(zip, 0x21);
	putLE32(zip, crc);
	putLE32(zip, static_cast<uint32_t>(data.size()));
	putLE32(zip, static_cast<uint32_t>(data.size()));
	putLE16(zip, static_cast<uint16_t>(name.size()));
	putLE16(zip, 0);
	zip += name + data;
	const uint32_t central = static_cast<uint32_t>(zip.size());
	putLE32(zip, 0x02014b50);
	putLE16(zip, 20);
	putLE16(zip, 20);
	putLE16(zip, flags);
	putLE16(zip, method);
	putLE16(zip, 0);
	putLE16(zip, 0x21);
	putLE32(zip, crc);
	putLE32(zip, static_cast<uint32_t>(data.size()));
	putLE32(zip, static_cast<uint32_t>(data.size()));
	putLE16(zip, static_cast<uint16_t>(name.size()));
	putLE16(zip, 0);
	putLE16(zip, 0);
	putLE16(zip, 0);
	putLE16(zip, 0);
	putLE32(zip, 0);
	putLE32(zip, 0);
	zip += name;
	const uint32_t centralSize = static_cast<uint32_t>(zip.size()) - central;
	putLE32(zip, 0x06054b50);
	putLE16(zip, 0);
	putLE16(zip, 0);
	putLE16(zip, 1);
	putLE16(zip, 1);
	putLE32(zip, centralSize);
	putLE32(zip, central);
	putLE16(zip, 0);
	return zip;
}

bool opens(const Folder &folder, const std::string &zip, std::string *error = nullptr)
{
	const fs::path path = folder.path / "hand.zip";
	writeText(path, zip);
	StoredZipReader reader;
	std::string why;
	const bool ok = reader.open(path.string(), &why);
	if(error)
		*error = why;
	return ok;
}

} // namespace

ORBISLINK_TEST(crc32_matches_the_standard_check_value)
{
	const std::string text = "123456789";
	CHECK_EQ(zipCrc32(0, reinterpret_cast<const uint8_t *>(text.data()), text.size()), 0xCBF43926u);
	// In two parts, the same.
	const uint32_t first = zipCrc32(0, reinterpret_cast<const uint8_t *>(text.data()), 4);
	CHECK_EQ(zipCrc32(first, reinterpret_cast<const uint8_t *>(text.data()) + 4, 5), 0xCBF43926u);
}

ORBISLINK_TEST(names_that_leave_the_folder_are_not_safe)
{
	CHECK(safeZipName("SAVEDATA00"));
	CHECK(safeZipName("SAVEDATA00.bin"));
	CHECK(safeZipName("folder/file"));
	CHECK(safeZipName("folder/"));
	CHECK(!safeZipName(""));
	CHECK(!safeZipName("/etc/passwd"));
	CHECK(!safeZipName("../up"));
	CHECK(!safeZipName("a/../../up"));
	CHECK(!safeZipName("a/./b"));
	CHECK(!safeZipName("a//b"));
	CHECK(!safeZipName("a\\b"));
	CHECK(!safeZipName("C:evil"));
	CHECK(!safeZipName(std::string("a\0b", 3)));
	CHECK(!safeZipName("line\nbreak"));
	CHECK(!safeZipName(".."));
}

// Written, read back and extracted: the same bytes, under the same names,
// stored (nothing compressed) at the root.
ORBISLINK_TEST(a_written_archive_reads_back_whole)
{
	Folder f;
	std::string image(70000, '\0');
	for(size_t i = 0; i < image.size(); ++i)
		image[i] = static_cast<char>((i * 7) & 0xFF);
	writeText(f.path / "SAVE0", image);
	writeText(f.path / "SAVE0.bin", std::string(96, 'k'));
	const fs::path zip = f.path / "out.zip";
	std::string error;
	CHECK(writeStoredZipFile({ { "SAVE0", (f.path / "SAVE0").string() }, { "SAVE0.bin", (f.path / "SAVE0.bin").string() } },
		zip.string(), &error));

	StoredZipPlan plan;
	CHECK(planStoredZip({ { "SAVE0", (f.path / "SAVE0").string() }, { "SAVE0.bin", (f.path / "SAVE0.bin").string() } },
		&plan, &error));
	CHECK_EQ(static_cast<uint64_t>(fs::file_size(zip)), plan.totalSize);

	// As the helper checks it: an end record with no comment right after the
	// central directory, and both local headers stored with no flags.
	const std::string bytes = readText(zip);
	CHECK_EQ(bytes.substr(bytes.size() - 22, 4), std::string("PK\x05\x06", 4));
	CHECK_EQ(bytes.substr(bytes.size() - 2), std::string("\0\0", 2));
	CHECK_EQ(bytes.substr(0, 4), std::string("PK\x03\x04", 4));
	CHECK_EQ(bytes.substr(6, 4), std::string("\0\0\0\0", 4));

	StoredZipReader reader;
	CHECK(reader.open(zip.string(), &error));
	CHECK_EQ(reader.entries().size(), static_cast<size_t>(2));
	const StoredZipReader::Entry *entry = reader.find("SAVE0");
	CHECK(entry != nullptr);
	CHECK_EQ(entry->size, static_cast<uint32_t>(image.size()));
	CHECK(reader.extract(*entry, (f.path / "back").string(), &error));
	CHECK(readText(f.path / "back") == image);
	CHECK(reader.extract(*reader.find("SAVE0.bin"), (f.path / "back.bin").string(), &error));
	CHECK_EQ(readText(f.path / "back.bin"), std::string(96, 'k'));
	CHECK(!fs::exists(f.path / "back.part"));
}

ORBISLINK_TEST(the_writer_refuses_bad_input)
{
	Folder f;
	writeText(f.path / "a", "x");
	std::string error;
	StoredZipPlan plan;
	CHECK(!planStoredZip({}, &plan, &error));
	CHECK(!planStoredZip({ { "../a", (f.path / "a").string() } }, &plan, &error));
	CHECK(!planStoredZip({ { "a", (f.path / "a").string() }, { "a", (f.path / "a").string() } }, &plan, &error));
	CHECK(!planStoredZip({ { "missing", (f.path / "missing").string() } }, &plan, &error));

	// A file that changes between the plan and the writing stops it.
	CHECK(planStoredZip({ { "a", (f.path / "a").string() } }, &plan, &error));
	writeText(f.path / "a", "y");
	std::string sink;
	CHECK(!writeStoredZip(plan, [&sink](const uint8_t *data, size_t size) {
		sink.append(reinterpret_cast<const char *>(data), size);
		return true;
	}, &error));
	// A sink that gives up stops it too.
	CHECK(planStoredZip({ { "a", (f.path / "a").string() } }, &plan, &error));
	CHECK(!writeStoredZip(plan, [](const uint8_t *, size_t) { return false; }, &error));
}

ORBISLINK_TEST(the_reader_refuses_what_it_should)
{
	Folder f;
	std::string error;
	CHECK(opens(f, handMade("SAVE0", "hello")));
	// Compressed, encrypted, with a data descriptor.
	CHECK(!opens(f, handMade("SAVE0", "hello", 8), &error));
	CHECK(!opens(f, handMade("SAVE0", "hello", 0, 1), &error));
	CHECK(!opens(f, handMade("SAVE0", "hello", 0, 8), &error));
	// Names that would land elsewhere.
	CHECK(!opens(f, handMade("../SAVE0", "hello"), &error));
	CHECK(!opens(f, handMade("/SAVE0", "hello"), &error));
	CHECK(!opens(f, handMade("dir\\SAVE0", "hello"), &error));
	CHECK(!opens(f, handMade("C:SAVE0", "hello"), &error));
	// Not an archive; cut short; a size that runs into the directory.
	CHECK(!opens(f, "not a zip at all, just some words here", &error));
	std::string whole = handMade("SAVE0", "hello");
	CHECK(!opens(f, whole.substr(0, whole.size() - 5), &error));
	std::string lying = whole;
	lying[18] = 50; // the local size
	CHECK(!opens(f, lying, &error));
	// ZIP64 markers.
	std::string zip64 = whole;
	zip64[zip64.size() - 6] = static_cast<char>(0xFF);
	zip64[zip64.size() - 5] = static_cast<char>(0xFF);
	zip64[zip64.size() - 4] = static_cast<char>(0xFF);
	zip64[zip64.size() - 3] = static_cast<char>(0xFF);
	CHECK(!opens(f, zip64, &error));

	// A wrong CRC opens (the CRC is only known by reading), and extracting
	// it fails without leaving a file behind.
	writeText(f.path / "bad.zip", handMade("SAVE0", "hello", 0, 0, 0x12345678u));
	StoredZipReader reader;
	CHECK(reader.open((f.path / "bad.zip").string(), &error));
	CHECK(!reader.extract(reader.entries()[0], (f.path / "out").string(), &error));
	CHECK(!fs::exists(f.path / "out"));
	CHECK(!fs::exists(f.path / "out.part"));
}

TEST_MAIN()
