// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (nova/nova_setup.h) against NOVA-SDK's mock Bridge, a fake ELF
// loader that starts it once the ELF is in and hands the pairing code back
// on the loader connection (as NOVA-HEN prints it), and the console's files
// in memory, with NOVA-HEN's releases from a made-up GitHub (nova_github.h).
// No console and no network: the mock Bridge is fixtures, the ELFs made-up bytes.

#include "orbislink/common/installation.h"
#include "orbislink/nova/nova_link.h"
#include "orbislink/nova/nova_panel.h"
#include "orbislink/nova/nova_setup.h"
#include "fake_http_server.h"
#include "fake_ftp_server.h"
#include "nova_github.h"
#include "orbislink/providers/nova_probe.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>
#include <nlohmann/json.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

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

// The ports handed out for a Bridge that starts later: free now, so the system may give one again to what listens next.
std::set<uint16_t> &promised()
{
	static std::set<uint16_t> ports;
	return ports;
}

uint16_t freePort()
{
	return *promised().insert(closedPort()).first;
}

// A listener on 127.0.0.1 at `port`, or at one that is nobody's with 0; -1 when it cannot be.
int listenAt(uint16_t *port, int backlog = 4)
{
	const int sock = ::socket(AF_INET, SOCK_STREAM, 0);
	int yes = 1;
	::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	sockaddr_in addr {};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(*port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
	socklen_t length = sizeof(addr);
	if(::bind(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 || ::listen(sock, backlog) != 0
		|| ::getsockname(sock, reinterpret_cast<sockaddr *>(&addr), &length) != 0)
	{
		::close(sock);
		return -1;
	}
	int listening = sock;
	if(*port == 0 && promised().count(ntohs(addr.sin_port)))
	{
		listening = listenAt(port, backlog); // with this one still taken
		::close(sock);
	}
	else
		*port = ntohs(addr.sin_port);
	return listening;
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
		listener_ = listenAt(&port);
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
	// Set before anything is sent: what the NOVA sent prints as it ends, with no Bridge of its own; and what comes before it does
	// anything.
	std::string says;
	std::function<void()> onLoad;

private:
	void serve()
	{
		while(!stop_)
		{
			const int client = ::accept(listener_, nullptr, nullptr);
			if(client < 0)
				return;
			{
				std::lock_guard<std::mutex> lock(mutex_);
				client_ = client;
			}
			char buffer[256];
			bool started = false, first = true;
			for(;;)
			{
				const ssize_t n = ::recv(client, buffer, sizeof(buffer), 0);
				if(n <= 0)
					break;
				std::lock_guard<std::mutex> lock(mutex_);
				if(std::exchange(first, false)) // one that only looks whether it is there sends nothing
				{
					++connections_;
					received_.clear();
				}
				received_.insert(received_.end(), buffer, buffer + n);
				if(started || received_.size() < kElf.size())
					continue;
				started = true;
				if(onLoad)
					onLoad();
				if(says.empty() && startsNova_)
					bridge_->listen("127.0.0.1", bridgePort_);
				else if(!says.empty())
				{
					::send(client, says.data(), says.size(), MSG_NOSIGNAL);
					break; // it ends at once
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
	int refusals = 0; // so many of the next writes of config.json are refused
	std::function<void()> afterConfig; // once, right after one that is not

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
		io.write = [this](const std::string &path, const std::string &text, const std::string *was, std::string *why) {
			if(!answering)
				return *why = "connection refused", false;
			const bool config = path == kNovaConfigPath;
			if(config && refusals > 0)
				return --refusals, *why = "not now", false;
			if(was && *was != (files.count(path) ? files[path] : std::string()))
				return *why = "changed", false;
			files[path] = text;
			++writes;
			if(config && afterConfig)
				std::exchange(afterConfig, nullptr)();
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
	std::map<std::string, std::map<std::string, std::string>> pins;
	NovaSetupTarget target;

	Setup()
	{
		credentials = (std::filesystem::temp_directory_path()
			/ ("orbislink-nova-setup-" + std::to_string(::getpid()) + "-" + std::to_string(counter()++) + ".json"))
			.string();
		kept = credentials + ".kept";
		github.publish("0.1.0", 1, kPs4, kPs5);
		target.host = "127.0.0.1";
		target.console = "ps5";
		target.consoleId = "host-id-for-tests";
		target.bridgePort = freePort();
		target.helloWaitMs = 1000;
		target.bridgeWaitMs = 4000;
		target.codeWaitMs = 4000;
	}
	~Setup()
	{
		std::remove(credentials.c_str());
		std::filesystem::remove_all(kept);
	}

	static std::atomic<int> &counter()
	{
		static std::atomic<int> n{0};
		return n;
	}

	NovaSetupDeps deps()
	{
		NovaSetupDeps deps;
		deps.files = console.io();
		deps.settleMs = 10;
		deps.release.download = [this](const std::string &url, size_t maxBytes) { return github.answer(url, maxBytes); };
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
	// The second way, always there: no console type needed.
	LocalFile elf(kElf);
	Setup setup;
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

ORBISLINK_TEST(nothing_happens_before_the_yes)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", false, setup.deps());
	CHECK(result.error == NovaSetupError::NotAgreed);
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
	CHECK(lookForNova(setup.target, setup.deps()).ok());

	// The newest one goes the next time, and a PS4 gets its own file.
	loader.restart();
	setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).release.tag, std::string("v0.1.0-dev.2"));
	Setup ps4;
	ps4.target.console = "ps4";
	FakeLoader other(ps4.target.bridgePort, true);
	ps4.target.loaderPort = other.port;
	CHECK_EQ(connectNova(ps4.target, "", true, ps4.deps()).detail, std::string());
	CHECK(other.received() == std::vector<uint8_t>(kPs4.begin(), kPs4.end()) && ps4.paired());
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
		setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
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
		FakeLoader loader(unknown.target.bridgePort, true);
		unknown.target.loaderPort = loader.port;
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
		s.github.publish("0.1.0", 1, "MZ, not an ELF", "MZ, not an ELF");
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
	CHECK(setup.newest(&elf) == NovaSetupError::ReleaseChanged);
	CHECK(setup.newest(&elf) == NovaSetupError::ReleaseChanged);
	CHECK_EQ(setup.github.elvesAsked(), 2);
	CHECK_EQ(setup.pins["nova-hen-ps5"]["v0.1.0-dev.1"], sha256Hex(kPs5));
	// Per console: the PS4's file of that tag has its own.
	setup.target.console = "ps4";
	CHECK(setup.newest(&elf) == NovaSetupError::None);
	CHECK_EQ(setup.pins["nova-hen-ps4"]["v0.1.0-dev.1"], sha256Hex(kPs4));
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
	CHECK(with([](json &m) { m["files"]["toolbox-ps5"] = json { { "name", "toolbox-ps5.elf" }, { "size", 4 } }; }) == NovaSetupError::None);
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
	FakeLoader loader(none.target.bridgePort, true);
	none.target.loaderPort = loader.port;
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
		std::string elf;
		const NovaSetupResult newest = newestNovaElf(console, deps, &elf);
		CHECK_EQ(newest.detail, std::string());
		const std::string tag = newest.release.tag;
		std::printf("  %s %s: %zu bytes, SHA-256 %s\n", console.c_str(), tag.c_str(), elf.size(), sha256Hex(elf).c_str());
		deps.pins = setup.pins;
		std::string kept;
		CHECK(keptNovaElf(console, deps, &kept).ok() && kept == elf);
		// That tag, first seen with another file.
		deps.pins["nova-hen-" + console][tag] = std::string(64, 'a');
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
	setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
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
	std::atomic<bool> cancel { true };
	NovaSetupDeps deps = setup.deps();
	deps.cancel = &cancel;
	CHECK(connectNova(setup.target, "", true, deps).error == NovaSetupError::Cancelled); // while it looks what runs there
	CHECK(setup.github.asked.empty());
	cancel = false;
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
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::JailbreakInactive);
}

ORBISLINK_TEST(with_no_loader_it_stops_before_the_download)
{
	for(const char *type : { "ps4", "ps5" })
	{
		Setup setup;
		setup.target.console = type;
		setup.target.loaderPort = closedPort();
		const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
		CHECK(result.error == NovaSetupError::PortClosed);
		CHECK(setup.github.asked.empty());
		CHECK_EQ(setup.console.writes, 0);
		CHECK(!setup.paired());
	}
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
	CHECK_EQ(result.bridgeVersion, std::string("0.1.0-mock")); // to be said
	CHECK(setup.github.asked.empty());
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(a_nova_another_app_loads_meanwhile_is_not_sent_a_second_one)
{
	for(const bool duringDownload : { true, false })
	{
		Setup setup;
		nova::mock::MockBridge other(bridgeConfig());
		bool loaded = false;
		const auto load = [&]() { loaded = other.listen("127.0.0.1", setup.target.bridgePort).ok(); };
		FakeLoader loader(freePort(), true);
		setup.target.loaderPort = loader.port;
		NovaSetupDeps deps = setup.deps();
		if(duringDownload)
			deps.release.download = [&](const std::string &url, size_t maxBytes) {
				if(url.compare(url.size() - 4, 4, ".elf") == 0)
					load();
				return setup.github.answer(url, maxBytes);
			};
		else
			setup.console.afterConfig = load;
		CHECK(connectNova(setup.target, "", true, deps).error == NovaSetupError::StartedElsewhere);
		CHECK(loaded);
		CHECK_EQ(loader.connections(), 0);
		if(duringDownload)
			CHECK_EQ(setup.console.writes, 0);
	}
}

// Something on NOVA's port that takes the connection and is no NOVA this app knows: nothing is asked of GitHub nor sent,
// whenever it comes. Looking again sends nothing either.
ORBISLINK_TEST(what_cannot_be_told_to_be_nova_stops_it)
{
	for(const bool duringDownload : { false, true })
	{
		Setup setup;
		FakeLoader loader(freePort(), true);
		setup.target.loaderPort = loader.port;
		CHECK(lookForNova(setup.target, setup.deps()).error == NovaSetupError::NotRunning);
		int silent = -1; // takes the connection and never says hello
		const auto come = [&]() {
			if(silent >= 0)
				return;
			silent = listenAt(&setup.target.bridgePort, 16);
			CHECK(silent >= 0);
		};
		NovaSetupDeps deps = setup.deps();
		if(duringDownload)
			deps.release.download = [&](const std::string &url, size_t maxBytes) {
				come();
				return setup.github.answer(url, maxBytes);
			};
		else
			come();
		CHECK(connectNova(setup.target, "", true, deps).error == NovaSetupError::Unclear);
		CHECK(lookForNova(setup.target, setup.deps()).error == NovaSetupError::Unclear);
		CHECK_EQ(setup.github.asked.empty(), !duringDownload);
		CHECK_EQ(setup.console.writes, 0);
		CHECK_EQ(loader.connections(), 0);
		::close(silent);
	}
}

// A NOVA that runs and takes its time the first time is asked once more.
ORBISLINK_TEST(a_nova_that_is_slow_once_is_found)
{
	Setup setup;
	FakeLoader loader(freePort(), true);
	setup.target.loaderPort = loader.port;
	nova::mock::MockBridge running(bridgeConfig());
	const int slow = listenAt(&setup.target.bridgePort);
	int held = -1;
	std::thread first([&]() {
		held = ::accept(slow, nullptr, nullptr); // and never says hello
		::close(slow);
		CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
	});
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	first.join();
	::close(held);
	CHECK(result.error == NovaSetupError::StartedElsewhere);
	CHECK_EQ(loader.connections(), 0);
}

// Taken once and then dropped: something is there, with its queue full (of the first look, as nobody accepts it).
ORBISLINK_TEST(a_port_taken_once_is_not_one_that_drops)
{
	Setup setup;
	FakeLoader loader(freePort(), true);
	setup.target.loaderPort = loader.port;
	const int full = listenAt(&setup.target.bridgePort, 0);
	CHECK(lookForNova(setup.target, setup.deps()).error == NovaSetupError::Unclear);
	CHECK(!probeNovaBridge("127.0.0.1", setup.target.bridgePort, 300).taken);
	::close(full);
}

// A console that drops what comes to closed ports: never taken and never refused, and its loader answers, so NOVA is sent.
// Should one run all the same, the new one says so. With no loader either, it is the console or its jailbreak that is off.
// A full queue that nobody accepts from drops every connection, and stays full until it is closed.
ORBISLINK_TEST(a_port_that_drops_is_one_with_no_nova_when_the_loader_answers)
{
	const struct
	{
		bool loads;
		const char *says;
		NovaSetupError look, sent;
	} cases[] = {
		{ true, "", NovaSetupError::NotRunning, NovaSetupError::None },
		{ true, "NOVA: runtime failed: NOVA is already running with this data directory; end it first\n",
			NovaSetupError::NotRunning, NovaSetupError::AnotherRuns },
		{ false, "", NovaSetupError::PortClosed, NovaSetupError::PortClosed },
	};
	for(const auto &one : cases)
	{
		Setup setup;
		setup.target.bridgeWaitMs = 2000;
		const int full = listenAt(&setup.target.bridgePort, 0);
		FakeLoader loader(setup.target.bridgePort, true);
		loader.says = one.says;
		setup.target.loaderPort = one.loads ? loader.port : freePort();
		sockaddr_in addr {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(setup.target.bridgePort);
		inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		int held[3];
		for(int &client : held)
		{
			client = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
			::connect(client, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		const NovaHello dropped = probeNovaBridge("127.0.0.1", setup.target.bridgePort, 300);
		CHECK(!dropped.taken && !dropped.refused);
		CHECK(lookForNova(setup.target, setup.deps()).error == one.look);
		NovaSetupDeps deps = setup.deps();
		deps.stage = [&](NovaSetupStage stage) {
			if(stage != NovaSetupStage::Sending)
				return;
			for(const int client : held)
				::close(client);
			::close(full); // the new NOVA listens there, if it can
		};
		CHECK(connectNova(setup.target, "", true, deps).error == one.sent);
		CHECK_EQ(loader.connections(), one.loads ? 1 : 0);
		CHECK_EQ(setup.github.asked.empty(), !one.loads);
		if(one.loads)
			continue;
		for(const int client : held)
			::close(client);
		::close(full);
	}
}

// Part of it went out: that is not "nothing answers, nothing was sent".
ORBISLINK_TEST(a_connection_that_drops_while_sending_says_so)
{
	Setup setup;
	const std::string big = kPs5 + std::string(40u << 20, 'x'); // more than the sockets hold by themselves
	setup.github.publish("0.1.0", 2, big, big);
	setup.target.loaderPort = 0;
	const int loader = listenAt(&setup.target.loaderPort);
	std::atomic<bool> took { false };
	std::thread console([&]() {
		for(int i = 0; i < 2; ++i) // the one that only looks, and the one that sends
		{
			const int client = ::accept(loader, nullptr, nullptr);
			char byte;
			took = ::recv(client, &byte, 1, 0) == 1;
			::close(client);
		}
	});
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	console.join();
	::close(loader);
	CHECK(result.error == NovaSetupError::SendDropped);
	CHECK(took);
}

// Said only once the pairing began: the Bridge that answered was the other one's, whether it gives a code, which is not for
// the loader's connection, or refuses.
ORBISLINK_TEST(a_second_nova_that_says_so_only_at_the_pairing_is_told_apart_too)
{
	for(const bool refuses : { false, true })
	{
		Setup setup;
		nova::mock::MockBridge other(bridgeConfig());
		std::atomic<bool> pairing { false };
		FakeLoader loader(freePort(), true);
		loader.says = "NOVA: runtime failed: NOVA is already running with this data directory; end it first\n";
		loader.onLoad = [&]() {
			CHECK(other.listen("127.0.0.1", setup.target.bridgePort).ok());
			for(int i = 0; i < 500 && !pairing; ++i)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
		};
		setup.target.loaderPort = loader.port;
		NovaLink tv;
		NovaSetupDeps deps = setup.deps();
		deps.stage = [&](NovaSetupStage stage) {
			if(stage != NovaSetupStage::Pairing)
				return;
			if(refuses)
				CHECK(tv.beginPairing("127.0.0.1", setup.target.bridgePort, "OrbisLink TV").ok);
			pairing = true;
			std::this_thread::sleep_for(std::chrono::milliseconds(300)); // for its words to arrive
		};
		CHECK(connectNova(setup.target, "", true, deps).error == NovaSetupError::StartedElsewhere);
		CHECK(pairing);
		CHECK_EQ(loader.connections(), 1);
	}
}

// Both of NOVA-HEN's own words for it. One that answers is used; one that does not is said to be there, not "did not start".
ORBISLINK_TEST(a_second_nova_that_says_one_runs_is_not_one_that_did_not_start)
{
	for(const char *says : { "NOVA: runtime failed: NOVA is already running with this data directory; end it first\n",
			"NOVA: bridge failed: cannot listen on 0.0.0.0:7710: Address already in use\n" })
		for(const bool answers : { true, false })
		{
			Setup setup;
			setup.target.bridgeWaitMs = 1500;
			nova::mock::MockBridge other(bridgeConfig());
			FakeLoader loader(freePort(), true);
			loader.says = says;
			if(answers)
				loader.onLoad = [&]() { CHECK(other.listen("127.0.0.1", setup.target.bridgePort).ok()); };
			setup.target.loaderPort = loader.port;
			const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
			CHECK(result.error == (answers ? NovaSetupError::StartedElsewhere : NovaSetupError::AnotherRuns));
			CHECK_EQ(result.bridgeVersion, std::string(answers ? "0.1.0-mock" : ""));
			CHECK_EQ(loader.connections(), 1);
			CHECK(!setup.paired());
		}
}

// The address went to another console at any moment: nothing of NOVA reaches that one.
ORBISLINK_TEST(a_console_that_changed_meanwhile_gets_nothing)
{
	for(const int looks : { 0, 1, 2, 3 }) // the first time, after the download, after the settings, as it is sent
	{
		Setup setup;
		FakeLoader loader(setup.target.bridgePort, true);
		setup.target.loaderPort = loader.port;
		int asked = 0;
		setup.target.mayChange = [&](std::string *why) { return asked++ < looks || (why && (*why = "another console", false)); };
		const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
		CHECK(result.error == NovaSetupError::AnotherConsole);
		CHECK_EQ(result.detail, std::string("another console"));
		CHECK_EQ(loader.connections(), 0);
		CHECK_EQ(setup.github.asked.empty(), looks == 0);
		CHECK_EQ(setup.console.writes, looks >= 2 ? 1 : 0);
	}
}

// The same for Reconnect: what was chosen is written over FTP first, and that takes its time.
ORBISLINK_TEST(reconnect_does_not_send_a_second_nova_when_one_came_during_its_write)
{
	Setup setup;
	FakeLoader first(setup.target.bridgePort, true);
	setup.target.loaderPort = first.port;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	first.restart();
	nova::mock::MockBridge other(bridgeConfig());
	bool loaded = false;
	setup.target.functions.diskSpace = true;
	setup.console.afterConfig = [&]() { loaded = other.listen("127.0.0.1", setup.target.bridgePort).ok(); };
	const int sent = first.connections();
	CHECK(!reconnectNova(setup.target, setup.deps()).ok()); // another app's: it does not know this PC
	CHECK(loaded);
	CHECK_EQ(first.connections(), sent);
}

ORBISLINK_TEST(a_nova_busy_pairing_another_app_gives_no_code_and_has_not_refused_this_pc)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	NovaLink tv;
	NovaSetupDeps deps = setup.deps();
	deps.stage = [&](NovaSetupStage stage) {
		if(stage == NovaSetupStage::Pairing)
			CHECK(tv.beginPairing("127.0.0.1", setup.target.bridgePort, "OrbisLink TV").ok);
	};
	const NovaSetupResult result = connectNova(setup.target, "", true, deps);
	CHECK(result.detail.find("CONFLICT") != std::string::npos);
	CHECK(result.error == NovaSetupError::NoCode); // not Pairing, whose advice removes every app's pairing
}

ORBISLINK_TEST(an_older_bridge_than_the_release_is_an_old_elf)
{
	Setup setup;
	setup.github.publish("0.2.0", 1, kPs4, kPs5); // the mock says 0.1.0
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK(connectNova(setup.target, "", true, setup.deps()).error == NovaSetupError::OldElf);
	CHECK(!setup.paired());
}

namespace {

// A NOVA whose hello gives `release`, and `replaceable` when it is not null.
struct Announcing
{
	std::string fixtures;
	Announcing(const Setup &setup, const std::string &release, const nlohmann::json &replaceable)
		: fixtures(setup.credentials + "." + std::to_string(Setup::counter()++) + ".fixtures")
	{
		std::filesystem::copy(NOVA_SDK_FIXTURES, fixtures);
		std::ifstream in(fixtures + "/system.json");
		nlohmann::json system = nlohmann::json::parse(in);
		system["bridge_version"] = "0.1.0";
		if(!release.empty())
			system["bridge_release"] = release;
		if(!replaceable.is_null())
			system["replaceable"] = replaceable;
		std::ofstream(fixtures + "/system.json") << system.dump();
	}
	~Announcing() { std::filesystem::remove_all(fixtures); }
	Announcing(const Announcing &) = delete;
	nova::mock::MockBridgeConfig config() const
	{
		nova::mock::MockBridgeConfig config = bridgeConfig();
		config.fixtures_dir = fixtures;
		return config;
	}
};

} // namespace

// It answers for a second more, which is not yet the new one; then the new one knows the same devices. A PC that is not paired
// reads the new one's code.
ORBISLINK_TEST(a_newer_nova_takes_the_place_of_an_older_one_that_leaves)
{
	for(const bool paired : { true, false })
	{
		Setup setup;
		setup.github.publish("0.1.0", 10, kPs4, kPs5);
		setup.target.bridgeWaitMs = paired ? 500 : 20000; // not the limit that counts here
		const Announcing before(setup, "0.1.0-dev.9", true), after(setup, "0.1.0-dev.10", true);
		FakeLoader loader(setup.target.bridgePort, true, after.fixtures);
		setup.target.loaderPort = loader.port;
		std::string device;
		if(paired)
		{
			setup.target.bridgeWaitMs = 4000;
			CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
			setup.target.bridgeWaitMs = 500;
			device = NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId;
			loader.restart();
		}
		nova::mock::MockBridge older(before.config());
		CHECK(older.listen("127.0.0.1", setup.target.bridgePort).ok());
		loader.onLoad = [&]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(1000));
			older.stop();
		};
		const int sent = loader.connections();
		bool pairs = false;
		NovaSetupDeps deps = setup.deps();
		deps.stage = [&pairs](NovaSetupStage stage) { pairs = pairs || stage == NovaSetupStage::Pairing; };
		const NovaSetupResult result = connectNova(setup.target, "", true, deps);
		CHECK_EQ(result.detail, std::string());
		CHECK(result.ok() && result.replaced && !result.stays);
		CHECK_EQ(result.release.tag, std::string("v0.1.0-dev.10"));
		CHECK_EQ(loader.connections(), sent + 1);
		CHECK_EQ(probeNovaBridge("127.0.0.1", setup.target.bridgePort, 1500).bridgeRelease, std::string("0.1.0-dev.10"));
		CHECK_EQ(pairs, !paired);
		CHECK(setup.paired());
		if(paired)
			CHECK_EQ(NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId, device);
		// Sent again: the same one runs, and is used.
		const size_t asked = setup.github.asked.size();
		const int elves = setup.github.elvesAsked();
		const NovaSetupResult again = connectNova(setup.target, "", true, setup.deps());
		CHECK(again.ok() && !again.replaced);
		CHECK(setup.github.asked.size() > asked);
		CHECK_EQ(setup.github.elvesAsked(), elves);
		CHECK_EQ(loader.connections(), sent + 1);
		// With no internet the one kept on this PC takes its place too.
		loader.restart();
		CHECK(older.listen("127.0.0.1", setup.target.bridgePort).ok());
		setup.github.offline = true;
		const NovaSetupResult kept = connectNova(setup.target, "", true, setup.deps());
		CHECK(kept.ok() && kept.replaced && kept.kept);
		CHECK_EQ(loader.connections(), sent + 2);
	}
}

ORBISLINK_TEST(a_nova_that_is_not_older_or_cannot_leave_is_never_sent_over)
{
	const struct
	{
		const char *runs;
		nlohmann::json replaceable;
		NovaSetupError error;
	} cases[] = {
		{ "0.1.0-dev.10", true, NovaSetupError::StartedElsewhere }, // the same
		{ "0.1.0-dev.11", true, NovaSetupError::StartedElsewhere }, { "0.1.0", true, NovaSetupError::StartedElsewhere },
		{ "0.1.0-local", true, NovaSetupError::StartedElsewhere }, { "", true, NovaSetupError::StartedElsewhere },
		{ "0.1.0-dev.4", nullptr, NovaSetupError::RestartFirst }, { "0.1.0-dev.9", false, NovaSetupError::RestartFirst },
		{ "0.1.0-dev.9", "true", NovaSetupError::RestartFirst }, { "0.1.0-dev.9", 1, NovaSetupError::RestartFirst },
	};
	for(const auto &one : cases)
	{
		Setup setup;
		setup.github.publish("0.1.0", 10, kPs4, kPs5);
		const Announcing says(setup, one.runs, one.replaceable);
		nova::mock::MockBridge running(says.config());
		CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
		FakeLoader loader(freePort(), true);
		setup.target.loaderPort = loader.port;
		const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
		CHECK(result.error == one.error);
		CHECK_EQ(result.stays, one.error == NovaSetupError::RestartFirst);
		CHECK_EQ(setup.github.elvesAsked(), 0);
		CHECK_EQ(setup.console.writes, 0);
		CHECK_EQ(loader.connections(), 0);
	}
}

// What is not known to be newer, what the app has open there, and every way to stop before it is sent: the older one goes on.
ORBISLINK_TEST(an_older_nova_stays_when_the_newer_is_not_to_be_sent)
{
	enum What { File, InUse, InUseLater, Cancel, Offline, NoSettings, OtherConsole, OtherConsoleLater };
	for(const What what : { File, InUse, InUseLater, Cancel, Offline, NoSettings, OtherConsole, OtherConsoleLater })
	{
		Setup setup;
		setup.github.publish("0.1.0", 10, kPs4, kPs5);
		const Announcing says(setup, "0.1.0-dev.9", true);
		nova::mock::MockBridge running(says.config());
		CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
		FakeLoader loader(freePort(), true);
		setup.target.loaderPort = loader.port;
		NovaDeviceCredential saved;
		saved.consoleId = setup.target.consoleId;
		saved.address = setup.target.host;
		saved.deviceId = "device";
		saved.deviceSecret = std::string(64, 'a');
		CHECK(NovaCredentialStore(setup.credentials).save(saved));
		NovaSetupDeps deps = setup.deps();
		std::atomic<bool> cancel { false };
		deps.cancel = &cancel;
		std::string picked;
		int asked = 0;
		if(what == File)
			std::ofstream(picked = setup.credentials + ".elf", std::ios::binary) << kPs5;
		if(what == InUse || what == InUseLater)
			setup.target.inUse = [&asked, what]() { return asked++ >= (what == InUse ? 0 : 2); };
		if(what == Cancel)
			deps.release.download = [&](const std::string &url, size_t maxBytes) {
				cancel = true;
				return setup.github.answer(url, maxBytes);
			};
		setup.github.offline = what == Offline;
		setup.console.answering = what != NoSettings;
		if(what == OtherConsole || what == OtherConsoleLater)
			setup.target.mayChange = [&asked, what](std::string *why) {
				return asked++ < (what == OtherConsole ? 2 : 3) || (why && (*why = "another console", false));
			};
		const NovaSetupResult result = connectNova(setup.target, picked, true, deps);
		CHECK(result.error == (what == File ? NovaSetupError::FileUnknown : what == InUse || what == InUseLater ? NovaSetupError::InUse
				: what == Cancel ? NovaSetupError::Cancelled : what == Offline ? NovaSetupError::Unreachable
				: what == NoSettings ? NovaSetupError::JailbreakInactive : NovaSetupError::AnotherConsole));
		CHECK_EQ(result.stays, what != OtherConsole && what != OtherConsoleLater);
		CHECK_EQ(loader.connections(), 0);
		CHECK_EQ(setup.console.writes, what == InUseLater || what == OtherConsole || what == OtherConsoleLater ? 1 : 0);
		CHECK_EQ(setup.github.asked.empty(), what == File);
		CHECK_EQ(probeNovaBridge("127.0.0.1", setup.target.bridgePort, 1500).bridgeRelease, std::string("0.1.0-dev.9"));
		std::remove(picked.c_str());
	}
}

// The console says that the older one stays, or the new one ended with no word: the older one is used. With nobody answering, the
// console has to restart.
ORBISLINK_TEST(a_newer_nova_that_does_not_take_the_place_says_what_is_left)
{
	const std::string runs = "NOVA: runtime failed: NOVA is already running with this data directory; end it first ";
	const struct
	{
		std::string says;
		bool left;
		NovaSetupError error;
	} cases[] = {
		{ runs + "(it was asked to leave and did not within 5 s)\n", false, NovaSetupError::NotReplaced },
		{ runs + "(it was asked to leave and did not within 17 s)\n", true, NovaSetupError::AnotherRuns },
		{ "nothing of it\n", false, NovaSetupError::NotReplaced }, { "nothing of it\n", true, NovaSetupError::WrongLoader },
	};
	for(const auto &one : cases)
	{
		Setup setup;
		setup.github.publish("0.1.0", 10, kPs4, kPs5);
		const bool told = one.says.find("already") != std::string::npos;
		setup.target.replaceWaitMs = told && !one.left ? 30000 : 2500;
		const Announcing says(setup, "0.1.0-dev.9", true);
		nova::mock::MockBridge running(says.config());
		CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
		FakeLoader loader(freePort(), true);
		loader.says = one.says;
		if(one.left)
			loader.onLoad = [&running]() { running.stop(); };
		setup.target.loaderPort = loader.port;
		const auto start = std::chrono::steady_clock::now();
		const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
		CHECK(result.error == one.error);
		CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20)); // what was said is not waited out
		CHECK_EQ(result.stays, !one.left);
		CHECK_EQ(loader.connections(), 1);
	}
}

// Another PC's newer one came first: it is the one that is used.
ORBISLINK_TEST(two_that_replace_the_same_nova_at_once_use_the_one_that_came)
{
	Setup setup;
	setup.github.publish("0.1.0", 10, kPs4, kPs5);
	const Announcing before(setup, "0.1.0-dev.9", true), after(setup, "0.1.0-dev.10", true);
	nova::mock::MockBridge older(before.config()), other(after.config());
	CHECK(older.listen("127.0.0.1", setup.target.bridgePort).ok());
	FakeLoader loader(freePort(), true);
	loader.says = "NOVA: runtime failed: NOVA is already running with this data directory; end it first\n";
	loader.onLoad = [&]() {
		older.stop();
		CHECK(other.listen("127.0.0.1", setup.target.bridgePort).ok());
	};
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, "", true, setup.deps());
	CHECK(result.error == NovaSetupError::StartedElsewhere && !result.stays);
	CHECK_EQ(result.bridgeVersion, std::string("0.1.0-dev.10"));
}

ORBISLINK_TEST(how_long_nova_is_waited_for)
{
	CHECK_EQ(NovaSetupTarget().bridgeWaitMs, 20000);
	CHECK_EQ(NovaSetupTarget().replaceWaitMs, 30000);
}

ORBISLINK_TEST(a_release_whose_bridge_announces_itself_connects_and_pairs)
{
	Setup setup;
	setup.github.publish("0.1.0", 3, kPs4, kPs5);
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

	// Another device removed NOVA meanwhile, which turns its LAN access off: it would start for the console alone.
	const std::string on = setup.console.files[kNovaConfigPath];
	for(const char *off : { R"({"schema_version": 2, "bridge": {"lan_enabled": false}})", R"({"bridge": 1})", "" })
	{
		loader.restart();
		setup.console.files[kNovaConfigPath] = off;
		CHECK(reconnectNova(setup.target, setup.deps()).error == NovaSetupError::LanOff);
		CHECK_EQ(loader.connections(), 2);
		CHECK_EQ(setup.console.files[kNovaConfigPath], std::string(off));
	}
	setup.console.files[kNovaConfigPath] = on;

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

ORBISLINK_TEST(novas_functions_are_turned_on_in_config_and_files_never_is)
{
	const auto functions = [](bool diskSpace, bool notices) {
		NovaFunctions f;
		f.diskSpace = diskSpace;
		f.notices = notices;
		return f;
	};
	Setup setup;
	// Nothing asked for: the console is not even read.
	setup.console.answering = false;
	CHECK(setNovaFunctions(NovaFunctions(), setup.deps()).ok());
	CHECK(setNovaFunctions(functions(true, true), setup.deps()).error == NovaSetupError::JailbreakInactive);
	setup.console.answering = true;

	// No file yet: only what was asked, and nothing about the LAN or the files.
	CHECK(setNovaFunctions(functions(true, false), setup.deps()).ok());
	CHECK(configOf(setup.console) == nlohmann::json::parse(R"({"schema_version":2,"features":{"disk_space":true}})"));
	CHECK(setup.console.files.count(kNovaConfigBackupPath) == 0);

	const std::string before = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7710}, \"features\": "
							   "{\"notify\": false, \"files\": false, \"discovery\": true, \"later\": 3}, \"future\": [1, 2]}";
	setup.console.files[kNovaConfigPath] = before;
	CHECK(setNovaFunctions(functions(true, true), setup.deps()).ok());
	nlohmann::json expected = nlohmann::json::parse(before);
	expected["features"]["disk_space"] = true;
	expected["features"]["notify"] = true;
	CHECK(configOf(setup.console) == expected);
	CHECK_EQ(setup.console.files[kNovaConfigBackupPath], before);
	// Already so: nothing is written, and the backup stays the one before the change. False turns nothing off.
	const int writes = setup.console.writes;
	CHECK(setNovaFunctions(functions(true, true), setup.deps()).ok());
	CHECK(setNovaFunctions(functions(false, true), setup.deps()).ok());
	CHECK_EQ(setup.console.writes, writes);
	CHECK(configOf(setup.console) == expected);

	// One this app cannot merge into is left alone, and so is the backup.
	for(const char *strange : { "{\"schema_version\":2,\"features\":[]}", "{\"features\":{}}", "{\"schema_version\":2" })
	{
		setup.console.files[kNovaConfigPath] = strange;
		CHECK(setNovaFunctions(functions(true, false), setup.deps()).error == NovaSetupError::ConfigRefused);
		CHECK_EQ(setup.console.files[kNovaConfigPath], std::string(strange));
		CHECK_EQ(setup.console.files[kNovaConfigBackupPath], before);
	}
}

// What says that nothing was changed yet is true: the settings that cannot be read are found out before anything is deleted.
ORBISLINK_TEST(remove_nova_deletes_nothing_when_the_settings_cannot_be_read)
{
	Setup setup;
	setup.console.files = { { kNovaConfigPath, "{}" }, { kNovaDevicesPath, "[]" } };
	NovaSetupDeps deps = setup.deps();
	for(const bool exists : { false, true })
	{
		deps.files.read = [exists](const std::string &, std::string *, bool *there, std::string *why) {
			*there = exists;
			*why = "451";
			return false;
		};
		CHECK(removeNova(setup.target, true, deps).error == (exists ? NovaSetupError::Files : NovaSetupError::JailbreakInactive));
		CHECK_EQ(setup.console.files.count(kNovaDevicesPath), size_t(1));
	}
}

// What the person had set, and what turning the LAN access off makes of it (the write every one of these does).
const std::string kMine = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7711}, \"mine\": 1}";
const nlohmann::json kMineLanOff = nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":false,"port":7711},"mine":1})");

ORBISLINK_TEST(config_is_made_again_from_its_backup_and_shared_with_other_apps)
{
	const auto turnLanOff = [](Setup &setup) { return removeNova(setup.target, true, setup.deps()); };
	// Refused for a moment, then for good: tried again, and left as it was.
	Setup refused;
	refused.console.files[kNovaConfigPath] = kMine;
	refused.console.refusals = 2;
	CHECK(turnLanOff(refused).ok() && configOf(refused.console) == kMineLanOff);
	refused.console.files[kNovaConfigPath] = kMine;
	refused.console.refusals = 4;
	CHECK(turnLanOff(refused).error == NovaSetupError::Files);
	CHECK_EQ(refused.console.files[kNovaConfigPath], kMine);

	// Missing or empty, which is how a change that stopped halfway leaves it: the backup is the file, and is kept.
	for(const bool empty : { false, true })
	{
		Setup lost;
		lost.console.files[kNovaConfigBackupPath] = kMine;
		if(empty)
			lost.console.files[kNovaConfigPath] = "";
		CHECK(turnLanOff(lost).ok() && configOf(lost.console) == kMineLanOff);
		CHECK_EQ(lost.console.files[kNovaConfigBackupPath], kMine);
	}
	// A backup that is not whole is no file.
	Setup bad;
	bad.console.files[kNovaConfigBackupPath] = kMine.substr(0, 20);
	CHECK(turnLanOff(bad).ok());
	CHECK(configOf(bad.console) == nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":false}})"));

	// Another app wrote its own right after: both stay.
	Setup shared;
	shared.console.files[kNovaConfigPath] = kMine;
	shared.console.afterConfig = [&shared]() {
		shared.console.files[kNovaConfigPath] = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true}, \"features\": {\"notify\": true}}";
	};
	CHECK_EQ(turnLanOff(shared).detail, std::string());
	CHECK(configOf(shared.console)["features"]["notify"] == true && configOf(shared.console)["bridge"]["lan_enabled"] == false);
}

