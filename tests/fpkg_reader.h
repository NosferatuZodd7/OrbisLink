// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Reads back a finished fake package, for the tests. On purpose it shares
// nothing with the code that writes them: a mistake in the writer cannot hide
// behind the same mistake here. The content ID and the passcode are all it
// needs. What it finds wrong is a list of sentences; none means that every
// digest, signature and block pointer holds and that the folders, the path
// table and the inodes agree. What it cannot judge: the fields wrapped with
// RSA, and whether a console agrees.
#pragma once

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fpkg_reader {

using Data = std::vector<uint8_t>;
using Hash = std::array<uint8_t, 32>;
using ReadAt = std::function<void(uint64_t offset, uint8_t *out, size_t size)>;

constexpr uint64_t kBlock = 0x10000;

inline uint64_t little(const uint8_t *p, int bytes)
{
	uint64_t v = 0;
	while(bytes-- > 0)
		v = v << 8 | p[bytes];
	return v;
}
inline uint64_t big(const uint8_t *p, int bytes)
{
	uint64_t v = 0;
	for(int i = 0; i < bytes; ++i)
		v = v << 8 | p[i];
	return v;
}
inline uint32_t le32(const uint8_t *p) { return static_cast<uint32_t>(little(p, 4)); }
inline uint32_t be32(const uint8_t *p) { return static_cast<uint32_t>(big(p, 4)); }

class Hasher
{
public:
	Hasher() : ctx_(EVP_MD_CTX_new(), EVP_MD_CTX_free) { EVP_DigestInit_ex(ctx_.get(), EVP_sha256(), nullptr); }
	void add(const void *p, size_t n) { EVP_DigestUpdate(ctx_.get(), p, n); }
	Hash done()
	{
		Hash h {};
		EVP_DigestFinal_ex(ctx_.get(), h.data(), nullptr);
		return h;
	}

private:
	std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx_;
};

inline Hash shaOf(const void *p, size_t n)
{
	Hasher h;
	h.add(p, n);
	return h.done();
}
inline Hash macOf(const Hash &key, const void *p, size_t n)
{
	Hash h {};
	HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), static_cast<const uint8_t *>(p), n, h.data(), nullptr);
	return h;
}
inline bool same(const uint8_t *p, const Hash &h) { return std::memcmp(p, h.data(), h.size()) == 0; }

struct Problems : std::vector<std::string>
{
	bool check(bool good, const std::string &what)
	{
		// A few say enough; thousands would only hide the first.
		if(!good && size() < 20)
			push_back(what);
		return good;
	}
	std::string text() const
	{
		std::string all;
		for(const std::string &p : *this)
			all += (all.empty() ? "" : "; ") + p;
		return all;
	}
};

struct FoundFile
{
	uint64_t offset = 0; // in the inner image
	uint64_t size = 0;
};

// ───────────────────────────────── the inner image: plain, holds the files

class InnerImage
{
public:
	std::map<std::string, FoundFile> files; // "data/a.bin"
	size_t dirs = 0;
	uint64_t pathTableSize = 0;

	InnerImage(ReadAt read, uint64_t size, Problems &bad) : read_(std::move(read)), size_(size), bad_(bad)
	{
		Data super = blocks(0, 1);
		bad_.check(le32(&super[8]) == 20130315, "inner superblock");
		bad_.check(little(&super[0x38], 8) * kBlock == size_, "inner block count");
		inodeCount_ = little(&super[0x30], 8);
		inodes_ = blocks(1, little(&super[0x40], 8));

		const Data top = blocks(inode(0).first, 1);
		std::map<std::string, uint32_t> named;
		eachName(top, "super root", [&](uint32_t number, uint32_t, const std::string &name) { named[name] = number; });
		const Data table = content(named.at("flat_path_table"), "flat_path_table");
		pathTableSize = table.size();
		for(size_t at = 0; at + 8 <= table.size(); at += 8)
		{
			const uint32_t hash = le32(&table[at]);
			bad_.check(at == 0 || hash > le32(&table[at - 8]), "flat_path_table is out of order");
			paths_[hash] = le32(&table[at + 4]);
		}
		if(named.count("collision_resolver"))
			resolver_ = content(named["collision_resolver"], "collision_resolver");
		const uint32_t root = named.at("uroot");
		walk(root, root, "");
		bad_.check(hashes_.size() == paths_.size(), "flat_path_table lists paths that are not there");
		bad_.check(named.size() + files.size() + dirs + 1 == inodeCount_, "inodes nobody names");
		std::sort(used_.begin(), used_.end());
		for(size_t i = 1; i < used_.size(); ++i)
			bad_.check(used_[i - 1].second <= used_[i].first,
				"block " + std::to_string(used_[i].first) + " belongs to two files");
	}

