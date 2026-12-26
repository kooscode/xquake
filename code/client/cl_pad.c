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
// cl_pad.c -- looking with a controller's stick: a response curve, turn speeds in degrees a second, a turn that
// speeds up while the stick is held at its edge, and aim assist (a slower turn over an enemy, and the view following
// the enemy while the player moves or aims).

#include "client.h"

cvar_t	*j_lookSpeed;
cvar_t	*j_lookPitchSpeed;
cvar_t	*j_lookCurve;
cvar_t	*j_turnBoost;
cvar_t	*j_turnBoostDelay;
cvar_t	*j_turnBoostTime;
cvar_t	*j_moveAxialZone;
cvar_t	*cl_aimAssist;
cvar_t	*cl_aimAssistDebug;

// The few of OpenArena's game definitions (game/bg_public.h) aim assist reads from snapshots and config strings.
#define PAD_CS_PLAYERS		( 32 + MAX_MODELS + MAX_SOUNDS )	// CS_PLAYERS
#define PAD_ET_PLAYER		1			// ET_PLAYER
#define PAD_EF_DEAD			0x00000001	// EF_DEAD
#define PAD_PW_INVIS		4			// PW_INVIS
#define PAD_PERS_TEAM		3			// PERS_TEAM
#define PAD_TEAM_FREE		0			// TEAM_FREE
#define PAD_TEAM_SPECTATOR	3			// TEAM_SPECTATOR
#define PAD_STAT_HEALTH		0			// STAT_HEALTH
#define PAD_PM_NORMAL		0			// PM_NORMAL

// A player's box is 30 units wide and 56 tall; the assist aims at the chest.
#define AIM_TARGET_RADIUS	24.0f
#define AIM_TARGET_HEIGHT	8.0f
#define AIM_MAX_RANGE		3000.0f

typedef struct {
	int		serverTime;					// the snapshot positions[] come from
	int		prevServerTime;				// the one before it
	vec3_t	positions[MAX_CLIENTS];
	vec3_t	prevPositions[MAX_CLIENTS];
	int		seen[MAX_CLIENTS];			// the serverTime a player was last in a snapshot
	int		prevSeen[MAX_CLIENTS];
	int		target;						// the player followed last frame, or -1
	float	targetYaw, targetPitch;		// the direction to that player last frame
	float	edgeSeconds;				// how long the stick has been held at its edge
} padState_t;

static padState_t pad = { .target = -1 };

#ifdef XODK
/*
=================
CL_PadLayout_f

padlayout modern|classic: the pad's bindings from one of the console's layouts (Sys_PadLayout).
=================
*/
static void CL_PadLayout_f( void ) {
	const char *layout;

	if ( Cmd_Argc( ) != 2 ) {
		Com_Printf( "usage: padlayout modern|classic\n" );
		return;
	}

	layout = Sys_PadLayout( Cmd_Argv( 1 ) );
	if ( !layout ) {
		Com_Printf( "padlayout: no layout %s\n", Cmd_Argv( 1 ) );
		return;
	}

	Cbuf_AddText( layout );
}
#endif

/*
=================
CL_PadInit
=================
*/
void CL_PadInit( void ) {
#ifdef XODK
	const char *lookSpeed = "200";
#else
	const char *lookSpeed = "0";
#endif

	// degrees a second with the stick all the way over (0: the old j_yaw and j_pitch scaling)
	j_lookSpeed      = Cvar_Get( "j_lookSpeed",      lookSpeed, CVAR_ARCHIVE );
	j_lookPitchSpeed = Cvar_Get( "j_lookPitchSpeed", "140", CVAR_ARCHIVE );
	// the response curve's power: 1 is straight, 2 gives fine control near the centre and full speed at the edge
	j_lookCurve      = Cvar_Get( "j_lookCurve",      "2", CVAR_ARCHIVE );
	// degrees a second more of turn while the stick is held at its edge, reached j_turnBoostTime seconds after
	// j_turnBoostDelay
	j_turnBoost      = Cvar_Get( "j_turnBoost",      "160", CVAR_ARCHIVE );
	j_turnBoostDelay = Cvar_Get( "j_turnBoostDelay", "0.12", CVAR_ARCHIVE );
	j_turnBoostTime  = Cvar_Get( "j_turnBoostTime",  "0.3", CVAR_ARCHIVE );
	// the share of the move stick's push along one axis let go (a push forward leaning a little sideways)
	j_moveAxialZone  = Cvar_Get( "j_moveAxialZone",  "0.15", CVAR_ARCHIVE );
	Cvar_CheckRange( j_moveAxialZone, 0.0f, 0.5f, qfalse );
	// 0 off, 1 low, 2 standard, 3 strong; a server that is not this console's own must allow it (sv_aimAssist)
	cl_aimAssist     = Cvar_Get( "cl_aimAssist",     "2", CVAR_ARCHIVE );
	cl_aimAssistDebug = Cvar_Get( "cl_aimAssistDebug", "0", 0 );

#ifdef XODK
	Cmd_AddCommand( "padlayout", CL_PadLayout_f );
#endif

	Cvar_CheckRange( j_lookCurve, 1.0f, 4.0f, qfalse );
	Cvar_CheckRange( cl_aimAssist, 0, 3, qtrue );
}

