// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The console providers (src/orbislink/providers): each adapter against its
// payload's recorded interface (tests/fixtures/providers, anonymized), the
// router's choice and fallback, and the NovaProvider rules of NOVA-SDK's
// docs/PROVIDER.md. A payload whose answers change makes these fail here, not
// on the user's console. No real console is involved.

#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "orbislink/common/json.h"
#include "orbislink/common/log.h"
#include "orbislink/common/util.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/installer/error_codes.h"
#include "orbislink/net/curl_global.h"
#include "orbislink/providers/nexhen_queue.h"
#include "orbislink/providers/nova_rules.h"
#include "orbislink/providers/provider_router.h"
#include "test_support.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;
using namespace orbislink::provider;
using orbislink::test::FakeFtpServer;
using orbislink::test::FakeHttpServer;
using orbislink::test::closedPort;

namespace {

std::string fixture(const std::string &name)
{
	return std::string(PROVIDER_FIXTURES) + "/" + name;
}

ProviderTarget targetAt(uint16_t port, bool ps5 = false)
{
	ProviderTarget target;
	target.host = "127.0.0.1";
	target.ps5 = ps5;
	target.installerPort = port;
	target.timeoutMs = 2000;
	target.probeTimeoutMs = 1500;
	target.maxAttempts = 1;
	return target;
}

// One provider's report as a status check makes it: its installer asked,
// the jailbreak decided, then detect().
ProviderReport look(std::unique_ptr<ConsoleProvider> (*make)(const ProviderTarget &), const ProviderTarget &target,
	ProviderFacts facts = {})
{
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(make(target));
	return detectAll(target, providers, facts).front();
}

bool contains(const std::string &text, const std::string &part)
{
	return text.find(part) != std::string::npos;
}

// A provider whose report and answers the test sets.
class ScriptedInstaller : public InstallOnlyBackend
{
public:
	ScriptedInstaller() : InstallOnlyBackend("not offered") {}
	std::string name() const override { return "scripted"; }
	std::string endpoint() const override { return std::string(); }
	bool probe(std::string *) override
	{
		++probes;
		return true;
	}
	InstallerResult installDirect(const std::vector<std::string> &, InstallTaskHandle *) override
	{
		++installs;
		return answer;
	}
	InstallerResult taskProgress(int, TaskProgress *) override
	{
		++progress;
		return InstallerResult::success();
	}
	bool followsTasks() const override { return follows; }

	InstallerResult answer = InstallerResult::success();
	int probes = 0;
	int installs = 0;
	int progress = 0;
	bool follows = true;
};

class ScriptedProvider : public ConsoleProvider
{
public:
	ScriptedProvider(std::string id, Support install, Reach reach = Reach::Answered) : id_(std::move(id))
	{
		report = emptyReport(id_, id_);
		report.present = true;
		report.version = "1.0";
		CapabilityInfo &item = report.capabilities[Capability::Install];
		item.support = install;
		item.reach = reach;
		item.note = install == Support::Untested ? "not a version checked" : reach == Reach::Silent ? "silent" : "";
	}
	std::string id() const override { return id_; }
	std::string displayName() const override { return id_; }
	std::string versionsChecked() const override { return "1.0"; }
	ProviderReport detect(const ProviderFacts &) override { return report; }
	IInstallerBackend *installer() override { return &scripted; }
	bool tellsJailbreak() const override { return tells; }

	ProviderReport report;
	bool tells = false;
	ScriptedInstaller scripted;

private:
	std::string id_;
};

} // namespace

// ── vocabulary and the NovaProvider rules (PROVIDER.md) ──────────────────

ORBISLINK_TEST(vocabulary_is_the_sdk_s)
{
	CHECK_EQ(kAllCapabilities.size(), static_cast<size_t>(10));
	const char *names[] = { "install", "uninstall", "installQueue", "status", "events", "restMode", "klog", "saves",
		"files", "notify" };
	for(size_t i = 0; i < kAllCapabilities.size(); ++i)
		CHECK_EQ(std::string(toString(kAllCapabilities[i])), std::string(names[i]));
	CHECK_EQ(std::string(toString(Support::Untested)), std::string("untested"));
	CHECK_EQ(std::string(toString(ErrorKind::NotSupported)), std::string("notSupported"));
	CHECK_EQ(std::string(toString(ErrorKind::VersionUntested)), std::string("versionUntested"));
	CHECK_EQ(std::string(toString(ErrorKind::ProviderChanged)), std::string("providerChanged"));
	CHECK_EQ(std::string(toString(ErrorKind::AuthRequired)), std::string("authRequired"));
}

ORBISLINK_TEST(nova_tri_state_comes_from_the_manifest_only)
{
	// §6.2: absent or supported:false → unsupported; available and granted
	// are not even asked.
	CapabilityMap map = novaSupport({ { "system.status", true }, { "events", false } }, "0.1.0");
	CHECK_EQ(map.size(), static_cast<size_t>(10));
	CHECK(map[Capability::Status] == Support::Supported);
	CHECK(map[Capability::Events] == Support::Unsupported);
	CHECK(map[Capability::Install] == Support::Unsupported);
	CHECK(map[Capability::Klog] == Support::Unsupported);
	CHECK(novaSupport({}, "0.1.0")[Capability::Status] == Support::Unsupported);
	// A tested list without its version: untested; with it, or no list: supported.
	CHECK(novaSupport({ { "system.status", true } }, "0.1.0", { "0.2.0" })[Capability::Status] == Support::Untested);
	CHECK(novaSupport({ { "system.status", true } }, "0.2.0", { "0.2.0" })[Capability::Status] == Support::Supported);
	CHECK(novaSupport({ { "system.status", false } }, "0.1.0", { "0.2.0" })[Capability::Status]
		== Support::Unsupported);
}

ORBISLINK_TEST(nova_error_codes_map_to_kinds)
{
	// §6.4.
	CHECK(novaErrorKind("METHOD_NOT_FOUND") == ErrorKind::NotSupported);
	CHECK(novaErrorKind("CAPABILITY_UNSUPPORTED") == ErrorKind::NotSupported);
	CHECK(novaErrorKind("UNAUTHENTICATED") == ErrorKind::AuthRequired);
	CHECK(novaErrorKind("PERMISSION_DENIED") == ErrorKind::AuthRequired);
	CHECK(novaErrorKind("SESSION_EXPIRED") == ErrorKind::AuthRequired);
	CHECK(novaErrorKind("TRANSPORT_ERROR") == ErrorKind::Unreachable);
	CHECK(novaErrorKind("CANCELLED") == ErrorKind::Unreachable);
	CHECK(novaErrorKind("PROTOCOL_ERROR") == ErrorKind::ProviderChanged);
	CHECK(novaErrorKind("UNSUPPORTED_VERSION") == ErrorKind::ProviderChanged);
	CHECK(novaErrorKind("REPLAY_DETECTED") == ErrorKind::ProviderChanged);
	CHECK(novaErrorKind("CAPABILITY_UNAVAILABLE") == ErrorKind::Failed);
	CHECK(novaErrorKind("RATE_LIMITED") == ErrorKind::Failed);
	CHECK(novaErrorKind("DEADLINE_EXCEEDED") == ErrorKind::Failed);
}

ORBISLINK_TEST(nova_identity_is_checked_after_every_login)
{
	// §6.5: each value compared only when both are known.
	NovaIdentity first { "goldhen", "nova-runtime", 1 };
	CHECK(novaIdentityChange(first, first).empty());
	CHECK(novaIdentityChange(first, { "goldhen", "", 0 }).empty());
	CHECK(contains(novaIdentityChange(first, { "etahen", "nova-runtime", 1 }), "hello provider"));
	CHECK(contains(novaIdentityChange(first, { "goldhen", "other", 1 }), "provider.id"));
	CHECK(contains(novaIdentityChange(first, { "goldhen", "nova-runtime", 2 }), "protocol major"));
	CHECK_EQ(novaVersionMajor("1.0"), 1);
	CHECK_EQ(novaVersionMajor("12"), 12);
	CHECK_EQ(novaVersionMajor("1a.0"), 0);
	CHECK_EQ(novaVersionMajor(""), 0);
}

ORBISLINK_TEST(providers_come_in_the_router_s_order)
{
	const auto providers = makeConsoleProviders(targetAt(12800));
	std::vector<std::string> ids;
	for(const auto &provider : providers)
		ids.push_back(provider->id());
	CHECK(ids == std::vector<std::string>({ "nova", "goldhen", "nexhen", "etahen", "prospero", "generic" }));
	for(const auto &provider : providers)
		CHECK(!provider->displayName().empty());
	// The listing the settings and the credits show: the same order, and the
	// versions checked for each payload (Generic has none).
	const std::vector<ProviderListing> listing = listConsoleProviders();
	CHECK_EQ(listing.size(), ids.size());
	for(size_t i = 0; i < listing.size(); ++i)
	{
		CHECK_EQ(listing[i].id, ids[i]);
		CHECK_EQ(listing[i].versionsChecked.empty(), listing[i].id == "generic");
	}
}

// ── GoldHEN · Remote Package Installer (goldhen_rpi.json) ────────────────

ORBISLINK_TEST(rpi_install_sends_the_expected_body)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("goldhen_rpi.json")));
	CHECK(server.start());
	auto provider = makeGoldHenRpiProvider(targetAt(server.port()));
	IInstallerBackend &rpi = *provider->installer();
	InstallTaskHandle handle;
	CHECK(rpi.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, 7);
	CHECK_EQ(handle.title, std::string("Example Game"));
	CHECK_EQ(server.lastPath(), std::string("/api/install"));
	const Json sent = Json::parse(server.lastBody());
	CHECK_EQ(sent["type"].toString(), std::string("direct"));
	CHECK_EQ(sent["packages"].size(), static_cast<size_t>(1));
	CHECK_EQ(sent["packages"].at(0).toString(), std::string("http://192.0.2.10:8765/f/abc/game.pkg"));
	CHECK(rpi.followsTasks());
	CHECK(!rpi.installsFromConsole());
}

// Three tries, some seconds between them: not once the queue is to stop, or its install cancelled.
ORBISLINK_TEST(rpi_is_not_asked_again_by_work_that_is_over)
{
	ProviderTarget target = targetAt(closedPort());
	target.maxAttempts = 3;
	target.backoffBaseMs = 1000;
	auto provider = makeGoldHenRpiProvider(target);
	const std::atomic<bool> over { true };
	endThisThreadsWorkWhen(&over);
	const int64_t before = monotonicMillis();
	const InstallerResult result = provider->installer()->stopTask(1);
	const int64_t took = monotonicMillis() - before;
	endThisThreadsWorkWhen(nullptr);
	CHECK(result.kind == ErrorKind::Unreachable);
	CHECK(took < 3000); // on Windows, a closed port takes two to say so
}

