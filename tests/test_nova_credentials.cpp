// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The NOVA Bridge device credentials on disk: kept per console, refused when
// malformed, readable by this user only, and never readable in the log.

#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/nova/nova_credentials.h"
#include "test_support.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#endif

using namespace orbislink;

namespace {

std::string scratchFile(const char *name)
{
	const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
	std::filesystem::remove(path);
	return path.string();
}

NovaDeviceCredential sample(const std::string &address, const std::string &consoleId = std::string())
{
	NovaDeviceCredential credential;
	credential.consoleId = consoleId;
	credential.address = address;
	credential.deviceId = "dev-0123abcd";
	credential.deviceSecret = std::string(64, 'a');
	credential.clientName = "OrbisLink";
	credential.grantedScopes = { "READ_SYSTEM", "READ_LIBRARY" };
	return credential;
}

} // namespace

ORBISLINK_TEST(credentials_are_kept_per_console)
{
	const std::string path = scratchFile("orbislink-test-nova-devices.json");
	NovaCredentialStore store(path);
	CHECK(!store.load("", "192.0.2.10").valid());
	CHECK(store.save(sample("192.0.2.10")));
	CHECK(store.save(sample("192.0.2.11")));
	NovaDeviceCredential changed = sample("192.0.2.10");
	changed.deviceId = "dev-ffff0000";
	CHECK(store.save(changed));
	CHECK_EQ(store.all().size(), static_cast<size_t>(2));

	const NovaDeviceCredential loaded = NovaCredentialStore(path).load("", "192.0.2.10");
	CHECK(loaded.valid());
	CHECK_EQ(loaded.deviceId, std::string("dev-ffff0000"));
	CHECK_EQ(loaded.grantedScopes.size(), static_cast<size_t>(2));

	CHECK(store.forget("", "192.0.2.10"));
	CHECK(!store.forget("", "192.0.2.10"));
	CHECK(!store.load("", "192.0.2.10").valid());
	CHECK(store.load("", "192.0.2.11").valid());
#ifndef _WIN32
	CHECK(std::filesystem::status(path).permissions()
		== (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
	std::filesystem::remove(path);
}

ORBISLINK_TEST(a_console_is_its_host_id_wherever_it_is)
{
	const std::string path = scratchFile("orbislink-test-nova-ids.json");
	NovaCredentialStore store(path);
	CHECK(store.save(sample("192.0.2.10", "test-host-a")));
	// The router gave it another address: still paired.
	NovaDeviceCredential moved = store.load("test-host-a", "192.0.2.20");
	CHECK(moved.valid());
	// Another console now has the old address: not that one's pairing.
	CHECK(!store.load("test-host-b", "192.0.2.10").valid());
	// The address is brought up to date, in the same entry.
	moved.address = "192.0.2.20";
	CHECK(store.save(moved));
	CHECK_EQ(store.all().size(), static_cast<size_t>(1));
	CHECK_EQ(store.load("test-host-a", "192.0.2.99").address, std::string("192.0.2.20"));

	// Paired before its host-id was known: found by address, and replaced
	// (not doubled) once saved with it.
	CHECK(store.save(sample("192.0.2.11")));
	NovaDeviceCredential known = store.load("test-host-c", "192.0.2.11");
	CHECK(known.valid());
	known.consoleId = "test-host-c";
	CHECK(store.save(known));
	CHECK_EQ(store.all().size(), static_cast<size_t>(2));

	CHECK(store.forget("test-host-a", "192.0.2.77"));
	CHECK(!store.load("test-host-a", "192.0.2.20").valid());
	CHECK(store.load("test-host-c", "192.0.2.11").valid());
	std::filesystem::remove(path);
}

#ifndef _WIN32
ORBISLINK_TEST(secret_files_are_owner_only_from_the_start)
{
	namespace fs = std::filesystem;
	const std::string path = scratchFile("orbislink-test-owner-only.json");
	// With no umask, a file made the ordinary way would be 0666. The final
	// file is the temporary one renamed (the same inode, never chmod-ed
	// after): 0600 here means it was 0600 before the secret was written.
	const mode_t mask = umask(0);
	CHECK(writeFileReplacing(path, "secret\n", true));
	CHECK(writeFileReplacing(path + ".plain", "x\n"));
	umask(mask);
	CHECK(fs::status(path).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
	CHECK((fs::status(path + ".plain").permissions() & fs::perms::others_read) != fs::perms::none);
	fs::remove(path);
	fs::remove(path + ".plain");
}
#endif

ORBISLINK_TEST(malformed_credentials_are_refused)
{
	const std::string path = scratchFile("orbislink-test-nova-bad.json");
	NovaCredentialStore store(path);
	NovaDeviceCredential bad = sample("192.0.2.10");
	bad.deviceSecret = std::string(64, 'G');
	CHECK(!store.save(bad));
	bad.deviceSecret = std::string(63, 'a');
	CHECK(!store.save(bad));
	bad = sample("");
	CHECK(!store.save(bad));
	CHECK(store.all().empty());
	std::filesystem::remove(path);
}

ORBISLINK_TEST(a_damaged_file_is_set_aside_before_the_next_pairing)
{
	const std::string path = scratchFile("orbislink-test-nova-damaged.json");
	CHECK(writeFileReplacing(path, "[{\"address\": \"192.0", true));
	NovaCredentialStore store(path);
	CHECK(store.save(sample("192.0.2.10")));
	CHECK_EQ(store.all().size(), static_cast<size_t>(1));
	const std::vector<DamagedFile> damaged = takeDamagedFiles();
	CHECK_EQ(damaged.size(), static_cast<size_t>(1));
	const std::filesystem::path aside = std::filesystem::path(path).parent_path() / damaged.front().keptAs;
	std::string kept;
	CHECK(readWholeFile(aside.u8string(), &kept) == FileRead::Ok);
	CHECK_EQ(kept, std::string("[{\"address\": \"192.0"));
#ifndef _WIN32
	CHECK(std::filesystem::status(aside).permissions()
		== (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
	// Rights do not stop root: a link to itself stops everyone.
	std::filesystem::rename(path, path + ".held");
	std::filesystem::create_symlink(path, path);
	CHECK(!store.save(sample("192.0.2.11")));
	std::filesystem::rename(path + ".held", path);
	CHECK(store.load("", "192.0.2.10").valid());
#endif
	std::filesystem::remove(aside);
	std::filesystem::remove(path);
}

ORBISLINK_TEST(the_secret_never_reaches_the_log)
{
	const std::string secret(64, 'b');
	const std::string json = redactSensitive(R"({"device_id":"dev-1","device_secret":")" + secret + R"("})");
	CHECK(json.find(secret) == std::string::npos);
	CHECK(json.find("dev-1") != std::string::npos);
	CHECK(redactSensitive("pairing_code=123456").find("123456") == std::string::npos);
}

TEST_MAIN()
