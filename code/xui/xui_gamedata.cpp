// xui_gamedata.cpp -- what the menus read from the game data: game types, the arenas each can be played on, names.
//
// Copyright (C) 2026 xquake contributors. GPL-2.0-or-later, as the Quake III Arena source code it is linked with.

#include "xui_local.hpp"

#include <cctype>
#include <cstring>

namespace xui {

namespace {

// The words an arena's "type" lists for each game type (q3_ui's GametypeBits)
const char *ArenaTypeWord(GameType type)
{
	switch (type) {
	case GameType::FFA: return "ffa";
	case GameType::TOURNAMENT: return "tourney";
	case GameType::SINGLE_PLAYER: return "single";
	case GameType::TEAM: return "team";
	case GameType::CTF: return "ctf";
	case GameType::ONE_FLAG: return "oneflag";
	case GameType::OBELISK: return "overload";
	case GameType::HARVESTER: return "harvester";
	case GameType::ELIMINATION: return "elimination";
	case GameType::CTF_ELIMINATION: return "ctfelimination";
	case GameType::LMS: return "lms";
	case GameType::DOUBLE_D: return "dd";
	case GameType::DOMINATION: return "dom";
	}
	return "ffa";
}

bool ListsWord(const std::string &list, const char *word)
{
	size_t length = std::strlen(word);
	size_t at = 0;
	while (at < list.size()) {
		while (at < list.size() && std::isspace(static_cast<unsigned char>(list[at])))
			at++;
		size_t end = at;
		while (end < list.size() && !std::isspace(static_cast<unsigned char>(list[end])))
			end++;
		if (end - at == length && !strncasecmp(list.c_str() + at, word, length))
			return true;
		at = end;
	}
	return false;
}

}  // namespace

const char *GameTypeName(GameType type)
{
	switch (type) {
	case GameType::FFA: return "FREE FOR ALL";
	case GameType::TOURNAMENT: return "TOURNAMENT";
	case GameType::SINGLE_PLAYER: return "SINGLE PLAYER";
	case GameType::TEAM: return "TEAM DEATHMATCH";
	case GameType::CTF: return "CAPTURE THE FLAG";
	case GameType::ONE_FLAG: return "ONE FLAG CTF";
	case GameType::OBELISK: return "OVERLOAD";
	case GameType::HARVESTER: return "HARVESTER";
	case GameType::ELIMINATION: return "ELIMINATION";
	case GameType::CTF_ELIMINATION: return "CTF ELIMINATION";
	case GameType::LMS: return "LAST MAN STANDING";
	case GameType::DOUBLE_D: return "DOUBLE DOMINATION";
	case GameType::DOMINATION: return "DOMINATION";
	}
	return "";
}

bool IsTeamGame(GameType type)
{
	return type >= GameType::TEAM && type != GameType::LMS;
}

// An arena whose map does not fit a console with 64 MB (a console with 128 MB plays it): its file alone is 10 MB,
// read whole to be parsed while the server's side of it and the bots' routes are already in memory
static bool FitsThisConsole(const char *info)
{
	static const char *const LARGE[] = {"ctf_compromise"};
	if (xe_TotalMemoryKB() > 64 * 1024)
		return true;
	std::string map = InfoValue(info, "map");
	for (const char *large : LARGE)
		if (map == large)
			return false;
	return true;
}

std::vector<const char *> ArenasFor(GameType type)
{
	std::vector<const char *> arenas;
	const char *word = ArenaTypeWord(type);
	for (int n = 0; n < xe_NumArenas(); n++) {
		const char *info = xe_ArenaInfo(n);
		std::string types = InfoValue(info, "type");
		// an arena of no type is a free for all one
		if ((types.empty() ? type == GameType::FFA : ListsWord(types, word)) && FitsThisConsole(info))
			arenas.push_back(info);
	}
	return arenas;
}

std::string InfoValue(const char *info, const char *key)
{
	return info ? std::string(xe_InfoValue(info, key)) : std::string();
}

std::string ArenaTitle(const char *info)
{
	std::string name = CleanName(InfoValue(info, "longname"));
	return name.empty() ? InfoValue(info, "map") : name;
}

std::string CleanName(std::string_view name)
{
	std::string clean;
	clean.reserve(name.size());
	for (size_t i = 0; i < name.size(); i++) {
		// ^ and a character after it set a colour
		if (name[i] == '^' && i + 1 < name.size() && name[i + 1] != '^') {
			i++;
			continue;
		}
		if (static_cast<unsigned char>(name[i]) >= 32)
			clean += name[i];
	}
	return clean;
}

}  // namespace xui
