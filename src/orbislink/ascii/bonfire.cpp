// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The bonfire: a sword standing in a heap of embers, the fire climbing it,
// sparks that rise and go out, and the light all of it throws around.
//
// Distances are in heights of the scene: y goes from 0 (top) to 1 (foot), x
// is 0 in the middle. What does not move (the sword, the coals, the stones
// around) is worked out in resize(); draw() only lights it.
#include "orbislink/ascii/ascii_scene.h"
#include "orbislink/ascii/scene_tools.h"

namespace orbislink::ascii {

std::unique_ptr<Scene> makeBonfire();

namespace {

constexpr float kGround = 0.925f;
constexpr float kBuried = 0.80f; // where the blade goes into the heap
constexpr int kSparks = 90;

// The sword leans a little: its middle at a height.
float axisAt(float y) { return 0.012f + (kBuried - y) * 0.055f; }
// The heap's outline: its top at a distance from the middle.
float heapTop(float x)
{
	const Noise &noise = Noise::shared();
	const float bumps = (noise.at(x * 1.3f + 0.21f, 0.37f) - 0.5f) * 0.075f;
	return kGround - 0.205f * bump(x / 0.235f) - 0.045f * bump(x / 0.42f) + bumps * bump(x / 0.40f);
}

enum class Stuff : std::uint8_t { Nothing, Blade, Hilt, Coal, Stone };

struct Spot {
	float x = 0, y = 0;
	float bed = 0;       // how much low fire the heap gives here
	float lit = 0;       // how much of the fire's light gets here
	float shade = 0;     // its own light, without the fire
	float crack = 0;     // how near a gap between coals: where they glow
	float phase = 0;     // each coal breathes in its own time
	float grain = 0;     // a little of its own, so that no row fills with one letter
	Stuff stuff = Stuff::Nothing;
	char edge = 0;       // the letter of an outline, when it is one
};

const Ramp &fireColours()
{
	static const Ramp::Stop stops[] = {
		{ 0.00f, { 20, 6, 3 } },      { 0.16f, { 62, 20, 9 } },     { 0.34f, { 138, 52, 16 } },
		{ 0.52f, { 216, 108, 34 } },  { 0.68f, { 255, 155, 56 } },  { 0.84f, { 255, 208, 122 } },
		{ 1.00f, { 255, 244, 214 } },
	};
	static const Ramp ramp(stops);
	return ramp;
}

class Bonfire final : public Scene {
public:
	void resize(int columns, int rows, float cellAspect) override
	{
		columns_ = columns;
		rows_ = rows;
		aspect_ = cellAspect;
		spots_.assign(std::size_t(columns) * rows, {});
		for(int row = 0; row < rows; ++row)
			for(int column = 0; column < columns; ++column)
				place(spots_[row * columns + column], (column + 0.5f - columns / 2.0f) * cellAspect / rows,
					  (row + 0.5f) / rows);
		for(int row = 0; row < rows; ++row)
			for(int column = 0; column < columns; ++column)
				outline(row, column);
	}

