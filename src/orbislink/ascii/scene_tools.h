// SPDX-License-Identifier: AGPL-3.0-or-later
//
// What every scene is made with: smooth noise that tiles, a repeatable
// "random" number for each thing, a ramp of colours, and the letters from the
// lightest to the heaviest.
#ifndef ORBISLINK_ASCII_SCENE_TOOLS_H
#define ORBISLINK_ASCII_SCENE_TOOLS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace orbislink::ascii {

constexpr float kPi = 3.14159265f;

inline float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth(float from, float to, float v)
{
	const float t = clamp01((v - from) / (to - from));
	return t * t * (3 - 2 * t);
}
// exp(-v²), the soft bump everything is shaped with.
inline float bump(float v) { return std::exp(-v * v); }

// The light around goes out before the scene's own edges: no seam where it
// meets what is beside it.
inline float awayFromEdges(float across, float down)
{
	return smooth(0, 0.22f, std::min(across, 1 - across)) * smooth(0, 0.14f, std::min(down, 1 - down));
}

// 0 to 1, always the same for the same two numbers.
inline float chance(std::uint32_t a, std::uint32_t b = 0)
{
	std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
	h ^= h >> 15;
	h *= 0xC2B2AE35u;
	h ^= h >> 13;
	h *= 0x27D4EB2Fu;
	h ^= h >> 16;
	return float(h >> 8) / float(1u << 24);
}

// Four octaves of value noise, 0 to 1, worked out once into a tile that
// repeats every 1 in both directions.
class Noise {
public:
	static const Noise &shared()
	{
		static const Noise one;
		return one;
	}
	float at(float u, float v) const
	{
		const float x = (u - std::floor(u)) * kSize, y = (v - std::floor(v)) * kSize;
		const int x0 = int(x) & (kSize - 1), y0 = int(y) & (kSize - 1);
		const int x1 = (x0 + 1) & (kSize - 1), y1 = (y0 + 1) & (kSize - 1);
		const float fx = x - std::floor(x), fy = y - std::floor(y);
		return mix(mix(tile_[y0 * kSize + x0], tile_[y0 * kSize + x1], fx),
				   mix(tile_[y1 * kSize + x0], tile_[y1 * kSize + x1], fx), fy);
	}

private:
	static constexpr int kSize = 128;
	Noise()
	{
		float low = 1, high = 0;
		for(int y = 0; y < kSize; ++y)
			for(int x = 0; x < kSize; ++x) {
				float sum = 0, weight = 0.5f;
				for(int octave = 0; octave < 4; ++octave, weight *= 0.5f) {
					const int cells = 4 << octave, step = kSize / cells;
					const int cx = x / step, cy = y / step;
					const auto corner = [&](int i, int j) {
						return chance(std::uint32_t((i % cells) + (j % cells) * cells), std::uint32_t(octave));
					};
					const float fx = smooth(0, 1, float(x % step) / step), fy = smooth(0, 1, float(y % step) / step);
					sum += weight
						* mix(mix(corner(cx, cy), corner(cx + 1, cy), fx),
							  mix(corner(cx, cy + 1), corner(cx + 1, cy + 1), fx), fy);
				}
				tile_[y * kSize + x] = sum;
				low = std::min(low, sum);
				high = std::max(high, sum);
			}
		for(float &value : tile_)
			value = (value - low) / (high - low);
	}
	std::array<float, kSize * kSize> tile_;
};

struct Colour {
	float red, green, blue; // 0 to 255
};

// Colours at their places from 0 to 1, in order; looked up by value.
class Ramp {
public:
	struct Stop {
		float at;
		Colour colour;
	};
	template<std::size_t N> explicit Ramp(const Stop (&stops)[N])
	{
		for(int i = 0; i < kSteps; ++i) {
			const float v = float(i) / (kSteps - 1);
			std::size_t n = 1;
			while(n + 1 < N && stops[n].at < v)
				++n;
			const Stop &a = stops[n - 1], &b = stops[n];
			const float t = clamp01((v - a.at) / (b.at - a.at));
			steps_[i] = { mix(a.colour.red, b.colour.red, t), mix(a.colour.green, b.colour.green, t),
						  mix(a.colour.blue, b.colour.blue, t) };
		}
	}
	const Colour &at(float v) const { return steps_[int(clamp01(v) * (kSteps - 1) + 0.5f)]; }

private:
	static constexpr int kSteps = 256;
	std::array<Colour, kSteps> steps_;
};

// The letters from the lightest to the heaviest, by how much of their cell
// JetBrains Mono covers.
constexpr char kLetters[] = " .',_:;~^><+=?|)(/LJlTvcYzx7tiuf1InCF4osyjZV2eh3XkS9AP5aUEbdKOwGHpqm0D#8R&%QMBN$W@";
inline char letterFor(float light)
{
	constexpr int last = int(sizeof kLetters) - 2;
	return kLetters[int(clamp01(light) * last + 0.5f)];
}

inline std::uint8_t byteOf(float v) { return std::uint8_t(std::min(255.0f, std::max(0.0f, v)) + 0.5f); }

} // namespace orbislink::ascii

#endif
