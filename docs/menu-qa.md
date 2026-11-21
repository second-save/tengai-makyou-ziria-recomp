# Menu QA (in game, full table, 2026-11-21)

Screens checked from the Tsuchiura save: title, save list, load confirm, field menu, items, scrolls, status, tactics, settings (build/menus4/).

## To fix in text (after the consistency pass)
- [ ] Settings list (10x4 grid, not widened): <=10 glyphs: "Music", "Controls", "Gameplay", "Back" (now "Music Settings"... cut).
- [ ] Status equipment labels 武器：兜：鎧：履物：飾り： at col 0, names drawn from col 3: labels <=3 glyphs ("Wpn", "Hd", "Bdy", "Ft", "Acc") or names overwrite them.
- [ ] Scroll description title: name field 7 cells before "Cost/" (col 7): scroll names <=7 glyphs there (鬼火 "Will-o'-Wisp" cut to "Will-o'"); user field at col 13 is 4 cells: 自/綱/大 -> "J"/"T"/"O" (now "Jiraiya" cut to "Jira").
- [ ] Tactics: 操作 "Control" collides with the cursor of the next field at col 5: <=4 glyphs ("Mode").
- [ ] "（戦闘時）" "(Battle)" at col 17 of the scroll title: shows "(Battl e)"; check width.

## Engine / not text
- [ ] Save confirm "０２番のデータから再開します" and "1段" are composed with sprintf-style formatting (full-width digits), not the expander: format strings never pass a hook. Find the formatter (or hook its callers) to translate the format.
- [ ] Status screen equipment names go through a path without proportional spacing (grid-spaced, overflow).
- [ ] Some windows are allocated by other routines (settings 10x4, item list 16x30): not widened.
- [ ] Images: command list, tab headers, 所持金/経過時間, badges, name plates.