	void read(const FoundFile &f, uint64_t offset, uint8_t *out, size_t size) const { read_(f.offset + offset, out, size); }

private:
	struct Node
	{
		uint64_t first = 0, blocks = 0, size = 0;
		uint32_t mode = 0, links = 0;
	};

	Data blocks(uint64_t first, uint64_t count) const
	{
		if(first > size_ / kBlock || count > size_ / kBlock - first)
			throw std::runtime_error("a block past the end of the inner image");
		Data d(static_cast<size_t>(count * kBlock));
		read_(first * kBlock, d.data(), d.size());
		return d;
	}

	Node inode(uint32_t number) const
	{
		const size_t at = number / 390 * kBlock + number % 390 * 0xA8;
		if(at + 0xA8 > inodes_.size())
			throw std::runtime_error("an inode past the end of the table");
		const uint8_t *p = &inodes_[at];
		Node n;
		n.mode = static_cast<uint32_t>(little(p, 2));
		n.links = static_cast<uint32_t>(little(p + 2, 2));
		n.size = little(p + 8, 8);
		n.blocks = le32(p + 0x60);
		n.first = le32(p + 0x64);
		for(uint32_t i = 1; i < 12 && i < n.blocks; ++i)
		{
			const uint32_t b = le32(p + 0x64 + 4 * i);
			bad_.check(b == 0xFFFFFFFFu || b == n.first + i, "inode " + std::to_string(number) + " is in pieces");
		}
		return n;
	}

	Node claim(uint32_t number, const std::string &what)
	{
		const Node n = inode(number);
		bad_.check(n.blocks == (n.size + kBlock - 1) / kBlock, "the block count of " + what);
		bad_.check(n.first + n.blocks <= size_ / kBlock, what + " ends past the image");
		if(n.blocks > 0)
			used_.push_back({n.first, n.first + n.blocks});
		return n;
	}
	Data content(uint32_t number, const std::string &what)
	{
		const Node n = claim(number, what);
		Data d = blocks(n.first, n.blocks);
		d.resize(static_cast<size_t>(n.size));
		return d;
	}

	void eachName(const Data &d, const std::string &where,
		const std::function<void(uint32_t, uint32_t, const std::string &)> &use) const
	{
		for(size_t at = 0; at < d.size();)
		{
			const size_t left = kBlock - at % kBlock;
			const uint32_t size = left < 16 ? 0 : le32(&d[at + 12]);
			if(size == 0)
			{
				at += left;
				continue;
			}
			const uint32_t length = le32(&d[at + 8]);
			if(size > left || length + 16 > size)
				throw std::runtime_error("a broken name in " + where);
			use(le32(&d[at]), le32(&d[at + 4]), std::string(reinterpret_cast<const char *>(&d[at + 16]), length));
			at += size;
		}
	}

