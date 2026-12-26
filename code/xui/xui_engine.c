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
// xui_engine.c -- the engine's side of the console's menus: the "ui" module the client loads, and the services the
// menus (code/xui/*.cpp) use, in xui_engine.h's plain types.

#include "../client/client.h"
#include "../ui/ui_public.h"
#include "xui_engine.h"

// The renderer's swap calls this, when set, after the frame is drawn and before it is shown (sdl_glimp.c)
extern void ( *GLimp_Overlay )( void );

/*
====================
xui_dllEntry and xui_vmMain

The module's entry points, as a native ui module's (Sys_LoadStaticModule): the client's calls (ui_public.h's
uiExport_t) passed to the menus.
====================
*/
void QDECL xui_dllEntry( intptr_t ( QDECL *syscallptr )( intptr_t arg, ... ) ) {
	// the menus call the engine directly (xe_*), not through the system calls
	(void)syscallptr;
}

static xuiButton_t XUI_ButtonForKey( int key ) {
	switch ( key ) {
	case K_UPARROW: case K_KP_UPARROW: case K_PAD0_DPAD_UP: case K_PAD0_LEFTSTICK_UP:
		return XUI_BUTTON_UP;
	case K_DOWNARROW: case K_KP_DOWNARROW: case K_PAD0_DPAD_DOWN: case K_PAD0_LEFTSTICK_DOWN:
		return XUI_BUTTON_DOWN;
	case K_LEFTARROW: case K_KP_LEFTARROW: case K_PAD0_DPAD_LEFT: case K_PAD0_LEFTSTICK_LEFT:
		return XUI_BUTTON_LEFT;
	case K_RIGHTARROW: case K_KP_RIGHTARROW: case K_PAD0_DPAD_RIGHT: case K_PAD0_LEFTSTICK_RIGHT:
		return XUI_BUTTON_RIGHT;
	// While a menu is up the client makes enter of A and escape of B, BACK and START (sdl_input.c, IN_MenuKeyFor)
	case K_ENTER: case K_KP_ENTER: case K_PAD0_A:
		return XUI_BUTTON_A;
	case K_ESCAPE: case K_BACKSPACE: case K_PAD0_B:
		return XUI_BUTTON_B;
	case K_PAD0_X:
		return XUI_BUTTON_X;
	case K_PAD0_Y:
		return XUI_BUTTON_Y;
	case K_PAD0_LEFTSHOULDER: case K_PGUP:
		return XUI_BUTTON_LEFT_SHOULDER;
	case K_PAD0_RIGHTSHOULDER: case K_PGDN:
		return XUI_BUTTON_RIGHT_SHOULDER;
	case K_PAD0_LEFTTRIGGER:
		return XUI_BUTTON_LEFT_TRIGGER;
	case K_PAD0_RIGHTTRIGGER:
		return XUI_BUTTON_RIGHT_TRIGGER;
	case K_PAD0_START:
		return XUI_BUTTON_START;
	case K_PAD0_BACK:
		return XUI_BUTTON_BACK;
	case K_PAD0_LEFTSTICK_CLICK:
		return XUI_BUTTON_LEFT_THUMB;
	case K_PAD0_RIGHTSTICK_CLICK:
		return XUI_BUTTON_RIGHT_THUMB;
	default:
		return XUI_BUTTON_NONE;
	}
}

intptr_t xui_vmMain( int command, int arg0, int arg1, int arg2, int arg3, int arg4, int arg5, int arg6, int arg7,
	int arg8, int arg9, int arg10, int arg11 ) {
	switch ( command ) {
	case UI_GETAPIVERSION:
		return UI_API_VERSION;

	case UI_INIT:
		GLimp_Overlay = XUI_DrawOverlay;
		XUI_Init( arg0 );
		return 0;

	case UI_SHUTDOWN:
		GLimp_Overlay = NULL;
		XUI_Shutdown( );
		return 0;

	case UI_KEY_EVENT:
		// typed characters (K_CHAR_FLAG) are not used: text is typed on the menus' own keyboard
		if ( !( arg0 & K_CHAR_FLAG ) ) {
			xuiButton_t button = XUI_ButtonForKey( arg0 );

			if ( button != XUI_BUTTON_NONE ) {
				XUI_Button( button, arg1, 0 );
			}
		}
		return 0;

	case UI_MOUSE_EVENT:
		return 0;

	case UI_REFRESH:
		XUI_Refresh( arg0 );
		return 0;

	case UI_IS_FULLSCREEN:
		return XUI_IsFullscreen( );

	case UI_SET_ACTIVE_MENU:
		XUI_SetActiveMenu( (xuiMenu_t)arg0 );
		return 0;

	case UI_CONSOLE_COMMAND:
		return XUI_ConsoleCommand( arg0 );

	case UI_DRAW_CONNECT_SCREEN:
		XUI_DrawConnectScreen( arg0 );
		return 0;

	case UI_HASUNIQUECDKEY:
		return qfalse;

	default:
		return -1;
	}
}

// --- The engine's services

void xe_Print( const char *text ) {
	Com_Printf( "%s", text );
}

int xe_Milliseconds( void ) {
	return Sys_Milliseconds( );
}

const char *xe_CvarString( const char *name ) {
	return Cvar_VariableString( name );
}

float xe_CvarValue( const char *name ) {
	return Cvar_VariableValue( name );
}

int xe_CvarInteger( const char *name ) {
	return Cvar_VariableIntegerValue( name );
}

void xe_CvarSet( const char *name, const char *value ) {
	Cvar_Set( name, value );
}

