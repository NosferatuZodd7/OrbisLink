// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What goes to a console and what does not: every case of the table that the
// TV app is held to as well.
#include "orbislink/library/install_rules.h"
#include "test_support.h"

#include <cstdlib>
#include <fstream>

using namespace orbislink;
using namespace orbislink::library;

namespace {

std::vector<std::string> split(const std::string &text, const std::string &by)
{
	std::vector<std::string> parts;
	size_t start = 0;
	for(size_t at; (at = text.find(by, start)) != std::string::npos; start = at + by.size())
		parts.push_back(text.substr(start, at - start));
	parts.push_back(text.substr(start));
	return parts;
}

// The packages of a cell, and their names in the table.
std::vector<InstallPackage> packagesOf(const std::string &cell, std::vector<std::string> *ids)
{
	std::vector<InstallPackage> packages;
	if(cell == "-")
		return packages;
	for(const std::string &one : split(cell, " ; "))
	{
		const std::vector<std::string> field = split(one, "|");
		InstallPackage package;
		ids->push_back(field.at(0));
		package.kind = field.at(1) == "dlc" ? "addon" : field.at(1);
		package.titleId = field.at(2);
		package.version = field.at(3);
		package.label = field.at(4);
		package.size = std::atoll(field.at(5).c_str());
		package.title = field.at(6);
		package.platform = package.titleId.rfind("PPSA", 0) == 0 ? "ps5" : "ps4";
		packages.push_back(package);
	}
	return packages;
}

std::vector<InstalledTitle> installedOf(const std::string &cell)
{
	std::vector<InstalledTitle> titles;
	if(cell == "-" || cell == "?")
		return titles;
	const std::vector<std::string> field = split(cell, "|");
	InstalledTitle title;
	title.titleId = field.at(0);
	title.version = field.at(1);
	title.title = field.at(2);
	for(const std::string &one : split(field.at(3), ","))
	{
		const std::vector<std::string> part = split(one, ":");
		InstalledPart have;
		have.kind = part.at(0);
		(have.kind == "addon" ? have.label : have.name) = part.at(1);
		have.size = std::atoll(part.at(1).c_str());
		title.parts.push_back(have);
	}
	titles.push_back(title);
	return titles;
}

std::string said(const InstallPlan &plan, const std::vector<std::string> &ids)
{
	std::string text;
	for(const size_t place : plan.goes)
		text += (text.empty() ? "" : " ") + ids.at(place);
	if(text.empty())
		text = "-";
	for(size_t i = 0; i < plan.each.size(); ++i)
		if(plan.each[i] != Refusal::None)
			text += " / " + ids.at(i) + " " + refusalCode(plan.each[i]);
	if(plan.nothing != Refusal::None)
		text += std::string(" = ") + refusalCode(plan.nothing);
	if(plan.nothing == Refusal::NoRoom)
		text += " " + std::to_string(plan.missingBytes);
	return text;
}

} // namespace

ORBISLINK_TEST(every_case_of_the_table)
{
	std::ifstream table(RULES_FIXTURES "/install_rules.tsv");
	std::string line;
	int cases = 0;
	while(std::getline(table, line))
	{
		if(line.empty() || line[0] == '#' || line.rfind("case\t", 0) == 0)
			continue;
		const std::vector<std::string> row = split(line, "\t");
		CHECK_EQ(row.size(), size_t(6));
		std::vector<std::string> ids, waiting;
		const std::vector<InstallPackage> asked = packagesOf(row.at(1), &ids);
		const std::vector<InstalledTitle> installed = installedOf(row.at(2));
		const std::vector<std::string> console = split(row.at(4), ":");
		InstallTarget target;
		target.installed = row.at(2) == "?" ? nullptr : &installed;
		target.queued = packagesOf(row.at(3), &waiting);
		target.platform = console.at(0);
		if(console.size() > 1)
			target.freeBytes = std::atoll(console.at(1).c_str());
		const std::string got = said(whatGoes(asked, target), ids);
		if(got != row.at(5))
			orbislink_test::failCheck(row.at(0).c_str(), __FILE__, __LINE__, "got: " + got + "\n        expected: " + row.at(5));
		++cases;
	}
	CHECK(cases >= 87);
}

ORBISLINK_TEST(how_the_game_of_a_thing_stands)
{
	InstallTarget console;
	CHECK(gameThere("CUSA00001", console) == GameThere::Unknown);
	std::vector<std::string> ids;
	console.queued = packagesOf("q1|game|CUSA00001|1.00||40|Jogo", &ids);
	CHECK(gameThere("cusa00001", console) == GameThere::Queued);
	const std::vector<InstalledTitle> have = installedOf("CUSA00001|1.00|Jogo|app:40"), nothing;
	console.installed = &have;
	CHECK(gameThere("cusa00001", console) == GameThere::Installed);
	console.installed = &nothing;
	console.queued.clear();
	CHECK(gameThere("CUSA00001", console) == GameThere::No);
	CHECK(gameThere("", console) == GameThere::No);
}

ORBISLINK_TEST(tried_again_with_its_game)
{
	std::vector<std::string> ids;
	const std::vector<InstallPackage> both = packagesOf("g1|game|CUSA00001|1.00||40|Jogo ; u1|update|CUSA00001|1.08||2|Jogo", &ids);
	const std::vector<InstalledTitle> nothing;
	InstallTarget console;
	console.installed = &nothing;
	CHECK(refusalOf(both[1], console) == Refusal::NoGame);
	CHECK(refusalOf(both[1], console, both) == Refusal::None);
	CHECK(refusalOf(both[1], console, packagesOf("g2|game|CUSA00002|1.00||40|Outro", &ids)) == Refusal::NoGame);
	CHECK(whatGoes({}, console).goes.empty() && whatGoes({}, console).nothing == Refusal::None);
}

TEST_MAIN()
