// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/stream/session.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/stream/chiaki_log_bridge.h"
#include "orbislink/stream/credentials.h"
#include "orbislink/stream/stream_trace.h"

#include <chiaki/controller.h>
#include <chiaki/ffmpegdecoder.h>
#include <chiaki/opusdecoder.h>
#include <chiaki/opusencoder.h>
#include <chiaki/session.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

namespace orbislink {

const char *sessionStateName(SessionState state)
{
	switch(state)
	{
		case SessionState::Idle: return "idle";
		case SessionState::Connecting: return "connecting";
		case SessionState::Connected: return "connected";
		case SessionState::Stopped: return "stopped";
		case SessionState::Failed: return "failed";
	}
	return "unknown";
}

struct StreamSession::Impl
{
	std::mutex mutex;
	std::mutex stopMutex;
	ChiakiSession session {};
	ChiakiFfmpegDecoder decoder {};
	// Set by start() and cleared by stop(), but read on other threads too
	// (the recorder's writer asks for keyframes): atomic.
	std::atomic<bool> sessionStarted { false };
	bool decoderReady = false;
	bool usingHardware = false;

	std::atomic<bool> active { false };
	std::atomic<bool> failedInUse { false };
	std::atomic<bool> refusedForGood { false };
	std::atomic<int> state { static_cast<int>(SessionState::Idle) };
	std::atomic<uint64_t> frames { 0 };
	std::atomic<uint64_t> samples { 0 };
	ChiakiControllerState controller {};

	ChiakiOpusDecoder audioDecoder {};
	bool audioReady = false;

	// Microphone. encoderReady tells "prepared" apart from "sending": the
	// encoder is set up with the session, but nothing is sent until
	// startMicrophone().
	ChiakiOpusEncoder audioEncoder {};
	bool encoderReady = false;
	std::mutex micMutex;
	std::atomic<bool> micActive { false };
	std::atomic<bool> micMuted { false };
	AudioSettingsCallback onAudioSettings;
	AudioCallback onAudio;
	RumbleCallback onRumble;
	DisplayCallback onDisplay;
	TriggerEffectsCallback onTriggerEffects;

	// DualSense (a PS5 told the controller is one). The intensities are the
	// console's own settings; they only arrive when they change, and start
	// at "strong" (chiaki's stream_connection_init).
	std::atomic<bool> dualSense { false };
	bool wantTriggers = false;
	bool wantHaptics = false;
	std::mutex dualSenseMutex;
	dualsense::Intensity triggerIntensity = dualsense::Intensity::Strong;
	dualsense::TriggerEffects lastTriggers;
	dualsense::HapticsRumble haptics;
	bool hapticsSizeWarned = false;

	FrameCallback onFrame;
	StateCallback onState;
	// The recording's tap on the stream, and the Opus decoder's own sink it
	// sits in front of.
	std::mutex sinkMutex;
	std::shared_ptr<EncodedMediaSink> encodedSink;
	ChiakiAudioSink opusSink {};

	std::shared_ptr<EncodedMediaSink> sink()
	{
		std::lock_guard<std::mutex> lock(sinkMutex);
		return encodedSink;
	}
	LoginPinCallback onLoginPin;
	std::string host;

