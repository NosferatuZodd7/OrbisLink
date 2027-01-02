// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/sound_level.h"
#include "test_support.h"

#include <vector>

using namespace orbislink;

namespace {

// A tenth of a second of a tone, `size` of 1 being as loud as it can be.
SoundLevel::Levels heard(double hz, double size, int channels = 2, int rate = 48000)
{
	std::vector<int16_t> pcm(static_cast<size_t>(rate / 10) * channels);
	for(size_t i = 0; i < pcm.size(); ++i)
		pcm[i] = static_cast<int16_t>(std::sin(2 * 3.14159265358979 * hz * static_cast<double>(i / channels) / rate) * size * 32767);
	SoundLevel level;
	level.add(pcm.data(), pcm.size() / channels, channels, rate);
	return level.take();
}

} // namespace

ORBISLINK_TEST(the_low_notes_and_the_rest_are_told_apart)
{
	const auto low = heard(50, 0.5), high = heard(3000, 0.5);
	CHECK(low.low > 0.8);
	CHECK(low.low > low.rest + 0.4);
	CHECK(high.rest > 0.8);
	CHECK(high.low < 0.1);
}

ORBISLINK_TEST(louder_is_more_and_it_stays_between_0_and_1)
{
	CHECK(heard(3000, 0.05).rest > heard(3000, 0.01).rest + 0.2);
	CHECK(heard(3000, 0.0005).rest == 0);
	CHECK(heard(3000, 1).rest == 1);
	CHECK(std::abs(heard(3000, 0.05, 1, 44100).rest - heard(3000, 0.05, 2, 48000).rest) < 0.02); // the same sound, in another format
}

ORBISLINK_TEST(no_sound_is_no_light)
{
	SoundLevel level;
	CHECK(level.take().low == 0);
	const std::vector<int16_t> silence(960), loud(960, 20000);
	level.add(silence.data(), 480, 2, 48000);
	CHECK(level.take().rest == 0);
	level.add(loud.data(), 480, 2, 48000);
	CHECK(level.take().rest > 0);
	const auto after = level.take(); // nothing came since: muted, or the session over
	CHECK(after.low == 0 && after.rest == 0);
	level.add(loud.data(), 480, 0, 48000);
	level.add(loud.data(), 480, 2, 0);
	CHECK(level.take().rest == 0);
}

// A game goes on from one reading to the next: each is of its own sound only, whatever the format's rate.
ORBISLINK_TEST(each_reading_is_of_what_came_since_the_last)
{
	const auto tone = [](SoundLevel &level, double hz, double size, int rate) {
		std::vector<int16_t> pcm(static_cast<size_t>(rate / 10));
		for(size_t i = 0; i < pcm.size(); ++i)
			pcm[i] = static_cast<int16_t>(std::sin(2 * 3.14159265358979 * hz * static_cast<double>(i) / rate) * size * 32767);
		level.add(pcm.data(), pcm.size(), 1, rate);
		return level.take();
	};
	SoundLevel level;
	const double quiet = tone(level, 3000, 0.01, 48000).rest;
	tone(level, 3000, 1, 48000);
	CHECK(std::abs(tone(level, 3000, 0.01, 48000).rest - quiet) < 0.1); // but for a thousandth of a second of the loud one, still in the filter
	SoundLevel slow, quick;
	CHECK(std::abs(tone(slow, 150, 0.1, 8000).low - tone(quick, 150, 0.1, 96000).low) < 0.05);
}

TEST_MAIN()
