// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A game of the window's library: one entry for all of its packages, and what
// it offers is what the rules let through, never more nor less.
#include "orbislink/library/game_parts.h"
#include "test_support.h"

#include <algorithm>
#include <random>

using namespace orbislink;
using namespace orbislink::library;

namespace {

NamedPackage package(const std::string &id, const std::string &kind, const std::string &version, const std::string &label = {},
	int64_t size = 100, const std::string &titleId = "CUSA00001")
{
	return { id, { kind, titleId, kind == "addon" ? "Pack " + label : "Example Game", version, label,
					 titleId.rfind("PPSA", 0) == 0 ? "ps5" : "ps4", size } };
}

InstalledTitle there(const std::string &version, bool update, const std::vector<std::string> &addons = {})
{
	InstalledTitle title;
	title.titleId = "CUSA00001";
	title.title = "Example Game";
	title.version = version;
	title.platform = "ps4";
	title.parts.push_back({ "app", "/user/app/CUSA00001/app.pkg", "app.pkg", {}, 100 });
	if(update)
		title.parts.push_back({ "patch", "/user/patch/CUSA00001/patch.pkg", "patch.pkg", {}, 50 });
	for(const std::string &label : addons)
		title.parts.push_back({ "addon", "/user/addcont/CUSA00001/" + label + "/ac.pkg", "ac.pkg", label, 10 });
	return title;
}

// "missing: g(installed) u2* u1(covered)": * chosen, the reason in brackets, - with no file here.
std::string say(const GameParts &game)
{
	std::string text = std::string(stateCode(game.state)) + ":";
	for(const GamePart &part : game.parts)
		text += " " + (part.ids.empty() ? "-" : part.ids.front()) + (part.chosen ? "*" : "") + (part.why.empty() ? "" : "(" + part.why + ")");
	return text;
}

std::string only(const std::vector<NamedPackage> &packages, const InstallTarget &target)
{
	const std::vector<GameParts> games = gamesOf(packages, target);
	return games.size() == 1 ? say(games.front()) : std::to_string(games.size()) + " games";
}

} // namespace

ORBISLINK_TEST(one_entry_says_what_goes_and_why_the_rest_does_not)
{
	const std::vector<NamedPackage> all { package("d1", "addon", "01.00", "ONE"), package("u1", "update", "01.05"),
		package("g", "game", "01.00"), package("u2", "update", "01.12"), package("d2", "addon", "01.00", "TWO") };
	const std::vector<InstalledTitle> none, behind { there("01.03", true, { "TWO" }) }, whole { there("01.12", true, { "ONE", "TWO" }) };
	InstallTarget target;
	target.platform = "ps4";
	CHECK_EQ(only(all, target), std::string("unknown: g* u2* u1(covered) d1* d2*"));
	target.installed = &none;
	CHECK_EQ(only(all, target), std::string("new: g* u2* u1(covered) d1* d2*"));
	CHECK_EQ(gamesOf(all, target).front().parts[2].there, std::string("01.12"));
	target.installed = &behind;
	const GameParts lacking = gamesOf(all, target).front();
	CHECK_EQ(say(lacking), std::string("missing: g(installed) u2* u1(covered) -(installed) d1* d2(installed)"));
	CHECK_EQ(lacking.parts[1].there, std::string("01.03"));
	CHECK_EQ(lacking.lacks, 2);
	target.installed = &whole;
	CHECK_EQ(only(all, target), std::string("complete: g(installed) u2(installed) u1(old) d1(installed) d2(installed)"));

	// On their way already: nothing is offered twice.
	target.installed = &none;
	for(const NamedPackage &one : all)
		target.queued.push_back(one.package);
	CHECK_EQ(only(all, target), std::string("queued: g(queued) u2(queued) u1(queued) d1(queued) d2(queued)"));
	target.queued = { all[2].package };
	CHECK_EQ(only(all, target), std::string("missing: g(queued) u2* u1(covered) d1* d2*"));
}

