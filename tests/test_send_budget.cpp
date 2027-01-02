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
			budget.sent(goes);
			*now = std::max(*now, until) + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(goes) / link));
			bytes += static_cast<double>(goes);
		}
	return bytes / seconds;
}

void smallFile(SendBudget &budget, Clock::time_point now)
{
	Clock::time_point until;
	budget.began();
	budget.take(2 * 1024 * 1024, now, &until);
	budget.sent(300);
	budget.take(2 * 1024 * 1024, now, &until); // curl asks once more, and there is nothing
	budget.sent(0);
	budget.ended();
}

} // namespace

ORBISLINK_TEST(while_playing_everything_together_goes_at_half_of_the_best_speed_seen)
{
	SendBudget budget;
	Clock::time_point now = Clock::now();
	const double free = sent(budget, 1, 10, 30e6, &now);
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

ORBISLINK_TEST(small_files_do_not_say_how_fast_the_network_is)
{
	for(const double apart : { 0.1, 1.0, 5.0, 10.0 })
	{
		SendBudget budget;
		Clock::time_point now = Clock::now();
		for(int i = 0; i < 200; ++i)
		{
			smallFile(budget, now);
			now += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(apart));
		}
		budget.setPlaying(true);
		const double playing = sent(budget, 1, 10, 100e6, &now);
		CHECK(playing > 4.8e6 && playing < 5.2e6);
	}
}

// Each console that is sent to has a small file of this app's own, written every few seconds.
ORBISLINK_TEST(small_files_beside_a_big_one_do_not_hide_how_fast_it_goes)
{
	for(const double apart : { 1.0, 3.3, 5.0, 10.0 })
	{
		SendBudget budget;
		Clock::time_point now = Clock::now();
		budget.began();
		for(int i = 0; i < 20; ++i)
		{
			sent(budget, 1, apart, 60e6, &now);
			smallFile(budget, now);
		}
		budget.ended();
		budget.setPlaying(true);
		const double playing = sent(budget, 1, 10, 100e6, &now);
		CHECK(playing > 29e6 && playing < 31e6);
	}
}

// What is read at once, and what disappears between here and the network as a file begins, go at no speed of its own.
ORBISLINK_TEST(the_speed_is_the_network_s_and_not_that_of_the_first_second)
{
	SendBudget budget;
	Clock::time_point now = Clock::now();
	constexpr double kLink = 1.25e6;
	constexpr size_t kRead = 2 * 1024 * 1024;
	for(int i = 0; i < 20; ++i)
	{
		Clock::time_point until;
		const size_t goes = budget.take(kRead, now, &until);
		budget.sent(goes);
		if(i >= 2) // the first two only fill what there is on the way
			now += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(goes) / kLink));
	}
	budget.setPlaying(true);
	const double playing = sent(budget, 1, 20, 100e6, &now);
	CHECK(playing > 0.55e6 && playing < 0.7e6);
}

// Windows wakes what sleeps every 15.6 ms: what that loses is made up for, and no more than that.
ORBISLINK_TEST(sleeps_that_last_too_long_do_not_slow_it_down)
{
	SendBudget budget;
	const Clock::time_point began = Clock::now();
	Clock::time_point now = began;
	CHECK(sent(budget, 1, 10, 60e6, &now) > 59e6);
	budget.setPlaying(true);
	const Clock::time_point from = now, end = now + std::chrono::seconds(10);
	double bytes = 0;
	while(now < end)
	{
		Clock::time_point until;
		const size_t goes = budget.take(1024 * 1024, now, &until);
		budget.sent(goes);
		bytes += static_cast<double>(goes);
		if(until > now)
		{
			const auto tick = std::chrono::microseconds(15600);
			now = began + (std::chrono::duration_cast<std::chrono::microseconds>(until - began) / tick + 1) * tick;
		}
	}
	const double playing = bytes / std::chrono::duration<double>(now - from).count();
	CHECK(playing > 28e6 && playing < 31e6);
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
