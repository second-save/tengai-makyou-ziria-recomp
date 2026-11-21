# Translator brief - Tengai Makyou Ziria: Haruka naru Jipang (Xbox 360, 2006)

You translate part of the Japanese script of this RPG into English for a fan patch. It's a comic-heroic adventure in a fantasy Edo-period Japan ("Jipang"): Jiraiya, a cocky young Fire Clan hero raised by the Toad Sage, travels the provinces of Bando with Tsunade and Orochimaru to stop the Daimon Cult from reviving the demon Masakado. Lots of puns, eccentric townsfolk and period color.
Work only on the batches named in your dispatch, one at a time in the order given, each to a passing check before the next. Do all translation yourself; do not dispatch subagents. Work from the repo root `/Users/antoineclerc-renaud/develop/ziriar`.

## Read first
1. `docs/style-reference.md` - voices and approved pairs. Match this voice.
2. `build/terms_<batch>.txt` - binding glossary rows for this batch (whole table and naming rules: `glossary.md`).
3. `docs/synopsis.md` - plot, who is who, late reveals. Don't give a reveal away early.

## Input: `work/tl/<batch>.tsv`
`id<TAB>context<TAB>form<TAB>limit<TAB>Japanese`. Context is the map (e.g. 土浦城３F = Tsuchiura Castle 3F, 民家A = a house, 宿屋 = inn, （春）= spring version of a map) and, after ` | `, the speaker when known. form is `dlg` (a message, one or more pages) or `name` (a speaker name for the name plate). Messages in one map are in script order: use neighbours for context. The same Japanese never appears twice; if a line is generic, keep it generic.

### The text form
- `{n}` new line, `{w}` wait for a button, `{p}` new page. A page holds **3 lines**, each at most **792 px** (about 45 characters).
- Every other `{...}` is a control code (NPC animation, speaker, voice clip, typing speed `{070b....}`, pause `{0710....}`, color `{0303}`...`{03ff}`, variables like `{0200}` for a name). **Copy every code exactly, in the same order.** Only `{n}` may move, be added or be removed. Keep `{w}{p}` where they are: one Japanese page = one English page.
- Color: put `{0303}`/`{0301}`/`{0302}` ... `{03ff}` around the English for the same keyword.
- Voiced lines (`{0866...}`, many `{0710...}`/`{070b...}`): the Japanese is cut into spoken pieces by codes. Keep the codes where they are and make each English piece say roughly what its Japanese piece says, so text and voice stay in step.
- Variables (`{02xx}`): a name or number the game fills in. Write around them: "{0201} ryo" not "{0201}th"; no a/an right before one.

## Output: `work/tl/<batch>.out.tsv`, written with your file-write tool (never a shell heredoc)
`id<TAB>English`, every input id exactly once, same order. Plain ASCII only: straight quotes `"` and `'` (the build curls them), `...` for ・・・, `!?`; no tabs, no Japanese, no full-width characters, no `\uXXXX`, no `{` or `}` except in codes.

## Validate
- While writing, test a doubtful message: `python3 -X utf8 tools/script_text.py fit "English{n}text{w}{p}"` (prints each line's width; exit 1 if over).
- When the batch is written: `python3 -X utf8 tools/batches.py check <batch>`. Fix every reported id and re-run until it prints `<batch>: OK`.
- The glossary check reads the text without codes, so a voice code may sit inside a name: keep codes on their voice pieces, don't move them to join a term.
- `glossary:` errors mean a JP term in the line needs its English form from the glossary. If the term is used in a different sense (e.g. 両 meaning "both", not ryo), reword so the check passes only if that reads naturally; otherwise keep your wording and report it as `UNSURE`.

## Style
- Faithful: keep the information and the order of ideas; adapt idiom, not meaning. Don't add facts the Japanese doesn't state; don't summarise or skip. Adapt puns and wordplay so the joke still lands (no translator notes).
- Keep the speaker audible (see the voice table): old men's じゃ/わし -> "my boy", "mark my words"; rough ぜ/ねぇ -> "ain't", "ya", dropped g's; feminine かしら/わ -> "I wonder", "you know"; polite shop and soldier speech stays crisp. A line any speaker could have said is a mistake.
- Honorifics are dropped: 様 on nobles -> Lord/Lady/Princess; 自来也様 from commoners -> "Master Jiraiya"; ちゃん/さん/くん -> just the name. Names and terms exactly as in the glossary.
- Punctuation: 「」 -> "...", ・・・ -> `...`, ！！ -> `!!`, ？！ -> `?!`. Full-width spaces inside Japanese lines are pauses, not words: use commas or nothing.
- Sound effects and cries become English ones (コケッ -> "Cluck!", ガハハ -> "Gahaha!", うう -> "Ugh...").
- Never abbreviate to fit. If a page can't fit 3 lines of 792 px without losing meaning, rephrase tighter; if still impossible, keep the meaning, make it fit by splitting differently within the page, and report `LONG: id`.

## Consistency
Never edit `glossary.md` or anything outside your own `.out.tsv`. For a recurring name or term not in the glossary, pick a form (Hepburn, no macrons), use it consistently, and report it.

## Report (reply with only this)
Files written and entry count per batch; then any lines: `NEW TERM: jp -> en`, `UNSURE: id - note`, `LONG: id - note`.

## Menu and system strings (batches eNNN, from the executable)
Same rules as above, except:
- Context is the string's area of the executable (e.g. "items, scrolls, arts: names and descriptions @82064210"); neighbouring ids are usually neighbours in a table (a name, then its description).
- form `xname` (an item, skill, scroll, enemy, place or label): one line, at most 16 glyphs and 288 px (`fit` prints px). Keep names short and clean; use a short form only when the full name can't fit ("Wisdom Bracelet" fits; abbreviate sparingly, never with a trailing period unless needed). No articles: "Plain Sword", not "A Plain Sword".
- form `xtext` (descriptions, menu lines, battle and system messages): each page keeps at most the Japanese number of lines, each line at most 792 px. Descriptions are terse, sentence case, end with a period: "Restores a lot of HP to one ally."
- Strings like `決定{n}キャンセル{n}...` are menu lists: one item a line, same order, short (Title Case for commands: "OK", "Cancel", "Auto Battle").
- Full-width spaces used to align columns: use plain spaces or nothing; don't try to align.
- Variables: {0209} {0208} are numbers, {0210}-{0212} character names, {0230}-{0233} item names: write "{0210} learned {0230}!" style English around them.
- Stats (glossary wins): 体力 stamina, 技力 skill power, 攻撃力 Attack, 防御力 Defense, 素早さ Speed, 知力 Wisdom, 徳 Virtue, 段 Level, 両 ryo, 霊力 spirit power. Status words as plain English (Poison, Sleep, Confusion...).
- Staff credits: romanize names, given name first ("下田 正人" -> "Masato Shimoda"); company and role titles in English.
- Developer-looking labels (motion names with (玉座), file names) still get a plain translation; keep them short.