	void publish(SessionState newState, const std::string &detail)
	{
		state.store(static_cast<int>(newState));
		StateCallback callback;
		{
			std::lock_guard<std::mutex> lock(mutex);
			callback = onState;
		}
		if(callback)
			callback(newState, detail);
	}
};

namespace {

// Refusals chiaki does not tell from silence: both are SESSION_REQUEST_UNKNOWN.
std::string requestFailedText(const ConsoleReply &reply)
{
	if(!reply.answered && reply.reached)
		return QT_TRANSLATE_NOOP("Messages", "The console accepted the connection, but did not give a "
			"complete answer. Try again.");
	if(!reply.answered)
		return QT_TRANSLATE_NOOP("Messages", "The console did not answer. Check that it is on and not in "
			"rest mode, and that it is on the same network as this PC.");
	switch(reply.reason)
	{
		case CHIAKI_RP_APPLICATION_REASON_REGIST_FAILED:
			return QT_TRANSLATE_NOOP("Messages", "The console does not accept this PC's registration. "
				"Register the PC again.") + reply.code();
		case CHIAKI_RP_APPLICATION_REASON_INVALID_PSN_ID:
			return QT_TRANSLATE_NOOP("Messages", "The console did not recognise the PSN account this PC is "
				"registered with. Register the PC again.") + reply.code();
		default:
			return QT_TRANSLATE_NOOP("Messages", "The console answered, but did not start the session.")
				+ reply.code();
	}
}

// Refused for something that waiting does not change.
bool refusedForGood(ChiakiQuitReason reason, const ConsoleReply &reply)
{
	return reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH
		|| (reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN
			&& (reply.reason == CHIAKI_RP_APPLICATION_REASON_REGIST_FAILED
				|| reply.reason == CHIAKI_RP_APPLICATION_REASON_INVALID_PSN_ID));
}

const char *quitReasonText(ChiakiQuitReason reason)
{
	switch(reason)
	{
		case CHIAKI_QUIT_REASON_STOPPED:
			return QT_TRANSLATE_NOOP("Messages", "Session ended.");
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_CONNECTION_REFUSED:
			return QT_TRANSLATE_NOOP("Messages", "The console refused the connection. Check that Remote "
				"Play is enabled.");
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE:
			return QT_TRANSLATE_NOOP("Messages", "The console is already being used by another Remote "
				"Play session.");
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH:
			return QT_TRANSLATE_NOOP("Messages", "Remote Play crashed on the console. Restart the "
				"console.");
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH:
			return QT_TRANSLATE_NOOP("Messages", "The console's Remote Play version is not compatible.");
		case CHIAKI_QUIT_REASON_CTRL_CONNECT_FAILED:
			return QT_TRANSLATE_NOOP("Messages", "Could not connect to the console's control channel.");
		case CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED:
			return QT_TRANSLATE_NOOP("Messages", "The console refused the control channel. Register the "
				"PC again.");
		case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED:
			return QT_TRANSLATE_NOOP("Messages", "The console ended the session.");
		case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN:
			return QT_TRANSLATE_NOOP("Messages", "The console shut down.");
		case CHIAKI_QUIT_REASON_PSN_REGIST_FAILED:
			return QT_TRANSLATE_NOOP("Messages", "Registration through PSN failed.");
		case CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN:
		case CHIAKI_QUIT_REASON_CTRL_UNKNOWN:
		case CHIAKI_QUIT_REASON_STREAM_CONNECTION_UNKNOWN:
		case CHIAKI_QUIT_REASON_NONE:
			break;
	}
	return QT_TRANSLATE_NOOP("Messages", "The session ended for an unknown reason.");
}

// The name FFmpeg gives to each system's GPU decoder. Nothing is made
// up: these are the names av_hwdevice_find_type_by_name recognises.
const char *hardwareDecoderName()
{
#if defined(_WIN32)
	return "d3d11va";
#elif defined(__APPLE__)
	return "videotoolbox";
#else
	return "vaapi";
#endif
}

ChiakiVideoResolutionPreset resolutionPreset(int resolution)
{
	switch(resolution)
	{
		case 360: return CHIAKI_VIDEO_RESOLUTION_PRESET_360p;
		case 540: return CHIAKI_VIDEO_RESOLUTION_PRESET_540p;
		case 1080: return CHIAKI_VIDEO_RESOLUTION_PRESET_1080p;
		case 720:
		default: return CHIAKI_VIDEO_RESOLUTION_PRESET_720p;
	}
}

// Called by the decoder when a frame is ready. Runs on the decoder
// thread.
void frameAvailable(ChiakiFfmpegDecoder *decoder, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	int32_t framesLost = 0;
	ChiakiFfmpegFrame pulled = chiaki_ffmpeg_decoder_pull_frame(decoder, &framesLost);
	if(!pulled.frame)
		return;

	const uint64_t previous = impl->frames.fetch_add(1);
	if(previous == 0)
	{
		StreamTrace::instance().ok(std::to_string(pulled.frame->width) + "x"
			+ std::to_string(pulled.frame->height) + ", format "
			+ std::to_string(pulled.frame->format));
		StreamTrace::instance().end();
	}

	StreamSession::FrameCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onFrame;
	}
	if(callback)
		callback(pulled.frame);
	av_frame_free(&pulled.frame);
}

// How many frames are missing before this sample. chiaki leaves out those no part of came, and where the 16-bit index starts
// over its count is negative: what is between the last whole frame and this one says it.
int32_t framesMissing(const ChiakiVideoReceiver *receiver, const uint8_t *sample, int32_t told)
{
	if(!receiver || receiver->frame_index_prev < 0 || receiver->profile_cur < 0 || sample == receiver->profiles[receiver->profile_cur].header)
		return std::max(told, 0);
	return std::max(static_cast<int16_t>(receiver->frame_index_cur - receiver->frame_index_prev_complete) - 1, 0);
}

// Every encoded video sample, on chiaki's video thread: the recording gets
// a copy, and then the decoder gets it as before. This is where chiaki's
// session would call chiaki_ffmpeg_decoder_video_sample_cb directly; the
// codec headers (SPS/PPS) come through here too, when the stream starts and
// when the console changes the picture size.
bool videoSample(uint8_t *buf, size_t bufSize, int32_t framesLost, bool frameRecovered, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	++impl->samples;
	framesLost = framesMissing(impl->session.stream_connection.video_receiver, buf, framesLost);
	if(std::shared_ptr<EncodedMediaSink> sink = impl->sink())
		sink->videoSample(buf, bufSize, framesLost);
	return chiaki_ffmpeg_decoder_video_sample_cb(buf, bufSize, framesLost, frameRecovered, &impl->decoder);
}

// The Opus stream's format and packets, before the Opus decoder: the
// recording keeps them as they are.
void opusHeader(ChiakiAudioHeader *header, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	if(impl->opusSink.header_cb)
		impl->opusSink.header_cb(header, impl->opusSink.user);
	if(std::shared_ptr<EncodedMediaSink> sink = impl->sink())
		sink->audioHeader(header->channels, header->rate, header->frame_size);
}

void opusFrame(uint8_t *buf, size_t bufSize, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	++impl->samples;
	if(std::shared_ptr<EncodedMediaSink> sink = impl->sink())
		sink->audioPacket(buf, bufSize);
	if(impl->opusSink.frame_cb)
		impl->opusSink.frame_cb(buf, bufSize, impl->opusSink.user);
}

void audioSettings(uint32_t channels, uint32_t rate, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	StreamSession::AudioSettingsCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onAudioSettings;
	}
	StreamTrace::instance().note("audio at " + std::to_string(rate) + " Hz, "
		+ std::to_string(channels) + " channels");
	if(callback)
		callback(channels, rate);
}

