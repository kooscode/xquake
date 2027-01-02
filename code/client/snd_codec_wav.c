/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2005 Stuart Dalton (badcdev@gmail.com)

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

#include "client.h"
#include "snd_codec.h"

/*
=================
FGetLittleLong
=================
*/
static int FGetLittleLong( fileHandle_t f ) {
	int		v;

	FS_Read( &v, sizeof(v), f );

	return LittleLong( v);
}

/*
=================
FGetLittleShort
=================
*/
static short FGetLittleShort( fileHandle_t f ) {
	short	v;

	FS_Read( &v, sizeof(v), f );

	return LittleShort( v);
}

/*
=================
S_ReadChunkInfo
=================
*/
static int S_ReadChunkInfo(fileHandle_t f, char *name)
{
	int len, r;

	name[4] = 0;

	r = FS_Read(name, 4, f);
	if(r != 4)
		return -1;

	len = FGetLittleLong(f);
	if( len < 0 ) {
		Com_Printf( S_COLOR_YELLOW "WARNING: Negative chunk length\n" );
		return -1;
	}

	return len;
}

/*
=================
S_FindRIFFChunk

Returns the length of the data in the chunk, or -1 if not found
=================
*/
static int S_FindRIFFChunk( fileHandle_t f, char *chunk ) {
	char	name[5];
	int		len;

	while( ( len = S_ReadChunkInfo(f, name) ) >= 0 )
	{
		// If this is the right chunk, return
		if( !Q_strncmp( name, chunk, 4 ) )
			return len;

		len = PAD( len, 2 );

		// Not the right chunk - skip it
		FS_Seek( f, len, FS_SEEK_CUR );
	}

	return -1;
}

/*
=================
S_ByteSwapRawSamples
=================
*/
static void S_ByteSwapRawSamples( int samples, int width, int s_channels, const byte *data ) {
	int		i;

	if ( width != 2 ) {
		return;
	}
	if ( LittleShort( 256 ) == 256 ) {
		return;
	}

	if ( s_channels == 2 ) {
		samples <<= 1;
	}
	for ( i = 0 ; i < samples ; i++ ) {
		((short *)data)[i] = LittleShort( ((short *)data)[i] );
	}
}

#ifdef XODK
/*
Xbox ADPCM (format tag 0x0069), which misc/xodk/make_assets.py makes of the
sounds: blocks of 36 bytes for 64 samples of a channel, a header of 4 bytes (the
first sample, the step's index) and 63 differences of 4 bits in 32 bytes. In
stereo the channels' headers, then 4 bytes of each in turn. The APU plays it as
it is; S_DecodeXboxAdpcm is for the software mixer (s_hardwareVoices 0). Its
blocks may be at the end of the memory the samples go to.
*/
#define WAV_FORMAT_XBOX_ADPCM	0x0069
#define XBOX_ADPCM_BLOCK		36
#define XBOX_ADPCM_SAMPLES		64