/*
=================
CL_AimAssistAllowed

On this console's own game always; on another server only when its serverinfo says sv_aimAssist 1, so a player with
a controller is not helped against players with mice on a server that has not chosen it.
=================
*/
static qboolean CL_AimAssistAllowed( void ) {
	const char *info;

	if ( cl_aimAssist->integer <= 0 || clc.state != CA_ACTIVE || clc.demoplaying ) {
		return qfalse;
	}

	if ( com_sv_running->integer ) {
		return qtrue;
	}

	info = cl.gameState.stringData + cl.gameState.stringOffsets[ CS_SERVERINFO ];
	return atoi( Info_ValueForKey( info, "sv_aimAssist" ) ) > 0;
}

/*
=================
CL_PlayerTeam
=================
*/
static int CL_PlayerTeam( int clientNum ) {
	int offset = cl.gameState.stringOffsets[ PAD_CS_PLAYERS + clientNum ];

	if ( !offset ) {
		return PAD_TEAM_SPECTATOR;
	}

	return atoi( Info_ValueForKey( cl.gameState.stringData + offset, "t" ) );
}

/*
=================
CL_PadUpdatePositions

Keeps each player's place in the last two snapshots, to put them where the cgame draws them (between the two).
=================
*/
static void CL_PadUpdatePositions( void ) {
	int i;

	if ( cl.snap.serverTime == pad.serverTime ) {
		return;
	}

	pad.prevServerTime = pad.serverTime;
	pad.serverTime = cl.snap.serverTime;
	Com_Memcpy( pad.prevPositions, pad.positions, sizeof( pad.positions ) );
	Com_Memcpy( pad.prevSeen, pad.seen, sizeof( pad.seen ) );

	for ( i = 0; i < cl.snap.numEntities; i++ ) {
		const entityState_t *es = &cl.parseEntities[ ( cl.snap.parseEntitiesNum + i ) & ( MAX_PARSE_ENTITIES - 1 ) ];

		if ( es->eType == PAD_ET_PLAYER && es->number >= 0 && es->number < MAX_CLIENTS ) {
			VectorCopy( es->pos.trBase, pad.positions[ es->number ] );
			pad.seen[ es->number ] = pad.serverTime;
		}
	}
}

/*
=================
CL_PadTargetPosition
=================
*/
static void CL_PadTargetPosition( int clientNum, vec3_t out ) {
	float frac = 1.0f;

	if ( pad.prevSeen[ clientNum ] == pad.prevServerTime && pad.serverTime > pad.prevServerTime ) {
		frac = (float)( cl.serverTime - pad.prevServerTime ) / (float)( pad.serverTime - pad.prevServerTime );
		frac = Com_Clamp( 0.0f, 1.0f, frac );
		int i;

		for ( i = 0; i < 3; i++ ) {
			out[ i ] = pad.prevPositions[ clientNum ][ i ] + frac * ( pad.positions[ clientNum ][ i ] - pad.prevPositions[ clientNum ][ i ] );
		}
	} else {
		VectorCopy( pad.positions[ clientNum ], out );
	}

	out[2] += AIM_TARGET_HEIGHT;
}

typedef struct {
	int		clientNum;
	float	yaw, pitch;			// the direction to the target
	float	errYaw, errPitch;	// from the view to it, in degrees (+ is left and down, as the view's angles turn)
	float	error;				// their length
	float	radius;				// the target's own angular radius
	float	zone;				// how far from it the assist reaches
	float	falloff;			// 1 on the target, down to 0 at the zone's edge
} aimTarget_t;

