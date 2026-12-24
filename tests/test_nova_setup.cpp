// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (nova/nova_setup.h) against NOVA-SDK's mock Bridge, a fake ELF
// loader that starts it once the ELF is in and hands the pairing code back
// on the loader connection (as NOVA-HEN prints it), and the console's files
// in memory, with NOVA-HEN's releases from a made-up GitHub (nova_github.h).
// No console and no network: the mock Bridge is fixtures, the ELFs made-up bytes.

#include "orbislink/nova/nova_setup.h"
#include "fake_http_server.h"
#include "nova_github.h"
#include "orbislink/providers/nova_probe.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>
#include <nlohmann/json.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using namespace orbislink;
using orbislink::test::closedPort;

namespace {

// The PS5's file, sent in most tests, and the PS4's, as long.
const std::vector<uint8_t> kElf = { 0x7f, 'E', 'L', 'F', 2, 1, 1, 0, 'n', 'o', 'v', 'a', '-', 't', 'e', 's', 't' };
const std::string kPs5(kElf.begin(), kElf.end());
const std::string kPs4 = "\x7f" "ELF" "ps4-nova-test";
const char *kCode = "135790";

nova::mock::MockBridgeConfig bridgeConfig()
{
	nova::mock::MockBridgeConfig config;
	config.fixtures_dir = NOVA_SDK_FIXTURES;
	config.pairing_code = kCode;
	config.rate_limits = false;
	return config;
}

uint16_t freePort()
{
	return closedPort();
}

// The jailbreak's ELF loader: takes the ELF, then (when it "runs" it)
// starts the mock Bridge, whose pairing code goes to the loader connection.
// The Bridge keeps its devices across restart(), as NOVA-HEN's devices.json.
class FakeLoader
{
public:
	FakeLoader(uint16_t bridgePort, bool startsNova, const std::string &fixtures = NOVA_SDK_FIXTURES, bool screen = false)
		: bridgePort_(bridgePort), startsNova_(startsNova)
	{
		nova::mock::MockBridgeConfig config = bridgeConfig();
		config.fixtures_dir = fixtures;
		config.output_closed = screen; // the code is on the console's screen, not here
		config.on_screen_code = [](const std::string &, const std::string &, const std::vector<std::string> &) {};
		config.on_pairing_code = [this](const std::string &code, const std::string &client) {
			const std::string line = "NOVA pairing code for '" + client + "': " + code + "\n";
			std::lock_guard<std::mutex> lock(mutex_);
			if(client_ >= 0)
				::send(client_, line.data(), line.size(), MSG_NOSIGNAL);
		};
		bridge_ = std::make_unique<nova::mock::MockBridge>(config);
		listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
		int yes = 1;
		::setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
		sockaddr_in addr {};
		addr.sin_family = AF_INET;
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		::bind(listener_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
		::listen(listener_, 4);
		socklen_t length = sizeof(addr);
		::getsockname(listener_, reinterpret_cast<sockaddr *>(&addr), &length);
		port = ntohs(addr.sin_port);
		thread_ = std::thread([this]() { serve(); });
	}

	~FakeLoader()
	{
		stop_ = true;
		::shutdown(listener_, SHUT_RDWR);
		::close(listener_);
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(client_ >= 0)
				::shutdown(client_, SHUT_RDWR);
		}
		if(thread_.joinable())
			thread_.join();
	}

	std::vector<uint8_t> received()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return received_;
	}
	int connections() const { return connections_.load(); }
	// The console restarts: NOVA (a payload) is gone, its devices stay.
	void restart() { bridge_->stop(); }

	uint16_t port = 0;

private:
	void serve()
	{
		while(!stop_)
		{
			const int client = ::accept(listener_, nullptr, nullptr);
			if(client < 0)
				return;
			++connections_;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				client_ = client;
				received_.clear();
			}
			char buffer[256];
			bool started = false;
			for(;;)
			{
				const ssize_t n = ::recv(client, buffer, sizeof(buffer), 0);
				if(n <= 0)
					break;
				std::lock_guard<std::mutex> lock(mutex_);
				received_.insert(received_.end(), buffer, buffer + n);
				if(!started && received_.size() >= kElf.size() && startsNova_)
				{
					started = true;
					bridge_->listen("127.0.0.1", bridgePort_);
				}
			}
			std::lock_guard<std::mutex> lock(mutex_);
			::close(client);
			client_ = -1;
		}
	}

	uint16_t bridgePort_;
	bool startsNova_;
	int listener_ = -1;
	int client_ = -1;
	std::atomic<bool> stop_ { false };
	std::atomic<int> connections_ { 0 };
	std::mutex mutex_;
	std::vector<uint8_t> received_;
	std::unique_ptr<nova::mock::MockBridge> bridge_;
	std::thread thread_;
};

// The console's files, in memory.
struct Files
{
	std::map<std::string, std::string> files;
	bool answering = true;
	int writes = 0;

	NovaConsoleFiles io()
	{
		NovaConsoleFiles io;
		io.read = [this](const std::string &path, std::string *text, bool *exists, std::string *why) {
			if(!answering)
				return *why = "connection refused", false;
			const auto it = files.find(path);
			*exists = it != files.end();
			if(*exists)
				*text = it->second;
			return true;
		};
		io.write = [this](const std::string &path, const std::string &text, std::string *why) {
			if(!answering)
				return *why = "connection refused", false;
			files[path] = text;
			++writes;
			return true;
		};
		io.remove = [this](const std::string &path, std::string *why) {
			if(!answering)
				return *why = "connection refused", false;
			files.erase(path);
			return true;
		};
		return io;
	}
};

