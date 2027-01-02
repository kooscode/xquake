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
// tr_nv2a.c -- what the original Xbox's GPU does beyond fixed function, through
// XODK's OpenGL: register combiners, vertex programs and render targets.
//
// The frame: everything is drawn into a 32-bit render target (the scene), not
// into the window. When a world view is finished, its bright parts are gathered
// at a quarter of the screen, blurred at an eighth by the combiners (four
// bilinear taps a pass) and added back once, and a multiplying pass darkens the
// screen's edge. At the swap one pass copies the scene to the 16-bit window,
// doubling it in the combiners where the renderer lights with overbright bits:
// the window gets the full range dithered, where a gamma ramp doubling a
// half-range 16-bit picture would leave four bits a channel.
//
// Models lit from the light grid (rgbGen lightingDiffuse) are lit by a vertex
// program instead of on the CPU, with a half-vector specular term and a rim
// light in the secondary colour, added in the combiners tinted by the skin.

#ifdef XODK

#include "tr_local.h"
#include <GL/glext.h>
#include <xodk/graphics/gl/frame_statistics.h>
#include <xodk/graphics/gl.h>

// Any combiner input, output or general parameter set here makes the GL forget its kept set-ups (only the constant
// colours do not): the merged pass's set-up (NV2A_FuseCombiners) is then sent again in full; otherwise a merged draw
// of the same set-up as the last sends its constants only.
static qboolean	nv2a_fuseSetupValid;
static void NV2A_ReportDraws( void );
static void NV2A_CombinerInput( GLenum stage, GLenum portion, GLenum variable, GLenum input, GLenum mapping, GLenum usage ) {
	nv2a_fuseSetupValid = qfalse;
	glCombinerInputNV( stage, portion, variable, input, mapping, usage );
}
static void NV2A_CombinerOutput( GLenum stage, GLenum portion, GLenum abOutput, GLenum cdOutput, GLenum sumOutput,
		GLenum scale, GLenum bias, GLboolean abDot, GLboolean cdDot, GLboolean muxSum ) {
	nv2a_fuseSetupValid = qfalse;
	glCombinerOutputNV( stage, portion, abOutput, cdOutput, sumOutput, scale, bias, abDot, cdDot, muxSum );
}
static void NV2A_FinalCombinerInput( GLenum variable, GLenum input, GLenum mapping, GLenum usage ) {
	nv2a_fuseSetupValid = qfalse;
	glFinalCombinerInputNV( variable, input, mapping, usage );
}
static void NV2A_CombinerParameteri( GLenum name, GLint value ) {
	nv2a_fuseSetupValid = qfalse;
	glCombinerParameteriNV( name, value );
}
#define glCombinerInputNV		NV2A_CombinerInput
#define glCombinerOutputNV		NV2A_CombinerOutput
#define glFinalCombinerInputNV	NV2A_FinalCombinerInput
#define glCombinerParameteriNV	NV2A_CombinerParameteri

typedef struct {
	GLuint	texture;
	GLuint	depth;
	GLuint	framebuffer;
	int		width;
	int		height;
} nv2aTarget_t;

#define VIGNETTE_CELLS		8
#define VIGNETTE_POINTS		( VIGNETTE_CELLS + 1 )

typedef struct {
	qboolean		postActive;			// the frame is drawn into the scene target
	qboolean		windowScene;		// the scene target is the window's back buffer, read through a rectangle
										// texture (xodk_gl_use_back_buffer_as_texture): no copy of it to the window
	qboolean		sceneNeedsPost;		// a world view was drawn since the last bloom
	qboolean		bloomReady;			// the frame's bloom is gathered, for the copy to the window to add
	qboolean		worldDrawn;			// the frame has a world view: the copy to the window darkens its edge
	nv2aTarget_t	scene;				// the whole frame, 32-bit with depth and stencil
	nv2aTarget_t	bright;				// the scene's bright parts, a quarter of its size
	nv2aTarget_t	across;				// blurred across, an eighth
	nv2aTarget_t	blurred;			// and down

	float			vignettePoints[VIGNETTE_POINTS * VIGNETTE_POINTS][2];
	byte			vignetteColors[VIGNETTE_POINTS * VIGNETTE_POINTS][4];
	glIndex_t		vignetteIndexes[VIGNETTE_CELLS * VIGNETTE_CELLS * 6];
	int				numVignetteIndexes;
	float			vignetteStrength;	// what the colours were made for

	GLuint			modelProgram;		// lights a model from the light grid
	GLuint			modelSpecularProgram[2];	// a model's highlight stage: its texture coordinates, or an environment map's
	// what the model draws have left set (NV2A_ModelState)
	GLuint			modelBound;
	trRefEntity_t	*modelEntity;
	int				modelDlightBits;
	qboolean		modelUnit1;			// unit 1 is on, with modelSecond bound (the highlight's texture)
	GLuint			modelSecond;
	GLuint			modelBothProgram[2];	// the lit stage and the highlight stage in one pass (made from the lit stage's text)
	GLuint			modelFusedProgram;	// a model's stages in one pass: the lit stage's light, the highlight's alpha and
										// units 1 to 3's coordinates (NV2A_BeginModelFused)
	int				modelFusedKey[16];	// the plan the combiners hold for it (see NV2A_BeginModelFused)
	float			modelFusedCoords[4][4];	// program.env 16 to 18 as last sent
	qboolean		dlightOn;			// the dynamic light batches' state is on (NV2A_EndBumpDlights)

	GLuint			bumpProgram;		// a lightmapped surface's light and half vectors in tangent space
	GLuint			dlightProgram;		// a dynamic light's, with its falloff
	GLuint			normalizationCube;	// reads a unit vector from an unnormalized one
	GLuint			greyTexture;		// mid grey: what a surface without a detail texture has in its place
	// what the bump batches have left set (NV2A_BeginBump)
	qboolean		bumpCombinersOn;
	GLuint			bumpNormalMap, bumpDetail;
	float			bumpOffset[2], bumpGlow[3];
	vec3_t			bumpEye;
	float			bumpScale[2], bumpSpecular;

	GLuint			worldBuffer;		// the vertices of the world's surfaces that are lit per pixel
	int				numWorldVertices;
	int				combiners;			// which set-up the register combiners hold (COMBINERS_*)

	int				sceneBits;			// the scene target's colour depth, 16 or 32

	// with r_gpuStats: the frame's CPU and GPU time and each pass's GPU time, a line every r_gpuStats seconds
	xodk_gl_frame_statistics	*statistics;
} nv2aState_t;

// The register combiners' set-ups. Any combiner call but a constant sends the whole set-up again (about 110 push
// buffer words), so a pass that finds its own already there only turns the combiners on.
enum {
	COMBINERS_OTHER,
	COMBINERS_MODEL,
	COMBINERS_MODEL_BOTH,
	COMBINERS_MODEL_FUSED,	// (which plan: nv2a.modelFusedKey)
	COMBINERS_BUMP,
	COMBINERS_BUMP_GLOW,
	COMBINERS_DLIGHT
};

static nv2aState_t	nv2a;

// The bump batches' state is on (NV2A_FlushBump takes it off), and the draw being made is one of theirs.
qboolean	nv2a_bumpOn;
qboolean	nv2a_bumpDraw;

// The world's dynamic lights are being drawn, all together after its per-pixel batches (RB_DrawDeferredBumpDlights);
// and some batch of this view left its lights for that pass.
qboolean	nv2a_lightPass;
qboolean	nv2a_lightsDeferred;

// The same for the model draws' state.
qboolean	nv2a_modelOn;
qboolean	nv2a_modelDraw;

// The batch's dynamic lights were drawn by the model lighting program: the renderer's own pass for them is not needed.
qboolean	nv2a_modelLightsDrawn;

cvar_t	*r_postProcess;
cvar_t	*r_bloom;
cvar_t	*r_bloomThreshold;
cvar_t	*r_bloomIntensity;
cvar_t	*r_bloomCore;
cvar_t	*r_vignette;
cvar_t	*r_modelSpecular;
cvar_t	*r_modelRimLight;
cvar_t	*r_bump;
cvar_t	*r_bumpStrength;
cvar_t	*r_bumpSpecular;
cvar_t	*r_gpuStats;
cvar_t	*r_sceneBits;

// Starts a pass of the frame statistics (the one before it ends): the GPU's time for what is drawn from here on goes
// under name on the statistics' line. A console measures it; xemu's time stamps give nothing.
static void NV2A_Pass( const char *name ) {
	if ( nv2a.statistics ) {
		xodk_gl_begin_pass( nv2a.statistics, name );
	}
}

/*
=============================================================

RENDER TARGETS

=============================================================
*/

/*
================
NV2A_MakeTarget

A colour texture with a framebuffer object, and a depth and stencil buffer when
withDepth. The texture is given as BGRA, the GPU's own order: given as RGBA the
first draw into it would convert it on the CPU.
================
*/
static qboolean NV2A_MakeTarget( nv2aTarget_t *target, int width, int height, qboolean withDepth, int bits ) {
	qboolean	complete;

	target->width = width;
	target->height = height;
	glGenTextures( 1, &target->texture );
	glBindTexture( GL_TEXTURE_2D, target->texture );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	if ( bits == 16 ) {
		// R5G6B5, which the GPU dithers as it draws: half the bytes for every pixel written or blended
		glTexImage2D( GL_TEXTURE_2D, 0, GL_RGB5, width, height, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL );
	} else {
		glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL );
	}
	glGenFramebuffersEXT( 1, &target->framebuffer );
	glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, target->framebuffer );
	glFramebufferTexture2DEXT( GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, target->texture, 0 );
	if ( withDepth ) {
		glGenRenderbuffersEXT( 1, &target->depth );
		glBindRenderbufferEXT( GL_RENDERBUFFER_EXT, target->depth );
		glRenderbufferStorageEXT( GL_RENDERBUFFER_EXT, GL_DEPTH24_STENCIL8_EXT, width, height );
		glFramebufferRenderbufferEXT( GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, target->depth );
		glFramebufferRenderbufferEXT( GL_FRAMEBUFFER_EXT, GL_STENCIL_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, target->depth );
	}
	complete = glCheckFramebufferStatusEXT( GL_FRAMEBUFFER_EXT ) == GL_FRAMEBUFFER_COMPLETE_EXT;
	glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, 0 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	return complete;
}

static void NV2A_FreeTarget( nv2aTarget_t *target ) {
	if ( target->framebuffer ) {
		glDeleteFramebuffersEXT( 1, &target->framebuffer );
	}
	if ( target->depth ) {
		glDeleteRenderbuffersEXT( 1, &target->depth );
	}
	if ( target->texture ) {
		glDeleteTextures( 1, &target->texture );
	}
	Com_Memset( target, 0, sizeof( *target ) );
}

/*
=============================================================

FLAT PASSES

A pass over a whole target (or the window) with the renderer's own state put
aside: NV2A_BeginFlat leaves the GL drawing unit squares without depth, blending
or culling, NV2A_EndFlat puts back what the renderer tracks in glState.

=============================================================
*/

static void NV2A_BeginFlat( void ) {
	NV2A_FlushBump();
	qglMatrixMode( GL_PROJECTION );
	qglPushMatrix();
	qglLoadIdentity();
	qglOrtho( 0, 1, 0, 1, -1, 1 );
	qglMatrixMode( GL_MODELVIEW );
	qglPushMatrix();
	qglLoadIdentity();

	GL_State( GLS_DEPTHTEST_DISABLE );
	GL_Cull( CT_TWO_SIDED );
	qglDisable( GL_SCISSOR_TEST );
	qglDisable( GL_CLIP_PLANE0 );
	qglDisableClientState( GL_COLOR_ARRAY );
	qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	qglColor4f( 1, 1, 1, 1 );
}

// Binds textures to units 0 up, with 2D texturing on in those units only.
static void NV2A_BindUnits( int count, const GLuint *textures ) {
	int	unit;

	for ( unit = 0; unit < 4; unit++ ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
		if ( unit < count ) {
			glBindTexture( GL_TEXTURE_2D, textures[unit] );
			qglEnable( GL_TEXTURE_2D );
		} else if ( unit > 0 ) {
			qglDisable( GL_TEXTURE_2D );
		}
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB );
}

static void NV2A_EndFlat( void ) {
	int	unit;

	nv2a.combiners = COMBINERS_OTHER;

	glDisable( GL_REGISTER_COMBINERS_NV );
	// the renderer keeps unit 0 textured and the others off between its draws
	for ( unit = 3; unit >= 0; unit-- ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
		glBindTexture( GL_TEXTURE_2D, 0 );
		if ( unit > 0 ) {
			qglDisable( GL_TEXTURE_2D );
		} else {
			qglEnable( GL_TEXTURE_2D );
		}
	}
	glState.currenttextures[0] = glState.currenttextures[1] = 0;
	glState.currenttmu = 0;
	qglClientActiveTextureARB( GL_TEXTURE0_ARB );
	qglEnable( GL_SCISSOR_TEST );

	qglMatrixMode( GL_PROJECTION );
	qglPopMatrix();
	qglMatrixMode( GL_MODELVIEW );
	qglPopMatrix();
}

// Draws into target (the window when NULL), all of it.
static void NV2A_DrawInto( const nv2aTarget_t *target ) {
	if ( target ) {
		glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, target->framebuffer );
		qglViewport( 0, 0, target->width, target->height );
	} else {
		glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, 0 );
		qglViewport( 0, 0, glConfig.vidWidth, glConfig.vidHeight );
	}
}

// A quad over the viewport; unit u's coordinates are moved by offsets[u].
// With nv2a_quadTexels the units read a rectangle texture of the window's back buffer: coordinates in texels, its
// row 0 the top of the screen.
static qboolean	nv2a_quadTexels;

