// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What goes to a console and what does not: tools/phone-drawing/RULES.md.
#include "orbislink/library/install_rules.h"
#include "test_support.h"

using namespace orbislink;
using namespace orbislink::library;

namespace {

const char *const kGame = "CUSA00001";

InstallPackage thing(const char *kind, const char *version = "", int64_t size = 10, const char *label = "",
	const char *titleId = kGame, const char *platform = "ps4")
{
	InstallPackage package;
	package.kind = kind;
	package.titleId = titleId;
	package.title = std::string("Example ") + kind + label;
	package.version = version;
	package.label = label;
	package.platform = platform;
	package.size = size;
	return package;
}

InstalledTitle there(const char *version, std::vector<InstalledPart> parts)
{
	InstalledTitle title;
	title.titleId = kGame;
	title.version = version;
	title.parts = std::move(parts);
	return title;
}

InstalledPart part(const char *kind, int64_t size, const char *label = "")
{
	InstalledPart part;
	part.kind = kind;
	part.size = size;
	part.label = label;
	return part;
}

std::string codes(const InstallPlan &plan)
{
	std::string text;
	for(const Refusal refusal : plan.each)
		text += (text.empty() ? "" : ",") + std::string(refusal == Refusal::None ? "goes" : refusalCode(refusal));
	return text + ">" + refusalCode(plan.nothing);
}

} // namespace

ORBISLINK_TEST(what_is_there_is_not_sent_again)
{
	const std::vector<InstalledTitle> have = { there("01.05", { part("app", 100), part("patch", 20), part("addon", 5, "EXTRAPACK0000001") }) };
	InstallTarget console;
	console.platform = "ps4";
	console.installed = &have;
	CHECK(refusalOf(thing("game"), console) == Refusal::Installed);
	CHECK(refusalOf(thing("disc"), console) == Refusal::Installed);
	CHECK(refusalOf(thing("update", "01.05"), console) == Refusal::Installed);
	CHECK(refusalOf(thing("update", "1.5"), console) == Refusal::Installed);
	CHECK(refusalOf(thing("update", "01.04", 20), console) == Refusal::Older);
	CHECK(refusalOf(thing("update", "01.10"), console) == Refusal::None);
	CHECK(refusalOf(thing("update", "", 20), console) == Refusal::Installed);
	CHECK(refusalOf(thing("update", "", 21), console) == Refusal::None);
	CHECK(refusalOf(thing("addon", "", 9, "extrapack0000001"), console) == Refusal::Installed);
	CHECK(refusalOf(thing("addon", "", 5, "EXTRAPACK0000002"), console) == Refusal::None);
	// A theme has the title ID of its game, and is not the game.
	CHECK(refusalOf(thing("theme"), console) == Refusal::None);
	CHECK(gameThere("cusa00001", console) == GameThere::Installed);
	CHECK(gameThere("", console) == GameThere::No);
}

ORBISLINK_TEST(an_update_older_than_the_game_itself)
{
	const std::vector<InstalledTitle> have = { there("01.10", { part("app", 100) }) };
	InstallTarget console;
	console.installed = &have;
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::Older);
	CHECK(refusalOf(thing("update", "01.11"), console) == Refusal::None);
}

ORBISLINK_TEST(what_is_on_its_way_is_not_sent_again)
{
	const std::vector<InstalledTitle> nothing;
	InstallTarget console;
	console.installed = &nothing;
	console.queued = { thing("game"), thing("update", "01.08") };
	CHECK(refusalOf(thing("game"), console) == Refusal::Queued);
	CHECK(refusalOf(thing("disc"), console) == Refusal::Queued);
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::Queued);
	CHECK(refusalOf(thing("update", "01.05"), console) == Refusal::Older);
	CHECK(refusalOf(thing("update", "01.09"), console) == Refusal::None);
	CHECK(refusalOf(thing("addon", "", 1, "EXTRAPACK0000001"), console) == Refusal::None); // its game goes ahead of it
	CHECK(gameThere(kGame, console) == GameThere::Queued);
	// Two themes are two things, though they have the title ID of one game.
	console.queued = { thing("theme", "", 1) };
	CHECK(refusalOf(thing("theme", "", 2), console) == Refusal::None);
	CHECK(refusalOf(thing("theme", "", 1), console) == Refusal::Queued);
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::NoGame); // a theme is not its game
}

