// xui_play.cpp -- games other than the campaign: a skirmish against bots, games on the local network, and the pause
// menu inside a game.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_screens.hpp"
#include "xui_live.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xui {

namespace {

const std::vector<std::string> BOT_SKILLS = {"I CAN WIN", "BRING IT ON", "HURT ME PLENTY", "HARDCORE", "NIGHTMARE!"};

// The most bots a game on the console takes: each bot's AI uses about 0.3 MB of the 4 MB zone (botlib's states, chats
// and goals; twelve ran it out, a fatal error), and the hunk holds about three bots' own models after a map
constexpr int MAX_BOTS = 7;

// The players in the game now (CS_PLAYERS 544 on, those with a name)
int CountPlayers()
{
	int count = 0;
	for (int n = 0; n < 64; n++)
		if (*xe_ConfigString(544 + n))
			count++;
	return count;
}

bool HasCaptures(GameType type)
{
	return type == GameType::CTF || type == GameType::ONE_FLAG || type == GameType::OBELISK ||
	       type == GameType::HARVESTER || type == GameType::ELIMINATION || type == GameType::CTF_ELIMINATION ||
	       type == GameType::DOUBLE_D || type == GameType::DOMINATION;
}

// A player model's hunk, as the game loads it on the console: its full level of detail only (tr_model.c)
int ModelBytes(const std::string &model)
{
	int total = 0;
	for (const char *part : {"lower", "upper", "head"}) {
		int length = xe_FileLength(("models/players/" + model + "/" + part + ".md3").c_str());
		if (length > 0)
			total += length;
	}
	return total;
}

std::string ModelOf(const std::string &modelAndSkin)
{
	size_t slash = modelAndSkin.find('/');
	return slash == std::string::npos ? modelAndSkin : modelAndSkin.substr(0, slash);
}

// count bots of the game data, none twice while there are enough, picked so the game can show them in their own models:
// as many different models as fit the hunk a map leaves (about 5.5 MB once the player's own model is in), the rest
// other skins of models already in (which cost no hunk), and only then any
std::vector<std::string> PickBots(int count)
{
	struct Bot {
		std::string name;
		std::string model;
	};
	std::vector<Bot> all;
	for (int n = 0; n < xe_NumBots(); n++) {
		std::string name = InfoValue(xe_BotInfo(n), "name");
		if (!name.empty())
			all.push_back(Bot{name, ModelOf(InfoValue(xe_BotInfo(n), "model"))});
	}
	std::vector<std::string> picked;
	if (all.empty())
		return picked;
	for (size_t n = all.size(); n > 1; n--)
		std::swap(all[n - 1], all[static_cast<size_t>(std::rand()) % n]);

	std::vector<std::string> models = {ModelOf(xe_CvarString("model"))};
	auto loaded = [&models](const std::string &model) {
		return std::find(models.begin(), models.end(), model) != models.end();
	};
	std::vector<bool> taken(all.size(), false);
	int budget = 5500 * 1024;
	// different models while they fit, smallest first among the shuffled so more fit
	std::vector<size_t> order(all.size());
	for (size_t n = 0; n < order.size(); n++)
		order[n] = n;
	std::vector<int> sizes(all.size());
	// (each size given a random lean, so the order differs from game to game while the small still come first)
	for (size_t n = 0; n < all.size(); n++)
		sizes[n] = loaded(all[n].model) ? 0 : static_cast<int>(ModelBytes(all[n].model) * (0.6f + 0.8f * (std::rand() % 1000) / 1000.0f));
	std::stable_sort(order.begin(), order.end(), [&sizes](size_t x, size_t y) { return sizes[x] < sizes[y]; });
	for (size_t n : order) {
		if (static_cast<int>(picked.size()) >= count)
			break;
		if (loaded(all[n].model))
			continue;
		int bytes = ModelBytes(all[n].model);
		if (bytes > budget)
			continue;
		budget -= bytes;
		models.push_back(all[n].model);
		picked.push_back(all[n].name);
		taken[n] = true;
	}
	// then other bots of models already in, in their own skins
	for (size_t n = 0; n < all.size() && static_cast<int>(picked.size()) < count; n++) {
		if (!taken[n] && loaded(all[n].model)) {
			picked.push_back(all[n].name);
			taken[n] = true;
		}
	}
	// then anyone (the game gives them a model it has)
	for (size_t n = 0; n < all.size() && static_cast<int>(picked.size()) < count; n++) {
		if (!taken[n]) {
			picked.push_back(all[n].name);
			taken[n] = true;
		}
	}
	return picked;
}

}  // namespace

