// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Port 9090 and a console saved as a PS5: asked there only while nothing says it is a PS4, which runs the bytes it gets on it.
#include "fake_ftp_server.h"
#include "fake_http_server.h"
#include "orbislink/console/console_manager.h"
#include "orbislink/providers/console_said.h"
#include "test_support.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>

using namespace orbislink;
using namespace orbislink::provider;

namespace {

uint16_t asked(const std::string &host, bool ps5 = true)
{
	ProviderTarget target;
	target.host = host;
	target.ps5 = ps5;
	target.installerPort = 9090;
	return target.askedPort();
}

// What Remote Play answers in a test, and how often it was asked.
struct RemotePlay
{
	std::atomic<int> times { 0 };
	std::function<std::string(int time)> answer = [](int) { return std::string(); };
	RemotePlay()
	{
		setAskConsoleKind([this](const std::string &) { return answer(++times); });
	}
	~RemotePlay() { setAskConsoleKind({}); }
};

} // namespace

ORBISLINK_TEST(the_person_is_believed_only_where_the_console_says_nothing)
{
	CHECK_EQ(asked("192.0.2.1"), 12800); // its FTP was not looked at yet
	consoleGreeted("192.0.2.1", "");
	CHECK_EQ(asked("192.0.2.1"), 9090);
	CHECK_EQ(asked("192.0.2.1", false), 12800);
	consoleGreeted("192.0.2.1", "220 ready");
	consoleHasFolders("192.0.2.1", { "nexHEN" });
	CHECK_EQ(asked("192.0.2.1"), 9090);
	forgetConsoleSaid("192.0.2.1");
	CHECK_EQ(asked("192.0.2.1"), 12800);
}

ORBISLINK_TEST(goldhen_seen_keeps_9090_closed)
{
	consoleGreeted("192.0.2.2", "220 GoldHEN FTP");
	CHECK_EQ(asked("192.0.2.2"), 12800);
	CHECK(consoleSaid("192.0.2.2").kind == "ps4" && consoleSaid("192.0.2.2").sure);
	consoleGreeted("192.0.2.2", ""); // gone quiet, it is the same one
	CHECK_EQ(asked("192.0.2.2"), 12800);
	consoleAnswered("192.0.2.2", true); // the greeting is from something that runs: both cannot be true
	CHECK_EQ(asked("192.0.2.2"), 12800);
	CHECK(!consoleSaid("192.0.2.2").sure);
	consoleGreeted("192.0.2.2", "220 nexHEN FTP");
	CHECK_EQ(asked("192.0.2.2"), 9090);

	// Its folder alone may be a copy on a PS5: closed until the console says that it is one.
	consoleGreeted("192.0.2.3", "220 ready");
	consoleHasFolders("192.0.2.3", { "GoldHEN", "nexHEN" });
	CHECK_EQ(asked("192.0.2.3"), 12800);
	CHECK(consoleSaid("192.0.2.3").kind == "ps4" && !consoleSaid("192.0.2.3").sure);
	consoleAnswered("192.0.2.3", true);
	CHECK_EQ(asked("192.0.2.3"), 9090);
}

// Saved as a PS5 from its own answer, another day: a folder is no reason to take its installer away.
ORBISLINK_TEST(a_ps5_that_said_so_before_keeps_9090_with_goldhens_folder)
{
	RemotePlay play; // no answer now
	const auto looked = [](const char *greeting) {
		consoleGreeted("192.0.2.7", greeting);
		consoleHasFolders("192.0.2.7", { "GoldHEN", "nexHEN" });
	};
	looked("220 ready");
	CHECK_EQ(asked("192.0.2.7"), 12800); // the person said it
	consolesSavedAsPs5({ "192.0.2.7" });
	CHECK_EQ(asked("192.0.2.7"), 9090);
	CHECK(consoleSaid("192.0.2.7").kind.empty());
	looked("220 GoldHEN FTP");
	CHECK_EQ(asked("192.0.2.7"), 12800);
	looked("220 ready");
	CHECK_EQ(asked("192.0.2.7"), 9090);
	consoleAnswered("192.0.2.7", false);
	CHECK_EQ(asked("192.0.2.7"), 12800);

	// Another console at that address, or one that is no longer in the list, is not that one.
	forgetConsoleSaid("192.0.2.7");
	looked("220 ready");
	CHECK_EQ(asked("192.0.2.7"), 12800);
	consolesSavedAsPs5({ "192.0.2.7" });
	CHECK_EQ(asked("192.0.2.7"), 9090);
	consolesSavedAsPs5({});
	CHECK_EQ(asked("192.0.2.7"), 12800);

	// A queue that goes on at start comes before the first look at its FTP.
	consolesSavedAsPs5({ "192.0.2.8", "192.0.2.9", "192.0.2.10" });
	CHECK_EQ(asked("192.0.2.8"), 9090);
	consoleGreeted("192.0.2.9", "220 GoldHEN FTP");
	CHECK_EQ(asked("192.0.2.9"), 12800);
	play.answer = [](int) { return std::string("ps4"); };
	CHECK_EQ(asked("192.0.2.10"), 12800);
	consolesSavedAsPs5({});
}