/*
=================
CL_PadFindTarget

The visible enemy nearest the crosshair within the assist's reach.
=================
*/
static qboolean CL_PadFindTarget( const vec3_t eye, const vec3_t view, aimTarget_t *best ) {
	aimTarget_t candidates[ 8 ];
	int count = 0, i, j;
	int self = cl.snap.ps.clientNum;
	int myTeam = cl.snap.ps.persistant[ PAD_PERS_TEAM ];

	for ( i = 0; i < cl.snap.numEntities; i++ ) {
		const entityState_t *es = &cl.parseEntities[ ( cl.snap.parseEntitiesNum + i ) & ( MAX_PARSE_ENTITIES - 1 ) ];
		aimTarget_t t;
		vec3_t point, dir, angles;
		float dist;
		int team;

		if ( es->eType != PAD_ET_PLAYER || es->number == self || es->number < 0 || es->number >= MAX_CLIENTS ) {
			continue;
		}
		if ( ( es->eFlags & PAD_EF_DEAD ) || ( es->powerups & ( 1 << PAD_PW_INVIS ) ) ) {
			continue;
		}

		team = CL_PlayerTeam( es->number );
		if ( team == PAD_TEAM_SPECTATOR || ( team != PAD_TEAM_FREE && team == myTeam ) ) {
			continue;
		}

		CL_PadTargetPosition( es->number, point );
		VectorSubtract( point, eye, dir );
		dist = VectorLength( dir );
		if ( dist < 1.0f || dist > AIM_MAX_RANGE ) {
			continue;
		}

		vectoangles( dir, angles );
		t.clientNum = es->number;
		t.yaw = angles[ YAW ];
		t.pitch = angles[ PITCH ];
		t.errYaw = AngleNormalize180( t.yaw - view[ YAW ] );
		t.errPitch = AngleNormalize180( t.pitch - view[ PITCH ] );
		t.error = sqrtf( t.errYaw * t.errYaw + t.errPitch * t.errPitch );
		t.radius = RAD2DEG( atan2f( AIM_TARGET_RADIUS, dist ) );
		t.zone = Com_Clamp( 2.5f, 12.0f, t.radius * 3.0f );

		if ( t.error >= t.zone ) {
			continue;
		}

		t.falloff = t.error <= t.radius ? 1.0f : 1.0f - ( t.error - t.radius ) / ( t.zone - t.radius );

		// kept nearest the crosshair first
		if ( count == (int)ARRAY_LEN( candidates ) && t.error >= candidates[ count - 1 ].error ) {
			continue;
		}
		if ( count < (int)ARRAY_LEN( candidates ) ) {
			count++;
		}
		for ( j = count - 1; j > 0 && candidates[ j - 1 ].error > t.error; j-- ) {
			candidates[ j ] = candidates[ j - 1 ];
		}
		candidates[ j ] = t;
	}

	// the nearest one not behind a wall
	for ( i = 0; i < count && i < 3; i++ ) {
		trace_t tr;
		vec3_t point;

		CL_PadTargetPosition( candidates[ i ].clientNum, point );
		CM_BoxTrace( &tr, eye, point, vec3_origin, vec3_origin, 0, CONTENTS_SOLID, qfalse );
		if ( tr.fraction == 1.0f ) {
			*best = candidates[ i ];
			return qtrue;
		}
	}

	return qfalse;
}

/*
=================
CL_PadAxialZone

The move stick's value along one axis (-1 to 1) with its first j_moveAxialZone let go and the rest scaled to the
whole range.
=================
*/
float CL_PadAxialZone( float value ) {
	float zone = j_moveAxialZone->value;
	float size = fabsf( value );

	if ( size <= zone ) {
		return 0.0f;
	}

	size = ( size - zone ) / ( 1.0f - zone );
	if ( size > 1.0f ) {
		size = 1.0f;
	}
	return value < 0.0f ? -size : size;
}