// NOVA writes its defaults over a file it cannot read: what the person had is only in the backup, which no app writes over
// before the person says which settings stay.
ORBISLINK_TEST(settings_that_are_not_the_ones_last_saved_are_asked_about_first)
{
	const std::string defaults = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7710}, \"features\": {\"notify\": false}}";
	const std::string mine = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7711}, \"features\": {\"notify\": true}}";
	for(const NovaSettingsChoice choice : { NovaSettingsChoice::KeepThere, NovaSettingsChoice::BringBack })
	{
		Setup setup;
		setup.console.files = { { kNovaConfigPath, defaults }, { kNovaConfigBackupPath, mine }, { kNovaDevicesPath, "[]" } };
		const std::map<std::string, std::string> before = setup.console.files;
		NovaSetupDeps deps = setup.deps();
		CHECK(removeNova(setup.target, true, deps).error == NovaSetupError::SettingsDiffer);
		CHECK(setup.console.files == before);
		deps.settings = choice;
		CHECK(removeNova(setup.target, true, deps).ok());
		const bool back = choice == NovaSettingsChoice::BringBack;
		const nlohmann::json now = configOf(setup.console);
		CHECK_EQ(now["bridge"]["port"].get<int>(), back ? 7711 : 7710);
		CHECK_EQ(now["features"]["notify"].get<bool>(), back);
		CHECK(now["bridge"]["lan_enabled"] == false);
		CHECK_EQ(setup.console.files[kNovaConfigBackupPath], back ? mine : defaults);
		// Settled: not asked again.
		CHECK(removeNova(setup.target, true, setup.deps()).ok());
	}
	// What another app turned on since that copy stays on.
	Setup since;
	since.console.files = { { kNovaConfigPath, "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7710}, \"features\": {\"notify\": true}}" },
		{ kNovaConfigBackupPath, "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": false, \"port\": 7711}}" } };
	NovaSetupDeps deps = since.deps();
	deps.settings = NovaSettingsChoice::BringBack;
	CHECK(removeNova(since.target, true, deps).ok());
	CHECK(configOf(since.console) == nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":false,"port":7711},"features":{"notify":true}})"));
	// Of another kind there: only the copy counts.
	for(const char *features : { "[1]", "\"x\"", "null" })
	{
		Setup odd;
		odd.console.files = { { kNovaConfigPath, "{\"schema_version\": 2, \"features\": " + std::string(features) + "}" },
			{ kNovaConfigBackupPath, "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true, \"port\": 7711}}" } };
		deps = odd.deps();
		deps.settings = NovaSettingsChoice::BringBack;
		CHECK(removeNova(odd.target, true, deps).ok());
		CHECK(configOf(odd.console) == nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":false,"port":7711}})"));
	}
	// Settings no app can change: nothing is removed before that is said.
	Setup unread;
	unread.console.files = { { kNovaConfigPath, "not settings" }, { kNovaDevicesPath, "[]" } };
	CHECK(removeNova(unread.target, true, unread.deps()).error == NovaSetupError::ConfigRefused);
	CHECK_EQ(unread.console.files.size(), size_t(2));
	// What the apps themselves set, and what a newer NOVA adds, is no difference.
	Setup same;
	same.console.files = { { kNovaConfigPath, mine }, { kNovaConfigBackupPath,
		"{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": false, \"port\": 7711}, \"features\": {\"notify\": false, \"disk_space\": true}}" } };
	CHECK(removeNova(same.target, true, same.deps()).ok());
	CHECK_EQ(same.console.files[kNovaConfigBackupPath], mine);
}

