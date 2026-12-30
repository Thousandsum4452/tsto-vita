"""check_shaders.py [libCg.so] -- does a real Cg compiler accept every combination of the shaders in src/gfx/shaders.c?

The Vita's own compiler (libshacccg.suprx) only runs on the console. NVIDIA's old one reads nearly the same language and
is part of the Python package panda3d: pip download panda3d, unzip the .whl, and give this script the libCg.so in it
(without an argument it looks for an installed panda3d)."""
import ctypes, glob, os, re, sys

OPTIONS = ["TEXTURE", "VERTEX_COLOUR", "COLOUR", "ALPHA_TEST", "SECOND_TEXTURE", "TEXTURE_IS_ALPHA", "SECOND_IS_ALPHA", "SQUEEZED_PAGES"]


def find_library():
    if len(sys.argv) > 1:
        return sys.argv[1]
    try:
        import panda3d
        return glob.glob(os.path.dirname(panda3d.__file__) + "/libCg.so*")[0]
    except (ImportError, IndexError):
        sys.exit(__doc__)


cg = ctypes.CDLL(find_library())
cg.cgCreateContext.restype = cg.cgCreateProgram.restype = ctypes.c_void_p
cg.cgCreateProgram.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p]
cg.cgGetProfile.argtypes = [ctypes.c_char_p]
cg.cgGetLastListing.restype = ctypes.c_char_p
cg.cgGetLastListing.argtypes = [ctypes.c_void_p]
CG_SOURCE = 4112
context = cg.cgCreateContext()


def compiles(text, profile):
    program = cg.cgCreateProgram(context, CG_SOURCE, text.encode(), cg.cgGetProfile(profile), b"main", None)
    said = (cg.cgGetLastListing(context) or b"").decode("latin1").strip()
    cg.cgGetError()
    return bool(program) and "error" not in said, said


def text_of(name, source):
    lines = re.search(r"static const char %s\[\] =\n(.*?);\n" % name, source, re.S)[1]
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', lines)).replace("\\n", "\n")


source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/gfx/shaders.c")).read()
vertex, fragment = text_of("k_vertex", source), text_of("k_fragment", source)
failed = 0
for what in range(1 << len(OPTIONS)):
    on = [o for i, o in enumerate(OPTIONS) if what >> i & 1]
    if "TEXTURE" in on or "SECOND_TEXTURE" in on:
        on.append("ANY_TEXTURE")
    defines = "".join("#define %s 1\n" % o for o in on)
    for text, profile in (vertex, b"vp40"), (fragment, b"fp40"):
        good, said = compiles(defines + text, profile)
        if not good:
            failed += 1
            print("FAILED with", " ".join(on) or "no option", "\n" + said)
print("%d shaders compiled, %d failed" % (2 << len(OPTIONS), failed))
sys.exit(failed != 0)
