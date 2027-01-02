// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace orbislink {

// How strong a sound is, from 0 to 1: its low notes, and the rest. For a light that follows it (SoundLight.qml): numbers a
// few times a second, and nothing of the sound itself is kept.
class SoundLevel
{
public:
	struct Levels
	{
		double low = 0;
		double rest = 0;
	};

	// Interleaved 16-bit samples, `frames` per channel.
	void add(const int16_t *pcm, size_t frames, int channels, int rate)
	{
		if(channels < 1 || rate < 1)
			return;
		const double step = 1 - std::exp(-2 * 3.14159265358979 * kLowHz / rate);
		for(size_t i = 0; i < frames; ++i)
		{
			double mono = 0;
			for(int c = 0; c < channels; ++c)
				mono += pcm[i * channels + c];
			mono /= 32768.0 * channels;
			once_ += (mono - once_) * step;
			twice_ += (once_ - twice_) * step;
			low_ += twice_ * twice_;
			const double high = mono - 2 * once_ + twice_; // not mono - twice_: the filter's delay would leave low notes in it
			rest_ += high * high;
		}
		frames_ += frames;
		if(std::abs(once_) < 1e-12 && std::abs(twice_) < 1e-12)
			once_ = twice_ = 0; // in silence they would shrink for minutes into numbers the processor is slow with
	}

	// Of what came since the last time it was asked; silence when nothing did.
	Levels take()
	{
		const Levels levels = { shown(low_), shown(rest_) };
		low_ = rest_ = 0;
		frames_ = 0;
		return levels;
	}

private:
	static constexpr double kLowHz = 150;
	// shortcut: a fixed range, -48 to -12 dB of full scale; follow the game's own loudness if a quiet one leaves the light still.
	double shown(double squares) const
	{
		if(frames_ == 0 || squares <= 0)
			return 0;
		return std::clamp((10 * std::log10(squares / static_cast<double>(frames_)) + 48) / 36, 0.0, 1.0);
	}

	double once_ = 0, twice_ = 0;
	double low_ = 0, rest_ = 0;
	size_t frames_ = 0;
};

} // namespace orbislink
