// xui_main.cpp -- the console's menus: the module's entry points (XUI_*, called by xui_engine.c), the stack of screens,
// the controller's presses (with held directions repeating), and the frame drawn over the game's just before the swap.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_local.hpp"
#include "xui_screens.hpp"
#include "xui_effects.hpp"
#include "xui_live.hpp"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace xui {

namespace {

Menus menus;

// The screens, made once
struct Screens {
	MainScreen main;
	CampaignScreen campaign;
	SkillScreen skill;
	SkirmishScreen skirmish;
	MultiplayerScreen multiplayer;
	LanScreen lan;
	LiveSignInScreen liveSignIn;
	LiveScreen live;
	LiveGamesScreen liveGames;
	LiveFriendsScreen liveFriends;
	LiveChatScreen liveChat;
	LiveComposeScreen liveCompose;
	OptionsScreen options;
	PlayerScreen player;
	InGameScreen ingame;
	PostgameScreen postgame;
};
std::unique_ptr<Screens> screens;

// A held direction repeats as SDK's gamepad events do (gamepad::SetRepeat 400, 60)
constexpr int REPEAT_DELAY = 400;
constexpr int REPEAT_INTERVAL = 60;
struct Held {
	bool down = false;
	int nextRepeat = 0;
};
Held held[XUI_BUTTON_RIGHT_THUMB + 1];

Button ToGamepad(xuiButton_t button)
{
	switch (button) {
	case XUI_BUTTON_UP: return Button::DPAD_UP;
	case XUI_BUTTON_DOWN: return Button::DPAD_DOWN;
	case XUI_BUTTON_LEFT: return Button::DPAD_LEFT;
	case XUI_BUTTON_RIGHT: return Button::DPAD_RIGHT;
	case XUI_BUTTON_A: return Button::A;
	case XUI_BUTTON_B: return Button::B;
	case XUI_BUTTON_X: return Button::X;
	case XUI_BUTTON_Y: return Button::Y;
	case XUI_BUTTON_LEFT_SHOULDER: return Button::WHITE;
	case XUI_BUTTON_RIGHT_SHOULDER: return Button::BLACK;
	case XUI_BUTTON_LEFT_TRIGGER: return Button::LEFT_TRIGGER;
	case XUI_BUTTON_RIGHT_TRIGGER: return Button::RIGHT_TRIGGER;
	case XUI_BUTTON_START: return Button::START;
	case XUI_BUTTON_BACK: return Button::BACK;
	case XUI_BUTTON_LEFT_THUMB: return Button::LEFT_THUMB;
	case XUI_BUTTON_RIGHT_THUMB: return Button::RIGHT_THUMB;
	default: return Button::BACK;
	}
}

bool Repeats(xuiButton_t button)
{
	return button == XUI_BUTTON_UP || button == XUI_BUTTON_DOWN || button == XUI_BUTTON_LEFT || button == XUI_BUTTON_RIGHT;
}

void PressTop(xuiButton_t button, bool repeat)
{
	if (!menus.active || menus.stack.empty())
		return;
	Screen &screen = GetScreen(menus.stack.back());
	Button pressed = ToGamepad(button);
	// BACK goes back as B does, except on the keyboard (where it cancels and B deletes)
	if (pressed == Button::BACK && !screen.Typing())
		pressed = Button::B;
	screen.Press(pressed, repeat);
}

// The cvars the menus and the game's single player code share (q3_ui registered them)
void RegisterCvars()
{
	for (int n = 1; n <= 5; n++) {
		char name[16];
		std::snprintf(name, sizeof(name), "g_spScores%d", n);
		xe_CvarCreate(name, "", 1);
	}
	xe_CvarCreate("xbl_auto", "", 0);
	xe_CvarCreate("xbl_log", "0", 0);
	xe_CvarCreate("xbl_autoBots", "0", 0);
	xe_CvarCreate("xbl_devDns", "", 0);   // a developer's override, never saved: the console's settings pick the service
	xe_CvarCreate("xbl_nameBefore", "", 1);
	xe_CvarCreate("xbl_autoSignIn", "", 1);   // the accounts that sign in when xquake starts, "gamertag@domain;..."
	xe_CvarCreate("g_spAwards", "", 1);
	xe_CvarCreate("g_spVideos", "", 1);
	xe_CvarCreate("g_spSkill", "2", 1);
	xe_CvarCreate("ui_spSelection", "", 0);
	xe_CvarCreate("ui_singlePlayerActive", "0", 0);
	// the menus' own choices, kept between runs
	xe_CvarCreate("ui_skirmishGametype", "0", 1);
	xe_CvarCreate("ui_skirmishMap", "", 1);
	xe_CvarCreate("ui_skirmishBots", "4", 1);
	xe_CvarCreate("ui_skirmishBotSkill", "3", 1);
	xe_CvarCreate("ui_skirmishFraglimit", "20", 1);
	xe_CvarCreate("ui_skirmishTimelimit", "10", 1);
	xe_CvarCreate("ui_skirmishCapturelimit", "8", 1);
	xe_CvarCreate("ui_padLayout", "modern", 1);
	// not saved: a test that turns it off (ui_menuColours 0) leaves the next start with the menus in 32 bits
	xe_CvarCreate("ui_menuColours", "32", 0);
	xe_CvarCreate("ui_openCampaign", "0", 0);
	xe_CvarCreate("ui_intro", "1", 1);  // the intro when the console starts
	xe_CvarCreate("ui_introSpeed", "1", 0);
	// Settings the console's menus change once in a player's saved config (ui_settingsVersion):
	// 1: players' models are loaded as they join (cg_deferPlayers 0). A skirmish adds its bots just after the map, so
	//    the game's deferring drew every bot in the player's own model until the player died.
	xe_CvarCreate("ui_settingsVersion", "0", 1);
	// 2: the field of view is 110 on the console; a config still at OpenArena's 90 moves to it (one chosen stays)
	if (xe_CvarInteger("ui_settingsVersion") < 1) {
		xe_CvarSet("cg_deferPlayers", "0");
		xe_CvarSet("ui_settingsVersion", "1");
	}
	if (xe_CvarInteger("ui_settingsVersion") < 2) {
		if (xe_CvarInteger("cg_fov") == 90)
			xe_CvarSet("cg_fov", "110");
		xe_CvarSet("ui_settingsVersion", "2");
	}
	// an earlier build kept the game's frame rate limit here while it set com_maxfps to the menus' 30 (which a
	// saved config kept): put the game's back (the menus' limit is com_maxfpsMenu now)
	xe_CvarCreate("ui_gameMaxfps", "", 1);
	if (*xe_CvarString("ui_gameMaxfps")) {
		if (xe_CvarInteger("com_maxfps") == 30)
			xe_CvarSet("com_maxfps", xe_CvarString("ui_gameMaxfps"));
		xe_CvarSet("ui_gameMaxfps", "");
	} else if (xe_CvarInteger("com_maxfps") == 30) {
		xe_CvarSet("com_maxfps", "85");
	}
	// a model saved with a doubled slash by an earlier build of the player screen ("assassin//red")
	for (const char *name : {"model", "headmodel"}) {
		std::string value = xe_CvarString(name);
		bool changed = false;
		for (size_t at; (at = value.find("//")) != std::string::npos; changed = true)
			value.erase(at, 1);
		if (changed)
			xe_CvarSet(name, value.c_str());
	}
}

void DrawConnectScreen(bool overCgame)
{
	ui::Rect screen = ui::GetScreenArea();
	char info[1024];
	std::string mapTitle;
	if (xe_ServerInfoString(info, sizeof(info))) {
		std::string map = InfoValue(info, "mapname");
		const char *arena = xe_ArenaInfoByMap(map.c_str());
		mapTitle = arena ? ArenaTitle(arena) : map;
	}

	if (!overCgame) {
		DrawBackdrop();
		DrawScreenTitle("CONNECTING");
		ui::Rect room = DrawScreenFrame(ui::Rect{screen.w / 2 - 240, screen.h / 2 - 76, 480, 152});
		ui::Panel panel{room, room.x, room.y, room.w, room.y + room.h};
		{
			ui::AsWrittenScope asWritten;
			ui::DrawCentredText(screen.w / 2, panel.y + 4, ui::ShortenToWidth(CleanName(xe_ServerName()), panel.width), ui::MakeColour(0xF4DCC8));
		}
		const char *state = "";
		switch (xe_ConnectionState()) {
		case XE_CA_CONNECTING: state = "AWAITING CONNECTION"; break;
		case XE_CA_CHALLENGING: state = "AWAITING CHALLENGE"; break;
		case XE_CA_CONNECTED: state = "AWAITING GAME STATE"; break;
		default: break;
		}
		ui::DrawCentredText(screen.w / 2, panel.y + 34, state, ui::GetTheme().text);
		char file[256];
		int count = 0, size = 0;
		if (xe_DownloadProgress(file, sizeof(file), &count, &size) && size > 0)
			ui::DrawProgressBar(ui::Rect{panel.x, panel.y + 64, panel.width, 10}, static_cast<float>(count) / size);
		else if (*xe_ConnectMessage()) {
			ui::AsWrittenScope asWritten;
			ui::DrawCentredText(screen.w / 2, panel.y + 64, ui::ShortenToWidth(CleanName(xe_ConnectMessage()), panel.width), ui::GetTheme().dimText);
		}
		DrawLegend({HintB("CANCEL")});
		return;
	}

	// over the cgame's own loading screen: only a strip saying what loads
	if (!mapTitle.empty()) {
		ui::FillDown(ui::Rect{0, screen.h - 44, screen.w, 44}, ui::MakeColour(0x000000, 0), ui::MakeColour(0x000000, 0.7f));
		ui::AsWrittenScope asWritten;
		ui::DrawText(36, screen.h - 30, mapTitle, ui::GetTheme().accentLight);
	}
}

}  // namespace

