/*
 * Copyright (C) 2013-2026 Byron 3D Games Studio (www.b3dgs.com) Pierre-Alexandre (contact@b3dgs.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Decoder of AdLib music: turns a music file of one of the formats of AdPlug, held in memory, into
 * 16-bit signed stereo PCM, through an emulated OPL3 chip.
 *
 * The decoder opens no sound device and reads no file: the caller gives the bytes of the music and
 * of the companion files some formats need, reads the PCM and plays it. Each decoder is an
 * independent handle; one handle is used by one thread at a time. Different handles may be used by
 * different threads.
 */

#ifndef ADPLUG_DECODER_H_
#define ADPLUG_DECODER_H_

#include <stdint.h>

#if defined(_WIN32)
# define ADPLUG_DECODER_API __declspec(dllexport)
#elif defined(__GNUC__)
# define ADPLUG_DECODER_API __attribute__((visibility("default")))
#else
# define ADPLUG_DECODER_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Number of interleaved channels of the PCM: left then right. */
#define ADPLUG_DECODER_CHANNELS 2

/** Lowest output rate in Hz. */
#define ADPLUG_DECODER_RATE_MIN 8000

/** Highest output rate in Hz. */
#define ADPLUG_DECODER_RATE_MAX 96000

/** Nuked OPL3 emulator: the most accurate, the most expensive. */
#define ADPLUG_DECODER_EMULATOR_NUKED 0

/** DOSBox Woody OPL emulator: lighter, less accurate. */
#define ADPLUG_DECODER_EMULATOR_WOODY 1

/** Longest play of a subsong in milliseconds: a subsong that has not ended by then ends there. */
#define ADPLUG_DECODER_MAX_LENGTH 600000

/** Most files given to one decoder: the music and its companion files. */
#define ADPLUG_DECODER_MAX_FILES 16

/** Longest file name in bytes, without the terminating 0. */
#define ADPLUG_DECODER_MAX_NAME 255

/** A file held in memory. */
typedef struct adplug_decoder_file
{
    /** Its name: a file name with its extension (AdPlug detects some formats by it); a folder before it is ignored. */
    const char * name;
    /** Its bytes. */
    const void * data;
    /** The number of bytes, from 1. */
    int size;
} adplug_decoder_file_t;

/** An open music. */
typedef struct adplug_decoder adplug_decoder_t;

/**
 * Opens a music from memory and starts its first subsong.
 *
 * The first file is the music. The others are the companion files its format reads besides it, as
 * named by that format (for example insts.dat for KSM, standard.bnk for ROL): a player asking for a
 * file finds the one of the same name, letter case ignored, folders ignored. The data is copied: the
 * caller may free it after the call.
 *
 * The players are tried as AdPlug does: those of the extension of the music first, then all of them. A
 * music whose player reads past the end of its file or of a companion file is refused as truncated
 * (AdPlug itself would read zeros there): a sloppy file plays again once padded with zeros.
 *
 * @param files the music then its companion files.
 * @param count the number of files, 1 to ADPLUG_DECODER_MAX_FILES.
 * @param rate the output rate in Hz (ADPLUG_DECODER_RATE_MIN to ADPLUG_DECODER_RATE_MAX).
 * @param emulator ADPLUG_DECODER_EMULATOR_NUKED or ADPLUG_DECODER_EMULATOR_WOODY.
 * @param error a buffer receiving the reason of a failure, may be NULL.
 * @param error_size the size of error in bytes.
 * @return the decoder, NULL on failure.
 */
ADPLUG_DECODER_API adplug_decoder_t * adplug_decoder_open(const adplug_decoder_file_t * files, int count, int rate,
                                                          int emulator, char * error, int error_size);

/**
 * Gives the number of subsongs of the music.
 *
 * @param decoder the decoder.
 * @return the number of subsongs, from 1.
 */
ADPLUG_DECODER_API int adplug_decoder_subsongs(const adplug_decoder_t * decoder);

/**
 * Gives the output rate.
 *
 * @param decoder the decoder.
 * @return the rate in Hz.
 */
ADPLUG_DECODER_API int adplug_decoder_rate(const adplug_decoder_t * decoder);

/**
 * Gives the emulator.
 *
 * @param decoder the decoder.
 * @return ADPLUG_DECODER_EMULATOR_NUKED or ADPLUG_DECODER_EMULATOR_WOODY.
 */
ADPLUG_DECODER_API int adplug_decoder_emulator(const adplug_decoder_t * decoder);

/**
 * Gives the format of the music, as AdPlug names it (for example "LOUDNESS Sound System").
 *
 * @param decoder the decoder.
 * @return the format, never NULL, valid until the decoder is closed.
 */
ADPLUG_DECODER_API const char * adplug_decoder_format(const adplug_decoder_t * decoder);

/**
 * Starts a subsong from its beginning. Reading then gives this subsong only, once, and ends with it:
 * when its player reports the end of the song (most songs then loop to their start, which is not
 * played), or after ADPLUG_DECODER_MAX_LENGTH milliseconds.
 *
 * @param decoder the decoder.
 * @param subsong the subsong, from 1 to the number of subsongs.
 * @return 0 on success, -1 on failure (see adplug_decoder_error).
 */
ADPLUG_DECODER_API int adplug_decoder_play(adplug_decoder_t * decoder, int subsong);

/**
 * Decodes the next frames of the current subsong.
 *
 * @param decoder the decoder.
 * @param out the target, frames * ADPLUG_DECODER_CHANNELS samples.
 * @param frames the number of frames wanted.
 * @return the number of frames written, less than frames only at the end of the subsong (0 after it), -1
 *         on failure (see adplug_decoder_error).
 */
ADPLUG_DECODER_API int adplug_decoder_read(adplug_decoder_t * decoder, int16_t * out, int frames);

/**
 * Gives the length of one play of a subsong, as reading gives it, by running its player without sound.
 * The current subsong and its position are not changed.
 *
 * @param decoder the decoder.
 * @param subsong the subsong, from 1 to the number of subsongs.
 * @return the length in frames at the output rate, at most ADPLUG_DECODER_MAX_LENGTH milliseconds, -1 on
 *         failure (see adplug_decoder_error).
 */
ADPLUG_DECODER_API int64_t adplug_decoder_frames(adplug_decoder_t * decoder, int subsong);

/**
 * Gives the reason of the last failure.
 *
 * @param decoder the decoder.
 * @return the message, never NULL.
 */
ADPLUG_DECODER_API const char * adplug_decoder_error(const adplug_decoder_t * decoder);

/**
 * Releases a decoder. NULL is ignored.
 *
 * @param decoder the decoder.
 */
ADPLUG_DECODER_API void adplug_decoder_close(adplug_decoder_t * decoder);

/**
 * Gives the file extensions of the formats AdPlug plays, as it recognizes them in a file name.
 *
 * @return the extensions in lowercase, without their dot, separated by one space, sorted and without
 *         duplicates; a static text, never NULL.
 */
ADPLUG_DECODER_API const char * adplug_decoder_extensions(void);

/**
 * Gives the version of the decoder library and of AdPlug and libbinio.
 *
 * @return the version text.
 */
ADPLUG_DECODER_API const char * adplug_decoder_version(void);

#ifdef __cplusplus
}
#endif

#endif /* ADPLUG_DECODER_H_ */
