// xui_messages.hpp -- the signed-in player's messages on Xbox Live (<xodk/live/messages.hpp>), as the lines the chats
// show: what the inbox holds, and what the player sent since the sign-in (the service keeps no copy for a sender).
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <xodk/live/live.hpp>

namespace xui::xbl {

struct ChatLine {
	enum class Kind : uint8_t { TEXT, VOICE, OTHER };
	enum class State : uint8_t { READY, WAITING, FAILED };   // a received text still to fetch, or an own one on its way
	uint32_t id = 0;         // the service's number of a received message, xquake's own of a sent one
	uint64_t user = 0;       // the other player
	std::string gamertag;    // and their gamertag
	uint64_t time = 0;       // 100 ns since 1601, UTC
	Kind kind = Kind::TEXT;
	State state = State::READY;
	bool own = false;
	bool unread = false;
	std::string text;        // UTF-8, as written
};

// A row of the inbox: a player with whom there are messages
struct Conversation {
	uint64_t user = 0;
	std::string gamertag;
	std::string preview;     // the newest line
	uint64_t time = 0;
	int unread = 0;
};

constexpr size_t MAX_MESSAGE_CHARACTERS = 255;

// The sign-in's begin and end, one of Live's events, and a step each frame (xui_live.cpp)
void StartMessages();
void StopMessages();
void MessagesEvent(const xodk::live::Event &event);
void StepMessages();

// A number that changes with the lines
uint32_t MessagesRevision();
int UnreadMessages();
// Why the inbox could not be read; "" when it could. MessagesListed says whether it was read yet
const std::string &MessagesProblem();
bool MessagesListed();
// The players with the newest line first, and one player's lines with the oldest first
std::vector<Conversation> Conversations();
std::vector<ChatLine> Chat(uint64_t user);

// Sends text to each of the players (their id and gamertag), a line in each one's chat
void SendMessage(const std::vector<std::pair<uint64_t, std::string>> &to, const std::string &text);
void SendAgain(uint32_t ownLine);
void MarkChatRead(uint64_t user);
void DeleteLine(const ChatLine &line);
void DeleteChat(uint64_t user);

// "14:02" for a time of today, else "30 DEC 14:02", by the console's clock and time zone
std::string FormatTime(uint64_t time);
// What a line reads as, and what stands under it
std::string LineText(const ChatLine &line);
std::string LineState(const ChatLine &line);

}  // namespace xui::xbl
