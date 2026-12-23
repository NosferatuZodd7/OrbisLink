// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The .tar.gz reader that unpacks the PS2 emulator files. The fixtures were
// made with Python:
//
//   gzip.compress(text, compresslevel=0 / 9, mtime=0)
//   tarfile (GNU_FORMAT / PAX_FORMAT) with a path longer than 100 characters
#include "orbislink/fpkg/classics_assets.h"
#include "orbislink/fpkg/fpkg_crypto.h"
#include "orbislink/fpkg/targz.h"
#include "targz_fixtures.h"
#include "test_support.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>

using namespace orbislink::fpkg;
using namespace orbislink_test;

namespace {

namespace fs = std::filesystem;

const char *kTextSha = "b819dccf5ffae0cb34fea677d60659833989410288936a6860e0f7c4064d5606";

std::string hex(const Digest &d)
{
	static const char *digits = "0123456789abcdef";
	std::string s;
	for(uint8_t b : d)
	{
		s += digits[b >> 4];
		s += digits[b & 15];
	}
	return s;
}

std::string inflateAll(const uint8_t *data, size_t size, std::string *error)
{
	std::string out;
	if(!gunzip(data, size, [&](const uint8_t *p, size_t n) {
			out.append(reinterpret_cast<const char *>(p), n);
			return true;
		}, error))
		return {};
	return out;
}

std::string readFile(const fs::path &p)
{
	std::ifstream in(p, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Up to 64 KB as a .gz that holds them as they are.
std::string storedGz(const std::string &data)
{
	std::string gz("\x1F\x8B\x08\0\0\0\0\0\0\x03\x01", 11);
	const auto put = [&](uint32_t v, int bytes) {
		for(int i = 0; i < bytes; ++i)
			gz += static_cast<char>(v >> (8 * i));
	};
	const uint32_t size = static_cast<uint32_t>(data.size());
	put(size, 2);
	put(~size, 2);
	gz += data;
	put(crc32(0, reinterpret_cast<const uint8_t *>(data.data()), data.size()), 4);
	put(size, 4);
	return gz;
}

// The least of the emulator archive that counts as whole, a byte a file.
std::string emulatorArchive()
{
	std::string tar;
	for(const char *file : {"Jak v2/eboot.bin", "Jak v2/ps2-emu-compiler.self", "Jak v2/sce_sys/param.sfo", "ps1hd/eboot.bin"})
	{
		std::string entry(1024, '\0');
		const std::string path = std::string("Tools/PS4/emus/") + file;
		entry.replace(0, path.size(), path);
		entry.replace(124, 11, "00000000001");
		entry[156] = '0';
		entry[512] = 'x';
		tar += entry;
	}
	return storedGz(tar + std::string(1024, '\0'));
}

// Unpacks a fixture and returns path → contents of what came out.
std::map<std::string, std::string> unpack(const uint8_t *data, size_t size, const char *name)
{
	const fs::path dir = fs::temp_directory_path() / name;
	fs::remove_all(dir);
	fs::create_directories(dir);
	const fs::path archive = dir / "a.tar.gz";
	std::ofstream(archive, std::ios::binary).write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size));
	std::map<std::string, std::string> seen;
	std::string error;
	const bool ok = extractTarGz(archive.u8string(),
		[&](const std::string &path, uint64_t) { return (dir / "out" / fs::u8path(path)).u8string(); },
		nullptr, &error);
	CHECK(ok);
	CHECK_EQ(error, std::string());
	for(const auto &e : fs::recursive_directory_iterator(dir / "out"))
		if(e.is_regular_file())
			seen[fs::relative(e.path(), dir / "out").generic_u8string()] = readFile(e.path());
	fs::remove_all(dir);
	return seen;
}

void writeFile(const fs::path &p, const void *data, size_t size)
{
	std::ofstream(p, std::ios::binary).write(static_cast<const char *>(data), static_cast<std::streamsize>(size));
}

} // namespace

ORBISLINK_TEST(inflates_stored_and_compressed_blocks)
{
	std::string error;
	const std::string stored = inflateAll(kGzStored, sizeof kGzStored, &error);
	CHECK_EQ(error, std::string());
	CHECK_EQ(hex(sha256(stored.data(), stored.size())), std::string(kTextSha));
	const std::string best = inflateAll(kGzBest, sizeof kGzBest, &error);
	CHECK_EQ(error, std::string());
	CHECK_EQ(best, stored);
	CHECK(sizeof kGzBest < sizeof kGzStored / 2);
}

ORBISLINK_TEST(refuses_damaged_gzip)
{
	std::string error;
	std::vector<uint8_t> bad(kGzBest, kGzBest + sizeof kGzBest);
	bad[bad.size() / 2] ^= 0x55;
	inflateAll(bad.data(), bad.size(), &error);
	CHECK(!error.empty());
	const uint8_t notGzip[] = {'h', 'e', 'l', 'l', 'o'};
	inflateAll(notGzip, sizeof notGzip, &error);
	CHECK_EQ(error, std::string("not a gzip file"));
	inflateAll(kGzBest, sizeof kGzBest - 10, &error);
	CHECK(!error.empty());
}

ORBISLINK_TEST(unpacks_gnu_and_pax_archives)
{
	const std::string longName = "Tools/" + [] {
		std::string s;
		for(int i = 0; i < 5; ++i)
			s += "a-very-long-folder-name-";
		return s;
	}() + "/file.txt";
	for(const auto &seen : {unpack(kTarGnu, sizeof kTarGnu, "orbislink-test-tar-gnu"),
			unpack(kTarPax, sizeof kTarPax, "orbislink-test-tar-pax")})
	{
		CHECK_EQ(seen.size(), size_t(3));
		std::string self;
		for(int i = 0; i < 10; ++i)
			self += "SELF";
		CHECK_EQ(seen.at("Tools/PS4/emus/Jak v2/eboot.bin"), self);
		CHECK_EQ(seen.at(longName), std::string("long name"));
		CHECK_EQ(seen.at("Tools/ps2ids.txt"), std::string("SLUS20946;A Real Title\n"));
	}
}

