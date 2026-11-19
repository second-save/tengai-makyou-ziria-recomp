# Tengai Makyou Ziria (Xbox 360) — Reverse Engineering Notes

## Binary identity (default.exe / Ghidra)
- **Format:** PE32 (machine 0x1F2 / x86_64 header) wrapping **PowerPC Xenon** code.
- **Ghidra language:** `PowerPC:BE:64:Xenon`, compiler spec `default`.
- **Image base:** `0x00400000`. Entry point: `0x008bb818`.
- **Functions:** 12,207 (all auto-named `FUN_*` — no symbols; PDB path `f:\ZiriaWin\Master\ZiriaXenon.pdb` not shipped).
- **Engine:** **Intrinsic Alchemy v3.5** (Insomniac middleware), static build, "Built … Nov 29 2005".
  - Class-name prefix `ig*` throughout (e.g. `igTextureList`, `igTextFileResolver`, `igDdsLoader`, `igStringTable`).
- **Sections:** `.rdata` `0x410000–0x53ffff`, `.pdata`, `.text` `0x550000–0xaaffff`, `PSFD00`, `.data` `0xac0000–0x130ffff`, `.XEXID`, `.XBLD`, `.reloc`, `.idata`.
- **No imports** (fully statically linked).

## Font / text findings
- **Font asset:** `font_DDS.cns` — string at VA `0x004c7eec` (in `.rdata`).
  - A `.cns` (Alchemy script) that defines a **DDS bitmap font**. DDS = texture atlas.
  - No direct pointer xref found in code/data (resolved by name through the CNS loader at runtime).
- **Text encoding:** **Shift-JIS** confirmed. Message/name strings in `.rdata` (e.g. around `0x004c7d80`):
  - `自来也` (Jiraiya), `綱手` (Tsunade), `大蛇丸` (Orochimaru), `芭蕉` (Bashō), `悪路王`, etc. — the Ziria cast.
  - String table uses `M2/M22/M23/M33/M35/M394` numeric message IDs followed by Shift-JIS text.
- **Relevant engine classes (strings):**
  - `igTextFileResolver` `0x00505b64`
  - `igDdsLoader` `0x0050f6d8`
  - `igStringTable` / `igStringObj` `0x005203ac+`
  - `igCharMetaField`, `igStringMetaField` `0x00415e5c` / `0x00415f0a`
- **NOT font-related (avoid confusion):**
  - `_binWidthIgb` `0x00503f1c`, `_vectorWidth` `0x00509868` are **Alchemy shader/parameter meta-field names** (vertex stream / sampler width), not glyph metrics.
- **Other assets:** `w_battle.dds` `0x004868fc`, `maptex_%03d.igb`, `nowLoadingTex.igb`, `scam_syM00.igb`.

## Archive format (data0.afs + data0.sfh)
- **data0.afs** = AFS archive. Header `AFS\0`, then `u32 numFiles` (1309), then 1309 × 8-byte entries `(u32 offset, u32 size)` little-endian. File data aligned to 0x800.
- **data0.sfh** = index. Header `STFS2`, `u32 numFiles` (big-endian) at 0x08, SFH size at 0x10. Then 1309 fixed **68-byte** entries (48-byte filename + 20-byte metadata). Entry order matches AFS order 1:1.
- `.cns` files are **not** plain scripts — they are **Alchemy IGB** containers (magic `@CNSigb\0`, version `100`).
  - IGB layout: 40-byte header; `u32 infoTableSize` at 0x20; `u32 numElements` at 0x24; info table (length-prefixed strings, variable-length int encoding) from 0x28; **object data** (textures embedded) after the info table.
- **No standalone `.dds` files exist in the archive** — the font texture `font_ascii.dds` is **embedded** inside `font_dds.cns` as raw pixel data (DXT/CLUT blocks), not a standard DDS with header.

## Font extraction (done — but texture image not yet decodable)
- Extracted to `extracted/`:
  - `font_dds.cns` (4,862,466 bytes) = IGB scene; references `font_ascii.dds` (the Latin/ASCII font), `rubi_a` (ruby/furigana), `36a_suu_0` (numbers), plus UI textures (MenuBase, Window0, Shop, compass.tga…).
  - `btl_dds.cns` (787,755 bytes) = battle font IGB.
  - `font_dds_object_data.bin` (4,717,008 bytes) = raw IGB object data (embedded textures).
  - `font_dds_header_info.bin` (145,458 bytes) = header + info table.