static void NV2A_DrawQuad( int units, float offsets[4][2] ) {
	static const float	corners[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	int					corner, unit;

	qglBegin( GL_QUADS );
	for ( corner = 0; corner < 4; corner++ ) {
		for ( unit = 0; unit < units; unit++ ) {
			float	s = corners[corner][0] + offsets[unit][0];
			float	t = corners[corner][1] + offsets[unit][1];

			if ( nv2a_quadTexels ) {
				s *= nv2a.scene.width;
				t = ( 1.0f - t ) * nv2a.scene.height;
			}
			qglMultiTexCoord2fARB( GL_TEXTURE0_ARB + unit, s, t );
		}
		qglVertex2f( corners[corner][0], corners[corner][1] );
	}
	qglEnd();
}

/*
=============================================================

REGISTER COMBINERS

=============================================================
*/

// The stage's colour: scale x ( a + b ) into output. Its alpha is not used.
static void NV2A_SetSum( GLenum stage, GLenum a, GLenum b, GLenum output, GLenum scale ) {
	glCombinerInputNV( stage, GL_RGB, GL_VARIABLE_A_NV, a, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glCombinerInputNV( stage, GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB );
	glCombinerInputNV( stage, GL_RGB, GL_VARIABLE_C_NV, b, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glCombinerInputNV( stage, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB );
	glCombinerOutputNV( stage, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, output, scale, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE );
	glCombinerOutputNV( stage, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE );
}

// The final combiner passes spare 0's colour on, with alpha from alphaSource (GL_ZERO: 1).
static void NV2A_SetFinalSpare0( GLenum alphaSource ) {
	static const GLenum	unused[5] = { GL_VARIABLE_A_NV, GL_VARIABLE_B_NV, GL_VARIABLE_C_NV, GL_VARIABLE_E_NV, GL_VARIABLE_F_NV };
	int					i;

	for ( i = 0; i < 5; i++ ) {
		glFinalCombinerInputNV( unused[i], GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	}
	glFinalCombinerInputNV( GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	if ( alphaSource == GL_ZERO ) {
		glFinalCombinerInputNV( GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA );
	} else {
		glFinalCombinerInputNV( GL_VARIABLE_G_NV, alphaSource, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
	}
}

typedef struct {
	GLenum	source;
	GLenum	mapping;
	GLenum	part;
} nv2aInput_t;

static const nv2aInput_t	ZERO_RGB = { GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
static const nv2aInput_t	ONE_RGB = { GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB };
static const nv2aInput_t	ZERO_ALPHA = { GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
// spare 0's colour (a negative one clamped to 0) and spare 1's alpha, where the highlight is worked out
static const nv2aInput_t	SPARE0_RGB = { GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
static const nv2aInput_t	SPARE1_ALPHA = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };

// A stage's portion whole: A x B into product, C x D into secondProduct (dot products when dots), their sum into sum.
static void NV2A_SetStage( int stage, GLenum portion, nv2aInput_t a, nv2aInput_t b, nv2aInput_t c, nv2aInput_t d,
		GLenum product, GLenum secondProduct, GLenum sum, GLenum scale, qboolean dots ) {
	GLenum		combiner = GL_COMBINER0_NV + stage;
	nv2aInput_t	inputs[4];
	int			variable;

	inputs[0] = a;
	inputs[1] = b;
	inputs[2] = c;
	inputs[3] = d;
	for ( variable = 0; variable < 4; variable++ ) {
		glCombinerInputNV( combiner, portion, GL_VARIABLE_A_NV + variable, inputs[variable].source, inputs[variable].mapping,
			inputs[variable].part );
	}
	glCombinerOutputNV( combiner, portion, product, secondProduct, sum, scale, GL_NONE, dots ? GL_TRUE : GL_FALSE,
		dots ? GL_TRUE : GL_FALSE, GL_FALSE );
}

static void NV2A_SetUnusedPortion( int stage, GLenum portion ) {
	nv2aInput_t	zero = portion == GL_RGB ? ZERO_RGB : ZERO_ALPHA;

	NV2A_SetStage( stage, portion, zero, zero, zero, zero, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
}

// The stage's alpha: spare 1's alpha = a x b, the highlight squared once more or multiplied by its gloss.
static void NV2A_SetHighlightStage( int stage, nv2aInput_t a, nv2aInput_t b ) {
	NV2A_SetStage( stage, GL_ALPHA, a, b, ZERO_ALPHA, ZERO_ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
}

/*
================
NV2A_FuseCombiners

Sets the combiners up for a shader's stages in one pass (see RB_DrawFused):
spare 0 holds the colour so far, spare 1 a layer's texture times its colour.
Two stages at most for stage 0 and for each layer: eight in all.
================
*/
void NV2A_FuseCombiners( const nv2aFusePlan_t *plan ) {
	static const GLenum		colors[4] = { GL_ZERO, GL_CONSTANT_COLOR0_NV, GL_CONSTANT_COLOR1_NV, GL_PRIMARY_COLOR_NV };
	static nv2aFusePlan_t	last;
	const nv2aInput_t	spare1 = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
	nv2aInput_t			t0 = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
	nv2aInput_t			t1 = { GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
	nv2aInput_t			color;
	int					n = 0, layer;

	color.mapping = GL_UNSIGNED_IDENTITY_NV;
	color.part = GL_RGB;

	// the same set-up as the last merged draw, with nothing else set in between: the constants only
	if ( nv2a_fuseSetupValid && last.stage0Units == plan->stage0Units && last.stage0Env == plan->stage0Env &&
			last.numLayers == plan->numLayers && !memcmp( last.layerOp, plan->layerOp, sizeof( last.layerOp ) ) &&
			!memcmp( last.layerUnit, plan->layerUnit, sizeof( last.layerUnit ) ) &&
			!memcmp( last.color, plan->color, sizeof( last.color ) ) && last.alphaTest == plan->alphaTest ) {
		glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, plan->constants[0] );
		glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, plan->constants[1] );
		glEnable( GL_REGISTER_COMBINERS_NV );
		return;
	}

	if ( plan->stage0Units == 2 && plan->stage0Env == GL_ADD ) {
		NV2A_SetStage( n, GL_RGB, t0, ONE_RGB, t1, ONE_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, qfalse );
	} else if ( plan->stage0Units == 2 ) {
		NV2A_SetStage( n, GL_RGB, t0, t1, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
	} else {
		NV2A_SetStage( n, GL_RGB, t0, ONE_RGB, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
	}
	NV2A_SetUnusedPortion( n++, GL_ALPHA );
	if ( plan->color[0] != NV2A_FUSE_WHITE ) {
		color.source = colors[plan->color[0]];
		NV2A_SetStage( n, GL_RGB, SPARE0_RGB, color, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE,
			qfalse );
		NV2A_SetUnusedPortion( n++, GL_ALPHA );
	}

	for ( layer = 0; layer < plan->numLayers; layer++ ) {
		nv2aInput_t	texture = { GL_TEXTURE0_ARB + plan->layerUnit[layer], GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		nv2aInput_t	x = texture;

		if ( plan->color[layer + 1] != NV2A_FUSE_WHITE ) {
			color.source = colors[plan->color[layer + 1]];
			NV2A_SetStage( n, GL_RGB, texture, color, ZERO_RGB, ZERO_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE,
				qfalse );
			NV2A_SetUnusedPortion( n++, GL_ALPHA );
			x = spare1;
		}
		switch ( plan->layerOp[layer] ) {
		case NV2A_FUSE_ADD:
			NV2A_SetStage( n, GL_RGB, SPARE0_RGB, ONE_RGB, x, ONE_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE,
				qfalse );
			break;
		case NV2A_FUSE_REPLACE:
			NV2A_SetStage( n, GL_RGB, x, ONE_RGB, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE,
				qfalse );
			break;
		case NV2A_FUSE_FILTER_ALPHA: {
			const nv2aInput_t	notAlpha = { texture.source, GL_UNSIGNED_INVERT_NV, GL_ALPHA };

			NV2A_SetStage( n, GL_RGB, SPARE0_RGB, x, SPARE0_RGB, notAlpha, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
				GL_NONE, qfalse );
			break;
		}
		case NV2A_FUSE_BLEND: {
			// (blendFunc blend: src x src alpha + dst x ( 1 - src alpha ), the alpha the texture's)
			const nv2aInput_t	alpha = { texture.source, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
			const nv2aInput_t	notAlpha = { texture.source, GL_UNSIGNED_INVERT_NV, GL_ALPHA };

			NV2A_SetStage( n, GL_RGB, x, alpha, SPARE0_RGB, notAlpha, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
				GL_NONE, qfalse );
			break;
		}
		case NV2A_FUSE_DETAIL:
			// (blendFunc GL_DST_COLOR GL_SRC_COLOR: dst x src + src x dst)
			NV2A_SetStage( n, GL_RGB, SPARE0_RGB, x, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
				GL_SCALE_BY_TWO_NV, qfalse );
			break;
		default:
			NV2A_SetStage( n, GL_RGB, SPARE0_RGB, x, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE,
				qfalse );
			break;
		}
		NV2A_SetUnusedPortion( n++, GL_ALPHA );
	}

	glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, n );
	glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, plan->constants[0] );
	glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, plan->constants[1] );
	NV2A_SetFinalSpare0( plan->alphaTest ? GL_TEXTURE0_ARB : GL_ZERO );
	glEnable( GL_REGISTER_COMBINERS_NV );
	last = *plan;
	nv2a_fuseSetupValid = qtrue;
	nv2a.combiners = COMBINERS_OTHER;	// (the bump, model and light passes set theirs up again)
}

/*
=============================================================

BLOOM AND VIGNETTE

=============================================================
*/

/*
================
NV2A_BrightPass

The scene's bright parts at a quarter of its size: each pixel is the mean of
sixteen scene texels (four bilinear taps), less the threshold, doubled.
================
*/
static void NV2A_BrightPass( void ) {
	GLuint	textures[4];
	float	offsets[4][2];
	GLfloat	threshold[4];
	float	level;
	int		unit;

	// the threshold is given as the screen shows it; the scene holds overbright light at a fraction
	level = r_bloomThreshold->value * tr.identityLight;
	threshold[0] = threshold[1] = threshold[2] = level;
	threshold[3] = 1.0f;

	NV2A_DrawInto( &nv2a.bright );
	for ( unit = 0; unit < 4; unit++ ) {
		textures[unit] = nv2a.scene.texture;
		offsets[unit][0] = ( ( unit & 1 ) ? 1.0f : -1.0f ) / nv2a.scene.width;
		offsets[unit][1] = ( ( unit & 2 ) ? 1.0f : -1.0f ) / nv2a.scene.height;
	}
	if ( nv2a.windowScene ) {
		// the back buffer as a rectangle texture on all four units
		for ( unit = 0; unit < 4; unit++ ) {
			qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
			qglDisable( GL_TEXTURE_2D );
			glBindTexture( GL_TEXTURE_RECTANGLE_ARB, nv2a.scene.texture );
			qglEnable( GL_TEXTURE_RECTANGLE_ARB );
		}
		qglActiveTextureARB( GL_TEXTURE0_ARB );
		nv2a_quadTexels = qtrue;
	} else {
		NV2A_BindUnits( 4, textures );
	}

	glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 4 );
	glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, threshold );
	NV2A_SetSum( GL_COMBINER0_NV, GL_TEXTURE0_ARB, GL_TEXTURE1_ARB, GL_SPARE0_NV, GL_SCALE_BY_ONE_HALF_NV );
	NV2A_SetSum( GL_COMBINER1_NV, GL_TEXTURE2_ARB, GL_TEXTURE3_ARB, GL_SPARE1_NV, GL_SCALE_BY_ONE_HALF_NV );
	NV2A_SetSum( GL_COMBINER2_NV, GL_SPARE0_NV, GL_SPARE1_NV, GL_SPARE0_NV, GL_SCALE_BY_ONE_HALF_NV );
	// spare 0 = 2 x ( spare 0 - threshold ); the final combiner clamps what is below it to black
	glCombinerInputNV( GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glCombinerInputNV( GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB );
	glCombinerInputNV( GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_C_NV, GL_CONSTANT_COLOR0_NV, GL_SIGNED_NEGATE_NV, GL_RGB );
	glCombinerInputNV( GL_COMBINER3_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB );
	glCombinerOutputNV( GL_COMBINER3_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE,
		GL_FALSE, GL_FALSE, GL_FALSE );
	glCombinerOutputNV( GL_COMBINER3_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE,
		GL_FALSE, GL_FALSE, GL_FALSE );
	NV2A_SetFinalSpare0( GL_ZERO );
	glEnable( GL_REGISTER_COMBINERS_NV );
	NV2A_DrawQuad( 4, offsets );
	if ( nv2a.windowScene ) {
		nv2a_quadTexels = qfalse;
		for ( unit = 3; unit >= 0; unit-- ) {
			qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
			glBindTexture( GL_TEXTURE_RECTANGLE_ARB, 0 );
			qglDisable( GL_TEXTURE_RECTANGLE_ARB );
			if ( !unit ) {
				qglEnable( GL_TEXTURE_2D );
			}
		}
	}
}

// Blurs from into to: the mean of four taps of from, moved by taps[] texels along ( stepX, stepY ).
static void NV2A_BlurPass( const nv2aTarget_t *from, const nv2aTarget_t *to, const float taps[4], float stepX, float stepY ) {
	GLuint	textures[4];
	float	offsets[4][2];
	int		unit;

	NV2A_DrawInto( to );
	for ( unit = 0; unit < 4; unit++ ) {
		textures[unit] = from->texture;
		offsets[unit][0] = taps[unit] * stepX / from->width;
		offsets[unit][1] = taps[unit] * stepY / from->height;
	}
	NV2A_BindUnits( 4, textures );
	glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 3 );
	NV2A_SetSum( GL_COMBINER0_NV, GL_TEXTURE0_ARB, GL_TEXTURE1_ARB, GL_SPARE0_NV, GL_SCALE_BY_ONE_HALF_NV );
	NV2A_SetSum( GL_COMBINER1_NV, GL_TEXTURE2_ARB, GL_TEXTURE3_ARB, GL_SPARE1_NV, GL_SCALE_BY_ONE_HALF_NV );
	NV2A_SetSum( GL_COMBINER2_NV, GL_SPARE0_NV, GL_SPARE1_NV, GL_SPARE0_NV, GL_SCALE_BY_ONE_HALF_NV );
	NV2A_SetFinalSpare0( GL_ZERO );
	glEnable( GL_REGISTER_COMBINERS_NV );
	NV2A_DrawQuad( 4, offsets );
}

/*
================
NV2A_BuildVignette

A grid over the screen whose vertex colours darken towards the corners: the
copy of the scene to the window is drawn with it.
================
*/
static void NV2A_BuildVignette( float strength ) {
	int		x, y, i;
	byte	shade;

	nv2a.vignetteStrength = strength;
	for ( y = 0; y < VIGNETTE_POINTS; y++ ) {
		for ( x = 0; x < VIGNETTE_POINTS; x++ ) {
			float	u = (float)x / VIGNETTE_CELLS;
			float	v = (float)y / VIGNETTE_CELLS;
			float	dx = ( u - 0.5f ) * 2.0f;
			float	dy = ( v - 0.5f ) * 2.0f;
			// 0 inside 0.55 of the way to the edge's middle, 1 at the corners
			float	distance = ( sqrt( dx * dx + dy * dy ) - 0.55f ) / ( 1.41421f - 0.55f );
			float	dark;

			distance = Com_Clamp( 0.0f, 1.0f, distance );
			dark = distance * distance * ( 3.0f - 2.0f * distance );
			shade = (byte)( 255.0f * ( 1.0f - strength * dark ) );
			i = y * VIGNETTE_POINTS + x;
			nv2a.vignettePoints[i][0] = u;
			nv2a.vignettePoints[i][1] = v;
			nv2a.vignetteColors[i][0] = nv2a.vignetteColors[i][1] = nv2a.vignetteColors[i][2] = shade;
			nv2a.vignetteColors[i][3] = shade;	// (the window scene's present blends by it: NV2A_PresentOverWindow)
		}
	}
	nv2a.numVignetteIndexes = 0;
	for ( y = 0; y < VIGNETTE_CELLS; y++ ) {
		for ( x = 0; x < VIGNETTE_CELLS; x++ ) {
			int	a = y * VIGNETTE_POINTS + x;
			int	b = a + 1;
			int	c = a + VIGNETTE_POINTS;
			int	d = c + 1;

			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = a;
			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = b;
			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = c;
			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = c;
			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = b;
			nv2a.vignetteIndexes[nv2a.numVignetteIndexes++] = d;
		}
	}
}

/*
================
NV2A_FinishScene

Called when the 3D views of a frame are drawn and before anything flat goes over
them: gathers the scene's bright parts and blurs them. The copy to the window
adds them and the vignette, in its one pass over the screen.
================
*/
void NV2A_FinishScene( void ) {
	static const float	acrossTaps[4] = { -3.0f, -1.0f, 1.0f, 3.0f };	// quarter to eighth size: between two texels
	static const float	downTaps[4] = { -2.5f, -0.5f, 0.5f, 2.5f };

	if ( !nv2a.postActive || !nv2a.sceneNeedsPost ) {
		return;
	}
	nv2a.sceneNeedsPost = qfalse;
	nv2a.worldDrawn = qtrue;
	if ( !r_bloom->integer ) {
		NV2A_Pass( "hud" );
		return;
	}
	if ( tess.numIndexes ) {
		RB_EndSurface();
	}

	NV2A_Pass( "bloom" );
	NV2A_BeginFlat();
	NV2A_BrightPass();
	NV2A_BlurPass( &nv2a.bright, &nv2a.across, acrossTaps, 1.0f, 0.0f );
	NV2A_BlurPass( &nv2a.across, &nv2a.blurred, downTaps, 0.0f, 1.0f );
	NV2A_DrawInto( &nv2a.scene );
	NV2A_EndFlat();
	nv2a.bloomReady = qtrue;
	NV2A_Pass( "hud" );
}

/*
================
NV2A_BeginView

Called before a 3D view is drawn. A world view is one the bloom is worked out
for; a view without the world (a model in the HUD or a menu) goes over a
finished scene.
================
*/
void NV2A_BeginView( qboolean world ) {
	if ( !nv2a.postActive ) {
		NV2A_Pass( world ? "world" : "hud" );
		return;
	}
	if ( world ) {
		nv2a.sceneNeedsPost = qtrue;
		NV2A_Pass( "world" );
	} else {
		NV2A_FinishScene();
	}
}

/*
================
NV2A_PresentOverWindow

With the scene drawn in the window's back buffer: the bloom added and the
vignette made in one blended pass over it,

  window = window x vignette + bloom x vignette    (blendFunc GL_ONE GL_SRC_ALPHA)

the vignette in the grid's vertex colours and alphas. (The scene target's copy
clamps scene + bloom before the vignette; here the sum is clamped after it,
which differs only where the two already pass white.)
================
*/
static void NV2A_PresentOverWindow( qboolean bloom, qboolean vignette ) {
	GLuint	textures[2];
	int		unit, units = bloom ? 2 : 0;

	if ( !bloom && !vignette ) {
		return;
	}
	NV2A_Pass( "present" );
	NV2A_BeginFlat();
	NV2A_DrawInto( NULL );
	GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_SRC_ALPHA | GLS_DEPTHTEST_DISABLE );
	textures[0] = nv2a.blurred.texture;
	textures[1] = nv2a.bright.texture;
	NV2A_BindUnits( units, textures );
	if ( bloom ) {
		GLfloat	wide[4], core[4];
		int		i;

		for ( i = 0; i < 4; i++ ) {
			wide[i] = Com_Clamp( 0.0f, 1.0f, r_bloomIntensity->value * 0.25f );
			core[i] = Com_Clamp( 0.0f, 1.0f, r_bloomCore->value * 0.25f );
		}
		glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, wide );
		glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, core );
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 1 );
		// 0: spare 0 = 4 x ( wide x constant 0 + tight x constant 1 )
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerOutputNV( GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_FOUR_NV, GL_NONE,
			GL_FALSE, GL_FALSE, GL_FALSE );
		glCombinerOutputNV( GL_COMBINER0_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE,
			GL_FALSE, GL_FALSE, GL_FALSE );
	} else {
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 1 );
		NV2A_SetSum( GL_COMBINER0_NV, GL_ZERO, GL_ZERO, GL_SPARE0_NV, GL_NONE );
	}
	// final: spare 0 x the vertex colour, the alpha the vertex alpha
	glFinalCombinerInputNV( GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_E_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_F_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_G_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
	glEnable( GL_REGISTER_COMBINERS_NV );

	qglVertexPointer( 2, GL_FLOAT, 0, nv2a.vignettePoints );
	for ( unit = 0; unit < units; unit++ ) {
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
		qglTexCoordPointer( 2, GL_FLOAT, 0, nv2a.vignettePoints );
	}
	if ( vignette ) {
		qglEnableClientState( GL_COLOR_ARRAY );
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, nv2a.vignetteColors );
	}
	glDrawRangeElements( GL_TRIANGLES, 0, VIGNETTE_POINTS * VIGNETTE_POINTS - 1, nv2a.numVignetteIndexes, GL_INDEX_TYPE,
		nv2a.vignetteIndexes );
	qglDisableClientState( GL_COLOR_ARRAY );
	for ( unit = units - 1; unit >= 0; unit-- ) {
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	}
	NV2A_EndFlat();
}

/*
================
NV2A_Present

Copies the scene to the window's back buffer and leaves the scene bound for the
next frame. Called before the swap, and before the back buffer is read for a
screenshot. The one pass over the screen does everything that is left:

  window = ( scene + bloom ) x vignette, doubled once for each overbright bit

with the wide and the tight bloom on units 1 and 2 and the vignette in the
grid's vertex colours. A blended pass each for the bloom and the vignette cost
about 3 ms at 720p on a console.
================
*/
void NV2A_Present( void ) {
	GLuint		textures[3];
	GLenum		scale;
	qboolean	bloom, vignette;
	int			unit, units;

	if ( !nv2a.postActive ) {
		return;
	}
	NV2A_FinishScene();
	if ( tess.numIndexes ) {
		RB_EndSurface();
	}
	scale = tr.overbrightBits >= 2 ? GL_SCALE_BY_FOUR_NV : ( tr.overbrightBits == 1 ? GL_SCALE_BY_TWO_NV : GL_NONE );
	bloom = nv2a.bloomReady;
	vignette = nv2a.worldDrawn && r_vignette->value > 0.0f;
	nv2a.bloomReady = qfalse;
	nv2a.worldDrawn = qfalse;
	if ( Com_Clamp( 0.0f, 1.0f, r_vignette->value ) != nv2a.vignetteStrength ) {
		NV2A_BuildVignette( Com_Clamp( 0.0f, 1.0f, r_vignette->value ) );
	}

	if ( nv2a.windowScene ) {
		NV2A_PresentOverWindow( bloom, vignette );
		return;
	}

	NV2A_Pass( "present" );
	NV2A_BeginFlat();
	NV2A_DrawInto( NULL );
	textures[0] = nv2a.scene.texture;
	textures[1] = nv2a.blurred.texture;
	textures[2] = nv2a.bright.texture;
	units = bloom ? 3 : 1;
	NV2A_BindUnits( units, textures );

	if ( bloom ) {
		GLfloat	wide[4], core[4];
		int		i;

		// the constants hold 0 to 1; the stage's output is scaled by 4 back up
		for ( i = 0; i < 4; i++ ) {
			wide[i] = Com_Clamp( 0.0f, 1.0f, r_bloomIntensity->value * 0.25f );
			core[i] = Com_Clamp( 0.0f, 1.0f, r_bloomCore->value * 0.25f );
		}
		glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, wide );
		glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, core );
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 2 );
		// 0: spare 1 = 4 x ( wide x constant 0 + tight x constant 1 )
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glCombinerOutputNV( GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_SCALE_BY_FOUR_NV, GL_NONE,
			GL_FALSE, GL_FALSE, GL_FALSE );
		glCombinerOutputNV( GL_COMBINER0_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE,
			GL_FALSE, GL_FALSE, GL_FALSE );
		// 1: spare 0 = scene + spare 1
		NV2A_SetSum( GL_COMBINER1_NV, GL_TEXTURE0_ARB, GL_SPARE1_NV, GL_SPARE0_NV, scale );
	} else {
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 1 );
		NV2A_SetSum( GL_COMBINER0_NV, GL_TEXTURE0_ARB, GL_ZERO, GL_SPARE0_NV, scale );
	}
	// final: spare 0 x the vertex colour
	glFinalCombinerInputNV( GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_E_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_F_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
	glFinalCombinerInputNV( GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA );
	glEnable( GL_REGISTER_COMBINERS_NV );

	// the grid: its points are the texture coordinates of every unit too
	qglVertexPointer( 2, GL_FLOAT, 0, nv2a.vignettePoints );
	for ( unit = 0; unit < units; unit++ ) {
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
		qglTexCoordPointer( 2, GL_FLOAT, 0, nv2a.vignettePoints );
	}
	if ( vignette ) {
		qglEnableClientState( GL_COLOR_ARRAY );
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, nv2a.vignetteColors );
	}
	glDrawRangeElements( GL_TRIANGLES, 0, VIGNETTE_POINTS * VIGNETTE_POINTS - 1, nv2a.numVignetteIndexes, GL_INDEX_TYPE,
		nv2a.vignetteIndexes );
	qglDisableClientState( GL_COLOR_ARRAY );
	for ( unit = units - 1; unit >= 0; unit-- ) {
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	}
	NV2A_EndFlat();
}

