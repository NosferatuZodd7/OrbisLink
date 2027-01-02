// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The flower: letters fly in and gather into a closed bud on its stem, it
// opens into a rose, turns slowly for a while, and its letters drift away
// again.
//
// The rose is one long petalled ribbon wound about an axis, the outer turns
// lying flat and the inner ones standing (`lean`); opening it is only leaning
// every turn further out. It is drawn as points, the nearest in each cell
// wins, so nothing is sorted and the cost is the same in every frame.
#include "orbislink/ascii/ascii_scene.h"
#include "orbislink/ascii/scene_tools.h"

#include <vector>

namespace orbislink::ascii {

std::unique_ptr<Scene> makeBloom();

namespace {

constexpr float kCycle = 48;      // seconds from one gathering to the next, as ascii_scene.cpp says
constexpr float kFoot = 0.95f;    // where the stem has gone out; heights, from the top
constexpr float kHeart = 0.385f;  // where the flower's middle is
constexpr float kSize = 0.315f;   // its reach when open
constexpr float kTurns = 10;
constexpr float kPetals = 3.6f;   // to a turn, so that no two turns line up
constexpr int kMostAcross = 64;   // points from the heart of a petal to its rim, at most
constexpr int kDrifting = 130;

enum class Stuff : std::uint8_t { Nothing, Petal, Green };

struct Point {
	float x, y, z; // z towards whoever looks
};

const Ramp &petalColours()
{
	static const Ramp::Stop stops[] = {
		{ 0.00f, { 44, 6, 22 } },     { 0.25f, { 112, 18, 52 } },   { 0.50f, { 196, 48, 96 } },
		{ 0.72f, { 244, 104, 146 } }, { 0.88f, { 255, 170, 194 } }, { 1.00f, { 255, 232, 238 } },
	};
	static const Ramp ramp(stops);
	return ramp;
}

const Ramp &greenColours()
{
	static const Ramp::Stop stops[] = {
		{ 0.0f, { 8, 26, 16 } }, { 0.5f, { 46, 104, 58 } }, { 1.0f, { 158, 210, 140 } },
	};
	static const Ramp ramp(stops);
	return ramp;
}

class Bloom final : public Scene {
public:
	void resize(int columns, int rows, float cellAspect) override
	{
		columns_ = columns;
		rows_ = rows;
		aspect_ = cellAspect;
		near_.resize(std::size_t(columns) * rows);
		light_.resize(near_.size());
		stuff_.resize(near_.size());
		wind();
	}

	void draw(double seconds, const Look &look, Cell *cells) override
	{
		const double turns = seconds / kCycle;
		const float t = float((turns - std::floor(turns)) * kCycle);
		const std::uint32_t round = std::uint32_t(std::int64_t(std::floor(turns)) & 0xffff);
		// What there is of it, and how far it has opened.
		const float there = smooth(0.5f, 6, t) * (1 - smooth(kCycle - 6, kCycle - 0.5f, t));
		const float open = smooth(5, 14, t) * (1 - 0.5f * smooth(kCycle - 7, kCycle, t));
		std::fill(near_.begin(), near_.end(), -1e9f);
		std::fill(stuff_.begin(), stuff_.end(), Stuff::Nothing);

		green(there);
		petals(t, there, open);
		mend();

		const float power = 0.25f + 0.75f * clamp01(look.intensity);
		const float glow = std::min(2.0f, std::max(0.0f, look.glow)) * power * there;
		const float ends = std::min(0.46f, columns_ * aspect_ / rows_ / 2); // of the halo: round, and never at a side
		for(int row = 0; row < rows_; ++row) {
			const float y = (row + 0.5f) / rows_;
			const float foot = 1 - smooth(kFoot - 0.14f, kFoot, y); // the stem goes out, and is not cut
			for(int column = 0; column < columns_; ++column) {
				Cell &cell = cells[row * columns_ + column];
				cell = {};
				const std::size_t i = std::size_t(row) * columns_ + column;
				const float x = xOf(column);
				if(stuff_[i] != Stuff::Nothing && foot > 0.02f) {
					const float light = light_[i] * (1 - 0.86f * under(row, column)) * foot * power;
					const Colour &colour = (stuff_[i] == Stuff::Petal ? petalColours() : greenColours()).at(light);
					// A little of each letter's own, so that flat petals do not fill with one.
					cell.glyph = letterFor(0.10f + 0.90f * light + 0.13f * (chance(std::uint32_t(column), std::uint32_t(row)) - 0.5f));
					cell.red = byteOf(colour.red);
					cell.green = byteOf(colour.green);
					cell.blue = byteOf(colour.blue);
				}
				const float halo = glow * awayFromEdges((column + 0.5f) / columns_, y) * 0.22f * smooth(ends, 0, std::hypot(x, y - kHeart));
				cell.glowRed = byteOf(190 * halo);
				cell.glowGreen = byteOf(40 * halo);
				cell.glowBlue = byteOf(86 * halo);
			}
		}
		drifting(t, there, round, look, power, cells);
	}

private:
	struct Turn {
		float cosine, sine;
		float out;   // 1 on the outermost turn, towards 0 at the heart
		float width; // each petal narrows at its sides
	};

