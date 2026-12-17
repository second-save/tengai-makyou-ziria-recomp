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
**Address mapping (corrected 2026-11-19, amended 2026-11-21):** `default.exe` is a **flat memory image** for code: file offset = address - `0x82000000`. **Not for all data:** the tables around `0x8271xxxx` sit at address - `0x82000000` + `0x10000` (glyph code table `0x8271ABB8` is at file `0x72ABB8`). Check a data address against known content before trusting a file offset. The PE header's raw pointers (e.g. `.text` raw `0x149a00`) are leftovers from the original link and must not be used. Proof: the XEX entry point `0x824BB818` is an `mflr r12` prologue at file `0x4BB818`, and 246 of 250 sampled `.pdata` entries hit a prologue with this mapping (about 10% with the PE raw pointers).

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

## STATE 2026-11-19 (later session) — supersedes "Blocked on disk space" above
- Disk is fine (about 105 GB free). `./xb setup` succeeded after repairing four submodule checkouts the full disk had left empty (mesa, discord-rpc, disruptorplus, spirv2air: `git read-tree HEAD && git checkout-index -a` inside each).
- **New blocker: full Xcode is not installed** (only Command Line Tools). `./xb build --config=release` fails at the Metal shaders: `xcrun: unable to find utility "metal"`. Needs Xcode from the App Store, then `sudo xcode-select -s /Applications/Xcode.app` and, on recent Xcode, `xcodebuild -downloadComponent MetalToolchain`. Everything else was being built with `cmake --build build --config Release -- -k 0` (log: `build/xenios_build2.log`; result not checked).
- Backend design, revised after reading the source (nothing compiled yet):
  - **Hybrid, keep the A64 JIT backend.** It still serves kernel trampolines and import thunks. Only game functions become `RecompFunction : GuestFunction`.
  - XeniOS patch is three small edits, no header changes: a factory hook in `XexModule::CreateFunction` (`cpu/xex_module.cc`), skip `frontend_->DefineFunction` in `Processor::DemandFunction` when `machine_code()` is already non-null, and an optional `add_subdirectory` of our runtime in `app/CMakeLists.txt`. Save it as `recomp/patches/xenios.patch`.
  - **MMIO needs no macro override:** `MMIOHandler::TryDecodeLoadStore` decodes ordinary arm64 `ldr/str w`, so clang-compiled stores fault and get handled like JIT ones (unverified at run time).
  - Preempt handler is already public: `xe::cpu::backend::preempt_yield_handler(ctx)`; clear `preempt_requested` before calling it.
  - No change to XenonRecomp's `PPCContext`: the glue wraps it in a frame (`ctx`, then pointer to the preempt flag, then the Xenia context) and recovers it from `&ctx`.
  - Vector registers: Xenia `v[n].u32[i]` equals XenonRecomp `v.u32[3-i]`. CR, XER, FPSCR need not cross the boundary.
  - `XThread::Reenter` unwinds with a C++ exception on macOS, so the generated code must keep exceptions enabled.
- **Written and compiling, never run** (the app cannot link until the Metal shaders build):
  - `recomp/src/xenia_overrides.h`: force-included macros (`PPC_HOST_PTR`, `PPC_SAFEPOINT`, `PPC_CALL_INDIRECT_FUNC`).
  - `recomp/src/xenia_glue.cpp`: function factory, `RecompFunction::CallImpl`, `RecompCallXenia` (imports and any address we did not recompile), `RecompPreempt`. Env var `ZIRIA_JIT=1` turns the factory off so the same binary runs the game on the JIT for comparison.
  - `recomp/tools/gen_import_stubs.py --xenia <ppc_func_mapping.cpp>`: one stub per import plus the thunk list.
  - `recomp/xenia/CMakeLists.txt`: OBJECT libraries `ziria_ppc` and `ziria_glue`, linked into `xenia-app`.
  - `recomp/patches/xenios.patch`: apply with `git -C thirdparty/XeniOS apply ../../recomp/patches/xenios.patch` (already applied in the working tree).
- Build: `cd thirdparty/XeniOS && PATH=<repo>/thirdparty/.venv/bin:$PATH cmake build -DXENIA_RECOMP_DIR=<repo>/recomp/xenia` (done once, cached), then `cmake --build build --config Release`. All 120 generated files, the stubs and the glue compile; their only outside symbols are libc, fmt and Xenia.
- Once Xcode is in: finish the build, run `build/bin/macOS/Release/Xenia-edge.app` first with `ZIRIA_JIT=1` (step 2 of the handoff), then without. Expect first-run problems in: host stack depth on fibers, an MMIO access clang emitted as something other than a 32-bit `ldr/str`, v32-v127 not crossing the boundary, setjmp/longjmp addresses still unset in `ziria.toml`.
- The standalone runtime (`recomp/src/main.cpp`, `kernel.h`, `recomp/CMakeLists.txt`) is superseded by this and can be deleted once the XeniOS route runs.

