// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Payloads go to a jailbroken console's loader whole, and what the payload
// prints comes back over the same connection. Here the loader is a fake one
// that behaves like the PS5's: it reads the ELF, then the payload talks.

#include "orbislink/net/payload_sender.h"
#include "orbislink/payloads/payload_catalog.h"
#include "orbislink/payloads/payload_firmware.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/update/sha256.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <initializer_list>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;

namespace {

// Accepts one connection, reads `expect` bytes, answers `reply` and, unless
// told to hold on, closes.
class FakeLoader
{
public:
	FakeLoader(size_t expect, std::string reply, bool holdOpen = false)
		: expect_(expect), reply_(std::move(reply)), holdOpen_(holdOpen)
	{
		initSocketsOnce();
	}
	~FakeLoader()
	{
		release_.store(true);
		if(thread_.joinable())
			thread_.join();
		closeSocketHandle(listen_);
	}

	bool start()
	{
		listen_ = socket(AF_INET, SOCK_STREAM, 0);
		if(listen_ == ORBISLINK_INVALID_SOCKET)
			return false;
		struct sockaddr_in addr {};
		addr.sin_family = AF_INET;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if(bind(listen_, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0
			|| ::listen(listen_, 1) != 0)
			return false;
		socklen_t length = sizeof(addr);
		getsockname(listen_, reinterpret_cast<struct sockaddr *>(&addr), &length);
		port_ = ntohs(addr.sin_port);
		thread_ = std::thread([this]() {
			socket_t client = accept(listen_, nullptr, nullptr);
			if(client == ORBISLINK_INVALID_SOCKET)
				return;
			std::vector<char> buffer(4096);
			while(received_.size() < expect_)
			{
				const auto n = recv(client, buffer.data(), static_cast<int>(buffer.size()), 0);
				if(n <= 0)
					break;
				received_.insert(received_.end(), buffer.begin(), buffer.begin() + n);
			}
			send(client, reply_.data(), static_cast<int>(reply_.size()), 0);
			while(holdOpen_ && !release_.load())
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			closeSocketHandle(client);
		});
		return true;
	}

	uint16_t port() const { return port_; }
	const std::vector<char> &received() const { return received_; }
	void join()
	{
		release_.store(true);
		if(thread_.joinable())
			thread_.join();
	}

private:
	size_t expect_;
	std::string reply_;
	bool holdOpen_;
	socket_t listen_ = ORBISLINK_INVALID_SOCKET;
	uint16_t port_ = 0;
	std::thread thread_;
	std::vector<char> received_;
	std::atomic<bool> release_ { false };
};

std::vector<uint8_t> fakeElf(size_t size)
{
	std::vector<uint8_t> elf(size, 0xAB);
	const uint8_t header[] = { 0x7f, 'E', 'L', 'F', 2 };
	std::copy(std::begin(header), std::end(header), elf.begin());
	return elf;
}

// Entries of the list as they come, each with a SHA-256.
std::string withSums(const std::string &entries)
{
	return std::regex_replace(entries, std::regex("\\{\"name\""), "{\"checksum\":\"" + std::string(64, 'a') + "\",\"name\"");
}

const char *kPayloadSays =
	"[payload] started\n"
	"listening on 2323\r\n"
	"version 1.0\n"
	"done\n";

// The tests' own entries, so the rule is tested in builds without the app's
// (ORBISLINK_WITH_PAYLOAD_FETCH off) too.
constexpr payloads::OfficialTool kTitanCore { "TITAN-CORE", "https://github.com/devchmod/TITAN-CORE", "", "", "GPL-3.0",
	"", "", "" };
constexpr payloads::OfficialTool kKstuffLite { "kstuff-lite", "https://github.com/EchoStretch/kstuff-lite", "", "", "",
	"", "", "", 0x1400, 0, "", "", true };
constexpr payloads::OfficialTool kEtaHen { "etaHEN", "https://github.com/etaHEN/etaHEN", "", "", "GPL-3.0", "", "", "" };

// Each tool with how its releases are named: a file of it, a tag, a newer
// one, and other tags that read as the first one's version.
struct ToolCase
{
	const payloads::OfficialTool *tool;
	std::string file;
	std::string tag;
	std::string next;
	std::vector<std::string> sameVersion;
};

// The app's own entries in a build that has them, else the tests'.
std::vector<ToolCase> toolCases()
{
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	return {
		{ &payloads::kTitanCore, "TITAN-CORE-v1.0.elf", "v1.0.0", "v1.0.1", { "V1.0.0", "1.0.0" } },
		{ &payloads::kKstuffLite, "kstuff.elf", "v1.11", "v1.12", { "V1.11", "1.11" } },
		{ &payloads::kKstuffNg, "kstuff.elf", "v1.06", "v1.07", { "V1.06", "1.06" } },
		{ &payloads::kKstuffNg14, "kstuff-14xx.elf", "v1.06", "v1.07", { "V1.06", "1.06" } },
		{ &payloads::kKstuffNgP2k, "kstuff-ng-p2k-1.06.4.elf", "v1.06-p2k.4", "v1.06-p2k.5", { "V1.06-p2k.4", "1.06-p2k.4" } },
		{ &payloads::kEtaHen, "etaHEN-2.5B.bin", "2.5B", "2.6B", { "2.5b", "v2.5B" } },
		{ &payloads::kNexHen, "nexHEN-PS5.elf", "v1.50", "v1.51", { "V1.50", "1.50" } },
	};
#else
	return {
		{ &kTitanCore, "TITAN-CORE-v1.0.elf", "v1.0.0", "v1.0.1", { "V1.0.0", "1.0.0" } },
		{ &kKstuffLite, "kstuff.elf", "v1.11", "v1.12", { "V1.11", "1.11" } },
		{ &kEtaHen, "etaHEN-2.5B.bin", "2.5B", "2.6B", { "2.5b", "v2.5B" } },
	};
#endif
}

} // namespace

#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
ORBISLINK_TEST(each_tool_offered_is_read_from_its_own_releases_with_no_hash_of_ours)
{
	CHECK_EQ(toolCases().size(), std::size(payloads::kOfficialTools));
	for(const ToolCase &tool : toolCases())
	{
		const std::string api = "https://api.github.com/repos/" + std::string(tool.tool->repository).substr(std::string("https://github.com/").size());
		CHECK_EQ(std::string(tool.tool->latest), api + "/releases/latest");
		CHECK_EQ(std::string(tool.tool->newest), api + "/releases?per_page=1");
		CHECK(std::string(tool.tool->pinnedTag).empty());
		CHECK(std::string(tool.tool->pinnedSums).empty());
	}
}
#endif

ORBISLINK_TEST(titan_core_comes_from_its_release_with_its_checksum)
{
	const std::string release = R"({"tag_name":"v1.0.0","published_at":"2026-11-16T10:00:00Z",)"
		R"("html_url":"https://github.com/devchmod/TITAN-CORE/releases/tag/v1.0.0","assets":[)"
		R"({"name":"TITAN-CORE-v1.0.elf","browser_download_url":"https://github.com/devchmod/TITAN-CORE/releases/download/v1.0.0/TITAN-CORE-v1.0.elf"},)"
		R"({"name":"SHA256SUMS","browser_download_url":"https://github.com/devchmod/TITAN-CORE/releases/download/v1.0.0/SHA256SUMS"}]})";
	CHECK_EQ(payloads::checksumsUrl(kTitanCore, release),
		std::string("https://github.com/devchmod/TITAN-CORE/releases/download/v1.0.0/SHA256SUMS"));
	const std::string hash(64, 'a');
	payloads::CatalogPayload titan;
	std::string why;
	CHECK(payloads::fromRelease(kTitanCore, release, hash + "  TITAN-CORE-v1.0.elf\n", &titan, &why));
	CHECK_EQ(titan.name, std::string("TITAN-CORE"));
	CHECK_EQ(titan.filename, std::string("TITAN-CORE-v1.0.elf"));
	CHECK_EQ(titan.version, std::string("1.0.0"));
	CHECK_EQ(titan.checksum, hash);
	CHECK_EQ(titan.lastUpdate, std::string("2026-11-16"));
	CHECK_EQ(titan.origin, std::string("https://github.com/devchmod/TITAN-CORE"));
	CHECK_EQ(titan.licence, std::string("GPL-3.0"));
	// No checksum for the file: not offered.
	CHECK(!payloads::fromRelease(kTitanCore, release, hash + "  other.elf\n", &titan, &why));
	CHECK_EQ(why, std::string("SHA256SUMS does not list TITAN-CORE-v1.0.elf"));
	CHECK(!payloads::fromRelease(kTitanCore, R"({"assets":[]})", hash + "  TITAN-CORE-v1.0.elf", &titan, &why));
	// A list of releases (pre-releases only): the newest.
	CHECK(payloads::fromRelease(kTitanCore, "[" + release + "]", hash + " *TITAN-CORE-v1.0.elf", &titan, &why));
}

ORBISLINK_TEST(kstuff_lite_comes_only_from_its_own_release_with_a_known_checksum)
{
	const std::string base = "https://github.com/EchoStretch/kstuff-lite/releases/download/v1.11/";
	const std::string release = R"({"tag_name":"v1.11","published_at":"2026-09-20T16:36:39Z",)"
		R"("html_url":"https://github.com/EchoStretch/kstuff-lite/releases/tag/v1.11","assets":[)"
		R"({"name":"kstuff.elf","browser_download_url":")" + base + R"(kstuff.elf"},)"
		R"({"name":"SHA256SUMS","browser_download_url":")" + base + R"(SHA256SUMS"}]})";
	const std::string hash(64, 'b');
	payloads::CatalogPayload kstuff;
	std::string why;
	CHECK_EQ(payloads::checksumsUrl(kKstuffLite, release), base + "SHA256SUMS");
	CHECK(payloads::fromRelease(kKstuffLite, release, hash + "  kstuff.elf\n", &kstuff, &why));
	CHECK_EQ(kstuff.name, std::string("kstuff-lite"));
	// Saved under a name of its own: several different kstuffs are called "kstuff.elf".
	CHECK_EQ(kstuff.filename, std::string("kstuff-lite_v1.11.elf"));
	CHECK_EQ(kstuff.version, std::string("1.11"));
	CHECK_EQ(kstuff.url, base + "kstuff.elf");
	CHECK_EQ(kstuff.checksum, hash);
	CHECK_EQ(kstuff.origin, std::string("https://github.com/EchoStretch/kstuff-lite"));
	CHECK_EQ(kstuff.newestFirmware, 0x1400);
	// Its repository states no licence: shown as such, never made up.
	CHECK(kstuff.licence.empty());
	CHECK(!payloads::isFileOf(kstuff, "kstuff.elf"));
	CHECK(payloads::isFileOf(kstuff, "KSTUFF-LITE_v1.10.elf"));

	CHECK_EQ(kstuff.tag, std::string("v1.11"));

	// A release with no checksums file, no digest and no hash pinned for it:
	// refused, saying so. A null digest is no digest.
	const auto withDigest = [&base](const std::string &digest) {
		return R"({"tag_name":"v1.11","assets":[{"name":"kstuff.elf",)" + digest + R"("browser_download_url":")" + base
			+ R"(kstuff.elf"}]})";
	};
	const std::string bare = withDigest("");
	CHECK(payloads::checksumsUrl(kKstuffLite, bare).empty());
	for(const std::string &none : { bare, withDigest(R"("digest":null,)") })
	{
		CHECK(!payloads::fromRelease(kKstuffLite, none, "", &kstuff, &why));
		CHECK_EQ(why, std::string("release v1.11 publishes no SHA-256 (no checksums file, no digest) and none is pinned for it"));
	}
	// Without a checksums file, GitHub's own digest of the asset gives it.
	const std::string digest(64, 'd');
	CHECK(payloads::fromRelease(kKstuffLite, withDigest(R"("digest":"sha256:)" + digest + R"(",)"), "", &kstuff, &why));
	CHECK_EQ(kstuff.checksum, digest);
	CHECK(payloads::fromRelease(kKstuffLite, withDigest(R"("digest":"sha256:)" + std::string(64, 'D') + R"(",)"), "",
		&kstuff, &why));
	CHECK_EQ(kstuff.checksum, digest);
	// A digest that is not a SHA-256, or not one at all: refused.
	for(const std::string &bad : { R"("digest":"sha512:)" + std::string(128, 'd') + R"(",)",
			 R"("digest":"sha256:)" + std::string(63, 'd') + R"(",)", R"("digest":"sha256:)" + std::string(65, 'd') + R"(",)",
			 R"("digest":"sha256:)" + std::string(63, 'd') + R"(g",)", R"("digest":"SHA256:)" + digest + R"(",)",
			 R"("digest":")" + digest + R"(",)", std::string(R"("digest":"sha256:",)"), std::string(R"("digest":"",)"), std::string(R"("digest":5,)"),
			 R"("digest":{"sha256":")" + digest + R"("},)" })
	{
		CHECK(!payloads::fromRelease(kKstuffLite, withDigest(bad), "", &kstuff, &why));
		CHECK_EQ(why, std::string("GitHub's digest of kstuff.elf is not a SHA-256"));
	}
	// A checksums file, when the release has one, comes first.
	const std::string both = R"({"tag_name":"v1.11","assets":[)"
		R"({"name":"kstuff.elf","digest":"sha256:)" + digest + R"(","browser_download_url":")" + base + R"(kstuff.elf"},)"
		R"({"name":"SHA256SUMS","browser_download_url":")" + base + R"(SHA256SUMS"}]})";
	CHECK(payloads::fromRelease(kKstuffLite, both, hash + "  kstuff.elf\n", &kstuff, &why));
	CHECK_EQ(kstuff.checksum, hash);

	// A file anywhere but the tool's own releases: refused, the checksums file too.
	const std::string elsewhere = R"({"tag_name":"v1.11","assets":[)"
		R"({"name":"kstuff.elf","browser_download_url":"https://example.org/kstuff.elf"},)"
		R"({"name":"SHA256SUMS","browser_download_url":"https://example.org/SHA256SUMS"}]})";
	CHECK(payloads::checksumsUrl(kKstuffLite, elsewhere).empty());
	CHECK(!payloads::fromRelease(kKstuffLite, elsewhere, hash + "  kstuff.elf\n", &kstuff, &why));
	CHECK_EQ(why, std::string("kstuff.elf is not at https://github.com/EchoStretch/kstuff-lite/releases/download/v1.11/"));

	// A forged answer: an address that starts right but leads elsewhere once
	// a client reads it, or a tag or name that does. Each one refused, and
	// the checksums file too.
	const auto forged = [](const std::string &tag, const std::string &file, const std::string &url) {
		return R"({"tag_name":")" + tag + R"(","assets":[{"name":")" + file + R"(","browser_download_url":")" + url
			+ R"("}]})";
	};
	const std::string repo = "https://github.com/EchoStretch/kstuff-lite/releases/download/";
	for(const std::string &bad : {
			forged("v1.11", "kstuff.elf", repo + "../../../../other/repo/releases/download/v1/kstuff.elf"),
			forged("v1.11", "kstuff.elf", repo + "v1.11/%2e%2e/kstuff.elf"),
			forged("v1.11", "kstuff.elf", repo + "v1.11/kstuff.elf?x=../other"),
			forged("v1.11", "kstuff.elf", repo + "v1.11/kstuff.elf#frag"),
			forged("v1.11", "kstuff.elf", repo + "v1.11\\\\..\\\\kstuff.elf"),
			forged("v1.11", "kstuff.elf", repo + "v1.10/kstuff.elf"),
			forged("..", "kstuff.elf", repo + "../kstuff.elf"),
			forged("v1/../../../other/repo/releases/download/v1", "kstuff.elf",
				repo + "v1/../../../other/repo/releases/download/v1/kstuff.elf"),
			forged("v1.11", "%2e%2e.elf", repo + "v1.11/%2e%2e.elf"),
			forged("v1.11", "a?b.elf", repo + "v1.11/a?b.elf"),
			forged("v1.11", "a#b.elf", repo + "v1.11/a#b.elf") })
	{
		CHECK(!payloads::fromRelease(kKstuffLite, bad, hash + "  kstuff.elf\n", &kstuff, &why));
		CHECK(why.find(" is not at ") != std::string::npos); // read, then refused for its address
	}
	// The same answer with the exact address is taken (with GitHub's digest:
	// it has no checksums file). Its host, owner and repository in any case
	// too, but never its tag or file name.
	const auto digested = [&digest](const std::string &tag, const std::string &file, const std::string &url) {
		return R"({"tag_name":")" + tag + R"(","assets":[{"name":")" + file + R"(","digest":"sha256:)" + digest
			+ R"(","browser_download_url":")" + url + R"("}]})";
	};
	CHECK(payloads::fromRelease(kKstuffLite, digested("v1.11", "kstuff.elf", repo + "v1.11/kstuff.elf"), "", &kstuff, &why));
	CHECK(payloads::fromRelease(kKstuffLite,
		digested("v1.11", "kstuff.elf", "HTTPS://GitHub.com/echostretch/KSTUFF-LITE/releases/download/v1.11/kstuff.elf"), "",
		&kstuff, &why));
	for(const std::string &url : { repo + "V1.11/kstuff.elf", repo + "v1.11/KSTUFF.elf", repo + "v1.11/kstuff.ELF" })
	{
		CHECK(!payloads::fromRelease(kKstuffLite, digested("v1.11", "kstuff.elf", url), "", &kstuff, &why));
		CHECK(why.find(" is not at ") != std::string::npos);
	}
	CHECK(!payloads::fromRelease(kKstuffLite, digested("V1.11", "kstuff.elf", repo + "v1.11/kstuff.elf"), "", &kstuff, &why));
	CHECK(payloads::checksumsUrl(kKstuffLite, forged("v1.11", "SHA256SUMS", repo + "V1.11/SHA256SUMS")).empty());

	// A release with a checksums file is checked against it or not at all:
	// never GitHub's digest instead, when that file is elsewhere, empty or
	// silent about the .elf.
	const auto withSums = [&](const std::string &sumsUrl) {
		return R"({"tag_name":"v1.11","assets":[{"name":"kstuff.elf","digest":"sha256:)" + digest
			+ R"(","browser_download_url":")" + base + R"(kstuff.elf"},{"name":"SHA256SUMS","browser_download_url":")"
			+ sumsUrl + R"("}]})";
	};
	for(const std::string &url : { repo + "v1.10/SHA256SUMS", repo + "V1.11/SHA256SUMS", std::string("https://example.org/SHA256SUMS") })
	{
		CHECK(payloads::checksumsUrl(kKstuffLite, withSums(url)).empty());
		CHECK(!payloads::fromRelease(kKstuffLite, withSums(url), "", &kstuff, &why));
		CHECK_EQ(why, "SHA256SUMS is not at " + base);
	}
	CHECK(!payloads::fromRelease(kKstuffLite, withSums(base + "SHA256SUMS"), "", &kstuff, &why));
	CHECK_EQ(why, std::string("its SHA256SUMS is empty"));
	CHECK(!payloads::fromRelease(kKstuffLite, withSums(base + "SHA256SUMS"), hash + "  other.elf\n", &kstuff, &why));
	CHECK_EQ(why, std::string("SHA256SUMS does not list kstuff.elf"));
	CHECK(payloads::fromRelease(kKstuffLite, withSums(base + "SHA256SUMS"), hash + "  kstuff.elf\n", &kstuff, &why));
	CHECK_EQ(kstuff.checksum, hash);
	for(const std::string &url : { repo + "../../../../other/repo/releases/download/v1/SHA256SUMS",
			 repo + "v1.11/%2e%2e/SHA256SUMS", repo + "v1.11/SHA256SUMS?x=1", repo + "v1.11/SHA256SUMS#x",
			 repo + "v1.11\\\\..\\\\SHA256SUMS", repo + "v1.10/SHA256SUMS" })
		CHECK(payloads::checksumsUrl(kKstuffLite, forged("v1.11", "SHA256SUMS", url)).empty());
	CHECK_EQ(payloads::checksumsUrl(kKstuffLite, forged("v1.11", "SHA256SUMS", repo + "v1.11/SHA256SUMS")),
		repo + "v1.11/SHA256SUMS");

	// A hash pinned here for that release is used where it publishes none;
	// where it publishes one, the two must agree.
	payloads::OfficialTool pinned = kKstuffLite;
	const std::string pin = std::string(64, 'c') + "  kstuff.elf\n";
	pinned.pinnedTag = "v1.11";
	pinned.pinnedSums = pin.c_str();
	CHECK(payloads::fromRelease(pinned, bare, "", &kstuff, &why));
	CHECK_EQ(kstuff.checksum, std::string(64, 'c'));
	CHECK(payloads::fromRelease(pinned, release, pin, &kstuff, &why));
	CHECK(!payloads::fromRelease(pinned, release, hash + "  kstuff.elf\n", &kstuff, &why));
	CHECK_EQ(why, std::string("release v1.11 gives kstuff.elf another SHA-256 than the one pinned for it"));
	CHECK(!payloads::fromRelease(pinned, withDigest(R"("digest":"sha256:)" + digest + R"(",)"), "", &kstuff, &why));
	// The pin is for that release only.
	pinned.pinnedTag = "v1.10";
	CHECK(!payloads::fromRelease(pinned, bare, "", &kstuff, &why));
}

