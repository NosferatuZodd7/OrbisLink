// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A Remote Play session's picture and sound without a console. chiaki's
// session is prepared as always but never started: the linker gives us
// chiaki_session_start, _stop and _join (--wrap, see CMakeLists.txt), and the
// test hands the samples to the callbacks StreamSession registered, as chiaki
// does once a frame is whole. From there on it is the app's own path:
// StreamSession, chiaki's FFmpeg and Opus decoders on the processor, and the
// frames and PCM that come out (and VideoBridge, when built with Qt).
//
// Not covered: the network, the handshake, the decryption and the joining of
// packets into frames (all chiaki's), decoding on the graphics card, and what
// a real console's encoder makes. The pictures are drawn and encoded here.
#include "test_support.h"

#include "orbislink/stream/session.h"

#include <chiaki/session.h>

#include <opus/opus.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
}

#ifdef ORBISLINK_TEST_VIDEO_BRIDGE
#	include "orbislink/qt/video_bridge.h"
#	include <QGuiApplication>
#	include <QVideoSink>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <random>
#include <thread>

using namespace orbislink;

namespace {

ChiakiSession *console = nullptr; // the session the app started last
std::thread network;              // chiaki's thread, when a test has one
std::atomic<bool> stopping { false };
ChiakiCodec codec = CHIAKI_CODEC_H264;

} // namespace

extern "C" {
void __real_chiaki_connect_video_profile_preset(
	ChiakiConnectVideoProfile *profile, ChiakiVideoResolutionPreset resolution, ChiakiVideoFPSPreset fps);

// The app only asks for H.264 today; the H.265 test asks for the other.
void __wrap_chiaki_connect_video_profile_preset(
	ChiakiConnectVideoProfile *profile, ChiakiVideoResolutionPreset resolution, ChiakiVideoFPSPreset fps)
{
	__real_chiaki_connect_video_profile_preset(profile, resolution, fps);
	profile->codec = codec;
}

ChiakiErrorCode __wrap_chiaki_session_start(ChiakiSession *session)
{
	console = session;
	stopping.store(false);
	ChiakiEvent event {};
	event.type = CHIAKI_EVENT_CONNECTED;
	session->event_cb(&event, session->event_cb_user);
	return CHIAKI_ERR_SUCCESS;
}

ChiakiErrorCode __wrap_chiaki_session_stop(ChiakiSession *)
{
	stopping.store(true);
	return CHIAKI_ERR_SUCCESS;
}

ChiakiErrorCode __wrap_chiaki_session_join(ChiakiSession *session)
{
	if(network.joinable())
		network.join();
	ChiakiEvent event {};
	event.type = CHIAKI_EVENT_QUIT;
	event.quit.reason = CHIAKI_QUIT_REASON_STOPPED;
	session->event_cb(&event, session->event_cb_user);
	return CHIAKI_ERR_SUCCESS;
}
}

