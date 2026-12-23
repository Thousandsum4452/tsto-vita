#!/usr/bin/env python3
"""Draws the menu's music player, its letters and the Vita's buttons, and packs them into ui/ui.bin (what src/ui/draw.c reads).

    python3 tools/ui/make_ui.py FREDOKA_FONT [ui/ui.bin]

The font is Fredoka (SIL Open Font License, ui/OFL.txt): https://github.com/google/fonts, ofl/fredoka. Needs cairocffi, fonttools
and Pillow. Everything else is drawn here: an own design, nothing in it comes from the game, the show or a maker of players.

The buttons: grey, with a thick black line, light letters and coloured signs.
SELECT and START have the shape they have on a Vita. Their numbers in texts are in src/ui/draw.h, in the order of KEYS.

ui.bin: "TSTOui02", then one zlib stream of  u32 count, count x { char name[8]; u32 width, height, bytes; data }.
  "player", "pointer"  width * height premultiplied A8B8G8R8 pixels: the player, with an empty screen; the pointer in the town
  "big", "small"       letters 32 to 126: width = letters, height = height of a line;
                       for each u16 place, u8 width, u8 step; then the rows of all of them, 8 bits a pixel, side by side
  "keybig", "keysml"   the buttons, to go with those letters: the same, but A8B8G8R8 pixels
"""
import io, math, os, struct, sys, tempfile, zlib
import cairocffi as cairo
from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from PIL import Image, ImageDraw, ImageFont

W, H = 820, 474                       # the player as it is drawn here,
SCALE, ABOVE = .87, 122               # and in the file: smaller, with room above it for the cable, which goes up out of the picture
SCREEN = (44, 58, 548, 366)           # x, y, width, height of its screen
KNOB = (706, 210, 88)                 # middle and radius
INK = (0.07, 0.06, 0.10)
KEYS = ("square", "triangle", "cross", "circle", "pad", "L", "R", "left stick", "right stick", "SELECT", "START")


def rgb(h): return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))


def rounded(c, x, y, w, h, r):
    c.new_sub_path()
    c.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    c.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    c.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    c.arc(x + r, y + r, r, math.pi, 1.5 * math.pi)
    c.close_path()


def body(c, x, y, w, h):
    """A box as a hand would draw it: the sides bulge a little, no two corners are the same."""
    c.new_path()
    c.move_to(x + 46, y + 4)
    c.curve_to(x + w * .3, y - 3, x + w * .7, y - 1, x + w - 52, y + 3)
    c.curve_to(x + w - 14, y + 4, x + w + 1, y + 22, x + w, y + 56)
    c.curve_to(x + w + 6, y + h * .4, x + w + 3, y + h * .7, x + w - 2, y + h - 54)
    c.curve_to(x + w - 2, y + h - 16, x + w - 20, y + h, x + w - 58, y + h - 1)
    c.curve_to(x + w * .7, y + h + 4, x + w * .3, y + h + 5, x + 54, y + h)
    c.curve_to(x + 16, y + h, x + 1, y + h - 18, x, y + h - 52)
    c.curve_to(x - 4, y + h * .7, x - 4, y + h * .3, x + 1, y + 50)
    c.curve_to(x + 2, y + 18, x + 14, y + 5, x + 46, y + 4)
    c.close_path()


