"""The banner for GitHub (1280 x 640) in the hands B and E of rough.py. WIDE=2048 python3 banner.py FREDOKA-FONT OUT-FOLDER"""
import math, random, sys
import numpy as np
import rough as r
from rough import again, even, grain, hatch, mask, polys, shaky, strokes, W, S
from PIL import Image
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from shapely import affinity
from shapely.geometry import Polygon, box as sbox
from shapely.ops import unary_union
r.X, r.Y, r.R = 468, 520, 392; r.CLOUDS = ((1330, 215, 118), (1850, 330, 150), (820, 330, 112), (40, 190, 120))
font = TTFont(sys.argv[1]); font = instantiateVariableFont(font, {a.axisTag: {'wght': 700}.get(a.axisTag, a.defaultValue) for a in font['fvar'].axes}) if 'fvar' in font else font
glyphs, names = font.getGlyphSet(), font.getBestCmap(); EM = font['head'].unitsPerEm
def glyph(ch):
    pen = DecomposingRecordingPen(glyphs); glyphs[names[ord(ch)]].draw(pen); rings = []; q = []
    for op, a in pen.value:
        if op == 'moveTo': q = [a[0]]
        elif op == 'lineTo': q.append(a[0])
        elif op == 'qCurveTo':
            pts = list(a); p0 = q[-1]
            for i in range(len(pts) - 1):
                c = pts[i]; e = pts[i + 1] if i == len(pts) - 2 else ((c[0] + pts[i + 1][0]) / 2, (c[1] + pts[i + 1][1]) / 2)
                q += [((1 - t) ** 2 * p0[0] + 2 * t * (1 - t) * c[0] + t * t * e[0], (1 - t) ** 2 * p0[1] + 2 * t * (1 - t) * c[1] + t * t * e[1]) for t in (k / 8 for k in range(1, 9))]; p0 = e
        elif op == 'curveTo':
            p0 = q[-1]; b, c, e = a; q += [tuple((1 - t) ** 3 * p0[k] + 3 * t * (1 - t) ** 2 * b[k] + 3 * t * t * (1 - t) * c[k] + t ** 3 * e[k] for k in (0, 1)) for t in (k / 10 for k in range(1, 11))]
        elif len(q) > 2: rings.append((sum(x * y2 - x2 * y for (x, y), (x2, y2) in zip(q, q[1:] + q[:1])), Polygon(q).buffer(0)))
    if not rings: return Polygon(), glyphs[names[ord(ch)]].width
    way = max(rings, key=lambda k: k[1].area)[0]              # holes run the other way round
    g = unary_union([k for a, k in rings if a * way > 0]).difference(unary_union([k for a, k in rings if a * way < 0]))
    return g, glyphs[names[ord(ch)]].width
def word(text, x0, y, width, bounce=0, turn=0, space=0, seed=1):
    """the letters as shapes, as wide together as asked for, each a little crooked"""
    x, out, rr = 0, [], random.Random(seed)
    for ch in text:
        g, w = glyph(ch)
        if not g.is_empty: out.append((affinity.translate(g, x, 0)))
        x += w + space * EM
    k = width / (out[-1].bounds[2] - out[0].bounds[0]); x = out[0].bounds[0]; res = []
    for g in out:
        g = affinity.translate(affinity.scale(g, k, -k, origin=(0, 0)), x0 - x * k, y + rr.uniform(-bounce, bounce)); g = affinity.rotate(g, rr.uniform(-turn, turn), origin='centroid')
        res.append(g)
    return res
def crook(g, amp, seed): return unary_union([Polygon(shaky(even(p.exterior.coords[:-1], 5), amp, seed + i, 12), [shaky(even(h.coords[:-1], 5), amp * .7, seed + 9 + i, 10) for h in p.interiors]).buffer(0) for i, p in enumerate(polys(g))])
def rings(gs): return [even(q.coords[:-1]) for g in gs for p in polys(g) for q in (p.exterior, *p.interiors)]
TITLE = [crook(g.buffer(7), 2.0, 40 + i) for i, g in enumerate(word('TSTO Vita', 950, 590, 1000, 9, 2.6, .035, 5))]
LINE = 'Simpsons Tapped Out offline for Vita'