	// The ribbon, with as many points as the letters can show, in steps that
	// are as long on the outer turns as on the inner ones.
	void wind()
	{
		turns_.clear();
		across_ = std::clamp(int(rows_ * 0.34f + 0.5f), 14, kMostAcross);
		const float step = std::clamp(2.1f / rows_, 0.011f, 0.06f);
		float reach = 1;
		for(float along = -2; along < kTurns * 2 * kPi; along += step / std::max(0.16f, reach)) {
			const float wave = std::fmod(kPetals * along + 4 * kPi, 2 * kPi) / kPi;
			const float notch = 1.25f * (1 - wave) * (1 - wave) - 0.25f;
			Turn turn;
			turn.cosine = std::cos(along);
			turn.sine = std::sin(along);
			turn.out = std::exp(-along / (8 * kPi));
			turn.width = 1 - 0.5f * notch * notch;
			turns_.push_back(turn);
			reach = std::sin(kPi / 2 * std::min(1.0f, turn.out)) * turn.width;
		}
	}

	float xOf(int column) const { return (column + 0.5f - columns_ / 2.0f) * aspect_ / rows_; }

	void put(float x, float y, float z, float light, Stuff stuff)
	{
		const int column = int(std::floor(x * rows_ / aspect_ + columns_ / 2.0f)), row = int(std::floor(y * rows_));
		if(column < 0 || column >= columns_ || row < 0 || row >= rows_)
			return;
		const std::size_t i = std::size_t(row) * columns_ + column;
		if(z <= near_[i])
			return;
		near_[i] = z;
		light_[i] = clamp01(light);
		stuff_[i] = stuff;
	}

	// Where a petal seen from its side left a cell without a point of its own,
	// with a point on either side of it: the petal goes on through it.
	void mend()
	{
		for(int row = 1; row + 1 < rows_; ++row)
			for(int column = 1; column + 1 < columns_; ++column) {
				const std::size_t i = std::size_t(row) * columns_ + column;
				for(const std::size_t step : { std::size_t(1), std::size_t(columns_) }) {
					const float one = near_[i - step], other = near_[i + step];
					if(std::min(one, other) < near_[i] + 0.02f || stuff_[i - step] != Stuff::Petal || stuff_[i + step] != Stuff::Petal)
						continue;
					near_[i] = std::min(one, other);
					light_[i] = (light_[i - step] + light_[i + step]) / 2;
					stuff_[i] = Stuff::Petal;
					break;
				}
			}
	}

