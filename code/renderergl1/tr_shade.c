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
// tr_shade.c

#include "tr_local.h" 

/*

  THIS ENTIRE FILE IS BACK END

  This file deals with applying shaders to surface data in the tess struct.
*/

/*
================
R_ArrayElementDiscrete

This is just for OpenGL conformance testing, it should never be the fastest
================
*/
static void APIENTRY R_ArrayElementDiscrete( GLint index ) {
	qglColor4ubv( tess.svars.colors[ index ] );
	if ( glState.currenttmu ) {
		qglMultiTexCoord2fARB( 0, tess.svars.texcoords[ 0 ][ index ][0], tess.svars.texcoords[ 0 ][ index ][1] );
		qglMultiTexCoord2fARB( 1, tess.svars.texcoords[ 1 ][ index ][0], tess.svars.texcoords[ 1 ][ index ][1] );
	} else {
		qglTexCoord2fv( tess.svars.texcoords[ 0 ][ index ] );
	}
	qglVertex3fv( tess.xyz[ index ] );
}

/*
===================
R_DrawStripElements

===================
*/
static int		c_vertexes;		// for seeing how long our average strips are
static int		c_begins;
static void R_DrawStripElements( int numIndexes, const glIndex_t *indexes, void ( APIENTRY *element )(GLint) ) {
	int i;
	glIndex_t last[3];
	qboolean even;

	c_begins++;

	if ( numIndexes <= 0 ) {
		return;
	}

	qglBegin( GL_TRIANGLE_STRIP );

	// prime the strip
	element( indexes[0] );
	element( indexes[1] );
	element( indexes[2] );
	c_vertexes += 3;

	last[0] = indexes[0];
	last[1] = indexes[1];
	last[2] = indexes[2];

	even = qfalse;

	for ( i = 3; i < numIndexes; i += 3 )
	{
		// odd numbered triangle in potential strip
		if ( !even )
		{
			// check previous triangle to see if we're continuing a strip
			if ( ( indexes[i+0] == last[2] ) && ( indexes[i+1] == last[1] ) )
			{
				element( indexes[i+2] );
				c_vertexes++;
				assert( indexes[i+2] < tess.numVertexes );
				even = qtrue;
			}
			// otherwise we're done with this strip so finish it and start
			// a new one
			else
			{
				qglEnd();

				qglBegin( GL_TRIANGLE_STRIP );
				c_begins++;

				element( indexes[i+0] );
				element( indexes[i+1] );
				element( indexes[i+2] );

				c_vertexes += 3;

				even = qfalse;
			}
		}
		else
		{
			// check previous triangle to see if we're continuing a strip
			if ( ( last[2] == indexes[i+1] ) && ( last[0] == indexes[i+0] ) )
			{
				element( indexes[i+2] );
				c_vertexes++;

				even = qfalse;
			}
			// otherwise we're done with this strip so finish it and start
			// a new one
			else
			{
				qglEnd();

				qglBegin( GL_TRIANGLE_STRIP );
				c_begins++;

				element( indexes[i+0] );
				element( indexes[i+1] );
				element( indexes[i+2] );
				c_vertexes += 3;

				even = qfalse;
			}
		}

		// cache the last three vertices
		last[0] = indexes[i+0];
		last[1] = indexes[i+1];
		last[2] = indexes[i+2];
	}

	qglEnd();
}



/*
==================
R_DrawElements

Optionally performs our own glDrawElements that looks for strip conditions
instead of using the single glDrawElements call that may be inefficient
without compiled vertex arrays.
==================
*/
void R_DrawElements( int numIndexes, const glIndex_t *indexes ) {
	int		primitives;

#ifdef XODK
	// what the world's bump batches left on comes off before any other draw
	if ( ( nv2a_bumpOn && !nv2a_bumpDraw ) || ( nv2a_modelOn && !nv2a_modelDraw ) ) {
		NV2A_FlushBump();
	}
#endif

	primitives = r_primitives->integer;

	// default is to use triangles if compiled vertex arrays are present
	if ( primitives == 0 ) {
#ifdef XODK
		// (always, with compiled vertex arrays or without: the other choice draws a vertex at a time)
		primitives = 2;
#else
		if ( qglLockArraysEXT ) {
			primitives = 2;
		} else {
			primitives = 1;
		}
#endif
	}


	if ( primitives == 2 ) {
#ifdef XODK
		// with the range given, XODK's OpenGL does not scan the indices for it
		{
			PROF_CYCLES_BEGIN( elementsStart );
			if ( tess.staticVerts ) {
				glDrawRangeElements( GL_TRIANGLES, tess.staticMin, tess.staticMax, numIndexes, GL_INDEX_TYPE, indexes );
			} else
			glDrawRangeElements( GL_TRIANGLES, 0, tess.numVertexes - 1, numIndexes,
							GL_INDEX_TYPE, indexes );
			PROF_CYCLES_END( PROF_ELEMENTS, elementsStart );
			if ( backEnd.currentEntity && backEnd.currentEntity != &tr.worldEntity && !backEnd.projection2D ) {
				PROF_CYCLES_END( PROF_EL_ENTITY, elementsStart );
				com_profile[ PROF_ENTITY_KVERTS ] += tess.numVertexes;
				com_profile[ PROF_ENTITY_DRAWS ]++;
			} else {
				PROF_CYCLES_END( PROF_EL_WORLD, elementsStart );
			}
		}
		return;
#endif
		qglDrawElements( GL_TRIANGLES, 
						numIndexes,
						GL_INDEX_TYPE,
						indexes );
		return;
	}

	if ( primitives == 1 ) {
		R_DrawStripElements( numIndexes,  indexes, qglArrayElement );
		return;
	}
	
	if ( primitives == 3 ) {
		R_DrawStripElements( numIndexes,  indexes, R_ArrayElementDiscrete );
		return;
	}

	// anything else will cause no drawing
}


/*
=============================================================

SURFACE SHADERS

=============================================================
*/

shaderCommands_t	tess;
static qboolean	setArraysOnce;

/*
=================
R_BindAnimatedImage

=================
*/
static void R_BindAnimatedImage( textureBundle_t *bundle ) {
	int64_t index;

	if ( bundle->isVideoMap ) {
		ri.CIN_RunCinematic(bundle->videoMapHandle);
		ri.CIN_UploadCinematic(bundle->videoMapHandle);
		return;
	}

	if ( bundle->numImageAnimations <= 1 ) {
		GL_Bind( bundle->image[0] );
		return;
	}

	// it is necessary to do this messy calc to make sure animations line up
	// exactly with waveforms of the same frequency
	index = tess.shaderTime * bundle->imageAnimationSpeed * FUNCTABLE_SIZE;
	index >>= FUNCTABLE_SIZE2;

	if ( index < 0 ) {
		index = 0;	// may happen with shader time offsets
	}

	// Windows x86 doesn't load renderer DLL with 64 bit modulus
	//index %= bundle->numImageAnimations;
	while ( index >= bundle->numImageAnimations ) {
		index -= bundle->numImageAnimations;
	}

	GL_Bind( bundle->image[ index ] );
}

/*
================
DrawTris

Draws triangle outlines for debugging
================
*/
static void DrawTris (shaderCommands_t *input) {
	GL_Bind( tr.whiteImage );
	qglColor3f (1,1,1);

	GL_State( GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE );
	qglDepthRange( 0, 0 );

	qglDisableClientState (GL_COLOR_ARRAY);
	qglDisableClientState (GL_TEXTURE_COORD_ARRAY);

	qglVertexPointer (3, GL_FLOAT, 16, input->xyz);	// padded for SIMD

	if (qglLockArraysEXT) {
		qglLockArraysEXT(0, input->numVertexes);
		GLimp_LogComment( "glLockArraysEXT\n" );
	}

	R_DrawElements( input->numIndexes, input->indexes );

	if (qglUnlockArraysEXT) {
		qglUnlockArraysEXT();
		GLimp_LogComment( "glUnlockArraysEXT\n" );
	}
	qglDepthRange( 0, 1 );
}


/*
================
DrawNormals

Draws vertex normals for debugging
================
*/
static void DrawNormals (shaderCommands_t *input) {
	int		i;
	vec3_t	temp;

	GL_Bind( tr.whiteImage );
	qglColor3f (1,1,1);
	qglDepthRange( 0, 0 );	// never occluded
	GL_State( GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE );

	qglBegin (GL_LINES);
	for (i = 0 ; i < input->numVertexes ; i++) {
		qglVertex3fv (input->xyz[i]);
		VectorMA (input->xyz[i], 2, input->normal[i], temp);
		qglVertex3fv (temp);
	}
	qglEnd ();

	qglDepthRange( 0, 1 );
}

