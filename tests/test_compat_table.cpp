// SPDX-License-Identifier: AGPL-3.0-or-later
// The firmware table: the shipped data's hygiene (closed ranges, dated, no
// links in what the app embeds, one primary source per chain, named with the
// day it was checked and kept in the repository only), and the update
// warning's rule on a small table of the test's own, so editing a row of
// the data never breaks the rule's tests.
#include "test_support.h"

#include "orbislink/common/json.h"
#include "orbislink/console/compat_table.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

using namespace orbislink;

namespace {

std::string readFile(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	return text.str();
}

// A source names the project that was read and the day it was, never where it
// is: "<project>, checked YYYY-MM-DD", with no owner, commit or address.
bool isCitation(const std::string &text)
{
	static const std::regex form(R"(^[A-Za-z0-9][A-Za-z0-9 -]*, checked \d{4}-\d{2}-\d{2}$)");
	return std::regex_match(text, form);
}

// The projects the fact-check read; a new row from any other is a reviewed
// edit here.
const std::regex kReadProject(R"(^(PPPwn|psfree-lapse|PS5-IPV6-Kernel-Exploit|Y2JB), .+)");

void checkShipped(const std::string &platform)
{
	const std::string text = readFile(std::string(COMPAT_DIR) + "/" + platform + ".json");
	CompatTable table;
	std::string error;
	CHECK(parseCompatTable(text, &table, &error));
	CHECK_EQ(error, std::string());
	CHECK_EQ(table.platform, platform);
	CHECK(!table.chains.empty());
	const Json root = Json::parse(text);
	for(const auto &member : root.members())
		CHECK(member.first == "schema" || member.first == "platform" || member.first == "updated"
			|| member.first == "latest" || member.first == "chains");
	// Each chain's source is in the repository's sources.json under its first
	// name: one per chain, none left over.
	const Json sources = Json::parse(readFile(std::string(COMPAT_DIR) + "/sources.json"))[platform];
	CHECK(sources.isObject());
	std::set<std::string> sourced;
	for(const Json &item : root["chains"].items())
	{
		for(const auto &member : item.members())
			CHECK(member.first == "from" || member.first == "to" || member.first == "names" || member.first == "date");
		const std::string first = item["names"].items().empty() ? std::string() : item["names"].items().front().toString();
		CHECK(sourced.insert(first).second);
		const std::string source = sources[first].toString();
		CHECK(std::regex_match(source, kReadProject));
		CHECK_EQ(source.substr(source.rfind(' ') + 1), item["date"].toString());
		CHECK(item["date"].toString() <= table.updated);
		for(const Json &name : item["names"].items())
		{
			const std::string plain = name.toString();
			CHECK(plain.find("http") == std::string::npos);
			CHECK(plain.find_first_of("<>/@") == std::string::npos);
			CHECK(plain.find("xploit") == std::string::npos);
			CHECK(plain.size() <= 40);
		}
	}
	if(root.contains("latest"))
	{
		sourced.insert("latest");
	}
	// Every source, a citation.
	for(const auto &member : sources.members())
	{
		CHECK(sourced.count(member.first) == 1);
		CHECK(isCitation(member.second.toString()));
	}
}

const char *kTable = R"({ "schema": 1, "platform": "ps5", "updated": "2026-12-18",
	"chains": [ { "from": "3.00", "to": "4.51", "names": ["Chain A"], "date": "2026-12-18" },
	            { "from": "4.03", "to": "10.01", "names": ["Chain B", "Chain C"], "date": "2026-12-18" } ] })";

CompatTable table(const std::string &latest = std::string())
{
	std::string text = kTable;
	if(!latest.empty())
		text.replace(text.find("\"chains\""), 0, "\"latest\": { \"firmware\": \"" + latest
			+ "\", \"date\": \"2026-12-18\" }, ");
	CompatTable out;
	std::string error;
	if(!parseCompatTable(text, &out, &error))
		orbislink_test::failCheck("parseCompatTable", __FILE__, __LINE__, error);
	return out;
}

} // namespace

ORBISLINK_TEST(shipped_tables_are_clean)
{
	checkShipped("ps4");
	checkShipped("ps5");
}

// The form every source in sources.json must have.
ORBISLINK_TEST(a_source_is_a_citation_not_a_link)
{
	CHECK(isCitation("Example Tool, checked 2026-12-18"));
	CHECK(isCitation("example-tool-2, checked 2026-12-18"));
	const std::string commit = "0123456789abcdef0123456789abcdef01234567";
	for(const std::string &bad : { std::string(), std::string("tool"), std::string("tool, checked"),
			 std::string("tool, checked 2026-12"), std::string(", checked 2026-12-18"),
			 std::string("tool, checked 2026-12-18 "), std::string("someone/tool, checked 2026-12-18"),
			 std::string("example.org, checked 2026-12-18"), std::string("https://example.org/tool, checked 2026-12-18"),
			 "tool@" + commit + ", checked 2026-12-18", "someone/tool@" + commit + ":README.md" })
		CHECK(!isCitation(bad));
	// The whole file: two platforms, each source a citation.
	const Json all = Json::parse(readFile(std::string(COMPAT_DIR) + "/sources.json"));
	CHECK(all.isObject());
	for(const auto &platform : all.members())
	{
		CHECK(platform.first == "ps4" || platform.first == "ps5");
		CHECK(!platform.second.members().empty());
		for(const auto &source : platform.second.members())
			CHECK(isCitation(source.second.toString()));
	}
}

