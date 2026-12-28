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

/*
The original Xbox through XODK (the Xbox Open Development Kit). It takes
the place of sys_unix.c and sys_win32.c:

- the base data is read from the title's own folder or disc, D:
- the configuration and everything the game writes go to a save in
  E:\UDATA\<title ID>\, made through XODK's save API so that the
  dashboard lists it (and can delete it)
- folders are listed with XODK's storage API
- time, sleeping and message boxes come from SDL3
*/

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#include "sys_local.h"

#include <errno.h>
#include <stdio.h>
#include <malloc.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <SDL3/SDL.h>
#include <xodk.h>

// The save that holds the configuration, the screenshots and the demos.
#define XODK_SAVE_NAME "Settings"

// The main thread's stack: Quake 3 keeps large arrays in locals (the patch
// collision grid in CM_GeneratePatchCollide takes 325 KB, the renderer's
// patch subdivision 183 KB), more than XODK's default 256 KB.
const unsigned long xodk_main_thread_stack_size = 1024 * 1024;

/*
==================
Sys_DefaultHomePath

The save's folder, without its trailing separator, or "" when there is no
E: drive (the game then writes nowhere and runs on its defaults).
==================
*/
static char *Sys_DefaultHomePath( void )
{
	static char homePath[ MAX_OSPATH ];
	static qboolean found = qfalse;
	xodk_console_save_result result;
	size_t length;

	if( found )
		return homePath;
	found = qtrue;

	result = xodk_console_open_save( XODK_SAVE_NAME, homePath, sizeof( homePath ) );
	if( result != XODK_CONSOLE_SAVE_RESULT_SUCCESS )
	{
		Com_Printf( "WARNING: no save folder (%s); settings will not be kept\n",
			xodk_console_describe_save_result( result ) );
		homePath[ 0 ] = '\0';
		return homePath;
	}

	length = strlen( homePath );
	while( length > 3 && ( homePath[ length - 1 ] == '\\' || homePath[ length - 1 ] == '/' ) )
		homePath[ --length ] = '\0';

	return homePath;
}

char *Sys_DefaultHomeConfigPath( void ) { return Sys_DefaultHomePath(); }
char *Sys_DefaultHomeDataPath( void )   { return Sys_DefaultHomePath(); }
char *Sys_DefaultHomeStatePath( void )  { return Sys_DefaultHomePath(); }

char *Sys_SteamPath( void )          { return ""; }
char *Sys_GogPath( void )            { return ""; }
char *Sys_MicrosoftStorePath( void ) { return ""; }

/*
==============================================================

THE GAME MODULES

OpenArena's game (qagame) and cgame are compiled into the XBE, each
module's symbols renamed with its prefix (the Makefile), and dispatched
directly instead of through the QVM interpreter. The ui is the console's
own menus (code/xui), part of the engine: it keeps its memory between loads
and sets itself up again at each UI_INIT.

==============================================================
*/

typedef intptr_t ( QDECL *moduleSyscall_t )( intptr_t, ... );

#define STATIC_MODULE( prefix ) \
	void prefix##_dllEntry( moduleSyscall_t syscallptr ); \
	intptr_t prefix##_vmMain( int command, int arg0, int arg1, int arg2, int arg3, int arg4, int arg5, int arg6, \
		int arg7, int arg8, int arg9, int arg10, int arg11 );

STATIC_MODULE( qagame )
STATIC_MODULE( cgame )
STATIC_MODULE( xui )

// Markers around each module's data and bss (the Makefile puts the module's
// in .xxdat$m and .xxbss$m; the linker sorts $a, $m, $z)
#define MODULE_MARKERS( prefix, data, bss ) \
	__attribute__(( section( data "$a" ) )) static int prefix##_dataStart = 1; \
	__attribute__(( section( data "$z" ) )) static int prefix##_dataEnd = 1; \
	__attribute__(( section( bss "$a" ) )) static int prefix##_bssStart = 1; \
	__attribute__(( section( bss "$z" ) )) static int prefix##_bssEnd = 1;

