// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/qr_code.h"
#include "qr_decode.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <set>

using namespace orbislink;
using namespace orbislink_test;

namespace {

// How hard a symbol is to read, by the four rules of 7.8.3.1, written apart from the encoder's.
int penaltyOf(const std::vector<std::string> &rows)
{
	const size_t size = rows.size();
	std::vector<std::string> lines = rows;
	int total = 0, dark = 0;
	for(size_t x = 0; x < size; ++x)
	{
		lines.emplace_back();
		for(const std::string &row : rows)
			lines.back() += row[x];
	}
	for(const std::string &line : lines)
	{
		for(size_t from = 0, to = 0; from < size; from = to)
		{
			to = std::min(line.find(line[from] == '1' ? '0' : '1', from), size);
			if(to - from >= 5)
				total += static_cast<int>(to - from) - 2;
		}
		const std::string wide = "0000" + line + "0000"; // the quiet zone
		for(size_t at = wide.find("1011101"); at != std::string::npos; at = wide.find("1011101", at + 1))
			if(wide.substr(at - 4, 4) == "0000" || wide.substr(at + 7, 4) == "0000")
				total += 40;
	}
	for(size_t y = 0; y < size; ++y)
		for(size_t x = 0; x < size; ++x)
		{
			dark += rows[y][x] == '1';
			if(y + 1 < size && x + 1 < size && rows[y].substr(x, 2) == rows[y + 1].substr(x, 2) && rows[y][x] == rows[y][x + 1])
				total += 3;
		}
	const double percent = 100.0 * dark / static_cast<double>(size * size);
	return total + 10 * static_cast<int>(std::abs(percent - 50) / 5);
}

// The symbol with another mask, as the masks are compared: without the format.
std::vector<std::string> withMask(const std::vector<std::vector<bool>> &modules, int used, int mask)
{
	const int size = static_cast<int>(modules.size());
	std::vector<std::string> rows = qrPatterns(size);
	rows[size - 8][8] = 'f'; // the dark module goes with it
	for(int y = 0; y < size; ++y)
		for(int x = 0; x < size; ++x)
			if(rows[y][x] == 'f')
				rows[y][x] = '0';
			else if(rows[y][x] == '.')
				rows[y][x] = (modules[y][x] != qrFlipped(used, y, x)) != qrFlipped(mask, y, x) ? '1' : '0';
	return rows;
}

} // namespace

// Figure 1 of ISO/IEC 18004:2015, version 1-M.
ORBISLINK_TEST(the_standards_own_symbol)
{
	const std::vector<std::string> figure = {
		"111111100001101111111",
		"100000101001101000001",
		"101110101110101011101",
		"101110101010001011101",
		"101110100000101011101",
		"100000100010101000001",
		"111111101010101111111",
		"000000001100100000000",
		"100000101111011001110",
		"100010001110001000111",
		"011101111001100100010",
		"110100001011010100110",
		"011111111110001011011",
		"000000001000000010110",
		"111111100111111000110",
		"100000100010011011100",
		"101110100000111000111",
		"101110100100001010100",
		"101110100100101010011",
		"100000100001110111100",
		"111111101011001010010",
	};
	std::vector<std::string> drawn;
	for(const std::vector<bool> &row : qrCode("QR Code Symbol"))
	{
		drawn.emplace_back();
		for(const bool dark : row)
			drawn.back() += dark ? '1' : '0';
	}
	CHECK(drawn == figure);
	CHECK_EQ(decodeQr(qrCode("QR Code Symbol")), std::string("QR Code Symbol"));
}

ORBISLINK_TEST(every_length_and_mask_is_read_back)
{
	std::set<int> masks;
	for(size_t length = 0; length <= 42; ++length)
		for(int first = 0; first < 256; first += 15)
		{
			std::string text;
			for(size_t i = 0; i < length; ++i)
				text += static_cast<char>(first + static_cast<int>(i) * 37);
			const auto modules = qrCode(text);
			CHECK_EQ(modules.size(), size_t(length <= 14 ? 21 : length <= 26 ? 25 : 29));
			int mask = -1;
			CHECK(decodeQr(modules, &mask) == text);
			// None of the eight is easier to read.
			const int penalty = penaltyOf(withMask(modules, mask, mask));
			for(int other = 0; other < 8; ++other)
				CHECK(penalty <= penaltyOf(withMask(modules, mask, other)));
			masks.insert(mask);
		}
	CHECK_EQ(masks.size(), size_t(8));
	CHECK(qrCode(std::string(43, 'a')).empty());
}

ORBISLINK_TEST(the_longest_address_fits)
{
	const std::string address = "http://255.255.255.255:65535/";
	CHECK_EQ(decodeQr(qrCode(address)), address);
}

TEST_MAIN()