	void lookUp(const std::string &path, uint32_t number, bool dir)
	{
		uint32_t hash = 0;
		for(unsigned char c : path)
			hash = hash * 31 + (c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
		hashes_[hash] = true;
		const auto it = paths_.find(hash);
		if(!bad_.check(it != paths_.end(), path + " is not in the flat_path_table"))
			return;
		if(!(it->second & 0x80000000u))
		{
			bad_.check(it->second == (number | (dir ? 0x20000000u : 0u)), "the flat_path_table's entry of " + path);
			return;
		}
		bool found = false;
		for(size_t at = it->second & 0x7FFFFFFF; at + 16 <= resolver_.size() && le32(&resolver_[at + 12]) != 0;
			at += le32(&resolver_[at + 12]))
		{
			const uint32_t length = le32(&resolver_[at + 8]);
			if(at + 16 + length <= resolver_.size() && length == path.size()
				&& std::memcmp(&resolver_[at + 16], path.data(), length) == 0)
				found = le32(&resolver_[at]) == number && le32(&resolver_[at + 4]) == (dir ? 3u : 2u);
		}
		bad_.check(found, path + " is not in the collision_resolver");
	}

	void walk(uint32_t number, uint32_t parent, const std::string &path)
	{
		const std::string what = "folder " + (path.empty() ? "/" : path);
		const Data d = content(number, what);
		uint32_t folders = 0, seen = 0;
		std::map<std::string, bool> names;
		std::vector<std::pair<uint32_t, std::string>> inside;
		eachName(d, what, [&](uint32_t child, uint32_t type, const std::string &name) {
			if(seen++ < 2)
			{
				bad_.check(seen == 1 ? name == "." && child == number : name == ".." && child == parent,
					"the dot entries of " + what);
				return;
			}
			bad_.check(names.emplace(name, true).second, name + " is twice in " + what);
			const std::string full = path + "/" + name;
			lookUp(full, child, type == 3);
			if(type == 3)
			{
				++folders;
				inside.emplace_back(child, full);
				return;
			}
			const Node n = claim(child, full);
			bad_.check((n.mode & 0xF000) == 0x8000 && n.links == 1, "the inode of " + full);
			files[full.substr(1)] = {n.first * kBlock, n.size};
		});
		const Node self = inode(number);
		bad_.check((self.mode & 0xF000) == 0x4000 && self.links == 2 + folders + (path.empty() ? 1 : 0),
			"the inode of " + what);
		dirs += folders;
		for(const auto &sub : inside)
			walk(sub.first, number, sub.second);
	}

	ReadAt read_;
	uint64_t size_;
	Problems &bad_;
	uint64_t inodeCount_ = 0;
	Data inodes_;
	std::map<uint32_t, uint32_t> paths_;
	std::map<uint32_t, bool> hashes_;
	Data resolver_;
	std::vector<std::pair<uint64_t, uint64_t>> used_;
};

// ───────────────────────────────── the outer image: signed and encrypted

// Checks every block of the outer image and gives access to the file it
// holds, the inner image behind its PFSC table.
class OuterImage
{
public:
	uint64_t innerSize = 0;