## RECOMPILED CODE REACHES THE TITLE SCREEN (2026-11-19, evening) — read this first
- Xcode 27.2 is installed with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`). `xcode-select` still points at the Command Line Tools, so every build command needs `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer`.
- **Result: the game's own code, compiled to arm64 C++, runs inside the XeniOS build through the Sofdec/ADX logos, both logo movies and audio start, to the title screen** (`build/reference/recomp_title.png`), alive after 55 s with no crash. Not driven past the title: nobody has pressed START on this build yet, so new game, maps and battles are untested.
- The same binary with `ZIRIA_JIT=1` runs the game on XeniOS's JIT and reaches the same point (log comparison only).
- Fixed on the way:
  - `setjmp_address = 0x82691000`, `longjmp_address = 0x82690CE0` in `ziria.toml`. libjpeg's error path longjmps while loading `banner0.tga`; without these a callee-saved register came back as 0.
  - XenonRecomp: `vpkd3d128` and `vupkd3d128` type 3 (two half floats), semantics taken from XeniOS (`ppc_emit_altivec.cc`, `a64_seq_vector.cc`). In `recomp/patches/xenonrecomp.patch`.
- Still emitted as `__builtin_debugtrap()` (1 site each, not hit so far): a `blrl` and an `mtlr`.
- Loop: edit, then `build/mk.sh` (builds `xenia-app`), then `build/run_rc.sh <seconds>` (runs, kills, prints crash lines). Both scripts live in the ignored `build/` dir; recreate from this description if lost. Regenerating code is the handoff recipe (`rm -f recomp/ppc/*`, XenonRecomp under `alarm`), then `build/mk.sh` (about 3 min).
- Crash triage that worked: the glue prints `recomp: image slide 0x...` to stderr; XeniOS logs "Host-side crash ... host PC"; `atos -o <binary> -s <slide> <pc>` names the `sub_XXXXXXXX`. For traps: `lldb -b -o "settings set platform.plugin.darwin.ignored-exceptions EXC_BAD_ACCESS" -o "process handle SIGSEGV SIGBUS -p true -s false -n false" -o run -o bt`.
- Window screenshots: `build/winid <pid>` (from `build/winid.swift`) gives the window id for `screencapture -x -o -l <id>`. Plain `screencapture -x` grabs whatever is in front, which was the user's browser.
- Next: play past the title (needs a person or an input script), then the first battle, which is where Canary used to hang.

## LETTER HANG FIXED, MOVIE SKIP (2026-11-20) — read this first
- **Symptom (user, recompiled build):** new game, the letter scene: voice clips loop, the "press A" marker never shows, cannot advance. XeniOS's own JIT (`ZIRIA_JIT=1`) passes the scene, so it was our code.
- **Cause 1 (the hang): XenonRecomp emitted `switch (ctx.rN.u64)` for jump tables.** The guest indexes with the low 32 bits. The letter script (`sub_821BF400`, state at `+376`, script pointer at `0x82B837B0`, entries `{int cmd, float wait}`; cmd >= 0 = voice id, -1 next line, -2 wait, -3 page end, -4 end) does `addi r10,r3,4` on a zero-extended negative cmd, so the 64-bit value was `0x1_0000_000x` and hit `default: __builtin_unreachable()`. Now `.u32` (711 switches). In `xenonrecomp.patch`.
- **Cause 2 (black screen right after the letter): two jump tables XenonAnalyse missed** because the bounds check is not right before the table: `0x821CE828` (r25, 9 labels) and `0x821F3878` (r10, 58 labels). Appended by hand at the end of `recomp/config/ziria_switch_tables.toml`; **re-append if that file is ever regenerated by XenonAnalyse.** Before that the `bctr` went through `RecompCallXenia` to a mid-function address, which Xenia JIT-compiled as a function.
- New diagnostic: the glue prints `recomp: XXXXXXXX runs on the JIT (called from ...)` when recompiled code calls a code address that is neither a recompiled function nor an import. Any such line means a missed function or jump table. None up to the first free-roam room.
- **mftb**: was the host counter (24 MHz on Apple Silicon), now `PPC_QUERY_TIMEBASE()` -> `xe::Clock::QueryGuestTickCount()` (the 50 MHz clock Xenia reports). 4 sites. Correct, but it was not the letter bug.
- **Movie skip:** `sub_821687F8(index, skip_mask, pad_source, name)` is the movie player; story movies pass mask 0 (unskippable), logos pass 0x1010 (A|START). The glue overrides it and passes START when the mask is 0. Recompiled build only (not under `ZIRIA_JIT=1`).
- Verified: auto-press run reaches the hero standing free in the first room, same as the JIT run (screenshots compared). Not verified: audio by ear, anything later, real controller play.
- **Tools added**
  - `ZIRIA_AUTOPRESS=1` (in `xenios.patch`, `xam_input.cc`): taps A, START every 8th tap. Gets from boot to the first room in about 200 s with the movie skip.
  - `build/auto.sh <tag> <seconds> <shot every N s> [xenia args]`: auto-press run, window shots and a contact sheet in `build/auto_<tag>/sheet.jpg`, output in `x.out`. Prefix `ZIRIA_JIT=1` for the reference (needs about 500 s, no movie skip).
  - `recomp/tools/fnasm.sh <ADDR>`: PPC listing of one recompiled function.
  - Guest profiler for free: `sample <pid> 5` shows `sub_XXXXXXXX` frames of the running fibers. `lldb` from the Command Line Tools crashes on this binary now; did not retry with Xcode's.
  - `-DZIRIA_BISECT=ON` (cmake, in the XeniOS build dir) + `ZIRIA_JIT_RANGE=lo:hi` + `build/bisect.py lo hi chunks [timeout]`: runs an address range on the JIT. **It did not find this bug** (mixed mode crashes for some ranges, and the bug needed no single range), so do not trust a "no chunk passes" result. Left in because it is small; delete if it stays unused.
  - What did work: trace file reads (voice clip offsets differ) -> find the caller by hooking functions in the glue with a strong `PPC_FUNC(sub_X)` that logs and calls `__imp__sub_X`, walking the guest back chain (`sp = [sp]`, saved LR at `[sp-8]`) -> read the function with `fnasm.sh` next to its generated C++.
- Side effects on this Mac: `defaults write com.xenia.edge ApplePersistenceIgnoreState -bool YES` (stops the "reopen windows?" dialog after a kill). Running several instances at once can crash XeniOS's Metal shader threads at startup (their race, shared shader cache).
- Next: play on from the first room to the first battle (see the section below).

## FIRST ROOM "FREEZE" WAS THE INPUT AID (2026-11-20, resolved)
- Automated runs showed the first room pixel-identical for minutes. The user then played by hand (keyboard): the hero walks down the stairs and out of the house, and the in-game menu works. So the freeze only happens under `ZIRIA_AUTOPRESS`, and its stick/d-pad walking never moved the hero, even on the JIT. Don't trust the aid past the first room.
- Facts learned on the way, still true: `sub_82527FC0` is a nanosecond timer (`1e9` at `0x82064180`, 20 ns/tick at `0x82EBBDEC`); `sub_824B91D0` is the game's QueryPerformanceCounter; the main loop runs at 60 fps and `0x8253B08C` is its vsync wait.
- Fixed on the way: `blrl` was a `__builtin_debugtrap()`, now an indirect call (`xenonrecomp.patch`). No trap sites are left in the generated code.
- Keyboard (XeniOS binds physical key positions): A = the key right of L, B = the one after it; WASD = stick/d-pad, arrows = camera, X = START, Z = BACK, L = X button, P = Y button. Rebind with `keybind_*` in the global `~/.local/share/Xenia/xenia-edge.config.toml` (the per-game file loads after the keyboard driver has read its bindings). The wx front end maps keys by the character they type (`TranslateKeyCode` in `window_wx.cc`), so on a Canadian French layout the B key (`è`) is dropped; `keybind_b = "0xDE M"` adds M (2026-11-20, backup `xenia-edge.config.toml.bak`).

## BOOT CRASH IN XENIOS'S SHADER THREADS (2026-11-20) — XeniOS bug, worked around
- **Symptom:** about 1 boot in 5 dies within 2 s, right after "Loaded 112 pipeline descriptions, 59 shader translations needed", in a `Metal Shaders N` thread: `operator new` inside `SpirvShader::PublishBindings` <- `MetalCommandProcessor::TranslateAndCompileHostShader` <- `AsyncCompileThread`. That is the heap already being corrupt. The game's main thread has not run yet.
- **Not ours:** `ZIRIA_JIT=1` boots crash too (4/20; recompiled 3/30). Guard malloc (`DYLD_INSERT_LIBRARIES=/usr/lib/libgmalloc.dylib`) hides it (0/4), consistent with a thread race. Looked at and cleared: the library cache lookup (locked), `PublishBindings` (guarded), `ucode_disasm_buffer_` (draw thread only). Next suspect if anyone digs: `TranslateShadersForStorage` creating translations on the shader objects while the compile threads are already working on other modifications of the same shader.
- **Workaround:** `~/.local/share/Xenia/config/485507D2.config.toml` (per-game, outside the repo) sets `[GPU] async_shader_compilation = false`: 0/35 boot crashes, and the game still runs to the first room. The cost is a stutter the first time each shader is seen. Delete that file to undo.
- **Lesson:** XeniOS saves command-line overrides into `~/.local/share/Xenia/xenia-edge.config.toml`. Test runs with `--volume=0` muted the user's config (restored to 100, the default). `build/auto.sh` no longer passes it. Never pass a cvar on the command line that you don't want saved.

## EVENT SKIP: WHAT WE KNOW (2026-11-20, not built yet)
- User wants START (+ confirm) to skip in-engine conversations for playtesting. Boot to first room is ~195 s with auto-press, nearly all of it events.
- **Event interpreter:** `sub_821AC608` (77 KB, one big opcode switch), called per frame from `sub_82184CE8` <- frame loop `sub_82155B00` <- main loop `sub_82159488` (its 18-way switch on r20 is the game mode). Script context pointer at `0x82B6CFD4`; context `+4` = event id, `+28` = script program counter.
- **Built-in skip:** at the top of the interpreter: if the mask at `0x82B6CA50` is non-zero, the event id at `0x82B6BEAC` matches context `+4`, and a button in the mask was just pressed (pad struct pointer at `0x826DD908`, `+4` = buttons), the program counter becomes the address at `0x82B6CFCC` and the registration is cleared. A script command registers it (sub-command 0: mask, event id, target; 10: clear). **The opening never registers it**, so a skip has to supply its own target, and jumping past a script would also skip the flags, items (the letter) and map changes it sets. Unsafe without understanding the opcodes.
- **Debug ini:** the disc has `ziria.ini`, the developers' startup script (`[EVENT] = false`, `[MAP]`, `[PLYPOS]`, `[MOVIE_SKIP]`, `[RAPID]`...). The retail build never opens it and its parser is stripped; the flags it set may still exist as globals.
- **Fast-forward experiments (none good enough, all removed):** times are boot to first room with auto-press.

  | Change | Time |
  | --- | --- |
  | baseline | 196 s |
  | rapid A | 181 s |
  | no vblank cap | 170 s |
  | storage timing off | 197 s |
  | `time_scalar = 4` | 143 s |
  | `time_scalar = 4` + rapid A | 138 s |
  | `time_scalar = 8` | 201 s |
  | draw 1 frame in 8 | no gain, plus scenes stall |

  At 4× the voiced letter speeds up about 4×, but ordinary dialogue stays at roughly one line per 5 s. The pad is polled about 75 times a second whatever the clock. What limits dialogue at 4× is not found.
- Faking voice status (`adxt_GetStat`, `sub_82647968`, status byte at handle `+1`: 3 playing, 4 decode end, 5 play end) for the voice sequencer `sub_8216E850` makes lines advance, then the opening hangs on an empty text box. The text follows the clip's playback time (`sub_82647eb0`). Doing it from boot hangs the logos.
- **Practical answer for now:** save at an inn once past the intro and load that save for testing. (The last menu entry, 中断, goes back to the title screen; it does not save.)

## DEBUG INI `[EVENT] = false`: TRIED, DROPPED (2026-11-20)
- Re-implemented in the glue (hook on the event updater `sub_82184CE8`, clearing the main event script pc at context `0x82B6CFD4` `+28`). New Game reached the field in ~25 s, but the map had no NPCs and the game hung after winning a battle: too much depends on event scripts. Code reverted (never committed); the disc's `ziria.ini` is back as shipped (`;[EVENT] = false`).
- The retail build has no parser for `ziria.ini` at all; any key would have to be re-implemented by hand.
- **Decision:** test the old way. Movies are skippable; play the intro once, save at an inn, load that save. The user has saves at the inn of the second town (2026-11-20).

## DIALOGUE TEXT: WHERE IT IS, HOW IT GOES BACK IN (2026-11-21)
- **Map archives:** `Data_2/NNN.zmp` (129 files), indexed by `Data_2/map.hed` (little-endian): u32 `0x10`, u32 group count (130), groups of `0x34` bytes (u32 0, u32 ?, u32 zmp number, u32 entry count, name), then 1064 entries of `0x128` bytes. Groups own consecutive entries; 4 trailing entries (a repeat of `000`) belong to none. Each entry ends with 4 offsets (`+0x100`) and 4 sizes (`+0x110`): `a.cns`, `b.cns`, `.cla`, `.asm`, aligned to `0x800`; absent = offset and size 0. Season variants of a map each carry their own copy of the same `.asm`. `500.zmp` = battle maps, `555` = "script maps", `999` = test maps, `123`–`126` are bare scripts. The game copies what it loads into the `cache:` partition under names like `map021_000.asm`.
- **`tools/zmp.py extract GAME build/asm`** writes the 1060 scripts (`NNN_OFFSET.asm`); every script the game cached matched byte for byte.
- **Script format (`.asm`):** u32 code start, u32 trigger-table offset, header; then little-endian instructions `u32 op, u32 length, args`. Jumps and data references are **absolute file offsets** (`003`, `202`/`203`, last arg of `302`, `608`, `109`...), and data blocks (trigger records, float tables) sit between code, so a linear walk fails in 97 files. Resizing text in the files would mean relocating all of that: not done.
- **Text:** op `0x108` (len 8) is followed by the message inline; op `0x109` (len 12) gives a message's address; the header area before the code holds more: speaker names (宿屋, 店員...) and some whole messages (the innkeeper's greeting), reached some other way. So extraction scans every 4-aligned offset for a message with Japanese in it (rules in `messages()`; real text has no single-byte characters but a rare space, and kanji-only text is a header name or has ≥2 kanji and codes). A few dozen junk rows from float data may remain. A message is Shift-JIS (plus ASCII `0x20`–`0x7e` and half-width kana single bytes) with 2-byte control codes `[class<0x80][sub]` + fixed argument bytes, ended by `00 00`, then zero padding to 4. Codes: `01 00` newline, `01 01` wait, `01 02` end of page; `02 xx` variables (names, numbers; `02 35`/`02 36` take a u16 item id); `03 nn` colour on, `03 ff` off; `05 01` NPC talk motion (2×u16), `05 03/04/05/10` (2×u16); `06 00`/`06 30` (u16); `07 xx` timing (`07 0b`, `07 10` u16, `07 0c` 2×u16); `08 xx` voice/face (`08 66`/`08 65` 4×u16, `08 63`/`08 64` 3×u16, `08 60`/`08 50`/`08 48`/`08 70` u16). Table in `tools/script_text.py`. 15,853 messages, 7,494 distinct (names included); render/encode roundtrips all of them (`tools/test_script_text.py`).
- **Interpreter:** `sub_821AC608` switches on `op & 0xff00`, then `op & 0xff`. Case `0x108`: text = script base (`*(r28-13004)`) + pc (`ctx+28`); `sub_822BFF88(text, ...)` expands it into a 5120-byte buffer (names, numbers), the window takes that buffer (`sub_822C4D88`), and the pc skips the original text separately (`sub_821A8CF0`).
- **Translation goes in at run time, not in the files:** the glue hooks `sub_822BFF88` (35 call sites, so other text paths too). It measures the incoming message with the same rules, takes FNV-1a 64 of its bytes, and if `game:\ziria_en.bin` has that key, hands the expander the translation instead (copied into guest memory at first use). Scripts stay untouched, so no lengths or addresses move; the season copies share one translation. `ZIRIA_TEXT_LOG=1` prints every message key and whether it was translated.
- Build a table: `tools/script_text.py extract build/asm build/script_ja.tsv` (key, count, first place, text), then `tools/script_text.py build IN.tsv "<game>/ziria_en.bin"` (rows `key<TAB>text`, English as plain ASCII in the text form above). `tools/script_text.py check IN.tsv` flags lines wider than the box and pages over 3 lines (exit 1).
- **Checked in game (2026-11-21):** table of all 7,494 messages, each mapped to its own Japanese except the innkeeper of Tsuchiura (`map021_101`, keys in `text/test_en.tsv`). His name plate and both pages showed in English, the はい/いいえ prompt came up on cue, the "no" reply (identity-mapped) played, and the game went back to the field. The game folder still holds that test `ziria_en.bin`; delete it for stock text.
- **Not through this hook:** the save/load menu and the はい/いいえ choice box. Menus, items and battle text are other paths, still to find.
- **Driving the game for tests:** `tools/drive.sh start|cmd|shot|stop` runs XeniOS with `--input_script` and backs up/restores the user's config around it. `SCREENSHOT` commands save the guest frame into the app's `screenshots/` folder; `screencapture -l` of the window came back white in this session. With saves present the title cursor sits on 続きから; the route to the innkeeper from boot is about `WAIT 25000, START, START, A (continue), A (slot 02), A (はい), WAIT 12000, LS 0 100 700, A`, but check each menu with a screenshot (see below).
- **Lag on 2026-11-20/21 was the machine:** 1,806 orphaned `PPSSPPHeadless` processes from another project's play harness (14.5 GB, swap full). Killed with the user's OK. Check `ps` before blaming the port for slowness.

## DIALOGUE FONT: PROPORTIONAL ENGLISH (2026-11-21, working)
- **Why plain ASCII was blank:** the expander `sub_822BFF88` skips bytes `0x20`–`0x7e` (does not copy them). The layout could draw them (it maps ASCII to full-width through the game's table at `0x8271E0A0`), but never sees them.
- **So English is stored as the font's full-width glyphs** (`fullwidth()` in `tools/script_text.py`, applied by `build`): the game's ASCII table, plus curly quotes chosen by position (“ ” ‘ ’, so apostrophes come out right) and a short hyphen ‐. ＂ and ＇ are not in the font (they draw as ★).
- **Layout:** `sub_822C1FA0(window, col, row, text, ...)` lays text into a grid of 52-byte records (window `+272` cell px = 36, `+276` cols, `+280` rows, `+284` records; record `+0`/`+4` x/y in cells (floats), `+16`/`+20` atlas u/v, `+40` texture, `+48` type: 2 = pixel position). The dialogue box is 22×4 (rows 0–2 text, row 3 the name plate in pixels) and calls the layout once a character as the text types out; the call that crosses a newline or page break places the next character at the start of the next row/page itself. `sub_822BE4A8(window, cols, rows, cell)` allocates the grid; glyph code → index is `sub_822BE040` (table of 6,769 codes at `0x8271ABB8`).
- **The fix (glue):** `sub_822BE4A8` gives the 22×4 dialogue grid 64 columns (the layout drops characters past the last column), and after each layout call the glue moves each new record's x so the glyph's ink follows a pen: ink bounds from `text/glyph_ink.tsv`, 3 px between letters, 11 px for a space; other glyphs (kana, kanji, ー, ・, 「」) keep the full 36 px cell, so leftover Japanese looks as before except narrower full-width spaces and ！？/digits. Only the glyphs `fullwidth()` can produce are spaced (`ENGLISH_GLYPHS`). The name plate is filled from the speaker name while the `05 01` code is laid out; the glue respaces row 3 from the last plain-text expansion (the name) while its records still sit a full cell apart.
- **Box limits:** 792 px a line (22 cells), 3 lines a page; about 45 English characters a line. `check` enforces both with the same widths as the runtime.
- **Glyph widths:** `tools/measure_glyphs.py LINES.txt SHOT.png...` (needs the venv's Pillow: `thirdparty/.venv/bin/python`). Make the innkeeper show lines that start with ■ followed by the glyphs to measure (write the lines as drawn glyphs: Ａ, not A); the tool finds each ■, then each 36 px cell's ink, and merges into `text/glyph_ink.tsv`. Measure glyphs before adding them to `ENGLISH_GLYPHS` (unmeasured ones are still on the grid then). After changing the TSV run `tools/script_text.py sync-ink recomp/src/xenia_glue.cpp`; `tools/test_script_text.py` fails if they differ.
- **Checked in game:** two pages of the innkeeper, 46-character lines, “quotes”, night's, best-loved, the name plate, then a Japanese reply: all as intended (`build/vwf_p1.png`, `build/vwf_p2.png`).
- **Not covered yet:** other windows (the 22×3 confirmation box, 3×2 yes/no choice, menus, battle text) still use the fixed grid, and some draw through other routines (`sub_821C5508`, `sub_822C5108`). Long speaker names may outgrow the plate graphic.
- **Driving note:** the menu route with fixed waits drifts (load times vary); step through the title with screenshots (`tools/drive.sh`).

## TRANSLATION: SCRIPT DONE (2026-11-21)
- All 7,494 event-script messages translated (text/en.tsv), 84 batches by translator agents, 23 review groups, a fix pass and a polish pass. Process and rules: docs/translator-brief.md, glossary.md, docs/style-reference.md, docs/status.md.
- Build: `python3 -X utf8 tools/script_text.py build text/en.tsv "<game>/ziria_en.bin"`; gate: `python3 -X utf8 tools/batches.py check` (0 problems).
- Still Japanese: menus, item names (also inside dialogue via {0235xxxx}), battle text, yes/no boxes, save screens. See docs/status.md "Open".


## MENU AND SYSTEM TEXT: IN THE EXECUTABLE (2026-11-21)
- **Where:** menus, help lines, confirm boxes, item/skill/place names and descriptions, battle and field messages are strings in `default.exe` (.rdata `0x82000400`–, .data `0x826c0000`–; the file is the flat image, guest address = `0x82000000` + file offset). Same format as the script messages, often ended by a single 00. Tables in .data point at them (item record: name, reading, description; skill record: name, reading). `tools/exe_text.py extract <game>/default.exe build/exe_ja.tsv`: 4,095 distinct strings (key, address, text); hiragana-only readings skipped; unreferenced junk (`Ｏ險`, `ろ流`) dropped, referenced by code (lis+addi) or data pointer kept.
- **Images, not text:** the field menu's command list (持物 巻物 装備 ...), 所持金/経過時間 labels, the 段/体/技 badges, the 再開 banner, the name plate with furigana. Graphics work, not done.
- **Codes:** `04 xx` = button icon (one cell). `02 00/01/02/21/22/23` take a 2-byte argument (variable index or id), like `02 35/36`; `{0200}{n}` in the script was one code, not a variable and a newline (fixed in text/en.tsv, commit 95df55b).
- **Runtime:** the same table (`ziria_en.bin`) is looked up at the layout `sub_822C1FA0` too (r6 = text), so exe strings swap in wherever they are drawn; composed strings (`{0209}番のデータから再開します`) go through the expander as before. Keys: FNV-1a 64 of the bytes + `00 00` either way.
- **Layout facts** (`sub_822C1FA0(w, col, row, text, ?, ?, flags)`): returns where it stopped, or 0 when the whole text was laid; flags & 1 = typing (dialogue): a newline goes to column 0, else back to the call's start column. Glyphs past the last column wrap into the next row's records (don't rely on it: translations must fit the grid). Records with +48 == 2 hold pixel x.
- **Proportional spacing everywhere:** any call whose text has a full-width Latin letter is respaced by ink (Japanese-only text keeps the grid, menus line numbers up with it). Grids get twice their columns (`WideCols`), capped at 64 and at 600 glyphs a window (vertex buffer at window +296 is 0x13100 bytes; widening the 30x20 save list hung the game). `sub_822C1E10` creates a window whose frame is sized from its columns, so its grid is widened after creation and the frame keeps its size.
- **Debug:** `ZIRIA_DRAW_LOG=1` logs every distinct text laid out with its window grid; `tools/drawlog.py build/drive/x.out` decodes it. `tools/to_title_menu.sh` presses START until the title menu is up. `tools/callers.py sub_X` lists recompiled callers.
- **Build note:** xcode-select points at the Command Line Tools now; build XeniOS with `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer cmake --build build --config Release` (the objects were made by Xcode's clang; the CLT linker can't read their bitcode).
- **Checked in game:** title menu, loading box, save list help line with icons, "Latest" — English, proportional (`build/` screenshots not kept). Save list place names start at column 16 of a 30-column grid that can't widen: 14 glyphs at most.
- **Tried and dropped (2026-11-21): doubling every cell address in widened windows** (layout column x 2, and the helpers `sub_822BE518/6C8/820/968/A98/C48/EA10` that address cells by column). Fields got twice the cells (scroll title "Will-o'-Wisp" whole), but glyphs the helpers place (status and save digits, scroll cost) landed wrong and the title menu split a letter off. Packed fields stay a translation limit: English glyphs <= the cells up to the next field.

## WARP FOR TESTING (2026-11-21)
- Map ids: `Data_2/map.hed` entries, third u32 = sub-map (town seasons 0-3, buildings 100+). Tsuchiura = map 21 (inn 101, item shop 104...), Tsukuba field (ＬＭＡＰ筑波) = map 0, sub 0.
- The frame loop loads the map at world `0x827800b0` `+3124/+3128` via `sub_8215BF98(world, map, sub, 1)` from `0x82156490`; `+3112/+3116` current map, `+3132/+3136` previous. Script map change: the interpreter stores +3124/+3128 then calls `sub_8215A590` (season fix-up).
- `ZIRIA_WARP=map,sub[,from_map,from_sub]` swaps the first transition after the save's own map (walk out of the inn). Spawn position comes from the door trigger, not from the "came from" fields: buildings spawn outside their walls (unusable), the field map works (`0,0,21,0`; battles by random walking). `ZIRIA_MAP_LOG=1` logs loads with the world fields.
- `tools/to_battle.sh`: boots, loads slot 02, warps to the field, walks until a battle.
- **Layout variables:** `02 10`..`02 17` in laid text pull a string from slots at `0x82C50000` + (-8800, -13936, -8960, -9044, -8980, -8788, -8816, -8976); the battle tutorial's `{0210}` is the Y button. The spacing pass follows them (or counts one cell).
- **Titles drawn larger:** `sub_822BEC48(w, col, row, n, ...)` re-places a run of cells on the grid at a larger scale and centres it for the Japanese length; the hook re-spaces the English at that scale, extends the run and re-centres.
- **Name plates:** no cap; a space in a name is a blank record (+48 == 1), which made the plate spacing give up ("I t e m  D e a l" was the plate graphic hiding the rest). The plate graphic is about 310 px wide.
- **Furigana dictionary:** .data holds (word, reading) pointer pairs (土浦町, つちうらまち) the layout uses to add ruby automatically. The table redirect skips slots next to a bare hiragana reading, or translated words got Japanese ruby in English text.

## MENU GRAPHICS (2026-11-22)
- **Textures come from the texture cache:** `ZIRIA_TEX_DUMP=dir` (XeniOS patch in `texture_cache.cc`) writes each texture's guest base level as `ADDR_WxH_fFMT_tTILED_eENDIAN_pPITCH_HASH.bin`. `tools/xtex.py png|pngs` decodes (Xenos 2D tiling, 8in16/8in32 swap, DXT1/DXT5, 8888 channel order still wrong); `encode` re-encodes edited DXT5 blocks into the same layout.
- **Replacement:** `game:\ziria_tex.bin` (tools/texpack.py: XXH64 of the original guest data -> redrawn data). The texture cache calls `xe::gpu::texture_replace_hook` (set by the glue) before loading a base level; the glue copies the redrawn data over guest memory when the hash matches.
- **UI atlas** (1024x648 DXT5, font_dds.cns): help-bar words, menu tabs, section banners (持物 巻物 装備 奥義 状態 指令 設定 記録 再開), stat badges, formation names. Word boxes and English in `text/gfx/ui_atlas.tsv`; `tools/redraw.py` clears each box and draws the English (docs/fonts.md). Checked in game: item, status, save screens.
- **Name plates** (1064x600 DXT5): party and summon names with furigana, `text/gfx/ui_plates.tsv`.
- **Field menu frames** (1080x584 DXT5, `text/gfx/menu_frames.tsv`): the command list (持物...中断) and 所持金/両/経過時間 labels are baked into the frame texture. Checked in game.
- **Matching:** texture padding (pitch and height alignment) holds leftover memory that changes between runs, so `ziria_tex.bin` (ZTX2) stores a visible-block mask and the glue hashes only those blocks. `tools/build_gfx.sh` redraws and packs everything; `ZIRIA_TEX_LOG=1` logs each candidate's hash.
- **Battle atlas** (2048x1024 DXT5, loaded in battle): command ring letters, centre words, formation names (vertical), round numerals, Auto/Cancel/Miss, status badges, results header and level-up seals, True/Apex tier marks. `text/gfx/battle_atlas.tsv`; checked in game (ring "Bt/Rn/Fm/Or/Co", "Battle", "Formless", "Auto", St/Sk badges).
- Rebuild the pack: redraw each table onto its dump (`tools/redraw.py`), `tools/xtex.py encode`, then `tools/texpack.py "<game>/ziria_tex.bin" ORIG=NEW ...` (UI 1d039000, plates 1d1f1000, battle 1c2cc000 dumps in build/tex*/).
- **Windows sized by their text:** `sub_822BF430(text, &cols, &rows)` measures a message in characters and windows are created from it (the loading box after Continue). The glue measures the English by pixel width instead; grids widen up to 3x so the narrower box still has a cell per letter.