// What compat.qrc embeds in the app carries no source and no link at all.
ORBISLINK_TEST(embedded_tables_have_no_links)
{
	const std::string qrc = readFile(std::string(COMPAT_DIR) + "/compat.qrc");
	const std::regex entry(R"(<file>([^<]+)</file>)");
	std::set<std::string> files;
	for(auto it = std::sregex_iterator(qrc.begin(), qrc.end(), entry); it != std::sregex_iterator(); ++it)
		files.insert((*it)[1].str());
	CHECK(files == (std::set<std::string> { "ps4.json", "ps5.json" }));
	for(const std::string &file : files)
	{
		std::string text = readFile(std::string(COMPAT_DIR) + "/" + file);
		CHECK(!text.empty());
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
		CHECK(text.find("\"source\"") == std::string::npos);
		CHECK(text.find("http") == std::string::npos);
	}
}

ORBISLINK_TEST(firmware_text_is_bcd)
{
	CHECK_EQ(firmwareFromText("9.00"), 0x0900);
	CHECK_EQ(firmwareFromText("11.00"), 0x1100);
	CHECK_EQ(firmwareFromText("10.01"), 0x1001);
	CHECK_EQ(firmwareFromText("9.0"), 0);
	CHECK_EQ(firmwareFromText("x.yz"), 0);
	CHECK_EQ(firmwareFromText("123.00"), 0);
	CHECK_EQ(firmwareFromText(""), 0);
}

ORBISLINK_TEST(table_refuses_open_or_undated_rows)
{
	const auto refused = [](const std::string &chain) {
		const std::string text = R"({ "schema": 1, "platform": "ps4", "updated": "2026-12-18", "chains": [ )" + chain + " ] }";
		return !parseCompatTable(text, nullptr, nullptr);
	};
	CHECK(refused(R"({ "from": "7.00", "names": ["A"], "date": "2026-12-18" })"));
	CHECK(refused(R"({ "from": "9.00", "to": "7.00", "names": ["A"], "date": "2026-12-18" })"));
	CHECK(refused(R"({ "from": "7.00", "to": "9.00", "names": ["A"] })"));
	CHECK(refused(R"({ "from": "7.00", "to": "9.00", "names": [], "date": "2026-12-18" })"));
	CHECK(!refused(R"({ "from": "7.00", "to": "9.00", "names": ["A"], "date": "2026-12-18" })"));
	CHECK(!parseCompatTable(R"({ "schema": 2, "platform": "ps4", "updated": "2026-12-18", "chains": [] })", nullptr, nullptr));
	CHECK(!parseCompatTable(R"({ "schema": 1, "platform": "ps3", "updated": "2026-12-18", "chains": [] })", nullptr, nullptr));
	CHECK(!parseCompatTable("not json", nullptr, nullptr));
}

ORBISLINK_TEST(without_a_sourced_latest_only_an_unlocked_console_is_warned)
{
	const CompatTable t = table();
	FirmwareAdvice advice = adviseFirmware(t, 0x0900, true, "2026-12-20");
	CHECK(advice.covered);
	CHECK_EQ(advice.names.size(), static_cast<size_t>(2));
	CHECK(advice.warn);
	CHECK(!advice.namesLatest);
	// Covered but nothing answers now: no warning.
	CHECK(!adviseFirmware(t, 0x0900, false, "2026-12-20").warn);
	// Unlocked on a firmware the table does not cover: warned, and not covered
	// (the panel says "not in this app's table", never "no public jailbreak").
	advice = adviseFirmware(t, 0x1200, true, "2026-12-20");
	CHECK(advice.warn);
	CHECK(!advice.covered);
	CHECK_EQ(advice.tableDate, std::string("2026-12-18"));
	// Unknown firmware: nothing said.
	advice = adviseFirmware(t, 0, true, "2026-12-20");
	CHECK(!advice.firmwareKnown);
	CHECK(!advice.warn);
}

ORBISLINK_TEST(a_sourced_latest_without_a_chain_names_it)
{
	const CompatTable t = table("12.00");
	FirmwareAdvice advice = adviseFirmware(t, 0x0900, false, "2026-12-20");
	CHECK(advice.warn);
	CHECK(advice.namesLatest);
	CHECK_EQ(advice.latest, std::string("12.00"));
	// Not covered and nothing answers: no claim either way.
	CHECK(!adviseFirmware(t, 0x1100, false, "2026-12-20").warn);
	CHECK(adviseFirmware(t, 0x1100, true, "2026-12-20").warn);
	// Already on the newest: nothing to lose by updating.
	CHECK(!adviseFirmware(t, 0x1200, true, "2026-12-20").warn);
	// The newest is covered by a chain: no warning.
	CHECK(!adviseFirmware(table("10.00"), 0x0900, true, "2026-12-20").warn);
}

ORBISLINK_TEST(an_old_table_says_so)
{
	CHECK(!adviseFirmware(table(), 0x0900, true, "2027-06-01").stale);
	CHECK(adviseFirmware(table(), 0x0900, true, "2027-07-01").stale);
}

TEST_MAIN()