	OuterImage(ReadAt read, uint64_t size, const std::string &contentId, const std::string &passcode, Problems &bad)
		: read_(std::move(read)), count_(size / kBlock), bad_(bad), ctx_(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free)
	{
		uint8_t index[4] = {0, 0, 0, 1}, id[48] = {};
		std::memcpy(id, contentId.data(), std::min<size_t>(contentId.size(), 48));
		Data seed;
		for(const Hash &h : {shaOf(index, 4), shaOf(id, 48)})
			seed.insert(seed.end(), h.begin(), h.end());
		seed.insert(seed.end(), passcode.begin(), passcode.end());
		const Hash root = shaOf(seed.data(), seed.size());

		Data super(kBlock);
		read_(0, super.data(), kBlock);
		bad_.check(little(&super[0x38], 8) == count_, "outer block count");
		uint8_t salted[20] = {1};
		std::memcpy(salted + 4, &super[0x370], 16);
		const Hash cipher = macOf(root, salted, 20);
		salted[0] = 2;
		sign_ = macOf(root, salted, 20);
		std::memcpy(key_, &cipher[16], 16);
		std::memcpy(key_ + 16, &cipher[0], 16);
		EVP_DecryptInit_ex(ctx_.get(), EVP_aes_128_xts(), nullptr, key_, nullptr);

		Data bare(super.begin(), super.begin() + 0x5A0);
		std::memset(&bare[0x380], 0, 36);
		bad_.check(same(&super[0x380], macOf(sign_, bare.data(), bare.size())), "the superblock's signature");
		for(uint64_t i = 0; i < little(&super[0x40], 8) && i < 12; ++i)
		{
			const Data block = signedBlock(&super[0xB8 + 36 * i], "inode table").second;
			inodes_.insert(inodes_.end(), block.begin(), block.end());
		}

		const Data top = whole(0, "super root");
		whole(named(top, "flat_path_table"), "outer flat_path_table");
		const uint32_t image = named(whole(named(top, "uroot"), "outer uroot"), "pfs_image.dat");
		uint64_t next = 0;
		eachBlock(image, "pfs_image.dat", [&](uint64_t number, const Data &data) {
			if(next == 0)
			{
				first_ = next = number;
				readTable(data);
			}
			bad_.check(number == next++, "pfs_image.dat is in pieces");
		});
		const uint64_t file = little(&inodes_[image * 0x2C8 + 8], 8);
		bad_.check((next - first_) * kBlock >= file && dataAt_ + innerSize == file, "the size of pfs_image.dat");
		// The table of a big image is longer than the first block.
		Data table(static_cast<size_t>(innerSize / kBlock + 1) * 8);
		bad_.check(tableAt_ + table.size() <= dataAt_, "the PFSC table runs into the data");
		readFile(tableAt_, table.data(), table.size());
		for(size_t i = 0; i * 8 < table.size(); ++i)
			bad_.check(little(&table[i * 8], 8) == dataAt_ + i * kBlock, "the PFSC table");
	}

	void readInner(uint64_t offset, uint8_t *out, size_t size) { readFile(dataAt_ + offset, out, size); }

private:
	void decrypt(uint64_t number, Data &data)
	{
		read_(number * kBlock, data.data(), kBlock);
		for(uint64_t s = 0; s < 16; ++s)
		{
			uint8_t tweak[16] = {};
			for(int i = 0; i < 8; ++i)
				tweak[i] = static_cast<uint8_t>((number * 16 + s) >> (8 * i));
			int n = 0;
			EVP_DecryptInit_ex(ctx_.get(), nullptr, nullptr, nullptr, tweak);
			EVP_DecryptUpdate(ctx_.get(), &data[s * 0x1000], &n, &data[s * 0x1000], 0x1000);
		}
	}
	// A pointer is 32 bytes of signature and 4 of block number.
	std::pair<uint64_t, Data> signedBlock(const uint8_t *pointer, const std::string &what)
	{
		const uint64_t number = le32(pointer + 32);
		if(number == 0 || number >= count_)
			throw std::runtime_error("a block of " + what + " is outside the image");
		Data data(kBlock);
		decrypt(number, data);
		bad_.check(same(pointer, macOf(sign_, data.data(), kBlock)),
			"the signature of block " + std::to_string(number) + " (" + what + ")");
		return {number, std::move(data)};
	}
	void eachBlock(uint32_t number, const std::string &what, const std::function<void(uint64_t, const Data &)> &use)
	{
		if((number + 1) * size_t(0x2C8) > inodes_.size())
			throw std::runtime_error("no inode for " + what);
		const uint8_t *inode = &inodes_[number * size_t(0x2C8)]; // 92 fit in a block; there are 4
		uint64_t left = le32(inode + 0x60);
		auto pointers = [&](const uint8_t *at, uint64_t most) {
			for(uint64_t i = 0; i < most && left > 0; ++i, --left)
			{
				const auto block = signedBlock(at + 36 * i, what);
				use(block.first, block.second);
			}
		};
		constexpr uint64_t perBlock = kBlock / 36;
		pointers(inode + 0x64, 12);
		if(left > 0)
			pointers(signedBlock(inode + 0x64 + 36 * 12, what).second.data(), perBlock);
		if(left > 0)
		{
			const Data second = signedBlock(inode + 0x64 + 36 * 13, what).second;
			for(uint64_t i = 0; i < perBlock && left > 0; ++i)
				pointers(signedBlock(&second[36 * i], what).second.data(), perBlock);
		}
		bad_.check(left == 0, "blocks of " + what + " that nothing points to");
	}
	Data whole(uint32_t number, const std::string &what)
	{
		Data all;
		eachBlock(number, what, [&](uint64_t, const Data &d) { all.insert(all.end(), d.begin(), d.end()); });
		return all;
	}
	static uint32_t named(const Data &dir, const std::string &name)
	{
		for(size_t at = 0; at + 16 <= dir.size() && le32(&dir[at + 12]) != 0; at += le32(&dir[at + 12]))
			if(std::string(reinterpret_cast<const char *>(&dir[at + 16]), le32(&dir[at + 8])) == name)
				return le32(&dir[at]);
		throw std::runtime_error("no " + name + " in the outer image");
	}
	void readTable(const Data &d)
	{
		bad_.check(std::memcmp(d.data(), "PFSC", 4) == 0, "PFSC magic");
		tableAt_ = little(&d[24], 8);
		dataAt_ = little(&d[32], 8);
		innerSize = little(&d[40], 8);
	}
	void readFile(uint64_t offset, uint8_t *out, size_t size)
	{
		while(size > 0)
		{
			const uint64_t number = first_ + offset / kBlock;
			if(number >= count_)
				throw std::runtime_error("a read past pfs_image.dat");
			if(number != cached_)
			{
				cache_.resize(kBlock);
				decrypt(number, cache_);
				cached_ = number;
			}
			const size_t n = static_cast<size_t>(std::min<uint64_t>(size, kBlock - offset % kBlock));
			std::memcpy(out, &cache_[static_cast<size_t>(offset % kBlock)], n);
			out += n;
			offset += n;
			size -= n;
		}
	}