void xe_CvarSetValue( const char *name, float value ) {
	Cvar_SetValue( name, value );
}

void xe_CvarCreate( const char *name, const char *value, int archive ) {
	Cvar_Get( name, value, archive ? CVAR_ARCHIVE : 0 );
}

void xe_Command( const char *text ) {
	Cbuf_AddText( text );
}

int xe_Argc( void ) {
	return Cmd_Argc( );
}

const char *xe_Argv( int n ) {
	return Cmd_Argv( n );
}

void xe_SetMenuActive( int active ) {
	// the console keeps the keys while it is down
	int catcher = Key_GetCatcher( ) & ~KEYCATCH_UI;

	Key_SetCatcher( catcher | ( active ? KEYCATCH_UI : 0 ) );
}

int xe_MenuActive( void ) {
	return ( Key_GetCatcher( ) & KEYCATCH_UI ) != 0;
}

xeConnState_t xe_ConnectionState( void ) {
	return (xeConnState_t)clc.state;
}

const char *xe_ServerName( void ) {
	return clc.servername;
}

const char *xe_ConnectMessage( void ) {
	return clc.serverMessage;
}

int xe_DownloadProgress( char *name, int nameSize, int *count, int *size ) {
	if ( !clc.download || !*clc.downloadName ) {
		return 0;
	}

	Q_strncpyz( name, clc.downloadName, nameSize );
	*count = clc.downloadCount;
	*size = clc.downloadSize;
	return 1;
}

const char *xe_ConfigString( int index ) {
	int offset;

	if ( index < 0 || index >= MAX_CONFIGSTRINGS ) {
		return "";
	}

	offset = cl.gameState.stringOffsets[ index ];
	return offset ? cl.gameState.stringData + offset : "";
}

int xe_ServerInfoString( char *info, int size ) {
	Q_strncpyz( info, xe_ConfigString( CS_SERVERINFO ), size );
	return *info != 0;
}

const char *xe_ErrorMessage( void ) {
	return xe_CvarString( "com_errorMessage" );
}

const char *xe_InfoValue( const char *info, const char *key ) {
	return Info_ValueForKey( info, key );
}

void *xe_ReadFile( const char *path, int *length ) {
	void *data = NULL;
	long size = FS_ReadFile( path, &data );

	if ( size < 0 || !data ) {
		return NULL;
	}

	if ( length ) {
		*length = (int)size;
	}
	return data;
}

void xe_FreeFile( void *data ) {
	if ( data ) {
		FS_FreeFile( data );
	}
}

int xe_FileList( const char *path, const char *extension, char *list, int size ) {
	return FS_GetFileList( path, extension, list, size );
}

int xe_FileLength( const char *path ) {
	long length = FS_FOpenFileRead( path, NULL, qfalse );

	return length > 0 ? (int)length : -1;
}

void xe_PlaySound( const char *name ) {
	sfxHandle_t sound = S_RegisterSound( name, qfalse );

	if ( sound ) {
		S_StartLocalSound( sound, CHAN_LOCAL_SOUND );
	}
}

int xe_ClientNum( void ) {
	return cl.snap.ps.clientNum;
}

int xe_OwnClientNum( void ) {
	return clc.clientNum;
}

// The cgame's controller hint: asked for each frame it applies, so one not asked for in the last quarter second is over
static int gameHint, gameHintAt;

void XE_SetGameHint( int hint ) {
	gameHint = hint;
	gameHintAt = cls.realtime;
}

int xe_GameHint( void ) {
	return clc.state == CA_ACTIVE && cls.realtime - gameHintAt < 250 ? gameHint : 0;
}

int xe_ButtonForCommand( const char *command ) {
	int key;

	for ( key = K_PAD0_A; key <= K_PAD0_RIGHTTRIGGER; key++ ) {
		const char *binding = Key_GetBinding( key );

		if ( key >= K_PAD0_LEFTSTICK_LEFT && key <= K_PAD0_RIGHTSTICK_DOWN ) {
			continue;	// the sticks' directions move and look
		}
		if ( binding && !Q_stricmp( binding, command ) ) {
			return XUI_ButtonForKey( key );
		}
	}
	return -1;
}

int xe_ServerRunning( void ) {
	return com_sv_running && com_sv_running->integer;
}

void xe_ServerPlayers( int *humans, int *bots, int *maxClients ) {
	extern void SV_CountPlayers( int *humans, int *bots, int *maxClients );	// sv_main.c

	SV_CountPlayers( humans, bots, maxClients );
}

int xe_TotalMemoryKB( void ) {
	return Sys_TotalMemoryKB();
}

int xe_FreeMemoryKB( void ) {
	return Sys_FreeMemoryKB();
}

int xe_NetworkReady( void ) {
	return NET_ConsoleNetworkReady();
}

int xe_LocalServerCount( void ) {
	return cls.numlocalservers;
}

int xe_LocalServer( int n, xeServer_t *server ) {
	const serverInfo_t *info;

	if ( n < 0 || n >= cls.numlocalservers ) {
		return 0;
	}

	info = &cls.localServers[ n ];
	Q_strncpyz( server->name, info->hostName, sizeof( server->name ) );
	Q_strncpyz( server->map, info->mapName, sizeof( server->map ) );
	Q_strncpyz( server->address, NET_AdrToStringwPort( info->adr ), sizeof( server->address ) );
	server->clients = info->clients;
	server->maxClients = info->maxClients;
	server->ping = info->ping;
	server->gameType = info->gameType;
	return 1;
}
