// xui_campaign.cpp -- the main screen, and the single player campaign: its tiers of arenas, the skill, the fight's
// start and what comes after it.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_screens.hpp"
#include "xui_effects.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace xui {

namespace {

const char *const SKILLS[] = {"I CAN WIN", "BRING IT ON", "HURT ME PLENTY", "HARDCORE", "NIGHTMARE!"};

// The awards of the "postgame" command, in its order (the game's AWARD_*)
const char *const AWARD_NAMES[] = {"ACCURACY", "IMPRESSIVE", "EXCELLENT", "GAUNTLET", "FRAGS", "PERFECT"};

const char *Ordinal(int rank)
{
	static char text[16];
	const char *suffix = "TH";
	if (rank % 100 < 11 || rank % 100 > 13) {
		if (rank % 10 == 1) suffix = "ST";
		else if (rank % 10 == 2) suffix = "ND";
		else if (rank % 10 == 3) suffix = "RD";
	}
	std::snprintf(text, sizeof(text), "%d%s", rank, suffix);
	return text;
}

int ArenaNumber(const char *info)
{
	return std::atoi(xe_InfoValue(info, "num"));
}

// Starts a campaign arena at the skill chosen (q3_ui's UI_SPArena_Start)
void StartArena(const char *info)
{
	if (xe_CvarInteger("sv_maxclients") < 8)
		xe_CvarSetValue("sv_maxclients", 8);
	int level = ArenaNumber(info);
	std::string special = InfoValue(info, "special");
	if (special == "training")
		level = -4;
	else if (special == "final")
		level = xe_NumSPTiers() * XE_ARENAS_PER_TIER;
	xe_CvarSetValue("ui_spSelection", static_cast<float>(level));
	char command[256];
	std::snprintf(command, sizeof(command), "spmap %s\n", xe_InfoValue(info, "map"));
	StartGame(command);
	CloseMenus();
}

bool LevelWon(const char *info)
{
	int score = 0, skill = 0;
	xe_GetBestScore(ArenaNumber(info), &score, &skill);
	return score == 1;
}

// How far the campaign is: "TIER 2 OF 6"
std::string Progress()
{
	int current = xe_CurrentGame();
	int tiers = xe_NumSPTiers();
	char text[64];
	if (current < 0 || current >= xe_NumSPArenas())
		std::snprintf(text, sizeof(text), "ALL %d TIERS", tiers);
	else
		std::snprintf(text, sizeof(text), "TIER %d OF %d", current / XE_ARENAS_PER_TIER + 1, tiers);
	return text;
}

}  // namespace

// --- The main screen

enum MainItem { MAIN_CAMPAIGN, MAIN_SKIRMISH, MAIN_MULTIPLAYER, MAIN_PLAYER, MAIN_OPTIONS, MAIN_QUIT, MAIN_COUNT };

void MainScreen::Enter()
{
	error = CleanName(xe_ErrorMessage());
	if (!error.empty()) {
		question.Ask("THE GAME ENDED", error.c_str(), 0, ui::DialogKind::NOTICE);
		xe_CvarSet("com_errorMessage", "");
	}
}

