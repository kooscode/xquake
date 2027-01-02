// xui_live.hpp -- Xbox Live for the console's menus: the sign-in, the game this console hosts as a session, the games
// found, joining one, and the player's friends (XODK's <xodk/live>). The state lives through the menus' restarts.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace xui::xbl {

// --- The sign-in

enum class State { SIGNED_OUT, SIGNING_IN, SIGNED_IN, FAILED };

struct Account {
	uint64_t id;
	std::string gamertag;
	bool passcode;   // signs in only with its four inputs
	std::string domain;   // the service the account is for ("xb.live", "insignia.live"); empty if not known
	bool elsewhere;       // the account is for another service than the one the console is set to: it will be refused
};

// The four inputs of a pass code, as an account stores them
enum PasscodeInput : uint8_t { PASS_UP = 1, PASS_DOWN, PASS_LEFT, PASS_RIGHT, PASS_X, PASS_Y, PASS_LEFT_TRIGGER = 9, PASS_RIGHT_TRIGGER };

// The accounts on the console's hard disk, read again by ReadAccounts (it reads the disk)
void ReadAccounts();
const std::vector<Account> &Accounts();
// The domain of the service the console is set to; empty if the console stores no account of its own yet
const std::string &ConsoleDomain();
bool CheckPasscode(size_t account, const uint8_t inputs[4]);
// Starts signing the account in; false with why when it could not start
bool SignIn(size_t account, const uint8_t passcode[4], std::string *why);
void SignOut();
// The account that signs in by itself when xquake starts (one of each service, without a pass code; none at first)
bool SignsInAutomatically(size_t account);
bool SetSignsInAutomatically(size_t account, bool automatic);   // false for an account with a pass code
bool SignsInAutomatically();                                    // the same for the player signed in
bool SetSignsInAutomatically(bool automatic);
State GetState();
std::string FailureText();       // why the sign-in failed or ended
std::string Gamertag();          // the signed-in player's
const std::string &Domain();     // the domain of the account signed in
const char *NatText();
bool HasFriendRequest();
bool HasInvite();

// One step, each frame of the client, menus up or not
void Frame();

// What came for the player, which the friends screen answers
enum class Arrival { NONE, FRIEND, MESSAGE };
struct Notice {
	std::string text;
	Arrival arrival = Arrival::NONE;
};
// The next line for the player (a message, a friend's invitation, the host lost), over the menus and the game; false
// when none waits
bool TakeNotice(Notice *notice);
void SetNotice(const std::string &text);
void Arrived(Arrival what, const std::string &text);   // the same with a sound, and RecentArrival says so for a while
Arrival RecentArrival();
// The friend requests, the invitations and the unread messages that wait
int Waiting();

// --- Hosting and joining

// The game the menus start next is advertised on Xbox Live once its server runs
void HostNextGame();
bool Hosting();
// This console is in a session, its own or another's: friends can be invited
bool InSession();
// The most players a hosted game takes
int MaxPlayers();

struct Game {
	std::string name;
	std::string map;
	int gameType = 0;
	int players = 0;
	int maxPlayers = 0;
	int ping = -1;       // -1: not measured yet
};

// Asks the service for the games; Games() fills as their hosts answer
void StartSearch();
bool Searching();
const std::vector<Game> &Games();
// Joins a found game; false with why
bool Join(size_t game, std::string *why);
// The first found game that has room and answers, by its ping; false when there is none
bool JoinBest(std::string *why);

// --- Friends

struct FriendRow {
	uint64_t id;
	std::string gamertag;
	bool online, playing, joinable;
	bool requestSent, requestReceived;
	bool inviteSent, inviteReceived, inviteAccepted, inviteRejected;
	bool sameTitle;      // in xquake
};

const std::vector<FriendRow> &Friends();
// A join leaves the game the player is in: the screens ask first
bool InAnyGame();
// Each returns false with why when it could not start
bool JoinFriend(size_t row, std::string *why);        // a joinable friend's game
bool InviteFriend(size_t row, std::string *why);      // into this console's session
bool AnswerInvite(size_t row, bool accept, std::string *why);
bool AnswerRequest(size_t row, bool accept, std::string *why);
bool RemoveFriend(size_t row, std::string *why);
bool AddFriend(const std::string &gamertag, std::string *why);

}  // namespace xui::xbl
