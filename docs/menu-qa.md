# Menu QA (in game, full table, 2026-11-21)

Screens checked from the Tsuchiura save: title, save list, load confirm, field menu, items, scrolls, status, tactics, settings (build/menus4/).

## To fix in text (after the consistency pass)
- [x] Settings list: Music / Controls / Gameplay / Back (checked in game).
- [x] Status equipment labels: Wpn/Hd/Bdy/Ft/Acc in text/en.tsv (2026-11-22).
- [x] Scroll title: 鬼火 "Wisp", users J/T (2026-11-22, in text/en.tsv).
- [x] Tactics 操作: "Mode" (in text/en.tsv).
- [x] Scroll cost "Cost/{0200}" pushed the digits under the user field (col 13): now "TP/" (3 cells like 消費／); the cost shows (2026-11-24).
- [x] "（戦闘時）" "(Battle)" at col 17 of the scroll title: sub_822BE968 offset 6 cells (the Japanese length); now the whole run (2026-11-24, checked).
- [x] Arts screen: "Flame Toad" showed as "Toad" over "Flame": sub_822BE820 (pixel place + colour) took 6 cells; now the whole run (2026-11-24, checked).

- [x] Item/scroll users ("J"): full names, right-aligned; initials when the row is too full (2026-11-24, checked).