void MainScreen::Draw()
{
	// the intro once, when the menus first come up after the console starts (not after a game, nor over a notice)
	static bool introTried = false;
	if (!introTried) {
		introTried = true;
		if (!GameSeen() && !question.up && xe_CvarInteger("ui_intro"))
			StartIntro();
	}
	DrawBackdrop();
	ui::Rect screen = ui::GetScreenArea();

	// two iron frames: the menu at the left, the player and the arena at the right
	float top = 128, bottom = screen.h - 40;
	float gap = 44;  // room for the logo's point between the frames
	float leftW = std::min(360.0f, screen.w * 0.42f);
	ui::Rect left{screen.w / 2 - gap / 2 - leftW, top, leftW, bottom - top};
	ui::Rect right{screen.w / 2 + gap / 2, top, std::min(440.0f, screen.w - (screen.w / 2 + gap / 2) - 24), bottom - top};
	DrawFrame(left);
	DrawFrame(right);
	// the logo above the frames, its crescent's bottom at their tops and its point down between them (the picture is
	// 512 x 512 with the logo 411 tall in its middle: its top 50/512 of it down, its crescent's bottom at 62% of the logo)
	{
		float logoTall = 190;
		float size = logoTall * 512 / 411;
		// the crescent clear above the frames' rivets, only the point down between them
		float crescentBottom = top - 10;
		float logoTop = crescentBottom - 0.62f * logoTall;
		DrawCentredLogo(screen.w / 2, logoTop - size * 50 / 512, size);
	}

	ui::DrawMenu(ui::Inset(left, 26), {"CAMPAIGN", "SKIRMISH", "MULTIPLAYER", "PLAYER", "OPTIONS", "QUIT"}, menu, 30);

	ui::Rect inside = ui::Inset(right, 26);
	const ui::Colour bone = ui::GetTheme().text;
	const ui::Colour heading = ui::MakeColour(0xD8CBB8);
	float y = inside.y;
	auto section = [&](const char *name) {
		DrawSpacedText(inside.x + 4, y, name, heading, 4, false);
		y += ui::GetTextHeight() + 4;
		ui::FillAcross(ui::Rect{inside.x, y, inside.w, 1.5f}, ui::MakeColour(0xB02010, 0.9f), ui::MakeColour(0xB02010, 0));
		y += 8;
	};
	float keyWidth = 100;
	auto line = [&](float x, const char *key, std::string_view value) {
		ui::DrawText(x, y, key, ui::GetTheme().dimText);
		ui::AsWrittenScope asWritten;
		// shortened to stay inside the frame
		float room = inside.x + inside.w - (x + keyWidth) - 4;
		ui::DrawText(x + keyWidth, y, ui::ShortenToWidth(value, room), bone);
		y += ui::GetTextHeight() + 3;
	};

	section("PLAYER");
	std::string model = xe_CvarString("model");
	std::string skin = "default";
	if (size_t slash = model.find('/'); slash != std::string::npos) {
		skin = model.substr(model.find_last_of('/') + 1);
		model = model.substr(0, slash);
		if (skin.empty())
			skin = "default";
	}
	float shot = 64;
	DrawLevelshotPicture("models/players/" + model + "/icon_" + skin + ".dds", ui::Rect{inside.x + 4, y, shot, shot});
	float lineX = inside.x + shot + 16;
	float rowsTop = y;
	line(lineX, "NAME", CleanName(xe_CvarString("name")));
	line(lineX, "MODEL", model);
	line(lineX, "SKIN", skin);
	line(lineX, "CAMPAIGN", Progress());
	y = std::max(y, rowsTop + shot) + 12;

	section("ARENA");
	std::string map = xe_CvarString("ui_skirmishMap");
	const char *arena = map.empty() ? nullptr : xe_ArenaInfoByMap(map.c_str());
	if (!arena && xe_NumArenas() > 0)
		arena = xe_ArenaInfo(0);
	if (arena) {
		map = InfoValue(arena, "map");
		float shotW = std::min(130.0f, inside.w * 0.34f);
		keyWidth = 62;
		float shotH = shotW * 3 / 4;
		DrawLevelshot(map, ui::Rect{inside.x + 4, y, shotW, shotH});
		float rows = y;
		lineX = inside.x + shotW + 16;
		line(lineX, "MAP", map);
		line(lineX, "NAME", ArenaTitle(arena));
		char text[32];
		std::snprintf(text, sizeof(text), "%d", xe_CvarInteger("ui_skirmishBots"));
		line(lineX, "BOTS", text);
		std::snprintf(text, sizeof(text), "%d MIN", xe_CvarInteger("ui_skirmishTimelimit"));
		line(lineX, "TIME", text);
		std::snprintf(text, sizeof(text), "%d", xe_CvarInteger("ui_skirmishFraglimit"));
		line(lineX, "FRAGS", text);
		y = std::max(y, rows + shotH);
	}

	if (question.up)
		ui::DrawDialog(ui::GetScreenArea(), question.dialog);
	DrawLegend({HintA("SELECT")});
	if (IntroPlaying())
		DrawIntro();
}

