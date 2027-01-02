// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The scenes drawn with letters: every one the app offers is checked, so a
// new scene is covered by being in the table.
#include "orbislink/ascii/ascii_scene.h"
#include "test_support.h"

#include <cstring>
#include <limits>
#include <vector>

using namespace orbislink::ascii;

namespace {

constexpr float kCellAspect = 0.55f;

// One frame, with a guard of untouched cells on both sides of it.
std::vector<Cell> frame(Scene &scene, int columns, int rows, double seconds, const Look &look = {})
{
	const std::size_t guard = 64, inside = std::size_t(columns) * rows;
	Cell mark;
	mark.glyph = '!';
	mark.red = 1;
	mark.glowBlue = 2;
	std::vector<Cell> cells(inside + 2 * guard, mark);
	scene.draw(seconds, look, cells.data() + guard);
	for(std::size_t i = 0; i < guard; ++i)
	{
		CHECK(std::memcmp(&cells[i], &mark, sizeof mark) == 0);
		CHECK(std::memcmp(&cells[guard + inside + i], &mark, sizeof mark) == 0);
	}
	return { cells.begin() + guard, cells.end() - guard };
}

bool same(const std::vector<Cell> &a, const std::vector<Cell> &b)
{
	return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Cell)) == 0;
}

long letters(const std::vector<Cell> &cells)
{
	long count = 0;
	for(const Cell &cell : cells)
		count += cell.glyph != ' ';
	return count;
}

long light(const std::vector<Cell> &cells)
{
	long sum = 0;
	for(const Cell &cell : cells)
		sum += cell.glowRed + cell.glowGreen + cell.glowBlue + (cell.glyph == ' ' ? 0 : cell.red + cell.green + cell.blue);
	return sum;
}

} // namespace

ORBISLINK_TEST(each_scene_is_a_function_of_the_second)
{
	CHECK(!sceneNames().empty());
	for(const std::string &name : sceneNames())
	{
		const auto one = makeScene(name), other = makeScene(name);
		one->resize(90, 60, kCellAspect);
		other->resize(90, 60, kCellAspect);
		const double still = stillSecond(name);
		const std::vector<Cell> first = frame(*one, 90, 60, still);
		frame(*one, 90, 60, still + 7);
		CHECK(same(first, frame(*one, 90, 60, still)));
		CHECK(same(first, frame(*other, 90, 60, still)));
		CHECK(!same(first, frame(*one, 90, 60, still + 0.5)));
	}
	CHECK(makeScene("nothing of the kind") == nullptr);
	CHECK(!isBare("nothing of the kind", 0));
	CHECK(makeScene("") == nullptr);
}

ORBISLINK_TEST(each_scene_draws_at_any_size_and_any_time_and_stays_inside)
{
	const int sizes[][2] = { { 1, 1 }, { 3, 2 }, { 200, 4 }, { 4, 90 }, { 60, 30 }, { 220, 120 } };
	for(const std::string &name : sceneNames())
	{
		const auto scene = makeScene(name);
		for(const auto &size : sizes)
		{
			scene->resize(size[0], size[1], kCellAspect);
			for(const double seconds : { 0.0, 3.3, 86400.0 * 30, -5.0 })
				for(const Cell &cell : frame(*scene, size[0], size[1], seconds))
					CHECK(cell.glyph >= ' ' && cell.glyph <= '~');
			// Something to see wherever there is room for it.
			if(size[0] >= 60 && size[1] >= 30)
				CHECK(letters(frame(*scene, size[0], size[1], stillSecond(name))) > size[0] * size[1] / 40);
		}
	}
}

// Where it may stop: there is always something of it, unless it says so.
ORBISLINK_TEST(a_scene_says_when_it_is_nearly_empty)
{
	for(const std::string &name : sceneNames())
	{
		const auto scene = makeScene(name);
		scene->resize(90, 60, kCellAspect);
		const long still = light(frame(*scene, 90, 60, stillSecond(name)));
		CHECK(!isBare(name, stillSecond(name)));
		for(double second = 0; second < 200; second += 0.5)
			if(!isBare(name, second))
				CHECK(light(frame(*scene, 90, 60, second)) > still / 20);
	}
}

ORBISLINK_TEST(each_scene_takes_what_the_person_chose)
{
	for(const std::string &name : sceneNames())
	{
		const auto scene = makeScene(name);
		scene->resize(100, 70, kCellAspect);
		const double still = stillSecond(name);
		const auto with = [&](float intensity, float particles, float glow) {
			return frame(*scene, 100, 70, still, { intensity, particles, glow });
		};
		const std::vector<Cell> usual = with(1, 1, 1);
		CHECK(light(with(0.3f, 1, 1)) < light(usual));
		CHECK(light(with(1, 1, 0)) < light(usual));
		CHECK(light(with(1, 1, 2)) > light(usual));
		CHECK(letters(with(1, 0, 1)) < letters(with(1, 2, 1)));
		for(const Cell &cell : with(1, 1, 0))
			CHECK(cell.glowRed == 0 && cell.glowGreen == 0 && cell.glowBlue == 0);
	}
}

ORBISLINK_TEST(a_letter_covers_what_is_behind_it_and_the_glow_only_lights_it)
{
	// Letters of 2 x 1 pixels: ' ' is empty, 'a' covers the first pixel
	// whole and half of the second.
	std::vector<std::uint8_t> coverage(95 * 2, 0);
	coverage[('a' - ' ') * 2] = 255;
	coverage[('a' - ' ') * 2 + 1] = 128;
	const Cell cells[2] = { { 'a', 200, 100, 0, 0, 0, 0 }, { ' ', 9, 9, 9, 40, 20, 0 } };
	std::uint32_t pixels[6];
	std::fill(std::begin(pixels), std::end(pixels), 0xdeadbeefu);
	paint(cells, 2, 1, { 2, 1, coverage.data() }, pixels, 6);
	CHECK_EQ(pixels[0], 0xffc86400u);
	CHECK_EQ(pixels[1] >> 24, 128u);
	CHECK_EQ((pixels[1] >> 16) & 255, 100u);
	CHECK_EQ(pixels[2], 0x28281400u);
	CHECK_EQ(pixels[3], 0x28281400u);
	// Nothing past the last cell.
	CHECK_EQ(pixels[4], 0xdeadbeefu);
	// Premultiplied: no colour above its alpha, whatever the scene.
	for(const std::string &name : sceneNames())
	{
		const auto scene = makeScene(name);
		scene->resize(60, 40, kCellAspect);
		const std::vector<Cell> drawn = frame(*scene, 60, 40, stillSecond(name), { 1, 2, 2 });
		for(std::size_t i = 0; i < coverage.size(); ++i)
			coverage[i] = std::uint8_t(i * 37);
		std::vector<std::uint32_t> picture(60 * 2 * 40);
		paint(drawn.data(), 60, 40, { 2, 1, coverage.data() }, picture.data(), 120);
		for(const std::uint32_t pixel : picture)
			CHECK(((pixel >> 16) & 255) <= pixel >> 24 && ((pixel >> 8) & 255) <= pixel >> 24 && (pixel & 255) <= pixel >> 24);
	}
}

TEST_MAIN()