// Nor with an address that is not this PC's any more: the queue asks with the new one. The first time it goes as it was given.
ORBISLINK_TEST(rpi_is_not_asked_again_for_a_package_that_moved)
{
	ProviderTarget target = targetAt(closedPort());
	target.maxAttempts = 3;
	target.backoffBaseMs = 1;
	for(const bool moved : { true, false })
	{
		int looked = 0;
		InstallTaskHandle handle;
		handle.moved = [&]() { ++looked; return moved; };
		CHECK(makeGoldHenRpiProvider(target)->installer()->installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).kind == ErrorKind::Unreachable);
		CHECK_EQ(looked, moved ? 1 : 2);
	}
}

ORBISLINK_TEST(rpi_console_errors_are_described)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("goldhen_rpi.json")));
	CHECK(server.start());
	auto provider = makeGoldHenRpiProvider(targetAt(server.port()));
	IInstallerBackend &rpi = *provider->installer();
	InstallTaskHandle handle;

	server.prefer("install_no_space");
	InstallerResult result = rpi.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK(!result.ok);
	CHECK(result.kind == ErrorKind::Failed);
	CHECK_EQ(result.errorCode, 0x8002001Cu);
	CHECK(contains(result.message, "Not enough space"));
	CHECK(isOutOfSpaceError(result.errorCode));

	FakeHttpServer duplicated;
	CHECK(duplicated.serveFixture(fixture("goldhen_rpi.json")));
	duplicated.prefer("install_duplicated");
	CHECK(duplicated.start());
	auto other = makeGoldHenRpiProvider(targetAt(duplicated.port()));
	result = other->installer()->installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK_EQ(result.errorCode, kBgftTaskDuplicated);
	CHECK(contains(result.message, "TASK_DUPLICATED"));
	CHECK(contains(result.message, "0x80990015"));
	CHECK(!isOutOfSpaceError(result.errorCode));

	// An unknown code shows in hexadecimal.
	result = rpi.uninstallGame("CUSA00001");
	CHECK(!result.ok);
	CHECK(contains(result.message, "0x80FF1234"));
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_game"));

	// The other failure shape: its own words.
	FakeHttpServer bad;
	CHECK(bad.serveFixture(fixture("goldhen_rpi.json")));
	bad.prefer("install_bad_request");
	CHECK(bad.start());
	auto third = makeGoldHenRpiProvider(targetAt(bad.port()));
	result = third->installer()->installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK_EQ(result.message, std::string("example error text"));
}

ORBISLINK_TEST(rpi_reads_hexadecimal_replies)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("goldhen_rpi.json")));
	CHECK(server.start());
	auto provider = makeGoldHenRpiProvider(targetAt(server.port()));
	IInstallerBackend &rpi = *provider->installer();

	bool exists = false;
	int64_t size = -1;
	CHECK(rpi.isExists("CUSA00001", &exists, &size).ok);
	CHECK(exists);
	CHECK_EQ(size, 0x1A2B3C);
	CHECK_EQ(Json::parse(server.lastBody())["title_id"].toString(), std::string("CUSA00001"));

	TaskProgress progress;
	CHECK(rpi.taskProgress(7, &progress).ok);
	CHECK_EQ(progress.lengthTotal, 0x100000);
	CHECK_EQ(progress.transferredTotal, 0x80000);
	CHECK_EQ(progress.restSecTotal, 30u);
	CHECK(!progress.finished());
	CHECK_EQ(server.lastPath(), std::string("/api/get_task_progress"));
	CHECK_EQ(Json::parse(server.lastBody())["task_id"].toInt(), 7);

	int taskId = -1;
	CHECK(rpi.findTask("EP0000-CUSA00001_00-EXAMPLE000000000", TaskSubType::Game, &taskId).ok);
	CHECK_EQ(taskId, 3);
	CHECK_EQ(Json::parse(server.lastBody())["sub_type"].toInt(), 6); // Game, in its README

	CHECK(rpi.pauseTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/pause_task"));
	CHECK(rpi.resumeTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/resume_task"));
	CHECK(rpi.stopTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/stop_task"));
	CHECK(rpi.unregisterTask(1).ok);
	CHECK_EQ(server.lastPath(), std::string("/api/unregister_task"));
	CHECK(rpi.uninstallPatch("CUSA00001").ok);
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_patch"));
	CHECK(rpi.uninstallAdditionalContent("EP0000-CUSA00001_00-EXAMPLEDLC000001").ok);
	CHECK_EQ(server.lastPath(), std::string("/api/uninstall_ac"));
}

ORBISLINK_TEST(a_reply_that_is_not_the_rpi_api_is_explained_not_parsed)
{
	// The A5 report: an installer port answering 405/404 in plain text (here
	// nexHEN's package server) gave "invalid literal (position 0)". It is a
	// readable "does not offer the API", and the provider has changed.
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	CHECK(server.start());
	auto provider = makeGoldHenRpiProvider(targetAt(server.port()));
	bool exists = true;
	const InstallerResult result = provider->installer()->isExists("CUSA00001", &exists, nullptr);
	CHECK(!result.ok);
	CHECK(result.kind == ErrorKind::ProviderChanged);
	CHECK(contains(result.message, "does not offer the Remote Package Installer API"));
	CHECK(contains(result.message, "(HTTP 404)"));
	CHECK(!contains(result.message, "invalid literal"));
	CHECK(!contains(result.message, "position 0"));

	// The same with a 405 to the probe.
	FakeHttpServer refusing;
	refusing.setHandler([](const std::string &, const std::string &, const std::string &) {
		return FakeHttpServer::Answer { 405, "This request must be a POST", "text/plain", false };
	});
	CHECK(refusing.start());
	auto other = makeGoldHenRpiProvider(targetAt(refusing.port()));
	TaskProgress progress;
	const InstallerResult polled = other->installer()->taskProgress(3, &progress);
	CHECK(polled.kind == ErrorKind::ProviderChanged);
	CHECK(contains(polled.message, "(HTTP 405)"));
	CHECK(!look(makeGoldHenRpiProvider, targetAt(refusing.port())).present);
}

ORBISLINK_TEST(no_call_shows_the_json_parser_s_words_for_a_405)
{
	// Regression guard for A5: the old RPI client fed any reply body to the
	// JSON parser and showed its error. nexHEN's 405 text, to every method
	// and route, must never come out as "invalid literal (position 0)" from
	// any call of any adapter or the router.
	FakeHttpServer server;
	server.setHandler([](const std::string &, const std::string &, const std::string &) {
		return FakeHttpServer::Answer { 405, "This request must be a POST", "text/plain", false };
	});
	CHECK(server.start());
	const ProviderTarget target = targetAt(server.port());
	auto rpi = makeGoldHenRpiProvider(target);
	auto nexhen = makeNexHenProvider(target);
	ProviderRouter router(target);
	for(IInstallerBackend *installer : { rpi->installer(), nexhen->installer(),
			static_cast<IInstallerBackend *>(&router) })
	{
		bool exists = false;
		int64_t size = 0;
		int taskId = -1;
		InstallTaskHandle handle;
		TaskProgress progress;
		const std::vector<InstallerResult> results = {
			installer->installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle),
			installer->installFromReferenceJson("http://192.0.2.10:8765/f/abc/ref.json", &handle),
			installer->isExists("CUSA00001", &exists, &size),
			installer->taskProgress(1, &progress),
			installer->findTask("EP0000-CUSA00001_00-EXAMPLE000000000", TaskSubType::Game, &taskId),
			installer->startTask(1), installer->stopTask(1), installer->pauseTask(1), installer->resumeTask(1),
			installer->unregisterTask(1), installer->uninstallGame("CUSA00001"),
			installer->uninstallPatch("CUSA00001"),
			installer->uninstallAdditionalContent("EP0000-CUSA00001_00-EXAMPLEDLC000001"),
			installer->uninstallTheme("EP0000-CUSA00001_00-EXAMPLETHEME0001"),
		};
		for(const InstallerResult &result : results)
		{
			CHECK(!result.ok);
			CHECK(!result.message.empty());
			CHECK(!contains(result.message, "invalid literal"));
			CHECK(!contains(result.message, "position"));
		}
		std::string detail;
		installer->probe(&detail);
		CHECK(!contains(detail, "invalid literal"));
	}
}

ORBISLINK_TEST(rpi_not_answering_is_unreachable)
{
	auto provider = makeGoldHenRpiProvider(targetAt(closedPort()));
	const InstallerResult result = provider->installer()->isExists("CUSA00001", nullptr, nullptr);
	CHECK(!result.ok);
	CHECK(result.unavailable());
	CHECK(contains(result.message, "Remote installer unavailable"));
	CHECK(!provider->installer()->probe(nullptr));
}

ORBISLINK_TEST(goldhen_is_detected_by_its_api_or_by_what_ftp_says)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("goldhen_rpi.json")));
	CHECK(server.start());
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = 2121;
	facts.ftpGreeting = "220 GoldHEN v2.4b18 FTP Server ready.";

	ProviderReport report = look(makeGoldHenRpiProvider, targetAt(server.port()), facts);
	CHECK(report.present);
	CHECK_EQ(report.version, std::string("2.4b18"));
	CHECK(report.offers(Capability::Install));
	CHECK(report.offers(Capability::Uninstall));
	CHECK(report.offers(Capability::InstallQueue));
	CHECK_EQ(report.info(Capability::Install).port, server.port());
	CHECK_EQ(report.info(Capability::Klog).port, static_cast<uint16_t>(3232));
	CHECK(report.info(Capability::Files).reach == Reach::Answered);
	CHECK(report.info(Capability::Notify).support == Support::Unsupported);
	CHECK_EQ(report.capabilities.size(), static_cast<size_t>(10));

	// Its installer closed: still GoldHEN (its greeting), the install supported
	// but silent, and why.
	report = look(makeGoldHenRpiProvider, targetAt(closedPort()), facts);
	CHECK(report.present);
	CHECK(report.info(Capability::Install).support == Support::Supported);
	CHECK(report.info(Capability::Install).reach == Reach::Silent);
	CHECK(!report.offers(Capability::Install));
	CHECK(contains(report.info(Capability::Install).note, "open it on the console"));

	// Something else on its port.
	FakeHttpServer nexHen;
	CHECK(nexHen.serveFixture(fixture("nexhen.json")));
	CHECK(nexHen.start());
	report = look(makeGoldHenRpiProvider, targetAt(nexHen.port()), facts);
	CHECK(contains(report.info(Capability::Install).note, "not accepted (HTTP 404)"));

	// Its folder in /data says it when the greeting does not.
	facts.ftpGreeting = "220 FTP ready";
	facts.jailbreak = tellJailbreak({ false, false, false, false, facts.ftpGreeting, 2121, { "GoldHEN" } });
	report = makeGoldHenRpiProvider(targetAt(closedPort()))->detect(facts);
	CHECK(report.present);
	CHECK(contains(report.detectedBy, "folder"));

	// Nothing: not there.
	CHECK(!look(makeGoldHenRpiProvider, targetAt(closedPort()), facts).present);
}