ORBISLINK_TEST(nothing_goes_without_its_game)
{
	const std::vector<InstalledTitle> nothing;
	InstallTarget console;
	console.installed = &nothing;
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::NoGame);
	CHECK(refusalOf(thing("addon"), console) == Refusal::NoGame);
	CHECK(refusalOf(thing("addon"), console, { thing("game") }) == Refusal::None);
	CHECK(refusalOf(thing("addon"), console, { thing("game", "", 1, "", "CUSA00002") }) == Refusal::NoGame);
	// The add-on's folder is left on the console, and the game is not.
	const std::vector<InstalledTitle> left = { there("", { part("addon", 5, "EXTRAPACK0000001") }) };
	console.installed = &left;
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::NoGame);
	CHECK(refusalOf(thing("game"), console) == Refusal::None);
	// Not read: nobody says that the game is missing.
	console.installed = nullptr;
	CHECK(refusalOf(thing("update", "01.08"), console) == Refusal::None);
	CHECK(gameThere(kGame, console) == GameThere::Unknown);
}

ORBISLINK_TEST(the_kind_of_console)
{
	InstallTarget console;
	console.platform = "ps4";
	CHECK(refusalOf(thing("game", "", 1, "", "PPSA00001", "ps5"), console) == Refusal::OnlyPs5);
	console.platform = "ps5";
	CHECK(refusalOf(thing("game", "", 1, "", "PPSA00001", "ps5"), console) == Refusal::None);
	CHECK(refusalOf(thing("game"), console) == Refusal::None); // a PS5 plays a PS4 game
	console.platform.clear();
	CHECK(refusalOf(thing("game", "", 1, "", "PPSA00001", "ps5"), console) == Refusal::None);
}

ORBISLINK_TEST(a_plan_goes_in_the_order_that_installs)
{
	const std::vector<InstalledTitle> nothing;
	InstallTarget console;
	console.installed = &nothing;
	// In the order that installs, whatever the order asked; of two updates only the newest.
	InstallPlan plan = whatGoes({ thing("addon", "", 1, "A"), thing("update", "01.05"), thing("game"), thing("update", "01.08") }, console);
	CHECK_EQ(codes(plan), std::string("goes,old,goes,goes>"));
	CHECK(plan.goes == (std::vector<size_t> { 2, 3, 0 }));
	// The same thing asked twice goes once.
	CHECK_EQ(codes(whatGoes({ thing("game"), thing("game") }, console)), std::string("goes,queued>"));
	CHECK_EQ(codes(whatGoes({ thing("update", "01.05") }, console)), std::string("nogame>nogame"));
	CHECK_EQ(codes(whatGoes({}, console)), std::string(">"));
	const std::vector<InstalledTitle> have = { there("01.05", { part("app", 100), part("patch", 20) }) };
	console.installed = &have;
	CHECK_EQ(codes(whatGoes({ thing("game"), thing("update", "01.08") }, console)), std::string("installed,goes>"));
	CHECK_EQ(codes(whatGoes({ thing("game"), thing("update", "01.05") }, console)), std::string("installed,installed>installed"));
	CHECK_EQ(codes(whatGoes({ thing("game"), thing("update", "01.04") }, console)), std::string("installed,old>old"));
}

ORBISLINK_TEST(room_is_less_what_is_queued)
{
	const std::vector<InstalledTitle> nothing;
	InstallTarget console;
	console.installed = &nothing;
	console.queued = { thing("game", "", 60, "", "CUSA00002") };
	console.freeBytes = 100;
	CHECK(whatGoes({ thing("game", "", 40) }, console).nothing == Refusal::None);
	const InstallPlan plan = whatGoes({ thing("game", "", 40), thing("addon", "", 1, "A") }, console);
	CHECK(plan.nothing == Refusal::NoRoom && plan.goes.empty());
	CHECK_EQ(plan.missingBytes, int64_t(1));
	console.freeBytes = 10; // less than what is queued already
	CHECK_EQ(whatGoes({ thing("game", "", 40) }, console).missingBytes, int64_t(90));
	console.freeBytes = 0;
	CHECK(whatGoes({ thing("game", "", 40) }, console).nothing == Refusal::NoRoom);
	console.freeBytes = -1;
	CHECK(whatGoes({ thing("game", "", 40) }, console).nothing == Refusal::None);
}

TEST_MAIN()
