// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The Remote Play recorder: a small H.264 stream goes in as chiaki hands it
// over (the codec headers apart, then one sample per frame), and what comes
// out must be a Matroska file FFmpeg opens, with the right tracks, every
// frame from the first keyframe on, and pictures that decode.
#include "h264_fixtures.h"
#include "orbislink/capture/annexb.h"
#include "orbislink/capture/bounded_queue.h"
#include "orbislink/capture/stream_recorder.h"
#include "test_support.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <atomic>
#include <chrono>
#include <filesystem>
#include <new>
#include <string>
#include <thread>
#include <vector>

using namespace orbislink;
using namespace orbislink_test;

namespace {

struct Samples
{
	std::vector<uint8_t> header;              // SPS + PPS
	std::vector<std::vector<uint8_t>> frames; // one access unit each
};

// Cuts the fixture the way chiaki delivers a stream: the first SPS/PPS as a
// sample of their own, then one sample per picture (later SPS/PPS stay with
// the IDR they precede).
Samples splitFixture()
{
	const uint8_t *data = kTinyH264;
	const size_t size = sizeof(kTinyH264);
	std::vector<size_t> starts;
	for(size_t i = 0; i + 3 < size; ++i)
	{
		if(data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)
		{
			starts.push_back(i > 0 && data[i - 1] == 0 ? i - 1 : i);
			i += 2;
		}
	}
	Samples samples;
	std::vector<uint8_t> pending;
	for(size_t n = 0; n < starts.size(); ++n)
	{
		const size_t begin = starts[n];
		const size_t end = n + 1 < starts.size() ? starts[n + 1] : size;
		const size_t headerAt = data[begin + 2] == 1 ? begin + 3 : begin + 4;
		const int type = data[headerAt] & 0x1f;
		pending.insert(pending.end(), data + begin, data + end);
		if(type == 1 || type == 5)
		{
			samples.frames.push_back(pending);
			pending.clear();
		}
		else if(type == 8 && samples.header.empty())
		{
			samples.header = pending;
			pending.clear();
		}
	}
	return samples;
}

std::filesystem::path scratchFolder(const std::string &name)
{
	const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	std::filesystem::path folder = std::filesystem::temp_directory_path()
		/ ("orbislink-recorder-" + name + "-" + std::to_string(stamp));
	std::filesystem::create_directories(folder);
	return folder;
}

StreamRecorder::Options testOptions()
{
	StreamRecorder::Options options;
	// The test machine's disk may well have less than 1 GB free.
	options.minFreeBytes = 0;
	return options;
}

struct FileReport
{
	bool opened = false;
	unsigned int streams = 0;
	AVCodecID videoCodec = AV_CODEC_ID_NONE;
	int width = 0;
	int height = 0;
	AVCodecID audioCodec = AV_CODEC_ID_NONE;
	int audioChannels = 0;
	int videoPackets = 0;
	int audioPackets = 0;
	bool firstVideoIsKey = false;
	bool timestampsRise = true;
	int decodedFrames = 0;
};

// Opens the file with libavformat and decodes its pictures with libavcodec.
FileReport readBack(const std::string &path)
{
	FileReport report;
	AVFormatContext *format = nullptr;
	if(avformat_open_input(&format, path.c_str(), nullptr, nullptr) < 0)
		return report;
	report.opened = true;
	report.streams = format->nb_streams;
	int videoIndex = -1;
	AVCodecContext *decoder = nullptr;
	for(unsigned int i = 0; i < format->nb_streams; ++i)
	{
		const AVCodecParameters *parameters = format->streams[i]->codecpar;
		if(parameters->codec_type == AVMEDIA_TYPE_VIDEO)
		{
			videoIndex = static_cast<int>(i);
			report.videoCodec = parameters->codec_id;
			report.width = parameters->width;
			report.height = parameters->height;
			const AVCodec *codec = avcodec_find_decoder(parameters->codec_id);
			if(codec)
			{
				decoder = avcodec_alloc_context3(codec);
				avcodec_parameters_to_context(decoder, parameters);
				if(avcodec_open2(decoder, codec, nullptr) < 0)
					avcodec_free_context(&decoder);
			}
		}
		else if(parameters->codec_type == AVMEDIA_TYPE_AUDIO)
		{
			report.audioCodec = parameters->codec_id;
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 24, 100)
			report.audioChannels = parameters->ch_layout.nb_channels;
#else
			report.audioChannels = parameters->channels;
#endif
		}
	}
	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	int64_t lastPts = INT64_MIN;
	auto drain = [&]() {
		while(decoder && avcodec_receive_frame(decoder, frame) == 0)
			++report.decodedFrames;
	};
	while(av_read_frame(format, packet) >= 0)
	{
		if(packet->stream_index == videoIndex)
		{
			if(report.videoPackets == 0)
				report.firstVideoIsKey = (packet->flags & AV_PKT_FLAG_KEY) != 0;
			if(packet->pts <= lastPts)
				report.timestampsRise = false;
			lastPts = packet->pts;
			++report.videoPackets;
			if(decoder && avcodec_send_packet(decoder, packet) == 0)
				drain();
		}
		else
		{
			++report.audioPackets;
		}
		av_packet_unref(packet);
	}
	if(decoder)
	{
		avcodec_send_packet(decoder, nullptr);
		drain();
	}
	av_frame_free(&frame);
	av_packet_free(&packet);
	avcodec_free_context(&decoder);
	avformat_close_input(&format);
	return report;
}

