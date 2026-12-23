#!/usr/bin/env python3
"""Who holds the memory: the HOLDS lines in DATA/run.out (bench/run.sh with GUARD=1, then "holds" by remote control), with names.

  python3 bench/holds.py DATA PROGRAM [HOW MANY]

PROGRAM is the bench's program (.../run_game_guard_gpu). First what our own code holds by function, then the most of all, with who called.
Places in the game are given as their place in libscorpio (0x...).
"""
import bisect, collections, re, subprocess, sys

data, program, most = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 40
rows = [l.split(" ", 2) for l in subprocess.run(["arm-linux-gnueabihf-nm", "-n", "--defined-only", program], capture_output=True, text=True).stdout.splitlines()]
names = [(int(r[0], 16) & ~1, r[2]) for r in rows if len(r) == 3 and r[1] in "tTwW" and not r[2].startswith("$")]
lines = [l for l in open(data + "/run.out", errors="replace") if l.startswith("HOLDS")]
last = max(i for i, l in enumerate(lines) if " asked for in " in l)
print(lines[last].strip()[6:])
BASE = 0x400000                                  # where qemu puts the program
def name(word):
    if word.startswith("libscorpio-neon.so+"): return word[19:]
    a = int(word, 16) - BASE
    return names[bisect.bisect(names, (a, "~")) - 1][1] if names[0][0] <= a < names[-1][0] + 4096 else word
ours, table = collections.Counter(), []
for l in lines[last + 1:]:
    m = re.match(r"HOLDS +(\d+) KB +(\d+) blocks: (.*)", l)
    if not m: continue
    by = [name(w) for w in m[3].split() if re.match(r"0x[0-9a-f]+$|libscorpio-neon.so\+", w)]
    table.append((int(m[1]), int(m[2]), by))
    if by and not by[0].startswith("bx_"): ours[by[0]] += int(m[1])
print("our own code: %.1f MB" % (sum(ours.values()) / 1024))
for k, v in ours.most_common(25): print("  %7d KB  %s" % (v, k))
print("the most of all:")
for kb, n, by in table[:most]: print("  %7d KB %7d blocks  %s" % (kb, n, " < ".join(by)))