/*
==============
RB_BeginSurface

We must set some things up before beginning any tesselation,
because a surface may be forced to perform a RB_End due
to overflow.
==============
*/
void RB_BeginSurface( shader_t *shader, int fogNum ) {

	shader_t *state = (shader->remappedShader) ? shader->remappedShader : shader;

	tess.numIndexes = 0;
	tess.numVertexes = 0;
	tess.shader = state;
#ifdef XODK
	NV2A_StreamNewBatch();
#endif
	tess.fogNum = fogNum;
	tess.dlightBits = 0;		// will be OR'd in by surface functions
	tess.xstages = state->stages;
	tess.numPasses = state->numUnfoggedPasses;
	tess.currentStageIteratorFunc = state->optimalStageIteratorFunc;
#ifdef XODK
	tess.staticVerts = NV2A_BatchIsStatic( state, fogNum );
	nv2a_modelLightsDrawn = qfalse;
	tess.numStaticRuns = 0;
	tess.staticMin = 0x7fffffff;
	tess.staticMax = 0;
#endif

	tess.shaderTime = backEnd.refdef.floatTime - tess.shader->timeOffset;
	if (tess.shader->clampTime && tess.shaderTime >= tess.shader->clampTime) {
		tess.shaderTime = tess.shader->clampTime;
	}


}

/*
===================
DrawMultitextured

output = t0 * t1 or t0 + t1

t0 = most upstream according to spec
t1 = most downstream according to spec
===================
*/
static void DrawMultitextured( shaderCommands_t *input, int stage ) {
	shaderStage_t	*pStage;

	pStage = tess.xstages[stage];

#ifdef XODK
	NV2A_FlushForUnit1( qfalse );
#endif
	GL_State( pStage->stateBits );

	// this is an ugly hack to work around a GeForce driver
	// bug with multitexture and clip planes
	if ( backEnd.viewParms.isPortal ) {
		qglPolygonMode( GL_FRONT_AND_BACK, GL_FILL );
	}

	//
	// base
	//
	GL_SelectTexture( 0 );
	qglTexCoordPointer( 2, GL_FLOAT, 0, input->svars.texcoords[0] );
	R_BindAnimatedImage( &pStage->bundle[0] );

	//
	// lightmap/secondary pass
	//
	GL_SelectTexture( 1 );
	qglEnable( GL_TEXTURE_2D );
	qglEnableClientState( GL_TEXTURE_COORD_ARRAY );

	if ( r_lightmap->integer ) {
		GL_TexEnv( GL_REPLACE );
	} else {
		GL_TexEnv( tess.shader->multitextureEnv );
	}

	qglTexCoordPointer( 2, GL_FLOAT, 0, input->svars.texcoords[1] );

	R_BindAnimatedImage( &pStage->bundle[1] );

	R_DrawElements( input->numIndexes, input->indexes );

	//
	// disable texturing on TEXTURE1, then select TEXTURE0
	//
	//qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	qglDisable( GL_TEXTURE_2D );

	GL_SelectTexture( 0 );
}



/*
===================
ProjectDlightTexture

Perform dynamic lighting with another rendering pass
===================
*/
static void ProjectDlightTexture_scalar( void ) {
	int		i, l;
	vec3_t	origin;
	float	*texCoords;
	byte	*colors;
	byte	clipBits[SHADER_MAX_VERTEXES];
	float	texCoordsArray[SHADER_MAX_VERTEXES][2];
	byte	colorArray[SHADER_MAX_VERTEXES][4];
	glIndex_t	hitIndexes[SHADER_MAX_INDEXES];
	int		numIndexes;
	float	scale;
	float	radius;
	vec3_t	floatColor;
	float	modulate = 0.0f;

	if ( !backEnd.refdef.num_dlights ) {
		return;
	}

	for ( l = 0 ; l < backEnd.refdef.num_dlights ; l++ ) {
		dlight_t	*dl;

		if ( !( tess.dlightBits & ( 1 << l ) ) ) {
			continue;	// this surface definitely doesn't have any of this light
		}
		texCoords = texCoordsArray[0];
		colors = colorArray[0];

		dl = &backEnd.refdef.dlights[l];
		VectorCopy( dl->transformed, origin );
		radius = dl->radius;
		scale = 1.0f / radius;

		if(r_greyscale->integer)
		{
			float luminance;

			luminance = LUMA(dl->color[0], dl->color[1], dl->color[2]) * 255.0f;
			floatColor[0] = floatColor[1] = floatColor[2] = luminance;
		}
		else if(r_greyscale->value)
		{
			float luminance;
			
			luminance = LUMA(dl->color[0], dl->color[1], dl->color[2]) * 255.0f;
			floatColor[0] = LERP(dl->color[0] * 255.0f, luminance, r_greyscale->value);
			floatColor[1] = LERP(dl->color[1] * 255.0f, luminance, r_greyscale->value);
			floatColor[2] = LERP(dl->color[2] * 255.0f, luminance, r_greyscale->value);
		}
		else
		{
			floatColor[0] = dl->color[0] * 255.0f;
			floatColor[1] = dl->color[1] * 255.0f;
			floatColor[2] = dl->color[2] * 255.0f;
		}

		for ( i = 0 ; i < tess.numVertexes ; i++, texCoords += 2, colors += 4 ) {
			int		clip = 0;
			vec3_t	dist;
			
			VectorSubtract( origin, tess.xyz[i], dist );

			backEnd.pc.c_dlightVertexes++;

			texCoords[0] = 0.5f + dist[0] * scale;
			texCoords[1] = 0.5f + dist[1] * scale;

			if( !r_dlightBacks->integer &&
					// dist . tess.normal[i]
					( dist[0] * tess.normal[i][0] +
					dist[1] * tess.normal[i][1] +
					dist[2] * tess.normal[i][2] ) < 0.0f ) {
				clip = 63;
			} else {
				if ( texCoords[0] < 0.0f ) {
					clip |= 1;
				} else if ( texCoords[0] > 1.0f ) {
					clip |= 2;
				}
				if ( texCoords[1] < 0.0f ) {
					clip |= 4;
				} else if ( texCoords[1] > 1.0f ) {
					clip |= 8;
				}
				texCoords[0] = texCoords[0];
				texCoords[1] = texCoords[1];

				// modulate the strength based on the height and color
				if ( dist[2] > radius ) {
					clip |= 16;
					modulate = 0.0f;
				} else if ( dist[2] < -radius ) {
					clip |= 32;
					modulate = 0.0f;
				} else {
					dist[2] = Q_fabs(dist[2]);
					if ( dist[2] < radius * 0.5f ) {
						modulate = 1.0f;
					} else {
						modulate = 2.0f * (radius - dist[2]) * scale;
					}
				}
			}
			clipBits[i] = clip;
			colors[0] = ri.ftol(floatColor[0] * modulate);
			colors[1] = ri.ftol(floatColor[1] * modulate);
			colors[2] = ri.ftol(floatColor[2] * modulate);
			colors[3] = 255;
		}

		// build a list of triangles that need light
		numIndexes = 0;
		for ( i = 0 ; i < tess.numIndexes ; i += 3 ) {
			int		a, b, c;

			a = tess.indexes[i];
			b = tess.indexes[i+1];
			c = tess.indexes[i+2];
			if ( clipBits[a] & clipBits[b] & clipBits[c] ) {
				continue;	// not lighted
			}
			hitIndexes[numIndexes] = a;
			hitIndexes[numIndexes+1] = b;
			hitIndexes[numIndexes+2] = c;
			numIndexes += 3;
		}

		if ( !numIndexes ) {
			continue;
		}

		qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
		qglTexCoordPointer( 2, GL_FLOAT, 0, texCoordsArray[0] );

		qglEnableClientState( GL_COLOR_ARRAY );
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, colorArray );

		GL_Bind( tr.dlightImage );
		// include GLS_DEPTHFUNC_EQUAL so alpha tested surfaces don't add light
		// where they aren't rendered
		if ( dl->additive ) {
			GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE | GLS_DEPTHFUNC_EQUAL );
		}
		else {
			GL_State( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE | GLS_DEPTHFUNC_EQUAL );
		}
		R_DrawElements( numIndexes, hitIndexes );
		backEnd.pc.c_totalIndexes += numIndexes;
		backEnd.pc.c_dlightIndexes += numIndexes;
	}
}

static void ProjectDlightTexture( void ) {
#if idppc_altivec
	if (com_altivec->integer) {
		// must be in a separate translation unit or G3 systems will crash.
		ProjectDlightTexture_altivec();
		return;
	}
#endif
	ProjectDlightTexture_scalar();
}


/*
===================
RB_FogPass

Blends a fog texture on top of everything else
===================
*/
static void RB_FogPass( void ) {
	fog_t		*fog;
	int			i;

	qglEnableClientState( GL_COLOR_ARRAY );
	qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, tess.svars.colors );

	qglEnableClientState( GL_TEXTURE_COORD_ARRAY);
	qglTexCoordPointer( 2, GL_FLOAT, 0, tess.svars.texcoords[0] );

	fog = tr.world->fogs + tess.fogNum;

	for ( i = 0; i < tess.numVertexes; i++ ) {
		* ( int * )&tess.svars.colors[i] = fog->colorInt;
	}

	RB_CalcFogTexCoords( ( float * ) tess.svars.texcoords[0] );

	GL_Bind( tr.fogImage );

	if ( tess.shader->fogPass == FP_EQUAL ) {
		GL_State( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA | GLS_DEPTHFUNC_EQUAL );
	} else {
		GL_State( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA );
	}

	R_DrawElements( tess.numIndexes, tess.indexes );
}

