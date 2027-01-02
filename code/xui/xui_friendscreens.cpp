// xui_friendscreens.cpp -- the console menus' screens of the player's friends on Xbox Live: the list and the inbox, the
// chat with one player, and one message to several friends. Over a game they are drawn on it, as the pause menu is.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_screens.hpp"
#include "xui_live.hpp"
#include "xui_messages.hpp"

#include <algorithm>

namespace xui {

namespace {

const ui::Colour LIT = ui::MakeColour(0xF4DCC8);
const ui::Colour HEADING = ui::MakeColour(0xD8CBB8);
const ui::Colour ASKS = ui::MakeColour(0xE8A040);
const ui::Colour WRONG = ui::MakeColour(0xE06040);

bool InGame()
{
	return xe_ConnectionState() > XE_CA_DISCONNECTED;
}

void DrawBehind()
{
	if (InGame())
		DrawVeil(0.6f);
	else
		DrawBackdrop();
}

void DrawCentredLine(const ui::Rect &room, float y, std::string_view text, ui::Colour colour)
{
	ui::DrawCentredText(room.x + room.w / 2, room.y + y, text, colour);
}

bool MoveInList(Button button, int rows, int *selected)
{
	int to = *selected;
	switch (ui::GetDirection(button)) {
	case ui::Direction::UP: to--; break;
	case ui::Direction::DOWN: to++; break;
	default: return false;
	}
	if (to >= 0 && to < rows) {
		*selected = to;
		Play(Sound::MOVE);
	}
	return true;
}

// The keyboard for a message, and what a press on it did: 1 to send, -1 closed, 0 still typing
void OpenMessageKeyboard(ui::KeyboardState &keyboard, ui::TextBoxState &draft)
{
	ui::OpenKeyboard(keyboard, ui::KeyboardLayout::TEXT);
	draft.maximumLength = xbl::MAX_MESSAGE_CHARACTERS;
	draft.caret = draft.text.size();
}

int PressMessageKeyboard(ui::KeyboardState &keyboard, ui::TextBoxState &draft, Button button)
{
	bool empty = draft.text.empty();
	ui::KeyboardResult result = ui::PressKeyboard(keyboard, draft, button);
	if (result == ui::KeyboardResult::CANCEL || (button == Button::B && empty)) {
		Play(Sound::BACK);
		return -1;
	}
	if (result != ui::KeyboardResult::ENTER)
		return 0;
	// one of nothing but spaces is not sent
	if (draft.text.find_first_not_of(" \n") == std::string::npos) {
		Play(Sound::BUZZ);
		return 0;
	}
	Play(Sound::SELECT);
	return 1;
}

const char *FriendStatus(const xbl::FriendRow &row)
{
	if (row.inviteReceived)
		return "INVITES YOU TO A GAME";
	if (row.requestReceived)
		return "WANTS TO BE A FRIEND";
	if (row.requestSent)
		return "REQUEST SENT";
	if (row.inviteAccepted)
		return "ACCEPTED YOUR INVITATION";
	if (row.inviteRejected)
		return "DECLINED YOUR INVITATION";
	if (row.inviteSent)
		return "INVITED";
	if (!row.online)
		return "OFFLINE";
	if (row.sameTitle)
		return row.joinable ? "PLAYING XQUAKE: JOINABLE" : row.playing ? "PLAYING XQUAKE" : "IN XQUAKE";
	return row.playing ? "PLAYING ANOTHER GAME" : "ONLINE";
}

const xbl::FriendRow *FindFriend(uint64_t id, size_t *row = nullptr)
{
	const std::vector<xbl::FriendRow> &friends = xbl::Friends();
	for (size_t n = 0; n < friends.size(); n++) {
		if (friends[n].id != id)
			continue;
		if (row)
			*row = n;
		return &friends[n];
	}
	return nullptr;
}

const char *const LEAVE_TO_JOIN = "LEAVE THIS GAME AND JOIN?";

}  // namespace

// --- The friends and the inbox

enum { ASK_JOIN, ASK_ACCEPT, ASK_DELETE_CHAT };   // what the question on a screen is about

bool LiveFriendsScreen::Fullscreen() const
{
	return !InGame();
}

void LiveFriendsScreen::Enter()
{
	choosing = false;
	confirming = false;
	typing = false;
	question.up = false;
	message.clear();
	if (returning) {
		returning = false;
		return;
	}
	selected = 0;
	inboxRow = 0;
	// after a message's toast the inbox, else the friends (an invitation's sender is at hand there)
	tab = xbl::RecentArrival() == xbl::Arrival::MESSAGE ? 1 : 0;
	if (tab == 0) {
		const std::vector<xbl::FriendRow> &friends = xbl::Friends();
		for (size_t n = 0; n < friends.size(); n++) {
			if (friends[n].inviteReceived || friends[n].requestReceived) {
				selected = static_cast<int>(n);
				break;
			}
		}
	}
}

void LiveFriendsScreen::OpenChat(uint64_t user, const std::string &name)
{
	static_cast<LiveChatScreen &>(GetScreen(ScreenId::LIVE_CHAT)).Open(user, name);
	returning = true;
	Push(ScreenId::LIVE_CHAT);
}

void LiveFriendsScreen::OpenActions()
{
	const std::vector<xbl::FriendRow> &friends = xbl::Friends();
	if (selected < 0 || selected >= static_cast<int>(friends.size()))
		return;
	const xbl::FriendRow &row = friends[selected];
	actions.clear();
	actionLabels.clear();
	auto add = [this](Action action, const char *label) {
		actions.push_back(action);
		actionLabels.emplace_back(label);
	};
	if (row.inviteReceived) {
		add(ACCEPT_INVITE, "JOIN THE GAME");
		add(DECLINE_INVITE, "DECLINE");
	}
	if (row.requestReceived) {
		add(ACCEPT_REQUEST, "ACCEPT");
		add(DECLINE_REQUEST, "DECLINE");
	} else if (!row.requestSent) {
		if (row.joinable && row.sameTitle && !row.inviteReceived && !xbl::InSession())
			add(JOIN, "JOIN THEIR GAME");
		// an offline friend can be invited too: the invitation waits for them at the service
		if (xbl::InSession() && !row.inviteSent)
			add(INVITE, "INVITE TO YOUR GAME");
		add(MESSAGES, "MESSAGES");
	}
	// the list is not edited over a game
	if (!InGame())
		add(REMOVE, row.requestSent ? "TAKE THE REQUEST BACK" : "REMOVE FRIEND");
	if (actions.empty()) {
		Play(Sound::BUZZ);
		return;
	}
	Play(Sound::SELECT);
	chosen = row.id;
	confirmText = row.requestSent ? "TAKE BACK THE REQUEST TO " + row.gamertag + "?" : "REMOVE " + row.gamertag + " AS FRIEND?";
	actionMenu.selected = 0;
	choosing = true;
}

void LiveFriendsScreen::Do(Action action)
{
	// the list may have changed under the menu: the friend chosen, by ID
	size_t row = 0;
	const xbl::FriendRow *entry = FindFriend(chosen, &row);
	if (!entry)
		return;
	if (action == MESSAGES) {
		Play(Sound::SELECT);
		OpenChat(entry->id, entry->gamertag);
		return;
	}
	bool done = false;
	message.clear();
	switch (action) {
	case JOIN: done = xbl::JoinFriend(row, &message); if (done) message = "JOINING..."; break;
	case INVITE: done = xbl::InviteFriend(row, &message); if (done) message = "INVITED"; break;
	case ACCEPT_INVITE: done = xbl::AnswerInvite(row, true, &message); if (done) message = "JOINING..."; break;
	case DECLINE_INVITE: done = xbl::AnswerInvite(row, false, &message); break;
	case ACCEPT_REQUEST: done = xbl::AnswerRequest(row, true, &message); break;
	case DECLINE_REQUEST: done = xbl::AnswerRequest(row, false, &message); break;
	case REMOVE: done = xbl::RemoveFriend(row, &message); break;
	default: break;
	}
	Play(done ? Sound::SELECT : Sound::BUZZ);
	if (!done && message.empty())
		message = "NOT DONE";
}

void LiveFriendsScreen::DrawFriends(const ui::Rect &room)
{
	const std::vector<xbl::FriendRow> &friends = xbl::Friends();
	int rows = static_cast<int>(friends.size());
	selected = std::clamp(selected, 0, std::max(rows - 1, 0));
	ui::ListView view = ui::BeginList(room, rows, 28, selected, list);
	for (int row = 0; row < rows; row++) {
		if (!ui::IsRowVisible(view, row))
			continue;
		ui::Rect r = ui::ListRow(view, row);
		float textY = ui::CentreIn(r, ui::GetTextHeight());
		const xbl::FriendRow &f = friends[row];
		bool asks = f.inviteReceived || f.requestReceived;
		ui::AsWrittenScope asWritten;
		ui::DrawText(r.x + 24, textY, f.gamertag, row == selected ? LIT : f.online ? ui::GetTheme().text : ui::GetTheme().dimText);
		ui::DrawText(r.x + r.w * 0.45f, textY, FriendStatus(f), asks ? ASKS : ui::GetTheme().dimText);
	}
	ui::EndList(view);
	if (rows == 0)
		DrawCentredLine(room, 60, "NO FRIENDS YET: ADD ONE BY GAMERTAG", ui::GetTheme().dimText);
}

void LiveFriendsScreen::DrawInbox(const ui::Rect &room)
{
	std::vector<xbl::Conversation> chats = xbl::Conversations();
	int rows = static_cast<int>(chats.size());
	inboxRow = std::clamp(inboxRow, 0, std::max(rows - 1, 0));
	ui::ListView view = ui::BeginList(room, rows, 28, inboxRow, inboxList);
	for (int row = 0; row < rows; row++) {
		if (!ui::IsRowVisible(view, row))
			continue;
		ui::Rect r = ui::ListRow(view, row);
		float textY = ui::CentreIn(r, ui::GetTextHeight());
		const xbl::Conversation &c = chats[row];
		std::string name = c.unread ? c.gamertag + " (" + std::to_string(c.unread) + ")" : c.gamertag;
		std::string when = xbl::FormatTime(c.time);
		float whenWidth = ui::MeasureText(when);
		ui::AsWrittenScope asWritten;
		ui::DrawText(r.x + 24, textY, ui::ShortenToWidth(name, r.w * 0.33f), c.unread ? ASKS : row == inboxRow ? LIT : ui::GetTheme().text);
		ui::DrawText(r.x + r.w * 0.38f, textY, ui::ShortenToWidth(c.preview, r.w * 0.6f - whenWidth - 24), ui::GetTheme().dimText);
		ui::DrawText(r.x + r.w - whenWidth - 12, textY, when, ui::GetTheme().dimText);
	}
	ui::EndList(view);
	if (rows == 0)
		DrawCentredLine(room, 60, !xbl::MessagesProblem().empty() ? xbl::MessagesProblem() :
		                          xbl::MessagesListed() ? "NO MESSAGES" : "LOADING MESSAGES...", ui::GetTheme().dimText);
}

void LiveFriendsScreen::Draw()
{
	DrawBehind();
	DrawScreenTitle("FRIENDS");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	if (xbl::GetState() != xbl::State::SIGNED_IN) {
		DrawCentredLine(room, 80, "NOT SIGNED IN", ui::GetTheme().dimText);
		DrawLegend({HintB("BACK")});
		return;
	}
	int unread = xbl::UnreadMessages();
	ui::Panel panel;
	{
		BarePanelsScope bare;
		panel = ui::DrawTabs(room, std::vector<std::string>{"FRIENDS", unread ? "INBOX (" + std::to_string(unread) + ")" : "INBOX"}, tab, tabs);
	}
	{
		ui::ClipScope clip(panel.rect);
		ui::OffsetScope slide(ui::GetTabSlide(tabs), 0);
		ui::Rect inside{panel.x, panel.y + 4, panel.width, panel.bottom - panel.y - 4 - ui::GetTextHeight() - 8};
		if (tab == 0)
			DrawFriends(inside);
		else
			DrawInbox(inside);
	}
	if (!message.empty())
		DrawCentredLine(room, room.h - ui::GetTextHeight(), message, ASKS);

	ui::Rect screen = ui::GetScreenArea();
	if (typing) {
		DrawVeil(0.6f);
		ui::Rect box{screen.w / 2 - 200, 120, 400, 30};
		ui::DrawText(box.x, box.y - 22, "GAMERTAG", HEADING);
		ui::DrawTextBox(box, gamertag, true, "");
		ui::DrawKeyboard(ui::PlaceKeyboard(keyboard, screen, 170), keyboard);
		return;
	}
	if (question.up) {
		ui::DrawDialog(screen, question.dialog);
		return;
	}
	if (confirming) {
		// removing a friend is asked again, and NO is the answer a stray press gives
		DrawVeil(0.6f);
		float height = 40 + 45.0f * 2 + ui::GetTextHeight() + 20;
		ui::Rect box = DrawScreenFrame(ui::Rect{screen.w / 2 - 260, screen.h / 2 - height / 2, 520, height});
		{
			ui::AsWrittenScope asWritten;
			ui::DrawCentredText(box.x + box.w / 2, box.y, confirmText, LIT);
		}
		ui::DrawMenu(ui::Rect{box.x + 70, box.y + ui::GetTextHeight() + 20, box.w - 140, box.h - ui::GetTextHeight() - 20}, {"NO", "YES"},
		             confirmMenu, 30);
		DrawLegend({HintA("SELECT"), HintB("BACK")});
		return;
	}
	if (choosing) {
		DrawVeil(0.6f);
		float height = 40 + 45.0f * static_cast<float>(actions.size());
		ui::Rect box = DrawScreenFrame(ui::Rect{screen.w / 2 - 190, screen.h / 2 - height / 2, 380, height});
		ui::DrawMenu(box, actionLabels, actionMenu, 30);
		DrawLegend({HintA("SELECT"), HintB("BACK")});
		return;
	}
	if (tab == 0)
		DrawLegend({HintA("SELECT"), HintX("MESSAGE"), HintY("ADD A FRIEND"), ui::GetTabsHint(), HintB("BACK")});
	else
		DrawLegend({HintA("OPEN"), HintX("NEW MESSAGE"), HintY("DELETE CHAT"), ui::GetTabsHint(), HintB("BACK")});
}

void LiveFriendsScreen::PressInbox(Button button)
{
	std::vector<xbl::Conversation> chats = xbl::Conversations();
	int rows = static_cast<int>(chats.size());
	if (MoveInList(button, rows, &inboxRow))
		return;
	if (button == Button::X) {
		Play(Sound::SELECT);
		returning = true;
		Push(ScreenId::LIVE_COMPOSE);
		return;
	}
	if (inboxRow >= rows)
		return;
	const xbl::Conversation &chat = chats[inboxRow];
	if (button == Button::A) {
		Play(Sound::SELECT);
		OpenChat(chat.user, chat.gamertag);
	} else if (button == Button::Y) {
		Play(Sound::SELECT);
		deleting = chat.user;
		question.Ask(("DELETE ALL MESSAGES WITH " + chat.gamertag + "?").c_str(), "", ASK_DELETE_CHAT);
	}
}

void LiveFriendsScreen::Press(Button button, bool repeat)
{
	if (typing) {
		ui::KeyboardResult result = ui::PressKeyboard(keyboard, gamertag, button);
		if (result == ui::KeyboardResult::CANCEL || (button == Button::B && gamertag.text.empty())) {
			typing = false;
			Play(Sound::BACK);
		} else if (result == ui::KeyboardResult::ENTER && !gamertag.text.empty()) {
			typing = false;
			message.clear();
			bool sent = xbl::AddFriend(gamertag.text, &message);
			Play(sent ? Sound::SELECT : Sound::BUZZ);
			if (sent)
				message = "ASKING " + gamertag.text + "...";
			gamertag.text.clear();
		}
		return;
	}
	if (question.up) {
		ui::DialogAnswer answer = ui::PressDialog(question.dialog, button);
		if (answer == ui::DialogAnswer::NONE)
			return;
		question.up = false;
		if (answer != ui::DialogAnswer::CONFIRM) {
			Play(Sound::BACK);
			return;
		}
		switch (question.action) {
		case ASK_JOIN: Do(JOIN); return;
		case ASK_ACCEPT: Do(ACCEPT_INVITE); return;
		case ASK_DELETE_CHAT:
			Play(Sound::SELECT);
			xbl::DeleteChat(deleting);
			return;
		default: return;
		}
	}
	if (confirming) {
		switch (ui::PressMenu(confirmMenu, 2, button, repeat)) {
		case ui::MenuResult::MOVED:
			Play(Sound::MOVE);
			return;
		case ui::MenuResult::CANCELLED:
			Play(Sound::BACK);
			confirming = false;
			return;
		case ui::MenuResult::CHOSEN:
			confirming = false;
			if (confirmMenu.selected == 1)
				Do(REMOVE);
			else
				Play(Sound::BACK);
			return;
		default:
			return;
		}
	}
	if (choosing) {
		switch (ui::PressMenu(actionMenu, static_cast<int>(actions.size()), button, repeat)) {
		case ui::MenuResult::MOVED:
			Play(Sound::MOVE);
			return;
		case ui::MenuResult::CANCELLED:
			Play(Sound::BACK);
			choosing = false;
			return;
		case ui::MenuResult::CHOSEN: {
			choosing = false;
			Action action = actions[actionMenu.selected];
			const xbl::FriendRow *entry = FindFriend(chosen);
			if (action == REMOVE) {
				Play(Sound::SELECT);
				confirming = true;
				confirmMenu.selected = 0;
			} else if ((action == JOIN || (action == ACCEPT_INVITE && entry && entry->sameTitle)) && xbl::InAnyGame()) {
				Play(Sound::SELECT);
				question.Ask(LEAVE_TO_JOIN, "", action == JOIN ? ASK_JOIN : ASK_ACCEPT);
			} else {
				Do(action);
			}
			return;
		}
		default:
			return;
		}
	}
	if (button == Button::B || (button == Button::START && InGame())) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (xbl::GetState() != xbl::State::SIGNED_IN)
		return;
	if (int to = ui::PressTabs(tab, 2, button); to != tab) {
		tab = to;
		message.clear();
		Play(Sound::MOVE);
		return;
	}
	if (tab == 1) {
		PressInbox(button);
		return;
	}
	const std::vector<xbl::FriendRow> &friends = xbl::Friends();
	int rows = static_cast<int>(friends.size());
	if (MoveInList(button, rows, &selected))
		return;
	if (button == Button::Y) {
		Play(Sound::SELECT);
		typing = true;
		ui::OpenKeyboard(keyboard, ui::KeyboardLayout::TEXT);
		gamertag.maximumLength = 15;
		gamertag.caret = gamertag.text.size();
	} else if (button == Button::X && selected < rows) {
		if (friends[selected].requestSent || friends[selected].requestReceived) {
			Play(Sound::BUZZ);
			return;
		}
		Play(Sound::SELECT);
		OpenChat(friends[selected].id, friends[selected].gamertag);
	} else if (button == Button::A && rows > 0) {
		OpenActions();
	}
}

// --- The chat

constexpr float BUBBLE_PADDING = 10;
constexpr float BUBBLE_GAP = 8;

bool LiveChatScreen::Fullscreen() const
{
	return !InGame();
}

void LiveChatScreen::Open(uint64_t who, const std::string &name)
{
	if (user != who)
		draft.text.clear();   // a message begun to another player is not sent to this one
	user = who;
	gamertag = name;
}

void LiveChatScreen::Enter()
{
	typing = false;
	question.up = false;
	message.clear();
	builtWidth = 0;
	focus = -1;   // set once the lines are laid out
}

bool LiveChatScreen::Invited() const
{
	const xbl::FriendRow *entry = FindFriend(user);
	return entry && entry->inviteReceived;
}

void LiveChatScreen::Build(float width)
{
	xbl::MarkChatRead(user);
	bool invited = Invited();
	if (revision == xbl::MessagesRevision() && builtWidth == width && builtInvited == invited)
		return;
	bool onButton = focus < 0 || focus >= static_cast<int>(bubbles.size());
	bool first = focus < 0;
	revision = xbl::MessagesRevision();
	builtWidth = width;
	builtInvited = invited;
	lines = xbl::Chat(user);
	bubbles.clear();
	float textHeight = ui::GetTextHeight();
	auto add = [&](int line, const std::string &text, const std::string &under) {
		Bubble bubble;
		bubble.line = line;
		bubble.text = ui::WrapToWidth(text, width * 0.66f);
		bubble.under = under;
		for (const std::string &row : bubble.text)
			bubble.width = std::max(bubble.width, ui::MeasureText(row));
		bubble.width += 2 * BUBBLE_PADDING;
		bubble.height = static_cast<float>(bubble.text.size()) * (textHeight + 3) + 2 * BUBBLE_PADDING - 3 + 4 + textHeight;
		bubbles.push_back(std::move(bubble));
	};
	{
		ui::AsWrittenScope asWritten;
		for (size_t n = 0; n < lines.size(); n++)
			add(static_cast<int>(n), xbl::LineText(lines[n]), xbl::LineState(lines[n]));
		if (invited)
			add(-1, "INVITES YOU TO A GAME", "");
	}
	int count = static_cast<int>(bubbles.size());
	if (first && invited)
		focus = count - 1;
	else
		focus = onButton ? count : std::min(focus, count);
}

void LiveChatScreen::Draw()
{
	DrawBehind();
	DrawScreenTitle("MESSAGES");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	if (xbl::GetState() != xbl::State::SIGNED_IN) {
		DrawCentredLine(room, 80, "NOT SIGNED IN", ui::GetTheme().dimText);
		DrawLegend({HintB("BACK")});
		return;
	}
	float textHeight = ui::GetTextHeight();
	{
		ui::AsWrittenScope asWritten;
		DrawSpacedText(room.x + 4, room.y, gamertag, HEADING, 2, false);
	}
	ui::Rect view{room.x, room.y + textHeight + 10, room.w, room.h - textHeight - 10 - 44};
	Build(view.w);

	// the bubbles stand on the button: the newest at the bottom, the older scrolled to by the focus
	int count = static_cast<int>(bubbles.size());
	float total = 0, focusTop = 0, focusBottom = 0;
	for (int n = 0; n < count; n++) {
		if (n == focus)
			focusTop = total;
		total += bubbles[n].height + BUBBLE_GAP;
		if (n == focus)
			focusBottom = total;
	}
	float most = std::max(total - view.h, 0.0f);
	if (focus >= count)
		scroll = most;
	else
		scroll = std::clamp(scroll, focusBottom - view.h, focusTop);
	scroll = std::clamp(scroll, 0.0f, most);
	{
		ui::ClipScope clip(view);
		float y = view.y - scroll;
		for (int n = 0; n < count; n++) {
			const Bubble &bubble = bubbles[n];
			float top = y;
			y += bubble.height + BUBBLE_GAP;
			if (y < view.y || top > view.y + view.h)
				continue;
			bool invite = bubble.line < 0;
			const xbl::ChatLine *line = invite ? nullptr : &lines[bubble.line];
			bool own = line && line->own;
			bool failed = own && line->state == xbl::ChatLine::State::FAILED;
			ui::Rect plate{own ? view.x + view.w - bubble.width - 8 : view.x + 8, top, bubble.width, bubble.height - 4 - textHeight};
			if (n == focus)
				ui::FillRounded(ui::Rect{plate.x - 2, plate.y - 2, plate.w + 4, plate.h + 4}, 8, ASKS, ASKS);
			ui::Colour fill = own ? ui::MakeColour(0x6A1C10) : ui::MakeColour(0x2A221E);
			ui::FillRounded(plate, 7, fill, own ? ui::MakeColour(0x4A120A) : ui::MakeColour(0x1C1614));
			ui::AsWrittenScope asWritten;
			float textY = plate.y + BUBBLE_PADDING;
			for (const std::string &row : bubble.text) {
				ui::DrawText(plate.x + BUBBLE_PADDING, textY, row, invite ? ASKS : LIT);
				textY += textHeight + 3;
			}
			float underX = own ? plate.x + plate.w - ui::MeasureText(bubble.under) - 4 : plate.x + 4;
			ui::DrawText(underX, plate.y + plate.h + 4, bubble.under, failed ? WRONG : ui::GetTheme().dimText);
		}
	}
	if (count == 0)
		DrawCentredLine(view, 50, !xbl::MessagesProblem().empty() ? xbl::MessagesProblem() :
		                          xbl::MessagesListed() ? "NO MESSAGES" : "LOADING MESSAGES...", ui::GetTheme().dimText);
	if (!message.empty())
		DrawCentredLine(view, view.h - textHeight, message, ASKS);

	ui::MenuState button;
	button.selected = focus >= count ? 0 : -1;
	ui::DrawMenu(ui::Rect{room.x, room.y + room.h - 38, room.w, 36}, {"WRITE MESSAGE"}, button, 30);

	if (typing) {
		ui::DrawModalKeyboard(keyboard, draft);
		return;
	}
	if (question.up) {
		ui::DrawDialog(ui::GetScreenArea(), question.dialog);
		return;
	}
	if (focus >= count)
		DrawLegend({HintA("WRITE"), HintB("BACK")});
	else if (bubbles[focus].line < 0)
		DrawLegend({HintA("JOIN THE GAME"), HintX("DECLINE"), HintB("BACK")});
	else if (lines[bubbles[focus].line].own && lines[bubbles[focus].line].state == xbl::ChatLine::State::FAILED)
		DrawLegend({HintA("SEND AGAIN"), HintX("DELETE"), HintB("BACK")});
	else
		DrawLegend({HintX("DELETE"), HintB("BACK")});
}

void LiveChatScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	auto answer = [this](bool accept) {
		size_t row = 0;
		if (!FindFriend(user, &row))
			return;
		message.clear();
		bool done = xbl::AnswerInvite(row, accept, &message);
		Play(done ? Sound::SELECT : Sound::BUZZ);
		if (done && accept)
			message = "JOINING...";
	};
	if (typing) {
		int result = PressMessageKeyboard(keyboard, draft, button);
		if (result == 0)
			return;
		typing = false;
		if (result > 0) {
			xbl::SendMessage({{user, gamertag}}, draft.text);
			draft.text.clear();
			focus = static_cast<int>(bubbles.size());
		}
		return;
	}
	if (question.up) {
		ui::DialogAnswer given = ui::PressDialog(question.dialog, button);
		if (given == ui::DialogAnswer::NONE)
			return;
		question.up = false;
		if (given == ui::DialogAnswer::CONFIRM)
			answer(true);
		else
			Play(Sound::BACK);
		return;
	}
	if (button == Button::B || (button == Button::START && InGame())) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (xbl::GetState() != xbl::State::SIGNED_IN)
		return;
	int count = static_cast<int>(bubbles.size());
	focus = std::clamp(focus, 0, count);
	if (MoveInList(button, count + 1, &focus))
		return;
	if (focus >= count) {
		if (button == Button::A) {
			Play(Sound::SELECT);
			typing = true;
			OpenMessageKeyboard(keyboard, draft);
		}
		return;
	}
	if (bubbles[focus].line < 0) {
		const xbl::FriendRow *entry = FindFriend(user);
		if (button == Button::A && entry && entry->sameTitle && xbl::InAnyGame()) {
			Play(Sound::SELECT);
			question.Ask(LEAVE_TO_JOIN, "", ASK_ACCEPT);
		} else if (button == Button::A || button == Button::X) {
			answer(button == Button::A);
		}
		return;
	}
	const xbl::ChatLine &line = lines[bubbles[focus].line];
	if (button == Button::A && line.own && line.state == xbl::ChatLine::State::FAILED) {
		Play(Sound::SELECT);
		xbl::SendAgain(line.id);
	} else if (button == Button::X) {
		Play(Sound::SELECT);
		xbl::DeleteLine(line);
	}
}

