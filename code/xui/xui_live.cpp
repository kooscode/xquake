// xui_live.cpp -- Xbox Live: the sign-in, the session of the game this console hosts, the games found and joined, and
// the player's friends, on XODK's <xodk/live>. A game on Xbox Live is the engine's own client and server: the host's
// server is advertised as a session, and a joining console connects to the host's secure address (0.x.y.z) through
// the engine's ordinary socket.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_live.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <deque>
#include <optional>
#include <span>

#include <xodk/debug/output.h>
#include <xodk/live/friends.hpp>
#include <xodk/live/live.hpp>
#include <xodk/live/sessions.hpp>

#include "xui_local.hpp"
#include "xui_messages.hpp"

namespace xui::xbl {

namespace live = xodk::live;
namespace network = xodk::network;

namespace {

constexpr uint32_t TITLE_ID = 0x58510001;
constexpr uint32_t SEARCH_QUERY = 1;        // the service knows no query of xquake's: it answers with its sessions
constexpr size_t MAX_GAMES = 16;
constexpr int MAX_LIVE_PLAYERS = 8;
constexpr size_t MAX_NOTICES = 8;           // waiting to be shown; the oldest go first
constexpr int RECENT_MILLISECONDS = 15000;  // how long the pause menu opens on what arrived

// What a host tells searching consoles with its answers to their probes: the game as the games list shows it, and
// the port its server listens on
struct HostInfo {
	char magic[4];       // "XQ1"
	uint16_t port;
	uint8_t gameType;
	uint8_t players;
	uint8_t maxPlayers;
	char map[32];
	char name[40];
};

struct Found {
	live::SessionId session;
	live::SessionKey key;
	live::ConsoleAddress host;
	bool done = false;       // its host answered, or will not
	bool reached = false;
	uint16_t port = 0;
	Game game;
};

std::vector<Account> accounts;
std::string consoleDomain;   // the service the console is set to
std::string signingDomain;   // the other service's domain, when the account signing in is not this service's
std::string failure;
std::string gamertag;
std::string domain;              // the signed-in account's
bool passcodeUsed = false;       // and whether it has a pass code
std::deque<Notice> notices;
Arrival recentArrival = Arrival::NONE;
int recentArrivalAt = 0;
bool automaticChecked = false;   // the account that signs in by itself was looked for
bool signingInByItself = false;
bool started = false;            // the first StartSignIn was made: Live's calls answer
bool inviteChecked = false;
live::SessionId pendingInvite{}; // the session of an invitation accepted before xquake started
bool hasPendingInvite = false;

// hosting
int hostWantedAt = 0;            // the menus asked for the next game to be hosted (0: not)
bool creating = false;
bool hosting = false;
live::Session hosted{};
HostInfo advertised{};
live::SessionSlots advertisedSlots{};
int hostCheckedAt = 0;
bool slotsPending = false;

// joined
bool joined = false;
bool joinConnecting = false;     // the engine's connection got under way
int joinedAt = 0;
live::SessionId joinedSession{};
network::Ipv4Address joinedHost{};

// searching
enum class SearchFor { NOTHING, LIST, JOIN };
SearchFor searchFor = SearchFor::NOTHING;
live::SessionId searchSession{}; // the one session a search to join is for
bool searchRunning = false;
std::vector<std::byte> searchReply;
std::vector<Found> found;
std::vector<Game> games;         // the found games whose hosts answered, as the menus list them
std::vector<size_t> gameIndex;   // games' places in found
uint32_t lookup = 0;
int lookupAt = 0;
size_t lookupFirst = 0, lookupCount = 0;

// friends
std::vector<FriendRow> friends;
std::array<live::Friend, live::MAX_FRIENDS> friendList;
size_t friendCount = 0;
struct Asking {                  // a request or an invitation that waits for the player's answer
	uint64_t id;
	bool invite;
	uint64_t time;
	bool operator==(const Asking &) const = default;
};
std::vector<Asking> asking;
std::optional<live::SessionId> joinNext;   // the session to join once this console has left its game
int joinNextAt = 0;
bool publishedLocal = false;     // the friends see the player in a game that is not on Xbox Live
bool nameTaken = false;

bool IsZero(const live::SessionId &id)
{
	return std::all_of(id.bytes.begin(), id.bytes.end(), [](uint8_t b) { return b == 0; });
}

// The same but for the letters' case
bool SameDomain(const std::string &a, const std::string &b)
{
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
	});
}

std::string Describe(live::Result result)
{
	std::string text = live::DescribeResult(result);
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
	return text;
}

bool Fail(std::string *why, live::Result result)
{
	if (why)
		*why = Describe(result);
	return false;
}

void Log(const char *what, live::Result result)
{
	char line[160];
	std::snprintf(line, sizeof(line), "Xbox Live: %s: %s\n", what, live::DescribeResult(result));
	xe_Print(line);
}

// The player goes by the gamertag in a game on Xbox Live, and by the name of the PLAYER screen away from one
void TakeGamertagAsName()
{
	if (nameTaken || gamertag.empty())
		return;
	// kept in the settings too: a console switched off in a game still has the player's own name at its next start
	xe_CvarSet("xbl_nameBefore", xe_CvarString("name"));
	xe_CvarSet("name", gamertag.c_str());
	nameTaken = true;
}

