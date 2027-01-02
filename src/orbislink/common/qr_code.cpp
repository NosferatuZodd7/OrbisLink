// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/qr_code.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>

namespace orbislink {

namespace {

using Modules = std::vector<std::vector<bool>>;

// Codewords at level M, by version from 1: all in one block.
constexpr struct
{
	size_t data, correction;
} kVersions[] = { { 16, 10 }, { 28, 16 }, { 44, 26 } };

// In GF(2^8) modulo x^8 + x^4 + x^3 + x^2 + 1.
uint8_t multiply(uint8_t a, uint8_t b)
{
	int product = 0;
	for(int bit = 7; bit >= 0; --bit)
	{
		product = (product << 1) ^ (product & 0x80 ? 0x11D : 0);
		if((b >> bit) & 1)
			product ^= a;
	}
	return static_cast<uint8_t>(product);
}

// The Reed-Solomon codewords of `data`: what is left of dividing it by the
// product of (x - 2^i).
std::vector<uint8_t> correctionOf(std::vector<uint8_t> data, size_t count)
{
	std::vector<uint8_t> generator { 1 };
	uint8_t root = 1;
	for(size_t i = 0; i < count; ++i, root = multiply(root, 2))
	{
		generator.push_back(0);
		for(size_t j = generator.size() - 1; j > 0; --j)
			generator[j] ^= multiply(generator[j - 1], root);
	}
	const size_t length = data.size();
	data.resize(length + count);
	for(size_t i = 0; i < length; ++i)
		for(size_t j = generator.size(); j-- > 0;) // the first one, which makes data[i] zero, last
			data[i + j] ^= multiply(generator[j], data[i]);
	return { data.begin() + static_cast<std::ptrdiff_t>(length), data.end() };
}

bool masked(int mask, int row, int column)
{
	const int product = row * column;
	switch(mask)
	{
		case 0: return (row + column) % 2 == 0;
		case 1: return row % 2 == 0;
		case 2: return column % 3 == 0;
		case 3: return (row + column) % 3 == 0;
		case 4: return (row / 2 + column / 3) % 2 == 0;
		case 5: return product % 2 + product % 3 == 0;
		case 6: return (product % 2 + product % 3) % 2 == 0;
		default: return ((row + column) % 2 + product % 3) % 2 == 0;
	}
}

// The two copies of the level (M is 00) and the mask, with their BCH code.
void drawFormat(Modules &modules, int mask)
{
	int rest = mask << 10;
	for(int bit = 14; bit >= 10; --bit)
		if((rest >> bit) & 1)
			rest ^= 0x537 << (bit - 10);
	const int format = ((mask << 10) | rest) ^ 0x5412;
	const size_t size = modules.size();
	for(size_t i = 0; i < 15; ++i)
	{
		const bool dark = (format >> i) & 1;
		// Around the finder at the top left, past the timing patterns.
		if(i < 8)
			modules[i < 6 ? i : i + 1][8] = dark;
		else
			modules[8][i == 8 ? 7 : 14 - i] = dark;
		// Half below the one at the top right, half beside the one at the bottom.
		if(i < 8)
			modules[8][size - 1 - i] = dark;
		else
			modules[size - 15 + i][8] = dark;
	}
	modules[size - 8][8] = true;
}

// How hard the symbol is to read (7.8.3): the mask with the least is used.
int penalty(const Modules &modules)
{
	const int size = static_cast<int>(modules.size());
	int total = 0, dark = 0;
	for(const bool byColumn : { false, true })
	{
		const auto at = [&](int line, int i) {
			return i >= 0 && i < size && (byColumn ? modules[i][line] : modules[line][i]); // light around the symbol
		};
		for(int line = 0; line < size; ++line)
			for(int i = 0, run = 0; i < size; ++i)
			{
				run = i > 0 && at(line, i) == at(line, i - 1) ? run + 1 : 1;
				total += run == 5 ? 3 : run > 5 ? 1 : 0;
				// What looks like a finder: 1:1:3:1:1, with four light modules before or after.
				const auto light = [&](int from) {
					return !at(line, from) && !at(line, from + 1) && !at(line, from + 2) && !at(line, from + 3);
				};
				if(at(line, i) && !at(line, i + 1) && at(line, i + 2) && at(line, i + 3) && at(line, i + 4) && !at(line, i + 5)
					&& at(line, i + 6) && (light(i - 4) || light(i + 7)))
					total += 40;
			}
	}
	for(int row = 0; row < size; ++row)
		for(int column = 0; column < size; ++column)
		{
			const bool one = modules[row][column];
			dark += one;
			if(row > 0 && column > 0 && modules[row - 1][column] == one && modules[row][column - 1] == one
				&& modules[row - 1][column - 1] == one)
				total += 3;
		}
	// Each whole 5% away from half of them dark.
	return total + 10 * (std::abs(dark * 20 - size * size * 10) / (size * size));
}

} // namespace

std::vector<std::vector<bool>> qrCode(const std::string &text)
{
	size_t version = 0; // from 0
	while(version < std::size(kVersions) && text.size() + 2 > kVersions[version].data)
		++version;
	if(version == std::size(kVersions))
		return {};

	// The mode (0100), the length in 8 bits, the text and the end (0000), then
	// what fills it.
	std::vector<uint8_t> codewords;
	uint8_t half = 4;
	const auto add = [&](uint8_t byte) {
		codewords.push_back(static_cast<uint8_t>(half << 4 | byte >> 4));
		half = byte & 15;
	};
	add(static_cast<uint8_t>(text.size()));
	for(const char c : text)
		add(static_cast<uint8_t>(c));
	add(0);
	for(uint8_t pad = 0xEC; codewords.size() < kVersions[version].data; pad ^= 0xEC ^ 0x11)
		codewords.push_back(pad);
	const std::vector<uint8_t> correction = correctionOf(codewords, kVersions[version].correction);
	codewords.insert(codewords.end(), correction.begin(), correction.end());

	const int size = static_cast<int>(21 + 4 * version);
	Modules modules(size, std::vector<bool>(size)), fixed = modules;
	const auto set = [&](int row, int column, bool dark) {
		modules[row][column] = dark;
		fixed[row][column] = true;
	};
	for(int i = 0; i < size; ++i)
	{
		set(6, i, i % 2 == 0);
		set(i, 6, i % 2 == 0);
	}
	// Squares one inside the other: the finders with their light border, and
	// from version 2 on the alignment pattern.
	const auto squares = [&](int row, int column, int reach) {
		for(int y = std::max(0, row - reach); y <= std::min(size - 1, row + reach); ++y)
			for(int x = std::max(0, column - reach); x <= std::min(size - 1, column + reach); ++x)
			{
				const int ring = std::max(std::abs(y - row), std::abs(x - column));
				set(y, x, ring != reach / 2 && ring != 4);
			}
	};
	squares(3, 3, 4);
	squares(3, size - 4, 4);
	squares(size - 4, 3, 4);
	if(version > 0)
		squares(size - 7, size - 7, 2);
	for(int i = 0; i < 9; ++i) // kept for the format
	{
		fixed[8][i] = fixed[i][8] = true;
		if(i < 8)
			fixed[8][size - 1 - i] = fixed[size - 1 - i][8] = true;
	}

	// Two columns at a time from the right, up and down in turns, round the
	// timing column; what is left over stays light.
	size_t bit = 0;
	bool up = true;
	for(int right = size - 1; right > 0; right -= 2, up = !up)
	{
		if(right == 6)
			--right;
		for(int i = 0; i < size; ++i)
			for(const int column : { right, right - 1 })
			{
				const int row = up ? size - 1 - i : i;
				if(fixed[row][column] || bit == codewords.size() * 8)
					continue;
				modules[row][column] = (codewords[bit / 8] >> (7 - bit % 8)) & 1;
				++bit;
			}
	}

	// The masks are compared before the format is drawn, as the standard orders
	// it: its own Figure 1 comes out only this way.
	Modules best;
	int chosen = 0, least = 0;
	for(int mask = 0; mask < 8; ++mask)
	{
		Modules tried = modules;
		for(int row = 0; row < size; ++row)
			for(int column = 0; column < size; ++column)
				if(!fixed[row][column] && masked(mask, row, column))
					tried[row][column] = !tried[row][column];
		const int found = penalty(tried);
		if(best.empty() || found < least)
		{
			best = std::move(tried);
			chosen = mask;
			least = found;
		}
	}
	drawFormat(best, chosen);
	return best;
}

} // namespace orbislink
