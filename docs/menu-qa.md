# Menu QA (in game, full table, 2026-11-21)

Screens checked from the Tsuchiura save: title, save list, load confirm, field menu, items, scrolls, status, tactics, settings (build/menus4/).

## To fix in text (after the consistency pass)
- [x] Settings list: Music / Controls / Gameplay / Back (checked in game).
- [ ] Status equipment labels 武器：兜：鎧：履物：飾り： at col 0, names drawn from col 3: labels <=3 glyphs ("Wpn", "Hd", "Bdy", "Ft", "Acc") or names overwrite them.
- [ ] Scroll description title: name field 7 cells before "Cost/" (col 7): scroll names <=7 glyphs there (鬼火 "Will-o'-Wisp" cut to "Will-o'"); user field at col 13 is 4 cells: 自/綱/大 -> "J"/"T"/"O" (now "Jiraiya" cut to "Jira").
- [ ] Tactics: 操作 "Control" collides with the cursor of the next field at col 5: <=4 glyphs ("Mode").
- [ ] "（戦闘時）" "(Battle)" at col 17 of the scroll title: shows "(Battl e)"; check width.

## Engine / not text
- [ ] Save confirm "０２番のデータから再開します" and "1段" are composed with sprintf-style formatting (full-width digits), not the expander: format strings never pass a hook. Find the formatter (or hook its callers) to translate the format.
- [ ] Status screen equipment names go through a path without proportional spacing (grid-spaced, wrap into the next row past ~10 glyphs): likely placed glyph by glyph (sub_822BE6C8?); labels now Wpn/Hd/Bdy/Ft/Acc.
- [ ] Some windows are allocated by other routines (settings 10x4, item list 16x30): not widened.
- [ ] Images: command list, tab headers, 所持金/経過時間, badges, name plates.

## Battle (2026-11-21, tools/to_battle.sh)
- [x] Battle messages, command help, enemy names, Attack label: English.
- [x] Tutorial pages: {0210} Y icon line, larger centred titles, previous page leftovers (clear routine widened).
- [ ] Tutorial titles longer than the game's 25-cell run: the tail ("ders]") sits higher; y copy didn't hold (set elsewhere per frame).
- [ ] Images: command ring (戦闘/攻撃...), formation name (無形の陣), 自動, results screen header and stat badges.
- [ ] Shops: warp into buildings spawns outside the walls (spawn comes from the door trigger); shop UI not checked.
- [x] Dialogue name plates: no 9-glyph cap (a space is a blank record, +48 == 1, which stopped the plate spacing); plates now spaced at their scale. The plate graphic is ~310 px: 10 longer names shortened (Inn Daughter, Roving Samurai, Mech Soldier...); map 099's "Masakado and the Fire Clan" left long (test map).
- [x] Furigana dictionary (word/reading pairs in .data) excluded from the table redirect: it put つちうらまち over "Tsuchiura" in dialogue.

## Graphics (2026-11-22)
- [x] UI atlas (tabs, help bar, section banners, badges, formations), name plates, battle atlas: English, checked in game.
- [x] Field menu command list and 所持金/経過時間 panel: baked into the menu frame texture (1080x584); redrawn, checked in game on two boots.
- [x] Battle results screen (Results header, Gained, plates, badges): English, checked in game.
- [ ] Other scene-specific textures (title logo stays as is; NOW LOADING / PRESS START are English already).
- [x] Font for redrawn graphics: EB Garamond (SIL OFL, tools/fonts/).