	// How much of this cell lies in the shade of what stands in front of it
	// right beside it: what tells one petal from the next.
	float under(int row, int column) const
	{
		const float here = near_[std::size_t(row) * columns_ + column];
		const auto above = [&](int down, int across) {
			const int r = row + down, c = column + across;
			if(r < 0 || r >= rows_ || c < 0 || c >= columns_)
				return 0.0f;
			const float there = near_[std::size_t(r) * columns_ + c];
			return there < -1e8f ? 0.0f : clamp01((there - here - 0.012f) * 13);
		};
		return std::max({ above(-1, 0), above(1, 0), above(0, -2), above(0, 2), 0.6f * above(0, -4), 0.6f * above(0, 4),
			0.6f * above(2, 0), 0.6f * above(-2, 0) });
	}

	void petals(float t, float there, float open)
	{
		if(there <= 0)
			return;
		const float yaw = t * 0.21f, cy = std::cos(yaw), sy = std::sin(yaw);
		// A bud is seen from the side, the open flower from above.
		const float pitch = mix(0.30f, 0.98f, open), cp = std::cos(pitch), sp = std::sin(pitch);
		// A narrow place has the whole flower too, smaller.
		const float size = std::min(kSize, 0.44f * columns_ * aspect_ / rows_) * mix(0.62f, 1, open), lean = kPi / 2 * mix(0.30f, 1, open);
		std::array<Point, kMostAcross> before{}, now{};
		const int count = int(turns_.size());
		for(int n = 0; n < count; ++n) {
			const Turn &turn = turns_[n];
			const float angle = lean * std::min(1.08f, turn.out), up = std::cos(angle), side = std::sin(angle);
			for(int i = 0; i < across_; ++i) {
				const float r = float(i + 1) / across_;
				// The petal's own curl: it dips and turns up at the rim.
				const float curl = 1.27689f * r - 1;
				const float dip = 1.995653f * r * r * curl * curl * side;
				const float away = turn.width * (r * side + dip * up);
				const float high = turn.width * (r * up - dip * side);
				const float px = away * turn.sine, py = away * turn.cosine;
				const float x = px * cy - py * sy, depth = px * sy + py * cy, h = high - 0.32f;
				now[i] = { x, depth * sp - h * cp, depth * cp + h * sp };
			}
			if(n > 0)
				for(int i = 1; i < across_; ++i) {
					if(there < 1 && chance(std::uint32_t(n), std::uint32_t(i)) > there)
						continue;
					const Point &p = now[i];
					const float ax = p.x - now[i - 1].x, ay = p.y - now[i - 1].y, az = p.z - now[i - 1].z;
					const float bx = p.x - before[i].x, by = p.y - before[i].y, bz = p.z - before[i].z;
					float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
					const float length = std::sqrt(nx * nx + ny * ny + nz * nz) + 1e-9f;
					const float facing = nz < 0 ? -1 / length : 1 / length;
					nx *= facing;
					ny *= facing;
					nz *= facing;
					const float r = float(i + 1) / across_;
					// Light from the upper left, dark down between the petals, a bright rim.
					const float lit = clamp01(-0.46f * nx - 0.62f * ny + 0.64f * nz);
					const float depth = mix(0.10f, 1, smooth(0.25f, 0.98f, r)) * mix(0.70f, 1, clamp01(turn.out * 1.4f));
					put(p.x * size, kHeart + p.y * size, p.z * size,
						(0.16f + 0.66f * lit * lit + 0.14f * lit) * depth + 0.34f * smooth(0.93f, 1, r) * (0.3f + 0.7f * lit), Stuff::Petal);
				}
			std::swap(before, now);
		}
	}