void MainScreen::Press(Button button, bool repeat)
{
	if (IntroPlaying()) {
		if (!repeat)
			SkipIntro();
		return;
	}
	if (question.up) {
		ui::DialogAnswer answer = ui::PressDialog(question.dialog, button);
		if (answer == ui::DialogAnswer::NONE)
			return;
		question.up = false;
		Play(Sound::SELECT);
		if (answer == ui::DialogAnswer::CONFIRM && question.action == MAIN_QUIT)
			xe_Command("quit\n");
		return;
	}

	switch (ui::PressMenu(menu, MAIN_COUNT, button, repeat)) {
	case ui::MenuResult::MOVED:
		Play(Sound::MOVE);
		return;
	case ui::MenuResult::CHOSEN:
		Play(Sound::SELECT);
		switch (menu.selected) {
		case MAIN_CAMPAIGN: Push(ScreenId::CAMPAIGN); return;
		case MAIN_SKIRMISH:
			static_cast<SkirmishScreen &>(GetScreen(ScreenId::SKIRMISH)).onLive = false;
			Push(ScreenId::SKIRMISH);
			return;
		case MAIN_MULTIPLAYER: Push(ScreenId::MULTIPLAYER); return;
		case MAIN_PLAYER: Push(ScreenId::PLAYER); return;
		case MAIN_OPTIONS: Push(ScreenId::OPTIONS); return;
		case MAIN_QUIT: question.Ask("LEAVE XQUAKE?", "BACK TO THE DASHBOARD", MAIN_QUIT); return;
		}
		return;
	default:
		return;
	}
}

// --- The campaign's tiers

void CampaignScreen::Enter()
{
	tiers.clear();
	if (const char *training = xe_SpecialArenaInfo("training"))
		tiers.push_back(Tier{"TRAINING", {training}, false});
	bool earlierWon = true;
	for (int t = 0; t < xe_NumSPTiers(); t++) {
		Tier tierInfo;
		char name[32];
		std::snprintf(name, sizeof(name), "TIER %d", t + 1);
		tierInfo.name = name;
		tierInfo.locked = !earlierWon;
		bool allWon = true;
		for (int a = 0; a < XE_ARENAS_PER_TIER; a++) {
			const char *info = xe_ArenaInfoByNumber(t * XE_ARENAS_PER_TIER + a);
			if (!info)
				continue;
			tierInfo.arenas.push_back(info);
			allWon = allWon && LevelWon(info);
		}
		earlierWon = earlierWon && allWon;
		tiers.push_back(tierInfo);
	}
	if (const char *final = xe_SpecialArenaInfo("final"))
		tiers.push_back(Tier{"FINAL", {final}, !earlierWon});

	// open at the tier being played
	int current = xe_CurrentGame();
	tier = 0;
	for (size_t t = 0; t < tiers.size(); t++)
		for (const char *info : tiers[t].arenas)
			if (ArenaNumber(info) == current)
				tier = static_cast<int>(t);
	if (arena >= static_cast<int>(tiers.empty() ? 0 : tiers[tier].arenas.size()))
		arena = 0;
}

void CampaignScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("CAMPAIGN", Progress());
	ui::Rect area = GetContentArea();
	if (tiers.empty()) {
		ui::DrawCentredText(area.x + area.w / 2, area.y + 80, "NO CAMPAIGN ARENAS IN THE GAME DATA", ui::GetTheme().dimText);
		DrawLegend({HintB("BACK")});
		return;
	}

	std::vector<std::string> labels;
	for (const Tier &t : tiers)
		labels.push_back(t.name);
	// the main menu's thick riveted frame round the tiers and their arenas, the tabs and cards inside it alone
	ui::Rect frame{area.x - 10, area.y - 6, area.w + 20, area.h + 12};
	DrawFrame(frame);
	ui::Panel panel;
	{
		BarePanelsScope bare;
		panel = ui::DrawTabs(ui::Inset(frame, 20), labels, tier, tabsState);
	}
	const Tier &shown = tiers[tier];

	{
	ui::ClipScope clip(panel.rect);
	ui::OffsetScope slide(ui::GetTabSlide(tabsState), 0);
	if (shown.locked) {
		ui::DrawCentredText(panel.x + panel.width / 2, panel.y + 40, "LOCKED", ui::GetTheme().warning, 2);
		ui::DrawCentredText(panel.x + panel.width / 2, panel.y + 90, "WIN EVERY ARENA OF THE TIER BEFORE IT FIRST",
		                    ui::GetTheme().dimText);
	}

	// the tier's arenas as cards, two a row, inside the frame's border
	ui::Rect room{panel.x + 6, panel.y + 6, panel.width - 12, panel.bottom - panel.y - 12};
	int count = static_cast<int>(shown.arenas.size());
	float gap = 14;
	float cardW = (room.w - gap) / 2;
	float cardH = (room.h - gap) / 2;
	if (count == 1) {
		cardW = std::min(room.w * 0.6f, 420.0f);
		cardH = std::min(room.h, 200.0f);
	}
	const ui::Colour bone = ui::GetTheme().text;
	const ui::Colour dim = ui::GetTheme().dimText;
	for (int a = 0; a < count && !shown.locked; a++) {
		const char *info = shown.arenas[a];
		float x = count == 1 ? room.x + (room.w - cardW) / 2 : room.x + (a % 2) * (cardW + gap);
		float y = count == 1 ? room.y + (room.h - cardH) / 2 : room.y + (a / 2) * (cardH + gap);
		ui::Rect card{x, y, cardW, cardH};
		bool lit = a == arena;
		DrawCard(card, lit);
		ui::Rect inside = ui::Inset(card, 10);
		// the levelshot at the left, 4:3, the words beside it
		float shotH = std::min(inside.h, inside.w * 0.42f * 3 / 4);
		float shotW = shotH * 4 / 3;
		DrawLevelshot(InfoValue(info, "map"), ui::Rect{inside.x, inside.y + (inside.h - shotH) / 2, shotW, shotH});
		float tx = inside.x + shotW + 12;
		float tw = inside.x + inside.w - tx;
		float ty = inside.y;
		ui::ClipScope clip(ui::Rect{tx, inside.y, tw, inside.h});
		{
			ui::AsWrittenScope asWritten;
			const ui::FittedText &title = ui::FitText(ui::UpperCase(ArenaTitle(info)), tw, 1, 1, 2);
			ty += ui::DrawFittedText(tx, ty, title, lit ? ui::MakeColour(0xF4DCC8) : ui::MakeColour(0xD8CBB8)) + 2;
			ui::DrawText(tx, ty, ui::ShortenToWidth(InfoValue(info, "map"), tw), dim);
		}
		ty += ui::GetTextHeight() + 8;
		ui::DrawText(tx, ty, "OPPONENTS", ui::MakeColour(0xB03020));
		ty += ui::GetTextHeight() + 2;
		{
			ui::AsWrittenScope asWritten;
			const ui::FittedText &bots = ui::FitText(ui::UpperCase(InfoValue(info, "bots")), tw, 1, 1, 2);
			ui::DrawFittedText(tx, ty, bots, bone);
		}
		// the best finish at the bottom
		int score = 0, skill = 0;
		xe_GetBestScore(ArenaNumber(info), &score, &skill);
		float badgeY = inside.y + inside.h - 20;
		float badgeW;
		if (score)
			badgeW = ui::DrawBadge(tx, badgeY, score == 1 ? "WON" : Ordinal(score), score == 1 ? ui::GetTheme().accent : ui::GetTheme().metal);
		else
			badgeW = ui::DrawBadge(tx, badgeY, "NOT PLAYED", ui::GetTheme().metal);
		if (skill)
			ui::DrawText(tx + badgeW + 8, badgeY + 2, ui::ShortenToWidth(SKILLS[skill - 1], tw - badgeW - 8), dim);
	}

	}

	if (question.up)
		ui::DrawDialog(ui::GetScreenArea(), question.dialog);
	DrawLegend({HintA("FIGHT"), ui::GetTabsHint(), ui::Hint{ui::ArrowGlyph(ui::ButtonShape::LEFT_RIGHT), "ARENA"}, HintB("BACK")});
}

