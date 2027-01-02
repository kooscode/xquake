// xui_livescreens.cpp -- the console menus' multiplayer screens: the choice of the local network or Xbox Live, the
// sign-in, Xbox Live's own menu, its games and the player's friends (xui_live.hpp does the work).
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_screens.hpp"
#include "xui_live.hpp"
#include "xui_messages.hpp"

#include <algorithm>
#include <cstdio>

namespace xui {

namespace {

const ui::Colour LIT = ui::MakeColour(0xF4DCC8);
const ui::Colour HEADING = ui::MakeColour(0xD8CBB8);

bool InGame()
{
	return xe_ConnectionState() > XE_CA_DISCONNECTED;
}

// A line of small dim text centred in the room, y down from its top
void DrawCentredLine(const ui::Rect &room, float y, std::string_view text, ui::Colour colour)
{
	ui::DrawCentredText(room.x + room.w / 2, room.y + y, text, colour);
}

// Up and down in a list of rows; true when the press was one of them
bool MoveInList(Button button, int rows, int *selected)
{
	switch (ui::GetDirection(button)) {
	case ui::Direction::UP:
		if (*selected > 0) { (*selected)--; Play(Sound::MOVE); }
		return true;
	case ui::Direction::DOWN:
		if (*selected + 1 < rows) { (*selected)++; Play(Sound::MOVE); }
		return true;
	default:
		return false;
	}
}

// The signed-in player and the connection, in the room at the right of Xbox Live's menu
void DrawLiveStatus(const ui::Rect &room)
{
	float y = room.y;
	float line = ui::GetTextHeight() + 8;
	DrawSpacedText(room.x + 4, y, "SIGNED IN", HEADING, 3, false);
	y += line;
	ui::FillAcross(ui::Rect{room.x, y - 4, room.w, 1.5f}, ui::MakeColour(0xB02010, 0.9f), ui::MakeColour(0xB02010, 0));
	y += 8;
	{
		ui::AsWrittenScope asWritten;
		ui::DrawText(room.x + 4, y, xbl::Gamertag(), LIT);
	}
	y += line * 1.5f;
	char text[64];
	std::snprintf(text, sizeof(text), "NAT: %s", xbl::NatText());
	ui::DrawText(room.x + 4, y, text, ui::GetTheme().dimText);
	y += line;
	int online = 0;
	for (const xbl::FriendRow &row : xbl::Friends())
		online += row.online && !row.requestSent && !row.requestReceived;
	std::snprintf(text, sizeof(text), "FRIENDS ONLINE: %d", online);
	ui::DrawText(room.x + 4, y, text, ui::GetTheme().dimText);
	y += line;
	if (xbl::HasInvite()) {
		ui::DrawText(room.x + 4, y, "A FRIEND INVITES YOU TO A GAME", ui::MakeColour(0xE8A040));
		y += line;
	}
	if (xbl::HasFriendRequest()) {
		ui::DrawText(room.x + 4, y, "A FRIEND REQUEST WAITS", ui::MakeColour(0xE8A040));
		y += line;
	}
	if (int unread = xbl::UnreadMessages()) {
		std::snprintf(text, sizeof(text), unread == 1 ? "%d UNREAD MESSAGE" : "%d UNREAD MESSAGES", unread);
		ui::DrawText(room.x + 4, y, text, ui::MakeColour(0xE8A040));
		y += line;
	}
	if (xbl::Hosting())
		ui::DrawText(room.x + 4, y, "YOUR GAME IS ADVERTISED", ui::GetTheme().dimText);
}

const char *PasscodeName(uint8_t input)
{
	switch (input) {
	case xbl::PASS_UP: return "UP";
	case xbl::PASS_DOWN: return "DOWN";
	case xbl::PASS_LEFT: return "LEFT";
	case xbl::PASS_RIGHT: return "RIGHT";
	case xbl::PASS_X: return "X";
	case xbl::PASS_Y: return "Y";
	case xbl::PASS_LEFT_TRIGGER: return "L";
	case xbl::PASS_RIGHT_TRIGGER: return "R";
	default: return "";
	}
}

uint8_t PasscodeFor(Button button)
{
	switch (button) {
	case Button::DPAD_UP: return xbl::PASS_UP;
	case Button::DPAD_DOWN: return xbl::PASS_DOWN;
	case Button::DPAD_LEFT: return xbl::PASS_LEFT;
	case Button::DPAD_RIGHT: return xbl::PASS_RIGHT;
	case Button::X: return xbl::PASS_X;
	case Button::Y: return xbl::PASS_Y;
	case Button::LEFT_TRIGGER: return xbl::PASS_LEFT_TRIGGER;
	case Button::RIGHT_TRIGGER: return xbl::PASS_RIGHT_TRIGGER;
	default: return 0;
	}
}

}  // namespace

// --- Multiplayer: the local network or Xbox Live

void MultiplayerScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("MULTIPLAYER");
	ui::Rect left, right;
	DrawSplitFrames(GetContentArea(), 0.46f, &left, &right);
	ui::DrawMenu(left, {"LOCAL NETWORK", "XBOX LIVE"}, menu, 30);
	float y = right.y;
	float line = ui::GetTextHeight() + 8;
	DrawSpacedText(right.x + 4, y, menu.selected == 0 ? "LOCAL NETWORK" : "XBOX LIVE", HEADING, 3, false);
	y += line;
	ui::FillAcross(ui::Rect{right.x, y - 4, right.w, 1.5f}, ui::MakeColour(0xB02010, 0.9f), ui::MakeColour(0xB02010, 0));
	y += 8;
	std::initializer_list<const char *> lan = {"JOIN A GAME ON YOUR NETWORK,", "OR ONE AT AN ADDRESS.", "",
	                                           "TO HOST ONE, START A SKIRMISH:", "OTHERS FIND IT HERE."};
	std::initializer_list<const char *> online = {"PLAY OTHER CONSOLES ONLINE:", "QUICK MATCH, THE GAMES LIST,",
	                                              "HOST A GAME, JOIN AND INVITE", "YOUR FRIENDS."};
	for (const char *text : menu.selected == 0 ? lan : online) {
		ui::DrawText(right.x + 4, y, text, ui::GetTheme().dimText);
		y += line;
	}
	if (menu.selected == 1 && xbl::GetState() == xbl::State::SIGNED_IN) {
		y += line / 2;
		ui::AsWrittenScope asWritten;
		ui::DrawText(right.x + 4, y, "SIGNED IN: " + xbl::Gamertag(), LIT);
	}
	DrawLegend({HintA("SELECT"), HintB("BACK")});
}