// The same for NOVA's functions; and what an app turned on since the copy, as the LAN access is, stays on with the saved ones.
ORBISLINK_TEST(functions_ask_about_the_settings_too_and_turn_nothing_off)
{
	const std::string there = R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7710},"features":{"notify":true}})";
	const std::string saved = R"({"schema_version":2,"bridge":{"lan_enabled":false,"port":7711},"features":{"notify":false}})";
	NovaFunctions functions;
	functions.diskSpace = true;
	for(const bool back : { false, true })
	{
		Setup setup;
		setup.console.files = { { kNovaConfigPath, there }, { kNovaConfigBackupPath, saved } };
		const std::map<std::string, std::string> before = setup.console.files;
		NovaSetupDeps deps = setup.deps();
		CHECK(setNovaFunctions(functions, deps).error == NovaSetupError::SettingsDiffer);
		CHECK(setup.console.files == before);
		deps.settings = back ? NovaSettingsChoice::BringBack : NovaSettingsChoice::KeepThere;
		std::vector<NovaSetupStage> stages;
		deps.stage = [&stages](NovaSetupStage stage) { stages.push_back(stage); };
		CHECK(setNovaFunctions(functions, deps).wroteConfig);
		CHECK(stages == std::vector<NovaSetupStage>({ NovaSetupStage::TurningOn, NovaSetupStage::Confirming }));
		nlohmann::json expected = nlohmann::json::parse(there);
		expected["bridge"]["port"] = back ? 7711 : 7710;
		expected["features"]["disk_space"] = true;
		CHECK(configOf(setup.console) == expected);
		CHECK_EQ(setup.console.files[kNovaConfigBackupPath], back ? saved : there);
	}
}

