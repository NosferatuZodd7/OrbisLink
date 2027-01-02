// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/ascii/ascii_scene.h"

#include <algorithm>
#include <cmath>

namespace orbislink::ascii {

std::unique_ptr<Scene> makeBonfire();
std::unique_ptr<Scene> makeBloom();

namespace {

struct Entry {
	const char *name;
	std::unique_ptr<Scene> (*make)();
	double still;
	double cycle; // the rose goes, and comes back, this often; 0: always there
};

const Entry kScenes[] = {
	{ "bonfire", makeBonfire, 4.0, 0 },
	{ "bloom", makeBloom, 20.0, 48 },
};

const Entry *find(const std::string &name)
{
	for(const Entry &entry : kScenes)
		if(name == entry.name)
			return &entry;
	return nullptr;
}

} // namespace

std::vector<std::string> sceneNames()
{
	std::vector<std::string> names;
	for(const Entry &entry : kScenes)
		names.emplace_back(entry.name);
	return names;
}

std::unique_ptr<Scene> makeScene(const std::string &name)
{
	const Entry *entry = find(name);
	return entry ? entry->make() : nullptr;
}

double stillSecond(const std::string &name)
{
	const Entry *entry = find(name);
	return entry ? entry->still : 0;
}

bool isBare(const std::string &name, double second)
{
	const Entry *entry = find(name);
	return entry && entry->cycle > 0 && std::abs(std::remainder(second, entry->cycle)) < 3;
}

void paint(const Cell *cells, int columns, int rows, const Atlas &atlas, std::uint32_t *pixels, int stride)
{
	const int w = atlas.cellWidth, h = atlas.cellHeight;
	for(int row = 0; row < rows; ++row)
		for(int column = 0; column < columns; ++column) {
			const Cell &cell = cells[row * columns + column];
			const std::uint32_t glowAlpha = std::max({ cell.glowRed, cell.glowGreen, cell.glowBlue });
			const std::uint32_t glow = glowAlpha << 24 | std::uint32_t(cell.glowRed) << 16
				| std::uint32_t(cell.glowGreen) << 8 | cell.glowBlue;
			const int index = cell.glyph > ' ' && cell.glyph <= '~' ? cell.glyph - ' ' : 0;
			const std::uint8_t *coverage = atlas.coverage + std::size_t(index) * w * h;
			for(int y = 0; y < h; ++y) {
				std::uint32_t *out = pixels + std::size_t(row * h + y) * stride + column * w;
				if(index == 0) {
					for(int x = 0; x < w; ++x)
						out[x] = glow;
					continue;
				}
				for(int x = 0; x < w; ++x) {
					const std::uint32_t a = coverage[y * w + x];
					if(a == 0) {
						out[x] = glow;
						continue;
					}
					// The letter over the glow; +127 and /255 round.
					const std::uint32_t rest = 255 - a;
					const std::uint32_t r = (cell.red * a + cell.glowRed * rest + 127) / 255;
					const std::uint32_t g = (cell.green * a + cell.glowGreen * rest + 127) / 255;
					const std::uint32_t b = (cell.blue * a + cell.glowBlue * rest + 127) / 255;
					const std::uint32_t all = (255 * a + glowAlpha * rest + 127) / 255;
					out[x] = all << 24 | r << 16 | g << 8 | b;
				}
			}
		}
}

} // namespace orbislink::ascii
