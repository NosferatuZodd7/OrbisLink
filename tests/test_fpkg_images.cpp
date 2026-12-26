// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The packages themselves: built from made-up files, read back by a reader
// that shares no code with the writer (fpkg_reader.h), and compared with the
// digests of packages known to be right. If a change moves a digest, packages
// that work today change with it: be sure that is meant.
#include "fpkg_reader.h"
#include "orbislink/fpkg/param_sfo.h"
#include "orbislink/fpkg/pfs_builder.h"
#include "orbislink/fpkg/pkg_builder.h"
#include "test_support.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace orbislink::fpkg;
using namespace orbislink_test;

namespace {

namespace fs = std::filesystem;

const char *kContentId = "UP9000-SLUS20946_00-SLUS209460000001";

// A folder of its own, with accents and Japanese in its name: every test
// here also shows that such a path works.
struct TempDir
{
	const fs::path path = fs::temp_directory_path() / fs::u8path("orbislink-test-Ação テスト");
	TempDir()
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempDir()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};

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

// Bytes that say where they are: no two blocks of any two files are alike.
void fill(uint32_t seed, uint64_t offset, uint8_t *out, size_t size)
{
	uint64_t word = 0;
	for(size_t i = 0; i < size; ++i, ++offset)
	{
		if(i == 0 || (offset & 7) == 0)
		{
			word = (offset >> 3) * 0x9E3779B97F4A7C15ull + seed * 0xD6E8FEB86659FD93ull;
			word ^= word >> 29;
		}
		out[i] = static_cast<uint8_t>(word >> (offset & 7) * 8);
	}
}

Bytes made(uint32_t seed, size_t size)
{
	Bytes b(size);
	fill(seed, 0, b.data(), size);
	return b;
}

Bytes paramSfo(const std::string &category = "gd")
{
	ParamSfo sfo;
	sfo.setInteger("APP_TYPE", 1);
	sfo.setString("APP_VER", "01.00", 8);
	sfo.setInteger("ATTRIBUTE", 0);
	if(!category.empty())
		sfo.setString("CATEGORY", category, 4);
	sfo.setString("CONTENT_ID", kContentId, 48);
	sfo.setString("FORMAT", "obs", 4);
	sfo.setString("TITLE", "Test Game", 128);
	sfo.setString("TITLE_ID", "SLUS20946", 12);
	sfo.setString("VERSION", "01.00", 8);
	return sfo.serialize();
}

void add(PkgRequest &request, const std::string &target, Bytes data)
{
	PkgSource source;
	source.targetPath = target;
	source.data = std::move(data);
	request.files.push_back(std::move(source));
}

PkgRequest newRequest()
{
	PkgRequest request;
	request.contentId = kContentId;
	request.volumeTime = 1577836800; // 2020-01-01 00:00:00 UTC
	request.creationDate = "20200101";
	add(request, "sce_sys/param.sfo", paramSfo());
	add(request, "eboot.bin", made(1, 70000));
	return request;
}

std::string number(int n, int width)
{
	std::string s = std::to_string(n);
	return std::string(static_cast<size_t>(std::max(0, width - static_cast<int>(s.size()))), '0') + s;
}

struct Built
{
	std::string error;    // of the builder
	std::string problems; // of the reader
	Digest sha {};        // of the header, which holds the digests of all the rest
	std::map<std::string, uint32_t> entries; // by name
	std::vector<std::string> files;
};

// Builds the package and reads it all back: each source must be in it once,
// in the image or as an entry, with its own bytes, and nothing else.
Built build(const PkgRequest &request, const fs::path &dir)
{
	Built b;
	const fs::path out = dir / "out.pkg";
	if(!buildFakePkg(request, out.u8string(), {}, &b.error))
		return b;
	fpkg_reader::Package pkg(out);
	fpkg_reader::Problems &bad = pkg.problems;
	if(pkg.inner)
	{
		std::map<std::string, const fpkg_reader::Entry *> entries;
		for(const auto &e : pkg.entries)
			if(!e.name.empty())
			{
				entries[e.name] = &e;
				b.entries[e.name] = e.id;
			}
		for(const auto &f : pkg.inner->files)
			b.files.push_back(f.first);
		size_t inImage = 0;
		Bytes got(1 << 20), want(1 << 20);
		for(const PkgSource &s : request.files)
		{
			const std::string &path = s.targetPath;
			const auto entry = path.rfind("sce_sys/", 0) == 0 ? entries.find(path.substr(8)) : entries.end();
			const auto file = pkg.inner->files.find(path);
			if(!bad.check((entry != entries.end()) != (file != pkg.inner->files.end()), path + " is not there once"))
				continue;
			if(entry != entries.end())
			{
				// These the builder writes itself.
				if(path != "sce_sys/param.sfo" && path.find("playgo-") == std::string::npos)
					bad.check(entry->second->data == s.data, "the content of entry " + path);
				continue;
			}
			++inImage;
			std::ifstream in;
			uint64_t size = s.data.size();
			if(!s.sourcePath.empty())
			{
				in.open(fs::u8path(s.sourcePath), std::ios::binary);
				size = fs::file_size(fs::u8path(s.sourcePath));
			}
			bool equal = file->second.size == size;
			for(uint64_t at = 0; at < size && equal; at += got.size())
			{
				const size_t n = static_cast<size_t>(std::min<uint64_t>(got.size(), size - at));
				if(in.is_open())
					in.read(reinterpret_cast<char *>(want.data()), static_cast<std::streamsize>(n));
				else
					std::memcpy(want.data(), s.data.data() + at, n);
				pkg.inner->read(file->second, at, got.data(), n);
				equal = std::memcmp(got.data(), want.data(), n) == 0;
			}
			bad.check(equal, "the content of " + path);
		}
		// One the builder adds when the sources have none.
		const bool keystone = std::none_of(request.files.begin(), request.files.end(),
			[](const PkgSource &s) { return s.targetPath == "sce_sys/keystone"; });
		bad.check(pkg.inner->files.size() == inImage + (keystone ? 1 : 0),
			"files nobody asked for");
	}
	b.problems = bad.text();
	Bytes header(0x1100);
	std::ifstream(out, std::ios::binary).read(reinterpret_cast<char *>(header.data()), static_cast<std::streamsize>(header.size()));
	b.sha = sha256(header);
	return b;
}

// As build(), and the package must be right and the one expected.
Built good(const PkgRequest &request, const fs::path &dir, const char *sha)
{
	Built b = build(request, dir);
	CHECK_EQ(b.error, std::string());
	CHECK_EQ(b.problems, std::string());
	if(sha)
		CHECK_EQ(hex(b.sha), std::string(sha));
	return b;
}

// A tree with one made-up disc of `blocks` blocks, never held in memory.
void addDisc(FsDir &root, uint64_t blocks)
{
	auto disc = std::make_unique<FsFile>();
	disc->name = "disc01.iso";
	disc->parent = root.makeDirs("image");
	disc->size = disc->compressedSize = blocks * 0x10000 - 100;
	disc->read = [](uint64_t offset, uint8_t *out, size_t size) {
		// Only its place at the start of each 4 KiB: this must be quick.
		std::memset(out, 0, size);
		for(size_t i = (0x1000 - offset % 0x1000) % 0x1000; i + 8 <= size; i += 0x1000)
			fill(9, offset + i, out + i, 8);
	};
	disc->parent->files.push_back(std::move(disc));
}

} // namespace

