// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The library as a phone sees it: each thing with how it stands on the
// console, and what of it goes there. All made up: no game, no real title.
#include "orbislink/library/phone_library.h"
#include "test_fixtures.h"
#include "test_support.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace orbislink;
using namespace orbislink::library;
using namespace orbislink_test;
namespace fs = std::filesystem;

namespace {

const char *const kConsole = "0a0b0c0d";

std::vector<uint8_t> package(const std::string &titleId, const std::string &title, const std::string &category,
	const std::string &version, const std::string &label)
{
	PkgOptions options;
	options.contentId = "UP0000-" + titleId + "_00-" + label;
	options.contentType = category == "ac" ? 0x1B : 0x1A;
	options.contentFlags = category == "gp" ? 0x40000000 : 0;
	options.sfoEntries = { { "APP_VER", version }, { "CATEGORY", category }, { "CONTENT_ID", options.contentId },
		{ "TITLE", title }, { "TITLE_ID", titleId }, { "VERSION", version } };
	return buildPkg(options);
}

struct Fixture
{
	fs::path path;
	SharedFolders folders;
	PhoneLibrary library { folders };

	explicit Fixture(const std::string &name) : path(fs::current_path() / (".orbislink-test-phone-" + name))
	{
		fs::remove_all(path);
		fs::create_directories(path);
		write("game.pkg", package("CUSA00001", "Example Game", "gd", "01.00", "GAME000000000001"));
		write("update.pkg", package("CUSA00001", "Example Game", "gp", "01.08", "GAME000000000001"));
		write("extra.pkg", package("CUSA00001", "Extra Level", "ac", "01.00", "EXTRAPACK0000001"));
		write("lonely.pkg", package("CUSA00002", "Another Game", "gp", "01.02", "GAME000000000002"));
		folders.setFolders({ path.u8string() });
		folders.scan();
	}
	~Fixture()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
	void write(const std::string &name, const std::vector<uint8_t> &bytes) const
	{
		std::ofstream out(path / name, std::ios::binary);
		out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}
	void connect(bool on = true) { library.setConsole({ kConsole, "ps4", on }); }
	void installed(std::vector<InstalledTitle> titles, int64_t freeBytes = -1)
	{
		library.setInstalled(kConsole, std::make_shared<const std::vector<InstalledTitle>>(std::move(titles)), freeBytes);
	}
	using State = PhoneLibrary::Job::State;
	PhoneLibrary::Job job(const std::string &id, const std::string &name, State state = State::Open) const
	{
		for(const SharedItem &item : folders.items())
			if(item.name == name)
				return { id, packageOf(item), state };
		throw Failure { "not listed: " + name };
	}
	std::string id(const std::string &name) const
	{
		for(const SharedItem &item : folders.items())
			if(item.name == name)
				return item.id;
		throw Failure { "not listed: " + name };
	}
	// "refusal/game" of a file, as the list says it.
	std::string stands(const std::string &name) const
	{
		const Json list = library.listing();
		for(const Json &item : list["items"].items())
			if(item["name"].toString() == name)
				return item["refusal"].toString() + "/" + item["game"].toString();
		return "not listed";
	}
	std::string rev() const { return library.summary()["rev"].toString(); }
	// The files that go, or why none does.
	std::string order(const std::vector<std::string> &names, const std::string &console = kConsole)
	{
		std::vector<std::string> ids;
		for(const std::string &name : names)
			ids.push_back(id(name));
		const PhoneLibrary::Order order = library.order(console, ids);
		std::string text = order.unknown ? "unknown: " + order.error : order.error;
		for(const SharedItem &item : order.goes)
			text += (text.empty() ? "" : " ") + item.name;
		return text;
	}
};

InstalledTitle title(const std::string &version, const std::vector<std::pair<std::string, std::string>> &parts)
{
	InstalledTitle title;
	title.titleId = "CUSA00001";
	title.title = "Example Game, on the console";
	title.version = version;
	for(const auto &[kind, label] : parts)
	{
		InstalledPart part;
		part.kind = kind;
		part.label = label;
		title.parts.push_back(part);
	}
	return title;
}

} // namespace