void GiveNameBack()
{
	std::string before = xe_CvarString("xbl_nameBefore");
	if (!before.empty())
		xe_CvarSet("name", before.c_str());
	xe_CvarSet("xbl_nameBefore", "");
	nameTaken = false;
}

void PublishState(bool playing, const live::SessionId &session)
{
	live::UserState state;
	state.playing = playing;
	state.joinable = playing && !IsZero(session);
	state.session = session;
	live::Result set = live::SetUserState(0, state);
	if (set != live::Result::SUCCESS && set != live::Result::NOT_SIGNED_IN)
		Log("the player's state", set);
}

// --- Hosting

HostInfo CurrentHostInfo(live::SessionSlots *slots)
{
	HostInfo info{};
	std::memcpy(info.magic, "XQ1", 4);
	int humans = 0, bots = 0, most = 0;
	xe_ServerPlayers(&humans, &bots, &most);
	most = std::min(most, MAX_LIVE_PLAYERS);
	info.port = static_cast<uint16_t>(xe_CvarInteger("net_port"));
	info.gameType = static_cast<uint8_t>(xe_CvarInteger("g_gametype"));
	info.players = static_cast<uint8_t>(humans + bots);
	info.maxPlayers = static_cast<uint8_t>(most);
	std::snprintf(info.map, sizeof(info.map), "%s", xe_CvarString("mapname"));
	std::snprintf(info.name, sizeof(info.name), "%s", CleanName(xe_CvarString("sv_hostname")).c_str());
	// the bots hold their places: a console joins only where the server has room
	slots->publicFilled = static_cast<uint32_t>(std::max(humans + bots, 1));
	slots->publicOpen = static_cast<uint32_t>(std::max(most - std::max(humans + bots, 1), 0));
	return info;
}

void Listen(const HostInfo &info)
{
	live::ListenOptions listen;
	listen.data = std::as_bytes(std::span(&info, 1));
	live::Result listening = live::StartListening(hosted.id, listen);
	if (listening != live::Result::SUCCESS)
		Log("the host's answers", listening);
}

// What the service lets the console send is shared by the players of the other consoles
void SetServerRate()
{
	uint32_t limit = live::GetConnectionInfo().upstreamLimitBitsPerSecond;
	if (limit == 0) {
		xe_CvarSet("sv_maxRate", "0");
		return;
	}
	int rate = static_cast<int>(limit / 8 * 9 / 10 / (MAX_LIVE_PLAYERS - 1));
	xe_CvarSetValue("sv_maxRate", static_cast<float>(std::max(rate, 3000)));
}

void StopHosting()
{
	if (hosting) {
		live::Result deleted = live::StartDeleteSession(hosted.id);
		live::Result unregistered = live::UnregisterSessionKey(hosted.id);
		if (deleted != live::Result::SUCCESS && deleted != live::Result::NOT_SIGNED_IN)
			Log("the session's end", deleted);
		if (unregistered != live::Result::SUCCESS)
			Log("the session's key", unregistered);
		PublishState(false, live::SessionId{});
		xe_CvarSet("sv_maxRate", "0");
		GiveNameBack();
	}
	hosting = false;
	creating = false;
	hostWantedAt = 0;
}

void StepHosting(int now)
{
	bool server = xe_ServerRunning() != 0;
	if (hosting && !server) {
		StopHosting();
		return;
	}
	if (hostWantedAt && !hosting && !creating) {
		if (!server) {
			if (now - hostWantedAt > 90000)
				hostWantedAt = 0;   // the game never started
			return;
		}
		live::SessionOptions options;
		advertised = CurrentHostInfo(&options.slots);
		advertisedSlots = options.slots;
		live::Result result = live::StartCreateSession(options);
		if (result == live::Result::SUCCESS) {
			creating = true;
		} else if (result != live::Result::BUSY) {
			Log("the session", result);
			SetNotice("XBOX LIVE: THE GAME IS NOT ADVERTISED (" + Describe(result) + ")");
			hostWantedAt = 0;
		}
		return;
	}
	if (!hosting || now - hostCheckedAt < 2000)
		return;
	hostCheckedAt = now;
	live::SessionSlots slots;
	HostInfo info = CurrentHostInfo(&slots);
	if (std::memcmp(&info, &advertised, sizeof(info)) != 0) {
		advertised = info;
		Listen(info);
	}
	if (slotsPending || slots.publicOpen != advertisedSlots.publicOpen || slots.publicFilled != advertisedSlots.publicFilled) {
		live::SessionOptions options;
		options.slots = slots;
		live::Result result = live::StartUpdateSession(hosted.id, options);
		slotsPending = result == live::Result::BUSY;   // again at the next look
		if (result == live::Result::SUCCESS)
			advertisedSlots = slots;
		else if (!slotsPending)
			Log("the session's slots", result);
	}
}

void SessionRequestDone(const live::Event &event)
{
	if (!creating)
		return;
	creating = false;
	hostWantedAt = 0;
	if (event.result != live::Result::SUCCESS || !live::GetHostedSession(&hosted)) {
		Log("the session", event.result);
		SetNotice("XBOX LIVE: THE GAME IS NOT ADVERTISED (" + Describe(event.result) + ")");
		return;
	}
	live::Result registered = live::RegisterSessionKey(hosted.id, hosted.key);
	if (registered != live::Result::SUCCESS && registered != live::Result::ALREADY_REGISTERED) {
		Log("the session's key", registered);
		SetNotice("XBOX LIVE: THE GAME IS NOT ADVERTISED (" + Describe(registered) + ")");
		live::Result deleted = live::StartDeleteSession(hosted.id);
		(void)deleted;
		return;
	}
	hosting = true;
	Listen(advertised);
	SetServerRate();
	PublishState(true, hosted.id);
	xe_Print("Xbox Live: the game is advertised\n");
}

