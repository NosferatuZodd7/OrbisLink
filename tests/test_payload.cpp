// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Payloads go to a jailbroken console's loader whole, and what the payload
// prints comes back over the same connection. Here the loader is a fake one
// that behaves like the PS5's: it reads the ELF, then the payload talks.

#include "orbislink/net/payload_sender.h"
#include "orbislink/payloads/payload_catalog.h"
#include "orbislink/payloads/payload_layout.h"
#include "orbislink/net/socket_compat.h"
#include "orbislink/settings/settings_store.h"
#include "orbislink/update/sha256.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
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
	"", "", "" };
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
	std::vector<ToolCase> cases = {
		{ &kTitanCore, "TITAN-CORE-v1.0.elf", "v1.0.0", "v1.0.1", { "V1.0.0", "1.0.0" } },
		{ &kKstuffLite, "kstuff.elf", "v1.11", "v1.12", { "V1.11", "1.11" } },
		{ &kEtaHen, "etaHEN-2.5B.bin", "2.5B", "2.6B", { "2.5b", "v2.5B" } },
	};
#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
	CHECK_EQ(std::size(payloads::kOfficialTools), cases.size());
	for(size_t i = 0; i < cases.size(); ++i)
	{
		const payloads::OfficialTool &offered = *payloads::kOfficialTools[i];
		CHECK_EQ(std::string(offered.name), std::string(cases[i].tool->name));
		CHECK_EQ(std::string(offered.repository), std::string(cases[i].tool->repository));
		CHECK_EQ(std::string(offered.licence), std::string(cases[i].tool->licence));
		cases[i].tool = &offered;
	}
#endif
	return cases;
}

} // namespace

#ifdef ORBISLINK_HAS_PAYLOAD_FETCH
ORBISLINK_TEST(each_tool_offered_is_read_from_its_own_releases_with_no_hash_of_ours)
{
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
	CHECK_EQ(kstuff.filename, std::string("kstuff.elf"));
	CHECK_EQ(kstuff.version, std::string("1.11"));
	CHECK_EQ(kstuff.url, base + "kstuff.elf");
	CHECK_EQ(kstuff.checksum, hash);
	CHECK_EQ(kstuff.origin, std::string("https://github.com/EchoStretch/kstuff-lite"));
	// Its repository states no licence: shown as such, never made up.
	CHECK(kstuff.licence.empty());
	// The file the payload page finds on the console is still this one.
	CHECK(payloads::isFileOf(kstuff, "kstuff.elf"));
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
		CHECK(why.find(tool.file + "'s SHA-256 is " + sha256Hex("something else")) == 0);

		// The same tag published again with another file: refused before any
		// download, whatever was agreed, and the pin stays.
		const payloads::CatalogPayload changed = releaseOf(tool.tag, "first file, replaced");
		CHECK(payloads::fetchAgreed(tool.tag, true, changed.tag));
		CHECK(!payloads::keepsItsPin(settings.payloadPins, changed, &why));
		CHECK_EQ(why, name + " " + tool.tag + ": its release now gives " + tool.file + " the SHA-256 "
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
	const std::vector<CatalogPayload> list = parseCatalog(json, &error);
	std::vector<std::string> names;
	for(const CatalogPayload &payload : list)
		names.push_back(payload.name);
	// Only what is none of those; a word inside another word is not one.
	CHECK(names == std::vector<std::string>({ "OnionHEN", "ftpsrv", "ShadowMountPlus", "Lapy-JB-Daemon", "collapse-tool" }));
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
	CHECK(!result.error.empty());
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
	CHECK_EQ(ps5[0].path, std::string("/data/etaHEN/payloads"));
	CHECK(ps5[0].autoStart == AutoStart::Marker);
	CHECK_EQ(ps5[2].configPath, std::string("/data/ps5_autoloader/autoload.txt"));
	// PLK's Payload Manager: a folder per payload, its own autoload list.
	CHECK_EQ(ps5.size(), size_t(4));
	CHECK(ps5[3].nested);
	CHECK_EQ(ps5[3].configPath, std::string("/data/pldmgr/autoload.txt"));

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

ORBISLINK_TEST(reads_the_payload_catalog)
{
	using namespace payloads;
	const std::string json = R"([
		{"name":"ps5-app-dumper","filename":"ps5-app-dumper_v2.10.elf",
		 "url":"https://example.org/ps5-app-dumper_v2.10.elf","source":"https://example.org/releases",
		 "description":"Dumps games","last_update":"2026-09-20","version":"v2.10",
		 "category":"Games","checksum":"AB9A"},
		{"name":"no-url","filename":"x.elf"},
		{"name":"sneaky","filename":"../../etc/passwd","url":"https://example.org/x"},
		{"name":"plain","filename":"plain.elf","url":"http://example.org/plain.elf"},
		{"name":"ftpsrv","filename":"ftpsrv_v0.21.1.elf","url":"https://example.org/ftpsrv.elf"}
	])";
	std::string error;
	const std::vector<CatalogPayload> list = parseCatalog(json, &error);
	CHECK_EQ(list.size(), size_t(2)); // no address, a path, or not https: left out
	CHECK_EQ(list[0].checksum, std::string("ab9a"));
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
	const std::vector<CatalogPayload> list = parseCatalog("[" + entry("elfldr", "ps5-payload-dev/elfldr") + ","
		+ entry("websrv", "ps5-payload-dev/websrv") + "," + entry("shsrv", "ps5-payload-dev/shsrv") + ","
		+ entry("pldmgr", "itsPLK/pldmgr") + "," + entry("ELF loader", "ps5-payload-dev/ElfLdr") + ","
		+ entry("ftpsrv", "ps5-payload-dev/ftpsrv") + "," + entry("klogsrv", "ps5-payload-dev/klogsrv") + ","
		+ entry("onionHEN", "aydencharles/onionHEN") + "," + entry("GoldHEN", "GoldHEN/GoldHEN") + ","
		+ entry("nexHEN", "nexHEN/nexHEN") + "]", nullptr);
	CHECK_EQ(list.size(), size_t(10));
	for(size_t i = 0; i < list.size(); ++i)
		CHECK_EQ(pageOf(list[i]), i < 5 ? std::string() : list[i].source);
}

TEST_MAIN()