ORBISLINK_TEST(extras_without_their_game_and_packages_of_the_other_console_are_not_offered)
{
	const std::vector<InstalledTitle> none;
	InstallTarget target;
	target.platform = "ps4";
	target.installed = &none;
	CHECK_EQ(only({ package("u", "update", "02.10"), package("d", "addon", "01.00", "ONE") }, target), std::string("nogame: u(nogame) d(nogame)"));
	target.installed = nullptr; // not read: it may be there
	CHECK_EQ(only({ package("u", "update", "02.10") }, target), std::string("unknown: u*"));
	target.installed = &none;
	CHECK_EQ(only({ package("g", "game", "01.00", {}, 100, "PPSA00000"), package("u", "update", "01.01", {}, 50, "PPSA00000") }, target),
		std::string("type: g(type) u(type)"));
}

ORBISLINK_TEST(copies_are_one_part_and_a_newer_game_needs_no_older_update)
{
	const std::vector<InstalledTitle> none;
	InstallTarget target;
	target.platform = "ps4";
	target.installed = &none;
	const std::vector<GameParts> games = gamesOf({ package("a", "game", "01.00"), package("b", "game", "01.00"), package("d", "addon", "01.00", "ONE"),
		package("e", "addon", "01.00", "one", 20), package("other", "game", "01.00", {}, 100, "CUSA00002") }, target);
	CHECK_EQ(games.size(), size_t(2));
	CHECK_EQ(say(games[0]), std::string("new: a* d*"));
	CHECK(games[0].parts[0].ids == std::vector<std::string>({ "a", "b" }));
	CHECK(games[0].parts[1].ids == std::vector<std::string>({ "d", "e" }));
	CHECK_EQ(only({ package("g", "game", "01.10"), package("u", "update", "01.05") }, target), std::string("new: g* u(covered)"));
}

// Whatever is there, here and on its way: all that is chosen goes, and nothing with a reason would.
ORBISLINK_TEST(what_is_offered_is_what_the_rules_let_through)
{
	std::mt19937 random(7);
	const auto pick = [&random](int below) { return static_cast<int>(random() % static_cast<unsigned>(below)); };
	const std::vector<std::string> versions { "", "01.00", "01.01", "01.02" }, labels { "ONE", "TWO", "THREE" };
	for(int round = 0; round < 20000; ++round)
	{
		std::vector<NamedPackage> all;
		const auto one = [&](int i) {
			const int kind = pick(3);
			return package(std::to_string(i), kind == 0 ? "game" : kind == 1 ? "update" : "addon", versions[size_t(pick(4))],
				kind == 2 ? labels[size_t(pick(3))] : std::string(), 10 + pick(2), pick(12) == 0 ? "PPSA00000" : "CUSA00001");
		};
		for(int i = pick(6) + 1; i > 0; --i)
			all.push_back(one(i));
		std::vector<InstalledTitle> installed;
		if(pick(2))
			installed.push_back(there(versions[size_t(pick(4))], pick(2) == 1, pick(2) ? std::vector<std::string> { "TWO" } : std::vector<std::string>()));
		InstallTarget target;
		target.platform = pick(3) ? "ps4" : "ps5";
		target.installed = pick(4) ? &installed : nullptr;
		for(int i = pick(3); i > 0; --i)
			target.queued.push_back(one(100 + i).package);

		for(const GameParts &game : gamesOf(all, target))
		{
			std::vector<InstallPackage> chosen, everything;
			std::vector<std::string> reasons;
			for(const GamePart &part : game.parts)
			{
				if(part.ids.empty())
					continue;
				const auto it = std::find_if(all.begin(), all.end(), [&](const NamedPackage &p) { return p.id == part.ids.front(); });
				everything.push_back(it->package);
				reasons.push_back(part.why);
				if(part.chosen)
					chosen.push_back(it->package);
				CHECK(!part.chosen || part.why.empty());
			}
			CHECK_EQ(static_cast<int>(chosen.size()), game.lacks);
			CHECK_EQ(whatGoes(chosen, target).goes.size(), chosen.size());
			const InstallPlan plan = whatGoes(everything, target);
			for(size_t i = 0; i < everything.size(); ++i)
				CHECK(reasons[i].empty() || plan.each[i] != Refusal::None);
			CHECK_EQ(plan.goes.size(), chosen.size()); // no more either
		}
	}
}

TEST_MAIN()
