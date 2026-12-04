// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/capture/annexb.h"

namespace orbislink {

namespace {

struct NalUnit
{
	const uint8_t *data;   // the NAL header's first byte
	size_t size;
};

// Calls `visit` for every NAL unit of the sample, in order.
template<typename Visit>
void forEachNal(const uint8_t *data, size_t size, Visit visit)
{
	if(!data || size < 4)
		return;
	// Finds the next 00 00 01; returns size when there is none.
	auto nextStart = [data, size](size_t from) {
		for(size_t i = from; i + 2 < size; ++i)
		{
			if(data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)
				return i;
		}
		return size;
	};
	size_t start = nextStart(0);
	while(start < size)
	{
		const size_t payload = start + 3;
		size_t next = nextStart(payload);
		// A four-byte start code leaves a zero at the end of the previous unit.
		size_t end = next;
		if(next < size && end > payload && data[end - 1] == 0)
			--end;
		if(end > payload)
			visit(NalUnit { data + payload, end - payload });
		start = next;
	}
}

// Reads Exp-Golomb numbers from the start of a NAL unit, skipping the
// emulation prevention bytes (00 00 03).
class BitReader
{
public:
	BitReader(const uint8_t *data, size_t size)
	{
		int zeros = 0;
		for(size_t i = 0; i < size && bytes_.size() < 32; ++i)
		{
			if(zeros >= 2 && data[i] == 3)
			{
				zeros = 0;
				continue;
			}
			zeros = data[i] == 0 ? zeros + 1 : 0;
			bytes_.push_back(data[i]);
		}
	}

	bool bit(unsigned &out)
	{
		if(position_ >= bytes_.size() * 8)
			return false;
		out = (bytes_[position_ / 8] >> (7 - position_ % 8)) & 1u;
		++position_;
		return true;
	}

	bool unsignedGolomb(unsigned &out)
	{
		int zeros = 0;
		unsigned b = 0;
		while(true)
		{
			if(!bit(b))
				return false;
			if(b)
				break;
			if(++zeros > 31)
				return false;
		}
		unsigned value = 0;
		for(int i = 0; i < zeros; ++i)
		{
			if(!bit(b))
				return false;
			value = (value << 1) | b;
		}
		out = (1u << zeros) - 1 + value;
		return true;
	}

private:
	std::vector<uint8_t> bytes_;
	size_t position_ = 0;
};

// H.264: is this slice an I (or SI) slice? The slice header begins with
// first_mb_in_slice and slice_type, both Exp-Golomb.
bool h264IntraSlice(const NalUnit &nal)
{
	BitReader reader(nal.data + 1, nal.size - 1);
	unsigned firstMb = 0;
	unsigned sliceType = 0;
	if(!reader.unsignedGolomb(firstMb) || !reader.unsignedGolomb(sliceType))
		return false;
	// 2 and 7 are I, 4 and 9 SI.
	return firstMb == 0 && (sliceType % 5 == 2 || sliceType % 5 == 4);
}

int nalType(EncodedMediaSink::VideoCodec codec, const NalUnit &nal)
{
	return codec == EncodedMediaSink::VideoCodec::H264 ? nal.data[0] & 0x1f : (nal.data[0] >> 1) & 0x3f;
}

bool isParameterSet(EncodedMediaSink::VideoCodec codec, int type)
{
	if(codec == EncodedMediaSink::VideoCodec::H264)
		return type == 7 || type == 8;   // SPS, PPS
	return type >= 32 && type <= 34;     // VPS, SPS, PPS
}

} // namespace

AnnexBInfo inspectAnnexB(EncodedMediaSink::VideoCodec codec, const uint8_t *data, size_t size)
{
	AnnexBInfo info;
	bool firstSlice = true;
	forEachNal(data, size, [&](const NalUnit &nal) {
		const int type = nalType(codec, nal);
		if(isParameterSet(codec, type))
		{
			info.hasParameterSets = true;
			return;
		}
		if(codec == EncodedMediaSink::VideoCodec::H264)
		{
			if(type >= 1 && type <= 5)
			{
				info.hasPicture = true;
				if(type == 5 || (firstSlice && h264IntraSlice(nal)))
					info.startsDecoding = true;
				firstSlice = false;
			}
		}
		else if(type <= 31)
		{
			info.hasPicture = true;
			// IRAP pictures: BLA, IDR and CRA.
			if(type >= 16 && type <= 21)
				info.startsDecoding = true;
		}
	});
	return info;
}

std::vector<uint8_t> parameterSetsOf(EncodedMediaSink::VideoCodec codec, const uint8_t *data, size_t size)
{
	std::vector<uint8_t> out;
	forEachNal(data, size, [&](const NalUnit &nal) {
		if(!isParameterSet(codec, nalType(codec, nal)))
			return;
		static const uint8_t startCode[] = { 0, 0, 0, 1 };
		out.insert(out.end(), startCode, startCode + 4);
		out.insert(out.end(), nal.data, nal.data + nal.size);
	});
	return out;
}

} // namespace orbislink
