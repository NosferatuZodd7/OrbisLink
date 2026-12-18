// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/console/compat_table.h"

#include "orbislink/common/json.h"
#include "orbislink/pkg/pkg_inspector.h"

#include <algorithm>
#include <cctype>

namespace orbislink {

namespace {

bool isDate(const std::string &text)
{
	if(text.size() != 10 || text[4] != '-' || text[7] != '-')
		return false;
	for(size_t i : { 0, 1, 2, 3, 5, 6, 8, 9 })
		if(!std::isdigit(static_cast<unsigned char>(text[i])))
			return false;
	return true;
}

// Days since 1970-01-01 (Howard Hinnant's days_from_civil).
int64_t daysOf(const std::string &date)
{
	int64_t y = std::stoi(date.substr(0, 4));
	const int64_t m = std::stoi(date.substr(5, 2));
	const int64_t d = std::stoi(date.substr(8, 2));
	y -= m <= 2;
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const int64_t yoe = y - era * 400;
	const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

bool fail(std::string *error, const std::string &why)
{
	if(error)
		*error = why;
	return false;
}

} // namespace

uint16_t firmwareFromText(const std::string &text)
{
	const size_t dot = text.find('.');
	if(dot == std::string::npos || dot == 0 || dot > 2 || text.size() != dot + 3)
		return 0;
	uint16_t value = 0;
	for(char c : text.substr(0, dot) + text.substr(dot + 1))
	{
		if(!std::isdigit(static_cast<unsigned char>(c)))
			return 0;
		value = static_cast<uint16_t>((value << 4) | (c - '0'));
	}
	return value;
}

bool parseCompatTable(const std::string &json, CompatTable *table, std::string *error)
{
	std::string why;
	const Json root = Json::parse(json, &why);
	if(!root.isObject())
		return fail(error, "not a JSON object" + (why.empty() ? std::string() : ": " + why));
	if(root["schema"].toInt() != 1)
		return fail(error, "unknown schema");
	CompatTable out;
	out.platform = root["platform"].toString();
	if(out.platform != "ps4" && out.platform != "ps5")
		return fail(error, "unknown platform");
	out.updated = root["updated"].toString();
	if(!isDate(out.updated))
		return fail(error, "no valid \"updated\" date");
	if(root.contains("latest"))
	{
		const Json &latest = root["latest"];
		out.latest = firmwareFromText(latest["firmware"].toString());
		if(!out.latest || !isDate(latest["date"].toString()) || latest["source"].toString().rfind("https://", 0) != 0)
			return fail(error, "\"latest\" needs a firmware, a date and a source");
	}
	if(!root["chains"].isArray())
		return fail(error, "no chains");
	for(const Json &item : root["chains"].items())
	{
		CompatChain chain;
		chain.from = firmwareFromText(item["from"].toString());
		chain.to = firmwareFromText(item["to"].toString());
		chain.date = item["date"].toString();
		chain.source = item["source"].toString();
		for(const Json &name : item["names"].items())
			if(name.isString() && !name.toString().empty())
				chain.names.push_back(name.toString());
		if(!chain.from || !chain.to || chain.from > chain.to)
			return fail(error, "a chain without a closed firmware range");
		if(chain.names.empty() || !isDate(chain.date) || chain.source.rfind("https://", 0) != 0)
			return fail(error, "a chain without names, a date or a source");
		out.chains.push_back(chain);
	}
	if(table)
		*table = out;
	return true;
}

FirmwareAdvice adviseFirmware(const CompatTable &table, uint16_t firmware, bool unlocked, const std::string &today)
{
	FirmwareAdvice advice;
	advice.tableDate = table.updated;
	advice.firmwareKnown = firmware != 0;
	advice.stale = isDate(today) && isDate(table.updated) && daysOf(today) - daysOf(table.updated) > 180;
	bool latestCovered = false;
	for(const CompatChain &chain : table.chains)
	{
		if(firmware && chain.from <= firmware && firmware <= chain.to)
		{
			advice.covered = true;
			for(const std::string &name : chain.names)
				if(std::find(advice.names.begin(), advice.names.end(), name) == advice.names.end())
					advice.names.push_back(name);
		}
		if(table.latest && chain.from <= table.latest && table.latest <= chain.to)
			latestCovered = true;
	}
	if(!firmware)
		return advice;
	if(table.latest && !latestCovered && firmware < table.latest)
	{
		// Only a sourced "latest" lets the warning say what updating leads to.
		advice.warn = unlocked || advice.covered;
		advice.namesLatest = advice.warn;
		advice.latest = firmwareText(table.latest);
	}
	else if(!table.latest)
		advice.warn = unlocked;
	return advice;
}

} // namespace orbislink
