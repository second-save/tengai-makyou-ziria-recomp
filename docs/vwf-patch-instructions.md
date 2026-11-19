# VWF Patch — Exact PowerPC Instruction Sequence

Target: `default.exe` (decrypted PE) / `default.xex` (game file).
Function: `FUN_005cbb08` (string → vertex buffer). Ghidra addresses shown.

## 1. Free-space layout (in `.data`)

Byte table + float LUT share one verified-clean 256-byte block.

| Data | XEX VA | File offset | Size |
|---|---|---|---|
| **Byte width table** | `0x82729688` | `0x715688` | 96 B (indices 0–95) |
| **Float LUT** | `0x827296e8` | `0x7156e8` | 64 B (16 × `float`: 0.0f…15.0f) |

Base register: `r18 = 0x82730000` (already set in both passes).

- Byte table offset from r18: `-0x6978` (-27000) → `addi rX,r18,-0x6978` (imm `0x9688`).
- LUT offset from r18:      `-0x6918` (-26904) → `addi rX,r18,-0x6918` (imm `0x96e8`).

Block verified clean: no `u32` data pointer, no `lis`+`addi` code ref, no `.reloc`
relocation into it.

## 2. Measure pass (integer — centering width)

ASCII index `r9 = char - 0x20` (set at `0x5cbc58`, still valid here). Accumulator `r11`.

| Ghidra | Old bytes | New bytes | Instruction |
|---|---|---|---|
| `0x5cbc64` | `8152fb70` | `39529688` | `addi r10,r18,-0x6978` (table base) |
| `0x5cbc68` | `38e70001` | `38e70001` | `addi r7,r7,0x1` (string ptr; **unchanged**) |
| `0x5cbc6c` | `7d6a5a14` | `7d4a48ae` | `lbzx r10,r10,r9` (width = table[index]) |
| `0x5cbc70` | `396bfff6` | `7d6a5a14` | `add r11,r10,r11` (accumulate) |

Old behavior: `r11 += 12; r11 -= 10` (net `+2`). New: `r11 += width[index]`.

## 3. Draw pass — glyph-load compression (frees 4 slots)

The ASCII→glyph 16-bit load (5 instructions, `0x5cbd04–0x5cbd14`) is replaced by a
single `lhzx` (big-endian halfword load — identical result on PPC), freeing four
slots that stash the per-glyph width.

| Ghidra | Old bytes | New bytes | Instruction |
|---|---|---|---|
| `0x5cbd04` | `39370001` | `7cabba2e` | `lhzx r5,r11,r23` (glyph code; replaces 5 instr) |
| `0x5cbd08` | `7d0bb8ae` | `556ef83c` | `srwi r14,r11,0x1` (recover index from index*2) |
| `0x5cbd0c` | `7ceb48ae` | `39f29688` | `addi r15,r18,-0x6978` (byte table base) |
| `0x5cbd10` | `5506403e` | `7dcf70ae` | `lbzx r14,r15,r14` (width byte) |
| `0x5cbd14` | `7cc53b78` | `39f296e8` | `addi r15,r18,-0x6918` (float LUT base) |

`r5` (glyph code) now produced by `lhzx`; consumed unchanged by `rlwinm` at
`0x5cbd18` and the `bl FUN_006c4640` at `0x5cbd1c` (both untouched).

Registers `r14`, `r15` are **verified free** across the entire draw loop
(0x5cbcd0–0x5cc050) and across the `bl FUN_006c4640` call. `FPR f14` is free.

## 4. Draw pass — advance (float cursor)

| Ghidra | Old bytes | New bytes | Instruction |
|---|---|---|---|
| `0x5cbe80` | `c016fb68` | `55ce103a` | `rlwinm r14,r14,0x2,0,0x1d` (width×4) |
| `0x5cbe84` | `ed20e828` | `7dcf742e` | `lfsx f14,r15,r14` (float width via LUT) |
| `0x5cbe88` | `efe9f82a` | `efeef82a` | `fadds f31,f14,f31` (advance) |

Old behavior: `f31 += (12.0 − 10.0) = 2.0`. New: `f31 += (float)width[index]`.

## 5. Data to write into the free block

Byte table (96 B) — index = `char − 0x20`; entry 0 (space) unused by the ASCII
branch (space has its own `+12` path), set it to 12 defensively. Entries 1–95 are
the **proportional advance** for printable ASCII `0x21`–`0x7f`, authored in the
same unit as the existing full-width `12`.

Float LUT (16 × `float`, big-endian, at `0x827296e8`): `0.0f, 1.0f, …, 15.0f`.
The byte table must hold values ≤ 15 (it will — proportional Latin widths sit in
the 2–12 range).

## 6. Verified correctness facts

- `lhzx r5,r11,r23` ≡ old `(mem[r23+idx*2]<<8) | mem[r23+idx*2+1]` (big-endian
  PPC; `r23=0x8272e0a0` even, `idx*2` even → 2-byte aligned).
- `srwi r14,r11,1` = `rlwinm r14,r11,31,0,30`; verified `66>>1 = 33`.
- Measure & draw passes read the **same** byte table; LUT is the identity map
  (`LUT[x] = (float)x`), so centering (measure) and cursor (draw) stay consistent.
- All `addi` immediates are within signed 16-bit range.

## 7. Remaining work before applying

1. **Author the 95 Latin widths** in the byte table.
2. **Apply** the 12 byte patches above (5 draw + 4 measure + 3 advance… see note).
3. **Repack / re-sign the XEX** — `default.xex` section data is encrypted, so the
   patch must go through decrypt → edit PE sections → re-encrypt → re-sign. This is
   a separate tooling step, not yet done.

Note: draw-pass patches are 5 (glyph-load block) + 3 (advance) = 8 bytes-patches;
measure pass = 4 (one is a no-op keep). Total 12 instruction slots touched.
