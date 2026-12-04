// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/capture/encoded_media_sink.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace orbislink {

// A few facts about an H.264/HEVC sample in Annex B form (NAL units after
// 00 00 01 or 00 00 00 01 start codes), read from the NAL unit headers only.
struct AnnexBInfo
{
	// Codec headers: SPS/PPS (and VPS for HEVC).
	bool hasParameterSets = false;
	// Picture data (slices).
	bool hasPicture = false;
	// A picture a decoder can start from: an IDR in H.264, any IRAP picture
	// (IDR, CRA, BLA) in HEVC, or an H.264 picture whose first slice is
	// intra (Remote Play answers a keyframe request with one).
	bool startsDecoding = false;
};

AnnexBInfo inspectAnnexB(EncodedMediaSink::VideoCodec codec, const uint8_t *data, size_t size);

// Only the parameter set NAL units of a sample, still in Annex B form. Used
// as the codec headers when a keyframe carries its own.
std::vector<uint8_t> parameterSetsOf(EncodedMediaSink::VideoCodec codec, const uint8_t *data, size_t size);

} // namespace orbislink