// After the swap (or the screenshot): the next draws go into the scene again.
void NV2A_BindScene( void ) {
	if ( nv2a.postActive ) {
		glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, nv2a.scene.framebuffer );
	}
}

// Around the swap: the statistics' frame ends before it (the wait for the vertical blank is not the frame's cost)
// and the next begins after it.
void NV2A_EndFrame( void ) {
	NV2A_ReportDraws();
	if ( nv2a.statistics ) {
		xodk_gl_end_frame( nv2a.statistics );
	}
}

void NV2A_BeginFrame( void ) {
	if ( nv2a.statistics ) {
		xodk_gl_begin_frame( nv2a.statistics );
		xodk_gl_begin_pass( nv2a.statistics, "hud" );
	}
}

qboolean NV2A_PostActive( void ) {
	return nv2a.postActive;
}

// The scene target's colour depth (0 without one). A 16-bit scene has no room for overbright light kept at half range.
int NV2A_SceneBits( void ) {
	return nv2a.postActive ? nv2a.sceneBits : 0;
}

/*
=============================================================

MODEL LIGHTING

=============================================================
*/

// program.env: 0 the light's direction, 1 the ambient light, 2 the directed light, 3 the eye (all in the model's own
// space), 4 the specular colour with its power in w, 5 the rim light's colour; 6 and 8 two dynamic lights' places
// with 1 / radius squared in w, 7 and 9 their colours (black when there is none).
static const char *modelProgramText =
	"!!ARBvp1.0\n"
	"PARAM mvp[4] = { state.matrix.mvp };\n"
	"PARAM lightDirection = program.env[0];\n"
	"PARAM ambient = program.env[1];\n"
	"PARAM directed = program.env[2];\n"
	"PARAM eyePosition = program.env[3];\n"
	"PARAM specular = program.env[4];\n"
	"PARAM rim = program.env[5];\n"
	"PARAM lightPlace[2] = { program.env[6], program.env[8] };\n"
	"PARAM lightColour[2] = { program.env[7], program.env[9] };\n"
	"TEMP toLight, amounts;\n"
	"PARAM constants = { 0.0, 1.0, 0.5, 2.0 };\n"
	"TEMP toEye, halfVector, dots, lit, scalars, colour;\n"
	"DP4 result.position.x, mvp[0], vertex.position;\n"
	"DP4 result.position.y, mvp[1], vertex.position;\n"
	"DP4 result.position.z, mvp[2], vertex.position;\n"
	"DP4 result.position.w, mvp[3], vertex.position;\n"
	"MOV result.texcoord[0], vertex.texcoord[0];\n"
	// the direction to the eye and the half vector, normalized
	"SUB toEye, eyePosition, vertex.position;\n"
	"DP3 scalars.x, toEye, toEye;\n"
	"RSQ scalars.x, scalars.x;\n"
	"MUL toEye.xyz, toEye, scalars.x;\n"
	"ADD halfVector, toEye, lightDirection;\n"
	"DP3 scalars.y, halfVector, halfVector;\n"
	"RSQ scalars.y, scalars.y;\n"
	"MUL halfVector.xyz, halfVector, scalars.y;\n"
	// N.L, N.H and the power for LIT, which gives the diffuse amount in y and the specular in z
	"DP3 dots.x, vertex.normal, lightDirection;\n"
	"DP3 dots.y, vertex.normal, halfVector;\n"
	"MOV dots.w, specular.w;\n"
	"LIT lit, dots;\n"
	"MAD colour.xyz, lit.y, directed, ambient;\n"
	// each dynamic light: its colour x N.L x ( 1 - ( distance / radius )^2 ), added to the model's light
	"SUB toLight, lightPlace[0], vertex.position;\n"
	"DP3 amounts.x, toLight, toLight;\n"
	"RSQ amounts.y, amounts.x;\n"
	"MUL toLight.xyz, toLight, amounts.y;\n"
	"DP3 amounts.z, vertex.normal, toLight;\n"
	"MAX amounts.z, amounts.z, constants.x;\n"
	"MAD amounts.w, -amounts.x, lightPlace[0].w, constants.y;\n"
	"MAX amounts.w, amounts.w, constants.x;\n"
	"MUL amounts.z, amounts.z, amounts.w;\n"
	"MAD colour.xyz, amounts.z, lightColour[0], colour;\n"
	"SUB toLight, lightPlace[1], vertex.position;\n"
	"DP3 amounts.x, toLight, toLight;\n"
	"RSQ amounts.y, amounts.x;\n"
	"MUL toLight.xyz, toLight, amounts.y;\n"
	"DP3 amounts.z, vertex.normal, toLight;\n"
	"MAX amounts.z, amounts.z, constants.x;\n"
	"MAD amounts.w, -amounts.x, lightPlace[1].w, constants.y;\n"
	"MAX amounts.w, amounts.w, constants.x;\n"
	"MUL amounts.z, amounts.z, amounts.w;\n"
	"MAD colour.xyz, amounts.z, lightColour[1], colour;\n"
	"MOV colour.w, constants.y;\n"
	"MOV result.color.primary, colour;\n"
	// the rim: ( 1 - N.E ) squared twice, in the light the model stands in
	"DP3 scalars.z, vertex.normal, toEye;\n"
	"MAX scalars.z, scalars.z, constants.x;\n"
	"SUB scalars.z, constants.y, scalars.z;\n"
	"MUL scalars.z, scalars.z, scalars.z;\n"
	"MUL scalars.z, scalars.z, scalars.z;\n"
	"MUL colour.xyz, colour, scalars.z;\n"
	"MUL colour.xyz, colour, rim;\n"
	"MAD result.color.secondary.xyz, lit.z, specular, colour;\n"
	"END\n";

// A model's highlight stage (rgbGen lightingDiffuse with alphaGen lightingSpecular), as the renderer works it out on
// the CPU for every vertex: the diffuse light in the colour, and in the alpha the reflection of a fixed light about
// the normal against the direction to the eye, to the fourth power. program.env 0 to 3 as the model lighting
// program's; 10 the fixed light's place. The second text's ending makes environment map coordinates instead of
// passing the vertex's own on.
#define MODEL_SPECULAR_PROGRAM_START \
	"!!ARBvp1.0\n" \
	"PARAM mvp[4] = { state.matrix.mvp };\n" \
	"PARAM lightDirection = program.env[0];\n" \
	"PARAM ambient = program.env[1];\n" \
	"PARAM directed = program.env[2];\n" \
	"PARAM eyePosition = program.env[3];\n" \
	"PARAM specularOrigin = program.env[10];\n" \
	"PARAM constants = { 0.0, 1.0, 0.5, 2.0 };\n" \
	"TEMP toEye, toLight, reflected, scalars, colour;\n" \
	"DP4 result.position.x, mvp[0], vertex.position;\n" \
	"DP4 result.position.y, mvp[1], vertex.position;\n" \
	"DP4 result.position.z, mvp[2], vertex.position;\n" \
	"DP4 result.position.w, mvp[3], vertex.position;\n" \
	"DP3 scalars.x, vertex.normal, lightDirection;\n" \
	"MAX scalars.x, scalars.x, constants.x;\n" \
	"MAD colour.xyz, scalars.x, directed, ambient;\n" \
	"SUB toLight, specularOrigin, vertex.position;\n" \
	"DP3 scalars.y, toLight, toLight;\n" \
	"RSQ scalars.y, scalars.y;\n" \
	"MUL toLight.xyz, toLight, scalars.y;\n" \
	"DP3 scalars.z, vertex.normal, toLight;\n" \
	"MUL scalars.z, scalars.z, constants.w;\n" \
	"MAD reflected.xyz, vertex.normal, scalars.z, -toLight;\n" \
	"SUB toEye, eyePosition, vertex.position;\n" \
	"DP3 scalars.y, toEye, toEye;\n" \
	"RSQ scalars.y, scalars.y;\n" \
	"MUL toEye.xyz, toEye, scalars.y;\n" \
	"DP3 scalars.w, reflected, toEye;\n" \
	"MAX scalars.w, scalars.w, constants.x;\n" \
	"MUL scalars.w, scalars.w, scalars.w;\n" \
	"MUL scalars.w, scalars.w, scalars.w;\n" \
	"MIN colour.w, scalars.w, constants.y;\n" \
	"MOV result.color.primary, colour;\n" \
	"MOV result.color.secondary.xyz, constants.x;\n"

static const char *modelSpecularProgramText =
	MODEL_SPECULAR_PROGRAM_START
	"MOV result.texcoord[0], vertex.texcoord[0];\n"
	"END\n";

static const char *modelSpecularEnvironmentProgramText =
	MODEL_SPECULAR_PROGRAM_START
	// tcGen environment: the direction to the eye reflected about the normal, its y and z as s and t
	"DP3 scalars.x, vertex.normal, toEye;\n"
	"MUL scalars.x, scalars.x, constants.w;\n"
	"MAD reflected.xyz, vertex.normal, scalars.x, -toEye;\n"
	"MAD result.texcoord[0].x, reflected.y, constants.z, constants.z;\n"
	"MAD result.texcoord[0].y, -reflected.z, constants.z, constants.z;\n"
	"MOV result.texcoord[0].zw, constants.xxxy;\n"
	"END\n";

// What turns the model lighting program into the one that draws both stages: the highlight's alpha in the primary
// colour's (the renderer's own formula, as in MODEL_SPECULAR_PROGRAM_START), and the highlight texture's coordinates.
static const char *modelBothAlphaText =
	"SUB toLight, specularOrigin, vertex.position;\n"
	"DP3 amounts.x, toLight, toLight;\n"
	"RSQ amounts.x, amounts.x;\n"
	"MUL toLight.xyz, toLight, amounts.x;\n"
	"DP3 amounts.y, vertex.normal, toLight;\n"
	"MUL amounts.y, amounts.y, constants.w;\n"
	"MAD halfVector.xyz, vertex.normal, amounts.y, -toLight;\n"
	"DP3 amounts.z, halfVector, toEye;\n"
	"MAX amounts.z, amounts.z, constants.x;\n"
	"MUL amounts.z, amounts.z, amounts.z;\n"
	"MUL amounts.z, amounts.z, amounts.z;\n"
	"MIN colour.w, amounts.z, constants.y;\n";

static const char *modelBothOwnCoordinatesText =
	"MOV result.texcoord[1], vertex.texcoord[0];\n"
	"END\n";

static const char *modelBothEnvironmentText =
	"DP3 amounts.x, vertex.normal, toEye;\n"
	"MUL amounts.x, amounts.x, constants.w;\n"
	"MAD halfVector.xyz, vertex.normal, amounts.x, -toEye;\n"
	"MAD result.texcoord[1].x, halfVector.y, constants.z, constants.z;\n"
	"MAD result.texcoord[1].y, -halfVector.z, constants.z, constants.z;\n"
	"MOV result.texcoord[1].zw, constants.xxxy;\n"
	"END\n";

static qboolean NV2A_LoadProgram( GLuint *program, const char *text, const char *name );

// Replaces the first from in text (of size bytes) by to.
static void NV2A_ReplaceText( char *text, int size, const char *from, const char *to ) {
	static char	rest[4096];
	char		*at = strstr( text, from );

	if ( !at ) {
		return;
	}
	Q_strncpyz( rest, at + strlen( from ), sizeof( rest ) );
	*at = '\0';
	Q_strcat( text, size, to );
	Q_strcat( text, size, rest );
}

static void NV2A_LoadModelBothPrograms( void ) {
	static char	text[4096];
	int			variant;

	for ( variant = 0; variant < 2; variant++ ) {
		Q_strncpyz( text, modelProgramText, sizeof( text ) );
		NV2A_ReplaceText( text, sizeof( text ), "PARAM rim = program.env[5];\n",
			"PARAM rim = program.env[5];\nPARAM specularOrigin = program.env[10];\n" );
		NV2A_ReplaceText( text, sizeof( text ), "MOV colour.w, constants.y;\n", modelBothAlphaText );
		NV2A_ReplaceText( text, sizeof( text ), "END\n", variant ? modelBothEnvironmentText : modelBothOwnCoordinatesText );
		NV2A_LoadProgram( &nv2a.modelBothProgram[variant], text, variant ? "model, both stages, environment" : "model, both stages" );
	}
}

// What turns the model lighting program into the one for a model's stages in one pass: units 1 to 3 take the vertex's
// own coordinates and an environment map's (tcGen environment), each scaled by program.env 16 to 18 (s and t scales of
// the own, then of the environment's), so a unit takes either, scaled as tcMod scale would.
static const char *modelFusedCoordinatesText =
	"DP3 amounts.x, vertex.normal, toEye;\n"
	"MUL amounts.x, amounts.x, constants.w;\n"
	"MAD halfVector.xyz, vertex.normal, amounts.x, -toEye;\n"
	"MAD environment.x, halfVector.y, constants.z, constants.z;\n"
	"MAD environment.y, -halfVector.z, constants.z, constants.z;\n"
	"MUL own.xy, vertex.texcoord[0], unitCoords[0];\n"
	"MAD result.texcoord[1].xy, environment, unitCoords[0].zwzw, own;\n"
	"MOV result.texcoord[1].zw, constants.xxxy;\n"
	"MUL own.xy, vertex.texcoord[0], unitCoords[1];\n"
	"MAD result.texcoord[2].xy, environment, unitCoords[1].zwzw, own;\n"
	"MOV result.texcoord[2].zw, constants.xxxy;\n"
	"MUL own.xy, vertex.texcoord[0], unitCoords[2];\n"
	"MAD result.texcoord[3].xy, environment, unitCoords[2].zwzw, own;\n"
	"MOV result.texcoord[3].zw, constants.xxxy;\n"
	"END\n";

static void NV2A_LoadModelFusedProgram( void ) {
	static char	text[4096];

	Q_strncpyz( text, modelProgramText, sizeof( text ) );
	NV2A_ReplaceText( text, sizeof( text ), "PARAM rim = program.env[5];\n",
		"PARAM rim = program.env[5];\nPARAM specularOrigin = program.env[10];\n"
		"PARAM unitCoords[3] = { program.env[16..18] };\nTEMP environment, own;\n" );
	NV2A_ReplaceText( text, sizeof( text ), "MOV colour.w, constants.y;\n", modelBothAlphaText );
	NV2A_ReplaceText( text, sizeof( text ), "END\n", modelFusedCoordinatesText );
	NV2A_LoadProgram( &nv2a.modelFusedProgram, text, "model, stages in one pass" );
}

static qboolean NV2A_LoadProgram( GLuint *program, const char *text, const char *name ) {
	GLint	errorPosition;

	glGenProgramsARB( 1, program );
	glBindProgramARB( GL_VERTEX_PROGRAM_ARB, *program );
	glProgramStringARB( GL_VERTEX_PROGRAM_ARB, GL_PROGRAM_FORMAT_ASCII_ARB, strlen( text ), text );
	qglGetIntegerv( GL_PROGRAM_ERROR_POSITION_ARB, &errorPosition );
	if ( errorPosition != -1 ) {
		ri.Printf( PRINT_WARNING, "NV2A: the %s vertex program has an error at %d: %s\n", name, (int)errorPosition,
			(const char *)qglGetString( GL_PROGRAM_ERROR_STRING_ARB ) );
		glDeleteProgramsARB( 1, program );
		*program = 0;
		return qfalse;
	}
	return qtrue;
}

/*
================
NV2A_ModelState

What every model draw needs, set once and left on from one draw to the next
(NV2A_FlushBump takes it off before anything else is drawn): the vertex program
mode, the normals, and one combiner set-up that serves both the lit stage and
the highlight stage,

  colour = texture x ( primary + secondary ), alpha = texture's x primary's

so a model's two stages differ only in the program bound. The entity's light is
sent when the entity changes, its dynamic lights when they do.
================
*/
static qboolean	nv2a_modelOwnCombiners;	// the caller sets the combiners and units 1 to 3 itself (NV2A_BeginModelFused)