// Over 120 MB the signatures need pointers to pointers: every real disc.
ORBISLINK_TEST(a_disc_over_120_mb_is_whole)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	add(request, "lua_include/a.lua", made(2, 700));
	const fs::path disc = dir.path / fs::u8path("Jogo é.iso");
	{
		std::ofstream out(disc, std::ios::binary);
		Bytes piece(0x10000);
		for(int i = 0; i < 1900; ++i)
		{
			std::memset(piece.data(), i, piece.size());
			fill(3, static_cast<uint64_t>(i) << 16, piece.data(), 64);
			out.write(reinterpret_cast<const char *>(piece.data()), i == 1899 ? 12345 : 0x10000);
		}
	}
	PkgSource source;
	source.targetPath = "image/disc01.iso";
	source.sourcePath = disc.u8string();
	request.files.push_back(source);
	good(request, dir.path, "d9dd2dbb32462fe53895fec84899966cc29e1cd0470dbd9b5b89d18c5464ff39");
}

// The last size with one level of pointers and the first with a second block of
// pointers in the second level, in memory.
ORBISLINK_TEST(signatures_hold_where_a_new_pointer_block_starts)
{
	const std::pair<uint64_t, const char *> cases[] = {
		{12 + 1820, "7369fa2c9744ce30532215168ba3e6b7be4777a1e38e8e77517f2c617dca449c"},
		{12 + 1820 + 1820 + 1, "02b9d288f84e1f452eb8bfe0fc2023179bbc7f4ee284eb44398cafe7bcdc4d91"},
	};
	const std::string passcode(32, '7');
	for(const auto &c : cases)
	{
		FsDir root;
		// The other blocks of the inner image and of the table before it: 8.
		addDisc(root, c.first - 8);
		PfsOptions plain;
		plain.minBlocks = 0x55;
		const PfsImage inner(root, plain);
		CHECK_EQ(inner.blockCount() + 1, c.first);
		FsDir outerRoot;
		outerRoot.files.push_back(makePfscFile(inner));
		outerRoot.files.back()->parent = &outerRoot;
		PfsOptions options;
		options.sign = options.encrypt = true;
		const Digest ekpfs = computeKeys(kContentId, passcode, 1);
		options.ekpfs.assign(ekpfs.begin(), ekpfs.end());
		options.seed.assign(16, 0);
		PfsImage outer(outerRoot, options);

		Bytes all(static_cast<size_t>(outer.size()));
		std::vector<Digest> shas(static_cast<size_t>(outer.blockCount()));
		outer.writeFinal([&](uint64_t block, const uint8_t *data, const Digest &sha) {
			std::memcpy(&all[static_cast<size_t>(block << 16)], data, 0x10000);
			shas[static_cast<size_t>(block)] = sha;
		}, {});
		Sha256 whole;
		for(const Digest &d : shas)
			whole.update(d.data(), d.size());

		fpkg_reader::Problems bad;
		fpkg_reader::OuterImage image(
			[&](uint64_t offset, uint8_t *out, size_t size) { std::memcpy(out, all.data() + offset, size); },
			all.size(), kContentId, passcode, bad);
		CHECK_EQ(bad.text(), std::string());
		CHECK_EQ(hex(whole.finish()), std::string(c.second));
	}
}