MODULE_MARKERS( qagame, ".qgdat", ".qgbss" )
MODULE_MARKERS( cgame, ".cgdat", ".cgbss" )

int sys_staticModule;

static struct {
	const char *name;
	void ( *dllEntry )( moduleSyscall_t syscallptr );
	vmMainProc vmMain;
	byte *dataStart, *dataEnd, *bssStart, *bssEnd;
	byte *initialData;	// the data as it was before the first load
} staticModules[] = {
	{ "qagame", qagame_dllEntry, qagame_vmMain, (byte *)&qagame_dataStart, (byte *)&qagame_dataEnd,
		(byte *)&qagame_bssStart, (byte *)&qagame_bssEnd },
	{ "cgame", cgame_dllEntry, cgame_vmMain, (byte *)&cgame_dataStart, (byte *)&cgame_dataEnd,
		(byte *)&cgame_bssStart, (byte *)&cgame_bssEnd },
	{ "ui", xui_dllEntry, xui_vmMain, NULL, NULL, NULL, NULL },
};

/*
==================
Sys_LoadStaticModule
==================
*/
void *Sys_LoadStaticModule( const char *name, vmMainProc *entryPoint, intptr_t (QDECL *systemcalls)(intptr_t, ...) )
{
	int i;

	for( i = 0; i < ARRAY_LEN( staticModules ); i++ )
	{
		if( !Q_stricmp( name, staticModules[ i ].name ) )
		{
			byte *dataStart;
			size_t dataBytes, bssBytes;
			byte *bssStart;

			if( !staticModules[ i ].dataStart )
			{
				// a module of the engine's own (the console's menus)
				staticModules[ i ].dllEntry( systemcalls );
				*entryPoint = staticModules[ i ].vmMain;
				return SYS_STATIC_MODULE;
			}

			// As fresh as a QVM: the data as it was at start-up, the bss zero
			dataStart = staticModules[ i ].dataStart + sizeof( int );
			dataBytes = staticModules[ i ].dataEnd - dataStart;
			bssStart = staticModules[ i ].bssStart + sizeof( int );
			bssBytes = staticModules[ i ].bssEnd - bssStart;

			if( !staticModules[ i ].initialData )
			{
				staticModules[ i ].initialData = malloc( dataBytes );
				if( !staticModules[ i ].initialData )
					Com_Error( ERR_FATAL, "Sys_LoadStaticModule: no memory for %s's data", name );
				Com_Memcpy( staticModules[ i ].initialData, dataStart, dataBytes );
			}
			else
			{
				Com_Memcpy( dataStart, staticModules[ i ].initialData, dataBytes );
			}
			Com_Memset( bssStart, 0, bssBytes );
			Com_DPrintf( "%s: %u bytes of data, %u of bss\n", name, (unsigned)dataBytes, (unsigned)bssBytes );

			staticModules[ i ].dllEntry( systemcalls );
			*entryPoint = staticModules[ i ].vmMain;
			return SYS_STATIC_MODULE;
		}
	}

	return NULL;
}

#define PAD_STICKS \
	"bind PAD0_LEFTSTICK_UP +forward\n" \
	"bind PAD0_LEFTSTICK_DOWN +back\n" \
	"bind PAD0_LEFTSTICK_LEFT +moveleft\n" \
	"bind PAD0_LEFTSTICK_RIGHT +moveright\n" \
	"bind PAD0_RIGHTSTICK_UP +lookup\n" \
	"bind PAD0_RIGHTSTICK_DOWN +lookdown\n" \
	"bind PAD0_RIGHTSTICK_LEFT +left\n" \
	"bind PAD0_RIGHTSTICK_RIGHT +right\n" \
	"bind PAD0_BACK +scores\n"