void CampaignScreen::Press(Button button, bool repeat)
{
	if (tiers.empty()) {
		if (button == Button::B) {
			Play(Sound::BACK);
			Pop();
		}
		return;
	}
	const Tier &shown = tiers[tier];
	int count = static_cast<int>(shown.arenas.size());

	if (button == Button::LEFT_TRIGGER || button == Button::RIGHT_TRIGGER) {
		int next = ui::PressTabs(tier, static_cast<int>(tiers.size()), button);
		if (next != tier) {
			tier = next;
			arena = 0;
			Play(Sound::MOVE);
		}
		return;
	}

	switch (ui::GetDirection(button)) {
	case ui::Direction::LEFT:
		if (arena % 2 == 1) { arena--; Play(Sound::MOVE); }
		return;
	case ui::Direction::RIGHT:
		if (arena % 2 == 0 && arena + 1 < count) { arena++; Play(Sound::MOVE); }
		return;
	case ui::Direction::UP:
		if (arena >= 2) { arena -= 2; Play(Sound::MOVE); }
		return;
	case ui::Direction::DOWN:
		if (arena + 2 < count) { arena += 2; Play(Sound::MOVE); }
		return;
	default:
		break;
	}
	(void)repeat;

	if (button == Button::A) {
		if (shown.locked || arena >= count) {
			Play(Sound::BUZZ);
			return;
		}
		chosen = shown.arenas[arena];
		Play(Sound::SELECT);
		Push(ScreenId::SKILL);
		return;
	}
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
	}
}

// --- The skill

void SkillScreen::Enter()
{
	int skill = xe_CvarInteger("g_spSkill");
	menu.selected = skill >= 1 && skill <= 5 ? skill - 1 : 1;
}

void SkillScreen::Draw()
{
	DrawBackdrop();
	auto &campaign = static_cast<CampaignScreen &>(GetScreen(ScreenId::CAMPAIGN));
	const char *info = campaign.Chosen();
	DrawScreenTitle("DIFFICULTY");
	ui::Rect left, right;
	DrawSplitFrames(GetContentArea(), 0.46f, &left, &right);
	ui::DrawMenu(left, {SKILLS[0], SKILLS[1], SKILLS[2], SKILLS[3], SKILLS[4]}, menu, 30);
	DrawArenaDetails(info, right, true);
	DrawLegend({HintA("FIGHT"), HintB("BACK")});
}

void SkillScreen::Press(Button button, bool repeat)
{
	switch (ui::PressMenu(menu, 5, button, repeat)) {
	case ui::MenuResult::MOVED:
		Play(Sound::MOVE);
		return;
	case ui::MenuResult::CHOSEN: {
		auto &campaign = static_cast<CampaignScreen &>(GetScreen(ScreenId::CAMPAIGN));
		if (!campaign.Chosen())
			return;
		Play(Sound::SELECT);
		xe_CvarSetValue("g_spSkill", static_cast<float>(menu.selected + 1));
		StartArena(campaign.Chosen());
		return;
	}
	case ui::MenuResult::CANCELLED:
		Play(Sound::BACK);
		Pop();
		return;
	default:
		return;
	}
}

// --- After a campaign arena

void PostgameScreen::Take()
{
	// postgame <clients> <player's client> <accuracy> <impressive> <excellent> <gauntlet> <frags> <perfect>
	//          then each client's <client> <rank> <score>
	int clients = std::atoi(xe_Argv(1));
	int self = std::atoi(xe_Argv(2));
	char info[1024];
	xe_ServerInfoString(info, sizeof(info));
	const char *arena = xe_ArenaInfoByMap(InfoValue(info, "mapname").c_str());
	level = arena ? ArenaNumber(arena) : -1;

	players = clients;
	rank = 8;
	for (int n = 0; n < clients && n < 8; n++) {
		if (std::atoi(xe_Argv(8 + n * 3 + 1)) == self)
			rank = (std::atoi(xe_Argv(8 + n * 3 + 2)) & ~0x4000) + 1;  // without RANK_TIED_FLAG
	}
	if (level >= 0)
		xe_SetBestScore(level, rank);

	awards.clear();
	for (int award = 0; award < 6; award++) {
		int value = std::atoi(xe_Argv(3 + award));
		// accuracy counts from 50%; the others when earned
		if (award == 0 ? value >= 50 : value > 0) {
			xe_LogAward(award, award == 0 ? 1 : value);
			awards.emplace_back(AWARD_NAMES[award], value);
		}
	}
	won = rank == 1;
	tierDone = won && level >= 0 ? xe_TierCompleted(level) : -1;
	menu.selected = 0;
}