// Who asks tells the whole answer itself (StreamDiscovery): the host-id is not lost to the bare kind.
ORBISLINK_TEST(the_host_id_stays_with_the_answer)
{
	RemotePlay play;
	consoleGreeted("192.0.2.11", "");
	play.answer = [](int) {
		consoleAnswered("192.0.2.11", false, "1122334455BB");
		return std::string("ps4");
	};
	CHECK_EQ(asked("192.0.2.11"), 12800);
	CHECK_EQ(consoleSaid("192.0.2.11").hostId, std::string("1122334455BB"));
}

ORBISLINK_TEST(the_consoles_own_answer_is_waited_for)
{
	RemotePlay play;
	consoleGreeted("192.0.2.4", "");
	play.answer = [](int time) { return std::string(time == 1 ? "" : "ps4"); }; // the first reply is lost
	CHECK_EQ(asked("192.0.2.4"), 12800);
	CHECK_EQ(play.times.load(), 2);
	CHECK_EQ(asked("192.0.2.4"), 12800); // fresh: not asked again
	CHECK_EQ(play.times.load(), 2);

	// One that never answers is not waited for each time; once it is back, it is.
	play.answer = [](int) { return std::string(); };
	play.times = 0;
	consoleGreeted("192.0.2.5", "");
	CHECK_EQ(asked("192.0.2.5"), 9090);
	CHECK_EQ(asked("192.0.2.5"), 9090);
	CHECK_EQ(play.times.load(), 2);
	play.answer = [](int) { return std::string("ps4"); };
	consoleGreeted("192.0.2.5", "220 ready");
	CHECK_EQ(asked("192.0.2.5"), 12800);

	// A console that is not saved as a PS5 is asked nothing for it.
	play.times = 0;
	CHECK_EQ(asked("192.0.2.6", false), 12800);
	CHECK_EQ(play.times.load(), 0);
}

// The same rule where the package server is looked for, as the set port and as one not set.
ORBISLINK_TEST(the_check_knocks_on_no_ps4_saved_as_a_ps5)
{
	orbislink::test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/nexHEN");
	orbislink::test::FakeHttpServer packages;
	packages.setHandler([](const std::string &, const std::string &, const std::string &) {
		orbislink::test::FakeHttpServer::Answer answer;
		answer.body = R"({"deleteAfter":false,"items":[]})";
		return answer;
	});
	CHECK(packages.start());
	const auto installs = [&](uint16_t installerPort) {
		Settings settings;
		ConsoleEntry console;
		console.address = settings.consoleAddress = "127.0.0.1";
		console.type = "ps5";
		settings.ftpPort = ftp.port();
		settings.installerPort = installerPort;
		settings.consoles = { console };
		ConsoleManager manager(settings);
		manager.setNovaPort(0);
		manager.setNexHenPort(packages.port(), 0);
		manager.checkNow();
		return manager.checkNow().canInstallDirectly();
	};
	RemotePlay play;
	play.answer = [](int) { return std::string("ps4"); };
	CHECK(!installs(packages.port()));
	CHECK(!installs(orbislink::test::closedPort()));
	CHECK_EQ(packages.connections(), 0);
	forgetConsoleSaid("127.0.0.1");
	play.answer = [](int) { return std::string("ps5"); };
	CHECK(installs(packages.port()));
	CHECK(installs(orbislink::test::closedPort()));
}