/*
===============
ComputeColors
===============
*/
static void ComputeColors( shaderStage_t *pStage )
{
	int		i;

	//
	// rgbGen
	//
	switch ( pStage->rgbGen )
	{
		case CGEN_IDENTITY:
			Com_Memset( tess.svars.colors, 0xff, tess.numVertexes * 4 );
			break;
		default:
		case CGEN_IDENTITY_LIGHTING:
			Com_Memset( tess.svars.colors, tr.identityLightByte, tess.numVertexes * 4 );
			break;
		case CGEN_LIGHTING_DIFFUSE:
			RB_CalcDiffuseColor( ( unsigned char * ) tess.svars.colors );
			break;
		case CGEN_EXACT_VERTEX:
			Com_Memcpy( tess.svars.colors, tess.vertexColors, tess.numVertexes * sizeof( tess.vertexColors[0] ) );
			break;
		case CGEN_CONST:
			for ( i = 0; i < tess.numVertexes; i++ ) {
				*(int *)tess.svars.colors[i] = *(int *)pStage->constantColor;
			}
			break;
		case CGEN_VERTEX:
			if ( tr.identityLight == 1 )
			{
				Com_Memcpy( tess.svars.colors, tess.vertexColors, tess.numVertexes * sizeof( tess.vertexColors[0] ) );
			}
			else
			{
				for ( i = 0; i < tess.numVertexes; i++ )
				{
					tess.svars.colors[i][0] = tess.vertexColors[i][0] * tr.identityLight;
					tess.svars.colors[i][1] = tess.vertexColors[i][1] * tr.identityLight;
					tess.svars.colors[i][2] = tess.vertexColors[i][2] * tr.identityLight;
					tess.svars.colors[i][3] = tess.vertexColors[i][3];
				}
			}
			break;
		case CGEN_ONE_MINUS_VERTEX:
			if ( tr.identityLight == 1 )
			{
				for ( i = 0; i < tess.numVertexes; i++ )
				{
					tess.svars.colors[i][0] = 255 - tess.vertexColors[i][0];
					tess.svars.colors[i][1] = 255 - tess.vertexColors[i][1];
					tess.svars.colors[i][2] = 255 - tess.vertexColors[i][2];
				}
			}
			else
			{
				for ( i = 0; i < tess.numVertexes; i++ )
				{
					tess.svars.colors[i][0] = ( 255 - tess.vertexColors[i][0] ) * tr.identityLight;
					tess.svars.colors[i][1] = ( 255 - tess.vertexColors[i][1] ) * tr.identityLight;
					tess.svars.colors[i][2] = ( 255 - tess.vertexColors[i][2] ) * tr.identityLight;
				}
			}
			break;
		case CGEN_FOG:
			{
				fog_t		*fog;

				fog = tr.world->fogs + tess.fogNum;

				for ( i = 0; i < tess.numVertexes; i++ ) {
					* ( int * )&tess.svars.colors[i] = fog->colorInt;
				}
			}
			break;
		case CGEN_WAVEFORM:
			RB_CalcWaveColor( &pStage->rgbWave, ( unsigned char * ) tess.svars.colors );
			break;
		case CGEN_ENTITY:
			RB_CalcColorFromEntity( ( unsigned char * ) tess.svars.colors );
			break;
		case CGEN_ONE_MINUS_ENTITY:
			RB_CalcColorFromOneMinusEntity( ( unsigned char * ) tess.svars.colors );
			break;
	}

	//
	// alphaGen
	//
	switch ( pStage->alphaGen )
	{
	case AGEN_SKIP:
		break;
	case AGEN_IDENTITY:
		if ( pStage->rgbGen != CGEN_IDENTITY ) {
			if ( ( pStage->rgbGen == CGEN_VERTEX && tr.identityLight != 1 ) ||
				 pStage->rgbGen != CGEN_VERTEX ) {
				for ( i = 0; i < tess.numVertexes; i++ ) {
					tess.svars.colors[i][3] = 0xff;
				}
			}
		}
		break;
	case AGEN_CONST:
		if ( pStage->rgbGen != CGEN_CONST ) {
			for ( i = 0; i < tess.numVertexes; i++ ) {
				tess.svars.colors[i][3] = pStage->constantColor[3];
			}
		}
		break;
	case AGEN_WAVEFORM:
		RB_CalcWaveAlpha( &pStage->alphaWave, ( unsigned char * ) tess.svars.colors );
		break;
	case AGEN_LIGHTING_SPECULAR:
#ifdef XODK
		// Into a 16-bit scene (no alpha kept) with a blend that reads no source alpha and no alpha test, as many
		// weapons' gl_dst_color gl_dst_alpha stages: the alpha would go nowhere, and it is a loop over the vertices.
		if ( NV2A_SceneBits() == 16 && !( pStage->stateBits & GLS_ATEST_BITS ) ) {
			unsigned	src = pStage->stateBits & GLS_SRCBLEND_BITS, dst = pStage->stateBits & GLS_DSTBLEND_BITS;

			if ( src != GLS_SRCBLEND_SRC_ALPHA && src != GLS_SRCBLEND_ONE_MINUS_SRC_ALPHA && src != GLS_SRCBLEND_ALPHA_SATURATE &&
				dst != GLS_DSTBLEND_SRC_ALPHA && dst != GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA ) {
				break;
			}
		}
#endif
		RB_CalcSpecularAlpha( ( unsigned char * ) tess.svars.colors );
		break;
	case AGEN_ENTITY:
		RB_CalcAlphaFromEntity( ( unsigned char * ) tess.svars.colors );
		break;
	case AGEN_ONE_MINUS_ENTITY:
		RB_CalcAlphaFromOneMinusEntity( ( unsigned char * ) tess.svars.colors );
		break;
    case AGEN_VERTEX:
		if ( pStage->rgbGen != CGEN_VERTEX ) {
			for ( i = 0; i < tess.numVertexes; i++ ) {
				tess.svars.colors[i][3] = tess.vertexColors[i][3];
			}
		}
        break;
    case AGEN_ONE_MINUS_VERTEX:
        for ( i = 0; i < tess.numVertexes; i++ )
        {
			tess.svars.colors[i][3] = 255 - tess.vertexColors[i][3];
        }
        break;
	case AGEN_PORTAL:
		{
			unsigned char alpha;

			for ( i = 0; i < tess.numVertexes; i++ )
			{
				float len;
				vec3_t v;

				VectorSubtract( tess.xyz[i], backEnd.viewParms.or.origin, v );
				len = VectorLength( v );

				len /= tess.shader->portalRange;

				if ( len < 0 )
				{
					alpha = 0;
				}
				else if ( len > 1 )
				{
					alpha = 0xff;
				}
				else
				{
					alpha = len * 0xff;
				}

				tess.svars.colors[i][3] = alpha;
			}
		}
		break;
	}

	//
	// fog adjustment for colors to fade out as fog increases
	//
	if ( tess.fogNum )
	{
		switch ( pStage->adjustColorsForFog )
		{
		case ACFF_MODULATE_RGB:
			RB_CalcModulateColorsByFog( ( unsigned char * ) tess.svars.colors );
			break;
		case ACFF_MODULATE_ALPHA:
			RB_CalcModulateAlphasByFog( ( unsigned char * ) tess.svars.colors );
			break;
		case ACFF_MODULATE_RGBA:
			RB_CalcModulateRGBAsByFog( ( unsigned char * ) tess.svars.colors );
			break;
		case ACFF_NONE:
			break;
		}
	}
	
	// if in greyscale rendering mode turn all color values into greyscale.
	if(r_greyscale->integer)
	{
		int scale;
		for(i = 0; i < tess.numVertexes; i++)
		{
			scale = LUMA(tess.svars.colors[i][0], tess.svars.colors[i][1], tess.svars.colors[i][2]);
 			tess.svars.colors[i][0] = tess.svars.colors[i][1] = tess.svars.colors[i][2] = scale;
		}
	}
	else if(r_greyscale->value)
	{
		float scale;
		
		for(i = 0; i < tess.numVertexes; i++)
		{
			scale = LUMA(tess.svars.colors[i][0], tess.svars.colors[i][1], tess.svars.colors[i][2]);
			tess.svars.colors[i][0] = LERP(tess.svars.colors[i][0], scale, r_greyscale->value);
			tess.svars.colors[i][1] = LERP(tess.svars.colors[i][1], scale, r_greyscale->value);
			tess.svars.colors[i][2] = LERP(tess.svars.colors[i][2], scale, r_greyscale->value);
		}
	}
}