struct Setup
{
	Files console;
	std::string credentials;
	std::string kept; // the folder of the last good files
	test::FakeGitHub github;
	std::string agreed; // the tag agreed to
	bool autoUpdate = false;
	std::map<std::string, std::map<std::string, std::string>> pins;
	NovaSetupTarget target;

	Setup()
	{
		credentials = (std::filesystem::temp_directory_path()
			/ ("orbislink-nova-setup-" + std::to_string(::getpid()) + "-" + std::to_string(counter()++) + ".json"))
			.string();
		kept = credentials + ".kept";
		agreed = github.publish("0.1.0", 1, kPs4, kPs5);
		target.host = "127.0.0.1";
		target.console = "ps5";
		target.consoleId = "host-id-for-tests";
		target.bridgePort = freePort();
		target.bridgeWaitMs = 4000;
		target.codeWaitMs = 4000;
	}
	~Setup()
	{
		std::remove(credentials.c_str());
		std::filesystem::remove_all(kept);
	}

	static int &counter()
	{
		static int n = 0;
		return n;
	}

	NovaSetupDeps deps()
	{
		NovaSetupDeps deps;
		deps.files = console.io();
		deps.release.download = [this](const std::string &url, size_t maxBytes) { return github.answer(url, maxBytes); };
		deps.release.agreedTag = agreed;
		deps.release.autoUpdate = autoUpdate;
		deps.release.pins = pins;
		deps.release.keepPin = [this](const payloads::CatalogPayload &release) {
			payloads::pinOnFirstUse(&pins, release);
		};
		deps.release.keptFolder = kept;
		deps.credentialsPath = credentials;
		return deps;
	}

	// The ELF Connect NOVA would send; the error when it sends none.
	NovaSetupError newest(std::string *elf)
	{
		elf->clear();
		return newestNovaElf(target.console, deps().release, elf).error;
	}

	bool paired() const { return NovaCredentialStore(credentials).load(target.consoleId, target.host).valid(); }
};

nlohmann::json configOf(const Files &files)
{
	return nlohmann::json::parse(files.files.at(kNovaConfigPath));
}

} // namespace

// A file on this PC, removed with the test.
struct LocalFile
{
	std::string path;
	explicit LocalFile(const std::vector<uint8_t> &bytes)
	{
		path = (std::filesystem::temp_directory_path()
			/ ("orbislink-nova-elf-" + std::to_string(::getpid()) + "-" + std::to_string(Setup::counter()++) + ".elf"))
			.string();
		std::ofstream out(path, std::ios::binary);
		out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}
	~LocalFile() { std::remove(path.c_str()); }
};

ORBISLINK_TEST(a_nova_elf_picked_on_this_pc_is_sent_and_paired_without_a_download)
{
	// The second way, always there: no agreement and no console type needed.
	LocalFile elf(kElf);
	Setup setup;
	setup.agreed.clear();
	setup.target.console.clear();
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, elf.path, true, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK(setup.github.asked.empty());
	CHECK(result.release.tag.empty() && !novaElfKept("ps5", setup.kept)); // not a checked file: not kept
	CHECK(loader.received() == kElf);
	CHECK(setup.paired());
	CHECK(configOf(setup.console)["bridge"]["lan_enabled"] == true);
}

ORBISLINK_TEST(a_picked_file_that_is_not_an_elf_is_never_sent)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	LocalFile notElf(std::vector<uint8_t>{ 'M', 'Z', 0, 0, 'n', 'o', 't', ' ', 'e', 'l', 'f' });
	CHECK(connectNova(setup.target, notElf.path, true, setup.deps()).error == NovaSetupError::LocalFile);
	CHECK(connectNova(setup.target, notElf.path + ".missing", true, setup.deps()).error == NovaSetupError::LocalFile);
	CHECK(setup.github.asked.empty());
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(nothing_happens_before_the_lan_warning_is_accepted)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", false, setup.deps());
	CHECK(result.error == NovaSetupError::LanNotConfirmed);
	CHECK(setup.github.asked.empty());
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(connects_lan_on_sends_the_checked_elf_and_pairs_through_the_loader_output)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK_EQ(result.bridgeVersion, std::string("0.1.0-mock"));
	CHECK(loader.received() == kElf);
	CHECK(setup.paired());
	// No config before: a minimal schema-2 one with LAN on, and no backup.
	CHECK(configOf(setup.console)["bridge"]["lan_enabled"] == true);
	CHECK(configOf(setup.console)["schema_version"] == 2);
	CHECK(setup.console.files.count(kNovaConfigBackupPath) == 0);

	// Again while it runs: logs in with the pairing, sends nothing.
	const NovaSetupResult again = connectNova(setup.target, "", true, setup.deps());
	CHECK(again.ok());
	CHECK_EQ(loader.connections(), 1);
	CHECK_EQ(setup.github.elvesAsked(), 1);
}

ORBISLINK_TEST(an_existing_config_is_backed_up_and_merged_not_replaced)
{
	Setup setup;
	const std::string before = "{\"schema_version\": 2, \"bridge\": {\"port\": 7710, \"lan_enabled\": false, "
							   "\"max_connections\": 12}, \"logging\": {\"level\": \"debug\"}, \"future\": [1, 2]}";
	setup.console.files[kNovaConfigPath] = before;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	CHECK_EQ(setup.console.files[kNovaConfigBackupPath], before);
	const nlohmann::json after = configOf(setup.console);
	CHECK(after["bridge"]["lan_enabled"] == true);
	CHECK(after["bridge"]["max_connections"] == 12);
	CHECK(after["logging"]["level"] == "debug");
	CHECK(after["future"] == nlohmann::json::array({ 1, 2 }));
}

