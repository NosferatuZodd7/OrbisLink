// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What this app's own table says about a console's firmware (compat/ps4.json,
// compat/ps5.json; rules in compat/README.md), and whether to warn before an
// update. Names only: the table holds no links (each chain's source stays in
// the repository, in compat/sources.json, for the tests), and a firmware it
// does not cover is "not in the table", never "no public jailbreak".

#include <cstdint>
#include <string>
#include <vector>

namespace orbislink {

struct CompatChain
{
	uint16_t from = 0; // BCD, as the console reports it (0x0900 is 9.00)
	uint16_t to = 0;
	std::vector<std::string> names;
	std::string date;
};

struct CompatTable
{
	std::string platform; // "ps4" or "ps5"
	std::string updated;  // YYYY-MM-DD
	uint16_t latest = 0;  // 0: no sourced "latest"
	std::vector<CompatChain> chains;
};

// "9.00" or "11.00" as BCD (0x0900, 0x1100); 0 when it is not one.
uint16_t firmwareFromText(const std::string &text);

// Parses and checks a table: schema 1, its platform, every chain closed
// (from <= to), named and dated. False (and why) otherwise.
bool parseCompatTable(const std::string &json, CompatTable *table, std::string *error);

struct FirmwareAdvice
{
	bool firmwareKnown = false;   // the console said its firmware
	bool covered = false;         // a chain in the table covers it
	std::vector<std::string> names; // the chains' names when covered
	// Warn before updating: amber, never an order.
	bool warn = false;
	// The warning can name the newest firmware (a sourced `latest` that no
	// chain covers); otherwise its generic form.
	bool namesLatest = false;
	std::string latest;
	std::string tableDate;
	bool stale = false; // the table is more than 180 days old
};

// `unlocked`: an activator or payload answers on the console now.
// `today` is YYYY-MM-DD.
FirmwareAdvice adviseFirmware(const CompatTable &table, uint16_t firmware, bool unlocked, const std::string &today);

} // namespace orbislink
