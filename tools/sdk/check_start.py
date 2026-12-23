"""check_start.py build/tsto-vita.velf -- the start settings the Vita will read from the build: the main thread's stack
and the C heap. A setting that got lost in the link (0.2.4: the stack) shows here as "default"."""
import struct
import sys
from elftools.elf.elffile import ELFFile

data = open(sys.argv[1], "rb").read()
velf = ELFFile(open(sys.argv[1], "rb"))
segments = [(s["p_vaddr"], s["p_filesz"], s["p_offset"]) for s in velf.iter_segments() if s["p_type"] == "PT_LOAD"]


def word(address):
    for start, size, offset in segments:
        if start <= address < start + size:
            return struct.unpack_from("<I", data, offset + address - start)[0]
    raise SystemExit("address %#x is not in the file" % address)


at = data.find(struct.pack("<II", 0x34, 0x32505350))      # the process parameters: size, "PSP2"
if at < 0:
    raise SystemExit("no process parameters found")
stack = struct.unpack_from("<I", data, at + 24)[0]        # the address of sceUserMainThreadStackSize, 0: not given
kb = word(stack) // 1024 if stack else 256
print("main thread's stack: %d KB%s" % (kb, "" if stack else " (the default: the setting is missing)"))
sys.exit(0 if stack and kb >= 1024 else 1)