namespace {

using Bytes = std::vector<uint8_t>;

// ── The picture: four colours, across the middle a black band where a white
// square moves 16 pixels to the right with each frame, and at the bottom a
// strip that is new in every frame, so that no sample is nearly empty.

constexpr int kSide = 32;
constexpr int kMove = 16;
constexpr int kPalette[4][3] = { { 80, 90, 200 }, { 140, 60, 70 }, { 60, 200, 110 }, { 180, 128, 128 } };

bool inMiddle(int y, int height) { return y >= height / 2 - 24 && y < height / 2 + 24; }

void draw(AVFrame *frame, int index)
{
	for(int plane = 0; plane < 3; ++plane)
	{
		const int scale = plane == 0 ? 1 : 2;
		for(int y = 0; y < frame->height / scale; ++y)
		{
			uint8_t *line = frame->data[plane] + static_cast<ptrdiff_t>(y) * frame->linesize[plane];
			for(int x = 0; x < frame->width / scale; ++x)
			{
				const int at = x * scale - index * kMove;
				const int quarter = (y * scale < frame->height / 2 ? 0 : 2) + (x * scale < frame->width / 2 ? 0 : 1);
				if(plane == 0 && y >= frame->height * 15 / 16)
					line[x] = static_cast<uint8_t>((x / 8 * 37 + y / 8 * 91) * (index + 3));
				else if(!inMiddle(y * scale, frame->height))
					line[x] = static_cast<uint8_t>(kPalette[quarter][plane]);
				else
					line[x] = plane != 0 ? 128 : at >= 0 && at < kSide ? 235 : 16;
			}
		}
	}
}

// Which frame this is, from where its square is; -1 when a colour or the
// square is not as drawn.
int indexOf(const uint8_t *const planes[3], const int lineSizes[3], int width, int height)
{
	for(int quarter = 0; quarter < 4; ++quarter)
	{
		const int x = width * (quarter % 2 ? 3 : 1) / 4;
		const int y = height * (quarter / 2 ? 7 : 1) / 8;
		for(int plane = 0; plane < 3; ++plane)
		{
			const int scale = plane == 0 ? 1 : 2;
			if(std::abs(planes[plane][y / scale * lineSizes[plane] + x / scale] - kPalette[quarter][plane]) > 4)
				return -1;
		}
	}
	const uint8_t *line = planes[0] + static_cast<ptrdiff_t>(height / 2) * lineSizes[0];
	const uint8_t *first = std::find_if(line, line + width, [](uint8_t light) { return light > 125; });
	const uint8_t *last = std::find_if(first, line + width, [](uint8_t light) { return light <= 125; });
	const int at = static_cast<int>(first - line);
	const int index = (at + kMove / 2) / kMove;
	return std::abs(last - first - kSide) <= 2 && std::abs(at - index * kMove) <= 2 ? index : -1;
}

struct Stream
{
	Bytes header;              // SPS and PPS (and VPS): a sample of their own
	std::vector<Bytes> frames; // one sample each
};

const char *encoderName(ChiakiCodec wanted) { return chiaki_codec_is_h265(wanted) ? "libx265" : "libx264"; }

// `count` frames from index 0; those in `keyframes` need none before them.
Stream encode(ChiakiCodec wanted, int width, int height, int count, const std::vector<int> &keyframes = { 0 })
{
	av_log_set_level(AV_LOG_QUIET);
	const AVCodec *encoder = avcodec_find_encoder_by_name(encoderName(wanted));
	CHECK(encoder != nullptr);
	AVCodecContext *context = avcodec_alloc_context3(encoder);
	context->width = width;
	context->height = height;
	context->pix_fmt = AV_PIX_FMT_YUV420P;
	context->time_base = { 1, 60 };
	context->framerate = { 60, 1 };
	context->gop_size = 1000;
	context->max_b_frames = 0;
	context->thread_count = 1;
	context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	av_opt_set(context->priv_data, "preset", "superfast", 0);
	av_opt_set(context->priv_data, "tune", "zerolatency", 0);
	av_opt_set(context->priv_data, "crf", "18", 0);
	av_opt_set(context->priv_data, "forced-idr", "1", 0);
	av_opt_set(context->priv_data, "x265-params", "log-level=error:pools=none:frame-threads=1", 0);
	CHECK_EQ(avcodec_open2(context, encoder, nullptr), 0);

	Stream stream;
	stream.header.assign(context->extradata, context->extradata + context->extradata_size);
	AVPacket *packet = av_packet_alloc();
	for(int index = 0; index <= count; ++index)
	{
		AVFrame *frame = av_frame_alloc();
		if(index < count)
		{
			frame->format = context->pix_fmt;
			frame->width = width;
			frame->height = height;
			CHECK_EQ(av_frame_get_buffer(frame, 0), 0);
			draw(frame, index);
			frame->pts = index;
			frame->pict_type = std::count(keyframes.begin(), keyframes.end(), index) ? AV_PICTURE_TYPE_I
																					  : AV_PICTURE_TYPE_NONE;
		}
		CHECK_EQ(avcodec_send_frame(context, index < count ? frame : nullptr), 0);
		av_frame_free(&frame);
		while(avcodec_receive_packet(context, packet) == 0)
		{
			stream.frames.emplace_back(packet->data, packet->data + packet->size);
			av_packet_unref(packet);
		}
	}
	av_packet_free(&packet);
	avcodec_free_context(&context);
	CHECK_EQ(stream.frames.size(), static_cast<size_t>(count));
	return stream;
}

// One sample to the callback chiaki was given, with the padding it promises.
bool deliver(Bytes sample, int32_t framesLost = 0)
{
	const size_t size = sample.size();
	sample.resize(size + CHIAKI_VIDEO_BUFFER_PADDING_SIZE);
	return console->video_sample_cb(sample.data(), size, framesLost, false, console->video_sample_cb_user);
}

struct Recording : EncodedMediaSink
{
	int samples = 0;
	int lost = 0;
	int packets = 0;
	VideoCodec kind = VideoCodec::H264;
	void streamStarted(VideoCodec started) override { kind = started; }
	void videoSample(const uint8_t *, size_t, int32_t framesLost) override
	{
		++samples;
		lost += framesLost;
	}
	void audioHeader(unsigned int, unsigned int, unsigned int) override {}
	void audioPacket(const uint8_t *, size_t) override { ++packets; }
};

struct Picture
{
	int width;
	int height;
	int index;
	bool operator==(const Picture &other) const
	{
		return width == other.width && height == other.height && index == other.index;
	}
};

struct Player
{
	StreamSession session;
	std::shared_ptr<Recording> recording = std::make_shared<Recording>();
	std::vector<Picture> pictures;
	std::vector<int16_t> sound;
	unsigned int channels = 0;
	unsigned int rate = 0;
	SessionState state = SessionState::Idle;