static void NV2A_ModelState( GLuint program, qboolean dynamicLights, GLuint secondTexture ) {
	static const vec3_t	specularOrigin = { -960, 1980, 96 };	// the renderer's own fixed light (RB_CalcSpecularAlpha)
	trRefEntity_t		*entity = backEnd.currentEntity;
	GLfloat				parameter[4];

	if ( nv2a_bumpOn ) {
		NV2A_FlushBump();
	}
	if ( !nv2a_modelOn ) {
		nv2a_modelOn = qtrue;
		nv2a.modelBound = 0;
		nv2a.modelEntity = NULL;
		glEnable( GL_VERTEX_PROGRAM_ARB );
		qglEnableClientState( GL_NORMAL_ARRAY );
		glNormalPointer( GL_FLOAT, 16, tess.normal );
		glEnable( GL_REGISTER_COMBINERS_NV );
	}
	// Two set-ups: one stage for a model's lit stage or its highlight stage drawn alone, three for both stages in
	// one pass, the highlight's texture on unit 1:
	//   colour = texture 0 x ( primary + secondary ) + texture 1 x primary x ( texture 1's alpha x primary's alpha )
	//   alpha = texture 0's
	if ( nv2a_modelOwnCombiners ) {
		if ( nv2a.modelUnit1 ) {
			nv2a.modelUnit1 = qfalse;	// (NV2A_BeginModelFused binds and turns on units 1 to 3 itself)
		}
	} else if ( secondTexture ) {
		qglActiveTextureARB( GL_TEXTURE1_ARB );
		if ( !nv2a.modelUnit1 ) {
			nv2a.modelUnit1 = qtrue;
			nv2a.modelSecond = 0;
			qglEnable( GL_TEXTURE_2D );
		}
		if ( nv2a.modelSecond != secondTexture ) {
			nv2a.modelSecond = secondTexture;
			glBindTexture( GL_TEXTURE_2D, secondTexture );
			glState.currenttextures[1] = 0;	// (the renderer binds its own again when it next needs the unit)
		}
		qglActiveTextureARB( GL_TEXTURE0_ARB );
		if ( nv2a.combiners != COMBINERS_MODEL_BOTH ) {
			const nv2aInput_t	skin = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
			const nv2aInput_t	skinAlpha = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
			const nv2aInput_t	shine = { GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
			const nv2aInput_t	shineAlpha = { GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
			const nv2aInput_t	light = { GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
			const nv2aInput_t	highlightAlpha = { GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
			const nv2aInput_t	rimAndSpecular = { GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
			const nv2aInput_t	oneAlpha = { GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA };
			const nv2aInput_t	spare1 = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };

			nv2a.combiners = COMBINERS_MODEL_BOTH;
			glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 3 );
			NV2A_SetStage( 0, GL_RGB, skin, light, skin, rimAndSpecular, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, qfalse );
			NV2A_SetStage( 0, GL_ALPHA, skinAlpha, oneAlpha, ZERO_ALPHA, ZERO_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
			NV2A_SetStage( 1, GL_RGB, shine, light, ZERO_RGB, ZERO_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
			NV2A_SetStage( 1, GL_ALPHA, shineAlpha, highlightAlpha, ZERO_ALPHA, ZERO_ALPHA, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qfalse );
			NV2A_SetStage( 2, GL_RGB, SPARE0_RGB, ONE_RGB, spare1, SPARE1_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, qfalse );
			NV2A_SetUnusedPortion( 2, GL_ALPHA );
			NV2A_SetFinalSpare0( GL_SPARE0_NV );
		}
	} else {
		if ( nv2a.modelUnit1 ) {
			nv2a.modelUnit1 = qfalse;
			qglActiveTextureARB( GL_TEXTURE1_ARB );
			qglDisable( GL_TEXTURE_2D );
			qglActiveTextureARB( GL_TEXTURE0_ARB );
		}
		if ( nv2a.combiners != COMBINERS_MODEL ) {
			nv2a.combiners = COMBINERS_MODEL;
			glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 1 );
			glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
			glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
			glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
			glCombinerInputNV( GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
			glCombinerOutputNV( GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE,
				GL_FALSE, GL_FALSE, GL_FALSE );
			glCombinerInputNV( GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
			glCombinerInputNV( GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
			glCombinerInputNV( GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
			glCombinerInputNV( GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
			glCombinerOutputNV( GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE,
				GL_FALSE, GL_FALSE, GL_FALSE );
			NV2A_SetFinalSpare0( GL_SPARE0_NV );
		}
	}
	if ( nv2a.modelBound != program ) {
		nv2a.modelBound = program;
		glBindProgramARB( GL_VERTEX_PROGRAM_ARB, program );
	}
	if ( nv2a.modelEntity != entity ) {
		nv2a.modelEntity = entity;
		nv2a.modelDlightBits = -1;
		VectorCopy( entity->lightDir, parameter );
		parameter[3] = 0.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 0, parameter );
		VectorScale( entity->ambientLight, 1.0f / 255.0f, parameter );
		parameter[3] = 1.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 1, parameter );
		VectorScale( entity->directedLight, 1.0f / 255.0f, parameter );
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 2, parameter );
		VectorCopy( backEnd.or.viewOrigin, parameter );
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 3, parameter );
		// the highlight takes the directed light's colour
		VectorScale( entity->directedLight, r_modelSpecular->value / 255.0f, parameter );
		parameter[3] = 24.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 4, parameter );
		parameter[0] = parameter[1] = parameter[2] = r_modelRimLight->value;
		parameter[3] = 0.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 5, parameter );
		VectorCopy( specularOrigin, parameter );
		parameter[3] = 1.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 10, parameter );
	}
	// The dynamic lights that reach the batch (the first two), lit by the program in the same draw: the renderer's
	// own way is a loop over the vertices on the CPU and one more blended draw a light.
	if ( dynamicLights && nv2a.modelDlightBits != tess.dlightBits ) {
		int	slot = 0, l;

		nv2a.modelDlightBits = tess.dlightBits;
		for ( l = 0; l < backEnd.refdef.num_dlights && slot < 2; l++ ) {
			const dlight_t	*dl = &backEnd.refdef.dlights[l];

			if ( !( tess.dlightBits & ( 1 << l ) ) || dl->radius <= 0.0f ) {
				continue;
			}
			VectorCopy( dl->transformed, parameter );
			parameter[3] = 1.0f / ( dl->radius * dl->radius );
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 6 + slot * 2, parameter );
			// (the scene keeps overbright light at a fraction, as the model's own light is)
			VectorScale( dl->color, tr.identityLight, parameter );
			parameter[3] = 0.0f;
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 7 + slot * 2, parameter );
			slot++;
		}
		for ( ; slot < 2; slot++ ) {
			VectorSet( parameter, 0.0f, 0.0f, 1.0e6f );
			parameter[3] = 0.0f;
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 6 + slot * 2, parameter );
			VectorClear( parameter );
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 7 + slot * 2, parameter );
		}
	}
	qglDisableClientState( GL_COLOR_ARRAY );
	nv2a_modelDraw = qtrue;
}

/*
================
NV2A_BeginModelLighting

Lights the batch in tess by the vertex program, from the current entity's
light, with a highlight, a rim and its dynamic lights: the stage's colours are
then not worked out on the CPU. Returns qfalse when the program is not there:
the caller lights on the CPU.
================
*/
qboolean NV2A_BeginModelLighting( void ) {
	if ( !nv2a.modelProgram || !backEnd.currentEntity || !r_modelSpecular || r_modelSpecular->value < 0.0f ) {
		return qfalse;
	}
	NV2A_ModelState( nv2a.modelProgram, qtrue, 0 );
	nv2a_modelLightsDrawn = qtrue;
	return qtrue;
}

/*
================
NV2A_BeginModelBoth

A model's lit stage and the highlight stage after it in one pass: the
highlight's texture on unit 1 (its own coordinates, or an environment map's
with environment), its alpha from the program in the primary colour's. One draw
and one copy of the vertices where there were two.
================
*/
qboolean NV2A_BeginModelBoth( image_t *highlight, qboolean environment ) {
	GLuint	program = nv2a.modelBothProgram[environment ? 1 : 0];

	if ( !program || !highlight || !backEnd.currentEntity || !r_modelSpecular || r_modelSpecular->value < 0.0f ||
		backEnd.viewParms.isPortal ) {
		return qfalse;
	}
	NV2A_ModelState( program, qtrue, highlight->texnum );
	nv2a_modelLightsDrawn = qtrue;
	return qtrue;
}