// What NOVA sees running there, for every place that asks which jailbreak it is; forgotten when it is not told again.
ORBISLINK_TEST(what_nova_sees_running_names_the_jailbreak_while_its_word_is_fresh)
{
	ProviderTarget target;
	target.host = "127.0.0.1";
	target.ps5 = true;
	target.installerPort = orbislink::test::closedPort();
	target.probeTimeoutMs = 300;
	const auto look = [&target]() {
		ProviderFacts facts;
		findJailbreak(target, makeConsoleProviders(target), facts);
		return facts.jailbreak;
	};
	forgetConsoleSaid(target.host);
	CHECK(look().name.empty());
	consoleRuns(target.host, { "etaHEN" });
	consoleRuns("192.0.2.9", { "nexHEN" });
	CHECK(look().name == "etaHEN" && look().by == JailbreakBy::Nova && look().answered() && look().installer.empty());
	CHECK_EQ(std::string(look().kind()), std::string("ps5"));
	consoleRuns(target.host, { "etaHEN", "nexHEN" });
	CHECK(look().name.empty() && !look().answered() && look().together.size() == 2);
	CHECK_EQ(std::string(look().kind()), std::string("ps5"));
	consoleRuns(target.host, { "nexHEN" });
	CHECK_EQ(std::string(look().kind()), std::string()); // it runs on a PS4 too
	Jailbreak ps4 = look();
	ps4.installer = "goldhen"; // and this installer on no PS5
	CHECK_EQ(std::string(ps4.kind()), std::string("ps4"));
	Jailbreak two = ps4;
	two.together = { "nexHEN", "etaHEN" };
	CHECK(two != ps4 && two.seen());

	// A look at its FTP takes no word away, with or without a greeting: NOVA's own silence does.
	for(const char *greeting : { "220 ready", "", "220 ready" })
	{
		consoleGreeted(target.host, greeting);
		CHECK_EQ(look().name, std::string("nexHEN"));
	}

	consoleRuns(target.host, { "nexHEN" }, 0);
	CHECK(look().name.empty());
	consoleRuns(target.host, { "nexHEN" });
	consoleRuns(target.host, {});
	CHECK(look().name.empty());
	forgetConsoleSaid("192.0.2.9");
}

// One that asks what runs there with a target and facts of its own (before a payload is sent, say).
ORBISLINK_TEST(looking_for_the_jailbreak_goes_by_the_greeting_it_was_given)
{
	orbislink::test::FakeHttpServer loader;
	CHECK(loader.start(9090));
	ProviderTarget target;
	target.host = "127.0.0.1";
	target.ps5 = true;
	target.installerPort = 9090;
	target.probeTimeoutMs = 1000;
	const auto look = [&target](const char *greeting) {
		ProviderFacts facts;
		facts.ftpOk = *greeting != 0;
		facts.ftpPort = facts.ftpOk ? orbislink::test::closedPort() : 0;
		facts.ftpGreeting = greeting;
		findJailbreak(target, makeConsoleProviders(target), facts);
	};
	forgetConsoleSaid(target.host);
	look(""); // nobody looked at its FTP yet, and this is no look
	CHECK_EQ(loader.connections(), 0);
	consoleGreeted(target.host, ""); // looked at, and silent
	look("220 GoldHEN FTP");
	CHECK_EQ(loader.connections(), 0);
	look("the port answered before, and is busy"); // no greeting: GoldHEN is not gone for it
	look("");
	CHECK_EQ(loader.connections(), 0);
	look("220 ready"); // another is there now
	CHECK(loader.connections() > 0);

	// Nobody greets by name, but GoldHEN's folder is there: it is read before the port is asked, not after.
	orbislink::test::FakeFtpServer ftp;
	CHECK(ftp.start());
	ftp.makeFolder("/data/GoldHEN");
	forgetConsoleSaid(target.host);
	const int before = loader.connections();
	const auto lookAt = [&target](uint16_t ftpPort) {
		ProviderFacts facts;
		facts.ftpOk = true;
		facts.ftpPort = ftpPort;
		facts.ftpGreeting = "220 ready";
		findJailbreak(target, makeConsoleProviders(target), facts);
	};
	lookAt(ftp.port());
	CHECK_EQ(loader.connections(), before);
	// A listing that failed does not say that the folder is gone.
	target.installerPort = 12800;
	lookAt(orbislink::test::closedPort());
	target.installerPort = 9090;
	CHECK_EQ(target.askedPort(), 12800);
	CHECK_EQ(loader.connections(), before);

	// Looked at and silent, it stays looked at: what the person said stands.
	forgetConsoleSaid(target.host);
	consoleGreeted(target.host, "");
	look("");
	CHECK_EQ(target.askedPort(), 9090);
	forgetConsoleSaid(target.host);
}

TEST_MAIN()
