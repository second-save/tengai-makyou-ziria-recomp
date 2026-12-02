# Status

## Beta (2026-12-02)
- Release: `tools/release.sh beta1` -> release/ziria-en-beta1-{macos,patch,xbox360-preview}.zip (README: docs/release-readme*.txt). Nothing published.
- macOS app is a launcher: asks for the .iso or default.xex, checks it is Ziria, refuses other games (File > Open too); patch files ride in the app bundle.
- Xbox 360 preview: script text only, on stock code (tools/x360_script.py); tested in Xenia, not on a console.
- Open playtest checks: docs/menu-qa.md "Playtest 2026-11-30" (boatman choice box and fare, Charge banner, place-name banner, battle item colours).
- Not covered by testing: past the second province; most movie subtitles; Linux/Batocera (audio freeze, battle hang: NOTES.md); iOS (user tried XeniOS on an iPhone 12: the game did not boot).
- The sections below are the history of the translation run (2026-11-21..) and partly out of date.

## Translation (fully pre-approved run, started 2026-11-21)
- Setup done: glossary.md, docs/{decisions,synopsis,style-reference,translator-brief}.md, tools/batches.py (84 batches in work/tl, 3500 JP chars each).
- Pilot: b011 b012 (Tsuchiura) merged (187 messages). Wave 1 dispatched: b001-b010, b013-b042 (10 agents x 4 batches). Wave 2: b043-b084.
- English accumulates in text/en.tsv (`tools/batches.py merge bNNN`); `tools/batches.py status` gives progress.
- Build the game table: `python3 -X utf8 tools/script_text.py build text/en.tsv "Tengai Makyou Ziria - Haruka naru Jipang/ziria_en.bin"`.

## State (2026-11-21)
- All 84 batches translated and merged: 7,494 / 7,494 messages in text/en.tsv.
- All 23 review groups done (r01-r23, mid-tier reviewers): every section approved; Critical/Important items in work/review/fixes.md (ignored dir; copied to docs/review-fixes.md), minors in docs/polish.md.
- Fix pass done (77 lines: term conflicts, review Critical/Important, ferry fares). Polish pass done (163 fixed, 7 waived; docs/polish.md all ticked). `tools/batches.py check`: 7494 lines, 0 problems.
- Final table built into the game folder (ziria_en.bin) and checked in game: innkeeper pages, name plate and the "no" reply.
- In-game smoke with the full table: Tsuchiura innkeeper shows the agents' English with the name plate, VWF spacing correct.

## Menus and system text (started 2026-11-21, pre-approved: "go ahead for next step")
- Done: exe strings extracted (tools/exe_text.py, 4,095); layout hook swaps them in; proportional spacing in every window; grids widened within 600 glyphs; icons; number-variable codes fixed (95df55b, c4ce084). Title menu, loading box, save list help line checked in English.
- Scope: translate exe strings except sound/voice/BGM/movie label tables (0x8204d-0x82061, developer lists) and .data junk (0x8274b-); credits names (0x82073-0x82074) wait for a user ruling (romanize or keep).
- Fit: no static limits; measured per screen with ZIRIA_DRAW_LOG (grid, start cell). Item list = 16x30 grid (not widened): names <= 16 glyphs and <= ~290 px. Save list place names <= 14 glyphs.
- Done since: composed ruby titles translated (ruby dropped), table pointers in .data redirected to translations at load (225 with the test table), equipped-item gold covers English, tiny grids widened +6.
- Doubled cell map tried and dropped (a5ac67c, NOTES.md): packed fields are a translation limit.
- Open engine issues: packed fields (scroll title name cut at 7 glyphs because the cost field starts at col 7; tactics table) need a doubled column map in sub_822C1FA0 + helpers sub_822BE518/6C8/820/968/A98/C48/EA10 (they index records by col; 6C8/820/C48 also write x), or English limited to the JP cell count; status screen equipment names go through another path (grid-spaced, wrap into next row).
- Was next: (1) layout hook rewrites composed ruby strings `{0220}reading{0220}name` (item description title) to the translated name; (2) walk the field menus, shop, battle with the draw log for limits; (3) batches eNNN of exe strings with per-string limits in tools/batches.py; (4) graphics: menu command list, tab headers, banners, name plates are textures (not started).

## Open
- Name plate de41c70b34e37df0 is 熟{07c5}: if {07c5} draws a glyph it shows after "Mature Lady"; check in game.
- `{070c SSSS NNNN}` in voiced lines: NNNN equals the number of characters that follow in the Japanese. If the game uses it (typing or voice sync), English segments are longer than the count: check in game; the build could rewrite NNNN to the English length (codes, not prose).
- Junk rows (data that measures as text) get codes-only output; harmless.
- Basho haiku signatures are right-aligned with ASCII spaces: check in game.
- Item-name variables `{0235xxxx}`/`{0236xxxx}` in dialogue fill in names from the executable's item table, still Japanese and not counted in line widths: translate the item table, then re-check those lines with real names.
- Menus, item names, battle text, yes/no boxes: other text paths, not translated yet.

## User rulings received (2026-11-21): short forms in packed fields; romanize credits
- 22 exe batches e001-e022 split (tools/batches.py split --exe); 7 translator agents dispatched (e001-4, e005-8, e009-12, e013-15, e016-18, e019, e020-22). Merge each with `tools/batches.py merge eNNN`, then review, build, in-game QA of menus.

## (was) Waiting on the user
- Credits: romanize staff names or keep Japanese.
- Packed menu fields (scroll name before its cost: 7 cells; tactics table labels: 3-4 cells): allow short forms there, or keep full names and accept truncation until more engine work.
- Then: batches eNNN of exe strings (limits: item list 16 glyphs / ~290 px; packed fields = cells to the next field; descriptions and help lines = their box) and per-screen QA.

## Menu text state (2026-11-21, later)
- All 22 exe batches merged; consistency pass (109 lines); QA short forms; text/waivers.tsv (110 accepted exceptions); 4 reviews (m2-m4 approved, m1 needs fixes: descriptions found from item tables, work/review/descs.tsv) -> polish pass done (220 lines; 143 descriptions rewritten as sentences; 120 skill-tier names left as names). Check: 10582 lines, 0 problems. Items screen checked in game (names, gold, descriptions).
- Next: build ziria_en.bin, recheck items/scrolls/status/tactics/settings + a shop and a battle in game; commit; report.
- Engine leftovers (docs/menu-qa.md): save-confirm/level strings composed outside the expander; status equipment names drawn by an unhooked routine (not 1FA0/5108/5508; sub_822BE6C8 only shifts records); windows from other allocators not widened; menu images.

## State (2026-11-21, night)
- Menu text translated, reviewed, polished, installed; battles checked in game (tools/to_battle.sh); name plates spaced at any length; furigana redirect bug fixed.
- Open (docs/menu-qa.md): shops unchecked (warp into buildings spawns outside: need a walking route from the inn to a shop door); status-screen equipment names drawn by the string renderer sub_821C5508 (text pointer comes from a structure, not a register; grid-spaced, overflow); save-confirm "{0209}番..." and "1段" composed outside the hooks; long tutorial titles' tail sits higher; menu/battle images (command lists, ring, headers, badges, plates' furigana art).