// etaHEN's releases hold a .bin (2.5B, December 2025), taken by the same rule.
ORBISLINK_TEST(etahen_comes_from_its_own_release_as_a_bin)
{
	const std::string base = "https://github.com/etaHEN/etaHEN/releases/download/2.5B/";
	const std::string digest(64, 'd');
	const auto asset = [&](const std::string &name) {
		return R"({"name":")" + name + R"(","digest":"sha256:)" + digest + R"(","browser_download_url":")" + base + name
			+ R"("})";
	};
	const auto release = [](const std::string &assets) {
		return R"({"tag_name":"2.5B","published_at":"2025-12-25T10:00:00Z","assets":[)" + assets + "]}";
	};
	payloads::CatalogPayload etahen;
	std::string why;
	CHECK(payloads::fromRelease(kEtaHen, release(asset("plugins.zip") + "," + asset("etaHEN-2.5B.bin")), "", &etahen, &why));
	CHECK_EQ(etahen.name, std::string("etaHEN"));
	CHECK_EQ(etahen.filename, std::string("etaHEN-2.5B.bin"));
	CHECK_EQ(etahen.url, base + "etaHEN-2.5B.bin");
	CHECK_EQ(etahen.version, std::string("2.5B"));
	CHECK_EQ(etahen.tag, std::string("2.5B"));
	CHECK_EQ(etahen.checksum, digest);
	CHECK_EQ(etahen.origin, std::string("https://github.com/etaHEN/etaHEN"));
	CHECK_EQ(etahen.licence, std::string("GPL-3.0"));
	CHECK(payloads::isFileOf(etahen, "etaHEN.bin"));
	CHECK(payloads::sendable(payloads::Kind::Ps5, etahen.filename));
	// Its own file, not another payload beside it; its .elf first, should a
	// release have both.
	CHECK(payloads::fromRelease(kEtaHen, release(asset("kstuff.elf") + "," + asset("other.bin") + "," + asset("etaHEN-2.5B.bin")),
		"", &etahen, &why));
	CHECK_EQ(etahen.filename, std::string("etaHEN-2.5B.bin"));
	CHECK(payloads::fromRelease(kEtaHen, release(asset("etaHEN-2.5B.bin") + "," + asset("etaHEN-2.5B.elf")), "", &etahen, &why));
	CHECK_EQ(etahen.filename, std::string("etaHEN-2.5B.elf"));
	// A .bin that is not named after the tool is none of it.
	CHECK(!payloads::fromRelease(kEtaHen, release(asset("other.bin")), "", &etahen, &why));
	CHECK_EQ(why, std::string("the release has no payload (.elf or .bin)"));
	CHECK(!payloads::fromRelease(kKstuffLite, release(asset("etaHEN-2.5B.bin")), "", &etahen, &why));
	// A mirror's file is not at its repository.
	CHECK(!payloads::fromRelease(kEtaHen,
		R"({"tag_name":"2.5B","assets":[{"name":"etaHEN_2.5B.bin","digest":"sha256:)" + digest
			+ R"(","browser_download_url":"https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/etaHEN_2.5B.bin"}]})",
		"", &etahen, &why));
	CHECK(why.find(" is not at https://github.com/etaHEN/etaHEN/releases/download/2.5B/") != std::string::npos);
}

// Trust on first use, per release, the same for each tool: the SHA-256 first
// verified for a tag is kept (in the settings, so past a restart too), and
// that tag is never taken with another one; a new tag asks first (unless its
// automatic updates are on), is taken with no update of the app, and gets
// its own.
ORBISLINK_TEST(a_release_whose_file_changed_since_first_use_is_refused)
{
	for(const ToolCase &tool : toolCases())
	{
		const std::string name = tool.tool->name;
		const auto releaseOf = [&tool](const std::string &tag, const std::string &bytes) {
			const std::string at = std::string(tool.tool->repository) + "/releases/download/" + tag + "/" + tool.file;
			payloads::CatalogPayload payload;
			std::string why;
			CHECK(payloads::fromRelease(*tool.tool,
				R"({"tag_name":")" + tag + R"(","assets":[{"name":")" + tool.file + R"(","digest":"sha256:)"
					+ sha256Hex(bytes) + R"(","browser_download_url":")" + at + R"("}]})",
				"", &payload, &why));
			return payload;
		};
		// The app closed and opened again: what the settings file keeps.
		const auto restarted = [](const Settings &settings) {
			bool ok = false;
			const Settings read = Settings::fromJson(settings.toJson(), &ok);
			CHECK(ok);
			return read;
		};
		Settings settings;
		std::string why;

		// The right file: taken, and its SHA-256 kept for that tag.
		const payloads::CatalogPayload first = releaseOf(tool.tag, "first file");
		CHECK_EQ(first.checksum, sha256Hex("first file"));
		CHECK(payloads::keepsItsPin(settings.payloadPins, first, &why));
		CHECK(payloads::matchesChecksum(first, "first file", &why));
		payloads::pinOnFirstUse(&settings.payloadPins, first);
		settings = restarted(settings);
		CHECK_EQ(settings.payloadPins[name][tool.tag], sha256Hex("first file"));
		CHECK(payloads::keepsItsPin(settings.payloadPins, first, &why));
		// The wrong bytes: refused, saying so.
		CHECK(!payloads::matchesChecksum(first, "something else", &why));
		CHECK(why.find(first.filename + "'s SHA-256 is " + sha256Hex("something else")) == 0);

		// The same tag published again with another file: refused before any
		// download, whatever was agreed, and the pin stays.
		const payloads::CatalogPayload changed = releaseOf(tool.tag, "first file, replaced");
		CHECK(payloads::fetchAgreed(tool.tag, true, changed.tag));
		CHECK(!payloads::keepsItsPin(settings.payloadPins, changed, &why));
		CHECK_EQ(why, name + " " + tool.tag + ": its release now gives " + first.filename + " the SHA-256 "
			+ sha256Hex("first file, replaced") + "; " + sha256Hex("first file") + " was verified when " + tool.tag
			+ " was first downloaded");
		payloads::pinOnFirstUse(&settings.payloadPins, changed);
		CHECK_EQ(settings.payloadPins[name][tool.tag], sha256Hex("first file"));

		// A new tag: asked first unless its automatic updates are on, then its own pin.
		const payloads::CatalogPayload next = releaseOf(tool.next, "next file");
		CHECK(!payloads::fetchAgreed(tool.tag, false, next.tag));
		CHECK(payloads::fetchAgreed(tool.tag, true, next.tag));
		CHECK(payloads::keepsItsPin(settings.payloadPins, next, &why));
		payloads::pinOnFirstUse(&settings.payloadPins, next);
		settings = restarted(settings);
		CHECK_EQ(settings.payloadPins[name].size(), size_t(2));
		CHECK_EQ(settings.payloadPins[name][tool.next], sha256Hex("next file"));
		CHECK_EQ(settings.payloadPins[name][tool.tag], sha256Hex("first file"));

		// The same version under another tag ("V1.11", "1.11", " v1.11 "): a new
		// tag, so asked again; the same file is taken, another one refused.
		for(const std::string &tag : tool.sameVersion)
		{
			const payloads::CatalogPayload same = releaseOf(tag, "first file");
			CHECK(!payloads::fetchAgreed(tool.tag, false, same.tag));
			CHECK(payloads::keepsItsPin(settings.payloadPins, same, &why));
			const payloads::CatalogPayload other = releaseOf(tag, "another file");
			CHECK(!payloads::keepsItsPin(settings.payloadPins, other, &why));
			CHECK(why.find(name + " " + tag + ": its release now gives") == 0);
			CHECK(why.find("was verified when " + tool.tag + " was first downloaded") != std::string::npos);
			// And the other way round: kept under this tag.
			std::map<std::string, std::map<std::string, std::string>> reversed;
			payloads::pinOnFirstUse(&reversed, same);
			CHECK(!payloads::keepsItsPin(reversed, changed, &why));
			CHECK(payloads::keepsItsPin(reversed, next, &why));
		}
		payloads::CatalogPayload spaced = releaseOf(tool.tag, "another file");
		spaced.tag = " " + tool.tag + " ";
		CHECK(!payloads::keepsItsPin(settings.payloadPins, spaced, &why));

		// Pins are per tool, and entries of the community list have none.
		payloads::CatalogPayload another = changed;
		another.name = "another tool";
		CHECK(payloads::keepsItsPin(settings.payloadPins, another, &why));
		payloads::CatalogPayload listed;
		listed.name = name;
		listed.tag = tool.tag;
		listed.checksum = std::string(64, 'e');
		CHECK(payloads::keepsItsPin(settings.payloadPins, listed, &why));
		payloads::pinOnFirstUse(&settings.payloadPins, listed);
		CHECK_EQ(settings.payloadPins[name][tool.tag], sha256Hex("first file"));
	}
}

