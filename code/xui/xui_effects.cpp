// xui_effects.cpp -- the menus' fire and iron: riveted metal frames and plates with cut corners, banks of smoke, embers
// and flakes of ash rising, and a curtain of fire along the bottom of the screen. The smoke, embers and ash follow
// SecondReality_remastered's lnszoom.cpp and smoke_banks.cpp (public domain): soft textures made at start, each piece
// a quad turning, drifting and fading, the smoke's dark body blended over and its edges lit by the fire.
//
// Copyright (C) 1999-2005 Id Software, Inc.; this file is part of the Quake III Arena source code, GPL-2 or later.

#include "xui_effects.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace xui {

namespace {

canvas::Texture *dot = nullptr;      // a soft round spot (embers, their glow, ash)
canvas::Texture *puff = nullptr;     // a soft cloudy puff (smoke)
canvas::Texture *rust = nullptr;     // the plates' metal (textures/base_trim/deeprust)
canvas::Texture *iron = nullptr;     // the frames' metal (textures/base_wall/metalblack03)
canvas::Texture *flame[4] = {};      // the game's flame animation, every other frame
canvas::Texture *fire = nullptr;     // the game's swirling lava (textures/liquids/lavahell2), repeating, rolling up
bool loaded = false;

// A number 0 to 1 fixed by item and which (lnszoom.cpp's AirRandom)
float Random(int item, int which)
{
	uint32_t value = static_cast<uint32_t>(item) * 2654435761u + static_cast<uint32_t>(which) * 40503u + 977u;
	value ^= value >> 15;
	value *= 2246822519u;
	value ^= value >> 13;
	return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

// Smooth value noise, tiling every size texels, octaves summed
float Lattice(int x, int y, int size, int seed)
{
	x = ((x % size) + size) % size;
	y = ((y % size) + size) % size;
	return Random(x * 131 + y * 7919 + seed * 104729, seed);
}

float ValueNoise(float x, float y, int size, int seed)
{
	int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
	float fx = x - xi, fy = y - yi;
	float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
	float a = Lattice(xi, yi, size, seed), b = Lattice(xi + 1, yi, size, seed);
	float c = Lattice(xi, yi + 1, size, seed), d = Lattice(xi + 1, yi + 1, size, seed);
	return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

canvas::Texture *MakeDot()
{
	constexpr int SIZE = 32;
	std::vector<uint32_t> pixels(SIZE * SIZE);
	for (int y = 0; y < SIZE; y++) {
		for (int x = 0; x < SIZE; x++) {
			float dx = (x + 0.5f) / SIZE * 2 - 1, dy = (y + 0.5f) / SIZE * 2 - 1;
			float d = std::min(1.0f, std::sqrt(dx * dx + dy * dy));
			float a = (1 - d) * (1 - d);
			pixels[y * SIZE + x] = (static_cast<uint32_t>(a * 255) << 24) | 0xFFFFFF;
		}
	}
	return canvas::CreateTexture(SIZE, SIZE, pixels.data(), canvas::Filter::LINEAR);
}

canvas::Texture *MakePuff()
{
	constexpr int SIZE = 128;
	std::vector<uint32_t> pixels(SIZE * SIZE);
	for (int y = 0; y < SIZE; y++) {
		for (int x = 0; x < SIZE; x++) {
			float n = 0, amplitude = 0.55f, frequency = 4;
			for (int octave = 0; octave < 4; octave++) {
				n += amplitude * ValueNoise(x * frequency / SIZE, y * frequency / SIZE, static_cast<int>(frequency), 61 + octave);
				amplitude *= 0.5f;
				frequency *= 2;
			}
			// round and soft at its edge, billowing inside
			float dx = (x + 0.5f) / SIZE * 2 - 1, dy = (y + 0.5f) / SIZE * 2 - 1;
			float edge = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
			float a = std::clamp((n - 0.18f) * 1.7f, 0.0f, 1.0f) * edge * edge * (3 - 2 * edge);
			pixels[y * SIZE + x] = (static_cast<uint32_t>(a * 255) << 24) | 0xFFFFFF;
		}
	}
	return canvas::CreateTexture(SIZE, SIZE, pixels.data(), canvas::Filter::LINEAR);
}

// Many quads in one draw: the canvas batches what follows in one state, but one DrawGeometry is surest
struct Batch {
	std::vector<canvas::Vertex> vertices;
	std::vector<int> indexes;
	void Quad(float x, float y, float half, float angle, ui::Colour colour, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1)
	{
		float c = std::cos(angle) * half, s = std::sin(angle) * half;
		int base = static_cast<int>(vertices.size());
		vertices.push_back({{x - c + s, y - s - c}, colour, {u0, v0}});
		vertices.push_back({{x + c + s, y + s - c}, colour, {u1, v0}});
		vertices.push_back({{x + c - s, y + s + c}, colour, {u1, v1}});
		vertices.push_back({{x - c - s, y - s + c}, colour, {u0, v1}});
		for (int i : {0, 1, 2, 0, 2, 3})
			indexes.push_back(base + i);
	}
	// An upright rectangle showing part of the texture
	void Rect(float x, float y, float w, float h, ui::Colour colour, float u0, float v0, float u1, float v1)
	{
		int base = static_cast<int>(vertices.size());
		vertices.push_back({{x, y}, colour, {u0, v0}});
		vertices.push_back({{x + w, y}, colour, {u1, v0}});
		vertices.push_back({{x + w, y + h}, colour, {u1, v1}});
		vertices.push_back({{x, y + h}, colour, {u0, v1}});
		for (int i : {0, 1, 2, 0, 2, 3})
			indexes.push_back(base + i);
	}
	void Draw(const canvas::Texture *texture, ui::Blend blend)
	{
		if (!indexes.empty())
			canvas::DrawGeometry(texture, vertices.data(), static_cast<int>(vertices.size()), indexes.data(),
			                     static_cast<int>(indexes.size()), blend);
		vertices.clear();
		indexes.clear();
	}
};
Batch batch;

// A convex polygon filled with part of texture (its texels mapped from the polygon's bounding box onto uv), coloured
void FillTexturedPolygon(const canvas::Texture *texture, std::span<const ui::Point> points, const ui::Rect &uv,
                         ui::Colour top, ui::Colour bottom, ui::Blend blend = ui::Blend::BLEND)
{
	float minX = points[0].x, maxX = points[0].x, minY = points[0].y, maxY = points[0].y;
	for (const ui::Point &p : points) {
		minX = std::min(minX, p.x);
		maxX = std::max(maxX, p.x);
		minY = std::min(minY, p.y);
		maxY = std::max(maxY, p.y);
	}
	std::array<canvas::Vertex, 16> vertices;
	std::array<int, 42> indexes;
	int n = std::min(static_cast<int>(points.size()), 16);
	for (int i = 0; i < n; i++) {
		float fx = (points[i].x - minX) / std::max(1.0f, maxX - minX);
		float fy = (points[i].y - minY) / std::max(1.0f, maxY - minY);
		vertices[i] = {points[i], ui::MixColours(top, bottom, fy), {uv.x + fx * uv.w, uv.y + fy * uv.h}};
	}
	int count = 0;
	for (int i = 1; i + 1 < n; i++) {
		indexes[count++] = 0;
		indexes[count++] = i;
		indexes[count++] = i + 1;
	}
	if (texture)
		canvas::DrawGeometry(texture, vertices.data(), n, indexes.data(), count, blend);
	else
		ui::FillPolygon(std::span<const ui::Point>(points.data(), n), top, bottom, blend);
}

// The outline of a rectangle with its corners cut by cut
std::array<ui::Point, 8> CutCorners(const ui::Rect &r, float cut)
{
	return {ui::Point{r.x + cut, r.y}, ui::Point{r.x + r.w - cut, r.y}, ui::Point{r.x + r.w, r.y + cut},
	        ui::Point{r.x + r.w, r.y + r.h - cut}, ui::Point{r.x + r.w - cut, r.y + r.h}, ui::Point{r.x + cut, r.y + r.h},
	        ui::Point{r.x, r.y + r.h - cut}, ui::Point{r.x, r.y + cut}};
}

// A plate's outline: a rectangle whose two ends are cut to points, as a bevelled nameplate
std::array<ui::Point, 6> PlateShape(const ui::Rect &r)
{
	float cut = std::min(r.h * 0.5f, r.w * 0.1f);
	return {ui::Point{r.x + cut, r.y}, ui::Point{r.x + r.w - cut, r.y}, ui::Point{r.x + r.w, r.y + r.h * 0.5f},
	        ui::Point{r.x + r.w - cut, r.y + r.h}, ui::Point{r.x + cut, r.y + r.h}, ui::Point{r.x, r.y + r.h * 0.5f}};
}

void DrawRivet(float x, float y, float size)
{
	ui::FillCircle(x, y + size * 0.35f, size * 1.15f, ui::MakeColour(0x000000, 0.6f));
	ui::FillCircle(x, y, size, ui::MakeColour(0x3C302A));
	ui::FillCircle(x - size * 0.3f, y - size * 0.3f, size * 0.45f, ui::MakeColour(0xA08670, 0.65f));
}

template <size_t N>
void StrokeShape(const std::array<ui::Point, N> &outer, const std::array<ui::Point, N> &inner, ui::Colour colour,
                 ui::Blend blend = ui::Blend::BLEND)
{
	ui::FillBand(outer, inner, colour, blend);
}

template <size_t N>
std::array<ui::Point, N> Shrink(const std::array<ui::Point, N> &shape, const ui::Rect &r, float by)
{
	// moved towards the rectangle's middle, by in each axis at most
	std::array<ui::Point, N> inner;
	float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
	for (size_t i = 0; i < N; i++) {
		float dx = shape[i].x - cx, dy = shape[i].y - cy;
		inner[i] = {shape[i].x - (dx > 0.5f ? by : dx < -0.5f ? -by : 0), shape[i].y - (dy > 0.5f ? by : dy < -0.5f ? -by : 0)};
	}
	return inner;
}

}  // namespace

void LoadEffects()
{
	// what failed to load (the files can be out of reach for a moment, as when a game has just been left and the game
	// data is being set up again) is tried again a second later, not given up on
	static int triedAt = -100000;
	int now = xe_Milliseconds();
	if (loaded && (dot && puff && rust && iron && flame[0] && fire || now - triedAt < 1000))
		return;
	loaded = true;
	triedAt = now;
	if (!dot)
		dot = MakeDot();
	if (!puff)
		puff = MakePuff();
	if (!rust)
		rust = LoadPicture("textures/base_trim/deeprust.dds");
	if (!iron)
		iron = LoadPicture("textures/base_wall/metalblack03.dds");
	for (int n = 0; n < 4; n++)
		if (!flame[n])
			flame[n] = LoadPicture("textures/sfx/flame" + std::to_string(1 + 2 * n) + ".dds");
	if (!fire) {
		fire = LoadPicture("textures/liquids/lavahell2.dds");
		if (fire)
			canvas::SetTextureWrap(fire, canvas::Wrap::REPEAT);
	}
}

bool EffectsReady()
{
	LoadEffects();
	return dot && puff && rust && iron && flame[0] && fire;
}

const canvas::Texture *GetFireTexture()
{
	LoadEffects();
	return fire;
}

void FreeEffects()
{
	for (canvas::Texture **texture : {&dot, &puff, &rust, &iron, &flame[0], &flame[1], &flame[2], &flame[3], &fire}) {
		if (*texture)
			canvas::DestroyTexture(*texture);
		*texture = nullptr;
	}
	loaded = false;
}

// --- The air

void DrawSmokeBanks(float strength, bool front)
{
	LoadEffects();
	if (!puff)
		return;
	ui::Rect screen = ui::GetScreenArea();
	float t = ui::GetTime();
	// thick dark smoke rolling up and across the whole screen from the fire below: large puffs, each turning and
	// swelling as it rises and drifts, two passes over them, their dark body over what is behind them, then their
	// billows lit a dim warm grey
	int count = front ? 12 : 22;
	float travel = screen.h + 400;
	// one pass: their dark body (a pass of lit edges cost as much again in fill for little to see)
	for (int pass = 0; pass < 1; pass++) {
		for (int k = 0; k < count; k++) {
			int i = k + (front ? 300 : 0);
			float speed = 7 + 9 * Random(i, 1);
			float rise = std::fmod(t * speed + Random(i, 2) * travel, travel);
			float life = rise / travel;
			float y = screen.h + 180 - rise;
			// drifting sideways with a slow wind, and swaying
			float x = std::fmod(Random(i, 3) * (screen.w + 400) + t * (4 + 6 * Random(i, 8)), screen.w + 400) - 200 +
			          40 * std::sin(t * 0.12f + i);
			float fade = std::min(1.0f, life * 5) * std::min(1.0f, (1 - life) * 3);
			float half = (80 + 80 * Random(i, 4)) * (0.7f + 0.7f * life);
			float angle = t * (0.03f + 0.06f * Random(i, 5)) * (Random(i, 6) < 0.5f ? -1 : 1) + 6.28f * Random(i, 7);
			// thicker low down, where it comes off the fire
			float density = (front ? 0.4f : 0.68f) * (1.1f - 0.5f * life);
			if (pass == 0)
				batch.Quad(x, y, half, angle, ui::Colour{0.025f, 0.018f, 0.015f, density * fade * strength});
			else
				batch.Quad(x, y + half * 0.08f, half * 0.95f, angle,
				           ui::Colour{0.11f, 0.1f, 0.09f, 0.18f * fade * strength * (1 - life)});
		}
		batch.Draw(puff, pass == 0 ? ui::Blend::BLEND : ui::Blend::ADD);
	}
}

void DrawFireCurtain(float strength)
{
	LoadEffects();
	if (!flame[0])
		return;
	ui::Rect screen = ui::GetScreenArea();
	float t = ui::GetTime();
	// a glow of heat over the bottom
	ui::FillDown(ui::Rect{0, screen.h * 0.5f, screen.w, screen.h * 0.5f}, ui::MakeColour(0x800800, 0),
	             ui::MakeColour(0x5A0600, 0.085f * strength), ui::Blend::ADD);
	// tall soft flames, crowded and overlapping, two layers of colour: deep red behind, orange in front
	// each flame cross-fades from one frame of the animation to the next, so it flows rather than steps
	for (int frame = 0; frame < 4; frame++) {
		for (int layer = 0; layer < 2; layer++) {
			int count = layer == 0 ? 12 : 16;
			for (int i = 0; i < count; i++) {
				int id = i + layer * 100;
				float phase = t * 2.2f + Random(id, 1) * 4;
				int current = static_cast<int>(std::floor(phase)) % 4;
				float blend = phase - std::floor(phase);
				float weight = frame == current ? 1 - blend : frame == (current + 1) % 4 ? blend : 0;
				if (weight <= 0.01f)
					continue;
				float h = (layer == 0 ? 170 : 115) * (0.7f + 0.6f * Random(id, 2)) * (0.88f + 0.12f * std::sin(t * (0.7f + 0.6f * Random(id, 3)) + id));
				float w = h * (0.75f + 0.4f * Random(id, 4));
				float x = screen.w * (i + Random(id, 5)) / count + 8 * std::sin(t * 0.5f + id);
				// higher at the screen's sides, as in a pit of fire
				float side = std::abs(x / screen.w - 0.5f) * 2;
				h *= 0.6f + 0.7f * side * side;
				float y = screen.h + 10;
				// dark red, mostly see-through: a glow of fire below the menus, not over them
				ui::Colour colour = layer == 0 ? ui::Colour{0.43f, 0.04f, 0.014f, 0.18f * strength * weight}
				                               : ui::Colour{0.56f, 0.11f, 0.028f, 0.12f * strength * weight};
				int base = static_cast<int>(batch.vertices.size());
				bool flip = Random(id, 6) < 0.5f;
				batch.vertices.push_back({{x - w / 2, y - h}, colour, {flip ? 1.0f : 0.0f, 0}});
				batch.vertices.push_back({{x + w / 2, y - h}, colour, {flip ? 0.0f : 1.0f, 0}});
				batch.vertices.push_back({{x + w / 2, y}, colour, {flip ? 0.0f : 1.0f, 1}});
				batch.vertices.push_back({{x - w / 2, y}, colour, {flip ? 1.0f : 0.0f, 1}});
				for (int k : {0, 1, 2, 0, 2, 3})
					batch.indexes.push_back(base + k);
			}
		}
		batch.Draw(flame[frame] ? flame[frame] : flame[0], ui::Blend::ADD);
	}
}

void DrawEmbersAndAsh(float strength, bool front)
{
	LoadEffects();
	if (!dot)
		return;
	ui::Rect screen = ui::GetScreenArea();
	float t = ui::GetTime();
	// embers: rising from below, swirling and flickering, a halo round a hot core (lnszoom.cpp's DrawEmbers)
	int embers = front ? 34 : 90;
	float scale = front ? 1.6f : 1.0f;
	for (int k = 0; k < embers; k++) {
		int i = k + (front ? 500 : 0);
		float climb = screen.h * (0.5f + 0.55f * Random(i, 30));
		float speed = 21 + 49 * Random(i, 31);
		float period = (climb + 40) / speed * (1 + 0.3f * Random(i, 32));
		float age = std::fmod(t + Random(i, 33) * period, period);
		float climbed = speed * age;
		float startX = Random(i, 35) < 0.7f ? (Random(i, 34) < 0.5f ? 0 : screen.w) + (Random(i, 34) < 0.5f ? 1 : -1) * 300 * Random(i, 36)
		                                    : screen.w * Random(i, 36);
		float swirl = (14 + 30 * Random(i, 37)) * std::sin(age * (0.9f + Random(i, 38)) + 6.28f * Random(i, 39));
		float x = startX + swirl * std::min(climbed / 120, 1.0f);
		float y = screen.h + 20 - climbed;
		float fade = 1 - std::clamp(climbed / climb, 0.0f, 1.0f);
		fade = fade * fade * (3 - 2 * fade);
		// a slow glow rising and falling, not a flicker
		float flicker = 0.75f + 0.25f * std::sin(t * (1.6f + 1.0f * Random(i, 11)) + 6.28f * Random(i, 12));
		float glow = fade * flicker * strength;
		float size = (1.2f + 1.8f * Random(i, 13)) * scale;
		batch.Quad(x, y, size * 4, 0, ui::Colour{1, 0.42f, 0.1f, 0.4f * glow});
		batch.Quad(x, y, size, 0, ui::Colour{1, 0.82f, 0.5f, glow});
	}
	batch.Draw(dot, ui::Blend::ADD);
	// ash: grey flakes drifting up slower, tumbling
	for (int i = 0; i < (front ? 20 : 50); i++) {
		int id = (front ? 900 : 700) + i;
		float speed = 8.4f + 15.4f * Random(id, 1);
		float period = (screen.h + 60) / speed;
		float age = std::fmod(t + Random(id, 2) * period, period);
		float x = screen.w * Random(id, 3) + 40 * std::sin(age * 0.6f + id);
		float y = screen.h + 30 - speed * age;
		float fade = std::sin(3.1416f * age / period);
		batch.Quad(x, y, 1.2f + 1.5f * Random(id, 4), age * 2, ui::Colour{0.55f, 0.52f, 0.5f, 0.35f * fade * strength});
	}
	batch.Draw(dot, ui::Blend::BLEND);
}

// --- Iron

void DrawPlainFrame(const ui::Rect &r, float border)
{
	LoadEffects();
	float cut = border * 1.6f;
	auto outer = CutCorners(r, cut);
	auto inner = CutCorners(ui::Inset(r, border), cut - border * 0.4f);
	// dark iron round a see-through dark inside, one faint edge of light: nothing that competes with what is in it
	FillTexturedPolygon(iron, outer, ui::Rect{0, 0, 1, std::min(1.0f, r.h / r.w)}, ui::MakeColour(0x6A5E56), ui::MakeColour(0x3A302A));
	FillTexturedPolygon(rust, inner, ui::Rect{0, 0, 1, std::min(1.0f, r.h / r.w)}, ui::MakeColour(0x1E1816, 0.55f),
	                    ui::MakeColour(0x0C0908, 0.6f));
	StrokeShape(outer, Shrink(outer, r, 1.5f), ui::MakeColour(0x8A6A54, 0.4f));
}

void DrawFrame(const ui::Rect &r, float border)
{
	LoadEffects();
	float cut = border * 1.85f;
	auto outer = CutCorners(r, cut);
	auto inner = CutCorners(ui::Inset(r, border), cut - border * 0.43f);
	float pulse = 0.5f + 0.15f * std::sin(ui::GetTime() * 0.7f);
	// the frame's iron, then its recessed inside, a lit edge round both
	FillTexturedPolygon(iron, outer, ui::Rect{0, 0, 1, std::min(1.0f, r.h / r.w)}, ui::MakeColour(0x9A8A80), ui::MakeColour(0x5A4A42));
	FillTexturedPolygon(rust, inner, ui::Rect{0, 0, 1, std::min(1.0f, r.h / r.w)}, ui::MakeColour(0x2A2220, 0.57f),
	                    ui::MakeColour(0x120E0C, 0.62f));
	StrokeShape(outer, Shrink(outer, r, 2), ui::MakeColour(0x8A6A54, 0.55f));
	auto innerEdge = CutCorners(ui::Inset(r, border - 2), cut - border * 0.36f);
	// the inner edge glows dimly
	StrokeShape(innerEdge, inner, ui::MakeColour(0xB23F12, pulse), ui::Blend::ADD);
	// rivets along the frame, in its middle
	float rivet = std::max(2.0f, border * 0.21f);
	float at = border * 0.5f;
	float step = border > 10 ? 64 : 48;
	for (float x = r.x + cut + at; x < r.x + r.w - cut; x += step) {
		DrawRivet(x, r.y + at, rivet);
		DrawRivet(x, r.y + r.h - at, rivet);
	}
	for (float y = r.y + cut + at; y < r.y + r.h - cut; y += step) {
		DrawRivet(r.x + at, y, rivet);
		DrawRivet(r.x + r.w - at, y, rivet);
	}
}

void DrawCard(const ui::Rect &r, bool lit)
{
	// no edge of its own: the chosen one has a soft dark red glow behind it, breathing
	if (!lit)
		return;
	float pulse = 0.8f + 0.2f * std::sin(ui::GetTime() * 1.2f);
	ui::DrawGlow(r, 6, ui::MakeColour(0xA01808, 0.35f * pulse), 12);
	ui::FillRounded(r, 6, ui::MakeColour(0x5A0A04, 0.38f * pulse), ui::MakeColour(0x200302, 0.3f * pulse));
}

void DrawTabPlate(const ui::Rect &r, bool lit)
{
	LoadEffects();
	float cut = std::min(r.h * 0.5f, 9.0f);
	std::array<ui::Point, 6> shape = {ui::Point{r.x + cut, r.y}, ui::Point{r.x + r.w - cut, r.y}, ui::Point{r.x + r.w, r.y + cut},
	                                  ui::Point{r.x + r.w, r.y + r.h}, ui::Point{r.x, r.y + r.h}, ui::Point{r.x, r.y + cut}};
	auto inner = Shrink(shape, r, 1.5f);
	float t = ui::GetTime();
	FillTexturedPolygon(rust, shape, ui::Rect{0, 0.2f, 1, std::min(0.8f, r.h / r.w)},
	                    lit ? ui::MakeColour(0x70442E) : ui::MakeColour(0x9A8A7C, 0.8f),
	                    lit ? ui::MakeColour(0x3A1208) : ui::MakeColour(0x4A3E36, 0.8f));
	if (lit && fire) {
		FillTexturedPolygon(fire, inner, ui::Rect{std::fmod(t * 0.0083f, 1.0f), t * 0.134f, r.w / 300, r.h / 300},
		                    ui::Colour{0.23f, 0.036f, 0.01f, 0.5f}, ui::Colour{0.51f, 0.18f, 0.046f, 0.8f}, ui::Blend::ADD);
		float pulse = 0.75f + 0.25f * std::sin(t * 1.5f);
		StrokeShape(shape, inner, ui::MakeColour(0xCC6E26, pulse), ui::Blend::ADD);
	} else {
		StrokeShape(shape, inner, ui::MakeColour(0x6A5446, 0.8f));
	}
}

void DrawPlate(const ui::Rect &r, bool lit, float lava, bool glow, bool washed)
{
	LoadEffects();
	auto shape = PlateShape(r);
	auto rim = PlateShape(ui::Inset(r, -3));
	float t = ui::GetTime();
	// a dark rim round it, its rusted face shaded from a lit top to a dark bottom
	if (glow)
		FillTexturedPolygon(nullptr, rim, ui::Rect{}, ui::MakeColour(0x0A0706, 0.9f), ui::MakeColour(0x050303, 0.9f));
	FillTexturedPolygon(rust, shape, ui::Rect{0, 0.3f, 1, std::min(0.7f, r.h / r.w)},
	                    lit ? (washed ? ui::MakeColour(0x8A6A50) : ui::MakeColour(0x70442E)) : ui::MakeColour(0xD0BCA8, 0.9f),
	                    lit ? (washed ? ui::MakeColour(0x4A3222) : ui::MakeColour(0x4A1A0C)) : ui::MakeColour(0x6A5A50, 0.9f));
	if (lit && lava > 0 && fire) {
		// one fire filling the plate's whole face: the lava rolling up through it in two layers at their own speeds
		// and sizes, dark red at the top, burning brighter towards the bottom, all inside the plate's shape
		auto face = PlateShape(ui::Inset(r, 0.5f));
		if (washed)
			FillTexturedPolygon(nullptr, face, ui::Rect{}, ui::MakeColour(0x1E140C, 0.5f), ui::MakeColour(0x3A2414, 0.6f));
		else
			FillTexturedPolygon(nullptr, face, ui::Rect{}, ui::MakeColour(0x1A0201, 0.55f), ui::MakeColour(0x3A0602, 0.65f));
		// washed: a dusty orange, not red
		ui::Colour hotTop = washed ? ui::Colour{0.24f, 0.15f, 0.08f, 0.55f * lava} : ui::Colour{0.23f, 0.036f, 0.01f, 0.55f * lava};
		ui::Colour hotBottom = washed ? ui::Colour{0.5f, 0.33f, 0.19f, 0.85f * lava} : ui::Colour{0.51f, 0.18f, 0.046f, 0.85f * lava};
		ui::Colour warmTop = washed ? ui::Colour{0.15f, 0.09f, 0.04f, 0.25f * lava} : ui::Colour{0.15f, 0.021f, 0.0f, 0.25f * lava};
		ui::Colour warmBottom = washed ? ui::Colour{0.42f, 0.27f, 0.14f, 0.55f * lava} : ui::Colour{0.43f, 0.12f, 0.026f, 0.55f * lava};
		float across = r.w / 300;
		float down = r.h / 300;
		FillTexturedPolygon(fire, face, ui::Rect{std::fmod(t * 0.0083f, 1.0f), t * 0.134f, across, down}, hotTop, hotBottom,
		                    ui::Blend::ADD);
		FillTexturedPolygon(fire, face, ui::Rect{0.37f - std::fmod(t * 0.0134f, 1.0f), 0.5f + t * 0.237f, across * 1.7f, down * 1.7f},
		                    warmTop, warmBottom, ui::Blend::ADD);
	}
	// unlit, the bevel: a light line along its top fading out to both ends, a dark one along its bottom (a lit plate's
	// fire meets its burning edge with no line between)
	if (!lit) {
		float inner = r.w - r.h;
		ui::FillAcross(ui::Rect{r.x + r.h * 0.5f, r.y + 1, inner / 2, 1.5f}, ui::MakeColour(0xC0A890, 0),
		               ui::MakeColour(0xC0A890, 0.4f));
		ui::FillAcross(ui::Rect{r.x + r.h * 0.5f + inner / 2, r.y + 1, inner / 2, 1.5f}, ui::MakeColour(0xC0A890, 0.4f),
		               ui::MakeColour(0xC0A890, 0));
		ui::FillAcross(ui::Rect{r.x + r.h * 0.5f, r.y + r.h - 2.5f, r.w - r.h, 1.5f}, ui::MakeColour(0x000000, 0.6f),
		               ui::MakeColour(0x000000, 0.6f));
	}
	// lit: its edge burning orange, a glow round it
	if (lit) {
		float pulse = 0.75f + 0.25f * std::sin(t * 4.0f);
		if (glow) {
			StrokeShape(PlateShape(ui::Inset(r, -1.5f)), PlateShape(ui::Inset(r, 1)), ui::MakeColour(0xCC6E26, pulse), ui::Blend::ADD);
			StrokeShape(PlateShape(ui::Inset(r, -6)), PlateShape(ui::Inset(r, -1.5f)), ui::MakeColour(0xFF4A10, 0.25f * pulse), ui::Blend::ADD);
		} else {
			// the edge within the plate itself, nothing past it
			StrokeShape(shape, PlateShape(ui::Inset(r, 1.5f)), washed ? ui::MakeColour(0xB08A64, pulse) : ui::MakeColour(0xCC6E26, pulse),
			            ui::Blend::ADD);
		}
	}
	// a rivet at each end
	DrawRivet(r.x + r.h * 0.55f, r.y + r.h * 0.5f, 3.2f);
	DrawRivet(r.x + r.w - r.h * 0.55f, r.y + r.h * 0.5f, 3.2f);
}

// --- The intro
//
// Once, when the console's menus first come up: sparks spiral in out of the dark and forge "MADE WITH", "XODK" and "XBOX
// OPEN DEVELOPMENT KIT" (gfx/xquake/intro.dds, the banner capitals as forged metal, and intro.pts, points of their ink:
// make_assets.py). The letters arrive white-hot and cool to molten iron while fire rises under them; then, in one
// motion, a rush of sound as they overheat and the screen shakes harder and harder, and they burst in a flash that
// whites the screen out, and as it clears the
// main menu is there behind the burst's embers and ash, which sink and go out. Any button skips it.

namespace {

constexpr float INTRO_GATHER[3][2] = {{0.5f, 1.9f}, {1.3f, 3.3f}, {3.0f, 4.2f}};  // each line's sparks: set out, settled
constexpr float INTRO_PACE = 1.25f;      // how fast the script below is played: its 9.7 seconds in 7.8
constexpr float INTRO_BLOW = 3.3f;       // XODK has landed: the fire starts to rise
constexpr float INTRO_HEAT = 4.9f;       // the letters start to overheat: the rush of sound and the shaking, into the burst
constexpr float INTRO_BURST = 6.4f;
constexpr float INTRO_END = 9.7f;        // the last embers and ash are out
// each line's rows of the picture (of 512), and its colour once cooled
constexpr float INTRO_ROWS[3][2] = {{20, 104}, {104, 368}, {390, 462}};
constexpr float INTRO_COOLED[3][3] = {{0.86f, 0.62f, 0.42f}, {1.0f, 0.40f, 0.07f}, {0.80f, 0.36f, 0.16f}};

struct IntroPoint {
	float x, y;  // in the picture, 0 to 1
	int line;
};

canvas::Texture *introPicture = nullptr;
std::vector<IntroPoint> introPoints;
float introStart = -1;       // ui::GetTime() at its first frame; below 0 when it is not playing
bool introBlowPlayed = false, introBurstPlayed = false;

float Smooth(float x)
{
	x = std::clamp(x, 0.0f, 1.0f);
	return x * x * (3 - 2 * x);
}

ui::Point Turn(float dx, float dy, float angle)
{
	float c = std::cos(angle), s = std::sin(angle);
	return ui::Point{dx * c - dy * s, dx * s + dy * c};
}

void EndIntro()
{
	introStart = -1;
	if (introPicture)
		canvas::DestroyTexture(introPicture);
	introPicture = nullptr;
	introPoints.clear();
	introPoints.shrink_to_fit();
}

}  // namespace

void StartIntro()
{
	EndIntro();
	introPicture = LoadPicture("gfx/xquake/intro.dds");
	int length = 0;
	void *data = xe_ReadFile("gfx/xquake/intro.pts", &length);
	if (data) {
		const uint8_t *bytes = static_cast<const uint8_t *>(data);
		for (int n = 0; n + 4 <= length; n += 4) {
			float x = static_cast<float>(bytes[n] | bytes[n + 1] << 8), y = static_cast<float>(bytes[n + 2] | bytes[n + 3] << 8);
			introPoints.push_back(IntroPoint{x / 1024, y / 512, y < INTRO_ROWS[1][0] ? 0 : y < INTRO_ROWS[1][1] ? 1 : 2});
		}
		xe_FreeFile(data);
	}
	if (!introPicture || introPoints.empty() || !dot) {
		EndIntro();
		return;
	}
	introStart = ui::GetTime();
	introBlowPlayed = introBurstPlayed = false;
}

bool IntroPlaying()
{
	return introStart >= 0;
}

void SkipIntro()
{
	EndIntro();
}

bool IntroFillsScreen()
{
	if (introStart < 0)
		return false;
	float speed = xe_CvarValue("ui_introSpeed");
	return (ui::GetTime() - introStart) * INTRO_PACE * (speed > 0 ? speed : 1) < INTRO_BURST + 0.7f;
}

void DrawIntro()
{
	if (introStart < 0)
		return;
	// (ui_introSpeed slows it for looking at it: 0.1 plays it ten times slower)
	float speed = xe_CvarValue("ui_introSpeed");
	float t = (ui::GetTime() - introStart) * INTRO_PACE * (speed > 0 ? speed : 1);
	if (t >= INTRO_END || !introPicture || !dot) {
		EndIntro();
		return;
	}
	ui::Rect screen = ui::GetScreenArea();
	ui::Point centre{screen.w / 2, screen.h / 2};
	float burst = t - INTRO_BURST;  // seconds since the letters burst (below 0 before)

	// the dark over the menu, lifting once the letters have burst
	float dark = 1 - Smooth(burst / 1.3f);  // behind the burst's flash, the menu is there when it clears
	if (dark > 0)
		ui::FillDown(screen, ui::MakeColour(0x000000, dark), ui::MakeColour(0x060202, dark));

	// the air and, once XODK has landed, the fire under the letters; they stay as the menu's own when the dark lifts
	if (burst < 0) {
		DrawEmbersAndAsh(Smooth(t / 1.5f));
		DrawFireCurtain(0.9f * Smooth((t - INTRO_BLOW) / 1.4f));
	}

	if (t >= INTRO_HEAT && !introBlowPlayed) {
		introBlowPlayed = true;
		xe_PlaySound("sound/items/quaddamage.wav");
	}
	if (burst >= 0 && !introBurstPlayed) {
		introBurstPlayed = true;
		xe_PlaySound("sound/items/kam_explode.wav");
		xe_PlaySound("sound/weapons/rocket/rocklx1a.wav");
	}

	// the screen shakes more and more as the letters overheat, in one motion into the burst
	float heating = std::clamp((t - INTRO_HEAT) / (INTRO_BURST - INTRO_HEAT), 0.0f, 1.0f);
	float shake = burst < 0 ? 9 * heating * heating : 11 * std::exp(-burst * 6);
	ui::Point shaken{shake * std::sin(t * 71), shake * std::cos(t * 93)};

	// the picture on the screen
	float pictureW = std::min(screen.w * 0.84f, 720.0f), pictureH = pictureW / 2;
	float pictureX = centre.x - pictureW / 2 + shaken.x, pictureY = centre.y - pictureH / 2 + shaken.y;
	float overheat = burst < 0 ? Smooth((t - INTRO_HEAT) / (INTRO_BURST - INTRO_HEAT)) : 1;

	// the letters: each line appears as its sparks settle, white-hot, and cools; XODK stays molten and breathes
	if (burst < 0.2f) {
		float gone = burst > 0 ? burst / 0.2f : 0;  // bursting: thrown outward as they go
		for (int line = 0; line < 3; line++) {
			float formed = Smooth((t - INTRO_GATHER[line][0] - 0.55f) / (INTRO_GATHER[line][1] - INTRO_GATHER[line][0] - 0.45f));
			if (formed <= 0)
				continue;
			float hot = std::max(1 - Smooth((t - INTRO_GATHER[line][1]) / 1.3f), overheat);
			float breath = line == 1 ? 0.88f + 0.12f * std::sin(t * 5.2f) : 1;
			ui::Colour colour{(INTRO_COOLED[line][0] + (1.0f - INTRO_COOLED[line][0]) * hot) * breath,
			                  (INTRO_COOLED[line][1] + (0.96f - INTRO_COOLED[line][1]) * hot) * breath,
			                  (INTRO_COOLED[line][2] + (0.82f - INTRO_COOLED[line][2]) * hot) * breath, formed * (1 - gone)};
			float v0 = INTRO_ROWS[line][0] / 512, v1 = INTRO_ROWS[line][1] / 512;
			float grow = 1 + 0.5f * gone;
			float w = pictureW * grow, h = pictureH * (v1 - v0) * grow;
			float x = centre.x + shaken.x - w / 2, y = centre.y + shaken.y + (pictureY + pictureH * v0 - centre.y - shaken.y) * grow;
			// its heat round it: the line again, larger and faint, added
			float halo = (line == 1 ? 0.16f : 0.08f) * formed * (1 - gone) * (0.6f + 0.4f * hot + overheat);
			for (float spread : {7.0f, 3.5f})
				batch.Rect(x - spread, y - spread, w + 2 * spread, h + 2 * spread, ui::Colour{1, 0.36f + 0.4f * overheat, 0.08f + 0.5f * overheat, halo},
				           0, v0, 1, v1);
			batch.Draw(introPicture, ui::Blend::ADD);
			batch.Rect(x, y, w, h, colour, 0, v0, 1, v1);
			batch.Draw(introPicture, ui::Blend::BLEND);
		}
	}

	// the sparks: spiralling in to the letters, glinting on them, then thrown out by the burst and drawn to the menu
	int count = static_cast<int>(introPoints.size());
	for (int i = 0; i < count; i++) {
		const IntroPoint &point = introPoints[i];
		ui::Point on{pictureX + point.x * pictureW, pictureY + point.y * pictureH};
		bool ash = i % 10 < 3;
		if (burst < 0) {
			const float *window = INTRO_GATHER[point.line];
			float setOut = window[0] + (window[1] - window[0] - 0.75f) * Random(i, 1);
			float flight = 0.55f + 0.2f * Random(i, 2);
			float p = (t - setOut) / flight;
			if (p <= 0)
				continue;
			if (p >= 1) {
				// settled: a glint on the metal, more as it overheats
				float glint = 0.5f + 0.5f * std::sin(t * (3 + 5 * Random(i, 3)) + 6.28f * Random(i, 4));
				float strength = 0.12f + 0.3f * glint * glint + 0.6f * overheat;
				batch.Quad(on.x, on.y, 1.0f + 1.6f * overheat, 0, ui::Colour{1, 0.8f, 0.5f, strength});
				continue;
			}
			// from far off on every side, turning as it comes; three of it for its streak
			float angle = 6.28f * Random(i, 5), far = 430 + 220 * Random(i, 6);
			float fromX = centre.x + std::cos(angle) * far - on.x, fromY = centre.y + std::sin(angle) * far * 0.62f - on.y;
			float turn = (Random(i, 7) < 0.5f ? 2.6f : -2.6f);
			for (int trail = 0; trail < 3; trail++) {
				float e = std::clamp(p - trail * 0.035f, 0.0f, 1.0f);
				float left = (1 - e) * (1 - e) * (1 - e);
				ui::Point offset = Turn(fromX * left, fromY * left, turn * left);
				float alpha = (1 - trail * 0.3f) * std::min(1.0f, p * 6);
				batch.Quad(on.x + offset.x, on.y + offset.y, 7 - trail * 1.5f, 0, ui::Colour{1, 0.4f, 0.08f, 0.35f * alpha});
				batch.Quad(on.x + offset.x, on.y + offset.y, 2.2f - trail * 0.4f, 0, ui::Colour{1, 0.9f, 0.66f, alpha});
			}
			continue;
		}
		// thrown out from the middle of the letters, slowing in the air, then sinking and going out as the menu shows
		if (i % 2)
			continue;  // half of the sparks are enough in the air
		if (i % 10 < 3 && burst > 0.25f)
			continue;  // these are the ash, drawn after the embers, blended
		float dx = on.x - centre.x + 60 * (Random(i, 8) - 0.5f), dy = on.y - centre.y + 60 * (Random(i, 9) - 0.5f);
		float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
		float speed = 260 + 620 * Random(i, 10);
		float travelled = speed * (1 - std::exp(-2.6f * burst)) / 2.6f;
		float x = on.x + dx / length * travelled + 16 * std::sin(burst * (1.2f + 1.6f * Random(i, 11)) + i);
		float y = on.y + dy / length * travelled * 0.8f + (14 + 22 * Random(i, 12)) * burst * burst;
		// white from the burst, then ember orange, each going out in its own time
		float white = std::exp(-burst * 3.0f);
		float life = 1 - Smooth((burst - 0.9f - 1.2f * Random(i, 13)) / 1.1f);
		if (life <= 0)
			continue;
		float flicker = 0.7f + 0.3f * std::sin(t * (6 + 9 * Random(i, 3)) + 6.28f * Random(i, 4));
		float size = (1.5f + 2.2f * Random(i, 18)) * (1 + 1.5f * white);
		batch.Quad(x, y, size * 3.6f, 0, ui::Colour{1, 0.38f + 0.3f * white, 0.08f + 0.4f * white, 0.36f * flicker * life});
		batch.Quad(x, y, size, 0, ui::Colour{1, 0.8f + 0.2f * white, 0.5f + 0.5f * white, flicker * life});
	}
	batch.Draw(dot, ui::Blend::ADD);

	// the ash of the burst: grey flakes tumbling out with the embers and sinking
	if (burst > 0.25f) {
		for (int i = 0; i < count; i += 10) {
			for (int k = 0; k < 3; k++) {
				int id = i + k;
				if (id >= count)
					break;
				const IntroPoint &point = introPoints[id];
				float dx = point.x - 0.5f + 0.2f * (Random(id, 8) - 0.5f), dy = (point.y - 0.5f) * 0.5f + 0.2f * (Random(id, 9) - 0.5f);
				float length = std::max(0.05f, std::sqrt(dx * dx + dy * dy));
				float travelled = (200 + 420 * Random(id, 10)) * (1 - std::exp(-1.8f * burst)) / 1.8f;
				float fade = (1 - Smooth((burst - 1.5f) / 1.5f)) * Smooth((burst - 0.25f) / 0.3f);
				batch.Quad(centre.x + dx / length * travelled, centre.y + dy / length * travelled * 0.8f + 34 * burst * burst,
				           1.6f + 2.2f * Random(id, 18), burst * (2 + 4 * Random(id, 3)), ui::Colour{0.5f, 0.47f, 0.45f, 0.5f * fade});
			}
		}
		batch.Draw(dot, ui::Blend::BLEND);
	}

	// the light: a glow growing as the letters overheat, then the burst's, the whole screen white for a moment and
	// falling away through orange
	float light = burst >= 0 ? (burst < 0.1f ? 1.0f : std::exp(-(burst - 0.1f) * 3.2f)) : 0.22f * heating * heating;
	if (light > 0.01f) {
		float whiteness = burst >= 0 ? (burst < 0.1f ? 1.0f : std::exp(-(burst - 0.1f) * 4.5f)) : 0;
		ui::Colour colour{1, 0.55f + 0.45f * whiteness, 0.2f + 0.8f * whiteness, std::min(light, 1.0f)};
		// (added twice at its height: once leaves the dark parts of the screen short of white)
		if (whiteness > 0.5f)
			ui::FillDown(screen, colour, colour, ui::Blend::ADD);
		ui::FillDown(screen, colour, colour, ui::Blend::ADD);
	}
}

}  // namespace xui