// The two lines that let an app register for Remote Play with no PIN typed (PROTOCOL.md §10.8): together, or not at all.
ORBISLINK_TEST(remote_play_is_two_lines_of_the_config_and_nothing_else)
{
	NovaFunctions functions;
	functions.screenApproval = functions.remotePlay = true;
	Setup setup;
	CHECK(setNovaFunctions(functions, setup.deps()).wroteConfig);
	CHECK(configOf(setup.console)
		== nlohmann::json::parse(R"({"schema_version":2,"features":{"remote_play":true,"screen_approval":true}})"));

	const std::string before = R"({"schema_version": 2, "bridge": {"lan_enabled": true, "port": 7710}, "features": )"
		R"({"screen_approval": false, "files": false, "notify": true, "later": 3}, "future": [1, 2]})";
	setup.console.files[kNovaConfigPath] = before;
	CHECK(setNovaFunctions(functions, setup.deps()).ok());
	nlohmann::json expected = nlohmann::json::parse(before);
	expected["features"]["screen_approval"] = true;
	expected["features"]["remote_play"] = true;
	CHECK(configOf(setup.console) == expected);
	CHECK_EQ(setup.console.files[kNovaConfigBackupPath], before);
	// Seen on already: nothing is written, and it is no difference to ask about.
	const int writes = setup.console.writes;
	const NovaSetupResult again = setNovaFunctions(functions, setup.deps());
	CHECK(again.ok() && !again.wroteConfig);
	CHECK_EQ(setup.console.writes, writes);

	// On since the copy: bringing the saved ones back leaves it on.
	const std::string saved = R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7711}})";
	setup.console.files[kNovaConfigBackupPath] = saved;
	NovaFunctions space;
	space.diskSpace = true;
	NovaSetupDeps deps = setup.deps();
	deps.settings = NovaSettingsChoice::BringBack;
	CHECK(setNovaFunctions(space, deps).ok());
	CHECK(configOf(setup.console)["features"]["screen_approval"] == true && configOf(setup.console)["features"]["remote_play"] == true);
	CHECK_EQ(configOf(setup.console)["bridge"]["port"].get<int>(), 7711);
	// So with the one that goes with every Connect; and gone from there, it is no difference to ask about.
	setup.console.files[kNovaConfigPath] = R"({"schema_version":2,"features":{"enablers":true,"temperatures":true,"power":true,"installs":true}})";
	setup.console.files[kNovaConfigBackupPath] = saved;
	CHECK(setNovaFunctions(space, deps).ok());
	for(const char *name : { "enablers", "temperatures", "power", "installs" })
		CHECK(configOf(setup.console)["features"][name] == true);
	CHECK(configOf(setup.console)["bridge"]["port"] == 7711);
	setup.console.files[kNovaConfigBackupPath] = setup.console.files[kNovaConfigPath];
	setup.console.files[kNovaConfigPath] = saved;
	CHECK(setNovaFunctions(space, setup.deps()).ok());

	// Turning it off and its queue: the two of them, and nothing of Remote Play's.
	NovaFunctions control;
	control.screenApproval = control.power = control.installs = true;
	setup.console.files[kNovaConfigPath] = before;
	setup.console.files.erase(kNovaConfigBackupPath);
	CHECK(setNovaFunctions(control, setup.deps()).ok());
	CHECK(configOf(setup.console)["features"] == nlohmann::json::parse(
		R"({"screen_approval":true,"files":false,"notify":true,"later":3,"power":true,"installs":true})"));

	// Broken, or it cannot be written: left as it is.
	setup.console.files = { { kNovaConfigPath, "{\"schema_version\":2" } };
	CHECK(setNovaFunctions(functions, setup.deps()).error == NovaSetupError::ConfigRefused);
	CHECK_EQ(setup.console.files.size(), size_t(1));
	setup.console.files[kNovaConfigPath] = before;
	setup.console.refusals = 4;
	CHECK(setNovaFunctions(functions, setup.deps()).error == NovaSetupError::Files);
	CHECK_EQ(setup.console.files[kNovaConfigPath], before);
}

