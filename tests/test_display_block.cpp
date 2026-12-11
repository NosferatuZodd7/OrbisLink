// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The "not streaming this screen" notice: it must go away when the picture
// comes back, even when chiaki never says so.

#include "orbislink/stream/display_block.h"
#include "test_support.h"

#include <vector>

using namespace orbislink;

namespace {

// A picture of one brightness, or two halves of different ones.
PictureSample flat(uint8_t value)
{
	PictureSample sample;
	sample.fill(value);
	return sample;
}

PictureSample halves(uint8_t top, uint8_t bottom)
{
	PictureSample sample;
	for(size_t i = 0; i < sample.size(); ++i)
		sample[i] = i < sample.size() / 2 ? top : bottom;
	return sample;
}

} // namespace

ORBISLINK_TEST(chiaki_saying_it_can_display_ends_the_notice)
{
	DisplayBlock block;
	CHECK(block.setBlocked(true));
	CHECK(block.blocked());
	CHECK(!block.setBlocked(true)); // said twice: no change
	CHECK(block.setBlocked(false));
	CHECK(!block.blocked());
}

ORBISLINK_TEST(frames_coming_back_after_a_quiet_spell_end_the_notice)
{
	DisplayBlock block;
	block.setBlocked(true);
	CHECK(!block.framesInSecond(0)); // the picture stopped
	CHECK(!block.framesInSecond(60));
	CHECK(block.blocked()); // one live second is not enough
	CHECK(block.framesInSecond(60));
	CHECK(!block.blocked());
	CHECK(!block.framesInSecond(60)); // already over
}

ORBISLINK_TEST(frames_that_never_stopped_do_not_end_it)
{
	// In-flight frames right after the block, or a console that keeps
	// streaming the block screen: only chiaki ends it then.
	DisplayBlock block;
	block.setBlocked(true);
	for(int i = 0; i < 10; ++i)
		CHECK(!block.framesInSecond(60));
	CHECK(block.blocked());
}

ORBISLINK_TEST(a_live_run_must_be_in_a_row)
{
	DisplayBlock block;
	block.setBlocked(true);
	block.framesInSecond(0);
	CHECK(!block.framesInSecond(30));
	CHECK(!block.framesInSecond(2)); // quiet again: starts over
	CHECK(!block.framesInSecond(30));
	CHECK(!block.framesInSecond(7)); // neither quiet nor live: starts over
	CHECK(!block.framesInSecond(30));
	CHECK(block.framesInSecond(30));
}

ORBISLINK_TEST(a_new_block_needs_a_new_quiet_spell)
{
	DisplayBlock block;
	block.setBlocked(true);
	block.framesInSecond(0);
	block.framesInSecond(60);
	block.framesInSecond(60);
	CHECK(!block.blocked());
	block.setBlocked(true);
	CHECK(!block.framesInSecond(60));
	CHECK(!block.framesInSecond(60));
	CHECK(block.blocked());
	block.reset();
	CHECK(!block.blocked());
	CHECK(!block.framesInSecond(0)); // nothing to end
}

ORBISLINK_TEST(a_still_block_screen_at_full_rate_is_learnt_and_a_new_picture_ends_it)
{
	// The console keeps streaming at full rate, its own still block screen.
	DisplayBlock block;
	block.setBlocked(true);
	const PictureSample video = halves(200, 40);
	const PictureSample blockScreen = flat(16);
	const PictureSample home = halves(90, 160);
	CHECK(!block.framesInSecond(60, &video)); // in-flight frames of the video app
	CHECK(!block.framesInSecond(60, &blockScreen));
	CHECK(!block.framesInSecond(60, &blockScreen)); // stood still: that is the block screen
	for(int i = 0; i < 5; ++i)
		CHECK(!block.framesInSecond(60, &blockScreen));
	CHECK(block.blocked());
	CHECK(!block.framesInSecond(60, &home)); // back home: a different picture
	CHECK(block.blocked());
	CHECK(block.framesInSecond(60, &home)); // a still home screen still counts as live
	CHECK(!block.blocked());
}