def draw_player():
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, round(W * SCALE), round(H * SCALE) + ABOVE)
    c = cairo.Context(s)
    c.translate(0, ABOVE)
    c.scale(SCALE, SCALE)
    c.set_line_join(cairo.LINE_JOIN_ROUND)
    c.set_line_cap(cairo.LINE_CAP_ROUND)
    # the cable of its headphones, out of the top
    for width, col in ((17, INK), (9, rgb("ff8a3c"))):
        c.move_to(676, 40)
        c.curve_to(668, -14, 706, -26, 732, -40)
        c.curve_to(780, -66, 742, -104, 716, -112)
        c.curve_to(690, -120, 690, -140, 700, -170)
        c.set_source_rgb(*col); c.set_line_width(width); c.stroke()
    rounded(c, 660, 24, 32, 26, 6); c.set_source_rgb(*rgb("4a4e63")); c.fill_preserve()
    c.set_source_rgb(*INK); c.set_line_width(5); c.stroke()
    # the keys on its top
    for x in (90, 148):
        rounded(c, x, 27, 44, 20, 7); c.set_source_rgb(*rgb("ffc94a")); c.fill_preserve()
        c.set_source_rgb(*INK); c.set_line_width(5); c.stroke()
    # the body
    bx, by, bw, bh = 10, 36, W - 20, H - 44
    body(c, bx, by, bw, bh); c.set_source_rgb(*rgb("8fc7e8")); c.fill()
    c.save(); body(c, bx, by, bw, bh); c.clip()
    c.set_source_rgb(*rgb("6fabd3")); c.move_to(0, H); c.line_to(0, H - 26)
    c.curve_to(W * .3, H - 40, W * .7, H - 20, W - 34, H - 34); c.curve_to(W - 22, H - 80, W - 26, 120, W - 22, 30)
    c.line_to(W, 30); c.line_to(W, H); c.close_path(); c.fill()
    c.set_source_rgba(1, 1, 1, .55); c.set_line_width(7)
    c.move_to(30, 96); c.curve_to(29, 66, 34, 56, 62, 53); c.stroke()
    c.restore()
    body(c, bx, by, bw, bh); c.set_source_rgb(*INK); c.set_line_width(6); c.stroke()
    # the screen, in a frame
    x, y, w, h = SCREEN
    rounded(c, x - 15, y - 1, w + 30, h + 28, 24); c.set_source_rgb(*rgb("3c4260")); c.fill_preserve()
    c.set_source_rgb(*INK); c.set_line_width(5); c.stroke()
    rounded(c, x, y + 13, w, h, 9); c.set_source_rgb(*rgb("eef6fb")); c.fill()
    # the knob
    kx, ky, kr = KNOB
    c.arc(kx + 5, ky + 7, kr + 1, 0, 7); c.set_source_rgba(*INK, .28); c.fill()
    c.arc(kx, ky, kr, 0, 7); c.set_source_rgb(*rgb("ff9d4d")); c.fill()
    c.save(); c.arc(kx, ky, kr, 0, 7); c.clip()
    c.set_source_rgb(*rgb("e67c2c")); c.arc(kx, ky, kr + 30, 0, 7); c.arc_negative(kx - 7, ky - 9, kr - 3, 7, 0)
    c.set_fill_rule(cairo.FILL_RULE_EVEN_ODD); c.fill(); c.restore()
    c.set_fill_rule(cairo.FILL_RULE_WINDING)
    for k in range(24):                                   # its grip
        a = k * math.pi / 12 + .13
        c.move_to(kx + math.cos(a) * (kr - 11), ky + math.sin(a) * (kr - 11)); c.line_to(kx + math.cos(a) * (kr - 4), ky + math.sin(a) * (kr - 4))
    c.set_source_rgba(*INK, .5); c.set_line_width(3.4); c.stroke()
    c.arc(kx, ky, kr, 0, 7); c.set_source_rgb(*INK); c.set_line_width(5.5); c.stroke()
    for d in (-1, 1):                                     # up and down
        c.move_to(kx, ky + d * 65); c.line_to(kx - 17, ky + d * 43); c.line_to(kx + 17, ky + d * 43); c.close_path()
        c.set_source_rgb(*rgb("fff3df")); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(4); c.stroke()
    c.arc(kx, ky, 31, 0, 7); c.set_source_rgb(*rgb("2f86e0")); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(5); c.stroke()
    c.arc(kx - 5, ky - 6, 17, 3.4, 4.9); c.set_source_rgba(1, 1, 1, .8); c.set_line_width(5); c.stroke()
    # a little house, and what it is called
    hx, hy = 645, 346
    c.move_to(hx - 4, hy + 2); c.line_to(hx + 20, hy - 20); c.line_to(hx + 44, hy + 2); c.line_to(hx + 38, hy + 2); c.line_to(hx + 38, hy + 26)
    c.line_to(hx + 2, hy + 26); c.line_to(hx + 2, hy + 2); c.close_path()
    c.set_source_rgb(*rgb("fff3df")); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(4.5); c.stroke()
    c.rectangle(hx + 15, hy + 9, 11, 17); c.set_source_rgb(*rgb("e6602c")); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(3.4); c.stroke()
    # where the sound comes out
    for r in range(3):
        for k in range(8 - r % 2):
            c.arc(636 + k * 20 + (r % 2) * 10, 400 + r * 17, 5, 0, 7); c.set_source_rgb(*rgb("33415f")); c.fill()
    return s


# ---- the Vita's buttons -------------------------------------------------------------------------------------------------
GREY, SHADE, LIGHT, BLACK = rgb("656970"), rgb("43484d"), rgb("ececf0"), (0, 0, 0)
SIGNS = {"triangle": rgb("41cabd"), "square": rgb("ff6eb4"), "circle": rgb("ff7a3c"), "cross": rgb("a3bff0")}