	void draw(double seconds, const Look &look, Cell *cells) override
	{
		const Noise &noise = Noise::shared();
		// Hours from the start the numbers stay small: everything repeats.
		const float t = float(std::fmod(seconds, 4096.0));
		const float power = 0.25f + 0.75f * clamp01(look.intensity);
		const float glow = std::min(2.0f, std::max(0.0f, look.glow));
		// The fire never beats twice alike: three waves out of step and a slow drift.
		const float flicker = 0.80f + 0.07f * std::sin(t * 7.3f) + 0.05f * std::sin(t * 12.7f + 1.3f)
			+ 0.04f * std::sin(t * 3.1f + 0.4f) + 0.16f * (noise.at(t * 0.19f, 0.61f) - 0.5f);
		const float light = flicker * power;
		const float reach = 0.66f * power; // how high the flames go above the heap

		for(int row = 0; row < rows_; ++row) {
			// ── What a whole line shares
			const float y = (row + 0.5f) / rows_;
			const float up = clamp01((kBuried - y) / reach);
			const bool burns = y > kBuried - reach * 1.02f && y <= kGround;
			const float axis = axisAt(y) + 0.030f * up * std::sin(t * 1.3f + y * 6)
				+ 0.05f * up * (noise.at(0.3f + t * 0.07f, y * 0.5f + t * 0.13f) - 0.5f);
			const float width = mix(0.150f, 0.046f, std::pow(up, 0.55f)) * (0.70f + 0.30f * power);
			const float strength = 1 - up * up;
			const float closest = light * bump((kBuried - y) / 0.62f);
			const float warm = clamp01(closest * 1.1f);

			for(int column = 0; column < columns_; ++column) {
				const Spot &spot = spots_[std::size_t(row) * columns_ + column];
				Cell &cell = cells[std::size_t(row) * columns_ + column];

				// ── The flames: fuel near the blade and over the heap, torn by noise that rises
				float heat = 0;
				if(burns) {
					const float aside = (spot.x - axis) / width;
					const float climbing = std::fabs(aside) < 2 ? bump(aside) * strength : 0;
					// Over the heap low fire, with holes the coals are seen through.
					const float bed = spot.bed * power;
					const float fuel = std::max(climbing, bed);
					if(fuel > 0.07f) {
						const float curl = noise.at(spot.x * 1.3f + 0.17f, y * 1.1f + t * 0.16f) - 0.5f;
						const float body = noise.at(spot.x * 1.55f + curl * 0.26f, y * 0.95f + t * 0.42f);
						const float tongues = noise.at(spot.x * 3.7f + curl * 0.45f + 0.37f, y * 1.9f + t * 0.83f);
						const float torn = smooth(0.24f, 0.80f, 0.58f * body + 0.42f * tongues);
						heat = clamp01(fuel * (0.14f + 1.34f * torn) - 0.11f - 0.13f * up) * (0.34f + 0.90f * light);
					}
				}

				// ── What stands in it, lit by it
				float own = 0;
				Colour colour = { 0, 0, 0 };
				switch(spot.stuff) {
				case Stuff::Blade:
				case Stuff::Hilt:
					own = spot.shade * (0.36f + 0.64f * closest);
					colour = { mix(118, 255, warm) * own * 1.25f, mix(122, 194, warm) * own * 1.25f,
							   mix(132, 132, warm) * own * 1.25f };
					break;
				case Stuff::Coal: {
					const float breath = 0.60f + 0.40f * std::sin(t * (0.5f + spot.phase) + spot.phase * 40);
					own = clamp01(0.05f + spot.shade * 0.14f + spot.crack * (0.40f + 0.78f * light * breath))
						* (0.55f + 0.5f * power);
					colour = fireColours().at(0.08f + 0.88f * own);
					break;
				}
				case Stuff::Stone:
					own = spot.shade * (0.16f + 0.42f * light * spot.lit);
					colour = { 168 * own, 112 * own, 80 * own };
					break;
				case Stuff::Nothing:
					break;
				}

				// The stronger of the two is seen: fire over steel, coals through thin fire.
				if(heat > own * 1.05f && heat > 0.035f) {
					colour = fireColours().at(heat);
					cell.glyph = letterFor(0.10f + heat * 0.90f + spot.grain);
				} else if(own > 0.02f) {
					cell.glyph = spot.edge && own < 0.80f ? spot.edge : letterFor(own + (spot.stuff == Stuff::Coal ? spot.grain : 0));
				} else {
					cell.glyph = ' ';
				}
				cell.red = byteOf(colour.red);
				cell.green = byteOf(colour.green);
				cell.blue = byteOf(colour.blue);

				// ── The light around, soft and low
				const float around = glow * light * 0.55f * (spot.lit + heat) * awayFromEdges((column + 0.5f) / columns_, y);
				cell.glowRed = byteOf(58 * around);
				cell.glowGreen = byteOf(21 * around);
				cell.glowBlue = byteOf(7 * around);
			}
		}
		sparks(t, light, std::min(2.0f, std::max(0.0f, look.particles)), cells);
	}

private:
	void place(Spot &spot, float x, float y) const
	{
		const Noise &noise = Noise::shared();
		spot.x = x;
		spot.y = y;
		spot.grain = 0.11f * (chance(std::uint32_t(int(x * 4096) + 65536), std::uint32_t(y * 4096)) - 0.5f);
		const float aside = x - axisAt(y);
		const float top = heapTop(x);
		const float fromBlade = std::fabs(aside);
		const float gx = x / 0.42f, gy = (y - 0.72f) / 0.40f;
		spot.lit = std::exp(-(gx * gx + gy * gy));
		spot.bed = bump(std::max(0.0f, top - y) / 0.085f) * bump(x / 0.23f) * (0.66f + 0.34f * smooth(0.12f, -0.06f, y - top));

		// The heap: coals, each one a cell of a broken pattern, glowing in the gaps.
		if(y >= top && y < kGround + 0.02f * (noise.at(x * 2.2f, 0.8f) - 0.3f) && std::fabs(x) < 0.47f) {
			float nearest = 9, second = 9;
			std::uint32_t id = 0;
			const float cx = x * 12.5f, cy = y * 17;
			for(int j = -1; j <= 1; ++j)
				for(int i = -1; i <= 1; ++i) {
					const int gx = int(std::floor(cx)) + i, gy = int(std::floor(cy)) + j;
					const std::uint32_t at = std::uint32_t(gx + 512) * 1031u + std::uint32_t(gy);
					const float dx = gx + 0.15f + 0.7f * chance(at, 1) - cx, dy = gy + 0.15f + 0.7f * chance(at, 2) - cy;
					const float d = dx * dx + dy * dy;
					if(d < nearest) {
						second = nearest;
						nearest = d;
						id = at;
					} else {
						second = std::min(second, d);
					}
				}
			const float gap = std::sqrt(second) - std::sqrt(nearest);
			const float middle = bump(x / 0.26f);
			spot.stuff = Stuff::Coal;
			spot.phase = chance(id, 3);
			spot.shade = 0.25f + 0.5f * chance(id, 4);
			spot.crack = clamp01((1 - smooth(0.04f, 0.50f, gap)) * (0.16f + 1.00f * middle)
								 + (chance(id, 5) > 0.70f ? 0.55f * middle : 0));
			return;
		}
		// Ash and stones thrown around it.
		if(y > kGround - 0.045f && y < kGround + 0.03f && std::fabs(x) < 0.78f) {
			const float grains = noise.at(x * 5.3f, y * 9.0f) - 0.52f - std::fabs(x) * 0.22f;
			if(grains > 0) {
				spot.stuff = Stuff::Stone;
				spot.shade = clamp01(0.25f + grains * 3.2f);
			}
			return;
		}

		// The sword, from the pommel down. Half widths at each height.
		const float hilt = 0.235f, pommel = 0.085f;
		if(y >= hilt && y < top) {
			const float half = mix(0.0165f, 0.0125f, (y - hilt) / (kBuried - hilt));
			if(fromBlade < half) {
				const float across = fromBlade / half;
				spot.stuff = Stuff::Blade;
				// Two bright edges and a dark groove, worn in places.
				spot.shade = (0.42f + 0.50f * smooth(0.35f, 0.95f, across)) * (0.66f + 0.5f * noise.at(0.1f, y * 3.1f));
			}
		}
		// The guard, a bar that thickens at its ends.
		const float guard = std::fabs(y - hilt - 0.10f * aside * aside * 12);
		if(fromBlade < 0.098f && guard < 0.0085f + 0.006f * smooth(0.06f, 0.098f, fromBlade)) {
			spot.stuff = Stuff::Hilt;
			spot.shade = 0.72f + 0.25f * noise.at(x * 9, 0.3f);
		}
		if(y > pommel + 0.018f && y < hilt && fromBlade < 0.0095f) {
			spot.stuff = Stuff::Hilt;
			spot.shade = std::fmod(y * 62, 1.0f) < 0.45f ? 0.42f : 0.68f; // the grip's winding
		}
		const float ring = std::hypot(aside, y - pommel);
		if(ring < 0.0215f) {
			spot.stuff = Stuff::Hilt;
			spot.shade = ring > 0.010f ? 0.85f : 0.20f;
		}
	}