	explicit Player(ChiakiCodec wanted = CHIAKI_CODEC_H264)
	{
		codec = wanted;
		session.setEncodedSink(recording);
		session.setStateCallback([this](SessionState now, const std::string &) { state = now; });
		session.setAudioCallbacks(
			[this](unsigned int givenChannels, unsigned int givenRate) {
				channels = givenChannels;
				rate = givenRate;
			},
			[this](const int16_t *pcm, size_t samples) { sound.insert(sound.end(), pcm, pcm + samples * channels); });
		session.setFrameCallback([this](AVFrame *frame) {
			const bool readable = frame->format == AV_PIX_FMT_YUV420P;
			pictures.push_back({ frame->width, frame->height,
				readable ? indexOf(frame->data, frame->linesize, frame->width, frame->height) : -1 });
		});
		start();
	}
	~Player() { session.stop(); }

	void start()
	{
		StreamSession::Config config;
		config.address = "127.0.0.1";
		config.settings.resolution = 360;
		config.settings.hardwareDecoder = false;
		config.credentials.valid = true;
		config.credentials.registKey = "00000000";
		config.credentials.rpKeyHex = std::string(32, '0');
		config.credentials.target = CHIAKI_TARGET_PS4_10;
		CHECK(session.start(config));
		CHECK(state == SessionState::Connected);
		CHECK(!session.usingHardwareDecoder());
	}
	// The header and frames [from, to) of a stream, each with its picture.
	void play(const Stream &stream, size_t from, size_t to)
	{
		if(from == 0)
			deliver(stream.header); // no picture in it: chiaki asks for no answer
		for(size_t i = from; i < to; ++i)
			CHECK(deliver(stream.frames[i]));
	}
};

std::vector<Picture> expected(int width, int height, int from, int to)
{
	std::vector<Picture> all;
	for(int index = from; index < to; ++index)
		all.push_back({ width, height, index });
	return all;
}

std::vector<Picture> newest(const std::vector<Picture> &pictures, size_t count)
{
	return { pictures.end() - static_cast<ptrdiff_t>(std::min(count, pictures.size())), pictures.end() };
}

void playsWhole(ChiakiCodec wanted)
{
	const Stream stream = encode(wanted, 640, 360, 30);
	Player player(wanted);
	player.play(stream, 0, 30);
	CHECK(player.pictures == expected(640, 360, 0, 30));
	CHECK_EQ(player.recording->samples, 31);
	CHECK((player.recording->kind == EncodedMediaSink::VideoCodec::H265) == chiaki_codec_is_h265(wanted));
	player.session.stop();
	CHECK(player.state == SessionState::Stopped);
}

} // namespace