ORBISLINK_TEST(a_download_whose_checksum_differs_is_refused_and_says_why)
{
	payloads::CatalogPayload kstuff;
	kstuff.name = "kstuff-lite";
	kstuff.filename = "kstuff.elf";
	kstuff.origin = "https://github.com/EchoStretch/kstuff-lite";
	kstuff.checksum = sha256Hex("the release's file");
	std::string why;
	CHECK(payloads::matchesChecksum(kstuff, "the release's file", &why));
	CHECK(!payloads::matchesChecksum(kstuff, "another file", &why));
	CHECK_EQ(why, "kstuff.elf's SHA-256 is " + sha256Hex("another file")
		+ "; its release at https://github.com/EchoStretch/kstuff-lite gives " + kstuff.checksum);
	// A tool from its author's release is never taken without a checksum.
	kstuff.checksum.clear();
	CHECK(!payloads::matchesChecksum(kstuff, "the release's file", &why));
	// An entry of the community list without one is taken as it is (as before).
	payloads::CatalogPayload listed;
	listed.filename = "ftpsrv.elf";
	CHECK(payloads::matchesChecksum(listed, "anything", &why));
	listed.checksum = sha256Hex("ftpsrv");
	CHECK(!payloads::matchesChecksum(listed, "anything", &why));
	CHECK(why.find("the list gives") != std::string::npos);
}

ORBISLINK_TEST(a_tool_from_its_release_is_downloaded_only_once_agreed)
{
	// Never asked: not downloaded, whatever the automatic updates say.
	CHECK(!payloads::fetchAgreed("", false, "v1.11"));
	CHECK(!payloads::fetchAgreed("", true, "v1.11"));
	// Agreed to this tag, exactly.
	CHECK(payloads::fetchAgreed("v1.11", false, "v1.11"));
	// Another tag asks again, even one that reads as the same version (and a
	// consent kept by version, as older builds did, matches no "v" tag),
	// unless its automatic updates are on.
	CHECK(!payloads::fetchAgreed("v1.11", false, "v1.12"));
	CHECK(!payloads::fetchAgreed("v1.11", false, "V1.11"));
	CHECK(!payloads::fetchAgreed("v1.11", false, "1.11"));
	CHECK(!payloads::fetchAgreed("1.11", false, "v1.11"));
	CHECK(payloads::fetchAgreed("v1.11", true, "v1.12"));
	// Automatic updates never go back to an older one.
	CHECK(!payloads::fetchAgreed("v1.11", true, "v1.10"));
	CHECK(!payloads::fetchAgreed("v0.1.0-dev.10", true, "v0.1.0-dev.9"));
	CHECK(payloads::fetchAgreed("v0.1.0-dev.10", true, "v0.2.0-dev.1"));
}

ORBISLINK_TEST(the_community_list_never_serves_bypass_tools_etahen_exploits_or_loaders)
{
	using namespace payloads;
	// As the mirror lists them, names and addresses as published.
	const std::string json = R"({"payloads":[
		{"name":"kstuff-lite","filename":"kstuff-lite_v1.11.elf","url":"https://example.org/kstuff-lite_v1.11.elf",
		 "source_direct":"https://github.com/EchoStretch/kstuff-lite/releases/download/v1.11/kstuff.elf"},
		{"name":"kstuff-ng","filename":"kstuff-ng_v1.05.elf","url":"https://example.org/kstuff-ng_v1.05.elf"},
		{"name":"kstuff","filename":"kstuff.elf","url":"https://example.org/kstuff.elf"},
		{"name":"Titan Core","filename":"titan.elf","url":"https://example.org/titan.elf"},
		{"name":"byepervisor","filename":"byepervisor.elf","url":"https://example.org/byepervisor.elf"},
		{"name":"BackPork","filename":"BackPork_0.1.elf","url":"https://example.org/BackPork_0.1.elf"},
		{"name":"fakelibs","filename":"fakelibs.zip","url":"https://example.org/fakelibs.zip"},
		{"name":"PS5-Relapse","filename":"relapse.elf","url":"https://example.org/relapse.elf"},
		{"name":"Y2JB","filename":"y2jb.js","url":"https://example.org/y2jb.js"},
		{"name":"PPPwn_cpp","filename":"pppwn.bin","url":"https://example.org/pppwn.bin"},
		{"name":"psfree-lapse","filename":"lapse.bin","url":"https://example.org/lapse.bin"},
		{"name":"WebKit-Autoloader-Installer","filename":"WebKit-Autoloader-Installer_v0.9.0.elf",
		 "url":"https://example.org/WebKit-Autoloader-Installer_v0.9.0.elf"},
		{"name":"ps5-linux-loader","filename":"ps5-linux-loader_v2.5.elf","url":"https://example.org/l.elf"},
		{"name":"PSWloader","filename":"PSWloader_v1.3.31.elf","url":"https://example.org/w.elf"},
		{"name":"renamed","filename":"renamed.elf","url":"https://example.org/renamed.elf",
		 "source":"https://github.com/EchoStretch/kstuff-lite/releases"},
		{"name":"PS5Relapse","filename":"a.elf","url":"https://example.org/a.elf"},
		{"name":"kstuffLite","filename":"b.elf","url":"https://example.org/b.elf"},
		{"name":"kstuff2","filename":"c.elf","url":"https://example.org/c.elf"},
		{"name":"TitanCore","filename":"d.elf","url":"https://example.org/d.elf"},
		{"name":"Titan.Core","filename":"e.elf","url":"https://example.org/e.elf"},
		{"name":"BackPork2","filename":"f.elf","url":"https://example.org/f.elf"},
		{"name":"PPPwn2","filename":"g.elf","url":"https://example.org/g.elf"},
		{"name":"umtx2","filename":"h.elf","url":"https://example.org/h.elf"},
		{"name":"BD-JB","filename":"i.jar","url":"https://example.org/i.jar"},
		{"name":"bdjb-loader","filename":"j.jar","url":"https://example.org/j.jar"},
		{"name":"HyperHEN","filename":"HyperHEN_v0.9.5.elf","url":"https://example.org/k.elf"},
		{"name":"tool","filename":"Lapse.elf","url":"https://example.org/l.elf"},
		{"name":"fakelib-loader","filename":"m.elf","url":"https://example.org/m.elf"},
		{"name":"etaHEN","filename":"etaHEN_2.5B.bin",
		 "url":"https://github.com/itsPLK/ps5-payloads-mirror/releases/download/payloads-mirror/etaHEN_2.5B.bin",
		 "source":"https://github.com/etaHEN/etaHEN/releases"},
		{"name":"Eta-HEN","filename":"n.bin","url":"https://example.org/n.bin"},
		{"name":"homebrew enabler","filename":"o.bin","url":"https://example.org/o.bin",
		 "source_direct":"https://github.com/etaHEN/etaHEN/releases/download/2.5B/etaHEN-2.5B.bin"},
		{"name":"OnionHEN","filename":"OnionHEN.elf","url":"https://example.org/OnionHEN.elf",
		 "description":"A homebrew enabler built on etaHEN"},
		{"name":"ftpsrv","filename":"ftpsrv_v0.23.elf","url":"https://example.org/ftpsrv_v0.23.elf"},
		{"name":"ShadowMountPlus","filename":"ShadowMountPlus_1.7.elf","url":"https://example.org/smp.elf"},
		{"name":"Lapy-JB-Daemon","filename":"Lapy-JB-Daemon_v1.2.elf","url":"https://example.org/lapy.elf"},
		{"name":"collapse-tool","filename":"collapse.elf","url":"https://example.org/collapse.elf"}
	]})";
	std::string error;
	const std::vector<CatalogPayload> list = parseCatalog(withSums(json), &error);
	std::vector<std::string> names;
	for(const CatalogPayload &payload : list)
		names.push_back(payload.name);
	// Only what is none of those; a word inside another word is not one.
	CHECK(names == std::vector<std::string>({ "OnionHEN", "ftpsrv", "ShadowMountPlus", "Lapy-JB-Daemon", "collapse-tool" }));
}

