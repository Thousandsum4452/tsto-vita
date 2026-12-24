"""Names for places in the bench's program: the game's functions have none, they are given by their place in libscorpio-neon.so."""
import bisect, re, struct, subprocess

HZ, INSTRUCTION, FIRST, SECOND = 444e6, 1.2, 20, 180      # cycles: an instruction, a miss of the first cache, of the second (estimates)


def names(data, program):
    """data: the bench's data folder of that run, program: OUT/run_game. Gives a function place -> name."""
    lib = open(data + "/lib/libscorpio-neon.so", "rb").read()
    table, = struct.unpack_from("<I", lib, 32); count, names = struct.unpack_from("<HH", lib, 48)
    sections = [struct.unpack_from("<10I", lib, table + 40 * i) for i in range(count)]
    starts = []                                                # every function has a line in the table for exceptions
    for s in sections:
        if s[1] == 0x70000001:                                 # SHT_ARM_EXIDX
            for i in range(s[5] // 8):
                x = struct.unpack_from("<I", lib, s[4] + 8 * i)[0] & 0x7fffffff
                starts.append((s[3] + 8 * i + (x - 0x80000000 if x & 0x40000000 else x)) & 0xffffffff)
    starts = sorted(set(starts))
    log = open(data + "/log.txt", errors="replace").read()
    base = {m[1]: int(m[2], 16) for m in re.finditer(r"\[loader\] (\S+\.so) at (0x[0-9a-f]+)", log)}
    ours = sorted((int(l.split()[0], 16) & ~1, l.split()[2]) for l in subprocess.run(["arm-linux-gnueabihf-nm", program], capture_output=True, text=True).stdout.split("\n")
                  if len(l.split()) == 3 and l.split()[1] in "tT" and not l.split()[2].startswith("$"))
    at = int(re.search(r"^main is at (0x[0-9a-f]+)", open(data + "/run.out", errors="replace").read(), re.M)[1], 16) & ~1
    shift = at - dict((n, a) for a, n in ours)["main"]
    libc = sorted((int(l.split()[0], 16) & ~1, l.split()[2].split("@")[0]) for l in subprocess.run(["arm-linux-gnueabihf-nm", "-D", "--defined-only", "/usr/arm-linux-gnueabihf/lib/libc.so.6"],
                  capture_output=True, text=True).stdout.split("\n") if len(l.split()) == 3 and l.split()[1] in "tTwWi")
    found = re.search(r"^strlen is at (0x[0-9a-f]+)", open(data + "/run.out", errors="replace").read(), re.M)
    libc_at = (int(found[1], 16) & ~1) - dict((n, a) for a, n in libc)["strlen"] if found else None


    def name(pc):
        for lib_name, b in sorted(base.items(), key=lambda x: -x[1]):
            if b <= pc < b + 0x1d00000:
                if "scorpio" not in lib_name: return lib_name
                return "game 0x%07x" % starts[bisect.bisect(starts, pc - b) - 1]
        own = pc - shift
        if ours[0][0] <= own < ours[-1][0] + 4096: return "ours " + ours[bisect.bisect(ours, (own, "~")) - 1][1]
        if libc_at and libc_at <= pc < libc_at + 0x180000: return "libc " + libc[bisect.bisect(libc, (pc - libc_at, "~")) - 1][1]
        return "the C library"
    return name


def seconds(instructions, first, second):
    return (instructions * INSTRUCTION + first * FIRST + second * SECOND) / HZ