ORBISLINK_TEST(the_block_screen_coming_back_breaks_the_live_run)
{
	DisplayBlock block;
	block.setBlocked(true);
	const PictureSample blockScreen = flat(16);
	const PictureSample game = halves(120, 30);
	block.framesInSecond(60, &blockScreen);
	block.framesInSecond(60, &blockScreen);
	CHECK(!block.framesInSecond(60, &game));
	CHECK(!block.framesInSecond(60, &blockScreen));
	CHECK(!block.framesInSecond(60, &game));
	CHECK(block.framesInSecond(60, &game));
}

ORBISLINK_TEST(a_moving_picture_that_never_stops_does_not_end_it)
{
	// Never quiet, never still: nothing learnt, only chiaki ends it.
	DisplayBlock block;
	block.setBlocked(true);
	for(int i = 0; i < 10; ++i)
	{
		const PictureSample picture = i % 2 ? halves(200, 40) : halves(40, 200);
		CHECK(!block.framesInSecond(60, &picture));
	}
	CHECK(block.blocked());
}

ORBISLINK_TEST(after_a_quiet_spell_a_still_picture_ends_it_as_before)
{
	// The block screen is learnt once: here it is "no video", and a still
	// home screen after it is the picture coming back.
	DisplayBlock block;
	block.setBlocked(true);
	const PictureSample frozen = halves(200, 40);
	const PictureSample home = halves(90, 160);
	CHECK(!block.framesInSecond(0, &frozen));
	CHECK(!block.framesInSecond(60, &home));
	CHECK(block.framesInSecond(60, &home));
}

ORBISLINK_TEST(an_unreadable_picture_never_counts_as_a_new_one)
{
	DisplayBlock block;
	block.setBlocked(true);
	const PictureSample blockScreen = flat(16);
	block.framesInSecond(60, &blockScreen);
	block.framesInSecond(60, &blockScreen);
	CHECK(!block.framesInSecond(60));
	CHECK(!block.framesInSecond(60));
	CHECK(block.blocked());
}

ORBISLINK_TEST(encoder_noise_and_a_small_corner_are_the_same_picture)
{
	const PictureSample base = halves(120, 30);
	PictureSample noisy = base;
	for(size_t i = 0; i < noisy.size(); i += 3)
		noisy[i] = static_cast<uint8_t>(noisy[i] + 20); // within the tolerance
	CHECK(samePicture(base, noisy));
	PictureSample corner = base;
	for(size_t i = 0; i < 7; ++i)
		corner[i] = 255; // a clock or a spinner in a corner
	CHECK(samePicture(base, corner));
	corner[7] = 255;
	CHECK(!samePicture(base, corner));
	CHECK(!samePicture(flat(16), halves(90, 160)));
}

ORBISLINK_TEST(the_grid_is_read_from_the_cell_centres_of_8_and_16_bit_planes)
{
	// A 32x16 plane, left half dark and right half bright, padded rows.
	const int width = 32, height = 16, stride = 40;
	std::vector<uint8_t> plane(static_cast<size_t>(stride * height), 7);
	for(int y = 0; y < height; ++y)
		for(int x = 0; x < width; ++x)
			plane[static_cast<size_t>(y * stride + x)] = x < width / 2 ? 10 : 230;
	const PictureSample sample = samplePicture(plane.data(), stride, width, height, 1);
	CHECK_EQ(int(sample[0]), 10);
	CHECK_EQ(int(sample[3]), 10);
	CHECK_EQ(int(sample[4]), 230);
	CHECK_EQ(int(sample[63]), 230);

	// P010: 16-bit little-endian, the value in the top byte.
	std::vector<uint8_t> wide(static_cast<size_t>(stride * 2 * height), 0);
	for(int y = 0; y < height; ++y)
		for(int x = 0; x < width; ++x)
			wide[static_cast<size_t>(y * stride * 2 + x * 2 + 1)] = x < width / 2 ? 10 : 230;
	CHECK(samePicture(samplePicture(wide.data(), stride * 2, width, height, 2), sample));
	CHECK(samePicture(samplePicture(nullptr, stride, width, height, 1), flat(0)));
}

TEST_MAIN()