ORBISLINK_TEST(h264_pictures_come_out_whole_and_in_order)
{
	playsWhole(CHIAKI_CODEC_H264);
}

ORBISLINK_TEST(h265_pictures_come_out_whole_and_in_order)
{
	if(!avcodec_find_encoder_by_name(encoderName(CHIAKI_CODEC_H265)))
	{
		std::cout << "       (this FFmpeg cannot encode H.265: not checked)" << std::endl;
		return;
	}
	playsWhole(CHIAKI_CODEC_H265);
}

ORBISLINK_TEST(a_lost_frame_is_over_at_the_next_keyframe)
{
	const Stream stream = encode(CHIAKI_CODEC_H264, 640, 360, 30, { 0, 20 });
	Player player;
	player.play(stream, 0, 8);
	CHECK(player.pictures == expected(640, 360, 0, 8));
	deliver(stream.frames[9], 1); // 8 never came
	for(size_t i = 10; i < 20; ++i)
		deliver(stream.frames[i]);
	CHECK(player.pictures.size() <= 19);
	player.play(stream, 20, 30);
	CHECK(newest(player.pictures, 10) == expected(640, 360, 20, 30));
	CHECK_EQ(player.recording->lost, 1);
}

// Whole frames that never came, many in a row: chiaki tells of none of them, or of fewer than none where the index starts over.
ORBISLINK_TEST(frames_lost_whole_are_counted_past_the_end_of_their_index)
{
	const Stream stream = encode(CHIAKI_CODEC_H264, 640, 360, 4, { 0, 1, 2, 3 });
	Player player;
	static ChiakiVideoReceiver receiver; // made up: only what says which frames came
	receiver.frame_index_prev = receiver.profile_cur = -1;
	console->stream_connection.video_receiver = &receiver;
	deliver(stream.header);
	deliver(stream.frames[0]);
	CHECK_EQ(player.recording->lost, 0);
	receiver.profile_cur = 0;
	const auto came = [&](ChiakiSeqNum16 before, int32_t now, size_t frame, int32_t told) {
		receiver.frame_index_prev = receiver.frame_index_prev_complete = before;
		receiver.frame_index_cur = now;
		player.recording->lost = 0;
		deliver(stream.frames[frame], told);
		return player.recording->lost;
	};
	CHECK_EQ(came(100, 101, 1, 0), 0);
	CHECK_EQ(came(100, 118, 2, 0), 17);
	CHECK_EQ(came(65530, 12, 3, 12 - 65531 + 1), 17);
	console->stream_connection.video_receiver = nullptr;
}

ORBISLINK_TEST(broken_samples_are_refused_and_over_at_the_next_keyframe)
{
	const Stream stream = encode(CHIAKI_CODEC_H264, 640, 360, 30, { 0, 20 });
	Player player;
	player.play(stream, 0, 8);
	std::mt19937 random(1);
	Bytes noise(3000);
	for(uint8_t &byte : noise)
		byte = static_cast<uint8_t>(random());
	// Refused: this is what makes chiaki ask the console for a keyframe.
	CHECK(!deliver(noise));
	CHECK(!deliver(Bytes()));
	CHECK(player.pictures == expected(640, 360, 0, 8));
	for(size_t i = 8; i < 20; ++i)
	{
		Bytes sample = stream.frames[i];
		if(i % 2)
			sample.resize(sample.size() / 2);
		for(size_t at = 8 + random() % 16; at < sample.size(); at += 1 + random() % 32)
			sample[at] ^= static_cast<uint8_t>(random());
		deliver(sample);
	}
	player.play(stream, 20, 30);
	CHECK(newest(player.pictures, 10) == expected(640, 360, 20, 30));
	CHECK(player.state == SessionState::Connected);
}

