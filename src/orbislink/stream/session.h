// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/stream/dualsense.h"
#include "orbislink/capture/encoded_media_sink.h"
#include "orbislink/stream/stream_types.h"

#include <functional>
#include <memory>
#include <string>

struct AVFrame;

namespace orbislink {

enum class SessionState
{
	Idle,
	Connecting,
	Connected,
	Stopped,
	Failed,
};

const char *sessionStateName(SessionState state);

struct SessionSettings
{
	// Presets do chiaki: 360p, 540p, 720p, 1080p.
	int resolution = 720;
	int fps = 60;
	// 0 = let chiaki choose by the preset.
	unsigned int bitrateKbps = 0;
	bool hardwareDecoder = true;
	// DualSense features of a PS5: the adaptive triggers' effects, and the
	// haptics felt as rumble. With either on, the session tells the console
	// the controller is a DualSense (otherwise a DualShock 4, which is what
	// every PS4 gets). Ignored for a PS4.
	bool dualSenseTriggers = false;
	bool dualSenseHaptics = false;
};

// A Remote Play session. It runs on chiaki's threads; notifications come
// out through callbacks that may come from any thread.
class StreamSession
{
public:
	struct Config
	{
		std::string address;
		StreamCredentials credentials;
		SessionSettings settings;
	};

	// A decoded frame. The AVFrame belongs to the decoder and is only valid
	// during the call — whoever wants to keep it must copy or reference it
	// (av_frame_ref).
	using FrameCallback = std::function<void(AVFrame *frame)>;
	using StateCallback = std::function<void(SessionState state, const std::string &detail)>;
	// The console asks for the login PIN (when the user has a PIN set on
	// the account). Answer with setLoginPin().
	using LoginPinCallback = std::function<void(bool incorrect)>;
	// The console asks for rumble. 0-255 per motor.
	using RumbleCallback = std::function<void(uint8_t left, uint8_t right)>;
	// Already decoded audio: interleaved 16-bit PCM. `samples` is the number
	// of samples per channel.
	using AudioSettingsCallback = std::function<void(unsigned int channels, unsigned int rate)>;
	using AudioCallback = std::function<void(const int16_t *pcm, size_t samples)>;
	// The console is showing something it will not stream (a video app, a
	// protected screen): true while it lasts, false once the picture is back.
	using DisplayCallback = std::function<void(bool blocked)>;
	// A PS5 changed the adaptive triggers' effects (or its trigger intensity
	// setting): what to send to a DualSense, with the power reduction byte
	// of its effects report (see dualsense.h). Off effects when the console
	// turned them off.
	using TriggerEffectsCallback =
		std::function<void(const dualsense::TriggerEffects &effects, uint8_t reduction)>;

	StreamSession();
	~StreamSession();

	void setFrameCallback(FrameCallback callback);
	void setStateCallback(StateCallback callback);
	void setLoginPinCallback(LoginPinCallback callback);
	void setAudioCallbacks(AudioSettingsCallback settings, AudioCallback frames);
	void setRumbleCallback(RumbleCallback callback);
	void setDisplayCallback(DisplayCallback callback);
	// The PS5's haptics, when they are on, come out through the rumble
	// callback above: there is no separate one.
	void setTriggerEffectsCallback(TriggerEffectsCallback callback);
	// The stream as it arrives, before decoding (for recording it). The
	// sink gets every video sample and Opus packet the decoders get, on
	// chiaki's threads; nullptr to stop.
	void setEncodedSink(std::shared_ptr<EncodedMediaSink> sink);

	bool start(const Config &config, std::string *error = nullptr);
	void stop();

	void setLoginPin(const std::string &pin);

	// Asks the console for a keyframe (a picture that does not depend on the
	// ones before it), so a recording can start without waiting. Does
	// nothing without a connected session.
	void requestKeyframe();

	// Asks the console to enter rest mode. The request is only queued here;
	// the caller ends the session afterwards. False without a connected
	// session.
	bool gotoBed();

	// Controller state sent to the console. The buttons are chiaki's mask
	// (ChiakiControllerButton); the axes range from -32768 to 32767 and the
	// triggers from 0 to 255.
	struct ControllerState
	{
		uint32_t buttons = 0;
		uint8_t l2 = 0;
		uint8_t r2 = 0;
		int16_t leftX = 0;
		int16_t leftY = 0;
		int16_t rightX = 0;
		int16_t rightY = 0;
	};
	// Only sends when something changes: the console does not need repetition.
	void sendController(const ControllerState &state);

	// Touchpad. The coordinates are those of the DualShock 4's touchpad:
	// 1920x942. When the session presents a DualSense they are stretched to
	// its touchpad (1920x1080), as chiaki-ng does for a PS5.
	// Returns the touch id, or -1 if there is no room.
	int startTouch(uint16_t x, uint16_t y);
	void moveTouch(int id, uint16_t x, uint16_t y);
	void stopTouch(int id);
	static constexpr uint16_t kTouchpadWidth = 1920;
	static constexpr uint16_t kTouchpadHeight = 942;

	// ── Microphone (this PC's sound to the console)
	//
	// Off by default and never turned on by itself. An application that opens
	// the microphone without being seen is something other than Remote Play,
	// so this only starts on request and the interface has to show it while
	// it is capturing.
	//
	// The format is not our choice: it is what the console expects and what
	// chiaki encodes — 48 kHz, 2 channels, 16 bits, 480 samples per frame
	// (10 ms). See chiaki_audio_header_set() in chiaki-ng's
	// streamsession.cpp.
	static constexpr unsigned int kMicrophoneRate = 48000;
	static constexpr unsigned int kMicrophoneChannels = 2;
	static constexpr unsigned int kMicrophoneFrameSamples = 480;

	// Tells the console we are going to talk and prepares the encoder.
	bool startMicrophone(std::string *error = nullptr);
	void stopMicrophone();
	// Stays on, but stops sending. This is what the console expects from a
	// "mute" — really turning it off would require a new connection.
	void setMicrophoneMuted(bool muted);
	bool microphoneActive() const;
	bool microphoneMuted() const;
	// One frame of interleaved PCM, with exactly kMicrophoneFrameSamples
	// samples per channel. Called by the capture, off chiaki's thread.
	void sendMicrophoneFrame(const int16_t *pcm, size_t samplesPerChannel);

	// True when the console was told the controller is a DualSense.
	bool dualSenseMode() const;

	// True when the video is being decoded on the GPU.
	bool usingHardwareDecoder() const;
	// What chiaki measured of the picture coming in, in megabits per second
	// (the console's reports, every few seconds); 0 until known.
	double videoMbps() const;
	// The round trip chiaki measured while connecting, in milliseconds; -1
	// until known.
	double connectRttMs() const;
	// True when the last session failed because the console said its
	// Remote Play was still in use. Right after a session ends it says so
	// for a few seconds, while it closes the old one.
	bool lastFailureWasInUse() const;
	// True when the console refused the last session for something that trying
	// again does not change: this PC's registration, or the version.
	bool lastRefusalWasForGood() const;
	// How many samples of picture and sound have come in this session. chiaki
	// waits for ever when the network goes: this standing still is what tells.
	uint64_t samplesHeard() const;

	struct Impl;

private:
	std::unique_ptr<Impl> impl_;
};

} // namespace orbislink