// --- Skirmish

enum SkirmishField { SK_TYPE, SK_MAP, SK_BOTS, SK_SKILL, SK_FRAGS, SK_TIME, SK_START };

void SkirmishScreen::Enter()
{
	gameTypes.clear();
	gameTypeNames.clear();
	for (GameType type : {GameType::FFA, GameType::TOURNAMENT, GameType::TEAM, GameType::CTF, GameType::ONE_FLAG,
	                      GameType::OBELISK, GameType::HARVESTER, GameType::ELIMINATION, GameType::CTF_ELIMINATION,
	                      GameType::LMS, GameType::DOUBLE_D, GameType::DOMINATION}) {
		if (!ArenasFor(type).empty()) {
			gameTypes.push_back(type);
			gameTypeNames.push_back(GameTypeName(type));
		}
	}
	int saved = xe_CvarInteger("ui_skirmishGametype");
	gameType = 0;
	for (size_t n = 0; n < gameTypes.size(); n++)
		if (static_cast<int>(gameTypes[n]) == saved)
			gameType = static_cast<int>(n);
	bots = std::clamp(xe_CvarInteger("ui_skirmishBots"), 0, MAX_BOTS);
	botSkill = std::clamp(xe_CvarInteger("ui_skirmishBotSkill") - 1, 0, 4);
	fraglimit = std::clamp(xe_CvarInteger("ui_skirmishFraglimit") / 5, 0, 10);
	timelimit = std::clamp(xe_CvarInteger("ui_skirmishTimelimit") / 5, 0, 12);
	capturelimit = std::clamp(xe_CvarInteger("ui_skirmishCapturelimit"), 0, 20);
	Rebuild();
	start = false;
	std::string savedMap = xe_CvarString("ui_skirmishMap");
	for (size_t n = 0; n < arenas.size(); n++)
		if (InfoValue(arenas[n], "map") == savedMap)
			map = static_cast<int>(n);
}

void SkirmishScreen::Rebuild()
{
	if (gameTypes.empty())
		return;
	GameType type = gameTypes[gameType];
	std::string before = map < static_cast<int>(arenas.size()) ? InfoValue(arenas[map], "map") : std::string();
	arenas = ArenasFor(type);
	mapNames.clear();
	map = 0;
	for (size_t n = 0; n < arenas.size(); n++) {
		mapNames.push_back(ArenaTitle(arenas[n]));
		if (InfoValue(arenas[n], "map") == before)
			map = static_cast<int>(n);
	}

	bool captures = HasCaptures(type);
	fields.clear();
	fields.push_back(ui::Field{.kind = ui::FieldKind::CHOICE, .label = "GAME TYPE", .value = &gameType, .choices = gameTypeNames});
	fields.push_back(ui::Field{.kind = ui::FieldKind::CHOICE, .label = "ARENA", .value = &map, .choices = mapNames});
	fields.push_back(ui::Field{.kind = ui::FieldKind::SLIDER, .label = "BOTS", .value = &bots, .minimum = 0, .maximum = MAX_BOTS});
	fields.push_back(ui::Field{.kind = ui::FieldKind::CHOICE, .label = "BOT SKILL", .value = &botSkill, .choices = BOT_SKILLS});
	if (captures)
		fields.push_back(ui::Field{.kind = ui::FieldKind::SLIDER, .label = "CAPTURE LIMIT", .value = &capturelimit,
		                           .minimum = 0, .maximum = 20});
	else
		fields.push_back(ui::Field{.kind = ui::FieldKind::SLIDER, .label = "FRAG LIMIT", .value = &fraglimit,
		                           .minimum = 0, .maximum = 10, .shownStep = 5});
	fields.push_back(ui::Field{.kind = ui::FieldKind::SLIDER, .label = "TIME LIMIT", .value = &timelimit, .minimum = 0,
	                           .maximum = 12, .shownStep = 5, .suffix = " MIN"});
}