ORBISLINK_TEST(the_picture_follows_a_change_of_size)
{
	const Stream small = encode(CHIAKI_CODEC_H264, 640, 360, 10);
	const Stream large = encode(CHIAKI_CODEC_H264, 1280, 720, 10);
	Player player;
	std::vector<Picture> all;
	for(const Stream *stream : { &small, &large, &small })
	{
		player.play(*stream, 0, 10);
		const bool big = stream == &large;
		const std::vector<Picture> these = expected(big ? 1280 : 640, big ? 720 : 360, 0, 10);
		all.insert(all.end(), these.begin(), these.end());
	}
	CHECK(player.pictures == all);
}

ORBISLINK_TEST(another_codec_shows_nothing_and_ends_with_it)
{
	if(!avcodec_find_encoder_by_name(encoderName(CHIAKI_CODEC_H265)))
	{
		std::cout << "       (this FFmpeg cannot encode H.265: not checked)" << std::endl;
		return;
	}
	// The codec is agreed before the stream starts. A console that sent
	// another must not bring wrong pictures, nor the app down.
	const Stream agreed = encode(CHIAKI_CODEC_H264, 640, 360, 10);
	const Stream other = encode(CHIAKI_CODEC_H265, 640, 360, 10);
	Player player;
	player.play(agreed, 0, 10);
	deliver(other.header);
	for(const Bytes &frame : other.frames)
		deliver(frame);
	CHECK(player.pictures == expected(640, 360, 0, 10));
	player.play(agreed, 0, 10);
	CHECK_EQ(player.pictures.size(), size_t(20));
	CHECK(newest(player.pictures, 10) == expected(640, 360, 0, 10));
}

ORBISLINK_TEST(stopping_in_the_middle_and_starting_again)
{
	const Stream stream = encode(CHIAKI_CODEC_H264, 640, 360, 30);
	Player player;
	std::atomic<int> seen { 0 };
	player.session.setFrameCallback([&](AVFrame *) { seen.fetch_add(1); });
	for(int round = 0; round < 5; ++round)
	{
		if(round > 0)
			player.start();
		seen.store(0);
		network = std::thread([&]() {
			while(!stopping.load())
			{
				deliver(stream.header);
				for(size_t i = 0; i < stream.frames.size() && !stopping.load(); ++i)
					deliver(stream.frames[i]);
			}
		});
		const auto started = std::chrono::steady_clock::now();
		while(seen.load() < 7 + round && std::chrono::steady_clock::now() - started < std::chrono::seconds(20))
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		player.session.stop();
		const int whenStopped = seen.load();
		CHECK(whenStopped >= 7 + round);
		CHECK(player.state == SessionState::Stopped);
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		CHECK_EQ(seen.load(), whenStopped);
	}
}