void audioFrame(int16_t *buffer, size_t samples, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	StreamSession::AudioCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onAudio;
	}
	if(callback)
		callback(buffer, samples);
}

// The console is showing something it will not stream, or the picture is
// back. Runs on chiaki's control thread.
//
// chiaki calls this without checking it was set: a session without it
// jumps to address 0 the moment the console says "can't display" — which
// a PS5 does as soon as it is showing YouTube or another video app.
void displayChanged(void *user, bool cantDisplay)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	StreamSession::DisplayCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onDisplay;
	}
	StreamTrace::instance().note(cantDisplay
		? "the console is showing something that cannot be streamed"
		: "the console can show the picture again");
	if(callback)
		callback(cantDisplay);
}

// Sends the trigger effects (or "off", when the console turned them off)
// to whoever listens. Called with dualSenseMutex held.
void publishTriggers(StreamSession::Impl *impl)
{
	StreamSession::TriggerEffectsCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onTriggerEffects;
	}
	if(!callback)
		return;
	const bool off = impl->triggerIntensity == dualsense::Intensity::Off;
	callback(off ? dualsense::TriggerEffects() : impl->lastTriggers,
		dualsense::powerReduction(impl->triggerIntensity, impl->haptics.intensity()));
}

// One packet of the PS5's haptics (raw 16-bit stereo at 3 kHz, not Opus),
// on chiaki's stream thread. Felt as rumble: see dualsense::HapticsRumble.
void hapticsFrame(uint8_t *buffer, size_t size, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	uint8_t left = 0;
	uint8_t right = 0;
	{
		std::lock_guard<std::mutex> lock(impl->dualSenseMutex);
		if(size % 4 != 0 && !impl->hapticsSizeWarned)
		{
			// Something other than what chiaki-ng expects: said once, and
			// the packets are ignored (strength() gives 0 for them).
			impl->hapticsSizeWarned = true;
			logWarning("Remote Play: haptics packet of " + std::to_string(size)
				+ " bytes, not whole stereo samples; ignored.");
		}
		if(!impl->haptics.push(buffer, size, &left, &right))
			return;
	}
	StreamSession::RumbleCallback callback;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		callback = impl->onRumble;
	}
	if(callback)
		callback(left, right);
}

void eventCallback(ChiakiEvent *event, void *user)
{
	auto *impl = static_cast<StreamSession::Impl *>(user);
	switch(event->type)
	{
		case CHIAKI_EVENT_CONNECTED:
			impl->active.store(true);
			StreamTrace::instance().ok("the console accepted the session");
			StreamTrace::instance().step("first frame",
				"waiting for the console to start sending video");
			impl->publish(SessionState::Connected, QT_TRANSLATE_NOOP("Messages", "Connected to the console."));
			break;
		case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
		{
			StreamSession::LoginPinCallback callback;
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				callback = impl->onLoginPin;
			}
			StreamTrace::instance().note(event->login_pin_request.pin_incorrect
				? "the console says the sign-in PIN was wrong"
				: "the console asked for the account sign-in PIN");
			if(callback)
				callback(event->login_pin_request.pin_incorrect);
			break;
		}
		case CHIAKI_EVENT_RUMBLE:
		{
			StreamSession::RumbleCallback callback;
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				callback = impl->onRumble;
			}
			if(callback)
				callback(event->rumble.left, event->rumble.right);
			break;
		}
		case CHIAKI_EVENT_TRIGGER_EFFECTS:
		{
			if(!impl->wantTriggers)
				break;
			std::lock_guard<std::mutex> lock(impl->dualSenseMutex);
			dualsense::TriggerEffects effects;
			effects.typeLeft = event->trigger_effects.type_left;
			effects.typeRight = event->trigger_effects.type_right;
			std::memcpy(effects.left, event->trigger_effects.left, sizeof(effects.left));
			std::memcpy(effects.right, event->trigger_effects.right, sizeof(effects.right));
			impl->lastTriggers = effects;
			publishTriggers(impl);
			break;
		}
		case CHIAKI_EVENT_TRIGGER_INTENSITY:
		{
			std::lock_guard<std::mutex> lock(impl->dualSenseMutex);
			impl->triggerIntensity = dualsense::intensityFromChiaki(static_cast<int>(event->intensity));
			StreamTrace::instance().note("the console's trigger effect intensity changed");
			if(impl->wantTriggers)
				publishTriggers(impl);
			break;
		}
		case CHIAKI_EVENT_HAPTIC_INTENSITY:
		{
			std::lock_guard<std::mutex> lock(impl->dualSenseMutex);
			impl->haptics.setIntensity(dualsense::intensityFromChiaki(static_cast<int>(event->intensity)));
			StreamTrace::instance().note("the console's vibration intensity changed");
			break;
		}
		case CHIAKI_EVENT_NICKNAME_RECEIVED:
			StreamTrace::instance().note(std::string("the console says its name is \"")
				+ event->server_nickname + "\"");
			break;
		case CHIAKI_EVENT_QUIT:
		{
			impl->active.store(false);
			{
				// chiaki has already closed the stream: no more microphone
				// frames for it.
				std::lock_guard<std::mutex> micLock(impl->micMutex);
				impl->micActive.store(false);
			}
			// The recording cannot start on what this stream left behind.
			if(std::shared_ptr<EncodedMediaSink> sink = impl->sink())
				sink->streamStopped();
			impl->failedInUse.store(event->quit.reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE);
			const bool cleaned = event->quit.reason == CHIAKI_QUIT_REASON_STOPPED;
			const ConsoleReply reply = takeConsoleReply();
			impl->refusedForGood.store(refusedForGood(event->quit.reason, reply));
			std::string detail = event->quit.reason == CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN
				? requestFailedText(reply) : quitReasonText(event->quit.reason);
			if(event->quit.reason_str && *event->quit.reason_str)
				detail += std::string(" (") + event->quit.reason_str + ")";
			if(cleaned)
				StreamTrace::instance().note("session ended on request");
			else
				StreamTrace::instance().fail(detail);
			StreamTrace::instance().end();
			impl->publish(cleaned ? SessionState::Stopped : SessionState::Failed, detail);
			break;
		}
		default:
			break;
	}
}

} // namespace

