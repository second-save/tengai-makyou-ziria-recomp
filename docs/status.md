# Status

## Translation (fully pre-approved run, started 2026-11-21)
- Setup done: glossary.md, docs/{decisions,synopsis,style-reference,translator-brief}.md, tools/batches.py (84 batches in work/tl, 3500 JP chars each).
- Pilot: b011 b012 (Tsuchiura) merged (187 messages). Wave 1 dispatched: b001-b010, b013-b042 (10 agents x 4 batches). Wave 2: b043-b084.
- English accumulates in text/en.tsv (`tools/batches.py merge bNNN`); `tools/batches.py status` gives progress.
- Build the game table: `python3 -X utf8 tools/script_text.py build text/en.tsv "Tengai Makyou Ziria - Haruka naru Jipang/ziria_en.bin"`.

## Where it stopped (usage limit, 2026-11-21)
- Merged into text/en.tsv: b001-b054 (4,895 of 7,494 messages). `tools/batches.py status` confirms.
- Not merged: b055-b084. Agents were stopped; any `work/tl/bNNN.out.tsv` already written may be complete: run `tools/batches.py check bNNN` and merge the ones that pass; re-dispatch the rest ("Read docs/translator-brief.md and follow it for batches ...", 3-4 per agent).
- Reviews done: r01-r11 (b001-b042). Findings: work/review/fixes.md (Critical/Important, to fix) and docs/polish.md (minors). r12-r14 (b043-b054) were stopped: re-run (pairs files in work/review/).
- Then: fix pass (fixes.md + `tools/batches.py check` glossary conflicts, ~60 lines), reviews of b055-b084, build ziria_en.bin, in-game check on the Tsuchiura save.

## Next
- Waves until every batch is merged; NEW TERM reports go into glossary.md between waves.
- Review pass (reviewer agents, Critical/Important fixed), then an in-game smoke on the Tsuchiura save.

## Open
- Name plate de41c70b34e37df0 is 熟{07c5}: if {07c5} draws a glyph it shows after "Mature Lady"; check in game.
- `{070c SSSS NNNN}` in voiced lines: NNNN equals the number of characters that follow in the Japanese. If the game uses it (typing or voice sync), English segments are longer than the count: check in game; the build could rewrite NNNN to the English length (codes, not prose).
- Junk rows (data that measures as text) get codes-only output; harmless.
- Basho haiku signatures are right-aligned with ASCII spaces: check in game.
- Item-name variables `{0235xxxx}`/`{0236xxxx}` in dialogue fill in names from the executable's item table, still Japanese and not counted in line widths: translate the item table, then re-check those lines with real names.
- Menus, item names, battle text, yes/no boxes: other text paths, not translated yet.
