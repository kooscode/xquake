// xui_look.cpp -- the console menus' look: XODK's widgets in a Quake theme (rust and bone on dark iron), and the
// screen around them: a backdrop of riveted metal plates, a glowing title, a row of hints.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_local.hpp"
#include "xui_effects.hpp"
#include "xui_live.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

namespace xui {

namespace {

// The colours, Quake's: a blood red accent burning to a hot red-orange, steel and bone text, panels of black steel
const ui::Colour EMBER = ui::MakeColour(0x9A140E);
const ui::Colour EMBER_LIGHT = ui::MakeColour(0xC9302A);
const ui::Colour EMBER_PALE = ui::MakeColour(0xFFD9B8);
const ui::Colour EMBER_DARK = ui::MakeColour(0x5C0704);
const ui::Colour EMBER_DEEP = ui::MakeColour(0x1C0202);
const ui::Colour BONE = ui::MakeColour(0xDAD3C6);
const ui::Colour DUST = ui::MakeColour(0x8A8580);

constexpr float TITLE_TOP = 16;
constexpr float TITLE_HEIGHT = 34;
constexpr float LEGEND_HEIGHT = 34;

// OpenArena's own lettering (menu/art/font1_prop and font2_prop, as q3_ui's propMap and propMapB): x, y, width
const canvas::BitmapGlyph PROP_GLYPHS[] = {
	{0, 0, 0}, {11, 122, 7}, {154, 181, 14}, {55, 122, 17}, {79, 122, 18}, {101, 122, 23}, {153, 122, 18}, {9, 93, 7},
	{207, 122, 8}, {230, 122, 9}, {177, 122, 18}, {30, 152, 18}, {85, 181, 7}, {34, 93, 11}, {110, 181, 6}, {130, 152, 14},
	{22, 64, 17}, {41, 64, 12}, {58, 64, 17}, {78, 64, 18}, {98, 64, 19}, {120, 64, 18}, {141, 64, 18}, {204, 64, 16},
	{162, 64, 17}, {182, 64, 18}, {59, 181, 7}, {35, 181, 7}, {203, 152, 14}, {56, 93, 14}, {228, 152, 14}, {177, 181, 18},
	{28, 122, 22}, {5, 4, 18}, {27, 4, 18}, {48, 4, 18}, {69, 4, 17}, {90, 4, 13}, {106, 4, 13}, {121, 4, 18},
	{143, 4, 17}, {164, 4, 8}, {175, 4, 16}, {195, 4, 18}, {216, 4, 12}, {230, 4, 23}, {6, 34, 18}, {27, 34, 18},
	{48, 34, 18}, {68, 34, 18}, {90, 34, 17}, {110, 34, 18}, {130, 34, 14}, {146, 34, 18}, {166, 34, 19}, {185, 34, 29},
	{215, 34, 18}, {234, 34, 18}, {5, 64, 14}, {60, 152, 7}, {106, 151, 13}, {83, 152, 7}, {128, 122, 17}, {4, 152, 21},
	{134, 181, 5}, {5, 4, 18}, {27, 4, 18}, {48, 4, 18}, {69, 4, 17}, {90, 4, 13}, {106, 4, 13}, {121, 4, 18},
	{143, 4, 17}, {164, 4, 8}, {175, 4, 16}, {195, 4, 18}, {216, 4, 12}, {230, 4, 23}, {6, 34, 18}, {27, 34, 18},
	{48, 34, 18}, {68, 34, 18}, {90, 34, 17}, {110, 34, 18}, {130, 34, 14}, {146, 34, 18}, {166, 34, 19}, {185, 34, 29},
	{215, 34, 18}, {234, 34, 18}, {5, 64, 14}, {153, 152, 13}, {11, 181, 5}, {180, 152, 13}, {79, 93, 17},
};
// (each glyph trimmed to where its ink is, so a K or a W leaves no gap beside it)
const canvas::BitmapGlyph BANNER_CAPITALS[26] = {
	{11, 12, 32}, {51, 12, 26}, {85, 12, 26}, {120, 12, 28}, {156, 12, 21}, {183, 12, 21}, {208, 12, 31},
	{14, 55, 29}, {50, 55, 12}, {69, 55, 19}, {101, 55, 25}, {135, 55, 21}, {158, 55, 40}, {204, 55, 32},
	{14, 97, 28}, {49, 97, 28}, {82, 97, 28}, {118, 97, 30}, {155, 97, 26}, {185, 97, 24}, {213, 97, 30},
	{12, 139, 31}, {48, 139, 45}, {93, 139, 28}, {126, 139, 30}, {159, 139, 24},
};

std::optional<ui::Font> textFont;
std::optional<ui::Font> bannerFont;
std::optional<ui::Font> buttonFont;   // the banner capitals at a button's size

// A DDS of the game data as a compressed image
bool LoadDds(const char *path, xodk::graphics::image::CompressedImage *image)
{
	int length = 0;
	void *data = xe_ReadFile(path, &length);
	if (!data)
		return false;
	bool loaded = xodk::graphics::image::LoadDDSFromMemory(data, static_cast<size_t>(length), image) ==
	              xodk::graphics::image::LoadResult::SUCCESS;
	xe_FreeFile(data);
	return loaded;
}

std::optional<ui::Font> LoadPropFont(const char *path, const canvas::BitmapGlyph *glyphs, int count, int glyphHeight,
                                     int gap, int space, float height)
{
	xodk::graphics::image::CompressedImage picture;
	if (!LoadDds(path, &picture)) {
		xe_Print("ui: no font picture ");
		xe_Print(path);
		xe_Print("\n");
		return std::nullopt;
	}
	canvas::BitmapFont font{};
	font.glyphs = glyphs;
	font.glyphCount = count;
	font.firstCharacter = 32;
	font.glyphHeight = glyphHeight;
	font.gap = gap;
	font.spaceWidth = space;
	font.compressedPicture = &picture;
	return canvas::LoadBitmapFont(font, height);
}

// The levelshots shown lately, kept compressed on the GPU
struct Picture {
	std::string map;
	canvas::Texture *texture = nullptr;
	int usedAt = 0;
	int triedAt = 0;  // when it was last loaded (or tried)
};
std::vector<Picture> pictures;
constexpr size_t MAX_PICTURES = 8;

}  // namespace

void LoadLook()
{
	textFont = LoadPropFont("menu/art/font1_prop.dds", PROP_GLYPHS, static_cast<int>(std::size(PROP_GLYPHS)), 27, 3, 8, 14);
	// the banner font has capitals only: a to z are the same, the rest draw nothing
	static canvas::BitmapGlyph banner['z' - 32 + 1] = {};
	for (int c = 0; c < 26; c++) {
		banner['A' - 32 + c] = BANNER_CAPITALS[c];
		banner['a' - 32 + c] = BANNER_CAPITALS[c];
	}
	// "!" and the digits, drawn into the picture's empty rows from the other font (make_assets.py, BANNER_EXTRAS)
	banner['!' - 32] = canvas::BitmapGlyph{4, 182, 9};
	const canvas::BitmapGlyph digits[10] = {{16, 182, 23}, {42, 182, 16}, {61, 182, 23}, {87, 182, 24}, {114, 182, 25},
	                                        {142, 182, 24}, {169, 182, 24}, {196, 182, 21}, {220, 182, 23}, {4, 220, 24}};
	for (int d = 0; d < 10; d++)
		banner['0' - 32 + d] = digits[d];
	bannerFont = LoadPropFont("gfx/xquake/font_banner.dds", banner, static_cast<int>(std::size(banner)), 36, 4, 12, TITLE_HEIGHT);
	buttonFont = LoadPropFont("gfx/xquake/font_banner.dds", banner, static_cast<int>(std::size(banner)), 36, 7, 14, 19);
	if (textFont || bannerFont) {
		ui::Theme theme = ui::GetTheme();
		if (textFont)
			theme.font = *textFont;
		// the menus' buttons in the banner capitals
		if (buttonFont) {
			theme.ownButtonFont = true;
			theme.buttonFont = *buttonFont;
			theme.menuTextScale = 1;
		}
		ui::SetTheme(theme);
	}
}


const canvas::Texture *GetLevelshot(const std::string &map)
{
	return GetPicture("levelshots/" + map + ".dds");
}

const canvas::Texture *GetPicture(const std::string &path)
{
	const std::string &map = path;
	int now = GetMenus().realtime;
	for (Picture &picture : pictures) {
		if (picture.map == map) {
			// one that did not load is tried again a second later (the game data can be out of reach for a moment)
			if (!picture.texture && now - picture.triedAt >= 1000) {
				xodk::graphics::image::CompressedImage again;
				picture.triedAt = now;
				if (LoadDds(path.c_str(), &again))
					picture.texture = canvas::CreateCompressedTexture(again);
			}
			picture.usedAt = now;
			return picture.texture;
		}
	}
	xodk::graphics::image::CompressedImage image;
	canvas::Texture *texture = nullptr;
	if (LoadDds(path.c_str(), &image))
		texture = canvas::CreateCompressedTexture(image);
	if (pictures.size() >= MAX_PICTURES) {
		auto oldest = std::min_element(pictures.begin(), pictures.end(),
		                               [](const Picture &a, const Picture &b) { return a.usedAt < b.usedAt; });
		if (oldest->texture)
			canvas::DestroyTexture(oldest->texture);
		pictures.erase(oldest);
	}
	pictures.push_back(Picture{map, texture, now, now});
	return texture;
}

void FreePictures()
{
	for (Picture &picture : pictures)
		if (picture.texture)
			canvas::DestroyTexture(picture.texture);
	pictures.clear();
	FreeMenuArt();
}

void DrawLevelshot(const std::string &map, const ui::Rect &where)
{
	const canvas::Texture *texture = GetLevelshot(map);
	ui::FillDown(where, ui::MakeColour(0x000000), ui::MakeColour(0x140E0A));
	if (texture)
		canvas::DrawTexture(texture, where, ui::Colour{1, 1, 1, 1}, ui::Blend::BLEND);
	ui::StrokeRounded(ui::Inset(where, -1), 1, 1, ui::FadeColour(ui::GetTheme().metal, 0.8f));
}

namespace {
bool DrawSurface(const ui::Rect *where, float radius, ui::Surface surface, ui::SurfaceState state, void *);
}

ui::Theme QuakeTheme()
{
	ui::Theme theme = ui::PlainTheme();
	// the widgets' accent (a setting's value on its badge, slider fills, the chosen choice) a washed-out orange that
	// stands out on the dark red; the screens' own fire and iron keep their red (EMBER)
	theme.accent = ui::MakeColour(0xC07A48);
	// labels in the accent (a setting's value between its arrows, sections' headings): a warm light that reads on the
	// dark panels and on a lit row alike
	theme.accentLight = ui::MakeColour(0xF0C8A0);
	theme.accentPale = EMBER_PALE;
	theme.accentDark = ui::MakeColour(0x6A3E22);
	theme.accentDeep = ui::MakeColour(0x24140A);
	theme.textOnAccent = ui::MakeColour(0xFFF1E0);
	theme.text = BONE;
	theme.dimText = DUST;
	theme.warning = ui::MakeColour(0xE0B030);
	theme.error = ui::MakeColour(0xFF2A1A);
	theme.metal = ui::MakeColour(0x6C6A66);
	// black steel the backdrop's arenas show through
	theme.panelTop = ui::MakeColour(0x1B1A1A, 0.74f);
	theme.panelBottom = ui::MakeColour(0x080808, 0.86f);
	// unlit buttons of smoked steel, the arenas showing through
	theme.plateTop = ui::MakeColour(0x2A2726, 0.50f);
	theme.plateBottom = ui::MakeColour(0x121010, 0.62f);
	theme.track = ui::MakeColour(0x1E1C1B);
	theme.headingPlate = ui::MakeColour(0x0E0C0C);
	// square-cut iron, not glass
	theme.panelRadius = 2;
	theme.buttonRadius = 2;
	theme.glow = 1.0f;
	// iron and fire: the title draws the panels, dialogs, buttons and selection bars (DrawSurface)
	theme.drawSurface = DrawSurface;
	theme.drawSurfaceContext = nullptr;
	theme.buttonText = ui::MakeColour(0xD8CBB8);
	theme.litButtonText = ui::MakeColour(0xF4DCC8);
	// the lit plate marks the selected item: no arrow before its label
	theme.hideMenuChevron = true;
	theme.font = ui::Font::MODERN_DOS_8X16;
	theme.capitals = true;
	theme.background = ui::Background::NONE;
	theme.scanlines = false;
	theme.darkSides = true;
	return theme;
}

namespace {

// The backdrop's arenas: each levelshot in turn, slowly panning, fading into the next
struct Slideshow {
	std::vector<std::string> maps;
	int shown = -1;                       // into maps
	int following = 0;                    // the map next shows
	canvas::Texture *current = nullptr;
	canvas::Texture *next = nullptr;
	float startedAt = 0;
};
Slideshow slides;
constexpr float SLIDE_SECONDS = 9;
constexpr float FADE_SECONDS = 1.6f;

}  // namespace

canvas::Texture *LoadPicture(const std::string &path)
{
	xodk::graphics::image::CompressedImage image;
	return LoadDds(path.c_str(), &image) ? canvas::CreateCompressedTexture(image) : nullptr;
}

namespace {

canvas::Texture *logo = nullptr;

void FreeSlides()
{
	if (slides.current)
		canvas::DestroyTexture(slides.current);
	if (slides.next)
		canvas::DestroyTexture(slides.next);
	slides = Slideshow{};
}

// A picture panned across the screen: wider than it by a sixth, moving from one side to the other over its time
void DrawPanned(const canvas::Texture *texture, float progress, float alpha, bool leftward)
{
	ui::Rect screen = ui::GetScreenArea();
	float w = screen.w * 1.18f;
	float h = w * 3 / 4;
	float travel = (w - screen.w) * (leftward ? progress : 1 - progress);
	ui::Rect where{-travel, (screen.h - h) / 2 - 20 * progress, w, h};
	canvas::DrawTexture(texture, where, ui::Colour{1, 1, 1, alpha}, ui::Blend::BLEND);
}

void DrawEmbers()
{
	ui::Rect screen = ui::GetScreenArea();
	float t = ui::GetTime();
	for (int i = 0; i < 46; i++) {
		// each ember's own speed, place and size from its number
		float seed = std::fmod(i * 0.61803f, 1.0f);
		float speed = 18 + 34 * std::fmod(i * 0.37f, 1.0f);
		float rise = std::fmod(t * speed + seed * screen.h, screen.h * 0.8f);
		float x = std::fmod(seed * screen.w * 7.3f, screen.w) + 14 * std::sin(t * 0.9f + i);
		float y = screen.h - rise;
		float life = 1 - rise / (screen.h * 0.8f);
		float size = 0.8f + 1.4f * std::fmod(i * 0.29f, 1.0f);
		ui::FillCircle(x, y, size * 2.2f, ui::FadeColour(EMBER, 0.10f * life), ui::Blend::ADD);
		ui::FillCircle(x, y, size, ui::FadeColour(ui::MakeColour(0xFF7A3A), 0.75f * life), ui::Blend::ADD);
	}
}

}  // namespace

void DrawBackdrop()
{
	ui::Rect screen = ui::GetScreenArea();
	ui::FillDown(screen, ui::MakeColour(0x080707), ui::MakeColour(0x180808));

	// the arenas, one after another
	if (slides.maps.empty()) {
		for (int n = 0; n < xe_NumArenas(); n++) {
			std::string map = InfoValue(xe_ArenaInfo(n), "map");
			if (!map.empty())
				slides.maps.push_back(map);
		}
	}
	float now = ui::GetTime();
	if (!slides.maps.empty()) {
		if (slides.shown < 0) {
			slides.shown = static_cast<int>(static_cast<unsigned>(xe_Milliseconds()) % slides.maps.size());
			slides.current = LoadPicture("levelshots/" + slides.maps[slides.shown] + ".dds");
			slides.startedAt = now;
		}
		float age = now - slides.startedAt;
		// the next picture is loaded as the fade begins (passing maps without a levelshot)
		if (age > SLIDE_SECONDS - FADE_SECONDS && !slides.next) {
			int count = static_cast<int>(slides.maps.size());
			for (int tries = 0; tries < 4 && !slides.next; tries++) {
				slides.following = (slides.shown + 7 * (tries + 1)) % count;
				slides.next = LoadPicture("levelshots/" + slides.maps[slides.following] + ".dds");
			}
		}
		if (age > SLIDE_SECONDS) {
			if (slides.next) {
				if (slides.current)
					canvas::DestroyTexture(slides.current);
				slides.current = slides.next;
				slides.next = nullptr;
				slides.shown = slides.following;
			}
			slides.startedAt = now;
			age = 0;
		}
		bool leftward = slides.shown % 2 == 0;
		if (slides.current)
			DrawPanned(slides.current, age / SLIDE_SECONDS, 1, leftward);
		if (slides.next) {
			float fade = ui::SmoothStep((age - (SLIDE_SECONDS - FADE_SECONDS)) / FADE_SECONDS);
			DrawPanned(slides.next, 0, fade, !leftward);
		}
		// darkened and warmed, so the menus stand out
		ui::FillDown(screen, ui::MakeColour(0x050404, 0.60f), ui::MakeColour(0x120404, 0.48f));
	}

	// smoke rolling up the sides, a pit of fire along the bottom, embers and ash rising from it
	DrawSmokeBanks(1);
	DrawFireCurtain(1);
	DrawEmbersAndAsh(1.2f);
	// the top dark, so the title stands out
	ui::FillDown(ui::Rect{0, 0, screen.w, 90}, ui::MakeColour(0x000000, 0.6f), ui::MakeColour(0x000000, 0));
}

namespace {

// The fire of lit buttons and selection bars: the game's swirling lava and its animated flame
canvas::Texture *lava = nullptr;
constexpr int FLAME_FRAMES = 4;
canvas::Texture *flameFrames[FLAME_FRAMES] = {};
bool fireLoaded = false;

void LoadFire()
{
	if (fireLoaded && lava)
		return;
	fireLoaded = true;
	// the effects' repeating lava, shared (xui_effects.cpp)
	lava = const_cast<canvas::Texture *>(GetFireTexture());

}

void FreeFire()
{
	// the lava is the effects' to free
	lava = nullptr;
	for (canvas::Texture *&frame : flameFrames) {
		if (frame)
			canvas::DestroyTexture(frame);
		frame = nullptr;
	}
	fireLoaded = false;
}

// A textured rectangle: the part u0 to u1, v0 to v1 of texture, a colour at each corner
void DrawQuad(const canvas::Texture *texture, const ui::Rect &r, float u0, float v0, float u1, float v1,
              ui::Colour left, ui::Colour right, ui::Blend blend)
{
	canvas::Vertex vertices[4] = {
		{{r.x, r.y}, left, {u0, v0}},
		{{r.x + r.w, r.y}, right, {u1, v0}},
		{{r.x + r.w, r.y + r.h}, right, {u1, v1}},
		{{r.x, r.y + r.h}, left, {u0, v1}},
	};
	static const int indexes[6] = {0, 1, 2, 0, 2, 3};
	canvas::DrawGeometry(texture, vertices, 4, indexes, 6, blend);
}

// One flame: frame of the game's animated flame (textures/sfx/flame1-8), its base centred at x, base
void DrawFlame(const canvas::Texture *frame, float x, float base, float w, float h, bool flip, ui::Colour colour)
{
	// the flame fills the middle of its picture: drawn wide so its tongue is broad
	DrawQuad(frame, ui::Rect{x - w / 2, base - h, w, h}, flip ? 1.0f : 0.0f, 0, flip ? 0.0f : 1.0f, 1, colour, colour,
	         ui::Blend::ADD);
}

// A row of overlapping flames along r, each its own height, frame and flicker, so the row never looks even: width
// and height each, spaced at overlap of their width, their bases at base
void DrawFlameRow(const ui::Rect &r, float width, float height, float overlap, float base, ui::Colour colour, float t,
                  int salt)
{
	if (!flameFrames[0])
		return;
	float step = width * overlap;
	int count = static_cast<int>(r.w / step) + 2;
	for (int i = 0; i < count; i++) {
		float seed = std::fmod((i + salt * 13) * 0.61803f, 1.0f);
		float h = height * (0.7f + 0.45f * seed + 0.18f * std::sin(t * (3.1f + 2.3f * seed) + i * 1.9f));
		float w = width * (0.8f + 0.35f * std::fmod(seed * 3.7f, 1.0f));
		float x = r.x + (i - 0.5f) * step + step * 0.45f * (seed - 0.5f) + 2.5f * std::sin(t * 2.2f + i * 0.7f);
		x = std::clamp(x, r.x + w * 0.15f, r.x + r.w - w * 0.15f);
		int frame = (static_cast<int>(t * 12 + seed * 8) + i) % FLAME_FRAMES;
		DrawFlame(flameFrames[frame] ? flameFrames[frame] : flameFrames[0], x, base, w, h, (i + salt) % 2 == 1, colour);
	}
}

// Flames licking up the button's two ends
void DrawSideFlames(const ui::Rect &r, float t)
{
	if (!flameFrames[0])
		return;
	for (int side = 0; side < 2; side++) {
		for (int k = 0; k < 2; k++) {
			float h = r.h * (1.5f + 0.3f * std::sin(t * 4.0f + side * 2 + k));
			float x = side == 0 ? r.x + 4 + k * 8 : r.x + r.w - 4 - k * 8;
			int frame = (static_cast<int>(t * 12) + side * 3 + k * 5) % FLAME_FRAMES;
			DrawFlame(flameFrames[frame] ? flameFrames[frame] : flameFrames[0], x, r.y + r.h + 4, h * 0.9f, h,
			          side == 1, ui::Colour{1, 0.25f, 0.07f, 0.5f});
		}
	}
}

// A window of the lava wandering inside the picture (it never wraps), size wide of it
void DrawLava(const ui::Rect &r, float size, float speed, float phase, ui::Colour left, ui::Colour right)
{
	float uw = size;
	float vh = std::min(0.95f, size * r.h / r.w);
	float t = ui::GetTime() * speed + phase;
	float u0 = (1 - uw) * (0.5f + 0.5f * std::sin(t * 0.7f));
	float v0 = (1 - vh) * (0.5f + 0.5f * std::sin(t * 1.1f + 1.3f));
	DrawQuad(lava, r, u0, v0, u0 + uw, v0 + vh, left, right, ui::Blend::ADD);
}

bool panelsBare = false;

bool DrawSurface(const ui::Rect *where, float radius, ui::Surface surface, ui::SurfaceState state, void *)
{
	LoadFire();
	const ui::Rect r = *where;
	float t = ui::GetTime();
	float pulse = 0.65f + 0.35f * std::sin(t * 4.2f);
	(void)radius;

	switch (surface) {
	case ui::Surface::BUTTON:
		// a bevelled rusted plate with a rivet at each end; lit, its edge burning and fire inside it
		DrawPlate(r, state == ui::SurfaceState::LIT);
		return true;
	case ui::Surface::PANEL:
		// inside a screen's own big frame, a panel is only its contents; elsewhere a plain frame inside its rectangle
		if (!panelsBare)
			DrawPlainFrame(r, 6);
		return true;
	case ui::Surface::DIALOG:
		DrawFrame(r, 10);
		return true;
	case ui::Surface::TAB:
		// tabs are their labels alone; the chosen one stands on a burning plate as a menu's chosen item does
		if (state == ui::SurfaceState::LIT)
			DrawPlate(ui::Rect{r.x + 1, r.y + 1, r.w - 2, r.h - 2}, true, 1, false);
		return true;
	case ui::Surface::SELECTION_BAR:
		// the menus' own plate, its pointed ends and rivets, smouldering at half a lit button's fire, so a chosen row
		// looks as a chosen menu item does and what is written on it reads
		DrawPlate(ui::Rect{r.x, r.y + 2, r.w, r.h - 4}, true, 0.6f, false, true);
		return true;
	default:
		return false;
	}
}

}  // namespace

float DrawSpacedText(float x, float y, std::string_view text, ui::Colour colour, float spacing, bool banner)
{
	std::optional<ui::Font> font = banner && bannerFont ? bannerFont : textFont;
	char one[2] = {0, 0};
	float start = x;
	for (char c : text) {
		one[0] = c;
		if (font) {
			ui::DrawTextInFont(x, y, one, colour, 1, *font);
			x += ui::MeasureText(one, 1, *font) + spacing;
		} else {
			ui::DrawText(x, y, one, colour);
			x += ui::MeasureText(one) + spacing;
		}
	}
	return x - start - spacing;
}

float MeasureSpacedText(std::string_view text, float spacing, bool banner)
{
	std::optional<ui::Font> font = banner && bannerFont ? bannerFont : textFont;
	char one[2] = {0, 0};
	float width = 0;
	for (char c : text) {
		one[0] = c;
		width += (font ? ui::MeasureText(one, 1, *font) : ui::MeasureText(one)) + spacing;
	}
	return text.empty() ? 0 : width - spacing;
}

float GetBannerHeight()
{
	return TITLE_HEIGHT;
}

ui::Rect DrawScreenFrame(const ui::Rect &area)
{
	ui::Rect frame{area.x - 10, area.y - 6, area.w + 20, area.h + 12};
	DrawFrame(frame, 14);
	return ui::Inset(frame, 22);
}

void DrawSplitFrames(const ui::Rect &area, float leftShare, ui::Rect *leftInside, ui::Rect *rightInside)
{
	float gap = 24;
	ui::Rect whole{area.x - 10, area.y - 6, area.w + 20, area.h + 12};
	float leftW = (whole.w - gap) * leftShare;
	ui::Rect left{whole.x, whole.y, leftW, whole.h};
	ui::Rect right{whole.x + leftW + gap, whole.y, whole.w - leftW - gap, whole.h};
	DrawFrame(left);
	DrawFrame(right);
	*leftInside = ui::Inset(left, 24);
	*rightInside = ui::Inset(right, 24);
}

void DrawArenaDetails(const char *arena, const ui::Rect &room, bool largePicture)
{
	if (!arena)
		return;
	float y = room.y;
	float shotW = largePicture ? room.w : std::min(150.0f, room.w * 0.42f);
	float shotH = std::min(shotW * 3 / 4, room.h * 0.55f);
	shotW = shotH * 4 / 3;
	float x = room.x + (largePicture ? (room.w - shotW) / 2 : 0);
	DrawLevelshot(InfoValue(arena, "map"), ui::Rect{x, y, shotW, shotH});
	float tx = largePicture ? room.x : room.x + shotW + 12;
	float tw = room.x + room.w - tx;
	y = largePicture ? y + shotH + 12 : y;
	ui::AsWrittenScope asWritten;
	const ui::FittedText &title = ui::FitText(ui::UpperCase(ArenaTitle(arena)), tw, 1, 1, 2);
	y += ui::DrawFittedText(tx, y, title, ui::MakeColour(0xF4DCC8)) + 2;
	ui::DrawText(tx, y, ui::ShortenToWidth(InfoValue(arena, "map"), tw), ui::GetTheme().dimText);
	y += ui::GetTextHeight() + 8;
	std::string bots = InfoValue(arena, "bots");
	if (!bots.empty()) {
		ui::DrawText(tx, y, "OPPONENTS", ui::MakeColour(0xB03020));
		y += ui::GetTextHeight() + 2;
		const ui::FittedText &names = ui::FitText(ui::UpperCase(bots), tw, 1, 1, 2);
		ui::DrawFittedText(tx, y, names, ui::GetTheme().text);
	}
}

BarePanelsScope::BarePanelsScope()
	: before(panelsBare)
{
	panelsBare = true;
}

BarePanelsScope::~BarePanelsScope()
{
	panelsBare = before;
}

void DrawCentredLogo(float centreX, float top, float size)
{
	if (!logo)
		logo = LoadPicture("gfx/xquake/logo.dds");
	if (!logo)
		return;
	float x = centreX - size / 2;
	// the logo as drawn, over a shadow, a glow of its own fire breathing behind it
	float breath = 0.19f + 0.085f * std::sin(ui::GetTime() * 1.6f);
	for (float grow : {12.0f, 6.0f})
		canvas::DrawTexture(logo, ui::Rect{x - grow, top - grow, size + 2 * grow, size + 2 * grow},
		                    ui::FadeColour(ui::MakeColour(0xFF3A10), breath), ui::Blend::ADD);
	canvas::DrawTexture(logo, ui::Rect{x + 3, top + 4, size, size}, ui::MakeColour(0x000000, 0.75f), ui::Blend::BLEND);
	canvas::DrawTexture(logo, ui::Rect{x, top, size, size}, ui::Colour{0.85f, 0.85f, 0.85f, 1}, ui::Blend::BLEND);
}

void DrawLevelshotPicture(const std::string &path, const ui::Rect &where)
{
	// cached as levelshots are, under the picture's own path
	const canvas::Texture *texture = GetPicture(path);
	ui::FillDown(where, ui::MakeColour(0x000000), ui::MakeColour(0x140E0A));
	if (texture)
		canvas::DrawTexture(texture, where, ui::Colour{1, 1, 1, 1}, ui::Blend::BLEND);
	ui::StrokeRounded(ui::Inset(where, -1), 1, 1.5f, ui::MakeColour(0x8A6A54, 0.8f));
}

void DrawLogoTitle()
{
	ui::Rect screen = ui::GetScreenArea();
	float size = 64;
	float x = 30;
	if (!logo)
		logo = LoadPicture("gfx/xquake/logo.dds");
	if (logo) {
		float breath = 0.25f + 0.1f * std::sin(ui::GetTime() * 2.0f);
		for (float grow : {6.0f, 3.0f})
			canvas::DrawTexture(logo, ui::Rect{x - grow, TITLE_TOP - 8 - grow, size + 2 * grow, size + 2 * grow},
			                    ui::FadeColour(EMBER, breath), ui::Blend::ADD);
		canvas::DrawTexture(logo, ui::Rect{x, TITLE_TOP - 8, size, size}, ui::Colour{1, 1, 1, 1}, ui::Blend::BLEND);
		x += size + 12;
	}
	if (bannerFont) {
		for (float dx : {-1.5f, 1.5f})
			for (float dy : {-1.5f, 1.5f})
				ui::DrawTextInFont(x + dx, TITLE_TOP + 4 + dy, "XQUAKE", ui::FadeColour(EMBER, 0.22f), 1, *bannerFont);
		ui::DrawTextInFont(x, TITLE_TOP + 4, "XQUAKE", EMBER_LIGHT, 1, *bannerFont);
	} else {
		ui::DrawGlowingText(x, TITLE_TOP + 4, "XQUAKE", EMBER_LIGHT, ui::FadeColour(EMBER, 0.6f), 2);
	}
	float lineY = TITLE_TOP + TITLE_HEIGHT + 6;
	ui::FillAcross(ui::Rect{x, lineY, screen.w - x - 36, 2}, ui::FadeColour(EMBER, 0.9f), ui::FadeColour(EMBER, 0));
}

void DrawForegroundAir()
{
	// a thin smoke and the nearest embers drifting in front of the panels
	DrawSmokeBanks(1, true);
	DrawEmbersAndAsh(1, true);
}

void DrawVeil(float alpha)
{
	ui::Rect screen = ui::GetScreenArea();
	ui::FillDown(screen, ui::MakeColour(0x000000, alpha), ui::MakeColour(0x0A0503, alpha + 0.15f));
}

void DrawScreenTitle(std::string_view title, std::string_view subtitle)
{
	ui::Rect screen = ui::GetScreenArea();
	float x = 36;
	float width;
	// in the banner capitals when it has every letter, with a glow behind them
	bool banner = bannerFont.has_value();
	for (char c : title)
		banner = banner && (c == ' ' || c == '!' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'));
	if (banner) {
		for (float dx : {-1.5f, 1.5f})
			for (float dy : {-1.5f, 1.5f})
				ui::DrawTextInFont(x + dx, TITLE_TOP + dy, title, ui::FadeColour(EMBER, 0.22f), 1, *bannerFont);
		ui::DrawTextInFont(x, TITLE_TOP, title, EMBER_LIGHT, 1, *bannerFont);
		width = ui::MeasureText(title, 1, *bannerFont);
	} else {
		ui::DrawGlowingText(x, TITLE_TOP, title, EMBER_LIGHT, ui::FadeColour(EMBER, 0.6f), 2);
		width = ui::MeasureText(title, 2);
	}
	float lineY = TITLE_TOP + TITLE_HEIGHT + 6;
	ui::FillAcross(ui::Rect{x, lineY, screen.w - 2 * x, 2}, ui::FadeColour(EMBER, 0.9f), ui::FadeColour(EMBER, 0));
	if (!subtitle.empty())
		ui::DrawText(x + width + 16, TITLE_TOP + TITLE_HEIGHT - ui::GetTextHeight() - 2, subtitle, DUST);
}

void DrawLiveCorner()
{
	xbl::State state = xbl::GetState();
	bool in = state == xbl::State::SIGNED_IN;
	float right = ui::GetScreenArea().w - 36;
	float y = TITLE_TOP + 2;
	auto draw = [&](const std::string &text, ui::Colour colour) {
		ui::DrawText(right - ui::MeasureText(text), y, text, colour);
		y += ui::GetTextHeight() + 4;
	};
	ui::AsWrittenScope asWritten;
	int waiting = in ? xbl::Waiting() : 0;
	draw(waiting ? "LIVE - " + std::to_string(waiting) + " NEW" : std::string("LIVE"),
	     waiting ? ui::MakeColour(0xE8A040) : in ? EMBER_LIGHT : ui::GetTheme().dimText);
	if (in)
		draw("(" + xbl::Gamertag() + (xbl::Domain().empty() ? "" : "@" + xbl::Domain()) + ")", ui::GetTheme().text);
	else
		draw(state == xbl::State::SIGNING_IN ? "(SIGNING IN...)" : "(INACTIVE)", ui::GetTheme().dimText);
}

ui::Rect GetContentArea()
{
	ui::Rect screen = ui::GetScreenArea();
	float top = TITLE_TOP + TITLE_HEIGHT + 20;
	return ui::Rect{36, top, screen.w - 72, screen.h - top - LEGEND_HEIGHT - 12};
}

void DrawLegend(std::initializer_list<ui::Hint> hints)
{
	ui::Rect screen = ui::GetScreenArea();
	float y = screen.h - LEGEND_HEIGHT;
	ui::FillDown(ui::Rect{0, y - 6, screen.w, LEGEND_HEIGHT + 6}, ui::MakeColour(0x000000, 0), ui::MakeColour(0x000000, 0.6f));
	ui::DrawHints(36, y + 4, hints);
}

ui::Hint HintA(const char *label)
{
	return ui::Hint{ui::GamepadGlyph(Button::A), label};
}

ui::Hint HintB(const char *label)
{
	return ui::Hint{ui::GamepadGlyph(Button::B), label};
}

ui::Hint HintX(const char *label)
{
	return ui::Hint{ui::GamepadGlyph(Button::X), label};
}

ui::Hint HintY(const char *label)
{
	return ui::Hint{ui::GamepadGlyph(Button::Y), label};
}

void FreeMenuArt()
{
	FreeEffects();
	FreeSlides();
	FreeFire();
	if (logo)
		canvas::DestroyTexture(logo);
	logo = nullptr;
}

void FreeLook()
{
	FreePictures();
	textFont.reset();
	bannerFont.reset();
	buttonFont.reset();
}

}  // namespace xui
