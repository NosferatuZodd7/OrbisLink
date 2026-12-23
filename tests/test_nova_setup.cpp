// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Connect NOVA (nova/nova_setup.h) against NOVA-SDK's mock Bridge, a fake ELF
// loader that starts it once the ELF is in and hands the pairing code back
// on the loader connection (as NOVA-HEN prints it), and the console's files
// in memory. No console: the mock Bridge is fixtures, the ELF made-up bytes.

#include "orbislink/nova/nova_setup.h"
#include "orbislink/update/sha256.h"
#include "fake_http_server.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>
#include <nlohmann/json.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using namespace orbislink;
using orbislink::test::closedPort;

namespace {

const std::vector<uint8_t> kElf = { 0x7f, 'E', 'L', 'F', 2, 1, 1, 0, 'n', 'o', 'v', 'a', '-', 't', 'e', 's', 't' };
const char *kCode = "135790";

std::string sha256Of(const std::vector<uint8_t> &bytes)
{
	Sha256 hash;
	hash.update(bytes.data(), bytes.size());
	return hash.hex();
}

NovaElfRelease testRelease()
{
	NovaElfRelease release;
	release.url = "https://github.com/NosferatuZodd7/NOVA-HEN/releases/download/v0.0.0-test/nova-hen-ps5.elf";
	release.sha256 = sha256Of(kElf);
	return release;
}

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
	FakeLoader(uint16_t bridgePort, bool startsNova) : bridgePort_(bridgePort), startsNova_(startsNova)
	{
		nova::mock::MockBridgeConfig config = bridgeConfig();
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
	std::vector<uint8_t> served = kElf;
	int downloads = 0;
	NovaSetupTarget target;

	Setup()
	{
		credentials = (std::filesystem::temp_directory_path()
			/ ("orbislink-nova-setup-" + std::to_string(::getpid()) + "-" + std::to_string(counter()++) + ".json"))
			.string();
		target.host = "127.0.0.1";
		target.consoleId = "host-id-for-tests";
		target.bridgePort = freePort();
		target.bridgeWaitMs = 4000;
		target.codeWaitMs = 4000;
	}
	~Setup() { std::remove(credentials.c_str()); }

	static int &counter()
	{
		static int n = 0;
		return n;
	}

	NovaSetupDeps deps()
	{
		NovaSetupDeps deps;
		deps.files = console.io();
		deps.download = [this](const std::string &, std::vector<uint8_t> *bytes, std::string *) {
			++downloads;
			*bytes = served;
			return true;
		};
		deps.credentialsPath = credentials;
		return deps;
	}

	bool paired() const { return NovaCredentialStore(credentials).load(target.consoleId, target.host).valid(); }
};

nlohmann::json configOf(const Files &files)
{
	return nlohmann::json::parse(files.files.at(kNovaConfigPath));
}

} // namespace

ORBISLINK_TEST(no_release_pinned_means_connect_nova_stays_off)
{
	// This build: NOVA-HEN has published no release, so nothing is downloaded
	// (the constants are empty) and, without a picked file, nothing is sent.
	CHECK(!pinnedNovaElf(false).usable());
	CHECK(!pinnedNovaElf(true).usable());
	CHECK(pinnedNovaElf(true).url.empty() && pinnedNovaElf(true).sha256.empty());
	Setup setup;
	const NovaSetupResult result = connectNova(setup.target, NovaElfRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::NotPublished);
	CHECK_EQ(setup.downloads, 0);
	// Only NOVA-HEN's GitHub Releases, with a full SHA-256.
	NovaElfRelease other = testRelease();
	other.url = "https://example.com/nova-hen-ps5.elf";
	CHECK(!other.usable());
	other = testRelease();
	other.sha256.pop_back();
	CHECK(!other.usable());
}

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
	// No release pinned (this build): the user's own file stands in for it.
	NovaElfRelease picked = pinnedNovaElf(true);
	CHECK(!picked.pinned());
	LocalFile elf(kElf);
	picked.localFile = elf.path;
	CHECK(picked.usable());
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, picked, true, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK_EQ(setup.downloads, 0);
	CHECK(loader.received() == kElf);
	CHECK(setup.paired());
	CHECK(configOf(setup.console)["bridge"]["lan_enabled"] == true);
}

ORBISLINK_TEST(a_picked_file_that_is_not_an_elf_is_never_sent)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	NovaElfRelease picked;
	LocalFile notElf(std::vector<uint8_t>{ 'M', 'Z', 0, 0, 'n', 'o', 't', ' ', 'e', 'l', 'f' });
	picked.localFile = notElf.path;
	CHECK(connectNova(setup.target, picked, true, setup.deps()).error == NovaSetupError::LocalFile);
	picked.localFile = notElf.path + ".missing";
	CHECK(connectNova(setup.target, picked, true, setup.deps()).error == NovaSetupError::LocalFile);
	CHECK_EQ(setup.downloads, 0);
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(nothing_happens_before_the_lan_warning_is_accepted)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), false, setup.deps());
	CHECK(result.error == NovaSetupError::LanNotConfirmed);
	CHECK_EQ(setup.downloads, 0);
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(connects_lan_on_sends_the_checked_elf_and_pairs_through_the_loader_output)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK_EQ(result.bridgeVersion, std::string("0.1.0-mock"));
	CHECK(loader.received() == kElf);
	CHECK(setup.paired());
	// No config before: a minimal schema-2 one with LAN on, and no backup.
	CHECK(configOf(setup.console)["bridge"]["lan_enabled"] == true);
	CHECK(configOf(setup.console)["schema_version"] == 2);
	CHECK(setup.console.files.count(kNovaConfigBackupPath) == 0);

	// Again while it runs: logs in with the pairing, sends nothing.
	const NovaSetupResult again = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(again.ok());
	CHECK_EQ(loader.connections(), 1);
	CHECK_EQ(setup.downloads, 1);
}