	// The letter that follows an outline: / \ | - where steel meets the dark.
	void outline(int row, int column)
	{
		Spot &spot = spots_[row * columns_ + column];
		if(spot.stuff != Stuff::Blade && spot.stuff != Stuff::Hilt)
			return;
		const auto solid = [&](int r, int c) {
			if(r < 0 || c < 0 || r >= rows_ || c >= columns_)
				return 0.0f;
			const Spot &other = spots_[r * columns_ + c];
			return other.stuff == Stuff::Blade || other.stuff == Stuff::Hilt ? 1.0f : 0.0f;
		};
		const float dx = solid(row - 1, column + 1) + 2 * solid(row, column + 1) + solid(row + 1, column + 1)
			- solid(row - 1, column - 1) - 2 * solid(row, column - 1) - solid(row + 1, column - 1);
		const float dy = solid(row + 1, column - 1) + 2 * solid(row + 1, column) + solid(row + 1, column + 1)
			- solid(row - 1, column - 1) - 2 * solid(row - 1, column) - solid(row - 1, column + 1);
		if(std::fabs(dx) + std::fabs(dy) < 1.5f)
			return;
		// The blade leans by less than a letter: its edges are upright.
		if(std::fabs(dx) > 2.2f * std::fabs(dy))
			spot.edge = '|';
		else if(std::fabs(dy) > 2.2f * std::fabs(dx))
			spot.edge = '=';
		else
			spot.edge = dx * dy > 0 ? '/' : '\\';
	}

