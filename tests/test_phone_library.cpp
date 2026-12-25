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
	void connect(int64_t freeBytes = -1, bool on = true)
	{
		library.setConsole({ kConsole, "ps4", on, freeBytes });
	}
	void installed(std::vector<InstalledTitle> titles)
	{
		library.setInstalled(kConsole, std::make_shared<const std::vector<InstalledTitle>>(std::move(titles)));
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
	fixture.library.setQueue({ packageOf(fixture.folders.items().front()) });
	fixture.installed({ title("01.09", { { "app", "" }, { "patch", "" } }) });
	CHECK_EQ(fixture.stands("update.pkg"), std::string("old/installed"));
	// Another console: nothing of the last one is said of it.
	fixture.library.setConsole({ "11111111", "ps4", true, -1 });
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
	fixture.installed({ title("01.08", { { "app", "" } }) }); // read of the one before, and late
	CHECK_EQ(fixture.stands("game.pkg"), std::string("/unknown"));
}

ORBISLINK_TEST(the_revision_changes_with_what_the_list_says_and_only_then)
{
	Fixture fixture("rev");
	fixture.connect();
	const std::string first = fixture.rev();
	CHECK_EQ(fixture.library.listing()["rev"].toString(), first);
	fixture.connect(1000); // its room is not in the list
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
	fixture.library.setQueue({ packageOf(fixture.folders.items().front()) });
	CHECK(fixture.rev() != before);
	CHECK_EQ(fixture.library.listing()["rev"].toString(), fixture.rev());
}

ORBISLINK_TEST(what_is_asked_for_goes_whole_or_says_why)
{
	Fixture fixture("order");
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("unknown: the PC is connected to another console"));
	fixture.connect(-1, false);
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
	// The queue has it, then it is over and gone: it can go again.
	fixture.library.setQueue({ packageOf(fixture.folders.items().front()) });
	std::vector<InstallPackage> all;
	for(const SharedItem &item : fixture.folders.items())
		all.push_back(packageOf(item));
	fixture.library.setQueue(all);
	fixture.library.setQueue({});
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
	fixture.connect(size + 10);
	fixture.installed({});
	CHECK_EQ(fixture.order({ "game.pkg" }), std::string("game.pkg"));
	CHECK_EQ(fixture.order({ "update.pkg" }), std::string("Not enough space on the console"));
}

ORBISLINK_TEST(a_job_shows_the_name_and_picture_of_its_game)
{
	Fixture fixture("face");
	fixture.connect();
	CHECK_EQ(fixture.library.face("cusa00001").title, std::string("Example Game"));
	CHECK_EQ(fixture.library.face("CUSA00002").title, std::string("Another Game")); // its update's name, better than none
	CHECK(fixture.library.face("CUSA00009").title.empty() && fixture.library.face("").title.empty());
	fixture.installed({ title("01.00", { { "app", "" } }) });
	CHECK_EQ(fixture.library.face("CUSA00001").title, std::string("Example Game"));
	fs::remove(fixture.path / "game.pkg");
	fixture.folders.scan();
	CHECK_EQ(fixture.library.face("CUSA00001").title, std::string("Example Game, on the console"));
}

TEST_MAIN()
