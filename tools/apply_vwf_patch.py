#!/usr/bin/env python3
"""
VWF patch applier for Tengai Makyou Ziria (Xbox 360).

Applies the Variable-Width Font patch to a COPY of default.exe (the decrypted PE).
Does NOT modify the original file. The XEX repack/re-sign step is separate.

See docs/vwf-patch-instructions.md for the full design.

Usage:
  python3 apply_vwf_patch.py <input.exe> <output.exe>
"""

import struct
import sys

# ---------------------------------------------------------------------------
# 1. Proportional Latin width table (byte table)
#    Index = char - 0x20, i.e. index 0 = space (0x20), 95 = DEL (0x7f).
#    Values are advances in the same unit as the existing full-width advance (12).
#    Range 0..15 (constrained by the 16-entry float LUT).
# ---------------------------------------------------------------------------

# Widths for printable ASCII 0x20..0x7e (95 chars), in order.
# Based on standard proportional-font metrics scaled to a 12-unit em.
PRINTABLE = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~"

WIDTHS = {
    ' ': 12, '!': 4,  '"': 6,  '#': 10, '$': 8,  '%': 11, '&': 9,  "'": 3,
    '(': 6,  ')': 6,  '*': 7,  '+': 8,  ',': 4,  '-': 6,  '.': 4,  '/': 6,
    '0': 8,  '1': 8,  '2': 8,  '3': 8,  '4': 8,  '5': 8,  '6': 8,  '7': 8,
    '8': 8,  '9': 8,  ':': 4,  ';': 4,  '<': 8,  '=': 8,  '>': 8,  '?': 8,
    '@': 11, 'A': 9,  'B': 8,  'C': 9,  'D': 9,  'E': 8,  'F': 8,  'G': 9,
    'H': 9,  'I': 4,  'J': 7,  'K': 9,  'L': 8,  'M': 11, 'N': 9,  'O': 10,
    'P': 8,  'Q': 10, 'R': 9,  'S': 8,  'T': 8,  'U': 9,  'V': 9,  'W': 12,
    'X': 9,  'Y': 9,  'Z': 8,  '[': 5,  '\\': 6, ']': 5,  '^': 7,  '_': 8,
    '`': 3,  'a': 7,  'b': 7,  'c': 7,  'd': 7,  'e': 7,  'f': 5,  'g': 7,
    'h': 7,  'i': 4,  'j': 4,  'k': 7,  'l': 4,  'm': 11, 'n': 7,  'o': 7,
    'p': 7,  'q': 7,  'r': 6,  's': 7,  't': 6,  'u': 7,  'v': 7,  'w': 10,
    'x': 7,  'y': 7,  'z': 7,  '{': 6,  '|': 4,  '}': 6,  '~': 8,
}

# Build the 96-byte table (index 0..95). Index 0 = space, 95 = DEL (0x7f).
byte_table = bytearray(96)
for i, ch in enumerate(PRINTABLE):
    assert i == ord(ch) - 0x20, f"index mismatch for {ch!r}"
    byte_table[i] = WIDTHS[ch]
byte_table[95] = 8  # DEL (0x7f), rarely used

# Sanity: every value fits the 16-entry LUT.
assert all(0 <= b <= 15 for b in byte_table), "width out of LUT range"

# ---------------------------------------------------------------------------
# 2. Float LUT: LUT[w] = (float)w, for w in 0..15 (big-endian).
# ---------------------------------------------------------------------------
float_lut = b''.join(struct.pack('>f', float(w)) for w in range(16))

# ---------------------------------------------------------------------------
# 3. Instruction patches. Ghidra VA -> (old_bytes_hex, new_bytes_hex).
#    File offset = .text raw 0x149a00 + (ghidra_va - 0x550000).
# ---------------------------------------------------------------------------
TEXT_RAW = 0x149a00
TEXT_VA  = 0x550000

def g2f(va):
    return TEXT_RAW + (va - TEXT_VA)

# (Ghidra VA, old hex, new hex, mnemonic)
PATCHES = [
    # Measure pass (integer advance)
    (0x5cbc64, '8152fb70', '39529688', 'addi r10,r18,-0x6978   (byte table base)'),
    (0x5cbc6c, '7d6a5a14', '7d4a48ae', 'lbzx r10,r10,r9        (width)'),
    (0x5cbc70, '396bfff6', '7d6a5a14', 'add  r11,r10,r11       (accumulate)'),
    # Draw pass: glyph-load compression (5 instr -> 1 lhzx + 4 stash)
    (0x5cbd04, '39370001', '7cabba2e', 'lhzx r5,r11,r23        (glyph code)'),
    (0x5cbd08, '7d0bb8ae', '556ef83c', 'srwi r14,r11,0x1       (recover index)'),
    (0x5cbd0c, '7ceb48ae', '39f29688', 'addi r15,r18,-0x6978   (byte table base)'),
    (0x5cbd10, '5506403e', '7dcf70ae', 'lbzx r14,r15,r14       (width byte)'),
    (0x5cbd14, '7cc53b78', '39f296e8', 'addi r15,r18,-0x6918   (float LUT base)'),
    # Draw pass: advance (float)
    (0x5cbe80, 'c016fb68', '55ce103a', 'rlwinm r14,r14,0x2,0,0x1d (width*4)'),
    (0x5cbe84, 'ed20e828', '7dcf742e', 'lfsx f14,r15,r14       (float width)'),
    (0x5cbe88, 'efe9f82a', 'efeef82a', 'fadds f31,f14,f31      (advance)'),
]

# Data locations (file offsets in the PE).
BT_FILE  = 0x715688   # XEX 0x82729688
LUT_FILE = 0x7156e8   # XEX 0x827296e8

# ---------------------------------------------------------------------------
def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    src, dst = sys.argv[1], sys.argv[2]

    with open(src, 'rb') as f:
        exe = bytearray(f.read())

    # Verify free block is empty before writing data.
    if any(exe[BT_FILE:BT_FILE + 96]):
        raise SystemExit("ERROR: byte-table region is not zero — aborting.")
    if any(exe[LUT_FILE:LUT_FILE + 64]):
        raise SystemExit("ERROR: LUT region is not zero — aborting.")

    # Apply instruction patches.
    for va, old, new, mnem in PATCHES:
        f = g2f(va)
        cur = bytes(exe[f:f + 4]).hex()
        if cur != old:
            raise SystemExit(
                f"ERROR at 0x{va:08x}: expected old {old}, found {cur} — "
                f"input may already be patched or is a different build."
            )
        exe[f:f + 4] = bytes.fromhex(new)
        print(f"  patched 0x{va:08x}: {old} -> {new}  ({mnem})")

    # Write width table + LUT.
    exe[BT_FILE:BT_FILE + 96] = byte_table
    exe[LUT_FILE:LUT_FILE + 64] = float_lut
    print(f"  wrote byte table (96 B) @ 0x{BT_FILE:07x}")
    print(f"  wrote float LUT  (64 B) @ 0x{LUT_FILE:07x}")

    with open(dst, 'wb') as f:
        f.write(exe)

    print(f"\nWrote patched image to: {dst}")
    print(f"Width table ({len(PRINTABLE)} printable ASCII chars):")
    for row in range(0, len(PRINTABLE), 16):
        chars = PRINTABLE[row:row + 16]
        widths = [WIDTHS[c] for c in chars]
        print('   ' + ' '.join(f'{c}={w:2d}' for c, w in zip(chars, widths)))


if __name__ == '__main__':
    main()
