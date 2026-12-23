"""taihen_stubs.py EXPORTS_YML OUT_YML -- the stub description vita-libs-gen needs for taiHEN, from its
exports.yml, without building taiHEN itself. The NIDs follow vita-toolchain's rule for version-1 and syscall
libraries (vita-export-parse.c): the first four bytes of SHA-256 of the name, big-endian. Checked against the
imports of a 0.1.4 build made with the released libtaihen_stub (taiGetModuleInfo 0xA5899384 and others)."""
import hashlib
import sys


def nid(name):
    return "0x%08X" % int.from_bytes(hashlib.sha256(name.encode()).digest()[:4], "big")


libs, cur, in_funcs = {}, None, False
for line in open(sys.argv[1]):
    s = line.rstrip("\n")
    if not s.strip() or s.strip().startswith("#"):
        continue
    indent = len(s) - len(s.lstrip())
    t = s.strip()
    if indent == 4 and t.endswith(":"):
        cur = t[:-1]
        libs[cur] = {"syscall": False, "functions": []}
        in_funcs = False
    elif cur and indent == 6 and t.startswith("syscall:"):
        libs[cur]["syscall"] = t.split(":", 1)[1].strip() == "true"
    elif cur and indent == 6 and t == "functions:":
        in_funcs = True
    elif cur and in_funcs and t.startswith("- "):
        libs[cur]["functions"].append(t[2:].strip())
    elif indent <= 6:
        in_funcs = False

out = ["modules:", "  taihen:", "    nid: 0x00000000", "    libraries:"]
for name, lib in libs.items():
    out += ["      %s:" % name, "        nid: %s" % nid(name), "        kernel: %s" % ("false" if lib["syscall"] else "true"),
            "        functions:"]
    out += ["          %s: %s" % (f, nid(f)) for f in lib["functions"]]
open(sys.argv[2], "w").write("\n".join(out) + "\n")
print("%d libraries, %d functions" % (len(libs), sum(len(l["functions"]) for l in libs.values())))