void SkirmishScreen::Start()
{
	if (gameTypes.empty() || arenas.empty())
		return;
	GameType type = gameTypes[gameType];
	const char *arena = arenas[map];
	char command[512];

	xe_CvarSetValue("ui_skirmishGametype", static_cast<float>(type));
	xe_CvarSet("ui_skirmishMap", xe_InfoValue(arena, "map"));
	xe_CvarSetValue("ui_skirmishBots", static_cast<float>(bots));
	xe_CvarSetValue("ui_skirmishBotSkill", static_cast<float>(botSkill + 1));
	xe_CvarSetValue("ui_skirmishFraglimit", static_cast<float>(fraglimit * 5));
	xe_CvarSetValue("ui_skirmishTimelimit", static_cast<float>(timelimit * 5));
	xe_CvarSetValue("ui_skirmishCapturelimit", static_cast<float>(capturelimit));

	xe_CvarSetValue("g_gametype", static_cast<float>(type));
	// room for eight: the player, the bots and anyone on the local network who joins
	xe_CvarSetValue("sv_maxclients", static_cast<float>(MAX_BOTS + 1));
	// on Xbox Live the game is advertised once its server runs, and the player goes by the gamertag
	if (onLive && xbl::GetState() == xbl::State::SIGNED_IN)
		xbl::HostNextGame();
	std::string host = CleanName(xe_CvarString("name")) + "'S XQUAKE";
	xe_CvarSet("sv_hostname", host.c_str());
	xe_CvarSetValue("fraglimit", static_cast<float>(fraglimit * 5));
	xe_CvarSetValue("timelimit", static_cast<float>(timelimit * 5));
	xe_CvarSetValue("capturelimit", static_cast<float>(capturelimit));
	xe_CvarSetValue("bot_minplayers", 0);
	xe_CvarSet("ui_singlePlayerActive", "0");

	std::snprintf(command, sizeof(command), "wait ; wait ; map %s\nwait 3\n", xe_InfoValue(arena, "map"));
	StartGame(command);
	bool teams = IsTeamGame(type);
	int n = 0;
	for (const std::string &bot : PickBots(bots)) {
		// in a team game the player is on red (the game's first choice), so the bots fill blue first
		const char *team = teams ? (n % 2 == 0 ? " blue" : " red") : "";
		std::snprintf(command, sizeof(command), "addbot %s %d%s\n", bot.c_str(), botSkill + 1, team);
		xe_Command(command);
		n++;
	}
	CloseMenus();
}

void SkirmishScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle(onLive ? "XBOX LIVE" : "SKIRMISH", onLive ? "HOST A GAME" : "");
	ui::Rect area = GetContentArea();
	if (gameTypes.empty()) {
		ui::Rect room = DrawScreenFrame(area);
		ui::DrawCentredText(room.x + room.w / 2, room.y + 60, "NO ARENAS IN THE GAME DATA", ui::GetTheme().dimText);
		DrawLegend({HintB("BACK")});
		return;
	}
	// the settings at the left, the arena they make at the right
	ui::Rect left, right;
	DrawSplitFrames(area, 0.6f, &left, &right);
	// the settings, and under them START as a menu's plate in its lettering
	float buttonH = 34;
	ui::DrawForm(ui::Rect{left.x, left.y, left.w, left.h - buttonH - 14}, fields, form, 32, !start);
	ui::BoxButtonOptions plain;
	plain.textScale = 1;
	ui::DrawBoxButton(ui::Rect{left.x + left.w * 0.18f, left.y + left.h - buttonH, left.w * 0.64f, buttonH}, "START", start, plain);
	if (!arenas.empty()) {
		DrawArenaDetails(arenas[map], right, true);
		char text[64];
		std::snprintf(text, sizeof(text), "YOU AND %d BOT%s", bots, bots == 1 ? "" : "S");
		ui::DrawText(right.x, right.y + right.h - ui::GetTextHeight(), text, ui::GetTheme().dimText);
	}
	DrawLegend({HintA(start ? "START" : "CHANGE"),
	            ui::Hint{ui::ArrowGlyph(ui::ButtonShape::LEFT_RIGHT), "CHANGE"}, HintY("START"), HintB("BACK")});
}

void SkirmishScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (button == Button::Y || button == Button::START) {
		Play(Sound::SELECT);
		Start();
		return;
	}
	if (gameTypes.empty())
		return;
	// START under the form: down past the last setting reaches it, up goes back
	if (start) {
		if (ui::GetDirection(button) == ui::Direction::UP) {
			start = false;
			Play(Sound::MOVE);
		} else if (button == Button::A) {
			Play(Sound::SELECT);
			Start();
		}
		return;
	}
	ui::FormPress press = ui::PressForm(fields, form, button);
	if (press.result == ui::FormResult::PAST_END) {
		start = true;
		Play(Sound::MOVE);
		return;
	}
	switch (press.result) {
	case ui::FormResult::CHANGED:
		Play(Sound::MOVE);
		if (press.field == SK_TYPE)
			Rebuild();
		return;
	case ui::FormResult::ACTIVATED:
		Play(Sound::SELECT);
		Start();
		return;
	case ui::FormResult::NONE:
		return;
	default:
		Play(Sound::MOVE);
		return;
	}
}

// --- Games on the local network

void LanScreen::Enter()
{
	selected = 0;
	typing = false;
	Refresh();
}

void LanScreen::Refresh()
{
	xe_Command("localservers\n");
	refreshedAt = GetMenus().realtime;
}

void LanScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("MULTIPLAYER", "LOCAL NETWORK");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	ui::Panel panel{room, room.x, room.y, room.w, room.y + room.h};

	// the first row joins at an address; the games found follow
	int count = xe_LocalServerCount();
	int rows = count + 1;
	ui::ListView list = ui::BeginList(ui::Rect{panel.x, panel.y, panel.width, panel.bottom - panel.y}, rows, 28, selected, this->list);
	for (int row = 0; row < rows; row++) {
		if (!ui::IsRowVisible(list, row))
			continue;
		ui::Rect r = ui::ListRow(list, row);
		float textY = ui::CentreIn(r, ui::GetTextHeight());
		if (row == 0) {
			ui::DrawText(r.x + 24, textY, "JOIN A GAME AT AN ADDRESS", row == selected ? ui::MakeColour(0xF4DCC8) : ui::MakeColour(0xD8CBB8));
			continue;
		}
		xeServer_t server;
		if (!xe_LocalServer(row - 1, &server))
			continue;
		char detail[96];
		std::snprintf(detail, sizeof(detail), "%s  %d/%d  %d MS", server.map, server.clients, server.maxClients, server.ping);
		ui::AsWrittenScope asWritten;
		ui::DrawText(r.x + 24, textY, ui::ShortenToWidth(CleanName(server.name), r.w * 0.5f),
		             row == selected ? ui::MakeColour(0xF4DCC8) : ui::GetTheme().text);
		ui::DrawText(r.x + r.w * 0.55f, textY, detail, ui::GetTheme().dimText);
	}
	ui::EndList(list);
	if (count == 0) {
		bool searching = GetMenus().realtime - refreshedAt < 3000;
		ui::DrawCentredText(panel.x + panel.width / 2, panel.y + 80, searching ? "SEARCHING..." : "NO GAMES FOUND",
		                    ui::GetTheme().dimText);
	}

	if (typing) {
		ui::Rect screen = ui::GetScreenArea();
		DrawVeil(0.6f);
		ui::Rect box{screen.w / 2 - 200, 120, 400, 30};
		ui::DrawText(box.x, box.y - 22, "ADDRESS", ui::MakeColour(0xD8CBB8));
		ui::DrawTextBox(box, address, true, "192.168.1.2");
		ui::DrawKeyboard(ui::PlaceKeyboard(keyboard, screen, 170), keyboard);
		return;
	}
	DrawLegend({HintA("JOIN"), HintX("REFRESH"), HintB("BACK")});
}