ORBISLINK_TEST(what_is_newer_than_the_list_comes_from_its_author)
{
	using namespace payloads;
	const std::string hash(64, 'b');
	const auto entry = [](const std::string &name, const std::string &tag, const std::string &file) {
		CatalogPayload payload;
		payload.name = name;
		payload.version = tag;
		payload.filename = name + "_" + tag + ".elf";
		payload.url = "https://example.org/" + payload.filename;
		payload.sourceDirect = "https://github.com/someone/" + name + "/releases/download/" + tag + "/" + file;
		payload.lastUpdate = "2026-11-29";
		return payload;
	};
	const auto release = [&hash](const std::string &name, const std::string &tag, const std::vector<std::string> &files,
							 const std::string &date = "2026-12-25", const std::string &digest = "sha256:") {
		std::string assets;
		for(const std::string &file : files)
			assets += std::string(assets.empty() ? "" : ",") + R"({"name":")" + file + R"(","digest":")" + digest + hash
				+ R"(","browser_download_url":"https://github.com/someone/)" + name + "/releases/download/" + tag + "/" + file + "\"}";
		return R"({"tag_name":")" + tag + R"(","published_at":")" + date + R"(T14:40:00Z","assets":[)" + assets + "]}";
	};
	const CatalogPayload listed = entry("ps5debug-NG", "1.3.3", "ps5debug-NG_v1.3.3.elf");
	const std::vector<std::string> files { "SHA256SUMS", "ps5debug-NG_v1.3.4.elf", "ps5debug-NG_v1.3.4.elf.sig" };
	CatalogPayload newer;
	std::string why;
	CHECK(newerFromAuthor(listed, release("ps5debug-NG", "1.3.4", files), &newer, &why));
	CHECK_EQ(newer.version, std::string("1.3.4"));
	CHECK_EQ(newer.filename, std::string("ps5debug-NG_1.3.4.elf"));
	CHECK_EQ(newer.url, std::string("https://github.com/someone/ps5debug-NG/releases/download/1.3.4/ps5debug-NG_v1.3.4.elf"));
	CHECK_EQ(newer.checksum, hash);
	CHECK_EQ(newer.lastUpdate, std::string("2026-12-25"));
	CHECK(newer.newerThanList && newer.origin.empty());

	// Not newer, not the same file, two that could be it, not checked, elsewhere: the list's stays.
	for(const std::string &bad : { release("ps5debug-NG", "v1.3.3", { "ps5debug-NG_v1.3.3.elf" }),
			release("ps5debug-NG", "1.3.2", { "ps5debug-NG_v1.3.2.elf" }, "2026-09-23"),
			release("ps5debug-NG", "1.3.4", { "ps5debug-NG-ps4_v1.3.4.elf" }),
			release("ps5debug-NG", "1.3.4", { "ps5debug-NG_v1.3.4.elf", "PS5debug-NG_v1.3.4.elf" }),
			release("ps5debug-NG", "1.3.4", files, "2026-12-25", "md5:"), release("other", "1.3.4", files),
			release("ps5debug-NG", "../1.3.4", files), std::string("{}"), std::string("not json") })
		CHECK(!newerFromAuthor(listed, bad, &newer, &why));
	// The list unpacks it; and what the list is never used for is not taken either.
	CHECK(!newerFromAuthor(entry("smp", "1.7", "smp_1.7.zip"), release("smp", "1.8", { "smp_1.8.zip" }), &newer, &why));
	CHECK(!newerFromAuthor(entry("tool", "1.0", "tool.elf"), release("tool", "1.1-fakelib", { "tool.elf" }), &newer, &why));

	std::vector<CatalogPayload> list { listed, entry("same", "v2", "same.elf"), entry("smp", "1.7", "smp_1.7.zip") };
	list.push_back(entry("elsewhere", "1.0", "a.elf"));
	list.back().sourceDirect = "https://example.org/a.elf";
	std::atomic<int> api { 0 };
	const auto ask = [&](const std::string &url, bool follow) {
		HttpResponse reply;
		reply.transportOk = true;
		reply.status = follow ? 200 : 302;
		const bool debug = url.find("/ps5debug-NG/") != std::string::npos, same = url.find("/same/") != std::string::npos;
		if(!follow)
			reply.redirect = url.substr(0, url.rfind('/')) + "/tag/" + (debug ? "1.3.4" : same ? "V2" : "1.8");
		else
		{
			++api;
			CHECK_EQ(url.compare(0, 37, "https://api.github.com/repos/someone/"), 0);
			reply.body = debug ? release("ps5debug-NG", "1.3.4", files) : release("smp", "1.8", { "smp_1.8.zip" });
		}
		return reply;
	};
	bool allAsked = false;
	const std::vector<std::string> notTaken = takeNewerFromAuthors(&list, ask, &allAsked);
	CHECK(notTaken == std::vector<std::string>({ "smp 1.8 (1.7)" }));
	CHECK(allAsked);
	CHECK_EQ(api.load(), 2);
	CHECK_EQ(list[0].version, std::string("1.3.4"));
	CHECK_EQ(list[1].version, std::string("v2"));
	CHECK_EQ(list[2].version, std::string("1.7"));

	// GitHub asks to be left alone: nobody else is asked, and the list stays as it is.
	std::vector<CatalogPayload> many(30, listed);
	std::atomic<int> asked { 0 };
	CHECK(takeNewerFromAuthors(&many, [&](const std::string &, bool) {
		++asked;
		HttpResponse reply;
		reply.transportOk = true;
		reply.status = 429;
		return reply;
	}, &allAsked).empty());
	CHECK(!allAsked);
	CHECK(asked.load() <= 4);
	CHECK_EQ(many[0].version, std::string("1.3.3"));

	// Nor is it asked again when only its API refuses, or when it answers something else: nobody is named for it.
	const auto answer = [&asked](long page, const std::string &redirect, long apiStatus) {
		return [&asked, page, redirect, apiStatus](const std::string &, bool follow) {
			++asked;
			HttpResponse reply;
			reply.transportOk = true;
			reply.status = follow ? apiStatus : page;
			reply.redirect = follow ? "" : redirect;
			return reply;
		};
	};
	const std::string next = "https://github.com/someone/ps5debug-NG/releases/tag/1.3.4";
	for(const AskAuthor &no : { AskAuthor(answer(302, next, 403)), AskAuthor(answer(302, next, 500)), AskAuthor(answer(503, "", 200)),
			AskAuthor(answer(200, "", 200)), AskAuthor(answer(302, "http://192.0.2.1/login", 200)) })
	{
		asked = 0;
		CHECK(takeNewerFromAuthors(&many, no, &allAsked).empty());
		CHECK(!allAsked);
		CHECK(asked.load() <= 8);
	}
	// One that is gone, or older, says nothing of the others, and the API is not asked about it.
	for(const AskAuthor &no : { AskAuthor(answer(404, "", 403)), AskAuthor(answer(451, "", 403)),
			AskAuthor(answer(302, "https://github.com/someone/ps5debug-NG/releases/tag/1.3.2", 403)) })
	{
		asked = 0;
		CHECK(takeNewerFromAuthors(&many, no, &allAsked).empty());
		CHECK(allAsked);
		CHECK_EQ(asked.load(), 30);
	}

	// An older one of the same day or later is not taken, nor one of which it cannot be told, nor one without a date.
	const auto taken = [&](const std::string &tag, const std::string &latest, const std::string &date) {
		return newerFromAuthor(entry("tool", tag, "tool.elf"), release("tool", latest, { "tool.elf" }, date), &newer, &why);
	};
	CHECK(taken("v1.0.0-beta10", "v1.0.0", "2026-11-29"));
	CHECK(!taken("v1.0.0-beta10", "v0.9.1", "2026-12-26"));
	CHECK(!taken("1.16.1-ng", "1.16", "2026-11-29"));
	CHECK(!taken("0.4a", "0.4", "2026-11-29"));
	std::string undated = release("ps5debug-NG", "1.3.4", files);
	undated.replace(undated.find("published_at"), 12, "nothing");
	CHECK(!newerFromAuthor(listed, undated, &newer, &why));
	CHECK(!taken("1.17beta13b", "1.7beta14a", "2026-12-26"));
	CHECK(why.find("cannot be told") != std::string::npos);

	// The list read again does not go back from what an author gave, and moves on once it has a newer one.
	CHECK(newerFromAuthor(listed, release("ps5debug-NG", "1.3.4", files), &newer, &why));
	std::vector<CatalogPayload> again { listed, entry("same", "v2", "same.elf") };
	keepNewer(&again, { newer, entry("same", "v3", "same.elf") });
	CHECK_EQ(again[0].version, std::string("1.3.4"));
	CHECK_EQ(again[0].checksum, hash);
	CHECK_EQ(again[1].version, std::string("v2"));
	again = { entry("ps5debug-NG", "1.3.5", "ps5debug-NG_v1.3.5.elf") };
	keepNewer(&again, { newer });
	CHECK_EQ(again[0].version, std::string("1.3.5"));

	// Once its author has taken that release down, the list's is offered again; while GitHub refuses, what was offered.
	again = { listed };
	takeNewerFromAuthors(&again, answer(302, "https://github.com/someone/ps5debug-NG/releases/tag/1.3.3", 200), &allAsked, { newer });
	CHECK_EQ(again[0].version, std::string("1.3.3"));
	for(const AskAuthor &no : { AskAuthor(answer(429, "", 200)), AskAuthor(answer(302, next, 403)) })
	{
		again = { listed };
		takeNewerFromAuthors(&again, no, &allAsked, { newer });
		CHECK_EQ(again[0].version, std::string("1.3.4"));
	}

	// Slow each time: the ones left out are asked the next time. One that always fails does not hold the others back.
	many.clear();
	for(int i = 0; i < 36; ++i)
		many.push_back(entry("tool" + std::to_string(i), "1.0", "tool.elf"));
	std::mutex mutex;
	for(const int broken : { -1, 5 })
	{
		std::set<std::string> heard;
		for(int pass = 0; pass < 12; ++pass)
		{
			int left = 14;
			takeNewerFromAuthors(&many, [&](const std::string &url, bool) {
				std::lock_guard<std::mutex> lock(mutex);
				HttpResponse reply;
				if(--left < 0 || url.find("/tool" + std::to_string(broken) + "/") != std::string::npos)
					return reply;
				heard.insert(url);
				reply.transportOk = true;
				reply.redirect = url.substr(0, url.rfind('/')) + "/tag/1.0";
				return reply;
			}, &allAsked);
		}
		CHECK_EQ(heard.size(), size_t(broken < 0 ? 36 : 35));
	}
}

ORBISLINK_TEST(which_payload_version_is_newer_is_told_only_when_it_is_sure)
{
	using payloads::versionOrder;
	// The newer one first.
	const std::vector<std::pair<std::string, std::string>> newer {
		{ "1.3.4", "1.3.3" }, { "v0.10", "V0.9" }, { "2.1", "2.0.8" }, { "48007192577", "48007192576" },
		{ "1.17beta14", "1.17beta13b" }, { "1.17beta13c", "1.17beta13b" }, { "v1.0.0", "v1.0.0-beta10" },
		{ "v1.0.0-beta10", "v1.0.0-beta9" }, { "v1.0.0-beta10", "v0.9.1" },
		{ "v1.0.0-rc1", "v1.0.0-beta10" }, { "1.0-beta1", "1.0-alpha9" }, { "1.1rc1", "1.0beta5" }, { "1.16.1-ng", "1.16" }, { "0.4b", "0.4a" },
		{ "0.5", "0.4a" }, { "v2.0.9-sdk-src", "v2.0.8-sdk-src" }, { "1.7beta15", "1.7beta14a" }, { "v1.10", "v1.05" },
	};
	for(const auto &[a, b] : newer)
	{
		CHECK(versionOrder(a, b) == 1);
		CHECK(versionOrder(b, a) == -1);
	}
	for(const char *same : { "1.3.4", "0.4a", "v2.0.8-sdk-src", "latest" })
		CHECK(versionOrder(same, same) == 0);
	CHECK(versionOrder("V1.0", "1.0.0") == 0);
	const std::vector<std::pair<std::string, std::string>> open {
		{ "0.4", "0.4a" }, { "2.5B", "2.5" }, { "1.7beta14a", "1.17beta13b" }, { "1.7beta14a", "1.17beta14" },
		{ "1.17beta13", "1.17beta13b" }, { "v2.0.8", "v2.0.8-sdk-src" }, { "1.16.1", "1.16.1-ng" }, { "1.05", "1.1" },
		{ "1.0-3f2a9c1", "1.0-4b1c22d" }, { "1.0-beta-3f2a", "1.0-beta-4b1c" }, { "nightly", "1.0" }, { "", "1.0" },
		{ "1.0-dev2", "1.0-beta1" }, { "1.1beta1", "1.0rc2" },
	};
	for(const auto &[a, b] : open)
	{
		CHECK(!versionOrder(a, b));
		CHECK(!versionOrder(b, a));
	}
}

ORBISLINK_TEST(sends_the_whole_payload_and_reads_what_it_prints)
{
	const std::vector<uint8_t> elf = fakeElf(200000);
	FakeLoader loader(elf.size(), kPayloadSays);
	CHECK(loader.start());

	std::vector<std::string> lines;
	PayloadSender::Options options;
	options.listenMs = 5000;
	options.onLine = [&lines](const std::string &line) {
		lines.push_back(line);
		return true;
	};
	const PayloadSender::Result result = PayloadSender::send("127.0.0.1", loader.port(), elf, options);
	loader.join();

	CHECK(result.sent);
	CHECK(result.closedByConsole);
	CHECK_EQ(loader.received().size(), elf.size());
	CHECK_EQ(lines.size(), size_t(4));
	CHECK_EQ(lines[0], std::string("[payload] started"));
	CHECK_EQ(lines[1], std::string("listening on 2323"));
}

ORBISLINK_TEST(stops_listening_when_told_to)
{
	const std::vector<uint8_t> elf = fakeElf(1000);
	FakeLoader loader(elf.size(), "first\nsecond\nthird\n", true);
	CHECK(loader.start());

	std::vector<std::string> lines;
	PayloadSender::Options options;
	options.listenMs = 20000;
	options.onLine = [&lines](const std::string &line) {
		lines.push_back(line);
		return line != "second";
	};
	const auto started = std::chrono::steady_clock::now();
	const PayloadSender::Result result = PayloadSender::send("127.0.0.1", loader.port(), elf, options);
	const auto took = std::chrono::steady_clock::now() - started;
	loader.join();

	CHECK(result.sent);
	CHECK_EQ(lines.size(), size_t(2));
	CHECK(took < std::chrono::seconds(5));
}