// "Done" is said only once the change is still there some seconds later.
ORBISLINK_TEST(a_change_undone_after_it_was_seen_is_made_again_or_said)
{
	for(const int undone : { 1, 2, 9 })
	{
		Setup setup;
		setup.console.files[kNovaConfigPath] = kMine;
		int looks = 0;
		NovaSetupDeps deps = setup.deps();
		deps.stage = [&](NovaSetupStage stage) {
			if(stage != NovaSetupStage::Confirming || looks++ >= undone)
				return;
			nlohmann::json theirs = configOf(setup.console); // another app's change, from a file it read before
			theirs["bridge"]["lan_enabled"] = true;
			theirs["features"]["notify"] = true;
			setup.console.files[kNovaConfigPath] = theirs.dump();
		};
		const NovaSetupError error = removeNova(setup.target, true, deps).error;
		CHECK(error == (undone < 3 ? NovaSetupError::None : NovaSetupError::SettingsNotKept));
		CHECK_EQ(configOf(setup.console)["bridge"]["lan_enabled"].get<bool>(), undone >= 3);
		CHECK(configOf(setup.console)["features"]["notify"] == true);
	}
}

// What another app writes while a change waits to be seen is neither undone nor written over.
ORBISLINK_TEST(what_comes_during_the_wait_stays)
{
	struct Case
	{
		NovaSettingsChoice choice;
		std::string there, backup;
		std::vector<std::string> comes; // one at each look at whether it stayed
		NovaSetupError error;
		std::string left, backupLeft;
	};
	const std::string saved = R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7711},"mine":1})", other = R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7700},"mine":1})";
	const auto off = [](std::string text) { return text.replace(text.find("true"), 4, "false"); };
	const std::string later = off(R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7711},"mine":2})");
	const std::string strange = R"({"schema_version":2,"bridge":{"lan_enabled":true},"n":1e999})", old = R"({"schema_version":1})";
	for(const Case &one : std::vector<Case> {
			{ NovaSettingsChoice::BringBack, other, saved, { R"({"schema_version":2,"bridge":{"lan_enabled":true,"port":7711},"mine":2})" }, NovaSetupError::None, later, saved },
			{ NovaSettingsChoice::KeepThere, other, saved, { R"({"schema_version":2})" }, NovaSetupError::None, R"({"schema_version":2,"bridge":{"lan_enabled":false}})", other },
			// Whole, but of no use to this app: refused, as before the first change.
			{ NovaSettingsChoice::Ask, saved, "", { strange }, NovaSetupError::ConfigRefused, strange, saved },
			{ NovaSettingsChoice::Ask, saved, "", { old }, NovaSetupError::ConfigRefused, old, saved },
			// Half a file, for good, or none: made again, and in the end said.
			{ NovaSettingsChoice::Ask, saved, "", { saved.substr(0, 30) }, NovaSetupError::None, off(saved), saved },
			{ NovaSettingsChoice::Ask, saved, "", { "", "", "" }, NovaSetupError::SettingsNotKept, off(saved), saved } })
	{
		Setup setup;
		setup.console.files[kNovaConfigPath] = one.there;
		if(!one.backup.empty())
			setup.console.files[kNovaConfigBackupPath] = one.backup;
		size_t looks = 0;
		NovaSetupDeps deps = setup.deps();
		deps.settings = one.choice;
		deps.stage = [&](NovaSetupStage stage) {
			if(stage == NovaSetupStage::Confirming && looks < one.comes.size())
				setup.console.files[kNovaConfigPath] = one.comes[looks++];
		};
		CHECK(removeNova(setup.target, true, deps).error == one.error);
		const std::string &left = setup.console.files[kNovaConfigPath];
		CHECK(left == one.left || configOf(setup.console) == nlohmann::json::parse(one.left, nullptr, false));
		CHECK_EQ(setup.console.files[kNovaConfigBackupPath], one.backupLeft);
	}
	// Half a file that another app was still writing: waited for.
	Setup slow;
	slow.console.files[kNovaConfigPath] = saved;
	NovaSetupDeps deps = slow.deps();
	const auto read = deps.files.read;
	int cut = 0;
	deps.stage = [&](NovaSetupStage stage) { cut += stage == NovaSetupStage::Confirming && cut == 0; };
	deps.files.read = [&](const std::string &path, std::string *text, bool *exists, std::string *why) {
		if(path == kNovaConfigPath && cut == 1)
		{
			cut = 2;
			slow.console.files[path] = later;
			return *text = later.substr(0, 30), *exists = true;
		}
		return read(path, text, exists, why);
	};
	CHECK(removeNova(slow.target, true, deps).ok());
	CHECK(configOf(slow.console) == nlohmann::json::parse(later));
}