	ReadAt read_;
	uint64_t count_;
	Problems &bad_;
	std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx_;
	uint8_t key_[32] = {};
	Hash sign_ {};
	Data inodes_;
	uint64_t first_ = 0, tableAt_ = 0, dataAt_ = 0;
	uint64_t cached_ = 0;
	Data cache_;
};

// ───────────────────────────────── the package

struct Entry
{
	uint32_t id = 0;
	std::string name;
	Data data; // as it is in the file: the licence stays encrypted
};

class Package
{
public:
	Problems problems;
	std::vector<Entry> entries;
	std::unique_ptr<OuterImage> outer;
	std::unique_ptr<InnerImage> inner;

	explicit Package(const std::filesystem::path &path, const std::string &passcode = std::string(32, '0'))
		: in_(path, std::ios::binary)
	{
		try
		{
			open(path, passcode);
		}
		catch(const std::exception &e)
		{
			problems.push_back(e.what());
		}
	}
	// The outer image points back at this.
	Package(const Package &) = delete;
	Package &operator=(const Package &) = delete;

	const Entry *entry(uint32_t id) const
	{
		for(const Entry &e : entries)
			if(e.id == id)
				return &e;
		return nullptr;
	}

private:
	void read(uint64_t offset, uint8_t *out, size_t size)
	{
		in_.seekg(static_cast<std::streamoff>(offset));
		in_.read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(size));
		if(!in_)
			throw std::runtime_error("the package ends too soon");
	}
	Data read(uint64_t offset, uint64_t size)
	{
		if(offset > size_ || size > size_ - offset)
			throw std::runtime_error("something past the end of the package");
		Data d(static_cast<size_t>(size));
		read(offset, d.data(), d.size());
		return d;
	}