void LanScreen::Press(Button button, bool repeat)
{
	if (typing) {
		ui::KeyboardResult result = ui::PressKeyboard(keyboard, address, button);
		if (result == ui::KeyboardResult::CANCEL || (button == Button::B && address.text.empty())) {
			typing = false;
			Play(Sound::BACK);
		} else if (result == ui::KeyboardResult::ENTER && !address.text.empty()) {
			typing = false;
			Play(Sound::SELECT);
			std::string command = "connect " + address.text + "\n";
			StartGame(command.c_str());
		}
		return;
	}

	int rows = xe_LocalServerCount() + 1;
	switch (ui::GetDirection(button)) {
	case ui::Direction::UP:
		if (selected > 0) { selected--; Play(Sound::MOVE); }
		return;
	case ui::Direction::DOWN:
		if (selected + 1 < rows) { selected++; Play(Sound::MOVE); }
		return;
	default:
		break;
	}
	(void)repeat;
	if (button == Button::X) {
		Play(Sound::SELECT);
		Refresh();
		return;
	}
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (button != Button::A)
		return;
	Play(Sound::SELECT);
	if (selected == 0) {
		typing = true;
		ui::OpenKeyboard(keyboard, ui::KeyboardLayout::IPV4);
		address.maximumLength = 40;
		address.caret = address.text.size();
		return;
	}
	xeServer_t server;
	if (xe_LocalServer(selected - 1, &server)) {
		std::string command = std::string("connect ") + server.address + "\n";
		StartGame(command.c_str());
	}
}

// --- The pause menu

enum InGameAction { IG_RESTART = 1, IG_LEAVE };

void InGameScreen::Enter()
{
	char info[1024];
	xe_ServerInfoString(info, sizeof(info));
	auto type = static_cast<GameType>(std::atoi(InfoValue(info, "g_gametype").c_str()));
	// the player's team: CS_PLAYERS (544) + their client's "t"
	int team = std::atoi(xe_InfoValue(xe_ConfigString(544 + xe_OwnClientNum()), "t"));
	bool spectating = team == 3;

	items.clear();
	labels.clear();
	auto add = [this](Item item, const char *label) {
		items.push_back(item);
		labels.emplace_back(label);
	};
	add(RESUME, "RESUME");
	if (IsTeamGame(type)) {
		if (team != 1)
			add(RED, "JOIN RED");
		if (team != 2)
			add(BLUE, "JOIN BLUE");
		if (!spectating)
			add(SPECTATE, "SPECTATE");
	} else if (spectating) {
		add(JOIN, "JOIN THE GAME");
	} else {
		add(SPECTATE, "SPECTATE");
	}
	if (xe_ServerRunning() && CountPlayers() < MAX_BOTS + 1)
		add(ADD_BOT, "ADD A BOT");
	int friendsItem = -1;
	if (xbl::GetState() == xbl::State::SIGNED_IN) {
		friendsItem = static_cast<int>(items.size());
		int waiting = xbl::Waiting();
		add(FRIENDS, waiting ? ("FRIENDS  " + std::to_string(waiting)).c_str() : "FRIENDS");
	}
	add(OPTIONS, "OPTIONS");
	if (xe_ServerRunning())
		add(RESTART, "RESTART");
	add(LEAVE, "LEAVE GAME");
	if (menu.selected >= static_cast<int>(items.size()))
		menu.selected = 0;
	// START just after a message or an invitation came: straight to where it is answered
	if (friendsItem >= 0 && xbl::RecentArrival() != xbl::Arrival::NONE)
		menu.selected = friendsItem;
}