// The table in front of the inner image grows past a block at 8,063 blocks
// (504 MB); a full DVD's too. Only the layout is made: nothing is hashed.
ORBISLINK_TEST(the_block_table_holds_a_full_dvd)
{
	Sha256 tables;
	for(const uint64_t blocks : {8000, 8054, 8055, 8056, 8057, 16300, 72000, 136000})
	{
		FsDir root;
		addDisc(root, blocks);
		const PfsImage image(root, PfsOptions());
		const auto file = makePfscFile(image);
		const size_t before = static_cast<size_t>(file->size - image.size());
		Bytes table(before);
		file->read(0, table.data(), before);
		tables.update(table.data(), table.size());
		CHECK(0x400 + (image.blockCount() + 1) * 8 <= before);
		for(uint64_t i = 0; i <= image.blockCount(); ++i)
			CHECK(fpkg_reader::little(&table[0x400 + static_cast<size_t>(i) * 8], 8) == before + (i << 16));

		fpkg_reader::Problems bad;
		const fpkg_reader::InnerImage inner([&](uint64_t offset, uint8_t *out, size_t size) {
			file->read(before + offset, out, size);
		}, image.size(), bad);
		CHECK_EQ(bad.text(), std::string());
		const auto disc = inner.files.at("image/disc01.iso");
		uint8_t got[8], want[8];
		inner.read(disc, (blocks - 1) << 16, got, 8);
		fill(9, (blocks - 1) << 16, want, 8);
		CHECK(std::memcmp(got, want, 8) == 0);
	}
	CHECK_EQ(hex(tables.finish()), std::string("e0c2367ba58a73e35dbe10b0266548919943adb0bbc8f129539a688928e89994"));
}