## LAYOUT VARIABLES 02 30..02 34, RUN RE-PLACING (2026-11-24)
- `sub_822C1FA0` expands `{0230}`..`{0234}` itself (jump table at 0x822C24AC, case = second byte): 30/31/32 read an id from 0x82C4C994 / 0x82C4DCF4 / 0x82C4DD9C (0xFFFF = none) and lay the name (+0) of that entry in tables 0x826E2D30 (44 B), 0x826DE2F0 (72 B, items), 0x826E42E8 (64 B) (sub_8217D090 / D868 / 82181130); 34 lays `[[0x82B6B6B0]]`; 33 takes its id from the layout's stack (not followed). Status/Equip equipment rows are `武器：{0231}`; the call's text is just the 2-byte code, so ZIRIA_DRAW_LOG never shows them (no full-width char).
- `sub_822BE6C8(w, col, row, f1 x, f2 y, f3 step, r8 count)` turns a run of cells into pixel positions one step apart (f* = the float at 0x8204760C means unset; step then = cell +32). The glue hook extends the run over English cells and restores the ink spacing.
- **input_script gotcha:** `LS x y ms` does not block: the next command starts a frame later and replaces it. Follow each LS with `WAIT ms`. Earlier routes that "ignored" moves were this. The stick is camera-relative and the town camera turns near walls; 1 s of running crosses a third of Tsuchiura. Item shop is not 21,104 for sure; storehouse is 21,106 (道 door, west of the inn); weapons shop (武) is west of it.