// An Opus packet's bytes do not matter to the muxer: it keeps them as they are.
const std::vector<uint8_t> kOpusPacket = { 0xFC, 0xFF, 0xFE };

} // namespace

ORBISLINK_TEST(fixture_has_the_shape_of_a_stream)
{
	const Samples samples = splitFixture();
	CHECK(!samples.header.empty());
	CHECK_EQ(samples.frames.size(), static_cast<size_t>(12));
	const auto codec = EncodedMediaSink::VideoCodec::H264;
	const AnnexBInfo header = inspectAnnexB(codec, samples.header.data(), samples.header.size());
	CHECK(header.hasParameterSets && !header.hasPicture);
	const AnnexBInfo idr = inspectAnnexB(codec, samples.frames[0].data(), samples.frames[0].size());
	CHECK(idr.hasPicture && idr.startsDecoding);
	const AnnexBInfo p = inspectAnnexB(codec, samples.frames[1].data(), samples.frames[1].size());
	CHECK(p.hasPicture && !p.startsDecoding && !p.hasParameterSets);
	// The second IDR carries its own SPS/PPS: the same as the first ones.
	const AnnexBInfo second = inspectAnnexB(codec, samples.frames[6].data(), samples.frames[6].size());
	CHECK(second.hasParameterSets && second.startsDecoding);
	CHECK(parameterSetsOf(codec, samples.frames[6].data(), samples.frames[6].size())
		== parameterSetsOf(codec, samples.header.data(), samples.header.size()));
}

