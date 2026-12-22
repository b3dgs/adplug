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

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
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

/**
 * Highest replay rate of a player in Hz accepted: the frequency of the chip. The chip cannot play registers
 * written more often than it gives samples, and no format needs more (the fastest is VGM, 44,100 Hz). A higher
 * rate would only cost time: a music is played tick by tick, 10 minutes at most.
 */
const double REFRESH_MAX = OPL_RATE;

/** Native frames Woody OPL renders at once, at most. */
const int WOODY_BLOCK = 512;

/** One native frame of Woody OPL in the unit of its resampling position: a fixed point number of 32 bits. */
const uint64_t WOODY_FRAME = static_cast<uint64_t>(1) << 32;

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
    for (char & c : result)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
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
    // Not const: binisstream takes a non const pointer (it only reads), and open() is const.
    explicit MemoryProvider(std::vector<MemoryFile> & files) : files(files)
    {
    }

    // The signature is the one of CFileProvider, and the stream is owned by AdPlug, which gives it back to close().
    binistream * open(std::string name) const override // NOSONAR
    {
        const std::string key = lower(baseName(name));
        for (MemoryFile & file : files)
        {
            if (file.key == key)
            {
                auto * stream = new binisstream(&file.bytes[0], static_cast<unsigned long>(file.bytes.size())); // NOSONAR
                stream->setFlag(binio::BigEndian, false);
                stream->setFlag(binio::FloatIEEE);
                return stream;
            }
        }
        return nullptr;
    }

    void close(binistream * stream) const override
    {
        if ((stream->error() & binio::Eof) != 0)
        {
            pastEnd = true;
        }
        delete stream; // NOSONAR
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
    std::vector<MemoryFile> & files;
    /** A closed file was read past its end. */
    mutable std::atomic<bool> pastEnd{false};
};

/** Tells if a player handles the extension of a file name. */
bool handlesExtension(const CPlayerDesc & desc, const std::string & name)
{
    for (unsigned int i = 0; desc.get_extension(i) != nullptr; i++)
    {
        if (CFileProvider::extension(name, desc.get_extension(i)))
        {
            return true;
        }
    }
    return false;
}

/**
 * Loads a music as CAdPlug::factory does (the players of the extension first, then all of them), but
 * refuses a music whose player reads past the end of its file or of a companion file: a truncated file.
 *
 * @param name the file name.
 * @param opl the emulator.
 * @param provider the files.
 * @param truncated set to true when the player that loaded the music read past an end.
 * @return the player, null when none loads the music or it is truncated.
 */
std::unique_ptr<CPlayer> loadPlayer(const std::string & name, Copl * opl, const MemoryProvider & provider,
                                    bool & truncated)
{
    truncated = false;
    for (int pass = 0; pass < 2; pass++)
    {
        for (const CPlayerDesc * desc : CAdPlug::players)
        {
            if (pass == 0 && !handlesExtension(*desc, name))
            {
                continue;
            }
            std::unique_ptr<CPlayer> player(desc->factory(opl));
            if (!player)
            {
                continue;
            }
            provider.resetPastEnd();
            const bool loaded = player->load(name, provider);
            if (loaded && !provider.isPastEnd())
            {
                return player;
            }
            if (loaded)
            {
                truncated = true;
                return nullptr;
            }
        }
    }
    return nullptr;
}

/** Nuked OPL3 at the output rate, resampled by Nuked itself. */
class NukedOpl final : public Copl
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
 *
 * The chip never renders further than an update consumes: the registers a player writes between two updates
 * are heard from the next output frame, as with Nuked OPL3, and not at the end of a block rendered before the
 * write. The position between two native frames is an integer, so the frames rendered for an update are
 * counted exactly, and the PCM does not depend on how the output is cut into updates.
 */
class WoodyOpl final : public Copl
{
public:
    explicit WoodyOpl(int rate) : step(OPL_RATE * WOODY_FRAME / static_cast<uint64_t>(rate))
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
        phase = 0;
        previous.fill(0);
        current.fill(0);
        // The first output frame is the first native frame.
        next(0);
        previous[0] = current[0];
        previous[1] = current[1];
    }

    void update(short * buffer, int samples) override
    {
        for (int i = 0; i < samples; i++)
        {
            while (phase >= WOODY_FRAME)
            {
                previous[0] = current[0];
                previous[1] = current[1];
                next(samples - 1 - i);
                phase -= WOODY_FRAME;
            }
            const double fraction = static_cast<double>(phase) / static_cast<double>(WOODY_FRAME);
            for (int c = 0; c < 2; c++)
            {
                const double value = previous[c] + (current[c] - previous[c]) * fraction;
                buffer[i * 2 + c] = static_cast<short>(std::floor(value + 0.5));
            }
            phase += step;
        }
    }