## NUMBER CODES 02 03 / 02 04, SAVE CONFIRM, LARGER MENU LABELS (2026-11-24)
- `{0203 ff 00}` / `{0204 ff 00}` lay a number the layout formats itself (`sub_822BEF28`, sprintf: ff & 0x10 "%0Nd", & 0x20 "%Nd", else "%d"; N = ff & 15) from 0x82C4DCC8 / 0x82C4DCF8; `{0209}` after it only resets the draw state. They take a 2-byte argument (now in tools/script_text.py ARG_BYTES and the glue's ArgBytes). Before, the extractor stopped at them: the load confirm ("{0203 1200}{0209}番のデータから再開します"), save overwrite, "段" level and 15 more strings (money/withdraw panels, stat lines, coin counts) were never extracted. Re-extracted build/exe_ja.tsv (4113 strings), all translated. The glue's spacing follows these numbers.
- tools/redraw.py: long words are squeezed to 65% width before the font shrinks; badges fit "HP" in the inner 70% of the disc; field menu command list capped at 31 px (all the same size; "Settings" 26).

## COMPASS AND SHOP UI TEXTURES (2026-11-24)
- Format 6 (8888) is stored B G R A after the 8in32 swap (xtex.py had A R G B: the compass decoded blue). xtex.py encodes format 6 now (round-trip byte-identical).
- Compass: 180x152 8888 (`compass.tga` in font_dds.cns), `text/gfx/compass.tsv`, kind `tileN` in redraw.py (tile repainted from its border, letter in the glyph colour with the gold outline, turned N degrees like the kanji). Checked in game.
- Shop UI: one 1288x512 DXT5 texture, loaded in shops: header bar, labels (所持金 両 持物 巻物 宿泊 記録 やめる 買う 売る 所持コイン 改造 お金) and the brush title of every shop type (道具 雑貨 南蛮 武具 宿 茶 預り所 鍛冶 細工 呉服 交換所 闘鬼会 足下商店). `text/gfx/shop_ui.tsv`. Packed; not yet seen in game.
- font_dds.cns holds its textures compressed (12-texel runs of the compass found, rows never whole): dumping in game is the way to get them.
- Reaching a shop: the sundries counter opened once while walking the west street by the 武 shop (map stays 21,0); not reproduced. Both save slots load in the inn.
- Shop UI checked in game 2026-11-24 (Arms, Items headers; Buy/Sell; Money/ryo).

## SHOP LISTS, SCROLL "(Battle)" (2026-11-24)
- Getting to the shops from the save (Tsuchiura inn, 21,101): walk out of the inn (down the tatami path, then down-left), go east ~2.5 s: the 道具-signed building (two 道 doors) is the item shop **21,104**; the 武具 curtain door beside it, on the street side, is the arms shop **21,103** (the 武 curtain on the other face is a dead door). The camera swings on long moves: move in <=1 s pulses with a screenshot after each. After leaving a shop the camera flips, so "down" walks straight back in. Storehouse (預所 sign, across from the sundries stall) not re-reached.
- Shop list rows (sub_8225F380): the name is `{0233}` (0x82087584) at col 1, `sub_822BE968` offsets 8 cells by +8 px, the price `{02032700}{0209}両` at col 10, then the game packs the price's 8 cells one at a time (BE968 r8=1, x -12 px a cell).
- `{0233}`: entry id/kind = two u16 at **0x82C4C9A4** (kind 0: table 0x826E2D30 x44, else 0x826DE2F0 x72, as sub_8217D090 / D868). Followed by the glue's VarText now (the names were grid-spaced).
- `sub_822BE968(w, col, row, f1, f2, n)`: x/y offset (+8/+12) of n cells (0x8204760C = leave). Glue: extends n over an English run (scroll title "(Battl e)": 6 cells for （戦闘時）); a single-cell call inside English keeps x (the price packing).
- A field laid where the previous English call on the row still runs (name longer than its 9 cells) starts after that run, drawn at its own column; a field after English on the same row is spaced even without Latin letters (prices).
- List price is `{02032100}{0209}` (no "ryo": 18 cells a row, waiver in text/waivers.tsv); batches.py allows a number code's width nibble to change.
- Arts screen (Y > Arts): the art name ("Flame Toad", col 18 of a 64x5 grid) showed as "Toad" over "Flame" far right. See below.
- ZIRIA_CELL_LOG=1: a row's glyph records (those with a glyph, whole row) after each layout / BE968 call.

## ARTS LIST, STOREHOUSE HEADER (2026-11-24)
- Arts list (sub_821A16E0 loop, 821A1734): names at col (i%3)*7+4, row i/3, then `sub_822BE820(w, col, row, f1 dx, f2 dy, f3, n=6, r10 colour)`: each cell to pixels (sub_822BE648) plus the offset, in the colour (grey = not usable here). 6 cells = the Japanese; "Toad" stayed on the grid. Glue: BE820 and BE968 share `SpacedRun` (n widened over the spaced English run; a call at a field the layout hook moved goes to where it moved, `moved_to`).
- Storehouse header (window 64x1, sub_82255xxx): "預けている{0210}" at col 10, then BE820 n=10. `{0210}`..`{0217}` slots are at **0x82C50000** + offset (every `stw rX,-8800(rY)` uses lis -32059); the glue read 0x82C40000 + offset, so no `{021x}` was ever followed (the tutorial Y icon was counted one cell anyway). Fixed: "Stored Items 1／24", checked; tutorial Y line still fine.
- Reaching a building without walking: `ZIRIA_WARP=21,106 ZIRIA_WARP_AT=3` swaps the third load (leave the inn, walk back in at its door) for the building; the game then puts you outside that building's door in town, one step from going in. Route that worked: after the inn exit, `LS 0 100 2500`, `LS 0 -100 200`, `LS -100 0 150`, `LS 0 100 1500`, `LS 0 -100 200`, `LS 100 0 90`, `LS 0 100 1500` (each with a WAIT), then `LS 0 100 1200` in. Storehouse: talk, A x3, Yes, Jiraiya.

## ITEM / SCROLL USERS (2026-11-24)
- The lone "J" in description boxes = who can use the item or scroll: `sub_8219AED0(flags)` strcats each party member's mark (自 0x82070540, 綱 0x8207053C, 大 0x82070538 = Jiraiya, Tsunade, Orochimaru) into a 7-byte buffer at 0x82B6B6B4; callers lay it at col 19 (Items), col 13 (Scrolls, "（戦闘時）" follows at col 17, laid twice) and col 22 (shop/storehouse).
- Glue: the hook builds "Jiraiya, Tsunade" (and initials "J／T") in its own guest buffer; the layout hook draws it right-aligned where the 3-cell Japanese field ended, falls back to initials when it would run into the text before it, and puts its cells where they can't collide (on the scroll row past "(Battle)"'s). Checked in game: Items, Scrolls, storehouse (one user; three users faked: full on Items, "J／J／J" on Scrolls).

