// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstddef>
#include <mutex>

namespace orbislink {

// What the app sends to consoles, every upload and every served file together. While a Remote Play session is open here
// it goes at half of the best speed seen since the app opened, so that the picture has the other half of the network.
class SendBudget
{
public:
	using Clock = std::chrono::steady_clock;

	void setPlaying(bool playing);
	// How much of `wanted` goes now, having waited for its turn while playing: at least one byte of it, if there is any.
	size_t take(size_t wanted);

	// Without the wait, which goes to *until (now or before it: none).
	size_t take(size_t wanted, Clock::time_point now, Clock::time_point *until);

private:
	std::mutex mutex_;
	bool playing_ = false;
	double best_ = 0;    // bytes per second, over a second
	double inWindow_ = 0;
	Clock::time_point windowStart_, next_;
};

// The app has one network: one budget for all of it.
SendBudget &sendBudget();

} // namespace orbislink