Menus &GetMenus()
{
	return menus;
}

Screen &GetScreen(ScreenId id)
{
	switch (id) {
	case ScreenId::MAIN: return screens->main;
	case ScreenId::CAMPAIGN: return screens->campaign;
	case ScreenId::SKILL: return screens->skill;
	case ScreenId::SKIRMISH: return screens->skirmish;
	case ScreenId::MULTIPLAYER: return screens->multiplayer;
	case ScreenId::LAN: return screens->lan;
	case ScreenId::LIVE_SIGN_IN: return screens->liveSignIn;
	case ScreenId::LIVE: return screens->live;
	case ScreenId::LIVE_GAMES: return screens->liveGames;
	case ScreenId::LIVE_FRIENDS: return screens->liveFriends;
	case ScreenId::LIVE_CHAT: return screens->liveChat;
	case ScreenId::LIVE_COMPOSE: return screens->liveCompose;
	case ScreenId::OPTIONS: return screens->options;
	case ScreenId::PLAYER: return screens->player;
	case ScreenId::INGAME: return screens->ingame;
	case ScreenId::POSTGAME: return screens->postgame;
	}
	return screens->main;
}

void Push(ScreenId id)
{
	menus.stack.push_back(id);
	menus.active = true;
	xe_SetMenuActive(1);
	GetScreen(id).Enter();
}

