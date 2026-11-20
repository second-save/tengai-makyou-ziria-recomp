# Status

## Translation (fully pre-approved run, started 2026-11-21)
- Setup done: glossary.md, docs/{decisions,synopsis,style-reference,translator-brief}.md, tools/batches.py (84 batches in work/tl, 3500 JP chars each).
- Pilot: b011 b012 (Tsuchiura) merged (187 messages). Wave 1 dispatched: b001-b010, b013-b042 (10 agents x 4 batches). Wave 2: b043-b084.
- English accumulates in text/en.tsv (`tools/batches.py merge bNNN`); `tools/batches.py status` gives progress.
- Build the game table: `python3 -X utf8 tools/script_text.py build text/en.tsv "Tengai Makyou Ziria - Haruka naru Jipang/ziria_en.bin"`.

## Next
- Waves until every batch is merged; NEW TERM reports go into glossary.md between waves.
- Review pass (reviewer agents, Critical/Important fixed), then an in-game smoke on the Tsuchiura save.

## Open
- Menus, item names, battle text, yes/no boxes: other text paths, not translated yet.