// ── nexHEN (nexhen.json) ──────────────────────────────────────────────────

ORBISLINK_TEST(nexhen_installs_by_target_and_follows_its_queue)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	CHECK(server.start());
	auto provider = makeNexHenProvider(targetAt(server.port()));

	const ProviderReport report = look(makeNexHenProvider, targetAt(server.port()));
	CHECK(report.present);
	CHECK(report.version.empty()); // it does not say it
	CHECK(report.offers(Capability::Install));
	CHECK(report.offers(Capability::InstallQueue));
	CHECK(report.info(Capability::Uninstall).support == Support::Unsupported);
	CHECK(contains(report.info(Capability::Uninstall).note, "Open the Remote Package Installer on the PS4"));

	IInstallerBackend &nexHen = *provider->installer();
	InstallTaskHandle handle;
	CHECK(nexHen.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, -1); // its queue does not list it yet: followed by its target
	CHECK_EQ(Json::parse(server.lastBodyTo("/api/install"))["target"].toString(),
		std::string("http://192.0.2.10:8765/f/abc/game.pkg"));
	CHECK(nexHen.followsTasks());

	server.prefer("state_uploading");
	TaskProgress progress;
	CHECK(nexHen.taskProgress(-1, &progress).ok);
	CHECK_EQ(progress.transferredTotal, static_cast<int64_t>(40));
	CHECK_EQ(progress.lengthTotal, static_cast<int64_t>(100));
	CHECK(!progress.finished());

	server.prefer("state_done");
	progress = TaskProgress();
	CHECK(nexHen.taskProgress(-1, &progress).ok);
	CHECK(progress.finished());
	CHECK(progress.errorText.empty());

	// What it does not do is said at once, without asking it (PROVIDER.md §3).
	const int asked = server.requests();
	const InstallerResult exists = nexHen.isExists("CUSA00001", nullptr, nullptr);
	CHECK(exists.kind == ErrorKind::NotSupported);
	CHECK(contains(exists.message, "nexHEN does not offer the Remote Package Installer API"));
	CHECK_EQ(server.requests(), asked);
}

ORBISLINK_TEST(nexhen_errors_are_its_own_words)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	server.prefer("install_refused");
	server.prefer("state_error");
	CHECK(server.start());
	auto provider = makeNexHenProvider(targetAt(server.port()));
	InstallTaskHandle handle;
	const InstallerResult refused = provider->installer()->installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK(!refused.ok);
	CHECK(refused.kind == ErrorKind::Failed);
	CHECK_EQ(refused.message, std::string("nexHEN refused the install: example refusal text"));
}

ORBISLINK_TEST(nexhen_install_error_reaches_the_progress)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	CHECK(server.start());
	auto provider = makeNexHenProvider(targetAt(server.port()));
	InstallTaskHandle handle;
	CHECK(provider->installer()->installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
	server.prefer("state_error");
	TaskProgress progress;
	CHECK(provider->installer()->taskProgress(-1, &progress).ok);
	CHECK(contains(progress.errorText, "install failed 0x80990085"));
}

ORBISLINK_TEST(nexhen_says_which_installs_wait)
{
	for(const std::string state : { "waiting", "paused", "installing", "done" })
	{
		FakeHttpServer server;
		server.setHandler([state](const std::string &, const std::string &, const std::string &) {
			return FakeHttpServer::Answer { 200, R"({"items":[{"id":7,"state":")" + state + R"("}]})", "application/json", false };
		});
		CHECK(server.start());
		TaskProgress progress;
		CHECK(makeNexHenProvider(targetAt(server.port()))->installer()->taskProgress(7, &progress).ok);
		CHECK_EQ(progress.waiting, state == "waiting" || state == "paused");
	}
}

ORBISLINK_TEST(a_path_is_not_asked_for_once_cancelled_as_the_installer_was_looked_for)
{
	FakeHttpServer server;
	std::atomic<bool> cancelled { false };
	std::atomic<int> asked { 0 };
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		cancelled = true; // while the console is looked at
		asked += path == "/api/install" ? 1 : 0;
		return FakeHttpServer::Answer { 200, path == "/api/install" ? R"({"status":"success"})" : R"({"items":[]})", "application/json", false };
	});
	CHECK(server.start());
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(makeNexHenProvider(targetAt(server.port(), true)));
	ProviderRouter router(std::move(providers), true);
	InstallTaskHandle handle;
	endThisThreadsWorkWhen(&cancelled);
	const InstallerResult refused = router.installDirect({ "/data/pkg/a.pkg" }, &handle);
	endThisThreadsWorkWhen(nullptr);
	CHECK(cancelled);
	CHECK(!refused.ok);
	CHECK_EQ(asked.load(), 0);
	CHECK(router.installDirect({ "/data/pkg/a.pkg" }, &handle).ok);
	CHECK_EQ(asked.load(), 1);
}

// What nexHEN v1.50 says on a PS5 of an install that it no longer follows, by its source.
ORBISLINK_TEST(nexhen_on_a_ps5_says_done_and_error_of_installs_that_go_on)
{
	struct { const char *state, *msg; bool goesOn, notStarted, finished; } const cases[] = {
		{ "done", "", false, false, true },
		{ "done", "Handed to console - watch Downloads for progress", true, false, false },
		{ "error", "No install progress reported", true, false, false },
		{ "error", "Lost track of install", true, false, false },
		{ "error", "Update not confirmed - check Downloads", true, false, false },
		{ "error", "Install failed to start", false, true, false },
		{ "error", "Conflicts with installed title (0x80990088)", false, false, false },
		{ "installing", "", false, false, false }, // all of it downloaded, and not installed yet
	};
	for(const auto &one : cases)
		for(const bool ps5 : { true, false })
		{
			FakeHttpServer server;
			server.setHandler([&one](const std::string &, const std::string &, const std::string &) {
				return FakeHttpServer::Answer { 200, std::string(R"({"items":[{"id":7,"target":"/data/pkg/a.pkg","sent":90,"size":90,"state":")")
					+ one.state + R"(","msg":")" + one.msg + R"("}]})", "application/json", false };
			});
			CHECK(server.start());
			TaskProgress progress;
			CHECK(makeNexHenProvider(targetAt(server.port(), ps5))->installer()->taskProgress(7, &progress).ok);
			CHECK_EQ(progress.handedOver, ps5 && one.goesOn);
			CHECK_EQ(progress.notStarted, ps5 && one.notStarted);
			CHECK_EQ(progress.errorText.empty(), std::string(one.state) != "error" || progress.handedOver);
			if(ps5)
				CHECK_EQ(progress.finished(), one.finished);
		}
}

ORBISLINK_TEST(a_ps5_is_given_a_path_of_its_disk_as_it_names_it)
{
	struct { bool ps5; const char *asked, *sent; } const cases[] = {
		{ true, "/data/pkg/a.pkg", "/user/data/pkg/a.pkg" },
		{ true, "/user/data/pkg/a.pkg", "/user/data/pkg/a.pkg" },
		{ true, "/mnt/usb0/a.pkg", "/mnt/usb0/a.pkg" },
		{ false, "/data/pkg/a.pkg", "/data/pkg/a.pkg" },
		{ false, "/user/data/pkg/a.pkg", "/user/data/pkg/a.pkg" },
	};
	for(const auto &one : cases)
	{
		const std::string sent = one.sent;
		FakeHttpServer server;
		server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
			return FakeHttpServer::Answer { 200, path == "/api/install" ? std::string(R"({"status":"success"})")
				: R"({"items":[{"id":3,"target":")" + sent + R"(","state":"error","msg":"Install failed to start"}]})",
				"application/json", false };
		});
		CHECK(server.start());
		test::FakeFtpServer ftp;
		CHECK(ftp.start());
		ftp.makeFolder("/data/nexHEN/logs");
		ftp.putFile("/data/nexHEN/logs/daemon.txt", "[PKG] InstallByPackage failed for " + sent + ": 0x80B2150F\n");
		ProviderFacts facts;
		facts.ftpOk = true;
		facts.ftpPort = ftp.port();
		facts.jailbreak.name = "nexHEN";
		const auto first = makeNexHenProvider(targetAt(server.port(), one.ps5));
		first->detect(facts);
		InstallTaskHandle handle;
		CHECK(first->installer()->installDirect({ one.asked }, &handle).ok);
		CHECK_EQ(server.lastBodyTo("/api/install"), "{\"target\":\"" + sent + "\"}");
		CHECK_EQ(handle.taskId, 3);
		const auto later = makeNexHenProvider(targetAt(server.port(), one.ps5)); // the app opened again
		CHECK_EQ(later->installer()->followAgain(3, one.asked).ok, one.ps5); // a PS4's that failed is not
		for(const auto &provider : { first.get(), later.get() })
		{
			TaskProgress progress;
			CHECK(provider->installer()->taskProgress(3, &progress).ok);
			CHECK_EQ(static_cast<uint32_t>(progress.errorResult), 0x80B2150Fu);
		}
	}
}