	// The stem and its two leaves.
	void green(float there)
	{
		if(there <= 0)
			return;
		const int steps = std::max(20, int(rows_ * 1.6f));
		for(int i = 0; i <= steps; ++i) {
			const float s = float(i) / steps, y = mix(kHeart + 0.04f, kFoot, s);
			const float middle = 0.020f * std::sin(s * 3.1f);
			for(int j = -6; j <= 6; ++j) {
				const float across = j / 6.0f;
				if(there < 1 && chance(std::uint32_t(i + 9000), std::uint32_t(j + 6)) > there)
					continue;
				put(middle + across * 0.011f, y, -0.5f + 0.01f * (1 - across * across),
					0.62f - 0.42f * (across + 0.5f) * (across + 0.5f) + 0.1f * s, Stuff::Green);
			}
		}
		for(const float way : { -1.0f, 1.0f })
			for(int i = 0; i <= steps; ++i) {
				const float s = float(i) / steps, root = way < 0 ? 0.89f : 0.865f; // under the open flower
				const float x = way * (0.012f + 0.165f * s), y = root - 0.110f * std::sin(s * 2.1f);
				const float half = 0.030f * std::sin(kPi * std::pow(s, 0.8f));
				for(int j = -8; j <= 8; ++j) {
					const float across = j / 8.0f;
					if(there < 1 && chance(std::uint32_t(i + 12000), std::uint32_t(j + 8)) > there)
						continue;
					put(x, y + across * half, -0.45f, (std::fabs(across) < 0.1f ? 0.95f : 0.62f - 0.24f * across) * (0.60f + 0.40f * s),
						Stuff::Green);
				}
			}
	}

	// Letters on their way: in while it gathers, out when it goes, and a few
	// that float by in between.
	void drifting(float t, float there, std::uint32_t round, const Look &look, float power, Cell *cells)
	{
		const int count = int(kDrifting * std::min(2.0f, std::max(0.0f, look.particles)) + 0.5f);
		for(int i = 0; i < count; ++i) {
			const std::uint32_t seed = std::uint32_t(i) * 7 + round * 1009;
			const float spin = 2 * kPi * chance(seed, 1), distant = 0.55f + 0.75f * chance(seed, 2);
			const float goalX = 0.24f * (chance(seed, 3) - 0.5f), goalY = kHeart + 0.30f * (chance(seed, 4) - 0.5f);
			const float late = 2.5f * chance(seed, 5);
			float way, seen; // 0 far away, 1 there
			if(t < 8) {
				way = smooth(late, late + 4, t);
				seen = std::min(smooth(late, late + 0.8f, t), 1 - smooth(0.90f, 1, way));
			} else if(t > kCycle - 8) {
				way = 1 - smooth(kCycle - 7 + late, kCycle - 0.5f, t);
				seen = std::min(1 - smooth(0.94f, 1, way), smooth(0, 0.25f, way));
			} else {
				if(chance(seed, 6) > 0.08f)
					continue;
				const float life = (t - 8) / (kCycle - 16) * 3 + chance(seed, 7), one = life - std::floor(life);
				way = 0.90f - 0.25f * one; // near the flower: far from it they look like text left there
				seen = 0.7f * std::sin(kPi * one);
			}
			const float turned = spin + (1 - way) * 1.3f;
			const float x = mix(std::cos(turned) * distant, goalX, way), y = mix(kHeart + std::sin(turned) * distant * 0.8f, goalY, way);
			const int column = int(std::floor(x * rows_ / aspect_ + columns_ / 2.0f)), row = int(std::floor(y * rows_));
			if(column < 0 || column >= columns_ || row < 0 || row >= rows_)
				continue;
			seen *= awayFromEdges((column + 0.5f) / columns_, y);
			if(seen <= 0.05f)
				continue;
			Cell &cell = cells[row * columns_ + column];
			const float light = seen * power * (0.45f + 0.5f * chance(seed, 8));
			if(cell.glyph != ' ' && there > 0.5f)
				continue;
			// Another letter now and then, as if it were being typed.
			const std::uint32_t tick = std::uint32_t(t * 3 + 10 * chance(seed, 9));
			cell.glyph = char('!' + int(chance(seed, 20 + tick) * 93));
			const Colour &colour = petalColours().at(light);
			cell.red = byteOf(colour.red);
			cell.green = byteOf(colour.green);
			cell.blue = byteOf(colour.blue);
		}
	}

	int columns_ = 0, rows_ = 0, across_ = 0;
	float aspect_ = 0.5f;
	std::vector<Turn> turns_;
	std::vector<float> near_, light_;
	std::vector<Stuff> stuff_;
};

} // namespace

std::unique_ptr<Scene> makeBloom() { return std::make_unique<Bloom>(); }

} // namespace orbislink::ascii
