# Translation reviewer brief - Tengai Makyou Ziria: Haruka naru Jipang

You review part of a JP->English fan translation. Read-only: no edits, no git, no subagents.
Mechanical validity (ids, control codes, ASCII, line width, glossary spellings) is already enforced by
`tools/batches.py check`: judge translation quality. Return the report as your final message.

## Inputs (paths in your dispatch)
- Pairs file: `>> id | context (map | speaker) | JP` then the English on the next line. Codes in `{...}` are
  control codes (`{n}` newline, `{w}{p}` page break; the rest are animation, voice and timing codes): ignore them
  unless English and Japanese pieces between voice codes clearly say different things. Read ALL of it, in passes.
- `glossary.md` (policy at the top), `docs/style-reference.md` (voices), `docs/synopsis.md` (plot, late reveals).

## Judge
- Accuracy: mistranslation, omission, addition, wrong speaker or addressee, reversed meaning. Quote the JP and say
  what it means.
- Consistency: glossary names and terms; how characters address each other stays stable.
- Voice: old-man じゃ/のう/わし, rough ぜ/ねぇ, feminine かしら/わ, polite shop and soldier speech, Hoteimaru's
  broken English, cultists' zeal. A line flattened into neutral English is Important. Jokes and puns must land.
- Naturalness: would an English reader stumble? Stock phrases that read badly ("Item GET!").
- Reveals: nothing given away earlier than the Japanese does (see the synopsis).
- Speaker labels in the context can be wrong (they come from a guessed name table): judge by the line.

## Report
### Issues
#### Critical (meaning reversed, wrong speaker, broken variable grammar)
#### Important (clear mistranslation, glossary inconsistency, a voice flattened, a dead joke)
#### Minor (style; deferred to a polish pass)
Each: `id - JP gist - problem - suggested EN` (suggested EN in the same text form, codes kept, plain ASCII).
### Assessment
Approved | Needs fixes - one sentence why.