StreamSession::StreamSession() : impl_(std::make_unique<Impl>()) {}

StreamSession::~StreamSession() { stop(); }

void StreamSession::setFrameCallback(FrameCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onFrame = std::move(callback);
}

void StreamSession::setStateCallback(StateCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onState = std::move(callback);
}

void StreamSession::setLoginPinCallback(LoginPinCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onLoginPin = std::move(callback);
}

void StreamSession::setAudioCallbacks(AudioSettingsCallback settings, AudioCallback frames)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onAudioSettings = std::move(settings);
	impl_->onAudio = std::move(frames);
}

void StreamSession::setRumbleCallback(RumbleCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onRumble = std::move(callback);
}

void StreamSession::setDisplayCallback(DisplayCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onDisplay = std::move(callback);
}

void StreamSession::setTriggerEffectsCallback(TriggerEffectsCallback callback)
{
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->onTriggerEffects = std::move(callback);
}

bool StreamSession::dualSenseMode() const { return impl_->dualSense.load(); }

namespace {

// The touchpad's height as the console expects it: a DualSense's is taller
// than a DualShock 4's (chiaki-ng's PS5_TOUCHPAD_MAX_Y, 1079).
uint16_t touchY(const StreamSession::Impl &impl, uint16_t y)
{
	if(!impl.dualSense.load())
		return y;
	constexpr uint32_t from = StreamSession::kTouchpadHeight - 1;
	constexpr uint32_t to = 1079;
	return static_cast<uint16_t>(std::min<uint32_t>(y, from) * to / from);
}

} // namespace

void StreamSession::setEncodedSink(std::shared_ptr<EncodedMediaSink> sink)
{
	std::lock_guard<std::mutex> lock(impl_->sinkMutex);
	impl_->encodedSink = std::move(sink);
}

void StreamSession::requestKeyframe()
{
	if(!impl_->sessionStarted.load())
		return;
	// Under the same lock stop() clears `active` with, before chiaki_session_fini:
	// the session (and its mutexes) exist while we hold it.
	std::lock_guard<std::mutex> lock(impl_->mutex);
	if(!impl_->active.load())
		return;
	// `active` only goes false on the QUIT event, and chiaki closes its
	// takion layer (and destroys its locks) before that: a request sent in
	// between would use a closed connection. chiaki clears
	// feedback_sender_active under feedback_sender_mutex before it closes
	// takion (stream_connection_run in streamconnection.c), so holding that
	// mutex and seeing the flag set means takion is still open, and stays
	// open until we let go. chiaki_session_request_idr only encodes a message
	// and sends it through takion; it does not take this mutex itself, and
	// chiaki_session_set_controller_state takes it the same way, also with
	// our mutex held, so the order of the two locks is the same everywhere.
	ChiakiStreamConnection &connection = impl_->session.stream_connection;
	if(chiaki_mutex_lock(&connection.feedback_sender_mutex) != CHIAKI_ERR_SUCCESS)
		return;
	// Not open yet, or already closing: nothing to ask for.
	const bool open = connection.feedback_sender_active;
	const ChiakiErrorCode result = open ? chiaki_session_request_idr(&impl_->session) : CHIAKI_ERR_SUCCESS;
	chiaki_mutex_unlock(&connection.feedback_sender_mutex);
	if(result != CHIAKI_ERR_SUCCESS)
		logWarning(std::string("Could not ask the console for a keyframe: ") + chiaki_error_string(result));
}

