// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A game with its updates and DLC as one entry: every case of the table the
// phone page and the TV app are held to as well.
#include "orbislink/library/title_groups.h"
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

std::string said(const char *what, const std::vector<GroupPart> &parts)
{
	if(parts.empty())
		return "";
	std::string text = std::string(" ") + what;
	for(const GroupPart &part : parts)
		text += " " + (part.id.empty() ? "-" + (part.label.empty() ? part.version : part.label) : part.id)
			+ (part.chosen ? "+" : "") + (part.installed ? "!" : "");
	return text;
}

std::string said(const std::vector<TitleGroup> &groups)
{
	std::string text;
	for(const TitleGroup &group : groups)
		text += (text.empty() ? "" : " / ") + (group.titleId.empty() ? "-" : group.titleId) + " " + group.title + " "
			+ (group.state == TitleGroup::State::Ready ? "ready"
					: group.state == TitleGroup::State::Complete ? "complete"
					: group.state == TitleGroup::State::Unknown ? "unknown" : "needsGame")
			+ ":" + said("game", group.games) + said("update", group.updates) + said("dlc", group.dlc);
	return text;
}

} // namespace

ORBISLINK_TEST(every_case_of_the_table)
{
	std::ifstream in(std::string(GROUP_FIXTURES) + "/title_groups.tsv", std::ios::binary);
	int cases = 0;
	for(std::string line; std::getline(in, line);)
	{
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		if(line.empty() || line[0] == '#' || line.rfind("case\t", 0) == 0)
			continue;
		const std::vector<std::string> row = split(line, "\t");
		CHECK_EQ(row.size(), size_t(4));
		std::vector<GroupPackage> packages;
		for(const std::string &one : split(row[1], " ; "))
		{
			const std::vector<std::string> f = split(one, "|");
			CHECK_EQ(f.size(), size_t(7));
			packages.push_back({ f[0], f[1], f[2], f[6], f[3], f[4], std::atoll(f[5].c_str()) });
		}
		std::vector<InstalledTitle> installed;
		if(row[2] != "-" && row[2] != "?")
		{
			const std::vector<std::string> f = split(row[2], "|");
			CHECK_EQ(f.size(), size_t(4));
			InstalledTitle title;
			title.titleId = f[0];
			title.version = f[1];
			title.title = f[2];
			for(const std::string &one : split(f[3], ","))
			{
				const std::vector<std::string> part = split(one, ":");
				if(part.size() != 2)
					continue;
				InstalledPart have;
				have.kind = part[0];
				(have.kind == "addon" ? have.label : have.name) = part[1];
				have.size = std::atoll(part[1].c_str());
				title.parts.push_back(have);
			}
			installed.push_back(title);
		}
		const std::string got = said(groupTitles(packages, row[2] == "?" ? nullptr : &installed));
		if(got != row[3])
			orbislink_test::failCheck(row[0].c_str(), __FILE__, __LINE__, "got: " + got + "\n        expected: " + row[3]);
		++cases;
	}
	CHECK(cases >= 29);
}

ORBISLINK_TEST(installs_in_the_order_that_works)
{
	const std::vector<TitleGroup> groups = groupTitles({ { "d", "dlc", "CUSA00001", "Extra", "1.00", "EXTRA1", 1 },
		{ "u", "update", "CUSA00001", "Game", "1.02", "", 2 }, { "g", "game", "CUSA00001", "Game", "1.00", "", 3 } }, nullptr);
	CHECK_EQ(groups.size(), size_t(1));
	const std::vector<std::string> order = { "g", "u", "d" };
	CHECK(groups[0].chosen() == order);
	CHECK(groupTitles({}, nullptr).empty());
}

TEST_MAIN()