ORBISLINK_TEST(says_when_no_loader_answers)
{
	// A port that was just released: nobody listens there.
	initSocketsOnce();
	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr {};
	addr.sin_family = AF_INET;
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	CHECK(bind(sock, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0);
	socklen_t length = sizeof(addr);
	getsockname(sock, reinterpret_cast<struct sockaddr *>(&addr), &length);
	const uint16_t port = ntohs(addr.sin_port);
	closeSocketHandle(sock);

	PayloadSender::Options options;
	options.connectTimeoutMs = 800;
	const PayloadSender::Result result = PayloadSender::send("127.0.0.1", port, fakeElf(64), options);
	CHECK(!result.sent);
	// PayloadsController asks Payload Manager after this very message.
	CHECK_EQ(result.error, std::string("The console's payload loader did not answer."));
}

ORBISLINK_TEST(sends_nothing_to_another_console)
{
	const std::vector<uint8_t> elf = fakeElf(64);
	FakeLoader loader(elf.size(), "");
	CHECK(loader.start());
	bool may = false;
	PayloadSender::Options options;
	options.mayChange = [&may](std::string *why) {
		*why = may ? "" : "another one";
		return may;
	};
	PayloadSender::Result result = PayloadSender::send("127.0.0.1", loader.port(), elf, options);
	CHECK(!result.sent);
	CHECK_EQ(result.error, std::string("another one"));
	may = true;
	CHECK(PayloadSender::send("127.0.0.1", loader.port(), elf, options).sent);
	loader.join();
	CHECK_EQ(loader.received().size(), elf.size()); // it answers only once: the first never reached it
}

ORBISLINK_TEST(knows_where_each_console_keeps_its_payloads)
{
	using namespace payloads;
	const std::vector<Folder> ps4 = folders(Kind::Ps4);
	CHECK_EQ(ps4.size(), size_t(3));
	CHECK_EQ(ps4[0].criticalFile, std::string("goldhen.bin"));
	CHECK(ps4[2].autoStart == AutoStart::Ini);
	const std::vector<Folder> ps5 = folders(Kind::Ps5);
	CHECK_EQ(ps5.size(), size_t(8));
	CHECK_EQ(ps5[0].path, std::string("/data/etaHEN/payloads"));
	CHECK(ps5[0].autoStart == AutoStart::Marker);
	// nexHEN reads no mark: no switch there. OnionHEN does.
	CHECK_EQ(ps5[2].path, std::string("/data/nexHEN/payloads"));
	CHECK_EQ(ps5[3].path, std::string("/data/nexHEN/plugins"));
	CHECK(ps5[2].autoStart == AutoStart::None && ps5[3].autoStart == AutoStart::None);
	CHECK_EQ(ps5[4].path, std::string("/data/OnionHEN/payloads"));
	CHECK(ps5[4].autoStart == AutoStart::Marker);
	CHECK_EQ(ps5[6].configPath, std::string("/data/ps5_autoloader/autoload.txt"));
	// PLK's Payload Manager: its own autoload list.
	CHECK(ps5[7].nested);
	CHECK_EQ(ps5[7].configPath, std::string("/data/pldmgr/autoload.txt"));

	CHECK_EQ(loaderPort(Kind::Ps4, "goldhen.bin"), 9090);
	CHECK_EQ(loaderPort(Kind::Ps5, "kstuff.ELF"), 9021);
	CHECK_EQ(loaderPort(Kind::Ps5, "etaHEN.bin"), 9020);
	CHECK_EQ(loaderPort(Kind::Ps5, "loader.lua"), 9026);
	CHECK_EQ(loaderPort(Kind::Ps5, "loader.jar"), 9025);
	CHECK_EQ(loaderPort(Kind::Ps5, "loader.js"), 50000);
	CHECK(sendable(Kind::Ps5, "ftpsrv.elf"));
	CHECK(!sendable(Kind::Ps4, "game_patch.prx"));
	CHECK(!sendable(Kind::Ps5, "config.ini"));
}

ORBISLINK_TEST(shows_the_folders_of_the_enabler_that_runs)
{
	using namespace payloads;
	// The ids of the folders shown, with files in `filled` and `there` empty.
	const auto shown = [](Kind kind, const std::string &running, const std::string &filled, const std::string &there) {
		std::string ids;
		for(const Folder &folder : folders(kind))
			if(shownFor(folder.enabler, running, folder.id == filled || folder.id == there, folder.id == filled))
				ids += folder.id + " ";
		return ids;
	};
	CHECK_EQ(shown(Kind::Ps5, "etaHEN", "", ""), std::string("etahen-payloads etahen-plugins autoloader pldmgr "));
	CHECK_EQ(shown(Kind::Ps5, "nexHEN", "", ""), std::string("nexhen-payloads nexhen-plugins autoloader pldmgr "));
	CHECK_EQ(shown(Kind::Ps5, "OnionHEN", "", ""), std::string("onionhen-payloads onionhen-plugins autoloader pldmgr "));
	// What another enabler left: only with files in it.
	CHECK_EQ(shown(Kind::Ps5, "nexHEN", "etahen-payloads", ""),
		std::string("etahen-payloads nexhen-payloads nexhen-plugins autoloader pldmgr "));
	CHECK_EQ(shown(Kind::Ps5, "nexHEN", "", "etahen-payloads"),
		std::string("nexhen-payloads nexhen-plugins autoloader pldmgr "));
	// Not known which runs: the folders that are there, empty or not.
	CHECK_EQ(shown(Kind::Ps5, "", "", ""), std::string("autoloader pldmgr "));
	CHECK_EQ(shown(Kind::Ps5, "", "nexhen-plugins", "etahen-payloads"),
		std::string("etahen-payloads nexhen-plugins autoloader pldmgr "));
	// A PS4 shows its three, whatever runs.
	for(const char *running : { "GoldHEN", "nexHEN", "" })
		CHECK_EQ(shown(Kind::Ps4, running, "", ""), std::string("goldhen-payloads payload-library goldhen-plugins "));

	// The settings files go by the same rule.
	std::string files;
	for(const ConfigFile &file : configFiles(Kind::Ps5))
		if(shownFor(file.enabler, "nexHEN", false, false))
			files += file.path + " ";
	CHECK_EQ(files, std::string("/data/nexHEN/config.ini /data/nexHEN/payloads.ini /data/nexHEN/plugins.ini "
		"/data/ps5_autoloader/autoload.txt /data/pldmgr/autoload.txt /data/pldmgr/pldmgr_config.txt "));
}

ORBISLINK_TEST(reads_payload_managers_slots)
{
	using namespace payloads;
	CHECK(holdsSlots("repo"));
	CHECK(holdsSlots("local"));
	CHECK(!holdsSlots("kstuff-lite")); // a payload's folder, from before the slots

	// One from its catalog; one sent to its page, which has no name or version.
	const Slot repo = readSlot({ "meta.json", "old.elf", "ftpsrv_v0.21.elf" }, R"({
		"schema": 2, "kind": "repo", "filename": "ftpsrv_v0.21.elf", "installed_at": "2026-12-26T00:00:00+0000",
		"id": "ftpsrv", "name": "ftpsrv", "version": "v0.21" })");
	CHECK_EQ(repo.file, std::string("ftpsrv_v0.21.elf"));
	CHECK_EQ(repo.name, std::string("ftpsrv"));
	CHECK_EQ(repo.version, std::string("v0.21"));
	const Slot local = readSlot({ "meta.json", "mine.bin" }, R"({ "kind": "local", "filename": "mine.bin", "origin": "usb" })");
	CHECK_EQ(local.file, std::string("mine.bin"));
	CHECK(local.name.empty() && local.version.empty());
	// No meta.json, a broken one, or one naming a file that is not there.
	CHECK_EQ(readSlot({ ".meta-x", "notes.txt", "a.ELF" }, "").file, std::string("a.ELF"));
	CHECK_EQ(readSlot({ "a.elf" }, "{ \"filename\": ").file, std::string("a.elf"));
	CHECK_EQ(readSlot({ "a.elf" }, R"({ "filename": "../../x.elf" })").file, std::string("a.elf"));
	CHECK(readSlot({ "meta.json" }, "").file.empty());

	const std::string list = "!2000\nrepo/ftpsrv@1a2b3c4d\n/data/pldmgr/payloads/local/b/b.elf\nc.elf\n";
	CHECK(slotListed(list, "repo/ftpsrv@1a2b3c4d", "/data/pldmgr/payloads/repo/ftpsrv@1a2b3c4d/ftpsrv.elf"));
	CHECK(!slotListed(list, "repo/ftpsrv@99999999", "/data/pldmgr/payloads/repo/ftpsrv@99999999/ftpsrv.elf"));
	CHECK(slotListed(list, "local/b", "/data/pldmgr/payloads/local/b/b.elf"));
	CHECK(slotListed(list, "local/c", "/data/pldmgr/payloads/local/c/c.elf")); // a line from before the slots
	CHECK(!slotListed(list, "local/d", "/data/pldmgr/payloads/local/d/d.elf"));

	CHECK(isManagerInfo(R"({ "ok": true, "version": "0.6.6", "api": 1, "enabled": false })"));
	CHECK(!isManagerInfo(R"({ "ok": false, "error": "not_found" })"));
	CHECK(!isManagerInfo("<html></html>"));
}

ORBISLINK_TEST(keeps_the_autoloader_list_in_order)
{
	using namespace payloads;
	const std::string text = "!5000\nkstuff.elf\n!1000\nftpsrv.elf\nwebsrv.elf\n";
	CHECK(autoloadListed(text, "ftpsrv.elf"));
	CHECK(!autoloadListed(text, "FTPSRV.elf")); // names are case-sensitive
	CHECK_EQ(autoloadEntries(text).size(), size_t(3));

	// Out goes the name and the wait before it.
	CHECK_EQ(autoloadSet(text, "ftpsrv.elf", false), std::string("!5000\nkstuff.elf\nwebsrv.elf\n"));
	CHECK_EQ(autoloadSet(text, "kstuff.elf", false), std::string("!1000\nftpsrv.elf\nwebsrv.elf\n"));
	// In at the end, blank lines kept out of the way.
	CHECK_EQ(autoloadSet("kstuff.elf\n\n", "shsrv.elf", true), std::string("kstuff.elf\nshsrv.elf\n"));
	CHECK_EQ(autoloadSet(text, "kstuff.elf", true), text);
	CHECK_EQ(autoloadSet("", "a.elf", true), std::string("a.elf\n"));
	// Windows line endings stay Windows line endings.
	CHECK_EQ(autoloadSet("a.elf\r\n", "b.elf", true), std::string("a.elf\r\nb.elf\r\n"));
	CHECK_EQ(autoloadRename(text, "websrv.elf", "websrv-2.elf"),
		std::string("!5000\nkstuff.elf\n!1000\nftpsrv.elf\nwebsrv-2.elf\n"));

	// "@sync" is an instruction to the autoloader: never a payload, never changed.
	const std::string sync = "@sync  # moves the list\nkstuff.elf\n";
	CHECK_EQ(autoloadEntries(sync).size(), size_t(1));
	CHECK(!autoloadListed("@sync\n", "@sync"));
	CHECK_EQ(autoloadSet(sync, "kstuff.elf", false), std::string("@sync  # moves the list\n"));
	CHECK_EQ(autoloadSet("@sync\n", "@sync", false), std::string("@sync\n"));
}

ORBISLINK_TEST(knows_the_port_a_payload_opens)
{
	using payloads::ownPort;
	CHECK_EQ(ownPort("ftpsrv_v0.23.elf"), 2121);
	CHECK_EQ(ownPort("FTPSRV-drakmor_1.16.1-ng.elf"), 2121);
	CHECK_EQ(ownPort("zftpd_1.8.0.elf"), 2120);
	CHECK_EQ(ownPort("klogsrv.elf"), 3232);
	CHECK_EQ(ownPort("garlic-savemgr_v2.0.8-sdk-src.elf"), 8082);
	CHECK_EQ(ownPort("pldmgr_v0.6.6.elf"), 8084);
	CHECK_EQ(ownPort("ftpsrvx.elf"), 0);
	CHECK_EQ(ownPort("onionHEN-ftpsrv-plugin.elf"), 0);
	CHECK_EQ(ownPort("kstuff.elf"), 0);
}

namespace {

// The firmwares the ps5-payload-sdk's list had at 7.61, and later ones.
const std::vector<uint16_t> kOldList = { 0x0100, 0x0101, 0x0102, 0x0105, 0x0110, 0x0111, 0x0112, 0x0113, 0x0114, 0x0200,
	0x0220, 0x0225, 0x0226, 0x0230, 0x0250, 0x0270, 0x0300, 0x0310, 0x0320, 0x0321, 0x0400, 0x0402, 0x0403, 0x0450,
	0x0451, 0x0500, 0x0502, 0x0510, 0x0550, 0x0600, 0x0602, 0x0650, 0x0700, 0x0701, 0x0720, 0x0740, 0x0760, 0x0761 };

// An ELF with one part of code: `list` compared one by one as the kit's start
// does (each "equal" goes on to the payload), the rest refused, or taken too
// (`openEnded`). Two halves, as a compiler makes of it, with numbers put in
// other registers in between; `high` looks at r14d instead of eax.
std::vector<uint8_t> payloadWith(const std::vector<uint16_t> &list, bool high = false, bool openEnded = false,
	uint8_t flags = 5)
{
	std::vector<uint8_t> code(100, 0x90);
	std::vector<size_t> toPayload, toRefusal;
	const auto put = [&code](std::initializer_list<int> bytes) {
		for(const int byte : bytes)
			code.push_back(static_cast<uint8_t>(byte));
	};
	const auto number = [&put](uint32_t value) {
		put({ static_cast<int>(value & 0xFF), static_cast<int>((value >> 8) & 0xFF), static_cast<int>((value >> 16) & 0xFF),
			static_cast<int>(value >> 24) });
	};
	const auto compare = [&](uint32_t with) {
		if(high)
			put({ 0x41, 0x81, 0xFE });
		else
			put({ 0x3D });
		number(with);
	};
	const auto half = [&](size_t from, size_t to) {
		put({ 0x41, 0xB8 }); // mov r8d, …
		number(0x1D6D478);
		for(size_t i = from; i < to; ++i)
		{
			compare(static_cast<uint32_t>(list[i]) << 16);
			put({ 0x0F, 0x84 }); // je
			toPayload.push_back(code.size());
			number(0);
		}
		put({ 0xE9 }); // jmp
		(openEnded && to == list.size() ? toPayload : toRefusal).push_back(code.size());
		number(0);
	};
	const auto land = [&code](const std::vector<size_t> &jumps) {
		for(const size_t at : jumps)
		{
			const size_t distance = code.size() - at - 4;
			for(size_t i = 0; i < 4; ++i)
				code[at + i] = static_cast<uint8_t>(distance >> (8 * i));
		}
	};
	const size_t middle = list.size() / 2;
	compare((static_cast<uint32_t>(list[middle]) << 16) - 1);
	put({ 0x0F, 0x8F }); // jg
	const size_t second = code.size();
	number(0);
	half(0, middle);
	land({ second });
	half(middle, list.size());
	land(toPayload);
	put({ 0x31, 0xC0, 0xC3 }); // xor eax, eax; ret
	land(toRefusal);
	put({ 0xF4, 0xC3 });
	code.resize(code.size() + 16, 0x90);

	std::vector<uint8_t> file(0x100);
	const auto set = [&file](size_t at, uint64_t value, size_t size) {
		for(size_t i = 0; i < size; ++i)
			file[at + i] = static_cast<uint8_t>(value >> (8 * i));
	};
	set(0, 0x010102464C457F, 7);
	set(0x12, 0x3E, 2);
	set(0x20, 64, 8);   // its table of parts
	set(0x36, 56, 2);
	set(0x38, 1, 2);
	set(64, 1, 4);      // loaded
	set(68, flags, 4);  // read, run
	set(72, 0x100, 8);
	set(96, code.size(), 8);
	file.insert(file.end(), code.begin(), code.end());
	return file;
}

} // namespace