ORBISLINK_TEST(a_number_of_nexhen_on_a_ps5_is_ours_only_with_what_it_was_given_for)
{
	FakeHttpServer server;
	std::mutex mutex;
	std::string listed = "/user/data/pkg/ours.pkg", state = "installing";
	std::vector<std::string> acted;
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		std::lock_guard<std::mutex> lock(mutex);
		if(path == "/api/install")
			return FakeHttpServer::Answer { 200, R"({"status":"success"})", "application/json", false };
		if(path != "/state")
			acted.push_back(path);
		return FakeHttpServer::Answer { 200, R"({"items":[{"id":1,"target":")" + listed + R"(","state":")" + state + R"("}]})",
			"application/json", false };
	});
	CHECK(server.start());
	const auto say = [&](const std::string &what, const std::string &how) {
		std::lock_guard<std::mutex> lock(mutex);
		listed = what;
		state = how;
	};
	const auto provider = makeNexHenProvider(targetAt(server.port(), true));
	IInstallerBackend &nexHen = *provider->installer();
	InstallTaskHandle handle;
	CHECK(nexHen.installDirect({ "/data/pkg/ours.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, 1);
	TaskProgress progress;
	CHECK(nexHen.taskProgress(1, &progress).ok);
	// It restarted, and its first number is another device's install now.
	say("/data/pkg/other.pkg", "done");
	CHECK(!nexHen.taskProgress(1, &progress).ok);
	CHECK(!nexHen.stopTask(1).ok);
	CHECK(acted.empty());

	// The app opened again: only that number, for that path; one that failed says why.
	const auto later = makeNexHenProvider(targetAt(server.port(), true));
	CHECK(!later->installer()->followAgain(1, "/data/pkg/ours.pkg").ok);
	say("/data/pkg/ours.pkg", "error"); // as the versions before gave it
	CHECK(later->installer()->followAgain(1, "/data/pkg/ours.pkg").ok);
	CHECK(later->installer()->taskProgress(1, &progress).ok);
	CHECK(!progress.errorText.empty());
	CHECK(!makeNexHenProvider(targetAt(server.port()))->installer()->followAgain(1, "/data/pkg/ours.pkg").ok); // a PS4's, not
	say("/user/data/pkg/ours.pkg", "done");
	CHECK(!later->installer()->followAgain(2, "/data/pkg/ours.pkg").ok);
	CHECK(later->installer()->followAgain(1, "/data/pkg/ours.pkg").ok);
	CHECK(later->installer()->taskProgress(1, &progress).ok);
	CHECK(progress.finished());

	// Told to cancel, it is not told to forget it before it did.
	CHECK(later->installer()->stopTask(1).ok);
	CHECK(later->installer()->unregisterTask(1).ok);
	CHECK_EQ(acted.size(), static_cast<size_t>(1));
	CHECK_EQ(acted.at(0), std::string("/cancel?id=1"));
}

ORBISLINK_TEST(nexhen_queue_in_another_shape_is_another_provider)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	server.prefer("state_other_shape");
	CHECK(server.start());
	auto provider = makeNexHenProvider(targetAt(server.port()));
	// Not detected (§1: the answer is not this provider)...
	CHECK(!look(makeNexHenProvider, targetAt(server.port())).present);
	// ...and at call time a changed provider, in words.
	TaskProgress progress;
	const InstallerResult polled = provider->installer()->taskProgress(-1, &progress);
	CHECK(polled.kind == ErrorKind::ProviderChanged);
	CHECK(contains(polled.message, "not nexHEN's package server"));
}

ORBISLINK_TEST(nexhen_follows_an_install_by_its_id)
{
	// nexHEN's reply to /api/install has no id: the item is found by target
	// once, then followed by its id, even when a later answer leaves the
	// target out. An install by address counts no bytes, only pct.
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	server.prefer("state_installing_by_url");
	CHECK(server.start());
	auto provider = makeNexHenProvider(targetAt(server.port()));
	IInstallerBackend &nexHen = *provider->installer();
	InstallTaskHandle handle;
	CHECK(nexHen.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, 7);

	TaskProgress progress;
	CHECK(nexHen.taskProgress(7, &progress).ok);
	CHECK_EQ(progress.lengthTotal, static_cast<int64_t>(0));
	CHECK(progress.reportedPercent > 37.4 && progress.reportedPercent < 37.6);
	CHECK(!progress.finished());

	// v1.50 says the speed too: the rest reads the same.
	server.prefer("state_installing_v150");
	progress = TaskProgress();
	CHECK(nexHen.taskProgress(7, &progress).ok);
	CHECK(progress.reportedPercent > 37.4 && progress.reportedPercent < 37.6);
	CHECK(!progress.finished());
	CHECK(contains(provider->versionsChecked(), "v1.50"));

	server.prefer("state_id_only");
	progress = TaskProgress();
	CHECK(nexHen.taskProgress(7, &progress).ok);
	CHECK(progress.reportedPercent > 49.9 && progress.reportedPercent < 50.1);

	// A state it may add later: not an error, not finished.
	server.prefer("state_unknown_state");
	progress = TaskProgress();
	CHECK(nexHen.taskProgress(7, &progress).ok);
	CHECK(progress.errorText.empty());
	CHECK(!progress.finished());

	server.prefer("state_done_by_url");
	progress = TaskProgress();
	CHECK(nexHen.taskProgress(7, &progress).ok);
	CHECK(progress.finished());

	// Another id is not this install.
	CHECK(!nexHen.taskProgress(8, &progress).ok);
}

ORBISLINK_TEST(nexhen_queue_commands_are_posts_by_id)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	CHECK(server.start());
	const ProviderTarget target = targetAt(server.port());
	auto provider = makeNexHenProvider(target);
	IInstallerBackend &nexHen = *provider->installer();
	const std::vector<std::pair<InstallerResult (IInstallerBackend::*)(int), std::string>> commands = {
		{ &IInstallerBackend::pauseTask, "/pause?id=7" }, { &IInstallerBackend::resumeTask, "/resume?id=7" },
		{ &IInstallerBackend::stopTask, "/cancel?id=7" }, { &IInstallerBackend::startTask, "/retry?id=7" },
		{ &IInstallerBackend::unregisterTask, "/remove?id=7" },
	};
	for(const auto &command : commands)
	{
		CHECK((nexHen.*command.first)(7).ok);
		CHECK_EQ(server.lastMethod(), std::string("POST"));
		CHECK_EQ(server.lastPath(), command.second);
	}

	// The queue as it answers.
	NexHenQueue queue;
	CHECK(nexHenQueueAction(target, "pause", 7, &queue).ok);
	CHECK_EQ(queue.items.size(), static_cast<size_t>(1));
	CHECK_EQ(queue.items[0].state, std::string("paused"));
	CHECK(nexHenQueueAction(target, "clear", -1, &queue).ok);
	CHECK_EQ(server.lastPath(), std::string("/clear"));
	CHECK(nexHenQueueAction(target, "remove", 7, &queue).ok);
	CHECK(queue.items.empty());

	// Nothing else is sent.
	const int asked = server.requests();
	CHECK(nexHenQueueAction(target, "toggle-delete", 7, &queue).kind == ErrorKind::NotSupported);
	CHECK_EQ(server.requests(), asked);
}

ORBISLINK_TEST(nexhen_is_never_sent_a_get_it_refuses)
{
	// Its server refuses a GET to anything but / and /state with 405: no
	// call of the app, through its adapter or the router, may send one.
	std::mutex mutex;
	std::vector<std::string> refused;
	FakeHttpServer server;
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &) {
		const std::string state = R"({"deleteAfter":false,"items":[{"id":7,"label":"game.pkg",)"
			R"("target":"http://192.0.2.10:8765/f/abc/game.pkg","state":"installing","sent":0,"size":0,"pct":10.0,"msg":""}]})";
		if(path == "/state")
			return FakeHttpServer::Answer { 200, state };
		if(method == "GET" && path != "/")
		{
			std::lock_guard<std::mutex> lock(mutex);
			refused.push_back(path);
			return FakeHttpServer::Answer { 405, R"({"status":"fail","error":"This request must be a POST"})" };
		}
		if(method == "GET")
			return FakeHttpServer::Answer { 200, "<html></html>", "text/html" };
		if(path == "/api/install")
			return FakeHttpServer::Answer { 200, R"({"status":"success","message":"Queued","already_queued":false})" };
		for(const char *route : { "/pause", "/resume", "/cancel", "/retry", "/remove", "/clear" })
			if(path.rfind(route, 0) == 0)
				return FakeHttpServer::Answer { 200, state };
		return FakeHttpServer::Answer { 404, "not found", "text/plain" };
	});
	CHECK(server.start());
	for(const bool ps5 : { false, true })
	{
		const ProviderTarget target = targetAt(server.port(), ps5);
		ProviderRouter router(target);
		CHECK(router.probe(nullptr));
		CHECK_EQ(router.pick(Capability::Install), std::string("nexhen"));
		InstallTaskHandle handle;
		CHECK(router.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
		CHECK_EQ(handle.taskId, 7);
		TaskProgress progress;
		CHECK(router.taskProgress(handle.taskId, &progress).ok);
		bool exists = false;
		router.isExists("CUSA00001", &exists, nullptr);
		CHECK(router.pauseTask(7).ok);
		CHECK(router.resumeTask(7).ok);
		CHECK(router.stopTask(7).ok);
		CHECK(router.unregisterTask(7).ok);
		CHECK(router.startTask(7).ok);
		NexHenQueue queue;
		CHECK(readNexHenQueue(target, &queue).ok);
		CHECK(nexHenQueueAction(target, "clear", -1, &queue).ok);
	}
	std::lock_guard<std::mutex> lock(mutex);
	for(const std::string &path : refused)
		std::fprintf(stderr, "  refused GET %s\n", path.c_str());
	CHECK(refused.empty());
}

ORBISLINK_TEST(nexhen_queue_fields_are_optional_but_id_and_state)
{
	NexHenQueue queue;
	CHECK(parseNexHenQueue(R"({"items":[]})", &queue));
	CHECK(parseNexHenQueue(R"({"items":[{"id":3,"state":"something new"}]})", &queue));
	CHECK_EQ(queue.items.at(0).state, std::string("something new"));
	CHECK(queue.items.at(0).target.empty());
	CHECK(!parseNexHenQueue(R"({"items":[{"label":"x","state":"done"}]})", &queue));
	CHECK(!parseNexHenQueue(R"({"items":[{"id":1,"progress":0.4}]})", &queue));
	CHECK(!parseNexHenQueue("This request must be a POST", &queue));
	CHECK(!parseNexHenQueue(R"({"status":"fail","error":"x"})", &queue));
}

