// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace orbislink {

// Receives the Remote Play stream as it arrives from the console, before
// anything is decoded: the H.264/HEVC samples and the Opus packets. It is
// what a recording is made of — the picture and the sound are kept exactly
// as sent, with no second encoding.
//
// Every call comes from one of chiaki's threads (video and audio may be
// different ones) and must return at once: the decoder waits behind it.
class EncodedMediaSink
{
public:
	enum class VideoCodec
	{
		H264,
		H265,
	};

	virtual ~EncodedMediaSink() = default;

	// A new session is starting with this codec. What was kept from the
	// previous one (its codec headers) no longer applies.
	virtual void streamStarted(VideoCodec codec) = 0;
	// The session ended (or failed): nothing more comes until the next
	// streamStarted(), and what was kept of this one is out of date.
	virtual void streamStopped() {}
	// One video sample in Annex B form: either a whole frame, or the codec
	// headers (SPS/PPS, and VPS for HEVC) that chiaki passes the same way
	// when the stream starts or the console changes the picture size.
	// `framesLost` is how many frames the network lost just before this one.
	virtual void videoSample(const uint8_t *data, size_t size, int32_t framesLost) = 0;
	// The sound's format, before its first packet.
	virtual void audioHeader(unsigned int channels, unsigned int rate, unsigned int frameSamples) = 0;
	// One Opus packet (one frame of frameSamples samples per channel).
	virtual void audioPacket(const uint8_t *data, size_t size) = 0;
};

} // namespace orbislink
