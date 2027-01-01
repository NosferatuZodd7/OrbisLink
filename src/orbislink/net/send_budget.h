// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstddef>
#include <mutex>

namespace orbislink {

// What the app sends to consoles, every upload and every served file together. While a Remote Play session is open here
// it goes at half of the best speed seen since the app opened, so that the picture has the other half of the network.
// Only what was sent for seconds on end says how fast the network is: small files, one after the other, do not.
class SendBudget
{
public:
	using Clock = std::chrono::steady_clock;

	void setPlaying(bool playing);
	// How much of `wanted` goes now, having waited for its turn while playing: at least one byte of it, if there is any.
	size_t take(size_t wanted);
	// Of the `asked` that take() let go, what there was to send: less is the end of a file.
	void sent(size_t asked, size_t bytes);

	// Without the wait, which goes to *until (now: none).
	size_t take(size_t wanted, Clock::time_point now, Clock::time_point *until);

private:
	std::mutex mutex_;
	bool playing_ = false;
	double best_ = 0;     // bytes per second
	double inWindow_ = 0; // gone since it started
	bool filling_ = false; // the first of it only fills what is between here and the network
	Clock::time_point windowStart_, last_, next_;
};

// The app has one network: one budget for all of it.
SendBudget &sendBudget();

} // namespace orbislink
