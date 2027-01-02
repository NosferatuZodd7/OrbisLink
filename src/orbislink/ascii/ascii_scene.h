// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Scenes drawn with letters: the bonfire of the Ember theme, the flower of
// the Bloom theme, and whatever comes next. Plain C++17 and nothing else, so
// that OrbisLink (Qt) and OrbisLink TV (through JNI) draw the same scene from
// the same file.
//
// A scene is a function of time: draw(seconds) fills one cell per letter, and
// the same second always gives the same picture. Nothing is allocated after
// resize(), nothing is kept between frames and nothing here knows about
// windows, so a host may draw on any one thread, at any rate, or once and
// stop.
//
// To add a scene: derive from Scene, and add one line to kScenes in
// ascii_scene.cpp. The tests then run over it by themselves.
#ifndef ORBISLINK_ASCII_ASCII_SCENE_H
#define ORBISLINK_ASCII_ASCII_SCENE_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace orbislink::ascii {

// One letter. `glyph` is printable ASCII (' ' draws nothing); red, green and
// blue are its colour; the glow is light added behind it.
struct Cell {
	char glyph = ' ';
	std::uint8_t red = 0, green = 0, blue = 0;
	std::uint8_t glowRed = 0, glowGreen = 0, glowBlue = 0;
};

// What the person can turn down, each from 0 (none) to 1 (as designed).
struct Look {
	float intensity = 1; // the fire's height and strength; how far a flower opens
	float particles = 1; // sparks, loose letters
	float glow = 1;      // the light around
};

class Scene {
public:
	virtual ~Scene() = default;
	// `cellAspect` is a letter's width over its height (about 0.5).
	// Everything that depends on the size alone is worked out here.
	virtual void resize(int columns, int rows, float cellAspect) = 0;
	// Fills columns * rows cells, line by line from the top left.
	virtual void draw(double seconds, const Look &look, Cell *cells) = 0;
};

// The names a scene is saved and asked for by, in the order they are offered.
std::vector<std::string> sceneNames();
// Null for a name that is not one of them.
std::unique_ptr<Scene> makeScene(const std::string &name);
// A second of the scene that looks good standing still (Motion off, a preview).
double stillSecond(const std::string &name);
// Whether the scene is nearly empty at that second: nothing to stop at.
bool isBare(const std::string &name, double second);

// The letters as the host's font draws them: 95 pictures, ' ' to '~', one
// under the other, one byte of coverage a pixel.
struct Atlas {
	int cellWidth = 0, cellHeight = 0;
	const std::uint8_t *coverage = nullptr;
};

// Draws the cells into 0xAARRGGBB pixels with premultiplied alpha. The letters
// cover what is behind them; the glow covers it only as much as it is bright,
// so on a dark background it is light added to it.
// `stride` is in pixels and is at least columns * atlas.cellWidth.
void paint(const Cell *cells, int columns, int rows, const Atlas &atlas, std::uint32_t *pixels, int stride);

} // namespace orbislink::ascii

#endif
