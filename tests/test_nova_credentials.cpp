// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The NOVA Bridge device credentials on disk: kept per console, refused when
// malformed, readable by this user only, and never readable in the log.

#include "orbislink/common/log.h"
#include "orbislink/nova/nova_credentials.h"
#include "test_support.h"

#include <cstdio>
#include <filesystem>
#include <string>

using namespace orbislink;

namespace {

std::string scratchFile(const char *name)
{
	const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
	std::filesystem::remove(path);
	return path.string();
}

NovaDeviceCredential sample(const std::string &address)
{
	NovaDeviceCredential credential;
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
	CHECK(!store.load("192.0.2.10").valid());
	CHECK(store.save(sample("192.0.2.10")));
	CHECK(store.save(sample("192.0.2.11")));
	NovaDeviceCredential changed = sample("192.0.2.10");
	changed.deviceId = "dev-ffff0000";
	CHECK(store.save(changed));
	CHECK_EQ(store.all().size(), static_cast<size_t>(2));

	const NovaDeviceCredential loaded = NovaCredentialStore(path).load("192.0.2.10");
	CHECK(loaded.valid());
	CHECK_EQ(loaded.deviceId, std::string("dev-ffff0000"));
	CHECK_EQ(loaded.grantedScopes.size(), static_cast<size_t>(2));

	CHECK(store.forget("192.0.2.10"));
	CHECK(!store.forget("192.0.2.10"));
	CHECK(!store.load("192.0.2.10").valid());
	CHECK(store.load("192.0.2.11").valid());
#ifndef _WIN32
	const auto perms = std::filesystem::status(path).permissions();
	CHECK((perms & (std::filesystem::perms::group_all | std::filesystem::perms::others_all))
		== std::filesystem::perms::none);
#endif
	std::filesystem::remove(path);
}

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

ORBISLINK_TEST(the_secret_never_reaches_the_log)
{
	const std::string secret(64, 'b');
	const std::string json = redactSensitive(R"({"device_id":"dev-1","device_secret":")" + secret + R"("})");
	CHECK(json.find(secret) == std::string::npos);
	CHECK(json.find("dev-1") != std::string::npos);
	CHECK(redactSensitive("pairing_code=123456").find("123456") == std::string::npos);
}

TEST_MAIN()