/*
==================
Sys_PadLayout

The pad's bindings by name: "modern" (a modern shooter's: the right trigger
fires, the left one zooms, A jumps, B crouches) or "classic" (this port's
first: the left trigger jumps). NULL for a name it does not know.
==================
*/
const char *Sys_PadLayout( const char *name )
{
	if ( !Q_stricmp( name, "modern" ) )
		return
			PAD_STICKS
			"bind PAD0_RIGHTTRIGGER +attack\n"
			"bind PAD0_LEFTTRIGGER +zoom\n"
			"bind PAD0_A +moveup\n"
			"bind PAD0_B +movedown\n"
			"bind PAD0_X +button2\n"
			"bind PAD0_Y weapnext\n"
			"bind PAD0_RIGHTSHOULDER weapnext\n"
			"bind PAD0_LEFTSHOULDER weapprev\n"
			"bind PAD0_LEFTSTICK_CLICK +speed\n"
			"bind PAD0_RIGHTSTICK_CLICK \"weapon 1\"\n"
			"bind PAD0_DPAD_UP +button3\n"
			"bind PAD0_DPAD_DOWN +button2\n"
			"bind PAD0_DPAD_LEFT weapprev\n"
			"bind PAD0_DPAD_RIGHT weapnext\n";

	if ( !Q_stricmp( name, "classic" ) )
		return
			PAD_STICKS
			"bind PAD0_RIGHTTRIGGER +attack\n"
			"bind PAD0_LEFTTRIGGER +moveup\n"
			"bind PAD0_A +moveup\n"
			"bind PAD0_B +movedown\n"
			"bind PAD0_X weapprev\n"
			"bind PAD0_Y weapnext\n"
			"bind PAD0_RIGHTSHOULDER weapnext\n"
			"bind PAD0_LEFTSHOULDER weapprev\n"
			"bind PAD0_LEFTSTICK_CLICK +speed\n"
			"bind PAD0_RIGHTSTICK_CLICK centerview\n"
			"bind PAD0_DPAD_UP weapnext\n"
			"bind PAD0_DPAD_DOWN weapprev\n"
			"bind PAD0_DPAD_LEFT +button3\n"
			"bind PAD0_DPAD_RIGHT +zoom\n";

	return NULL;
}

/*
==================
Sys_ConsoleDefaults

Commands run after default.cfg and before the player's q3config.cfg: the
pad's bindings and settings that fit the console. Changes the player makes
are archived in q3config.cfg as usual and win over these.
==================
*/
const char *Sys_ConsoleDefaults( void )
{
	static char text[ 4096 ];

	Q_strncpyz( text, Sys_PadLayout( "modern" ), sizeof( text ) );
	Q_strcat( text, sizeof( text ),
		// The pad: the left stick moves, the right stick looks (the bindings
		// are Sys_PadLayout's).
		// OpenArena's game modules run as native code (Sys_LoadStaticModule)
		"set vm_game 0\n"
		"set vm_cgame 0\n"
		"set vm_ui 0\n"
		// a pure server would make the client load the cgame QVM
		"set sv_pure 0\n"
		"set in_joystick 1\n"
		"set in_joystickUseAnalog 1\n"
		"set joy_threshold 0.2\n"
		// j_yaw and j_pitch give the look stick's directions; its speeds are
		// j_lookSpeed and j_lookPitchSpeed (cl_pad.c).
		"set j_pitch 0.008\n"
		"set j_yaw -0.01\n"
		"set cl_run 1\n"
		// a wider view than OpenArena's 90 on a television across the room
		"set cg_fov 110\n"
		// no message of the day: id's server for it is gone, and looking its
		// name up stalls a connection to a game that is not on the local network
		"set cl_motd 0\n"
		// no network graph in the corner of a game on another console
		"set cg_lagometer 0\n"
		// The console's memory: textures at half size, compressed to DXT1
		// and DXT5 at load time (16 bits where they cannot be).
		"set r_picmip 1\n"
		"set r_texturebits 32\n"
		"set r_ext_compressed_textures 1\n"
		// no anisotropic filtering: at 720p on a 1.6, 4x on the four texture units of the world's pass cost about
		// 5 ms of the GPU's frame (world pass 13-16 ms with it, 8-9 ms without)
		"set r_ext_texture_filter_anisotropic 0\n"
		// no compiled vertex arrays: with XODK's GL to 0.1.14 a locked batch costs more than it saves (on a 1.6 at
		// 720p, 0.7 ms a frame more on pul1duel-oa: 1.3-1.8 us more staging a draw for 10-15% fewer bytes copied)
		"set r_ext_compiled_vertex_array 0\n"
		// 16-bit colour (the NV2A dithers it) halves the colour buffers and
		// the memory every blended pixel moves; 24-bit depth with stencil
		// keeps the GPU's early depth rejection, which 16-bit depth loses.
		"set r_colorbits 16\n"
		"set r_depthbits 24\n"
		"set r_stencilbits 8\n"
		"set r_mode -2\n"
		"set r_fullscreen 1\n"
		"set cg_drawFPS 0\n"
		// players' models loaded as they join, not drawn as the player's own until they die (a skirmish's bots join
		// just after the map)
		"set cg_deferPlayers 0\n"
		"set s_sdlSpeed 22050\n"
		// Mix sound every frame: with the engine's 50 ms between mixes, three frames' worth came in one frame
		// (about 5 ms on a 1.6), enough to push that frame past a vertical blank.
		"set s_mixPreStep 0.012\n" );

	return text;
}

