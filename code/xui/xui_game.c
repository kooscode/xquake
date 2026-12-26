/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2026 xquake contributors

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// xui_game.c -- the game data's arenas and bots, and the single player campaign's progress, for the console's menus:
// q3_ui's ui_gameinfo.c (OpenArena 0.8.8) on the engine's own functions.

#include "../client/client.h"
#include "xui_engine.h"

#define MAX_ARENAS			1024
#define MAX_ARENAS_TEXT		8192
#define MAX_BOTS			1024
#define MAX_BOTS_TEXT		8192
#define POOL_SIZE			( 128 * 1024 )

// the same as the game's (bg_public.h): an award's number in g_spAwards
#define AWARD_PERFECT		5

static char		pool[ POOL_SIZE ];
static int		poolUsed;
static qboolean	outOfMemory;

static int		numArenas;
static char		*arenaInfos[ MAX_ARENAS ];
static int		numBots;
static char		*botInfos[ MAX_BOTS ];
static int		numSinglePlayerArenas;
static int		numSpecialSinglePlayerArenas;

static void *XE_Alloc( int size ) {
	char *p;

	if ( poolUsed + size > POOL_SIZE ) {
		outOfMemory = qtrue;
		return NULL;
	}

	p = &pool[ poolUsed ];
	poolUsed += ( size + 31 ) & ~31;
	return p;
}

/*
===============
XE_ParseInfos

The { key value ... } blocks of an arena or bot file as info strings.
===============
*/
static int XE_ParseInfos( char *buf, int max, char *infos[] ) {
	char	*token;
	int		count = 0;
	char	key[ MAX_TOKEN_CHARS ];
	char	info[ MAX_INFO_STRING ];

	while ( 1 ) {
		token = COM_Parse( &buf );
		if ( !token[0] ) {
			break;
		}
		if ( strcmp( token, "{" ) ) {
			Com_Printf( "Missing { in info file\n" );
			break;
		}

		if ( count == max ) {
			Com_Printf( "Max infos exceeded\n" );
			break;
		}

		info[0] = '\0';
		while ( 1 ) {
			token = COM_ParseExt( &buf, qtrue );
			if ( !token[0] ) {
				Com_Printf( "Unexpected end of info file\n" );
				break;
			}
			if ( !strcmp( token, "}" ) ) {
				break;
			}
			Q_strncpyz( key, token, sizeof( key ) );

			token = COM_ParseExt( &buf, qfalse );
			if ( !token[0] ) {
				strcpy( token, "<NULL>" );
			}
			Info_SetValueForKey( info, key, token );
		}

		// room for the arena's number, set later
		infos[ count ] = XE_Alloc( strlen( info ) + strlen( "\\num\\" ) + strlen( va( "%d", MAX_ARENAS ) ) + 1 );
		if ( infos[ count ] ) {
			strcpy( infos[ count ], info );
			count++;
		}
	}

	return count;
}

static int XE_LoadInfosFromFile( const char *filename, int max, char *infos[] ) {
	char	*text;
	char	buf[ MAX_ARENAS_TEXT > MAX_BOTS_TEXT ? MAX_ARENAS_TEXT : MAX_BOTS_TEXT ];
	long	len = FS_ReadFile( filename, (void **)&text );

	if ( len < 0 || !text ) {
		Com_Printf( S_COLOR_RED "file not found: %s\n", filename );
		return 0;
	}
	if ( len >= (long)sizeof( buf ) ) {
		Com_Printf( S_COLOR_RED "file too large: %s is %li, max allowed is %i\n", filename, len, (int)sizeof( buf ) );
		FS_FreeFile( text );
		return 0;
	}

	Com_Memcpy( buf, text, len );
	buf[ len ] = 0;
	FS_FreeFile( text );

	return XE_ParseInfos( buf, max, infos );
}