ORBISLINK_TEST(nexhen_version_is_read_from_its_log_lines)
{
	CHECK_EQ(nexHenVersionInLog("[12:00:00] [Boot] nexHEN PS4 v1.05 build 63 starting\n"), std::string("v1.05 build 63"));
	CHECK_EQ(nexHenVersionInLog("[Daemon] v1.05 build 63 starting; IPC ports 9028 and 9030 (local)\n"
								"other line\n[Daemon] v1.10 build 75 starting; IPC ports 9028 and 9030 (local)\n"),
		std::string("v1.10 build 75"));
	CHECK(nexHenVersionInLog("[PKG] Queued /data/pkg/game.pkg\n").empty());
	CHECK(nexHenVersionInLog("").empty());

	const std::string log = "[PKG] InstallByPackage failed for http://192.0.2.10:8765/f/abc/game.pkg: 0x80B2150F\n"
		"[PKG] InstallByPackage failed for http://192.0.2.10:8765/f/abc/game.pkg: 0x80B21104\n[PKG] Queued /data/a.pkg\n";
	CHECK_EQ(nexHenRefusalInLog(log, "http://192.0.2.10:8765/f/abc/game.pkg"), 0x80B21104u);
	CHECK_EQ(nexHenRefusalInLog(log, "/data/a.pkg"), 0u);
}

ORBISLINK_TEST(nexhen_version_is_read_once_while_it_answers)
{
	std::atomic<int> logins { 0 };
	FakeFtpServer ftp;
	FakeFtpServer::Faults faults;
	faults.instead = [&logins](const std::string &line) {
		logins += line.rfind("USER", 0) == 0;
		return std::string();
	};
	ftp.setFaults(faults);
	ftp.makeFolder("/data/nexHEN/logs");
	ftp.putFile("/data/nexHEN/logs/daemon.txt", "[Daemon] v1.05 build 63 starting; IPC ports 9028 and 9030 (local)\n");
	CHECK(ftp.start());
	const auto provider = makeNexHenProvider(targetAt(closedPort()));
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = ftp.port();
	const ProviderFacts gone = facts;
	facts.jailbreak = tellJailbreak({ false, true, false, false, "", ftp.port(), {} });
	// Not read this time is not known, so it is asked again.
	facts.ftpPort = closedPort();
	CHECK(provider->detect(facts).version.empty());
	facts.ftpPort = ftp.port();
	CHECK_EQ(provider->detect(facts).version, std::string("v1.05 build 63"));
	const int once = logins;
	CHECK(once > 0);
	ftp.putFile("/data/nexHEN/logs/daemon.txt", "[Daemon] v1.10 build 75 starting; IPC ports 9028 and 9030 (local)\n");
	CHECK_EQ(provider->detect(facts).version, std::string("v1.05 build 63"));
	CHECK_EQ(logins.load(), once);
	// It stopped and came back: it may be another one.
	CHECK(!provider->detect(gone).present);
	CHECK_EQ(provider->detect(facts).version, std::string("v1.10 build 75"));
}

ORBISLINK_TEST(nexhen_found_by_its_folder_says_which_port)
{
	// On a PS5, its package server is on 9090, not the usual 12800: its
	// folder in /data says nexHEN runs, and the panel says where to look.
	auto provider = makeNexHenProvider(targetAt(closedPort(), true));
	ProviderFacts facts;
	facts.jailbreak = tellJailbreak({ true, false, false, false, "", 2121, { "nexHEN" } });
	const ProviderReport report = provider->detect(facts);
	CHECK(report.present);
	CHECK(report.info(Capability::Install).reach == Reach::Silent);
	CHECK(!report.offers(Capability::Install));
	CHECK(contains(report.info(Capability::Install).note, "9090"));
	CHECK(!look(makeNexHenProvider, targetAt(closedPort(), true)).present);
}

// ── etaHEN's DPI v2 (etahen_dpi_v2.json) ─────────────────────────────────

ORBISLINK_TEST(etahen_dpi_v2_installs_with_a_form)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("etahen_dpi_v2.json")));
	CHECK(server.start());
	auto provider = makeEtaHenProvider(targetAt(server.port(), true));
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = 1337;
	const ProviderReport report = look(makeEtaHenProvider, targetAt(server.port(), true), facts);
	CHECK(report.present);
	CHECK(report.offers(Capability::Install));
	CHECK(!report.offers(Capability::InstallQueue));
	CHECK_EQ(report.info(Capability::Klog).port, static_cast<uint16_t>(9081));
	CHECK_EQ(report.info(Capability::Files).port, static_cast<uint16_t>(1337));

	IInstallerBackend &dpi = *provider->installer();
	CHECK(dpi.installsFromConsole());
	CHECK(!dpi.followsTasks());
	InstallTaskHandle handle;
	CHECK(dpi.installDirect({ "/data/pkg/Example Game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, -1);
	CHECK_EQ(server.lastPath(), std::string("/"));
	CHECK_EQ(server.lastBody(), std::string("url=/data/pkg/Example%20Game.pkg"));
	CHECK(contains(server.lastHeaders(), "application/x-www-form-urlencoded"));

	server.prefer("install_duplicated");
	InstallerResult refused = dpi.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK(!refused.ok);
	CHECK_EQ(refused.errorCode, kBgftTaskDuplicated);
	CHECK(contains(refused.message, "TASK_DUPLICATED"));

	FakeHttpServer changed;
	CHECK(changed.serveFixture(fixture("etahen_dpi_v2.json")));
	changed.prefer("install_other_words");
	CHECK(changed.start());
	auto other = makeEtaHenProvider(targetAt(changed.port(), true));
	refused = other->installer()->installDirect({ "/data/pkg/x.pkg" }, &handle);
	CHECK(refused.kind == ErrorKind::ProviderChanged);

	const int asked = server.requests();
	CHECK(dpi.isExists("PPSA00001", nullptr, nullptr).kind == ErrorKind::NotSupported);
	CHECK_EQ(server.requests(), asked);
}

ORBISLINK_TEST(etahen_is_not_asked_on_a_ps4)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("etahen_dpi_v2.json")));
	CHECK(server.start());
	CHECK(!look(makeEtaHenProvider, targetAt(server.port(), false)).present);
	CHECK_EQ(server.requests(), 0);
	// On a PS5 with DPI v2 off, its greeting still names it, and why it does not install.
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpGreeting = "220 etaHEN FTP Server";
	const ProviderReport report = look(makeEtaHenProvider, targetAt(closedPort(), true), facts);
	CHECK(report.present);
	CHECK(report.info(Capability::Install).reach == Reach::Silent);
	CHECK(contains(report.info(Capability::Install).note, "toolbox, under Services"));
}

// ── Prospero Manager (prospero.json) ─────────────────────────────────────

ORBISLINK_TEST(prospero_installs_when_its_version_was_checked)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("prospero.json")));
	server.prefer("pkg_queued");
	CHECK(server.start());
	auto provider = makeProsperoProvider(targetAt(closedPort(), true), server.port(), 10000);
	const ProviderReport report = provider->detect(ProviderFacts());
	CHECK(report.present);
	CHECK_EQ(report.version, std::string("1.2.1"));
	CHECK(report.offers(Capability::Install));
	CHECK_EQ(report.info(Capability::Install).port, server.port());

	IInstallerBackend &prospero = *provider->installer();
	InstallTaskHandle handle;
	CHECK(prospero.installDirect({ "/data/pkg/Example Game.pkg" }, &handle).ok);
	CHECK_EQ(handle.taskId, -1);
	CHECK(!prospero.followsTasks());
	CHECK_EQ(server.lastMethod(), std::string("GET")); // followed to "queued"

	// Not on a PS4.
	CHECK(!makeProsperoProvider(targetAt(closedPort(), false), server.port(), 1000)->detect(ProviderFacts()).present);
}

// Its next version goes on installing: its answers' form is what counts, as in 1.4.4.
ORBISLINK_TEST(prospero_version_not_checked_still_installs)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("prospero.json")));
	server.prefer("status_unchecked_version");
	CHECK(server.start());
	const ProviderTarget target = targetAt(closedPort(), true);
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(makeProsperoProvider(target, server.port(), 1000));
	ProviderRouter router(std::move(providers), true, "prospero");
	const ProviderReport report = router.reports().front();
	CHECK(report.present);
	CHECK_EQ(report.version, std::string("9.0"));
	CHECK(contains(report.info(Capability::Install).note, "1.1, 1.2, 1.2.1"));
	server.prefer("pkg_queued");
	InstallTaskHandle handle;
	CHECK(router.installDirect({ "/data/pkg/x.pkg" }, &handle).ok);

	// What answers in another form is not it, whatever it calls itself.
	FakeHttpServer other;
	other.setHandler([](const std::string &, const std::string &path, const std::string &) {
		return FakeHttpServer::Answer { 200, path == "/api/status" ? R"({"name":"Prospero Manager","version":"9.0"})" : "{}" };
	});
	CHECK(other.start());
	CHECK(!makeProsperoProvider(target, other.port(), 1000)->detect(ProviderFacts()).present);
}

// The check runs every few seconds: where another installer answers it is not
// asked, unless it is the one chosen.
ORBISLINK_TEST(prospero_is_asked_when_no_other_installer_answers)
{
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("prospero.json")));
	CHECK(server.start());
	const auto prospero = makeProsperoProvider(targetAt(closedPort(), true), server.port(), 1000);
	ProviderFacts facts;
	facts.jailbreak.installer = "etahen";
	CHECK(!prospero->detect(facts).present);
	CHECK_EQ(server.requests(), 0);
	facts.choice = "prospero";
	CHECK(prospero->detect(facts).present);
	facts.choice = "auto";
	facts.jailbreak.installer.clear();
	CHECK(prospero->detect(facts).present);
}

ORBISLINK_TEST(prospero_waits_while_busy_and_reports_the_console_s_code)
{
	std::mutex mutex;
	std::string phase = "idle";
	int busyOnce = 1;
	int polls = 0;
	FakeHttpServer server;
	const std::vector<orbislink::test::FixtureRoute> routes = orbislink::test::loadFixture(fixture("prospero.json"));
	auto body = [&routes](const std::string &name) {
		for(const auto &route : routes)
			if(route.name == name)
				return route.body;
		return std::string();
	};
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &) {
		std::lock_guard<std::mutex> lock(mutex);
		if(method == "GET" && path == "/api/status")
			return FakeHttpServer::Answer { 200, body("status") };
		if(method == "GET" && path == "/api/pkg/status")
		{
			if(phase == "installing" && ++polls >= 2)
				phase = "error";
			return FakeHttpServer::Answer { 200, body(phase == "error" ? "pkg_error" : "pkg_idle") };
		}
		if(method == "POST" && path == "/api/pkg/install")
		{
			if(busyOnce-- > 0)
				return FakeHttpServer::Answer { 409, body("install_busy") };
			phase = "installing";
			return FakeHttpServer::Answer { 200, body("install") };
		}
		return FakeHttpServer::Answer { 404, R"({"error":"not found"})" };
	});
	CHECK(server.start());
	auto provider = makeProsperoProvider(targetAt(closedPort(), true), server.port(), 10000);
	InstallTaskHandle handle;
	const InstallerResult refused = provider->installer()->installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
	CHECK(!refused.ok);
	CHECK_EQ(refused.errorCode, kBgftTaskDuplicated);
	server.stop();
	// Gone: unreachable, and the queue waits for it.
	CHECK(provider->installer()->installDirect({ "/data/pkg/x.pkg" }, &handle).unavailable());
}