## Engine / not text
- [x] Area and town maps (X): plates and labels in English for all 103 maps (2026-11-25; Tsuchiura checked in game). Shop icons on the map (武 道 預 雑) kept as kanji: user ruling, docs/decisions.md.
- [x] Letters (Orochimaru #1...): were blank in English; now laid horizontally by the glue, pages and fade from the letter script (2026-11-25, checked: Orochimaru #1). Other letters not opened in game.
- [x] Save confirm: "Resume from save 04?" and "Overwrite save 04?" in English (checked 2026-12-02). "1段" not seen. Was: "０２番のデータから再開します" and "1段" are composed with sprintf-style formatting (full-width digits), not the expander: format strings never pass a hook. Find the formatter (or hook its callers) to translate the format.
- [x] Status screen equipment names: `{0231}` variable + sub_822BE6C8 re-placing (see Shops); fixed 2026-11-24.
- [ ] Some windows are allocated by other routines (settings 10x4, item list 16x30): not widened.
- [ ] Images: command list, tab headers, 所持金/経過時間, badges, name plates.

## Battle (2026-11-21, tools/to_battle.sh)
- [x] Battle messages, command help, enemy names, Attack label: English.
- [x] Tutorial pages: {0210} Y icon line, larger centred titles, previous page leftovers (clear routine widened).
- [x] Tutorial titles longer than the game's 25-cell run: the tail ("ders]") sat higher: the per-frame BE968 offset only covered 25 cells (2026-11-30, checked).
- [ ] Images: command ring (戦闘/攻撃...), formation name (無形の陣), 自動, results screen header and stat badges.
- [x] Shops reached by walking (2026-11-22): Tsuchiura storehouse is map 21,106 (預り所; door with 道 on it, west of the inn, facing west). Warping into a building still spawns in the void. The stick follows the camera, which turns as you walk: steer with a screenshot after each move.

## Shops (2026-11-22)
- [x] **Names from `{0230}`..`{0234}` variables were grid-spaced and cut** (status equipment, Equip screen; storehouse and shop lists likely the same). The layout expands these codes itself (an id in a global -> table entry -> name), so the spacing hook saw no Latin letter and skipped them; then `sub_822BE6C8` re-placed the run on a fixed step, cut at the Japanese length. Fixed in the glue (VarText follows them; a 6C8 hook extends the run and puts the spacing back). Checked in game 2026-11-24: status, Equip, Items, Scrolls. Shop lists fixed and checked 2026-11-24 ({0233}); storehouse checked 2026-11-24.
- [x] Storehouse "Stored Items 1/24" header scrambled ("Stored Im s  t e1／24"): {0210} was read from the wrong slot (0x82C4xxxx, the game's is 0x82C5xxxx), so "Items" was never spaced. Party name "Jiraiya" and the list fine (2026-11-24, checked).
- [ ] Images: storehouse header 預り所 + tabs 持物/巻物/お金; shop header 雑貨 + tabs 買う/売る.
- [ ] 両 after prices and the 所持金 label in the shop money box: Japanese (not in exe_ja.tsv as strings; drawn by the same path or a texture).
- [x] Town compass (北東南西): redrawn N/E/S/W (text/gfx/compass.tsv), checked in game 2026-11-24.
- [x] Shop UI texture (1288x512: brush titles, Buy/Sell, Money/ryo labels): checked in game (Items, Arms).
- [x] Shop buy/sell lists: names ({0233}) spaced and whole, prices in their column (item shop, arms shop; 2026-11-24).
- [x] Typed prompts lost their last mark: the box types one call a character, and a tail with no Latin letter ("？", "．") went to its grid column (col 43 = outside the box, col 16 = "Which will it be      ?"). Fixed in the glue (follows the pen).
- [x] Japanese ruby over English ("M oney" with きんす): the furigana dictionary has 263 readings with a digit prefix (3きんす, 94じらいあ) the redirect didn't recognise, so 金子 -> "Money", 自来也 -> "Jiraiya" etc. got ruby wherever the English appeared. Fixed (redirects 3500 -> 3237); not yet seen in game.
- [x] Storehouse prompt shortened: "Whose {0210} to store or take back?".
- [x] Dialogue name plates: no 9-glyph cap (a space is a blank record, +48 == 1, which stopped the plate spacing); plates now spaced at their scale. The plate graphic is ~310 px: 10 longer names shortened (Inn Daughter, Roving Samurai, Mech Soldier...); map 099's "Masakado and the Fire Clan" left long (test map).
- [x] Furigana dictionary (word/reading pairs in .data) excluded from the table redirect: it put つちうらまち over "Tsuchiura" in dialogue.

## Graphics (2026-11-22)
- [x] UI atlas (tabs, help bar, section banners, badges, formations), name plates, battle atlas: English, checked in game.
- [x] Field menu command list and 所持金/経過時間 panel: baked into the menu frame texture (1080x584); redrawn, checked in game on two boots.
- [x] Battle results screen (Results header, Gained, plates, badges): English, checked in game.
- [ ] Other scene-specific textures (title logo stays as is; NOW LOADING / PRESS START are English already).
- [x] Font for redrawn graphics: EB Garamond (SIL OFL, tools/fonts/).

## Playtest 2026-11-30 (user screenshots, NOTES.md "PLAYTEST FIXES")
- [x] Map labels on province maps overlapped / grid-spaced (checked, map 000).
- [x] Save header 未使用 and 25 more {0110} strings (checked: header).
- [x] Stale layout state across reused windows (save list, shop, battle list): cleared on grid allocation (not reproducible on a fresh boot).
- [x] Number codes {0200}/{0201} in typed lines: inn "A night's stay is 10 ryo." spaced right (checked 2026-12-02); the boatman's fare line itself not seen.
- [x] Battle item list colour on the right column: "Straw Sandals" one colour (checked 2026-12-02, Tsukuba field battle).
- [ ] Place-name banner: grid = English + 2 ("Tsuchiura Castle"); not re-checked.
- [ ] Boat destination choice box: sized from the English options (event opcode 0x113); box is right-anchored. Not seen with the boatman.
- [x] Town arrival signs (kNNN.igb, 108): redrawn in English (text/gfx/signs.tsv); Mito's in-game texture hash matches the offline one.
- [ ] Battle move banner "Charg": frame sized from the English (sub_821D12E8); not seen in game.
- [x] Save confirm play time: "Now 002:16" (checked 2026-12-02, inn save screen).