// Whatever stops the release: nothing reaches the console, no hash is pinned
// and no other file is sent in its place, though a good one is kept.
ORBISLINK_TEST(a_release_that_fails_a_check_sends_nothing_and_no_other_file)
{
	struct Case
	{
		NovaSetupError error;
		std::function<void(test::FakeGitHub &)> spoil;
	};
	const Case cases[] = {
		{ NovaSetupError::HashMismatch,
			[](test::FakeGitHub &g) { g.files[g.address("v0.1.0-dev.2", "nova-hen-ps5.elf")].push_back('!'); } },
		{ NovaSetupError::AppTooOld,
			[](test::FakeGitHub &g) { g.manifests["v0.1.0-dev.2"]["nova_sdk"]["protocol"] = "2.0"; } },
		{ NovaSetupError::RateLimited, [](test::FakeGitHub &g) { g.listStatus = 403; } },
		{ NovaSetupError::Download, [](test::FakeGitHub &g) { g.listStatus = 500; } },
	};
	for(const Case &one : cases)
	{
		Setup setup;
		std::string elf;
		CHECK(setup.newest(&elf) == NovaSetupError::None); // v0.1.0-dev.1: kept
		CHECK(novaElfKept("ps5", setup.kept));
		setup.agreed = setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
		one.spoil(setup.github);
		FakeLoader loader(setup.target.bridgePort, true);
		setup.target.loaderPort = loader.port;
		CHECK(connectNova(setup.target, "", true, setup.deps()).error == one.error);
		CHECK_EQ(loader.connections(), 0);
		CHECK_EQ(setup.console.writes, 0);
		CHECK_EQ(setup.pins["nova-hen-ps5"].count("v0.1.0-dev.2"), size_t(0));
		CHECK(!setup.paired());
	}
}

ORBISLINK_TEST(the_newest_dev_pre_release_with_this_consoles_file_is_chosen)
{
	Setup setup;
	test::FakeGitHub &github = setup.github;
	setup.autoUpdate = true;
	std::string elf;
	const std::string dev10 = github.publish("0.1.0", 10, kPs4 + "10", kPs5 + "10");
	github.publish("0.1.0", 9, kPs4 + "9", kPs5 + "9"); // published later, still older
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs5 + "10");
	// Higher versions that do not count: a draft, one that is not a
	// pre-release, one without the manifest, and tags of another shape.
	github.publish("0.9.0", 1, kPs4 + "d", kPs5 + "d");
	github.releases[0]["draft"] = true;
	github.publish("0.9.0", 2, kPs4 + "s", kPs5 + "s");
	github.releases[0]["prerelease"] = false;
	github.publish("0.9.0", 3, kPs4 + "m", kPs5 + "m");
	github.asset("nova-hen-manifest.json")["name"] = "manifest.json";
	for(const char *tag : { "v0.9.0", "0.9.0-dev.4", "v0.9.0-beta.4", "v0.9.0-dev.4.1", "v0.09.0-dev.4", "v0.9-dev.4" })
	{
		github.publish("0.9.0", 4, kPs4 + "t", kPs5 + "t");
		github.releases[0]["tag_name"] = tag;
	}
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs5 + "10");
	// A higher version wins over a higher N, once it has this console's file.
	github.publish("0.2.0", 1, kPs4 + "v2", kPs5 + "v2");
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs5 + "v2");
	github.asset("nova-hen-ps5.elf")["name"] = "nova-hen-ps5.elf.old";
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs5 + "10");
	setup.target.console = "ps4";
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs4 + "v2");
}

ORBISLINK_TEST(a_ps4_never_gets_a_ps5_file_nor_the_other_way_round)
{
	const std::string tag = "v0.1.0-dev.1";
	for(const bool ps5 : { false, true })
	{
		const std::string own = ps5 ? "ps5" : "ps4", other = ps5 ? "ps4" : "ps5";
		const std::string ownFile = "nova-hen-" + own + ".elf", otherFile = "nova-hen-" + other + ".elf";
		std::string elf;
		Setup right;
		right.target.console = own;
		CHECK(right.newest(&elf) == NovaSetupError::None);
		CHECK_EQ(elf, ps5 ? kPs5 : kPs4);

		// The manifest names the other console's file, with that file's own hash.
		Setup named;
		named.target.console = own;
		named.github.manifests[tag]["files"][own] = named.github.manifests[tag]["files"][other];
		CHECK(named.newest(&elf) == NovaSetupError::BadRelease);
		// The asset by this console's name leads to the other's.
		Setup linked;
		linked.target.console = own;
		linked.github.asset(ownFile)["browser_download_url"] = linked.github.address(tag, otherFile);
		CHECK(linked.newest(&elf) == NovaSetupError::BadRelease);
		CHECK_EQ(named.github.elvesAsked() + linked.github.elvesAsked(), 0);
		// The two files uploaded the wrong way round.
		Setup swapped;
		swapped.target.console = own;
		std::swap(swapped.github.files[swapped.github.address(tag, ownFile)],
			swapped.github.files[swapped.github.address(tag, otherFile)]);
		CHECK(swapped.newest(&elf) == NovaSetupError::HashMismatch);
		CHECK(elf.empty() && !novaElfKept(own, swapped.kept));
	}
	// No type known: nothing is asked of anyone.
	for(const char *type : { "", "PS5", "ps3" })
	{
		Setup unknown;
		unknown.target.console = type;
		CHECK(connectNova(unknown.target, "", true, unknown.deps()).error == NovaSetupError::UnknownConsole);
		CHECK(unknown.github.asked.empty());
		CHECK_EQ(unknown.console.writes, 0);
	}
}