bool StreamSession::gotoBed()
{
	if(!impl_->sessionStarted.load())
		return false;
	// stop() clears `active` under this lock before chiaki_session_fini, so
	// the session exists while we hold it. chiaki only queues the message for
	// its ctrl thread (under its own lock), so nothing else is needed here.
	std::lock_guard<std::mutex> lock(impl_->mutex);
	if(!impl_->active.load())
		return false;
	const ChiakiErrorCode result = chiaki_session_goto_bed(&impl_->session);
	if(result != CHIAKI_ERR_SUCCESS)
	{
		logWarning(std::string("Could not ask the console to enter rest mode: ") + chiaki_error_string(result));
		return false;
	}
	logInfo("Asked the console to enter rest mode.");
	return true;
}

int StreamSession::startTouch(uint16_t x, uint16_t y)
{
	if(!impl_->sessionStarted)
		return -1;
	// active is checked under the lock: stop() clears it under the same
	// lock before chiaki_session_fini.
	std::lock_guard<std::mutex> lock(impl_->mutex);
	if(!impl_->active.load())
		return -1;
	const int8_t id = chiaki_controller_state_start_touch(&impl_->controller, x, touchY(*impl_, y));
	if(id >= 0)
		chiaki_session_set_controller_state(&impl_->session, &impl_->controller);
	return id;
}

void StreamSession::moveTouch(int id, uint16_t x, uint16_t y)
{
	if(!impl_->sessionStarted || id < 0)
		return;
	std::lock_guard<std::mutex> lock(impl_->mutex);
	if(!impl_->active.load())
		return;
	chiaki_controller_state_set_touch_pos(&impl_->controller, static_cast<uint8_t>(id), x, touchY(*impl_, y));
	chiaki_session_set_controller_state(&impl_->session, &impl_->controller);
}

void StreamSession::stopTouch(int id)
{
	if(!impl_->sessionStarted || id < 0)
		return;
	std::lock_guard<std::mutex> lock(impl_->mutex);
	chiaki_controller_state_stop_touch(&impl_->controller, static_cast<uint8_t>(id));
	if(impl_->active.load())
		chiaki_session_set_controller_state(&impl_->session, &impl_->controller);
}

bool StreamSession::usingHardwareDecoder() const { return impl_->usingHardware; }

bool StreamSession::lastFailureWasInUse() const { return impl_->failedInUse.load(); }

bool StreamSession::lastRefusalWasForGood() const { return impl_->refusedForGood.load(); }

uint64_t StreamSession::samplesHeard() const { return impl_->samples.load(); }

// Read without a lock: the fields live inside the session for as long as
// this object does, and a stale or half-written number only shows for a
// second.
double StreamSession::videoMbps() const
{
	if(!impl_->active.load())
		return 0;
	const double mbps = impl_->session.stream_connection.measured_bitrate;
	return mbps > 0 && mbps < 10000 ? mbps : 0;
}

double StreamSession::connectRttMs() const
{
	if(!impl_->active.load())
		return -1;
	// chiaki puts exactly 1 ms when its measurement failed: that is not one.
	const uint64_t rtt = impl_->session.rtt_us;
	return rtt > 0 && rtt != 1000 && rtt < 10000000 ? rtt / 1000.0 : -1;
}

