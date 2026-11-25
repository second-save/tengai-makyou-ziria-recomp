#!/usr/bin/env python3
import movie_subs as m

c = [("movie_001", 1.0, 1.2, "Short.", 1), ("movie_001", 1.5, 2.0, "x" * 60, 2),
     ("movie_002", 0.5, 0.6, "^Title", 3)]
assert m.check(c) == ["line 2: over 2x52: " + "x" * 60]
t = m.timed(c)
assert t[0][2] == 1.5 - m.GAP                     # held to read, cut before the next cue
assert abs(t[2][2] - (0.5 + m.MIN_SHOW)) < 1e-9   # last cue of a movie keeps its minimum
assert m.check([("a", 2.0, 3.0, "A", 1), ("a", 2.0, 3.0, "B", 2)]) == [
    "line 2: not after the previous cue"]
print("ok")
