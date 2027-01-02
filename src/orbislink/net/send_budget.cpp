// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/send_budget.h"

#include <algorithm>
#include <thread>

namespace orbislink {

namespace {

constexpr size_t kBlock = 64 * 1024;     // what goes in one go while playing: the frames pass between two of them
constexpr double kUnknown = 5e6;         // bytes per second until a speed was seen
constexpr double kSlowest = 512 * 1024;  // shortcut: no block waits over 125 ms, so a link under 1 MB/s gives more than half
constexpr auto kFill = std::chrono::seconds(2);
constexpr auto kWindow = std::chrono::seconds(4);
constexpr auto kPause = std::chrono::seconds(6);         // longer than a slow network takes with what one read holds
constexpr auto kBehind = std::chrono::milliseconds(30);  // made up for after a sleep that lasted too long: Windows' go by 16 ms

} // namespace

void SendBudget::setPlaying(bool playing)
{
	std::lock_guard<std::mutex> lock(mutex_);
	playing_ = playing;
}

size_t SendBudget::take(size_t wanted, Clock::time_point now, Clock::time_point *until)
{
	std::lock_guard<std::mutex> lock(mutex_);
	*until = now;
	if(!playing_)
	{
		const bool paused = last_ == Clock::time_point() || now - last_ > kPause;
		if(paused || now - windowStart_ >= (filling_ ? kFill : kWindow))
		{
			if(!paused && !filling_)
				best_ = std::max(best_, inWindow_ / std::chrono::duration<double>(now - windowStart_).count());
			filling_ = paused;
			inWindow_ = 0;
			windowStart_ = now;
		}
		last_ = now;
		return wanted;
	}
	last_ = Clock::time_point();
	const size_t goes = std::min(wanted, kBlock);
	const double speed = std::max(best_ > 0 ? best_ / 2 : kUnknown, kSlowest);
	next_ = std::max(next_, now - kBehind);
	*until = std::max(now, next_);
	next_ += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(goes) / speed));
	return goes;
}

void SendBudget::sent(size_t bytes)
{
	std::lock_guard<std::mutex> lock(mutex_);
	inWindow_ += static_cast<double>(bytes);
}

void SendBudget::began()
{
	std::lock_guard<std::mutex> lock(mutex_);
	++going_;
}

void SendBudget::ended(bool whole)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(--going_ == 0 && whole)
		last_ = Clock::time_point();
}

size_t SendBudget::take(size_t wanted)
{
	Clock::time_point until;
	const Clock::time_point now = Clock::now();
	const size_t goes = take(wanted, now, &until);
	if(until > now)
		std::this_thread::sleep_until(until);
	return goes;
}

SendBudget &sendBudget()
{
	static SendBudget budget;
	return budget;
}

} // namespace orbislink
