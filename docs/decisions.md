# Decisions (user rulings)

## 2026-11-21 - translation policy
| Question | Options offered | Chosen | Why |
|---|---|---|---|
| Honorifics | drop and use English forms / keep (-chan, -sama) | **drop** | reads like a localization |
| Romanization | Hepburn + PCE fan patch forms / plain Hepburn | **Hepburn, PCE patch forms where they exist** | consistency with the 2023 LIPEMCO! patch of the original |
| Approval | pilot then pre-approved / approve each wave / fully pre-approved | **fully pre-approved** | go straight through, report at the end |
| Register | lively period-flavored / literal | **lively, period-flavored** | natural English, Edo flavor, quirks and jokes kept |

## 2026-11-20/21 - engine
- Text goes in at run time (glue hook on the expander), not into the script files: resizing files would mean relocating every absolute offset in 1060 scripts (NOTES.md "Dialogue text").
- English is drawn with the font's full-width glyphs, spaced proportionally by the glue (NOTES.md "Dialogue font").
- Events off (`[EVENT] = false`) dropped: no NPCs, hang after battles. Testing uses saves.

## 2026-11-21 - menu text
| Question | Options offered | Chosen | Why |
|---|---|---|---|
| Packed menu fields (a field ends where the next starts: scroll name before its cost, tactics table) | short forms there / full names, cut off until more engine work | **short forms allowed in packed fields** | a doubled cell map broke glyphs placed by helpers (NOTES.md); names elsewhere stay full |
| Staff credits | romanize / keep Japanese | **romanize** (given name first) | English readers |
| HP/skill badges and text (体力 技力) | St / Sk, stamina / skill power | **HP / TP** everywhere (user, 2026-11-22) | consistent with the other games in the series; the player is not confused |

## Map shop icons stay in kanji (user ruling, 2026-11-25)
The shop icons on the town maps (宿 茶 武 道 雑 預 遊 鍛 細 呉 南蛮; sprite sheet 1dfcb000, 840x144 DXT5) show at about 35 px with ~10 px kanji: English words would be unreadable. Options were initials or new pictograms; the user chose to keep the kanji as shop-sign symbols (the shop's English name shows on its banner inside).