/*
================
NV2A_BeginModelFused

A model's stages in one pass (tr_shade.c RB_DrawModelFused): the lit stage's
texture on unit 0 lit by the program as NV2A_BeginModelLighting's, each later
stage's texture x its colour (white, a constant, or the model's light) blended
over it in the combiners as the framebuffer blended the stage's pass:

  detail          spare 0 = 2 x spare 0 x layer         gl_dst_color gl_src_color
  modulate add    spare 0 = spare 0 + spare 0 x layer   gl_dst_color gl_one (or gl_dst_alpha: no alpha kept)
  add             spare 0 = spare 0 + layer             gl_one gl_one
  filter          spare 0 = spare 0 x layer             gl_dst_color gl_zero
  highlight       spare 0 = spare 0 + layer x its alpha gl_src_alpha gl_one, alphaGen lightingSpecular
  blend           spare 0 = mix of spare 0 and layer by its alpha

The caller has bound units 1 to 3. The program's light leaves out dynamic lights
from the later stages, as the stages' own passes do: the caller takes only
models without any.
================
*/
qboolean NV2A_BeginModelFused( const nv2aModelPlan_t *plan ) {
	static const GLenum	colors[4] = { GL_ZERO, GL_CONSTANT_COLOR0_NV, GL_CONSTANT_COLOR1_NV, GL_PRIMARY_COLOR_NV };
	int					key[16], layer, unit;

	if ( !nv2a.modelFusedProgram || !backEnd.currentEntity || !r_modelSpecular || r_modelSpecular->value < 0.0f ||
		backEnd.viewParms.isPortal ) {
		return qfalse;
	}
	nv2a_modelOwnCombiners = qtrue;
	NV2A_ModelState( nv2a.modelFusedProgram, qtrue, 0 );
	nv2a_modelOwnCombiners = qfalse;
	nv2a_modelLightsDrawn = qtrue;

	for ( unit = 1; unit < 4; unit++ ) {
		if ( memcmp( nv2a.modelFusedCoords[unit], plan->unitCoords[unit], sizeof( plan->unitCoords[unit] ) ) ) {
			Com_Memcpy( nv2a.modelFusedCoords[unit], plan->unitCoords[unit], sizeof( plan->unitCoords[unit] ) );
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 15 + unit, plan->unitCoords[unit] );
		}
	}
	glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, plan->constants[0] );
	glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, plan->constants[1] );

	Com_Memset( key, 0, sizeof( key ) );
	key[0] = plan->numLayers;
	for ( layer = 0; layer < plan->numLayers; layer++ ) {
		key[1 + layer * 3] = plan->layerOp[layer];
		key[2 + layer * 3] = plan->layerUnit[layer];
		key[3 + layer * 3] = plan->layerColor[layer];
	}
	if ( nv2a.combiners != COMBINERS_MODEL_FUSED || memcmp( key, nv2a.modelFusedKey, sizeof( key ) ) ) {
		const nv2aInput_t	skin = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	skinAlpha = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
		const nv2aInput_t	light = { GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	rimAndSpecular = { GL_SECONDARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	oneAlpha = { GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA };
		const nv2aInput_t	spare1 = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		int					n = 0;

		nv2a.combiners = COMBINERS_MODEL_FUSED;
		Com_Memcpy( nv2a.modelFusedKey, key, sizeof( key ) );
		// 0: the lit stage, texture 0 x ( the light + the rim and highlight ); its alpha the texture's
		NV2A_SetStage( n, GL_RGB, skin, light, skin, rimAndSpecular, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, qfalse );
		NV2A_SetStage( n++, GL_ALPHA, skinAlpha, oneAlpha, ZERO_ALPHA, ZERO_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
			GL_NONE, qfalse );
		for ( layer = 0; layer < plan->numLayers; layer++ ) {
			const GLenum	textureSource = GL_TEXTURE0_ARB + plan->layerUnit[layer];
			nv2aInput_t		x = { textureSource, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
			nv2aInput_t		xAlpha = { textureSource, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
			nv2aInput_t		notXAlpha = { textureSource, GL_UNSIGNED_INVERT_NV, GL_ALPHA };

			// the layer x its colour into spare 1 (and its alpha x the colour's: the highlight's, or a constant's)
			if ( plan->layerColor[layer] != NV2A_FUSE_WHITE ) {
				const nv2aInput_t	color = { colors[plan->layerColor[layer]], GL_UNSIGNED_IDENTITY_NV, GL_RGB };
				const nv2aInput_t	colorAlpha = { colors[plan->layerColor[layer]], GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };

				NV2A_SetStage( n, GL_RGB, x, color, ZERO_RGB, ZERO_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE,
					qfalse );
				NV2A_SetStage( n++, GL_ALPHA, xAlpha, colorAlpha, ZERO_ALPHA, ZERO_ALPHA, GL_SPARE1_NV, GL_DISCARD_NV,
					GL_DISCARD_NV, GL_NONE, qfalse );
				x = spare1;
				xAlpha.source = notXAlpha.source = GL_SPARE1_NV;
			}
			switch ( plan->layerOp[layer] ) {
			case NV2A_MODEL_DETAIL:
				NV2A_SetStage( n, GL_RGB, SPARE0_RGB, x, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
					GL_SCALE_BY_TWO_NV, qfalse );
				break;
			case NV2A_MODEL_MODULATE_ADD:
				NV2A_SetStage( n, GL_RGB, SPARE0_RGB, ONE_RGB, SPARE0_RGB, x, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
					GL_NONE, qfalse );
				break;
			case NV2A_MODEL_ADD:
				NV2A_SetStage( n, GL_RGB, SPARE0_RGB, ONE_RGB, x, ONE_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
					GL_NONE, qfalse );
				break;
			case NV2A_MODEL_HIGHLIGHT:
				NV2A_SetStage( n, GL_RGB, SPARE0_RGB, ONE_RGB, x, xAlpha, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
					GL_NONE, qfalse );
				break;
			case NV2A_MODEL_BLEND:
				NV2A_SetStage( n, GL_RGB, x, xAlpha, SPARE0_RGB, notXAlpha, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
					GL_NONE, qfalse );
				break;
			default:	// NV2A_MODEL_FILTER
				NV2A_SetStage( n, GL_RGB, SPARE0_RGB, x, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
					GL_NONE, qfalse );
				break;
			}
			NV2A_SetUnusedPortion( n++, GL_ALPHA );
		}
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, n );
		NV2A_SetFinalSpare0( GL_SPARE0_NV );
	}
	return qtrue;
}

// After a model's stages in one pass: units 1 to 3 off again (the bump batches bind theirs anew).
void NV2A_EndModelFused( const nv2aModelPlan_t *plan ) {
	int	unit;

	for ( unit = 3; unit >= 1; unit-- ) {
		if ( plan->unitTexture[unit] ) {
			qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
			glBindTexture( GL_TEXTURE_2D, 0 );
			qglDisable( GL_TEXTURE_2D );
		}
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
	glState.currenttextures[1] = 0;
	nv2a.bumpNormalMap = nv2a.bumpDetail = 0;
	nv2a_modelDraw = qfalse;
}

/*
================
NV2A_BeginModelSpecular

A model's highlight stage (rgbGen lightingDiffuse, alphaGen lightingSpecular)
lit by a vertex program; with environment the program makes tcGen environment's
coordinates too. Nothing of the stage is then worked out on the CPU.
================
*/
qboolean NV2A_BeginModelSpecular( qboolean environment ) {
	GLuint	program = nv2a.modelSpecularProgram[environment ? 1 : 0];

	if ( !program || !backEnd.currentEntity || !r_modelSpecular || r_modelSpecular->value < 0.0f ) {
		return qfalse;
	}
	NV2A_ModelState( program, qfalse, 0 );
	return qtrue;
}

// After a model draw: what it set stays on for the next one (NV2A_FlushBump).
void NV2A_EndModelLighting( void ) {
	nv2a_modelDraw = qfalse;
}

/*
=============================================================

BUMP MAPPING

A lightmapped surface is lit per pixel through a normal map made from its
texture (R_BumpImageFor). The map's light grid gives each vertex the direction
its light comes from, kept in tangent space in the vertex's colour; the combiners
shade the relief with it without changing what the lightmap gives a flat texel,
and add a highlight from the half vector the vertex program works out. Dynamic
lights are drawn over it the same way, each with its own direction per pixel.

=============================================================
*/


// program.env[0]: the eye in the surface's own space; env[1]: the detail texture's scale. vertex.color: the light's direction in tangent space as
// 0.5 + 0.5 v, with 1 - its z in the alpha. vertex.attrib[6]: the tangent as 0.5 + 0.5 v, its handedness in w.
static const char *bumpProgramText =
	"!!ARBvp1.0\n"
	"PARAM mvp[4] = { state.matrix.mvp };\n"
	"PARAM eyePosition = program.env[0];\n"
	"PARAM detailScale = program.env[1];\n"
	"PARAM detailOffset = program.env[12];\n"
	"PARAM constants = { 2.0, -1.0, 0.5, 1.0 };\n"
	"ATTRIB tangentIn = vertex.attrib[6];\n"
	"TEMP tangent, bitangent, toEye, light, halfVector, scalars;\n"
	"DP4 result.position.x, mvp[0], vertex.position;\n"
	"DP4 result.position.y, mvp[1], vertex.position;\n"
	"DP4 result.position.z, mvp[2], vertex.position;\n"
	"DP4 result.position.w, mvp[3], vertex.position;\n"
	"MOV result.texcoord[0], vertex.texcoord[0];\n"
	"MOV result.texcoord[1], vertex.texcoord[1];\n"
	"MOV result.texcoord[2], vertex.texcoord[0];\n"
	"MAD result.texcoord[3], vertex.texcoord[0], detailScale, detailOffset;\n"
	"MOV result.color.primary, vertex.color;\n"
	"MAD tangent, tangentIn, constants.x, constants.y;\n"
	"XPD bitangent, vertex.normal, tangent;\n"
	"MUL bitangent.xyz, bitangent, tangent.w;\n"
	// the direction to the eye in tangent space, normalized, plus the light's: the half vector
	"SUB scalars, eyePosition, vertex.position;\n"
	"DP3 toEye.x, tangent, scalars;\n"
	"DP3 toEye.y, bitangent, scalars;\n"
	"DP3 toEye.z, vertex.normal, scalars;\n"
	"DP3 scalars.x, toEye, toEye;\n"
	"RSQ scalars.x, scalars.x;\n"
	"MAD light, vertex.color, constants.x, constants.y;\n"
	"MAD halfVector.xyz, toEye, scalars.x, light;\n"
	"DP3 scalars.y, halfVector, halfVector;\n"
	"RSQ scalars.y, scalars.y;\n"
	"MUL halfVector.xyz, halfVector, scalars.y;\n"
	"MAD result.color.secondary.xyz, halfVector, constants.z, constants.z;\n"
	"END\n";

// program.env[0]: the light's place in the surface's own space, 1 / its radius in w; env[1]: the eye.
static const char *dlightProgramText =
	"!!ARBvp1.0\n"
	"PARAM mvp[4] = { state.matrix.mvp };\n"
	"PARAM lightPosition = program.env[0];\n"
	"PARAM eyePosition = program.env[1];\n"
	"PARAM constants = { 2.0, -1.0, 0.5, 1.0 };\n"
	"ATTRIB tangentIn = vertex.attrib[6];\n"
	"TEMP tangent, bitangent, toLight, light, toEye, halfVector, scalars;\n"
	"DP4 result.position.x, mvp[0], vertex.position;\n"
	"DP4 result.position.y, mvp[1], vertex.position;\n"
	"DP4 result.position.z, mvp[2], vertex.position;\n"
	"DP4 result.position.w, mvp[3], vertex.position;\n"
	"MOV result.texcoord[0], vertex.texcoord[0];\n"
	"MAD tangent, tangentIn, constants.x, constants.y;\n"
	"XPD bitangent, vertex.normal, tangent;\n"
	"MUL bitangent.xyz, bitangent, tangent.w;\n"
	// the vector to the light in tangent space, in radii: unnormalized it is exact across a face, so the
	// normalization cube map and the falloff ( 1 - its length squared ) are right at every pixel
	"SUB toLight, lightPosition, vertex.position;\n"
	"DP3 light.x, tangent, toLight;\n"
	"DP3 light.y, bitangent, toLight;\n"
	"DP3 light.z, vertex.normal, toLight;\n"
	"MUL light.xyz, light, lightPosition.w;\n"
	"MOV result.texcoord[1].xyz, light;\n"
	"MOV result.texcoord[1].w, constants.w;\n"
	"MAD result.color.primary.xyz, light, constants.z, constants.z;\n"
	"MOV result.color.primary.w, constants.w;\n"
	"DP3 scalars.x, light, light;\n"
	"RSQ scalars.x, scalars.x;\n"
	"MUL light.xyz, light, scalars.x;\n"
	"SUB scalars, eyePosition, vertex.position;\n"
	"DP3 toEye.x, tangent, scalars;\n"
	"DP3 toEye.y, bitangent, scalars;\n"
	"DP3 toEye.z, vertex.normal, scalars;\n"
	"DP3 scalars.y, toEye, toEye;\n"
	"RSQ scalars.y, scalars.y;\n"
	"MAD halfVector.xyz, toEye, scalars.y, light;\n"
	"DP3 scalars.z, halfVector, halfVector;\n"
	"RSQ scalars.z, scalars.z;\n"
	"MUL halfVector.xyz, halfVector, scalars.z;\n"
	"MAD result.color.secondary.xyz, halfVector, constants.z, constants.z;\n"
	"END\n";

// -1 to 1 as 0 to 255 with 0 at 128: the combiners' expand mapping subtracts 128/255, not a half
static byte NV2A_EncodeSigned( float value ) {
	return (byte)( ( Com_Clamp( -1.0f, 1.0f, value ) * 0.5f + 0.5f ) * 255.0f + 0.5f );
}

// Each texel its own direction: a lookup with any vector gives it normalized.
static void NV2A_MakeNormalizationCube( void ) {
	enum { SIZE = 32 };
	static byte	image[SIZE * SIZE * 4];
	int			face, x, y;

	glGenTextures( 1, &nv2a.normalizationCube );
	glBindTexture( GL_TEXTURE_CUBE_MAP, nv2a.normalizationCube );
	glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	for ( face = 0; face < 6; face++ ) {
		for ( y = 0; y < SIZE; y++ ) {
			for ( x = 0; x < SIZE; x++ ) {
				float	s = 2.0f * ( x + 0.5f ) / SIZE - 1.0f;
				float	t = 2.0f * ( y + 0.5f ) / SIZE - 1.0f;
				vec3_t	direction;
				byte	*texel = &image[( y * SIZE + x ) * 4];

				// the GL's cube map faces: +X, -X, +Y, -Y, +Z, -Z
				switch ( face ) {
				case 0: VectorSet( direction, 1.0f, -t, -s ); break;
				case 1: VectorSet( direction, -1.0f, -t, s ); break;
				case 2: VectorSet( direction, s, 1.0f, t ); break;
				case 3: VectorSet( direction, s, -1.0f, -t ); break;
				case 4: VectorSet( direction, s, -t, 1.0f ); break;
				default: VectorSet( direction, -s, -t, -1.0f ); break;
				}
				VectorNormalize( direction );
				texel[0] = NV2A_EncodeSigned( direction[0] );
				texel[1] = NV2A_EncodeSigned( direction[1] );
				texel[2] = NV2A_EncodeSigned( direction[2] );
				texel[3] = 255;
			}
		}
		glTexImage2D( GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA8, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, image );
	}
	glBindTexture( GL_TEXTURE_CUBE_MAP, 0 );
}

// A vertex of the world's vertex buffer: all the bump passes read, in the sizes the NV2A reads in place.
typedef struct {
	float	xyz[3];
	float	normal[3];
	float	st[2];
	float	lightmap[2];
	byte	light[4];		// the light's direction in tangent space, 1 - its z in the alpha
	byte	tangent[4];
} nv2aWorldVertex_t;

// The NV2A's indices are 16 bits: what does not fit the buffer is drawn from copied vertices as before.
#define MAX_WORLD_BUFFER_VERTICES	65535

/*
================
NV2A_BatchIsStatic

Whether a batch of this shader is drawn from the world's vertex buffer: the
shader draws nothing but its per-pixel pass (with its detail texture in it),
so nothing needs the vertices on the CPU.
================
*/
qboolean NV2A_BatchIsStatic( const shader_t *shader, int fogNum ) {
	if ( !nv2a.worldBuffer || !shader->bumpImage || !r_bump->integer || !nv2a.bumpProgram || fogNum ||
		backEnd.viewParms.isPortal || r_lightmap->integer || r_showtris->integer || r_shownormals->integer ) {
		return qfalse;
	}
	return shader->numUnfoggedPasses == 1 || ( shader->numUnfoggedPasses == 2 && shader->bumpDetailImage );
}

// Points the arrays of a bump pass at the batch's vertices: the world's buffer, or the copies in tess.
static void NV2A_SetBumpArrays( qboolean lightmapAndLight ) {
	if ( tess.staticVerts ) {
		const nv2aWorldVertex_t	*base = NULL;
		const GLsizei			stride = sizeof( nv2aWorldVertex_t );

		glBindBufferARB( GL_ARRAY_BUFFER_ARB, nv2a.worldBuffer );
		qglVertexPointer( 3, GL_FLOAT, stride, base->xyz );
		glNormalPointer( GL_FLOAT, stride, base->normal );
		glVertexAttribPointerARB( 6, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, base->tangent );
		qglClientActiveTextureARB( GL_TEXTURE0_ARB );
		qglTexCoordPointer( 2, GL_FLOAT, stride, base->st );
		if ( lightmapAndLight ) {
			qglClientActiveTextureARB( GL_TEXTURE1_ARB );
			qglTexCoordPointer( 2, GL_FLOAT, stride, base->lightmap );
			qglColorPointer( 4, GL_UNSIGNED_BYTE, stride, base->light );
		}
		qglClientActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
		glBindBufferARB( GL_ARRAY_BUFFER_ARB, 0 );
		return;
	}
	glNormalPointer( GL_FLOAT, 16, tess.normal );
	glVertexAttribPointerARB( 6, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, tess.tangents );
	if ( lightmapAndLight ) {
		qglColorPointer( 4, GL_UNSIGNED_BYTE, 0, tess.vertexColors );
	}
}

/*
================
NV2A_BeginBump

Called with the texture on unit 0 and the lightmap on unit 1, each with its
texture coordinates, before the draw: adds the normal map on unit 2, the vertex
program and the combiners.

  relief = N.L + ( 1 - L.z ), which is 1 for a flat texel whatever the light
  colour = texture x lightmap x relief x 2 detail + ( N.H )^8 x gloss x lightmap x constant 0
================
*/
qboolean NV2A_BeginBump( void ) {
	GLfloat		parameter[4];
	GLuint		normalMap, detail;
	float		specular;

	// (a portal's clip plane takes a texture unit, and this pass uses all four)
	if ( !nv2a.bumpProgram || !r_bump->integer || backEnd.viewParms.isPortal ) {
		return qfalse;
	}

	// What stays the same from one batch to the next is set once and left on (NV2A_FlushBump takes it off before
	// anything else is drawn): each GL call costs the console a little, and a frame has thousands.
	if ( nv2a_modelOn ) {
		NV2A_FlushBump();
	}
	if ( !nv2a_bumpOn ) {
		nv2a_bumpOn = qtrue;
		glBindProgramARB( GL_VERTEX_PROGRAM_ARB, nv2a.bumpProgram );
		glEnable( GL_VERTEX_PROGRAM_ARB );
		qglEnableClientState( GL_NORMAL_ARRAY );
		glEnableVertexAttribArrayARB( 6 );
		qglActiveTextureARB( GL_TEXTURE2_ARB );
		qglEnable( GL_TEXTURE_2D );
		qglActiveTextureARB( GL_TEXTURE3_ARB );
		qglEnable( GL_TEXTURE_2D );
		qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
		nv2a.bumpNormalMap = nv2a.bumpDetail = 0;
		nv2a.bumpEye[0] = nv2a.bumpScale[0] = nv2a.bumpSpecular = nv2a.bumpOffset[0] = nv2a.bumpGlow[0] = -99999.0f;
	}
	qglEnableClientState( GL_COLOR_ARRAY );
	NV2A_SetBumpArrays( qtrue );

	if ( !VectorCompare( backEnd.or.viewOrigin, nv2a.bumpEye ) ) {
		VectorCopy( backEnd.or.viewOrigin, nv2a.bumpEye );
		VectorCopy( backEnd.or.viewOrigin, parameter );
		parameter[3] = 1.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 0, parameter );
	}
	parameter[0] = tess.shader->bumpDetailImage ? tess.shader->bumpDetailScale[0] : 1.0f;
	parameter[1] = tess.shader->bumpDetailImage ? tess.shader->bumpDetailScale[1] : 1.0f;
	if ( parameter[0] != nv2a.bumpScale[0] || parameter[1] != nv2a.bumpScale[1] ) {
		nv2a.bumpScale[0] = parameter[0];
		nv2a.bumpScale[1] = parameter[1];
		parameter[2] = parameter[3] = 1.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 1, parameter );
	}
	// a glow's scroll (its fourth unit's coordinates are moved by it) and colour (spare 0 + glow x constant 1)
	{
		GLfloat	offset[4] = { 0, 0, 0, 0 }, glow[4] = { 1, 1, 1, 1 };

		if ( tess.shader->bumpGlow ) {
			const shaderStage_t		*stage = tess.shader->stages[1];
			const textureBundle_t	*bundle = &stage->bundle[0];

			if ( bundle->numTexMods == 1 && bundle->texMods[0].type == TMOD_SCROLL ) {
				offset[0] = bundle->texMods[0].scroll[0] * tess.shaderTime;
				offset[1] = bundle->texMods[0].scroll[1] * tess.shaderTime;
				offset[0] -= floor( offset[0] );
				offset[1] -= floor( offset[1] );
			}
			switch ( stage->rgbGen ) {
			case CGEN_IDENTITY_LIGHTING:
				glow[0] = glow[1] = glow[2] = tr.identityLight;
				break;
			case CGEN_CONST:
				glow[0] = stage->constantColor[0] / 255.0f;
				glow[1] = stage->constantColor[1] / 255.0f;
				glow[2] = stage->constantColor[2] / 255.0f;
				break;
			case CGEN_WAVEFORM:
				glow[0] = glow[1] = glow[2] = RB_CalcWaveColorSingle( &stage->rgbWave );
				break;
			default:
				break;
			}
		}
		if ( offset[0] != nv2a.bumpOffset[0] || offset[1] != nv2a.bumpOffset[1] ) {
			nv2a.bumpOffset[0] = offset[0];
			nv2a.bumpOffset[1] = offset[1];
			glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 12, offset );
		}
		if ( tess.shader->bumpGlow && ( glow[0] != nv2a.bumpGlow[0] || glow[1] != nv2a.bumpGlow[1] ||
				glow[2] != nv2a.bumpGlow[2] ) ) {
			VectorCopy( glow, nv2a.bumpGlow );
			glCombinerParameterfvNV( GL_CONSTANT_COLOR1_NV, glow );
		}
	}

	// unit 2: the normal map; unit 3: the detail texture, which the pass multiplies by twice (mid grey leaves a
	// surface without one as it is)
	normalMap = tess.shader->bumpImage->texnum;
	detail = tess.shader->bumpDetailImage ? tess.shader->bumpDetailImage->texnum : nv2a.greyTexture;
	if ( normalMap != nv2a.bumpNormalMap || detail != nv2a.bumpDetail ) {
		if ( normalMap != nv2a.bumpNormalMap ) {
			nv2a.bumpNormalMap = normalMap;
			qglActiveTextureARB( GL_TEXTURE2_ARB );
			glBindTexture( GL_TEXTURE_2D, normalMap );
		}
		if ( detail != nv2a.bumpDetail ) {
			nv2a.bumpDetail = detail;
			qglActiveTextureARB( GL_TEXTURE3_ARB );
			glBindTexture( GL_TEXTURE_2D, detail );
		}
		qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
	}

	specular = Com_Clamp( 0.0f, 1.0f, r_bumpSpecular->value );
	if ( specular != nv2a.bumpSpecular ) {
		nv2a.bumpSpecular = specular;
		parameter[0] = parameter[1] = parameter[2] = specular;
		parameter[3] = 1.0f;
		glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, parameter );
	}
	if ( nv2a.combiners != ( tess.shader->bumpGlow ? COMBINERS_BUMP_GLOW : COMBINERS_BUMP ) ) {
		const nv2aInput_t	normal = { GL_TEXTURE2_ARB, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	light = { GL_PRIMARY_COLOR_NV, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	halfVector = { GL_SECONDARY_COLOR_NV, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	signedDot = { GL_SPARE0_NV, GL_SIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	flatness = { GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
		const nv2aInput_t	highlightDot = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_BLUE };
		const nv2aInput_t	texture = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	lightmap = { GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };
		const nv2aInput_t	gloss = { GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
		const nv2aInput_t	detailInput = { GL_TEXTURE3_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB };

		nv2a.combiners = tess.shader->bumpGlow ? COMBINERS_BUMP_GLOW : COMBINERS_BUMP;
		// five stages: every stage a pixel goes through costs fill rate, and this pass covers the screen
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 5 );
		// 0: N.L into spare 0, N.H into spare 1
		NV2A_SetStage( 0, GL_RGB, normal, light, normal, halfVector, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, qtrue );
		NV2A_SetUnusedPortion( 0, GL_ALPHA );
		// 1: spare 0 = ( N.L + 1 - L.z ) / 2, the relief with room above 1; the highlight squared
		NV2A_SetStage( 1, GL_RGB, signedDot, ONE_RGB, flatness, ONE_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
			GL_SCALE_BY_ONE_HALF_NV, qfalse );
		NV2A_SetHighlightStage( 1, highlightDot, highlightDot );
		// 2: x the lightmap, doubled back; the highlight to the fourth power
		NV2A_SetStage( 2, GL_RGB, SPARE0_RGB, lightmap, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
			GL_SCALE_BY_TWO_NV, qfalse );
		NV2A_SetHighlightStage( 2, SPARE1_ALPHA, SPARE1_ALPHA );
		// 3: x the texture; the highlight to the eighth power
		NV2A_SetStage( 3, GL_RGB, SPARE0_RGB, texture, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
			GL_NONE, qfalse );
		NV2A_SetHighlightStage( 3, SPARE1_ALPHA, SPARE1_ALPHA );
		// 4: x the detail texture, twice (gl_dst_color gl_src_color), or + the glow; the highlight x the gloss
		if ( tess.shader->bumpGlow ) {
			const nv2aInput_t	glowColor = { GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB };

			NV2A_SetStage( 4, GL_RGB, SPARE0_RGB, ONE_RGB, detailInput, glowColor, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV,
				GL_NONE, qfalse );
		} else {
			NV2A_SetStage( 4, GL_RGB, SPARE0_RGB, detailInput, ZERO_RGB, ZERO_RGB, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV,
				GL_SCALE_BY_TWO_NV, qfalse );
		}
		NV2A_SetHighlightStage( 4, SPARE1_ALPHA, gloss );
		// final: highlight x ( lightmap x constant 0 ) + spare 0: no highlight where the lightmap is in shadow
		glFinalCombinerInputNV( GL_VARIABLE_A_NV, GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA );
		glFinalCombinerInputNV( GL_VARIABLE_B_NV, GL_E_TIMES_F_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_E_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_F_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA );
		nv2a.bumpSpecular = nv2a.bumpGlow[0] = -99999.0f;	// (sent again with the next batch)
	}
	if ( !nv2a.bumpCombinersOn ) {
		nv2a.bumpCombinersOn = qtrue;
		glEnable( GL_REGISTER_COMBINERS_NV );
	}
	nv2a_bumpDraw = qtrue;
	return qtrue;
}

// After a bump batch's draw: what it set stays on for the next one (NV2A_FlushBump).
void NV2A_EndBump( void ) {
	nv2a_bumpDraw = qfalse;
}

/*
================
NV2A_FlushBump

Takes off what the bump batches left on. Called before anything else is drawn
(R_DrawElements does for every batch that is not one of them).
================
*/
void NV2A_FlushBump( void ) {
	if ( nv2a_modelOn ) {
		nv2a_modelOn = qfalse;
		nv2a_modelDraw = qfalse;
		if ( nv2a.modelUnit1 ) {
			nv2a.modelUnit1 = qfalse;
			qglActiveTextureARB( GL_TEXTURE1_ARB );
			glBindTexture( GL_TEXTURE_2D, 0 );
			qglDisable( GL_TEXTURE_2D );
			qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
		}
		glDisable( GL_REGISTER_COMBINERS_NV );
		glDisable( GL_VERTEX_PROGRAM_ARB );
		qglDisableClientState( GL_NORMAL_ARRAY );
	}
	if ( !nv2a_bumpOn ) {
		return;
	}
	nv2a_bumpOn = qfalse;
	nv2a_bumpDraw = qfalse;
	nv2a.bumpCombinersOn = qfalse;
	glDisable( GL_REGISTER_COMBINERS_NV );
	glDisable( GL_VERTEX_PROGRAM_ARB );
	glDisableVertexAttribArrayARB( 6 );
	qglDisableClientState( GL_NORMAL_ARRAY );
	qglClientActiveTextureARB( GL_TEXTURE1_ARB );
	qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	qglClientActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
	qglActiveTextureARB( GL_TEXTURE3_ARB );
	glBindTexture( GL_TEXTURE_2D, 0 );
	qglDisable( GL_TEXTURE_2D );
	qglActiveTextureARB( GL_TEXTURE2_ARB );
	glBindTexture( GL_TEXTURE_2D, 0 );
	qglDisable( GL_TEXTURE_2D );
	qglActiveTextureARB( GL_TEXTURE0_ARB + glState.currenttmu );
}

/*
================
NV2A_FlushForUnit1

Called before a batch puts its lightmap on unit 1. What a model left on has its
highlight's texture there, and taking it off unbinds the unit and turns it off:
done after the lightmap was bound (by NV2A_BeginBump or R_DrawElements), the
batch and those after it with the same lightmap were drawn black. A bump batch
(bump) keeps what the one before it left on.
================
*/
void NV2A_FlushForUnit1( qboolean bump ) {
	if ( nv2a_modelOn || !bump ) {
		NV2A_FlushBump();
	}
}

/*
================
NV2A_ScissorToLight

Keeps the next draws to the screen rectangle around a light's sphere: outside
its radius the light adds nothing, and a pass over those pixels would still pay
for them. Returns qfalse when the sphere is off screen (nothing to draw).
================
*/
static qboolean NV2A_ScissorToLight( const dlight_t *dl ) {
	const viewParms_t	*view = &backEnd.viewParms;
	vec3_t				toLight;
	float				forward, left, up, reach, tanX, tanY, x, y, extentX, extentY;
	int					x0, y0, x1, y1;

	// (a mirror's or portal's view is not the one these sums are for)
	if ( view->isPortal || view->isMirror ) {
		return qtrue;
	}
	VectorSubtract( dl->origin, view->or.origin, toLight );
	forward = DotProduct( toLight, view->or.axis[0] );
	left = DotProduct( toLight, view->or.axis[1] );
	up = DotProduct( toLight, view->or.axis[2] );
	if ( forward < -dl->radius ) {
		return qfalse;	// wholly behind the eye
	}
	// the sphere's nearest depth: around or behind the eye, it may cover the whole screen
	reach = forward - dl->radius;
	if ( reach < 8.0f ) {
		return qtrue;
	}
	tanX = tan( view->fovX * ( M_PI / 360.0f ) );
	tanY = tan( view->fovY * ( M_PI / 360.0f ) );
	// its centre from -1 to 1 across the screen, and (generously) its radius at its nearest depth
	x = -left / ( forward * tanX );
	y = up / ( forward * tanY );
	extentX = dl->radius / ( reach * tanX ) + fabs( x ) * dl->radius / reach;
	extentY = dl->radius / ( reach * tanY ) + fabs( y ) * dl->radius / reach;
	x0 = view->viewportX + (int)( ( x - extentX + 1.0f ) * 0.5f * view->viewportWidth );
	x1 = view->viewportX + (int)( ( x + extentX + 1.0f ) * 0.5f * view->viewportWidth ) + 1;
	y0 = view->viewportY + (int)( ( y - extentY + 1.0f ) * 0.5f * view->viewportHeight );
	y1 = view->viewportY + (int)( ( y + extentY + 1.0f ) * 0.5f * view->viewportHeight ) + 1;
	if ( x0 < view->viewportX ) {
		x0 = view->viewportX;
	}
	if ( y0 < view->viewportY ) {
		y0 = view->viewportY;
	}
	if ( x1 > view->viewportX + view->viewportWidth ) {
		x1 = view->viewportX + view->viewportWidth;
	}
	if ( y1 > view->viewportY + view->viewportHeight ) {
		y1 = view->viewportY + view->viewportHeight;
	}
	if ( x1 <= x0 || y1 <= y0 ) {
		return qfalse;
	}
	qglScissor( x0, y0, x1 - x0, y1 - y0 );
	return qtrue;
}

/*
================
NV2A_BumpDlights

The dynamic lights on the batch in tess, one pass a light over what the
lightmapped pass drew (equal depth): the surface's normal map against the
light's direction at each pixel, with a highlight.

  colour = light colour x ( 1 - ( distance / radius )^2 ) x ( N.L + ( N.H )^8 x gloss )

It multiplies what is there, as the renderer's dynamic lights do, unless the
light is additive.
================
*/
void NV2A_BumpDlights( void ) {
	static glIndex_t	hitIndexes[SHADER_MAX_INDEXES];
	GLfloat				parameter[4];
	int					l, i, numIndexes;

	if ( !backEnd.refdef.num_dlights || !nv2a.dlightProgram ) {
		return;
	}
	NV2A_FlushBump();

	// In the pass that draws the world's lights together (nv2a_lightPass), what every batch shares is set for the
	// first and left on until NV2A_EndBumpDlights: one change of combiner set-up for all of them.
	if ( !nv2a.dlightOn ) {
		nv2a.dlightOn = qtrue;
		glBindProgramARB( GL_VERTEX_PROGRAM_ARB, nv2a.dlightProgram );
		VectorCopy( backEnd.or.viewOrigin, parameter );
		parameter[3] = 1.0f;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 1, parameter );
		glEnable( GL_VERTEX_PROGRAM_ARB );
		qglEnableClientState( GL_NORMAL_ARRAY );
		glEnableVertexAttribArrayARB( 6 );
		qglActiveTextureARB( GL_TEXTURE1_ARB );
		glBindTexture( GL_TEXTURE_CUBE_MAP, nv2a.normalizationCube );
		qglEnable( GL_TEXTURE_CUBE_MAP );
		qglActiveTextureARB( GL_TEXTURE0_ARB );
	}
	GL_Cull( tess.shader->cullType );
	qglDisableClientState( GL_COLOR_ARRAY );
	qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
	qglVertexPointer( 3, GL_FLOAT, 16, tess.xyz );
	qglTexCoordPointer( 2, GL_FLOAT, 16, tess.texCoords[0][0] );
	NV2A_SetBumpArrays( qfalse );
	GL_Bind( tess.shader->bumpImage );

	if ( nv2a.combiners != COMBINERS_DLIGHT ) {
		const nv2aInput_t	normal = { GL_TEXTURE0_ARB, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	toLight = { GL_TEXTURE1_ARB, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	halfVector = { GL_SECONDARY_COLOR_NV, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	inRadii = { GL_PRIMARY_COLOR_NV, GL_EXPAND_NORMAL_NV, GL_RGB };
		const nv2aInput_t	highlightDot = { GL_SPARE1_NV, GL_UNSIGNED_IDENTITY_NV, GL_BLUE };
		const nv2aInput_t	gloss = { GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA };
		int					i;

		nv2a.combiners = COMBINERS_DLIGHT;
		glCombinerParameteriNV( GL_NUM_GENERAL_COMBINERS_NV, 5 );
		// 0: N.L into spare 0, N.H into spare 1
		NV2A_SetStage( 0, GL_RGB, normal, toLight, normal, halfVector, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, qtrue );
		NV2A_SetUnusedPortion( 0, GL_ALPHA );
		// 1: the distance in radii, squared, into the cube map's register; the highlight squared
		NV2A_SetStage( 1, GL_RGB, inRadii, inRadii, ZERO_RGB, ZERO_RGB, GL_TEXTURE1_ARB, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, qtrue );
		NV2A_SetHighlightStage( 1, highlightDot, highlightDot );
		// 2, 3: the highlight to the eighth power
		for ( i = 2; i <= 3; i++ ) {
			NV2A_SetUnusedPortion( i, GL_RGB );
			NV2A_SetHighlightStage( i, SPARE1_ALPHA, SPARE1_ALPHA );
		}
		// 4: N.L + the highlight x the gloss
		NV2A_SetStage( 4, GL_RGB, SPARE0_RGB, ONE_RGB, SPARE1_ALPHA, gloss, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, qfalse );
		NV2A_SetUnusedPortion( 4, GL_ALPHA );
		// final: spare 0 x ( the falloff x the light's colour, constant 0 )
		glFinalCombinerInputNV( GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_B_NV, GL_E_TIMES_F_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_E_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_INVERT_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_F_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB );
		glFinalCombinerInputNV( GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA );
	}
	glEnable( GL_REGISTER_COMBINERS_NV );

	for ( l = 0; l < backEnd.refdef.num_dlights; l++ ) {
		dlight_t	*dl;

		if ( !( tess.dlightBits & ( 1 << l ) ) ) {
			continue;	// this batch definitely doesn't have any of this light
		}
		dl = &backEnd.refdef.dlights[l];
		VectorCopy( dl->transformed, parameter );
		parameter[3] = 1.0f / dl->radius;
		glProgramEnvParameter4fvARB( GL_VERTEX_PROGRAM_ARB, 0, parameter );
		parameter[0] = Com_Clamp( 0.0f, 1.0f, dl->color[0] );
		parameter[1] = Com_Clamp( 0.0f, 1.0f, dl->color[1] );
		parameter[2] = Com_Clamp( 0.0f, 1.0f, dl->color[2] );
		parameter[3] = 1.0f;
		glCombinerParameterfvNV( GL_CONSTANT_COLOR0_NV, parameter );

		// GLS_DEPTHFUNC_EQUAL: only over what the surface itself drew
		if ( dl->additive ) {
			GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE | GLS_DEPTHFUNC_EQUAL );
		} else {
			GL_State( GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE | GLS_DEPTHFUNC_EQUAL );
		}
		// only the triangles of the surfaces this light reaches (the front end marked them), not the whole batch
		numIndexes = 0;
		if ( tess.staticVerts ) {
			for ( i = 0; i < tess.numStaticRuns; i++ ) {
				if ( tess.staticRuns[i].dlightBits & ( 1 << l ) ) {
					Com_Memcpy( &hitIndexes[numIndexes], &tess.indexes[tess.staticRuns[i].firstIndex],
						tess.staticRuns[i].numIndexes * sizeof( glIndex_t ) );
					numIndexes += tess.staticRuns[i].numIndexes;
				}
			}
		} else {
			for ( i = 0; i < tess.numIndexes; i += 3 ) {
				if ( tess.vertexDlightBits[tess.indexes[i]] & ( 1 << l ) ) {
					hitIndexes[numIndexes++] = tess.indexes[i];
					hitIndexes[numIndexes++] = tess.indexes[i + 1];
					hitIndexes[numIndexes++] = tess.indexes[i + 2];
				}
			}
		}
		if ( !numIndexes || !NV2A_ScissorToLight( dl ) ) {
			continue;
		}
		R_DrawElements( numIndexes, hitIndexes );
		qglScissor( backEnd.viewParms.viewportX, backEnd.viewParms.viewportY, backEnd.viewParms.viewportWidth,
			backEnd.viewParms.viewportHeight );
		backEnd.pc.c_totalIndexes += numIndexes;
		backEnd.pc.c_dlightIndexes += numIndexes;
	}

	if ( !nv2a_lightPass ) {
		NV2A_EndBumpDlights();
	}
}

// Takes off what the dynamic light batches left on.
void NV2A_EndBumpDlights( void ) {
	if ( !nv2a.dlightOn ) {
		return;
	}
	nv2a.dlightOn = qfalse;
	glDisable( GL_REGISTER_COMBINERS_NV );
	glDisable( GL_VERTEX_PROGRAM_ARB );
	glDisableVertexAttribArrayARB( 6 );
	qglDisableClientState( GL_NORMAL_ARRAY );
	qglActiveTextureARB( GL_TEXTURE1_ARB );
	qglDisable( GL_TEXTURE_CUBE_MAP );
	qglActiveTextureARB( GL_TEXTURE0_ARB );
}

/*
=============================================================

THE WORLD'S TANGENTS AND LIGHT DIRECTIONS

=============================================================
*/

// The tangent (the direction s grows in) and bitangent (t) of a triangle, added to the sums.
static void NV2A_AddTriangleTangents( const float *p0, const float *p1, const float *p2, const float *st0, const float *st1,
		const float *st2, vec3_t tangentSum, vec3_t bitangentSum ) {
	vec3_t	e1, e2;
	float	ds1 = st1[0] - st0[0], dt1 = st1[1] - st0[1];
	float	ds2 = st2[0] - st0[0], dt2 = st2[1] - st0[1];
	float	determinant = ds1 * dt2 - ds2 * dt1;
	int		i;

	if ( fabs( determinant ) < 1e-12f ) {
		return;
	}
	VectorSubtract( p1, p0, e1 );
	VectorSubtract( p2, p0, e2 );
	for ( i = 0; i < 3; i++ ) {
		tangentSum[i] += ( e1[i] * dt2 - e2[i] * dt1 ) / determinant;
		bitangentSum[i] += ( e2[i] * ds1 - e1[i] * ds2 ) / determinant;
	}
}

/*
================
NV2A_StoreVertexFrame

A vertex's tangent (packed, with the handedness the bitangent needs) and the
direction of its light in tangent space, from the map's light grid: flattened
towards the normal where the light is mostly ambient, and never from behind the
surface. packedLight's alpha is 1 - the direction's z, which keeps a flat texel
as bright as its lightmap.
================
*/
static void NV2A_StoreVertexFrame( const vec3_t xyz, const vec3_t normal, const vec3_t tangentSum, const vec3_t bitangentSum,
		byte *packedTangent, byte *packedLight ) {
	vec3_t	tangent, bitangent, point, ambient, directed, direction;
	float	handedness, strength, light[3], length;

	// the tangent square to the normal
	VectorMA( tangentSum, -DotProduct( tangentSum, normal ), normal, tangent );
	if ( VectorNormalize( tangent ) < 1e-6f ) {
		PerpendicularVector( tangent, normal );
	}
	CrossProduct( normal, tangent, bitangent );
	handedness = DotProduct( bitangent, bitangentSum ) < 0.0f ? -1.0f : 1.0f;
	VectorScale( bitangent, handedness, bitangent );

	packedTangent[0] = NV2A_EncodeSigned( tangent[0] );
	packedTangent[1] = NV2A_EncodeSigned( tangent[1] );
	packedTangent[2] = NV2A_EncodeSigned( tangent[2] );
	packedTangent[3] = handedness > 0.0f ? 255 : 0;

	// a little off the surface, so the sample is not inside the wall
	VectorMA( xyz, 8.0f, normal, point );
	if ( tr.world->lightGridData && R_LightForPoint( point, ambient, directed, direction ) ) {
		float	ambientLength = VectorLength( ambient );
		float	directedLength = VectorLength( directed );

		strength = Com_Clamp( 0.0f, 1.0f, 1.6f * directedLength / ( ambientLength + directedLength + 1.0f ) );
	} else {
		VectorCopy( normal, direction );
		strength = 0.0f;
	}
	light[0] = DotProduct( tangent, direction );
	light[1] = DotProduct( bitangent, direction );
	light[2] = DotProduct( normal, direction );
	if ( light[2] < 0.35f ) {
		light[2] = 0.35f;
	}
	light[0] *= strength;
	light[1] *= strength;
	length = sqrt( light[0] * light[0] + light[1] * light[1] + light[2] * light[2] );
	packedLight[0] = NV2A_EncodeSigned( light[0] / length );
	packedLight[1] = NV2A_EncodeSigned( light[1] / length );
	packedLight[2] = NV2A_EncodeSigned( light[2] / length );
	packedLight[3] = (byte)( 255.0f * ( 1.0f - light[2] / length ) + 0.5f );
}

/*
================
NV2A_SetupWorldBump

Once the map is loaded: for every surface whose shader is lit per pixel, the
tangents and the light directions. The directions take the place of the
vertices' colours, which such a shader (a texture over its lightmap) does not
draw with.
================
*/
// Gives a face's indices base added (its first vertex in the world's buffer, or 0), from what they had.
static void NV2A_RebaseFaceIndices( srfSurfaceFace_t *face, int base ) {
	glIndex_t	*indices = (glIndex_t *)( (byte *)face + face->ofsIndices );
	int			i, change = base - face->indexBase;

	if ( change ) {
		for ( i = 0; i < face->numIndices; i++ ) {
			indices[i] += change;
		}
		face->indexBase = base;
	}
}

void NV2A_SetupWorldBump( world_t *world ) {
	int					i, j, count = 0;
	nv2aWorldVertex_t	*vertices, *out;

	if ( nv2a.worldBuffer ) {
		glDeleteBuffersARB( 1, &nv2a.worldBuffer );
		nv2a.worldBuffer = 0;
	}
	nv2a.numWorldVertices = 0;

	for ( i = 0; i < world->numsurfaces; i++ ) {
		msurface_t	*surface = &world->surfaces[i];

		if ( !surface->shader || !surface->shader->bumpImage || !surface->data ) {
			continue;
		}
		switch ( *surface->data ) {
		case SF_FACE: {
			srfSurfaceFace_t	*face = (srfSurfaceFace_t *)surface->data;
			const glIndex_t		*indices = (const glIndex_t *)( (const byte *)face + face->ofsIndices );
			const int			base = face->indexBase;
			vec3_t				tangentSum, bitangentSum;

			VectorClear( tangentSum );
			VectorClear( bitangentSum );
			for ( j = 0; j + 2 < face->numIndices; j += 3 ) {
				const float	*p0 = face->points[indices[j] - base];
				const float	*p1 = face->points[indices[j + 1] - base];
				const float	*p2 = face->points[indices[j + 2] - base];

				NV2A_AddTriangleTangents( p0, p1, p2, p0 + 3, p1 + 3, p2 + 3, tangentSum, bitangentSum );
			}
			for ( j = 0; j < face->numPoints; j++ ) {
				NV2A_StoreVertexFrame( face->points[j], face->plane.normal, tangentSum, bitangentSum, face->tangent,
					(byte *)&face->points[j][7] );
			}
			count += face->numPoints;
			break;
		}
		case SF_GRID: {
			srfGridMesh_t	*grid = (srfGridMesh_t *)surface->data;
			int				x, y;

			if ( !grid->tangents ) {
				grid->tangents = ri.Hunk_Alloc( grid->width * grid->height * 4, h_low );
			}
			for ( y = 0; y < grid->height; y++ ) {
				for ( x = 0; x < grid->width; x++ ) {
					// the slopes along the grid's two directions, from the vertex's neighbours
					const drawVert_t	*vertex = &grid->verts[y * grid->width + x];
					const drawVert_t	*left = &grid->verts[y * grid->width + ( x > 0 ? x - 1 : x )];
					const drawVert_t	*right = &grid->verts[y * grid->width + ( x < grid->width - 1 ? x + 1 : x )];
					const drawVert_t	*up = &grid->verts[( y > 0 ? y - 1 : y ) * grid->width + x];
					const drawVert_t	*down = &grid->verts[( y < grid->height - 1 ? y + 1 : y ) * grid->width + x];
					vec3_t				tangentSum, bitangentSum;

					VectorClear( tangentSum );
					VectorClear( bitangentSum );
					NV2A_AddTriangleTangents( left->xyz, right->xyz, down->xyz, left->st, right->st, down->st, tangentSum,
						bitangentSum );
					NV2A_AddTriangleTangents( left->xyz, right->xyz, up->xyz, left->st, right->st, up->st, tangentSum,
						bitangentSum );
					NV2A_StoreVertexFrame( vertex->xyz, vertex->normal, tangentSum, bitangentSum,
						grid->tangents[y * grid->width + x], (byte *)vertex->color );
				}
			}
			count += grid->width * grid->height;
			break;
		}
		case SF_TRIANGLES: {
			srfTriangles_t	*triangles = (srfTriangles_t *)surface->data;
			vec3_t			*sums;

			if ( !triangles->tangents ) {
				triangles->tangents = ri.Hunk_Alloc( triangles->numVerts * 4, h_low );
			}
			sums = ri.Hunk_AllocateTempMemory( triangles->numVerts * 2 * sizeof( vec3_t ) );
			Com_Memset( sums, 0, triangles->numVerts * 2 * sizeof( vec3_t ) );
			for ( j = 0; j + 2 < triangles->numIndexes; j += 3 ) {
				const int			*index = &triangles->indexes[j];
				const drawVert_t	*v0 = &triangles->verts[index[0]];
				const drawVert_t	*v1 = &triangles->verts[index[1]];
				const drawVert_t	*v2 = &triangles->verts[index[2]];
				vec3_t				tangentSum, bitangentSum;
				int					corner;

				VectorClear( tangentSum );
				VectorClear( bitangentSum );
				NV2A_AddTriangleTangents( v0->xyz, v1->xyz, v2->xyz, v0->st, v1->st, v2->st, tangentSum, bitangentSum );
				// by direction, not by size: a large triangle counts as a small one
				VectorNormalize( tangentSum );
				VectorNormalize( bitangentSum );
				for ( corner = 0; corner < 3; corner++ ) {
					VectorAdd( sums[index[corner] * 2], tangentSum, sums[index[corner] * 2] );
					VectorAdd( sums[index[corner] * 2 + 1], bitangentSum, sums[index[corner] * 2 + 1] );
				}
			}
			for ( j = 0; j < triangles->numVerts; j++ ) {
				drawVert_t	*vertex = &triangles->verts[j];

				NV2A_StoreVertexFrame( vertex->xyz, vertex->normal, sums[j * 2], sums[j * 2 + 1], triangles->tangents[j],
					vertex->color );
			}
			ri.Hunk_FreeTempMemory( sums );
			count += triangles->numVerts;
			break;
		}
		default:
			break;
		}
	}
	ri.Printf( PRINT_ALL, "NV2A: %d world vertices lit per pixel\n", count );
	// On a 1.6 at 720p (pul1duel-oa, XODK 0.1.14-35) the buffer took 3.3 to 4.0 ms off a 21-27 ms frame: the
	// batches' vertices are no longer copied each frame (770 KB a frame to 310-380 KB). It is made only when the
	// console has the room left: 48 bytes a vertex, and r_worldBufferMinFreeKB to spare after it.
	if ( !count || !ri.Cvar_VariableIntegerValue( "r_worldBuffer" ) ) {
		return;
	}
	{
		int	needKB = (int)( ( count > MAX_WORLD_BUFFER_VERTICES ? MAX_WORLD_BUFFER_VERTICES : count ) *
			sizeof( nv2aWorldVertex_t ) / 1024 ) + 1;
		int	freeKB = Sys_FreeTextureMemoryKB();

		if ( freeKB - needKB < ri.Cvar_VariableIntegerValue( "r_worldBufferMinFreeKB" ) ) {
			ri.Printf( PRINT_ALL, "NV2A: no world vertex buffer: it needs %d KB and %d KB are free (r_worldBufferMinFreeKB %d)\n",
				needKB, freeKB, ri.Cvar_VariableIntegerValue( "r_worldBufferMinFreeKB" ) );
			return;
		}
	}

	// The same vertices again, in a buffer the GPU reads in place: a batch of these surfaces then sends its indices
	// and nothing else. The surfaces keep their own copies for the shaders that draw more than the per-pixel pass.
	if ( count > MAX_WORLD_BUFFER_VERTICES ) {
		count = MAX_WORLD_BUFFER_VERTICES;
	}
	vertices = out = ri.Malloc( count * sizeof( nv2aWorldVertex_t ) );
	for ( i = 0; i < world->numsurfaces; i++ ) {
		msurface_t	*surface = &world->surfaces[i];
		int			first = out - vertices;

		if ( !surface->shader || !surface->shader->bumpImage || !surface->data ) {
			continue;
		}
		switch ( *surface->data ) {
		case SF_FACE: {
			srfSurfaceFace_t	*face = (srfSurfaceFace_t *)surface->data;

			NV2A_RebaseFaceIndices( face, 0 );
			face->staticBase = 0;
			if ( first + face->numPoints > count ) {
				break;
			}
			for ( j = 0; j < face->numPoints; j++, out++ ) {
				const float	*point = face->points[j];

				VectorCopy( point, out->xyz );
				VectorCopy( face->plane.normal, out->normal );
				out->st[0] = point[3];
				out->st[1] = point[4];
				out->lightmap[0] = point[5];
				out->lightmap[1] = point[6];
				Com_Memcpy( out->light, &point[7], 4 );
				Com_Memcpy( out->tangent, face->tangent, 4 );
			}
			face->staticBase = first + 1;
			NV2A_RebaseFaceIndices( face, first );
			break;
		}
		case SF_GRID: {
			srfGridMesh_t	*grid = (srfGridMesh_t *)surface->data;
			int				numVerts = grid->width * grid->height;

			grid->staticBase = 0;
			if ( first + numVerts > count || !grid->tangents ) {
				break;
			}
			for ( j = 0; j < numVerts; j++, out++ ) {
				const drawVert_t	*vertex = &grid->verts[j];

				VectorCopy( vertex->xyz, out->xyz );
				VectorCopy( vertex->normal, out->normal );
				out->st[0] = vertex->st[0];
				out->st[1] = vertex->st[1];
				out->lightmap[0] = vertex->lightmap[0];
				out->lightmap[1] = vertex->lightmap[1];
				Com_Memcpy( out->light, vertex->color, 4 );
				Com_Memcpy( out->tangent, grid->tangents[j], 4 );
			}
			grid->staticBase = first + 1;
			break;
		}
		case SF_TRIANGLES: {
			srfTriangles_t	*triangles = (srfTriangles_t *)surface->data;

			triangles->staticBase = 0;
			if ( first + triangles->numVerts > count || !triangles->tangents ) {
				break;
			}
			for ( j = 0; j < triangles->numVerts; j++, out++ ) {
				const drawVert_t	*vertex = &triangles->verts[j];

				VectorCopy( vertex->xyz, out->xyz );
				VectorCopy( vertex->normal, out->normal );
				out->st[0] = vertex->st[0];
				out->st[1] = vertex->st[1];
				out->lightmap[0] = vertex->lightmap[0];
				out->lightmap[1] = vertex->lightmap[1];
				Com_Memcpy( out->light, vertex->color, 4 );
				Com_Memcpy( out->tangent, triangles->tangents[j], 4 );
			}
			triangles->staticBase = first + 1;
			break;
		}
		default:
			break;
		}
	}
	nv2a.numWorldVertices = out - vertices;
	glGenBuffersARB( 1, &nv2a.worldBuffer );
	glBindBufferARB( GL_ARRAY_BUFFER_ARB, nv2a.worldBuffer );
	glBufferDataARB( GL_ARRAY_BUFFER_ARB, nv2a.numWorldVertices * sizeof( nv2aWorldVertex_t ), vertices, GL_STATIC_DRAW_ARB );
	glBindBufferARB( GL_ARRAY_BUFFER_ARB, 0 );
	ri.Free( vertices );
	ri.Printf( PRINT_ALL, "NV2A: %d of them in a %d KB vertex buffer\n", nv2a.numWorldVertices,
		(int)( nv2a.numWorldVertices * sizeof( nv2aWorldVertex_t ) / 1024 ) );
}

/*
=============================================================

START AND END

=============================================================
*/

/*
================
NV2A_Init

With the OpenGL context made and before the images are loaded. The targets are
made here, behind the loading screen: making GPU memory in a frame stalls it.
================
*/
void NV2A_Init( void ) {
	nv2a.vignetteStrength = -1.0f;
	nv2a.sceneNeedsPost = qfalse;

	// (off by default: on a 1.6 at 720p with XODK 0.1.14-35 it was no faster than the GL's own staging: the fight
	// demo on pul1duel-oa 34.2 fps against 34.9, as the renderer still writes every array in memory first)
	ri.Cvar_Get( "r_streamArrays", "0", CVAR_ARCHIVE | CVAR_LATCH );
	ri.Cvar_Get( "r_streamBytes", "262144", CVAR_ARCHIVE | CVAR_LATCH );
	NV2A_StreamInit();

	r_bloom = ri.Cvar_Get( "r_bloom", "1", CVAR_ARCHIVE );
	r_bloomThreshold = ri.Cvar_Get( "r_bloomThreshold", "0.6", CVAR_ARCHIVE );
	r_bloomIntensity = ri.Cvar_Get( "r_bloomIntensity", "1.0", CVAR_ARCHIVE );
	r_bloomCore = ri.Cvar_Get( "r_bloomCore", "0.5", CVAR_ARCHIVE );
	r_vignette = ri.Cvar_Get( "r_vignette", "0.3", CVAR_ARCHIVE );
	r_modelSpecular = ri.Cvar_Get( "r_modelSpecular", "0.6", CVAR_ARCHIVE );
	r_modelRimLight = ri.Cvar_Get( "r_modelRimLight", "0.7", CVAR_ARCHIVE );

	r_bumpSpecular = ri.Cvar_Get( "r_bumpSpecular", "0.5", CVAR_ARCHIVE );
	nv2a.combiners = COMBINERS_OTHER;
	r_gpuStats = ri.Cvar_Get( "r_gpuStats", "0", CVAR_ARCHIVE | CVAR_LATCH );
	r_sceneBits = ri.Cvar_Get( "r_sceneBits", "16", CVAR_ARCHIVE | CVAR_LATCH );

	if ( !nv2a.statistics && r_gpuStats->value > 0.0f ) {
		xodk_gl_frame_statistics_settings	settings = xodk_gl_default_frame_statistics_settings();

		settings.report_seconds = r_gpuStats->value;
		settings.name = "quake3";
		nv2a.statistics = xodk_gl_create_frame_statistics( &settings );
		NV2A_BeginFrame();
	}

	if ( !nv2a.modelProgram ) {
		NV2A_LoadProgram( &nv2a.modelProgram, modelProgramText, "model lighting" );
		NV2A_LoadModelBothPrograms();
		NV2A_LoadModelFusedProgram();
		NV2A_LoadProgram( &nv2a.modelSpecularProgram[0], modelSpecularProgramText, "model highlight" );
		NV2A_LoadProgram( &nv2a.modelSpecularProgram[1], modelSpecularEnvironmentProgramText, "model environment highlight" );
		NV2A_LoadProgram( &nv2a.bumpProgram, bumpProgramText, "bump mapping" );
		NV2A_LoadProgram( &nv2a.dlightProgram, dlightProgramText, "dynamic light" );
		glBindProgramARB( GL_VERTEX_PROGRAM_ARB, 0 );
		NV2A_MakeNormalizationCube();
		{
			static byte	grey[4 * 4 * 4];

			Com_Memset( grey, 128, sizeof( grey ) );
			glGenTextures( 1, &nv2a.greyTexture );
			glBindTexture( GL_TEXTURE_2D, nv2a.greyTexture );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
			glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, grey );
			glBindTexture( GL_TEXTURE_2D, 0 );
		}
	}

	if ( nv2a.postActive ) {
		// kept from before a restart of the renderer in the same window
		glConfig.depthBits = 24;
		glConfig.stencilBits = 8;
		glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, nv2a.scene.framebuffer );
	} else if ( r_postProcess->integer ) {
		int	width = glConfig.vidWidth;
		int	height = glConfig.vidHeight;

		nv2a.sceneBits = r_sceneBits->integer == 16 ? 16 : 32;
		// The scene is never deeper than the window: a 16-bit window where a 32-bit one was asked for (r_colorbits)
		// is what the console had memory for, and a 32-bit scene target over it (7 MB at 720p) took what was left,
		// the menus' fonts and pictures then finding none.
		if ( nv2a.sceneBits == 32 && glConfig.colorBits == 16 ) {
			ri.Printf( PRINT_ALL, "NV2A: a 16-bit window: the scene is drawn in it, in 16 bits\n" );
			nv2a.sceneBits = 16;
		}
		// With r_backBufferScene (a window of the scene's colour depth that is not multisampled, made with the depth
		// buffer: sdl_glimp.c) the scene is the window's back buffer, which the bright pass reads as a rectangle
		// texture: no scene target and no copy of it to the window, only a blended pass for the bloom and the vignette.
		nv2a.windowScene = qfalse;
		if ( ri.Cvar_Get( "r_backBufferScene", "1", CVAR_ARCHIVE | CVAR_LATCH )->integer &&
			( nv2a.sceneBits == 16 ) == ( glConfig.colorBits == 16 ) &&
			!ri.Cvar_VariableIntegerValue( "r_ext_multisample" ) ) {
			Com_Memset( &nv2a.scene, 0, sizeof( nv2a.scene ) );
			nv2a.scene.width = width;
			nv2a.scene.height = height;
			glGenTextures( 1, &nv2a.scene.texture );
			glBindTexture( GL_TEXTURE_RECTANGLE_ARB, nv2a.scene.texture );
			glTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
			glTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
			glTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
			glTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			nv2a.windowScene = xodk_gl_use_back_buffer_as_texture();
			glBindTexture( GL_TEXTURE_RECTANGLE_ARB, 0 );
			if ( !nv2a.windowScene ) {
				glDeleteTextures( 1, &nv2a.scene.texture );
				Com_Memset( &nv2a.scene, 0, sizeof( nv2a.scene ) );
			}
		}
		// the bloom's light is gathered in 32 bits whatever the scene is: faint light added in 5 and 6 bits rounds away
		if ( ( nv2a.windowScene || NV2A_MakeTarget( &nv2a.scene, width, height, qtrue, nv2a.sceneBits ) ) &&
			NV2A_MakeTarget( &nv2a.bright, width / 4, height / 4, qfalse, 32 ) &&
			NV2A_MakeTarget( &nv2a.across, width / 8, height / 8, qfalse, 32 ) &&
			NV2A_MakeTarget( &nv2a.blurred, width / 8, height / 8, qfalse, 32 ) ) {
			nv2a.postActive = qtrue;
			// the window has no depth buffer of its own: the scene's is the one drawn with
			glConfig.depthBits = 24;
			glConfig.stencilBits = 8;
			glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, nv2a.scene.framebuffer );
			qglViewport( 0, 0, width, height );
			qglDisable( GL_SCISSOR_TEST );
			qglClearColor( 0, 0, 0, 1 );
			qglClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );
		} else {
			ri.Error( ERR_FATAL, "NV2A_Init: no memory for the scene's %d x %d render targets (set r_postProcess 0)",
				width, height );
		}
	}
	ri.Printf( PRINT_ALL, "NV2A: scene target %s (%d-bit%s), model lighting program %s\n", nv2a.postActive ? "on" : "off",
		nv2a.sceneBits, nv2a.windowScene ? ", the window's back buffer" : "",
		nv2a.modelProgram ? "loaded" : "not loaded" );
}