bool StreamSession::start(const Config &config, std::string *error)
{
	impl_->failedInUse.store(false);
	impl_->refusedForGood.store(false);
	if(impl_->sessionStarted)
	{
		// A session that has already ended must not block the next one.
		//
		// chiaki's QUIT event publishes the state but tears nothing down — it
		// cannot, it is running on one of chiaki's own threads — and sessionStarted
		// would stay true forever. Here the previous one is cleaned up and we move on.
		if(impl_->active.load())
		{
			if(error)
				*error = QT_TRANSLATE_NOOP("Messages", "A session is already running. End it before "
					"starting another.");
			return false;
		}
		logInfo("Previous session already ended; tidying it up before connecting again.");
		stop();
	}
	if(config.address.empty())
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The console's address is missing.");
		return false;
	}
	if(!config.credentials.valid)
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The console has not been registered yet. Click its "
				"box to register it.");
		return false;
	}

	// Counters for this session: the "first frame" is this one's first, not
	// the first since the application opened.
	impl_->frames.store(0);
	impl_->samples.store(0);
	{
		// Nothing held down, as chiaki's own session starts: not what the
		// last one ended with.
		std::lock_guard<std::mutex> lock(impl_->mutex);
		chiaki_controller_state_set_idle(&impl_->controller);
	}

	StreamTrace::instance().begin(config.address);
	StreamStep prepareStep("prepare session",
		std::to_string(config.settings.resolution) + "p"
			+ std::to_string(config.settings.fps) + ", console "
			+ (config.credentials.ps5 ? "PS5" : "PS4"));

	ChiakiConnectVideoProfile profile {};
	chiaki_connect_video_profile_preset(&profile,
		resolutionPreset(config.settings.resolution),
		config.settings.fps == 30 ? CHIAKI_VIDEO_FPS_PRESET_30 : CHIAKI_VIDEO_FPS_PRESET_60);
	if(config.settings.bitrateKbps > 0)
		profile.bitrate = config.settings.bitrateKbps;

	// The decoder has to exist before the session: it receives the video
	// samples.
	//
	// On the GPU it is much lighter, but not every machine manages it —
	// so it is tried, and if it fails it falls back to the CPU instead of
	// leaving the user without a picture. The report says which one was used.
	ChiakiErrorCode decoderResult = CHIAKI_ERR_UNKNOWN;
	impl_->usingHardware = false;
	if(config.settings.hardwareDecoder)
	{
		decoderResult = chiaki_ffmpeg_decoder_init(&impl_->decoder, chiakiLog(), profile.codec,
			static_cast<unsigned int>(config.settings.fps), hardwareDecoderName(), nullptr,
			frameAvailable, impl_.get());
		if(decoderResult == CHIAKI_ERR_SUCCESS)
		{
			impl_->usingHardware = true;
			StreamTrace::instance().note(std::string("decoding on the graphics card (")
				+ hardwareDecoderName() + ")");
		}
		else
		{
			StreamTrace::instance().note(std::string("the graphics card refused (")
				+ hardwareDecoderName() + "): " + chiaki_error_string(decoderResult)
				+ " — using the processor");
		}
	}
	if(!impl_->usingHardware)
	{
		decoderResult = chiaki_ffmpeg_decoder_init(&impl_->decoder, chiakiLog(), profile.codec,
			static_cast<unsigned int>(config.settings.fps), nullptr, nullptr, frameAvailable,
			impl_.get());
		if(decoderResult == CHIAKI_ERR_SUCCESS && config.settings.hardwareDecoder)
			StreamTrace::instance().note("decoding on the processor");
	}
	if(decoderResult != CHIAKI_ERR_SUCCESS)
	{
		prepareStep.fail(std::string("video decoder: ")
			+ chiaki_error_string(decoderResult));
		if(error)
			*error = std::string(QT_TRANSLATE_NOOP("Messages", "Could not set up the video decoder")) + ": "
				+ chiaki_error_string(decoderResult);
		return false;
	}
	impl_->decoderReady = true;

	impl_->host = config.address;

	ChiakiConnectInfo info {};
	info.ps5 = config.credentials.ps5;
	info.host = impl_->host.c_str();
	// The registration key has to fill the whole field, zero-padded on the right.
	std::memset(info.regist_key, 0, sizeof(info.regist_key));
	std::memcpy(info.regist_key, config.credentials.registKey.c_str(),
		std::min(config.credentials.registKey.size(), sizeof(info.regist_key)));
	if(!hexToBytes(config.credentials.rpKeyHex, info.morning, sizeof(info.morning)))
	{
		chiaki_ffmpeg_decoder_fini(&impl_->decoder);
		impl_->decoderReady = false;
		prepareStep.fail("the stored rp_key has "
			+ std::to_string(config.credentials.rpKeyHex.size())
			+ " characters, it should have 32");
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The saved key is corrupted. Register the console "
				"again.");
		return false;
	}
	info.video_profile = profile;
	info.video_profile_auto_downgrade = true;
	info.enable_keyboard = false;
	// A DualSense is announced only to a PS5 and only for a feature that
	// needs it, as chiaki-ng does (it always announces one): otherwise the
	// session stays exactly what it was, a DualShock 4.
	impl_->wantTriggers = config.credentials.ps5 && config.settings.dualSenseTriggers;
	impl_->wantHaptics = config.credentials.ps5 && config.settings.dualSenseHaptics;
	impl_->dualSense.store(impl_->wantTriggers || impl_->wantHaptics);
	{
		std::lock_guard<std::mutex> lock(impl_->dualSenseMutex);
		impl_->triggerIntensity = dualsense::Intensity::Strong;
		impl_->lastTriggers = {};
		impl_->haptics.setIntensity(dualsense::Intensity::Strong);
		impl_->haptics.reset();
		impl_->hapticsSizeWarned = false;
	}
	info.enable_dualsense = impl_->dualSense.load();
	info.auto_regist = false;
	info.packet_loss_max = 0.05;
	info.enable_idr_on_fec_failure = true;

	const ChiakiErrorCode result = chiaki_session_init(&impl_->session, &info, chiakiLog());
	if(result != CHIAKI_ERR_SUCCESS)
	{
		prepareStep.fail(std::string("chiaki_session_init: ") + chiaki_error_string(result));
		chiaki_ffmpeg_decoder_fini(&impl_->decoder);
		impl_->decoderReady = false;
		if(error)
			*error = chiaki_error_string(result);
		return false;
	}

	chiaki_session_set_event_cb(&impl_->session, eventCallback, impl_.get());
	if(impl_->wantHaptics)
	{
		ChiakiAudioSink hapticsSink {};
		hapticsSink.user = impl_.get();
		hapticsSink.frame_cb = hapticsFrame;
		chiaki_session_set_haptics_sink(&impl_->session, &hapticsSink);
	}
	if(impl_->dualSense.load())
		StreamTrace::instance().note(std::string("DualSense features on:")
			+ (impl_->wantTriggers ? " adaptive triggers" : "")
			+ (impl_->wantHaptics ? " haptics as rumble" : ""));
	ChiakiCtrlDisplaySink displaySink {};
	displaySink.user = impl_.get();
	displaySink.cantdisplay_cb = displayChanged;
	chiaki_session_ctrl_set_display_sink(&impl_->session, &displaySink);

	// Audio: chiaki delivers Opus, its decoder returns PCM.
	chiaki_opus_decoder_init(&impl_->audioDecoder, chiakiLog());
	chiaki_opus_decoder_set_cb(&impl_->audioDecoder, audioSettings, audioFrame, impl_.get());
	// The Opus packets pass by the recording's tap on their way to the decoder.
	chiaki_opus_decoder_get_sink(&impl_->audioDecoder, &impl_->opusSink);
	ChiakiAudioSink audioSink {};
	audioSink.user = impl_.get();
	audioSink.header_cb = opusHeader;
	audioSink.frame_cb = opusFrame;
	chiaki_session_set_audio_sink(&impl_->session, &audioSink);
	impl_->audioReady = true;

	// The microphone path is set up, but silent. The format comes from
	// chiaki-ng and is not negotiable: 2 channels, 16 bits, 48 kHz, frames of
	// 480 samples. chiaki handles Opus; we only deliver PCM.
	chiaki_opus_encoder_init(&impl_->audioEncoder, chiakiLog());
	ChiakiAudioHeader micHeader {};
	chiaki_audio_header_set(&micHeader, static_cast<uint8_t>(kMicrophoneChannels), 16,
		kMicrophoneRate, kMicrophoneFrameSamples);
	chiaki_opus_encoder_header(&micHeader, &impl_->audioEncoder, &impl_->session);
	impl_->encoderReady = true;

	// The samples go through videoSample(), which hands them to the decoder
	// and to the recording (when there is one).
	if(std::shared_ptr<EncodedMediaSink> sink = impl_->sink())
		sink->streamStarted(chiaki_codec_is_h265(profile.codec) ? EncodedMediaSink::VideoCodec::H265
			: EncodedMediaSink::VideoCodec::H264);
	chiaki_session_set_video_sample_cb(&impl_->session, videoSample, impl_.get());

	prepareStep.ok();
	StreamTrace::instance().step("connect",
		std::string(config.credentials.ps5 ? "9302" : "987")
			+ "/UDP discovery, 9295/TCP control, 9296-9297/UDP stream");
	impl_->publish(SessionState::Connecting, QT_TRANSLATE_NOOP("Messages", "Connecting to the console…"));
	surviveDroppedConnections();
	const ChiakiErrorCode started = chiaki_session_start(&impl_->session);
	if(started != CHIAKI_ERR_SUCCESS)
	{
		StreamTrace::instance().fail(std::string("chiaki_session_start: ")
			+ chiaki_error_string(started));
		chiaki_session_fini(&impl_->session);
		chiaki_ffmpeg_decoder_fini(&impl_->decoder);
		impl_->decoderReady = false;
		// The audio parts too: stop() does nothing for a session that never
		// started, and the next start would set them up over the old ones.
		chiaki_opus_decoder_fini(&impl_->audioDecoder);
		impl_->audioReady = false;
		{
			std::lock_guard<std::mutex> micLock(impl_->micMutex);
			chiaki_opus_encoder_fini(&impl_->audioEncoder);
			impl_->encoderReady = false;
		}
		impl_->publish(SessionState::Failed, chiaki_error_string(started));
		if(error)
			*error = chiaki_error_string(started);
		return false;
	}
	impl_->sessionStarted = true;
	return true;
}