// Around a block's size, empty ones between others, names that hash alike,
// that are not ASCII or as long as they may be, a folder deep down.
ORBISLINK_TEST(files_of_every_awkward_kind_are_whole)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	uint32_t seed = 10;
	for(const size_t size : {0, 1, 65535, 65536, 65537, 131073, 786432, 786433})
		add(request, "sizes/f" + std::to_string(size), made(seed++, size));
	for(int i = 0; i < 40; ++i)
		add(request, "mixed/m" + number(i, 2), made(seed++, i % 2 ? 100 : 0));
	add(request, "dir/xAO.bin", made(seed++, 100));
	add(request, "dir/xB0.bin", made(seed++, 70000));
	add(request, "Aç/ñandú 日本語.bin", made(seed++, 300));
	add(request, "Aç/" + std::string(255, 'x'), made(seed++, 300));
	std::string deep;
	for(int i = 0; i < 40; ++i)
		deep += "dir" + number(i, 2) + "/";
	add(request, deep + "leaf", made(seed++, 10));
	good(request, dir.path, "39f2d203548a4277ab3d5c4de8fb62153bb1d46e85b0d21b7b77f72d74c832f8");
}

// Folders whose lists end around a block's end, and more paths than one
// block of the path table holds (8,192). Mostly empty files: they take no
// room, so this is quick.
ORBISLINK_TEST(long_folders_and_long_path_tables_are_whole)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	uint32_t seed = 10;
	for(const int count : {2037, 2038, 2040, 2045, 2046, 2047})
		for(int i = 0; i < count; ++i)
			add(request, "n" + std::to_string(count) + "/file" + number(i, 4) + ".bin", made(seed++, i % 500 == 7 ? 50 : 0));
	good(request, dir.path, "5786e36489944844609d9415ea80336cbd4295795a65cc3f1b93e742f0453d7e");
}

// Trees nobody thought of; the same ones each time.
ORBISLINK_TEST(random_trees_are_whole)
{
	const TempDir dir;
	uint32_t state = 20261223;
	auto random = [&](uint32_t below) {
		state = state * 1664525u + 1013904223u;
		return (state >> 8) % below;
	};
	// Each number is drawn in a statement of its own: the order inside one is
	// the compiler's choice, and the trees must be the same everywhere.
	Sha256 all;
	for(int tree = 0; tree < 12; ++tree)
	{
		PkgRequest request = newRequest();
		std::map<std::string, bool> used;
		std::vector<std::string> folders = {""};
		for(int i = static_cast<int>(random(8)); i > 0; --i)
		{
			const std::string in = folders[random(static_cast<uint32_t>(folders.size()))];
			const size_t more = random(4) ? 3 : 200;
			folders.push_back(in + "d" + std::to_string(i) + std::string(more, 'n') + "/");
		}
		for(int i = static_cast<int>(random(60)); i > 0; --i)
		{
			const std::string in = folders[random(static_cast<uint32_t>(folders.size()))];
			const uint32_t longest = random(5) ? 12 : 250;
			const std::string name = in + "f" + std::to_string(i) + std::string(random(longest), 'x');
			const uint32_t kind = random(4);
			size_t size = kind == 0 ? 0 : kind == 1 ? random(3000) : random(4) * 65536;
			if(kind > 1)
				size += random(3);
			add(request, name, made(state, size));
		}
		// In the order they were found on the disk, which may be any.
		for(size_t i = request.files.size(); i > 1; --i)
			std::swap(request.files[i - 1], request.files[random(static_cast<uint32_t>(i))]);
		const Built b = good(request, dir.path, nullptr);
		all.update(b.sha.data(), b.sha.size());
	}
	CHECK_EQ(hex(all.finish()), std::string("1437fa8333e406f02948fc3de44fbdaab79322d5205b1ca733c6ade4a0d007bd"));
}