void PostgameScreen::Enter() {}

void PostgameScreen::Draw()
{
	DrawVeil(0.65f);
	DrawScreenTitle(won ? "VICTORY" : "DEFEAT");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	char text[64];
	float centre = room.x + room.w / 2;
	// in words: the banner capitals have letters only (a "2ND" lost its digit)
	static const char *const PLACES[] = {"FIRST", "SECOND", "THIRD", "FOURTH", "FIFTH", "SIXTH", "SEVENTH", "EIGHTH"};
	if (rank >= 1 && rank <= 8)
		std::snprintf(text, sizeof(text), "%s PLACE", PLACES[rank - 1]);
	else
		std::snprintf(text, sizeof(text), "LAST PLACE");
	DrawSpacedText(centre - MeasureSpacedText(text, 6, true) / 2, room.y, text,
	               won ? ui::MakeColour(0xF4DCC8) : ui::MakeColour(0xD8CBB8), 6, true);
	float y = room.y + GetBannerHeight() + 8;
	if (tierDone > 0) {
		std::snprintf(text, sizeof(text), "TIER %d COMPLETE", tierDone);
		ui::DrawCentredText(centre, y, text, ui::GetTheme().warning);
		y += ui::GetTextHeight() + 8;
	}

	// the awards in a row, each a glowing ground with its name and count
	float cardW = 118, gapW = 12;
	float x = centre - (awards.size() * (cardW + gapW) - gapW) / 2;
	for (const auto &[name, value] : awards) {
		ui::Rect card{x, y, cardW, 52};
		DrawCard(card, true);
		ui::DrawCentredText(x + cardW / 2, card.y + 8, name, ui::MakeColour(0xB03020));
		std::snprintf(text, sizeof(text), name == "ACCURACY" ? "%d%%" : "x%d", value);
		ui::DrawCentredText(x + cardW / 2, card.y + 28, text, ui::GetTheme().text);
		x += cardW + gapW;
	}
	if (!awards.empty())
		y += 64;

	bool next = won && level >= 0 && xe_CurrentGame() >= 0;
	ui::Rect menuArea{centre - 170, y + 4, 340, room.y + room.h - y - 4};
	if (next)
		ui::DrawMenu(menuArea, {"NEXT ARENA", "FIGHT AGAIN", "CAMPAIGN"}, menu, 30);
	else
		ui::DrawMenu(menuArea, {"FIGHT AGAIN", "CAMPAIGN"}, menu, 30);
	DrawLegend({HintA("SELECT")});
}

void PostgameScreen::Press(Button button, bool repeat)
{
	bool next = won && level >= 0 && xe_CurrentGame() >= 0;
	int count = next ? 3 : 2;
	ui::MenuResult result = ui::PressMenu(menu, count, button, repeat);
	if (result == ui::MenuResult::MOVED) {
		Play(Sound::MOVE);
		return;
	}
	if (result != ui::MenuResult::CHOSEN)
		return;
	Play(Sound::SELECT);
	int item = next ? menu.selected : menu.selected + 1;
	if (item == 0) {
		if (const char *info = xe_ArenaInfoByNumber(xe_CurrentGame()))
			StartArena(info);
		return;
	}
	if (item == 1) {
		xe_Command("map_restart 0\n");
		CloseMenus();
		return;
	}
	// back to the campaign once the game is left (after the menus' restart into 32 bits, when there is one)
	xe_CvarSet("ui_openCampaign", "1");
	xe_Command("disconnect\n");
	CloseMenus();
}

}  // namespace xui