/*
===============
ComputeTexCoords
===============
*/
static void ComputeTexCoords( shaderStage_t *pStage ) {
	int		i;
	int		b;

	for ( b = 0; b < NUM_TEXTURE_BUNDLES; b++ ) {
		int tm;

		//
		// generate the texture coordinates
		//
		switch ( pStage->bundle[b].tcGen )
		{
		case TCGEN_IDENTITY:
			Com_Memset( tess.svars.texcoords[b], 0, sizeof( float ) * 2 * tess.numVertexes );
			break;
		case TCGEN_TEXTURE:
			for ( i = 0 ; i < tess.numVertexes ; i++ ) {
				tess.svars.texcoords[b][i][0] = tess.texCoords[i][0][0];
				tess.svars.texcoords[b][i][1] = tess.texCoords[i][0][1];
			}
			break;
		case TCGEN_LIGHTMAP:
			for ( i = 0 ; i < tess.numVertexes ; i++ ) {
				tess.svars.texcoords[b][i][0] = tess.texCoords[i][1][0];
				tess.svars.texcoords[b][i][1] = tess.texCoords[i][1][1];
			}
			break;
		case TCGEN_VECTOR:
			for ( i = 0 ; i < tess.numVertexes ; i++ ) {
				tess.svars.texcoords[b][i][0] = DotProduct( tess.xyz[i], pStage->bundle[b].tcGenVectors[0] );
				tess.svars.texcoords[b][i][1] = DotProduct( tess.xyz[i], pStage->bundle[b].tcGenVectors[1] );
			}
			break;
		case TCGEN_FOG:
			RB_CalcFogTexCoords( ( float * ) tess.svars.texcoords[b] );
			break;
		case TCGEN_ENVIRONMENT_MAPPED:
			RB_CalcEnvironmentTexCoords( ( float * ) tess.svars.texcoords[b] );
			break;
		case TCGEN_BAD:
			return;
		}

		//
		// alter texture coordinates
		//
		for ( tm = 0; tm < pStage->bundle[b].numTexMods ; tm++ ) {
			switch ( pStage->bundle[b].texMods[tm].type )
			{
			case TMOD_NONE:
				tm = TR_MAX_TEXMODS;		// break out of for loop
				break;

			case TMOD_TURBULENT:
				RB_CalcTurbulentTexCoords( &pStage->bundle[b].texMods[tm].wave, 
						                 ( float * ) tess.svars.texcoords[b] );
				break;

			case TMOD_ENTITY_TRANSLATE:
				RB_CalcScrollTexCoords( backEnd.currentEntity->e.shaderTexCoord,
									 ( float * ) tess.svars.texcoords[b] );
				break;

			case TMOD_SCROLL:
				RB_CalcScrollTexCoords( pStage->bundle[b].texMods[tm].scroll,
										 ( float * ) tess.svars.texcoords[b] );
				break;

			case TMOD_SCALE:
				RB_CalcScaleTexCoords( pStage->bundle[b].texMods[tm].scale,
									 ( float * ) tess.svars.texcoords[b] );
				break;
			
			case TMOD_STRETCH:
				RB_CalcStretchTexCoords( &pStage->bundle[b].texMods[tm].wave, 
						               ( float * ) tess.svars.texcoords[b] );
				break;

			case TMOD_TRANSFORM:
				RB_CalcTransformTexCoords( &pStage->bundle[b].texMods[tm],
						                 ( float * ) tess.svars.texcoords[b] );
				break;

			case TMOD_ROTATE:
				RB_CalcRotateTexCoords( pStage->bundle[b].texMods[tm].rotateSpeed,
										( float * ) tess.svars.texcoords[b] );
				break;

			default:
				ri.Error( ERR_DROP, "ERROR: unknown texmod '%d' in shader '%s'", pStage->bundle[b].texMods[tm].type, tess.shader->name );
				break;
			}
		}
	}
}

#ifdef XODK
/*
===================
RB_DrawFused

A shader of two to four opaque stages, each after the first blended onto the
one before by multiplying (a lightmap or filter), adding (a glow) or a detail
texture's double multiply, drawn as one pass: its textures on units 0 to 3,
blended in the register combiners (NV2A_FuseCombiners). Returns qfalse when it
cannot be: then the stages are drawn as passes as before.
===================
*/
static vec2_t	fuseCoords[4][SHADER_MAX_VERTEXES];

static int RB_FuseOp( unsigned stateBits ) {
	unsigned	blend = stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );

	if ( blend == ( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ZERO ) || blend == ( GLS_SRCBLEND_ZERO | GLS_DSTBLEND_SRC_COLOR ) ) {
		return NV2A_FUSE_FILTER;
	}
	if ( blend == ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE ) ) {
		return NV2A_FUSE_ADD;
	}
	if ( blend == ( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_SRC_COLOR ) ) {
		return NV2A_FUSE_DETAIL;
	}
	// a stage drawn over the ones before without blending replaces them
	if ( !blend || blend == ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO ) ) {
		return NV2A_FUSE_REPLACE;
	}
	// blendfunc gl_dst_color gl_one_minus_src_alpha (a lightmap over an added layer): dst x src + dst x ( 1 - src alpha )
	if ( blend == ( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA ) ) {
		return NV2A_FUSE_FILTER_ALPHA;
	}
	// blendfunc blend: a layer mixed in by its texture's alpha
	if ( blend == ( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA ) ) {
		return NV2A_FUSE_BLEND;
	}
	// gl_dst_color gl_one_minus_dst_alpha: dst x src + dst x ( 1 - dst alpha ), which a 16-bit scene (no alpha kept,
	// read as 1) makes dst x src
	if ( blend == ( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE_MINUS_DST_ALPHA ) && NV2A_SceneBits() == 16 ) {
		return NV2A_FUSE_FILTER;
	}
	return 0;
}

static const char *RB_ShaderNotFusable( const shader_t *shader );

// The stage a merged pass starts at: the last that replaces what was drawn before it (the stages before it are hidden),
// unless stage 0 is alpha tested (the pass keeps its alpha).
static int RB_FuseFirstStage( const shader_t *shader, shaderStage_t **stages ) {
	int	stage, first = 0;

	if ( stages[0]->stateBits & GLS_ATEST_BITS ) {
		return 0;
	}
	for ( stage = 1; stage < shader->numUnfoggedPasses; stage++ ) {
		if ( RB_FuseOp( stages[stage]->stateBits ) == NV2A_FUSE_REPLACE ) {
			first = stage;
		}
	}
	return first;
}

// Whether a layer's texture is an earlier one's, read the same way: the layer then shares that texture's unit.
static qboolean RB_FuseSameTexture( const textureBundle_t *a, const textureBundle_t *b ) {
	return a->image[0] == b->image[0] && a->numImageAnimations <= 1 && b->numImageAnimations <= 1 &&
		!a->isVideoMap && !b->isVideoMap && !a->numTexMods && !b->numTexMods && a->tcGen == b->tcGen &&
		( a->tcGen == TCGEN_TEXTURE || a->tcGen == TCGEN_LIGHTMAP );
}

static qboolean RB_ShaderFusable( const shader_t *shader ) {
	const char *reason = RB_ShaderNotFusable( shader );

	// r_fuseReport 1: each shader of more than one pass that is not merged, and why, the first time it is drawn
	if ( reason && shader->numUnfoggedPasses > 1 && ri.Cvar_VariableIntegerValue( "r_fuseReport" ) ) {
		ri.Printf( PRINT_ALL, "FUSE no: %s (%d passes, sort %g): %s\n", shader->name, shader->numUnfoggedPasses,
			shader->sort, reason );
	}
	return reason == NULL;
}

static const char *RB_ShaderNotFusable( const shader_t *shader ) {
	int						stage, bundle, units = 0, vertexColors = 0, first, combinerStages = 0;
	const textureBundle_t	*bound[4];

	if ( shader->sort != SS_OPAQUE ) {
		return "not opaque";
	}
	if ( shader->isSky ) {
		return "sky";
	}
	if ( shader->bumpImage ) {
		return "bump";
	}
	if ( shader->numUnfoggedPasses < 2 ) {
		return "one pass";
	}
	for ( stage = 0; stage < shader->numUnfoggedPasses; stage++ ) {
		if ( !shader->stages[stage] || !shader->stages[stage]->active ) {
			return "inactive stage";
		}
	}
	first = RB_FuseFirstStage( shader, (shaderStage_t **)shader->stages );
	if ( shader->numUnfoggedPasses - first > 5 ) {
		return "more than 5 passes";
	}
	for ( stage = first; stage < shader->numUnfoggedPasses; stage++ ) {
		const shaderStage_t	*pStage = shader->stages[stage];

		if ( !pStage || !pStage->active ) {
			return "inactive stage";
		}
		// (stage 0 may be alpha tested on its texture's alpha: the pass's alpha is then that)
		if ( ( pStage->stateBits & GLS_ATEST_BITS ) &&
			( stage > 0 || ( pStage->alphaGen != AGEN_IDENTITY && pStage->alphaGen != AGEN_SKIP ) ) ) {
			return "alpha test";
		}
		// each stage takes one combiner stage, two with a colour that is not white
		combinerStages += ( pStage->rgbGen == CGEN_IDENTITY ) ? 1 : 2;
		if ( stage == first ) {
			unsigned blend = pStage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );

			if ( blend && blend != ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO ) ) {
				return "first stage blended";
			}
			if ( pStage->bundle[1].image[0] && shader->multitextureEnv != GL_MODULATE && shader->multitextureEnv != GL_ADD ) {
				return "first stage's two textures not modulated or added";
			}
		} else if ( pStage->bundle[1].image[0] ) {
			return "a later stage of two textures";
		} else if ( !RB_FuseOp( pStage->stateBits ) ) {
			return va( "a later stage's blend %x", pStage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) );
		}
		for ( bundle = 0; bundle < NUM_TEXTURE_BUNDLES; bundle++ ) {
			int	earlier;

			if ( !pStage->bundle[bundle].image[0] ) {
				continue;
			}
			for ( earlier = 0; stage > first && earlier < units; earlier++ ) {
				if ( RB_FuseSameTexture( &pStage->bundle[bundle], bound[earlier] ) ) {
					break;
				}
			}
			if ( stage > first && earlier < units ) {
				continue;	// (on that texture's unit)
			}
			// (units 2 and 3 are bound as they are: no animated or video maps there)
			if ( units >= 4 ) {
				return "more than 4 textures";
			}
			bound[units] = &pStage->bundle[bundle];
			if ( units >= 2 && ( pStage->bundle[bundle].numImageAnimations > 1 || pStage->bundle[bundle].isVideoMap ) ) {
				return "animated texture on unit 2 or 3";
			}
			units++;
		}
		// (the source alpha of a gl_one_minus_src_alpha blend is the texture's own)
		if ( stage > first && ( RB_FuseOp( pStage->stateBits ) == NV2A_FUSE_FILTER_ALPHA ||
				RB_FuseOp( pStage->stateBits ) == NV2A_FUSE_BLEND ) && pStage->alphaGen != AGEN_IDENTITY &&
				pStage->alphaGen != AGEN_SKIP ) {
			return "a later stage's source alpha not the texture's";
		}
		switch ( pStage->rgbGen ) {
		case CGEN_VERTEX:
		case CGEN_EXACT_VERTEX:
		case CGEN_ONE_MINUS_VERTEX:
			vertexColors++;
			break;
		case CGEN_IDENTITY:
		case CGEN_IDENTITY_LIGHTING:
		case CGEN_CONST:
		case CGEN_WAVEFORM:
		case CGEN_ENTITY:
		case CGEN_ONE_MINUS_ENTITY:
			break;
		default:
			return va( "colour %d", pStage->rgbGen );
		}
	}
	if ( combinerStages > 8 ) {
		return "more than 8 combiner stages";
	}
	return vertexColors <= 1 ? NULL : "two stages of vertex colours";
}