class Outline(BasePen):
    """The outlines of a font's letters, as a path."""
    def __init__(self, glyphs, c, x, y, k): super().__init__(glyphs); self.c, self.x, self.y, self.k = c, x, y, k
    def at(self, p): return self.x + p[0] * self.k, self.y - p[1] * self.k
    def _moveTo(self, p): self.c.move_to(*self.at(p))
    def _lineTo(self, p): self.c.line_to(*self.at(p))
    def _curveToOne(self, a, b, p): self.c.curve_to(*self.at(a), *self.at(b), *self.at(p))
    def _closePath(self): self.c.close_path()


def word_width(font, text, size, apart=0):
    glyphs, names = font.getGlyphSet(), font.getBestCmap()
    return sum(glyphs[names[ord(ch)]].width for ch in text) * size / font["head"].unitsPerEm + apart * (len(text) - 1)


def word(c, font, text, x, y, size, line, apart=0, fill=LIGHT):
    """Light letters with a black line around them; x: their middle, y: what they stand on."""
    glyphs, names, k = font.getGlyphSet(), font.getBestCmap(), size / font["head"].unitsPerEm
    for paint in ("line", "letters"):
        at = x - word_width(font, text, size, apart) / 2
        for ch in text:
            g = glyphs[names[ord(ch)]]
            c.new_path(); g.draw(Outline(glyphs, c, at, y, k)); at += g.width * k + apart
            if paint == "line": c.set_source_rgb(*BLACK); c.set_line_width(line * 2); c.stroke()
            else: c.set_source_rgb(*fill); c.fill()


def key(name, s, font):
    """One button, s pixels high: (surface, width)."""
    long = name in ("SELECT", "START")
    wide = word_width(font, name, .47 * s, .035 * s) + .16 * s if long else 1.3 * s if name in "LR" else s
    out = cairo.ImageSurface(cairo.FORMAT_ARGB32, round(wide), s)
    c = cairo.Context(out)
    c.set_line_join(cairo.LINE_JOIN_ROUND); c.set_line_cap(cairo.LINE_CAP_ROUND)
    o, m = max(1.7, .062 * s), s / 2                      # the black line; the middle

    def body(): c.set_source_rgb(*GREY); c.fill_preserve(); c.set_source_rgb(*BLACK); c.set_line_width(o); c.stroke()

    if name == "pad":
        w, end, shoulder, tip = .16 * s, m - o / 2 - .2, .21 * s, .075 * s
        for k in range(4):
            c.save(); c.translate(m, m); c.rotate(k * math.pi / 2)
            c.move_to(-w, -end); c.line_to(w, -end); c.line_to(w, -shoulder - .02 * s); c.line_to(0, -tip); c.line_to(-w, -shoulder - .02 * s); c.close_path()
            body(); c.restore()
    elif name in SIGNS:
        c.arc(m, m, m - o / 2 - .2, 0, 7); body()
        for width, col in ((.20 * s, SHADE), (.115 * s, SIGNS[name])):
            c.new_path()
            if name == "triangle": c.move_to(m, m - .235 * s); c.line_to(m + .235 * s, m + .165 * s); c.line_to(m - .235 * s, m + .165 * s); c.close_path()
            elif name == "square": c.rectangle(m - .19 * s, m - .19 * s, .38 * s, .38 * s)
            elif name == "circle": c.arc(m, m, .225 * s, 0, 7)
            else:
                for d in (-1, 1): c.move_to(m - .18 * s, m - d * .18 * s); c.line_to(m + .18 * s, m + d * .18 * s)
            c.set_source_rgb(*col); c.set_line_width(width); c.stroke()
    elif name.endswith("stick"):
        c.arc(m, m, m - o / 2 - .2, 0, 7); body()
        c.arc(m, m, .36 * s, 0, 7); c.set_source_rgba(*SHADE, .8); c.set_line_width(.045 * s); c.stroke()
        word(c, font, name[0].upper(), m, m + .205 * s, .58 * s, .055 * s)
    elif not long:                                        # the outer corner is round, as on the console
        x, y, w, h, big, small = o / 2 + .2, .12 * s, wide - o - .4, .76 * s, .34 * s, .1 * s
        a, b = (big, small) if name == "L" else (small, big)
        c.new_sub_path()
        c.arc(x + w - b, y + b, b, -math.pi / 2, 0); c.arc(x + w - small, y + h - small, small, 0, math.pi / 2)
        c.arc(x + small, y + h - small, small, math.pi / 2, math.pi); c.arc(x + a, y + a, a, math.pi, 1.5 * math.pi); c.close_path(); body()
        word(c, font, name, wide / 2, m + .215 * s, .62 * s, .055 * s)
    else:
        w, h = 1.05 * s, .36 * s
        rounded(c, (wide - w) / 2, s - h - o / 2 - .2, w, h, h / 2); body()
        word(c, font, name, wide / 2, .44 * s, .47 * s, .055 * s, .035 * s)
    return out