/*
================
Sys_Milliseconds
================
*/
int curtime;
int Sys_Milliseconds( void )
{
	static Uint64 base = 0;
	Uint64 now = SDL_GetTicks();

	if( !base )
		base = now ? now : 1;

	curtime = (int)( now - base );
	return curtime;
}

/*
================
Sys_Microseconds
================
*/
unsigned long long Sys_Microseconds( void )
{
	return SDL_GetTicksNS() / 1000;
}

/*
==================
Sys_RandomBytes
==================
*/
qboolean Sys_RandomBytes( byte *string, int len )
{
	int i;

	for( i = 0; i < len; i++ )
		string[ i ] = (byte)SDL_rand_bits();

	return qtrue;
}

/*
==================
Sys_GetCurrentUser
==================
*/
char *Sys_GetCurrentUser( void )
{
	return "player";
}

/*
==================
Sys_LowPhysicalMemory

Always: 64 MB is low, so the renderer does not draw every image once at
load time and common does not touch all of its memory.
==================
*/
qboolean Sys_LowPhysicalMemory( void )
{
	return qtrue;
}

/*
==================
Sys_Basename
==================
*/
const char *Sys_Basename( char *path )
{
	char *last = path;
	char *p;

	for( p = path; *p; p++ )
	{
		if( ( *p == '\\' || *p == '/' ) && p[ 1 ] )
			last = p + 1;
	}

	return last;
}

/*
==================
Sys_Dirname
==================
*/
const char *Sys_Dirname( char *path )
{
	static char dir[ MAX_OSPATH ];
	char *p;

	Q_strncpyz( dir, path, sizeof( dir ) );
	p = strrchr( dir, '\\' );
	if( !p )
		p = strrchr( dir, '/' );

	if( p )
		*p = '\0';
	else
		Q_strncpyz( dir, ".", sizeof( dir ) );

	return dir;
}

/*
==============
Sys_FOpen
==============
*/
FILE *Sys_FOpen( const char *ospath, const char *mode )
{
	struct stat buf;

	// check if path exists and is a directory
	if( !stat( ospath, &buf ) && S_ISDIR( buf.st_mode ) )
		return NULL;

	return fopen( ospath, mode );
}

/*
==================
Sys_Mkdir
==================
*/
qboolean Sys_Mkdir( const char *path )
{
	struct stat buf;

	if( mkdir( path, 0750 ) == 0 )
		return qtrue;

	if( errno == EEXIST )
		return qtrue;

	return !stat( path, &buf ) && S_ISDIR( buf.st_mode );
}

/*
==================
Sys_Mkfifo
==================
*/
FILE *Sys_Mkfifo( const char *ospath )
{
	return NULL;
}

/*
==================
Sys_Cwd
==================
*/
char *Sys_Cwd( void )
{
	static char cwd[] = "D:";

	return cwd;
}

