#!/usr/bin/env python3
"""What a frame would cost on a Vita, function by function with all they call, from what bench/cost/vita_tree.c counted.

    python3 bench/cost/tree.py TREE_FILE DATA PROGRAM FRAMES [--from PLACE] [--least MS] [--deep N] [--all]

DATA: the bench's data folder of that run, PROGRAM: OUT/run_game, FRAMES: how many frames were counted. --from 0x111b0bc: only below that function
(all its places in the tree together). --all: no tree but a list, every function with all it calls, wherever it was called from; with --own by what it takes itself."""
import argparse, collections, struct
from names import names, seconds

a = argparse.ArgumentParser()
for x in ("tree", "data", "program"): a.add_argument(x)
a.add_argument("frames", type=int)
a.add_argument("--from", dest="top", type=lambda x: int(x, 0))
a.add_argument("--least", type=float, default=1.0)
a.add_argument("--deep", type=int, default=30)
a.add_argument("--all", action="store_true")
a.add_argument("--own", action="store_true")
a = a.parse_args()
place_name = names(a.data, a.program)
known = {}
nodes = list(struct.iter_unpack("<4I3Q", open(a.tree, "rb").read()))


def name(i):
    p = nodes[i][1]
    if p not in known: known[p] = place_name(p) if i > 1 else "(above)"
    return known[p]


own = [seconds(*n[4:]) * 1000 / a.frames for n in nodes]
not_on_the_vita = set()                                                        # the bench's own check of every address the graphics get
for i in range(2, len(nodes)):
    if name(i) == "ours gpu_memory_ok" or nodes[i][0] in not_on_the_vita: not_on_the_vita.add(i); own[i] = 0.0
whole = own[:]
for i in range(len(nodes) - 1, 1, -1): whole[nodes[i][0]] += whole[i]        # (a node always comes after its parent)
below = collections.defaultdict(list)
for i in range(2, len(nodes)): below[nodes[i][0]].append(i)


def show(places, depth):                                                       # places in the tree that are the same function, called the same way
    ms = sum(whole[i] for i in places)
    if ms < a.least or depth > a.deep: return
    print("%s%.2f  (own %.2f, %.1f calls)  %s" % ("  " * depth, ms, sum(own[i] for i in places), sum(nodes[i][2] for i in places) / a.frames, name(places[0])))
    groups = collections.defaultdict(list)
    for i in places:
        for k in below[i]: groups[name(k)].append(k)
    for g in sorted(groups.values(), key=lambda g: -sum(whole[i] for i in g)): show(g, depth + 1)


print("a frame: %.1f ms" % sum(own))
if a.all:
    total, outer = collections.defaultdict(float), collections.defaultdict(lambda: [0.0, 0])
    top = "game 0x%07x" % a.top if a.top else None
    stack, seek = ([], [1]) if top else ([(1, frozenset())], [])
    while seek:
        i = seek.pop()
        if name(i) == top: stack.append((i, frozenset()))
        else: seek += below[i]
    while stack:
        i, above = stack.pop()
        n = name(i)
        outer[n][1] += nodes[i][2]
        total[n] += own[i]
        if n not in above: outer[n][0] += whole[i]; above = above | {n}
        stack += [(k, above) for k in below[i]]
    for n, (ms, calls) in sorted(outer.items(), key=lambda x: -(total[x[0]] if a.own else x[1][0])):
        if (total[n] if a.own else ms) >= a.least: print("%7.2f  own %6.2f  %8.1f calls  %s" % (ms, total[n], calls / a.frames, n))
elif a.top:
    n = "game 0x%07x" % a.top
    hit, stack = [], [1]
    while stack:
        i = stack.pop()
        if name(i) == n: hit.append(i)
        else: stack += below[i]
    if hit: show(hit, 0)
else: show([1], 0)