// --- Joining

void LeaveJoined()
{
	if (!joined)
		return;
	live::Result released = live::ReleaseSecureAddress(joinedHost);
	live::Result unregistered = live::UnregisterSessionKey(joinedSession);
	(void)released;
	(void)unregistered;
	PublishState(false, live::SessionId{});
	GiveNameBack();
	joined = false;
}

void StepJoined(int now)
{
	if (!joined)
		return;
	xeConnState_t state = xe_ConnectionState();
	if (state > XE_CA_DISCONNECTED)
		joinConnecting = true;
	// the connection ended, or never got under way (the screen's change of colour depth comes before it)
	if ((joinConnecting && state <= XE_CA_DISCONNECTED) || (!joinConnecting && now - joinedAt > 30000))
		LeaveJoined();
}

bool JoinFound(Found &target, std::string *why)
{
	if (hosting || joined || xe_ConnectionState() > XE_CA_DISCONNECTED) {
		if (why)
			*why = "LEAVE THE GAME FIRST";
		return false;
	}
	if (target.port == 0) {
		if (why)
			*why = "THE HOST DID NOT ANSWER";
		return false;
	}
	live::Result registered = live::RegisterSessionKey(target.session, target.key);
	if (registered != live::Result::SUCCESS && registered != live::Result::ALREADY_REGISTERED)
		return Fail(why, registered);
	network::Ipv4Address host;
	live::Result translated = live::GetSecureAddress(target.host, target.session, &host);
	if (translated != live::Result::SUCCESS) {
		live::Result unregistered = live::UnregisterSessionKey(target.session);
		(void)unregistered;
		return Fail(why, translated);
	}
	joined = true;
	joinConnecting = false;
	joinedAt = xe_Milliseconds();
	joinedSession = target.session;
	joinedHost = host;
	TakeGamertagAsName();
	PublishState(true, target.session);
	char command[96];
	std::snprintf(command, sizeof(command), "connect %u.%u.%u.%u:%u\n", host.octets[0], host.octets[1], host.octets[2],
	              host.octets[3], target.port);
	StartGame(command);
	return true;
}

// --- Searching

void RebuildGames()
{
	games.clear();
	gameIndex.clear();
	for (size_t n = 0; n < found.size(); n++) {
		if (!found[n].reached)
			continue;
		games.push_back(found[n].game);
		gameIndex.push_back(n);
	}
}

void StartLookup(size_t first)
{
	std::array<live::QualityTarget, live::MAX_QUALITY_TARGETS> targets;
	size_t count = std::min(found.size() - first, targets.size());
	for (size_t n = 0; n < count; n++)
		targets[n] = {found[first + n].host, found[first + n].session, found[first + n].key};
	live::QualityOptions options;
	options.probes = 4;
	live::Result result = count ? live::StartQualityLookup(std::span(targets).first(count), options, &lookup) :
	                              live::Result::FAILED;
	if (result != live::Result::SUCCESS) {
		if (count)
			Log("the hosts' measuring", result);
		lookup = 0;
		searchRunning = false;
		for (Found &game : found)
			game.done = true;
		return;
	}
	lookupFirst = first;
	lookupCount = count;
	lookupAt = xe_Milliseconds();
}

void SearchDone(const live::Event &event)
{
	if (searchFor == SearchFor::NOTHING)
		return;
	found.clear();
	if (event.result != live::Result::SUCCESS) {
		Log("the search", event.result);
		searchRunning = false;
		if (searchFor == SearchFor::JOIN)
			SetNotice("XBOX LIVE: THE GAME WAS NOT FOUND");
		searchFor = SearchFor::NOTHING;
		RebuildGames();
		return;
	}
	size_t count = std::min(live::GetSearchResultCount(), MAX_GAMES);
	{
		char line[96];
		std::snprintf(line, sizeof(line), "Xbox Live: the search found %u sessions\n", static_cast<unsigned>(live::GetSearchResultCount()));
		xe_Print(line);
	}
	for (size_t n = 0; n < count; n++) {
		live::SearchResult result;
		if (!live::GetSearchResult(n, &result))
			continue;
		if (hosting && result.session == hosted.id)
			continue;   // this console's own
		if (searchFor == SearchFor::JOIN && !(result.session == searchSession))
			continue;   // a service may answer a search for one session with others too
		Found game;
		game.session = result.session;
		game.key = result.key;
		game.host = result.host;
		found.push_back(game);
	}
	RebuildGames();
	if (found.empty()) {
		searchRunning = false;
		if (searchFor == SearchFor::JOIN)
			SetNotice("XBOX LIVE: THE GAME WAS NOT FOUND");
		searchFor = SearchFor::NOTHING;
		return;
	}
	StartLookup(0);
}