ORBISLINK_TEST(the_list_says_how_each_thing_stands_there)
{
	Fixture fixture("stands");
	CHECK_EQ(fixture.folders.items().size(), size_t(4));
	fixture.connect();
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown")); // not read yet
	fixture.installed({});
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/"));
	CHECK_EQ(fixture.stands("update.pkg"), std::string("/")); // without its game: the page says it
	fixture.installed({ title("01.08", { { "app", "" }, { "patch", "" } }) });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("installed/installed"));
	CHECK_EQ(fixture.stands("update.pkg"), std::string("installed/installed"));
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("/installed"));
	CHECK_EQ(fixture.stands("lonely.pkg"), std::string("/"));
	fixture.library.setJobs({ fixture.job("t1", "lonely.pkg") });
	fixture.installed({ title("01.09", { { "app", "" }, { "patch", "" } }) });
	CHECK_EQ(fixture.stands("update.pkg"), std::string("old/installed"));
	// Another console: nothing of the last one is said of it.
	fixture.library.setConsole({ "11111111", "ps4", true });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
	fixture.installed({ title("01.08", { { "app", "" } }) }); // read of the one before, and late
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
}

ORBISLINK_TEST(a_ps5s_updates_and_add_ons_keep_the_rules_too)
{
	Fixture f("ps5");
	f.write("five-c.pkg", buildPs5Pkg(0x20, 0, "GAME000000000005", "Five", "01.000.000"));
	f.write("five-b.pkg", buildPs5Pkg(0x20, 0x40000000, "GAME000000000005", "Five", "01.002.000"));
	f.write("five-a.pkg", buildPs5Pkg(0x21, 0, "EXTRAPACK0000005", "Five Extra", "01.000.000"));
	f.folders.scan();
	f.library.setConsole({ kConsole, "ps5", true });
	InstalledTitle there = title("01.002.000", { { "app", "" }, { "patch", "" } });
	there.titleId = "PPSA01234";
	f.installed({ there });
	CHECK_EQ(f.stands("five-c.pkg"), std::string("installed/installed"));
	CHECK_EQ(f.stands("five-b.pkg"), std::string("installed/installed"));
	CHECK_EQ(f.stands("five-a.pkg"), std::string("/installed"));
	f.installed({});
	CHECK_EQ(f.order({ "five-a.pkg", "five-b.pkg", "five-c.pkg" }), std::string("five-c.pkg five-b.pkg five-a.pkg"));
}

ORBISLINK_TEST(the_revision_changes_with_what_the_list_says_and_only_then)
{
	Fixture fixture("rev");
	fixture.connect();
	const std::string first = fixture.rev();
	CHECK_EQ(fixture.library.listing()["rev"].toString(), first);
	fixture.connect(false); // nor whether it is on
	CHECK_EQ(fixture.rev(), first);
	fixture.connect();
	CHECK_EQ(fixture.rev(), first);
	fixture.installed({});
	const std::string read = fixture.rev();
	CHECK(read != first);
	fixture.installed({});
	CHECK_EQ(fixture.rev(), read);
	fixture.installed({ title("01.00", { { "app", "" } }) });
	const std::string game = fixture.rev();
	CHECK(game != read);
	fixture.installed({ title("01.08", { { "app", "" }, { "patch", "" } }) });
	CHECK(fixture.rev() != game);
	const std::string before = fixture.rev();
	fixture.library.setJobs({ fixture.job("t1", "lonely.pkg") });
	CHECK(fixture.rev() != before);
	CHECK_EQ(fixture.library.listing()["rev"].toString(), fixture.rev());
}

ORBISLINK_TEST(what_is_asked_for_goes_whole_or_says_why)
{
	Fixture fixture("order");
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("unknown: the PC is connected to another console"));
	fixture.connect(false);
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("The console is off or not on the network."));
	fixture.connect();
	fixture.installed({});
	CHECK_EQ(fixture.order({ "game.pkg" }, "11111111"), std::string("unknown: the PC is connected to another console"));
	CHECK_EQ(fixture.order({ "update.pkg" }), std::string("the game is not on that console"));
	CHECK_EQ(fixture.order({ "extra.pkg", "update.pkg", "game.pkg" }), std::string("game.pkg update.pkg extra.pkg"));
	// The queue has not said it yet: asked again, it does not go twice.
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("already in the queue"));
	CHECK_EQ(fixture.order({ "lonely.pkg" }), std::string("the game is not on that console"));
	const PhoneLibrary::Order none = fixture.library.order(kConsole, { std::string(32, '0') });
	CHECK(none.unknown && !none.error.empty() && none.goes.empty());
}