// ── Generic ──────────────────────────────────────────────────────────────

ORBISLINK_TEST(generic_is_always_there)
{
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = 2121;
	facts.ftpGreeting = "220 GoldHEN v2.4b18 FTP Server ready.";
	facts.klogPort = 9081;
	const ProviderReport report = makeGenericProvider(targetAt(12800))->detect(facts);
	CHECK(report.present);
	CHECK_EQ(report.version, std::string("GoldHEN 2.4b18"));
	CHECK(report.offers(Capability::Files));
	CHECK_EQ(report.info(Capability::Klog).port, static_cast<uint16_t>(9081));
	CHECK(report.info(Capability::Install).support == Support::Unsupported);
	CHECK(contains(report.info(Capability::Install).note, "over FTP"));
	CHECK(makeGenericProvider(targetAt(12800))->installer() == nullptr);
	facts.ftpOk = false;
	CHECK(!makeGenericProvider(targetAt(12800))->detect(facts).offers(Capability::Files));
}

// ── which jailbreak and which installer (docs/PROVIDERS.md) ──────────────

// Every line of the table the TV app's tests hold too, byte for byte.
ORBISLINK_TEST(the_table_of_jailbreak_cases)
{
	std::ifstream in(fixture("jailbreak_cases.tsv"), std::ios::binary);
	std::string line;
	int cases = 0;
	while(std::getline(in, line))
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.empty() || line.front() == '#' || line.rfind("case\t", 0) == 0)
			continue;
		std::vector<std::string> cell;
		std::stringstream cells(line);
		for(std::string one; std::getline(cells, one, '\t');)
			cell.push_back(one);
		CHECK_EQ(cell.size(), static_cast<size_t>(14));
		if(cell.size() != 14)
			continue;
		++cases;
		std::cout << "  " << cell[0] << "\n";
		JailbreakSigns signs;
		signs.ps5 = cell[1] == "ps5";
		signs.nexHen = cell[2] == "yes";
		signs.etaHen = cell[3] == "yes";
		signs.onionHen = cell[3] == "onion";
		signs.rpi = cell[4] == "yes";
		signs.greeting = cell[5] == "ftpsrv" ? "220-Welcome to ftpsrv.elf running on pid 77" : "220 " + cell[5] + " v2.4b18 FTP";
		signs.ftpPort = static_cast<uint16_t>(std::stoi(cell[6]));
		std::stringstream folders(cell[7]);
		for(std::string one; std::getline(folders, one, ',');)
			if(one != "none" && one != "unread")
				signs.folders.push_back(one);
		const std::map<std::string, std::string> enablers { { "nexhen", "nexHEN" }, { "etahen", "etaHEN" },
			{ "onionhen", "OnionHEN" } };
		std::stringstream seen(cell[8]);
		for(std::string one; std::getline(seen, one, ',');)
			if(one != "none" && one != "unknown" && one != "-")
				signs.nova.push_back(enablers.at(one));

		ProviderFacts facts;
		facts.ftpOk = true;
		facts.ftpPort = closedPort();
		facts.ftpGreeting = signs.greeting;
		facts.jailbreak = tellJailbreak(signs);
		const Jailbreak &found = facts.jailbreak;
		CHECK_EQ(found.name.empty() ? std::string("HEN") : found.name, cell[9]);
		const std::map<JailbreakBy, std::string> by { { JailbreakBy::Unknown, "unknown" }, { JailbreakBy::Api, "api" },
			{ JailbreakBy::Greeting, "greeting" }, { JailbreakBy::Port, "port" },
			{ JailbreakBy::RpiAndFolder, "rpi+folder" }, { JailbreakBy::Folder, "folder" }, { JailbreakBy::Nova, "nova" } };
		CHECK_EQ(by.at(found.by), cell[10]);
		CHECK_EQ(found.installer.empty() ? std::string("silent") : found.installer == "goldhen" ? "rpi" : found.installer,
			cell[11]);
		std::string together;
		for(const std::string &one : found.together)
			together += (together.empty() ? "" : ",") + one;
		CHECK_EQ(together.empty() ? std::string("-") : together, cell[13]);
		CHECK_EQ(found.version, cell[5] == cell[9] ? std::string("2.4b18") : std::string());

		// What each provider then offers: the installer that answers and no
		// other; the kernel log and the files only of one that named itself.
		const bool answered = cell[10] == "api" || cell[10] == "greeting" || cell[10] == "port" || cell[10] == "nova";
		const std::map<std::string, std::string> jailbreaks { { "goldhen", "GoldHEN" }, { "nexhen", "nexHEN" },
			{ "etahen", "etaHEN" } };
		for(const auto &provider : makeConsoleProviders(targetAt(closedPort(), signs.ps5)))
		{
			const ProviderReport report = provider->id() == "prospero" ? emptyReport("prospero", "") : provider->detect(facts);
			CHECK_EQ(report.offers(Capability::Install), provider->id() == found.installer);
			const auto own = jailbreaks.find(provider->id());
			if(own == jailbreaks.end())
				continue;
			CHECK_EQ(report.present, own->second == found.name || provider->id() == found.installer);
			CHECK_EQ(report.offers(Capability::Klog), answered && own->second == found.name);
			CHECK_EQ(report.offers(Capability::Files), answered && own->second == found.name);
		}
		// The files stay reachable over plain FTP, and the Logs page's port too.
		const ProviderReport generic = makeGenericProvider(targetAt(closedPort()))->detect(facts);
		CHECK(generic.offers(Capability::Files));
		CHECK(generic.offers(Capability::Klog));
	}
	CHECK_EQ(cases, 58);
}

// etaHEN's port and DPI v2 count only on a PS5, and the port only when an FTP
// server greets there: in rest mode it may stay open with nothing behind it.
ORBISLINK_TEST(an_open_1337_without_a_greeting_is_not_etahen)
{
	JailbreakSigns signs;
	signs.ps5 = true;
	signs.ftpPort = 1337;
	CHECK(tellJailbreak(signs).name.empty());
	signs.greeting = "220 FTP server ready";
	CHECK_EQ(tellJailbreak(signs).name, std::string("etaHEN"));
	signs.ps5 = false;
	signs.etaHen = true;
	CHECK(tellJailbreak(signs).name.empty());
	CHECK(tellJailbreak(signs).installer.empty());
}

// OnionHEN's FTP plugin listens on etaHEN's 1337, with a greeting that names
// nobody: only the folders in /data tell them apart.
ORBISLINK_TEST(an_onionhen_folder_on_a_ps4_does_not_hide_goldhen)
{
	JailbreakSigns signs; // nothing but the folders: no greeting that says who it is
	signs.folders = { "GoldHEN", "OnionHEN" };
	CHECK_EQ(tellJailbreak(signs).name, std::string("GoldHEN"));
	signs.rpi = true;
	CHECK_EQ(tellJailbreak(signs).name, std::string("GoldHEN"));
	signs.folders = { "OnionHEN" };
	signs.rpi = false;
	CHECK_EQ(tellJailbreak(signs).name, std::string("OnionHEN")); // a console not known to be a PS4 or a PS5
	signs = JailbreakSigns();
	signs.ps5 = true;
	signs.folders = { "GoldHEN", "OnionHEN" };
	CHECK(tellJailbreak(signs).name.empty());
}

ORBISLINK_TEST(onionhen_is_told_from_etahen_by_its_folder)
{
	const auto on1337 = [](const std::vector<std::string> &folders, const std::string &greeting = "220 Service is ready") {
		return tellJailbreak({ true, false, false, false, greeting, 1337, folders });
	};
	const Jailbreak onion = on1337({ "OnionHEN" });
	CHECK_EQ(onion.name, std::string("OnionHEN"));
	CHECK(onion.by == JailbreakBy::Folder);
	CHECK(!onion.answered());
	const Jailbreak both = on1337({ "etaHEN", "OnionHEN" });
	CHECK(both.name.empty());
	CHECK(both.by == JailbreakBy::Unknown);
	CHECK_EQ(both.folders.size(), static_cast<size_t>(2));
	// Its own folder, or /data not read: etaHEN, by the port.
	for(const std::vector<std::string> &folders : { std::vector<std::string> { "etaHEN" }, std::vector<std::string>() })
	{
		CHECK_EQ(on1337(folders).name, std::string("etaHEN"));
		CHECK(on1337(folders).by == JailbreakBy::Port);
	}
	// What names itself needs no folder.
	CHECK_EQ(on1337({ "etaHEN", "OnionHEN" }, "220 etaHEN v2.5B FTP").name, std::string("etaHEN"));
	CHECK_EQ(tellJailbreak({ true, false, true, false, "220 Service is ready", 1337, { "OnionHEN" } }).name,
		std::string("etaHEN"));
}

ORBISLINK_TEST(the_folder_of_onionhen_is_looked_for_in_data)
{
	test::FakeFtpServer ftp;
	ftp.makeFolder("/data/OnionHEN/payloads");
	CHECK(ftp.start());
	const ProviderTarget target = targetAt(closedPort(), true);
	ProviderFacts facts;
	facts.ftpOk = true;
	facts.ftpPort = ftp.port();
	facts.ftpGreeting = "220 Service is ready";
	findJailbreak(target, makeConsoleProviders(target), facts);
	CHECK_EQ(facts.jailbreak.name, std::string("OnionHEN"));
	CHECK(facts.jailbreak.by == JailbreakBy::Folder);
	// It has no installer and no kernel log of its own here: FTP is plain FTP.
	for(const auto &provider : makeConsoleProviders(target))
		if(provider->id() != "prospero")
			CHECK_EQ(provider->detect(facts).present, provider->id() == "generic");
}