// What a converted PS1 disc brings from the emulator's folder.
ORBISLINK_TEST(the_emulators_own_system_files_stay_where_they_were)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	for(const char *name : {"about/right.sprx", "changeinfo/changeinfo.xml", "icon0.png", "keystone", "npbind.dat",
			"pic1.png", "save_data.png", "shareparam.json"})
		add(request, std::string("sce_sys/") + name, made(static_cast<uint32_t>(std::strlen(name)), 96));
	add(request, "app/sce_sys/icon0.png", made(5, 40));
	const Built b = good(request, dir.path, "18a020da1ce40b2c2d146d8de0f2553d6c778898552647f07da1f03e4f0b5b2c");
	CHECK_EQ(b.entries.count("icon0.png"), size_t(1));
	CHECK_EQ(b.entries.count("changeinfo/changeinfo.xml"), size_t(0));
}

// The PlayGo hash table is sized from a guess, which at some sizes (here 8.4
// GB) is too small: the package is then laid out again. One small file stands
// for all of it, and it stops before anything is packed.
ORBISLINK_TEST(a_package_bigger_than_first_thought_is_laid_out_again)
{
	const TempDir dir;
	const fs::path piece = dir.path / "piece.bin";
	std::ofstream(piece, std::ios::binary).put('x');
	fs::resize_file(piece, 4 << 20);
	PkgRequest request = newRequest();
	for(int i = 0; i < 2000; ++i)
	{
		PkgSource source;
		source.targetPath = "data/" + number(i, 4);
		source.sourcePath = piece.u8string();
		request.files.push_back(source);
	}
	std::string error;
	CHECK(!buildFakePkg(request, (dir.path / "out.pkg").u8string(),
		[](const std::string &, uint64_t done, uint64_t) { return done == 0; }, &error));
	CHECK_EQ(error, std::string("cancelled"));
}

// A name the package cannot hold is refused, not packed into a broken one.
ORBISLINK_TEST(names_a_package_cannot_hold_are_refused)
{
	const TempDir dir;
	const std::string tooLong(256, 'n');
	const struct
	{
		std::vector<std::string> targets;
		const char *says;
	} cases[] = {
		{{"data/a.bin", "data/a.bin"}, "Two files have the same place in the package. Leave one of them out: data/a.bin"},
		{{"data/a.bin", "data//a.bin"}, "Two files have the same place"},
		{{"data", "data/a.bin"}, "A file and a folder have the same name. Rename one of them: data"},
		{{"data/a.bin", "data/A.bin"}, "Two names differ only in capital letters"},
		{{"data/a.bin", "Data/b.bin"}, "Two names differ only in capital letters"},
		{{"data", "Data/b.bin"}, "Two names differ only in capital letters"},
		{{"data/" + tooLong}, "A name is too long for a package. Shorten it: data/n"},
		{{tooLong + "/a.bin"}, "A name is too long for a package"},
		{{"data/"}, "A file has no usable name in the package: data/"},
		{{"data/../a.bin"}, "A file has no usable name"},
	};
	for(const auto &c : cases)
	{
		PkgRequest request = newRequest();
		for(const std::string &target : c.targets)
			add(request, target, made(4, 10));
		const Built b = build(request, dir.path);
		CHECK_EQ(b.error.substr(0, std::strlen(c.says)), std::string(c.says));
		CHECK(fs::is_empty(dir.path));
	}
}