void Pop()
{
	if (!menus.stack.empty())
		menus.stack.pop_back();
	if (menus.stack.empty()) {
		// away from a game the main screen is always there
		if (xe_ConnectionState() < XE_CA_CONNECTING) {
			Push(ScreenId::MAIN);
			return;
		}
		CloseMenus();
		return;
	}
	GetScreen(menus.stack.back()).Enter();
}

void Replace(ScreenId id)
{
	if (!menus.stack.empty())
		menus.stack.pop_back();
	Push(id);
}

void CloseMenus()
{
	menus.stack.clear();
	menus.active = false;
	xe_SetMenuActive(0);
	xe_CvarSet("cl_paused", "0");
	// the levelshots' memory goes back to the game
	FreePictures();
	for (Held &h : held)
		h.down = false;
}

// Whether the screen is not yet in the menus' colours (a restart into them is about to come)
bool MenuColoursPending()
{
	return xe_CvarInteger("ui_menuColours") == 32 && (xe_CvarInteger("r_colorbits") != 32 || xe_CvarInteger("r_sceneBits") != 32);
}

void UseMenuColours(bool forMenus)
{
	int menuBits = xe_CvarInteger("ui_menuColours");
	if (menuBits != 32)
		return;
	int bits = forMenus ? 32 : 16;
	if (xe_CvarInteger("r_colorbits") == bits && xe_CvarInteger("r_sceneBits") == bits)
		return;
	// Back to the menus the sound restarts with the video (snd_restart does both): the sounds a game's players brought
	// (each model has its own) are kept until then, and with seven bots they left too little memory for the menus'
	// 32 bits and textures
	char command[96];
	std::snprintf(command, sizeof(command), "set r_colorbits %d\nset r_sceneBits %d\n%s\n", bits, bits,
	              forMenus ? "snd_restart" : "vid_restart");
	xe_Command(command);
}