// A console that never answered Remote Play: what runs on one of them says
// which it is; nexHEN runs on both.
ORBISLINK_TEST(the_jailbreak_tells_the_console_only_when_it_runs_on_one)
{
	const auto kind = [](bool nexHen, bool rpi, uint16_t ftp, const std::vector<std::string> &folders) {
		return std::string(tellJailbreak({ false, nexHen, false, rpi, "220 FTP ready", ftp, folders }).kind());
	};
	CHECK_EQ(kind(false, false, 2121, { "nexHEN" }), std::string());
	CHECK_EQ(kind(false, false, 1337, { "OnionHEN" }), std::string("ps5"));
	CHECK_EQ(kind(false, false, 1337, { "etaHEN" }), std::string("ps5"));
	CHECK_EQ(kind(false, false, 1337, { "etaHEN", "OnionHEN" }), std::string("ps5"));
	CHECK_EQ(kind(false, false, 2121, { "GoldHEN" }), std::string("ps4"));
	CHECK_EQ(kind(false, false, 2121, {}), std::string("ps4"));
	// Not known to be a PS5, it is asked on the PS4's 12800: who answers there is on a PS4.
	CHECK_EQ(kind(true, false, 2121, { "nexHEN" }), std::string("ps4"));
	CHECK_EQ(kind(false, true, 2121, { "nexHEN" }), std::string("ps4"));
}

ORBISLINK_TEST(an_answer_in_no_known_form_is_no_answer)
{
	std::mutex mutex;
	std::string body;
	int status = 200;
	int waitMs = 0;
	FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &, const std::string &) {
		std::lock_guard<std::mutex> lock(mutex);
		std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
		return FakeHttpServer::Answer { status, body };
	});
	CHECK(server.start());
	const auto installer = [&](const std::string &answer, bool ps5, int code = 200, int wait = 0) {
		{
			std::lock_guard<std::mutex> lock(mutex);
			body = answer;
			status = code;
			waitMs = wait;
		}
		ProviderTarget target = targetAt(server.port(), ps5);
		target.probeTimeoutMs = 400;
		ProviderFacts facts;
		findJailbreak(target, makeConsoleProviders(target), facts);
		CHECK_EQ(facts.jailbreak.name.empty(), facts.jailbreak.installer.empty() || facts.jailbreak.installer == "goldhen");
		return facts.jailbreak.installer;
	};
	const std::string queue = R"({"deleteAfter":false,"items":[]})";
	const std::string rpi = R"({ "status": "success", "exists": "false" })";
	const std::string dpi = "<html><head><title>etaHEN DPIv2</title></head></html>";
	const std::string padding(5u << 20, ' ');
	for(const bool ps5 : { false, true })
	{
		CHECK_EQ(installer(queue, ps5), std::string("nexhen"));
		CHECK_EQ(installer(queue.substr(0, 25), ps5), std::string());
		CHECK_EQ(installer(queue, ps5, 404), std::string());
		CHECK_EQ(installer(padding + queue, ps5), std::string());
		CHECK_EQ(installer(R"({"items":{}})", ps5), std::string());
	}
	CHECK_EQ(installer(queue, false, 200, 700), std::string());
	CHECK_EQ(installer(rpi, false), std::string("goldhen"));
	CHECK_EQ(installer(R"({ "status": "fail", "error_code": 0x80020016 })", false), std::string("goldhen"));
	const int asked = server.requests();
	CHECK_EQ(installer(rpi, true), std::string());
	CHECK_EQ(server.requests() - asked, 2); // nexHEN's and etaHEN's: a PS5 is not asked is_exists
	CHECK_EQ(installer(rpi.substr(0, 30), false), std::string());
	CHECK_EQ(installer(padding + rpi, false), std::string());
	CHECK_EQ(installer(R"({ "status": "success" })", false), std::string());
	CHECK_EQ(installer(dpi, true), std::string("etahen"));
	CHECK_EQ(installer(dpi, false), std::string());
	CHECK_EQ(installer(dpi, true, 404), std::string());
	CHECK_EQ(installer("<html><head><title>OnionHEN</title></head><body>DPIv2</body></html>", true), std::string());
	CHECK_EQ(installer("<html></html>", true), std::string());
}

// The title is the plugin's own (OnionBuddies/onionHEN-dpiv2-plugin, webui/dist/index.html).
ORBISLINK_TEST(onionhens_installer_names_it_and_installs_nothing)
{
	std::atomic<int> status { 200 };
	FakeHttpServer server;
	server.setHandler([&](const std::string &, const std::string &, const std::string &) {
		return FakeHttpServer::Answer { status, "<!doctype html><html lang=\"en\"><head><title>OnionHEN Package Installer</title></head></html>" };
	});
	CHECK(server.start());
	const auto found = [&](bool ps5) {
		ProviderTarget target = targetAt(server.port(), ps5);
		ProviderFacts facts;
		facts.ftpOk = true; // etaHEN's port, and no folder to go by
		facts.ftpPort = 1337;
		facts.ftpGreeting = "220 Service is ready";
		findJailbreak(target, makeConsoleProviders(target), facts);
		return facts.jailbreak;
	};
	const Jailbreak runs = found(true);
	CHECK_EQ(runs.name, std::string("OnionHEN"));
	CHECK(runs.answered());
	CHECK_EQ(runs.installer, std::string());
	CHECK(found(false).name != "OnionHEN"); // a PS4 runs none
	status = 404;
	CHECK(found(true).name != "OnionHEN");
}

ORBISLINK_TEST(only_nexhen_is_asked_on_a_ps5s_9090)
{
	const ProviderTarget target = targetAt(9090, true);
	consoleGreeted(target.host, "");
	CHECK(contains(makeNexHenProvider(target)->installer()->endpoint(), ":9090"));
	CHECK(contains(makeEtaHenProvider(target)->installer()->endpoint(), ":12800")); // DPI v2's, always
}

// GoldHEN's payload loader and etaHEN's DPI v1, which shows a notification for each connection.
// GoldHEN's is never asked either, by anybody (test_console_said).
ORBISLINK_TEST(nexhen_is_not_looked_for_on_the_9090_of_etahen)
{
	const auto asked = [](const std::string &greeting, uint16_t port) {
		auto nexHen = std::make_unique<ScriptedProvider>("nexhen", Support::Supported);
		nexHen->tells = true;
		const ScriptedInstaller &installer = nexHen->scripted;
		std::vector<std::unique_ptr<ConsoleProvider>> providers;
		providers.push_back(std::move(nexHen));
		ProviderFacts facts;
		facts.ftpOk = true;
		facts.ftpPort = 2121;
		facts.ftpGreeting = greeting;
		findJailbreak(targetAt(port, true), providers, facts);
		CHECK_EQ(facts.jailbreak.name == "nexHEN", installer.probes == 1);
		return installer.probes;
	};
	CHECK_EQ(asked("220 Welcome to etaHEN 2.5B FTP", 9090), 0);
	CHECK_EQ(asked("220 Welcome to etaHEN 2.5B FTP", 12800), 1); // where a PS4's nexHEN answers
	CHECK_EQ(asked("220-Welcome to ftpsrv.elf running on pid 77", 9090), 1); // nexHEN's own
}

// ── the router ───────────────────────────────────────────────────────────