ORBISLINK_TEST(reads_the_newest_firmware_a_payload_starts_on)
{
	using payloads::newestFirmware;
	std::vector<uint16_t> list = kOldList;
	CHECK_EQ(newestFirmware(payloadWith(list)), 0x0761);
	// One of the first (websrv 0.16's).
	CHECK_EQ(newestFirmware(payloadWith({ list.begin(), std::find(list.begin(), list.end(), 0x0600) })), 0x0550);
	list.insert(list.end(), { 0x1000, 0x1360, 0x1400, 0x1422 });
	CHECK_EQ(newestFirmware(payloadWith(list)), 0x1422);
	CHECK_EQ(newestFirmware(payloadWith(list, true)), 0x1422);
	// One this app was made before.
	list.push_back(0x1500);
	CHECK_EQ(newestFirmware(payloadWith(list)), 0x1500);
}

ORBISLINK_TEST(says_nothing_of_a_payload_whose_firmware_list_is_not_sure)
{
	using payloads::newestFirmware;
	std::vector<uint16_t> list = kOldList;
	list.push_back(0x1410);
	CHECK_EQ(newestFirmware(payloadWith(list)), 0x1410);
	// Changed by hand so that anything newer goes on (seen in files for 14.40).
	CHECK_EQ(newestFirmware(payloadWith(list, false, true)), 0);
	// Nor is the first half of such a list one that ends at 7.61.
	std::vector<uint16_t> longer = kOldList;
	for(uint16_t version = 0x0800; longer.size() < 2 * kOldList.size(); version += 0x10)
		longer.push_back(version);
	CHECK_EQ(newestFirmware(payloadWith(longer, false, true)), 0);
	// A payload's own table of the firmwares it has numbers for.
	CHECK_EQ(newestFirmware(payloadWith({ list.begin() + 16, list.end() })), 0);
	// The same bytes where nothing runs, and what is no PS5 program.
	CHECK_EQ(newestFirmware(payloadWith(list, false, false, 6)), 0);
	CHECK_EQ(newestFirmware({}), 0);
	CHECK_EQ(newestFirmware(std::vector<uint8_t>(5000, 0x3D)), 0);
	std::vector<uint8_t> other = payloadWith(list);
	other[0x12] = 0xB7; // ARM
	CHECK_EQ(newestFirmware(other), 0);
	// Cut anywhere, it reads nothing outside the file.
	const std::vector<uint8_t> whole = payloadWith(list);
	for(size_t size = 0; size < whole.size() - 20; ++size)
		newestFirmware({ whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size) });
	// Nor with a table, or a part, that says it is elsewhere.
	for(const size_t field : { size_t(0x20), size_t(0x38), size_t(72), size_t(96) })
	{
		other = whole;
		std::fill_n(other.begin() + static_cast<std::ptrdiff_t>(field), field == 0x38 ? 2 : 8, uint8_t(0xFF));
		newestFirmware(other);
	}
	// Nor after a jump to just before the file, or far from it.
	for(const int32_t distance : { -3, -7, -8, -100000, 100000 })
	{
		other.assign(0x200, 0x90);
		std::copy_n(whole.begin(), 0x78, other.begin());
		const auto set = [&other](size_t at, uint64_t value, size_t size) {
			for(size_t i = 0; i < size; ++i)
				other[at + i] = static_cast<uint8_t>(value >> (8 * i));
		};
		set(72, 0, 8);
		set(96, other.size(), 8);
		other[0x100] = 0x3D; // cmp eax, …
		set(0x101, 0x05500000, 4);
		other[0x105] = 0xE9; // jmp
		set(0x106, static_cast<uint32_t>(distance - 0x10A), 4);
		CHECK_EQ(newestFirmware(other), 0);
	}
}

ORBISLINK_TEST(turns_goldhen_plugins_on_and_off)
{
	using namespace payloads;
	const std::string ini =
		"; plugins\n"
		"[default]\n"
		"/data/GoldHEN/plugins/game_patch.prx=true\n"
		"/data/GoldHEN/plugins/afr.prx=false\n"
		"/data/GoldHEN/plugins/old.prx\n"
		"\n"
		"[CUSA00001]\n"
		"/data/GoldHEN/plugins/afr.prx=true\n";
	CHECK(pluginEnabled(ini, "/data/GoldHEN/plugins/game_patch.prx"));
	CHECK(!pluginEnabled(ini, "/data/GoldHEN/plugins/afr.prx")); // on for one game only
	CHECK(pluginEnabled(ini, "/data/GoldHEN/plugins/old.prx")); // no value: on
	CHECK(!pluginEnabled(ini, "/data/GoldHEN/plugins/missing.prx"));

	const std::string on = pluginSet(ini, "/data/GoldHEN/plugins/afr.prx", true);
	CHECK(pluginEnabled(on, "/data/GoldHEN/plugins/afr.prx"));
	CHECK(on.find("[CUSA00001]\n/data/GoldHEN/plugins/afr.prx=true") != std::string::npos);

	// A new one goes at the end of [default], before the next section.
	const std::string added = pluginSet(ini, "/data/GoldHEN/plugins/fps.prx", true);
	CHECK(added.find("old.prx\n/data/GoldHEN/plugins/fps.prx=true\n\n[CUSA00001]") != std::string::npos);
	CHECK_EQ(pluginSet(ini, "/data/GoldHEN/plugins/fps.prx", false), ini);

	// No [default] yet: it is made at the top.
	CHECK_EQ(pluginSet("[CUSA1]\n/x.prx=true\n", "/y.prx", true),
		std::string("[default]\n/y.prx=true\n\n[CUSA1]\n/x.prx=true\n"));

	const std::string renamed = pluginRename(ini, "/data/GoldHEN/plugins/afr.prx", "/data/GoldHEN/plugins/afr2.prx");
	CHECK(renamed.find("afr2.prx=false") != std::string::npos);
	CHECK(renamed.find("afr2.prx=true") != std::string::npos);
	const std::string removed = pluginRemove(ini, "/data/GoldHEN/plugins/afr.prx");
	CHECK(removed.find("afr.prx") == std::string::npos);
	CHECK(removed.find("game_patch.prx=true") != std::string::npos);
}

ORBISLINK_TEST(names_a_payload_whatever_its_version_and_type)
{
	CHECK_EQ(payloads::payloadKey("kstuff-lite_v1.10.elf"), std::string("kstuff-lite"));
	CHECK_EQ(payloads::payloadKey("GoldHEN_v2.4b18.3.bin"), std::string("goldhen"));
	CHECK_EQ(payloads::payloadKey("etaHEN-2.5B.bin"), std::string("etahen"));
	CHECK_EQ(payloads::payloadKey("afr.prx"), std::string("afr"));
	CHECK_EQ(payloads::payloadKey("ps4debug.bin"), std::string("ps4debug"));
	CHECK_EQ(payloads::payloadKey("ps5-app-dumper.elf"), std::string("ps5-app-dumper"));
	CHECK_EQ(payloads::payloadKey("ftpsrv.self"), std::string("ftpsrv"));
	CHECK_EQ(payloads::payloadKey("Fan Threshold 1.0.bin"), std::string("fan threshold"));
	CHECK_EQ(payloads::payloadKey("force_30_fps.prx"), std::string("force_30_fps"));
}

// The table is the TV app's too, byte for byte.
ORBISLINK_TEST(every_name_of_the_table)
{
	std::ifstream table(NAME_FIXTURES "/payload_names.tsv", std::ios::binary);
	int cases = 0;
	for(std::string line; std::getline(table, line);)
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.empty() || line[0] == '#' || line.rfind("file\t", 0) == 0)
			continue;
		const size_t key = line.find('\t') + 1, activator = line.find('\t', key) + 1;
		const std::string file = line.substr(0, key - 1);
		const payloads::KnownPayload *known = payloads::knownPayload(file);
		const std::string got = payloads::payloadKey(file) + '\t' + (known && known->asks ? "yes" : "no");
		if(got != line.substr(key) || activator == 0)
			orbislink_test::failCheck(file.c_str(), __FILE__, __LINE__, "got: " + got + ", expected: " + line.substr(key));
		++cases;
	}
	CHECK(cases >= 66);
}

// Made-up bytes, with and without the name only the kstuffs made for 14.x have in them.
ORBISLINK_TEST(tells_a_kstuff_for_other_firmware)
{
	using payloads::wrongKstuff;
	const std::string with = "\x7f" "ELF....kelf_notf....", without = "\x7f" "ELF....kelf_not....";
	const std::vector<uint8_t> made14(with.begin(), with.end()), older(without.begin(), without.end());
	for(const uint16_t firmware : { 0x1400, 0x1442, 0x1500 })
	{
		CHECK(wrongKstuff("kstuff.elf", older, firmware));
		CHECK(wrongKstuff("kstuff-lite_v1.11.elf", older, firmware));
		CHECK(wrongKstuff("KSTUFF-NG (1).elf", {}, firmware));
		CHECK(!wrongKstuff("kstuff.elf", made14, firmware));
		CHECK(!wrongKstuff("nexHEN-PS5.elf", older, firmware)); // not a kstuff by its name
	}
	// One file for every firmware has the name too, so on an older one only the file of 1.06 counts.
	for(const uint16_t firmware : { 0x0403, 0x1360 })
		CHECK(!wrongKstuff("kstuff.elf", older, firmware) && !wrongKstuff("kstuff.elf", made14, firmware));
	CHECK(!wrongKstuff("kstuff.elf", older, 0)); // its firmware is not known
	// A switch for kstuff, not one.
	for(const char *name : { "kstuff-toggle-1.elf", "kstuff-toggle-ps5.elf", "kstuff_toggle.elf" })
		CHECK(!wrongKstuff(name, older, 0x1442));
}

namespace {

// A release as GitHub's API tells it, with a made-up SHA-256 of each file.
std::string releaseWith(const std::string &repository, const std::string &tag, const std::vector<std::string> &files)
{
	std::string assets;
	for(const std::string &file : files)
		assets += std::string(assets.empty() ? "" : ",") + R"({"name":")" + file + R"(","digest":"sha256:)" + sha256Hex(file)
			+ R"(","browser_download_url":"https://github.com/)" + repository + "/releases/download/" + tag + "/" + file + "\"}";
	return R"({"tag_name":")" + tag + R"(","published_at":"2026-12-26T10:00:00Z","assets":[)" + assets + "]}";
}

HttpResponse answered(long status, const std::string &body = std::string())
{
	HttpResponse reply;
	reply.transportOk = status != 0;
	reply.status = status;
	reply.body = body;
	return reply;
}

} // namespace