## LETTERS (VERTICAL TEXT), 2026-11-25
- Letters (Items > "Orochimaru #1" etc., `sub_821C1778`): the text pointer comes from a table at 0x826F6374 (11 entries), goes through the expander into the `{0210}` slot, then one layout call (window 40x41, colour 0xff1d364a) lays it **vertically**: line r -> record x = 39 - r, character c -> y = c. After the layout the routine zeroes every record's alpha (+36) and a per-frame routine fades them in (not via the hooked cell helpers).
- **Blank letter in English** was the glue: any call with English went through the proportional respacing, which rewrites x along the line, so every line left the page. The layout hook now returns before respacing when the call's first cell has a glyph but x != its column (vertical). Untranslated letters were never affected. The table slot redirect is not the cause (excluding the letter table from it changed nothing).
- **Laid horizontally (2026-11-25, checked in game on Orochimaru #1, both pages, close):** the glue keeps each character in its grid cell (the fade works by grid row) and sets x = (108 px + pen - page origin) / 72, y = line on its page x 1.15 (squeezed to 15 units if a page has more lines). Screen x = record x * 72 + window +4.
- **The letter script** (`sub_821BF400`, pointer at 0x82B837B0, 8-byte entries value/float) drives the reveal: a voice id (>= 0) or -1 fades in the next grid line, -2 skips a line (the Japanese blank lines: never shown) and pauses, -3 waits for A, scrolls the page out and sets window +4 to the float (the next page's origin), -4 waits for A and closes. The glue reads it at layout time for each line's page; no -4 found -> left vertical.
- **So English letters must follow the Japanese line breaks:** same number of lines, blank exactly where the Japanese is blank (else a line lands on a skipped slot and vanishes), <= 40 characters (the grid's columns). `tools/script_text.py check` enforces it for the 11 letters (LETTERS) instead of the dialogue-box rules; all 11 re-broken to match. It also keeps each voiced line with its clip.

## AREA AND TOWN MAPS (X in the field), 2026-11-25
- The map images are `maptex_NNN.igb` in data0.afs (103 files; NNN = the map number, 097_0..2 = Mount Tsukuba's three areas): new-format IGB, one 1280x720 DXT1 image in the last 460800 bytes, linear, endpoints BGR565. The game loads it as format 18 (tiled, 8in16, pitch 40) after swapping red/blue in both endpoints and, where that flips their order (DXT1's mode), swapping them back and remapping the indices. `tools/maptex.py guest()` reproduces the loaded texture exactly (0 of 57600 blocks differ from an in-game dump of Tsuchiura), so no map has to be visited to get its hash. Stored upside down.
- Labels are baked in: the vertical name plate at the right (x ~1078-1140; the province maps 000-008 have a small orange tag at y 100-216) and labels inside the map (castles, 村長の家, 神獣神社, 社, shops). The shop icons (武 道 預 雑), the church mark and the player marker are separate sprites: not redrawn.
- `text/gfx/maps.tsv`: 103 plates (`mapplate`, English turned to read top to bottom) and 63 labels (`maplabel`, across, up to twice the kanji's width, black with a light halo). Boxes were found from the black ink near hand-placed centres; the table is the record. `redraw.py` paints the ink out from the pixels around it (with grain, for the speckled plates) since the maps are opaque.
- `tools/build_gfx.sh` extracts the maps (`maptex.py extract`), redraws and encodes them (`maptex.py build`; `xtex.py encode` does DXT1 now) and packs them with the rest: 109 textures, 56 MB. texpack stores identical masks once and the glue hashes a texture once per mask (all maps share one), not once per entry.
- Checked in game: Tsuchiura, then Mito, Matsumoto, Hiraizumi, Edo Church Ward, Saruta Shrine (build/map_tour.sh N...: warp on leaving the inn, X, screenshot). Menu textures still replaced. The rest checked as images.

## NAME PLATE, KEY ITEM NAMES (2026-11-25)
- **Plate spacing used the wrong name:** it took the expander's last plain-text output, which never sees Ziria's name (voiced lines name the speaker by character id, `{0505 0b00..}`). Every plate is laid by one layout call (from 0x821A9364, dialogue window, row 3) with the name as its text: the glue takes the name from that call. "???" kept collapsing into one "?": narrow glyphs stay evenly spaced, so the "freshly laid" test passed every frame; the glue now remembers the positions it wrote. Checked in game: Ziria, ???, Miyo plates in the opening.
- **"Ziria received “”!":** the expander resolves `{0235 id}` (key items, table 0x826E8208, 68 B, via sub_82181C78) only when sub_821A85D8(p) says p is event-script text (inside the loaded script, or the expander's output buffer). Translations live in ziria_en.bin, so the name was skipped. The expander hook asks sub_821A85D8 about the Japanese original and, if yes, a sub_821A85D8 hook answers 1 inside the translation's range while it is expanded. Checked: "Ziria received “Orochimaru #1”!", "Ziria read “Orochimaru #1”."
- Settings screens (Music/Controls/Gameplay, button types, Field/Battle) checked: no leftovers.
- The opening's "筑波山" title card is in the anime movie (not a texture): left as is.

## MOVIE SUBTITLES (2026-11-25)
- **Movies:** `Data_3/*.sfd`, CRI Sofdec (MPEG-1 PS): MPEG-1 video + one AIX audio stream (id 0xC1) of three ADX layers = 5.1: layer 0 front L/R, layer 1 surround, layer 2 center/LFE. Dialogue is mostly on the center, but some narration (movie_004) is only on the fronts. `tools/sfd_audio.py MOVIE.sfd PREFIX` writes `PREFIX0..2.adx` (ffmpeg decodes ADX, not AIX or the .sfd audio).
- **Movie table:** 0x826CECD4, 21 entries of 28 bytes: +4 file base name (`movie_001`...`movie_019`, `RED_CI`, `HuCI`, `movie_OP`, `movie_ED`), +8 symbol, +12 Japanese title (プロローグ, 燃える筑波山・大門教襲撃...). `sub_821687F8(index, mask, ...)` plays entry `index` and returns when the movie ends or is skipped.
- **Transcripts:** whisper.cpp large-v3 (`~/whisper.cpp/models/ggml-large-v3.bin`), `-l ja -nfa -dtw large.v3 -mc 0 -ojf`, on layers 0 and 2 (16 kHz mono). DTW token times give cue starts to about 0.1 s. Without `-mc 0` it loops; music-only stretches give invented lines ("ご視聴ありがとうございました"), dropped by hand. Names fixed from the glossary (妥協の功労 = 茶枳尼の香炉, 機動戦士 = 鬼動戦士, シラカワの席 = 白河の関).
- **Text:** `text/movies.tsv` (movie, start, end, Japanese, English); `tools/movie_subs.py text/movies.tsv "<game>/ziria_subs.tsv"` checks (2 lines of 52) and holds each cue long enough to read. A leading `^` puts a cue at the top (the 筑波山 title card in movie_002). 195 cues in 14 movies; movie_010/014/017/OP have no clear speech.
- **Runtime:** the glue's `sub_821687F8` override looks the cues up by name and runs a host thread timed from the call; `ImGuiDrawer::SetSubtitle` (XeniOS patch) draws centered outlined Inter text at 4.8% of the window height, attaching the drawer to the presenter only while a line shows. Skipping with START ends the thread and clears the line. `ZIRIA_MOVIE=N` plays movie N in place of the first boot logo (QA).
- **Checked in game:** movie_002: the "Mount Tsukuba" caption appears with the title card and the Sage's first line with the cut to the cherry trees (sync within a frame or two at 10 fps capture). Other movies not yet watched in game.

## LINUX x86-64 BUILD (for Batocera), 2026-11-26
- `recomp/linux/build.sh` builds in Docker (amd64 under emulation; `recomp/linux/Dockerfile` = XeniOS's Linux CI toolchain: Ubuntu 22.04, clang 21, g++-14 libstdc++) into `build/linux`, and packs `build/linux/Ziria-linux-x86_64.tar.gz` (binary + libraries via linuxdeploy, rpath set; launcher `recomp/linux/ziria.sh`). Full build about 20 min; only the 120 game files when the overrides change.
- Needs glibc 2.35+, libgcc_s, X11 (or XWayland), Vulkan loader + driver from the host. libstdc++ is linked statically. **Not libgcc:** `-static-libgcc` aborts at the first thread exit (pthread_exit's forced unwind mixes two unwinders).
- **x86-only fix:** clang folds guest loads into ALU ops (`orl 0x7fc83c00(%rbx),%edi`, even through volatile), and Xenia's x86 MMIO handler decodes only mov/movbe, so GPU register reads crashed. `xenia_overrides.h` routes 32-bit loads/stores through an inline-asm `mov` on x86_64.
- **Early precompile off** (`--enable_early_precompilation=false` in ziria.sh): JIT code calling a recompiled function emits `call machine_code()` rel32, out of range on x86 (xbyak "offset is too big"); the same call would use the wrong ABI anyway (see the mixed-mode note above).
- Smoke test (Xvfb + llvmpipe, emulated): boots, 9 guest threads, no crash in 4 min; no frame reached at that speed. Not yet run on real x86 hardware. Xenia ignores SIGTERM: use `timeout -s KILL`.
- Crash triage on Linux: no `image slide` line; the exe is stripped by linuxdeploy, symbolize against `build/linux/bin/Linux/Release/xenia_edge` with `llvm-symbolizer-21` (offset = PC - load base from /proc/pid/maps). gdb does not work in the emulated container.
- **x86 address fix:** `PPC_HOST_PTR` added 0x1000 above 0xE0000000 on every host. That skew is only for 16K-page hosts (macOS); on 4K-page hosts (x86-64) the file mapping carries it and the pointer is flat. With the skew the game wrote GPU command/writeback memory 4 KB off and spun forever on the main thread (NtReleaseSemaphore loop, no frame). Fixed for x86_64 in `xenia_overrides.h`.
- **Audio:** XeniOS's SDL audio (`apu = "sdl"`) freezes the game on Batocera 2026 (labwc, PipeWire) at the second logo movie, even on the JIT. The Batocera launcher copy runs with `--apu=nop` for now. Not fixed.
- On Batocera, start the launcher with `bash` (the Ports script does): the script lost its exec bit there.
- **Batocera battle hang (2026-11-26):** after an enemy's death animation (and once outside the house) the game stops advancing but keeps presenting. Thread samples (`kill -USR1 <pid>`, sampler in the glue, Linux only): the game's main thread spins in D3D's GPU-alive check `sub_822DEFF8` (ring read pointer unchanged for 2000 ms); XeniOS's command processor sits in `ExecutePacketType3_WAIT_REG_MEM` → `WaitForGuestCallback`, waiting for a guest memory word nobody writes; the presenter waits in `VulkanGPUCompletionTimeline::AwaitSubmission`. The kernel reports no GPU hang. The JIT run froze in the same function, so it's XeniOS's Vulkan path (the Mac uses Metal), not the recompiled code. Not fixed.

Battle hang, 2nd sample (2026-11-27): no WAIT_REG_MEM stall logged. The CP thread
(IssueDraw) and presenter are both in vkWaitForFences (UINT64_MAX): a GPU
submission never completes, and the kernel reports no GPU hang. Suspect:
the submission waits on the semaphore from vkQueueBindSparse (sparse shared
memory) on Mesa 26.2 ANV, Intel CML GT2, which is never signalled. Testing
--vulkan_sparse_shared_memory=false in the Batocera launcher.
Result: --vulkan_sparse_shared_memory=false did not help (still hangs). Not sparse binding.

Optimized x86 build (2026-11-27): ppc code at -O2 and everything at -march=x86-64-v3.
No visible speedup on Batocera. Thread samples show both the game and the command
processor waiting on the GPU, so the Intel UHD (CML GT2) iGPU is the bottleneck,
not the recompiled code. Reverted in the repo (it only narrowed CPU support).
The battle hang still happens (1-enemy battle, right after the enemy dies).

## PLAYTEST FIXES FROM THE USER'S XENIOS SCREENSHOTS (2026-11-30)
The user's 16 shots (XeniOS screenshots folder, 2026-11-30 05:50-07:55) from the second village. Saves backed up to saves/user_2026-11-30/ (gitignored) and restored after testing.
- **Stale layout state (save list "1 0", "23: 5 5" over the place name, "Kashima Shrin", shop "Plain Swo"/"Leather H m", battle "Herb D"):** windows are reused (82c4ddc8 holds the title menu, the money panel and the place-name banner), and spaced_x / field_end / moved_to / pen_end / segments are keyed by record address, never cleared. After a long session another screen's field ends moved fields. The glue now forgets a window's entries whenever its grid is (re)allocated (`ForgetWindow`, sub_822BE4A8 and the 1E10 re-alloc). A fresh boot didn't reproduce any of these, so they can't be re-checked by a short run.
- **Number codes 02 00 / 02 01 / 02 02 are laid by the layout**, not the expander (the expander copies them through, case 0x822C0204): same as 02 03 / 02 04 (sprintf via sub_822BEF28 from 0x82C4DCC8 / 0x82C4DCF8 / 0x82C4C99C; 03/04 also set a flag). The spacing pass only followed 03/04, so every letter after a number in a typed line went one cell off ("The fare for a party of  1i s10 r", "paid 10 ry   o !"). It follows 00-04 now. Not seen in game: no boatman reached (map 82 is Katori Shrine, not Kashima; docks are in the town maps).
- **Tutorial title tail ("Or^ders]"):** sub_822BEC48 turns the title into pixel positions, then every frame sub_822BE968 (lr 821E460C) offsets 25 cells for the title's motion; SpacedRun no longer saw the run as spaced (x now in pixels), so cells 25+ stayed behind. BE968 covers the field's own cells (field_end) when SpacedRun fails. Checked in game: "[About Auto Battle and Orders]" on one line.
- **Map labels (X on a province map, sub_821A0000):** each name laid twice on a 20-col row (shadow col 0, text col 10), then each character placed at 30 px steps (BE6C8 one cell a call, lr 821A03C8 shadow at +2,+2 colour r24, 821A03FC text colour r25). English was grid-spaced, cut at 10 cells and the copies overlapped. Now proportional, aligned by the English width (entry +24: 0 centred, 1 left of the icon, else right), and a name over 10 letters is laid alone across both halves in the text colour (no shadow). Checked: Tsuchiura, Tsukuba Village on map 000.
- **Battle item list colours ("Straw San|dals"):** the right column's item is moved past a long left name, but MapColour returned the asked column; the colour call now goes through MovedCol. Not re-checked in game (fix after the last battle run).
- **Save list header 未使用:** it is `{0110}未使用{0110}` (0x82086B30), a second copy; `01 10` (centre the line, no argument, layout case 0x822C2338) was unknown to measure(), so 26 strings were never extracted: battle command help with {0307}, save status (Corrupted/Unused/Out of Space), Xbox Live errors, Shadow Oni Tournament and Shooting Gallery menus. Now in ARG_BYTES / ArgBytes, re-extracted (4139 strings) and translated. Checked: "Unused" centred in the header.
- **Place-name banner** (sub_821AC450): grid = Japanese name + 2 cells, x3 by WideCols; "Tsuchiura Castle" (土浦城, 15 cells) lost its "e". The grid gets the English cell count + 2 now (lr 821AC4F8). A 32-cell minimum for one-row grids was tried and dropped. The banner is not shown when leaving an inn (only laid while the save loads), so its look is not re-checked.
- "Current" on the overwrite confirm ran under the portrait: now "Now".
- **Still open:** boat destination choice box overflows its frame (box sized for 3 kanji); Itako Village's vertical arrival plate (潮来村) is a texture, not redrawn; battle move banner "Charg" (window grid for 突進 maybe fine, frame width suspected: text at col 1 in a frame sized by sub_822BF430); save confirm play time "002 : 17" spaced; letter b7f71749a958c101 lacks "Daimon Cult" (batches.py check).
- **Build:** Homebrew Python is 3.15 now and has no mako, so Mesa's meson step fails ("Python >= 3.10 not found"). Build with the venv first on PATH: `PATH=$PWD/../.venv/bin:$PATH DEVELOPER_DIR=... cmake --build build --config Release` from thirdparty/XeniOS.
- input_script screenshot files are named by the second: two SCREENSHOTs in one second overwrite each other.

## REMAINING PLAYTEST ITEMS (2026-12-01)
- **Choice box width (boat 土浦/潮来村/やめる):** event opcode 0x112 copies each option into 68-byte entries (+0 jump target, +4 text) at the choice struct and keeps the longest Japanese option's characters at +680; opcode 0x113 creates the box with that + 1 columns (sub_822C1E10, lr 0x821ADB74, r3 = struct, r6 = options). The glue sizes it from the widest English option. The box is placed by its right edge (x = anchor - width), so it grows to the left. Inn Yes/No unchanged. Not seen with the boatman (warps don't reach one).
- **Battle move banner "Charg":** sub_821D12E8 (name r28, optional suffix r27) creates its window with the Japanese byte length / 2 + 2 columns (lr 0x821D13E0) and the frame clips the text. Sized from the English width now. Not seen in game (no enemy used Charge in the test battle).
- **Save confirm play time "002 : 18":** the Now panel lays "Now" at col 0 row 0, then the time `{0203}:{0204}` (0x82086B74) at col 16 of the same row (lr 0x8225C364), and closes its 6 cells up itself (sub_822BE968, -16 px a cell). The layout hook took the time for a field following English (pen_end on the row) and spaced it, and BE968 kept our x. That caller no longer follows. "Latest" is on row 1, so its time was always right.
- **Town arrival signs:** `kNNN.igb` in data0.afs (108, NNN = map number, -0/-1 for several in one map): an IGB with one 160 px wide DXT1 image (+80 px a kanji) in the last bytes, stored and loaded like the maps (format 18, tiled, 8in16; the game sets pitch 8). Shown on a first visit only: sub_8215AAF8 checks a per-map story flag (table 0x826CE388, 16-byte entries) and loads `k%s.igb`. `tools/kplate.py extract|build` (like maptex.py); `text/gfx/signs.tsv` (kind `sign` in redraw.py: ink is anything far from the panel's median brightness, so the light-on-blue signs work too; English turned, top to bottom, in the ink colour). Names from maps.tsv and the glossary. Checked: Mito's sign dumped in game (ZIRIA_WARP=22,0 from the Kashima Shrine inn, first visit) has the same visible-block hash as kplate.py's k022.
- **Letter b7f71749a958c101:** "Gomon, of the Daimon Cult's Thirteen" (the line count kept). batches.py check: 0 problems.

## RELEASE AND XBOX 360 PREVIEW (2026-12-01)
- **`tools/release.sh [VERSION]`** checks the dump (default.xex sha1 8ec0390e...), refuses an app older than recomp/src, runs batches.py check and the three tests, rebuilds ziria_en.bin / ziria_subs.tsv / ziria_tex.bin, and writes release/ziria-en-VERSION-{macos,patch,xbox360-preview}.zip. macOS zip: "Ziria EN.app" (the Release Xenia-edge.app without its screenshots/log, ad-hoc re-signed) + patch/ + README (docs/release-readme.txt). Checked: the app from the zip boots the game and loads the texture pack and subtitles. Nothing is uploaded.
- The recompiled code is installed for any title the app opens (CreateRecompFunction has no title check), so the app runs Ziria only: in the README.
- **Xbox 360 / stock Xenia script patch (`tools/x360_script.py build GAME EN.tsv OUT`):** the interpreter sets pc += the op's length field (u32 at +4) before it dispatches (0x821ACD58), and 0x109 (text at file offset arg) only reads its argument. So each `0x108, 8, text` becomes `0x109, len(op+text+padding), offset of English appended to the script`, the same bytes long; 0x109s pointing at a translated message are retargeted. 0x108's own skip (sub_821A8CF0) stops at the first non-zero halfword after 00 00, which is where the span ends. The new script goes at the end of its .zmp (aligned 0x800), map.hed is repointed; old bytes stay. 10,934 inline messages + 319 references, 1060 scripts; largest script 149 KB -> 166 KB, loads fine. Header-table text (speaker plates, innkeeper/shop greetings, 4,600 messages) is untouched.
- English is the same full-width glyphs as the runtime table, drawn one a 36 px cell by stock code, so `wrap()` rewraps to 22 cells x 3 lines and splits pages with {w}{p}; `{02xx}` variables count 6 cells.
- **Checked on stock code** (our app with ZIRIA_JIT=1, which skips every hook, own --storage_root with a copy of the saves): Kashima Shrine inn maid, two pages, fits the box; the cached map081_100.asm is the patched script. Not tested on a console.
- **Still Japanese without the runtime, in order of work:** speaker plates and header text (needs where the header tables are read, then same-file redirection); menus/items/battle (4,095 exe strings: XEX patch, XexTool repack, not retail-signed so RGH/Xenia only); proportional spacing (the VWF patch in tools/apply_vwf_patch.py targets the ASCII path, never run; the English uses full-width glyphs, so it needs redoing for that path); window widths (the ~40 layout hooks as PPC code); textures (font_dds.cns textures are compressed; maps and signs are plain IGB in data0.afs and could be written back); movie subtitles (would need re-encoding the .sfd video).
- Input script: `LS X Y MS` takes -100..100 and returns at once (the stick is held while later commands run), so put a WAIT after it.
- **Launcher (2026-12-01, user ruling: recompiled code in the app is fine, no game files shipped):** XeniOS `xe::app::default_target` (xenia_main.cc, in patches/xenios.patch) is called when no target is given; the glue's `LauncherTarget` reads `<storage root>/ziria_game_folder.txt`, else shows a folder picker, checks default.xex (size 7778304, XXH64 7c6ac059a86edfc7) and Data/data0.afs, Data_2/map.hed, Data_3, saves the folder and returns its default.xex. A saved folder that no longer checks out gets a message, then the picker. Dev runs pass a target, so drive.sh etc. are unaffected. `OpenPatchFile` reads ziria_en.bin / ziria_tex.bin / ziria_subs.tsv from the app's Contents/Resources (or next to the executable) first, then game:\. release.sh copies them into the bundle; the macOS zip is the app + README. Checked from the zip: saved folder with no patch files boots with the bundle's textures and subtitles; first run shows the picker.
- **Other titles blocked:** `xe::launch_filter` (top of Emulator::LaunchPath, every launch: File > Open, game list, drop, command line, title relaunch) asks the glue's `LaunchFilter`; only a `default.xex` whose folder passes CheckGameFolder launches, anything else gets "This app only runs Tengai Makyou Ziria..." and X_STATUS_ACCESS_DENIED. Checked: a random game.xex and a random default.xex refused; the real one boots. Ziria from an .iso is refused too (the launcher works with the extracted folder).
- **ISO images (2026-12-01):** `CheckGame(target)` takes the folder's default.xex or a disc image; for an image it opens `xe::vfs::DiscImageDevice("", path)` and checks default.xex (same hash) and Data\data0.afs, Data_2\map.hed, Data_3 inside it. The launcher's picker is now a file picker (default.xex or *.iso), saved in `ziria_game.txt`; LaunchFilter uses the same check, so File > Open takes Ziria's image too. Checked with a test XISO (default.xex, Data, map.hed, 020.zmp, the boot movies; written by a scratch XDVDFS writer, since there is no room for the full 6 GB image): a fake image with a random default.xex is refused; the release app boots the saved image to the English title menu with all three patch files from the bundle. The game reads Data_2/020.zmp at boot. Not run past the title from an image.

## Screenshots for the README (2026-12-02)
- XeniOS screenshot names now carry milliseconds (`...T12-57-52.881.png`): several `SCREENSHOT`s a second no longer overwrite each other, so input_script runs can record frames for a GIF (~11 fps with `WAIT 100`). Media in `docs/media/`; GIF made with ffmpeg palettegen.
- Seen while recording: for one frame as a dialogue opens, the name plate is grid-spaced ("I n n k e e p e") before the plate spacing applies. Cosmetic, not fixed.

## WINDOWS AND LINUX LAUNCHER, MSI CLAW (plan, 2026-12-02)
Nothing here is built or run yet.
- **Launcher is already cross-platform:** `LauncherTarget` / `LaunchFilter` / `CheckGame` (xenia_glue.cpp) use XeniOS's wx `FilePicker` and `ShowSimpleMessageBox` (Windows and Linux versions exist), and `OpenPatchFile` reads patch files next to the executable. No new launcher code is needed per platform, only builds.
- **Linux:** `recomp/linux/build.sh` already builds it. `ziria.sh` now runs without a target (so the picker shows) when there is no `game/default.xex`. Before shipping: run on real x86 hardware (only run in emulation and on Batocera so far), and the two open bugs: SDL audio freeze (`--apu=nop` workaround) and the battle hang in XeniOS's Vulkan path on Intel Mesa ANV. To release: put `ziria_en.bin`, `ziria_tex.bin`, `ziria_subs.tsv` in `Ziria/usr/bin/` and add the tarball to `tools/release.sh`.
- **Windows:** needs a Windows x64 machine (XeniOS builds with MSVC there, `xenia-build.py build`). Open points:
  - Fixed now: `PPC_HOST_PTR` kept the 0x1000 skew off on all x86-64; on Windows XeniOS always adds it (`memory.h`, XE_PLATFORM_WIN32), so it stays on under `_WIN32`. Without it the game spins with no frame, as Linux did before the fix.
  - The generated code needs clang (`__builtin_*`, inline asm in xenia_overrides.h): compile `ziria_ppc` / `ziria_glue` with clang-cl (MSVC ABI, links with the cl-built XeniOS), and turn `-O1 -w -include` in recomp/xenia/CMakeLists.txt into `/O1 /w /FI` for that compiler. `-fno-strict-aliasing` has no clang-cl spelling: use `/clang:-fno-strict-aliasing`.
  - The x86 MMIO mov fix (xenia_overrides.h) applies to Windows too (same x64 MMIO handler).
  - `SampleThread` sampler and the image-slide line are Linux/macOS only; crash triage on Windows uses the .pdb.
  - CI can't build it: `recomp/ppc` comes from the game executable and must never be pushed (the repo is public). Build locally, or on a self-hosted runner holding the dump.
- **MSI Claw** (Windows 11 handheld, Intel Arc iGPU, 1920x1080 or 1920x1200 7-8" screen, built-in pad in XInput mode):
  - Ship Windows/D3D12 first. Linux on the Claw (Bazzite etc.) goes through Mesa ANV Vulkan, the same Intel driver path where Batocera hangs after battles.
  - Defaults in the Windows build's config: fullscreen, `gpu = "d3d12"`, `draw_resolution_scale` 1x (the Batocera Intel iGPU was the bottleneck, not the recompiled code), vsync on. Measure `render_target_path_d3d12` rtv vs rov on Arc and keep the faster.
  - The built-in pad is XInput, so it works as an Xbox pad with no mapping. The picker is a normal Windows file dialog (touch works); the choice is saved, so it shows once.
  - Test on hardware: battery life and fps with the Claw's 17 W and 30 W modes, and suspend/resume mid-game.

## LEFTOVER JAPANESE SCAN (2026-12-03)
Text against the tables; graphics by OCR (macOS Vision, ja-JP) of every texture dump (502 unique, also flattened on black and white, small ones x2), the English textures, 1,027 XeniOS test-run screenshots, the user's screenshots, and all 20 movies at 1 frame/s.
- **Script:** all 7,489 messages from build/asm have English (one junk row, 囮卆{0407}).
- **Executable:** every in-scope string of build/exe_ja.tsv has English. The 892 without English are batches.py's out-of-scope regions: developer lists 0x82006000-0x82064000 (sound effect, voice clip and BGM names, movie table titles) and junk. Not seen on screen so far; if a shooting-gallery or Shadow Oni Tournament screen shows ハイスコア更新 / 闇闘鬼会勝利, it comes from there (0x820599A4-).
- **Textures:** every dump with Japanese is replaced by the pack (copies at other addresses are pixel-identical, and the pack matches by content), except: the kana/kanji font sheets (1d171000, 1cea9000, 1cfa9000), the title logo (1d2b7000, kept), and in-world scenery: a mirrored stone plaque (1c0a9000), a 湯-style shop curtain (1c32e000), a statue/mascot with kanji (1c6b5000), a crest banner (1c6c4000). Only scenes that were dumped are covered.
- **Screenshots:** Japanese only in runs without patch files (dev app, 2026-12-01 11:07-11:12 and the 18:25 ISO test). The window title bar shows the XEX title 天外魔境ZIRIA (user's 2026-11-19/25 shots).
- **Movies: MOVIE_OP has burned-in Japanese** and no subtitles (text/movies.tsv: "music only"). Times in seconds: staff credits 3-90 (製作総指揮, 企画・監修 広井王子, メインテーマ曲 坂本龍一, 絵師, 声の出演, 脚本, 音楽, プログラム, デザイン, プランナー, 監督, エグゼクティブプロデューサー); villain intro captions with a name and a line at ~8-11 (コウモリや昼のやぐらに...), 23 (剛門, 大門教13人衆: さあかかってくるがいい), 60-62 (小角: 出羽三山の霊場を...), 63-64 (悪路王: マサカド様は人間に利用されたのだ / 坂東の王にするといわれてな), 76-77 (マントー: 狼煙をあげよ！！ であえ！であえ！！ 一揆じゃ合戦じゃあ！！); technique names at the top ~13, 36-40, 72 (天地割り, 雷陣大蛇...). Now subtitled (below). Other movies: only scenery (酒 in MOVIE_002, 盛 in MOVIE_016). The 天外魔境 logo frames are kept.

## OPENING MOVIE SUBTITLES (2026-12-03)
- movie_OP (table index 19) has 21 cues in text/movies.tsv for its burned-in text, timed from frames at 5 fps (OCR per frame, then read by eye). Staff credits at the bottom (names romanized given name first, forms from the exe credits where they exist; 平 健次郎 read as Taira, not confirmed). Attack names (Toad Formation, Bokuden Slash, Earthsplitter, Thunder Serpent) at the top. The gameplay dialogue boxes are real script lines: their English is the en.tsv text, cut where the movie cuts the line, with the speaker in front.
- Dialogue cues go at the top (^): at the bottom they sat on the movie's own dialogue boxes, over the Japanese. One cue at a time, so a credit that overlaps a dialogue box or an attack name waits for it (Script/Music after King Akuro; Programming split around Thunder Serpent). Not subtitled: a 0.4 s "Paralyzed" flash (44.6 s), the 天外魔境 logo.
- Checked in game (ZIRIA_MOVIE=19, window captures at ~2/s): every cue shows in sync with its text. XeniOS's SCREENSHOT saves the guest frame without the overlay; use `screencapture -l` on the game window (the window id from CGWindowList; once the window came up 100x111 and the largest window of the pid was a hidden 500x500 one, so check the size).

## LINUX RELEASE ARCHIVE (2026-12-03)
- `tools/release.sh` packs `build/linux/Ziria-linux-x86_64.tar.gz` (from `recomp/linux/build.sh`) into `release/ziria-en-VERSION-linux-x86_64.tar.gz` when it exists: patch files in `Ziria/usr/bin` (OpenPatchFile looks next to the executable first), `ziria.sh` from the repo, README from `docs/release-readme-linux.txt`. Refuses a Linux build older than recomp/src. `ziria.sh "" --apu=nop` passes options through.
- linuxdeploy leaves out the libraries every desktop has (fontconfig, harfbuzz, fribidi): a bare Ubuntu 22.04 container needs `libgtk-3-0` installed before it starts.
- Checked (Ubuntu 22.04 amd64 container under emulation, Xvfb, llvmpipe Vulkan, --apu=nop, real game folder as the target): launch check passes, ziria_tex.bin (217 textures) and ziria_subs.tsv load from usr/bin, the HuCI and RED_CI logo movies play, no crash in 5 min. The file picker (no target) was not tried headless. Not run on real x86 hardware; the Batocera audio freeze and Intel ANV battle hang are still open.
- Windows: not built (needs a Windows machine; see the plan above).

## WINDOWS BUILD STEPS (2026-12-03)
- Written out in `docs/building-windows.md`, untested. Whole XeniOS build with clang-cl (VS "C++ Clang Compiler for Windows"), configured once by hand with `-DCMAKE_C/CXX_COMPILER=clang-cl -DXENIA_RECOMP_DIR=...`, then `xb build --config=release --target=xenia-app --disable-lto` (xb keeps the cached compiler on Windows). `recomp/ppc` is copied from the Mac.
- `recomp/xenia/CMakeLists.txt` now stops with a message unless the compiler is clang, uses clang-cl spellings when MSVC is set (`/clang:-O1 /w /clang:-fno-strict-aliasing /FI`), and runs the import-stub script with `${Python3_EXECUTABLE}` (Windows has no `python3`). Mac flags unchanged (recomp targets: no rebuild).
- Mac: XeniOS's Mesa step runs meson from `thirdparty/.venv` (has mako, pyyaml), but meson looks up `python3` on PATH; with Homebrew's python3 (no mako) it fails with "Python >= 3.10 not found". Build with `PATH=thirdparty/.venv/bin:$PATH` (README). Rebuilt that way: OK.

## LINUX BATTLE HANG: NOT REPRODUCED (2026-12-07)
User report: in battle the characters (monsters and Ziria) disappear and the game hangs. Tried to reproduce three ways, Beta 2 code, save slot 02, `ZIRIA_WARP=0,0,21,0`, one-enemy battles fought to the end:
- **Mac, `--gpu=vulkan` (MoltenVK, statically linked in the Mac app):** two battles, results screen, back to the field, Ziria visible. No hang. `--occlusion_query_log=true`: every counter 0 for the whole run, so the game issues no occlusion queries (rules out the ZPD/VIZ paths).
- **Linux build in Docker (debian:trixie amd64, Mesa 25.0 llvmpipe, Xvfb), `--apu=sdl` with `SDL_AUDIODRIVER=dummy`:** battle, results, field. No hang.
- **Same with `--apu=nop`:** battle, results, field. No hang. (XeniOS's nop audio already paces in real time: `PacingAudioDriver`.)
So it is not Vulkan in general and not the sound-off workaround: it needs the real driver (seen on Intel UHD CML GT2, Mesa ANV) or its timing. Next step needs the user's machine: `Ziria/ziria.log` from a hung run, left hung for 10 s first (XeniOS's GuestScheduler watchdog then prints what every guest thread waits on), and `kill -USR1 <pid>` for the glue's thread samples.
- **Container test rig** (session scratchpad, not in the repo; recreate from here): image = debian:trixie + xvfb libgtk-3-0 mesa-vulkan-drivers libvulkan1 libsdl2-2.0-0 libasound2 libpulse0 libgpg-error0 (**libgpg-error0 is one more library the bundle needs from the host**). Run `Xvfb :9 -screen 0 1280x720x24 -fbdir /out` (the dump is XWD, 32 bpp BGRX: shows emulator dialogs the SCREENSHOT command doesn't), then `xenia_edge /game/default.xex --enable_early_precompilation=false --apu=nop --input_script=/out/cmds --logged_profile_slot_0_xuid=E03000006F138582` with the Mac's `~/.local/share/Xenia/content` copied into the container's home. **Without a signed-in profile the title screen ignores START** (window shows "Not logged in"). About 3 guest frames a second under emulation: buttons need `HOLD A 1200` (a 150 ms press falls between two polls), waits about 5x the Mac's. Title menu after ~7 min, battle after ~15.
- `tools/drive.sh` takes extra emulator options from `ZIRIA_XENIA_ARGS` (`--gpu=vulkan`). On the field, A switches to a look-around view without Ziria: don't read that as a missing character.
- **Linux bug: redrawn textures didn't show (fixed).** The battle ring, Auto badge and results header were Japanese in the container, though the log had the same five `texture ... replaced` lines as the Mac. `texture_replace_hook` rewrote guest RAM in `TextureCache::LoadTextureData` after `RequestRange` had copied the old bytes to the GPU's shared memory buffer, which the Vulkan texture load reads. Now `TextureCache::ReplaceGuestTexture` runs before `RequestRange`, in both load paths (the batch path had no hook at all), and when the hook returns true (it now returns bool) the range is marked modified with `SharedMemory::MemoryInvalidationCallback(addr, size, true)`. In patches/xenios.patch. Checked: Mac (Metal) battle still English; Linux build in the container: ring, Results header and buttons English, battle plays through.
- The container's battle detection (`82cc1bb0 50 10` in the draw log) misses battles that open with the [Elements] tutorial: look at a screenshot before calling it "no battle".

## BATOCERA: TWO SEPARATE PROBLEMS (2026-12-07, 192.168.1.5, i3-10110U 2 cores/4 threads, Intel UHD)
### 1. Real freeze: vkAcquireNextImageKHR never returns (fixed, seen working once)
- CP thread stuck at `vulkan_presenter.cc:1516` `vkAcquireNextImageKHR(..., UINT64_MAX)`, GPU idle, during the logos (frames 21 and 894 in two runs). Wayland subsurface under labwc, present mode IMMEDIATE, Mesa ANV.
- Fix (XeniOS patch): 250 ms timeout; on `VK_TIMEOUT`/`VK_NOT_READY` log `no swapchain image in 250 ms, recreating` and return `kNotPresentedConnectionOutdated`. Seen firing once (frame 7526) with the game carrying on.
### 2. "Battle hang": NOT a hang, NOT fixed, cause unknown
- The game keeps running at about 26 fps (78 swaps in 3 s), input still read. The battle logic stops advancing and the screen shows the battlefield with no characters, no HUD (in one run the enemy was at the left screen edge: the camera points away). No victory fanfare is ever requested (`bgm.afs` is not reopened), no Results text is drawn.
- When: right after an attack is launched/lands in 4 runs (enemy Bachi Snake, `ene_000`), at the battle's start during the tutorial text in 2 runs (`ene_096`, earlier build).
- **Ruled out, each by a run on the Batocera:** D3D GPU watchdog `sub_822DEFF8` (hooked, no change); English textures (`ziria_tex.bin` removed, same stall); sound off vs on (`--apu=nop` and `--apu=sdl`, same; the Mac with `--apu=nop` reaches Results); `--guest_scheduler_spin_quanta=4` (same); cache files (42 files md5-identical to the Mac's); guest thread states (on-demand scheduler dump identical on Mac mid-battle and Batocera stalled: main thread running, tid 0D prio 6 always ready, others blocked the same way); mftb (already `RecompTimebase`); vrsqrtefp/vrefp (recompiled as exact divisions); occlusion queries (`occlusion_query = "fast"` on both).
- Not reproduced: on the Mac (Metal or MoltenVK), or in the x86 container on the Mac (llvmpipe, about 3 fps). Container limited to 2 cores ran at 1.7 fps and never reached a battle.
- The main thread spends its frame in `sub_822CBFA8` (vertex buffer Lock) -> `sub_822CB9F8` -> `sub_822D3B50` (wait until the GPU has passed the buffer's last use): normal D3D behaviour with a slow GPU, not the cause.
- Untested ideas: the Mac has never been checked against Bachi Snake specifically today; host CPU differences (real Intel vs Rosetta); the Vulkan path on ANV changing something the game reads back.
- **Wrong measurements to avoid:** the `f:` number in the log only moves when a line is logged, so "last frame unchanged for 10 s" proves nothing; count `Screenshot saved` lines or swaps instead.
### Debug aids now in the tree (uncommitted; remove or keep deliberately)
- Glue: `sub_822DEFF8` hook with a "gpu wait" print (useless so far). SIGUSR1 also sets full kernel-call logging while `/tmp/ziria_klog` exists (Linux).
- XeniOS patch: `touch /tmp/ziria_dump` makes the scheduler watchdog print every guest thread's state once (all platforms).
- Never run a whole session with `--log_level=3 --log_high_frequency_kernel_calls=true`: 960 MB of log by frame 4783 and the Batocera became unusable.
- `/sys/kernel/debug/dri/0/i915_engine_info` (mount debugfs first) shows the GPU's active request; `/proc/PID/fdinfo` `drm-engine-render` shows GPU time.
- **Test rig on the Batocera:** `/userdata/system/Ziria/test/bato_test.sh TAG APU [options]` (copy in the session scratchpad): starts the game on the TV with the ES process's display variables (`HOME=/userdata/system WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR=/var/run DISPLAY=:0`), its own `--storage_root=/userdata/system/Ziria/test/root` (the Mac's `content` folder, so the user's saves stay untouched), slot 02, `ZIRIA_WARP=0,0,21,0`, random walk until `map500_000` loads, then A presses. Real speed, so the Mac's waits work. This Mac's SSH key is in root's authorized_keys there. Thread samples: `kill -USR1`, symbolize with `llvm-symbolizer-21 -e build/linux/bin/Linux/Release/xenia_edge` in the build image (addresses in the log are already image offsets).
- Install on the Batocera: `/userdata/system/Ziria` (usr/ = the build, game/ = the dump, `usr.old-nov27` and `xenia_edge.beta2b` = earlier builds); Ports entry `/userdata/roms/ports/Ziria.sh` runs `ziria.sh <xex> --apu=nop`.

## BATOCERA: WHERE THE TIME GOES (2026-12-07, measured, no fix)

Question: can the build be made faster on the Batocera PC (i3-10110U, Intel UHD)?
Measured standing still in the Tsukuba field, `--apu=nop`, fullscreen 1080p:

- 23.5 frames/s (frame number read 20 s apart; a `/tmp/ziria_dump` log line carries it).
- The game's own i915 render engine time (`/proc/PID/fdinfo`, `drm-engine-render`): 96% busy.
- 40 USR1 samples: the GPU command thread is in `vkWaitForFences` 28/40
  (`BeginSubmission` waiting for the frame 3 back, `kMaxFramesInFlight`), in
  `WaitForGuestCallback` 9/40; it uses 11% of a core. The main guest thread is in
  `sub_822D3B50` (waiting for the GPU ring read pointer) 33/40, mostly from the
  vertex buffer Lock (`sub_822CBFA8`). So the game waits for the emulated GPU,
  which waits for the Intel chip.
- Two host threads sit at 100%: Guest CPU 0 (main thread, the spin wait above)
  and Guest CPU 5 (the busy-polling file loader `sub_8216AEF8`). Host total 62%.

No change in frame rate from: present mode (immediate or FIFO relaxed),
`--postprocess_dither=false`, `--host_present_from_non_ui_thread=false`,
`--readback_resolve=false`, `--vulkan_sparse_shared_memory=false`,
`--memexport_enable=false --occlusion_query=fake`. In a 720p window: 20.2
frames/s and 83% (the compositor then takes GPU time of its own).

Traps:
- `--draw_resolution_scale_x=2 --draw_resolution_scale_y=2` is refused on this
  chip ("reducing to 1x1" in the log), so it can't be used to test GPU load.
- The `f:` number on the logo movies reads 45/s whatever is changed; don't use
  the logos to measure.
- Tried and reverted: carrying the remainder in `UpdateGuestClock`
  (base/clock.cc drops up to 19 ns per call on Linux, 1 ns host ticks to 20 ns
  guest ticks). Frame rate stayed 23.6, so it is not what sets the pace.
  A scripted battle with that build (run `clockbattle`, Bachi Snake `ene_000`)
  stalled the same way: empty battlefield, no victory music, no map load.

Not known: what the Intel chip spends about 42 ms a frame on. No GPU profiler
on Batocera (no intel_gpu_top, no perf). Not measured: the Mac's frame rate in
the same spot, so the game's target rate (30?) is a guess.

Test scripts on the Batocera, `/userdata/system/Ziria/test`: `field.sh TAG APU
[options]` (field frame rate), `ab.sh TAG [options]` (logos), run with `bash`.

## BATOCERA BATTLE STALL: CAUSE FOUND (2026-12-07)

Cause: an actor's scene bounding box left EMPTY, so the engine never animates it.

- Battle manager `sub_821DC718(battle=0x82BABB70)`: phase at +8968, current
  actor s16 at +9136, pending counter u16 at +9128. Phase 50 waits for
  `actor[cur].flags(+508) & 0x20` and pending == 0.
- The waiting routines (hero `sub_821EAF50`, enemy defeat `sub_821E66D0`) wait
  for an animation to finish (`sub_82178228(model)`: loops of controller
  `[model+296]`, time u64 at ctrl+40).
- Animations advance only in the scene traversal (`sub_825D5928` ->
  `sub_825F3A30` -> `sub_825F2B78`), which runs only for actors in view.
- In both stalled games read live (`/proc/PID/mem`, host = 0x100000000 + guest)
  the stuck actor's box (`[[model+276]+12]`, vtable 0x82112990, min at +8, max
  at +20) was min = FLT_MAX, max = -FLT_MAX. Stuck once on the enemy, once on
  the hero, each right after a new animation was set on it.
- Proof: writing the model's own box (24 bytes at model+252, equal to the scene
  box on a healthy actor) over the empty one made the animation run again;
  done for the hero, then the enemy, and the battle ended (victory music).
- NOT known: which code empties the box, and why only on the Batocera (Mac and
  the x86 container finish battles). Not occlusion queries
  (`--occlusion_query=fake` stalls the same).

Workaround: `sub_82183468` hook in `recomp/src/xenia_glue.cpp` (per-frame task
walk) copies model+252 into any empty box of a task's model.
`ZIRIA_BOX_LOG=1` prints each restore.

## PLAYTEST 2026-12-16: TEXT FIXES (user screenshots, 2 h of play, Mac)

Checked in game unless said otherwise. Not committed.

- **Item / scroll use lines in the menu were Japanese** ("自来也は Toad Oil を口に入れた！"): their strings use codes `{0103}` and `{0120}` (0 argument bytes), unknown to `ARG_BYTES` / `ArgBytes`, so they were never extracted. 25 rows added to `text/en.tsv`.
- **How these lines are laid:** as `{0213}{0214}`, the slots holding whole messages that name other slots (`{0210}` user, `{0211}` target, `{0212}` item). Names in slots are `{0220}reading{0220}kanji`. The layout hook now swaps every slot's name for its English during the call (`SlotSwap`, two levels deep; all 8 slots while typing, because a call at the end of one slot's text goes on into text the hook can't see). Swapped strings are kept in buffers that are never reused (`StableRuns`): the typing routine reads them over many frames.
- **Typing in and out of a slot:** the call that enters a slot returns a pointer inside the slot's string, the call at its end returns one in the parent text. Both now follow the pen, and a space typed between two English parts keeps the pen ("Ziria used the Young Grass scroll!" had each part on its grid column).
- **Chest line "自来也 / searched the treasure chest!!":** the expander `sub_822BFF88` now runs `TranslateRuns` on its output. Not seen in game (no chest reached).
- **"{0211}'s"** became an opening quote: `fullwidth()` treats a `{021x}` name as a word.
- **A stale option map** (`segments`, for "Use / Give" rows) was applied to other text laid later on the same row: "Use Young Grass o      n whom?". Dropped when text is laid at or before the options' first column.
- **Equip rows lost their first letters** ("lain Sword"): the doubled clear in `sub_822BE518` ran into the next English field. **Status**: stray letters and cut names, `sub_822BE6C8` now covers the fields that start in the cells asked.
- **Two-column scroll lists** (`SpreadList`): menu and Status page 2 (`sub_8219E430`, names at col 0 / 4) and battle (`sub_821D49B0`, names lr 821D6EF4 at col 1 / 7, TP cost lr 821D6F44 at col 4 / 10). The second column moves past the widest first name, the frame (`w+12`) grows, the cursor's column step (`[w+288]+40`) too.
- **Formation box:** names shortened to Toad / Snake / Slug (the box holds 4 kanji); "無形の陣" is drawn from 0x8205c550, inside the voice-name list that is out of scope: added as "Formless" (`batches.py` takes that one address).
- **Save / load list "Lv    5L4":** the game places the 3 cells of "12段" one call each (`sub_822BE6C8`, lr 8225C874 / 8225C8BC, cell r27 + r28). The first call places the whole English field; the other two are skipped.
- **Shop carrier panel "Fre  23"** (code at 821C0000: name col 1, "空き12" col 5, `sub_822BE820` on 9 cells then on col 8): first call widened to the field's end, second skipped. Read from the code only, NOT seen in game.

Not fixed:
- Arts "Register" screen, "Set0/20" and "Tot0 /12" overlapping: strings 8206fd10 / 8206fd28 use `{0208}..{0209}` around the numbers, which the glue does not handle. Screen not reached (not the menu's Arts screen).
- Province map labels overlapping (Mito / Kuji Barrier, Centipede Palace / Itako Village).

Test aids (in gitignored `build/`): `play_load.sh` (load newest save), `to_battle.sh` (walk out of the Tsukuba chief's house with `ZIRIA_WARP=0,0,21,0`, walk until a battle), `k.sh` (keys + screenshot). The route out of the house is `LS 0 -100` then a sweep along the front wall.
