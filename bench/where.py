#!/usr/bin/env python3
"""Where the time went, from DATA/where.bin (bench/run.sh with WHERE=1).

  python3 bench/where.py DATA PROGRAM [--from S] [--to S] [--tree | --own | --all] [--least PERCENT]

PROGRAM is the bench's program (.../run_game_where_gpu). The game's functions have no names: they are given as their place in
libscorpio (0x...), which is how the source speaks of them. --all: with everything they call (default); --own:
the function itself; --tree: who calls whom. Seconds count from the start of the game's library.
"""
import argparse, bisect, collections, mmap, os, struct, subprocess

WORDS = 4096
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("data"); ap.add_argument("program")
ap.add_argument("--from", dest="a", type=float, default=0); ap.add_argument("--to", dest="b", type=float, default=1e9)
ap.add_argument("--tree", action="store_true"); ap.add_argument("--own", action="store_true"); ap.add_argument("--all", action="store_true")
ap.add_argument("--least", type=float, default=2)
o = ap.parse_args()

lib = next(os.path.join(p, "libscorpio-neon.so") for p, _, f in os.walk(o.data) if "libscorpio-neon.so" in f)
elf = open(lib, "rb").read()
shoff, = struct.unpack_from("<I", elf, 32)
count, names = struct.unpack_from("<HH", elf, 48)
sections = [struct.unpack_from("<10I", elf, shoff + 40 * i) for i in range(count)]
def section(name):
    base = sections[names][4]
    return next(s for s in sections if elf[base + s[0]:elf.index(b"\0", base + s[0])].decode() == name)
unwind, text = section(".ARM.exidx"), section(".text")
starts = set()                                  # every function has a line in the table for exceptions
for i in range(unwind[5] // 8):
    x = struct.unpack_from("<I", elf, unwind[4] + 8 * i)[0] & 0x7fffffff
    starts.add((unwind[3] + 8 * i + (x - 0x80000000 if x & 0x40000000 else x)) & 0xffffffff)
starts = sorted(starts)

def symbols(path, *more):
    out = subprocess.run(["arm-linux-gnueabihf-nm", "-n", "--defined-only", *more, path], capture_output=True, text=True).stdout
    rows = (l.split(" ", 2) for l in out.splitlines())
    return [(int(r[0], 16) & ~1, r[2][:50]) for r in rows if len(r) == 3 and r[1] in "tTwWi" and not r[2].startswith("$")]
with open(os.path.join(o.data, "where.bin"), "rb") as f: raw = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
at = {l.split()[0]: int(l.split()[1], 16) for l in raw[:WORDS].split(b"\0")[0].decode().splitlines()}
ours, libc = symbols(o.program), symbols("/usr/arm-linux-gnueabihf/lib/libc.so.6", "-D")
shift = (at["main"] & ~1) - next(a for a, n in ours if n == "where_start")
game, cbase = at["libscorpio-neon.so"], at.get("libc", 0xf0000000)
def name(p):
    if game <= p < game + 0x1c00000: return "%#x" % starts[bisect.bisect(starts, p - game) - 1]
    if cbase <= p < cbase + 0x180000: return "libc " + libc[bisect.bisect(libc, (p - cbase, "~")) - 1][1]
    if ours[0][0] <= p - shift < ours[-1][0] + 0x1000: return "OUR " + ours[bisect.bisect(ours, (p - shift, "~")) - 1][1]
    return "?"
lift = text[4] - text[3]
def returns(p):                                 # does this look like a place a call comes back to?
    v = p - game
    if not text[3] + 4 <= v < text[3] + text[5] or v & 3: return False
    w, = struct.unpack_from("<I", elf, v - 4 + lift)
    return w >> 24 & 0xf == 0xb or w >> 25 == 0x7d or w & 0x0ffffff0 == 0x012fff30
def chain(m):                                   # the callers, by the game's frame pointers, the nearest first
    sp, stack, out, i = m[3], m[4:], [], 0
    n = len(stack)
    while i < n - 1 and not (sp + 4 * i < stack[i] < sp + 4 * n and returns(stack[i + 1])): i += 1
    while i < n - 1 and game <= stack[i + 1] < game + 0x1c00000:
        out.append(name(stack[i + 1] - 4))
        if not sp + 4 * i < stack[i] < sp + 4 * (n - 1): break
        i = (stack[i] - sp) // 4
    return out

# (the file grows by 3 MB a second: only what is asked for is read, one moment after the other)
def time_of(i): return struct.unpack_from("<I", raw, WORDS + 4 * WORDS * i)[0]
def moments():
    for i in range(first, end): yield struct.unpack_from("<%dI" % WORDS, raw, WORDS + 4 * WORDS * i)
count = (len(raw) - WORDS) // (4 * WORDS)
first = bisect.bisect_left(range(count), o.a * 1000, key=time_of)
end = bisect.bisect_left(range(count), o.b * 1000, key=time_of)
total = end - first
print("%d moments between %.1f and %.1f s" % (total, o.a, min(o.b, time_of(count - 1) / 1000 if count else 0)))
if o.tree:
    root = [0, {}]
    for m in moments():
        t = root
        for k in chain(m)[::-1] + ["= " + name(m[1])]:
            t = t[1].setdefault(k, [0, {}]); t[0] += 1
    def show(t, depth):
        for k, c in sorted(t[1].items(), key=lambda x: -x[1][0]):
            if 100 * c[0] / total < o.least: continue
            line = [k]
            while len(big := [(q, v) for q, v in c[1].items() if v[0] >= .97 * c[0]]) == 1: line.append(big[0][0]); c = big[0][1]
            print("%s%5.1f%% %s" % ("  " * depth, 100 * c[0] / total, " > ".join(line[-9:]))); show(c, depth + 1)
    show(root, 0)
else:
    seen = collections.Counter()
    for m in moments(): seen.update({name(m[1])} if o.own else {name(m[1]), *chain(m)})
    for k, v in seen.most_common():
        if 100 * v / total >= o.least: print("%5.1f%% %s" % (100 * v / total, k))