/*
==================
Sys_BinaryPathRelative
==================
*/
char *Sys_BinaryPathRelative( const char *relative )
{
	static char resolved[ MAX_OSPATH ];

	Com_sprintf( resolved, sizeof( resolved ), "%s%c%s", Sys_BinaryPath(), PATH_SEP, relative );
	return resolved;
}

/*
==============================================================

DIRECTORY SCANNING

==============================================================
*/

#define MAX_FOUND_FILES 0x1000

typedef struct
{
	char        **list;
	int         *numfiles;
	const char  *extension;
	int         extensionLength;
	qboolean    directoriesOnly;
	// Sys_ListFilteredFiles
	const char  *basedir;
	const char  *subdirs;
	char        *filter;
} listContext_t;

/*
==================
Sys_ListVisitor

One entry of Sys_ListFiles's folder.
==================
*/
static bool Sys_ListVisitor( const xodk_console_directory_entry *entry, void *context )
{
	listContext_t *c = context;
	int nameLength;

	if( *c->numfiles >= MAX_FOUND_FILES - 1 )
		return false;

	if( ( c->directoriesOnly && !entry->is_directory ) || ( !c->directoriesOnly && entry->is_directory ) )
		return true;

	if( *c->extension )
	{
		nameLength = strlen( entry->name );
		if( nameLength < c->extensionLength ||
			Q_stricmp( entry->name + nameLength - c->extensionLength, c->extension ) )
		{
			return true;
		}
	}

	c->list[ *c->numfiles ] = CopyString( entry->name );
	( *c->numfiles )++;
	return true;
}

void Sys_ListFilteredFiles( const char *basedir, char *subdirs, char *filter, char **list, int *numfiles );

/*
==================
Sys_ListFilteredVisitor

One entry of Sys_ListFilteredFiles's folder: folders are searched too.
==================
*/
static bool Sys_ListFilteredVisitor( const xodk_console_directory_entry *entry, void *context )
{
	listContext_t *c = context;
	char newsubdirs[ MAX_OSPATH ];
	char filename[ MAX_OSPATH ];

	if( *c->numfiles >= MAX_FOUND_FILES - 1 )
		return false;

	if( entry->is_directory )
	{
		if( strlen( c->subdirs ) )
			Com_sprintf( newsubdirs, sizeof( newsubdirs ), "%s\\%s", c->subdirs, entry->name );
		else
			Com_sprintf( newsubdirs, sizeof( newsubdirs ), "%s", entry->name );

		Sys_ListFilteredFiles( c->basedir, newsubdirs, c->filter, c->list, c->numfiles );

		if( *c->numfiles >= MAX_FOUND_FILES - 1 )
			return false;
	}

	Com_sprintf( filename, sizeof( filename ), "%s\\%s", c->subdirs, entry->name );
	if( !Com_FilterPath( c->filter, filename, qfalse ) )
		return true;

	c->list[ *c->numfiles ] = CopyString( filename );
	( *c->numfiles )++;
	return true;
}

/*
==================
Sys_ListFilteredFiles
==================
*/
void Sys_ListFilteredFiles( const char *basedir, char *subdirs, char *filter, char **list, int *numfiles )
{
	char search[ MAX_OSPATH ];
	listContext_t context;

	if( *numfiles >= MAX_FOUND_FILES - 1 )
		return;

	if( basedir[ 0 ] == '\0' )
		return;

	if( strlen( subdirs ) )
		Com_sprintf( search, sizeof( search ), "%s\\%s", basedir, subdirs );
	else
		Com_sprintf( search, sizeof( search ), "%s", basedir );

	memset( &context, 0, sizeof( context ) );
	context.list = list;
	context.numfiles = numfiles;
	context.basedir = basedir;
	context.subdirs = subdirs;
	context.filter = filter;

	xodk_console_list_directory( search, Sys_ListFilteredVisitor, &context );
}

