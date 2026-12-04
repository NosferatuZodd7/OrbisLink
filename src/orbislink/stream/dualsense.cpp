// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/stream/dualsense.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace orbislink {
namespace dualsense {

namespace {

// Below this a packet counts as silence (chiaki-ng's HAPTIC_RUMBLE_MIN_STRENGTH).
constexpr uint32_t kSilence = 100;

// Some controllers ignore the lowest rumble values: anything felt at all
// starts here (chiaki-ng's 1 << 9, in 16 bits; 2 in 8 bits).
constexpr uint8_t kWeakest = 2;

} // namespace

bool isDualSense(uint16_t vendor, uint16_t product)
{
	return vendor == kSonyVendor && (product == kDualSenseProduct || product == kDualSenseEdgeProduct);
}

Intensity intensityFromChiaki(int value)
{
	switch(value)
	{
		case 0: return Intensity::Off;
		case 3: return Intensity::Weak;
		case 2: return Intensity::Medium;
		// 1, and whatever an unknown console might send: as it starts.
		default: return Intensity::Strong;
	}
}

bool TriggerEffects::isOff() const
{
	static const uint8_t none[10] = {};
	return typeLeft == kOff && typeRight == kOff && std::memcmp(left, none, sizeof(none)) == 0
		&& std::memcmp(right, none, sizeof(none)) == 0;
}

bool TriggerEffects::operator==(const TriggerEffects &other) const
{
	return typeLeft == other.typeLeft && typeRight == other.typeRight
		&& std::memcmp(left, other.left, sizeof(left)) == 0
		&& std::memcmp(right, other.right, sizeof(right)) == 0;
}

uint8_t powerReduction(Intensity triggers, Intensity haptics)
{
	uint8_t high = 0x00;
	switch(triggers)
	{
		case Intensity::Off: high = 0xF0; break;
		case Intensity::Weak: high = 0x90; break;
		case Intensity::Medium: high = 0x60; break;
		case Intensity::Strong: high = 0x00; break;
	}
	uint8_t low = 0x00;
	switch(haptics)
	{
		case Intensity::Off: low = 0x0F; break;
		case Intensity::Weak: low = 0x03; break;
		case Intensity::Medium: low = 0x02; break;
		case Intensity::Strong: low = 0x00; break;
	}
	return static_cast<uint8_t>(high | low);
}

EffectsReport triggerEffectsReport(const TriggerEffects &effects, uint8_t reduction)
{
	EffectsReport report {};
	// Bits 2 and 3: the right and the left trigger effects are in this report.
	report[kEnableBits1] = 0x04 | 0x08;
	// Bit 6: the power reduction byte is in this report.
	report[kEnableBits2] = 0x40;
	report[kRightTrigger] = effects.typeRight;
	std::memcpy(report.data() + kRightTrigger + 1, effects.right, sizeof(effects.right));
	report[kLeftTrigger] = effects.typeLeft;
	std::memcpy(report.data() + kLeftTrigger + 1, effects.left, sizeof(effects.left));
	report[kPowerReduction] = reduction;
	return report;
}

uint16_t HapticsRumble::strength(const uint8_t *data, size_t size)
{
	// Whole stereo samples only: anything else is not haptics.
	const size_t frame = 2 * sizeof(int16_t);
	if(!data || size == 0 || size % frame != 0)
		return 0;
	const size_t frames = size / frame;
	uint64_t left = 0;
	uint64_t right = 0;
	for(size_t i = 0; i < frames; ++i)
	{
		int16_t sample = 0;
		std::memcpy(&sample, data + i * frame, sizeof(sample));
		left += static_cast<uint64_t>(std::abs(static_cast<int>(sample))) * 2;
		std::memcpy(&sample, data + i * frame + sizeof(sample), sizeof(sample));
		right += static_cast<uint64_t>(std::abs(static_cast<int>(sample))) * 2;
	}
	uint64_t meanLeft = left / frames;
	uint64_t meanRight = right / frames;
	if(meanLeft <= kSilence)
		meanLeft = 0;
	if(meanRight <= kSilence)
		meanRight = 0;
	return static_cast<uint16_t>(std::min<uint64_t>(std::max(meanLeft, meanRight), 0xFFFF));
}

bool HapticsRumble::push(const uint8_t *data, size_t size, uint8_t *left, uint8_t *right)
{
	sum_ += strength(data, size);
	if(++count_ < kPacketsPerRumble)
		return false;
	uint32_t average = sum_ / kPacketsPerRumble;
	sum_ = 0;
	count_ = 0;

	// The console's own "vibration intensity" setting, as chiaki-ng applies
	// it to the console's rumble.
	switch(intensity_)
	{
		case Intensity::Off: average = 0; break;
		case Intensity::Weak: average = average / 3; break;
		case Intensity::Medium: average = average / 2; break;
		case Intensity::Strong: break;
	}

	uint8_t motor = static_cast<uint8_t>(std::min<uint32_t>(average >> 8, 0xFF));
	if(average > 0 && motor < kWeakest)
		motor = kWeakest;
	if(motor == 0 && !on_)
		return false;
	on_ = motor > 0;
	if(left)
		*left = motor;
	if(right)
		*right = motor;
	return true;
}

void HapticsRumble::reset()
{
	sum_ = 0;
	count_ = 0;
	on_ = false;
}

} // namespace dualsense
} // namespace orbislink
