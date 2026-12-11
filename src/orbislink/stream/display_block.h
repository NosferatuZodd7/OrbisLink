// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>

namespace orbislink {

// Whether the "the console is not streaming this screen" notice is up.
//
// chiaki-ng reports the console's "can't display" (a video app, a film) and,
// in principle, its end. The end is not reliable: chiaki-ng's ctrl.c only
// reports it when DISPLAYB's "01 ff" comes before DISPLAYA's "0"; in the
// other order both flags are cleared without a call, and the notice stayed
// for good over a live picture. So the
// picture itself also ends it: once the video went quiet after the notice,
// a short run of seconds with real frames again means the console is
// streaming the screen.
//
// shortcut: a console that keeps sending full-rate frames during the block
// never goes quiet, so only chiaki's own "can display" ends it then; a
// dismiss button would be the upgrade if that is ever seen.
class DisplayBlock
{
public:
	// Frames in a second below this count as quiet; at or above kLiveFps as live.
	static constexpr int kQuietFps = 5;
	static constexpr int kLiveFps = 10;
	// Live seconds in a row that end the notice.
	static constexpr int kLiveSecondsToClear = 2;

	bool blocked() const { return blocked_; }

	// chiaki's callback. Returns true when the state changed.
	bool setBlocked(bool blocked)
	{
		const bool changed = blocked_ != blocked;
		blocked_ = blocked;
		quietSeen_ = false;
		liveSeconds_ = 0;
		return changed;
	}

	// The frames that reached the screen in the last second. Returns true
	// when this ended the notice.
	bool framesInSecond(int64_t frames)
	{
		if(!blocked_)
			return false;
		if(frames < kQuietFps)
		{
			quietSeen_ = true;
			liveSeconds_ = 0;
			return false;
		}
		if(!quietSeen_ || frames < kLiveFps)
		{
			liveSeconds_ = 0;
			return false;
		}
		if(++liveSeconds_ < kLiveSecondsToClear)
			return false;
		setBlocked(false);
		return true;
	}

	void reset() { setBlocked(false); }

private:
	bool blocked_ = false;
	bool quietSeen_ = false;
	int liveSeconds_ = 0;
};

} // namespace orbislink