// The same over a real FTP connection (to a fake server).
struct FtpConsole
{
	test::FakeFtpServer ftp;
	Setup setup;

	FtpConsole()
	{
		ftp.start();
		ftp.makeFolder("/data/nova");
		ftp.putFile(kNovaConfigPath, kMine);
	}
	NovaSetupError turnLanOff(NovaSettingsChoice choice = NovaSettingsChoice::Ask)
	{
		NovaSetupDeps deps = setup.deps();
		deps.settings = choice;
		deps.files = novaFtpFiles("127.0.0.1", ftp.port(), nullptr);
		return removeNova(setup.target, true, deps).error;
	}
	nlohmann::json json(const char *path) const { return nlohmann::json::parse(ftp.file(path), nullptr, false); }
	// What the person had is whole on the console, in one of the two.
	bool kept() const { return ftp.file(kNovaConfigPath) == kMine || ftp.file(kNovaConfigBackupPath) == kMine; }
};

ORBISLINK_TEST(config_survives_a_connection_lost_at_every_single_command)
{
	std::mutex mutex;
	std::string lost;
	for(const bool noRenameOver : { false, true })
	{
		std::atomic<bool> reached { true }; // the cut: false once the whole change took fewer commands
		for(int first = 0; reached; first += 32)
		{
			std::vector<std::thread> batch;
			for(int cut = first; cut < first + 32; ++cut)
				batch.emplace_back([&, cut]() {
					FtpConsole console;
					const auto commands = std::make_shared<std::atomic<int>>(0);
					test::FakeFtpServer::Faults faults;
					faults.noRenameOver = noRenameOver;
					faults.instead = [commands, cut](const std::string &) { return std::string((*commands)++ < cut ? "" : "close"); };
					console.ftp.setFaults(faults);
					console.turnLanOff();
					if(*commands <= cut)
						reached = false;
					bool fine = console.kept();
					// It answers again: the next press ends it, and one more changes nothing.
					faults.instead = nullptr;
					console.ftp.setFaults(faults);
					for(int press = 0; press < 2; ++press)
						fine = console.turnLanOff() == NovaSetupError::None && console.json(kNovaConfigPath) == kMineLanOff && console.kept()
							&& fine;
					if(fine)
						return;
					std::lock_guard<std::mutex> lock(mutex);
					lost += (noRenameOver ? "no rename over a file, command " : "command ") + std::to_string(cut) + "; ";
				});
			for(std::thread &one : batch)
				one.join();
			if(first > 400)
				break;
		}
		CHECK(!reached);
	}
	CHECK_EQ(lost, std::string());
}

ORBISLINK_TEST(config_survives_full_disks_and_a_server_that_does_not_tell)
{
	// The console's disk fills up, and the server says it took everything.
	for(const bool noSize : { false, true })
		for(const int64_t room : { 0, 20, 60, 90, 120, 150 })
		{
			FtpConsole console;
			test::FakeFtpServer::Faults faults;
			faults.noSize = noSize;
			faults.saysDone = true;
			faults.fullAfter = room;
			console.ftp.setFaults(faults);
			CHECK(console.turnLanOff() == NovaSetupError::Files);
			CHECK_EQ(console.ftp.file(kNovaConfigPath), kMine);
			const std::string backup = console.ftp.file(kNovaConfigBackupPath);
			CHECK(backup.empty() || backup == kMine);
			console.ftp.setFaults({});
			CHECK(console.turnLanOff() == NovaSetupError::None && console.json(kNovaConfigPath) == kMineLanOff && console.kept());
		}

	// This PC's disk is full: nothing is read as empty, and nothing empty is sent.
	for(const bool noSize : { false, true })
	{
		FtpConsole console;
		test::FakeFtpServer::Faults faults;
		faults.noSize = noSize;
		console.ftp.setFaults(faults);
		const NovaConsoleFiles files = novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr);
		std::string text, why;
		bool exists = false;
		const auto ignored = std::signal(SIGXFSZ, SIG_IGN);
		rlimit was {};
		getrlimit(RLIMIT_FSIZE, &was);
		rlimit full = was;
		full.rlim_cur = 0;
		setrlimit(RLIMIT_FSIZE, &full);
		const bool read = files.read(kNovaConfigPath, &text, &exists, &why);
		const bool written = files.write(kNovaConfigPath, "{}", nullptr, &why);
		const NovaSetupError error = console.turnLanOff();
		setrlimit(RLIMIT_FSIZE, &was);
		std::signal(SIGXFSZ, ignored);
		CHECK(!read && !written);
		CHECK(error == NovaSetupError::Files); // the console did answer
		CHECK_EQ(console.ftp.count("STOR"), 0);
		CHECK_EQ(console.ftp.file(kNovaConfigPath), kMine);
	}
}

ORBISLINK_TEST(config_changed_by_another_app_before_ours_takes_its_place_is_merged)
{
	const std::string theirs = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":true},\"features\":{\"notify\":true}}";
	FtpConsole console;
	const auto uploads = std::make_shared<std::atomic<int>>(0);
	test::FakeFtpServer::Faults faults;
	faults.instead = [&, uploads](const std::string &line) {
		if(line == "STOR config.json.orbislink-" + installationId() + "-new" && (*uploads)++ == 0)
			console.ftp.putFile(kNovaConfigPath, theirs);
		return std::string();
	};
	console.ftp.setFaults(faults);
	CHECK(console.turnLanOff() == NovaSetupError::None);
	nlohmann::json expected = nlohmann::json::parse(theirs);
	expected["bridge"]["lan_enabled"] = false;
	CHECK(console.json(kNovaConfigPath) == expected);
	CHECK_EQ(console.ftp.file(kNovaConfigBackupPath), kMine); // theirs lacks what it has

	// Refused once, and a listing that leaves it out: not taken for a console with none.
	FtpConsole hidden;
	const auto reads = std::make_shared<std::atomic<int>>(0);
	faults = {};
	faults.hidden = "config.json";
	faults.instead = [reads](const std::string &line) {
		return std::string(line == "RETR config.json" && (*reads)++ == 0 ? "550 not now" : "");
	};
	hidden.ftp.setFaults(faults);
	CHECK(hidden.turnLanOff() == NovaSetupError::None);
	CHECK(*reads > 1);
	CHECK(hidden.json(kNovaConfigPath) == kMineLanOff && hidden.kept());
}

