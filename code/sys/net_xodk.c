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

/*
The network on the original Xbox, for now: the loopback only, which is all
a local game (the client and the server in one title) needs. It takes the
place of qcommon/net_ip.c; network games will come through XODK's sockets.
*/

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"

#include <SDL3/SDL.h>

static cvar_t *net_enabled;

/*
=============
Sys_StringToAdr

Only the loopback has an address.
=============
*/
qboolean Sys_StringToAdr( const char *s, netadr_t *a, netadrtype_t family )
{
	if( !Q_stricmp( s, "localhost" ) || !strcmp( s, "127.0.0.1" ) )
	{
		Com_Memset( a, 0, sizeof( *a ) );
		a->type = NA_LOOPBACK;
		return qtrue;
	}

	return qfalse;
}

/*
===================
NET_CompareBaseAdrMask

Compare without port, and up to the bit number given in netmask.
===================
*/
qboolean NET_CompareBaseAdrMask( netadr_t a, netadr_t b, int netmask )
{
	byte cmpmask, *addra, *addrb;
	int curbyte;

	if( a.type != b.type )
		return qfalse;

	if( a.type == NA_LOOPBACK )
		return qtrue;

	if( a.type == NA_IP )
	{
		addra = (byte *) &a.ip;
		addrb = (byte *) &b.ip;

		if( netmask < 0 || netmask > 32 )
			netmask = 32;
	}
	else if( a.type == NA_IP6 )
	{
		addra = (byte *) &a.ip6;
		addrb = (byte *) &b.ip6;

		if( netmask < 0 || netmask > 128 )
			netmask = 128;
	}
	else
	{
		Com_Printf( "NET_CompareBaseAdr: bad address type\n" );
		return qfalse;
	}

	curbyte = netmask >> 3;

	if( curbyte && memcmp( addra, addrb, curbyte ) )
		return qfalse;

	netmask &= 0x07;
	if( netmask )
	{
		cmpmask = ( 1 << netmask ) - 1;
		cmpmask <<= 8 - netmask;

		if( ( addra[ curbyte ] & cmpmask ) == ( addrb[ curbyte ] & cmpmask ) )
			return qtrue;
	}
	else
		return qtrue;

	return qfalse;
}

/*
===================
NET_CompareBaseAdr

Compares without the port
===================
*/
qboolean NET_CompareBaseAdr( netadr_t a, netadr_t b )
{
	return NET_CompareBaseAdrMask( a, b, -1 );
}

const char *NET_AdrToString( netadr_t a )
{
	static char s[ NET_ADDRSTRMAXLEN ];

	if( a.type == NA_LOOPBACK )
		Com_sprintf( s, sizeof( s ), "loopback" );
	else if( a.type == NA_BOT )
		Com_sprintf( s, sizeof( s ), "bot" );
	else if( a.type == NA_IP )
		Com_sprintf( s, sizeof( s ), "%d.%d.%d.%d", a.ip[ 0 ], a.ip[ 1 ], a.ip[ 2 ], a.ip[ 3 ] );
	else
		Com_sprintf( s, sizeof( s ), "unknown" );

	return s;
}

const char *NET_AdrToStringwPort( netadr_t a )
{
	static char s[ NET_ADDRSTRMAXLEN ];

	if( a.type == NA_IP )
		Com_sprintf( s, sizeof( s ), "%s:%hu", NET_AdrToString( a ), (unsigned short)( ( a.port >> 8 ) | ( a.port << 8 ) ) );
	else
		Com_sprintf( s, sizeof( s ), "%s", NET_AdrToString( a ) );

	return s;
}

qboolean NET_CompareAdr( netadr_t a, netadr_t b )
{
	if( !NET_CompareBaseAdr( a, b ) )
		return qfalse;

	if( a.type == NA_IP || a.type == NA_IP6 )
		return a.port == b.port;

	return qtrue;
}

qboolean NET_IsLocalAddress( netadr_t adr )
{
	return adr.type == NA_LOOPBACK;
}

/*
==================
Sys_SendPacket

There is no network to send it to.
==================
*/
void Sys_SendPacket( int length, const void *data, netadr_t to )
{
}

/*
==================
Sys_IsLANAddress

LAN clients will have their rate var ignored
==================
*/
qboolean Sys_IsLANAddress( netadr_t adr )
{
	return adr.type == NA_LOOPBACK;
}

/*
==================
Sys_ShowIP
==================
*/
void Sys_ShowIP( void )
{
	Com_Printf( "No network: loopback only\n" );
}

void NET_JoinMulticast6( void )
{
}

void NET_LeaveMulticast6( void )
{
}

/*
====================
NET_Config
====================
*/
void NET_Config( qboolean enableNetworking )
{
}

/*
====================
NET_Init
====================
*/
void NET_Init( void )
{
	net_enabled = Cvar_Get( "net_enabled", "0", CVAR_LATCH | CVAR_ARCHIVE );
	Cmd_AddCommand( "net_restart", NET_Restart_f );
}

/*
====================
NET_Shutdown
====================
*/
void NET_Shutdown( void )
{
}

/*
====================
NET_Sleep

Sleeps msec: there are no sockets to wake up for.
====================
*/
void NET_Sleep( int msec )
{
	if( msec > 0 )
		SDL_Delay( msec );
}

/*
====================
NET_Restart_f
====================
*/
void NET_Restart_f( void )
{
	NET_Config( qtrue );
}