static qboolean RB_DrawFused( shaderCommands_t *input ) {
	shader_t		*shader = input->shader;
	nv2aFusePlan_t	plan;
	int				stage, bundle, unit = 0, numConstants = 0, vertexStage = -1, coordsStage = -1, first = 0;
	textureBundle_t	*boundBundles[4];

	if ( !r_fuseStages->integer || r_lightmap->integer || !input->numVertexes ) {
		return qfalse;
	}
	if ( !shader->fuseKnown ) {
		shader->fusable = RB_ShaderFusable( shader );
		shader->fuseKnown = qtrue;
	}
	if ( !shader->fusable ) {
		return qfalse;
	}
	Com_Memset( &plan, 0, sizeof( plan ) );

	// a stage that replaces what was drawn before it hides the stages before it: the pass starts there, with
	// none of their textures or combiner stages
	plan.alphaTest = ( input->xstages[0]->stateBits & GLS_ATEST_BITS ) != 0;
	first = RB_FuseFirstStage( shader, input->xstages );

	// each stage's colour: white, one of two constants, or the vertex colours
	for ( stage = first; stage < shader->numUnfoggedPasses; stage++ ) {
		shaderStage_t	*pStage = input->xstages[stage];
		byte			color[3];

		if ( input->fogNum && pStage->adjustColorsForFog ) {
			return qfalse;
		}
		switch ( pStage->rgbGen ) {
		case CGEN_VERTEX:
		case CGEN_EXACT_VERTEX:
		case CGEN_ONE_MINUS_VERTEX:
			vertexStage = stage;
			plan.color[stage - first] = NV2A_FUSE_PRIMARY;
			continue;
		case CGEN_IDENTITY:
			plan.color[stage - first] = NV2A_FUSE_WHITE;
			continue;
		case CGEN_IDENTITY_LIGHTING:
			color[0] = color[1] = color[2] = tr.identityLightByte;
			break;
		case CGEN_CONST:
			color[0] = pStage->constantColor[0];
			color[1] = pStage->constantColor[1];
			color[2] = pStage->constantColor[2];
			break;
		default:
			ComputeColors( pStage );
			color[0] = input->svars.colors[0][0];
			color[1] = input->svars.colors[0][1];
			color[2] = input->svars.colors[0][2];
			break;
		}
		if ( color[0] == 255 && color[1] == 255 && color[2] == 255 ) {
			plan.color[stage - first] = NV2A_FUSE_WHITE;
			continue;
		}
		if ( numConstants == 2 ) {
			return qfalse;
		}
		plan.constants[numConstants][0] = color[0] / 255.0f;
		plan.constants[numConstants][1] = color[1] / 255.0f;
		plan.constants[numConstants][2] = color[2] / 255.0f;
		plan.constants[numConstants][3] = 1.0f;
		plan.color[stage - first] = NV2A_FUSE_CONST0 + numConstants++;
	}

	// one combiner stage a stage, two with a colour (eight at most: NV2A_FuseCombiners)
	{
		int	combinerStages = 0;

		for ( stage = first; stage < shader->numUnfoggedPasses; stage++ ) {
			combinerStages += plan.color[stage - first] == NV2A_FUSE_WHITE ? 1 : 2;
		}
		if ( combinerStages > 8 ) {
			return qfalse;
		}
	}

	// what the framebuffer had of other passes comes off; then each texture on its unit, with its coordinates
	NV2A_FlushBump();
	plan.stage0Units = input->xstages[first]->bundle[1].image[0] ? 2 : 1;
	plan.stage0Env = shader->multitextureEnv;
	plan.numLayers = shader->numUnfoggedPasses - 1 - first;
	for ( stage = first; stage < shader->numUnfoggedPasses; stage++ ) {
		shaderStage_t *pStage = input->xstages[stage];

		if ( stage > first ) {
			plan.layerOp[stage - first - 1] = RB_FuseOp( pStage->stateBits );
		}
		for ( bundle = 0; bundle < NUM_TEXTURE_BUNDLES; bundle++ ) {
			textureBundle_t	*b = &pStage->bundle[bundle];
			const float		*coords;
			GLsizei			stride;
			int				earlier;

			if ( !b->image[0] ) {
				continue;
			}
			// a layer of an earlier stage's texture, read the same way, is drawn from its unit
			for ( earlier = 0; stage > first && earlier < unit; earlier++ ) {
				if ( RB_FuseSameTexture( b, boundBundles[earlier] ) ) {
					break;
				}
			}
			if ( stage > first ) {
				plan.layerUnit[stage - first - 1] = earlier;
				if ( earlier < unit ) {
					continue;
				}
			}
			boundBundles[unit] = b;
			if ( !b->numTexMods && b->tcGen == TCGEN_TEXTURE ) {
				coords = input->texCoords[0][0];
				stride = 16;
			} else if ( !b->numTexMods && b->tcGen == TCGEN_LIGHTMAP ) {
				coords = input->texCoords[0][1];
				stride = 16;
			} else {
				if ( coordsStage != stage ) {
					ComputeTexCoords( pStage );
					coordsStage = stage;
				}
				Com_Memcpy( fuseCoords[unit], input->svars.texcoords[bundle], input->numVertexes * sizeof( vec2_t ) );
				coords = fuseCoords[unit][0];
				stride = 0;
			}
			if ( unit < 2 ) {
				GL_SelectTexture( unit );
				R_BindAnimatedImage( b );
			} else {
				qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
				glBindTexture( GL_TEXTURE_2D, b->image[0]->texnum );
			}
			if ( unit > 0 ) {
				qglEnable( GL_TEXTURE_2D );
			}
			qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
			qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
			qglTexCoordPointer( 2, GL_FLOAT, stride, coords );
			unit++;
		}
	}
	if ( vertexStage >= 0 ) {
		ComputeColors( input->xstages[vertexStage] );
		qglEnableClientState( GL_COLOR_ARRAY );
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, input->svars.colors );
	} else {
		qglDisableClientState( GL_COLOR_ARRAY );
	}

	GL_State( input->xstages[0]->stateBits );
	NV2A_FuseCombiners( &plan );
	nv2a_drawTag = DRAWTAG_FUSED;
	R_DrawElements( input->numIndexes, input->indexes );
	nv2a_drawTag = DRAWTAG_NONE;
	glDisable( GL_REGISTER_COMBINERS_NV );

	// units 1 and up off again, unit 0 selected, the colour array on as the generic iterator has it
	for ( unit = unit - 1; unit > 0; unit-- ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
		if ( unit >= 2 ) {
			glBindTexture( GL_TEXTURE_2D, 0 );
		}
		qglDisable( GL_TEXTURE_2D );
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
	qglClientActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
	GL_SelectTexture( 0 );
	qglEnableClientState( GL_COLOR_ARRAY );
	return qtrue;
}

