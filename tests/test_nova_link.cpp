// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Pairing and login through NOVA-SDK, against the SDK's mock Bridge on a real
// WebSocket (127.0.0.1). Not a console: the mock is fixtures, nothing more.

#include "orbislink/nova/nova_link.h"
#include "test_support.h"

#include <nova/mock_bridge.hpp>

#include <algorithm>
#include <string>

using namespace orbislink;

namespace {

struct Bridge
{
	nova::mock::MockBridge bridge;
	uint16_t port = 0;

	Bridge() : bridge(config())
	{
		const nova::Result<std::uint16_t> bound = bridge.listen("127.0.0.1", 0);
		CHECK(bound.ok());
		port = bound.value();
	}

	static nova::mock::MockBridgeConfig config()
	{
		nova::mock::MockBridgeConfig config;
		config.fixtures_dir = NOVA_SDK_FIXTURES;
		config.pairing_code = "246810";
		config.rate_limits = false;
		return config;
	}
};

bool has(const std::vector<std::string> &list, const std::string &item)
{
	return std::find(list.begin(), list.end(), item) != list.end();
}

} // namespace

ORBISLINK_TEST(pairs_with_the_code_then_logs_in_and_reads_the_manifest)
{
	Bridge mock;
	NovaLink link;
	const NovaLinkResult begun = link.beginPairing("127.0.0.1", mock.port, "OrbisLink test");
	CHECK(begun.ok);
	CHECK(link.pairing());

	NovaDeviceCredential credential;
	const NovaLinkResult paired = link.completePairing("246810", &credential);
	CHECK(paired.ok);
	CHECK(credential.valid());
	CHECK_EQ(credential.address, std::string("127.0.0.1"));
	CHECK(has(credential.grantedScopes, "READ_SYSTEM"));
	CHECK(!link.pairing());

	NovaSessionInfo session;
	const NovaLinkResult logged = link.login("127.0.0.1", mock.port, credential, &session);
	CHECK(logged.ok);
	CHECK(!session.capabilities.empty());
	CHECK(has(session.grantedScopes, "MANAGE_JOBS")); // desktop default grant
	CHECK(!has(session.grantedScopes, "ADMIN_OPERATIONS")); // never by default
	// Who answered (PROVIDER.md §6.5): the hello's provider, and
	// system.getInfo's, which this pairing may call (READ_SYSTEM).
	CHECK_EQ(session.identity.helloProvider, std::string("mock"));
	CHECK_EQ(session.identity.infoProvider, std::string("mock"));
	CHECK_EQ(session.identity.protocolMajor, 1);
	// The manifest says supported, available and granted apart: at least one
	// capability is usable, and none is called usable without all three.
	bool anyUsable = false;
	for(const NovaCapability &capability : session.capabilities)
	{
		anyUsable = anyUsable || capability.usable();
		if(capability.usable())
			CHECK(capability.supported && capability.available && capability.granted);
	}
	CHECK(anyUsable);
}

ORBISLINK_TEST(a_wrong_code_is_refused_and_the_pairing_stays_open)
{
	Bridge mock;
	NovaLink link;
	CHECK(link.beginPairing("127.0.0.1", mock.port, "OrbisLink test").ok);
	NovaDeviceCredential credential;
	const NovaLinkResult wrong = link.completePairing("000000", &credential);
	CHECK(!wrong.ok);
	CHECK_EQ(wrong.code, std::string("UNAUTHENTICATED"));
	CHECK(!credential.valid());
	CHECK(link.pairing());
	CHECK(link.completePairing("246810", &credential).ok);
	CHECK(credential.valid());
}

ORBISLINK_TEST(a_credential_the_bridge_does_not_know_is_refused)
{
	Bridge mock;
	NovaDeviceCredential stranger;
	stranger.address = "127.0.0.1";
	stranger.deviceId = "dev-unknown";
	stranger.deviceSecret = std::string(64, 'c');
	NovaLink link;
	NovaSessionInfo session;
	const NovaLinkResult result = link.login("127.0.0.1", mock.port, stranger, &session);
	CHECK(!result.ok);
	CHECK_EQ(result.code, std::string("UNAUTHENTICATED"));
	CHECK(result.kind == provider::ErrorKind::AuthRequired); // PROVIDER.md §6.4
	CHECK(session.capabilities.empty());
}

ORBISLINK_TEST(no_bridge_is_a_transport_error)
{
	NovaLink link;
	const NovaLinkResult result = link.beginPairing("127.0.0.1", 1, "OrbisLink test", 1000);
	CHECK(!result.ok);
	CHECK_EQ(result.code, std::string("TRANSPORT_ERROR"));
	CHECK(result.kind == provider::ErrorKind::Unreachable);
	CHECK(!link.pairing());
	NovaDeviceCredential credential;
	CHECK(!link.completePairing("246810", &credential).ok);
}

TEST_MAIN()