ORBISLINK_TEST(an_existing_config_is_backed_up_and_merged_not_replaced)
{
	Setup setup;
	const std::string before = "{\"schema_version\": 2, \"bridge\": {\"port\": 7710, \"lan_enabled\": false, "
							   "\"max_connections\": 12}, \"logging\": {\"level\": \"debug\"}, \"future\": [1, 2]}";
	setup.console.files[kNovaConfigPath] = before;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, testRelease(), true, setup.deps()).detail, std::string());
	CHECK_EQ(setup.console.files[kNovaConfigBackupPath], before);
	const nlohmann::json after = configOf(setup.console);
	CHECK(after["bridge"]["lan_enabled"] == true);
	CHECK(after["bridge"]["max_connections"] == 12);
	CHECK(after["logging"]["level"] == "debug");
	CHECK(after["future"] == nlohmann::json::array({ 1, 2 }));
}

ORBISLINK_TEST(an_elf_whose_hash_differs_is_never_sent)
{
	Setup setup;
	setup.served.push_back(0); // one byte more than the release
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::HashMismatch);
	CHECK_EQ(loader.connections(), 0);
	CHECK_EQ(setup.console.writes, 0);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_config_that_cannot_be_merged_is_left_alone)
{
	Setup setup;
	setup.console.files[kNovaConfigPath] = "{ not json";
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK(connectNova(setup.target, testRelease(), true, setup.deps()).error == NovaSetupError::ConfigRefused);
	CHECK_EQ(setup.console.writes, 0);
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(no_ftp_means_the_jailbreak_is_not_active)
{
	Setup setup;
	setup.console.answering = false;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::JailbreakInactive);
}

ORBISLINK_TEST(a_closed_loader_port_is_reported_as_such)
{
	Setup setup;
	setup.target.loaderPort = closedPort();
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::PortClosed);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_loader_that_does_not_start_nova_is_the_wrong_loader)
{
	Setup setup;
	setup.target.bridgeWaitMs = 1500;
	FakeLoader loader(setup.target.bridgePort, false);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::WrongLoader);
	CHECK(loader.received() == kElf);
	CHECK(!setup.paired());
}

ORBISLINK_TEST(a_bridge_started_another_way_asks_for_a_restart)
{
	// Rule L3: its code went to some other loader connection; this PC is not
	// paired with it, so nothing is downloaded or sent.
	Setup setup;
	nova::mock::MockBridge running(bridgeConfig());
	CHECK(running.listen("127.0.0.1", setup.target.bridgePort).ok());
	FakeLoader loader(freePort(), true);
	setup.target.loaderPort = loader.port;
	const NovaSetupResult result = connectNova(setup.target, testRelease(), true, setup.deps());
	CHECK(result.error == NovaSetupError::StartedElsewhere);
	CHECK_EQ(setup.downloads, 0);
	CHECK_EQ(loader.connections(), 0);
}

ORBISLINK_TEST(an_older_bridge_than_the_release_is_an_old_elf)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, testRelease(), true, setup.deps()).detail, std::string());
	NovaElfRelease newer = testRelease();
	newer.version = "0.2.0";
	const NovaSetupResult result = connectNova(setup.target, newer, true, setup.deps());
	CHECK(result.error == NovaSetupError::OldElf);
}

ORBISLINK_TEST(reconnect_after_a_restart_sends_the_elf_and_logs_in_without_a_new_code)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, testRelease(), true, setup.deps()).detail, std::string());
	const std::string pairing = NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId;
	const int writes = setup.console.writes;
	loader.restart();
	const NovaSetupResult result = reconnectNova(setup.target, testRelease(), setup.deps());
	CHECK_EQ(result.detail, std::string());
	CHECK_EQ(loader.connections(), 2);
	CHECK(loader.received() == kElf);
	CHECK_EQ(setup.console.writes, writes); // LAN was already on
	// The same device as before: no new pairing.
	CHECK_EQ(NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId, pairing);

	// Connect NOVA after a restart does the same, through the saved pairing.
	loader.restart();
	CHECK_EQ(connectNova(setup.target, testRelease(), true, setup.deps()).detail, std::string());
	CHECK_EQ(loader.connections(), 3);
	CHECK_EQ(NovaCredentialStore(setup.credentials).load(setup.target.consoleId, "").deviceId, pairing);
}

ORBISLINK_TEST(reconnect_without_a_pairing_says_so)
{
	Setup setup;
	CHECK(reconnectNova(setup.target, testRelease(), setup.deps()).error == NovaSetupError::Pairing);
	CHECK_EQ(setup.downloads, 0);
}

ORBISLINK_TEST(remove_nova_needs_confirmation_then_forgets_everything)
{
	Setup setup;
	FakeLoader loader(setup.target.bridgePort, true);
	setup.target.loaderPort = loader.port;
	CHECK_EQ(connectNova(setup.target, testRelease(), true, setup.deps()).detail, std::string());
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
