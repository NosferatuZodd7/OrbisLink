// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The "not streaming this screen" notice: it must go away when the picture
// comes back, even when chiaki never says so.

#include "orbislink/stream/display_block.h"
#include "test_support.h"

using namespace orbislink;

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

TEST_MAIN()
