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
 * Test of the decoder on the test music of tools/make-test-tunes.py.
 *
 * Usage: adplug_decoder_test <folder of the test music>
 */

#include "adplug_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100
#define CHUNK 1000

static int failures = 0;

#define CHECK(condition) check((condition), #condition, __LINE__)

static void check(int condition, const char * text, int line)
{
    if (!condition)
    {
        fprintf(stderr, "line %d: failed: %s\n", line, text);
        failures++;
    }
}

static unsigned char * load(const char * folder, const char * name, int * size)
{
    char path[1024];
    FILE * file;
    unsigned char * data;
    long length;

    snprintf(path, sizeof(path), "%s/%s", folder, name);
    file = fopen(path, "rb");
    if (file == NULL)
    {
        fprintf(stderr, "cannot open %s\n", path);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    data = (unsigned char *) malloc((size_t) length);
    if (data == NULL || fread(data, 1, (size_t) length, file) != (size_t) length)
    {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fclose(file);
    *size = (int) length;
    return data;
}

/* Reads the current subsong to its end: the frames read, the peak in *peak, a checksum in *sum. */
static long long read_all(adplug_decoder_t * decoder, int * peak, unsigned long * sum)
{
    static int16_t pcm[CHUNK * ADPLUG_DECODER_CHANNELS];
    long long total = 0;
    int read;
    int i;

    *peak = 0;
    *sum = 0;
    while ((read = adplug_decoder_read(decoder, pcm, CHUNK)) > 0)
    {
        for (i = 0; i < read * ADPLUG_DECODER_CHANNELS; i++)
        {
            int value = pcm[i] < 0 ? -pcm[i] : pcm[i];
            if (value > *peak)
            {
                *peak = value;
            }
            *sum = *sum * 31 + (unsigned short) pcm[i];
        }
        total += read;
        if (read < CHUNK)
        {
            break;
        }
    }
    CHECK(read >= 0);
    CHECK(adplug_decoder_read(decoder, pcm, CHUNK) == 0);
    return total;
}

static void test_dro(const char * folder, int emulator)
{
    adplug_decoder_file_t file;
    adplug_decoder_t * decoder;
    char error[256];
    int peak;
    unsigned long sum;
    unsigned long again;
    long long frames;

    file.name = "music/tone.dro";
    file.data = load(folder, "tone.dro", &file.size);
    decoder = adplug_decoder_open(&file, 1, RATE, emulator, error, sizeof(error));
    free((void *) file.data);
    CHECK(decoder != NULL);
    if (decoder == NULL)
    {
        fprintf(stderr, "%s\n", error);
        return;
    }
    CHECK(adplug_decoder_subsongs(decoder) == 1);
    CHECK(adplug_decoder_rate(decoder) == RATE);
    CHECK(adplug_decoder_emulator(decoder) == emulator);
    CHECK(strstr(adplug_decoder_format(decoder), "DOSBox Raw OPL") != NULL);
    /* 1,020 ms of delays at 44,100 Hz. */
    CHECK(adplug_decoder_frames(decoder, 1) == 44982);
    frames = read_all(decoder, &peak, &sum);
    CHECK(frames == 44982);
    CHECK(peak > 1000);
    CHECK(adplug_decoder_play(decoder, 1) == 0);
    CHECK(read_all(decoder, &peak, &again) == 44982);
    if (emulator == ADPLUG_DECODER_EMULATOR_NUKED)
    {
        /* The emulator restarts from its reset state with the subsong. */
        CHECK(sum == again);
    }
    CHECK(adplug_decoder_play(decoder, 2) != 0);
    CHECK(adplug_decoder_play(decoder, 0) != 0);
    CHECK(strlen(adplug_decoder_error(decoder)) > 0);
    adplug_decoder_close(decoder);
}

/*
 * Reads the current subsong to its end by reads of a number of frames: a checksum of its PCM, and in *onset
 * the first frame that is not near silence (-1 if none).
 */
static unsigned long read_by(adplug_decoder_t * decoder, int chunk, long long * onset)
{
    static int16_t pcm[CHUNK * ADPLUG_DECODER_CHANNELS];
    unsigned long sum = 0;
    long long frame = 0;
    int read;
    int i;

    *onset = -1;
    while ((read = adplug_decoder_read(decoder, pcm, chunk)) > 0)
    {
        for (i = 0; i < read; i++, frame++)
        {
            const int left = pcm[i * ADPLUG_DECODER_CHANNELS];
            const int right = pcm[i * ADPLUG_DECODER_CHANNELS + 1];
            if (*onset < 0 && (abs(left) > 64 || abs(right) > 64))
            {
                *onset = frame;
            }
            sum = (sum * 31 + (unsigned short) left) * 31 + (unsigned short) right;
        }
    }
    CHECK(read == 0);
    return sum;
}

/*
 * The PCM does not depend on the size of the reads, and a note starts when the player writes it: within a
 * millisecond of the start of the music for the first note of tone.dro, with both emulators.
 */
static void test_timing(const char * folder, int emulator)
{
    static const int chunks[] = {CHUNK, 1, 7, 512};
    adplug_decoder_file_t file;
    adplug_decoder_t * decoder;
    char error[256];
    unsigned long first = 0;
    size_t i;

    file.name = "tone.dro";
    file.data = load(folder, "tone.dro", &file.size);
    decoder = adplug_decoder_open(&file, 1, RATE, emulator, error, sizeof(error));
    free((void *) file.data);
    CHECK(decoder != NULL);
    if (decoder == NULL)
    {
        fprintf(stderr, "%s\n", error);
        return;
    }
    for (i = 0; i < sizeof(chunks) / sizeof(chunks[0]); i++)
    {
        long long onset;
        unsigned long sum;

        CHECK(adplug_decoder_play(decoder, 1) == 0);
        sum = read_by(decoder, chunks[i], &onset);
        if (i == 0)
        {
            first = sum;
        }
        CHECK(sum == first);
        CHECK(onset >= 0 && onset < RATE / 1000);
    }
    adplug_decoder_close(decoder);
}

static void test_d00(const char * folder)
{
    adplug_decoder_file_t file;
    adplug_decoder_t * decoder;
    int peak;
    unsigned long sum;
    long long first;
    long long second;

    file.name = "tone.d00";
    file.data = load(folder, "tone.d00", &file.size);
    decoder = adplug_decoder_open(&file, 1, 22050, ADPLUG_DECODER_EMULATOR_NUKED, NULL, 0);
    free((void *) file.data);
    CHECK(decoder != NULL);
    if (decoder == NULL)
    {
        return;
    }
    CHECK(adplug_decoder_subsongs(decoder) == 2);
    first = adplug_decoder_frames(decoder, 1);
    second = adplug_decoder_frames(decoder, 2);
    CHECK(first > second);
    CHECK(second > 0);
    CHECK(adplug_decoder_frames(decoder, 3) == -1);
    CHECK(read_all(decoder, &peak, &sum) == first);
    CHECK(peak > 1000);
    CHECK(adplug_decoder_play(decoder, 2) == 0);
    CHECK(read_all(decoder, &peak, &sum) == second);
    CHECK(peak > 1000);
    adplug_decoder_close(decoder);
}

static void test_ksm(const char * folder)
{
    adplug_decoder_file_t files[2];
    adplug_decoder_t * decoder;
    char error[256];
    int peak;
    unsigned long sum;

    files[0].name = "tone.KSM";
    files[0].data = load(folder, "tone.ksm", &files[0].size);
    files[1].name = "INSTS.DAT";
    files[1].data = load(folder, "insts.dat", &files[1].size);

    /* The instruments are needed. */
    CHECK(adplug_decoder_open(files, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(strstr(error, "tone.KSM") != NULL);

    decoder = adplug_decoder_open(files, 2, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error));
    CHECK(decoder != NULL);
    if (decoder != NULL)
    {
        CHECK(strstr(adplug_decoder_format(decoder), "Ken Silverman") != NULL);
        CHECK(read_all(decoder, &peak, &sum) == adplug_decoder_frames(decoder, 1));
        CHECK(peak > 1000);
        adplug_decoder_close(decoder);
    }
    free((void *) files[0].data);
    free((void *) files[1].data);
}

static void test_truncated(const char * folder)
{
    adplug_decoder_file_t file;
    char error[256];

    /* The DRO player reads the register pairs its header counts: one byte less is past the end. */
    file.name = "tone.dro";
    file.data = load(folder, "tone.dro", &file.size);
    file.size--;
    CHECK(adplug_decoder_open(&file, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(strstr(error, "truncated") != NULL);
    free((void *) file.data);
}

/*
 * A RdosPlay RAW music made here: its clock divider (the replay rate is 1,193,180 Hz over it), then two commands
 * that wait 255 ticks each; the music ends with the second one, after 256 ticks.
 */
static adplug_decoder_t * open_raw(unsigned divider, unsigned char * data, size_t size)
{
    static const unsigned char wait[] = {0xFF, 0x00, 0xFF, 0x00};
    adplug_decoder_file_t file;
    char error[256];

    memcpy(data, "RAWADATA", 8);
    data[8] = (unsigned char) (divider & 0xFF);
    data[9] = (unsigned char) (divider >> 8);
    memcpy(data + 10, wait, sizeof(wait));
    file.name = "wait.raw";
    file.data = data;
    file.size = (int) size;
    return adplug_decoder_open(&file, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error));
}

/* A replay rate above the frequency of the chip (49,716 Hz) is refused; the rate just below it plays. */
static void test_replay_rate(void)
{
    unsigned char data[14];
    int16_t pcm[2 * ADPLUG_DECODER_CHANNELS];
    adplug_decoder_t * decoder;
    unsigned long sum;
    int peak;

    /* 1,193,180 / 24 = 49,715.8 Hz: 256 ticks are 227 frames at 44,100 Hz. */
    decoder = open_raw(24, data, sizeof(data));
    CHECK(decoder != NULL);
    if (decoder != NULL)
    {
        CHECK(adplug_decoder_frames(decoder, 1) == 227);
        CHECK(read_all(decoder, &peak, &sum) == 227);
        adplug_decoder_close(decoder);
    }
    /* 1,193,180 / 23 = 51,877 Hz. */
    decoder = open_raw(23, data, sizeof(data));
    CHECK(decoder != NULL);
    if (decoder != NULL)
    {
        CHECK(adplug_decoder_frames(decoder, 1) == -1);
        CHECK(strstr(adplug_decoder_error(decoder), "invalid replay rate") != NULL);
        CHECK(adplug_decoder_read(decoder, pcm, 2) == -1);
        adplug_decoder_close(decoder);
    }
}

static void test_refused(void)
{
    static const unsigned char garbage[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    adplug_decoder_file_t file;
    char error[256];

    file.name = "garbage.xyz";
    file.data = garbage;
    file.size = sizeof(garbage);
    CHECK(adplug_decoder_open(&file, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(strstr(error, "not a music") != NULL);
    CHECK(adplug_decoder_open(&file, 1, 7999, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(adplug_decoder_open(&file, 1, 96001, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(adplug_decoder_open(&file, 1, RATE, 2, error, sizeof(error)) == NULL);
    CHECK(adplug_decoder_open(&file, 0, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    CHECK(adplug_decoder_open(NULL, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    file.size = 0;
    CHECK(adplug_decoder_open(&file, 1, RATE, ADPLUG_DECODER_EMULATOR_NUKED, error, sizeof(error)) == NULL);
    adplug_decoder_close(NULL);
    CHECK(adplug_decoder_read(NULL, NULL, 1) == -1);
}

int main(int argc, char ** argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s <folder of the test music>\n", argv[0]);
        return 2;
    }
    printf("%s\n", adplug_decoder_version());
    CHECK(strstr(adplug_decoder_extensions(), "dro") != NULL);
    CHECK(strstr(adplug_decoder_extensions(), "lds") != NULL);
    CHECK(strchr(adplug_decoder_extensions(), '.') == NULL);
    test_dro(argv[1], ADPLUG_DECODER_EMULATOR_NUKED);
    test_dro(argv[1], ADPLUG_DECODER_EMULATOR_WOODY);
    test_timing(argv[1], ADPLUG_DECODER_EMULATOR_NUKED);
    test_timing(argv[1], ADPLUG_DECODER_EMULATOR_WOODY);
    test_d00(argv[1]);
    test_ksm(argv[1]);
    test_truncated(argv[1]);
    test_replay_rate();
    test_refused();
    if (failures > 0)
    {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
