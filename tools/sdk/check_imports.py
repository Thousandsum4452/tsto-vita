"""check_imports.py NEW.elf OLD_DECOMPRESSED_EBOOT -- lists the system functions NEW.elf imports (from its
.vitalink.fstubs/.vstubs sections: flags, library NID, function NID) and says which of them the old build
(0.1.4's eboot.bin, its segments decompressed) also imports. A function in neither the old build nor the
expected new ones would point at a stub library built wrong (a NID the console does not know)."""
import struct
import sys
from elftools.elf.elffile import ELFFile

new = ELFFile(open(sys.argv[1], "rb"))
old = open(sys.argv[2], "rb").read()
old_words = set(struct.unpack_from("<%dI" % (len(old) // 4), old[: len(old) // 4 * 4]))
# also unaligned positions: the old import tables are word aligned, but be generous
for off in (1, 2, 3):
    b = old[off:]
    old_words |= set(struct.unpack_from("<%dI" % (len(b) // 4), b[: len(b) // 4 * 4]))

symtab = new.get_section_by_name(".symtab")
names = {}
if symtab:
    for s in symtab.iter_symbols():
        if s["st_shndx"] not in ("SHN_UNDEF", "SHN_ABS") and s.name:
            names[(s["st_shndx"], s["st_value"])] = s.name

libs = {}
for idx, sec in enumerate(new.iter_sections()):
    if not (sec.name.startswith(".vitalink.fstubs") or sec.name.startswith(".vitalink.vstubs")):
        continue
    lib = sec.name.split(".", 3)[-1]
    data = sec.data()
    for off in range(0, len(data) - 11, 16 if len(data) % 16 == 0 else 12):
        flags, libnid, fnid = struct.unpack_from("<III", data, off)
        name = names.get((idx, sec["sh_addr"] + off), "?")
        libs.setdefault((lib, libnid), []).append((fnid, name))

total = known = 0
unknown = []
for (lib, libnid), funcs in sorted(libs.items()):
    lib_known = libnid in old_words
    for fnid, name in funcs:
        total += 1
        if fnid in old_words and lib_known:
            known += 1
        else:
            unknown.append("%s (lib 0x%08X%s) %s 0x%08X" % (lib, libnid, "" if lib_known else ", library new", name, fnid))
print("%d imported functions, %d also in the old build" % (total, known))
for u in unknown:
    print("  new: " + u)