ORBISLINK_TEST(two_phones_at_once_get_it_there_once)
{
	Fixture fixture("race");
	fixture.connect();
	fixture.installed({});
	const std::string id = fixture.id("game.pkg");
	std::atomic<int> went { 0 };
	std::vector<std::thread> phones;
	for(int i = 0; i < 8; ++i)
		phones.emplace_back([&]() {
			went += static_cast<int>(fixture.library.order(kConsole, { id }).goes.size());
			fixture.library.listing();
			fixture.library.face("CUSA00001");
		});
	for(std::thread &phone : phones)
		phone.join();
	CHECK_EQ(went.load(), 1);
	// The queue has it, then it is cancelled: it can go again.
	fixture.library.setJobs({ fixture.job("t1", "game.pkg") });
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("already in the queue"));
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", Fixture::State::Failed) });
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
}

ORBISLINK_TEST(room_counts_what_is_queued)
{
	Fixture fixture("room");
	fixture.installed({});
	int64_t size = 0;
	for(const SharedItem &item : fixture.folders.items())
		if(item.name == "game.pkg")
			size = item.size;
	fixture.connect();
	CHECK_EQ(fixture.library.room(), int64_t(-1));
	fixture.installed({}, size + 10);
	CHECK_EQ(fixture.library.room(), size + 10);
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
	CHECK_EQ(fixture.order({ "update.pkg" }), std::string("Not enough space on the console"));
	CHECK_EQ(fixture.library.room(), int64_t(10));
}

ORBISLINK_TEST(a_job_shows_the_name_and_picture_of_its_game)
{
	Fixture fixture("face");
	fixture.connect();
	CHECK(fixture.library.face("CUSA00001").title.empty()); // the window's thread does not wait for it
	fixture.library.refresh();
	CHECK_EQ(fixture.library.face("cusa00001").title, std::string("Example Game"));
	CHECK_EQ(fixture.library.face("CUSA00002").title, std::string("Another Game")); // its update's name, better than none
	CHECK(fixture.library.face("CUSA00009").title.empty() && fixture.library.face("").title.empty());
	fixture.installed({ title("01.00", { { "app", "" } }) });
	fixture.library.refresh();
	CHECK_EQ(fixture.library.face("CUSA00001").title, std::string("Example Game"));
	fs::remove(fixture.path / "game.pkg");
	fixture.folders.scan();
	fixture.library.refresh();
	CHECK_EQ(fixture.library.face("CUSA00001").title, std::string("Example Game, on the console"));
}

ORBISLINK_TEST(what_has_just_got_there_is_not_offered_until_it_is_seen)
{
	using State = Fixture::State;
	Fixture fixture("arrives");
	fixture.connect();
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("t1", "game.pkg") });
	CHECK(!fixture.library.arrivals());
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done) });
	CHECK(fixture.library.arrivals());
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	// The console was read while it was still installing: it does not have it yet.
	fixture.installed({});
	CHECK(fixture.library.arrivals());
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("already in the queue"));
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done) });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	// Not read whole: nothing is known, and nothing is forgotten.
	fixture.library.setInstalled(kConsole, nullptr);
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	fixture.installed({ title("01.00", { { "app", "" } }) });
	CHECK(!fixture.library.arrivals());
	CHECK_EQ(fixture.stands("game.pkg"), std::string("installed/installed"));
	// Taken off the console: it can go again, though the job is in the history.
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done) });
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
}

ORBISLINK_TEST(what_got_there_is_waited_for_while_something_big_still_goes)
{
	using State = Fixture::State;
	using std::chrono::minutes;
	Fixture fixture("waits");
	const auto now = std::chrono::steady_clock::now();
	fixture.connect();
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("t1", "game.pkg"), fixture.job("t2", "lonely.pkg") }, true, now);
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t2", "lonely.pkg") }, false, now);
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t2", "lonely.pkg") }, false, now + minutes(90));
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	// Nobody is looking, so it is not read: the same.
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t2", "lonely.pkg", State::Failed) }, false, now + minutes(180));
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	// The rest waits in a paused queue, and the console does not show it: not for ever.
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t2", "lonely.pkg") }, true, now + minutes(189));
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t2", "lonely.pkg") }, true, now + minutes(191));
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
}

ORBISLINK_TEST(a_copy_is_followed_by_its_install)
{
	using State = Fixture::State;
	Fixture fixture("copy");
	fixture.connect();
	const int64_t size = fixture.job("", "game.pkg").package.size;
	fixture.installed({}, size + 10);
	fixture.library.setJobs({ fixture.job("copy", "game.pkg") });
	fixture.library.setJobs({ fixture.job("copy", "game.pkg", State::Done) });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
	fixture.library.setJobs({ fixture.job("copy", "game.pkg", State::Done), fixture.job("install", "game.pkg") });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("queued/queued"));
	CHECK_EQ(fixture.library.room(), int64_t(10)); // once, not twice
	fixture.library.setJobs({ fixture.job("copy", "game.pkg", State::Done), fixture.job("install", "game.pkg", State::Failed) });
	CHECK(fixture.library.again("install"));
	std::string error;
	CHECK(fixture.library.retry(kConsole, { "install" }, &error) == std::vector<std::string> { "install" });
}