ORBISLINK_TEST(router_falls_back_and_keeps_the_install_with_its_provider)
{
	auto first = std::make_unique<ScriptedProvider>("first", Support::Supported);
	auto second = std::make_unique<ScriptedProvider>("second", Support::Supported);
	ScriptedProvider *a = first.get();
	ScriptedProvider *b = second.get();
	a->scripted.answer = InstallerResult::error(ErrorKind::ProviderChanged, "changed");
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(std::move(first));
	providers.push_back(std::move(second));
	ProviderRouter router(std::move(providers), false);
	CHECK_EQ(router.choice(), std::string("auto"));
	CHECK_EQ(router.pick(Capability::Install), std::string()); // not checked yet: nothing asked
	CHECK_EQ(router.reports().size(), static_cast<size_t>(2));
	CHECK_EQ(router.pick(Capability::Install), std::string("first"));

	InstallTaskHandle handle;
	CHECK(router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	CHECK_EQ(a->scripted.installs, 1);
	CHECK_EQ(b->scripted.installs, 1);
	// Progress goes to the one that took it.
	TaskProgress progress;
	CHECK(router.taskProgress(1, &progress).ok);
	CHECK_EQ(b->scripted.progress, 1);
	CHECK_EQ(a->scripted.progress, 0);

	// A refusal by the console is not another provider's to try.
	a->scripted.answer = InstallerResult::failure("refused");
	CHECK(!router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	CHECK_EQ(b->scripted.installs, 1);
}

ORBISLINK_TEST(router_follows_the_choice)
{
	auto first = std::make_unique<ScriptedProvider>("first", Support::Supported);
	auto second = std::make_unique<ScriptedProvider>("second", Support::Supported);
	ScriptedProvider *a = first.get();
	ScriptedProvider *b = second.get();
	b->scripted.follows = false;
	std::vector<std::unique_ptr<ConsoleProvider>> providers;
	providers.push_back(std::move(first));
	providers.push_back(std::move(second));
	ProviderRouter router(std::move(providers), true, "second");
	CHECK_EQ(router.choice(), std::string("second"));
	CHECK(router.installsFromConsole());
	router.reports();
	CHECK_EQ(router.pick(Capability::Install), std::string("second"));
	CHECK(!router.followsTasks());
	InstallTaskHandle handle;
	CHECK(router.installDirect({ "/data/pkg/x.pkg" }, &handle).ok);
	CHECK_EQ(a->scripted.installs, 0);
	CHECK_EQ(b->scripted.installs, 1);
	// Switched without a restart; an unknown one is Automatic.
	router.setChoice("first");
	CHECK_EQ(router.pick(Capability::Install), std::string("first"));
	router.setChoice("nothing-like-it");
	CHECK_EQ(router.choice(), std::string("auto"));
}

ORBISLINK_TEST(router_says_why_nothing_can)
{
	{
		// Supported but silent: unreachable (the queue waits), with its note.
		std::vector<std::unique_ptr<ConsoleProvider>> providers;
		providers.push_back(std::make_unique<ScriptedProvider>("quiet", Support::Supported, Reach::Silent));
		ProviderRouter router(std::move(providers), false);
		InstallTaskHandle handle;
		const InstallerResult result = router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
		CHECK(result.unavailable());
		CHECK_EQ(result.message, std::string("quiet: silent"));
	}
	{
		// Untested: that action only, with the version.
		std::vector<std::unique_ptr<ConsoleProvider>> providers;
		providers.push_back(std::make_unique<ScriptedProvider>("new", Support::Untested));
		ProviderRouter router(std::move(providers), false);
		InstallTaskHandle handle;
		const InstallerResult result = router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle);
		CHECK(result.kind == ErrorKind::VersionUntested);
		CHECK_EQ(result.message, std::string("new 1.0: not a version checked"));
	}
	{
		// Nothing installs: what to do by hand.
		std::vector<std::unique_ptr<ConsoleProvider>> providers;
		providers.push_back(std::make_unique<ScriptedProvider>("none", Support::Unsupported));
		ProviderRouter router(std::move(providers), false);
		std::string why;
		router.reports();
		CHECK_EQ(router.pick(Capability::Install, &why), std::string());
		CHECK(contains(why, "over FTP"));
		CHECK(router.uninstallGame("CUSA00001").kind == ErrorKind::NotSupported);
		CHECK(!router.probe(nullptr));
	}
}

// What answers and refuses is not what does not answer: said, with its code, by every installer and in the log.
ORBISLINK_TEST(an_installer_that_refuses_is_not_one_that_is_away)
{
	FakeHttpServer server;
	std::atomic<bool> refuses { true };
	server.setHandler([&](const std::string &, const std::string &path, const std::string &) {
		if(refuses || path == "/api/install")
			return FakeHttpServer::Answer { 403, "Forbidden", "text/plain", false };
		return FakeHttpServer::Answer { 200, R"({"status":"success","exists":"false"})", "application/json", false };
	});
	CHECK(server.start());
	for(const bool ps5 : { false, true })
		for(const char *choice : { "auto", "goldhen" })
		{
			if(ps5 && std::string(choice) != "auto")
				continue; // the Remote Package Installer is a PS4's
			ProviderRouter router(targetAt(server.port(), ps5), choice);
			std::string detail;
			CHECK(!router.probe(&detail));
			CHECK(contains(detail, "not accepted (HTTP 403)"));
			CHECK(!contains(detail, "answer:") && !contains(detail, "No installer"));
			InstallTaskHandle handle;
			CHECK(router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).unavailable()); // the queue waits
		}
	ProviderFacts folder;
	for(const bool ps5 : { false, true })
	{
		const char *name = ps5 ? "etaHEN" : "nexHEN";
		auto provider = (ps5 ? makeEtaHenProvider : makeNexHenProvider)(targetAt(server.port(), ps5));
		folder.installers.clear();
		folder.jailbreak.name = name;
		InstallerAnswer &said = folder.installers[provider->id()];
		said.ok = provider->installer()->probe(&said.detail);
		CHECK(contains(provider->detect(folder).info(Capability::Install).note, "not accepted (HTTP 403)"));
	}

	refuses = false;
	Logger::instance().setLevel(LogLevel::Info);
	Logger::instance().setConsoleOutput(false);
	ProviderRouter router(targetAt(server.port()));
	InstallTaskHandle handle;
	CHECK(!router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	std::string log;
	for(const std::string &line : Logger::instance().recent())
		log += line + "\n";
	Logger::instance().setLevel(LogLevel::Off);
	CHECK(contains(log, "Remote Package Installer answered, not accepted (HTTP 403)"));
}

ORBISLINK_TEST(router_on_a_nexhen_console_explains_what_it_lacks)
{
	// End to end with the real adapters: nexHEN on the installer port of a
	// PS4, nothing else.
	FakeHttpServer server;
	CHECK(server.serveFixture(fixture("nexhen.json")));
	CHECK(server.start());
	ProviderRouter router(targetAt(server.port()));
	std::string detail;
	CHECK(router.probe(&detail));
	CHECK(contains(detail, "nexHEN"));
	CHECK_EQ(router.pick(Capability::Install), std::string("nexhen"));
	CHECK(router.followsTasks());
	bool exists = true;
	const InstallerResult result = router.isExists("CUSA00001", &exists, nullptr);
	CHECK(result.kind == ErrorKind::NotSupported);
	CHECK(contains(result.message, "Open the Remote Package Installer on the PS4"));
	CHECK(!contains(result.message, "invalid literal"));
	InstallTaskHandle handle;
	CHECK(router.installDirect({ "http://192.0.2.10:8765/f/abc/game.pkg" }, &handle).ok);
	server.prefer("state_done");
	TaskProgress progress;
	CHECK(router.taskProgress(-1, &progress).ok);
	CHECK(progress.finished());
}

// Who uninstalls is who answers is_exists as the Remote Package Installer does,
// whatever the jailbreak; the installs stay with nexHEN's queue.
ORBISLINK_TEST(a_nexhen_console_uninstalls_where_the_rpi_api_answers)
{
	std::mutex mutex;
	bool api = true, queue = true;
	std::vector<std::string> uninstalls;
	FakeHttpServer server;
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &) {
		std::lock_guard<std::mutex> lock(mutex);
		if(path.rfind("/api/uninstall", 0) == 0)
			uninstalls.push_back(path);
		if(queue && path == "/state")
			return FakeHttpServer::Answer { 200, R"({"deleteAfter":false,"items":[]})" };
		if(queue && path == "/api/install")
			return FakeHttpServer::Answer { 200, R"({"status":"success","message":"Queued","already_queued":false})" };
		if(api && method == "POST")
			return FakeHttpServer::Answer { 200, path == "/api/is_exists" ? R"({ "status": "success", "exists": "true" })"
																		  : R"({ "status": "success" })" };
		return FakeHttpServer::Answer { 404, "not found", "text/plain" };
	});
	CHECK(server.start());
	const auto set = [&](bool withApi, bool withQueue) {
		std::lock_guard<std::mutex> lock(mutex);
		api = withApi;
		queue = withQueue;
	};
	ProviderRouter router(targetAt(server.port()));
	router.reports();
	CHECK_EQ(router.jailbreak().installer, std::string("nexhen"));
	CHECK_EQ(router.pick(Capability::Install), std::string("nexhen"));
	CHECK_EQ(router.pick(Capability::Uninstall), std::string("goldhen"));
	bool exists = false;
	CHECK(router.isExists("CUSA00001", &exists, nullptr).ok && exists);
	CHECK(router.uninstallPatch("CUSA00001").ok);
	CHECK(router.uninstallGame("CUSA00001").ok);
	CHECK_EQ(uninstalls.size(), static_cast<size_t>(2));

	// Gone since it was asked: nothing is sent, and the message says what to open.
	set(false, true);
	const InstallerResult refused = router.uninstallGame("CUSA00001");
	CHECK(!refused.ok);
	CHECK(contains(refused.message, "Open the Remote Package Installer on the PS4"));
	CHECK_EQ(uninstalls.size(), static_cast<size_t>(2));

	// The queue alone from the start: the same.
	ProviderRouter only(targetAt(server.port()));
	CHECK(contains(only.uninstallGame("CUSA00001").message, "Open the Remote Package Installer on the PS4"));
	CHECK_EQ(uninstalls.size(), static_cast<size_t>(2));

	// Opened then: trying again, with what the last check found, finds it.
	only.reports();
	set(true, true);
	CHECK(only.uninstallGame("CUSA00001").ok);
	InstallTaskHandle handle;
	CHECK(only.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	CHECK_EQ(only.pick(Capability::Install), std::string("nexhen"));
	CHECK_EQ(uninstalls.size(), static_cast<size_t>(3));
}

// "Try again" keeps the router: what was opened since the last check is found,
// asking once, and a poll does not ask at all.
ORBISLINK_TEST(router_asks_again_before_it_says_nothing_can)
{
	std::atomic<bool> open { false };
	std::atomic<int> uninstalls { 0 };
	FakeHttpServer server;
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &) {
		if(!open || method != "POST")
			return FakeHttpServer::Answer { 404, "not found", "text/plain" };
		uninstalls += path == "/api/uninstall_game";
		return FakeHttpServer::Answer { 200, path == "/api/is_exists" ? R"({ "status": "success", "exists": "true" })"
																	  : R"({ "status": "success" })" };
	});
	CHECK(server.start());
	ProviderRouter router(targetAt(server.port()));
	router.reports();
	int before = server.requests();
	router.reports();
	CHECK_EQ(server.requests(), before);
	CHECK(router.findTask("EP0000-CUSA00001_00-EXAMPLE000000001", TaskSubType::Game, nullptr).kind != ErrorKind::Failed);
	CHECK_EQ(server.requests(), before); // a poll
	CHECK(!router.uninstallGame("CUSA00001").ok);
	const int asked = server.requests() - before;
	CHECK(asked > 0 && asked <= 3);
	open = true;
	CHECK(router.uninstallGame("CUSA00001").ok);
	CHECK_EQ(uninstalls.load(), 1);
}

ORBISLINK_TEST(router_follows_a_console_that_restarts_with_another_jailbreak)
{
	std::mutex mutex;
	std::string running = "rpi";
	std::vector<std::string> installs;
	FakeHttpServer server;
	server.setHandler([&](const std::string &method, const std::string &path, const std::string &body) {
		std::lock_guard<std::mutex> lock(mutex);
		if(path == "/api/install")
			installs.push_back(running + (contains(body, "\"target\"") ? " target" : " packages"));
		if(running == "rpi" && method == "POST")
			return FakeHttpServer::Answer { 200, path == "/api/is_exists" ? R"({ "status": "success", "exists": "false" })"
																		  : R"({ "status": "success", "task_id": 7 })" };
		if(running == "nexhen" && path == "/state")
			return FakeHttpServer::Answer { 200, R"({"deleteAfter":false,"items":[]})" };
		// It takes "packages" too, with no task id: never to be sent.
		if(running == "nexhen" && path == "/api/install")
			return FakeHttpServer::Answer { 200, R"({"status":"success","message":"Queued","already_queued":false})" };
		return FakeHttpServer::Answer { 404, "not found", "text/plain" };
	});
	CHECK(server.start());
	const auto restart = [&](const std::string &with) {
		std::lock_guard<std::mutex> lock(mutex);
		running = with;
	};
	ProviderRouter router(targetAt(server.port()));
	router.reports(); // the page is opened
	CHECK_EQ(router.pick(Capability::Install), std::string("goldhen"));
	InstallTaskHandle handle;
	restart("nexhen");
	CHECK(router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	CHECK_EQ(router.pick(Capability::Install), std::string("nexhen"));
	CHECK_EQ(router.jailbreak().name, std::string("nexHEN"));
	restart("rpi");
	CHECK(router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).ok);
	CHECK_EQ(router.pick(Capability::Install), std::string("goldhen"));
	CHECK(router.jailbreak().name.empty());
	restart("nothing");
	CHECK(router.installDirect({ "http://192.0.2.10:8765/x.pkg" }, &handle).unavailable());
	CHECK_EQ(router.pick(Capability::Install), std::string());
	CHECK_EQ(installs.size(), static_cast<size_t>(2));
	CHECK_EQ(installs.at(0), std::string("nexhen target"));
	CHECK_EQ(installs.at(1), std::string("rpi packages"));
}

TEST_MAIN()
