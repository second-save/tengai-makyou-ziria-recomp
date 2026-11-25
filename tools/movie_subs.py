#!/usr/bin/env python3
"""Build game:\\ziria_subs.tsv (movie subtitles) from text/movies.tsv.

text/movies.tsv columns: movie (as in the game's movie table: movie_001,
movie_OP), start s, end s, Japanese heard, English. "\\n" in English breaks
the line; a leading "^" shows the cue at the top of the screen (for
captions of on-screen titles). The end time may be left at the speech end: cues are held long
enough to read, up to just before the next one.

usage: movie_subs.py text/movies.tsv GAME_DIR/ziria_subs.tsv
"""
import sys

MAX_LINE = 52   # characters per line at the overlay's size, 16:9 window
MAX_LINES = 2
READ_RATE = 17  # characters per second
MIN_SHOW = 1.2
GAP = 0.08


def load(path):
    cues = []
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.rstrip("\n")
        if not line or line.startswith("#"):
            continue
        movie, start, end, _ja, en = line.split("\t")
        cues.append((movie, float(start), float(end), en, n))
    return cues


def check(cues):
    errors = []
    for i, (movie, start, end, en, n) in enumerate(cues):
        lines = en.split("\\n")
        if not en.strip():
            errors.append(f"line {n}: no English")
        if len(lines) > MAX_LINES or max(map(len, lines)) > MAX_LINE:
            errors.append(f"line {n}: over {MAX_LINES}x{MAX_LINE}: {en}")
        if end <= start:
            errors.append(f"line {n}: ends before it starts")
        if i and cues[i - 1][0] == movie and cues[i - 1][1] >= start:
            errors.append(f"line {n}: not after the previous cue")
    return errors


def timed(cues):
    out = []
    for i, (movie, start, end, en, _) in enumerate(cues):
        chars = len(en.replace("\\n", " "))
        end = max(end, start + max(MIN_SHOW, chars / READ_RATE))
        if i + 1 < len(cues) and cues[i + 1][0] == movie:
            end = min(end, cues[i + 1][1] - GAP)
        out.append((movie, start, end, en))
    return out


if __name__ == "__main__":
    cues = load(sys.argv[1])
    errors = check(cues)
    if errors:
        sys.exit("\n".join(errors))
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as f:
        for movie, start, end, en in timed(cues):
            f.write(f"{movie}\t{start:.2f}\t{end:.2f}\t{en}\n")
    print(f"{len(cues)} cues, {len({c[0] for c in cues})} movies")