// When a game was asked for (StartGame), at the menus' clock: until it runs, the restart into the game's colours (which
// passes through the main menu) must not put the menus' settings back. Kept outside the menus' state, which a video
// restart sets up again. -1: none.
int startingGameSince = -1;
// A game ran since the menus last showed themselves whole (their wait says LEAVING THE GAME, not LOADING)
bool fromGame = false;
bool gameSeen = false;  // a game has run since the console started
constexpr int STARTING_GAME_PATIENCE = 20000;

bool GameSeen()
{
	return gameSeen;
}

bool StartingGame()
{
	if (startingGameSince < 0)
		return false;
	// it runs (or connects), or it never came: the main menu is the menus' again
	if (xe_ConnectionState() >= XE_CA_CONNECTING || menus.realtime - startingGameSince > STARTING_GAME_PATIENCE) {
		startingGameSince = -1;
		return false;
	}
	return true;
}

void StartGame(const char *command)
{
	startingGameSince = menus.realtime;
	UseMenuColours(false);
	xe_Command(command);
}

void Play(Sound sound)
{
	switch (sound) {
	case Sound::SELECT: xe_PlaySound("sound/misc/menu1.wav"); break;
	case Sound::MOVE: xe_PlaySound("sound/misc/menu2.wav"); break;
	case Sound::BACK: xe_PlaySound("sound/misc/menu3.wav"); break;
	case Sound::BUZZ: xe_PlaySound("sound/misc/menu4.wav"); break;
	}
}

}  // namespace xui

using namespace xui;