private:
    /**
     * Moves to the next native frame. When the chip has to render it, it renders with it the frames the rest
     * of the update consumes, a block at most.
     *
     * @param after the output frames of the update after the current one.
     */
    void next(int after)
    {
        if (position == available)
        {
            const auto outputs = static_cast<uint64_t>(std::min(after, WOODY_BLOCK));
            const uint64_t consumed = (phase + step * outputs) / WOODY_FRAME;
            const auto count = static_cast<int>(std::min<uint64_t>(std::max<uint64_t>(consumed, 1), WOODY_BLOCK));
            std::lock_guard<std::mutex> guard(emulatorLock());
            chip.adlib_getsample(&block[0], count);
            position = 0;
            available = count;
        }
        current[0] = block[position * 2];
        current[1] = block[position * 2 + 1];
        position++;
    }

    OPLChipClass chip;
    /** Native frames per output frame, in the unit of the position. */
    const uint64_t step;
    /** Position of the next output frame after the previous native frame. */
    uint64_t phase = 0;
    std::vector<Bit16s> block = std::vector<Bit16s>(WOODY_BLOCK * 2);
    int position = 0;
    int available = 0;
    std::array<int, 2> previous{{0, 0}};
    std::array<int, 2> current{{0, 0}};
};

/** Tells if a replay rate can be played. */
bool validRefresh(float refresh)
{
    return std::isfinite(refresh) && refresh >= REFRESH_MIN && refresh <= REFRESH_MAX;
}

/** Adds the extensions of a player, in lower case and without the dot, to a set. */
void addExtensions(const CPlayerDesc & desc, std::set<std::string> & extensions)
{
    for (unsigned int i = 0; desc.get_extension(i) != nullptr; i++)
    {
        std::string extension(desc.get_extension(i));
        if (!extension.empty() && extension[0] == '.')
        {
            extension.erase(0, 1);
        }
        if (!extension.empty())
        {
            extensions.insert(lower(extension));
        }
    }
}

/** The extensions of all the players, in lower case, without the dot, separated by a space. */
std::string joinExtensions()
{
    std::set<std::string> extensions;
    for (const CPlayerDesc * desc : CAdPlug::players)
    {
        addExtensions(*desc, extensions);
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
}

/** Clamps the number of subsongs of a player to [1, INT_MAX]. */
int clampSubsongs(unsigned int subsongs)
{
    if (subsongs < 1)
    {
        return 1;
    }
    return subsongs > 0x7fffffffU ? 0x7fffffff : static_cast<int>(subsongs);
}

/**
 * Writes a message, followed by its detail, to the error buffer of the caller, cut to the size of the buffer.
 * It allocates nothing: it is safe where an exception is being handled.
 */
void copyError(char * error, int size, const char * message, const char * detail = "") noexcept
{
    if (error != nullptr && size > 0)
    {
        std::snprintf(error, static_cast<size_t>(size), "%s%s", message, detail);
    }
}

} // namespace

struct adplug_decoder
{
    std::vector<MemoryFile> files;
    MemoryProvider provider;
    std::string name;
    int rate = 0;
    int emulator = 0;
    // The player is destroyed before the emulator it plays on: the reverse of the order of declaration.
    std::unique_ptr<Copl> opl;
    std::unique_ptr<CPlayer> player;
    std::string format;
    std::string error;
    int subsongs = 1;
    /** Longest play in frames. */
    int64_t limit = 0;
    /** Frames of the current tick still to render. */
    int64_t pending = 0;
    /** Frames played of the current subsong. */
    int64_t played = 0;
    /** Fraction of a frame carried from tick to tick. */
    double carry = 0.0;
    bool ended = true;

    adplug_decoder() : provider(files)
    {
    }

    adplug_decoder(const adplug_decoder &) = delete;
    adplug_decoder & operator=(const adplug_decoder &) = delete;