ORBISLINK_TEST(size_hash_and_githubs_digest_must_all_agree)
{
	const std::string tag = "v0.1.0-dev.1", file = "nova-hen-ps5.elf";
	const std::string address = test::FakeGitHub::address(tag, file);
	std::string elf;
	const auto spoilt = [&elf](const std::function<void(Setup &)> &spoil) {
		Setup setup;
		spoil(setup);
		const NovaSetupError error = setup.newest(&elf);
		CHECK(error == NovaSetupError::None || (elf.empty() && setup.pins.empty() && !novaElfKept("ps5", setup.kept)));
		return error;
	};
	// The manifest's hash is another file's: GitHub's digest already says so,
	// and without a digest the bytes do.
	const auto wrongHash = [&](Setup &s) { s.github.manifests[tag]["files"]["ps5"]["sha256"] = std::string(64, 'e'); };
	CHECK(spoilt(wrongHash) == NovaSetupError::HashMismatch);
	CHECK(spoilt([&](Setup &s) { wrongHash(s); s.github.asset(file)["digest"] = nullptr; }) == NovaSetupError::HashMismatch);
	// The digest alone disagrees, or is not a SHA-256: the file is not even asked for.
	CHECK(spoilt([&](Setup &s) { s.github.asset(file)["digest"] = "sha256:" + std::string(64, 'e'); })
		== NovaSetupError::HashMismatch);
	CHECK(spoilt([&](Setup &s) { s.github.asset(file)["digest"] = "md5:0123"; }) == NovaSetupError::HashMismatch);
	// GitHub gives none: the manifest's is enough.
	CHECK(spoilt([&](Setup &s) { s.github.asset(file)["digest"] = nullptr; }) == NovaSetupError::None);
	CHECK(spoilt([&](Setup &s) { s.github.asset(file).erase("digest"); }) == NovaSetupError::None);
	// Longer or shorter than the manifest says; the size alone wrong.
	CHECK(spoilt([&](Setup &s) { s.github.files[address] += "more"; }) == NovaSetupError::HashMismatch);
	CHECK(spoilt([&](Setup &s) { s.github.files[address].pop_back(); }) == NovaSetupError::HashMismatch);
	CHECK(spoilt([&](Setup &s) { s.github.manifests[tag]["files"]["ps5"]["size"] = kPs5.size() + 1; })
		== NovaSetupError::HashMismatch);
	// No size, no hash, or a size past the limit: nothing to check it against.
	CHECK(spoilt([&](Setup &s) { s.github.manifests[tag]["files"]["ps5"].erase("size"); }) == NovaSetupError::BadRelease);
	CHECK(spoilt([&](Setup &s) { s.github.manifests[tag]["files"]["ps5"].erase("sha256"); }) == NovaSetupError::BadRelease);
	CHECK(spoilt([&](Setup &s) { s.github.manifests[tag]["files"]["ps5"]["size"] = 65 * 1024 * 1024; })
		== NovaSetupError::BadRelease);
	// It matches, and is not an ELF.
	CHECK(spoilt([&](Setup &s) {
		s.github.releases.clear();
		s.agreed = s.github.publish("0.1.0", 1, "MZ, not an ELF", "MZ, not an ELF");
	}) == NovaSetupError::BadRelease);
	// GitHub does not have it.
	CHECK(spoilt([&](Setup &s) { s.github.files.erase(address); }) == NovaSetupError::Download);
}

ORBISLINK_TEST(only_files_at_nova_hens_own_releases_are_asked_for)
{
	for(const char *file : { "nova-hen-ps5.elf", "nova-hen-manifest.json" })
		for(const std::string &elsewhere : { std::string("https://example.com/NOVA-HEN/releases/download/v0.1.0-dev.1/") + file,
				std::string("http://github.com/NosferatuZodd7/NOVA-HEN/releases/download/v0.1.0-dev.1/") + file,
				std::string("https://github.com/Someone/NOVA-HEN/releases/download/v0.1.0-dev.1/") + file,
				std::string("https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/v0.1.0-dev.0/") + file })
		{
			Setup setup;
			setup.github.asset(file)["browser_download_url"] = elsewhere;
			std::string elf;
			CHECK(setup.newest(&elf) == NovaSetupError::BadRelease);
			CHECK_EQ(setup.github.asked.size(), size_t(1)); // the list alone
		}
}

ORBISLINK_TEST(the_download_stays_on_https_and_within_its_size)
{
	test::FakeHttpServer server;
	server.setHandler([&server](const std::string &, const std::string &path, const std::string &) {
		test::FakeHttpServer::Answer answer;
		answer.body = "12345678";
		if(path == "/moved")
		{
			answer.status = 302;
			answer.headers = { "Location: http://127.0.0.1:" + std::to_string(server.port()) + "/file" };
		}
		return answer;
	});
	CHECK(server.start());
	const std::string base = "http://127.0.0.1:" + std::to_string(server.port());
	CHECK_EQ(novaDownload(base + "/file", 8).body, std::string("12345678"));
	CHECK(novaDownload(base + "/file", 7).tooLarge);
	const HttpResponse moved = novaDownload(base + "/moved", 8);
	CHECK(!moved.transportOk && !moved.unreachable);
	CHECK_EQ(server.hits("/file"), 2);
	const std::atomic<bool> stopped { true };
	CHECK_EQ(novaDownload(base + "/file", 8, &stopped).error, std::string("cancelled"));
	// The list, the manifest, then the ELF at the size its manifest gives.
	Setup setup;
	std::string elf;
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK(setup.github.limits == std::vector<size_t>({ size_t(4) << 20, size_t(64) << 10, kPs5.size() }));
}