/*
===================
RB_DrawModelFused

A model's shader of two to five stages drawn as one pass: its lit stage (rgbGen
lightingDiffuse) lit by the model program, each stage after it a texture x a
colour (white, a constant, or the model's light) blended over it in the
combiners as its pass would have been blended over the framebuffer
(NV2A_BeginModelFused). Only for a model no dynamic light reaches: its later
stages' light, drawn as their own passes, leaves the dynamic lights out, which
the program's light then does too. Returns qfalse when it cannot be: then the
stages are drawn as passes as before.
===================
*/
static int RB_ModelFuseOp( const shaderStage_t *pStage ) {
	unsigned	blend = pStage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS );

	switch ( blend ) {
	case GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_SRC_COLOR:
		return NV2A_MODEL_DETAIL;
	case GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE:
		return NV2A_MODEL_MODULATE_ADD;
	case GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_DST_ALPHA:
		// (a 16-bit scene keeps no alpha: its alpha reads as 1)
		return NV2A_SceneBits() == 16 ? NV2A_MODEL_MODULATE_ADD : 0;
	case GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE:
		return NV2A_MODEL_ADD;
	case GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ZERO:
	case GLS_SRCBLEND_ZERO | GLS_DSTBLEND_SRC_COLOR:
		return NV2A_MODEL_FILTER;
	case GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE:
		// the highlight: the model's light in the colour, its highlight in the alpha (the program's)
		return pStage->rgbGen == CGEN_LIGHTING_DIFFUSE && pStage->alphaGen == AGEN_LIGHTING_SPECULAR ?
			NV2A_MODEL_HIGHLIGHT : 0;
	case GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA:
		return NV2A_MODEL_BLEND;
	default:
		return 0;
	}
}

// Whether a stage's colour (and for a blend, its alpha) is the same at every vertex: a constant for the combiners.
static qboolean RB_ModelFuseUniform( const shaderStage_t *pStage, int op ) {
	switch ( pStage->rgbGen ) {
	case CGEN_IDENTITY:
	case CGEN_IDENTITY_LIGHTING:
	case CGEN_CONST:
	case CGEN_WAVEFORM:
	case CGEN_ENTITY:
	case CGEN_ONE_MINUS_ENTITY:
		break;
	default:
		return qfalse;
	}
	if ( op != NV2A_MODEL_BLEND ) {
		return qtrue;
	}
	switch ( pStage->alphaGen ) {
	case AGEN_IDENTITY:
	case AGEN_SKIP:
	case AGEN_CONST:
	case AGEN_WAVEFORM:
	case AGEN_ENTITY:
	case AGEN_ONE_MINUS_ENTITY:
		return qtrue;
	default:
		return qfalse;
	}
}

static qboolean RB_DrawModelFused( shaderCommands_t *input ) {
	shader_t		*shader = input->shader;
	shaderStage_t	*first = input->xstages[0];
	nv2aModelPlan_t	plan;
	textureBundle_t	*bound[4];
	int				stage, numUnits = 1, numConstants = 0, combinerStages = 1, unit;

	if ( !r_fuseStages->integer || r_lightmap->integer || !input->numVertexes || shader->sort != SS_OPAQUE ||
		input->fogNum || input->dlightBits || backEnd.currentEntity == &tr.worldEntity || backEnd.viewParms.isPortal ||
		shader->numUnfoggedPasses < 2 || shader->numUnfoggedPasses > 5 || setArraysOnce ) {
		return qfalse;
	}
	if ( !first || first->rgbGen != CGEN_LIGHTING_DIFFUSE || ( first->alphaGen != AGEN_IDENTITY && first->alphaGen != AGEN_SKIP ) ||
		first->bundle[1].image[0] || first->bundle[0].tcGen != TCGEN_TEXTURE || first->bundle[0].numTexMods ||
		first->bundle[0].isVideoMap || ( first->stateBits & GLS_ATEST_BITS ) ||
		( ( first->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) &&
			( first->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) != ( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO ) ) ) {
		return qfalse;
	}
	Com_Memset( &plan, 0, sizeof( plan ) );
	bound[0] = &first->bundle[0];
	plan.numLayers = shader->numUnfoggedPasses - 1;
	for ( stage = 1; stage < shader->numUnfoggedPasses; stage++ ) {
		shaderStage_t	*pStage = input->xstages[stage];
		textureBundle_t	*b;
		int				op, layer = stage - 1;

		if ( !pStage || !pStage->active || pStage->bundle[1].image[0] || ( pStage->stateBits & GLS_ATEST_BITS ) ) {
			return qfalse;
		}
		b = &pStage->bundle[0];
		if ( !b->image[0] || b->isVideoMap || b->numImageAnimations > 1 ||
			( b->tcGen != TCGEN_TEXTURE && b->tcGen != TCGEN_ENVIRONMENT_MAPPED ) ||
			b->numTexMods > 1 || ( b->numTexMods == 1 && b->texMods[0].type != TMOD_SCALE ) ) {
			return qfalse;
		}
		op = RB_ModelFuseOp( pStage );
		if ( !op ) {
			return qfalse;
		}
		plan.layerOp[layer] = op;

		// its colour
		if ( pStage->rgbGen == CGEN_LIGHTING_DIFFUSE && op != NV2A_MODEL_BLEND ) {
			plan.layerColor[layer] = NV2A_FUSE_PRIMARY;
		} else if ( !RB_ModelFuseUniform( pStage, op ) ) {
			return qfalse;
		} else if ( pStage->rgbGen == CGEN_IDENTITY && ( op != NV2A_MODEL_BLEND ||
				pStage->alphaGen == AGEN_IDENTITY || pStage->alphaGen == AGEN_SKIP ) ) {
			plan.layerColor[layer] = NV2A_FUSE_WHITE;
		} else {
			if ( numConstants == 2 ) {
				return qfalse;
			}
			ComputeColors( pStage );
			plan.constants[numConstants][0] = tess.svars.colors[0][0] / 255.0f;
			plan.constants[numConstants][1] = tess.svars.colors[0][1] / 255.0f;
			plan.constants[numConstants][2] = tess.svars.colors[0][2] / 255.0f;
			plan.constants[numConstants][3] = op == NV2A_MODEL_BLEND ? tess.svars.colors[0][3] / 255.0f : 1.0f;
			plan.layerColor[layer] = NV2A_FUSE_CONST0 + numConstants++;
		}
		combinerStages += plan.layerColor[layer] == NV2A_FUSE_WHITE ? 1 : 2;
		if ( combinerStages > 8 ) {
			return qfalse;
		}

		// its texture: an earlier one's unit, read the same way, or a unit of its own
		for ( unit = 0; unit < numUnits; unit++ ) {
			if ( RB_FuseSameTexture( b, bound[unit] ) ) {
				break;
			}
		}
		if ( unit == numUnits ) {
			float	scale[2] = { 1.0f, 1.0f };

			if ( numUnits == 4 ) {
				return qfalse;
			}
			if ( b->numTexMods ) {
				scale[0] = b->texMods[0].scale[0];
				scale[1] = b->texMods[0].scale[1];
			}
			bound[numUnits] = b;
			plan.unitTexture[numUnits] = b->image[0]->texnum;
			if ( b->tcGen == TCGEN_ENVIRONMENT_MAPPED ) {
				plan.unitCoords[numUnits][2] = scale[0];
				plan.unitCoords[numUnits][3] = scale[1];
			} else {
				plan.unitCoords[numUnits][0] = scale[0];
				plan.unitCoords[numUnits][1] = scale[1];
			}
			numUnits++;
		}
		plan.layerUnit[layer] = unit;
	}

	GL_State( first->stateBits );
	if ( !NV2A_BeginModelFused( &plan ) ) {
		return qfalse;
	}
	GL_SelectTexture( 0 );
	qglTexCoordPointer( 2, GL_FLOAT, 16, input->texCoords[0][0] );
	R_BindAnimatedImage( &first->bundle[0] );
	for ( unit = 1; unit < numUnits; unit++ ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
		glBindTexture( GL_TEXTURE_2D, plan.unitTexture[unit] );
		qglEnable( GL_TEXTURE_2D );
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB );
	nv2a_drawStage = 0;
	R_DrawElements( input->numIndexes, input->indexes );
	nv2a_drawStage = -1;
	NV2A_EndModelFused( &plan );
	qglEnableClientState( GL_COLOR_ARRAY );
	return qtrue;
}
#endif

