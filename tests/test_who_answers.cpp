// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether the console that answers at a saved address is the one saved there (net/who_answers.h).
#include "orbislink/ftp/ftp_client.h"
#include "orbislink/net/console_locator.h"
#include "orbislink/net/who_answers.h"
#include "test_support.h"

#include <utility>

using namespace orbislink;

namespace {

const std::string kHere = "192.0.2.10", kThere = "192.0.2.24";

struct Network
{
	std::map<std::string, std::string> ids, macs;
	int64_t now = 1000000;
	int asked = 0;
	std::vector<std::string> told;
	WhoAnswers who { [this](const std::string &address) { ++asked; return ids.count(address) ? ids[address] : std::string(); },
		[this]() { return now; }, [this]() { return macs; } };
	Network()
	{
		who.setOnAnother([this](const std::string &address, const std::string &) { told.push_back(address); });
		who.know({ { "a", { kHere, "02:00:5E:10:00:0A", "" } }, { "b", { kThere, "", "" } } });
	}
	bool goes(const std::string &console = "a", const std::string &address = kHere)
	{
		std::string why;
		const bool may = who.mayChange(console, address, &why);
		CHECK_EQ(why.empty(), may);
		return may;
	}
};

} // namespace

ORBISLINK_TEST(only_another_host_id_is_another_console)
{
	Network net;
	CHECK(net.goes()); // it says nothing
	net.now += 60000;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	net.now += 5000;
	net.ids[kHere] = "not a host-id";
	CHECK(net.goes());
	net.now += 60000;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	CHECK(net.told == std::vector<std::string> { kHere });
	net.now += 5000;
	CHECK(!net.goes()); // told once, not each time
	CHECK_EQ(net.told.size(), size_t(1));
	net.now += 5000;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	net.now += 5000;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	CHECK_EQ(net.told.size(), size_t(2));
}

ORBISLINK_TEST(a_console_whose_host_id_is_not_known_is_any_but_the_others_of_the_list)
{
	Network net;
	net.ids[kThere] = net.ids["192.0.2.99"] = "02005e10000b";
	CHECK_EQ(net.who.lastAnswer(kThere), std::string());
	CHECK(net.goes("b", kThere) && net.goes("c", "192.0.2.99"));
	CHECK_EQ(net.asked, 1);
	// Its address was typed, and there the list's other one is: that one moved, and nothing meant for `b` goes to it.
	net.now += 5000;
	net.ids[kThere] = "02005e10000a";
	CHECK(!net.goes("b", kThere));
	CHECK(net.told == std::vector<std::string> { kThere });
	// Known since; and with none other to tell it from, one not known is not asked.
	net.ids[kThere] = "02005e10000b";
	net.who.know({ { "a", { kHere, "", "" } }, { "b", { kThere, "02005e10000a", "" } } });
	net.now += 5000;
	CHECK(!net.goes("b", kThere) && net.goes("a"));
	CHECK_EQ(net.who.lastAnswer(kThere), normaliseHardwareId("02005e10000b"));
	net.who.know({ { "a", { kHere, "", "" } } });
	net.asked = 0;
	CHECK(net.goes("a"));
	CHECK_EQ(net.asked, 0);
	WhoAnswers nobody({}); // Remote Play is not in this build
	nobody.know({ { "a", { kHere, "02005e10000a", "" } } });
	CHECK(nobody.mayChange("a", kHere));
}

// Work that began before the console moved still has the address of then, where another one may be.
ORBISLINK_TEST(a_console_that_moved_is_not_changed_where_it_was)
{
	Network net;
	net.ids = { { kHere, "02005e10000a" }, { kThere, "02005e10000b" } };
	net.who.know({ { "a", { kHere, "02005e10000a", "" } }, { "b", { kThere, "02005e10000b", "" } } });
	CHECK(net.goes("a", kHere) && net.goes("b", kThere));
	std::swap(net.ids[kHere], net.ids[kThere]);
	net.who.know({ { "a", { kThere, "02005e10000a", "" } }, { "b", { kHere, "02005e10000b", "" } } });
	// What was heard a moment ago is forgotten: each goes where it is now, and not where it was.
	CHECK(net.goes("a", kThere) && net.goes("b", kHere));
	CHECK(!net.goes("a", kHere) && !net.goes("b", kThere));
	CHECK(net.told.empty()); // it is known: nothing to look for
	std::string why;
	CHECK(!net.who.mayChange("a", kHere, &why) && why.find("another address by now") != std::string::npos);
	// Unless only the list changed: it says itself that it is still there. Silent, or never known, it does not.
	net.who.know({ { "a", { "192.0.2.77", "02005e10000a", "" } }, { "b", { "192.0.2.78", "", "" } } });
	CHECK(net.goes("a", kThere) && !net.goes("a", kHere) && !net.goes("b", kHere));
	net.ids.clear();
	net.now += 5000;
	CHECK(!net.goes("a", kThere));

	// The same, while it is being asked.
	WhoAnswers *asked = nullptr;
	WhoAnswers who([&asked, first = true](const std::string &address) mutable {
		asked->know({ { "a", { kThere, "02005e10000a", "" } } });
		return std::exchange(first, false) || address == kThere ? "02005e10000a" : "02005e10000b";
	}, [] { return int64_t(1); }, [] { return std::map<std::string, std::string>(); });
	asked = &who;
	who.know({ { "a", { kHere, "02005e10000a", "" } } });
	CHECK(!who.mayChange("a", kHere));
	CHECK(who.mayChange("a", kThere));

	// Another one of the list changes meanwhile: that is no answer about this one, which is asked again.
	int times = 0;
	WhoAnswers busy([&](const std::string &) {
		if(++times == 1)
			asked->know({ { "a", { kHere, "02005e10000a", "" } }, { "b", { kThere, "", "" } } });
		return "02005e10000a";
	}, [] { return int64_t(1); }, [] { return std::map<std::string, std::string>(); });
	asked = &busy;
	busy.know({ { "a", { kHere, "02005e10000a", "" } } });
	CHECK(busy.mayChange("a", kHere));
	CHECK_EQ(times, 2);
}