ORBISLINK_TEST(what_a_reading_cannot_show_is_not_waited_for)
{
	using State = Fixture::State;
	Fixture fixture("theme");
	fixture.connect();
	InstallPackage theme;
	theme.kind = "theme";
	theme.title = "A theme";
	theme.size = 7;
	fixture.library.setJobs({ { "t1", theme, State::Open } });
	fixture.library.setJobs({ { "t1", theme, State::Done } });
	CHECK(fixture.library.arrivals());
	fixture.installed({});
	CHECK(!fixture.library.arrivals());
}

ORBISLINK_TEST(a_job_that_had_ended_may_be_of_another_console)
{
	using State = Fixture::State;
	Fixture fixture("history");
	fixture.connect();
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done) });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
	// Nor may it be told together with another of its title: they may be from any day.
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Done), fixture.job("t0", "game.pkg", State::Failed) });
	CHECK(fixture.library.orderOf("t0") != fixture.library.orderOf("t1"));
	fixture.library.setJobs({ fixture.job("t2", "game.pkg") });
	fixture.library.setConsole({ "11111111", "ps4", true });
	fixture.library.setJobs({ fixture.job("t2", "game.pkg", State::Done) });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
}

ORBISLINK_TEST(what_was_over_before_it_was_seen_open_is_no_longer_promised)
{
	using State = Fixture::State;
	Fixture fixture("quick");
	fixture.connect();
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("t0", "game.pkg", State::Failed) }); // from another day
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
	fixture.library.setJobs({ fixture.job("t0", "game.pkg", State::Failed) });
	CHECK_EQ(fixture.library.whyNotAgain("t0"), std::string("already in the queue"));
	fixture.library.setJobs({ fixture.job("t1", "game.pkg", State::Failed), fixture.job("t0", "game.pkg", State::Failed) });
	CHECK_EQ(fixture.library.whyNotAgain("t1"), std::string());
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
	fixture.library.setJobs({ fixture.job("t2", "game.pkg", State::Done), fixture.job("t1", "game.pkg", State::Failed) });
	CHECK(fixture.library.arrivals());
	CHECK_EQ(fixture.stands("game.pkg"), std::string("arriving/queued"));
}

ORBISLINK_TEST(tried_again_with_what_failed_with_it)
{
	using State = Fixture::State;
	Fixture fixture("again");
	fixture.connect();
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("g", "game.pkg"), fixture.job("u", "update.pkg"), fixture.job("x", "lonely.pkg") });
	CHECK(!fixture.library.orderOf("g").empty() && fixture.library.orderOf("g") == fixture.library.orderOf("u"));
	CHECK(fixture.library.orderOf("g") != fixture.library.orderOf("x") && fixture.library.orderOf("?").empty());
	// Asked for later, while its game is still open: one with it.
	fixture.library.setJobs({ fixture.job("g", "game.pkg"), fixture.job("u", "update.pkg"), fixture.job("d", "extra.pkg") });
	CHECK(fixture.library.orderOf("d") == fixture.library.orderOf("g"));
	fixture.library.setJobs({ fixture.job("u", "update.pkg", State::Failed), fixture.job("g", "game.pkg", State::Failed) });
	CHECK(fixture.library.again("g") && fixture.library.again("u") && !fixture.library.again("?"));
	std::string error;
	CHECK(fixture.library.retry(kConsole, { "u" }, &error).empty());
	CHECK_EQ(error, std::string("the game is not on that console"));
	CHECK(fixture.library.retry(kConsole, { "u", "g" }, &error) == (std::vector<std::string> { "g", "u" }) && error.empty());
	// Asked for a second time before the queue says it.
	CHECK(fixture.library.retry(kConsole, { "u", "g" }, &error).empty());
	CHECK_EQ(error, std::string("already in the queue"));
	fixture.installed({ title("01.08", { { "app", "" }, { "patch", "" } }) });
	CHECK(!fixture.library.again("g") && !fixture.library.again("u"));
}