extern "C" {

static ui::Toast toast;
static xbl::Arrival toastArrival = xbl::Arrival::NONE;
constexpr float TOAST_SECONDS = 5;

void XUI_Init(int inGameLoad)
{
	(void)inGameLoad;
	RegisterCvars();
	xe_LoadGameInfo();
	screens = std::make_unique<Screens>();
	menus = Menus{};
	menus.open = ui::OpenOverlay(QuakeTheme());
	if (!menus.open)
		xe_Print("ui: XODK's widgets could not open over the window\n");
	else {
		LoadLook();
		if (!toast.text.empty())
			ui::ShowToast(toast, std::string(toast.text), TOAST_SECONDS);   // the widgets' clock starts anew
		xe_Print("ui: the console's menus (XODK widgets)\n");
	}
}

void XUI_Shutdown(void)
{
	menus.stack.clear();
	menus.active = false;
	screens.reset();
	if (menus.open) {
		FreeLook();
		ui::Close();
	}
	menus.open = false;
}

void XUI_Button(xuiButton_t button, int down, int repeat)
{
	Held &h = held[button];
	h.down = down != 0;
	if (!down)
		return;
	h.nextRepeat = menus.realtime + REPEAT_DELAY;
	PressTop(button, repeat != 0);
}

void XUI_Refresh(int realtime)
{
	menus.realtime = realtime;
	(void)StartingGame();
	if (xe_ConnectionState() == XE_CA_ACTIVE) {
		fromGame = true;
		gameSeen = true;
	}
	// held directions repeat
	for (int b = 0; b <= XUI_BUTTON_RIGHT_THUMB; b++) {
		Held &h = held[b];
		if (h.down && Repeats(static_cast<xuiButton_t>(b)) && realtime >= h.nextRepeat) {
			h.nextRepeat = realtime + REPEAT_INTERVAL;
			PressTop(static_cast<xuiButton_t>(b), true);
		}
	}
	// a game ended with an error, or the connection dropped: the main screen comes back by itself
	if (!menus.active && xe_ConnectionState() <= XE_CA_DISCONNECTED)
		XUI_SetActiveMenu(XUI_MENU_MAIN);
}

int XUI_IsFullscreen(void)
{
	return menus.active && !menus.stack.empty() && GetScreen(menus.stack.back()).Fullscreen();
}

void XUI_SetActiveMenu(xuiMenu_t menu)
{
	switch (menu) {
	case XUI_MENU_NONE:
		CloseMenus();
		return;
	case XUI_MENU_MAIN:
		menus.stack.clear();
		Push(ScreenId::MAIN);
		// away from a game the menus are drawn in 32 bits
		if (xe_ConnectionState() <= XE_CA_DISCONNECTED && !StartingGame()) {
			bool restarting = MenuColoursPending();
			UseMenuColours(true);
			// a campaign arena left for the campaign: open it, once the video is in its menus' colours
			if (!restarting && xe_CvarInteger("ui_openCampaign")) {
				xe_CvarSet("ui_openCampaign", "0");
				Push(ScreenId::CAMPAIGN);
			}
		}
		return;
	case XUI_MENU_INGAME:
		xe_CvarSet("cl_paused", "1");
		menus.stack.clear();
		Push(ScreenId::INGAME);
		Play(Sound::SELECT);
		return;
	default:
		return;
	}
}

int XUI_ConsoleCommand(int realtime)
{
	menus.realtime = realtime;
	const char *command = xe_Argv(0);
	if (!std::strcmp(command, "postgame")) {
		screens->postgame.Take();
		menus.stack.clear();
		Push(ScreenId::POSTGAME);
		return 1;
	}
	if (!std::strcmp(command, "levelselect")) {
		menus.stack.clear();
		Push(ScreenId::MAIN);
		Push(ScreenId::CAMPAIGN);
		return 1;
	}
	// what q3_ui took and the console's menus do not need: say yes, so the console does not send them to a server
	if (!std::strcmp(command, "ui_cache") || !std::strcmp(command, "ui_teamOrders") || !std::strcmp(command, "ui_cdkey") ||
	    !std::strcmp(command, "ui_cinematics"))
		return 1;
	if (!std::strcmp(command, "iamacheater")) {
		// every campaign level won at skill 1
		std::string scores;
		for (int level = 0; level < xe_NumSPArenas() + 2; level++) {
			char key[32];
			std::snprintf(key, sizeof(key), "\\l%d\\1", level);
			scores += key;
		}
		xe_CvarSet("g_spScores1", scores.c_str());
		xe_Print("All levels unlocked at skill level 1\n");
		return 1;
	}
	return 0;
}

void XUI_DrawConnectScreen(int overlay)
{
	menus.connectScreen = overlay ? 2 : 1;
}

// The game's controller hints, in place of the PC's "press ESC" and "click FIRE": the button and what it does, as the
// menus' legends show them, low in the middle of the screen
static void DrawGameHint(int hint)
{
	ui::Hint shown;
	if (hint == XE_HINT_JOIN) {
		shown = ui::Hint{ui::GamepadGlyph(Button::START), "JOIN THE GAME"};
	} else {
		int fire = xe_ButtonForCommand("+attack");
		if (fire < 0)
			return;
		shown = ui::Hint{ui::GamepadGlyph(ToGamepad(static_cast<xuiButton_t>(fire))), "RESPAWN"};
	}
	ui::Rect screen = ui::GetScreenArea();
	float width = ui::MeasureHints({shown});
	float y = screen.h * 0.64f;
	ui::Rect back{screen.w / 2 - width / 2 - 18, y - 8, width + 36, 34};
	ui::FillDown(back, ui::MakeColour(0x000000, 0.55f), ui::MakeColour(0x000000, 0.55f));
	ui::DrawHints(screen.w / 2 - width / 2, y, {shown});
}

// Xbox Live's word for the player (a message, an invitation, the host gone): toasts, one after another, near the top

static bool StepToast()
{
	if (!toast.text.empty() && ui::GetTime() - toast.shownAt < toast.seconds)
		return true;
	toast.text.clear();
	xbl::Notice notice;
	if (!xbl::TakeNotice(&notice))
		return false;
	toastArrival = notice.arrival;
	ui::ShowToast(toast, notice.text, TOAST_SECONDS);
	return true;
}

static void DrawNotice(bool inGame)
{
	ui::Rect screen = ui::GetScreenArea();
	ui::ToastOptions options;
	options.fillTop = ui::MakeColour(0x3A1008, 0.95f);
	options.fillBottom = ui::MakeColour(0x1A0604, 0.95f);
	options.edge = ui::MakeColour(0xE8802A);
	options.edgeWidth = 2;
	options.text = ui::MakeColour(0xFFE2C0);
	options.cornerRadius = 6;
	ui::Toast shown = toast;
	if (inGame && toastArrival != xbl::Arrival::NONE)
		shown.text += "  -  START: FRIENDS";
	shown.text = ui::ShortenToWidth(shown.text, screen.w * 0.7f);
	ui::DrawToast(shown, screen.w / 2, 10, options);
}

void XUI_DrawOverlay(void)
{
	if (!menus.open)
		return;
	int connect = menus.connectScreen;
	menus.connectScreen = 0;
	bool screenUp = menus.active && !menus.stack.empty();
	int hint = connect || screenUp ? 0 : xe_GameHint();
	// (none is begun over the connect screen, the intro or a game still loading: it would pass unseen)
	bool noticing = !connect && !(screenUp && IntroFillsScreen()) && StepToast();
	if (!connect && !screenUp && !hint && !noticing)
		return;

	ui::BeginFrame();
	if (hint)
		DrawGameHint(hint);
	if (connect && !screenUp)
		DrawConnectScreen(connect == 2);
	if (screenUp) {
		Screen &screen = GetScreen(menus.stack.back());
		// Away from a game the menus wait until they are themselves: the switch into their 32 bits still to come (the
		// game's 16 bits would show them in the wrong colours for a frame), or their textures not in yet after the
		// restart. A plain screen meanwhile, for at most a few seconds.
		static int waitingSince = -1;
		bool waiting = screen.Fullscreen() && xe_ConnectionState() <= XE_CA_DISCONNECTED &&
		               (MenuColoursPending() || !EffectsReady());
		if (!waiting) {
			waitingSince = -1;
			if (xe_ConnectionState() <= XE_CA_DISCONNECTED)
				fromGame = false;
		} else if (waitingSince < 0) {
			waitingSince = menus.realtime;
		}
		if (waiting && menus.realtime - waitingSince < 5000) {
			ui::Rect area = ui::GetScreenArea();
			ui::FillDown(area, ui::MakeColour(0x050404), ui::MakeColour(0x100606));
			const char *text = fromGame ? "LEAVING THE GAME" : "LOADING";
			DrawSpacedText(area.w / 2 - MeasureSpacedText(text, 5, true) / 2, area.h / 2 - GetBannerHeight() / 2, text,
			               ui::MakeColour(0x9A2A1E), 5, true);
			ui::EndFrame();
			return;
		}
		screen.Draw();
		if (!IntroFillsScreen())
			DrawLiveCorner();
		// the backdrop's smoke and embers drift on over the screens away from a game
		if (screen.Fullscreen() && !IntroFillsScreen())
			DrawForegroundAir();
	}
	if (noticing)
		DrawNotice(!screenUp);
	ui::EndFrame();
}

}  // extern "C"