def rgba(s):                              # cairo has blue first, the Vita's screen red
    d = bytes(s.get_data()); px = bytearray(d); px[0::4], px[2::4] = d[2::4], d[0::4]
    return bytes(px)


def keys(font, size):
    table, strips, at = b"", [], 0
    for name in KEYS:
        s = key(name, size, font); w = s.get_width()
        table += struct.pack("<HBB", at, w, w); at += w; strips.append((s, w))
    rows = [b"".join(rgba(s)[y * s.get_stride():y * s.get_stride() + w * 4] for s, w in strips) for y in range(size)]
    return len(KEYS), size, table + b"".join(rows)


def pointer(size=44):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size); c = cairo.Context(s); m = size / 2
    c.set_line_cap(cairo.LINE_CAP_ROUND)
    for width, col in ((8.5, BLACK), (4.2, (1, 1, 1))):
        c.set_source_rgb(*col); c.set_line_width(width)
        c.arc(m, m, 10.5, 0, 7); c.stroke()
        for k in range(4):
            a = k * math.pi / 2; c.move_to(m + math.cos(a) * 14.5, m + math.sin(a) * 14.5); c.line_to(m + math.cos(a) * 17, m + math.sin(a) * 17); c.stroke()
    c.arc(m, m, 3.6, 0, 7); c.set_source_rgb(*BLACK); c.fill(); c.arc(m, m, 2.1, 0, 7); c.set_source_rgb(*rgb("ffd23f")); c.fill()
    return s


def still(font, weight):
    f = TTFont(font); instantiateVariableFont(f, {"wght": weight, "wdth": 100}, inplace=True)
    t = tempfile.NamedTemporaryFile(suffix=".ttf", delete=False); f.save(t.name); return t.name


def letters(font, weight, size, line):
    f = ImageFont.truetype(still(font, weight), size)
    up, down = f.getmetrics(); base = (line - (up + down)) // 2 + up
    table, strips, at = b"", [], 0
    for i in range(32, 127):
        ch = chr(i)
        step = round(f.getlength(ch)); w = max(step + 2, 1); m = Image.new("L", (w, line)); ImageDraw.Draw(m).text((1, base), ch, font=f, fill=255, anchor="ls")
        table += struct.pack("<HBB", at, w, step); at += w; strips.append(m)
    whole = Image.new("L", (at, line)); x = 0
    for m in strips: whole.paste(m, (x, 0)); x += m.width
    return len(strips), line, table + whole.tobytes()


def main():
    font, out = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "ui/ui.bin"
    s = draw_player(); p = pointer()
    parts = [(b"player", s.get_width(), s.get_height(), rgba(s)), (b"pointer", p.get_width(), p.get_height(), rgba(p))]
    x, y, w, h = SCREEN; kx, ky, kr = KNOB
    print("in player.c: SCREEN_X %d, _Y %d, _W %d, _H %d; KNOB_X %d, _Y %d, _R %d" % tuple(round(v) for v in
          (x * SCALE, ABOVE + (y + 13) * SCALE, w * SCALE, h * SCALE, kx * SCALE, ABOVE + ky * SCALE, kr * SCALE)))
    n, line, data = letters(font, 600, 25, 34); parts.append((b"big", n, line, data))
    n, line, data = letters(font, 550, 17, 24); parts.append((b"small", n, line, data))
    bold = TTFont(still(font, 700))
    for name, size in ((b"keybig", 36), (b"keysml", 28)): parts.append((name, *keys(bold, size)))
    raw = struct.pack("<I", len(parts)) + b"".join(struct.pack("<8s3I", *p[:3], len(p[3])) + p[3] for p in parts)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    open(out, "wb").write(b"TSTOui02" + struct.pack("<I", len(raw)) + zlib.compress(raw, 9))
    print(out, os.path.getsize(out), "bytes;", len(raw), "unpacked")
    if os.environ.get("PNG"): s.write_to_png(os.environ["PNG"])
    if os.environ.get("KEYS_PNG"):                        # all buttons in one large picture, to look at
        big = [key(k, 150, bold) for k in KEYS]; sheet = cairo.ImageSurface(cairo.FORMAT_ARGB32, 1000, 520); c = cairo.Context(sheet)
        c.set_source_rgb(.93, .96, .98); c.paint(); x = y = 20
        for b in big:
            if x + b.get_width() > 990: x, y = 20, y + 168
            c.set_source_surface(b, x, y); c.paint(); x += b.get_width() + 18
        sheet.write_to_png(os.environ["KEYS_PNG"])


main()