// The targets and the program go with the window; a restart of the renderer alone keeps them.
void NV2A_Shutdown( qboolean destroyWindow ) {
	if ( !destroyWindow ) {
		return;
	}
	NV2A_StreamShutdown();
	glBindFramebufferEXT( GL_FRAMEBUFFER_EXT, 0 );
	NV2A_FreeTarget( &nv2a.scene );
	NV2A_FreeTarget( &nv2a.bright );
	NV2A_FreeTarget( &nv2a.across );
	NV2A_FreeTarget( &nv2a.blurred );
	if ( nv2a.statistics ) {
		xodk_gl_destroy_frame_statistics( nv2a.statistics );
	}
	if ( nv2a.modelProgram ) {
		glDeleteProgramsARB( 1, &nv2a.modelProgram );
	}
	if ( nv2a.bumpProgram ) {
		glDeleteProgramsARB( 1, &nv2a.bumpProgram );
	}
	if ( nv2a.modelSpecularProgram[0] ) {
		glDeleteProgramsARB( 2, nv2a.modelSpecularProgram );
	}
	if ( nv2a.modelBothProgram[0] ) {
		glDeleteProgramsARB( 2, nv2a.modelBothProgram );
	}
	if ( nv2a.dlightProgram ) {
		glDeleteProgramsARB( 1, &nv2a.dlightProgram );
	}
	if ( nv2a.normalizationCube ) {
		glDeleteTextures( 1, &nv2a.normalizationCube );
	}
	if ( nv2a.greyTexture ) {
		glDeleteTextures( 1, &nv2a.greyTexture );
	}
	if ( nv2a.worldBuffer ) {
		glDeleteBuffersARB( 1, &nv2a.worldBuffer );
	}
	Com_Memset( &nv2a, 0, sizeof( nv2a ) );
}