ORBISLINK_TEST(a_release_whose_file_changed_is_refused_for_good)
{
	Setup setup;
	std::string elf;
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(setup.pins["nova-hen-ps5"]["v0.1.0-dev.1"], sha256Hex(kPs5));
	CHECK(setup.newest(&elf) == NovaSetupError::None); // unchanged: again
	// The same tag, published again with another file, all of it consistent.
	setup.github.releases.clear();
	setup.github.publish("0.1.0", 1, kPs4, kPs5 + "changed");
	setup.autoUpdate = true;
	CHECK(setup.newest(&elf) == NovaSetupError::ReleaseChanged);
	CHECK(setup.newest(&elf) == NovaSetupError::ReleaseChanged);
	CHECK_EQ(setup.github.elvesAsked(), 2);
	CHECK_EQ(setup.pins["nova-hen-ps5"]["v0.1.0-dev.1"], sha256Hex(kPs5));
	// Per console: the PS4's file of that tag has its own.
	setup.target.console = "ps4";
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(setup.pins["nova-hen-ps4"]["v0.1.0-dev.1"], sha256Hex(kPs4));
}

ORBISLINK_TEST(only_the_release_agreed_to_is_downloaded)
{
	Setup setup;
	setup.agreed.clear();
	NovaSetupResult asked = connectNova(setup.target, "", true, setup.deps());
	CHECK(asked.error == NovaSetupError::NotAgreed);
	// What to ask about.
	CHECK_EQ(asked.release.tag, std::string("v0.1.0-dev.1"));
	CHECK_EQ(asked.release.origin, std::string("https://github.com/NosferatuZodd7/NOVA-HEN"));
	CHECK(setup.pins.empty());
	CHECK_EQ(setup.console.writes, 0);
	setup.agreed = asked.release.tag;
	std::string elf;
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	const int before = setup.github.elvesAsked();
	// A newer one asks again, unless newer ones may come by themselves.
	setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
	CHECK(setup.newest(&elf) == NovaSetupError::NotAgreed);
	CHECK_EQ(setup.github.elvesAsked(), before);
	setup.autoUpdate = true;
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(elf, kPs5 + "2");
	// The one agreed to was taken down: the older one left asks.
	setup.agreed = "v0.1.0-dev.2";
	setup.github.releases.erase(0);
	CHECK(setup.newest(&elf) == NovaSetupError::NotAgreed);
	// That choice alone, with nothing ever agreed to, is no agreement.
	setup.agreed.clear();
	CHECK(setup.newest(&elf) == NovaSetupError::NotAgreed);
}

ORBISLINK_TEST(a_manifest_this_app_cannot_go_by_stops_before_the_download)
{
	using nlohmann::json;
	const std::string tag = "v0.1.0-dev.1";
	const auto with = [&tag](const std::function<void(json &)> &change) {
		Setup setup;
		change(setup.github.manifests[tag]);
		std::string elf;
		const NovaSetupResult result = newestNovaElf("ps5", setup.deps().release, &elf);
		const NovaSetupError error = result.error;
		// Nothing of its own words in the log.
		CHECK(result.detail.size() < 200 && result.detail.find('\n') == std::string::npos);
		CHECK_EQ(setup.github.elvesAsked(), error == NovaSetupError::None ? 1 : 0);
		return error;
	};
	// NOVA-SDK's protocol: the same major, whatever the minor.
	CHECK(with([](json &m) { m["nova_sdk"]["protocol"] = "1.7"; }) == NovaSetupError::None);
	CHECK(with([](json &m) { m["nova_sdk"]["protocol"] = "2.0"; }) == NovaSetupError::AppTooOld);
	CHECK(with([](json &m) { m["nova_sdk"]["protocol"] = "0.9"; }) == NovaSetupError::NovaTooOld);
	CHECK(with([](json &m) { m["nova_sdk"]["protocol"] = "1"; }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m.erase("nova_sdk"); }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["nova_sdk"]["protocol"] = "1.0\nforged line"; }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["files"]["ps5"]["name"] = std::string(50000, 'x'); }) == NovaSetupError::BadRelease);
	// A schema this app does not know; keys it does not know are left alone.
	CHECK(with([](json &m) { m["schema"] = 2; }) == NovaSetupError::AppTooOld);
	CHECK(with([](json &m) { m["schema"] = "1"; }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["later"] = json { { "a", 1 } }; }) == NovaSetupError::None);
	// Not a manifest, or not this release's.
	CHECK(with([](json &m) { m = json::array(); }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["name"] = "nova-sdk"; }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["tag"] = "v0.1.0-dev.2"; }) == NovaSetupError::BadRelease);
	CHECK(with([](json &m) { m["version"] = "0.2.0"; }) == NovaSetupError::BadRelease);
	// Longer than any manifest.
	CHECK(with([](json &m) { m["later"] = std::string(64 * 1024, 'x'); }) == NovaSetupError::BadRelease);
}

ORBISLINK_TEST(no_release_no_internet_and_the_rate_limit_are_told_apart)
{
	std::string elf;
	Setup none;
	none.github.releases.clear();
	CHECK(none.newest(&elf) == NovaSetupError::NotPublished);
	none.github.listStatus = 404;
	CHECK(none.newest(&elf) == NovaSetupError::NotPublished);
	none.github.listStatus = 429;
	CHECK(none.newest(&elf) == NovaSetupError::RateLimited);
	none.github.listStatus = 503;
	CHECK(none.newest(&elf) == NovaSetupError::Download);
	none.github.listStatus = 200;
	none.github.releases = "a page";
	CHECK(none.newest(&elf) == NovaSetupError::Download);
	none.github.offline = true;
	CHECK(connectNova(none.target, "", true, none.deps()).error == NovaSetupError::Unreachable);
}