    /**
     * Runs one tick of a player: its next frames.
     *
     * @return the frames of the tick (may be 0), -1 at the end, -2 on an invalid replay rate.
     */
    int64_t tick(CPlayer * target, double & fraction, int64_t done) const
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
        auto frames = static_cast<int64_t>(fraction);
        fraction -= static_cast<double>(frames);
        if (frames > limit - done)
        {
            frames = limit - done;
        }
        return frames;
    }

    /**
     * Records the reason of a failed call: a message followed by its detail. It never throws: without memory
     * for the text, the reason is left empty.
     */
    void fail(const char * message, const char * detail = "") noexcept
    {
        try
        {
            error = message;
            error += detail;
        }
        catch (...)
        {
            error.clear();
        }
    }

    void refreshError(CPlayer * target)
    {
        std::array<char, 96> text;
        std::snprintf(text.data(), text.size(), "invalid replay rate %g Hz", static_cast<double>(target->getrefresh()));
        error = text.data();
    }

    /**
     * Prepares the next tick of the current play.
     *
     * @return 0 when a tick is ready (it may have no frame), 1 at the end, -1 on an invalid replay rate.
     */
    int refill()
    {
        if (ended)
        {
            return 1;
        }
        const int64_t frames = tick(player.get(), carry, played);
        if (frames == -2)
        {
            refreshError(player.get());
            ended = true;
            return -1;
        }
        if (frames < 0)
        {
            ended = true;
            return 1;
        }
        pending = frames;
        return 0;
    }
};

namespace
{

/**
 * Copies the files given to the decoder.
 *
 * @return an empty text, or the reason a file is refused.
 */
std::string copyFiles(adplug_decoder_t & decoder, const adplug_decoder_file_t * files, int count)
{
    for (int i = 0; i < count; i++)
    {
        const adplug_decoder_file_t & file = files[i];
        if (file.name == nullptr || file.data == nullptr || file.size < 1)
        {
            return "file without name or data";
        }
        const std::string name = baseName(file.name);
        if (name.empty() || name.size() > ADPLUG_DECODER_MAX_NAME)
        {
            return "empty or too long file name";
        }
        MemoryFile copy;
        copy.key = lower(name);
        const auto * bytes = static_cast<const unsigned char *>(file.data);
        copy.bytes.assign(bytes, bytes + file.size);
        decoder.files.push_back(copy);
        if (i == 0)
        {
            decoder.name = name;
        }
    }
    return "";
}

} // namespace