// An address typed for a console that is still at the one before: a hundred files deleted there are not a hundred questions.
ORBISLINK_TEST(one_still_at_its_address_of_before_is_asked_each_five_seconds_and_a_lost_reply_refuses_nothing)
{
	Network net;
	net.ids[kHere] = "02005e10000a";
	net.who.know({ { "a", { "192.0.2.77", "02005e10000a", "" } }, { "b", { kThere, "", "" } } });
	for(int i = 0; i < 100; ++i)
		CHECK(net.goes());
	CHECK_EQ(net.asked, 1);
	// The connection was lost, or the time is over: another may be there by now.
	net.who.askAgain(kHere);
	CHECK(net.goes());
	CHECK_EQ(net.asked, 2);
	net.now += 5000;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	net.ids.clear();
	net.now += 5000;
	CHECK(!net.goes()); // silent twice

	int times = 0;
	WhoAnswers lossy([&times](const std::string &) { return ++times % 2 ? std::string() : std::string("02005e10000a"); },
		[] { return int64_t(1); }, [] { return std::map<std::string, std::string>(); });
	lossy.know({ { "a", { kThere, "02005e10000a", "" } } });
	CHECK(lossy.mayChange("a", kHere));
	CHECK_EQ(times, 2);
}

ORBISLINK_TEST(an_answer_is_good_for_five_seconds_and_one_that_never_answered_is_asked_each_minute)
{
	Network net;
	CHECK(net.goes());
	net.now += 59999;
	CHECK(net.goes());
	CHECK_EQ(net.asked, 1);
	net.now += 1;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes() && net.goes());
	net.now += 4999;
	CHECK(net.goes());
	CHECK_EQ(net.asked, 2);
	net.now += 1;
	net.ids.clear();
	CHECK(net.goes());
	CHECK_EQ(net.asked, 3);
	net.now += 5000;
	CHECK(net.goes());
	CHECK_EQ(net.asked, 4);
}

// A lost reply, or a network that is coming back, is no reason to believe that the right one is there.
ORBISLINK_TEST(silence_takes_nothing_back)
{
	Network net;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	net.now += 5000;
	net.ids.clear();
	CHECK(!net.goes());
	net.now += 5000;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	// The router restarts: nobody answers, and soon the other one has its address.
	net.now += 5000;
	net.ids.clear();
	CHECK(net.goes());
	net.now += 5000;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	// Nor does a change in the list, of another one: they are asked again, and that is all.
	net.ids.clear();
	net.who.know({ { "a", { kHere, "02:00:5E:10:00:0A", "" } }, { "b", { kThere, "", "" } }, { "c", { "192.0.2.30", "", "" } } });
	const int before = net.asked;
	CHECK(!net.goes());
	CHECK_EQ(net.asked, before + 1);
}

// What a console that left the list still had under way ends there, or nowhere.
ORBISLINK_TEST(a_console_that_left_the_list_is_still_checked)
{
	Network net;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	net.who.know({ { "b", { kThere, "", "" } } });
	CHECK(net.goes());
	net.now += 5000;
	net.ids[kHere] = "02005e10000b";
	CHECK(!net.goes());
	CHECK(net.told.empty()); // nobody is looking for it
	net.who.know({ { "c", { kHere, "02005e10000c", "" } } }); // one of the list that has its address is
	CHECK(!net.goes() && net.told.empty() && !net.goes("c"));
	CHECK_EQ(net.told.size(), size_t(1));
	net.told.clear();
	net.who.know({ { "a", { kHere, "02005e10000a", "" } } }); // back
	CHECK(!net.goes());
	CHECK_EQ(net.told.size(), size_t(1));
}

