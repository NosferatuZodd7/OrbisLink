// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/capture/stream_recorder.h"

#include "orbislink/capture/annexb.h"
#include "orbislink/common/log.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
}

#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <system_error>

namespace orbislink {

namespace {

constexpr AVRational kMilliseconds { 1, 1000 };

int64_t nowUs()
{
	return std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string ffmpegError(int code)
{
	char text[AV_ERROR_MAX_STRING_SIZE] = {};
	av_strerror(code, text, sizeof(text));
	return text;
}

// The free space where the file goes; -1 when the system does not say.
int64_t freeSpace(const std::string &path)
{
	std::error_code error;
	const std::filesystem::path folder = std::filesystem::u8path(path).parent_path();
	const std::filesystem::space_info info = std::filesystem::space(folder.empty() ? "." : folder, error);
	if(error)
		return -1;
	return static_cast<int64_t>(info.available);
}

// "clip.mkv" → "clip (2).mkv" for the second part.
std::string partPath(const std::string &path, int part)
{
	if(part <= 1)
		return path;
	const size_t slash = path.find_last_of("/\\");
	const size_t dot = path.find_last_of('.');
	const bool hasExtension = dot != std::string::npos && (slash == std::string::npos || dot > slash);
	const std::string stem = hasExtension ? path.substr(0, dot) : path;
	const std::string extension = hasExtension ? path.substr(dot) : std::string();
	return stem + " (" + std::to_string(part) + ")" + extension;
}

// The picture size, read from the codec headers and the first picture with
// FFmpeg's own parser (no decoding). Matroska writes it in the track.
void pictureSize(AVCodecID codecId, const std::vector<uint8_t> &header, const std::vector<uint8_t> &frame,
	int *width, int *height)
{
	*width = 0;
	*height = 0;
	AVCodecParserContext *parser = av_parser_init(codecId);
	AVCodecContext *context = avcodec_alloc_context3(nullptr);
	if(!parser || !context)
	{
		av_parser_close(parser);
		avcodec_free_context(&context);
		return;
	}
	parser->flags |= PARSER_FLAG_COMPLETE_FRAMES;
	std::vector<uint8_t> joined(header);
	joined.insert(joined.end(), frame.begin(), frame.end());
	joined.resize(joined.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
	uint8_t *out = nullptr;
	int outSize = 0;
	av_parser_parse2(parser, context, &out, &outSize, joined.data(),
		static_cast<int>(joined.size() - AV_INPUT_BUFFER_PADDING_SIZE), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
	*width = parser->width > 0 ? parser->width : context->width;
	*height = parser->height > 0 ? parser->height : context->height;
	av_parser_close(parser);
	avcodec_free_context(&context);
}

// One Matroska file being written.
class MkvFile
{
public:
	~MkvFile() { close(); }

	bool open(const std::string &path, EncodedMediaSink::VideoCodec codec, const std::vector<uint8_t> &header,
		const std::vector<uint8_t> &firstFrame, const StreamRecorder::AudioFormat &audio, std::string *error)
	{
		int result = avformat_alloc_output_context2(&format_, nullptr, "matroska", path.c_str());
		if(result < 0 || !format_)
		{
			*error = "no Matroska muxer in this FFmpeg (" + ffmpegError(result) + ")";
			return false;
		}

		const AVCodecID codecId = codec == EncodedMediaSink::VideoCodec::H265 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264;
		video_ = avformat_new_stream(format_, nullptr);
		if(!video_)
		{
			*error = "could not add the video track";
			return false;
		}
		video_->time_base = kMilliseconds;
		AVCodecParameters *parameters = video_->codecpar;
		parameters->codec_type = AVMEDIA_TYPE_VIDEO;
		parameters->codec_id = codecId;
		pictureSize(codecId, header, firstFrame, &parameters->width, &parameters->height);
		// The headers as they came (Annex B): the muxer turns them into the
		// avcC/hvcC record Matroska keeps, and the samples to match.
		parameters->extradata = static_cast<uint8_t *>(av_mallocz(header.size() + AV_INPUT_BUFFER_PADDING_SIZE));
		if(!parameters->extradata)
		{
			*error = "out of memory";
			return false;
		}
		std::memcpy(parameters->extradata, header.data(), header.size());
		parameters->extradata_size = static_cast<int>(header.size());

		if(audio.valid())
		{
			audio_ = avformat_new_stream(format_, nullptr);
			if(!audio_)
			{
				*error = "could not add the sound track";
				return false;
			}
			audioFormat_ = audio;
			audio_->time_base = kMilliseconds;
			AVCodecParameters *sound = audio_->codecpar;
			sound->codec_type = AVMEDIA_TYPE_AUDIO;
			sound->codec_id = AV_CODEC_ID_OPUS;
			sound->sample_rate = static_cast<int>(audio.rate);
			sound->frame_size = static_cast<int>(audio.frameSamples);
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 24, 100)
			av_channel_layout_default(&sound->ch_layout, static_cast<int>(audio.channels));
#else
			sound->channels = static_cast<int>(audio.channels);
#endif
			// Matroska keeps Opus with its identification header
			// (RFC 7845, 5.1): the packets themselves go in untouched.
			uint8_t head[19] = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1 };
			head[9] = static_cast<uint8_t>(audio.channels);
			// pre-skip 0: the stream is live, there is no encoder delay
			// of ours to hide.
			head[12] = static_cast<uint8_t>(audio.rate & 0xff);
			head[13] = static_cast<uint8_t>((audio.rate >> 8) & 0xff);
			head[14] = static_cast<uint8_t>((audio.rate >> 16) & 0xff);
			head[15] = static_cast<uint8_t>((audio.rate >> 24) & 0xff);
			// Output gain 0, channel mapping family 0 (mono or stereo).
			sound->extradata = static_cast<uint8_t *>(av_mallocz(sizeof(head) + AV_INPUT_BUFFER_PADDING_SIZE));
			if(!sound->extradata)
			{
				*error = "out of memory";
				return false;
			}
			std::memcpy(sound->extradata, head, sizeof(head));
			sound->extradata_size = sizeof(head);
		}

		result = avio_open(&format_->pb, path.c_str(), AVIO_FLAG_WRITE);
		if(result < 0)
		{
			*error = ffmpegError(result);
			return false;
		}
		ioOpen_ = true;
		av_dict_set(&format_->metadata, "encoder", "OrbisLink (Remote Play, remuxed)", 0);
		result = avformat_write_header(format_, nullptr);
		if(result < 0)
		{
			*error = ffmpegError(result);
			return false;
		}
		headerWritten_ = true;
		return true;
	}

	bool writeVideo(const std::vector<uint8_t> &data, int64_t ms, bool keyframe, std::string *error)
	{
		// Each picture after the one before, even if two arrived in the
		// same millisecond: the muxer refuses time going back.
		if(ms <= lastVideoMs_)
			ms = lastVideoMs_ + 1;
		lastVideoMs_ = ms;
		return write(video_, data, ms, 0, keyframe, error);
	}

	bool writeAudio(const std::vector<uint8_t> &data, int64_t ms, std::string *error)
	{
		if(!audio_)
			return true;
		if(ms <= lastAudioMs_)
			ms = lastAudioMs_ + 1;
		lastAudioMs_ = ms;
		const int64_t duration = audioFormat_.rate > 0
			? static_cast<int64_t>(audioFormat_.frameSamples) * 1000 / audioFormat_.rate : 0;
		return write(audio_, data, ms, duration, true, error);
	}

	bool hasAudio() const { return audio_ != nullptr; }

	int64_t bytes() const { return format_ && format_->pb ? avio_tell(format_->pb) : 0; }

	// Writes the index and closes the file. False when the end could not be
	// written (the file still plays up to where it got).
	bool close(std::string *error = nullptr)
	{
		bool ok = true;
		if(format_)
		{
			if(headerWritten_)
			{
				const int result = av_write_trailer(format_);
				if(result < 0)
				{
					ok = false;
					if(error)
						*error = ffmpegError(result);
				}
			}
			if(ioOpen_)
				avio_closep(&format_->pb);
			avformat_free_context(format_);
			format_ = nullptr;
		}
		video_ = audio_ = nullptr;
		headerWritten_ = ioOpen_ = false;
		lastVideoMs_ = lastAudioMs_ = -1;
		return ok;
	}

private:
	bool write(AVStream *stream, const std::vector<uint8_t> &data, int64_t ms, int64_t durationMs, bool keyframe,
		std::string *error)
	{
		AVPacket *packet = av_packet_alloc();
		if(!packet || av_new_packet(packet, static_cast<int>(data.size())) < 0)
		{
			av_packet_free(&packet);
			*error = "out of memory";
			return false;
		}
		std::memcpy(packet->data, data.data(), data.size());
		packet->stream_index = stream->index;
		// Remote Play has no B-frames: decoding order is display order.
		packet->pts = packet->dts = av_rescale_q(ms, kMilliseconds, stream->time_base);
		packet->duration = av_rescale_q(durationMs, kMilliseconds, stream->time_base);
		if(keyframe)
			packet->flags |= AV_PKT_FLAG_KEY;
		const int result = av_interleaved_write_frame(format_, packet);
		av_packet_free(&packet);
		if(result < 0)
		{
			*error = ffmpegError(result);
			return false;
		}
		return true;
	}

	AVFormatContext *format_ = nullptr;
	AVStream *video_ = nullptr;
	AVStream *audio_ = nullptr;
	StreamRecorder::AudioFormat audioFormat_;
	bool ioOpen_ = false;
	bool headerWritten_ = false;
	int64_t lastVideoMs_ = -1;
	int64_t lastAudioMs_ = -1;
};

// The codec headers sit at the very start of the sample chiaki passes for
// them. Checking the first NAL unit is enough here, on the stream's thread.
bool startsWithParameterSet(EncodedMediaSink::VideoCodec codec, const uint8_t *data, size_t size)
{
	size_t i = 0;
	while(i + 3 < size && i < 8 && data[i] == 0)
		++i;
	if(i < 2 || i + 1 >= size || data[i] != 1)
		return false;
	const uint8_t nal = data[i + 1];
	if(codec == EncodedMediaSink::VideoCodec::H264)
		return (nal & 0x1f) == 7;
	const int type = (nal >> 1) & 0x3f;
	return type == 32 || type == 33;
}

} // namespace

StreamRecorder::StreamRecorder() : queue_(options_.maxQueueItems, options_.maxQueueBytes)
{
	queue_.close();
}

StreamRecorder::~StreamRecorder() { stop(); }

void StreamRecorder::setOptions(const Options &options) { options_ = options; }

void StreamRecorder::setKeyframeRequest(std::function<void()> request) { keyframeRequest_ = std::move(request); }

void StreamRecorder::streamStarted(VideoCodec codec)
{
	std::lock_guard<std::mutex> lock(formatMutex_);
	codec_ = codec;
	header_.clear();
	audio_ = AudioFormat();
	streamLive_.store(true);
}

void StreamRecorder::streamStopped()
{
	std::lock_guard<std::mutex> lock(formatMutex_);
	streamLive_.store(false);
	header_.clear();
	audio_ = AudioFormat();
}

void StreamRecorder::sinkFailed() noexcept
{
	accepting_.store(false);
	sinkFailed_.store(true);
}

void StreamRecorder::videoSample(const uint8_t *data, size_t size, int32_t framesLost)
{
	videoSampleAt(data, size, framesLost, nowUs());
}

void StreamRecorder::videoSampleAt(const uint8_t *data, size_t size, int32_t framesLost, int64_t timeUs)
{
	if(!data || size == 0)
		return;
	// This runs on chiaki's video thread, which has nothing to catch an
	// exception with: one that got out would end the whole application.
	// Copying the sample is the only thing here that can fail (out of
	// memory); the sample is dropped and the recording stops instead.
	try
	{
		{
			std::lock_guard<std::mutex> lock(formatMutex_);
			if(startsWithParameterSet(codec_, data, size)
				&& !inspectAnnexB(codec_, data, size).hasPicture)
				header_.assign(data, data + size);
		}
		if(!accepting_.load())
			return;
		Item item;
		item.kind = Item::Kind::Video;
		item.data.assign(data, data + size);
		item.timeUs = timeUs;
		item.framesLost = framesLost;
		queue_.tryPush(std::move(item));
	}
	catch(...)
	{
		sinkFailed();
	}
}

void StreamRecorder::audioHeader(unsigned int channels, unsigned int rate, unsigned int frameSamples)
{
	std::lock_guard<std::mutex> lock(formatMutex_);
	audio_.channels = channels;
	audio_.rate = rate;
	audio_.frameSamples = frameSamples;
}

void StreamRecorder::audioPacket(const uint8_t *data, size_t size) { audioPacketAt(data, size, nowUs()); }

void StreamRecorder::audioPacketAt(const uint8_t *data, size_t size, int64_t timeUs)
{
	// An empty packet is chiaki asking the decoder to fill a gap: nothing to keep.
	if(!data || size == 0 || !accepting_.load())
		return;
	// On chiaki's audio thread: as in videoSampleAt, nothing may escape.
	try
	{
		Item item;
		item.kind = Item::Kind::Audio;
		item.data.assign(data, data + size);
		item.timeUs = timeUs;
		queue_.tryPush(std::move(item));
	}
	catch(...)
	{
		sinkFailed();
	}
}

bool StreamRecorder::start(const std::string &path, std::string *error)
{
	if(started_.load())
	{
		if(error)
			*error = "already recording";
		return false;
	}
	// Without a session the codec and headers kept are those of one that has
	// ended (or of none): the console's next stream may well be another.
	if(!streamLive_.load())
	{
		if(error)
			*error = "no stream";
		return false;
	}
	const int64_t space = freeSpace(path);
	if(space >= 0 && static_cast<uint64_t>(space) < options_.minFreeBytes)
	{
		if(error)
			*error = "low disk space";
		return false;
	}

	VideoCodec codec;
	std::vector<uint8_t> header;
	AudioFormat audio;
	{
		std::lock_guard<std::mutex> lock(formatMutex_);
		codec = codec_;
		header = header_;
		audio = audio_;
	}
	{
		std::lock_guard<std::mutex> lock(summaryMutex_);
		summary_ = Summary();
	}
	selfStopped_.store(false);
	sinkFailed_.store(false);
	fileOpen_.store(false);
	elapsedMs_.store(0);
	bytesWritten_.store(0);
	queue_.reopen(options_.maxQueueItems, options_.maxQueueBytes);
	started_.store(true);
	accepting_.store(true);
	writer_ = std::thread(&StreamRecorder::writerLoop, this, path, codec, std::move(header), audio);
	return true;
}

StreamRecorder::Summary StreamRecorder::stop()
{
	if(!started_.load())
		return Summary();
	accepting_.store(false);
	queue_.close();
	if(writer_.joinable())
		writer_.join();
	started_.store(false);
	std::lock_guard<std::mutex> lock(summaryMutex_);
	if(summary_.reason == StopReason::None)
		summary_.reason = StopReason::Requested;
	return summary_;
}

void StreamRecorder::writerLoop(std::string path, VideoCodec codec, std::vector<uint8_t> header, AudioFormat audio)
{
	MkvFile file;
	bool open = false;
	int part = 1;
	// Until a keyframe, nothing can be written: a picture that refers to
	// frames before it would come out as grey blocks.
	bool waitingForKeyframe = true;
	// Each file's clock starts at its first keyframe; the elapsed time
	// shown counts from the first file's.
	int64_t startUs = 0;
	int64_t firstStartUs = -1;
	// The sound's clock: counted in samples from its first packet, and put
	// back on the arrival time when the two drift apart (packets the
	// network lost).
	int64_t audioBaseMs = -1;
	uint64_t audioSamples = 0;
	uint64_t seenDrops = 0;
	int64_t lastKeyframeRequestUs = 0;
	int64_t lastDiskCheckUs = nowUs();
	Summary local;
	std::string error;
	StopReason failure = StopReason::None;

	auto requestKeyframe = [&]() {
		lastKeyframeRequestUs = nowUs();
		if(keyframeRequest_)
			keyframeRequest_();
	};
	auto closePart = [&]() {
		if(!open)
			return;
		std::string closeError;
		if(!file.close(&closeError))
			logWarning("Recording: the end of " + partPath(path, part) + " could not be written: " + closeError);
		open = false;
		fileOpen_.store(false);
		++part;
	};
	auto fail = [&](StopReason reason, const std::string &message) {
		failure = reason;
		error = message;
		accepting_.store(false);
		queue_.close();
	};
	// The same from a catch: copying the message may itself run out of
	// memory, and then the reason alone has to do.
	auto failAfterException = [&](const char *message) noexcept {
		failure = StopReason::InternalError;
		accepting_.store(false);
		try
		{
			error = message;
			queue_.close();
		}
		catch(...)
		{
		}
	};

	// Nothing may leave this thread as an exception: std::thread would end
	// the application. Whatever is thrown (out of memory, mostly; or the
	// keyframe request) stops the recording, and the file is closed below
	// like after any other failure.
	try
	{
		requestKeyframe();
		while(failure == StopReason::None)
		{
			std::optional<Item> next = queue_.pop(std::chrono::milliseconds(200));
			const int64_t now = nowUs();

			if(open && now - lastDiskCheckUs >= int64_t(options_.diskCheckMs) * 1000)
			{
				lastDiskCheckUs = now;
				bytesWritten_.store(static_cast<uint64_t>(file.bytes()));
				const int64_t space = freeSpace(path);
				if(space >= 0 && static_cast<uint64_t>(space) < options_.minFreeBytes)
				{
					fail(StopReason::LowDisk, "low disk space");
					break;
				}
			}
			if(waitingForKeyframe && now - lastKeyframeRequestUs >= int64_t(options_.keyframeRetryMs) * 1000)
				requestKeyframe();

			if(!next)
			{
				if(queue_.closed())
					break;
				continue;
			}
			Item &item = *next;

			// Room ran out in the queue: what follows refers to pictures that
			// never reached the file. Wait for the next keyframe.
			const uint64_t drops = queue_.dropped();
			if(drops > seenDrops)
			{
				logWarning("Recording: the disk did not keep up; " + std::to_string(drops - seenDrops)
					+ " samples dropped. Resuming at the next keyframe.");
				seenDrops = drops;
				if(!waitingForKeyframe)
				{
					waitingForKeyframe = true;
					requestKeyframe();
				}
			}

			if(item.kind == Item::Kind::Audio)
			{
				if(!open || waitingForKeyframe || !file.hasAudio() || item.timeUs < startUs)
					continue;
				const int64_t arrivalMs = (item.timeUs - startUs) / 1000;
				int64_t ms = audioBaseMs < 0 ? arrivalMs
					: audioBaseMs + static_cast<int64_t>(audioSamples * 1000 / audio.rate);
				if(audioBaseMs < 0 || ms - arrivalMs > 200 || arrivalMs - ms > 200)
				{
					audioBaseMs = arrivalMs;
					audioSamples = 0;
					ms = arrivalMs;
				}
				audioSamples += audio.frameSamples;
				if(!file.writeAudio(item.data, ms, &error))
				{
					fail(StopReason::WriteError, error);
					break;
				}
				++local.audioPackets;
				continue;
			}

			const AnnexBInfo info = inspectAnnexB(codec, item.data.data(), item.data.size());
			if(info.hasParameterSets)
			{
				std::vector<uint8_t> sets = info.hasPicture
					? parameterSetsOf(codec, item.data.data(), item.data.size()) : item.data;
				if(sets != header)
				{
					header = std::move(sets);
					// Another picture size (or profile): Matroska cannot change a
					// track's headers, so the file ends here and another starts
					// at the next keyframe.
					if(open)
					{
						logInfo("Recording: the stream's format changed; continuing in a new file.");
						closePart();
						waitingForKeyframe = true;
						if(!info.startsDecoding)
							requestKeyframe();
					}
				}
				if(!info.hasPicture)
					continue;
			}
			if(open && !waitingForKeyframe)
				local.framesLost += static_cast<uint64_t>(item.framesLost > 0 ? item.framesLost : 0);

			if(waitingForKeyframe)
			{
				if(!info.startsDecoding || header.empty())
					continue;
				if(!open)
				{
					const int64_t space = freeSpace(path);
					if(space >= 0 && static_cast<uint64_t>(space) < options_.minFreeBytes)
					{
						fail(StopReason::LowDisk, "low disk space");
						break;
					}
					const std::string target = partPath(path, part);
					{
						// The sound's format may have come after the recording started.
						std::lock_guard<std::mutex> lock(formatMutex_);
						if(audio_.valid())
							audio = audio_;
					}
					if(!file.open(target, codec, header, item.data, audio, &error))
					{
						file.close();
						fail(StopReason::WriteError, error);
						break;
					}
					open = true;
					fileOpen_.store(true);
					local.files.push_back(target);
					startUs = item.timeUs;
					if(firstStartUs < 0)
						firstStartUs = item.timeUs;
					audioBaseMs = -1;
					logInfo("Recording to " + target);
				}
				waitingForKeyframe = false;
			}

			const int64_t ms = (item.timeUs - startUs) / 1000;
			if(!file.writeVideo(item.data, ms, info.startsDecoding, &error))
			{
				fail(StopReason::WriteError, error);
				break;
			}
			++local.videoFrames;
			local.durationMs = (item.timeUs - firstStartUs) / 1000;
			elapsedMs_.store(local.durationMs);
		}
	}
	catch(const std::exception &e)
	{
		failAfterException(e.what());
	}
	catch(...)
	{
		failAfterException("unknown error");
	}

	if(open)
	{
		bytesWritten_.store(static_cast<uint64_t>(file.bytes()));
		std::string closeError;
		if(!file.close(&closeError) && failure == StopReason::None)
		{
			failure = StopReason::WriteError;
			error = closeError;
		}
		fileOpen_.store(false);
	}
	// The summary is put together and the log written in the same way: out
	// of memory here loses the counts, not the application.
	try
	{
		local.dropped = queue_.dropped();
		local.reason = failure;
		local.error = error;
		if(failure == StopReason::InternalError)
			logWarning("Recording stopped: " + error);
		if(local.dropped > 0)
			logWarning("Recording: " + std::to_string(local.dropped) + " samples dropped because the disk was too slow.");
		if(local.framesLost > 0)
			logInfo("Recording: the network lost " + std::to_string(local.framesLost) + " frames while recording.");
		std::lock_guard<std::mutex> lock(summaryMutex_);
		summary_ = std::move(local);
	}
	catch(...)
	{
		std::lock_guard<std::mutex> lock(summaryMutex_);
		summary_.reason = failure == StopReason::None ? StopReason::InternalError : failure;
	}
	if(failure != StopReason::None)
		selfStopped_.store(true);
}

} // namespace orbislink
