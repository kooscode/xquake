// xui_screens.hpp -- the console menus' screens.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#pragma once

#include "xui_local.hpp"
#include "xui_messages.hpp"

namespace xui {

// A question over a screen, answered with A or B (ui::Dialog drawn in the screen's frame).
struct Question {
	bool up = false;
	ui::Dialog dialog;
	int action = 0;  // what the screen does on yes
	void Ask(const char *title, const char *detail, int what, ui::DialogKind kind = ui::DialogKind::QUESTION)
	{
		dialog = ui::Dialog{};
		dialog.kind = kind;
		dialog.title = title;
		dialog.detail = detail ? detail : "";
		action = what;
		up = true;
	}
};

// The first screen: the game's modes, the player, the options and leaving.
class MainScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	ui::MenuState menu;
	Question question;
	std::string error;  // why the last game ended, shown once
};

// The campaign: tiers of four arenas against the game's bots, unlocked one after another.
class CampaignScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	// The arena chosen, for the skill screen
	const char *Chosen() const { return chosen; }

private:
	struct Tier {
		std::string name;
		std::vector<const char *> arenas;
		bool locked = false;
	};
	std::vector<Tier> tiers;
	int tier = 0;
	int arena = 0;
	ui::TabsState tabsState;
	const char *chosen = nullptr;
	Question question;
};

// The difficulty, and the fight starts.
class SkillScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	ui::MenuState menu;
};

// A game of the player's making against bots: type, arena, bots, limits.
class SkirmishScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	// The game is advertised on Xbox Live (set before the screen is shown)
	bool onLive = false;

private:
	void Rebuild();
	void Start();
	int gameType = 0;          // into gameTypes
	int map = 0;               // into arenas
	int bots = 4;
	int botSkill = 2;          // 0 to 4
	int fraglimit = 4;         // fives
	int timelimit = 2;         // fives of minutes
	int capturelimit = 8;
	bool start = false;        // the focus is on START
	std::vector<GameType> gameTypes;
	std::vector<const char *> arenas;
	std::vector<std::string> gameTypeNames;
	std::vector<std::string> mapNames;
	std::vector<ui::Field> fields;
	ui::FormState form;
};

// Multiplayer's two ways: the local network, and Xbox Live.
class MultiplayerScreen : public Screen {
public:
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	ui::MenuState menu;
};

// Games on the local network, and a game at an address.
class LanScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Typing() const override { return typing; }

private:
	void Refresh();
	int refreshedAt = -100000;
	ui::ListState list;
	int selected = 0;
	bool typing = false;
	ui::KeyboardState keyboard;
	ui::TextBoxState address;
};

// Xbox Live: the accounts on the console, one of which signs in (with its pass code when it has one).
class LiveSignInScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	int selected = 0;
	ui::ListState list;
	bool entering = false;       // the pass code's four inputs
	uint8_t passcode[4] = {};
	int entered = 0;
	std::string error;
};

// Xbox Live, signed in: a quick match, the games, hosting one, the friends.
class LiveScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	ui::MenuState menu;
	bool quickMatch = false;     // the search under way is a quick match's
	std::string message;
};

// The games on Xbox Live.
class LiveGamesScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	int selected = 0;
	ui::ListState list;
	std::string message;
};

// The player's friends (joining and inviting them, their requests, adding one by gamertag) and the inbox, in two tabs.
class LiveFriendsScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override;
	bool Typing() const override { return typing; }

private:
	enum Action { JOIN, INVITE, ACCEPT_INVITE, DECLINE_INVITE, ACCEPT_REQUEST, DECLINE_REQUEST, MESSAGES, REMOVE };
	void OpenActions();
	void Do(Action action);
	void OpenChat(uint64_t user, const std::string &name);
	void DrawFriends(const ui::Rect &room);
	void DrawInbox(const ui::Rect &room);
	void PressInbox(Button button);
	int tab = 0;                 // 0 the friends, 1 the inbox
	ui::TabsState tabs;
	bool returning = false;      // back from a chat: the tab and the row stay
	int selected = 0;
	ui::ListState list;
	int inboxRow = 0;
	ui::ListState inboxList;
	uint64_t deleting = 0;       // whose chat the question is about
	Question question;           // leaving the game to join, deleting a chat
	bool choosing = false;       // the actions for the selected friend
	uint64_t chosen = 0;         // that friend's ID
	std::vector<Action> actions;
	std::vector<std::string> actionLabels;
	ui::MenuState actionMenu;
	bool confirming = false;     // "REMOVE ... AS FRIEND?", with NO selected first
	std::string confirmText;
	ui::MenuState confirmMenu;
	bool typing = false;
	ui::KeyboardState keyboard;
	ui::TextBoxState gamertag;
	std::string message;
};

