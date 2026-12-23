/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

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

#include <SDL3/SDL.h>

#ifdef XODK
#include <xodk.h>
#endif

#include "../renderercommon/tr_common.h"
#include "../qcommon/qcommon.h"

/*
=================
GLimp_HasGamma

SDL3 has no gamma ramps: hardware gamma is there only where the platform
has its own (the original Xbox's video output has one ramp for the screen).
=================
*/
qboolean GLimp_HasGamma( void )
{
#ifdef XODK
	return qtrue;
#else
	return qfalse;
#endif
}

/*
=================
GLimp_SetGamma
=================
*/
void GLimp_SetGamma( unsigned char red[256], unsigned char green[256], unsigned char blue[256] )
{
#ifdef XODK
	xodk_gamma_ramp_entry ramp[ XODK_VIDEO_GAMMA_RAMP_ENTRIES ];
	int i;

	if( !glConfig.deviceSupportsGamma || r_ignorehwgamma->integer > 0 )
		return;

	for( i = 0; i < XODK_VIDEO_GAMMA_RAMP_ENTRIES; i++ )
	{
		ramp[ i ].red = red[ i ];
		ramp[ i ].green = green[ i ];
		ramp[ i ].blue = blue[ i ];
	}

	xodk_video_set_gamma_ramp( 0, ramp, XODK_VIDEO_GAMMA_RAMP_ENTRIES );
#endif
}
