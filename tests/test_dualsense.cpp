// SPDX-License-Identifier: AGPL-3.0-or-later
//
// DualSense: the adaptive triggers' effects report, the console's intensity
// settings, and the PS5's haptics felt as rumble.
#include "orbislink/stream/dualsense.h"
#include "test_support.h"

#include <cstring>
#include <vector>

using namespace orbislink;
using namespace orbislink::dualsense;

namespace {

// One haptics packet: `frames` stereo samples, every one the same.
std::vector<uint8_t> packet(int16_t left, int16_t right, size_t frames = 30)
{
	std::vector<uint8_t> bytes(frames * 4);
	for(size_t i = 0; i < frames; ++i)
	{
		std::memcpy(bytes.data() + i * 4, &left, 2);
		std::memcpy(bytes.data() + i * 4 + 2, &right, 2);
	}
	return bytes;
}

} // namespace

ORBISLINK_TEST(dualsense_and_edge_are_recognised)
{
	CHECK(isDualSense(0x054c, 0x0ce6));
	CHECK(isDualSense(0x054c, 0x0df2));
	// A DualShock 4 and someone else's controller with the same product id.
	CHECK(!isDualSense(0x054c, 0x09cc));
	CHECK(!isDualSense(0x045e, 0x0ce6));
}

ORBISLINK_TEST(chiaki_intensity_values)
{
	CHECK(intensityFromChiaki(0) == Intensity::Off);
	CHECK(intensityFromChiaki(1) == Intensity::Strong);
	CHECK(intensityFromChiaki(2) == Intensity::Medium);
	CHECK(intensityFromChiaki(3) == Intensity::Weak);
	CHECK(intensityFromChiaki(42) == Intensity::Strong);
}

ORBISLINK_TEST(power_reduction_matches_chiaki_ng)
{
	CHECK_EQ(static_cast<int>(powerReduction(Intensity::Strong, Intensity::Strong)), 0x00);
	CHECK_EQ(static_cast<int>(powerReduction(Intensity::Off, Intensity::Off)), 0xFF);
	CHECK_EQ(static_cast<int>(powerReduction(Intensity::Weak, Intensity::Medium)), 0x92);
	CHECK_EQ(static_cast<int>(powerReduction(Intensity::Medium, Intensity::Weak)), 0x63);
}

ORBISLINK_TEST(trigger_report_layout)
{
	TriggerEffects effects;
	effects.typeLeft = 0x21;
	effects.typeRight = 0x26;
	for(uint8_t i = 0; i < 10; ++i)
	{
		effects.left[i] = static_cast<uint8_t>(0x10 + i);
		effects.right[i] = static_cast<uint8_t>(0x80 + i);
	}
	const EffectsReport report = triggerEffectsReport(effects, 0x60);
	CHECK_EQ(report.size(), static_cast<size_t>(47));
	// Only the two triggers and the power reduction are switched on.
	CHECK_EQ(static_cast<int>(report[0]), 0x0C);
	CHECK_EQ(static_cast<int>(report[1]), 0x40);
	// Rumble, volumes, microphone LED: untouched.
	for(size_t i = 2; i < 10; ++i)
		CHECK_EQ(static_cast<int>(report[i]), 0);
	// Right trigger first (offset 10), then the left (offset 21).
	CHECK_EQ(static_cast<int>(report[10]), 0x26);
	CHECK_EQ(static_cast<int>(report[11]), 0x80);
	CHECK_EQ(static_cast<int>(report[20]), 0x89);
	CHECK_EQ(static_cast<int>(report[21]), 0x21);
	CHECK_EQ(static_cast<int>(report[22]), 0x10);
	CHECK_EQ(static_cast<int>(report[31]), 0x19);
	CHECK_EQ(static_cast<int>(report[36]), 0x60);
	// Lights and the rest: untouched.
	for(size_t i = 37; i < report.size(); ++i)
		CHECK_EQ(static_cast<int>(report[i]), 0);
}

ORBISLINK_TEST(triggers_off_is_mode_five_with_nothing)
{
	TriggerEffects off;
	CHECK(off.isOff());
	const EffectsReport report = triggerEffectsReport(off, 0);
	CHECK_EQ(static_cast<int>(report[10]), 0x05);
	CHECK_EQ(static_cast<int>(report[21]), 0x05);
	TriggerEffects busy;
	busy.typeRight = 0x26;
	CHECK(!busy.isOff());
	CHECK(busy != off);
	busy.typeRight = TriggerEffects::kOff;
	busy.left[3] = 1;
	CHECK(!busy.isOff());
}