void MultiplayerScreen::Press(Button button, bool repeat)
{
	switch (ui::PressMenu(menu, 2, button, repeat)) {
	case ui::MenuResult::MOVED:
		Play(Sound::MOVE);
		return;
	case ui::MenuResult::CANCELLED:
		Play(Sound::BACK);
		Pop();
		return;
	case ui::MenuResult::CHOSEN:
		Play(Sound::SELECT);
		if (menu.selected == 0)
			Push(ScreenId::LAN);
		else
			Push(xbl::GetState() == xbl::State::SIGNED_IN ? ScreenId::LIVE : ScreenId::LIVE_SIGN_IN);
		return;
	default:
		return;
	}
}

// --- The sign-in

void LiveSignInScreen::Enter()
{
	xbl::ReadAccounts();
	selected = 0;
	entering = false;
	error.clear();
}

void LiveSignInScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("XBOX LIVE", "SIGN IN");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	xbl::State state = xbl::GetState();
	if (state == xbl::State::SIGNED_IN) {
		Replace(ScreenId::LIVE);
		return;
	}
	if (state == xbl::State::SIGNING_IN) {
		ui::AsWrittenScope asWritten;
		DrawCentredLine(room, 70, "SIGNING IN " + xbl::Gamertag() + "...", LIT);
		DrawLegend({HintB("CANCEL")});
		return;
	}
	const std::vector<xbl::Account> &accounts = xbl::Accounts();
	if (accounts.empty()) {
		DrawCentredLine(room, 60, "NO XBOX LIVE ACCOUNT ON THIS CONSOLE", ui::GetTheme().text);
		DrawCentredLine(room, 60 + ui::GetTextHeight() + 12, "CREATE ONE IN AN XBOX LIVE DASHBOARD", ui::GetTheme().dimText);
		DrawLegend({HintB("BACK")});
		return;
	}
	std::string failed = error.empty() && state == xbl::State::FAILED ? xbl::FailureText() : error;
	float listTop = room.y + 30;
	ui::DrawText(room.x + 24, room.y, "WHO PLAYS?", HEADING);
	int rows = static_cast<int>(accounts.size());
	selected = std::clamp(selected, 0, rows - 1);
	ui::ListView view = ui::BeginList(ui::Rect{room.x, listTop, room.w, room.h - 30 - 40}, rows, 30, selected, list);
	for (int row = 0; row < rows; row++) {
		if (!ui::IsRowVisible(view, row))
			continue;
		ui::Rect r = ui::ListRow(view, row);
		float textY = ui::CentreIn(r, ui::GetTextHeight());
		ui::AsWrittenScope asWritten;
		ui::DrawText(r.x + 24, textY, accounts[row].gamertag,
		             accounts[row].elsewhere ? ui::GetTheme().dimText : row == selected ? LIT : ui::GetTheme().text);
		if (!accounts[row].domain.empty())
			ui::DrawText(r.x + 24 + ui::MeasureText(accounts[row].gamertag + "  "), textY, "(" + accounts[row].domain + ")", ui::GetTheme().dimText);
		if (accounts[row].passcode)
			ui::DrawText(r.x + r.w * 0.6f, textY, "PASS CODE", ui::GetTheme().dimText);
		if (xbl::SignsInAutomatically(static_cast<size_t>(row)))
			ui::DrawText(r.x + r.w * 0.6f, textY, "SIGNS IN BY ITSELF", ui::MakeColour(0xE8A040));
	}
	ui::EndList(view);
	// a profile of another service than the console's cannot sign in: the service would refuse it
	bool elsewhere = accounts[selected].elsewhere;
	if (elsewhere)
		DrawCentredLine(room, room.h - ui::GetTextHeight(), "CAN NOT SIGN IN - CONSOLE SET TO " + xbl::ConsoleDomain() + " SERVICE",
		                ui::MakeColour(0xE06040));
	else if (!failed.empty())
		DrawCentredLine(room, room.h - ui::GetTextHeight(), "NOT SIGNED IN: " + failed, ui::MakeColour(0xE06040));

	if (entering) {
		DrawVeil(0.7f);
		ui::Rect screen = ui::GetScreenArea();
		ui::DrawCentredText(screen.w / 2, screen.h * 0.36f, "ENTER THE PASS CODE", LIT);
		std::string shown;
		for (int n = 0; n < 4; n++)
			shown += n < entered ? std::string(PasscodeName(passcode[n])) + "  " : "_  ";
		ui::DrawCentredText(screen.w / 2, screen.h * 0.36f + ui::GetTextHeight() + 18, shown, ui::GetTheme().text);
		ui::DrawCentredText(screen.w / 2, screen.h * 0.36f + 2 * (ui::GetTextHeight() + 18), "D-PAD, X, Y AND THE TRIGGERS",
		                    ui::GetTheme().dimText);
		DrawLegend({HintB("CANCEL")});
		return;
	}
	if (elsewhere)
		DrawLegend({HintB("BACK")});
	else if (accounts[selected].passcode)
		DrawLegend({HintA("SIGN IN"), HintB("BACK")});
	else
		DrawLegend({HintA("SIGN IN"), HintX(xbl::SignsInAutomatically(static_cast<size_t>(selected)) ? "AUTO SIGN IN: ON" : "AUTO SIGN IN: OFF"), HintB("BACK")});
}

void LiveSignInScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	xbl::State state = xbl::GetState();
	const std::vector<xbl::Account> &accounts = xbl::Accounts();
	if (entering) {
		if (button == Button::B) {
			entering = false;
			Play(Sound::BACK);
			return;
		}
		uint8_t input = PasscodeFor(button);
		if (!input)
			return;
		Play(Sound::MOVE);
		passcode[entered++] = input;
		if (entered < 4)
			return;
		entering = false;
		if (!xbl::CheckPasscode(static_cast<size_t>(selected), passcode)) {
			error = "WRONG PASS CODE";
			Play(Sound::BUZZ);
			return;
		}
		if (!xbl::SignIn(static_cast<size_t>(selected), passcode, &error))
			Play(Sound::BUZZ);
		return;
	}
	if (button == Button::B) {
		Play(Sound::BACK);
		if (state == xbl::State::SIGNING_IN)
			xbl::SignOut();
		else
			Pop();
		return;
	}
	if (state == xbl::State::SIGNING_IN || accounts.empty())
		return;
	if (MoveInList(button, static_cast<int>(accounts.size()), &selected))
		return;
	if (button == Button::X) {
		size_t account = static_cast<size_t>(selected);
		bool set = !accounts[selected].elsewhere && xbl::SetSignsInAutomatically(account, !xbl::SignsInAutomatically(account));
		Play(set ? Sound::SELECT : Sound::BUZZ);
		return;
	}
	if (button != Button::A)
		return;
	if (accounts[selected].elsewhere) {
		Play(Sound::BUZZ);
		return;
	}
	Play(Sound::SELECT);
	error.clear();
	if (accounts[selected].passcode) {
		entering = true;
		entered = 0;
		return;
	}
	uint8_t none[4] = {};
	if (!xbl::SignIn(static_cast<size_t>(selected), none, &error))
		Play(Sound::BUZZ);
}

