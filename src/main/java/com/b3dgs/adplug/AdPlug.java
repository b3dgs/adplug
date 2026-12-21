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
package com.b3dgs.adplug;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * An AdLib music decoded to 16-bit signed stereo PCM, interleaved left then right, through an emulated OPL3 chip.
 * <p>
 * A music is opened from the bytes of its file and its name with {@link #open(String, byte[], int)}: AdPlug detects
 * some formats by the extension of the name. A format reading other files besides the music (for example
 * {@code insts.dat} for KSM, {@code standard.bnk} for ROL) finds them among the companion files given to
 * {@link #open(String, byte[], Map, int, int)}, by name, letter case ignored. The first subsong is playing after
 * opening; {@link #play(int)} starts another one, and {@link #read(short[], int, int)} gives its frames until its
 * end: when its player reports the end of the song (most songs would then loop to their start), or after
 * {@link #MAX_LENGTH} milliseconds. The decoder opens no sound device: the caller plays the PCM.
 * </p>
 * <p>
 * One instance is used by one thread at a time; different instances may be used by different threads. An instance
 * holds native memory until {@link #close()}.
 * </p>
 * <p>
 * The native library is loaded on the first opening, see {@link #load()}.
 * </p>
 *
 * @since 2.0.0
 */
public final class AdPlug implements AutoCloseable
{
    /** Interleaved channels of a frame: left then right. */
    public static final int CHANNELS = 2;
    /** Lowest output rate in Hz. */
    public static final int RATE_MIN = 8000;
    /** Highest output rate in Hz. */
    public static final int RATE_MAX = 96000;
    /** Nuked OPL3 emulator: the most accurate, the most expensive. */
    public static final int EMULATOR_NUKED = 0;
    /** DOSBox Woody OPL emulator: lighter, less accurate. */
    public static final int EMULATOR_WOODY = 1;
    /** Longest play of a subsong in milliseconds: a subsong that has not ended by then ends there. */
    public static final int MAX_LENGTH = 600_000;
    /** Most companion files of a music. */
    public static final int MAX_COMPANIONS = 15;
    /** Longest file name, in characters. */
    public static final int MAX_NAME = 255;

    /**
     * Loads the native library, once. Called by the opening; calling it first only moves the loading earlier.
     * <p>
     * Where the library comes from, in this order: the file named by the system property
     * {@value NativeLibrary#PROPERTY_PATH}; on Android, the library {@code adplug} of the application (from the AAR);
     * else the natives JAR of the running system on the class path, written to the temporary directory: to a new folder
     * of the user alone on Linux and macOS, deleted once the library is loaded, and once to a folder named after the
     * version on Windows.
     * </p>
     *
     * @throws UnsatisfiedLinkError if no library matches the running system.
     */
    public static void load()
    {
        NativeLibrary.load();
    }

    /**
     * Gives the version of the native library and of the AdPlug and libbinio releases it is built from.
     *
     * @return The version text.
     * @throws UnsatisfiedLinkError If the native library cannot be loaded.
     */
    public static String getVersion()
    {
        load();
        return nativeVersion();
    }

    /**
     * Gives the file extensions of the formats AdPlug plays, as it recognizes them in the name given to
     * {@link #open(String, byte[], int)}.
     *
     * @return The extensions in lowercase, without their dot, sorted (unmodifiable).
     * @throws UnsatisfiedLinkError If the native library cannot be loaded.
     * @since 2.0.0
     */
    public static List<String> getExtensions()
    {
        load();
        return Collections.unmodifiableList(Arrays.asList(nativeExtensions().split(" ")));
    }

    /**
     * Opens a music without companion files, with the {@link #EMULATOR_NUKED} emulator, and starts its first subsong.
     *
     * @param name The file name of the music with its extension, a folder before it ignored (must not be
     *            <code>null</code>).
     * @param data The bytes of the music (copied, must not be <code>null</code>).
     * @param rate The output rate in Hz, from {@link #RATE_MIN} to {@link #RATE_MAX}.
     * @return The open music.
     * @throws IOException If the data is not a music AdPlug can play, or it is truncated.
     * @throws IllegalArgumentException If an argument is out of range.
     * @throws UnsatisfiedLinkError If the native library cannot be loaded.
     */
    public static AdPlug open(String name, byte[] data, int rate) throws IOException
    {
        return open(name, data, Collections.<String, byte[]> emptyMap(), rate, EMULATOR_NUKED);
    }

    /**
     * Opens a music and starts its first subsong.
     *
     * @param name The file name of the music with its extension, a folder before it ignored (must not be
     *            <code>null</code>).
     * @param data The bytes of the music (copied, must not be <code>null</code>).
     * @param companions The files the format of the music reads besides it, by file name (copied, at most
     *            {@link #MAX_COMPANIONS}, must not be <code>null</code>).
     * @param rate The output rate in Hz, from {@link #RATE_MIN} to {@link #RATE_MAX}.
     * @param emulator {@link #EMULATOR_NUKED} or {@link #EMULATOR_WOODY}.
     * @return The open music.
     * @throws IOException If the data is not a music AdPlug can play, a companion file it needs is missing, or its
     *             player reads past the end of a file (truncated).
     * @throws IllegalArgumentException If an argument is out of range or a file is empty.
     * @throws UnsatisfiedLinkError If the native library cannot be loaded.
     */
    public static AdPlug open(String name, byte[] data, Map<String, byte[]> companions, int rate, int emulator)
            throws IOException
    {
        Objects.requireNonNull(companions, "companions");
        if (companions.size() > MAX_COMPANIONS)
        {
            throw new IllegalArgumentException("companions " + companions.size() + " above " + MAX_COMPANIONS);
        }
        if (rate < RATE_MIN || rate > RATE_MAX)
        {
            throw new IllegalArgumentException("rate " + rate + " out of [" + RATE_MIN + ", " + RATE_MAX + "]");
        }
        if (emulator != EMULATOR_NUKED && emulator != EMULATOR_WOODY)
        {
            throw new IllegalArgumentException("unknown emulator " + emulator);
        }
        final List<String> names = new ArrayList<>(1 + companions.size());
        final List<byte[]> datas = new ArrayList<>(1 + companions.size());
        add(names, datas, name, data);
        for (final Map.Entry<String, byte[]> companion : companions.entrySet())
        {
            add(names, datas, companion.getKey(), companion.getValue());
        }
        load();
        return new AdPlug(nativeOpen(names.toArray(new String[0]), datas.toArray(new byte[0][]), rate, emulator));
    }

    private static void add(List<String> names, List<byte[]> datas, String name, byte[] data)
    {
        Objects.requireNonNull(name, "name");
        Objects.requireNonNull(data, "data");
        final int separator = Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
        final int length = name.length() - separator - 1;
        if (length < 1 || length > MAX_NAME)
        {
            throw new IllegalArgumentException("file name length " + length + " out of [1, " + MAX_NAME + "]: "
                                               + name);
        }
        if (data.length == 0)
        {
            throw new IllegalArgumentException("empty file: " + name);
        }
        names.add(name);
        datas.add(data);
    }

    private static native long nativeOpen(String[] names, byte[][] datas, int rate, int emulator)
            throws IOException;

    private static native int nativeSubsongs(long handle);

    private static native int nativeRate(long handle);

    private static native int nativeEmulator(long handle);

    private static native String nativeFormat(long handle);

    private static native void nativePlay(long handle, int subsong) throws IOException;

    private static native int nativeRead(long handle, short[] target, int offset, int frames) throws IOException;

    private static native long nativeFrames(long handle, int subsong) throws IOException;

    private static native void nativeClose(long handle);

    private static native String nativeExtensions();

    private static native String nativeVersion();

    /** Native decoder, 0 once closed. */
    private long handle;

    private AdPlug(long handle)
    {
        this.handle = handle;
    }

    /**
     * Gives the number of subsongs.
     *
     * @return The number of subsongs, from 1.
     * @throws IllegalStateException If closed.
     */
    public int getSubsongs()
    {
        return nativeSubsongs(check());
    }

    /**
     * Gives the output rate.
     *
     * @return The rate in Hz.
     * @throws IllegalStateException If closed.
     */
    public int getRate()
    {
        return nativeRate(check());
    }

    /**
     * Gives the emulator.
     *
     * @return {@link #EMULATOR_NUKED} or {@link #EMULATOR_WOODY}.
     * @throws IllegalStateException If closed.
     */
    public int getEmulator()
    {
        return nativeEmulator(check());
    }

    /**
     * Gives the format of the music, as AdPlug names it (for example {@code LOUDNESS Sound System}).
     *
     * @return The format.
     * @throws IllegalStateException If closed.
     */
    public String getFormat()
    {
        return nativeFormat(check());
    }

    /**
     * Gives the length of one play of a subsong, as {@link #read(short[], int, int)} gives it, by running its player
     * without sound. The current subsong and its position are not changed.
     *
     * @param subsong The subsong, from 1 to {@link #getSubsongs()}.
     * @return The length in frames at the output rate, at most {@link #MAX_LENGTH} milliseconds.
     * @throws IOException If the player fails.
     * @throws IllegalArgumentException If the subsong is out of range.
     * @throws IllegalStateException If closed.
     */
    public long getFrames(int subsong) throws IOException
    {
        return nativeFrames(checkSubsong(subsong), subsong);
    }

    /**
     * Starts a subsong from its beginning; reading then gives this subsong only, once, and ends with it.
     *
     * @param subsong The subsong, from 1 to {@link #getSubsongs()}.
     * @throws IOException If the player cannot start the subsong.
     * @throws IllegalArgumentException If the subsong is out of range.
     * @throws IllegalStateException If closed.
     */
    public void play(int subsong) throws IOException
    {
        nativePlay(checkSubsong(subsong), subsong);
    }

    /**
     * Decodes the next frames of the current subsong.
     *
     * @param target The target, {@link #CHANNELS} samples per frame, interleaved (must not be <code>null</code>).
     * @param offset The first sample written in the target.
     * @param frames The number of frames wanted.
     * @return The number of frames written: fewer than wanted only at the end of the subsong, 0 after it.
     * @throws IOException If the player fails.
     * @throws IndexOutOfBoundsException If the frames do not fit in the target from the offset.
     * @throws IllegalStateException If closed.
     */
    public int read(short[] target, int offset, int frames) throws IOException
    {
        Objects.requireNonNull(target, "target");
        if (offset < 0 || frames < 0 || offset > target.length || frames > (target.length - offset) / CHANNELS)
        {
            throw new IndexOutOfBoundsException("offset " + offset + ", frames " + frames + ", length "
                                                + target.length);
        }
        return nativeRead(check(), target, offset, frames);
    }

    /**
     * Tells if this music is closed.
     *
     * @return <code>true</code> once {@link #close()} has been called.
     */
    public boolean isClosed()
    {
        return handle == 0L;
    }

    /**
     * Releases the native decoder. Closing again does nothing.
     */
    @Override
    public void close()
    {
        if (handle != 0L)
        {
            nativeClose(handle);
            handle = 0L;
        }
    }

    private long checkSubsong(int subsong)
    {
        final long current = check();
        final int subsongs = nativeSubsongs(current);
        if (subsong < 1 || subsong > subsongs)
        {
            throw new IllegalArgumentException("subsong " + subsong + " out of [1, " + subsongs + "]");
        }
        return current;
    }

    private long check()
    {
        if (handle == 0L)
        {
            throw new IllegalStateException("closed");
        }
        return handle;
    }
}