void LookupDone(const live::Event &event)
{
	if (event.lookup != lookup || lookup == 0)
		return;
	for (size_t n = 0; n < lookupCount; n++) {
		Found &game = found[lookupFirst + n];
		live::QualityInfo info{};
		game.done = true;
		bool have = live::GetQualityInfo(lookup, n, &info);
		char line[160];
		std::snprintf(line, sizeof(line), "Xbox Live: host %u: %s, %u probes answered of %u sent, %u ms round trip, %u bytes of data, after %d ms\n",
		              static_cast<unsigned>(lookupFirst + n), have && info.contacted ? "answered" : "no answer", info.probesAnswered,
		              info.probesSent, info.medianRoundTripMilliseconds, static_cast<unsigned>(info.data.size()), xe_Milliseconds() - lookupAt);
		xe_Print(line);
		if (!have || !info.contacted || info.disabled || info.data.size() < sizeof(HostInfo))
			continue;
		HostInfo host;
		std::memcpy(&host, info.data.data(), sizeof(host));
		if (std::memcmp(host.magic, "XQ1", 4) != 0)
			continue;
		host.map[sizeof(host.map) - 1] = 0;
		host.name[sizeof(host.name) - 1] = 0;
		game.reached = true;
		game.port = host.port;
		game.game.name = host.name;
		game.game.map = host.map;
		game.game.gameType = host.gameType;
		game.game.players = host.players;
		game.game.maxPlayers = host.maxPlayers;
		game.game.ping = info.medianRoundTripMilliseconds == 0xFFFF ? -1 : info.medianRoundTripMilliseconds;
	}
	live::ReleaseQualityLookup(lookup);
	lookup = 0;
	RebuildGames();
	if (lookupFirst + lookupCount < found.size()) {
		StartLookup(lookupFirst + lookupCount);
		return;
	}
	searchRunning = false;
	if (searchFor == SearchFor::JOIN) {
		std::string why;
		if (found.empty() || !JoinFound(found[0], &why))
			SetNotice("XBOX LIVE: NOT JOINED" + (why.empty() ? std::string() : " (" + why + ")"));
	}
	searchFor = SearchFor::NOTHING;
}

bool StartSearchFor(SearchFor what, const live::SessionId *session, std::string *why)
{
	if (searchRunning) {
		if (why)
			*why = "A SEARCH IS UNDER WAY";
		return false;
	}
	if (lookup) {
		live::ReleaseQualityLookup(lookup);
		lookup = 0;
	}
	searchReply.resize(std::max(live::GetSearchReplyBytes(MAX_GAMES, {}), live::MIN_SEARCH_REPLY_BYTES));
	live::Result result;
	if (session) {
		result = live::StartFindSession(*session, searchReply);
	} else {
		live::SearchOptions options;
		options.query = SEARCH_QUERY;
		options.maximumResults = MAX_GAMES;
		options.replyBuffer = searchReply;
		result = live::StartSearch(options);
	}
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	searchFor = what;
	searchSession = session ? *session : live::SessionId{};
	searchRunning = true;
	found.clear();
	RebuildGames();
	return true;
}

// --- Friends

void ReadFriends()
{
	friendCount = live::GetFriends(0, friendList);
	friends.clear();
	for (size_t n = 0; n < friendCount; n++) {
		const live::Friend &f = friendList[n];
		FriendRow row{};
		row.id = f.id;
		row.gamertag = f.gamertag.data();
		row.online = f.online;
		row.playing = f.playing;
		row.joinable = f.joinable && !IsZero(f.session);
		row.requestSent = f.requestSent;
		row.requestReceived = f.requestReceived;
		row.inviteSent = f.inviteSent;
		row.inviteReceived = f.inviteReceived;
		row.inviteAccepted = f.inviteAccepted;
		row.inviteRejected = f.inviteRejected;
		row.sameTitle = f.titleId == TITLE_ID;
		friends.push_back(row);
	}
	// what was not there before is told of: after a sign-in what came while the player was away, then each as it comes
	std::vector<Asking> now;
	for (size_t n = 0; n < friendCount; n++) {
		const live::Friend &f = friendList[n];
		auto look = [&](bool invite, uint64_t time, const char *text) {
			Asking one{f.id, invite, time};
			now.push_back(one);
			if (std::find(asking.begin(), asking.end(), one) == asking.end())
				Arrived(Arrival::FRIEND, std::string(f.gamertag.data()) + text);
		};
		if (f.requestReceived)
			look(false, 0, " WANTS TO BE YOUR FRIEND");
		if (f.inviteReceived)
			look(true, f.inviteTime, f.titleId == TITLE_ID || f.titleId == 0 ? " INVITES YOU TO A GAME" : " INVITES YOU TO ANOTHER GAME");
	}
	asking = std::move(now);
}

void InviteReceived()
{
	ReadFriends();
	live::AcknowledgeNewInvite(0);
}

// --- The sign-in's changes

void SignedIn()
{
	gamertag = live::GetUser(0).gamertag.data();
	failure.clear();
	live::Result watching = live::WatchFriends(0);
	if (watching != live::Result::SUCCESS)
		Log("the friends list", watching);
	ReadFriends();
	StartMessages();
	signingInByItself = false;
	SetNotice(gamertag + " SIGNED IN");
	char line[160];
	live::ConnectionInfo connection = live::GetConnectionInfo();
	std::snprintf(line, sizeof(line), "Xbox Live: signed in as %s (NAT %s, seen at %u.%u.%u.%u:%u)\n", gamertag.c_str(),
	              live::DescribeNATType(live::GetNATType()), connection.publicAddress.octets[0], connection.publicAddress.octets[1],
	              connection.publicAddress.octets[2], connection.publicAddress.octets[3], connection.publicPort);
	xe_Print(line);
	if (hasPendingInvite) {
		hasPendingInvite = false;
		std::string why;
		if (!StartSearchFor(SearchFor::JOIN, &pendingInvite, &why))
			SetNotice("XBOX LIVE: THE INVITATION'S GAME WAS NOT FOUND");
	}
}