// --- One message to several friends

bool LiveComposeScreen::Fullscreen() const
{
	return !InGame();
}

void LiveComposeScreen::Enter()
{
	rows.clear();
	for (const xbl::FriendRow &row : xbl::Friends())
		if (!row.requestSent && !row.requestReceived)
			rows.push_back(Row{row.id, row.gamertag, false});
	selected = 0;
	typing = false;
	draft.text.clear();
	message.clear();
}

int LiveComposeScreen::Ticked() const
{
	return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const Row &row) { return row.ticked; }));
}

void LiveComposeScreen::Draw()
{
	DrawBehind();
	DrawScreenTitle("NEW MESSAGE");
	ui::Rect room = DrawScreenFrame(GetContentArea());
	int count = static_cast<int>(rows.size());
	ui::DrawText(room.x + 24, room.y, "TO WHOM?", HEADING);
	ui::ListView view = ui::BeginList(ui::Rect{room.x, room.y + 28, room.w, room.h - 28 - 30}, count, 28, selected, list);
	for (int row = 0; row < count; row++) {
		if (!ui::IsRowVisible(view, row))
			continue;
		ui::Rect r = ui::ListRow(view, row);
		ui::AsWrittenScope asWritten;
		ui::DrawCheckBox(r.x + 24, ui::CentreIn(r, ui::GetTextHeight()), rows[row].gamertag, rows[row].ticked, row == selected);
	}
	ui::EndList(view);
	if (count == 0)
		DrawCentredLine(room, 80, "NO FRIENDS YET", ui::GetTheme().dimText);
	if (!message.empty())
		DrawCentredLine(room, room.h - ui::GetTextHeight(), message, ASKS);
	if (typing) {
		ui::DrawModalKeyboard(keyboard, draft);
		return;
	}
	DrawLegend({HintA("CHOOSE"), HintX("WRITE"), HintB("BACK")});
}

void LiveComposeScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	if (typing) {
		int result = PressMessageKeyboard(keyboard, draft, button);
		if (result == 0)
			return;
		typing = false;
		if (result < 0)
			return;
		std::vector<std::pair<uint64_t, std::string>> to;
		for (const Row &row : rows)
			if (row.ticked)
				to.emplace_back(row.id, row.gamertag);
		xbl::SendMessage(to, draft.text);
		draft.text.clear();
		Pop();
		return;
	}
	if (button == Button::B || (button == Button::START && InGame())) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (MoveInList(button, static_cast<int>(rows.size()), &selected))
		return;
	if (button == Button::A && selected < static_cast<int>(rows.size())) {
		rows[selected].ticked = !rows[selected].ticked;
		message.clear();
		Play(Sound::SELECT);
	} else if (button == Button::X) {
		if (Ticked() == 0) {
			message = "CHOOSE A FRIEND FIRST";
			Play(Sound::BUZZ);
			return;
		}
		Play(Sound::SELECT);
		typing = true;
		OpenMessageKeyboard(keyboard, draft);
	}
}

}  // namespace xui