ORBISLINK_TEST(haptics_strength_of_a_packet)
{
	// Silence, and a hum below the threshold, count as nothing.
	auto silent = packet(0, 0);
	CHECK_EQ(HapticsRumble::strength(silent.data(), silent.size()), 0);
	auto hum = packet(50, -50);
	CHECK_EQ(HapticsRumble::strength(hum.data(), hum.size()), 0);
	// The louder side wins; negative samples count as much as positive.
	auto loud = packet(1000, -4000);
	CHECK_EQ(HapticsRumble::strength(loud.data(), loud.size()), 8000);
	// Full scale does not wrap around.
	auto full = packet(-32768, 32767);
	CHECK_EQ(HapticsRumble::strength(full.data(), full.size()), 65535);
	// Malformed packets: nothing, and nothing read out of bounds.
	CHECK_EQ(HapticsRumble::strength(loud.data(), 3), 0);
	CHECK_EQ(HapticsRumble::strength(loud.data(), 0), 0);
	CHECK_EQ(HapticsRumble::strength(nullptr, 120), 0);
}

ORBISLINK_TEST(haptics_become_rumble_every_three_packets)
{
	HapticsRumble rumble;
	auto loud = packet(8000, 8000); // 16000 each
	uint8_t left = 0;
	uint8_t right = 0;
	CHECK(!rumble.push(loud.data(), loud.size(), &left, &right));
	CHECK(!rumble.push(loud.data(), loud.size(), &left, &right));
	CHECK(rumble.push(loud.data(), loud.size(), &left, &right));
	CHECK_EQ(static_cast<int>(left), 16000 >> 8);
	CHECK_EQ(static_cast<int>(right), 16000 >> 8);

	// Quiet: one last zero to stop the motors, then nothing.
	auto silent = packet(0, 0);
	for(int i = 0; i < 2; ++i)
		CHECK(!rumble.push(silent.data(), silent.size(), &left, &right));
	CHECK(rumble.push(silent.data(), silent.size(), &left, &right));
	CHECK_EQ(static_cast<int>(left), 0);
	for(int i = 0; i < 6; ++i)
		CHECK(!rumble.push(silent.data(), silent.size(), &left, &right));
}

ORBISLINK_TEST(haptics_rumble_follows_the_console_intensity)
{
	auto loud = packet(12000, 0); // 24000
	auto run = [&loud](Intensity intensity, uint8_t *motor) {
		HapticsRumble rumble;
		rumble.setIntensity(intensity);
		bool sent = false;
		for(int i = 0; i < HapticsRumble::kPacketsPerRumble; ++i)
			sent = rumble.push(loud.data(), loud.size(), motor, nullptr);
		return sent;
	};
	uint8_t motor = 0;
	CHECK(run(Intensity::Strong, &motor));
	CHECK_EQ(static_cast<int>(motor), 24000 >> 8);
	CHECK(run(Intensity::Medium, &motor));
	CHECK_EQ(static_cast<int>(motor), 12000 >> 8);
	CHECK(run(Intensity::Weak, &motor));
	CHECK_EQ(static_cast<int>(motor), 8000 >> 8);
	// Off on the console: nothing is sent at all.
	motor = 77;
	CHECK(!run(Intensity::Off, &motor));
	CHECK_EQ(static_cast<int>(motor), 77);
}

ORBISLINK_TEST(faint_haptics_still_felt)
{
	// Just above the threshold: averaged it is tiny, but still a rumble.
	HapticsRumble rumble;
	auto faint = packet(60, 0); // 120
	uint8_t motor = 0;
	bool sent = false;
	for(int i = 0; i < HapticsRumble::kPacketsPerRumble; ++i)
		sent = rumble.push(faint.data(), faint.size(), &motor, nullptr);
	CHECK(sent);
	CHECK_EQ(static_cast<int>(motor), 2);
	// reset() forgets a half-collected batch and that the motors were on.
	rumble.push(faint.data(), faint.size(), &motor, nullptr);
	rumble.reset();
	auto silent = packet(0, 0);
	for(int i = 0; i < HapticsRumble::kPacketsPerRumble; ++i)
		CHECK(!rumble.push(silent.data(), silent.size(), &motor, nullptr));
}

TEST_MAIN()