def town(seed, x=640):
    """roofs along the bottom: (shape, what it is)"""
    q = random.Random(seed); out = []
    while x < W + 100:
        w, h = q.uniform(120, 175), q.uniform(74, 104); y = 940 + q.uniform(-16, 16); wall = sbox(x, y, x + w, S + 40); flat = q.random() < .22
        roof = Polygon([(x - 16, y + 4), (x + w * .18, y - h * .72), (x + w * .82, y - h * .72), (x + w + 16, y + 4)]) if not flat else sbox(x - 12, y - 24, x + w + 12, y + 4)
        if not flat: out.append((sbox(x + w * .62, y - h * 1.02, x + w * .74, y - h * .5), 'chimney'))
        out += [(wall, 'wall'), (roof, 'roof')]
        for k in range(2): out.append((sbox(x + w * (.17 + .42 * k), y + 24, x + w * (.40 + .42 * k), y + 62), 'window'))
        x += w + q.uniform(24, 70)
    return [(crook(g, 2, i * 7), k, i) for i, (g, k) in enumerate(out)]
HILL = Polygon([(-60, S + 60)] + [(x, 915 - 34 * math.sin(x / 260) - 16 * math.sin(x / 97)) for x in range(-60, W + 80, 20)] + [(W + 80, S + 60)])

def b_behind(p, G):
    c = {'wall': ('9a5f9e', 'b3699a', '7f5597'), 'roof': ('4d3277', '6b3a78', '40306f'), 'chimney': ('6b3a78',) * 3, 'window': ('ffe08a', 'ffd070', '5b3f7e')}
    p.lay(mask(HILL), '7c4a86')
    for l in again([list(HILL.exterior.coords)[1:-3]], 5, 3, 9, False): p.lay(grain(strokes([l], 11, 3, .7), 4, .3), '1d1218')
    for g, k, i in town(4):
        if k == 'window' : o = (4, 3)
        else: o = (-4, 3)
        p.lay(mask(g, *o) if k == 'window' else mask(g), c[k][(i * 5) % 3]); p.lay(grain(strokes(again(rings([g]), 3, i, 9), 9 if k != 'window' else 7, i, .7), 4, .3), '1d1218')
def b_title(p, G):
    t = unary_union(TITLE); block = unary_union([affinity.translate(t.buffer(7), k * .75, k) for k in range(0, 31, 5)]); p.lay(mask(crook(block, 1.5, 9)), '1d1218')
    p.lay(mask(t, -4, 3), 'f6cf47'); low = unary_union([g.difference(affinity.translate(g, -9, -15)) for g in TITLE]); p.lay(mask(low, -3, 2), 'dd9a33'); p.lay(mask(unary_union([g.buffer(-13).difference(affinity.translate(g.buffer(-13), 6, 8)) for g in TITLE])), 'fff0b0')
    for k, (w, a) in enumerate(((10, 2.2), (5, 4.5))): p.lay(grain(strokes(again(rings(TITLE), a, k + 60, 12), w, k + 60, .7), 4, .3), '1d1218')
def b_front(p, G):
    b_title(p, G); s = unary_union(word(LINE, 942, 722, 1000, 1.2, 1.2, .012, 3)); p.lay(mask(crook(s.buffer(9.5), 1, 5)), '1d1218'); p.lay(mask(s.buffer(1.2)), 'fbeed6')
def e_behind(p, G, pr, dots):
    paper = lambda g: p.lay(mask(g), 'efe3c4'); c = {'wall': ('f7e0a0', 'f3b6a0', 'bfe0dc'), 'roof': ('d9503f', '3f86b8', 'c9803a'), 'chimney': ('d9503f',) * 3, 'window': ('ffd93a', 'ffd93a', '56bce4')}
    pen = lambda ls, w, s: p.darken(grain(strokes(ls, w, s, .8), 5, .35), '1b1418')
    low = sbox(0, 480 if W == 2048 else S, W, S).difference(G['whole']); y = np.mgrid[0:S, 0:W][0]; pr(low, 'fbc94e', .92, dots(35, 21, .10 + .72 * np.clip((y - 500) / 380, 0, 1)), 3, 2)
    paper(HILL); pr(HILL, '86b85a'); pr(HILL, '4f8a4a', .9, dots(35, 19, .30)); pen(again([list(HILL.exterior.coords)[1:-3]], 5, 3, 9, False), 11, 3)
    for g, k, i in town(4):
        paper(g); pr(g, c[k][(i * 5) % 3], dx=5, dy=4)
        if k == 'wall': pen(hatch(g.intersection(affinity.translate(sbox(*g.bounds), (g.bounds[2] - g.bounds[0]) * .74, 0)).buffer(-3), 62, 15, 3, i), 5, i)
        pen(again(rings([g]), 3, i, 9), 9 if k != 'window' else 7, i)