// --- Xbox Live's menu

enum LiveItem { LIVE_QUICK, LIVE_FIND, LIVE_HOST, LIVE_FRIENDS_ITEM, LIVE_AUTOMATIC, LIVE_SIGN_OUT, LIVE_COUNT };

void LiveScreen::Enter()
{
	quickMatch = false;
	message.clear();
}

void LiveScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("XBOX LIVE");
	if (xbl::GetState() != xbl::State::SIGNED_IN) {
		Replace(ScreenId::LIVE_SIGN_IN);
		return;
	}
	// a quick match: the search's best game once every host has answered
	if (quickMatch && !xbl::Searching()) {
		quickMatch = false;
		std::string why;
		if (!xbl::JoinBest(&why))
			message = xbl::Games().empty() ? "NO GAMES FOUND: HOST ONE" : why;
	}
	ui::Rect left, right;
	DrawSplitFrames(GetContentArea(), 0.46f, &left, &right);
	int waiting = xbl::Waiting();
	std::string friendsLabel = waiting ? "FRIENDS  " + std::to_string(waiting) : "FRIENDS";
	ui::DrawMenu(left, {"QUICK MATCH", "FIND A GAME", "HOST A GAME", friendsLabel.c_str(),
	                    xbl::SignsInAutomatically() ? "AUTO SIGN IN  ON" : "AUTO SIGN IN  OFF", "SIGN OUT"}, menu, 30);
	DrawLiveStatus(right);
	if (quickMatch)
		ui::DrawText(right.x + 4, right.y + right.h - ui::GetTextHeight(), "LOOKING FOR A GAME...", LIT);
	else if (!message.empty())
		ui::DrawText(right.x + 4, right.y + right.h - ui::GetTextHeight(), message, ui::MakeColour(0xE8A040));
	DrawLegend({HintA("SELECT"), HintB("BACK")});
}