extern "C" {

ADPLUG_DECODER_API adplug_decoder_t * adplug_decoder_open(const adplug_decoder_file_t * files, int count, int rate,
                                                          int emulator, char * error, int error_size)
{
    copyError(error, error_size, "");
    if (files == nullptr || count < 1 || count > ADPLUG_DECODER_MAX_FILES)
    {
        copyError(error, error_size, "files missing or more than 16");
        return nullptr;
    }
    if (rate < ADPLUG_DECODER_RATE_MIN || rate > ADPLUG_DECODER_RATE_MAX)
    {
        copyError(error, error_size, "rate out of [8000, 96000]");
        return nullptr;
    }
    if (emulator != ADPLUG_DECODER_EMULATOR_NUKED && emulator != ADPLUG_DECODER_EMULATOR_WOODY)
    {
        copyError(error, error_size, "unknown emulator");
        return nullptr;
    }
    try
    {
        std::unique_ptr<adplug_decoder_t> decoder(new adplug_decoder_t()); // NOSONAR
        const std::string refused = copyFiles(*decoder, files, count);
        if (!refused.empty())
        {
            copyError(error, error_size, refused.c_str());
            return nullptr;
        }
        decoder->rate = rate;
        decoder->emulator = emulator;
        decoder->limit = static_cast<int64_t>(rate) * (ADPLUG_DECODER_MAX_LENGTH / 1000);
        if (emulator == ADPLUG_DECODER_EMULATOR_NUKED)
        {
            decoder->opl.reset(new NukedOpl(rate)); // NOSONAR
        }
        else
        {
            decoder->opl.reset(new WoodyOpl(rate)); // NOSONAR
        }
        // A folder before the name: the players that build the path of a companion file from the
        // path of the music then always find a separator.
        bool truncated = false;
        decoder->player = loadPlayer("/" + decoder->name, decoder->opl.get(), decoder->provider, truncated);
        if (!decoder->player)
        {
            const char * reason = truncated ? "music truncated, its player reads past the end of a file: "
                                            : "not a music AdPlug can play: ";
            copyError(error, error_size, reason, decoder->name.c_str());
            return nullptr;
        }
        decoder->format = decoder->player->gettype();
        decoder->subsongs = clampSubsongs(decoder->player->getsubsongs());
        if (adplug_decoder_play(decoder.get(), 1) != 0)
        {
            copyError(error, error_size, decoder->error.c_str());
            return nullptr;
        }
        return decoder.release();
    }
    catch (const std::exception & exception)
    {
        copyError(error, error_size, "cannot open: ", exception.what());
    }
    catch (...)
    {
        copyError(error, error_size, "cannot open");
    }
    return nullptr;
}

ADPLUG_DECODER_API int adplug_decoder_subsongs(const adplug_decoder_t * decoder)
{
    return decoder == nullptr ? 0 : decoder->subsongs;
}

ADPLUG_DECODER_API int adplug_decoder_rate(const adplug_decoder_t * decoder)
{
    return decoder == nullptr ? 0 : decoder->rate;
}

ADPLUG_DECODER_API int adplug_decoder_emulator(const adplug_decoder_t * decoder)
{
    return decoder == nullptr ? 0 : decoder->emulator;
}

ADPLUG_DECODER_API const char * adplug_decoder_format(const adplug_decoder_t * decoder)
{
    return decoder == nullptr ? "" : decoder->format.c_str();
}

ADPLUG_DECODER_API int adplug_decoder_play(adplug_decoder_t * decoder, int subsong)
{
    if (decoder == nullptr)
    {
        return -1;
    }
    if (subsong < 1 || subsong > decoder->subsongs)
    {
        decoder->fail("subsong out of range");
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
        decoder->fail("cannot start the subsong: ", exception.what());
    }
    catch (...)
    {
        decoder->fail("cannot start the subsong");
    }
    decoder->ended = true;
    return -1;
}

ADPLUG_DECODER_API int adplug_decoder_read(adplug_decoder_t * decoder, int16_t * out, int frames)
{
    if (decoder == nullptr || out == nullptr || frames < 0)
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
                const int status = decoder->refill();
                if (status < 0)
                {
                    return -1;
                }
                if (status > 0)
                {
                    break;
                }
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
        decoder->fail("emulation failed: ", exception.what());
    }
    catch (...)
    {
        decoder->fail("emulation failed");
    }
    decoder->ended = true;
    decoder->pending = 0;
    return -1;
}

ADPLUG_DECODER_API int64_t adplug_decoder_frames(adplug_decoder_t * decoder, int subsong)
{
    if (decoder == nullptr)
    {
        return -1;
    }
    if (subsong < 1 || subsong > decoder->subsongs)
    {
        decoder->fail("subsong out of range");
        return -1;
    }
    CSilentopl silent;
    try
    {
        bool truncated = false;
        const std::unique_ptr<CPlayer> player = loadPlayer("/" + decoder->name, &silent, decoder->provider, truncated);
        if (!player)
        {
            decoder->fail("cannot load the music again");
            return -1;
        }
        player->rewind(subsong - 1);
        double fraction = 0.0;
        int64_t total = 0;
        for (;;)
        {
            const int64_t tick = decoder->tick(player.get(), fraction, total);
            if (tick == -2)
            {
                decoder->refreshError(player.get());
                return -1;
            }
            if (tick < 0)
            {
                break;
            }
            total += tick;
        }
        return total;
    }
    catch (const std::exception & exception)
    {
        decoder->fail("cannot measure the subsong: ", exception.what());
    }
    catch (...)
    {
        decoder->fail("cannot measure the subsong");
    }
    return -1;
}

ADPLUG_DECODER_API const char * adplug_decoder_error(const adplug_decoder_t * decoder)
{
    return decoder == nullptr ? "no decoder" : decoder->error.c_str();
}

ADPLUG_DECODER_API void adplug_decoder_close(adplug_decoder_t * decoder)
{
    delete decoder; // NOSONAR: the handle of the C API
}

ADPLUG_DECODER_API const char * adplug_decoder_extensions(void)
{
    try
    {
        static const std::string text = joinExtensions();
        return text.c_str();
    }
    catch (...)
    {
        // No memory for the list: built again by the next call.
        return "";
    }
}

ADPLUG_DECODER_API const char * adplug_decoder_version(void)
{
    return ADPLUG_DECODER_VERSION " (" ADPLUG_REVISION_TEXT ")";
}

} // extern "C"