// The messages with one player: an invitation to answer, writing one, deleting one.
class LiveChatScreen : public Screen {
public:
	void Open(uint64_t who, const std::string &name);   // before the screen is shown
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override;
	bool Typing() const override { return typing; }

private:
	// A line as drawn: broken to the bubble's width, with its height
	struct Bubble {
		int line = -1;           // into lines; -1: the player's invitation
		std::vector<std::string> text;
		std::string under;
		float width = 0, height = 0;
	};
	bool Invited() const;
	void Build(float width);
	uint64_t user = 0;
	std::string gamertag;
	std::vector<xbl::ChatLine> lines;
	std::vector<Bubble> bubbles;
	uint32_t revision = 0;       // the messages' as last built
	float builtWidth = 0;
	bool builtInvited = false;
	int focus = 0;               // a bubble, or the button under them (the number of bubbles)
	float scroll = 0;
	bool typing = false;
	ui::KeyboardState keyboard;
	ui::TextBoxState draft;
	Question question;           // leaving the game to join
	std::string message;
};

// One message to several friends.
class LiveComposeScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override;
	bool Typing() const override { return typing; }

private:
	struct Row {
		uint64_t id;
		std::string gamertag;
		bool ticked;
	};
	int Ticked() const;
	std::vector<Row> rows;
	int selected = 0;
	ui::ListState list;
	bool typing = false;
	ui::KeyboardState keyboard;
	ui::TextBoxState draft;
	std::string message;
};

// The settings, in tabs: controls, game, picture, sound.
class OptionsScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override;

private:
	void Read();
	void Write(int tab, int field);
	void Build();
	int tab = 0;
	ui::TabsState tabs;
	ui::FormState forms[4];
	std::vector<ui::Field> fields[4];
	// controls
	int layout = 0, lookSpeed = 0, pitchSpeed = 0, curve = 0, aimAssist = 0, deadZone = 0;
	bool invert = false, turnBoost = true;
	// game
	int crosshair = 0, fov = 0;
	bool showFps = false, drawGun = true, autoSwitch = true, marks = true, icons3d = true, blood = true;
	// picture
	bool bloom = true;
	int bloomIntensity = 0, vignette = 0, brightness = 0;
	// sound
	int effects = 0, music = 0, gameMusic = 0;
	std::vector<std::string> musicTracks;  // the game data's, as paths (gameMusic 2 and on)
};

// The player: name and model.
class PlayerScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override;
	bool Typing() const override { return typing; }

private:
	void FindModels();
	std::vector<std::string> models;   // "model/skin"
	int model = 0;
	int handicap = 0;
	int focus = 0;                     // 0 name, 1 model, 2 handicap
	bool typing = false;
	ui::KeyboardState keyboard;
	ui::TextBoxState name;
	std::string before;                // the name as it was when typing began
	std::vector<ui::Field> fields;
	ui::FormState form;
};

// The pause menu in a game.
class InGameScreen : public Screen {
public:
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;
	bool Fullscreen() const override { return false; }

private:
	enum Item { RESUME, JOIN, RED, BLUE, SPECTATE, ADD_BOT, FRIENDS, OPTIONS, RESTART, LEAVE };
	std::vector<Item> items;
	std::vector<std::string> labels;
	ui::MenuState menu;
	Question question;
};

// After a campaign level: the place, the awards, on to the next.
class PostgameScreen : public Screen {
public:
	void Take();  // the "postgame" command's arguments
	void Enter() override;
	void Draw() override;
	void Press(Button button, bool repeat) override;

private:
	int level = 0;
	int rank = 0;              // 1 is first
	int players = 0;
	bool won = false;
	int tierDone = -1;
	std::vector<std::pair<std::string, int>> awards;
	ui::MenuState menu;
};

}  // namespace xui