// The host-id may not be the adapter's: a console that answers from the one it had is that console.
ORBISLINK_TEST(the_same_adapter_is_the_same_console)
{
	Network net;
	net.who.know({ { "a", { kHere, "02005e10000a", "02:00:5e:20:00:0a" } } });
	net.ids[kHere] = "02005e10000b";
	net.macs[kHere] = "02-00-5E-20-00-0A";
	CHECK(net.goes());
	net.macs[kHere] = "02-00-5E-20-00-0B";
	CHECK(!net.goes());
	net.macs.clear();
	CHECK(!net.goes());

	// An extender lends its adapter to all behind it: another one of the list that says who it is, is that one.
	net.macs[kHere] = "02-00-5E-20-00-0A";
	CHECK(net.goes());
	net.who.know({ { "a", { kHere, "02005e10000a", "02:00:5e:20:00:0a" } }, { "b", { kThere, "02005E10000B", "02:00:5e:20:00:0a" } } });
	CHECK(!net.goes());
}

// A connection that is lost may be the two changing places: the next thing meant for one asks first, however soon.
ORBISLINK_TEST(a_lost_connection_makes_it_ask_again)
{
	Network net;
	net.ids[kHere] = "02005e10000a";
	CHECK(net.goes());
	net.ids[kHere] = "02005e10000b";
	CHECK(net.goes());
	net.who.askAgain(kHere);
	CHECK(!net.goes());
}

// With Remote Play off nobody says who it is: two that changed places are known by their adapters, once both are seen there.
ORBISLINK_TEST(silent_consoles_that_changed_places_are_told_by_their_adapters)
{
	Network net;
	const std::string a = "02:00:5e:20:00:0a", b = "02:00:5e:20:00:0b";
	net.who.know({ { "a", { kHere, "02005e10000a", a } }, { "b", { kThere, "", b } } });
	CHECK(net.goes()); // not seen yet
	net.macs = { { kHere, a }, { kThere, b } };
	CHECK(net.goes() && net.goes("b", kThere));
	net.macs = { { kHere, b }, { kThere, b } }; // an extender answers for both
	CHECK(net.goes() && net.goes("b", kThere));
	net.macs = { { kHere, b }, { kThere, a } };
	CHECK(!net.goes() && !net.goes("b", kThere));
	net.macs = { { kHere, "02:00:5e:20:00:0c" } }; // of none of the list: a new adapter
	CHECK(net.goes());
	CHECK(net.who.listed("b"));
	net.who.know({ { "a", { kHere, "", a } } });
	CHECK(!net.who.listed("b"));

	// So it is of two that said who they are, and went quiet before they changed places.
	Network quiet;
	quiet.ids = { { kHere, "02005e10000a" }, { kThere, "02005e10000b" } };
	quiet.macs = { { kHere, a }, { kThere, b } };
	quiet.who.know({ { "a", { kHere, "02005e10000a", a } }, { "b", { kThere, "02005e10000b", b } } });
	CHECK(quiet.goes() && quiet.goes("b", kThere));
	quiet.now += 5000;
	quiet.ids.clear();
	CHECK(quiet.goes() && quiet.goes("b", kThere));
	quiet.macs = { { kHere, b }, { kThere, a } };
	CHECK(!quiet.goes() && !quiet.goes("b", kThere));
}

// Two ask at once: the one that hears nothing does not undo what the other heard.
ORBISLINK_TEST(a_silence_does_not_undo_what_another_heard_meanwhile)
{
	std::function<void()> meanwhile;
	std::string says = "02005e10000b";
	WhoAnswers who([&](const std::string &) {
		if(meanwhile)
			std::exchange(meanwhile, nullptr)();
		return says;
	}, []() { return int64_t(1); }, []() { return std::map<std::string, std::string>(); });
	who.know({ { "a", { kHere, "02005e10000a", "" } } });
	bool other = true;
	meanwhile = [&]() {
		other = who.mayChange("a", kHere);
		says.clear();
	};
	CHECK(!who.mayChange("a", kHere));
	CHECK(!other);
}

// The FTP client asks before anything that changes something, and nothing is sent when it may not: here no server is needed.
ORBISLINK_TEST(ftp_changes_nothing_on_another_console)
{
	FtpClient::Config config;
	config.host = "192.0.2.10";
	config.maxRetries = 1;
	int asked = 0;
	config.mayChange = [&asked](std::string *why) {
		++asked;
		*why = "another one";
		return false;
	};
	FtpClient ftp(config);
	const std::string file = __FILE__;
	for(const std::function<FtpResult()> &change : std::vector<std::function<FtpResult()>> {
			[&]() { return ftp.removeFile("/data/x"); }, [&]() { return ftp.removeDirectory("/data/x"); },
			[&]() { return ftp.rename("/data/x", "/data/y"); }, [&]() { return ftp.makeDirectory("/data/x"); },
			[&]() { return ftp.setPermissions("/data/x", "777"); }, [&]() { return ftp.command("SITE X"); } })
	{
		const int before = asked;
		const FtpResult result = change();
		CHECK(!result.ok && asked > before);
		CHECK_EQ(result.message, std::string("another one"));
	}
}

TEST_MAIN()