// Stopped between two renames, config.json is only aside, whichever app and version did it.
ORBISLINK_TEST(config_left_aside_is_the_one_that_is_used)
{
	const std::string old = "{\"schema_version\": 2, \"bridge\": {\"lan_enabled\": true}}";
	const std::string base = kNovaConfigPath;
	for(const std::string mark : { installationId() + "-old", installationId() + "-3-old", std::string("0a1b2c3d-old"), std::string("old"), std::string("tv-old"), std::string("tv-backup") })
	{
		FtpConsole console;
		std::string why;
		CHECK(novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr).remove(kNovaConfigPath, &why));
		console.ftp.putFile(std::string(kNovaConfigPath) + ".orbislink-" + mark, kMine);
		if(mark != "tv-backup")
			console.ftp.putFile(kNovaConfigBackupPath, old);
		if(mark == installationId() + "-3-old") // two of an earlier time: the last one is the file
			for(const char *earlier : { "-old", "-2-old" })
				console.ftp.putFile(std::string(kNovaConfigPath) + ".orbislink-" + installationId() + earlier, old);
		else if(mark != installationId() + "-old" && mark != "tv-backup") // cut short: passed over
			console.ftp.putFile(std::string(kNovaConfigPath) + ".orbislink-" + installationId() + "-old", kMine.substr(0, 20));
		CHECK(console.turnLanOff() == NovaSetupError::None);
		CHECK(console.json(kNovaConfigPath) == kMineLanOff);
	}

	// One that nobody cleaned up may be months older than the backup, or newer: only the user knows.
	std::string why;
	const std::string older = std::string(kMine).replace(kMine.find("7711"), 4, "7700");
	for(const NovaSettingsChoice choice : { NovaSettingsChoice::KeepThere, NovaSettingsChoice::BringBack })
	{
		FtpConsole console;
		CHECK(novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr).remove(kNovaConfigPath, &why));
		console.ftp.putFile(base + ".orbislink-0a1b2c3d-old", older);
		console.ftp.putFile(kNovaConfigBackupPath, kMine);
		CHECK(console.turnLanOff() == NovaSetupError::SettingsDiffer);
		CHECK_EQ(console.ftp.count("STOR"), 0);
		CHECK(console.turnLanOff(choice) == NovaSetupError::None);
		const bool back = choice == NovaSettingsChoice::BringBack;
		CHECK_EQ(console.json(kNovaConfigPath)["bridge"]["port"].get<int>(), back ? 7711 : 7700);
		CHECK_EQ(console.ftp.file(kNovaConfigBackupPath), back ? kMine : older);
		CHECK(console.turnLanOff() == NovaSetupError::None);
	}

	// The backup's own is older than the backup, and a listing refused is not a folder without one.
	FtpConsole console;
	CHECK(novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr).remove(kNovaConfigPath, &why));
	console.ftp.putFile(kNovaConfigBackupPath, kMine);
	console.ftp.putFile(std::string(kNovaConfigBackupPath) + ".orbislink-0a1b2c3d-old", older);
	std::vector<std::string> aside;
	CHECK(novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr).leftAside(kNovaConfigPath, &aside, &why) && aside.empty());
	test::FakeFtpServer::Faults faults;
	const auto lists = std::make_shared<std::atomic<int>>(0);
	faults.instead = [lists](const std::string &line) { return std::string(line == "LIST" && (*lists)++ == 0 ? "550 busy" : ""); };
	console.ftp.setFaults(faults);
	CHECK(!novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr).leftAside(kNovaConfigPath, &aside, &why));
	NovaSetupDeps deps = console.setup.deps();
	deps.files = novaFtpFiles("127.0.0.1", console.ftp.port(), nullptr);
	deps.files.leftAside = [](const std::string &, std::vector<std::string> *, std::string *) { return false; };
	CHECK(removeNova(console.setup.target, true, deps).error == NovaSetupError::Files);
	CHECK_EQ(console.ftp.count("STOR"), 0);
	CHECK(console.turnLanOff() == NovaSetupError::None);
	CHECK(console.json(kNovaConfigPath) == kMineLanOff);
}

// A read that ends at once with a 226, from a server that does not say the size: the listing does.
ORBISLINK_TEST(config_that_comes_empty_is_believed_only_when_it_is_listed_empty)
{
	FtpConsole console;
	console.ftp.putFile(kNovaConfigBackupPath, "{\"schema_version\": 2, \"old\": true}");
	test::FakeFtpServer::Faults faults;
	faults.noSize = true;
	faults.emptyReads = "config.json";
	console.ftp.setFaults(faults);
	CHECK(console.turnLanOff() == NovaSetupError::Files);
	CHECK_EQ(console.ftp.file(kNovaConfigPath), kMine);
	faults.emptyReads.clear();
	console.ftp.setFaults(faults);
	console.ftp.putFile(kNovaConfigPath, "");
	CHECK(console.turnLanOff() == NovaSetupError::None && console.json(kNovaConfigPath)["old"] == true);
}

ORBISLINK_TEST(a_file_on_the_console_is_replaced_whole_and_never_taken_for_missing)
{
	const std::string before = "{\"schema_version\": 2, \"bridge\": {\"port\": 7711}}";
	test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data");
	const NovaConsoleFiles files = novaFtpFiles("127.0.0.1", ftp.port(), nullptr);
	std::string text, why;
	bool exists = true;
	// No /data/nova yet, then no file in it: both are "none".
	CHECK(files.read(kNovaConfigPath, &text, &exists, &why) && !exists);
	CHECK(files.remove(kNovaDevicesPath, &why));
	CHECK(files.write(kNovaConfigPath, before, nullptr, &why));
	CHECK_EQ(ftp.file(kNovaConfigPath), before);
	CHECK(files.read(kNovaDevicesPath, &text, &exists, &why) && !exists && text.empty());
	CHECK(files.read(kNovaConfigPath, &text, &exists, &why) && exists && text == before);

	// Replaced by its name, never opened for writing; with a server that does not rename over a file too.
	test::FakeFtpServer::Faults faults;
	for(const bool noRenameOver : { false, true })
	{
		faults.noRenameOver = noRenameOver;
		ftp.setFaults(faults);
		if(noRenameOver) // left by a run that stopped halfway
			ftp.putFile(std::string(kNovaConfigPath) + ".orbislink-" + installationId() + "-old", "old");
		CHECK(files.write(kNovaConfigPath, before + "\n", nullptr, &why));
		CHECK_EQ(ftp.file(kNovaConfigPath), before + "\n");
		CHECK(files.write(kNovaConfigPath, before, nullptr, &why));
		CHECK_EQ(ftp.under("/data/nova").size(), size_t(noRenameOver ? 2 : 1)); // that one stays, nothing of these two does
	}
	CHECK(files.remove(std::string(kNovaConfigPath) + ".orbislink-" + installationId() + "-old", &why));
	CHECK_EQ(ftp.count("STOR config.json.orbislink-" + installationId() + "-new"), 5);
	CHECK_EQ(ftp.count("STOR"), 5);
	// No room: the file there is untouched and nothing is left beside it.
	faults = {};
	faults.fullAfter = 5;
	ftp.setFaults(faults);
	CHECK(!files.write(kNovaConfigPath, before + "\n", nullptr, &why) && !why.empty());
	CHECK_EQ(ftp.file(kNovaConfigPath), before);
	CHECK_EQ(ftp.under("/data/nova").size(), size_t(1));

	// Listings that fail or leave it out, and a read that fails: never "none".
	faults = {};
	faults.hidden = "config.json";
	ftp.setFaults(faults);
	CHECK(files.read(kNovaConfigPath, &text, &exists, &why) && exists && text == before);
	faults.brokenList = "/data/nova";
	ftp.setFaults(faults);
	CHECK(files.read(kNovaConfigPath, &text, &exists, &why) && exists && text == before);
	CHECK(!files.read(kNovaDevicesPath, &text, &exists, &why)); // may be there
	faults = {};
	faults.brokenRead = true;
	ftp.setFaults(faults);
	CHECK(!files.read(kNovaConfigPath, &text, &exists, &why) && text.empty());
}

ORBISLINK_TEST(functions_chosen_before_connecting_are_there_when_nova_starts)
{
	Setup setup;
	setup.target.functions.diskSpace = true;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, "", true, setup.deps()).detail, std::string());
	CHECK(configOf(setup.console)
		== nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":true},"features":{"disk_space":true}})"));

	// Reconnect writes only what was chosen, before it sends; a config it cannot merge into sends nothing.
	loader.restart();
	setup.target.functions = NovaFunctions();
	setup.target.functions.notices = true;
	setup.console.files[kNovaConfigPath] = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":true},\"features\":[]}";
	CHECK(reconnectNova(setup.target, setup.deps()).error == NovaSetupError::ConfigRefused);
	CHECK_EQ(loader.connections(), 1);
	// The LAN access is looked at first, and again after a write that took its time: off, nothing is sent.
	const std::string off = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":false}}";
	setup.console.files[kNovaConfigPath] = off;
	CHECK(reconnectNova(setup.target, setup.deps()).error == NovaSetupError::LanOff);
	CHECK_EQ(setup.console.files[kNovaConfigPath], off);
	setup.console.files[kNovaConfigPath] = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":true}}";
	NovaSetupDeps removed = setup.deps();
	removed.stage = [&setup](NovaSetupStage stage) {
		if(stage == NovaSetupStage::Confirming)
			setup.console.files[kNovaConfigPath] = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":false},\"features\":{\"notify\":true}}";
	};
	CHECK(reconnectNova(setup.target, removed).error == NovaSetupError::LanOff);
	CHECK_EQ(loader.connections(), 1);
	setup.console.files[kNovaConfigPath] = "{\"schema_version\":2,\"bridge\":{\"lan_enabled\":true}}";
	CHECK_EQ(reconnectNova(setup.target, setup.deps()).detail, std::string());
	CHECK(configOf(setup.console)
		== nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":true},"features":{"notify":true}})"));
}

ORBISLINK_TEST(the_newest_release_is_named_without_downloading)
{
	Setup setup;
	setup.github.publish("0.1.0", 2, kPs4 + "2", kPs5 + "2");
	NovaSetupResult newest = newestNovaRelease("ps5", setup.deps().release);
	CHECK_EQ(newest.detail, std::string());
	CHECK_EQ(newest.release.tag, std::string("v0.1.0-dev.2"));
	CHECK_EQ(setup.github.elvesAsked(), 0);
	CHECK(setup.pins.empty() && keptNovaTag("ps5", setup.kept).empty());
	CHECK(newestNovaRelease("", setup.deps().release).error == NovaSetupError::UnknownConsole);
	// The same checks as the download: a release whose file changed since is not offered.
	setup.pins["nova-hen-ps5"]["v0.1.0-dev.2"] = sha256Hex(kPs5);
	CHECK(newestNovaRelease("ps5", setup.deps().release).error == NovaSetupError::ReleaseChanged);
	setup.github.offline = true;
	CHECK(newestNovaRelease("ps5", setup.deps().release).error == NovaSetupError::Unreachable);
}

