"""The bitten donut in five rough hands. The shapes are the same, only what draws them differs: pencils, markers, a dry pen. rough.py OUT-FOLDER"""
import math, os, random, sys
import cairocffi as cairo
import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import gaussian_filter, zoom
from shapely import affinity
from shapely.geometry import Polygon, Point, box as sbox, LineString
from shapely.ops import unary_union
from draw import smooth, wob, ell, bubble, S, SPR
from PIL import ImageFont
W = int(os.environ.get('WIDE', S))                    # a banner is wider
def rgb(h): return np.array([int(h[i:i+2], 16) for i in (0, 2, 4)], np.float32)
def noise(seed, sigma):
    n = gaussian_filter(np.random.default_rng(seed).random((S, W)).astype(np.float32), sigma, mode='wrap'); n -= n.min(); n /= n.max()
    r = n.argsort(axis=None).argsort().reshape(S, W).astype(np.float32) / (S * W); return r                # even: every value as often
TOOTH = noise(1, 1.5) * .62 + noise(2, 3.2) * .38; FINE = noise(11, 1.15) * .7 + noise(12, 2.4) * .3                                                             # the paper's
def shaky(pts, amp, seed, slow=26):
    """as a hand follows a line: a little beside it, never the same twice"""
    r = np.random.default_rng(seed); n = len(pts); k = max(4, n // slow)
    a, b = (np.interp(np.arange(n) / n * k, np.arange(k + 1), np.append(q, q[0])) for q in (r.normal(0, amp, k), r.normal(0, amp, k)))
    a, b = (gaussian_filter(q, slow / 3, mode='wrap') * 1.25 for q in (a, b)); return [(x + p, y + q) for (x, y), p, q in zip(pts, a, b)]
def even(g, step=6, close=True):
    l = LineString(list(g) + ([g[0]] if close else [])); n = max(6, int(l.length / step)); return [l.interpolate(i / n, normalized=True).coords[0] for i in range(n + (not close))]
class Sheet:
    def __init__(s, col): s.a = np.ones((S, W, 3), np.float32) * rgb(col)
    def lay(s, alpha, col): s.a += (rgb(col) - s.a) * np.clip(alpha, 0, 1)[..., None]
    def darken(s, alpha, col): s.a *= 1 - np.clip(alpha, 0, 1)[..., None] * (1 - rgb(col) / 255)            # as ink or pencil over what is there
def surface(f):
    q = cairo.ImageSurface(cairo.FORMAT_A8, W, S); c = cairo.Context(q); f(c); q.flush(); st = q.get_stride()
    return np.frombuffer(bytes(q.get_data()), np.uint8).reshape(S, st)[:, :W].astype(np.float32) / 255
def polys(g): return [] if g.is_empty else [p for p in (g.geoms if hasattr(g, 'geoms') else [g]) if p.geom_type == 'Polygon']
def mask(g, dx=0, dy=0):
    def f(c):
        c.translate(dx, dy); c.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
        for p in polys(g):
            for ring in (p.exterior, *p.interiors):
                c.new_sub_path()
                for x, y in ring.coords: c.line_to(x, y)
                c.close_path()
        c.fill()
    return surface(f)
def strokes(lines, w, seed, press=.35, ends=True):
    """lines with the pressure of a hand"""
    def f(c):
        c.set_line_cap(cairo.LINE_CAP_ROUND); r = random.Random(seed)
        for k, l in enumerate(lines):
            q = wob(seed * 91 + k); n = len(l) - 1
            for i in range(n):
                t = i / n; p = 1 + press * q(t * 6.28) * 1.3
                if ends: p *= min(1, .35 + 5 * min(t, 1 - t))
                c.set_line_width(max(1.2, w * p)); c.move_to(*l[i]); c.line_to(*l[i + 1]); c.stroke()
    return surface(f)
def grain(a, hard=2.2, much=.55): return a * np.clip((TOOTH - (1 - a) * much - .16) * hard + .55, 0, 1)      # pencil catches only the high places of the paper
def lead(a, k=1.0): return a * np.clip(.20 + .82 * a * k - .95 * (1 - FINE) ** 1.3, 0, 1)                             # a softer one: darker where pressed, never quite closed
def hatch(g, angle, gap, amp, seed, over=0):
    """lines from side to side of a shape, as somebody fills it in"""
    r = random.Random(seed); out = []; g = g.buffer(over) if over else g
    if g.is_empty: return out
    m = affinity.rotate(g, -angle, origin=(512, 512)); x0, y0, x1, y1 = m.bounds; y = y0 + r.uniform(0, gap)
    while y < y1:
        d = r.uniform(-amp, amp); cut = LineString([(x0 - 20, y + d), (x1 + 20, y - d)]).intersection(m)
        for l in (cut.geoms if hasattr(cut, 'geoms') else [cut]):
            if l.geom_type != 'LineString' or l.length < 5: continue
            (ax, ay), (bx, by) = l.coords[0], l.coords[-1]; ax += r.uniform(-amp, amp); bx += r.uniform(-amp, amp); b = r.uniform(-1, 1) * min(14, l.length * .04)
            p = [(ax + (bx - ax) * t, ay + (by - ay) * t + b * math.sin(math.pi * t)) for t in (i / 12 for i in range(13))]
            out.append([affinity.rotate(Point(q), angle, origin=(512, 512)).coords[0] for q in p])
        y += gap * r.uniform(.7, 1.3)
    return out

# ---- the picture itself
X, Y, R = 498, 535, 395
DUST = True                                            # scratches on the film
CLOUDS = ((868, 372, 112), (170, 820, 135))
def make(crooked, seed=6):
    f, h = wob(seed), wob(seed + 5); r = random.Random(seed); P = lambda pts: Polygon(pts).buffer(0)
    at = lambda pts: [(X + x, Y + y) for x, y in pts]
    body = P(shaky(at(ell(0, 0, R, R * .985, f, .02, 260)), crooked, 3, 40)); hole = P(shaky(at(ell(-6, 0, R * .315, R * .30, h, .05, 120)), crooked * .7, 4))
    pts = []
    for i in range(26):
        t = i / 26 * 2 * math.pi; d = (.93 if i % 2 else .84) + r.uniform(-.03, .03); pts.append((X + R * d * math.cos(t), Y + R * d * math.sin(t)))
    ice = P(smooth(pts)); a = -.72; cx, cy = X + R * .98 * math.cos(a), Y + R * .98 * math.sin(a); z = R * .46; bite = [Point(cx, cy).buffer(z * .80)]
    for i in range(5): t = a + math.pi + (i - 2) * .62; bite.append(Point(cx + z * .72 * math.cos(t), cy + z * .72 * math.sin(t)).buffer(z * r.uniform(.37, .45)))
    bite = unary_union(bite); G = {}
    G['whole'] = body.difference(hole).difference(bite); G['flesh'] = G['whole'].intersection(bite.buffer(46)); G['ice'] = ice.difference(hole).difference(bite.buffer(46)); G['dough'] = G['whole'].difference(ice).difference(bite.buffer(46))
    G['sky'] = sbox(0, 0, W, S).difference(G['whole'])
    G['iceshade'] = G['ice'].difference(affinity.translate(affinity.scale(ice, .90, .90, origin=(X, Y)), -34, -34)).union(G['ice'].intersection(affinity.translate(hole.buffer(38), -16, -16).difference(affinity.translate(hole, 14, 14).buffer(4))))
    G['doughshade'] = G['dough'].difference(affinity.translate(affinity.scale(body, .985, .985, origin=(X, Y)), -16, -18)); G['rim'] = Point(X - 6, Y).buffer(1)
    G['shine'] = P([(X + R * d * math.cos(t), Y + R * d * math.sin(t)) for d, t in [(.80 + .045 * math.sin(math.pi * k / 20), 3.5 + .62 * k / 20) for k in range(21)] + [(.80 - .05 * math.sin(math.pi * k / 20), 3.5 + .62 * k / 20) for k in range(20, -1, -1)]]).union(Point(X + R * .78 * math.cos(4.42), Y + R * .78 * math.sin(4.42)).buffer(19)).intersection(G['ice'])
    spr = []; tries = 0; hx = X - 6
    while len(spr) < 23 and tries < 9000:
        tries += 1; t = r.uniform(0, 6.28); d = R * math.sqrt(r.uniform(.47 ** 2, .79 ** 2)); x, y, q = X + d * math.cos(t), Y + d * math.sin(t), r.uniform(0, math.pi)
        p = LineString([(x - 27 * math.cos(q), y - 27 * math.sin(q)), (x + 27 * math.cos(q), y + 27 * math.sin(q))]).buffer(17)
        if G['ice'].buffer(-16).contains(p) and not p.buffer(16).intersects(G['shine']) and all(p.distance(o) > 22 for o in spr): spr.append(p)
    G['spr'] = [Polygon(shaky(even(p.exterior.coords[:-1], 5), crooked * .35, i, 6)).buffer(0) for i, p in enumerate(spr)]
    def cloud(x, y, s): return unary_union([Point(x + a * s, y + b * s).buffer(c * s) for a, b, c in ((-1.4, .25, .33), (-.85, 0, .46), (-.15, -.28, .58), (.6, -.05, .48), (1.2, .22, .34))] + [sbox(x - 1.4 * s, y + .1 * s, x + 1.2 * s, y + .56 * s)]).difference(sbox(x - 9 * s, y + .5 * s, x + 9 * s, y + 9 * s))
    G['clouds'] = [cloud(*k).difference(G['whole']) for k in CLOUDS]
    G['crumbs'] = [P(shaky(ell(x + X - 498, y + Y - 535, q, q * .85, wob(x), .16, 40), 3, x, 8)) for x, y, q in ((806, 196, 27), (880, 262, 18), (752, 246, 14))]
    return G
def outlines(G):
    L = {'body': [], 'thin': [], 'spr': [], 'back': []}; ring = lambda p: [even(q.coords[:-1]) for q in (p.exterior, *p.interiors)]
    for p in polys(G['whole']): L['body'] += ring(p)
    e = G['whole'].boundary.buffer(9)
    for k in ('ice', 'flesh'):
        for p in polys(G[k]):
            cut = LineString(p.exterior.coords).difference(e)
            for l in (cut.geoms if hasattr(cut, 'geoms') else [cut]):
                if l.length > 40: L['thin'].append(even(list(l.coords), close=False))
    for p in G['spr']: L['spr'] += ring(p)
    for g in G['clouds']:
        for p in polys(g):
            cut = LineString(p.exterior.coords).difference(e)
            for l in (cut.geoms if hasattr(cut, 'geoms') else [cut]):
                if l.length > 40: L['back'].append(even(list(l.coords), close=False))
    for p in G['crumbs']: L['spr'] += ring(p)
    return L
def again(lines, amp, seed, slow=26, close=True): return [(lambda q: q + [q[0], q[1]] if close else q)(shaky(l, amp, seed * 57 + i, slow)) for i, l in enumerate(lines)]
def sky(t, up, mid, low):
    y = np.linspace(0, 1, S)[:, None, None]; a, b, c = rgb(up), rgb(mid), rgb(low); return np.where(y < .55, a + (b - a) * (y / .55), b + (c - b) * ((y - .55) / .45)) * np.ones((S, W, 1))

def a_desk(G, L):
    """on the animator's desk: blue and red searching lines, then a soft pencil, some pink rubbed in"""
    p = Sheet('f1e6cc'); p.a *= (.965 + .06 * noise(5, 60))[..., None]
    for k, (col, c, n) in enumerate((('6f9fdc', 0, 3), ('6f9fdc', 1, 2), ('e0796a', 0, 1))):
        ls = [shaky(even(ell(X + random.Random(k * 9 + i).uniform(-10, 10), Y, (R if not c else R * .32) + 9 * i - 8, (R if not c else R * .31) + 6 * i - 6)), 7, k * 7 + i, 60) for i in range(n)]
        p.darken(grain(strokes([l + l[:12] for l in ls], 7, k)) * .8, col)
    p.darken(grain(strokes([[(X - 460, Y + 14), (X + 470, Y - 12)], [(X - 8, 50), (X + 10, 1000)], [(X - 300, Y + 330), (X + 350, Y - 340)]], 6, 4)) * .7, '6f9fdc')
    def rub(g, ang, col, gap=13, w=17, s=1, much=.9): p.darken(lead(strokes(hatch(g, ang, gap * .85, 5, s, 5), w * .82, s, .5)) * much, col)
    rub(G['ice'].difference(G['shine']), -38, 'f77fb6', 14, 19, 2); rub(G['ice'].difference(G['shine']), -30, 'fb9cc8', 20, 18, 3, .7); rub(G['iceshade'], 48, 'd8518f', 15, 13, 4)
    rub(G['dough'].union(G['doughshade']), -40, 'e6ab62', 14, 17, 5); rub(G['doughshade'], 40, 'b87a3c', 14, 12, 6); rub(G['flesh'], 20, 'f6d990', 15, 14, 7, .7)
    rub(G['sky'], -52, 'b59ad2', 34, 13, 8, .60)
    for i, q in enumerate(G['spr']): p.lay(mask(q) * .9, 'f1e6cc'); rub(q, 30 + i * 40, SPR[i % 6] if i % 6 != 2 else 'fff1d0', 8, 11, 20 + i, 1)
    for k, (w, a, m) in enumerate(((11, 4, .95), (10, 8, .9), (8, 11, .8), (6, 16, .7), (5, 21, .6))): p.darken(lead(strokes(again(L['body'], a, k + 1, 30 + 8 * k), w, k + 3, .7), 1.1) * m, '38353f')
    for k in range(3): p.darken(lead(strokes(again(L['thin'], 4 + 4 * k, k + 9, close=False), 10 - 2 * k, k, .7), 1.1) * .9, '3d3a45'); p.darken(lead(strokes(again(L['spr'], 2.5 + 2 * k, k + 20, 8), 8 - 1.5 * k, k, .6), 1.1) * .9, '3d3a45')
    p.darken(lead(strokes(hatch(G['doughshade'].buffer(6), 62, 15, 5, 61, 4), 6, 3, .6)) * .8, '45414c'); p.darken(lead(strokes(hatch(G['iceshade'].intersection(sbox(X - 40, Y + 60, S, S)), 58, 21, 5, 62), 6, 4, .6)) * .7, '4b3b4c')
    p.darken(lead(strokes(again(L['back'], 6, 31, close=False), 9, 2, .6)) * .85, '5a5268'); p.darken(lead(strokes(again(L['back'], 13, 32, close=False), 6, 3, .6)) * .7, '5a5268'); return p.a
def b_season(G, L, behind=lambda *a: None, front=lambda *a: None):
    """the first years on television: flat paint that doesn't reach the line everywhere, a nervous line, film"""
    p = Sheet('ffffff'); p.a = sky(0, '4a3a86', 'b8629c', 'eba06f').astype(np.float32); p.a *= (.90 + .20 * noise(7, 14) * .6 + .06)[..., None]; o = lambda i: ((-7, 5), (6, 4), (-4, -6), (5, -4))[i % 4]
    for i, g in enumerate(G['clouds']): p.lay(mask(g) * .95, ('d98fb8', 'f0b3a6')[i % 2]); p.lay(mask(g.difference(affinity.translate(g, -8, -26))) * .9, ('8d549c', 'bd6f9c')[i % 2])
    behind(p, G); p.lay(mask(G['whole']), 'd99f52'); p.lay(mask(G['doughshade'], *o(1)), 'ad7032'); p.lay(mask(G['flesh']), 'f3dba4'); p.lay(mask(G['ice'], *o(0)), 'ea72a8'); p.lay(mask(G['iceshade'], *o(0)), 'c84f86'); p.lay(mask(G['shine'], *o(1)), 'fbd9e6')
    for i, g in enumerate(G['spr']): p.lay(mask(g, *[v * .7 for v in o(i)]), ('f2d44c', '5bb8d6', 'f4ead6', '86c052', 'ee8a3a', 'b482d8')[i % 6])
    for g in G['crumbs']: p.lay(mask(g, 4, 3), 'd9a860')
    for k, (w, a) in enumerate(((17, 5), (9, 9))): p.lay(grain(strokes(again(L['body'], a, k + 1, 24), w, k + 1, .75), 4, .3), '1d1218')
    p.lay(grain(strokes(again(L['thin'], 5, 5, 16, False), 11, 5, .7), 4, .3), '1d1218'); p.lay(grain(strokes(again(L['spr'], 3, 6, 7), 9, 6, .6), 4, .3), '1d1218')
    front(p, G); r = np.random.default_rng(3); a = np.stack([np.roll(p.a[..., k], s, 1) for k, s in ((0, 3), (1, 0), (2, -3))], -1); a = gaussian_filter(a, (1.6, 1.6, 0)); a += gaussian_filter(r.normal(0, 1, (S, W)), 2.0)[..., None] * 48
    dust = DUST * strokes([[(x, y), (x + r.uniform(-22, 22), y + r.uniform(4, 34))] for x, y in r.uniform(40, 980, (9, 2)) * (W / S, 1)], 4, 1); a += (238 - a) * dust[..., None] * .6; return a * np.array([1.02, .98, .92]) + np.array([7, 4, 6])
def c_crayon(G, L):
    """a box of coloured pencils: everything is filled with strokes, the paper shines through"""
    p = Sheet('fbf4e6')
    def f(g, ang, col, gap=11, w=16, s=1, m=.95): p.darken(lead(strokes(hatch(g, ang, gap * .8, 7, s, 3), w * .72, s, .6), 1.05) * m, col)
    s = G['sky']; r = random.Random(8)
    def band(a, b): z = [(x, r.uniform(-70, 70)) for x in range(-40, S + 80, 34)]; return s.intersection(Polygon([(x, a + q) for x, q in z] + [(x, b - q) for x, q in z[::-1]]).buffer(0))
    for k, (a, b, ang, col, m) in enumerate(((-90, 250, -34, '4f449f', .95), (-90, 520, -40, '7461bd', .9), (240, 700, -30, 'a86cbc', .75), (430, 860, -37, 'e386b2', .85), (650, 1110, -31, 'f59a78', .9), (820, 1110, -40, 'fbb75c', .9))): f(band(a, b), ang, col, 13, 18, 1 + k, m)
    for i, g in enumerate(G['clouds']): p.lay(mask(g) * .85, 'fbeef0'); f(g, 12, ('eda5c8', 'f8c3b0')[i], 17, 13, 40 + i, .8)
    ice = G['ice'].difference(G['shine']); f(ice, -42, 'ff7db8', 10, 16, 5); f(ice, -20, 'f562a6', 19, 14, 6, .65); f(G['iceshade'], 38, 'c23a80', 11, 13, 7)
    f(G['dough'], -50, 'eba956', 9, 14, 8); f(G['doughshade'], 30, 'a8642c', 10, 12, 9); f(G['flesh'], 65, 'f8dc98', 12, 13, 10, .9)
    for i, g in enumerate(G['spr']): p.lay(mask(g), 'fbf4e6'); f(g, 20 + 50 * i, ('ffd21f', '35b5e8', 'fff0c4', '78cc3c', 'ff8a26', 'ae6cf0')[i % 6], 7, 11, 50 + i, 1)
    for g in G['crumbs']: p.lay(mask(g), 'fbf4e6'); f(g, 30, 'dfa050', 8, 11, 77)
    for k, (w, a, m) in enumerate(((15, 4, 1), (12, 8, .95), (8, 13, .8))): p.darken(lead(strokes(again(L['body'], a, k + 1, 28), w, k, .7), 1.3) * m, '3a1f2c')
    [p.darken(lead(strokes(again(L['thin'], 4 + 5 * k, 5 + k, 20, False), 12 - 4 * k, 5, .6), 1.2) , '5a2440') for k in (0, 1)]; [p.darken(lead(strokes(again(L['spr'], 2.5 + 2 * k, 6 + k, 8), 9 - 3 * k, 6, .5), 1.3), '3a1f2c') for k in (0, 1)]; return p.a
def d_marker(G, L):
    """a storyboard: quick broad markers that overlap and run out of the lines, and a black grease pencil"""
    p = Sheet('f6f1e4')
    def m(g, ang, col, w=62, s=1, a=.80): 
        ls = hatch(g, ang, w * .80, 9, s, -6)
        for i in (0, 1): p.darken(gaussian_filter(strokes(ls[i::2], w, s, .06, False), 1.3) * a * (.86 + .22 * noise(s, 20)), col)
    s = G['sky']; m(s.intersection(sbox(0, 0, S, 540)), -14, '7e6cc6', 84, 1); m(s.intersection(sbox(0, 440, S, 800)), -12, 'd98cc0', 84, 2, .7); m(s.intersection(sbox(0, 730, S, S)), -14, 'f9b27c', 84, 3)
    for g in G['clouds']: p.lay(mask(g.buffer(-4)) * .72, 'fdeef2')
    p.lay(mask(G['whole'].buffer(6)), 'f6f1e4'); m(G['whole'].difference(G['flesh']), -30, 'eab068', 56, 4); p.lay(mask(G['ice'].buffer(3)) * .97, 'f6f1e4'); m(G['ice'].difference(G['shine']), -30, 'fb86bc', 58, 5, .9); m(G['iceshade'], -28, 'e077ac', 40, 6, .85); m(G['doughshade'], -28, 'cd9660', 26, 7); m(G['flesh'], -30, 'fbe6b0', 40, 8)
    for i, g in enumerate(G['spr']): p.lay(mask(g.buffer(2)), ('ffdc3c', '55c4ea', 'fffdf4', '8ad24e', 'ff983a', 'bd86f2')[i % 6])
    for g in G['crumbs']: p.lay(mask(g), 'eab068')
    for k, (w, a, b) in enumerate(((24, 4, 1), (11, 13, .9))): p.darken(grain(strokes(again(L['body'], a, k + 1, 36), w, k + 2, .7), 3.4, .55) * b, '17141a')
    p.darken(grain(strokes(again(L['thin'], 6, 5, 18, False), 15, 5, .7), 3.4, .55), '17141a'); p.darken(grain(strokes(again(L['spr'], 3.5, 6, 8), 11, 6, .6), 3.4, .5), '17141a'); p.darken(grain(strokes(again(L['back'], 7, 8, 20, False), 11, 8, .7), 3) * .85, '2a2434'); return p.a
def e_comic(G, L, behind=lambda *a: None, front=lambda *a: None):
    """a cheap comic book: dry pen with hatching for the shadows, colours in dots and printed a little beside"""
    p = Sheet('efe3c4'); p.a *= (.95 + .08 * noise(5, 40))[..., None]; yy, xx = np.mgrid[0:S, 0:W].astype(np.float32)
    def dots(ang, step, size): a = math.radians(ang); u, v = (xx * math.cos(a) + yy * math.sin(a)) / step, (yy * math.cos(a) - xx * math.sin(a)) / step; return np.clip((size - np.hypot(u - np.round(u), v - np.round(v))) * step * .7 + .5, 0, 1)
    def pr(g, col, a=.95, d=None, dx=9, dy=6): m = mask(g, dx, dy) * a * (.86 + .14 * TOOTH); p.darken(m if d is None else m * d, col)
    s = G['sky']; size = .22 + .42 * np.clip(1 - yy / 760, 0, 1); pr(s, '5fa8dc', .95, dots(18, 21, size), -5, 3); pr(s, 'f287b4', .9, dots(50, 21, .20 + .34 * np.clip(yy / 700, 0, 1)), 8, 4); W == S and pr(s.intersection(sbox(0, 700, W, S)), 'fbd766', .85)
    for g in G['clouds']: p.lay(mask(g) * .92, 'f2e6ca')
    behind(p, G, pr, dots); p.lay(mask(G['whole']), 'efe3c4'); pr(G['ice'].difference(G['shine']), 'f57db2'); pr(G['iceshade'], 'd9508f', .9, dots(35, 17, .40)); pr(G['dough'], 'eeb35c'); pr(G['doughshade'], 'c9803a', .9, dots(35, 17, .40)); pr(G['flesh'], 'f7e0a0')
    for i, g in enumerate(G['spr']): p.lay(mask(g), 'efe3c4'); pr(g, ('ffd93a', '56bce4', 'fbf3dc', '86cc52', 'f9923c', 'b98ae6')[i % 6], dx=4, dy=3)
    for g in G['crumbs']: pr(g, 'eeb35c', dx=4)
    K = '1b1418'; pen = lambda ls, w, s, q=.8: p.darken(grain(strokes(ls, w, s, q), 5, .35), K)
    pen(again(L['body'], 5, 1, 22), 18, 1); pen(again(L['body'], 9, 2, 22), 6, 2); pen(again(L['thin'], 5, 5, 14, False), 11, 5); pen(again(L['spr'], 2.6, 6, 7), 8, 6, .6); pen(again(L['back'], 5, 8, 18, False), 10, 8)
    free = unary_union([g.buffer(9) for g in G['spr']]); pen(hatch(G['iceshade'].difference(free).buffer(-3), 52, 19, 4, 11), 6, 11); pen(hatch(G['iceshade'].difference(free).intersection(sbox(X, Y, S, S)).buffer(-14), -20, 23, 4, 12), 5, 12); pen(hatch(G['doughshade'].buffer(-2), 80, 15, 3, 13), 6, 13); front(p, G, pr, dots, pen); return p.a

ALL = [(a_desk, 'A  Animator\'s pencil', 5), (b_season, 'B  Early 90s TV', 9), (c_crayon, 'C  Coloured pencil', 6), (d_marker, 'D  Storyboard marker', 7), (e_comic, 'E  Old comic book', 7)]
if __name__ == '__main__':
    out = sys.argv[1]; pics = []
    for f, name, crooked in ALL:
        G = make(crooked); im = Image.fromarray(np.clip(f(G, outlines(G)), 0, 255).astype('uint8')); im.save(f'{out}/2{name[0]}.png'); pics.append(im)
    F = lambda z: ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', z)
    sheet = Image.new('RGB', (1620, 1400), (28, 34, 58)); d = ImageDraw.Draw(sheet)
    for i, im in enumerate(pics):
        x, y = ((30, 560, 1090)[i], 25) if i < 3 else ((295, 825)[i - 3], 590); p, m = bubble(im, 500); sheet.paste(p, (x, y), m); d.text((x + 250, y + 532), ALL[i][1], font=F(27), fill='white', anchor='mm')
    d.text((60, 1222), 'Small, as\nin the bubble:', font=F(24), fill=(190, 200, 225))
    for i, im in enumerate(pics): p, m = bubble(im, 128); x = 420 + i * 200; sheet.paste(p, (x, 1185), m); d.text((x + 64, 1345), ALL[i][1][0], font=F(24), fill='white', anchor='mm')
    sheet.save(f'{out}/five.png')
