// xui_local.hpp -- the console's menus: what their files share. The menus are XODK's widgets (xodk::ui) drawn over the
// finished frame; the engine is reached through xui_engine.h only.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#pragma once

#include <xodk.hpp>

#include <string>
#include <vector>

#include "xui_engine.h"

namespace xui {

namespace ui = xodk::ui;
namespace canvas = xodk::graphics::canvas;
using Button = xodk::input::gamepad::Button;

// The screens. The menus keep a stack of them: B goes back to the one under.
enum class ScreenId {
	MAIN,
	CAMPAIGN,
	SKILL,
	SKIRMISH,
	MULTIPLAYER,
	LAN,
	LIVE_SIGN_IN,
	LIVE,
	LIVE_GAMES,
	LIVE_FRIENDS,
	LIVE_CHAT,
	LIVE_COMPOSE,
	OPTIONS,
	PLAYER,
	INGAME,
	POSTGAME,
};

// A screen: draws itself into the frame and takes the presses meant for it.
class Screen {
public:
	virtual ~Screen() = default;
	// The screen is shown (again): it reads the settings it shows.
	virtual void Enter() {}
	virtual void Draw() = 0;
	virtual void Press(Button button, bool repeat) = 0;
	// Whether the game's frame is hidden under it (the menus away from a game).
	virtual bool Fullscreen() const { return true; }
	// Whether its on-screen keyboard is up: then BACK and START are the keyboard's (else BACK is B)
	virtual bool Typing() const { return false; }
};

// The menus' state, shared by every screen (xui_main.cpp).
struct Menus {
	bool open = false;            // the widgets are open over the window
	bool active = false;          // a screen is up
	std::vector<ScreenId> stack;  // the screens shown, the top one last
	int realtime = 0;
	int connectScreen = 0;        // the engine asked for the connect screen this frame: 1 over nothing, 2 over the cgame's
};

Menus &GetMenus();

// The screens' stack.
void Push(ScreenId id);
void Pop();                       // back to the screen under; leaving the last closes the menus (in a game)
void Replace(ScreenId id);        // the top screen swapped for another
void CloseMenus();                // back to the game
Screen &GetScreen(ScreenId id);

// The screen's colour depth: 32 bits for the menus away from a game (no dithering), 16 for the game (ui_menuColours
// 32; 0 leaves it alone). A change restarts the video, which restarts the menus too.
void UseMenuColours(bool menus);
bool MenuColoursPending();
// command (a map, a connect) after the screen is put back to the game's colour depth
void StartGame(const char *command);

// Sounds of the menus: the game's own.
enum class Sound { MOVE, SELECT, BACK, BUZZ };
void Play(Sound sound);

// --- The look (xui_look.cpp)

ui::Theme QuakeTheme();
// OpenArena's lettering in the theme (after the widgets open), and freed again
void LoadLook();
void FreeLook();
// A map's levelshot, kept compressed on the GPU while it is among the last few shown (null when it has none)
const canvas::Texture *GetLevelshot(const std::string &map);
// Every picture of the menus freed (the levelshots, the backdrop's, the logo, the fire), for the game's memory
void FreePictures();
void FreeMenuArt();
// The levelshot in where, framed (dark when the map has none)
void DrawLevelshot(const std::string &map, const ui::Rect &where);
// The full-screen backdrop behind menus away from a game: dark metal plates, rivets, a glow from below.
void DrawBackdrop();
// The air in front of a screen drawn over the backdrop: thin smoke and near embers over its panels
void DrawForegroundAir();
// A picture of the game data (a DDS), kept compressed on the GPU; null when missing
canvas::Texture *LoadPicture(const std::string &path);
bool GameSeen();  // a game has run since the console started
// Text with spacing more units between its letters, in the banner capitals (banner) or the text font; returns its width
float DrawSpacedText(float x, float y, std::string_view text, ui::Colour colour, float spacing, bool banner);
float MeasureSpacedText(std::string_view text, float spacing, bool banner);
float GetBannerHeight();
// The main menu's thick riveted frame round area (a little past it); returns the room inside it to lay out in
ui::Rect DrawScreenFrame(const ui::Rect &area);
// Two of the main menu's frames side by side over area, the left leftShare of its width; the rooms inside them
void DrawSplitFrames(const ui::Rect &area, float leftShare, ui::Rect *leftInside, ui::Rect *rightInside);
// An arena's levelshot, name, map and opponents in room: the picture across the top (largePicture) or at the left
void DrawArenaDetails(const char *arena, const ui::Rect &room, bool largePicture);
// While one lives, panels the widgets draw (DrawTabs' body, DrawPanel) draw no frame: the screen drew its own round them
class BarePanelsScope {
public:
	BarePanelsScope();
	~BarePanelsScope();
	BarePanelsScope(const BarePanelsScope &) = delete;
	BarePanelsScope &operator=(const BarePanelsScope &) = delete;

private:
	bool before;
};
// OpenArena's logo centred at centreX, its top at top, size units square, glowing
void DrawCentredLogo(float centreX, float top, float size);
// A picture of the game data (a DDS path) in where, framed; cached as levelshots are
const canvas::Texture *GetPicture(const std::string &path);
void DrawLevelshotPicture(const std::string &path, const ui::Rect &where);
// The main screen's heading: OpenArena's logo and name
void DrawLogoTitle();
// At the top right, over every screen of the menus: LIVE, over the gamertag signed in and its service, or that none is
void DrawLiveCorner();
// The screen's heading at the top: title in large glowing letters, and a line under it.
void DrawScreenTitle(std::string_view title, std::string_view subtitle = {});
// The game behind the in-game menus, darkened.
void DrawVeil(float alpha = 0.55f);
// The hints row at the bottom of the screen.
void DrawLegend(std::initializer_list<ui::Hint> hints);
// The area between the title and the legend.
ui::Rect GetContentArea();

// Hints for common buttons
ui::Hint HintA(const char *label);
ui::Hint HintB(const char *label);
ui::Hint HintX(const char *label);
ui::Hint HintY(const char *label);

// --- Game helpers (xui_gamedata.cpp)

// The arenas (maps) for a game type (FFA, TOURNAMENT, TEAM, CTF and OpenArena's), as their info strings.
enum class GameType { FFA = 0, TOURNAMENT = 1, SINGLE_PLAYER = 2, TEAM = 3, CTF = 4, ONE_FLAG = 5, OBELISK = 6,
	HARVESTER = 7, ELIMINATION = 8, CTF_ELIMINATION = 9, LMS = 10, DOUBLE_D = 11, DOMINATION = 12 };
const char *GameTypeName(GameType type);
bool IsTeamGame(GameType type);
std::vector<const char *> ArenasFor(GameType type);
std::string ArenaTitle(const char *info);   // its long name, or its map's name
std::string InfoValue(const char *info, const char *key);
std::string CleanName(std::string_view name);   // without Quake's colour codes (^1)

}  // namespace xui
