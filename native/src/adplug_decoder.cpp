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
 * The decoder over AdPlug: a file provider on memory, two OPL emulators behind the Copl interface of
 * AdPlug, and the replay loop of adplay (one call of the player per tick, then the samples of that
 * tick at the output rate).
 */

#include "adplug_decoder.h"

#include <adplug.h>
#include <binstr.h>
#include <fprovide.h>
#include <opl.h>
#include <player.h>
#include <silentopl.h>
#include <woodyopl.h>

extern "C" {
#include <nukedopl.h>
}

#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <exception>
#include <mutex>
#include <new>
#include <set>
#include <string>
#include <vector>

#ifndef ADPLUG_DECODER_VERSION
# define ADPLUG_DECODER_VERSION "dev"
#endif
#ifndef ADPLUG_REVISION_TEXT
# define ADPLUG_REVISION_TEXT "unknown"
#endif

namespace
{

/** Frequency of the OPL chip in Hz: the rate at which Woody OPL is run. */
const int OPL_RATE = 49716;

/** Lowest replay rate of a player in Hz accepted: one tick every 100 seconds. */
const double REFRESH_MIN = 0.01;

/** Highest replay rate of a player in Hz accepted. */
const double REFRESH_MAX = 1000000.0;

/** Native frames Woody OPL renders at once. */
const int WOODY_BLOCK = 512;

/**
 * Guards what the emulators share between instances: the tables Nuked OPL3 builds on its first reset,
 * and the global state of Woody OPL (its tables, its rate and its work buffers).
 */
std::mutex & emulatorLock()
{
    static std::mutex lock;
    return lock;
}

/** Lower case ASCII copy. */
std::string lower(const std::string & text)
{
    std::string result(text);
    for (std::string::size_type i = 0; i < result.size(); i++)
    {
        const char c = result[i];
        if (c >= 'A' && c <= 'Z')
        {
            result[i] = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

/** The name after the last folder separator. */
std::string baseName(const std::string & path)
{
    const std::string::size_type separator = path.find_last_of("/\\");
    return separator == std::string::npos ? path : path.substr(separator + 1);
}

/** A file copied in memory. */
struct MemoryFile
{
    std::string key;
    std::vector<unsigned char> bytes;
};

/** Serves the files given to the decoder to the players, by name, letter case and folders ignored. */
class MemoryProvider: public CFileProvider
{
public:
    explicit MemoryProvider(const std::vector<MemoryFile> & files) : files(files)
    {
    }

    binistream * open(std::string name) const override
    {
        const std::string key = lower(baseName(name));
        for (std::vector<MemoryFile>::const_iterator file = files.begin(); file != files.end(); ++file)
        {
            if (file->key == key)
            {
                // binisstream only reads: the cast keeps the bytes unchanged.
                binisstream * stream = new binisstream(const_cast<unsigned char *>(&file->bytes[0]),
                                                       static_cast<unsigned long>(file->bytes.size()));
                stream->setFlag(binio::BigEndian, false);
                stream->setFlag(binio::FloatIEEE);
                return stream;
            }
        }
        return 0;
    }

    void close(binistream * stream) const override
    {
        if ((stream->error() & binio::Eof) != 0)
        {
            pastEnd = true;
        }
        delete stream;
    }

    /** Forgets the reads past the end, before a player loads. */
    void resetPastEnd() const
    {
        pastEnd = false;
    }

    /** Tells whether a file closed since resetPastEnd was read past its end. */
    bool isPastEnd() const
    {
        return pastEnd;
    }

private:
    const std::vector<MemoryFile> & files;
    /** A closed file was read past its end. */
    mutable bool pastEnd = false;
};

/**
 * Loads a music as CAdPlug::factory does (the players of the extension first, then all of them), but
 * refuses a music whose player reads past the end of its file or of a companion file: a truncated file.
 *
 * @param name the file name.
 * @param opl the emulator.
 * @param provider the files.
 * @param truncated set to true when the player that loaded the music read past an end.
 * @return the player, 0 when none loads the music or it is truncated.
 */
CPlayer * loadPlayer(const std::string & name, Copl * opl, const MemoryProvider & provider, bool & truncated)
{
    truncated = false;
    for (int pass = 0; pass < 2; pass++)
    {
        for (CPlayers::const_iterator desc = CAdPlug::players.begin(); desc != CAdPlug::players.end(); ++desc)
        {
            bool candidate = pass == 1;
            for (unsigned int i = 0; !candidate && (*desc)->get_extension(i) != 0; i++)
            {
                candidate = provider.extension(name, (*desc)->get_extension(i));
            }
            CPlayer * player = candidate ? (*desc)->factory(opl) : 0;
            if (player == 0)
            {
                continue;
            }
            provider.resetPastEnd();
            const bool loaded = player->load(name, provider);
            if (loaded && !provider.isPastEnd())
            {
                return player;
            }
            delete player;
            if (loaded)
            {
                truncated = true;
                return 0;
            }
        }
    }
    return 0;
}

/** Nuked OPL3 at the output rate, resampled by Nuked itself. */
class NukedOpl: public Copl
{
public:
    explicit NukedOpl(int rate) : rate(rate)
    {
        currType = TYPE_OPL3;
        reset();
    }

    void write(int reg, int val) override
    {
        OPL3_WriteRegBuffered(&chip, static_cast<uint16_t>((currChip << 8) | reg), static_cast<uint8_t>(val));
    }

    void init() override
    {
        reset();
    }

    void update(short * buffer, int samples) override
    {
        OPL3_GenerateStream(&chip, buffer, static_cast<uint32_t>(samples));
    }

private:
    void reset()
    {
        std::lock_guard<std::mutex> guard(emulatorLock());
        OPL3_Reset(&chip, static_cast<uint32_t>(rate));
        currChip = 0;
    }

    opl3_chip chip;
    int rate;
};

/**
 * Woody OPL at the chip frequency, resampled linearly to the output rate. Woody keeps its tables, its
 * rate and its work buffers in globals: every instance runs at the same rate, and every call holds the
 * emulator lock.
 */
class WoodyOpl: public Copl
{
public:
    explicit WoodyOpl(int rate) : step(static_cast<double>(OPL_RATE) / rate), block(WOODY_BLOCK * 2)
    {
        currType = TYPE_OPL3;
        init();
    }

    void write(int reg, int val) override
    {
        std::lock_guard<std::mutex> guard(emulatorLock());
        chip.adlib_write(static_cast<Bitu>((currChip << 8) | reg), static_cast<Bit8u>(val));
    }

    void init() override
    {
        {
            std::lock_guard<std::mutex> guard(emulatorLock());
            chip.adlib_init(OPL_RATE, 2, 2);
        }
        currChip = 0;
        position = 0;
        available = 0;
        phase = 0.0;
        previous[0] = previous[1] = 0;
        current[0] = current[1] = 0;
        // The first output frame is the first native frame.
        next();
        previous[0] = current[0];
        previous[1] = current[1];
    }

    void update(short * buffer, int samples) override
    {
        for (int i = 0; i < samples; i++)
        {
            while (phase >= 1.0)
            {
                previous[0] = current[0];
                previous[1] = current[1];
                next();
                phase -= 1.0;
            }
            for (int c = 0; c < 2; c++)
            {
                const double value = previous[c] + (current[c] - previous[c]) * phase;
                buffer[i * 2 + c] = static_cast<short>(std::floor(value + 0.5));
            }
            phase += step;
        }
    }

private:
    void next()
    {
        if (position == available)
        {
            std::lock_guard<std::mutex> guard(emulatorLock());
            chip.adlib_getsample(&block[0], WOODY_BLOCK);
            position = 0;
            available = WOODY_BLOCK;
        }
        current[0] = block[position * 2];
        current[1] = block[position * 2 + 1];
        position++;
    }

    OPLChipClass chip;
    double step;
    double phase;
    std::vector<Bit16s> block;
    int position;
    int available;
    int previous[2];
    int current[2];
};

/** Tells if a replay rate can be played. */
bool validRefresh(float refresh)
{
    return std::isfinite(refresh) && refresh >= REFRESH_MIN && refresh <= REFRESH_MAX;
}

void copyError(const std::string & message, char * error, int size)
{
    if (error != 0 && size > 0)
    {
        std::snprintf(error, static_cast<size_t>(size), "%s", message.c_str());
    }
}

} // namespace

struct adplug_decoder
{
    std::vector<MemoryFile> files;
    MemoryProvider provider;
    std::string name;
    int rate;
    int emulator;
    Copl * opl;
    CPlayer * player;
    std::string format;
    std::string error;
    int subsongs;
    /** Longest play in frames. */
    int64_t limit;
    /** Frames of the current tick still to render. */
    int64_t pending;
    /** Frames played of the current subsong. */
    int64_t played;
    /** Fraction of a frame carried from tick to tick. */
    double carry;
    bool ended;

    adplug_decoder() :
        provider(files), rate(0), emulator(0), opl(0), player(0), subsongs(1), limit(0), pending(0), played(0),
        carry(0.0), ended(true)
    {
    }

    ~adplug_decoder()
    {
        delete player;
        delete opl;
    }

    /**
     * Runs one tick of a player: its next frames.
     *
     * @return the frames of the tick (may be 0), -1 at the end, -2 on an invalid replay rate.
     */
    int64_t tick(CPlayer * target, double & fraction, int64_t done)
    {
        if (done >= limit || !target->update())
        {
            return -1;
        }
        const float refresh = target->getrefresh();
        if (!validRefresh(refresh))
        {
            return -2;
        }
        fraction += static_cast<double>(rate) / refresh;
        int64_t frames = static_cast<int64_t>(fraction);
        fraction -= static_cast<double>(frames);
        if (frames > limit - done)
        {
            frames = limit - done;
        }
        return frames;
    }

    void refreshError(CPlayer * target)
    {
        char text[96];
        std::snprintf(text, sizeof(text), "invalid replay rate %g Hz", static_cast<double>(target->getrefresh()));
        error = text;
    }
};

extern "C" {

ADPLUG_DECODER_API adplug_decoder_t * adplug_decoder_open(const adplug_decoder_file_t * files, int count, int rate,
                                                          int emulator, char * error, int error_size)
{
    copyError("", error, error_size);
    if (files == 0 || count < 1 || count > ADPLUG_DECODER_MAX_FILES)
    {
        copyError("files missing or more than 16", error, error_size);
        return 0;
    }
    if (rate < ADPLUG_DECODER_RATE_MIN || rate > ADPLUG_DECODER_RATE_MAX)
    {
        copyError("rate out of [8000, 96000]", error, error_size);
        return 0;
    }
    if (emulator != ADPLUG_DECODER_EMULATOR_NUKED && emulator != ADPLUG_DECODER_EMULATOR_WOODY)
    {
        copyError("unknown emulator", error, error_size);
        return 0;
    }
    adplug_decoder_t * decoder = 0;
    try
    {
        decoder = new adplug_decoder();
        for (int i = 0; i < count; i++)
        {
            const adplug_decoder_file_t & file = files[i];
            if (file.name == 0 || file.data == 0 || file.size < 1)
            {
                copyError("file without name or data", error, error_size);
                delete decoder;
                return 0;
            }
            const std::string name = baseName(file.name);
            if (name.empty() || name.size() > ADPLUG_DECODER_MAX_NAME)
            {
                copyError("empty or too long file name", error, error_size);
                delete decoder;
                return 0;
            }
            MemoryFile copy;
            copy.key = lower(name);
            const unsigned char * bytes = static_cast<const unsigned char *>(file.data);
            copy.bytes.assign(bytes, bytes + file.size);
            decoder->files.push_back(copy);
            if (i == 0)
            {
                decoder->name = name;
            }
        }
        decoder->rate = rate;
        decoder->emulator = emulator;
        decoder->limit = static_cast<int64_t>(rate) * (ADPLUG_DECODER_MAX_LENGTH / 1000);
        if (emulator == ADPLUG_DECODER_EMULATOR_NUKED)
        {
            decoder->opl = new NukedOpl(rate);
        }
        else
        {
            decoder->opl = new WoodyOpl(rate);
        }
        // A folder before the name: the players that build the path of a companion file from the
        // path of the music then always find a separator.
        bool truncated = false;
        decoder->player = loadPlayer("/" + decoder->name, decoder->opl, decoder->provider, truncated);
        if (decoder->player == 0)
        {
            copyError((truncated ? "music truncated, its player reads past the end of a file: "
                                 : "not a music AdPlug can play: ") + decoder->name,
                      error,
                      error_size);
            delete decoder;
            return 0;
        }
        decoder->format = decoder->player->gettype();
        const unsigned int subsongs = decoder->player->getsubsongs();
        decoder->subsongs = subsongs < 1 ? 1 : (subsongs > 0x7fffffffU ? 0x7fffffff : static_cast<int>(subsongs));
        if (adplug_decoder_play(decoder, 1) != 0)
        {
            copyError(decoder->error, error, error_size);
            delete decoder;
            return 0;
        }
        return decoder;
    }
    catch (const std::exception & exception)
    {
        copyError(std::string("cannot open: ") + exception.what(), error, error_size);
    }
    catch (...)
    {
        copyError("cannot open", error, error_size);
    }
    delete decoder;
    return 0;
}

ADPLUG_DECODER_API int adplug_decoder_subsongs(const adplug_decoder_t * decoder)
{
    return decoder == 0 ? 0 : decoder->subsongs;
}

ADPLUG_DECODER_API int adplug_decoder_rate(const adplug_decoder_t * decoder)
{
    return decoder == 0 ? 0 : decoder->rate;
}

ADPLUG_DECODER_API int adplug_decoder_emulator(const adplug_decoder_t * decoder)
{
    return decoder == 0 ? 0 : decoder->emulator;
}

ADPLUG_DECODER_API const char * adplug_decoder_format(const adplug_decoder_t * decoder)
{
    return decoder == 0 ? "" : decoder->format.c_str();
}

ADPLUG_DECODER_API int adplug_decoder_play(adplug_decoder_t * decoder, int subsong)
{
    if (decoder == 0)
    {
        return -1;
    }
    if (subsong < 1 || subsong > decoder->subsongs)
    {
        decoder->error = "subsong out of range";
        return -1;
    }
    try
    {
        decoder->opl->init();
        decoder->player->rewind(subsong - 1);
        decoder->pending = 0;
        decoder->played = 0;
        decoder->carry = 0.0;
        decoder->ended = false;
        return 0;
    }
    catch (const std::exception & exception)
    {
        decoder->error = std::string("cannot start the subsong: ") + exception.what();
    }
    catch (...)
    {
        decoder->error = "cannot start the subsong";
    }
    decoder->ended = true;
    return -1;
}

ADPLUG_DECODER_API int adplug_decoder_read(adplug_decoder_t * decoder, int16_t * out, int frames)
{
    if (decoder == 0 || out == 0 || frames < 0)
    {
        return -1;
    }
    int done = 0;
    try
    {
        while (done < frames)
        {
            if (decoder->pending == 0)
            {
                if (decoder->ended)
                {
                    break;
                }
                const int64_t tick = decoder->tick(decoder->player, decoder->carry, decoder->played);
                if (tick == -2)
                {
                    decoder->refreshError(decoder->player);
                    decoder->ended = true;
                    return -1;
                }
                if (tick < 0)
                {
                    decoder->ended = true;
                    break;
                }
                decoder->pending = tick;
                continue;
            }
            int count = frames - done;
            if (static_cast<int64_t>(count) > decoder->pending)
            {
                count = static_cast<int>(decoder->pending);
            }
            decoder->opl->update(out + static_cast<size_t>(done) * ADPLUG_DECODER_CHANNELS, count);
            done += count;
            decoder->pending -= count;
            decoder->played += count;
        }
        return done;
    }
    catch (const std::exception & exception)
    {
        decoder->error = std::string("emulation failed: ") + exception.what();
    }
    catch (...)
    {
        decoder->error = "emulation failed";
    }
    decoder->ended = true;
    decoder->pending = 0;
    return -1;
}

ADPLUG_DECODER_API int64_t adplug_decoder_frames(adplug_decoder_t * decoder, int subsong)
{
    if (decoder == 0)
    {
        return -1;
    }
    if (subsong < 1 || subsong > decoder->subsongs)
    {
        decoder->error = "subsong out of range";
        return -1;
    }
    CSilentopl silent;
    CPlayer * player = 0;
    try
    {
        bool truncated = false;
        player = loadPlayer("/" + decoder->name, &silent, decoder->provider, truncated);
        if (player == 0)
        {
            decoder->error = "cannot load the music again";
            return -1;
        }
        player->rewind(subsong - 1);
        double fraction = 0.0;
        int64_t total = 0;
        for (;;)
        {
            const int64_t tick = decoder->tick(player, fraction, total);
            if (tick == -2)
            {
                decoder->refreshError(player);
                delete player;
                return -1;
            }
            if (tick < 0)
            {
                break;
            }
            total += tick;
        }
        delete player;
        return total;
    }
    catch (const std::exception & exception)
    {
        decoder->error = std::string("cannot measure the subsong: ") + exception.what();
    }
    catch (...)
    {
        decoder->error = "cannot measure the subsong";
    }
    delete player;
    return -1;
}

ADPLUG_DECODER_API const char * adplug_decoder_error(const adplug_decoder_t * decoder)
{
    return decoder == 0 ? "no decoder" : decoder->error.c_str();
}

ADPLUG_DECODER_API void adplug_decoder_close(adplug_decoder_t * decoder)
{
    delete decoder;
}

ADPLUG_DECODER_API const char * adplug_decoder_extensions(void)
{
    static const std::string text = []() {
        std::set<std::string> extensions;
        for (const CPlayerDesc * desc : CAdPlug::players)
        {
            for (unsigned int i = 0; desc->get_extension(i) != nullptr; i++)
            {
                std::string extension(desc->get_extension(i));
                if (!extension.empty() && extension[0] == '.')
                {
                    extension.erase(0, 1);
                }
                for (char & c : extension)
                {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                if (!extension.empty())
                {
                    extensions.insert(extension);
                }
            }
        }
        std::string joined;
        for (const std::string & extension : extensions)
        {
            if (!joined.empty())
            {
                joined += ' ';
            }
            joined += extension;
        }
        return joined;
    }();
    return text.c_str();
}

ADPLUG_DECODER_API const char * adplug_decoder_version(void)
{
    return ADPLUG_DECODER_VERSION " (" ADPLUG_REVISION_TEXT ")";
}

} // extern "C"
