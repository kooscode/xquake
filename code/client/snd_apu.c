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
=============================================================================

SOUND EFFECTS ON THE XBOX'S APU VOICES

Quake picks a channel for every sound it starts and works out each channel's
left and right volume every frame, as it always has. Here each channel and each
looping sound plays on a voice of an XODK voice pool, which the APU mixes, and
its gain and pan follow those volumes every frame: the software mixer is left
with the music and the raw streams. A sound is kept whole, as Xbox ADPCM (which
the APU decodes) or 16-bit, at its own rate, within com_soundMegs (the old chunk memory is not allocated); the sounds
used longest ago and playing on no voice are freed to make room.

s_hardwareVoices 0 (latched) keeps the software mixer for everything.

=============================================================================
*/

#ifdef XODK

#include "snd_local.h"
#include "snd_codec.h"
#include <xodk/audio/voice_pool.h>

#define APU_POOL_VOICES		96
#define APU_LOOP_VOICES		32

typedef struct {
	sfx_t		*sfx;
	unsigned	voice, play;
	int			seenFrame;
	qboolean	on;
	float		pitch;		// the pitch last set (1 as started)
} apuLoop_t;

static struct {
	qboolean				active;
	xodk_audio_voice_pool	*pool;
	int						budget, used;	// bytes of sound kept
	apuLoop_t				loops[APU_LOOP_VOICES];
	sfx_t					*voiceSfx[XODK_AUDIO_MAX_POOL_VOICES];	// the sound each voice was last given
	int						frame;
	int						started, noData, refused, lost, stopped;	// for s_apuStats
	float					gainSum;
	int						gains;
} apu;

static cvar_t	*s_hardwareVoices, *s_apuStats;
static qboolean	s_apuNoRoom;	// the last S_APU_LoadSound failed for lack of room, not for the file

qboolean S_APU_LoadFailedForRoom( void ) {
	return s_apuNoRoom;
}

extern sfx_t	s_knownSfx[];
extern int		s_numSfx;

qboolean S_APU_Active( void ) {
	return apu.active;
}

qboolean S_APU_Init( void ) {
	xodk_audio_result	result;
	cvar_t				*megs;

	s_hardwareVoices = Cvar_Get( "s_hardwareVoices", "1", CVAR_ARCHIVE | CVAR_LATCH );
	s_apuStats = Cvar_Get( "s_apuStats", "0", 0 );
	if ( !s_hardwareVoices->integer || apu.active ) {
		return apu.active;
	}
	result = xodk_audio_acquire();
	if ( result != XODK_AUDIO_SUCCESS ) {
		Com_Printf( "S_APU_Init: no APU (%s): sound effects are mixed in software\n", xodk_audio_describe_result( result ) );
		return qfalse;
	}
	apu.pool = xodk_audio_create_voice_pool( APU_POOL_VOICES, XODK_AUDIO_POOL_FULL_STOP_OLDEST, &result );
	if ( !apu.pool ) {
		Com_Printf( "S_APU_Init: no voice pool (%s): sound effects are mixed in software\n", xodk_audio_describe_result( result ) );
		xodk_audio_release();
		return qfalse;
	}
	// the same budget the chunk memory had: com_soundMegs x 1536 chunks
	megs = Cvar_Get( "com_soundMegs", "1", CVAR_LATCH | CVAR_ARCHIVE );
	apu.budget = ( megs->integer > 0 ? megs->integer : 1 ) * 1536 * sizeof( sndBuffer );
	apu.used = 0;
	Com_Memset( apu.loops, 0, sizeof( apu.loops ) );
	Com_Memset( apu.voiceSfx, 0, sizeof( apu.voiceSfx ) );
	apu.active = qtrue;
	Com_Printf( "Sound effects on %d APU voices, %d KB of sounds kept\n", APU_POOL_VOICES, apu.budget / 1024 );
	return qtrue;
}

static void S_APU_FreeSound( sfx_t *sfx ) {
	if ( sfx->apuSamples ) {
		free( sfx->apuSamples );
		apu.used -= sfx->apuBytes;
		sfx->apuSamples = NULL;
		sfx->apuBytes = 0;
	}
	sfx->inMemory = qfalse;
}

void S_APU_Shutdown( void ) {
	int	i;

	if ( !apu.active ) {
		return;
	}
	xodk_audio_destroy_voice_pool( apu.pool );	// (stops the voices and waits for them)
	apu.pool = NULL;
	for ( i = 0; i < s_numSfx; i++ ) {
		S_APU_FreeSound( &s_knownSfx[i] );
	}
	xodk_audio_release();
	apu.active = qfalse;
}