void StreamSession::stop()
{
	// stop can come from two places at once: the "end session" button
	// (on a separate thread, so the window does not freeze) and the
	// destructor when the application closes. Without this, the second would
	// touch a session already destroyed.
	std::lock_guard<std::mutex> guard(impl_->stopMutex);
	if(!impl_->sessionStarted)
		return;
	{
		// No microphone frame may reach chiaki once it starts closing.
		std::lock_guard<std::mutex> micLock(impl_->micMutex);
		impl_->micActive.store(false);
	}
	chiaki_session_stop(&impl_->session);
	chiaki_session_join(&impl_->session);
	{
		// After the join chiaki can no longer set it back. The senders check
		// it under this lock, so none is inside chiaki during fini.
		std::lock_guard<std::mutex> lock(impl_->mutex);
		impl_->active.store(false);
	}
	chiaki_session_fini(&impl_->session);
	impl_->sessionStarted = false;
	// Also here: a session stopped before it connected sends no QUIT event.
	if(std::shared_ptr<EncodedMediaSink> sink = impl_->sink())
		sink->streamStopped();

	if(impl_->decoderReady)
	{
		chiaki_ffmpeg_decoder_fini(&impl_->decoder);
		impl_->decoderReady = false;
	}
	if(impl_->audioReady)
	{
		chiaki_opus_decoder_fini(&impl_->audioDecoder);
		impl_->audioReady = false;
	}
	{
		// The microphone has to close before the encoder: a frame arriving
		// in the middle of fini would touch memory already freed.
		std::lock_guard<std::mutex> micLock(impl_->micMutex);
		impl_->micActive.store(false);
		impl_->micMuted.store(false);
		if(impl_->encoderReady)
		{
			chiaki_opus_encoder_fini(&impl_->audioEncoder);
			impl_->encoderReady = false;
		}
	}
	if(static_cast<SessionState>(impl_->state.load()) != SessionState::Failed)
		impl_->publish(SessionState::Stopped, QT_TRANSLATE_NOOP("Messages", "Session ended."));
}