#endif // XODK

/*
=============================================================

STREAMED VERTEX ARRAYS

The renderer's array calls only note what it points at (the names are
redirected in tr_local.h). At a draw, every enabled array in client memory is
written into one streamed GPU buffer, mapped unsynchronised, and the GL is
pointed there: the GL then stages nothing. The batch's own arrays (positions,
normals, texture and lightmap coordinates, vertex colours, tangents) are
written once a batch and serve all its stages; a stage's colours and
coordinates (tess.svars) and anything else are written for each draw. Arrays
in a buffer (the world's) are pointed at as they are.

=============================================================
*/
#undef qglVertexPointer
#undef qglTexCoordPointer
#undef qglColorPointer
#undef glNormalPointer
#undef glVertexAttribPointerARB
#undef qglEnableClientState
#undef qglDisableClientState
#undef glEnableVertexAttribArrayARB
#undef glDisableVertexAttribArrayARB
#undef qglClientActiveTextureARB
#undef glBindBufferARB
#undef glDrawRangeElements

enum { NS_VERTEX, NS_NORMAL, NS_COLOR, NS_TEX0, NS_TEX1, NS_TEX2, NS_TEX3, NS_TANGENT, NS_SLOTS };
#define NS_TANGENT_ATTRIB	6

typedef struct {
	qboolean		enabled;
	GLint			size;
	GLenum			type;
	GLboolean		normalized;
	GLsizei			stride;
	const byte		*pointer;
	GLuint			buffer;			// the buffer it is in (0: client memory)

	// what the GL was last pointed at for it
	qboolean		realKnown;
	GLuint			realBuffer;
	const byte		*realPointer;
	GLsizei			realStride;
	GLint			realSize;
	GLenum			realType;

	// this batch's copy in the stream (for the batch's own arrays)
	int				copyBatch, copyLap;
	const byte		*copyPointer;
	GLsizei			copyStride;
	int				copyCount;
	GLintptr		copyOffset;
} nv2aStreamArray_t;

static struct {
	nv2aStreamArray_t	arrays[NS_SLOTS];
	int					clientUnit, realClientUnit;
	GLuint				arrayBuffer;			// GL_ARRAY_BUFFER as the renderer bound it: what its arrays are in
	GLuint				realArrayBuffer;		// GL_ARRAY_BUFFER as the GL has it (this layer binds others to point)
	GLuint				buffer;
	int					bytes, offset;
	int					lap;					// times the stream started again at 0 (earlier copies are gone)
	int					batch;
	qboolean			on;
} ns;

void NV2A_StreamNewBatch( void ) {
	ns.batch++;
}

void NV2A_StreamInit( void ) {
	int		slot;

	// What the renderer has enabled and pointed at so far (its default state is set before this) is kept; what
	// the GL was last pointed at and the stream's copies are forgotten. The renderer starts again at every map with
	// the window kept: so is the buffer.
	for ( slot = 0; slot < NS_SLOTS; slot++ ) {
		ns.arrays[slot].realKnown = qfalse;
		ns.arrays[slot].copyBatch = 0;
	}
	ns.batch++;
	ns.lap++;
	ns.realClientUnit = -1;
	ns.realArrayBuffer = ns.arrayBuffer;
	if ( ns.buffer ) {
		ns.on = qtrue;
		ns.offset = ns.bytes;
		return;
	}
	if ( !ri.Cvar_VariableIntegerValue( "r_streamArrays" ) ) {
		return;
	}
	ns.bytes = ri.Cvar_VariableIntegerValue( "r_streamBytes" );
	if ( ns.bytes < 65536 ) {
		ns.bytes = 65536;
	}
	glGenBuffersARB( 1, &ns.buffer );
	glBindBufferARB( GL_ARRAY_BUFFER_ARB, ns.buffer );
	glBufferDataARB( GL_ARRAY_BUFFER_ARB, ns.bytes, NULL, GL_STREAM_DRAW_ARB );
	glBindBufferARB( GL_ARRAY_BUFFER_ARB, 0 );
	if ( qglGetError() != GL_NO_ERROR || !ns.buffer ) {
		ri.Printf( PRINT_WARNING, "NV2A: no stream buffer: vertex arrays are staged by the GL\n" );
		if ( ns.buffer ) {
			glDeleteBuffersARB( 1, &ns.buffer );
		}
		ns.buffer = 0;
		return;
	}
	ns.on = qtrue;
	ns.offset = ns.bytes;	// the first draw starts it at 0
	ri.Printf( PRINT_ALL, "NV2A: vertex arrays streamed through a %d KB buffer\n", ns.bytes / 1024 );
}

void NV2A_StreamShutdown( void ) {
	if ( ns.buffer ) {
		glBindBufferARB( GL_ARRAY_BUFFER_ARB, 0 );
		glDeleteBuffersARB( 1, &ns.buffer );
	}
	// (the window and its GL go: so does every array the renderer had enabled)
	Com_Memset( &ns, 0, sizeof( ns ) );
}

static void NS_Note( int slot, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const GLvoid *pointer ) {
	nv2aStreamArray_t *a = &ns.arrays[slot];

	a->size = size;
	a->type = type;
	a->normalized = normalized;
	a->stride = stride;
	a->pointer = pointer;
	a->buffer = ns.arrayBuffer;
}

static void NS_RealClientUnit( int unit ) {
	if ( ns.realClientUnit != unit ) {
		glClientActiveTextureARB( GL_TEXTURE0_ARB + unit );
		ns.realClientUnit = unit;
	}
}

void NV2A_VertexPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr ) {
	NS_Note( NS_VERTEX, size, type, GL_FALSE, stride, ptr );
}

void NV2A_TexCoordPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr ) {
	NS_Note( NS_TEX0 + ns.clientUnit, size, type, GL_FALSE, stride, ptr );
}

void NV2A_ColorPointer( GLint size, GLenum type, GLsizei stride, const GLvoid *ptr ) {
	NS_Note( NS_COLOR, size, type, GL_TRUE, stride, ptr );
}

void NV2A_NormalPointer( GLenum type, GLsizei stride, const GLvoid *ptr ) {
	NS_Note( NS_NORMAL, 3, type, GL_TRUE, stride, ptr );
}

void NV2A_VertexAttribPointer( GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride,
		const GLvoid *ptr ) {
	if ( index != NS_TANGENT_ATTRIB ) {
		glVertexAttribPointerARB( index, size, type, normalized, stride, ptr );
		return;
	}
	NS_Note( NS_TANGENT, size, type, normalized, stride, ptr );
}

static int NS_SlotOfCap( GLenum cap ) {
	switch ( cap ) {
	case GL_VERTEX_ARRAY: return NS_VERTEX;
	case GL_NORMAL_ARRAY: return NS_NORMAL;
	case GL_COLOR_ARRAY: return NS_COLOR;
	case GL_TEXTURE_COORD_ARRAY: return NS_TEX0 + ns.clientUnit;
	default: return -1;
	}
}

static void NS_SetEnabled( GLenum cap, qboolean enable ) {
	int slot = NS_SlotOfCap( cap );

	if ( slot >= 0 ) {
		if ( ns.arrays[slot].enabled == enable ) {
			return;
		}
		ns.arrays[slot].enabled = enable;
		if ( cap == GL_TEXTURE_COORD_ARRAY ) {
			NS_RealClientUnit( ns.clientUnit );
		}
	}
	if ( enable ) {
		glEnableClientState( cap );
	} else {
		glDisableClientState( cap );
	}
}