/*
==================
Sys_ListFiles
==================
*/
char **Sys_ListFiles( const char *directory, const char *extension, char *filter, int *numfiles, qboolean wantsubs )
{
	int nfiles;
	char **listCopy;
	char *list[ MAX_FOUND_FILES ];
	int i;
	listContext_t context;

	if( filter )
	{
		nfiles = 0;
		Sys_ListFilteredFiles( directory, "", filter, list, &nfiles );

		list[ nfiles ] = NULL;
		*numfiles = nfiles;

		if( !nfiles )
			return NULL;

		listCopy = Z_Malloc( ( nfiles + 1 ) * sizeof( *listCopy ) );
		for( i = 0; i < nfiles; i++ )
			listCopy[ i ] = list[ i ];
		listCopy[ i ] = NULL;

		return listCopy;
	}

	if( directory[ 0 ] == '\0' )
	{
		*numfiles = 0;
		return NULL;
	}

	memset( &context, 0, sizeof( context ) );
	context.directoriesOnly = wantsubs;

	if( !extension )
		extension = "";

	if( extension[ 0 ] == '/' && extension[ 1 ] == 0 )
	{
		extension = "";
		context.directoriesOnly = qtrue;
	}

	nfiles = 0;
	context.list = list;
	context.numfiles = &nfiles;
	context.extension = extension;
	context.extensionLength = strlen( extension );

	if( xodk_console_list_directory( directory, Sys_ListVisitor, &context ) != XODK_CONSOLE_LIST_RESULT_SUCCESS &&
		!nfiles )
	{
		*numfiles = 0;
		return NULL;
	}

	list[ nfiles ] = NULL;
	*numfiles = nfiles;

	if( !nfiles )
		return NULL;

	listCopy = Z_Malloc( ( nfiles + 1 ) * sizeof( *listCopy ) );
	for( i = 0; i < nfiles; i++ )
		listCopy[ i ] = list[ i ];
	listCopy[ i ] = NULL;

	return listCopy;
}

/*
==================
Sys_FreeFileList
==================
*/
void Sys_FreeFileList( char **list )
{
	int i;

	if( !list )
		return;

	for( i = 0; list[ i ]; i++ )
		Z_Free( list[ i ] );

	Z_Free( list );
}

/*
==================
Sys_Sleep
==================
*/
void Sys_Sleep( int msec )
{
	if( msec == 0 )
		return;

	// With nothing to wait on, never wait indefinitely
	if( msec < 0 )
		msec = 10;

	SDL_Delay( msec );
}

/*
==============
Sys_ErrorDialog

Display an error message: on the debug output, and on screen until a pad
answers it (or a minute passes, so an unattended console still exits).
==============
*/
void Sys_ErrorDialog( const char *error )
{
	Sys_Print( va( "%s\n", error ) );
	Sys_Dialog( DT_ERROR, error, "Error" );
}

/*
==============
Sys_Dialog
==============
*/
dialogResult_t Sys_Dialog( dialogType_t type, const char *message, const char *title )
{
	SDL_MessageBoxFlags flags;

	switch( type )
	{
		case DT_ERROR:
			flags = SDL_MESSAGEBOX_ERROR;
			break;
		case DT_WARNING:
			flags = SDL_MESSAGEBOX_WARNING;
			break;
		case DT_YES_NO:
		case DT_OK_CANCEL:
			// Nobody may be there to answer: take the safe default.
			Com_Printf( "%s: %s\n", title, message );
			return type == DT_YES_NO ? DR_NO : DR_CANCEL;
		default:
			flags = SDL_MESSAGEBOX_INFORMATION;
			break;
	}

	SDL_SetHint( "XODK_MESSAGEBOX_TIMEOUT", "60000" );
	SDL_ShowSimpleMessageBox( flags, title, message, NULL );
	return DR_OK;
}

/*
==============
Sys_GLimpSafeInit
==============
*/
void Sys_GLimpSafeInit( void )
{
}

/*
==============
Sys_GLimpInit
==============
*/
void Sys_GLimpInit( void )
{
}

/*
==============
Sys_FreeMemoryKB

The console's free memory, which the title's heaps, the GPU's textures and
its framebuffers all come out of.
==============
*/
int Sys_FreeMemoryKB( void )
{
	return (int)( xodk_runtime_get_available_memory_bytes() / 1024 );
}

