#!/usr/bin/env python3
"""Draws what is on the card that asks about the missions (src/ui/card.c), and packs it into ui/card.bin, which src/ui/draw.c reads.

    python3 tools/ui/make_card.py FREDOKA_FONT [ui/card.bin]

"helper": a to-do list with a face, twice, one after the other: worried, and glad. "head": the words of HEADS in large letters, one after the other. All of
it is an own design: nothing in it comes from the game or the show. The file is one as make_ui.py makes them.
"""
import math, os, struct, sys, zlib
import cairocffi as cairo
from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

INK = (0.07, 0.06, 0.10)
HEADS = ("Oops!", "All fixed!", "Fix missions")
HELPER, HEAD = (232, 300), (420, 84)


def rgb(h): return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))


def surface(size):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, *size); c = cairo.Context(s)
    c.set_line_join(cairo.LINE_JOIN_ROUND); c.set_line_cap(cairo.LINE_CAP_ROUND)
    return s, c


def fill(c, col, line=5.5):
    c.set_source_rgb(*rgb(col)); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(line); c.stroke()


def limb(c, points, col, width=11):
    for w, paint in ((width + 9, INK), (width, rgb(col))):
        c.move_to(*points[0]); c.curve_to(*points[1], *points[2], *points[3]); c.set_source_rgb(*paint); c.set_line_width(w); c.stroke()


def burst(c, x, y, big, small, n, col):
    for k in range(2 * n):
        a, r = k * math.pi / n + .1, small if k % 2 else big
        c.line_to(x + math.cos(a) * r, y + math.sin(a) * r)
    c.close_path(); c.set_source_rgb(*rgb(col)); c.fill()


def wrench(c, x, y, turn, k=1.0):
    c.save(); c.translate(x, y); c.rotate(turn); c.scale(k, k)
    c.move_to(-8, 34); c.line_to(-8, -20); c.curve_to(-24, -28, -25, -50, -11, -60); c.line_to(-9, -42); c.line_to(0, -36); c.line_to(9, -42); c.line_to(11, -60)
    c.curve_to(25, -50, 24, -28, 8, -20); c.line_to(8, 34); c.curve_to(8, 46, -8, 46, -8, 34); c.close_path(); fill(c, "b9c6d6", 5)
    c.move_to(-2, 30); c.line_to(-2, -12); c.set_source_rgba(1, 1, 1, .75); c.set_line_width(3.5); c.stroke()
    c.restore()


def glove(c, x, y):
    c.arc(x, y, 14, 0, 7); fill(c, "ffffff", 5)


