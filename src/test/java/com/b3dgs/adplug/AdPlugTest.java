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

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

import org.junit.jupiter.api.Test;

/**
 * Test the decoder through the native library on the test music of tools/make-test-tunes.py: tone.dro (three notes,
 * 1,020 ms), tone.d00 (two subsongs) and tone.ksm with its insts.dat.
 */
final class AdPlugTest
{
    private static final int RATE = 44_100;
    /** Frames of tone.dro at 44,100 Hz: 1,020 ms. */
    private static final long DRO_FRAMES = 44_982L;

    private static byte[] resource(String name) throws IOException
    {
        try (InputStream input = AdPlugTest.class.getResourceAsStream(name))
        {
            final ByteArrayOutputStream output = new ByteArrayOutputStream();
            final byte[] buffer = new byte[4096];
            int read;
            while ((read = input.read(buffer)) >= 0)
            {
                output.write(buffer, 0, read);
            }
            return output.toByteArray();
        }
    }

    /** Reads the current subsong to its end. */
    private static short[] readAll(AdPlug music) throws IOException
    {
        final short[] chunk = new short[1000 * AdPlug.CHANNELS];
        final ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        int read;
        while ((read = music.read(chunk, 0, 1000)) > 0)
        {
            for (int i = 0; i < read * AdPlug.CHANNELS; i++)
            {
                bytes.write(chunk[i] & 0xFF);
                bytes.write(chunk[i] >> 8 & 0xFF);
            }
        }
        assertEquals(0, music.read(chunk, 0, 1000));
        final byte[] raw = bytes.toByteArray();
        final short[] samples = new short[raw.length / 2];
        for (int i = 0; i < samples.length; i++)
        {
            samples[i] = (short) (raw[i * 2] & 0xFF | raw[i * 2 + 1] << 8);
        }
        return samples;
    }

    private static int peak(short[] samples)
    {
        int peak = 0;
        for (final short sample : samples)
        {
            peak = Math.max(peak, Math.abs(sample));
        }
        return peak;
    }

    /**
     * The extensions are lowercase without dot and hold those of the test music.
     */
    @Test
    void testExtensions()
    {
        final List<String> extensions = AdPlug.getExtensions();
        assertTrue(extensions.contains("dro"), extensions.toString());
        assertTrue(extensions.contains("lds"), extensions.toString());
        assertTrue(extensions.contains("d00"), extensions.toString());
        assertTrue(extensions.contains("ksm"), extensions.toString());
        assertTrue(extensions.stream().noneMatch(e -> e.startsWith(".") || !e.equals(e.toLowerCase(Locale.ROOT))),
                   extensions.toString());
    }

    /**
     * Test the version.
     */
    @Test
    void testVersion()
    {
        assertTrue(AdPlug.getVersion().contains("adplug-"), AdPlug.getVersion());
    }

    /**
     * Test a DOSBox Raw OPL file on both emulators: its length, its sound, and the same samples when played again.
     *
     * @throws IOException If failure.
     */
    @Test
    void testDro() throws IOException
    {
        for (final int emulator : new int[]
        {
            AdPlug.EMULATOR_NUKED, AdPlug.EMULATOR_WOODY
        })
        {
            try (AdPlug music = AdPlug.open("folder/tone.dro",
                                            resource("tone.dro"),
                                            Collections.<String, byte[]> emptyMap(),
                                            RATE,
                                            emulator))
            {
                assertEquals(1, music.getSubsongs());
                assertEquals(RATE, music.getRate());
                assertEquals(emulator, music.getEmulator());
                assertTrue(music.getFormat().contains("DOSBox Raw OPL"), music.getFormat());
                assertEquals(DRO_FRAMES, music.getFrames(1));

                final short[] first = readAll(music);
                assertEquals(DRO_FRAMES * AdPlug.CHANNELS, first.length);
                assertTrue(peak(first) > 1000);

                music.play(1);
                final short[] second = readAll(music);
                assertEquals(first.length, second.length);
                if (emulator == AdPlug.EMULATOR_NUKED)
                {
                    assertArrayEquals(first, second);
                }
            }
        }
    }