static void S_DecodeXboxAdpcm( const byte *in, int blocks, int channels, short *out ) {
	static const short	steps[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
		118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
		1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
		6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
		32767 };
	static const signed char	indexes[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
	byte	copy[XBOX_ADPCM_BLOCK * 2];
	int		block, channel, i;

	for ( block = 0; block < blocks; block++, in += XBOX_ADPCM_BLOCK * channels, out += XBOX_ADPCM_SAMPLES * channels ) {
		Com_Memcpy( copy, in, XBOX_ADPCM_BLOCK * channels );
		for ( channel = 0; channel < channels; channel++ ) {
			const byte	*header = copy + 4 * channel;
			int			sample = (short)( header[0] | header[1] << 8 );
			int			index = header[2] > 88 ? 88 : header[2];

			out[channel] = sample;
			for ( i = 0; i < XBOX_ADPCM_SAMPLES - 1; i++ ) {
				int		code = copy[4 * channels + ( i >> 3 ) * 4 * channels + 4 * channel + ( ( i & 7 ) >> 1 )];
				int		step = steps[index], difference = step >> 3;

				code = i & 1 ? code >> 4 : code & 15;
				if ( code & 1 ) {
					difference += step >> 2;
				}
				if ( code & 2 ) {
					difference += step >> 1;
				}
				if ( code & 4 ) {
					difference += step;
				}
				sample += code & 8 ? -difference : difference;
				sample = sample < -32768 ? -32768 : sample > 32767 ? 32767 : sample;
				index += indexes[code & 7];
				index = index < 0 ? 0 : index > 88 ? 88 : index;
				out[( i + 1 ) * channels + channel] = sample;
			}
		}
	}
}
#endif

/*
=================
S_ReadRIFFHeader
=================
*/
static qboolean S_ReadRIFFHeader(fileHandle_t file, snd_info_t *info)
{
	char dump[16];
	int bits;
	int fmtlen = 0;
	int format;

	// skip the riff wav header
	FS_Read(dump, 12, file);

	// Scan for the format chunk
	if((fmtlen = S_FindRIFFChunk(file, "fmt ")) < 0)
	{
		Com_Printf( S_COLOR_RED "ERROR: Couldn't find \"fmt\" chunk\n");
		return qfalse;
	}

	// Save the parameters
	format = FGetLittleShort(file);
	info->channels = FGetLittleShort(file);
	info->rate = FGetLittleLong(file);
	FGetLittleLong(file);
	FGetLittleShort(file);
	bits = FGetLittleShort(file);

#ifdef XODK
	info->adpcm = format == WAV_FORMAT_XBOX_ADPCM;
	if( info->adpcm )
	{
		if( info->channels < 1 || info->channels > 2 )
		{
			Com_Printf( S_COLOR_RED "ERROR: Xbox ADPCM of %d channels\n", info->channels );
			return qfalse;
		}
		bits = 16;	// of the samples it holds
	}
#else
	(void)format;
#endif

	if( bits < 8 )
	{
	  Com_Printf( S_COLOR_RED "ERROR: Less than 8 bit sound is not supported\n");
	  return qfalse;
	}

	info->width = bits / 8;
	info->dataofs = 0;

	// Skip the rest of the format chunk if required
	if(fmtlen > 16)
	{
		fmtlen -= 16;
		FS_Seek( file, fmtlen, FS_SEEK_CUR );
	}

	// Scan for the data chunk
	if( (info->size = S_FindRIFFChunk(file, "data")) < 0)
	{
		Com_Printf( S_COLOR_RED "ERROR: Couldn't find \"data\" chunk\n");
		return qfalse;
	}
	info->samples = (info->size / info->width) / info->channels;
#ifdef XODK
	if( info->adpcm )
	{
		int blocks = info->size / (XBOX_ADPCM_BLOCK * info->channels);

		info->size = blocks * XBOX_ADPCM_BLOCK * info->channels;
		info->samples = blocks * XBOX_ADPCM_SAMPLES;
	}
#endif

	return qtrue;
}

// WAV codec
snd_codec_t wav_codec =
{
	"wav",
	S_WAV_CodecLoad,
	S_WAV_CodecOpenStream,
	S_WAV_CodecReadStream,
	S_WAV_CodecCloseStream,
	NULL
};

/*
=================
S_WAV_CodecLoad
=================
*/
void *S_WAV_CodecLoad(const char *filename, snd_info_t *info)
{
	fileHandle_t file;
	void *buffer;
#ifdef XODK
	byte *blocks;
	int size;
	qboolean decode;
#endif

	// Try to open the file
	FS_FOpenFileRead(filename, &file, qtrue);
	if(!file)
	{
		return NULL;
	}

	// Read the RIFF header
	if(!S_ReadRIFFHeader(file, info))
	{
		FS_FCloseFile(file);
		Com_Printf( S_COLOR_RED "ERROR: Incorrect/unsupported format in \"%s\"\n",
				filename);
		return NULL;
	}

	// Allocate some memory
#ifdef XODK
	decode = info->adpcm && !S_APU_Active();
	size = decode ? info->samples * info->channels * (int)sizeof( short ) : info->size;
	buffer = Hunk_AllocateTempMemory(size);
#else
	buffer = Hunk_AllocateTempMemory(info->size);
#endif
	if(!buffer)
	{
		FS_FCloseFile(file);
		Com_Printf( S_COLOR_RED "ERROR: Out of memory reading \"%s\"\n",
				filename);
		return NULL;
	}

	// Read, byteswap
#ifdef XODK
	blocks = (byte *)buffer + size - info->size;	// (at the end of the memory the samples will fill)
	FS_Read(blocks, info->size, file);
#else
	FS_Read(buffer, info->size, file);
#endif
#ifdef XODK
	if(!info->adpcm)
#endif
	S_ByteSwapRawSamples(info->samples, info->width, info->channels, (byte *)buffer);

	// Close and return
	FS_FCloseFile(file);
#ifdef XODK
	if( decode )
	{
		S_DecodeXboxAdpcm( blocks, info->samples / XBOX_ADPCM_SAMPLES, info->channels, buffer );
		info->adpcm = qfalse;
		info->size = size;
	}
#endif
	return buffer;
}

/*
=================
S_WAV_CodecOpenStream
=================
*/
snd_stream_t *S_WAV_CodecOpenStream(const char *filename)
{
	snd_stream_t *rv;

	// Open
	rv = S_CodecUtilOpen(filename, &wav_codec);
	if(!rv)
		return NULL;

	// Read the RIFF header
	if(!S_ReadRIFFHeader(rv->file, &rv->info)
#ifdef XODK
		|| rv->info.adpcm	// (make_assets.py leaves music as it is)
#endif
		)
	{
		S_CodecUtilClose(&rv);
		return NULL;
	}

	return rv;
}

/*
=================
S_WAV_CodecCloseStream
=================
*/
void S_WAV_CodecCloseStream(snd_stream_t *stream)
{
	S_CodecUtilClose(&stream);
}

/*
=================
S_WAV_CodecReadStream
=================
*/
int S_WAV_CodecReadStream(snd_stream_t *stream, int bytes, void *buffer)
{
	int remaining = stream->info.size - stream->pos;
	int samples;

	if(remaining <= 0)
		return 0;
	if(bytes > remaining)
		bytes = remaining;
	stream->pos += bytes;
	samples = (bytes / stream->info.width) / stream->info.channels;
	FS_Read(buffer, bytes, stream->file);
	S_ByteSwapRawSamples(samples, stream->info.width, stream->info.channels, buffer);
	return bytes;
}