def helper(glad):
    s, c = surface(HELPER)
    burst(c, 116, 146, 114, 92, 16, "ffe27a" if glad else "ffd0a8")
    burst(c, 116, 146, 92, 74, 16, "fff3c4" if glad else "ffe6d0")
    # legs and shoes
    for side in (-1, 1):
        x = 116 + side * 24
        limb(c, ((x, 232), (x, 246), (x + side * 2, 256), (x + side * 3, 268)), "4a7bd0")
        c.save(); c.translate(x + side * 11, 276); c.scale(1, .55); c.arc(0, 0, 21, 0, 7); c.restore(); fill(c, "e8534a")
    # the arm behind it
    if glad: limb(c, ((172, 150), (196, 150), (206, 124), (202, 100)), "4a7bd0")
    else: limb(c, ((172, 158), (200, 164), (206, 184), (196, 206)), "4a7bd0")
    # the sheet, on its board
    c.save(); c.translate(116, 140); c.rotate(-.05 if glad else .05)
    def sheet(x, y, w, h, bend):
        c.new_path(); c.move_to(x + 12, y); c.curve_to(x + w * .4, y - bend, x + w * .6, y + bend, x + w - 12, y); c.curve_to(x + w, y, x + w, y + 4, x + w, y + 14)
        c.curve_to(x + w + bend, y + h * .4, x + w - bend, y + h * .7, x + w, y + h - 14); c.curve_to(x + w, y + h, x + w - 6, y + h, x + w - 14, y + h)
        c.curve_to(x + w * .6, y + h + bend, x + w * .4, y + h - bend, x + 14, y + h); c.curve_to(x, y + h, x, y + h - 6, x, y + h - 14)
        c.curve_to(x - bend, y + h * .7, x + bend, y + h * .4, x, y + 14); c.curve_to(x, y, x + 4, y, x + 12, y); c.close_path()
    sheet(-67, -92, 134, 188, 3); fill(c, "3fb8a6", 6.5)
    sheet(-55, -76, 110, 160, 2); fill(c, "fffdf2", 4.5)
    # its clip
    c.new_path(); c.move_to(-26, -78); c.line_to(-22, -98); c.line_to(-10, -100); c.curve_to(-10, -116, 10, -116, 10, -100); c.line_to(22, -98); c.line_to(26, -78); c.close_path(); fill(c, "ffb52e", 5)
    # what is on it
    for i in range(3):
        y = 22 + i * 20
        c.rectangle(-43, y - 7, 13, 13); c.set_source_rgb(1, 1, 1); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(3); c.stroke()
        c.move_to(-20, y); c.line_to((38, 26, 34)[i], y); c.set_source_rgb(*rgb("b8bfd0")); c.set_line_width(6); c.stroke()
        c.set_line_width(5)
        if glad: c.move_to(-43, y - 2); c.line_to(-37, y + 5); c.line_to(-26, y - 12); c.set_source_rgb(*rgb("27a844")); c.stroke()
        elif i: c.move_to(-42, y - 6); c.line_to(-31, y + 5); c.move_to(-31, y - 6); c.line_to(-42, y + 5); c.set_source_rgb(*rgb("e03a34")); c.stroke()
    # the face
    for side in (-1, 1):
        c.save(); c.translate(side * 19, -38); c.scale(.86, 1); c.arc(0, 0, 18, 0, 7); c.restore(); c.set_source_rgb(1, 1, 1); c.fill_preserve(); c.set_source_rgb(*INK); c.set_line_width(4.5); c.stroke()
        c.arc(side * 19 + (0 if glad else 4), -38 + (-2 if glad else 5), 6, 0, 7); c.set_source_rgb(*INK); c.fill()
        c.arc(side * 19 + (2 if glad else 6), -38 + (-5 if glad else 2), 2, 0, 7); c.set_source_rgb(1, 1, 1); c.fill()
        c.set_source_rgb(*INK); c.set_line_width(5)
        if glad: c.arc(side * 20, -56, 13, 3.6, 5.8)
        else: c.move_to(side * 8, -65); c.line_to(side * 32, -57)
        c.stroke()
    if glad:
        c.move_to(-24, -12); c.curve_to(-12, -7, 12, -7, 24, -12); c.curve_to(20, 12, -20, 12, -24, -12); c.close_path(); fill(c, "b3262e", 4.5)
        c.save(); c.move_to(-24, -12); c.curve_to(-12, -7, 12, -7, 24, -12); c.curve_to(20, 12, -20, 12, -24, -12); c.clip(); c.save(); c.translate(0, 9); c.scale(1, .6); c.arc(0, 0, 13, 0, 7); c.restore(); c.set_source_rgb(*rgb("ff8d94")); c.fill(); c.restore()
    else:
        c.move_to(-20, 4); c.curve_to(-12, -12, -4, 4, 2, -5); c.curve_to(8, -12, 14, -2, 20, 2); c.set_source_rgb(*INK); c.set_line_width(5); c.stroke()
        for x, y in ((50, -74), (62, -50)):               # it sweats
            c.move_to(x, y - 9); c.curve_to(x + 9, y + 3, x + 6, y + 10, x, y + 10); c.curve_to(x - 6, y + 10, x - 9, y + 3, x, y - 9); c.close_path(); fill(c, "8fd4ff", 3.5)
    c.restore()
    # the arm in front, and what it holds
    if glad:
        limb(c, ((60, 164), (34, 170), (22, 150), (34, 132)), "4a7bd0"); wrench(c, 34, 104, -.32, .95); glove(c, 36, 126)
        glove(c, 202, 92); limb(c, ((203, 82), (203, 78), (204, 74), (204, 72)), "ffffff", 8)
        for x, y, r in ((214, 40, 11), (22, 30, 9), (196, 18, 6)):
            for k in range(8): a = k * math.pi / 4; q = r if k % 2 == 0 else r * .36; c.line_to(x + math.cos(a) * q, y + math.sin(a) * q)
            c.close_path(); fill(c, "ffffff", 3)
    else:
        glove(c, 196, 208)
        limb(c, ((60, 160), (36, 166), (26, 186), (34, 202)), "4a7bd0"); wrench(c, 32, 214, 2.86, .9); glove(c, 34, 204)
    return s