namespace {

// The chiaki_session_toggle_microphone parameter gives the state the
// microphone *is in*, not the one wanted: true means "unmute" and false
// means "mute" (that is how chiaki-ng itself uses it). Passing the wanted
// state muted the console precisely when the microphone was turned on.
void requestMute(ChiakiSession *session, bool mute)
{
	chiaki_session_toggle_microphone(session, !mute);
}

} // namespace

bool StreamSession::startMicrophone(std::string *error)
{
	if(!impl_->sessionStarted || !impl_->active.load())
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The Remote Play session is not connected.");
		return false;
	}
	std::lock_guard<std::mutex> lock(impl_->micMutex);
	if(!impl_->encoderReady)
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The audio encoder is not ready.");
		return false;
	}
	if(impl_->micActive.load())
		return true;

	// Tell the console. Without this the audio packets arrive and are ignored.
	const ChiakiErrorCode result = chiaki_session_connect_microphone(&impl_->session);
	if(result != CHIAKI_ERR_SUCCESS)
	{
		if(error)
			*error = chiaki_error_string(result);
		logWarning(std::string("The microphone did not start: ") + chiaki_error_string(result));
		return false;
	}
	requestMute(&impl_->session, false);
	impl_->micMuted.store(false);
	impl_->micActive.store(true);
	logInfo("Microphone on: sending to the console.");
	return true;
}

void StreamSession::stopMicrophone()
{
	std::lock_guard<std::mutex> lock(impl_->micMutex);
	if(!impl_->micActive.load())
		return;
	impl_->micActive.store(false);
	if(impl_->sessionStarted)
		requestMute(&impl_->session, true);
	logInfo("Microphone off.");
}

void StreamSession::setMicrophoneMuted(bool muted)
{
	std::lock_guard<std::mutex> lock(impl_->micMutex);
	if(!impl_->micActive.load())
		return;
	impl_->micMuted.store(muted);
	if(impl_->sessionStarted)
		requestMute(&impl_->session, muted);
}

bool StreamSession::microphoneActive() const { return impl_->micActive.load(); }

bool StreamSession::microphoneMuted() const { return impl_->micMuted.load(); }

void StreamSession::sendMicrophoneFrame(const int16_t *pcm, size_t samplesPerChannel)
{
	// Silence while muted: nothing is sent, instead of sending zeros. The
	// console notices the difference and the radio stays free.
	if(!pcm || !impl_->micActive.load() || impl_->micMuted.load())
		return;
	// The frame must be exactly the size the header announced: chiaki
	// reads frame_size samples from the buffer, without checking.
	if(samplesPerChannel != kMicrophoneFrameSamples)
	{
		logWarning("Microphone frame with " + std::to_string(samplesPerChannel)
			+ " samples; expected " + std::to_string(kMicrophoneFrameSamples)
			+ ". Dropped.");
		return;
	}
	std::lock_guard<std::mutex> lock(impl_->micMutex);
	if(!impl_->micActive.load() || !impl_->encoderReady || !impl_->sessionStarted)
		return;
	// chiaki does not modify the buffer, but the signature is not const.
	chiaki_opus_encoder_frame(const_cast<int16_t *>(pcm), &impl_->audioEncoder);
}

void StreamSession::sendController(const ControllerState &state)
{
	if(!impl_->sessionStarted)
		return;

	std::lock_guard<std::mutex> lock(impl_->mutex);
	if(!impl_->active.load())
		return;
	// Start from the current state so the touchpad touches, which live in
	// the same packet as the buttons, are not wiped.
	ChiakiControllerState fresh = impl_->controller;
	fresh.buttons = state.buttons;
	fresh.l2_state = state.l2;
	fresh.r2_state = state.r2;
	fresh.left_x = state.leftX;
	fresh.left_y = state.leftY;
	fresh.right_x = state.rightX;
	fresh.right_y = state.rightY;

	// Repeating the same state is extra traffic for nothing.
	if(chiaki_controller_state_equals(&impl_->controller, &fresh))
		return;
	impl_->controller = fresh;
	chiaki_session_set_controller_state(&impl_->session, &fresh);
}

void StreamSession::setLoginPin(const std::string &pin)
{
	if(!impl_->sessionStarted || pin.empty())
		return;
	chiaki_session_set_login_pin(&impl_->session,
		reinterpret_cast<const uint8_t *>(pin.c_str()), pin.size());
}

} // namespace orbislink