ORBISLINK_TEST(what_the_nova_panel_shows_and_offers)
{
	using State = NovaPanelState;
	using Action = NovaPanelAction;
	const auto is = [](const NovaPanelFacts &facts, State state, Action action, bool restartFirst = false) {
		const NovaPanelView view = novaPanelView(facts);
		return view.state == state && view.action == action && view.restartFirst == restartFirst;
	};
	NovaPanelFacts facts;
	CHECK(is(facts, State::NotConnected, Action::Connect));
	facts.failed = true;
	CHECK(is(facts, State::Failed, Action::Connect));
	facts.busy = true;
	CHECK(is(facts, State::Working, Action::None));

	// One that runs and does not know this PC: never a second one.
	facts = NovaPanelFacts();
	facts.answers = true;
	facts.runningBase = "0.1.0";
	facts.running = "0.1.0-dev.3";
	facts.newest = "v0.1.0-dev.4";
	CHECK(is(facts, State::NotConnected, Action::Pair));
	facts.paired = true;
	CHECK(is(facts, State::NotConnected, Action::CheckAgain)); // and no login on its way: that is `busy`
	facts.failed = true;
	CHECK(is(facts, State::Failed, Action::Update, true));
	facts.replaceable = true;
	CHECK(is(facts, State::Failed, Action::Update));
	facts.replaceable = false;
	facts.refused = true; // the console forgot this PC: a login again changes nothing
	CHECK(is(facts, State::Failed, Action::Pair));
	facts.failed = facts.refused = false;
	facts.session = true;
	facts.needsPermission = true;
	CHECK(is(facts, State::Connected, Action::Pair));
	facts.needsPermission = false;
	CHECK(is(facts, State::Connected, Action::Update, true));
	facts.replaceable = true; // it leaves by itself: no restart
	CHECK(is(facts, State::Connected, Action::Update));
	CHECK(novaPanelView(facts).version == NovaReleaseKind::Release && !novaPanelView(facts).upToDev2);
	// The same, a newer one than the published, a local build, or no answer from GitHub yet: no update.
	for(const char *running : { "0.1.0-dev.4", "0.1.0-dev.5", "0.1.0", "0.1.0-local" })
	{
		facts.running = running;
		CHECK(is(facts, State::Connected, Action::CheckAgain));
	}
	facts.running = "0.1.0-dev.3";
	facts.newest.clear();
	CHECK(is(facts, State::Connected, Action::CheckAgain));

	// dev.2 and earlier do not say which they are: the newest is offered, not claimed to be newer.
	facts.running.clear();
	CHECK(is(facts, State::Connected, Action::CheckAgain));
	CHECK(novaPanelView(facts).upToDev2);
	facts.newest = "v0.1.0-dev.2";
	CHECK(is(facts, State::Connected, Action::CheckAgain));
	facts.newest = "v0.1.0-dev.3";
	CHECK(is(facts, State::Connected, Action::InstallNewest, true));
	facts.runningBase = "0.2.0"; // and any other that says nothing: unknown
	CHECK(is(facts, State::Connected, Action::CheckAgain)); // the newest is older than this one
	CHECK(!novaPanelView(facts).upToDev2);
	facts.newest = "v0.3.0-dev.1";
	CHECK(is(facts, State::Connected, Action::InstallNewest, true));

	// Paired and silent: one button whatever is kept and whichever is the newest; the kept file is the other way.
	facts = NovaPanelFacts();
	facts.paired = true;
	facts.newest = "v0.1.0-dev.4";
	CHECK(is(facts, State::NoAnswer, Action::Connect) && !novaPanelView(facts).orReconnect);
	for(const char *kept : { "v0.1.0-dev.4", "v0.1.0-dev.3" })
	{
		facts.kept = kept;
		CHECK(is(facts, State::NoAnswer, Action::Connect) && novaPanelView(facts).orReconnect);
	}
	facts.failed = true;
	CHECK(is(facts, State::Failed, Action::Connect));
	// What is there could not be told: looked at again first, paired or not, until NOVA answers.
	facts.unclear = true;
	CHECK(is(facts, State::Failed, Action::CheckAgain));
	facts.paired = false;
	CHECK(is(facts, State::Failed, Action::CheckAgain));
	facts.answers = true;
	CHECK(is(facts, State::Failed, Action::Pair));
}

// NOVA's toolbox: to a paired console whose NOVA answers, and never beside another enabler.
ORBISLINK_TEST(the_toolbox_goes_only_where_no_other_enabler_runs)
{
	const std::string toolbox = "\x7f" "ELF" "nova-toolbox-test";
	Setup setup;
	nova::mock::MockBridge bridge(bridgeConfig());
	setup.target.bridgePort = bridge.listen("127.0.0.1", 0).value();
	const auto runs = [&bridge](const nlohmann::json &running, const char *ours = "no") {
		bridge.set_enablers({ { "running", running }, { "kstuff", "unknown" }, { "toolbox", ours } });
	};
	const nlohmann::json none = { { "nexhen", "no" }, { "etahen", "no" }, { "onionhen", "no" } };
	FakeLoader loader(0, false);
	setup.target.loaderPort = loader.port;
	const auto send = [&](bool whileUnknown = false) { return sendNovaToolbox(setup.target, whileUnknown, setup.deps()); };
	runs(none);
	CHECK(send().error == NovaSetupError::Pairing);
	const nova::DeviceCredentials made =
		bridge.add_device("OrbisLink", nova::ClientKind::Desktop, nova::protocol::default_scopes(nova::ClientKind::Desktop));
	NovaDeviceCredential saved;
	saved.consoleId = setup.target.consoleId;
	saved.address = setup.target.host;
	saved.deviceId = made.device_id;
	saved.deviceSecret = made.device_secret;
	saved.clientName = "OrbisLink";
	CHECK(NovaCredentialStore(setup.credentials).save(saved));
	// The releases from before it have none.
	CHECK(send().error == NovaSetupError::NotPublished);
	setup.github.publish("0.1.0", 2, kPs4, kPs5, "1.0", toolbox);
	setup.github.asked.clear();

	runs({ { "nexhen", "yes" }, { "etahen", "no" }, { "onionhen", "no" } });
	const NovaSetupResult beside = send(true); // no yes sends it beside one that is seen
	CHECK(beside.error == NovaSetupError::OtherEnabler);
	CHECK_EQ(beside.other, std::string("nexHEN"));
	runs({ { "nexhen", "no" }, { "etahen", "unknown" }, { "onionhen", "no" } });
	CHECK(send().error == NovaSetupError::EnablerUnknown);
	runs(none, "yes");
	CHECK(send().ok());
	CHECK(setup.github.asked.empty());
	CHECK_EQ(loader.connections(), 0);

	// One that comes during the download.
	runs(none);
	NovaSetupDeps deps = setup.deps();
	deps.release.download = [&](const std::string &url, size_t maxBytes) {
		runs({ { "nexhen", "no" }, { "etahen", "yes" }, { "onionhen", "no" } });
		return setup.github.answer(url, maxBytes);
	};
	CHECK_EQ(sendNovaToolbox(setup.target, false, deps).other, std::string("etaHEN"));
	CHECK_EQ(loader.connections(), 0);

	// What it says as it starts: why not, in its own words or by the other one's name, or that it did.
	runs(none);
	loader.says = "NOVA toolbox 0.1.0: not started. Another enabler is running: hen_daemon.elf.\n";
	const NovaSetupResult found = send();
	CHECK(found.error == NovaSetupError::OtherEnabler);
	CHECK_EQ(found.other, std::string("etaHEN"));
	loader.says = "NOVA toolbox 0.1.0: not started. The console does not show all its running programs.\n";
	CHECK(send().error == NovaSetupError::ToolboxRefused);
	loader.says = "something else\n";
	CHECK(send().error == NovaSetupError::ToolboxRefused);
	loader.says = "NOVA toolbox 0.1.0: started. The PC can be turned off now.\n";
	loader.onLoad = [&]() { runs(none, "yes"); };
	runs({ { "nexhen", "unknown" } });
	CHECK(send(true).ok());
	const std::vector<uint8_t> received = loader.received();
	CHECK_EQ(std::string(received.begin(), received.end()), toolbox);
	CHECK_EQ(loader.connections(), 4);
	CHECK(send().ok()); // there already
	CHECK_EQ(loader.connections(), 4);
}

// It goes with every Connect, and nobody chose it: where it does not fit it stays out, and refuses nothing.
ORBISLINK_TEST(which_enabler_runs_does_not_stop_a_connect)
{
	NovaFunctions functions;
	functions.enablers = functions.temperatures = true;
	std::string merged, why;
	for(const char *features : { "null", "[]", "\"on\"" })
	{
		const std::string there = std::string(R"({"schema_version":2,"features":)") + features + "}";
		CHECK(mergeNovaConfig(there, true, functions, &merged, &why));
		nlohmann::json expected = nlohmann::json::parse(there);
		expected["bridge"]["lan_enabled"] = true;
		CHECK(nlohmann::json::parse(merged) == expected);
		functions.notices = true;
		CHECK(!mergeNovaConfig(there, true, functions, &merged, &why));
		functions.notices = false;
	}
}

ORBISLINK_TEST(merging_the_lan_setting)
{
	std::string merged, why;
	const auto mergeNovaLanSetting = [](const std::string &current, bool on, std::string *text, std::string *reason) {
		return mergeNovaConfig(current, on, NovaFunctions(), text, reason);
	};
	CHECK(mergeNovaLanSetting("", true, &merged, &why));
	CHECK(nlohmann::json::parse(merged) == nlohmann::json::parse(R"({"schema_version":2,"bridge":{"lan_enabled":true}})"));
	CHECK(mergeNovaLanSetting("  \n", false, &merged, &why));
	CHECK(!mergeNovaLanSetting("[1]", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"port\":7710,\"lan\":false}", true, &merged, &why)); // schema 1
	CHECK(!mergeNovaLanSetting("{\"schema_version\":3}", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"schema_version\":2,\"bridge\":true}", true, &merged, &why));
	CHECK(!mergeNovaLanSetting("{\"schema_version\":2,\"error_code\":0x10}", true, &merged, &why)); // not JSON
	// A number no program can hold, alone or in a list, is refused too, never written back as something else.
	for(const char *number : { "1e999", "-1e999" })
		for(const char *place : { "%s", "[%s]", "{\"y\":[0,%s]}" })
		{
			std::string value = place;
			value.replace(value.find("%s"), 2, number);
			CHECK(!mergeNovaLanSetting("{\"schema_version\":2,\"x\":" + value + "}", true, &merged, &why));
			CHECK(why.find("left as it is") != std::string::npos);
		}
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