/*
** RB_IterateStagesGeneric
*/
static void RB_IterateStagesGeneric( shaderCommands_t *input )
{
	int stage;
#ifdef XODK
	qboolean detailDrawn = qfalse;	// the first stage's bump pass drew the second stage's detail texture too
	int highlightDrawn = -1;		// this stage (a model's highlight) was drawn with the stage before it
#endif

#ifdef XODK
	if ( RB_DrawFused( input ) || RB_DrawModelFused( input ) ) {
		return;
	}
#endif
	for ( stage = 0; stage < MAX_SHADER_STAGES; stage++ )
	{
		shaderStage_t *pStage = tess.xstages[stage];

		if ( !pStage )
		{
			break;
		}
#ifdef XODK
		nv2a_drawStage = stage;
#endif

#ifdef XODK
		// a texture over its lightmap, lit per pixel through the shader's normal map: its colours and texture
		// coordinates are the surface's own, so nothing is worked out for it here
		if ( stage == 0 && input->shader->bumpImage && !r_lightmap->integer ) {
			NV2A_FlushForUnit1( qtrue );
			GL_State( pStage->stateBits );
			GL_SelectTexture( 0 );
			qglTexCoordPointer( 2, GL_FLOAT, 16, input->texCoords[0][0] );
			R_BindAnimatedImage( &pStage->bundle[0] );
			GL_SelectTexture( 1 );
			qglEnable( GL_TEXTURE_2D );
			qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
			qglTexCoordPointer( 2, GL_FLOAT, 16, input->texCoords[0][1] );
			R_BindAnimatedImage( &pStage->bundle[1] );
			if ( NV2A_BeginBump() ) {
				R_DrawElements( input->numIndexes, input->indexes );
				NV2A_EndBump();
				qglDisable( GL_TEXTURE_2D );
				GL_SelectTexture( 0 );
				detailDrawn = input->shader->bumpDetailImage != NULL;
				continue;
			}
			qglDisable( GL_TEXTURE_2D );
			GL_SelectTexture( 0 );
		}

		if ( ( stage == 1 && detailDrawn ) || stage == highlightDrawn ) {
			continue;
		}

		// a model's light from the grid: a vertex program lights it, with a highlight and a rim, instead of the CPU;
		// so is a model's highlight stage (alphaGen lightingSpecular), with its environment map's coordinates
		qboolean programLit = qfalse;
		qboolean directTexCoords = qfalse;	// the stage draws with the surface's own texture coordinates, or the program's

		if ( pStage->rgbGen == CGEN_LIGHTING_DIFFUSE && pStage->bundle[1].image[0] == 0 &&
			!( tess.fogNum && pStage->adjustColorsForFog ) && pStage->bundle[0].numTexMods == 0 ) {
			qboolean ownCoords = pStage->bundle[0].tcGen == TCGEN_TEXTURE;

			if ( pStage->alphaGen == AGEN_IDENTITY || pStage->alphaGen == AGEN_SKIP ) {
				// with the highlight stage after it (blended on by its alpha) in the same pass, where the two fit
				const shaderStage_t *next = stage + 1 < MAX_SHADER_STAGES ? tess.xstages[stage + 1] : NULL;

				if ( ownCoords && !setArraysOnce && next && next->rgbGen == CGEN_LIGHTING_DIFFUSE &&
					next->alphaGen == AGEN_LIGHTING_SPECULAR && next->bundle[1].image[0] == 0 &&
					next->bundle[0].numTexMods == 0 && !next->bundle[0].isVideoMap && next->bundle[0].numImageAnimations <= 1 &&
					( next->bundle[0].tcGen == TCGEN_TEXTURE || next->bundle[0].tcGen == TCGEN_ENVIRONMENT_MAPPED ) &&
					( next->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) == ( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE ) &&
					!( next->stateBits & GLS_ATEST_BITS ) &&
					!( pStage->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) &&
					!( tess.fogNum && next->adjustColorsForFog ) &&
					NV2A_BeginModelBoth( next->bundle[0].image[0], next->bundle[0].tcGen == TCGEN_ENVIRONMENT_MAPPED ) ) {
					programLit = qtrue;
					highlightDrawn = stage + 1;
				} else {
					programLit = NV2A_BeginModelLighting();
				}
				directTexCoords = programLit && ownCoords;
			} else if ( pStage->alphaGen == AGEN_LIGHTING_SPECULAR &&
				( ownCoords || pStage->bundle[0].tcGen == TCGEN_ENVIRONMENT_MAPPED ) ) {
				programLit = NV2A_BeginModelSpecular( !ownCoords );
				directTexCoords = programLit;
			}
		} else if ( pStage->rgbGen == CGEN_LIGHTING_DIFFUSE && pStage->bundle[1].image[0] == 0 &&
			!( tess.fogNum && pStage->adjustColorsForFog ) &&
			( pStage->alphaGen == AGEN_IDENTITY || pStage->alphaGen == AGEN_SKIP ) ) {
			programLit = NV2A_BeginModelLighting();
		}
		// (with the arrays set once for the whole shader, the texture coordinates are read from where they are
		// worked out)
		if ( setArraysOnce ) {
			directTexCoords = qfalse;
		}

		if ( !programLit )
#else
		const qboolean programLit = qfalse;
		const qboolean directTexCoords = qfalse;
#endif
		ComputeColors( pStage );
		if ( !directTexCoords ) {
			ComputeTexCoords( pStage );
		}

		if ( !setArraysOnce && !programLit )
		{
			qglEnableClientState( GL_COLOR_ARRAY );
			qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, input->svars.colors );
		}

		//
		// do multitexture
		//
		if ( pStage->bundle[1].image[0] != 0 )
		{
			DrawMultitextured( input, stage );
		}
		else
		{
			if ( directTexCoords )
			{
				qglTexCoordPointer( 2, GL_FLOAT, 16, input->texCoords[0][0] );
			}
			else if ( !setArraysOnce )
			{
				qglTexCoordPointer( 2, GL_FLOAT, 0, input->svars.texcoords[0] );
			}

			//
			// set state
			//
			R_BindAnimatedImage( &pStage->bundle[0] );

			GL_State( pStage->stateBits );

			//
			// draw
			//
			R_DrawElements( input->numIndexes, input->indexes );
		}
#ifdef XODK
		if ( programLit ) {
			NV2A_EndModelLighting();
			qglEnableClientState( GL_COLOR_ARRAY );
		}
#endif
		// allow skipping out to show just lightmaps during development
		if ( r_lightmap->integer && ( pStage->bundle[0].isLightmap || pStage->bundle[1].isLightmap ) )
		{
			break;
		}
	}
#ifdef XODK
	nv2a_drawStage = -1;
#endif
}


