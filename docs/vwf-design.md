# VWF (Variable-Width Font) Patch — Design

## Goal
Replace the fixed-width Latin/ASCII glyph advance in Tengai Makyou Ziria with a
**per-glyph width lookup**, so Latin text renders proportionally (like real text)
instead of every character getting the same narrow 2px advance.

## Current state (confirmed facts)

The font system in `default.exe`:

- **Full-width Shift-JIS** glyphs: advance **12** units.
- **Space**: advance **12** units.
- **ASCII/Latin** (0x21–0x7F): advance **2** units (12 − 10, a fixed narrow width).
- Glyph cell ≈ **12 × 13 px**.

The draw routine is `FUN_005cbb08` (Ghidra `0x5cbb08`). It has two passes:

1. **Measure pass** (computes string width for centering): integer arithmetic.
   - `lwz r10, _DAT_8272fb70` (12) + `subi r11,r11,0xa` (−10) → ASCII advance = 2.
   - Patch site: instruction at **`0x5cbc70`** (`subi r11,r11,0xa`).
2. **Draw pass** (writes vertex quads): float arithmetic.
   - ASCII advance = `_DAT_8272fb68 − 10.0`, where `10.0` lives at XEX **`0x8204759c`** (file `0x4759c`).

The font loader `FUN_006c4580` already builds a **per-glyph width table**:

- `DAT_82c4dd10[]` (float) ← IGB glyph entry field `+0x18`.
- Referenced 26× across the draw code. This is the width (in atlas UV units) of each
  glyph's bitmap within the texture — it is *not* the cursor advance, which is fixed.

## Design decision: where widths come from

### ✅ RESOLVED — `DAT_82c4dd10` is NOT a screen-space advance table

Verified from the draw-pass disassembly (`FUN_005cbb08`):

- `DAT_82c4dd10` is read with **`lwzx` (load word / integer)** and stored with
  **`stw` (store word / integer)** into the vertex buffer at offset `+0x8`:
  ```
  005cbe78: 7d2ad82e   lwzx r9,r10,r27    ; r9 = DAT_82c4dd10[atlas_row]
  005cbe7c: 913f0008   stw  r9,0x8(r31)   ; vertex[+0x8] = that integer
  ```
  → The decompiler's `*(float *)` cast was wrong; the value is a **raw 32-bit
  integer**, not a float.
- It is indexed by **atlas row**, not per-glyph:
  `DAT_82c4dd10[ glyphIndex / _DAT_82c4ddc4 + _DAT_8272fb0c ]`
  (`_DAT_82c4ddc4` = glyphs per row, `_DAT_8272fb0c` = row base offset).
- It is stored into the vertex as **UV/texcoord metadata**, separate from the x/y
  position floats (`stfs f31` / `stfs f30`).
- The screen-space cursor advance is a **separate, fixed** value (12 full / 2 ASCII).
- The runtime glyph metrics `_DAT_8272fb64` / `_DAT_8272fb68` / `_DAT_8272fb6c`
  are **all `0` in the static file** — they are set at runtime (from the IGB), so a
  static patch can't rely on them.

**Conclusion:** `DAT_82c4dd10` is atlas/texcoord bookkeeping, not screen advance.
Option A is **not** viable without also decoding the texture→screen mapping (which
depends on runtime-set values). Go with **Option B**.

### Option B — new Latin width table (chosen)
Add a static per-character advance table in free space, indexed by `char − 0x20`
(95 entries for `0x20`–`0x7F`, or a full 256-byte table for simplicity), and have
the ASCII branch of both passes load the advance from it instead of the fixed
`12 − 10`.

- Each entry is the **screen-space advance** (same unit as the existing 12/2).
- Independent of the IGB atlas — robust to the deferred texture extraction.
- Needs a small table + possibly a code stub (see "Free space" below).

## Patch sites (exact)

| Pass | Address | Current | Change |
|---|---|---|---|
| Measure | Ghidra `0x5cbc70` (XEX `0x825cbc70`) | `subi r11,r11,0xa` | load per-glyph width, add to `r11` |
| Draw | float constant `10.0` @ XEX `0x8204759c` (file `0x4759c`) | `_DAT_8272fb68 − 10.0` | `_DAT_8272fb68`-independent per-glyph advance |

Note: PowerPC `subi`/`lwz` are fixed-width 4-byte instructions, so replacing one
instruction with a load+add may require a short jump to a patch stub in free space
or careful register reuse — plan for that.

## Free space (for Option B or a stub)
- Need to survey `.data` / `.rdata` for unused zero-filled padding to place a 95-entry
  table and/or a code stub. (To be done before Option B.)

## What this does NOT cover (yet)
- **Repacking `font_ascii.dds`** with proportional glyph bitmaps. That's a separate
  step, blocked on the `@CNSigb` IGB texture extraction (see NOTES.md).
- **Full-width Japanese** stays fixed 12 (that's normal for CJK and out of scope for
  a Latin VWF).

## Free space (for Option B table + stub)

### First-pass survey was WRONG — corrected
An initial zero-byte scan found ~721 KB of "padding", but that was misleading.
Most large zero runs are **zero-initialized runtime data** referenced by code via
**`lis`/`addi` split-address loads** (the XEX address is split across two
instructions, invisible to a plain `u32`-pointer scan). Examples:

- `.data` 15,799 B block @ XEX `0x82752048` → **992** `lis`/`addi` refs.
- `.rdata` 12 KB blocks @ `0x15757`/`0x25757`/`0x35757` → referenced by pointer tables.
- `.data` BSS tail (~8 MB, `rawsize 0xa2e00` vs `vsize 0x844178`) → zero-filled at
  load, **not in file**, can't hold static data.

### Correct scan (verified against all reference types)
Filtered zero runs ≥ 256 B that have **no** `u32` data pointer, **no** `lis`/`addi`
code ref, **and** no `.reloc` relocation into them. **79 clean runs** found in `.rdata`.

**Chosen location:**

| Field | Value |
|---|---|
| Section | `.rdata` (read-only, fine for a lookup table) |
| File offset | `0x4b31b` |
| XEX VA | `0x8204b31b` |
| Size | **957 B** (0x3bd) |

Plenty for a 95-entry or 256-byte width table. Secondary candidates of 500 B are at
`0xb88a3` (`0x820b88a3`).

## Open questions to resolve before writing code
1. ~~Is `DAT_82c4dd10[glyph]` in the same units as the cursor advance?~~ **RESOLVED: no — it's integer atlas/texcoord metadata, not screen advance. Use Option B.**
2. ~~What glyph index does the ASCII branch compute?~~ The ASCII branch computes an index into an ASCII→glyph table (at `-0x7d8d1f60` = XEX `0x8272e0a0`), then `glyph / glyphsPerRow` gives the atlas row. Not needed for Option B.
3. ~~Where is the safe free space for the table/stub?~~ **RESOLVED: `.rdata` file `0x4b31b` (XEX `0x8204b31b`), 957 B, verified no pointer/lis+addi/reloc refs.**
4. Does the measure pass need to match the draw pass exactly (centering correctness)? **Yes** — both passes must use the same per-glyph advance, or centered text will drift.
5. What advance value per glyph? For Option B we author these directly (e.g. proportional widths in the 0–12 range). The existing atlas glyph bitmaps are drawn at their stored UV width, so the advance table should match the *intended* glyph pitch we bake into the repacked atlas later.