// Against GitHub itself, so not in a normal run: ORBISLINK_LIVE_NOVA=1 test_nova_setup.
ORBISLINK_TEST(nova_hens_real_release_passes_the_same_checks)
{
	if(!std::getenv("ORBISLINK_LIVE_NOVA"))
	{
		std::printf("  not run: ORBISLINK_LIVE_NOVA is not set\n");
		return;
	}
	for(const std::string console : { "ps4", "ps5" })
	{
		Setup setup;
		NovaReleaseDeps deps = setup.deps().release;
		deps.download = [](const std::string &url, size_t most) { return novaDownload(url, most); };
		deps.agreedTag.clear();
		std::string elf;
		const NovaSetupResult asked = newestNovaElf(console, deps, &elf);
		CHECK(asked.error == NovaSetupError::NotAgreed && elf.empty());
		deps.agreedTag = asked.release.tag;
		CHECK_EQ(newestNovaElf(console, deps, &elf).detail, std::string());
		std::printf("  %s %s: %zu bytes, SHA-256 %s\n", console.c_str(), deps.agreedTag.c_str(), elf.size(), sha256Hex(elf).c_str());
		deps.pins = setup.pins;
		std::string kept;
		CHECK(keptNovaElf(console, deps, &kept).ok() && kept == elf);
		// That tag, first seen with another file.
		deps.pins["nova-hen-" + console][deps.agreedTag] = std::string(64, 'a');
		elf.clear();
		CHECK(newestNovaElf(console, deps, &elf).error == NovaSetupError::ReleaseChanged && elf.empty());
	}
}

ORBISLINK_TEST(with_no_internet_connect_uses_the_last_good_file_and_says_so)
{
	Setup setup;
	std::string elf;
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	setup.github.offline = true;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK(result.kept);
	CHECK_EQ(result.release.tag, std::string("v0.1.0-dev.1"));
	CHECK(loader.received() == kElf);
	CHECK(setup.paired());
	// None for the other type of console.
	setup.target.console = "ps4";
	CHECK(setup.newest(&elf) == NovaSetupError::Unreachable);
	CHECK(!novaElfKept("ps4", setup.kept));
}

ORBISLINK_TEST(the_kept_file_is_checked_again_and_replaced_whole)
{
	Setup setup;
	std::string elf;
	const auto fileOf = [&setup](const std::string &bytes) {
		return setup.kept + "/nova-hen-ps5-" + sha256Hex(bytes) + ".elf";
	};
	const auto write = [](const std::string &path, const std::string &bytes) {
		std::ofstream(path, std::ios::binary) << bytes;
	};
	CHECK(keptNovaElf("ps5", setup.deps().release, &elf).error == NovaSetupError::NoKeptFile);
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	// A crash while the next one was being written: the new file is there (or
	// half of it), the note beside it still names the old one.
	write(fileOf(kPs5 + "2"), kPs5);
	CHECK(keptNovaElf("ps5", setup.deps().release, &elf).ok());
	CHECK_EQ(elf, kPs5);
	// The next one, whole: the old one goes.
	setup.agreed = setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	const NovaSetupResult second = keptNovaElf("ps5", setup.deps().release, &elf);
	CHECK(second.ok() && second.kept);
	CHECK_EQ(elf, kPs5 + "2");
	CHECK_EQ(second.release.tag, std::string("v0.1.0-dev.2"));
	CHECK(!std::filesystem::exists(fileOf(kPs5)));
	// Never the other console's, even under its name.
	std::filesystem::copy_file(setup.kept + "/nova-hen-ps5.json", setup.kept + "/nova-hen-ps4.json");
	CHECK(keptNovaElf("ps4", setup.deps().release, &elf).error == NovaSetupError::NoKeptFile);
	// One byte changed, same size: refused, and forgotten.
	write(fileOf(kPs5 + "2"), kPs5 + "3");
	elf.clear();
	CHECK(novaElfKept("ps5", setup.kept));
	CHECK(keptNovaElf("ps5", setup.deps().release, &elf).error == NovaSetupError::NoKeptFile);
	CHECK(elf.empty());
	CHECK(!novaElfKept("ps5", setup.kept));
	// Another file and its note, both rewritten: not the hash pinned for that release.
	const auto note = [](const std::string &protocol, const std::string &bytes, const std::string &tag = "v0.1.0-dev.2") {
		return nlohmann::json { { "name", "nova-hen-ps5" }, { "tag", tag }, { "version", "0.1.0-dev.2" },
			{ "protocol", protocol }, { "size", bytes.size() }, { "sha256", sha256Hex(bytes) } }.dump();
	};
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	write(fileOf(kPs5 + "3"), kPs5 + "3");
	write(setup.kept + "/nova-hen-ps5.json", note("1.0", kPs5 + "3"));
	CHECK(keptNovaElf("ps5", setup.deps().release, &elf).error == NovaSetupError::NoKeptFile);
	CHECK(!novaElfKept("ps5", setup.kept));
	// The right file under a tag this PC never downloaded.
	for(const std::string tag : { "v0.1.0-dev.7", "v0.1.0-dev.2\n2026-12-23 [INFO] forged", "" })
	{
		CHECK(setup.newest(&elf) == NovaSetupError::None);
		write(setup.kept + "/nova-hen-ps5.json", note("1.0", kPs5 + "2", tag));
		CHECK(keptNovaElf("ps5", setup.deps().release, &elf).error == NovaSetupError::NoKeptFile);
	}
	// Kept by a version of the app that spoke another protocol: not used.
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	write(setup.kept + "/nova-hen-ps5.json", note("2.0", kPs5 + "2"));
	CHECK(!novaElfKept("ps5", setup.kept));
}