ORBISLINK_TEST(what_a_phone_sent_keeps_the_same_rules)
{
	Fixture fixture("received");
	const std::vector<InstallPackage> game = { fixture.job("", "game.pkg").package };
	CHECK_EQ(fixture.library.take(kConsole, game).error, std::string("The console is off or not on the network."));
	fixture.connect();
	fixture.installed({});
	CHECK(fixture.library.stands(game[0]) == std::make_pair(std::string(), std::string()));
	const std::string before = fixture.rev();
	CHECK(fixture.library.take(kConsole, game).goes == std::vector<size_t> { 0 });
	CHECK(fixture.rev() != before); // the list says it at once
	CHECK_EQ(fixture.library.take(kConsole, game).error, std::string("already in the queue"));
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("already in the queue"));
	CHECK(fixture.library.stands(game[0]) == std::make_pair(std::string("queued"), std::string("queued")));
}

ORBISLINK_TEST(nothing_asked_for_another_console_goes_to_this_one)
{
	using State = Fixture::State;
	Fixture fixture("other");
	const std::string other = "11111111", said = "the PC is connected to another console";
	const std::vector<InstallPackage> game = { fixture.job("", "game.pkg").package };
	fixture.connect();
	fixture.installed({});
	fixture.library.setJobs({ fixture.job("g", "game.pkg", State::Failed) });
	std::string error;
	CHECK(fixture.library.retry(other, { "g" }, &error).empty());
	CHECK_EQ(error, said);
	CHECK_EQ(fixture.library.take(other, game).error, said);
	CHECK_EQ(fixture.library.take(other, {}).error, said);
	CHECK_EQ(fixture.library.take("", {}).error, said);
	CHECK(fixture.library.take(kConsole, {}).error.empty());
	CHECK(fixture.library.stands(game[0]).first.empty()); // nor is any of it on its way
}

ORBISLINK_TEST(a_copy_that_installs_goes_whole_or_not_at_all)
{
	Fixture fixture("whole");
	fixture.connect();
	fixture.installed({ title("01.00", { { "app", "" } }) });
	const InstallPackage game = fixture.job("", "game.pkg").package, update = fixture.job("", "update.pkg").package;
	const PhoneLibrary::Taken none = fixture.library.take(kConsole, { game, update }, true);
	CHECK(none.goes.empty());
	CHECK_EQ(none.error, std::string("already installed on that console"));
	CHECK(fixture.library.stands(update).first.empty());
	CHECK_EQ(fixture.library.take(kConsole, { update }, true).goes.size(), size_t(1));
}

ORBISLINK_TEST(a_folder_that_did_not_list_takes_nothing_from_what_was_known)
{
	Fixture fixture("unread");
	fixture.connect();
	const InstallPackage extra = fixture.job("", "extra.pkg").package;
	InstalledTitle half = title("01.00", { { "app", "" } });
	half.unread = { "addon" };
	// Never read: whether it is there is not known.
	fixture.installed({ half });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("/unknown"));
	CHECK(fixture.library.stands(extra) == std::make_pair(std::string(), std::string("unknown")));
	CHECK_EQ(fixture.stands("game.pkg"), std::string("installed/installed"));
	const InstalledTitle all = title("01.00", { { "app", "" }, { "addon", "EXTRAPACK0000001" } });
	fixture.installed({ all });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("installed/installed"));
	for(int again = 0; again < 2; ++again)
	{
		fixture.installed({ half });
		CHECK_EQ(fixture.stands("extra.pkg"), std::string("installed/installed"));
	}
	// Another add-on of it: it was not there, and may be by now.
	half.unread = { "addon" };
	fixture.installed({ title("01.00", { { "app", "" }, { "addon", "OTHERPACK0000001" } }) });
	fixture.installed({ half });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("/unknown"));
	// Only the folder of another one did not list: this one is known not to be there.
	fixture.installed({ all });
	half.unread = { "addon/OTHERPACK0000001" };
	fixture.installed({ half });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("/installed"));
	half.unread = { "addon/EXTRAPACK0000001" };
	fixture.installed({ all });
	fixture.installed({ half });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("installed/installed"));
	// An update, when neither the folder nor the version says it.
	InstalledTitle nameless = title("", { { "app", "" } });
	nameless.unread = { "patch" };
	fixture.installed({ nameless });
	CHECK_EQ(fixture.stands("update.pkg"), std::string("/unknown"));
	nameless.version = "01.00";
	fixture.installed({ nameless });
	CHECK_EQ(fixture.stands("update.pkg"), std::string("/installed"));
	// Read, and gone.
	fixture.installed({ title("01.00", { { "app", "" } }) });
	CHECK_EQ(fixture.stands("extra.pkg"), std::string("/installed"));
}

TEST_MAIN()