ORBISLINK_TEST(records_h264_and_opus_into_matroska_from_a_keyframe)
{
	const Samples samples = splitFixture();
	const std::filesystem::path folder = scratchFolder("mkv");
	const std::string path = (folder / "clip.mkv").string();

	StreamRecorder recorder;
	recorder.setOptions(testOptions());
	std::atomic<int> keyframeRequests { 0 };
	recorder.setKeyframeRequest([&keyframeRequests]() { ++keyframeRequests; });

	// The session starts long before the recording: the headers and the
	// sound's format are kept from then.
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.audioHeader(2, 48000, 480);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	recorder.videoSampleAt(samples.frames[0].data(), samples.frames[0].size(), 0, 33000);

	std::string error;
	CHECK(recorder.start(path, &error));
	CHECK(recorder.recording());

	// Mid-GOP: these P-frames refer to pictures the file will not have, so
	// they must be left out until the next keyframe.
	int64_t t = 1000000;
	for(int i = 1; i <= 5; ++i, t += 33333)
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), 0, t);
	// Sound before the first keyframe has no picture to go with.
	recorder.audioPacketAt(kOpusPacket.data(), kOpusPacket.size(), t);
	for(size_t i = 0; i < samples.frames.size(); ++i, t += 33333)
	{
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), i == 3 ? 1 : 0, t);
		recorder.audioPacketAt(kOpusPacket.data(), kOpusPacket.size(), t + 1000);
		recorder.audioPacketAt(kOpusPacket.data(), kOpusPacket.size(), t + 11000);
		recorder.audioPacketAt(kOpusPacket.data(), kOpusPacket.size(), t + 21000);
	}
	const StreamRecorder::Summary summary = recorder.stop();
	CHECK(!recorder.recording());
	CHECK(summary.reason == StreamRecorder::StopReason::Requested);
	CHECK_EQ(summary.files.size(), static_cast<size_t>(1));
	CHECK_EQ(summary.videoFrames, static_cast<uint64_t>(12));
	CHECK_EQ(summary.audioPackets, static_cast<uint64_t>(36));
	CHECK_EQ(summary.framesLost, static_cast<uint64_t>(1));
	CHECK_EQ(summary.dropped, static_cast<uint64_t>(0));
	CHECK(summary.durationMs >= 360 && summary.durationMs <= 370);
	CHECK(keyframeRequests.load() >= 1);

	const FileReport report = readBack(path);
	CHECK(report.opened);
	CHECK_EQ(report.streams, 2u);
	CHECK(report.videoCodec == AV_CODEC_ID_H264);
	CHECK_EQ(report.width, 64);
	CHECK_EQ(report.height, 48);
	CHECK(report.audioCodec == AV_CODEC_ID_OPUS);
	CHECK_EQ(report.audioChannels, 2);
	CHECK_EQ(report.videoPackets, 12);
	CHECK_EQ(report.audioPackets, 36);
	CHECK(report.firstVideoIsKey);
	CHECK(report.timestampsRise);
	// Every picture decodes: the file starts where a decoder can.
	CHECK_EQ(report.decodedFrames, 12);

	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(new_codec_headers_start_a_new_file)
{
	const Samples samples = splitFixture();
	const std::filesystem::path folder = scratchFolder("parts");
	const std::string path = (folder / "clip.mkv").string();

	StreamRecorder recorder;
	recorder.setOptions(testOptions());
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	CHECK(recorder.start(path));
	int64_t t = 0;
	for(size_t i = 0; i < 6; ++i, t += 33333)
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), 0, t);
	// The console changed its picture: other headers (here the same SPS with
	// a second PPS, which is enough to differ), then a keyframe.
	std::vector<uint8_t> otherHeader = samples.header;
	otherHeader.insert(otherHeader.end(), samples.header.begin() + 25, samples.header.end());
	recorder.videoSampleAt(otherHeader.data(), otherHeader.size(), 0, t);
	for(size_t i = 6; i < 12; ++i, t += 33333)
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), 0, t);
	const StreamRecorder::Summary summary = recorder.stop();

	CHECK_EQ(summary.files.size(), static_cast<size_t>(2));
	CHECK_EQ(summary.videoFrames, static_cast<uint64_t>(12));
	CHECK(summary.files.size() == 2 && summary.files[1] == (folder / "clip (2).mkv").string());
	for(const std::string &file : summary.files)
	{
		const FileReport report = readBack(file);
		CHECK(report.opened);
		CHECK_EQ(report.streams, 1u);
		CHECK_EQ(report.videoPackets, 6);
		CHECK(report.firstVideoIsKey);
		CHECK_EQ(report.decodedFrames, 6);
	}
	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(no_keyframe_means_no_file)
{
	const Samples samples = splitFixture();
	const std::filesystem::path folder = scratchFolder("nokey");
	const std::string path = (folder / "clip.mkv").string();
	StreamRecorder recorder;
	recorder.setOptions(testOptions());
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	CHECK(recorder.start(path));
	for(int i = 1; i <= 5; ++i)
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), 0, i * 33333);
	const StreamRecorder::Summary summary = recorder.stop();
	CHECK(summary.files.empty());
	CHECK_EQ(summary.videoFrames, static_cast<uint64_t>(0));
	CHECK(!std::filesystem::exists(path));
	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(too_little_disk_space_does_not_start)
{
	const std::filesystem::path folder = scratchFolder("space");
	StreamRecorder recorder;
	StreamRecorder::Options options;
	options.minFreeBytes = UINT64_MAX;
	recorder.setOptions(options);
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	std::string error;
	CHECK(!recorder.start((folder / "clip.mkv").string(), &error));
	CHECK_EQ(error, std::string("low disk space"));
	CHECK(!recorder.recording());
	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(no_stream_means_no_recording)
{
	// Without a session the codec kept is that of one long gone (or the
	// default): the recording must not start on it.
	const std::filesystem::path folder = scratchFolder("nostream");
	const std::string path = (folder / "clip.mkv").string();
	StreamRecorder recorder;
	recorder.setOptions(testOptions());
	std::string error;
	CHECK(!recorder.start(path, &error));
	CHECK_EQ(error, std::string("no stream"));
	CHECK(!recorder.recording());

	// While a session streams it starts; once it ended, no longer.
	const Samples samples = splitFixture();
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	CHECK(recorder.start(path, &error));
	recorder.stop();
	recorder.streamStopped();
	error.clear();
	CHECK(!recorder.start(path, &error));
	CHECK_EQ(error, std::string("no stream"));
	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(an_exception_on_the_writer_stops_the_recording_cleanly)
{
	// Whatever the writer's thread throws must not reach std::terminate: the
	// recording stops by itself, with the reason, and the owner's stop()
	// collects it as for any other failure. The keyframe request is the
	// first thing the writer calls, so it stands in for an allocation that
	// fails there.
	const Samples samples = splitFixture();
	const std::filesystem::path folder = scratchFolder("throws");
	StreamRecorder recorder;
	recorder.setOptions(testOptions());
	recorder.setKeyframeRequest([]() { throw std::bad_alloc(); });
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	CHECK(recorder.start((folder / "clip.mkv").string()));
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while(!recorder.stoppedByItself() && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	CHECK(recorder.stoppedByItself());
	// Samples after the failure are refused, not queued.
	recorder.videoSampleAt(samples.frames[0].data(), samples.frames[0].size(), 0, 33000);
	const StreamRecorder::Summary summary = recorder.stop();
	CHECK(summary.reason == StreamRecorder::StopReason::InternalError);
	CHECK(!summary.error.empty());
	CHECK(summary.files.empty());
	CHECK(!recorder.recording());

	// The recorder works again afterwards.
	recorder.setKeyframeRequest(nullptr);
	CHECK(recorder.start((folder / "again.mkv").string()));
	recorder.videoSampleAt(samples.frames[0].data(), samples.frames[0].size(), 0, 66000);
	const StreamRecorder::Summary again = recorder.stop();
	CHECK(again.reason == StreamRecorder::StopReason::Requested);
	CHECK_EQ(again.files.size(), static_cast<size_t>(1));
	std::filesystem::remove_all(folder);
}

ORBISLINK_TEST(a_full_queue_drops_instead_of_waiting)
{
	BoundedQueue<StreamRecorder::Item> queue(3, 1024 * 1024);
	auto item = [](size_t bytes) {
		StreamRecorder::Item it;
		it.data.assign(bytes, 0);
		return it;
	};
	CHECK(queue.tryPush(item(10)));
	CHECK(queue.tryPush(item(10)));
	CHECK(queue.tryPush(item(10)));
	// Full by count: the fourth is dropped, at once.
	CHECK(!queue.tryPush(item(10)));
	CHECK_EQ(queue.dropped(), static_cast<uint64_t>(1));
	CHECK(queue.pop(std::chrono::milliseconds(0)).has_value());
	CHECK(queue.tryPush(item(10)));

	// Full by bytes.
	queue.reopen(100, 1000);
	CHECK(queue.tryPush(item(800)));
	CHECK(!queue.tryPush(item(800)));
	CHECK_EQ(queue.dropped(), static_cast<uint64_t>(1));
	// Closed: no more pushes (not counted as drops), but what is in comes out.
	queue.close();
	CHECK(!queue.tryPush(item(1)));
	CHECK_EQ(queue.dropped(), static_cast<uint64_t>(1));
	CHECK(queue.pop(std::chrono::milliseconds(0)).has_value());
	CHECK(!queue.pop(std::chrono::milliseconds(10)).has_value());
}

ORBISLINK_TEST(recorder_drops_and_counts_when_the_disk_cannot_keep_up)
{
	// A queue too small for any frame stands for a disk that never keeps up:
	// every sample is dropped and counted, nothing waits, nothing is written.
	const Samples samples = splitFixture();
	const std::filesystem::path folder = scratchFolder("drops");
	StreamRecorder recorder;
	StreamRecorder::Options options = testOptions();
	options.maxQueueBytes = 16;
	recorder.setOptions(options);
	recorder.streamStarted(EncodedMediaSink::VideoCodec::H264);
	recorder.videoSampleAt(samples.header.data(), samples.header.size(), 0, 0);
	CHECK(recorder.start((folder / "clip.mkv").string()));
	const auto before = std::chrono::steady_clock::now();
	for(size_t i = 0; i < samples.frames.size(); ++i)
		recorder.videoSampleAt(samples.frames[i].data(), samples.frames[i].size(), 0, int64_t(i) * 33333);
	CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(1));
	const StreamRecorder::Summary summary = recorder.stop();
	CHECK_EQ(summary.dropped, static_cast<uint64_t>(12));
	CHECK(summary.files.empty());
	std::filesystem::remove_all(folder);
}

TEST_MAIN()
