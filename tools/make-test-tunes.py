#!/usr/bin/env python3
#
# Copyright (C) 2013-2026 Byron 3D Games Studio (www.b3dgs.com) Pierre-Alexandre (contact@b3dgs.com)
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

"""Writes the test music of this project, made here from OPL register values of our own.

- tone.dro: DOSBox Raw OPL 2.0, three notes then silence, one subsong, 1,020 ms.
- tone.d00: EdLib packed version 3, two subsongs (two notes; one note), 70 Hz.
- tone.ksm and insts.dat: Ken Silverman Music and the instrument file it needs beside it.

Usage: tools/make-test-tunes.py <output folder>
"""

import os
import struct
import sys

# One instrument for every file, as OPL registers: a sustained FM tone.
MOD_CHAR, MOD_LEVEL, MOD_ADSR, MOD_SR, MOD_WAVE = 0x21, 0x20, 0xF2, 0x24, 0x00
CAR_CHAR, CAR_LEVEL, CAR_ADSR, CAR_SR, CAR_WAVE = 0x21, 0x00, 0xF2, 0x24, 0x00
FEEDBACK = 0x00

# F-numbers in block 4 (OPL clock 49,716 Hz): C, E, G and A.
C4, E4, G4, A4 = 345, 435, 517, 580


def dro():
    regs = [0x01, 0x20, 0x23, 0x40, 0x43, 0x60, 0x63, 0x80, 0x83, 0xE0, 0xE3, 0xC0, 0xA0, 0xB0]
    short_delay, long_delay = 0x70, 0x71
    index = {reg: i for i, reg in enumerate(regs)}
    data = bytearray()

    def write(reg, value):
        data.extend((index[reg], value))

    def wait(ms):
        # A long delay waits (value + 1) * 256 ms, a short one value + 1 ms.
        while ms > 256:
            data.extend((long_delay, 0))
            ms -= 256
        data.extend((short_delay, ms - 1))

    write(0x01, 0x20)
    for reg, value in ((0x20, MOD_CHAR), (0x40, MOD_LEVEL), (0x60, MOD_ADSR), (0x80, MOD_SR), (0xE0, MOD_WAVE),
                       (0x23, CAR_CHAR), (0x43, CAR_LEVEL), (0x63, CAR_ADSR), (0x83, CAR_SR), (0xE3, CAR_WAVE),
                       (0xC0, FEEDBACK)):
        write(reg, value)
    for fnum in (C4, E4, A4):
        write(0xA0, fnum & 0xFF)
        write(0xB0, 0x20 | (4 << 2) | (fnum >> 8))
        wait(300)
        write(0xB0, (4 << 2) | (fnum >> 8))
        wait(20)
    wait(60)
    header = b"DBRAWOPL" + struct.pack("<IIIBBBBBB", 2, len(data) // 2, 1020, 0, 0, 0, short_delay, long_delay,
                                       len(regs))
    return header + bytes(regs) + bytes(data)


def d00():
    # Layout: header (119 bytes), info text, instrument, tracks of the subsongs, sequence table, patterns.
    header_size = 119
    info = b"AdPlug decoder test\x00"
    instrument = bytes((CAR_ADSR, CAR_SR, CAR_LEVEL, CAR_CHAR, CAR_WAVE,
                        MOD_ADSR, MOD_SR, MOD_LEVEL, MOD_CHAR, MOD_WAVE, FEEDBACK)) + bytes(5)

    def note(value, hold):
        # Event word: high byte the rows to hold after this one (below 0x20), low byte the note
        # (12 * octave + semitone).
        return (hold << 8) | value

    set_instrument = 0xC000
    rest, pattern_end = 0x0000, 0xFFFF
    patterns = [
        [set_instrument, note(48, 15), note(52, 15), rest, pattern_end],  # subsong 1: C then E
        [set_instrument, note(55, 7), rest, pattern_end],                 # subsong 2: G
    ]
    speed = 0x20  # one row every four ticks (version 3)

    info_ptr = header_size
    inst_ptr = info_ptr + len(info)
    tracks_ptr = inst_ptr + len(instrument)
    tracks = [struct.pack("<HHH", speed, i, 0xFFFE) for i in range(len(patterns))]
    tpoin_ptr = tracks_ptr + sum(len(t) for t in tracks)
    tpoin = bytearray()
    offset = tracks_ptr
    for track in tracks:
        tpoin += struct.pack("<9H", offset, 0, 0, 0, 0, 0, 0, 0, 0) + bytes(9) + bytes(5)
        offset += len(track)
    seq_ptr = tpoin_ptr + len(tpoin)
    pattern_ptr = seq_ptr + 2 * len(patterns)
    seq = bytearray()
    body = bytearray()
    for pattern in patterns:
        seq += struct.pack("<H", pattern_ptr + len(body))
        body += struct.pack("<%dH" % len(pattern), *pattern)
    end_ptr = pattern_ptr + len(body)

    header = b"JCH\x26\x02\x66" + bytes((0, 3, 70, len(patterns), 0))
    header += b"Test".ljust(32, b" ") + b"b3dgs".ljust(32, b" ") + bytes(32)
    header += struct.pack("<6H", tpoin_ptr, seq_ptr, inst_ptr, info_ptr, 0, end_ptr)
    assert len(header) == header_size
    return header + info + instrument + b"".join(tracks) + bytes(tpoin) + bytes(seq) + bytes(body)


def ksm():
    # Instrument bytes in the order of CksmPlayer::setinst: carrier then modulator registers, then 0xC0.
    instrument = bytes((CAR_CHAR, CAR_LEVEL, CAR_ADSR, CAR_SR, CAR_WAVE,
                        MOD_CHAR, MOD_LEVEL, MOD_ADSR, MOD_SR, MOD_WAVE, FEEDBACK))
    insts = bytearray()
    for i in range(256):
        name = (b"tone" if i == 0 else b"").ljust(20, b"\x00")
        insts += name + instrument + bytes(2)

    track_inst = bytes(16)
    track_quant = bytes([240] * 16)  # no quantization: 240 / 240 = 1 tick
    track_chan = bytes([1] + [0] * 15)
    track_vol = bytes([63] + [0] * 15)
    # Note word: time in ticks of 240 Hz from bit 12, track from bit 8, 64 to play or 0 to stop, the
    # note index (1 to 62) in the low 6 bits.
    notes = []
    time = 1
    for index in (25, 29, 32):  # C, E, G
        notes.append((time << 12) | 64 | index)
        notes.append(((time + 60) << 12) | index)
        time += 72
    data = track_inst + track_quant + track_chan + bytes(16) + track_vol
    data += struct.pack("<H", len(notes)) + struct.pack("<%dI" % len(notes), *notes)
    return data, bytes(insts)


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    tunes = {"tone.dro": dro(), "tone.d00": d00()}
    tunes["tone.ksm"], tunes["insts.dat"] = ksm()
    for name, data in tunes.items():
        with open(os.path.join(out, name), "wb") as file:
            file.write(data)
        print("%s: %d bytes" % (name, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