// The voice playing a pool sound, or NULL once it has finished or was given to another sound.
static xodk_audio_voice *S_APU_VoiceOf( unsigned voice, unsigned play ) {
	xodk_audio_pool_sound	sound;
	xodk_audio_voice		*v;

	sound.voice = voice;
	sound.play = play;
	v = xodk_audio_get_pool_sound_voice( apu.pool, sound );
	if ( v && xodk_audio_get_voice_state( v ) == XODK_AUDIO_STOPPED ) {
		return NULL;
	}
	return v;
}

// Whether a voice still plays the sound (it may not be freed then): also after Quake freed its channel, whose
// clock runs ahead of what is heard.
static qboolean S_APU_SoundPlaying( const sfx_t *sfx ) {
	unsigned	i, count = xodk_audio_get_pool_voice_count( apu.pool );

	for ( i = 0; i < count && i < XODK_AUDIO_MAX_POOL_VOICES; i++ ) {
		xodk_audio_voice *v;

		if ( apu.voiceSfx[i] != sfx ) {
			continue;
		}
		v = xodk_audio_get_pool_voice( apu.pool, i );
		if ( v && xodk_audio_get_voice_state( v ) != XODK_AUDIO_STOPPED ) {
			return qtrue;
		}
	}
	return qfalse;
}

qboolean S_APU_FreeOldestSound( void ) {
	int		i, oldest = 0x7fffffff, chosen = -1;
	sfx_t	*sfx;

	for ( i = 1; i < s_numSfx; i++ ) {
		sfx = &s_knownSfx[i];
		if ( sfx->apuSamples && sfx->lastTimeUsed < oldest && !S_APU_SoundPlaying( sfx ) ) {
			oldest = sfx->lastTimeUsed;
			chosen = i;
		}
	}
	if ( chosen < 0 ) {
		return qfalse;
	}
	Com_DPrintf( "S_APU_FreeOldestSound: freeing sound %s\n", s_knownSfx[chosen].soundName );
	S_APU_FreeSound( &s_knownSfx[chosen] );
	return qtrue;
}

// Room for bytes more of sound, freeing sounds not playing; qfalse when it cannot be made.
static qboolean S_APU_MakeRoom( int bytes ) {
	while ( apu.used + bytes > apu.budget ) {
		if ( !S_APU_FreeOldestSound() ) {
			return qfalse;
		}
	}
	return qtrue;
}

qboolean S_APU_LoadSound( sfx_t *sfx, const snd_info_t *info, const byte *data ) {
	int		frames = info->samples, channels = info->channels, bytes, i;
	void	*samples;

	s_apuNoRoom = qfalse;
	if ( channels < 1 || channels > 2 || ( info->width != 1 && info->width != 2 ) || frames <= 0 ) {
		return qfalse;
	}
	// (a copy loaded before goes first: it would be lost to the budget otherwise)
	if ( sfx->apuSamples ) {
		free( sfx->apuSamples );
		apu.used -= sfx->apuBytes;
		sfx->apuSamples = NULL;
		sfx->apuBytes = 0;
	}
	bytes = info->adpcm ? info->size : frames * channels * (int)sizeof( short );
	if ( !S_APU_MakeRoom( bytes ) ) {
		s_apuNoRoom = qtrue;
		Com_DPrintf( S_COLOR_YELLOW "S_APU_LoadSound: no room for %s\n", sfx->soundName );
		return qfalse;
	}
	samples = malloc( bytes );
	if ( !samples ) {
		return qfalse;
	}
	data += info->dataofs;
	if ( info->adpcm || info->width == 2 ) {
		Com_Memcpy( samples, data, bytes );
	} else {
		for ( i = 0; i < frames * channels; i++ ) {
			( (short *)samples )[i] = ( (int)data[i] - 128 ) << 8;
		}
	}
	sfx->apuSamples = samples;
	sfx->apuBytes = bytes;
	sfx->apuRate = info->rate;
	sfx->apuAdpcm = info->adpcm;
	sfx->soundChannels = channels;
	sfx->soundData = NULL;
	sfx->soundCompressionMethod = 0;
	// the length in the mixer's samples, which still times the channels
	sfx->soundLength = (int)( (long long)frames * dma.speed / info->rate );
	apu.used += bytes;
	return qtrue;
}

void S_APU_DefaultSound( sfx_t *sfx ) {
	int	i;

	if ( !S_APU_MakeRoom( 512 * sizeof( short ) ) ) {
		return;
	}
	sfx->apuSamples = malloc( 512 * sizeof( short ) );
	if ( !sfx->apuSamples ) {
		return;
	}
	for ( i = 0; i < 512; i++ ) {
		( (short *)sfx->apuSamples )[i] = i;
	}
	sfx->apuBytes = 512 * sizeof( short );
	sfx->apuRate = dma.speed;
	sfx->apuAdpcm = qfalse;
	sfx->soundChannels = 1;
	sfx->soundLength = 512;
	apu.used += sfx->apuBytes;
}