int Sys_TotalMemoryKB( void )
{
	return (int)( xodk_runtime_get_total_memory_bytes() / 1024 );
}

/*
==============
Sys_FreeTextureMemoryKB

What a texture still to load can use: the console's free memory and the room
inside the regions the GPU's heap already holds (it keeps them from one map to
the next, so the free memory alone reads low after the first map).
==============
*/
int Sys_FreeTextureMemoryKB( void )
{
	xodk_gpu_memory_statistics gpu = xodk_gpu_get_memory_statistics();
	size_t inHeap = gpu.reserved_bytes > gpu.used_bytes ? gpu.reserved_bytes - gpu.used_bytes : 0;

	return (int)( ( xodk_runtime_get_available_memory_bytes() + inHeap ) / 1024 );
}

/*
==============
Sys_TrimMemory

Gives the C heap's wholly free segments back to the system: after a game's sounds and pictures are freed, before the
window is made again.
==============
*/
void Sys_TrimMemory( void )
{
	malloc_trim( 0 );
}

/*
==============
Sys_PrintMemory
==============
*/
void Sys_PrintMemory( const char *when )
{
	xodk_gpu_memory_statistics gpu = xodk_gpu_get_memory_statistics();
	struct mallinfo heap = mallinfo();

	Sys_Print( va( "memory %s: %u KB free of %u KB (C heap: %u KB used, %u KB free in it, %u KB in mappings; GPU heap: %u KB used of %u KB in %u regions, %u objects)\n", when,
		(unsigned)( xodk_runtime_get_available_memory_bytes() / 1024 ),
		(unsigned)( xodk_runtime_get_total_memory_bytes() / 1024 ),
		(unsigned)( heap.uordblks / 1024 ), (unsigned)( heap.fordblks / 1024 ), (unsigned)( heap.hblkhd / 1024 ),
		(unsigned)( gpu.used_bytes / 1024 ), (unsigned)( gpu.reserved_bytes / 1024 ), (unsigned)gpu.region_count,
		(unsigned)gpu.allocation_count ) );
}

/*
==============
Sys_PlatformInit
==============
*/
void Sys_PlatformInit( void )
{
	// Blocks of 16 KB and more (a game's sounds, the renderer's larger blocks) each get a mapping of their own, which
	// free() gives back to the system at once. Shared with small blocks in the C heap's segments, the megabytes of
	// sounds a game freed stayed the heap's (one live block keeps a whole run of segments), and the menus' 32-bit
	// window, which needs the system's memory, could not be made after a game.
	mallopt( M_MMAP_THRESHOLD, 16 * 1024 );
	Sys_Print( va( "%s\n", xodk_console_describe_title_drive() ) );
	Sys_PrintMemory( "at start" );
}

/*
==============
Sys_PlatformExit
==============
*/
void Sys_PlatformExit( void )
{
}

/*
==============
Sys_SetEnv
==============
*/
void Sys_SetEnv( const char *name, const char *value )
{
	SDL_Environment *environment = SDL_GetEnvironment();

	if( value && *value )
		SDL_SetEnvironmentVariable( environment, name, value, true );
	else
		SDL_UnsetEnvironmentVariable( environment, name );
}

/*
==============
Sys_PID
==============
*/
int Sys_PID( void )
{
	return 1;
}

/*
==============
Sys_PIDIsRunning
==============
*/
qboolean Sys_PIDIsRunning( int pid )
{
	return qfalse;
}

/*
=================
Sys_DllExtension

Nothing is loaded as a DLL on the console.
=================
*/
qboolean Sys_DllExtension( const char *name )
{
	return COM_CompareExtension( name, DLL_EXT );
}

/*
==============
Sys_OpenFolderInPlatformFileManager
==============
*/
qboolean Sys_OpenFolderInPlatformFileManager( const char *path )
{
	return qfalse;
}

/*
=================
Sys_SetMaxFileLimit
=================
*/
qboolean Sys_SetMaxFileLimit( void )
{
	return qtrue;
}
