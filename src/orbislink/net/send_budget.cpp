// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/net/send_budget.h"

#include <algorithm>
#include <thread>

namespace orbislink {

namespace {

constexpr size_t kBlock = 64 * 1024;     // what goes in one go while playing: the frames pass between two of them
constexpr double kUnknown = 5e6;         // bytes per second until a speed was seen
constexpr double kSlowest = 512 * 1024;  // shortcut: no block waits over 125 ms, so a link under 1 MB/s gives more than half

} // namespace

void SendBudget::setPlaying(bool playing)
{
	std::lock_guard<std::mutex> lock(mutex_);
	playing_ = playing;
}

size_t SendBudget::take(size_t wanted, Clock::time_point now, Clock::time_point *until)
{
	std::lock_guard<std::mutex> lock(mutex_);
	const double lasted = std::chrono::duration<double>(now - windowStart_).count();
	if(lasted >= 1)
	{
		// A window that began long ago holds a pause: its average only says less.
		if(!playing_)
			best_ = std::max(best_, inWindow_ / lasted);
		inWindow_ = 0;
		windowStart_ = now;
	}
	*until = now;
	if(!playing_)
	{
		inWindow_ += static_cast<double>(wanted);
		return wanted;
	}
	const size_t goes = std::min(wanted, kBlock);
	const double speed = std::max(best_ > 0 ? best_ / 2 : kUnknown, kSlowest);
	*until = std::max(now, next_);
	next_ = *until + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(goes) / speed));
	return goes;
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