ORBISLINK_TEST(cancelling_stops_it_until_the_console_is_touched)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	std::atomic<bool> cancel { false };
	NovaSetupDeps deps = setup.deps();
	deps.cancel = &cancel;
	// While the ELF comes, which still arrives whole.
	deps.release.download = [&](const std::string &url, size_t maxBytes) {
		cancel = url.compare(url.size() - 4, 4, ".elf") == 0;
		return setup.github.answer(url, maxBytes);
	};
	CHECK(connectNova(setup.target, "", true, deps).error == NovaSetupError::Cancelled);
	CHECK_EQ(setup.github.elvesAsked(), 1);
	// With a file of this PC, while it looks at what runs there.
	LocalFile elf(kElf);
	CHECK(connectNova(setup.target, elf.path, true, deps).error == NovaSetupError::Cancelled);
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
	CHECK(!setup.paired());

	// Too late once the console is being changed: it goes on to its end.
	cancel = false;
	deps.stage = [&cancel](NovaSetupStage stage) { cancel = cancel || stage == NovaSetupStage::EnablingLan; };
	CHECK_EQ(connectNova(setup.target, elf.path, true, deps).detail, std::string());
	CHECK(cancel && setup.paired());
	CHECK_EQ(loader.connections(), 1);

	// Reconnect likewise: nothing is sent.
	loader.restart();
	CHECK(reconnectNova(setup.target, deps).error == NovaSetupError::Cancelled);
	CHECK_EQ(loader.connections(), 1);
}

ORBISLINK_TEST(a_config_that_cannot_be_merged_is_left_alone)
{
	Setup setup;
	setup.console.files[kNovaConfigPath] = "{ not json";
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK(connectNova(setup.target, "", true, setup.deps()).error == NovaSetupError::ConfigRefused);
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(no_ftp_means_the_jailbreak_is_not_active)
{
	Setup setup;
	setup.console.answering = false;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::JailbreakInactive);
}

ORBISLINK_TEST(a_closed_loader_port_is_reported_as_such)
{
	Setup setup;
	setup.target.loaderPort = closedPort();
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::PortClosed);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_loader_that_does_not_start_nova_is_the_wrong_loader)
{
	Setup setup;
	setup.target.bridgeWaitMs = 1500;
	FakeLoader loader(setup.target.bridgePort, false);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::WrongLoader);
	CHECK(loader.received() == kElf);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_code_on_the_screen_is_not_waited_for_on_the_loaders_connection)
{
	Setup setup;
	setup.target.codeWaitMs = 60000;
	FakeLoader loader(setup.target.bridgePort, true, NOVA_SDK_FIXTURES, true);
	setup.target.loaderPort = loader.port;
	const auto start = std::chrono::steady_clock::now();
	CHECK(connectNova(setup.target, "", true, setup.deps()).error == NovaSetupError::NoCode);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_bridge_that_already_runs_is_not_sent_a_second_one)
{
	// This PC is not paired with it: that is done by the code on the
	// console's screen, and nothing is downloaded or sent.
	Setup setup;
	nova::mock::MockBridge running(bridgeConfig());
	CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
	FakeLoader loader(freePort(), true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::StartedElsewhere);
	CHECK(setup.github.asked.empty());
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(an_older_bridge_than_the_release_is_an_old_elf)
{
	Setup setup;
	setup.agreed = setup.github.publish("0.2.0", 1, kPs4, kPs5); // the mock says 0.1.0
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK(connectNova(setup.target, "", true, setup.deps()).error == NovaSetupError::OldElf);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_release_whose_bridge_announces_itself_connects_and_pairs)
{
	Setup setup;
	setup.agreed = setup.github.publish("0.1.0", 3, kPs4, kPs5);
	// NOVA v0.1.0-dev.3's hello: bridge_version as in dev.1 and dev.2, and bridge_release.
	const std::string fixtures = setup.credentials + ".fixtures";
	std::filesystem::copy(NOVA_SDK_FIXTURES, fixtures);
	std::ifstream in(fixtures + "/system.json");
	nlohmann::json system = nlohmann::json::parse(in);
	system["bridge_version"] = "0.1.0";
	system["bridge_release"] = "0.1.0-dev.3";
	std::ofstream(fixtures + "/system.json") << system.dump();
	{
		FakeLoader loader(setup.target.bridgePort, true, fixtures);
		setup.target.loaderPort = loader.port;
		const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
		CHECK_EQ(result.detail, std::string());
		CHECK_EQ(result.bridgeVersion, std::string("0.1.0"));
		CHECK_EQ(result.release.tag, std::string("v0.1.0-dev.3"));
		CHECK(setup.paired());
		const NovaHello hello = probeNovaBridge("127.0.0.1", setup.target.bridgePort, 1500);
		CHECK(hello.found);
		CHECK(checkNovaRelease(hello.bridgeRelease, result.release.tag).order == NovaReleaseOrder::Same);
	}
	std::filesystem::remove_all(fixtures);
}

ORBISLINK_TEST(reconnect_after_a_restart_sends_the_elf_and_logs_in_without_a_new_code)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	const std::string pairing = NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId;
	const int writes = setup.console.writes;
	loader.restart();
	// With no internet: the file kept on this PC, and GitHub is not asked.
	setup.github.offline = true;
	setup.github.asked.clear();
	const NovaSetupResult result = reconnectNova(setup.target, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK_EQ(result.release.tag, std::string("v0.1.0-dev.1"));
	CHECK(setup.github.asked.empty());
	CHECK_EQ(loader.connections(), 2);
	CHECK(loader.received() == kElf);
	CHECK_EQ(setup.console.writes, writes); // LAN was already on
	// The same device as before: no new pairing.
	CHECK_EQ(NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId, pairing);

	// Damaged since: nothing is sent.
	loader.restart();
	std::ofstream(setup.kept + "/nova-hen-ps5-" + sha256Hex(kPs5) + ".elf", std::ios::binary) << "half";
	CHECK(reconnectNova(setup.target, setup.deps()).error == NovaSetupError::NoKeptFile);
	CHECK_EQ(loader.connections(), 2);

	// Connect NOVA after a restart does the same, through the saved pairing.
	setup.github.offline = false;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	CHECK_EQ(loader.connections(), 3);
	CHECK_EQ(NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId, pairing);
}

ORBISLINK_TEST(pairing_again_for_the_notices_loads_nova_and_never_drops_the_old_pairing_first)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK(connectNova(setup.target, "", true, setup.deps()).ok());
	const auto stored = [&setup]() { return NovaCredentialStore(setup.credentials).all(); };
	const std::string first = stored().at(0).deviceId;
	const auto has = [&](const char *scope) {
		const std::vector<std::string> scopes = stored().at(0).grantedScopes;
		return std::count(scopes.begin(), scopes.end(), scope) > 0;
	};
	CHECK(!has("NOTIFY_CONSOLE"));

	// NOVA still runs: it cannot give a code, and nothing is sent.
	setup.target.notices = true;
	const int before = loader.connections();
	CHECK(connectNova(setup.target, "", true, setup.deps()).error == NovaSetupError::StillRunning);
	CHECK_EQ(loader.connections(), before);

	// Loaded again, but the code never comes (it is given for another name).
	loader.restart();
	NovaSetupTarget noCode = setup.target;
	noCode.clientName = "Orbis\x01Link";
	noCode.codeWaitMs = 300;
	CHECK(connectNova(noCode, "", true, setup.deps()).error == NovaSetupError::NoCode);
	CHECK_EQ(stored().size(), size_t(1));
	CHECK(stored().at(0).deviceId == first);
	setup.target.notices = false;
	CHECK(connectNova(setup.target, "", true, setup.deps()).ok()); // the old pairing logs in

	loader.restart();
	setup.target.notices = true;
	CHECK(connectNova(setup.target, "", true, setup.deps()).ok());
	CHECK_EQ(stored().size(), size_t(1));
	CHECK(stored().at(0).deviceId != first);
	CHECK(has("NOTIFY_CONSOLE") && has("READ_TELEMETRY") && has("MANAGE_JOBS"));
}

