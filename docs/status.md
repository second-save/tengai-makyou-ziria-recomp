# Status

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
