// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <utility>

namespace orbislink {

// A coarse grid of the picture's brightness: enough to tell one picture from
// another, cheap enough to take once a second.
using PictureSample = std::array<uint8_t, 64>;

// Reads the grid from a luma plane, at the centre of each of 8x8 cells.
// bytesPerSample is 1 (8-bit) or 2 (16-bit little-endian with the value at
// the top, as P010); the top byte is what is kept.
inline PictureSample samplePicture(const uint8_t *luma, int bytesPerLine, int width, int height, int bytesPerSample)
{
	constexpr int kGrid = 8;
	PictureSample sample {};
	if(!luma || width <= 0 || height <= 0 || bytesPerSample < 1)
		return sample;
	for(int row = 0; row < kGrid; ++row)
	{
		const int y = (2 * row + 1) * height / (2 * kGrid);
		for(int column = 0; column < kGrid; ++column)
		{
			const int x = (2 * column + 1) * width / (2 * kGrid);
			sample[static_cast<size_t>(row * kGrid + column)] = luma[static_cast<size_t>(y) * static_cast<size_t>(bytesPerLine)
				+ static_cast<size_t>(x) * static_cast<size_t>(bytesPerSample) + static_cast<size_t>(bytesPerSample - 1)];
		}
	}
	return sample;
}

// The same picture, give or take the encoder's noise and a small corner of
// it (a clock, a spinner): fewer than 8 of the 64 points moved by more than
// about a tenth of the brightness range.
inline bool samePicture(const PictureSample &a, const PictureSample &b)
{
	int moved = 0;
	for(size_t i = 0; i < a.size(); ++i)
		if(std::abs(int(a[i]) - int(b[i])) > 24)
			++moved;
	return moved < 8;
}

// Whether the "the console is not streaming this screen" notice is up.
//
// chiaki-ng reports the console's "can't display" (a video app, a film) and,
// in principle, its end. The end is not reliable: chiaki-ng's ctrl.c only
// reports it when DISPLAYB's "01 ff" comes before DISPLAYA's "0"; in the
// other order both flags are cleared without a call, and the notice stayed
// for good over a live picture. So the picture itself also ends it.
//
// First the block screen is learnt, once: either the video goes quiet, or
// it keeps coming at full rate with a picture that stands still from one
// second to the next (the console streaming its own block screen). Then a
// short run of live seconds ends the notice; when the block screen was a
// picture, only seconds that show a different picture count as live.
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
		blockScreen_.reset();
		last_.reset();
		return changed;
	}

	// The frames that reached the screen in the last second and, when it
	// could be read, the picture on screen at its end. Returns true when
	// this ended the notice.
	bool framesInSecond(int64_t frames, const PictureSample *picture = nullptr)
	{
		if(!blocked_)
			return false;
		const std::optional<PictureSample> before
			= std::exchange(last_, picture ? std::optional<PictureSample>(*picture) : std::nullopt);
		if(frames < kQuietFps)
		{
			quietSeen_ = true;
			liveSeconds_ = 0;
			return false;
		}
		if(!quietSeen_)
		{
			// In-flight frames right after the block move; the block screen
			// streamed by the console stands still.
			if(picture && before && samePicture(*before, *picture))
			{
				quietSeen_ = true;
				blockScreen_ = *picture;
			}
			liveSeconds_ = 0;
			return false;
		}
		const bool stillTheBlockScreen = blockScreen_ && (!picture || samePicture(*blockScreen_, *picture));
		if(frames < kLiveFps || stillTheBlockScreen)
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
	// The block screen, when the console streams one.
	std::optional<PictureSample> blockScreen_;
	// The picture at the end of the previous second.
	std::optional<PictureSample> last_;
};

} // namespace orbislink
