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
	// Of what take() let go, what there was to send.
	void sent(size_t bytes);
	// A file is on its way, and is no more. `whole`: and not one more piece of it. With nothing else going, the next one
	// finds the way empty: what that takes is no speed.
	// shortcut: beside another, what it takes counts, up to 1 MB/s too much; told apart per file if a slow network shows it
	void began();
	void ended(bool whole = true);

	// Without the wait, which goes to *until (now: none).
	size_t take(size_t wanted, Clock::time_point now, Clock::time_point *until);

private:
	std::mutex mutex_;
	bool playing_ = false;
	int going_ = 0;       // files on their way
	double best_ = 0;     // bytes per second
	double inWindow_ = 0; // gone since it started
	bool filling_ = false; // the first of it only fills what is between here and the network
	Clock::time_point windowStart_, last_, next_;
};

// The app has one network: one budget for all of it.
SendBudget &sendBudget();

} // namespace orbislink