    /**
     * Test the subsongs of an EdLib file.
     *
     * @throws IOException If failure.
     */
    @Test
    void testSubsongs() throws IOException
    {
        try (AdPlug music = AdPlug.open("tone.d00", resource("tone.d00"), 22_050))
        {
            assertEquals(2, music.getSubsongs());
            final long first = music.getFrames(1);
            final long second = music.getFrames(2);
            assertTrue(first > second, first + " " + second);
            assertTrue(second > 0);

            music.play(2);
            assertEquals(first, music.getFrames(1));
            final short[] samples = readAll(music);
            assertEquals(second * AdPlug.CHANNELS, samples.length);
            assertTrue(peak(samples) > 1000);

            assertThrows(IllegalArgumentException.class, () -> music.play(0));
            assertThrows(IllegalArgumentException.class, () -> music.play(3));
            assertThrows(IllegalArgumentException.class, () -> music.getFrames(3));
        }
    }

    /**
     * Test a Ken Silverman music, which needs its instrument file.
     *
     * @throws IOException If failure.
     */
    @Test
    void testCompanion() throws IOException
    {
        final byte[] ksm = resource("tone.ksm");
        final IOException missing = assertThrows(IOException.class, () -> AdPlug.open("tone.ksm", ksm, RATE));
        assertTrue(missing.getMessage().contains("tone.ksm"), missing.getMessage());

        final Map<String, byte[]> companions = new HashMap<>();
        companions.put("INSTS.DAT", resource("insts.dat"));
        try (AdPlug music = AdPlug.open("tone.ksm", ksm, companions, RATE, AdPlug.EMULATOR_NUKED))
        {
            assertTrue(music.getFormat().contains("Ken Silverman"), music.getFormat());
            final short[] samples = readAll(music);
            assertEquals(music.getFrames(1) * AdPlug.CHANNELS, samples.length);
            assertTrue(peak(samples) > 1000);
        }
    }

    /**
     * Test refused files and arguments.
     *
     * @throws IOException If failure.
     */
    @Test
    void testRefused() throws IOException
    {
        final byte[] tone = resource("tone.dro");
        final byte[] truncated = Arrays.copyOf(tone, tone.length - 1);
        final IOException exception = assertThrows(IOException.class, () -> AdPlug.open("tone.dro", truncated, RATE));
        assertTrue(exception.getMessage().contains("truncated"), exception.getMessage());
        final byte[] garbage = new byte[16];
        assertThrows(IOException.class, () -> AdPlug.open("garbage.xyz", garbage, RATE));
        assertThrows(IllegalArgumentException.class, () -> AdPlug.open("tone.dro", new byte[0], RATE));
        assertThrows(IllegalArgumentException.class, () -> AdPlug.open("folder/", garbage, RATE));
        assertThrows(IllegalArgumentException.class, () -> AdPlug.open("tone.dro", garbage, AdPlug.RATE_MIN - 1));
        assertThrows(IllegalArgumentException.class, () -> AdPlug.open("tone.dro", garbage, AdPlug.RATE_MAX + 1));
        assertThrows(IllegalArgumentException.class,
                     () -> AdPlug.open("tone.dro", garbage, Collections.<String, byte[]> emptyMap(), RATE, 2));
        final Map<String, byte[]> many = new HashMap<>();
        for (int i = 0; i <= AdPlug.MAX_COMPANIONS; i++)
        {
            many.put("file" + i, garbage);
        }
        assertThrows(IllegalArgumentException.class,
                     () -> AdPlug.open("tone.dro", garbage, many, RATE, AdPlug.EMULATOR_NUKED));
    }

    /**
     * Test the use after close and the bounds of a read.
     *
     * @throws IOException If failure.
     */
    @Test
    void testClose() throws IOException
    {
        final AdPlug music = AdPlug.open("tone.dro", resource("tone.dro"), RATE);
        final short[] target = new short[8];
        assertThrows(IndexOutOfBoundsException.class, () -> music.read(target, 0, 5));
        assertThrows(IndexOutOfBoundsException.class, () -> music.read(target, -1, 1));
        assertFalse(music.isClosed());
        music.close();
        music.close();
        assertTrue(music.isClosed());
        assertThrows(IllegalStateException.class, () -> music.read(target, 0, 1));
        assertThrows(IllegalStateException.class, music::getSubsongs);
        assertThrows(IllegalStateException.class, () -> music.play(1));
    }
}
