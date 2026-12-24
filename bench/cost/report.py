#!/usr/bin/env python3
"""The functions that would cost the most on a Vita, from what bench/cost/vita_cost.c counted.

    python3 bench/cost/report.py COST_FILE DATA PROGRAM [LINES]        DATA: the bench's data folder of that run, PROGRAM: OUT/run_game

The game's functions have no names: they are given by their place in libscorpio-neon.so, as in the comments of src/game."""
import collections, struct, sys
from names import names, seconds

cost_file, data, program = sys.argv[1:4]
lines = int(sys.argv[4]) if len(sys.argv) > 4 else 40
name = names(data, program)

total = collections.defaultdict(lambda: [0, 0, 0])
for pc, n, first, second in struct.iter_unpack("<4Q", open(cost_file, "rb").read()):
    t = total[name(pc)]; t[0] += n; t[1] += first; t[2] += second
print("in all %.1f s" % sum(seconds(*t) for t in total.values()))
for k, t in sorted(total.items(), key=lambda x: -seconds(*x[1]))[:lines]:
    print("%6.2f s  %7.1f M instructions  %6.2f M not in the first cache  %6.2f M not in the second  %s" % (seconds(*t), t[0] / 1e6, t[1] / 1e6, t[2] / 1e6, k))