	void open(const std::filesystem::path &path, const std::string &passcode)
	{
		size_ = std::filesystem::file_size(path);
		const Data head = read(0, 0x1100);
		problems.check(be32(&head[0]) == 0x7F434E54, "magic");
		const std::string contentId(reinterpret_cast<const char *>(&head[0x40]), 36);
		const uint64_t bodyAt = big(&head[0x20], 8), bodySize = big(&head[0x28], 8);
		const uint64_t imageAt = big(&head[0x410], 8), imageSize = big(&head[0x418], 8);
		problems.check(big(&head[0x430], 8) == size_ && imageAt + imageSize == size_, "the sizes in the header");
		problems.check(bodyAt + bodySize == imageAt && imageAt % 0x80000 == 0, "the place of the image");
		problems.check(same(&head[0xFE0], shaOf(head.data(), 0xFE0)), "the header's digest");

		// Every 64 KiB of the image, once: its digest and the PlayGo hashes.
		Hasher all;
		Data chunks, block(kBlock);
		for(uint64_t at = 0; at < imageSize; at += kBlock)
		{
			read(imageAt + at, block.data(), kBlock);
			all.add(block.data(), kBlock);
			const Hash h = shaOf(block.data(), kBlock);
			if(at == 0)
				problems.check(same(&head[0x460], h), "the digest of the image's first block");
			chunks.insert(chunks.end(), h.begin(), h.begin() + 4);
		}
		problems.check(same(&head[0x440], all.done()), "the image's digest");
		const Data body = read(bodyAt, bodySize);
		problems.check(same(&head[0x160], shaOf(body.data(), body.size())), "the body's digest");

		const uint32_t count = be32(&head[0x10]);
		const Data metas = read(be32(&head[0x18]), uint64_t(count) * 32);
		std::vector<std::pair<uint64_t, uint64_t>> spans;
		std::vector<uint32_t> nameAt;
		for(uint32_t i = 0; i < count; ++i)
		{
			const uint8_t *m = &metas[i * 32];
			Entry e;
			e.id = be32(m);
			nameAt.push_back(be32(m + 4));
			e.data = read(be32(m + 16), be32(m + 20));
			spans.push_back({be32(m + 16), uint64_t(be32(m + 16)) + be32(m + 20)});
			problems.check(entries.empty() || entries.back().id < e.id, "entry ids out of order or twice");
			entries.push_back(std::move(e));
		}
		std::sort(spans.begin(), spans.end());
		for(size_t i = 1; i < spans.size(); ++i)
			problems.check(spans[i - 1].second <= spans[i].first, "entries that overlap");
		problems.check(!spans.empty() && spans.back().second <= imageAt, "entries that run into the image");
		const Entry *digests = entry(1), *names = entry(0x200), *playgo = entry(0x1002);
		if(!digests || !names || !playgo || digests->data.size() != size_t(count) * 32)
			throw std::runtime_error("the entries every package has are not there");
		problems.check(same(&head[0x140], shaOf(digests->data.data(), digests->data.size())), "the digest table's digest");
		for(size_t i = 0; i < entries.size(); ++i)
		{
			Entry &e = entries[i];
			problems.check(i == 0 || same(&digests->data[i * 32], shaOf(e.data.data(), e.data.size())),
				"the digest of entry " + std::to_string(e.id));
			if(nameAt[i] != 0 && nameAt[i] < names->data.size())
				e.name = reinterpret_cast<const char *>(&names->data[nameAt[i]]);
		}
		problems.check(playgo->data.size() == size_ / kBlock * 4
				&& std::equal(chunks.begin(), chunks.end(), playgo->data.end() - static_cast<std::ptrdiff_t>(chunks.size())),
			"the PlayGo hashes");

		outer = std::make_unique<OuterImage>(
			[this, imageAt](uint64_t offset, uint8_t *out, size_t size) { read(imageAt + offset, out, size); },
			imageSize, contentId, passcode, problems);
		inner = std::make_unique<InnerImage>(
			[this](uint64_t offset, uint8_t *out, size_t size) { outer->readInner(offset, out, size); },
			outer->innerSize, problems);
	}

	std::ifstream in_;
	uint64_t size_ = 0;
};

} // namespace fpkg_reader