ORBISLINK_TEST(reconnect_without_a_pairing_says_so)
{
	Setup setup;
	CHECK(reconnectNova(setup.target, setup.deps()).error == NovaSetupError::Pairing);
	CHECK(setup.github.asked.empty());
}

ORBISLINK_TEST(remove_nova_needs_confirmation_then_forgets_everything)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	setup.console.files[kNovaDevicesPath] = "{\"devices\":[]}";

	CHECK(removeNova(setup.target, false, setup.deps()).error == NovaSetupError::NotConfirmed);
	CHECK(setup.console.files.count(kNovaDevicesPath) == 1);
	CHECK(setup.paired());

	CHECK_EQ(removeNova(setup.target, true, setup.deps()).detail, std::string());
	CHECK(setup.console.files.count(kNovaDevicesPath) == 0);
	CHECK(configOf(setup.console)["bridge"]["lan_enabled"] == false);
	CHECK(nlohmann::json::parse(setup.console.files[kNovaConfigBackupPath])["bridge"]["lan_enabled"] == true);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(merging_the_lan_setting)
{
	std::string merged, why;
	CHECK(mergeNovaLanSetting("", true, &merged, &why));
	CHECK(nlohmann::json::parse(merged) == nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":true}})"));
	CHECK(mergeNovaLanSetting("  \n", false, &merged, &why));
	CHECK(!mergeNovaLanSetting("[1]", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"port\":7710,\"lan\":false}", true, &merged, &why)); // schema 1
	CHECK(!mergeNovaLanSetting("{\"schema_version\":3}", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"schema_version\":2,\"bridge\":true}", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"schema_version\":2,\"error_code\":0x10}", true, &merged, &why)); // not JSON
	CHECK(mergeNovaLanSetting("{\"schema_version\":2,\"telemetry\":{\"poll_interval_ms\":500}}", true, &merged, &why));
	CHECK(nlohmann::json::parse(merged)["telemetry"]["poll_interval_ms"] == 500);
}

ORBISLINK_TEST(reading_the_pairing_code_and_versions)
{
	CHECK_EQ(novaPairingCodeFrom("NOVA pairing code for 'OrbisLink': 123456", "OrbisLink"), std::string("123456"));
	CHECK_EQ(novaPairingCodeFrom("[nova] NOVA pairing code for 'OrbisLink': 123456\r", "OrbisLink"),
		std::string("123456"));
	CHECK_EQ(novaPairingCodeFrom("NOVA pairing code for 'Phone': 123456", "OrbisLink"), std::string());
	CHECK_EQ(novaPairingCodeFrom("NOVA pairing code for 'OrbisLink': 12345", "OrbisLink"), std::string());
	CHECK_EQ(novaPairingCodeFrom("NOVA pairing code for 'OrbisLink': 12345a", "OrbisLink"), std::string());
	CHECK_EQ(compareNovaVersions("0.1.0-mock", "0.1.0"), 0);
	CHECK_EQ(compareNovaVersions("0.1.9", "0.1.10"), -1);
	CHECK_EQ(compareNovaVersions("1.0", "0.9.9"), 1);
	CHECK_EQ(compareNovaVersions("0.1", "0.1.0"), 0);
}

TEST_MAIN()