ORBISLINK_TEST(more_files_than_the_path_table_holds_are_refused)
{
	// Names that all hash alike ("aO" counts as "b0"), each long: the list
	// that tells them apart fills first.
	FsDir root;
	const std::string tail(220, 'x');
	auto addNamed = [&](const std::string &name) {
		auto file = std::make_unique<FsFile>();
		file->name = name;
		file->parent = &root;
		root.files.push_back(std::move(file));
	};
	auto refused = [&] {
		try
		{
			const PfsImage image(root, PfsOptions());
			return false;
		}
		catch(const std::runtime_error &e)
		{
			return std::string(e.what()).rfind("There are too many files", 0) == 0;
		}
	};
	auto alike = [&](int from, int to) {
		for(int i = from; i < to; ++i)
		{
			std::string name;
			for(int bit = 0; bit < 12; ++bit)
				name += i >> bit & 1 ? "aO" : "b0";
			addNamed(name + tail);
		}
	};
	alike(0, 2900); // 264 bytes each, in 12 blocks
	CHECK(!refused());
	alike(2900, 3100);
	CHECK(refused());

	// And many plain ones: 8 bytes each, in as many blocks.
	root.files.clear();
	for(int i = 0; i <= 12 * 8192; ++i)
		addNamed(number(i, 6));
	CHECK(refused());
}

// An add-on made as an application would not work: better to say so.
ORBISLINK_TEST(only_applications_are_packed)
{
	const TempDir dir;
	for(const char *category : {"ac", "sd", "gd", "gp", ""})
	{
		PkgRequest request = newRequest();
		request.files[0].data = paramSfo(category);
		const Built b = build(request, dir.path);
		CHECK_EQ(b.problems, std::string());
		if(category[0] == 'g' || category[0] == 0)
			CHECK_EQ(b.error, std::string());
		else
			CHECK(b.error.rfind("Only applications can be packed", 0) == 0);
	}
}

// A folder taken from a package has that package's licence and PlayGo files.
ORBISLINK_TEST(files_the_builder_makes_are_not_taken_from_the_folder)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	const Digest without = good(request, dir.path, nullptr).sha;
	// 1000 bytes: not whole AES blocks, which used to stop the build.
	for(const char *name : {"license.dat", "license.info", "psreserved.dat", "playgo-chunk.dat", "playgo-chunk.sha",
			"playgo-manifest.xml"})
		add(request, std::string("sce_sys/") + name, made(6, 1000));
	std::string error;
	CHECK(buildFakePkg(request, (dir.path / "out.pkg").u8string(), {}, &error));
	const fpkg_reader::Package pkg(dir.path / "out.pkg");
	CHECK_EQ(pkg.problems.text(), std::string());
	Bytes header(0x1100);
	std::ifstream(dir.path / "out.pkg", std::ios::binary).read(reinterpret_cast<char *>(header.data()),
		static_cast<std::streamsize>(header.size()));
	CHECK_EQ(hex(sha256(header)), hex(without));
}

// Trophies, change notes and key maps as entries of the package. The digest is
// of a package that came out the same from OpenOrbis' LibOrbisPkg (92a4e7f).
ORBISLINK_TEST(files_in_folders_of_sce_sys_become_entries)
{
	const TempDir dir;
	PkgRequest request = newRequest();
	request.systemFolders = true;
	const std::pair<const char *, uint32_t> entries[] = {
		{"changeinfo/changeinfo.xml", 0x1260}, {"changeinfo/changeinfo_30.xml", 0x127F},
		{"icon0.png", 0x1200}, {"keymap_rp/001.png", 0x1600}, {"keymap_rp/010.png", 0x1609},
		{"keymap_rp/30/010.png", 0x17F9}, {"trophy/trophy00.trp", 0x1400}, {"trophy/trophy99.trp", 0x1463},
	};
	for(const auto &e : entries)
		add(request, std::string("sce_sys/") + e.first, made(e.second, e.second));
	// Not known by name: plain files.
	add(request, "sce_sys/about/right.sprx", made(7, 100));
	add(request, "sce_sys/trophy/readme.txt", made(8, 100));
	add(request, "data/trophy/trophy00.trp", made(9, 100));
	const Built b = good(request, dir.path, "6c2bd4ff076f2f363077c0742a027bc94d04e939a65b4f4dcbaea879642da722");
	for(const auto &e : entries)
		CHECK_EQ(b.entries.at(e.first), e.second);
	CHECK_EQ(b.files.size(), size_t(5)); // eboot.bin, keystone and the three
}

TEST_MAIN()