void LiveScreen::Press(Button button, bool repeat)
{
	switch (ui::PressMenu(menu, LIVE_COUNT, button, repeat)) {
	case ui::MenuResult::MOVED:
		Play(Sound::MOVE);
		return;
	case ui::MenuResult::CANCELLED:
		Play(Sound::BACK);
		Pop();
		return;
	case ui::MenuResult::CHOSEN:
		break;
	default:
		return;
	}
	Play(Sound::SELECT);
	message.clear();
	switch (menu.selected) {
	case LIVE_QUICK:
		xbl::StartSearch();
		quickMatch = xbl::Searching();
		if (!quickMatch)
			message = "THE SEARCH DID NOT START";
		return;
	case LIVE_FIND:
		Push(ScreenId::LIVE_GAMES);
		return;
	case LIVE_HOST:
		static_cast<SkirmishScreen &>(GetScreen(ScreenId::SKIRMISH)).onLive = true;
		Push(ScreenId::SKIRMISH);
		return;
	case LIVE_FRIENDS_ITEM:
		Push(ScreenId::LIVE_FRIENDS);
		return;
	case LIVE_AUTOMATIC:
		if (!xbl::SetSignsInAutomatically(!xbl::SignsInAutomatically())) {
			Play(Sound::BUZZ);
			message = "NOT WITH A PASS CODE";
		}
		return;
	case LIVE_SIGN_OUT:
		xbl::SignOut();
		Pop();
		return;
	}
}

// --- The games

void LiveGamesScreen::Enter()
{
	selected = 0;
	message.clear();
	xbl::StartSearch();
}

void LiveGamesScreen::Draw()
{
	DrawBackdrop();
	DrawScreenTitle("XBOX LIVE", "GAMES");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	const std::vector<xbl::Game> &games = xbl::Games();
	int rows = static_cast<int>(games.size());
	selected = std::clamp(selected, 0, std::max(rows - 1, 0));
	ui::ListView view = ui::BeginList(ui::Rect{room.x, room.y, room.w, room.h - 30}, rows, 28, selected, list);
	for (int row = 0; row < rows; row++) {
		if (!ui::IsRowVisible(view, row))
			continue;
		ui::Rect r = ui::ListRow(view, row);
		float textY = ui::CentreIn(r, ui::GetTextHeight());
		const xbl::Game &game = games[row];
		char detail[128];
		std::snprintf(detail, sizeof(detail), "%s  %s  %d/%d  %d MS", GameTypeName(static_cast<GameType>(game.gameType)),
		              game.map.c_str(), game.players, game.maxPlayers, game.ping);
		ui::AsWrittenScope asWritten;
		ui::DrawText(r.x + 24, textY, ui::ShortenToWidth(game.name, r.w * 0.4f), row == selected ? LIT : ui::GetTheme().text);
		ui::DrawText(r.x + r.w * 0.45f, textY, ui::ShortenToWidth(detail, r.w * 0.53f), ui::GetTheme().dimText);
	}
	ui::EndList(view);
	if (rows == 0)
		DrawCentredLine(room, 80, xbl::Searching() ? "SEARCHING..." : "NO GAMES FOUND", ui::GetTheme().dimText);
	if (!message.empty())
		DrawCentredLine(room, room.h - ui::GetTextHeight(), message, ui::MakeColour(0xE8A040));
	DrawLegend({HintA("JOIN"), HintX("REFRESH"), HintB("BACK")});
}

void LiveGamesScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	int rows = static_cast<int>(xbl::Games().size());
	if (MoveInList(button, rows, &selected))
		return;
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (button == Button::X) {
		Play(Sound::SELECT);
		message.clear();
		xbl::StartSearch();
		return;
	}
	if (button != Button::A || rows == 0)
		return;
	if (xbl::Join(static_cast<size_t>(selected), &message)) {
		Play(Sound::SELECT);
	} else {
		Play(Sound::BUZZ);
		if (message.empty())
			message = "NOT JOINED";
	}
}

}  // namespace xui