// Quake's left and right volumes (0-255) as the pool's gain and pan.
static void S_APU_GainAndPan( int left, int right, float *gain, float *pan ) {
	float	volume = s_volume->value;
	int		louder = left > right ? left : right;

	if ( louder <= 0 ) {
		*gain = 0.0f;
		*pan = 0.0f;
		return;
	}
	*gain = louder / 255.0f * volume;
	*pan = left >= right ? (float)right / left - 1.0f : 1.0f - (float)left / right;
}

static qboolean S_APU_Play( sfx_t *sfx, qboolean looping, int left, int right, unsigned *voice, unsigned *play ) {
	xodk_audio_sound			sound;
	xodk_audio_play_parameters	parameters = xodk_audio_default_play_parameters();
	xodk_audio_pool_sound		started;
	uint32_t					number;
	float						gain, pan;

	if ( !sfx->inMemory ) {
		S_memoryLoad( sfx );
	}
	if ( !sfx->apuSamples ) {
		apu.noData++;
		return qfalse;
	}
	sound.buffer.data = sfx->apuSamples;
	sound.buffer.bytes = sfx->apuBytes;
	sound.format.sample_rate = sfx->apuRate;
	sound.format.channels = sfx->soundChannels;
	sound.format.bytes_per_sample = 2;
	sound.format.codec = sfx->apuAdpcm ? XODK_AUDIO_ADPCM : XODK_AUDIO_PCM;
	sound.format.type = XODK_AUDIO_STATIC_2D;
	S_APU_GainAndPan( left, right, &gain, &pan );
	// (the pool's later gains multiply this one: it starts at 1 and the gain is set at once)
	parameters.gain = 1.0f;
	parameters.pan = 0.0f;
	parameters.looping = looping;
	{
		xodk_audio_result r = xodk_audio_play_sound( apu.pool, &sound, &parameters, &number );

		if ( r != XODK_AUDIO_SUCCESS ) {
			if ( !apu.refused++ ) {
				Com_Printf( "S_APU_Play: %s refused: %s\n", sfx->soundName, xodk_audio_describe_result( r ) );
			}
			return qfalse;
		}
	}
	apu.started++;
	apu.gainSum += gain;
	apu.gains++;
	if ( number < XODK_AUDIO_MAX_POOL_VOICES ) {
		apu.voiceSfx[number] = sfx;
	}
	started = xodk_audio_get_pool_sound( apu.pool, number );
	xodk_audio_set_pool_sound_gain_and_pan( apu.pool, started, gain, pan );
	*voice = started.voice;
	*play = started.play;
	return qtrue;
}

static qboolean S_APU_SetGainAndPan( unsigned voice, unsigned play, int left, int right ) {
	xodk_audio_pool_sound	sound;
	float					gain, pan;

	sound.voice = voice;
	sound.play = play;
	S_APU_GainAndPan( left, right, &gain, &pan );
	return xodk_audio_set_pool_sound_gain_and_pan( apu.pool, sound, gain, pan ) == XODK_AUDIO_SUCCESS;
}

static void S_APU_Stop( unsigned voice, unsigned play ) {
	xodk_audio_voice *v = S_APU_VoiceOf( voice, play );

	if ( v ) {
		xodk_audio_stop_voice( v );
	}
}

void S_APU_StopChannel( channel_t *ch ) {
	if ( apu.active && ch->apuOn ) {
		apu.stopped++;
		S_APU_Stop( ch->apuVoice, ch->apuPlay );
		ch->apuOn = qfalse;
	}
}

void S_APU_StopAll( void ) {
	int	i;

	if ( !apu.active ) {
		return;
	}
	xodk_audio_stop_pool_voices( apu.pool );
	for ( i = 0; i < MAX_CHANNELS; i++ ) {
		s_channels[i].apuOn = qfalse;
	}
	Com_Memset( apu.loops, 0, sizeof( apu.loops ) );
}