- **Format distinction (important):**
  - `.igb` files = **new** Alchemy IGB (magic cookie `0xFADA` at 0x28, version 8). Parseable by the open-source `igb-blender` parser.
  - `.cns` files = **old** Alchemy IGB (`@CNSigb\0` magic, version `"100"`, NO 0xFADA cookie). The font lives here. The `igb-blender` parser does NOT handle this variant.
  - Old header: 40 bytes → `u32 infoTableSize` at 0x20 (145,418), `u32 numElements` at 0x24 (5120); info table (length-prefixed strings: `igInfoList`, `Texture`, `font_ascii.dds`, …) from 0x28; **object data** from 0x23832.
- The `.dds`/`.tga` names are logical texture names in the scene graph; the pixels are serialized in the object data. The object data is a **serialized object graph** (variable-length-int encoding), not a raw pixel dump — hence no plain CLUT/DXT blocks found by linear scan.
- **To get a viewable image:** either (a) use the Alchemy SDK "Finalizer" tool (the community's standard IGB texture extractor), or (b) write a dedicated parser for the old `@CNSigb` object-graph format. Reference implementation (new format only): `github.com/KaikoClanworth1/igb-blender` (`igb_format/igb_reader.py`).

## Font pipeline (found — text-draw routine located)
**Address mapping (corrected 2026-11-19):** `default.exe` is a **flat memory image**: file offset = address - `0x82000000` for every section. The PE header's raw pointers (e.g. `.text` raw `0x149a00`) are leftovers from the original link and must not be used. Proof: the XEX entry point `0x824BB818` is an `mflr r12` prologue at file `0x4BB818`, and 246 of 250 sampled `.pdata` entries hit a prologue with this mapping (about 10% with the PE raw pointers).

Consequences for everything below in this file and in `docs/vwf-*.md`:
- Ghidra loaded the file as a PE using the raw pointers, so a Ghidra `.text` address `G` is really XEX address `G - 0x400000 + 0x82000000 - 0x6600`. The "Ghidra 0x5cbb08 = XEX 0x825cbb08" style labels are wrong.
- The `.data` mapping used for the VWF tables (file `0x6ac000` = XEX `0x826c0000`) is wrong by 0x14000. **The VWF patch in `build/` very likely reads its width table from the wrong place and is broken.** It was never run. It will be redone as a host-side hook in the recomp, so it is not being fixed.
- Function and data addresses quoted in the font sections need re-deriving before use.

### Font loader — `FUN_006c4580` (Ghidra `0x6c4580`)
- Loads `font_DDS.cns` (via `FUN_005700f0`), then reads glyph entries into two global arrays:
  - `DAT_82c4dba8[]` (int)   = glyph entry field `+0x04`
  - `DAT_82c4dd10[]` (float) = glyph entry field `+0x18`  ← **per-glyph width table** (referenced 26× across the draw code)
  - `DAT_82c4dc28[]` = array of pointers to the IGB glyph objects.

### Glyph lookup — `FUN_006c4640` (Ghidra `0x6c4640`)
- Maps **Shift-JIS code → glyph index**. Uses a `ushort` lookup table at XEX `0x8272abb8` (file `0x716bb8`), with hard-coded range partitions (0x824e, 0x829f, 0x889f, 0x93de, 0x989f). When `_DAT_8272fb0c == 9`, returns `code - 0x824e` (the 0–9 digit range).

### Text draw — `FUN_005cbb08` (Ghidra `0x5cbb08`)
- The string→vertex-buffer routine. Reads per-glyph UV width from `DAT_82c4dd10[glyph]` and advances the cursor by fixed amounts:
  - full-width Shift-JIS: advance `_DAT_8272fb70` = **12**
  - space: advance `0xc` = **12**
  - ASCII/Latin: advance `12 − 10` (i.e. narrower; disasm shows a `−0xa` adjustment) — confirm exact value.
- Glyph cell ≈ **12 × 13 px** (font metrics struct at XEX `0x8272fb00`, file `0x71bb00`: `+0x14`=12 int, `+0x18`=13 int, plus floats 1.5 / 0.95 / 2.5 / −17.4 / −48.55).

### VWF conclusion
The font **already has a per-glyph width table** (`DAT_82c4dd10`, populated from the IGB at `entry+0x18`). The fixed cursor advance is the `12`/`space 12`/`ASCII 12−10` logic in `FUN_005cbb08`. A VWF patch = replace the fixed ASCII advance with a lookup into the per-glyph width table (or repurpose `DAT_82c4dd10`), and ensure the Latin glyph atlas (`font_ascii.dds`, embedded in `font_dds.cns`) has proportional glyph spacing.

## VWF patch — DESIGNED, APPLIED, REPACKED (done)
Design: `docs/vwf-design.md`; exact instructions: `docs/vwf-patch-instructions.md`.
- **Approach (Option B):** new static Latin width table, not the atlas metadata `DAT_82c4dd10` (that is integer texcoord bookkeeping, verified via `lwzx`/`stw`).
- **Tables:** byte width table (96 B) @ XEX `0x82729688` (file `0x715688`) + identity float LUT (16 × `float`) @ `0x827296e8`. Both in a verified-clean `.data` block (no ptr/`lis`+`addi`/reloc refs).
- **Measure pass** (`0x5cbc64`): `lwz`+`subi` → `addi`+`lbzx`+`add`.
- **Draw pass:** glyph 16-bit load compressed 5→1 instr (`lhzx`), freeing 4 slots that stash the width; advance (`0x5cbe80`) becomes `lfsx`+`fadds` from the LUT. Scratch regs r14/r15/f14 verified free across the whole draw loop + `FUN_006c4640` call.
- **Tools:** `tools/apply_vwf_patch.py` (patches basefile), `tools/repack_xex.sh` (decrypt→splice→re-encrypt).
- **Deliverable:** `build/default_vwf.exe` (patched basefile) and `build/default_vwf.xex` (re-encrypted, retail-format uncompressed, 7,778,304 B — byte-identical basefile on round-trip).
- **XexTool v7.0** (native arm64, in game dir) handles decrypt/encrypt. Repack flow: `-c b -e u` → splice basefile at `0x3000` → `-e e -c u`.
- **NOT retail-signed** (no MS key) — runs on Xenia / RGH-JTAG, not unmodded retail.

## Tooling
- Ghidra headless: `$GHIDRA_HOME/support/analyzeHeadless` (Ghidra 11.3.1; local install lives in the sigma-harmonics-translation-tools checkout)
- Ghidra MCP is pointed at the live `default.exe` program.

## XEX header facts (2026-11-19, parsed with Python struct)
- **Correction:** the "No imports" line above is about the inner PE only. The XEX header imports **xboxkrnl.exe (273 records)** and **xam.xex (76 records)** — records include thunk+variable pairs, so roughly half that many distinct functions.
- Title ID `485507D2`, entry `0x824bb818`, image base `0x82000000`, stack `0x40000`, has TLS header.
- Static libs, all SDK **2.0.2417** (launch-era): D3D9, D3DX9, XGRAPHC, XNET, XAUD, XMP, XONLINE, XAPILIB, LIBCPMT, XBOXKRNL. D3D is statically linked into the game (no symbols).
- `data0.sfh` extensions: 1071 cns, 219 igb, 6 tga, 5 bin, 5 cla, 3 acx. Movies are CRI Sofdec `.sfd` (Data_3), audio `bgm.afs`/`voice.afs`.
- `ziria.ini` is a debug boot script (start mode, map, player pos, party, levels, encounters on/off) — usable to jump straight to any map for testing.
- The VWF-patched xex in `build/` has never been run anywhere.

## Phase 0 findings (2026-11-19)
- **Repo:** `ziriar/` is now its own git repo (was inside the home-folder repo). Game data, Ghidra projects, `build/` and the third-party `tools/igbparse_reference.py` are ignored. No remote yet; it will go under the `second-save` org.
- **Existing English patch:** none found for the 360 remake. Only the 1989 PC Engine CD original has one (LIPEMCO!, Dec 2023). Gaijinworks once planned an official localization of the remake and cancelled it.
- **Xenia status** (title ID `485507D2`):
  - xenia-project master: crashes at/after intros (game-compatibility #1789).
  - xenia-canary: boots and plays, but **softlocks in battle** (xenia-canary/game-compatibility #36).
  - **xenia-edge ≥ d39b10a (Aug 2026): battles work; a full 50 h playthrough was completed** (Left-Empty, Sept 2026). One known glitch: the Hoteimaru flashback when first entering Gotemba renders very dark. `precise_interpolation=false` fixes line artefacts on models.
- **Battle softlock cause, as debugged by nero81af on canary (relevant to our runtime):** the game-logic thread spin-polls a memory address near `0x82EBE384` that the emulator never updates; not a kernel wait. Hot function `0x82646A88` (timer compute), called from a state machine at `0x82155C28`. Music and rendering continue on other threads. Whatever xenia-edge changed around d39b10a to fix this is something our runtime must also get right — find that commit before writing the kernel shim.
- **Mac reference emulator:** XeniOS (xenios-jp/XeniOS, based on xenia-edge, Metal, Apple Silicon) v2.3.3 — downloaded, signature checked (notarized Developer ID), **not yet run**. Alternative: macXenos 1.0.2 (canary-based, so may still have the battle softlock).
- **ReXGlue on macOS:** official docs list only Windows (D3D12) and Linux (Vulkan), x64. Third-party ReXGlue projects ship macOS arm64 builds through MoltenVK (Project8Recomp), and one fork claims Metal (LibertyRecomp). Not verified by building.

## Battle softlock, second look (2026-11-19, corrected)
- `0x82646A88` **is a frame-pacing timer**, as the Xenia report said: it calls QueryPerformanceFrequency (`0x824B9198`) once, caches freq/60 and freq/1000, then on each call reads QueryPerformanceCounter (`0x824B91D0`), computes the milliseconds left until the next 1/60 s boundary and calls Sleep(ms + 1) (`0x824B9190`).
- An earlier version of this note called it zlib `deflate` and blamed CPU accuracy. That was wrong: it was disassembled 0x6600 bytes away from the real function because of the address-mapping mistake described below.
- Why Canary hangs there and xenia-edge >= d39b10a does not is **unknown**. Edge has its own guest thread scheduler; timing or scheduling is the more likely area. Not bisected.

## Reference run in XeniOS (2026-11-19)
- XeniOS 2.3.3 (xenia-edge based, Metal, arm64 JIT), kept at `tools/XeniOS.app` (git-ignored). Launch: `tools/XeniOS.app/Contents/MacOS/XeniOS "<game dir>/default.xex" --volume=0 --log_file=build/xenios.log`. It has no `--help` and no `--mute`; `--apu=nop` exists but is untested. SIGTERM does not stop it; use `kill -9`.
- **Result: boots to the title screen** (天外魔境 ZIRIA, PRESS START) with default settings. Not driven past the title yet, so new game, maps and battles are unconfirmed on this build.
- **Import list:** `docs/imports.txt` (from the emulator log): **142 xboxkrnl + 38 xam** entries with names and thunk addresses. Xenia lacks only `VdInitializeEDRAM` and `XeKeysConsoleSignatureVerification`, and the game runs without them. This is the full to-do list for the recomp's kernel layer.
- **Threads at boot:** main thread (entry `0x824BB818`), plus threads at `0x822E2B68`, `0x82658510` (×2), `0x82646B30` (created suspended).
- **Files touched at boot:** `D:\data\data0.afs` (22 opens), `D:\drivers.ini`, `cache:\font_dds.cns` (the game copies the font to the cache partition), `\Device\Harddisk0\Cache0`.

## Phase 1: CPU recompilation (2026-11-19)
- XenonRecomp (hedge-dev, commit ddd128b) added as a submodule in `thirdparty/XenonRecomp`, built natively on arm64 macOS. Local changes are kept in `recomp/patches/xenonrecomp.patch` (apply with `git -C thirdparty/XenonRecomp apply ../../recomp/patches/xenonrecomp.patch`):
  - new instructions: `bso`, `bns`, `bsolr`, `bnslr`, `mulhd`, `mulhdu`, `vsel128`, `vandc`, `vctuxs` (832 uses in this game, mostly `bso` after float compares, i.e. NaN checks);
  - a guard that reports a zero-sized function instead of looping forever, and an `XR_TRACE` env var that prints each address being analysed.
- Config: `recomp/config/ziria.toml`. Register save/restore helpers: `__savegprlr_14` `0x8268D470`, `__restgprlr_14` `0x8268D4C0`, `__savefpr_14` `0x8268DF80`, `__restfpr_14` `0x8268DFCC`, `__savevmx_14` `0x8268FA00`, `__restvmx_14` `0x8268FC98`, `__savevmx_64` `0x8268FA94`, `__restvmx_64` `0x8268FD2C`.
- XenonAnalyse finds 711 jump tables (`recomp/config/ziria_switch_tables.toml`). 77 of them sit in functions that have no `.pdata` entry and get cut short; `recomp/tools/fix_switch_functions.py` derives manual boundaries for them (62 ranges after merging) from the recompiler log.
- **Result: the whole executable translates to C++ with zero errors and zero unknown instructions** (29,430 functions, 120 source files, 94 MB, about 2 s). Output goes to `recomp/ppc/` and is git-ignored: it is derived from the game and must never be committed.
- Not done yet: compiling that C++, `setjmp`/`longjmp` addresses, and checking the function count (Ghidra saw 12,207 and `.pdata` lists 13,647, so many of the 29,430 are small fragments the analyser split off).
- Wrong addresses in the config make XenonRecomp hang or mis-split silently. macOS has no `timeout`; run it under `perl -e 'alarm 120; exec @ARGV' ...`.
- Compile check: sample generated files compile to arm64 Mach-O objects with Apple clang (`-std=c++20`, includes: `recomp/ppc`, `XenonUtils`, `thirdparty/simde`). The full set has not been compiled or linked.

## First native run (2026-11-19)
- `recomp/CMakeLists.txt` builds all generated code into `build/recomp/ziria` (27 MB arm64, about 2 min from clean at `-O1`). Build: `cmake -S recomp -B build/recomp -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build/recomp ziria`.
- All 120 generated files compile and link. The only unresolved symbols were the **169 kernel/xam import functions**; no recompiled function is missing, so the function boundaries are consistent.
- `recomp/src/main.cpp` is a minimal runtime: 4 GB guest address space, XEX loaded with XenonUtils (it decrypts the retail `default.xex` directly, no XexTool needed), function table, stack at `0x70000000`, r13 block at `0x7FFF0000`. Imports are aborting stubs generated by `recomp/tools/gen_import_stubs.py`; names listed in `recomp/src/implemented_imports.txt` are skipped once they have real implementations.
- **Result: the game's own startup code runs natively and stops at its first kernel call, `NtAllocateVirtualMemory`** (called from `0x824BDBD8`). Nothing is implemented beyond that.
- Loader pitfall: the section table lists `.reloc` beyond the loaded image; copying it reads past the buffer.

## Dialogue UI as seen in XeniOS (user screenshot, `build/reference/xenios_dialogue_miyo.jpg`)
- New game works in XeniOS and reaches the opening dialogue with 3D characters rendering correctly.
- Dialogue window: a separate speaker-name plate (美代ちゃん) above a three-line text box, about 16 full-width characters per line as used, with a flame icon as the "next page" prompt.
- **Furigana** is drawn in a small font above kanji (じらいあ over 自来也, たびやくしゃ over 旅役者), including on the name plate. The script therefore carries ruby markup, and each line reserves vertical space for it. English needs no ruby, so that space is available.
- **Coloured keywords**: 旅役者 and its furigana are green, so the script has inline colour codes that must survive translation.
- Japanese text uses full-width spaces as pauses instead of punctuation.

## Runtime options checked (2026-11-19)
- **ReXGlue SDK** v0.11.0 (2026-11-14, very active): macOS only through MoltenVK, with open bugs that matter here (#563 black window on macOS, #533 strip draws dropped on Metal, #539 slow translated shaders on Apple GPUs). Not flawless on a Mac today.
- **XeniOS / xenia-edge** has a native Metal backend and an arm64 build, and it runs this game today (opening dialogue confirmed). Its kernel, xam, GPU and audio layers are the strongest candidate to sit under the recompiled code. Not yet examined: how separable those layers are from its JIT.

## Runtime on XeniOS: how the recompiled code plugs in (2026-11-19, design from reading the source, nothing built yet)
XeniOS source is a submodule at `thirdparty/XeniOS` (commit 77cc1358b, the same one as the 2.3.3 release that runs the game). BSD-3. Its `AGENTS.md` asks for no drive-by pull requests; we only consume the code.

Seams found in `src/xenia`:
- **Guest code entry:** everything that runs guest code goes through `Processor::Execute` → `Function::Call` → `GuestFunction::CallImpl` (`cpu/function.h`). A backend supplies the `GuestFunction` subclass (`Backend::CreateGuestFunction`). A "recomp backend" returns functions whose `CallImpl` jumps into our recompiled C++ instead of JIT code. `Processor::DemandFunction` (`cpu/processor.cc`) must skip `frontend_->DefineFunction` for them.
- **Kernel imports:** the XEX loader creates a `GuestFunction` at each import thunk address with an `extern_handler(ppc_context, kernel_state)`. Our `__imp__Name` stubs look up the function at the thunk address and call that handler.
- **Two register structs:** XenonRecomp's `PPCContext` (named fields) and Xenia's `ppc::PPCContext` (`r[32]`, `f[32]`, plus `thread_state`, `virtual_membase`, `preempt_requested`). First version: copy registers across at each boundary (entry, import call, callback).
- **Threads are cooperative fibers** (`kernel/guest_scheduler.h`): one dispatch host thread per 360 CPU, fibers on the same CPU only switch at waits and at **JIT safepoints** that test `ppc_context->preempt_requested` and call `PreemptCurrentFiber`. **Recompiled code has no safepoints, so a spinning thread would starve the others on its CPU.** XenonRecomp must emit a safepoint check on backward branches.
- **Memory-mapped registers:** the game has D3D statically linked and writes GPU registers directly. Xenia traps those writes with a fault handler that decodes JIT-emitted instructions; with compiled C++ the store macros (`PPC_STORE_U32` etc.) should range-check the `0x7Fxxxxxx` region and call the MMIO handler instead.
- **Indirect calls:** `PPC_LOOKUP_FUNC` stores its table inside guest memory after the image; under Xenia's memory map that region is not ours, so the table moves to host memory.

## STATE AT HANDOFF (2026-11-19) — read this first
**Blocked on disk space.** The Mac's disk was full (about 300 MB free). Building XeniOS from source needs an estimated 15-20 GB (estimate, not measured). Check `df -h /System/Volumes/Data` before doing anything heavy.

Done and pushed (private repo `second-save/tengai-makyou-ziria-recomp`):
- Whole executable recompiles to C++ (XenonRecomp + `recomp/patches/xenonrecomp.patch`), compiles and links to `build/recomp/ziria`, runs natively to its first kernel call.
- Reference emulator `tools/XeniOS.app` runs the game (title, new game, opening dialogue confirmed; first battle not confirmed by the user).
- Decision taken with the user: build the runtime on XeniOS code (kernel, Metal GPU, audio) under our recompiled CPU code.

Resume here:
1. `cd thirdparty/XeniOS && git submodule update --init --depth 1 third_party/mesa` (was missing; the configure step failed on it), then `PATH=<repo>/thirdparty/.venv/bin:$PATH ./xb setup` and `./xb build --config=release`. Do NOT use `--recursive` on submodules: it pulls huge nested sample repos. `./xb slang` and `./xenia-build.py msc` already succeeded. The venv holds meson/mako/pyyaml/packaging; recreate it if missing.
2. Confirm the from-source build runs the game like the release app.
3. Write the recomp backend (design in the section "Runtime on XeniOS" above). Not started. Pieces:
   - `RecompFunction : GuestFunction` whose `CallImpl` copies registers Xenia ctx -> XenonRecomp ctx, calls the host function, copies back; backend selected in `emulator.cc` (cvar `cpu`); `Processor::DemandFunction` must skip `frontend_->DefineFunction` for it.
   - Import stubs: `handler(xenia_ctx, xenia_ctx->kernel_state)` from the `GuestFunction` at the thunk address (thunk addresses are in `docs/imports.txt` and `ppc_func_mapping.cpp`).
   - A force-included overrides header for the generated code: `PPC_SAFEPOINT` (test `xenia_ctx->preempt_requested`, then the scheduler's preempt handler, which is `static PreemptCurrentFiber` in `kernel/guest_scheduler.cc` and needs exposing), `PPC_CALL_INDIRECT_FUNC` (host-side table), `PPC_HOST_PTR` (add the `vE0000000` heap's `host_address_offset()`, 0x1000 on Macs), `PPC_LOAD_U32`/`PPC_STORE_U32` (addresses `0x7Fxxxxxx` go to `MMIOHandler::CheckLoad/CheckStore`).
   - XenonRecomp's `PPCContext` needs a pointer back to the Xenia context (for the safepoint flag and import calls).
   - Vector registers use different byte layouts in the two structs; not converted in the first version.
4. Before regenerating code always `rm -f recomp/ppc/*.cpp recomp/ppc/*.h` (stale files get globbed into the build), and run XenonRecomp under `perl -e 'alarm 120; exec @ARGV'`.

Helpers: `recomp/tools/ppcdis.py <default.exe> <hex address> [count] [--stop]` disassembles from the flat image (needs `pip install capstone` in a venv).
Permission: `~/.claude/settings.json` allows running `tools/XeniOS.app/Contents/MacOS/XeniOS`.
