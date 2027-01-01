// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/send_budget.h"
#include "test_support.h"

#include <algorithm>

using namespace orbislink;
using Clock = SendBudget::Clock;

namespace {

// Bytes that `senders` at once get through in `seconds`, on a link of `link` bytes per second.
double sent(SendBudget &budget, int senders, double seconds, double link, Clock::time_point *now)
{
	const Clock::time_point end = *now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
	double bytes = 0;
	while(*now < end)
		for(int i = 0; i < senders; ++i)
		{
			Clock::time_point until;
			const size_t goes = budget.take(1024 * 1024, *now, &until);
			*now = std::max(*now, until) + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(goes) / link));
			bytes += static_cast<double>(goes);
		}
	return bytes / seconds;
}

} // namespace

ORBISLINK_TEST(while_playing_everything_together_goes_at_half_of_the_best_speed_seen)
{
	SendBudget budget;
	Clock::time_point now = Clock::now();
	const double free = sent(budget, 1, 5, 30e6, &now);
	CHECK(free > 29e6);
	budget.setPlaying(true);
	for(const int senders : { 1, 3 }) // not half for each
	{
		const double playing = sent(budget, senders, 10, 30e6, &now);
		CHECK(playing > 13e6 && playing < 16e6);
	}
	// What goes slowly for it does not lower the speed known.
	budget.setPlaying(false);
	CHECK(sent(budget, 1, 3, 30e6, &now) > 29e6);
}

ORBISLINK_TEST(before_a_speed_is_known_it_is_five_megabytes_a_second)
{
	SendBudget budget;
	Clock::time_point now = Clock::now();
	budget.setPlaying(true);
	const double playing = sent(budget, 2, 10, 100e6, &now);
	CHECK(playing > 4.8e6 && playing < 5.2e6);
}

ORBISLINK_TEST(nothing_wanted_is_nothing_and_the_end_of_a_file_goes_whole)
{
	SendBudget budget;
	CHECK_EQ(budget.take(0), size_t(0));
	budget.setPlaying(true);
	CHECK_EQ(budget.take(0), size_t(0));
	CHECK_EQ(budget.take(7), size_t(7));
}

TEST_MAIN()