#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
// The files and tags of the releases of January 2027.
ORBISLINK_TEST(each_kstuff_and_nexhen_is_its_own_authors)
{
	using namespace payloads;
	std::string why;
	CatalogPayload ng, ng14, p2k, nexhen;
	const std::string split = releaseWith("EchoStretch/kstuff-ng", "v1.06",
		{ "kstuff-14xx.elf", "kstuff-14xx.elf.sha256", "kstuff.elf", "kstuff.elf.sha256" });
	CHECK(fromRelease(kKstuffNg, split, "", &ng, &why));
	CHECK_EQ(ng.filename, std::string("kstuff-ng_v1.06.elf"));
	CHECK_EQ(ng.checksum, sha256Hex("kstuff.elf"));
	CHECK_EQ(ng.newestFirmware, 0x1360);
	CHECK_EQ(ng.oldestFirmware, 0);
	CHECK(fromRelease(kKstuffNg14, split, "", &ng14, &why));
	CHECK_EQ(ng14.filename, std::string("kstuff-14xx_v1.06.elf"));
	CHECK_EQ(ng14.checksum, sha256Hex("kstuff-14xx.elf"));
	CHECK_EQ(ng14.newestFirmware, 0x1442);
	CHECK_EQ(ng14.oldestFirmware, 0x1400);
	// One file for all since.
	const std::string whole = releaseWith("EchoStretch/kstuff-ng", "v1.07", { "kstuff.elf" });
	CHECK(fromRelease(kKstuffNg, whole, "", &ng, &why));
	CHECK_EQ(ng.newestFirmware, 0x1442);
	CHECK(!fromRelease(kKstuffNg14, whole, "", &ng14, &why));
	CHECK_EQ(why, std::string("the release has no kstuff-14xx.elf"));
	CHECK(fromRelease(kKstuffNg14, split, "", &ng14, &why));

	// Its version is in the file's name; the file is known by it even beside another.
	CHECK(fromRelease(kKstuffNgP2k, releaseWith("Pharaoh2k/kstuff-ng-p2k", "v1.06-p2k.4",
		{ "kstuff.elf", "kstuff-ng-p2k-1.06.4-debug.elf", "kstuff-ng-p2k-1.06.4.elf", "repo.json" }), "", &p2k, &why));
	CHECK_EQ(p2k.filename, std::string("kstuff-ng-p2k-1.06.4.elf"));
	CHECK_EQ(p2k.version, std::string("1.06.4"));
	CHECK_EQ(p2k.tag, std::string("v1.06-p2k.4"));
	CHECK_EQ(versionInName(p2k.name, "kstuff-ng-p2k-1.06.3.elf"), std::string("1.06.3"));
	CHECK(versionOrder(p2k.version, "1.06.3") == 1);

	// The PS5's file, never the PS4's.
	CHECK(fromRelease(kNexHen, releaseWith("ItsJokerZz/nexHEN", "v1.50", { "nexHEN-PS4.elf", "nexHEN-PS5.elf", "payload.bin" }),
		"", &nexhen, &why));
	CHECK_EQ(nexhen.checksum, sha256Hex("nexHEN-PS5.elf"));
	CHECK_EQ(nexhen.filename, std::string("nexHEN_v1.50.elf"));
	CHECK(!fromRelease(kNexHen, releaseWith("ItsJokerZz/nexHEN", "v1.51", { "nexHEN-PS4.elf" }), "", &nexhen, &why));
	CHECK(isFileOf(nexhen, "nexHEN-PS5 (1).elf") && isFileOf(nexhen, "nexHEN_PS5.elf") && !isFileOf(nexhen, "nexHEN-PS4.elf"));
	CHECK(versionInName(nexhen.name, "nexHEN-PS5.elf").empty()); // not told by its name
	CHECK(versionInName(nexhen.name, "nexHEN-PS5_.elf").empty() && versionInName(nexhen.name, "nexHEN-PS5_").empty());
	CHECK_EQ(versionInName(nexhen.name, "nexHEN-PS5_v1.60.elf"), versionInName(nexhen.name, "nexHEN_v1.60.elf"));
	CHECK(!nexHenNeedsKstuff14(versionInName(nexhen.name, "nexHEN_PS5-1.60.elf")));

	// No file is two of them, and a bare "kstuff.elf" is none: it may be any.
	CatalogPayload lite;
	CHECK(fromRelease(payloads::kKstuffLite, releaseWith("EchoStretch/kstuff-lite", "v1.11", { "kstuff.elf" }), "", &lite, &why));
	const std::vector<CatalogPayload> all { lite, ng, ng14, p2k, nexhen };
	for(const auto &[file, owner] : std::vector<std::pair<std::string, std::string>> { { "kstuff.elf", "" },
			{ "kstuff-lite_v1.10.elf", "kstuff-lite" }, { "kstuff-ng_v1.05.elf", "kstuff-ng" }, { "kstuff-14xx.elf", "kstuff-14xx" },
			{ "kstuff-14xx_v1.06.elf", "kstuff-14xx" }, { "kstuff-ng-p2k-1.06.3.elf", "kstuff-ng-p2k" },
			{ "kstuff-toggle.elf", "" }, { "nexHEN-PS5.elf", "nexHEN" }, { "nexHEN_v1.10.elf", "nexHEN" } })
		for(const CatalogPayload &payload : all)
			CHECK_EQ(isFileOf(payload, file), payload.name == owner);

	// Each has words of its own, one picture at its author's or none, and the kstuffs say that one is enough.
	for(const OfficialTool *tool : kOfficialTools)
	{
		const std::string repository = std::string(tool->repository).substr(19);
		CHECK_EQ(std::string(tool->latest), "https://api.github.com/repos/" + repository + "/releases/latest");
		CHECK_EQ(std::string(tool->newest), "https://api.github.com/repos/" + repository + "/releases?per_page=1");
		if(*tool->picture)
			CHECK_EQ(std::string(tool->picture).rfind("https://raw.githubusercontent.com/" + repository + "/", 0), size_t(0));
		if(isKstuff(tool->name))
			CHECK(std::string(tool->description).find("Load only one kstuff.") != std::string::npos);
	}
}

#endif

ORBISLINK_TEST(a_listed_payload_is_downloaded_from_its_author_first)
{
	using namespace payloads;
	const std::string mirror = "https://example.org/mirror/a_v1.elf", author = "https://github.com/someone/a/releases/download/v1/a-v1.elf";
	CatalogPayload listed;
	listed.filename = "a_v1.elf";
	listed.url = mirror;
	listed.sourceDirect = author;
	listed.checksum = sha256Hex("the file");
	std::vector<std::string> asked;
	std::string why;
	const auto with = [&](const HttpResponse &fromAuthor, const HttpResponse &fromMirror) {
		asked.clear();
		why.clear();
		return downloadPayload(listed, [&](const std::string &url) {
			asked.push_back(url);
			return url == author ? fromAuthor : fromMirror;
		}, &why);
	};
	CHECK_EQ(with(answered(200, "the file"), answered(200, "the file")).body, std::string("the file"));
	CHECK(asked == std::vector<std::string>({ author }) && why.empty());
	// The author's does not answer, or is another file: the mirror's, checked as well.
	for(const HttpResponse &no : { answered(0), answered(404), answered(200, "another file"), answered(200, "") })
	{
		CHECK_EQ(with(no, answered(200, "the file")).body, std::string("the file"));
		CHECK(asked == std::vector<std::string>({ author, mirror }) && why.empty());
	}
	// Neither has it: nothing of what came is handed on.
	CHECK_EQ(with(answered(200, "another file"), answered(200, "a third")).body, std::string());
	CHECK(why.find("SHA-256 is " + sha256Hex("a third")) != std::string::npos);
	// Cancelled meanwhile: nobody else is asked.
	HttpResponse stopped = answered(0);
	stopped.cancelled = true;
	CHECK(with(stopped, answered(200, "the file")).cancelled);
	CHECK(asked == std::vector<std::string>({ author }));
	CHECK_EQ(with(answered(404), answered(503)).status, 503L);
	CHECK(why.empty());
	// Unpacked from an archive, or with nothing to tell that it is the same: only the mirror has it.
	listed.sourceDirect = "https://github.com/someone/a/releases/download/v1/a-v1.zip";
	CHECK(!authorHasIt(listed));
	with(answered(200, "x"), answered(200, "the file"));
	CHECK(asked == std::vector<std::string>({ mirror }));
	listed.sourceDirect = author;
	listed.checksum.clear();
	CHECK(!authorHasIt(listed));
	listed.checksum = sha256Hex("the file");
	listed.sourceDirect = "http://example.org/a-v1.elf";
	CHECK(!authorHasIt(listed));
}

ORBISLINK_TEST(only_one_kstuff_starts_by_itself)
{
	// nexHEN for the PS5 by its file's name: as its author names it, as a catalogue does, and as a browser does.
	for(const char *name : { "nexHEN-PS5.elf", "nexHEN_PS5.elf", "nexHEN_v1.50.elf", "nexHEN-PS5_v1.50.elf", "nexHEN-PS5 (1).elf" })
		CHECK(payloads::isNexHen(name));
	for(const char *name : { "nexHEN-PS4.elf", "etaHEN.elf", "nexhen-payloads.elf", "kstuff-14xx.elf" })
		CHECK(!payloads::isNexHen(name));
	for(const char *name : { "nexHEN-PS5.elf", "etaHEN-2.5B.bin", "etaHEN_2.5B.elf", "onionHEN-v1.1.0.elf", "HyperHEN.elf" })
		CHECK(payloads::isPs5Enabler(name));
	for(const char *name : { "nexHEN-PS4.elf", "kstuff-14xx.elf", "ftpsrv.elf", "GoldHEN_v2.4b18.bin" })
		CHECK(!payloads::isPs5Enabler(name));
	using payloads::otherKstuffs;
	using payloads::nexHenMayNeed;
	using Names = std::vector<std::string>;
	const Names starting { "ftpsrv.elf", "kstuff.elf", "kstuff-toggle.elf" };
	for(const char *name : { "kstuff-lite_v1.11.elf", "kstuff-ng-p2k-1.06.5.elf", "nexHEN_PS5.elf", "nexHEN_v1.50.elf", "TITAN-CORE-v1.0.elf" })
		CHECK(otherKstuffs(name, starting, 0x1360) == Names({ "kstuff.elf" }));
	for(const char *name : { "kstuff.elf", "KSTUFF.ELF", "kstuff-toggle.elf", "ftpsrv.elf", "etaHEN.elf" })
		CHECK(otherKstuffs(name, starting, 0x1360).empty());
	CHECK(otherKstuffs("kstuff-ng_v1.06.elf", { "kstuff-ng-p2k-1.06.3.elf", "/mnt/usb0/nexHEN-PS5.elf" }, 0)
		== Names({ "kstuff-ng-p2k-1.06.3.elf", "nexHEN-PS5.elf" }));
	// The one inside nexHEN 1.50 stops at 13.60: on 14.x one made for it goes with it.
	for(const char *made14 : { "kstuff-14xx.elf", "kstuff-14xx_v1.06.elf", "kstuff-ng-p2k-1.06.5.elf" })
	{
		for(const char *nexHen : { "nexHEN-PS5_v1.50.elf", "nexHEN_v1.50.elf" })
		{
			CHECK(otherKstuffs(made14, { nexHen }, 0x1442).empty() && otherKstuffs(nexHen, { made14 }, 0x1400).empty());
			CHECK_EQ(otherKstuffs(made14, { nexHen }, 0x1360).size(), size_t(1));
			CHECK_EQ(otherKstuffs(made14, { "nexHEN_v2.00.elf" }, 0x1442).size(), size_t(1)); // it has its own for 14.x
			CHECK(!nexHenMayNeed(made14, nexHen, 0x1442) && !nexHenMayNeed("nexHEN_v2.00.elf", made14, 0x1442));
		}
		// Its author's name for it says no version: asked about, and the question says why.
		CHECK_EQ(otherKstuffs(made14, { "nexHEN-PS5.elf" }, 0x1442).size(), size_t(1));
		CHECK(nexHenMayNeed(made14, "nexHEN-PS5.elf", 0x1442) && nexHenMayNeed("nexHEN-PS5 (1).elf", made14, 0x1400));
		CHECK(!nexHenMayNeed(made14, "nexHEN-PS5.elf", 0x1360));
	}
	CHECK(!nexHenMayNeed("kstuff-lite.elf", "nexHEN-PS5.elf", 0x1442));
	CHECK(otherKstuffs("kstuff-14xx.elf", { "nexHEN_v1.50.elf" }, 0).empty()); // for 14.x only
	CHECK_EQ(otherKstuffs("kstuff-ng-p2k.elf", { "nexHEN-PS5.elf" }, 0).size(), size_t(1));
	CHECK_EQ(otherKstuffs("kstuff-14xx.elf", { "kstuff-ng-p2k.elf" }, 0x1442).size(), size_t(1));
}

ORBISLINK_TEST(a_name_windows_cannot_keep_is_no_payloads)
{
	const auto taken = [](const std::string &name) {
		return payloads::parseCatalog(withSums("[{\"name\":\"a\",\"filename\":\"" + name + "\",\"url\":\"https://example.org/a\"}]"), nullptr).size() == 1;
	};
	for(const char *good : { "a.elf", "con-tool.elf", "console.elf", "com10.elf", "a (1)_v1.0.elf" })
		CHECK(taken(good));
	for(const char *bad : { "a.elf:b", "C:a.elf", "a\\u0001.elf", "a\\n.elf", "CON", "nul.elf", "Com1.v2.elf", "lpt9 .elf", "a.elf." })
		CHECK(!taken(bad));
}

ORBISLINK_TEST(what_github_said_is_kept_and_not_asked_twice_in_an_hour)
{
	using namespace payloads;
	const std::string page = "https://github.com/a/b/releases/latest", api = "https://api.github.com/repos/a/b/releases/latest";
	std::string tag = "v1", file = "x.elf";
	int counted = 0;
	long status = 200;
	const AskAuthor github = [&](const std::string &url, bool follow) {
		if(!follow)
		{
			HttpResponse reply = answered(302);
			reply.redirect = "https://github.com/a/b/releases/tag/" + tag;
			return reply;
		}
		++counted;
		return answered(status, status == 200 ? releaseWith("a/b", tag, { file }) : "no");
	};
	const auto ask = [&](KeptAnswers *kept, int64_t now) {
		AuthorAsker asker(github, *kept, now);
		asker(page, false);
		const HttpResponse reply = asker(api, true);
		*kept = readKeptAnswers(keptAnswersText(asker.kept()));
		return reply;
	};
	KeptAnswers kept;
	const int64_t noon = 1'798'800'000;
	const std::string first = ask(&kept, noon).body;
	CHECK_EQ(counted, 1);
	CHECK_EQ(kept[api].body, first);
	// The same one within the hour: not asked. Later: asked. A new one: asked at once.
	CHECK_EQ(ask(&kept, noon + 3599).body, first);
	CHECK_EQ(counted, 1);
	ask(&kept, noon + 3600);
	CHECK_EQ(counted, 2);
	tag = "v2";
	CHECK(ask(&kept, noon + 3700).body != first);
	CHECK_EQ(counted, 3);
	// A clock put back does not keep it for ever.
	ask(&kept, noon - 90000);
	CHECK_EQ(counted, 4);
	// GitHub refuses: what was said of that same one stands; of a newer one, nothing is known.
	status = 403;
	CHECK_EQ(ask(&kept, noon + 9000).status, 200L);
	tag = "v3";
	CHECK_EQ(ask(&kept, noon + 9000).status, 403L);
	CHECK(AuthorAsker(github, kept, noon).keptBody(api).find("v2") != std::string::npos);
	// Taken down: forgotten. And so is what nobody asked about for a month.
	KeptAnswers old = kept;
	CHECK(AuthorAsker(github, old, noon + 40 * 86400).kept().empty());
	status = 404;
	ask(&kept, noon + 9000);
	CHECK(kept.empty());
	CHECK(readKeptAnswers("not json").empty() && readKeptAnswers("[1]").empty() && readKeptAnswers(R"({"a":3})").empty());
}