/*
** RB_StageIteratorGeneric
*/
void RB_StageIteratorGeneric( void )
{
	shaderCommands_t *input;
	shader_t		*shader;

	input = &tess;
	shader = input->shader;

	RB_DeformTessGeometry();

	//
	// log this call
	//
	if ( r_logFile->integer ) 
	{
		// don't just call LogComment, or we will get
		// a call to va() every frame!
		GLimp_LogComment( va("--- RB_StageIteratorGeneric( %s ) ---\n", tess.shader->name) );
	}

	//
	// set face culling appropriately
	//
	GL_Cull( shader->cullType );

	// set polygon offset if necessary
	if ( shader->polygonOffset )
	{
		qglEnable( GL_POLYGON_OFFSET_FILL );
		qglPolygonOffset( r_offsetFactor->value, r_offsetUnits->value );
	}

	//
	// if there is only a single pass then we can enable color
	// and texture arrays before we compile, otherwise we need
	// to avoid compiling those arrays since they will change
	// during multipass rendering
	//
	if ( tess.numPasses > 1 || shader->multitextureEnv )
	{
		setArraysOnce = qfalse;
		qglDisableClientState (GL_COLOR_ARRAY);
		qglDisableClientState (GL_TEXTURE_COORD_ARRAY);
	}
	else
	{
		setArraysOnce = qtrue;

		qglEnableClientState( GL_COLOR_ARRAY);
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, tess.svars.colors );

		qglEnableClientState( GL_TEXTURE_COORD_ARRAY);
		qglTexCoordPointer( 2, GL_FLOAT, 0, tess.svars.texcoords[0] );
	}

	//
	// lock XYZ
	//
	qglVertexPointer (3, GL_FLOAT, 16, input->xyz);	// padded for SIMD
	if (qglLockArraysEXT)
	{
		qglLockArraysEXT(0, input->numVertexes);
		GLimp_LogComment( "glLockArraysEXT\n" );
	}

	//
	// enable color and texcoord arrays after the lock if necessary
	//
	if ( !setArraysOnce )
	{
		qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
		qglEnableClientState( GL_COLOR_ARRAY );
	}

	//
	// call shader function
	//
	RB_IterateStagesGeneric( input );

	// 
	// now do any dynamic lighting needed
	//
	if ( tess.dlightBits && tess.shader->sort <= SS_OPAQUE
		&& !(tess.shader->surfaceFlags & (SURF_NODLIGHT | SURF_SKY) ) ) {
#ifdef XODK
		// over a surface lit per pixel, the lights are too; a model's were lit by its vertex program
		if ( tess.shader->bumpImage && r_bump->integer && !r_lightmap->integer ) {
			// the world's are left for one pass after all its batches (RB_DrawDeferredBumpDlights): drawn here,
			// every lit batch changed the combiners to the light's set-up and back
			if ( backEnd.currentEntity == &tr.worldEntity && !tess.fogNum && tess.shader->sort == SS_OPAQUE &&
				!backEnd.viewParms.isPortal ) {
				nv2a_lightsDeferred = qtrue;
			} else {
				NV2A_BumpDlights();
			}
		} else if ( !nv2a_modelLightsDrawn )
#endif
		{
			nv2a_drawTag = DRAWTAG_DLIGHT;
			ProjectDlightTexture();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	//
	// now do fog
	//
	if ( tess.fogNum && tess.shader->fogPass ) {
		{
			nv2a_drawTag = DRAWTAG_FOG;
			RB_FogPass();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	// 
	// unlock arrays
	//
	if (qglUnlockArraysEXT) 
	{
		qglUnlockArraysEXT();
		GLimp_LogComment( "glUnlockArraysEXT\n" );
	}

	//
	// reset polygon offset
	//
	if ( shader->polygonOffset )
	{
		qglDisable( GL_POLYGON_OFFSET_FILL );
	}
}


/*
** RB_StageIteratorVertexLitTexture
*/
void RB_StageIteratorVertexLitTexture( void )
{
	shaderCommands_t *input;
	shader_t		*shader;

	input = &tess;
	shader = input->shader;

	//
	// compute colors
	//
#ifdef XODK
	qboolean programLit = NV2A_BeginModelLighting();

	if ( !programLit )
#endif
	RB_CalcDiffuseColor( ( unsigned char * ) tess.svars.colors );

	//
	// log this call
	//
	if ( r_logFile->integer ) 
	{
		// don't just call LogComment, or we will get
		// a call to va() every frame!
		GLimp_LogComment( va("--- RB_StageIteratorVertexLitTexturedUnfogged( %s ) ---\n", tess.shader->name) );
	}

	//
	// set face culling appropriately
	//
	GL_Cull( shader->cullType );

	//
	// set arrays and lock
	//
	qglEnableClientState( GL_COLOR_ARRAY);
	qglEnableClientState( GL_TEXTURE_COORD_ARRAY);

	qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, tess.svars.colors );
	qglTexCoordPointer( 2, GL_FLOAT, 16, tess.texCoords[0][0] );
	qglVertexPointer (3, GL_FLOAT, 16, input->xyz);
#ifdef XODK
	if ( programLit ) {
		qglDisableClientState( GL_COLOR_ARRAY );
	}
#endif

	if ( qglLockArraysEXT )
	{
		qglLockArraysEXT(0, input->numVertexes);
		GLimp_LogComment( "glLockArraysEXT\n" );
	}

	//
	// call special shade routine
	//
	R_BindAnimatedImage( &tess.xstages[0]->bundle[0] );
	GL_State( tess.xstages[0]->stateBits );
	R_DrawElements( input->numIndexes, input->indexes );
#ifdef XODK
	if ( programLit ) {
		NV2A_EndModelLighting();
		qglEnableClientState( GL_COLOR_ARRAY );
	}
#endif

	// 
	// now do any dynamic lighting needed
	//
#ifdef XODK
	if ( tess.dlightBits && tess.shader->sort <= SS_OPAQUE && !nv2a_modelLightsDrawn ) {
#else
	if ( tess.dlightBits && tess.shader->sort <= SS_OPAQUE ) {
#endif
		{
			nv2a_drawTag = DRAWTAG_DLIGHT;
			ProjectDlightTexture();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	//
	// now do fog
	//
	if ( tess.fogNum && tess.shader->fogPass ) {
		{
			nv2a_drawTag = DRAWTAG_FOG;
			RB_FogPass();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	// 
	// unlock arrays
	//
	if (qglUnlockArraysEXT) 
	{
		qglUnlockArraysEXT();
		GLimp_LogComment( "glUnlockArraysEXT\n" );
	}
}

//define	REPLACE_MODE

void RB_StageIteratorLightmappedMultitexture( void ) {
	shaderCommands_t *input;
	shader_t		*shader;

	input = &tess;
	shader = input->shader;

	//
	// log this call
	//
	if ( r_logFile->integer ) {
		// don't just call LogComment, or we will get
		// a call to va() every frame!
		GLimp_LogComment( va("--- RB_StageIteratorLightmappedMultitexture( %s ) ---\n", tess.shader->name) );
	}

#ifdef XODK
	NV2A_FlushForUnit1( shader->bumpImage && !r_lightmap->integer );
#endif

	//
	// set face culling appropriately
	//
	GL_Cull( shader->cullType );

	//
	// set color, pointers, and lock
	//
	GL_State( GLS_DEFAULT );
	qglVertexPointer( 3, GL_FLOAT, 16, input->xyz );

#ifdef REPLACE_MODE
	qglDisableClientState( GL_COLOR_ARRAY );
	qglColor3f( 1, 1, 1 );
	qglShadeModel( GL_FLAT );
#else
	qglEnableClientState( GL_COLOR_ARRAY );
	qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, tess.constantColor255 );
#endif

	//
	// select base stage
	//
	GL_SelectTexture( 0 );

	qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
	R_BindAnimatedImage( &tess.xstages[0]->bundle[0] );
	qglTexCoordPointer( 2, GL_FLOAT, 16, tess.texCoords[0][0] );

	//
	// configure second stage
	//
	GL_SelectTexture( 1 );
	qglEnable( GL_TEXTURE_2D );
	if ( r_lightmap->integer ) {
		GL_TexEnv( GL_REPLACE );
	} else {
		GL_TexEnv( GL_MODULATE );
	}
	R_BindAnimatedImage( &tess.xstages[0]->bundle[1] );
	qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
	qglTexCoordPointer( 2, GL_FLOAT, 16, tess.texCoords[0][1] );

	//
	// lock arrays
	//
	if ( qglLockArraysEXT ) {
		qglLockArraysEXT(0, input->numVertexes);
		GLimp_LogComment( "glLockArraysEXT\n" );
	}

#ifdef XODK
	// lit per pixel through the shader's normal map: the texture, the lightmap and the normal map in one pass
	qboolean bump = shader->bumpImage && !r_lightmap->integer && NV2A_BeginBump();
#endif

	R_DrawElements( input->numIndexes, input->indexes );

#ifdef XODK
	if ( bump ) {
		NV2A_EndBump();
	}
#endif

	//
	// disable texturing on TEXTURE1, then select TEXTURE0
	//
	qglDisable( GL_TEXTURE_2D );
	qglDisableClientState( GL_TEXTURE_COORD_ARRAY );

	GL_SelectTexture( 0 );
#ifdef REPLACE_MODE
	GL_TexEnv( GL_MODULATE );
	qglShadeModel( GL_SMOOTH );
#endif

	// 
	// now do any dynamic lighting needed
	//
	if ( tess.dlightBits && tess.shader->sort <= SS_OPAQUE ) {
#ifdef XODK
		// as in RB_StageIteratorGeneric: the world's are left for the one pass after all its batches
		if ( bump && backEnd.currentEntity == &tr.worldEntity && !tess.fogNum && tess.shader->sort == SS_OPAQUE &&
			!backEnd.viewParms.isPortal ) {
			nv2a_lightsDeferred = qtrue;
		} else if ( bump ) {
			NV2A_BumpDlights();
		} else
#endif
		{
			nv2a_drawTag = DRAWTAG_DLIGHT;
			ProjectDlightTexture();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	//
	// now do fog
	//
	if ( tess.fogNum && tess.shader->fogPass ) {
		{
			nv2a_drawTag = DRAWTAG_FOG;
			RB_FogPass();
			nv2a_drawTag = DRAWTAG_NONE;
		}
	}

	//
	// unlock arrays
	//
	if ( qglUnlockArraysEXT ) {
		qglUnlockArraysEXT();
		GLimp_LogComment( "glUnlockArraysEXT\n" );
	}
}

/*
** RB_EndSurface
*/
void RB_EndSurface( void ) {
	shaderCommands_t *input;

	input = &tess;

	if (input->numIndexes == 0) {
		return;
	}
#ifdef XODK
	NV2A_CountBatch();
#endif

	if (input->indexes[SHADER_MAX_INDEXES-1] != 0) {
		ri.Error (ERR_DROP, "RB_EndSurface() - SHADER_MAX_INDEXES hit");
	}	
	if (input->xyz[SHADER_MAX_VERTEXES-1][0] != 0) {
		ri.Error (ERR_DROP, "RB_EndSurface() - SHADER_MAX_VERTEXES hit");
	}

	if ( tess.shader == tr.shadowShader ) {
		RB_ShadowTessEnd();
		return;
	}

	// for debugging of sort order issues, stop rendering after a given sort value
	if ( r_debugSort->integer && r_debugSort->integer < tess.shader->sort ) {
		return;
	}

	//
	// update performance counters
	//
	backEnd.pc.c_shaders++;
	backEnd.pc.c_vertexes += tess.numVertexes;
	backEnd.pc.c_indexes += tess.numIndexes;
	backEnd.pc.c_totalIndexes += tess.numIndexes * tess.numPasses;

	//
	// call off to shader specific tess end function
	//
	{
		PROF_CYCLES_BEGIN( drawStart );
#ifdef XODK
		if ( nv2a_lightPass ) {
			// (the batch's own passes are drawn: this is its dynamic lights' turn)
			if ( tess.dlightBits ) {
				NV2A_BumpDlights();
			}
		} else
#endif
		tess.currentStageIteratorFunc();
		PROF_CYCLES_END( PROF_DRAW, drawStart );
	}

	//
	// draw debugging stuff
	//
	if ( r_showtris->integer ) {
		DrawTris (input);
	}
	if ( r_shownormals->integer ) {
		DrawNormals (input);
	}
	// clear shader so we can tell we don't have any unclosed surfaces
	tess.numIndexes = 0;

	GLimp_LogComment( "----------\n" );
}

