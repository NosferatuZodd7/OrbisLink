// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a PS5 sends for a DualSense, turned into what a physical controller
// understands: the adaptive triggers' effects report and the haptics played
// as rumble. Pure functions, without SDL or Qt, so they can be tested.
//
// Everything here follows chiaki-ng's own GUI, which is what works with real
// consoles and controllers (third-party/chiaki-ng/gui/src/controllermanager.cpp,
// Controller::SetTriggerEffects and Controller::SetDualSenseRumble; and
// gui/src/streamsession.cpp, StreamSession::PushHapticsFrame).

#include <array>
#include <cstddef>
#include <cstdint>

namespace orbislink {
namespace dualsense {

// USB ids. SDL also reports both as SDL_CONTROLLER_TYPE_PS5; the ids are
// checked too, in case a mapping or a wrapper reports another type.
constexpr uint16_t kSonyVendor = 0x054c;
constexpr uint16_t kDualSenseProduct = 0x0ce6;
constexpr uint16_t kDualSenseEdgeProduct = 0x0df2;
bool isDualSense(uint16_t vendor, uint16_t product);

// How strong the console wants its effects, from the PS5's own settings
// ("Vibration intensity", "Trigger effect intensity"). chiaki sends these as
// ChiakiDualSenseEffectIntensity: 0 off, 1 strong, 2 medium, 3 weak.
enum class Intensity { Off, Weak, Medium, Strong };
Intensity intensityFromChiaki(int value);

// One trigger effect per side, as the console sends it (ChiakiTriggerEffectsEvent):
// the mode byte and ten bytes of parameters. Mode 0x05 with no parameters
// lets go of the trigger.
struct TriggerEffects
{
	uint8_t typeLeft = kOff;
	uint8_t left[10] = {};
	uint8_t typeRight = kOff;
	uint8_t right[10] = {};

	static constexpr uint8_t kOff = 0x05;
	bool isOff() const;
	bool operator==(const TriggerEffects &other) const;
	bool operator!=(const TriggerEffects &other) const { return !(*this == other); }
};

// The body of the DualSense output report SDL_GameControllerSendEffect takes
// (SDL adds the report id, the Bluetooth sequence and checksum itself).
// The layout is SDL's DS5EffectsState_t (test/testgamecontroller.c), which
// chiaki-ng copies.
constexpr size_t kEffectsReportSize = 47;
using EffectsReport = std::array<uint8_t, kEffectsReportSize>;

// Offsets in that report that matter here.
constexpr size_t kEnableBits1 = 0;
constexpr size_t kEnableBits2 = 1;
constexpr size_t kRightTrigger = 10;
constexpr size_t kLeftTrigger = 21;
constexpr size_t kPowerReduction = 36;

// The byte that tones the motors and the triggers down: the low nibble for
// the rumble, the high one for the triggers (chiaki-ng's values).
uint8_t powerReduction(Intensity triggers, Intensity haptics);

// Sets both triggers' effects, and the power reduction, touching nothing
// else (rumble, lights and the microphone LED stay as they are).
EffectsReport triggerEffectsReport(const TriggerEffects &effects, uint8_t reduction);

// The PS5 sends haptics as sound: interleaved 16-bit stereo samples at
// 3 kHz, 10 ms per packet (30 samples per side, 120 bytes). Without a way to
// play that on the controller's actuators, it is felt as rumble instead:
// how loud each packet is becomes how hard the motors turn.
class HapticsRumble
{
public:
	// Packets averaged per rumble change: 30 ms, as chiaki-ng does.
	static constexpr int kPacketsPerRumble = 3;

	// How loud one packet is, 0-65535 (0 also for a malformed packet).
	// Quieter than a small threshold counts as silence.
	static uint16_t strength(const uint8_t *data, size_t size);

	void setIntensity(Intensity intensity) { intensity_ = intensity; }
	Intensity intensity() const { return intensity_; }

	// Takes one packet. Returns true when the motors should change, with
	// the new strength for each (0-255, as the console's own rumble).
	// After the haptics go quiet it returns one last 0, then nothing until
	// they start again: the rumble does not have to be told "still zero".
	bool push(const uint8_t *data, size_t size, uint8_t *left, uint8_t *right);
	void reset();

private:
	Intensity intensity_ = Intensity::Strong;
	uint32_t sum_ = 0;
	int count_ = 0;
	bool on_ = false;
};

} // namespace dualsense
} // namespace orbislink