void SignInEnded(live::Result why)
{
	// the consoles of the session went with the sign-in
	bool wasPlaying = hosting || joined;
	if (joined && xe_ConnectionState() > XE_CA_DISCONNECTED)
		xe_Command("disconnect\n");
	joined = false;
	hosting = false;
	creating = false;
	hostWantedAt = 0;
	searchRunning = false;
	searchFor = SearchFor::NOTHING;
	lookup = 0;
	found.clear();
	RebuildGames();
	friends.clear();
	asking.clear();
	joinNext.reset();
	publishedLocal = false;
	StopMessages();
	GiveNameBack();
	xe_CvarSet("sv_maxRate", "0");
	if (why != live::Result::SUCCESS) {
		failure = Describe(why);
		if (!signingDomain.empty())
			failure += " (THIS PROFILE IS FOR " + signingDomain + ")";
		Log("the sign-in ended", why);
		if (signingInByItself)
			SetNotice("NOT SIGNED IN: " + failure);
		else if (wasPlaying || GetState() == State::SIGNED_OUT)
			SetNotice("XBOX LIVE: " + failure);
	}
	signingInByItself = false;
}

// An invitation to xquake that the player accepted in another title or the dashboard: sign that player in and join
void TakeInvite()
{
	live::AcceptedInvite invite;
	if (!live::TakeAcceptedInvite(&invite) || IsZero(invite.inviter.session))
		return;
	ReadAccounts();
	for (size_t n = 0; n < accounts.size(); n++) {
		if (accounts[n].id != invite.acceptedBy || accounts[n].passcode)
			continue;
		uint8_t none[4] = {};
		std::string why;
		if (SignIn(n, none, &why)) {
			pendingInvite = invite.inviter.session;
			hasPendingInvite = true;
		}
		return;
	}
}

// The account as the settings name it: "gamertag@domain"
std::string AddressOf(const std::string &name, const std::string &service)
{
	return name + "@" + service;
}

// The accounts that sign in by themselves, one of each service, as the settings keep them: "one@xb.live;two@..."
std::vector<std::string> AutomaticAddresses()
{
	std::vector<std::string> list;
	std::string kept = xe_CvarString("xbl_autoSignIn");
	for (size_t at = 0; at < kept.size();) {
		size_t end = std::min(kept.find(';', at), kept.size());
		if (end > at)
			list.push_back(kept.substr(at, end - at));
		at = end + 1;
	}
	return list;
}

bool IsAutomatic(const std::string &address)
{
	std::vector<std::string> list = AutomaticAddresses();
	return std::any_of(list.begin(), list.end(), [&](const std::string &one) { return SameDomain(one, address); });
}

// The account in the place of its service's one (automatic), or without it
void SetAutomatic(const std::string &name, const std::string &service, bool automatic)
{
	std::string kept;
	for (const std::string &one : AutomaticAddresses())
		if (!SameDomain(one.substr(one.rfind('@') + 1), service))
			kept += (kept.empty() ? "" : ";") + one;
	if (automatic)
		kept += (kept.empty() ? "" : ";") + AddressOf(name, service);
	xe_CvarSet("xbl_autoSignIn", kept.c_str());
}

// Signs in the account that does so by itself, once, when the network is up after the start
void SignInByItself()
{
	std::string wanted = xe_CvarString("xbl_autoSignIn");
	if (wanted.empty() || started || *xe_CvarString("xbl_auto"))
		return;
	ReadAccounts();
	for (size_t n = 0; n < accounts.size(); n++) {
		if (accounts[n].passcode || accounts[n].elsewhere || !SignsInAutomatically(n))
			continue;
		uint8_t none[4] = {};
		std::string why;
		signingInByItself = SignIn(n, none, &why);
		if (!signingInByItself)
			SetNotice("NOT SIGNED IN: " + why);
		return;
	}
}

// Leaves the game this console is in, if any, and then joins the session
void JoinSession(const live::SessionId &session)
{
	joinNext = session;
	joinNextAt = xe_Milliseconds();
	if (InAnyGame())
		xe_Command("disconnect\n");
}

void StepJoinNext(int now)
{
	if (!joinNext)
		return;
	if (now - joinNextAt > 30000) {
		joinNext.reset();
		SetNotice("XBOX LIVE: NOT JOINED");
		return;
	}
	// the game is left, its session with it, and the menus are back in their colours
	if (InAnyGame() || creating || searchRunning || MenuColoursPending())
		return;
	live::SessionId session = *joinNext;
	joinNext.reset();
	std::string why;
	if (!StartSearchFor(SearchFor::JOIN, &session, &why))
		SetNotice("XBOX LIVE: NOT JOINED (" + why + ")");
}

// In a game that is not on Xbox Live the friends see the player playing, with nothing to join
void StepLocalGame()
{
	bool local = xe_ConnectionState() == XE_CA_ACTIVE && !hosting && !creating && !hostWantedAt && !joined;
	if (local == publishedLocal)
		return;
	publishedLocal = local;
	if (!hosting && !joined)
		PublishState(local, live::SessionId{});
}

}  // namespace