ORBISLINK_TEST(sound_comes_out_beside_the_picture)
{
	constexpr int kRate = 48000;
	constexpr int kFrame = 480; // 10 ms, as the console sends it
	constexpr int kSounds = 60;
	constexpr double kPitch = 1000;
	int error = 0;
	OpusEncoder *encoder = opus_encoder_create(kRate, 2, OPUS_APPLICATION_AUDIO, &error);
	CHECK_EQ(error, OPUS_OK);
	const Stream stream = encode(CHIAKI_CODEC_H264, 640, 360, 30);

	Player player;
	ChiakiAudioHeader header;
	chiaki_audio_header_set(&header, 2, 16, kRate, kFrame);
	console->audio_sink.header_cb(&header, console->audio_sink.user);
	for(int n = 0; n < kSounds; ++n)
	{
		int16_t pcm[kFrame * 2];
		for(int i = 0; i < kFrame; ++i)
			pcm[2 * i] = pcm[2 * i + 1] = static_cast<int16_t>(
				8000 * std::sin(2 * std::acos(-1.0) * kPitch * (n * kFrame + i) / kRate));
		Bytes packet(4000);
		const opus_int32 size = opus_encode(encoder, pcm, kFrame, packet.data(), static_cast<opus_int32>(packet.size()));
		CHECK(size > 0);
		console->audio_sink.frame_cb(packet.data(), static_cast<size_t>(size), console->audio_sink.user);
		if(n == kSounds / 2) // a broken one is left out
		{
			Bytes broken(3, 0xff);
			console->audio_sink.frame_cb(broken.data(), broken.size(), console->audio_sink.user);
		}
		if(n % 2 == 0)
			player.play(stream, static_cast<size_t>(n / 2), static_cast<size_t>(n / 2 + 1));
	}
	opus_encoder_destroy(encoder);

	CHECK(player.pictures == expected(640, 360, 0, 30));
	CHECK_EQ(player.channels, 2u);
	CHECK_EQ(player.rate, static_cast<unsigned int>(kRate));
	CHECK_EQ(player.sound.size(), static_cast<size_t>(kSounds * kFrame * 2));
	CHECK_EQ(player.recording->packets, kSounds + 1);
	// The same tone, as loud: how often it crosses zero, and its peak (the
	// first 100 ms are the codec's to settle).
	int turns = 0;
	int peak = 0;
	const size_t from = kRate / 10 * 2;
	for(size_t i = from; i < player.sound.size(); i += 2)
	{
		turns += (player.sound[i] >= 0) != (player.sound[i - 2] >= 0) ? 1 : 0;
		peak = std::max(peak, std::abs(int(player.sound[i])));
	}
	CHECK(std::abs(turns - 1000) <= 10); // half a second
	CHECK(peak > 6000 && peak < 10000);
}

#ifdef ORBISLINK_TEST_VIDEO_BRIDGE
ORBISLINK_TEST(the_window_gets_the_same_pictures)
{
	int count = 1;
	char name[] = "test_stream_video";
	char *arguments[] = { name, nullptr };
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QGuiApplication app(count, arguments);
	QVideoSink sink;
	std::vector<Picture> shown;
	QObject::connect(&sink, &QVideoSink::videoFrameChanged, [&](const QVideoFrame &given) {
		QVideoFrame frame = given;
		if(!frame.map(QVideoFrame::ReadOnly))
			return;
		const uint8_t *planes[3] = { frame.bits(0), frame.bits(1), frame.bits(2) };
		const int lineSizes[3] = { frame.bytesPerLine(0), frame.bytesPerLine(1), frame.bytesPerLine(2) };
		shown.push_back({ frame.width(), frame.height(), indexOf(planes, lineSizes, frame.width(), frame.height()) });
		frame.unmap();
	});
	VideoBridge bridge;
	bridge.setVideoSink(&sink);

	// 960 wide: the decoder pads its lines (640 needs none), so copying them must follow its line size.
	const Stream stream = encode(CHIAKI_CODEC_H264, 960, 540, 30);
	Player player;
	player.session.setFrameCallback([&](AVFrame *frame) { bridge.presentFrame(frame); });
	network = std::thread([&]() { // as chiaki: not the window's thread
		deliver(stream.header);
		for(const Bytes &frame : stream.frames)
			deliver(frame);
	});
	network.join();
	QCoreApplication::processEvents();
	CHECK(shown == expected(960, 540, 0, 30));
	CHECK_EQ(bridge.framesDelivered(), qint64(30));
}
#endif

TEST_MAIN()