/*
=================
CL_PadLook

Turns the view for a look stick at x (+ turns left) and y (+ looks down), each -1 to 1, while the move stick is at
moveX and moveY. Called once a frame instead of the j_yaw and j_pitch scaling when j_lookSpeed is above 0.
=================
*/
void CL_PadLook( float x, float y, float moveX, float moveY, float seconds ) {
	float length = sqrtf( x * x + y * y );
	float yawRate, pitchRate, boost = 0.0f;
	float trackYaw = 0.0f, trackPitch = 0.0f;
	aimTarget_t target;
	qboolean haveTarget = qfalse;

	if ( seconds <= 0.0f ) {
		return;
	}

	if ( length > 1.0f ) {
		x /= length;
		y /= length;
		length = 1.0f;
	}

	// the response curve over the stick's distance from its centre, keeping its direction
	if ( length > 0.0f ) {
		float curved = powf( length, j_lookCurve->value );

		x *= curved / length;
		y *= curved / length;
	}

	// a turn that speeds up while the stick is held at its edge, so turning round takes no long hold
	if ( length >= 0.95f ) {
		pad.edgeSeconds += seconds;
	} else {
		pad.edgeSeconds = 0.0f;
	}
	if ( j_turnBoostTime->value > 0.0f ) {
		boost = Com_Clamp( 0.0f, 1.0f, ( pad.edgeSeconds - j_turnBoostDelay->value ) / j_turnBoostTime->value );
	} else if ( pad.edgeSeconds > j_turnBoostDelay->value ) {
		boost = 1.0f;
	}

	yawRate = x * ( j_lookSpeed->value + boost * j_turnBoost->value );
	pitchRate = y * j_lookPitchSpeed->value;

	if ( CL_AimAssistAllowed( ) && cl.snap.ps.pm_type == PAD_PM_NORMAL && cl.snap.ps.stats[ PAD_STAT_HEALTH ] > 0 ) {
		static const float strengths[ 4 ] = { 0.0f, 0.5f, 1.0f, 1.4f };
		float strength = strengths[ cl_aimAssist->integer ];
		vec3_t eye, view;
		float ahead = 0.001f * ( cl.serverTime - cl.snap.serverTime );
		int i;

		CL_PadUpdatePositions( );

		// the eye where the player sees from: the snapshot's, moved on by the player's speed
		VectorMA( cl.snap.ps.origin, ahead, cl.snap.ps.velocity, eye );
		eye[2] += cl.snap.ps.viewheight;
		for ( i = 0; i < 3; i++ ) {
			view[ i ] = cl.viewangles[ i ] + SHORT2ANGLE( cl.snap.ps.delta_angles[ i ] );
		}

		haveTarget = CL_PadFindTarget( eye, view, &target );

		if ( haveTarget ) {
			qboolean aiming = length > 0.05f;
			qboolean moving = fabsf( moveX ) > 0.05f || fabsf( moveY ) > 0.05f;
			float friction = 1.0f - Com_Clamp( 0.0f, 0.75f, 0.45f * strength * target.falloff );

			// slower over the target, so a turn does not carry the crosshair past it
			yawRate *= friction;
			pitchRate *= friction;

			// following the target while the player moves or aims: the view turns by part of what the direction to
			// it turned since the last frame, so a strafe or a target running across keeps the crosshair on it
			if ( ( aiming || moving ) && target.clientNum == pad.target ) {
				float follow = 0.6f * strength * target.falloff;
				float maxTurn = 120.0f * seconds;

				trackYaw = Com_Clamp( -maxTurn, maxTurn, follow * AngleNormalize180( target.yaw - pad.targetYaw ) );
				trackPitch = Com_Clamp( -maxTurn, maxTurn, follow * AngleNormalize180( target.pitch - pad.targetPitch ) );
			}

			// and drawn gently toward it while the stick moves the crosshair its way
			if ( aiming && x * target.errYaw + y * target.errPitch > 0.0f ) {
				float pull = 2.0f * strength * target.falloff * seconds;

				trackYaw += target.errYaw * pull;
				trackPitch += target.errPitch * pull;
			}

			if ( cl_aimAssistDebug->integer ) {
				Com_Printf( "aim assist: client %d, error %.2f (radius %.2f, zone %.2f), friction %.2f, follow %.3f %.3f\n",
					target.clientNum, target.error, target.radius, target.zone, friction, trackYaw, trackPitch );
			}
		}
	}

	if ( haveTarget ) {
		pad.target = target.clientNum;
		pad.targetYaw = target.yaw;
		pad.targetPitch = target.pitch;
	} else {
		pad.target = -1;
	}

	cl.viewangles[ YAW ] += yawRate * seconds + trackYaw;
	cl.viewangles[ PITCH ] += pitchRate * seconds + trackPitch;
}