class Outline(BasePen):
    def __init__(self, glyphs, c, k): super().__init__(glyphs); self.c, self.k = c, k
    def _moveTo(self, p): self.c.move_to(p[0] * self.k, -p[1] * self.k)
    def _lineTo(self, p): self.c.line_to(p[0] * self.k, -p[1] * self.k)
    def _curveToOne(self, a, b, p): self.c.curve_to(*(v for q in (a, b, p) for v in (q[0] * self.k, -q[1] * self.k)))
    def _closePath(self): self.c.close_path()


def heading(font, text, size=62):
    """Each letter dances a little; white to yellow, a thick line, a shadow."""
    s, c = surface(HEAD)
    glyphs, names = font.getGlyphSet(), font.getBestCmap()
    k = size / font["head"].unitsPerEm
    while sum(glyphs[names[ord(ch)]].width for ch in text) * k > HEAD[0] - 26: k *= .97
    for paint in ("shadow", "line", "letters"):
        at = 12
        for i, ch in enumerate(text):
            g = glyphs[names[ord(ch)]]
            c.save(); c.translate(at + (3 if paint == "shadow" else 0), 60 + (i % 2) * -4 + (5 if paint == "shadow" else 0)); c.rotate((-.05, .04, -.02, .06)[i % 4])
            c.new_path(); g.draw(Outline(glyphs, c, k))
            if paint == "letters":
                p = cairo.LinearGradient(0, -size * .7, 0, 4); p.add_color_stop_rgb(0, *rgb("fff6b0")); p.add_color_stop_rgb(1, *rgb("ffc21f")); c.set_source(p); c.fill()
            else: c.set_source_rgb(*INK); c.set_line_width(12); c.stroke_preserve(); c.fill()
            c.restore(); at += g.width * k
    return s


def rgba(s):
    d = bytes(s.get_data()); px = bytearray(d); px[0::4], px[2::4] = d[2::4], d[0::4]
    return bytes(px)


def main():
    out = sys.argv[2] if len(sys.argv) > 2 else "ui/card.bin"
    f = TTFont(sys.argv[1]); instantiateVariableFont(f, {"wght": 700, "wdth": 100}, inplace=True)
    helpers, heads = [helper(False), helper(True)], [heading(f, t) for t in HEADS]
    parts = [(b"helper", *HELPER, b"".join(map(rgba, helpers))), (b"head", *HEAD, b"".join(map(rgba, heads)))]
    raw = struct.pack("<I", len(parts)) + b"".join(struct.pack("<8s3I", *p[:3], len(p[3])) + p[3] for p in parts)
    open(out, "wb").write(b"TSTOui02" + struct.pack("<I", len(raw)) + zlib.compress(raw, 9))
    print(out, os.path.getsize(out), "bytes;", len(raw), "unpacked")
    if os.environ.get("PNG"):
        s, c = surface((900, 340)); c.set_source_rgb(*rgb("7cc4ee")); c.paint()
        for i, h in enumerate(helpers): c.set_source_surface(h, i * 236, 20); c.paint()
        for i, h in enumerate(heads): c.set_source_surface(h, 480, 10 + i * 100); c.paint()
        s.write_to_png(os.environ["PNG"])


main()