/*
===============
XE_LoadArenas

Every arena, numbered as q3_ui numbers them: the single player ones first (in tiers of four), then training and the
final one, then the rest.
===============
*/
static void XE_LoadArenas( void ) {
	char	dirlist[ 20 * 1024 ];
	char	*dirptr;
	int		numdirs, i, n, dirlen;
	int		singlePlayerNum, specialNum, otherNum;
	const char *arenasFile = Cvar_VariableString( "g_arenasFile" );

	numArenas = 0;
	numArenas += XE_LoadInfosFromFile( *arenasFile ? arenasFile : "scripts/arenas.txt", MAX_ARENAS, arenaInfos );

	numdirs = FS_GetFileList( "scripts", ".arena", dirlist, sizeof( dirlist ) );
	dirptr = dirlist;
	for ( i = 0; i < numdirs; i++, dirptr += dirlen + 1 ) {
		dirlen = strlen( dirptr );
		numArenas += XE_LoadInfosFromFile( va( "scripts/%s", dirptr ), MAX_ARENAS - numArenas, &arenaInfos[ numArenas ] );
	}
	Com_Printf( "%i arenas parsed\n", numArenas );
	if ( outOfMemory ) {
		Com_Printf( S_COLOR_YELLOW "WARNING: not enough memory in pool to load all arenas\n" );
	}

	numSinglePlayerArenas = 0;
	numSpecialSinglePlayerArenas = 0;
	for ( n = 0; n < numArenas; n++ ) {
		const char *type = Info_ValueForKey( arenaInfos[ n ], "type" );

		if ( *type && strstr( type, "single" ) ) {
			if ( *Info_ValueForKey( arenaInfos[ n ], "special" ) ) {
				numSpecialSinglePlayerArenas++;
			} else {
				numSinglePlayerArenas++;
			}
		}
	}

	n = numSinglePlayerArenas % XE_ARENAS_PER_TIER;
	if ( n != 0 ) {
		numSinglePlayerArenas -= n;
		Com_Printf( "%i arenas ignored to make count divisible by %i\n", n, XE_ARENAS_PER_TIER );
	}

	singlePlayerNum = 0;
	specialNum = singlePlayerNum + numSinglePlayerArenas;
	otherNum = specialNum + numSpecialSinglePlayerArenas + n;
	for ( n = 0; n < numArenas; n++ ) {
		const char *type = Info_ValueForKey( arenaInfos[ n ], "type" );
		int num;

		if ( *type && strstr( type, "single" ) ) {
			num = *Info_ValueForKey( arenaInfos[ n ], "special" ) ? specialNum++ : singlePlayerNum++;
		} else {
			num = otherNum++;
		}
		Info_SetValueForKey( arenaInfos[ n ], "num", va( "%i", num ) );
	}
}

static void XE_LoadBots( void ) {
	char	dirlist[ 1024 ];
	char	*dirptr;
	int		numdirs, i, dirlen;
	const char *botsFile = Cvar_VariableString( "g_botsFile" );

	numBots = 0;
	numBots += XE_LoadInfosFromFile( *botsFile ? botsFile : "scripts/bots.txt", MAX_BOTS, botInfos );

	numdirs = FS_GetFileList( "scripts", ".bot", dirlist, sizeof( dirlist ) );
	dirptr = dirlist;
	for ( i = 0; i < numdirs; i++, dirptr += dirlen + 1 ) {
		dirlen = strlen( dirptr );
		numBots += XE_LoadInfosFromFile( va( "scripts/%s", dirptr ), MAX_BOTS - numBots, &botInfos[ numBots ] );
	}
	Com_Printf( "%i bots parsed\n", numBots );
}

void xe_LoadGameInfo( void ) {
	poolUsed = 0;
	outOfMemory = qfalse;
	XE_LoadArenas( );
	XE_LoadBots( );
}

int xe_NumArenas( void ) {
	return numArenas;
}

const char *xe_ArenaInfo( int index ) {
	return index >= 0 && index < numArenas ? arenaInfos[ index ] : NULL;
}

const char *xe_ArenaInfoByNumber( int num ) {
	int n;

	for ( n = 0; n < numArenas; n++ ) {
		const char *value = Info_ValueForKey( arenaInfos[ n ], "num" );

		if ( *value && atoi( value ) == num ) {
			return arenaInfos[ n ];
		}
	}
	return NULL;
}

const char *xe_ArenaInfoByMap( const char *map ) {
	int n;

	for ( n = 0; n < numArenas; n++ ) {
		if ( !Q_stricmp( Info_ValueForKey( arenaInfos[ n ], "map" ), map ) ) {
			return arenaInfos[ n ];
		}
	}
	return NULL;
}

const char *xe_SpecialArenaInfo( const char *tag ) {
	int n;

	for ( n = 0; n < numArenas; n++ ) {
		if ( !Q_stricmp( Info_ValueForKey( arenaInfos[ n ], "special" ), tag ) ) {
			return arenaInfos[ n ];
		}
	}
	return NULL;
}

int xe_NumBots( void ) {
	return numBots;
}

const char *xe_BotInfo( int index ) {
	return index >= 0 && index < numBots ? botInfos[ index ] : NULL;
}

// --- The campaign

int xe_NumSPArenas( void ) {
	return numSinglePlayerArenas;
}

int xe_NumSPTiers( void ) {
	return numSinglePlayerArenas / XE_ARENAS_PER_TIER;
}