// --- The sign-in

// The accounts of the service the console is set to come first, in the order the console gives (last signed in
// first): the same gamertag can be stored for two services, and another service's account is refused
void ReadAccounts()
{
	std::array<live::StoredUser, live::MAX_STORED_USERS> stored;
	size_t count = live::GetStoredUsers(stored);
	live::ConsoleAccount console{};
	consoleDomain.clear();
	if (live::GetConsoleAccount(&console) == live::Result::SUCCESS)
		consoleDomain = console.domain.data();
	accounts.clear();
	for (size_t n = 0; n < count; n++) {
		live::StoredUserDetails details{};
		std::string domain;
		if (live::GetStoredUserDetails(stored[n].id, &details) == live::Result::SUCCESS)
			domain = details.domain.data();
		bool elsewhere = !consoleDomain.empty() && !domain.empty() && !SameDomain(domain, consoleDomain);
		accounts.push_back(Account{stored[n].id, stored[n].gamertag.data(), stored[n].requiresPasscode, domain, elsewhere});
	}
	std::stable_partition(accounts.begin(), accounts.end(), [](const Account &account) { return !account.elsewhere; });
}

const std::string &ConsoleDomain()
{
	return consoleDomain;
}

const std::vector<Account> &Accounts()
{
	return accounts;
}

static std::array<live::PasscodeInput, live::PASSCODE_INPUTS> ToPasscode(const uint8_t inputs[4])
{
	std::array<live::PasscodeInput, live::PASSCODE_INPUTS> code{};
	for (size_t n = 0; n < code.size(); n++)
		code[n] = static_cast<live::PasscodeInput>(inputs[n]);
	return code;
}

bool CheckPasscode(size_t account, const uint8_t inputs[4])
{
	return account < accounts.size() && live::CheckPasscode(accounts[account].id, ToPasscode(inputs));
}

bool SignIn(size_t account, const uint8_t passcode[4], std::string *why)
{
	if (account >= accounts.size())
		return false;
	if (accounts[account].elsewhere) {
		if (why)
			*why = "CONSOLE SET TO " + consoleDomain + " SERVICE";
		return false;
	}
	if (!xe_NetworkReady()) {
		if (why)
			*why = "THE NETWORK IS STILL STARTING";
		return false;
	}
	// The service is the one the console is set to: its DNS servers answer the sign-in's names. xbl_devDns is a
	// developer's override for a test service, set in an autoexec.cfg and never saved with the settings
	if (std::optional<network::Ipv4Address> dns = network::ParseAddress(xe_CvarString("xbl_devDns")); dns) {
		bool taken = network::SetDnsServers(*dns, *dns);
		xe_Print((std::string("Xbox Live: xbl_devDns ") + xe_CvarString("xbl_devDns") + (taken ? " replaces the console's DNS servers\n" : " was not taken\n")).c_str());
	}
	if (xe_CvarInteger("xbl_log")) {
		// Live's steps, and every ten seconds each thread's stack use and the free memory, on the debug output
		live::SetLogLevel(live::LogLevel::STEPS);
		xodk_debug_output_start_state_lines(10);
	}
	live::SignInOptions options;
	options.players[0].user = accounts[account].id;
	options.players[0].passcode = ToPasscode(passcode);
	live::Result result = live::StartSignIn(options);
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	started = true;
	failure.clear();
	gamertag = accounts[account].gamertag;
	domain = accounts[account].domain;
	passcodeUsed = accounts[account].passcode;
	signingDomain = accounts[account].elsewhere ? accounts[account].domain : std::string();
	return true;
}

void SignOut()
{
	if (!started)
		return;
	if (joined && xe_ConnectionState() > XE_CA_DISCONNECTED)
		xe_Command("disconnect\n");
	StopHosting();
	LeaveJoined();
	StopMessages();
	live::StopWatchingFriends(0);
	live::SignOut();
}

bool SignsInAutomatically(size_t account)
{
	return account < accounts.size() && IsAutomatic(AddressOf(accounts[account].gamertag, accounts[account].domain));
}

bool SetSignsInAutomatically(size_t account, bool automatic)
{
	if (account >= accounts.size() || (automatic && accounts[account].passcode))
		return false;
	SetAutomatic(accounts[account].gamertag, accounts[account].domain, automatic);
	return true;
}

bool SignsInAutomatically()
{
	return !gamertag.empty() && IsAutomatic(AddressOf(gamertag, domain));
}

bool SetSignsInAutomatically(bool automatic)
{
	if (gamertag.empty() || (automatic && passcodeUsed))
		return false;
	SetAutomatic(gamertag, domain, automatic);
	return true;
}

State GetState()
{
	if (!started)
		return State::SIGNED_OUT;
	switch (live::GetSignInState()) {
	case live::SignInState::SIGNING_IN: return State::SIGNING_IN;
	case live::SignInState::SIGNED_IN: return State::SIGNED_IN;
	case live::SignInState::FAILED: return State::FAILED;
	default: return State::SIGNED_OUT;
	}
}

std::string FailureText()
{
	return failure;
}

std::string Gamertag()
{
	return gamertag;
}

const std::string &Domain()
{
	return domain;
}

const char *NatText()
{
	switch (live::GetNATType()) {
	case live::NATType::OPEN: return "OPEN";
	case live::NATType::MODERATE: return "MODERATE";
	case live::NATType::STRICT: return "STRICT";
	default: return "UNKNOWN";
	}
}