/*
S_APU_Update

Once a frame, after the channels were spatialized (S_Respatialize) and the looping
sounds gathered: a voice for every channel started since, every channel's gain
and pan set again, a looping voice for every looping sound heard, and the looping
voices of sounds no longer heard stopped.
*/
void S_APU_Update( void ) {
	int			i, j;
	channel_t	*ch;

	if ( !apu.active ) {	// (S_Base_Update calls this only when the sound is started and not muted)
		return;
	}
	apu.frame++;

	for ( i = 0, ch = s_channels; i < MAX_CHANNELS; i++, ch++ ) {
		if ( !ch->thesfx ) {
			continue;
		}
		if ( !ch->apuOn ) {
			// a channel just started (or one whose voice the pool gave away: that one is not played again)
			if ( ch->startSample != START_SAMPLE_IMMEDIATE && ch->startSample + 2048 < s_paintedtime ) {
				continue;
			}
			ch->apuOn = S_APU_Play( ch->thesfx, qfalse, ch->leftvol, ch->rightvol, &ch->apuVoice, &ch->apuPlay );
			if ( !ch->apuOn ) {
				ch->startSample = 0;	// (gone: the channel is freed when its time is up)
			}
			continue;
		}
		if ( !S_APU_SetGainAndPan( ch->apuVoice, ch->apuPlay, ch->leftvol, ch->rightvol ) ) {
			ch->apuOn = qfalse;	// finished, or the pool gave its voice to a newer sound
			ch->startSample = 0;
			apu.lost++;
		}
	}

	// the looping sounds heard this frame, one voice for each sound (S_AddLoopSounds merged their entities)
	for ( i = 0, ch = loop_channels; i < numLoopChannels; i++, ch++ ) {
		apuLoop_t	*loop = NULL, *free = NULL;

		for ( j = 0; j < APU_LOOP_VOICES; j++ ) {
			if ( apu.loops[j].on && apu.loops[j].sfx == ch->thesfx ) {
				loop = &apu.loops[j];
				break;
			}
			if ( !apu.loops[j].on && !free ) {
				free = &apu.loops[j];
			}
		}
		if ( loop && !S_APU_SetGainAndPan( loop->voice, loop->play, ch->leftvol, ch->rightvol ) ) {
			loop->on = qfalse;	// the pool took its voice: started again below
			free = loop;
			loop = NULL;
		}
		if ( !loop ) {
			if ( !free ) {
				continue;
			}
			loop = free;
			loop->on = S_APU_Play( ch->thesfx, qtrue, ch->leftvol, ch->rightvol, &loop->voice, &loop->play );
			if ( !loop->on ) {
				continue;
			}
			loop->sfx = ch->thesfx;
			loop->pitch = 1.0f;
		}
		loop->seenFrame = apu.frame;
		// (Quake's doppler factor can be 0 or very large: a pitch the APU's voice takes, 0.5 to 2, only when it moves)
		if ( ch->doppler ) {
			float	pitch = ch->dopplerScale;

			if ( !( pitch >= 0.5f ) ) {
				pitch = 0.5f;
			} else if ( pitch > 2.0f ) {
				pitch = 2.0f;
			}
			if ( fabs( pitch - loop->pitch ) > 0.01f ) {
				xodk_audio_pool_sound	sound;
				xodk_audio_voice		*v;

				sound.voice = loop->voice;
				sound.play = loop->play;
				v = xodk_audio_get_pool_sound_voice( apu.pool, sound );
				if ( v && xodk_audio_set_pitch( v, pitch ) == XODK_AUDIO_SUCCESS ) {
					loop->pitch = pitch;
				}
			}
		}
	}
	for ( j = 0; j < APU_LOOP_VOICES; j++ ) {
		if ( apu.loops[j].on && apu.loops[j].seenFrame != apu.frame ) {
			S_APU_Stop( apu.loops[j].voice, apu.loops[j].play );
			apu.loops[j].on = qfalse;
		}
	}

	// s_apuStats N: every N seconds, the voices busy and the sounds kept
	if ( s_apuStats->integer > 0 ) {
		static int	lastReport, busyTotal, busyMost, frames;
		int			now = Com_Milliseconds(), busy = xodk_audio_count_busy_pool_voices( apu.pool );

		busyTotal += busy;
		busyMost = busy > busyMost ? busy : busyMost;
		frames++;
		if ( now - lastReport >= s_apuStats->integer * 1000 ) {
			Com_Printf( "APU voices: %.1f busy a frame (most %d), %d looping sounds, %d KB of sounds kept of %d KB; "
				"started %d (mean gain %.2f), no data %d, refused %d, ended early %d, cut by a new sound %d\n",
				(float)busyTotal / frames, busyMost, numLoopChannels, apu.used / 1024, apu.budget / 1024, apu.started,
				apu.gains ? apu.gainSum / apu.gains : 0.0f, apu.noData, apu.refused, apu.lost, apu.stopped );
			apu.started = apu.noData = apu.refused = apu.lost = apu.stopped = apu.gains = 0;
			apu.gainSum = 0;
			lastReport = now;
			busyTotal = busyMost = frames = 0;
		}
	}
}

#endif