def e_title(p, G, pr, dots, pen):
    paper = lambda g: p.lay(mask(g), 'efe3c4'); t = unary_union(TITLE); K = '1b1418'
    block = crook(unary_union([affinity.translate(t.buffer(7), k * .75, k) for k in range(0, 31, 5)]), 1.5, 9); paper(block.buffer(9)); p.lay(mask(block) * (.93 + .07 * r.TOOTH), K)
    paper(t); pr(t, 'ffd62e', dx=4, dy=3); yy = np.mgrid[0:S, 0:W][0]; m = mask(t, 4, 3) * dots(35, 15, .06 + .56 * np.clip((yy - 455) / 150, 0, 1)); p.darken(m * .92, 'ee5a3a'); pen(again(rings(TITLE), 2.2, 60, 12), 9, 60); pen(again(rings(TITLE), 5, 61, 12), 5, 61)
def e_front(p, G, pr, dots, pen):
    paper = lambda g: p.lay(mask(g), 'efe3c4'); K = '1b1418'
    for g in G['crumbs']: paper(g); pr(g, 'eeb35c', dx=4); pen(again(rings([g]), 2.6, 6, 7), 8, 6)
    e_title(p, G, pr, dots, pen); cap = Polygon(shaky(even([(912, 668), (1972, 656), (1980, 760), (920, 768)]), 4, 8, 20)).buffer(0); p.lay(mask(cap, 12, 13), K); paper(cap); pr(cap, 'fff0b4', dx=0, dy=0); pen(again(rings([cap]), 3, 70, 18), 9, 70); pen(again(rings([cap]), 6, 71, 18), 4, 71)
    s = affinity.rotate(unary_union(word(LINE, 950, 730, 985, 1.2, 1.2, .012, 3)), -.55, origin=(1446, 712)); p.darken(mask(s.buffer(.8)) * (.9 + .1 * r.TOOTH), K)
    frame = sbox(-9, -9, W + 9, S + 9).difference(crook(sbox(24, 24, W - 24, S - 24), 2.5, 77)); paper(frame); pen(again([even([(24, 24), (W - 24, 24), (W - 24, S - 24), (24, S - 24)])], 3, 78, 30), 13, 78)

def small(im):
    """256 colours, also for what is seldom (a few sprinkles): each colour counts by the square root of how often it is there"""
    a = np.asarray(im).reshape(-1, 3); k = (a >> 3).astype(np.int64) @ np.array([1024, 32, 1]); n = np.bincount(k, minlength=32768); p = 1 / n[k] ** .62; p /= p.sum()
    few = a[np.random.default_rng(1).choice(len(a), 262144, p=p)].reshape(512, 512, 3); pal = Image.fromarray(few).quantize(256, Image.MEDIANCUT, kmeans=4)
    return im.quantize(palette=pal, dither=Image.FLOYDSTEINBERG)
if __name__ == '__main__':
  for name, f, crooked, behind, front in (('B', r.b_season, 9, b_behind, b_front), ('E', r.e_comic, 7, e_behind, e_front)):
      G = r.make(crooked); a = f(G, r.outlines(G), behind, front); a[:, :5] = a[:, 5:6]; a[:, -5:] = a[:, -6:-5]; small(Image.fromarray(np.clip(a, 0, 255).astype('uint8')).resize((1280, 640), Image.LANCZOS)).save(f'{sys.argv[2]}/banner-{name}.png', optimize=True)