bool HasFriendRequest()
{
	return started && (live::GetNotifications(0) & live::NOTIFICATION_FRIEND_REQUEST) != 0;
}

bool HasInvite()
{
	return started && (live::GetNotifications(0) & live::NOTIFICATION_INVITE) != 0;
}

// For tests from an autoexec.cfg, without the menus: xbl_auto "host <map>" signs the first account in and hosts
// that map, "join" signs it in and joins the first game found, looking every ten seconds; xbl_log 1 has Live write
// its steps to the debug output
static void StepAutomation(int now)
{
	static int state = 0, triedAt = 0;
	std::string wanted = xe_CvarString("xbl_auto");
	if (wanted.empty() || !xe_NetworkReady())
		return;
	if (state == 0) {
		if (xe_CvarInteger("xbl_log"))
			live::SetLogLevel(live::LogLevel::STEPS);
		ReadAccounts();
		uint8_t none[4] = {};
		std::string why;
		if (accounts.empty() || !SignIn(0, none, &why)) {
			xe_Print(("Xbox Live: xbl_auto: no sign-in: " + why + "\n").c_str());
			state = 3;
			return;
		}
		state = 1;
	} else if (state == 1 && GetState() == State::SIGNED_IN) {
		if (wanted.rfind("host ", 0) == 0) {
			HostNextGame();
			xe_CvarSet("sv_maxclients", "8");
			xe_CvarSet("sv_hostname", (gamertag + "'S XQUAKE").c_str());
			StartGame(("wait ; wait ; map " + wanted.substr(5) + "\nwait 3\n").c_str());
			for (int n = 0; n < xe_CvarInteger("xbl_autoBots"); n++) {
				static const char *const BOTS[] = {"sarge", "grism", "major", "tony", "merman", "kyonshi", "ayumi"};
				xe_Command((std::string("addbot ") + BOTS[n % 7] + " 3\n").c_str());
			}
			state = 3;
		} else {
			state = 2;
		}
	} else if (state == 2 && !joined && !searchRunning && now - triedAt > 10000) {
		triedAt = now;
		std::string why;
		if (!games.empty() && JoinBest(&why))
			state = 3;
		else
			StartSearch();
	} else if (state == 1 && GetState() == State::FAILED) {
		state = 3;
	}
}

void Frame()
{
	static bool nameChecked = false;
	if (!nameChecked) {
		nameChecked = true;
		GiveNameBack();   // a name left taken when the console was switched off
	}
	if (!inviteChecked && xe_NetworkReady()) {
		inviteChecked = true;
		TakeInvite();
	}
	if (inviteChecked && !automaticChecked) {
		automaticChecked = true;
		SignInByItself();
	}
	StepAutomation(xe_Milliseconds());
	if (!started)
		return;
	int now = xe_Milliseconds();
	live::Update();
	live::Event event;
	while (live::NextEvent(&event)) {
		MessagesEvent(event);
		switch (event.kind) {
		case live::EventKind::SIGNED_IN: SignedIn(); break;
		case live::EventKind::SIGN_IN_ENDED: SignInEnded(event.result); break;
		case live::EventKind::SESSION_REQUEST_DONE: SessionRequestDone(event); break;
		case live::EventKind::SEARCH_DONE: SearchDone(event); break;
		case live::EventKind::QUALITY_LOOKUP_DONE: LookupDone(event); break;
		case live::EventKind::CONSOLE_LOST:
			if (joined && event.console == joinedHost && xe_ConnectionState() > XE_CA_DISCONNECTED) {
				SetNotice("XBOX LIVE: THE HOST IS GONE");
				xe_Command("disconnect\n");
			}
			break;
		case live::EventKind::HOSTED_SESSION_LOST:
			if (hosting && event.session == hosted.id) {
				// the service no longer has the session: advertise the game anew
				live::Result unregistered = live::UnregisterSessionKey(hosted.id);
				(void)unregistered;
				hosting = false;
				hostWantedAt = now;
			}
			break;
		case live::EventKind::FRIENDS_CHANGED: ReadFriends(); break;
		case live::EventKind::INVITE_RECEIVED: InviteReceived(); break;
		case live::EventKind::FRIENDS_REQUEST_DONE:
			if (event.result != live::Result::SUCCESS)
				SetNotice("XBOX LIVE: " + Describe(event.result));
			break;
		case live::EventKind::GAMERTAG_REQUEST_DONE:
			SetNotice(event.result == live::Result::SUCCESS ? "FRIEND REQUEST SENT" :
			          event.result == live::Result::NOT_IN_LIST ? "NO PLAYER HAS THAT GAMERTAG" :
			                                                       "FRIEND REQUEST: " + Describe(event.result));
			break;
		default: break;
		}
	}
	// with xbl_log, the network thread's stack every ten seconds, beside the engine's own stats lines
	static int statsAt = 0;
	if (xe_CvarInteger("xbl_log") && now - statsAt >= 10000) {
		statsAt = now;
		live::Diagnostics diagnostics = live::GetDiagnostics();
		char line[160];
		std::snprintf(line, sizeof(line), "stats: Xbox Live: network stack %u of %u bytes used, %d KB of memory free\n",
		              static_cast<unsigned>(diagnostics.networkStackUsedBytes), static_cast<unsigned>(diagnostics.networkStackBytes),
		              xe_FreeMemoryKB());
		xe_Print(line);
	}
	if (live::GetSignInState() != live::SignInState::SIGNED_IN)
		return;
	StepHosting(now);
	StepJoined(now);
	StepJoinNext(now);
	StepLocalGame();
	StepMessages();
}

