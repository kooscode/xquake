/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2026 XODK-Quake3 contributors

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

// The console on the original Xbox: everything printed goes to XODK's debug
// output (the debug serial port or the debugger), without colour codes.
// There is no input.

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#include "sys_local.h"

#include <xodk.h>

/*
==================
CON_Shutdown
==================
*/
void CON_Shutdown( void )
{
}

/*
==================
CON_Init
==================
*/
void CON_Init( void )
{
}

/*
==================
CON_Input
==================
*/
char *CON_Input( void )
{
	return NULL;
}

/*
==================
CON_Print

Lines are sent whole: the debug output takes at most a few hundred bytes
at a time, so text without a newline waits for the rest of its line.
==================
*/
void CON_Print( const char *msg )
{
	static char line[ XODK_DEBUG_OUTPUT_LINE_BYTES - 8 ];
	static int length = 0;

	while( *msg )
	{
		if( Q_IsColorString( msg ) )
		{
			msg += 2;
			continue;
		}

		if( *msg != '\r' )
			line[ length++ ] = *msg;

		if( *msg == '\n' || length == sizeof( line ) - 1 )
		{
			line[ length ] = '\0';
			xodk_debug_output_print( "%s", line );
			length = 0;
		}

		msg++;
	}
}