/*
===============
xe_GetBestScore

The player's best finish on a level (1 is first) and the skill it was at; 0 if they have not played it.
===============
*/
void xe_GetBestScore( int level, int *score, int *skill ) {
	int		n, skillScore, bestScore = 0, bestScoreSkill = 0;
	char	arenaKey[ 16 ];

	*score = 0;
	*skill = 0;
	if ( level < 0 || level > numArenas ) {
		return;
	}

	Com_sprintf( arenaKey, sizeof( arenaKey ), "l%i", level );
	for ( n = 1; n <= 5; n++ ) {
		skillScore = atoi( Info_ValueForKey( Cvar_VariableString( va( "g_spScores%i", n ) ), arenaKey ) );
		if ( skillScore < 1 || skillScore > 8 ) {
			continue;
		}
		if ( !bestScore || skillScore <= bestScore ) {
			bestScore = skillScore;
			bestScoreSkill = n;
		}
	}

	*score = bestScore;
	*skill = bestScoreSkill;
}

void xe_SetBestScore( int level, int score ) {
	int		skill, oldScore;
	char	arenaKey[ 16 ];
	char	scores[ MAX_INFO_VALUE ];

	if ( score < 1 || score > 8 ) {
		return;
	}

	skill = Cvar_VariableIntegerValue( "g_spSkill" );
	if ( skill < 1 || skill > 5 ) {
		return;
	}

	Q_strncpyz( scores, Cvar_VariableString( va( "g_spScores%i", skill ) ), sizeof( scores ) );
	Com_sprintf( arenaKey, sizeof( arenaKey ), "l%i", level );
	oldScore = atoi( Info_ValueForKey( scores, arenaKey ) );
	if ( oldScore && oldScore <= score ) {
		return;
	}

	Info_SetValueForKey( scores, arenaKey, va( "%i", score ) );
	Cvar_Set( va( "g_spScores%i", skill ), scores );
}

void xe_LogAward( int award, int data ) {
	char	key[ 16 ];
	char	awardData[ MAX_INFO_VALUE ];
	int		oldValue;

	if ( data == 0 || award < 0 || award > AWARD_PERFECT ) {
		return;
	}

	Q_strncpyz( awardData, Cvar_VariableString( "g_spAwards" ), sizeof( awardData ) );
	Com_sprintf( key, sizeof( key ), "a%i", award );
	oldValue = atoi( Info_ValueForKey( awardData, key ) );
	Info_SetValueForKey( awardData, key, va( "%i", oldValue + data ) );
	Cvar_Set( "g_spAwards", awardData );
}

int xe_AwardLevel( int award ) {
	char key[ 16 ];

	Com_sprintf( key, sizeof( key ), "a%i", award );
	return atoi( Info_ValueForKey( Cvar_VariableString( "g_spAwards" ), key ) );
}

/*
===============
xe_TierCompleted

The tier (from 1) that winning levelWon completed, 0 for training, -1 when the tier is not complete yet.
===============
*/
int xe_TierCompleted( int levelWon ) {
	int			tier = levelWon / XE_ARENAS_PER_TIER;
	int			level = tier * XE_ARENAS_PER_TIER;
	int			n, score, skill;
	const char	*info;

	if ( tier == xe_NumSPTiers( ) ) {
		info = xe_SpecialArenaInfo( "training" );
		if ( info && levelWon == atoi( Info_ValueForKey( info, "num" ) ) ) {
			return 0;
		}
		info = xe_SpecialArenaInfo( "final" );
		if ( !info || levelWon == atoi( Info_ValueForKey( info, "num" ) ) ) {
			return tier + 1;
		}
		return -1;
	}

	for ( n = 0; n < XE_ARENAS_PER_TIER; n++, level++ ) {
		xe_GetBestScore( level, &score, &skill );
		if ( score != 1 ) {
			return -1;
		}
	}
	return tier + 1;
}

/*
===============
xe_CurrentGame

The next level the player has not won: training first, then the tiers in order, then the final one.
===============
*/
int xe_CurrentGame( void ) {
	int			level, rank, skill;
	const char	*info = xe_SpecialArenaInfo( "training" );

	if ( info ) {
		level = atoi( Info_ValueForKey( info, "num" ) );
		xe_GetBestScore( level, &rank, &skill );
		if ( !rank || rank > 1 ) {
			return level;
		}
	}

	for ( level = 0; level < numSinglePlayerArenas; level++ ) {
		xe_GetBestScore( level, &rank, &skill );
		if ( !rank || rank > 1 ) {
			return level;
		}
	}

	info = xe_SpecialArenaInfo( "final" );
	return info ? atoi( Info_ValueForKey( info, "num" ) ) : -1;
}

void xe_NewGame( void ) {
	int n;

	for ( n = 1; n <= 5; n++ ) {
		Cvar_Set( va( "g_spScores%i", n ), "" );
	}
	Cvar_Set( "g_spAwards", "" );
	Cvar_Set( "g_spVideos", "" );
}
