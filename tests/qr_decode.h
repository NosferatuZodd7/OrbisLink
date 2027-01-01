// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Reads a QR code back, as a phone does but with nothing forgiven: every
// pattern must be in its place and no codeword wrong. Level M in byte mode,
// versions 1 to 3; written apart from the encoder, so that a mistake there is
// not made here too.

#include "test_support.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace orbislink_test {

// The patterns as drawn in the standard, 'f' in the places of the format and '.' in those of the data.
inline std::vector<std::string> qrPatterns(int size)
{
	std::vector<std::string> pattern(size, std::string(size, '.'));
	const auto stamp = [&](int top, int left, const std::vector<std::string> &rows) {
		for(size_t y = 0; y < rows.size(); ++y)
			for(size_t x = 0; x < rows[y].size(); ++x)
				pattern[top + y][left + x] = rows[y][x];
	};
	for(int i = 8; i < size - 8; ++i)
		pattern[6][i] = pattern[i][6] = i % 2 ? '0' : '1';
	stamp(0, 0, { "111111100", "100000100", "101110100", "101110100", "101110100", "100000100", "111111100", "000000000", "000000000" });
	stamp(0, size - 8, { "01111111", "01000001", "01011101", "01011101", "01011101", "01000001", "01111111", "00000000" });
	stamp(size - 8, 0, { "00000000", "11111110", "10000010", "10111010", "10111010", "10111010", "10000010", "11111110" });
	if(size > 21)
		stamp(size - 9, size - 9, { "11111", "10001", "10101", "10001", "11111" });
	for(int i = 0; i < 8; ++i) // the format's places
		pattern[8][i] = pattern[i][8] = pattern[8][size - 1 - i] = pattern[size - 1 - i][8] = 'f';
	pattern[8][8] = 'f';
	pattern[6][8] = pattern[8][6] = '1';
	pattern[size - 8][8] = '1';
	return pattern;
}

inline bool qrFlipped(int mask, int y, int x)
{
	return mask == 0 ? (y + x) % 2 == 0
		: mask == 1 ? y % 2 == 0
		: mask == 2 ? x % 3 == 0
		: mask == 3 ? (y + x) % 3 == 0
		: mask == 4 ? (y / 2 + x / 3) % 2 == 0
		: mask == 5 ? y * x % 6 == 0
		: mask == 6 ? (y * x % 2 + y * x % 3) % 2 == 0
		: ((y + x) % 2 + y * x % 3) % 2 == 0;
}

inline std::string decodeQr(const std::vector<std::vector<bool>> &modules, int *maskUsed = nullptr)
{
	const int size = static_cast<int>(modules.size()), version = (size - 17) / 4;
	CHECK(version >= 1 && version <= 3 && size == 17 + 4 * version);
	for(const std::vector<bool> &row : modules)
		CHECK_EQ(static_cast<int>(row.size()), size);
	const std::vector<std::string> pattern = qrPatterns(size);
	for(int y = 0; y < size; ++y)
		for(int x = 0; x < size; ++x)
			if(pattern[y][x] == '0' || pattern[y][x] == '1')
				CHECK_EQ(modules[y][x], pattern[y][x] == '1');

	// Both copies of the format, from its highest bit; those of level M, by mask.
	std::string first, second;
	for(const int x : { 0, 1, 2, 3, 4, 5, 7, 8 })
		first += modules[8][x] ? '1' : '0';
	for(const int y : { 7, 5, 4, 3, 2, 1, 0 })
		first += modules[y][8] ? '1' : '0';
	for(int y = size - 1; y >= size - 7; --y)
		second += modules[y][8] ? '1' : '0';
	for(int x = size - 8; x < size; ++x)
		second += modules[8][x] ? '1' : '0';
	CHECK_EQ(first, second);
	const std::array<std::string, 8> formats = { "101010000010010", "101000100100101", "101111001111100", "101101101001011",
		"100010111111001", "100000011001110", "100111110010111", "100101010100000" };
	int mask = 0;
	while(mask < 8 && formats[mask] != first)
		++mask;
	CHECK(mask < 8);
	if(maskUsed)
		*maskUsed = mask;

	std::vector<int> bits;
	for(int pair = 0; pair < (size - 1) / 2; ++pair)
		for(int step = 0; step < size; ++step)
			for(int side = 0; side < 2; ++side)
			{
				int x = size - 1 - 2 * pair - side;
				if(x <= 6)
					--x; // the timing column belongs to no pair
				const int y = pair % 2 ? step : size - 1 - step;
				if(pattern[y][x] != '.')
					continue;
				bits.push_back(modules[y][x] != qrFlipped(mask, y, x));
			}
	const size_t data = std::array<size_t, 3> { 16, 28, 44 }[version - 1], all = std::array<size_t, 3> { 26, 44, 70 }[version - 1];
	CHECK_EQ(bits.size(), all * 8 + (version > 1 ? 7 : 0));
	const auto number = [&](size_t from, size_t count) {
		int value = 0;
		for(size_t i = from; i < from + count; ++i)
			value = value * 2 + bits.at(i);
		return value;
	};

	// No error: as a polynomial, the codewords are zero at each root of the code.
	std::array<int, 255> power {};
	std::array<int, 256> logarithm {};
	for(int i = 0, value = 1; i < 255; ++i, value = value * 2 >= 256 ? (value * 2) ^ 285 : value * 2)
	{
		power[i] = value;
		logarithm[value] = i;
	}
	for(size_t root = 0; root < all - data; ++root)
	{
		int sum = 0;
		for(size_t i = 0; i < all; ++i)
			if(const int codeword = number(i * 8, 8))
				sum ^= power[(logarithm[codeword] + root * (all - 1 - i)) % 255];
		CHECK_EQ(sum, 0);
	}

	CHECK_EQ(number(0, 4), 4); // byte mode
	const size_t length = static_cast<size_t>(number(4, 8));
	CHECK(length + 2 <= data);
	std::string text;
	for(size_t i = 0; i < length; ++i)
		text += static_cast<char>(number(12 + i * 8, 8));
	CHECK_EQ(number(12 + length * 8, 4), 0); // the end, then what fills the rest
	for(size_t i = length + 2; i < data; ++i)
		CHECK_EQ(number(i * 8, 8), (i - length) % 2 ? 17 : 236);
	return text;
}

} // namespace orbislink_test