ORBISLINK_TEST(reads_the_pictures_of_the_list)
{
	using namespace payloads;
	const std::string key(64, 'a'), svg(64, 'b'), big(64, 'c'), html(64, 'd');
	const std::string icons = R"({"icons":{")" + key + R"(":"data:image/png;base64,AAAA",")" + svg
		+ R"(":"data:image/svg+xml;base64,BBBB",")" + big + R"(":"data:image/png;base64,)" + std::string(kMaxPicture * 2, 'A')
		+ R"(",")" + html + R"(":"data:text/html;base64,AAAA","other":"data:image/png;base64,CCCC"}})";
	const std::map<std::string, std::string> pictures = picturesOf(icons, { key, svg, big, html, std::string(64, 'e') });
	CHECK_EQ(pictures.size(), size_t(2));
	CHECK_EQ(pictures.at(key) + pictures.at(svg), std::string("AAAABBBB"));
	CHECK(picturesOf(icons + std::string(kMaxIcons, ' '), { key }).empty());
	CHECK(picturesOf("not json", { key }).empty() && picturesOf("[]", { key }).empty());
	// A key names a file on this PC: only a SHA-256 is one.
	const auto pictureOf = [](const std::string &iconKey) {
		return parseCatalog(withSums(R"([{"name":"a","filename":"a.elf","url":"https://example.org/a.elf","icon_key":")" + iconKey + R"("}])"), nullptr)
			.at(0).picture;
	};
	CHECK_EQ(pictureOf(key), key);
	CHECK(pictureOf("../../" + key.substr(6)).empty() && pictureOf("").empty());
}

ORBISLINK_TEST(reads_the_payload_catalog)
{
	using namespace payloads;
	const std::string sum(64, 'a');
	const std::string json = R"([
		{"name":"ps5-app-dumper","filename":"ps5-app-dumper_v2.10.elf",
		 "url":"https://example.org/ps5-app-dumper_v2.10.elf","source":"https://example.org/releases",
		 "description":"Dumps games","last_update":"2026-09-20","version":"v2.10",
		 "category":"Games","checksum":")" + std::string(64, 'A') + R"("},
		{"name":"no-url","filename":"x.elf","checksum":")" + sum + R"("},
		{"name":"sneaky","filename":"../../etc/passwd","url":"https://example.org/x","checksum":")" + sum + R"("},
		{"name":"plain","filename":"plain.elf","url":"http://example.org/plain.elf","checksum":")" + sum + R"("},
		{"name":"ftpsrv","filename":"ftpsrv_v0.21.1.elf","url":"https://example.org/ftpsrv.elf","checksum":")" + sum + R"("},
		{"name":"no-sum","filename":"n.elf","url":"https://example.org/n.elf"},
		{"name":"empty-sum","filename":"e.elf","url":"https://example.org/e.elf","checksum":""},
		{"name":"short-sum","filename":"s.elf","url":"https://example.org/s.elf","checksum":"ab9a"},
		{"name":"not-hex","filename":"h.elf","url":"https://example.org/h.elf","checksum":")" + sum.substr(1) + R"(g"}
	])";
	std::string error;
	const std::vector<CatalogPayload> list = parseCatalog(json, &error);
	CHECK_EQ(list.size(), size_t(2)); // no address, a path, not https, or no SHA-256 to check it by: left out
	CHECK_EQ(list[0].checksum, sum);
	CHECK_EQ(list[1].category, std::string("Uncategorized"));
	CHECK(parseCatalog("not json", &error).empty());
	CHECK(!error.empty());

	CHECK(isFileOf(list[0], "ps5-app-dumper_v2.10.elf"));
	CHECK(isFileOf(list[0], "PS5-APP-DUMPER_v2.9.elf"));
	CHECK(isFileOf(list[0], "ps5-app-dumper.elf"));
	CHECK(isFileOf(list[1], "ftpsrv.elf"));
	CHECK(!isFileOf(list[1], "ftpsrv-drakmor_1.16.elf"));
	CHECK(!isFileOf(list[1], "ftpsrvx.elf"));

	// What PLK's Payload Manager keeps beside a payload reads back.
	std::string name;
	std::string version;
	readDetails(detailsJson(list[0], "2026-10-10T12:00:00Z"), &name, &version);
	CHECK_EQ(name, std::string("ps5-app-dumper"));
	CHECK_EQ(version, std::string("v2.10"));
}

ORBISLINK_TEST(edits_an_autoload_sequence)
{
	using namespace payloads;
	const std::string text = "# boot\n!3000\nkstuff.elf\n!500\n!500\nftpsrv.elf\nwebsrv.elf\n";
	const std::vector<AutoloadStep> steps = autoloadSteps(text);
	CHECK_EQ(steps.size(), size_t(3));
	CHECK_EQ(steps[0].delayMs, 3000);
	CHECK_EQ(steps[1].delayMs, 1000); // two waits in a row add up
	CHECK_EQ(steps[2].delayMs, 0);

	// Reordered and a wait changed: the comment stays on top.
	std::vector<AutoloadStep> moved = { steps[1], steps[0], steps[2] };
	moved[0].delayMs = 0;
	CHECK_EQ(autoloadText(moved, text), std::string("# boot\nftpsrv.elf\n!3000\nkstuff.elf\nwebsrv.elf\n"));
	CHECK_EQ(autoloadText({ { "a.elf", 0 } }, "x.elf\r\n"), std::string("a.elf\r\n"));

	// An instruction to the autoloader is no step, and is written back as it was.
	CHECK_EQ(autoloadSteps("@sync\n!500\na.elf\n").size(), size_t(1));
	CHECK_EQ(autoloadText({ { "b.elf", 0 }, { "a.elf", 500 } }, "@sync\n!500\na.elf\nb.elf\n"),
		std::string("@sync\nb.elf\n!500\na.elf\n"));
}

ORBISLINK_TEST(knows_the_common_payloads_by_their_whole_name)
{
	using namespace payloads;
	const auto source = [](const char *file) -> std::string {
		const KnownPayload *known = knownPayload(file);
		return known ? known->source : "(unknown)";
	};
	// The new ones, whatever their version or case.
	CHECK_EQ(source("OnionHEN.elf"), std::string("https://github.com/aydencharles/onionHEN"));
	CHECK(source("HyperHEN_v0.9.5.elf").empty()); // described, never linked
	CHECK_EQ(source("ps5debug-NG.elf"), std::string("https://github.com/Pharaoh2k/ps5debug-NG"));
	CHECK_EQ(source("ps5debug-NG_v1.3.3.elf"), std::string("https://github.com/Pharaoh2k/ps5debug-NG"));
	CHECK_EQ(source("nexHEN-PS5.elf"), std::string("https://github.com/ItsJokerZz/nexHEN"));
	CHECK_EQ(source("nexHEN.elf"), std::string("https://github.com/ItsJokerZz/nexHEN"));
	CHECK_EQ(source("pldmgr_v0.6.6.elf"), std::string());
	CHECK_EQ(source("kraken-mount.elf"), std::string("https://github.com/quer3q/kraken-mount"));
	CHECK(knownPayload("kstuff-ng_v1.05.elf") != nullptr);
	CHECK(knownPayload("kstuff-ng_v1.05.elf") != knownPayload("kstuff.elf"));
	// Each of the two files of kstuff-ng 1.06 says which firmware it is for, and nexHEN what the kstuff inside it is for.
	const auto says = [](const char *file, const char *words) {
		const KnownPayload *known = knownPayload(file);
		return known && std::string(known->text).find(words) != std::string::npos;
	};
	CHECK(says("kstuff-ng_v1.06.elf", "13.60 and older; firmware 14.00 to 14.42 needs kstuff-14xx"));
	CHECK(says("kstuff-14xx_v1.06.elf", "for firmware 14.00 to 14.42 only"));
	CHECK(!says("kstuff-ng.elf", "1.00 to 14.42") && !says("kstuff-14xx.elf", "1.00 to 14.42"));
	CHECK(says("nexHEN-PS5.elf", "loads its own kstuff") && says("nexHEN-PS5.elf", "from 2.00 on it has the one for that firmware"));
	// A version with words after it: the longest name known before it, and never one in the middle of another.
	CHECK(knownPayload("kstuff-ng_v1.06-beta.elf") == knownPayload("kstuff-ng.elf"));
	CHECK(knownPayload("kstuff-ng-p2k-1.06.5-test build (1).elf") == knownPayload("kstuff-ng-p2k.elf"));
	CHECK(knownPayload("AIO-Activator 1.2 fixed.elf") == knownPayload("aio-activator.elf"));
	CHECK(knownPayload("kstuff-ng-beta.elf") == nullptr && knownPayload("kstuff-ng-2.elf") == nullptr);
	CHECK(knownPayload("my-kstuff-ng_v1.06-beta.elf") == nullptr && knownPayload("kstuff-ngx_v1.06-beta.elf") == nullptr);
	// OnionHEN's own loader is not for a PC.
	CHECK(std::string(knownPayload("OnionHEN.elf")->text).find("9020") == std::string::npos);
	CHECK_EQ(source("klogsrv.elf"), std::string("https://github.com/ps5-payload-dev/klogsrv"));
	CHECK_EQ(source("TITAN-CORE-v1.0.elf"), std::string("https://github.com/devchmod/TITAN-CORE"));
	// Ctn's ps5debug is not ps5debug-NG, and the other way round.
	CHECK(knownPayload("ps5debug.elf") != nullptr);
	CHECK(knownPayload("ps5debug.elf") != knownPayload("ps5debug-NG.elf"));
	// Only the whole name: "kstuff-lite" is kstuff's entry by its own key,
	// "kstuffx" and "kstuff-lite-test" are nothing.
	CHECK(knownPayload("kstuff-lite_v1.11.elf") != nullptr);
	CHECK(knownPayload("kstuff-lite_v1.11.elf") == knownPayload("kstuff.elf"));
	CHECK(knownPayload("kstuffx.elf") == nullptr);
	CHECK(knownPayload("kstuff-lite-test.elf") == nullptr);
	// "hen" is the old HEN, not anything ending in it.
	CHECK(knownPayload("onionHEN.elf") != knownPayload("hen.bin"));
	CHECK(knownPayload("hyperhen.elf") != knownPayload("hen.bin"));
	// Parts of a stack are not the stack: OnionHEN's plugins and loader.
	CHECK(knownPayload("onionHEN-ftpsrv-plugin.elf") == nullptr);
	CHECK(knownPayload("hyperhen_elfldr.elf") == nullptr);
	CHECK(knownPayload("onion_elfldr.elf") == nullptr);
	CHECK(knownPayload("relapse.elf") != nullptr);
	CHECK(knownPayload("relapsed.elf") == nullptr);
	CHECK(knownPayload("") == nullptr);
	CHECK(knownPayload(".elf") == nullptr);
	// A source is the project's page, never a file to download.
	for(const char *file : { "OnionHEN.elf", "ps5debug-NG.elf", "klogsrv.elf" })
	{
		const std::string url = source(file);
		CHECK(url.rfind("https://github.com/", 0) == 0);
		CHECK(url.find("/download/") == std::string::npos);
	}
	// A jailbreak is named only: no page at all.
	for(const char *file : { "relapse.elf", "byepervisor.elf" })
	{
		CHECK(source(file).empty());
		const std::string text = knownPayload(file)->text;
		CHECK(text.find(" jailbreak. OrbisLink does not provide or link to jailbreaks.") != std::string::npos);
	}
}

// Its page stays off the few whose own page links to exploits; they are
// still listed.
ORBISLINK_TEST(four_payloads_are_listed_without_their_page)
{
	using namespace payloads;
	const auto entry = [](const std::string &name, const std::string &repository) {
		return R"({"name":")" + name + R"(","filename":")" + name + R"(_v1.elf","url":"https://example.org/)" + name
			+ R"(_v1.elf","source":"https://github.com/)" + repository + R"(/releases"})";
	};
	const std::vector<CatalogPayload> list = parseCatalog(withSums("[" + entry("elfldr", "ps5-payload-dev/elfldr") + ","
		+ entry("websrv", "ps5-payload-dev/websrv") + "," + entry("shsrv", "ps5-payload-dev/shsrv") + ","
		+ entry("pldmgr", "itsPLK/pldmgr") + "," + entry("ELF loader", "ps5-payload-dev/ElfLdr") + ","
		+ entry("ftpsrv", "ps5-payload-dev/ftpsrv") + "," + entry("klogsrv", "ps5-payload-dev/klogsrv") + ","
		+ entry("onionHEN", "aydencharles/onionHEN") + "," + entry("GoldHEN", "GoldHEN/GoldHEN") + ","
		+ entry("nexHEN", "nexHEN/nexHEN") + "]"), nullptr);
	CHECK_EQ(list.size(), size_t(10));
	for(size_t i = 0; i < list.size(); ++i)
		CHECK_EQ(pageOf(list[i]), i < 5 ? std::string() : list[i].source);
}

ORBISLINK_TEST(asks_before_an_account_activator_and_nothing_else)
{
	using namespace payloads;
	for(const char *file : { "AIO-Activator.elf", "aio-activator_v1.2.elf", "ps5-account-activator.elf", "np-fake-signin.elf",
			"OffAct.elf", "offact_v0.3.elf", "AIO-Activator (2).elf", "offact_v0.1 (1).elf", "np-fake-signin(1) (2).elf" })
	{
		const KnownPayload *known = knownPayload(file);
		CHECK(known && known->asks);
		CHECK_EQ(std::string(known->source), std::string()); // never a link to its author's page
		const std::string asks = known->asks;
		CHECK(asks.find("By its name") == 0 && asks.find("cannot be undone") != std::string::npos);
		// OffAct writes the account ID alone.
		CHECK_EQ(asks.find("auth.dat") == std::string::npos, asks.find("OffAct") != std::string::npos);
	}
	for(const char *file : { "kstuff.elf", "nexHEN-PS5.elf", "ShadowMountPlus.elf", "goldhen.bin" })
		CHECK(knownPayload(file) && !knownPayload(file)->asks);
	CHECK(knownPayload("my-activator.elf") == nullptr); // another name: nothing is known of it
}

TEST_MAIN()