ORBISLINK_TEST(leaves_out_what_is_not_wanted)
{
	const fs::path dir = fs::temp_directory_path() / "orbislink-test-tar-pick";
	fs::remove_all(dir);
	fs::create_directories(dir);
	const fs::path archive = dir / "a.tar.gz";
	std::ofstream(archive, std::ios::binary).write(reinterpret_cast<const char *>(kTarPax), sizeof kTarPax);
	std::string error;
	int asked = 0;
	CHECK(extractTarGz(archive.u8string(),
		[&](const std::string &path, uint64_t) {
			++asked;
			return path == "Tools/ps2ids.txt" ? (dir / "ids.txt").u8string() : std::string();
		},
		nullptr, &error));
	CHECK_EQ(asked, 3);
	CHECK_EQ(readFile(dir / "ids.txt"), std::string("SLUS20946;A Real Title\n"));
	CHECK(!fs::exists(dir / "Tools"));
	fs::remove_all(dir);
}

// What a harmful archive could ask for: no end of memory, no end of disk.
ORBISLINK_TEST(refuses_an_archive_that_asks_for_too_much)
{
	const fs::path dir = fs::temp_directory_path() / "orbislink-test-tar-much";
	fs::remove_all(dir);
	fs::create_directories(dir);
	const fs::path archive = dir / "a.tar.gz";
	int asked = 0;
	const TarDestination everything = [&](const std::string &, uint64_t) {
		++asked;
		return (dir / "out").u8string();
	};
	std::string error;

	writeFile(archive, kTarPax, sizeof kTarPax);
	CHECK(!extractTarGz(archive.u8string(), everything, nullptr, &error, 10));
	CHECK_EQ(error, std::string("the archive unpacks to more than it should"));
	CHECK_EQ(asked, 0);

	// One header alone, stored: a pax record of 2 MB.
	std::string tar(512, '\0');
	tar.replace(0, 4, "path");
	tar.replace(124, 11, "00010000000");
	tar[156] = 'x';
	const std::string gz = storedGz(tar);
	writeFile(archive, gz.data(), gz.size());
	CHECK(!extractTarGz(archive.u8string(), everything, nullptr, &error));
	CHECK_EQ(error, std::string("the archive is damaged (a file's name is too long)"));
	fs::remove_all(dir);
}

ORBISLINK_TEST(an_exception_while_unpacking_is_an_error)
{
	const fs::path archive = fs::temp_directory_path() / "orbislink-test-tar-throw.tar.gz";
	writeFile(archive, kTarPax, sizeof kTarPax);
	std::string error;
	CHECK(!extractTarGz(archive.u8string(),
		[](const std::string &, uint64_t) -> std::string { throw std::length_error("no memory for it"); }, nullptr, &error));
	CHECK_EQ(error, std::string("no memory for it"));
	CHECK(!gunzip(kGzBest, sizeof kGzBest,
		[](const uint8_t *, size_t) -> bool { throw std::length_error("nor here"); }, &error));
	CHECK_EQ(error, std::string("nor here"));
	fs::remove(archive);
}

ORBISLINK_TEST(the_emulator_files_replace_only_themselves)
{
	const fs::path dir = fs::temp_directory_path() / fs::u8path("orbislink-test-emulador ção");
	fs::remove_all(dir);
	fs::create_directories(dir / "photos");
	const fs::path archive = dir / "a.tar.gz";
	const std::string whole = emulatorArchive();
	writeFile(archive, whole.data(), whole.size());
	writeFile(dir / "photos/photo.jpg", "photo", 5);
	std::string error;
	for(const char *name : {"photos", "photos/"})
	{
		CHECK(!installClassicsAssets(archive.u8string(), dir.u8string() + "/" + name, nullptr, &error));
		CHECK(error.rfind("This folder has other files in it.", 0) == 0);
		CHECK_EQ(readFile(dir / "photos/photo.jpg"), std::string("photo"));
	}

	// Into a new folder, an empty one, and over itself; a last "/" is no matter.
	fs::create_directories(dir / "empty");
	for(const char *name : {"new", "empty/", "new/"})
	{
		error.clear();
		const std::string target = dir.u8string() + "/" + name;
		CHECK(installClassicsAssets(archive.u8string(), target, nullptr, &error));
		CHECK_EQ(error, std::string());
		CHECK(hasClassicsAssets(target));
	}
	// With the emulators lost, what is left still says whose folder it is.
	fs::remove_all(dir / "new/emus");
	CHECK(installClassicsAssets(archive.u8string(), (dir / "new").u8string(), nullptr, &error));
	CHECK(hasClassicsAssets((dir / "new").u8string()));
	// Nor is one with less than both emulators taken.
	writeFile(archive, kTarPax, sizeof kTarPax);
	CHECK(!installClassicsAssets(archive.u8string(), (dir / "new").u8string(), nullptr, &error));
	CHECK(hasClassicsAssets((dir / "new").u8string()));
	// A damaged archive leaves the files that were there.
	writeFile(archive, whole.data(), whole.size() / 2);
	CHECK(!installClassicsAssets(archive.u8string(), (dir / "new").u8string(), nullptr, &error));
	CHECK(hasClassicsAssets((dir / "new").u8string()));
	CHECK_EQ(std::distance(fs::directory_iterator(dir), fs::directory_iterator()), 4);
	fs::remove_all(dir);
}

TEST_MAIN()
