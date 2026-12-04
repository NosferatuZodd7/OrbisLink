// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/capture/bounded_queue.h"
#include "orbislink/capture/encoded_media_sink.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace orbislink {

// Records a Remote Play session to a Matroska (.mkv) file, exactly as the
// console sends it: the H.264/HEVC picture and the Opus sound are put in the
// file as they arrive (remuxed), never encoded again. The quality is the
// stream's, and it costs almost nothing to the processor.
//
// Matroska rather than MP4: it takes Opus as it is, and a file cut short (the
// PC switched off mid-recording) still plays up to where it got, where an
// MP4 without its index at the end does not open at all.
//
// The samples come in on chiaki's threads (EncodedMediaSink) and are only
// copied into a bounded queue there; a thread of its own writes them to disk.
// When the disk cannot keep up the queue fills, and what does not fit is
// dropped and counted — the stream itself never waits for the disk. After a
// drop the recording resumes at the next keyframe, so the file never holds
// a picture that cannot be decoded.
class StreamRecorder : public EncodedMediaSink
{
public:
	enum class StopReason
	{
		None,
		// stop() was called.
		Requested,
		// Free space fell below the minimum.
		LowDisk,
		// Writing to the file failed.
		WriteError,
		// Something failed inside the recorder itself (out of memory): the
		// file is closed where it got to.
		InternalError,
	};

	struct Options
	{
		// The queue between the stream and the disk. About half a minute
		// of a 1080p stream fits in the bytes.
		size_t maxQueueItems = 4096;
		size_t maxQueueBytes = 96u * 1024u * 1024u;
		// Below this the recording does not start, and one in course stops
		// (the file is closed properly while there is still room for it).
		uint64_t minFreeBytes = 1024ull * 1024ull * 1024ull;
		// How often the free space is checked while recording.
		int diskCheckMs = 5000;
		// How long to wait for a keyframe before asking the console again.
		int keyframeRetryMs = 2000;
	};

	struct Summary
	{
		// The files written, in order: a change of picture size mid-way
		// starts another one ("… (2).mkv"), because the codec headers of a
		// Matroska track cannot change.
		std::vector<std::string> files;
		int64_t durationMs = 0;
		uint64_t videoFrames = 0;
		uint64_t audioPackets = 0;
		// Samples dropped because the disk did not keep up.
		uint64_t dropped = 0;
		// Frames the network lost while recording (the decoder hides them as
		// it can; the file shows the same).
		uint64_t framesLost = 0;
		StopReason reason = StopReason::None;
		std::string error;
	};

	StreamRecorder();
	~StreamRecorder() override;

	void setOptions(const Options &options);
	// Asks the console for a keyframe (chiaki_session_request_idr). Called on
	// the writer's thread when a recording starts or resumes.
	void setKeyframeRequest(std::function<void()> request);

	// Starts writing to `path` (UTF-8). The file is only created when the
	// first keyframe arrives. False (with the reason) when already recording,
	// when no stream is running (between streamStarted() and streamStopped():
	// "no stream"), when the folder cannot be written or when there is too
	// little free space ("low disk space").
	bool start(const std::string &path, std::string *error = nullptr);
	// Stops, writes what is still queued and closes the file. Safe to call
	// when not recording (returns an empty summary).
	Summary stop();

	// Between start() and stop(), including after the writer stopped by
	// itself (see stoppedByItself).
	bool recording() const { return started_.load(); }
	// The writer stopped on its own (no disk space, a write error): the
	// owner calls stop() to collect the summary and tell the user.
	bool stoppedByItself() const { return selfStopped_.load(); }
	// True once the file exists (a keyframe arrived).
	bool writing() const { return fileOpen_.load(); }
	int64_t elapsedMs() const { return elapsedMs_.load(); }
	uint64_t bytesWritten() const { return bytesWritten_.load(); }

	// EncodedMediaSink: from chiaki's threads.
	void streamStarted(VideoCodec codec) override;
	void streamStopped() override;
	void videoSample(const uint8_t *data, size_t size, int32_t framesLost) override;
	void audioHeader(unsigned int channels, unsigned int rate, unsigned int frameSamples) override;
	void audioPacket(const uint8_t *data, size_t size) override;

	// The same, with the arrival time given (microseconds on any steady
	// clock) instead of read: for tests.
	void videoSampleAt(const uint8_t *data, size_t size, int32_t framesLost, int64_t timeUs);
	void audioPacketAt(const uint8_t *data, size_t size, int64_t timeUs);

	struct Item
	{
		enum class Kind
		{
			Video,
			Audio,
		};
		Kind kind = Kind::Video;
		std::vector<uint8_t> data;
		int64_t timeUs = 0;
		int32_t framesLost = 0;
		// The item's own weight plus a little for the bookkeeping.
		size_t bytes() const { return data.size() + 64; }
	};

	struct AudioFormat
	{
		unsigned int channels = 0;
		unsigned int rate = 0;
		unsigned int frameSamples = 0;
		bool valid() const { return channels > 0 && rate > 0 && frameSamples > 0; }
	};

private:
	void writerLoop(std::string path, VideoCodec codec, std::vector<uint8_t> header, AudioFormat audio);
	// A sink call (on chiaki's thread) ran out of memory: the sample is
	// dropped and the writer stops the recording at its next turn. Nothing
	// here allocates or locks, so it cannot throw again.
	void sinkFailed() noexcept;

	Options options_;
	std::function<void()> keyframeRequest_;

	// What is kept between recordings: the codec headers come once per
	// session (and on a change of picture size), long before a recording
	// may start.
	std::mutex formatMutex_;
	VideoCodec codec_ = VideoCodec::H264;
	std::vector<uint8_t> header_;
	AudioFormat audio_;
	// A session is streaming: the codec and headers above are its own. A
	// recording does not start without one, so it never uses the settings of
	// a session that has already ended.
	std::atomic<bool> streamLive_ { false };

	BoundedQueue<Item> queue_;
	std::thread writer_;
	// start() and stop() come one at a time, maybe from different threads;
	// recording() may be read meanwhile.
	std::atomic<bool> started_ { false };
	std::atomic<bool> accepting_ { false };
	std::atomic<bool> selfStopped_ { false };
	std::atomic<bool> fileOpen_ { false };
	// Set by sinkFailed(), read by the writer.
	std::atomic<bool> sinkFailed_ { false };
	std::atomic<int64_t> elapsedMs_ { 0 };
	std::atomic<uint64_t> bytesWritten_ { 0 };
	std::mutex summaryMutex_;
	Summary summary_;
};

} // namespace orbislink