void NV2A_EnableClientState( GLenum cap ) {
	NS_SetEnabled( cap, qtrue );
}

void NV2A_DisableClientState( GLenum cap ) {
	NS_SetEnabled( cap, qfalse );
}

void NV2A_EnableVertexAttribArray( GLuint index ) {
	if ( index == NS_TANGENT_ATTRIB ) {
		ns.arrays[NS_TANGENT].enabled = qtrue;
	}
	glEnableVertexAttribArrayARB( index );
}

void NV2A_DisableVertexAttribArray( GLuint index ) {
	if ( index == NS_TANGENT_ATTRIB ) {
		ns.arrays[NS_TANGENT].enabled = qfalse;
	}
	glDisableVertexAttribArrayARB( index );
}

void NV2A_ClientActiveTexture( GLenum texture ) {
	ns.clientUnit = texture - GL_TEXTURE0_ARB;
}

void NV2A_BindBuffer( GLenum target, GLuint buffer ) {
	if ( target == GL_ARRAY_BUFFER_ARB ) {
		ns.arrayBuffer = buffer;
		ns.realArrayBuffer = buffer;
	}
	glBindBufferARB( target, buffer );
}

// Binds GL_ARRAY_BUFFER for this layer's own use (the renderer's binding stays what it was for its arrays).
static void NS_BindReal( GLuint buffer ) {
	if ( ns.realArrayBuffer != buffer ) {
		glBindBufferARB( GL_ARRAY_BUFFER_ARB, buffer );
		ns.realArrayBuffer = buffer;
	}
}

static int NS_ElementBytes( const nv2aStreamArray_t *a ) {
	switch ( a->type ) {
	case GL_UNSIGNED_BYTE:
	case GL_BYTE:
		return a->size;
	case GL_SHORT:
	case GL_UNSIGNED_SHORT:
		return a->size * 2;
	default:
		return a->size * 4;
	}
}

// Whether an array is one of the batch's own, which stay the same for all its draws: in tess, but not a stage's
// colours or coordinates.
static qboolean NS_BatchOwned( const byte *pointer ) {
	const byte	*start = (const byte *)&tess, *end = start + sizeof( tess );
	const byte	*stage = (const byte *)&tess.svars, *stageEnd = stage + sizeof( tess.svars );

	return pointer >= start && pointer < end && !( pointer >= stage && pointer < stageEnd );
}

static void NS_PointReal( int slot, GLuint buffer, const byte *pointer, GLsizei stride ) {
	nv2aStreamArray_t *a = &ns.arrays[slot];

	if ( a->realKnown && a->realBuffer == buffer && a->realPointer == pointer && a->realStride == stride &&
			a->realSize == a->size && a->realType == a->type ) {
		return;
	}
	NS_BindReal( buffer );
	switch ( slot ) {
	case NS_VERTEX:
		glVertexPointer( a->size, a->type, stride, pointer );
		break;
	case NS_NORMAL:
		glNormalPointer( a->type, stride, pointer );
		break;
	case NS_COLOR:
		glColorPointer( a->size, a->type, stride, pointer );
		break;
	case NS_TANGENT:
		glVertexAttribPointerARB( NS_TANGENT_ATTRIB, a->size, a->type, a->normalized, stride, pointer );
		break;
	default:
		NS_RealClientUnit( slot - NS_TEX0 );
		glTexCoordPointer( a->size, a->type, stride, pointer );
		break;
	}
	a->realKnown = qtrue;
	a->realBuffer = buffer;
	a->realPointer = pointer;
	a->realStride = stride;
	a->realSize = a->size;
	a->realType = a->type;
}

// Points the GL at every enabled array for a draw of vertices 0 to end.
static void NS_Stream( GLuint end ) {
	int			slot, count = end + 1, total, pass;
	int			copyBytes[NS_SLOTS];
	int			inside[NS_SLOTS];		// copied inside this array's copy
	qboolean	reuse[NS_SLOTS];
	byte		*out;

	for ( pass = 0; pass < 2; pass++ ) {
		total = 0;
		for ( slot = 0; slot < NS_SLOTS; slot++ ) {
			nv2aStreamArray_t	*a = &ns.arrays[slot];
			int					element, stride;

			copyBytes[slot] = 0;
			reuse[slot] = qfalse;
			inside[slot] = -1;
			if ( !a->enabled || a->buffer || !a->pointer ) {
				continue;
			}
			element = NS_ElementBytes( a );
			stride = a->stride ? a->stride : element;
			if ( pass == 0 && a->copyBatch == ns.batch && a->copyLap == ns.lap && a->copyPointer == a->pointer &&
					a->copyStride == stride && a->copyCount >= count ) {
				reuse[slot] = qtrue;
				continue;
			}
			// an array interleaved with one copied for this draw already (the base texture and lightmap coordinates
			// are one array of both): it points into that copy
			{
				int other;

				for ( other = 0; other < slot; other++ ) {
					nv2aStreamArray_t *o = &ns.arrays[other];

					if ( copyBytes[other] && ( o->stride ? o->stride : NS_ElementBytes( o ) ) == stride &&
							a->pointer > o->pointer && a->pointer + element <= o->pointer + stride ) {
						break;
					}
				}
				if ( other < slot ) {
					inside[slot] = other;
					continue;
				}
			}
			copyBytes[slot] = ( stride * ( count - 1 ) + element + 15 ) & ~15;
			total += copyBytes[slot];
		}
		if ( ns.offset + total <= ns.bytes ) {
			break;
		}
		// start the stream again at 0: what is in it now stays for the GPU, and every array is written anew
		ns.offset = 0;
		ns.lap++;
		if ( total > ns.bytes ) {
			total = 0;	// (more than the whole stream: staged by the GL as before)
			break;
		}
	}

	if ( total ) {
		GLbitfield access = GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT;

		access |= ns.offset == 0 ? GL_MAP_INVALIDATE_BUFFER_BIT : GL_MAP_INVALIDATE_RANGE_BIT;
		NS_BindReal( ns.buffer );
		out = glMapBufferRange( GL_ARRAY_BUFFER_ARB, ns.offset, total, access );
		if ( !out ) {
			total = 0;
		} else {
			GLintptr	offset = ns.offset;

			for ( slot = 0; slot < NS_SLOTS; slot++ ) {
				nv2aStreamArray_t *a = &ns.arrays[slot];

				if ( !copyBytes[slot] ) {
					continue;
				}
				Com_Memcpy( out, a->pointer, ( a->stride ? a->stride : NS_ElementBytes( a ) ) * ( count - 1 ) +
					NS_ElementBytes( a ) );
				a->copyBatch = NS_BatchOwned( a->pointer ) ? ns.batch : 0;
				a->copyLap = ns.lap;
				a->copyPointer = a->pointer;
				a->copyStride = a->stride ? a->stride : NS_ElementBytes( a );
				a->copyCount = count;
				a->copyOffset = offset;
				out += copyBytes[slot];
				offset += copyBytes[slot];
			}
			glUnmapBuffer( GL_ARRAY_BUFFER_ARB );
			ns.offset = ( offset + 127 ) & ~127;
		}
	}

	for ( slot = 0; slot < NS_SLOTS; slot++ ) {
		nv2aStreamArray_t *a = &ns.arrays[slot];

		if ( !a->enabled ) {
			continue;
		}
		if ( a->buffer || !a->pointer ) {
			NS_PointReal( slot, a->buffer, a->pointer, a->stride );
		} else if ( total && inside[slot] >= 0 ) {
			const nv2aStreamArray_t *o = &ns.arrays[inside[slot]];

			a->copyBatch = o->copyBatch;
			a->copyLap = o->copyLap;
			a->copyPointer = a->pointer;
			a->copyStride = o->copyStride;
			a->copyCount = o->copyCount;
			a->copyOffset = o->copyOffset + ( a->pointer - o->pointer );
			NS_PointReal( slot, ns.buffer, (const byte *)NULL + a->copyOffset, a->copyStride );
		} else if ( total && ( copyBytes[slot] || reuse[slot] ) ) {
			NS_PointReal( slot, ns.buffer, (const byte *)NULL + a->copyOffset, a->copyStride );
		} else if ( reuse[slot] ) {
			NS_PointReal( slot, ns.buffer, (const byte *)NULL + a->copyOffset, a->copyStride );
		} else {
			NS_PointReal( slot, 0, a->pointer, a->stride );
		}
	}
	// (the GL left with the renderer's binding: what it binds or makes next is where it expects)
	NS_BindReal( ns.arrayBuffer );
}

/*
=============================================================

DRAWS BY KIND (r_drawStats N: a line every N seconds)

=============================================================
*/
int	nv2a_drawTag;
int	nv2a_drawStage = -1;

enum { DK_WORLD_BUMP, DK_WORLD_FIRST, DK_WORLD_LATER, DK_WORLD_MERGED, DK_WORLD_TRANSLUCENT, DK_MODEL_FIRST,
	DK_MODEL_LATER, DK_MODEL_TRANSLUCENT, DK_DLIGHT, DK_FOG, DK_SKY, DK_2D, DK_OTHER, DK_KINDS };
static const char *nv2aDrawKindNames[DK_KINDS] = { "world bump", "world 1st stage", "world later stages",
	"world merged", "world translucent", "model 1st stage", "model later stages", "model translucent", "dlights", "fog",
	"sky", "2D", "other" };
// the shaders behind the world's later-stage and first-stage draws, for r_drawStats 2 and up; r_drawStats 3 and up,
// behind every kind but the 2D ones (the most drawn of each kind, in nv2aDrawKindShaders), and 4 the 2D ones too
#define DRAWSTATS_SHADERS	64
static struct {
	const shader_t	*shader;
	int				later, first;
} nv2aDrawShaders[DRAWSTATS_SHADERS];
#define DRAWSTATS_KIND_SHADERS	160
static struct {
	const shader_t	*shader;
	int				kind, draws;
} nv2aDrawKindShaders[DRAWSTATS_KIND_SHADERS];

static void NV2A_CountShader( int kind ) {
	int	i;

	if ( r_drawStats->integer >= 3 && tess.shader && ( kind != DK_2D || r_drawStats->integer >= 4 ) ) {
		for ( i = 0; i < DRAWSTATS_KIND_SHADERS && nv2aDrawKindShaders[i].shader &&
			( nv2aDrawKindShaders[i].shader != tess.shader || nv2aDrawKindShaders[i].kind != kind ); i++ ) {
		}
		if ( i < DRAWSTATS_KIND_SHADERS ) {
			nv2aDrawKindShaders[i].shader = tess.shader;
			nv2aDrawKindShaders[i].kind = kind;
			nv2aDrawKindShaders[i].draws++;
		}
	}
	if ( r_drawStats->integer < 2 || !tess.shader || ( kind != DK_WORLD_LATER && kind != DK_WORLD_FIRST ) ) {
		return;
	}
	for ( i = 0; i < DRAWSTATS_SHADERS && nv2aDrawShaders[i].shader && nv2aDrawShaders[i].shader != tess.shader; i++ ) {
	}
	if ( i == DRAWSTATS_SHADERS ) {
		return;
	}
	nv2aDrawShaders[i].shader = tess.shader;
	if ( kind == DK_WORLD_LATER ) {
		nv2aDrawShaders[i].later++;
	} else {
		nv2aDrawShaders[i].first++;
	}
}

static struct {
	int		draws[DK_KINDS];
	int		batches[2];		// world, entities
	int		frames;
	int		lastReport;
} nv2aDrawStats;

static int NV2A_DrawKind( void ) {
	qboolean	model = backEnd.currentEntity && backEnd.currentEntity != &tr.worldEntity;

	if ( backEnd.projection2D ) {
		return DK_2D;
	}
	switch ( nv2a_drawTag ) {
	case DRAWTAG_DLIGHT: return DK_DLIGHT;
	case DRAWTAG_FOG: return DK_FOG;
	case DRAWTAG_SKY: return DK_SKY;
	case DRAWTAG_FUSED: return DK_WORLD_MERGED;
	default: break;
	}
	if ( nv2a_lightPass ) {
		return DK_DLIGHT;
	}
	if ( !tess.shader ) {
		return DK_OTHER;
	}
	if ( tess.shader->sort > SS_OPAQUE ) {
		return model ? DK_MODEL_TRANSLUCENT : DK_WORLD_TRANSLUCENT;
	}
	if ( model ) {
		return nv2a_drawStage > 0 ? DK_MODEL_LATER : DK_MODEL_FIRST;
	}
	if ( nv2a_bumpDraw ) {
		return DK_WORLD_BUMP;
	}
	return nv2a_drawStage > 0 ? DK_WORLD_LATER : DK_WORLD_FIRST;
}

void NV2A_CountBatch( void ) {
	if ( r_drawStats->integer && tess.numIndexes && !backEnd.projection2D ) {
		nv2aDrawStats.batches[backEnd.currentEntity && backEnd.currentEntity != &tr.worldEntity]++;
	}
}

static void NV2A_ReportDraws( void ) {
	int		now = ri.Milliseconds(), kind, total = 0;
	char	line[1024];

	if ( !r_drawStats->integer ) {
		return;
	}
	nv2aDrawStats.frames++;
	if ( !nv2aDrawStats.lastReport ) {
		nv2aDrawStats.lastReport = now;
	}
	if ( now - nv2aDrawStats.lastReport < r_drawStats->integer * 1000 ) {
		return;
	}
	for ( kind = 0; kind < DK_KINDS; kind++ ) {
		total += nv2aDrawStats.draws[kind];
	}
	Com_sprintf( line, sizeof( line ), "draws a frame: %.1f (world batches %.1f, entity batches %.1f):",
		(float)total / nv2aDrawStats.frames, (float)nv2aDrawStats.batches[0] / nv2aDrawStats.frames,
		(float)nv2aDrawStats.batches[1] / nv2aDrawStats.frames );
	for ( kind = 0; kind < DK_KINDS; kind++ ) {
		if ( nv2aDrawStats.draws[kind] ) {
			Q_strcat( line, sizeof( line ), va( " %s %.1f,", nv2aDrawKindNames[kind],
				(float)nv2aDrawStats.draws[kind] / nv2aDrawStats.frames ) );
		}
	}
	ri.Printf( PRINT_ALL, "%s\n", line );
	if ( r_drawStats->integer >= 2 ) {
		int	i;

		for ( i = 0; i < DRAWSTATS_SHADERS && nv2aDrawShaders[i].shader; i++ ) {
			const shader_t *sh = nv2aDrawShaders[i].shader;

			if ( nv2aDrawShaders[i].later * 10 >= nv2aDrawStats.frames || nv2aDrawShaders[i].first * 4 >= nv2aDrawStats.frames ) {
				ri.Printf( PRINT_ALL, "  draws a frame by %s: 1st %.1f, later %.1f (passes %d, bump %d, static %d, iterator %s)\n",
					sh->name, (float)nv2aDrawShaders[i].first / nv2aDrawStats.frames,
					(float)nv2aDrawShaders[i].later / nv2aDrawStats.frames, sh->numUnfoggedPasses, sh->bumpImage != NULL,
					NV2A_BatchIsStatic( sh, 0 ), sh->optimalStageIteratorFunc == RB_StageIteratorGeneric ? "generic" : "fast" );
			}
		}
		Com_Memset( nv2aDrawShaders, 0, sizeof( nv2aDrawShaders ) );
	}
	if ( r_drawStats->integer >= 3 ) {
		int	i;

		for ( i = 0; i < DRAWSTATS_KIND_SHADERS && nv2aDrawKindShaders[i].shader; i++ ) {
			if ( nv2aDrawKindShaders[i].draws * 2 >= nv2aDrawStats.frames ) {
				ri.Printf( PRINT_ALL, "  %s by %s: %.1f a frame (passes %d, sort %g)\n",
					nv2aDrawKindNames[nv2aDrawKindShaders[i].kind], nv2aDrawKindShaders[i].shader->name,
					(float)nv2aDrawKindShaders[i].draws / nv2aDrawStats.frames,
					nv2aDrawKindShaders[i].shader->numUnfoggedPasses, nv2aDrawKindShaders[i].shader->sort );
			}
		}
		Com_Memset( nv2aDrawKindShaders, 0, sizeof( nv2aDrawKindShaders ) );
	}
	Com_Memset( &nv2aDrawStats, 0, sizeof( nv2aDrawStats ) );
	nv2aDrawStats.lastReport = now;
}

void NV2A_DrawRangeElements( GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const GLvoid *indices ) {
	int			slot, stray = 0;
	static int	strayReports;

	if ( r_drawStats->integer ) {
		int kind = NV2A_DrawKind();

		nv2aDrawStats.draws[kind]++;
		NV2A_CountShader( kind );
	}
	// A draw past SHADER_MAX_VERTEXES reads the world's vertex buffer: an array in client memory left on for it
	// would be read that far by the GL, past any array of the renderer's (a bug check on the 1.6). It is named
	// and left out of that draw.
	if ( end >= SHADER_MAX_VERTEXES ) {
		for ( slot = 0; slot < NS_SLOTS; slot++ ) {
			nv2aStreamArray_t *a = &ns.arrays[slot];

			if ( a->enabled && !a->buffer ) {
				stray |= 1 << slot;
				if ( strayReports < 20 ) {
					strayReports++;
					ri.Printf( PRINT_WARNING, "NV2A: draw of vertices %u-%u with array %d in client memory (%p, stride %d, "
						"size %d): shader %s, kind %d, tag %d, stage %d\n", start, end, slot, (const void *)a->pointer,
						a->stride, a->size, tess.shader ? tess.shader->name : "?", NV2A_DrawKind(), nv2a_drawTag,
						nv2a_drawStage );
				}
				a->enabled = qfalse;
				NS_PointReal( slot, a->buffer, a->pointer, a->stride );
				if ( slot == NS_TANGENT ) {
					glDisableVertexAttribArrayARB( NS_TANGENT_ATTRIB );
				} else {
					if ( slot >= NS_TEX0 && slot <= NS_TEX3 ) {
						NS_RealClientUnit( slot - NS_TEX0 );
					}
					glDisableClientState( slot == NS_VERTEX ? GL_VERTEX_ARRAY : slot == NS_NORMAL ? GL_NORMAL_ARRAY :
						slot == NS_COLOR ? GL_COLOR_ARRAY : GL_TEXTURE_COORD_ARRAY );
				}
			}
		}
	}
	if ( ns.on ) {
		NS_Stream( end );
	} else {
		int slot;

		for ( slot = 0; slot < NS_SLOTS; slot++ ) {
			if ( ns.arrays[slot].enabled ) {
				NS_PointReal( slot, ns.arrays[slot].buffer, ns.arrays[slot].pointer, ns.arrays[slot].stride );
			}
		}
		NS_BindReal( ns.arrayBuffer );
	}
	glDrawRangeElements( mode, start, end, count, type, indices );
	for ( slot = 0; stray && slot < NS_SLOTS; slot++ ) {
		if ( stray & ( 1 << slot ) ) {
			ns.arrays[slot].enabled = qtrue;
			if ( slot == NS_TANGENT ) {
				glEnableVertexAttribArrayARB( NS_TANGENT_ATTRIB );
			} else {
				if ( slot >= NS_TEX0 && slot <= NS_TEX3 ) {
					NS_RealClientUnit( slot - NS_TEX0 );
				}
				glEnableClientState( slot == NS_VERTEX ? GL_VERTEX_ARRAY : slot == NS_NORMAL ? GL_NORMAL_ARRAY :
					slot == NS_COLOR ? GL_COLOR_ARRAY : GL_TEXTURE_COORD_ARRAY );
			}
		}
	}
}