	void sparks(float t, float light, float many, Cell *cells) const
	{
		const int count = int(kSparks * many + 0.5f);
		for(int i = 0; i < count; ++i) {
			// Each has its own pace and comes back somewhere else.
			const float period = 1.7f + 2.1f * chance(i, 11);
			const float turns = t / period + chance(i, 12);
			const float life = turns - std::floor(turns);
			const std::uint32_t turn = std::uint32_t(int(turns)) * 97u + std::uint32_t(i);
			const float from = (chance(turn, 13) - 0.5f);
			const float high = 0.24f + 0.58f * chance(turn, 14);
			const float y = 0.80f - high * std::pow(life, 0.82f);
			const float x = from * (0.34f - 0.14f * life) + 0.16f * (chance(turn, 15) - 0.5f) * life
				+ 0.018f * std::sin(life * 8 + 30 * chance(turn, 16)) + axisAt(y) * life;
			const float strength = std::sin(kPi * std::pow(life, 0.6f)) * (0.45f + 0.55f * chance(turn, 17)) * light * 1.35f;
			const int column = int(std::floor(x * rows_ / aspect_ + columns_ / 2.0f)), row = int(std::floor(y * rows_));
			if(strength < 0.10f || column < 0 || row < 0 || column >= columns_ || row >= rows_)
				continue;
			Cell &cell = cells[row * columns_ + column];
			const Colour &colour = fireColours().at(0.42f + 0.50f * strength);
			if(cell.glyph != ' ' && cell.red + cell.green + cell.blue > colour.red + colour.green + colour.blue)
				continue;
			cell.glyph = strength > 0.72f ? 'o' : strength > 0.50f ? '*' : strength > 0.30f ? '+' : '.';
			cell.red = byteOf(colour.red * (0.35f + 0.65f * strength));
			cell.green = byteOf(colour.green * (0.35f + 0.65f * strength));
			cell.blue = byteOf(colour.blue * (0.35f + 0.65f * strength));
		}
	}

	int columns_ = 0, rows_ = 0;
	float aspect_ = 0.5f;
	std::vector<Spot> spots_;
};

} // namespace

std::unique_ptr<Scene> makeBonfire() { return std::make_unique<Bonfire>(); }

} // namespace orbislink::ascii
