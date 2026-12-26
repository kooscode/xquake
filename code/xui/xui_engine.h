/*
===========================================================================
Copyright (C) 2026 xquake contributors

This file is part of xquake, which is built on the Quake III Arena source code.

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
// xui_engine.h -- what the console's menus (code/xui, C++ on XODK's widgets) take from the engine, in plain C types,
// so the menus never include the engine's headers. xui_engine.c is the engine's side: it is the "ui" module the client
// loads (Sys_LoadStaticModule), turns the client's calls into the menus' (XUI_*), and gives them the engine's services
// (xe_*).

#ifndef XUI_ENGINE_H
#define XUI_ENGINE_H

#ifdef __cplusplus
extern "C" {
#endif

// The controller's buttons as the menus take them (from the keys the client passes: the pad's own, and the arrows,
// enter and escape it makes of the D-pad, A, B and START while a menu is up).
typedef enum {
	XUI_BUTTON_NONE,
	XUI_BUTTON_UP,
	XUI_BUTTON_DOWN,
	XUI_BUTTON_LEFT,
	XUI_BUTTON_RIGHT,
	XUI_BUTTON_A,
	XUI_BUTTON_B,
	XUI_BUTTON_X,
	XUI_BUTTON_Y,
	XUI_BUTTON_LEFT_SHOULDER,	// BLACK and WHITE on the original controller's SDL mapping
	XUI_BUTTON_RIGHT_SHOULDER,
	XUI_BUTTON_LEFT_TRIGGER,
	XUI_BUTTON_RIGHT_TRIGGER,
	XUI_BUTTON_START,
	XUI_BUTTON_BACK,
	XUI_BUTTON_LEFT_THUMB,
	XUI_BUTTON_RIGHT_THUMB
} xuiButton_t;

// What the client asks a menu to be (ui_public.h's uiMenuCommand_t)
typedef enum {
	XUI_MENU_NONE,
	XUI_MENU_MAIN,
	XUI_MENU_INGAME,
	XUI_MENU_NEED_CD,
	XUI_MENU_BAD_CD_KEY,
	XUI_MENU_TEAM,
	XUI_MENU_POSTGAME
} xuiMenu_t;

// The connection's state (client.h's connstate_t)
typedef enum {
	XE_CA_UNINITIALIZED,
	XE_CA_DISCONNECTED,
	XE_CA_AUTHORIZING,
	XE_CA_CONNECTING,
	XE_CA_CHALLENGING,
	XE_CA_CONNECTED,
	XE_CA_LOADING,
	XE_CA_PRIMED,
	XE_CA_ACTIVE,
	XE_CA_CINEMATIC
} xeConnState_t;

// --- The menus, called by the engine (xui_main.cpp)

void XUI_Init( int inGameLoad );
void XUI_Shutdown( void );
void XUI_Button( xuiButton_t button, int down, int repeat );
void XUI_Refresh( int realtime );
int XUI_IsFullscreen( void );
void XUI_SetActiveMenu( xuiMenu_t menu );
int XUI_ConsoleCommand( int realtime );
void XUI_DrawConnectScreen( int overlay );
// Draws the menus over the finished frame, just before the swap (the renderer's GLimp_EndFrame).
void XUI_DrawOverlay( void );

// --- The engine's services (xui_engine.c)

void xe_Print( const char *text );
int xe_Milliseconds( void );

const char *xe_CvarString( const char *name );	// "" for a cvar that does not exist; good until the cvar changes
float xe_CvarValue( const char *name );
int xe_CvarInteger( const char *name );
void xe_CvarSet( const char *name, const char *value );
void xe_CvarSetValue( const char *name, float value );
void xe_CvarCreate( const char *name, const char *value, int archive );

void xe_Command( const char *text );			// run after this frame's commands, as trap_Cmd_ExecuteText( EXEC_APPEND )
int xe_Argc( void );
const char *xe_Argv( int n );

void xe_SetMenuActive( int active );			// the key catcher: the menus take the keys, or the game does
int xe_MenuActive( void );

xeConnState_t xe_ConnectionState( void );
const char *xe_ServerName( void );				// the server being connected to
const char *xe_ConnectMessage( void );			// what the connection says while it waits
int xe_DownloadProgress( char *name, int nameSize, int *count, int *size );	// 1 while a file downloads
const char *xe_ConfigString( int index );		// "" when not set; good until the next game state
int xe_ServerInfoString( char *info, int size );	// CS_SERVERINFO
const char *xe_ErrorMessage( void );			// com_errorMessage: why the last game ended, "" when none

const char *xe_InfoValue( const char *info, const char *key );	// a static buffer of the engine's
int xe_ClientNum( void );						// the client the view follows (a spectator's is another's)
int xe_OwnClientNum( void );					// the player's own client in the game
// The controller hint the cgame asks for this frame (XE_HINT_*, as cg_public.h's XQUAKE_HINT_*), 0 for none
#define XE_HINT_JOIN		1
#define XE_HINT_RESPAWN		2
int xe_GameHint( void );
int xe_ButtonForCommand( const char *command );	// the pad button bound to command (an xuiButton_t), -1 for none
int xe_ServerRunning( void );					// this console runs the game's server
// The players in this console's server: the people, the bots, and the most it takes
void xe_ServerPlayers( int *humans, int *bots, int *maxClients );
int xe_TotalMemoryKB( void );					// the console's memory: 65536, or 131072 with the upgrade
int xe_FreeMemoryKB( void );
int xe_NetworkReady( void );					// the console's network has started and its sockets are open

// Games on the local network, as the last "localservers" found them
typedef struct {
	char	name[ 64 ];
	char	map[ 64 ];
	char	address[ 64 ];
	int		clients, maxClients;
	int		ping;
	int		gameType;
} xeServer_t;
int xe_LocalServerCount( void );
int xe_LocalServer( int n, xeServer_t *server );

void *xe_ReadFile( const char *path, int *length );	// NULL when missing; free with xe_FreeFile
void xe_FreeFile( void *data );
int xe_FileList( const char *path, const char *extension, char *list, int size );
int xe_FileLength( const char *path );			// -1 when missing	// names one after another, each ended by a 0

void xe_PlaySound( const char *name );			// a menu sound (registered on first use)

// The arenas (maps) and bots of the game data: scripts/arenas.txt, *.arena, bots.txt and *.bot (xui_game.c)
void xe_LoadGameInfo( void );
int xe_NumArenas( void );
const char *xe_ArenaInfo( int index );			// in the order read; "num" says its number
const char *xe_ArenaInfoByNumber( int num );
const char *xe_ArenaInfoByMap( const char *map );
const char *xe_SpecialArenaInfo( const char *tag );	// "training" or "final"
int xe_NumBots( void );
const char *xe_BotInfo( int index );

// The single player campaign's progress (g_spScores1-5, g_spAwards): arenas in tiers of four
#define XE_ARENAS_PER_TIER 4
int xe_NumSPArenas( void );
int xe_NumSPTiers( void );
void xe_GetBestScore( int level, int *score, int *skill );
void xe_SetBestScore( int level, int score );
void xe_LogAward( int award, int data );
int xe_AwardLevel( int award );
int xe_TierCompleted( int levelWon );
int xe_CurrentGame( void );
void xe_NewGame( void );

#ifdef __cplusplus
}
#endif

#endif