void InGameScreen::Draw()
{
	DrawVeil();
	DrawScreenTitle("PAUSED");
	// the main menu's two frames over the game: the choices at the left, the game at the right
	ui::Rect left, right;
	DrawSplitFrames(GetContentArea(), 0.46f, &left, &right);
	ui::DrawMenu(left, labels, menu, 30);

	char info[1024];
	if (xe_ServerInfoString(info, sizeof(info))) {
		std::string map = InfoValue(info, "mapname");
		const char *arena = xe_ArenaInfoByMap(map.c_str());
		const char *type = GameTypeName(static_cast<GameType>(std::atoi(InfoValue(info, "g_gametype").c_str())));
		float y = right.y;
		DrawSpacedText(right.x + 4, y, type, ui::MakeColour(0xD8CBB8), 3, false);
		y += ui::GetTextHeight() + 4;
		ui::FillAcross(ui::Rect{right.x, y, right.w, 1.5f}, ui::MakeColour(0xB02010, 0.9f), ui::MakeColour(0xB02010, 0));
		y += 10;
		if (arena) {
			DrawArenaDetails(arena, ui::Rect{right.x, y, right.w, right.y + right.h - y - 24}, true);
		} else {
			ui::AsWrittenScope asWritten;
			ui::DrawText(right.x, y, map, ui::GetTheme().text);
		}
		ui::AsWrittenScope asWritten;
		ui::DrawText(right.x, right.y + right.h - ui::GetTextHeight(),
		             ui::ShortenToWidth(CleanName(InfoValue(info, "sv_hostname")), right.w), ui::GetTheme().dimText);
	}
	if (question.up)
		ui::DrawDialog(ui::GetScreenArea(), question.dialog);
	DrawLegend({HintA("SELECT"), HintB("RESUME")});
}

void InGameScreen::Press(Button button, bool repeat)
{
	if (question.up) {
		ui::DialogAnswer answer = ui::PressDialog(question.dialog, button);
		if (answer == ui::DialogAnswer::NONE)
			return;
		question.up = false;
		Play(Sound::SELECT);
		if (answer != ui::DialogAnswer::CONFIRM)
			return;
		if (question.action == IG_RESTART)
			xe_Command("map_restart 0\n");
		else if (question.action == IG_LEAVE)
			xe_Command("disconnect\n");
		CloseMenus();
		return;
	}

	// START closes the pause menu as it opened it
	if (button == Button::START) {
		Play(Sound::BACK);
		CloseMenus();
		return;
	}
	switch (ui::PressMenu(menu, static_cast<int>(items.size()), button, repeat)) {
	case ui::MenuResult::MOVED:
		Play(Sound::MOVE);
		return;
	case ui::MenuResult::CANCELLED:
		Play(Sound::BACK);
		CloseMenus();
		return;
	case ui::MenuResult::CHOSEN:
		break;
	default:
		return;
	}

	Play(Sound::SELECT);
	switch (items[menu.selected]) {
	case RESUME: CloseMenus(); return;
	case JOIN: xe_Command("team free\n"); CloseMenus(); return;
	case RED: xe_Command("team red\n"); CloseMenus(); return;
	case BLUE: xe_Command("team blue\n"); CloseMenus(); return;
	case SPECTATE: xe_Command("team spectator\n"); CloseMenus(); return;
	case ADD_BOT: {
		std::vector<std::string> bot = PickBots(1);
		if (!bot.empty()) {
			char command[128];
			std::snprintf(command, sizeof(command), "addbot %s %d\n", bot[0].c_str(), xe_CvarInteger("ui_skirmishBotSkill"));
			xe_Command(command);
		}
		CloseMenus();
		return;
	}
	case FRIENDS: Push(ScreenId::LIVE_FRIENDS); return;
	case OPTIONS: Push(ScreenId::OPTIONS); return;
	case RESTART: question.Ask("RESTART THE GAME?", "EVERY SCORE GOES BACK TO 0", IG_RESTART); return;
	case LEAVE: question.Ask("LEAVE THE GAME?", "BACK TO THE MAIN MENU", IG_LEAVE); return;
	}
}

}  // namespace xui