static void AddNotice(Arrival what, const std::string &text)
{
	if (notices.size() >= MAX_NOTICES)
		notices.pop_front();
	notices.push_back(Notice{text, what});
}

bool TakeNotice(Notice *notice)
{
	if (notices.empty())
		return false;
	*notice = std::move(notices.front());
	notices.pop_front();
	return true;
}

void SetNotice(const std::string &text)
{
	AddNotice(Arrival::NONE, text);
}

void Arrived(Arrival what, const std::string &text)
{
	AddNotice(what, text);
	recentArrival = what;
	recentArrivalAt = xe_Milliseconds();
	xe_PlaySound("sound/misc/menu2.wav");
}

Arrival RecentArrival()
{
	return xe_Milliseconds() - recentArrivalAt < RECENT_MILLISECONDS ? recentArrival : Arrival::NONE;
}

int Waiting()
{
	return static_cast<int>(asking.size()) + UnreadMessages();
}

// --- Hosting and joining

void HostNextGame()
{
	if (GetState() != State::SIGNED_IN)
		return;
	LeaveJoined();
	TakeGamertagAsName();
	hostWantedAt = std::max(xe_Milliseconds(), 1);
}

bool Hosting()
{
	return hosting;
}

bool InSession()
{
	return GetState() == State::SIGNED_IN && (hosting || (joined && joinConnecting));
}

int MaxPlayers()
{
	return MAX_LIVE_PLAYERS;
}

void StartSearch()
{
	if (GetState() == State::SIGNED_IN)
		StartSearchFor(SearchFor::LIST, nullptr, nullptr);
}

bool Searching()
{
	return searchRunning;
}

const std::vector<Game> &Games()
{
	return games;
}

bool Join(size_t game, std::string *why)
{
	if (game >= gameIndex.size())
		return false;
	return JoinFound(found[gameIndex[game]], why);
}

bool JoinBest(std::string *why)
{
	size_t best = games.size();
	for (size_t n = 0; n < games.size(); n++) {
		if (games[n].players >= games[n].maxPlayers || games[n].ping < 0)
			continue;
		if (best == games.size() || games[n].ping < games[best].ping)
			best = n;
	}
	if (best == games.size()) {
		if (why)
			*why = "NO GAME HAS ROOM";
		return false;
	}
	return Join(best, why);
}

// --- Friends

const std::vector<FriendRow> &Friends()
{
	return friends;
}

bool InAnyGame()
{
	return hosting || joined || xe_ConnectionState() > XE_CA_DISCONNECTED;
}

static const live::Friend *FriendAt(size_t row)
{
	return row < friendCount && row < friends.size() && friendList[row].id == friends[row].id ? &friendList[row] : nullptr;
}

bool JoinFriend(size_t row, std::string *why)
{
	const live::Friend *f = FriendAt(row);
	if (!f || IsZero(f->session))
		return false;
	if (f->titleId != TITLE_ID) {
		if (why)
			*why = "NOT PLAYING XQUAKE";
		return false;
	}
	JoinSession(f->session);
	return true;
}

bool InviteFriend(size_t row, std::string *why)
{
	const live::Friend *f = FriendAt(row);
	if (!f)
		return false;
	if (!InSession()) {
		if (why)
			*why = "HOST OR JOIN A GAME FIRST";
		return false;
	}
	live::UserId id = f->id;
	live::Result result = live::InviteFriends(0, hosting ? hosted.id : joinedSession, std::span(&id, 1));
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	ReadFriends();
	return true;
}

bool AnswerInvite(size_t row, bool accept, std::string *why)
{
	const live::Friend *f = FriendAt(row);
	if (!f)
		return false;
	live::SessionId session = f->session;   // read before the answer, which clears it
	bool here = f->titleId == TITLE_ID || f->titleId == 0;
	live::Result result = live::AnswerInvite(0, f->id, accept ? live::InviteAnswer::ACCEPT : live::InviteAnswer::DECLINE);
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	ReadFriends();
	if (!accept)
		return true;
	if (!here) {
		SetNotice("ACCEPTED: START THAT GAME TO JOIN");
		return true;
	}
	JoinSession(session);
	return true;
}

bool AnswerRequest(size_t row, bool accept, std::string *why)
{
	const live::Friend *f = FriendAt(row);
	if (!f)
		return false;
	live::Result result = live::AnswerFriendRequest(0, f->id, accept ? live::RequestAnswer::ACCEPT : live::RequestAnswer::DECLINE);
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	ReadFriends();
	return true;
}

bool RemoveFriend(size_t row, std::string *why)
{
	const live::Friend *f = FriendAt(row);
	if (!f)
		return false;
	live::Result result = live::RemoveFriend(0, f->id);
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	ReadFriends();
	return true;
}

bool AddFriend(const std::string &name, std::string *why)
{
	live::Result result = live::RequestFriendByGamertag(0, name);
	if (result != live::Result::SUCCESS)
		return Fail(why, result);
	return true;
}

}  // namespace xui::xbl

// Each frame of the client (cl_main.c), whether the menus are up or not
extern "C" void XUI_LiveFrame(void)
{
	xui::xbl::Frame();
}
