"""Ten bubbles for the home screen, all drawn here: a pink frosted donut the way cartoons were painted in the 90s (ink of uneven width, hard two-tone shadows, painted
backgrounds, a little film grain). draw.py OUT-FOLDER"""
import math, random, sys
import cairocffi as cairo
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
S = 1024
INK = (0.13, 0.07, 0.10)
def rgb(h): return tuple(int(h[i:i+2], 16) / 255 for i in (0, 2, 4))
def wob(seed):
    r = random.Random(seed); a = [(r.uniform(0, 6.28), r.uniform(.5, 1), k) for k in (2, 3, 5, 7, 11)]
    return lambda t: sum(s * math.sin(k * t + p) / k for p, s, k in a) / 1.2
def poly(c, pts, close=True):
    c.new_path()
    for p in pts: c.line_to(*p)
    if close: c.close_path()
def fill(c, pts, col): poly(c, pts); c.set_source_rgb(*rgb(col)); c.fill()
def ink(c, pts, w, close=True, col=None, seed=1):
    """a line as from a brush: thick at the lower right, thin where the light is, and at open ends"""
    c.set_source_rgb(*(rgb(col) if col else INK)); c.set_line_cap(cairo.LINE_CAP_ROUND); f = wob(seed); n = len(pts)
    for i in range(n if close else n - 1):
        (x, y), (x2, y2) = pts[i], pts[(i + 1) % n]
        dx, dy = x2 - x, y2 - y; l = math.hypot(dx, dy) or 1
        k = 1 + .30 * abs(dx - dy) / l / 1.41 + .18 * f(i / n * 6.283)
        if not close: k *= .45 + .75 * math.sin(math.pi * min(1, max(0, (i + .5) / n))) ** .6
        c.set_line_width(w * k); c.move_to(x, y); c.line_to(x2, y2); c.stroke()
def ell(x, y, rx, ry, f=None, amp=0, n=160, a0=0, a1=2 * math.pi):
    return [(x + rx * (1 + amp * (f(t) if f else 0)) * math.cos(t), y + ry * (1 + amp * (f(t) if f else 0)) * math.sin(t)) for t in (a0 + (a1 - a0) * i / n for i in range(n + (a1 - a0 < 6.28)))]
def smooth(pts, n=14, close=True):
    out = []; m = len(pts)
    for i in range(m if close else m - 1):
        g = (lambda k: pts[k % m]) if close else (lambda k: pts[min(m - 1, max(0, k))])
        p0, p1, p2, p3 = g(i - 1), g(i), g(i + 1), g(i + 2)
        for j in range(n):
            t = j / n
            out.append(tuple(.5 * (2 * p1[q] + (p2[q] - p0[q]) * t + (2 * p0[q] - 5 * p1[q] + 4 * p2[q] - p3[q]) * t * t + (3 * p1[q] - p0[q] - 3 * p2[q] + p3[q]) * t ** 3) for q in (0, 1)))
    return out + ([] if close else [pts[-1]])
def box(x, y, w, h, r=0):
    if not r: return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
    p = []
    for cx, cy, a in ((x + w - r, y + r, -90), (x + w - r, y + h - r, 0), (x + r, y + h - r, 90), (x + r, y + r, 180)): p += [(cx + r * math.cos(math.radians(a + k * 9)), cy + r * math.sin(math.radians(a + k * 9))) for k in range(11)]
    return p
def shape(c, pts, col, w=16, seed=1): fill(c, pts, col); ink(c, pts, w, seed=seed)
def clip(c, pts): c.save(); poly(c, pts); c.clip()

SPR = ('ffe14a', '5fd0ee', 'fff6e6', '8fd95a', 'ff9a3c', 'c98af0')
def donut(c, x, y, R, tilt=1.0, thick=.10, hole=.31, seed=3, bite=None, w=20, turn=0, spr=34, sw=1.0, inside=None, pink=('f47bb4', 'd9558f', 'ffa9d0'), dough=('e3a857', 'bd7a35', 'f3c67c')):
    """tilt: 1 from the front, .5 lying down; thick: how much of its side is seen below; bite: (angle, size)"""
    c.save(); c.translate(x, y); c.rotate(turn)
    f, g, h = wob(seed), wob(seed + 9), wob(seed + 5); T = R * thick; ry = R * tilt
    hx, hy = R * hole, ry * hole
    def out():                                     # the outline of the whole body: the upper ellipse and the one below it
        if tilt < .9:                              # seen from above: round at the sides as well, as something baked is
            p = 2 / 2.35; e = lambda v: math.copysign(abs(v) ** p, v)
            return [(R * 1.02 * (1 + .012 * f(t)) * e(math.cos(t)), T * .5 + (ry + T * .5) * (1 + .012 * f(t)) * e(math.sin(t))) for t in (i / 180 * 2 * math.pi for i in range(180))]
        a = ell(0, 0, R, ry, f, .018, a0=math.pi, a1=2 * math.pi); b = ell(0, T, R, ry, f, .018, a0=0, a1=math.pi); return a + b
    body = out(); hol = ell(0, 0, hx, hy, h, .03)
    c.push_group()
    fill(c, body, dough[0])
    clip(c, body)
    fill(c, ell(0, T, R * 1.1, ry * 1.1) + ell(-R * .05, T * .1 - R * .03, R * .985, ry * .985)[::-1], dough[1])       # the shadow on the dough
    ink(c, ell(-R * .02, T * .45, R * .955, ry * .965, f, .018, a0=.35, a1=2.6), w * .55, False, dough[2], 4)
    c.restore()
    # frosting: its edge runs down in soft drops
    r = random.Random(seed); n = 13; pts = []
    for i in range(n * 2):
        t = i / (n * 2) * 2 * math.pi; low = math.sin(t)
        d = (.945 if i % 2 else .875) + r.uniform(-.018, .018); drop = (T * (.75 if i % 2 else .1) * max(0, low)) if tilt < .95 else 0
        pts.append((R * d * math.cos(t), ry * d * low + drop))
    ice = smooth(pts)
    if tilt < .9:                                  # wide round drops, each of another length
        long = [r.uniform(.35, 1) for _ in range(9)]; ice = []
        for i in range(260):
            t = i / 260 * 2 * math.pi; q = t / (2 * math.pi) * 9; k = .5 - .5 * math.cos(q * 2 * math.pi); k = k * k * (3 - 2 * k)
            ice.append((R * (.93 + .015 * k) * math.cos(t), ry * (.90 + .03 * k) * math.sin(t) + T * .85 * max(0, math.sin(t)) ** .7 * k * long[int(q)]))
    fill(c, [(px + R * .015, py + R * .035) for px, py in ice], dough[1])
    fill(c, ice, pink[0])
    clip(c, ice)
    big = ell(0, 0, R * 1.3, ry * 1.3); fill_ring(c, big, ell(-R * .075, -R * .075, R * .90, ry * .90, g, .02), pink[1])    # hard shadow at the lower right
    fill_ring(c, ell(-R * .02, -R * .02, hx * 1.36, hy * 1.36, g, .04), ell(R * .06, R * .06, hx * 1.36, hy * 1.36), pink[1])     # and at the hole's upper left, where the ring falls away
    ink(c, ell(-R * .01, -R * .01, R * .80, ry * .80, a0=3.45, a1=4.35), w * 1.7, False, pink[2], 7)
    ink(c, ell(-R * .01, -R * .01, R * .80, ry * .80, a0=3.62, a1=4.10), w * .95, False, 'ffffff', 7)
    ink(c, ell(-R * .01, -R * .01, R * .80, ry * .80, a0=4.50, a1=4.60), w * 1.0, False, 'ffffff', 7)
    c.restore()
    ink(c, ice, w * .55, seed=seed)
    # sprinkles, never two on one another
    put = []; tries = 0
    while len(put) < spr and tries < 9000:
        tries += 1; t = r.uniform(0, 6.283); d = math.sqrt(r.uniform((hole + .14) ** 2, .80 ** 2))
        p = (d * math.cos(t), d * math.sin(t))
        if 3.4 < t < 4.7 and .70 < d: continue
        if all(math.hypot(p[0] - q[0], p[1] - q[1]) > .150 * sw ** .8 for q in put): put.append(p)
    for i, (px, py) in enumerate(put):
        a = r.uniform(0, math.pi); L = R * .050 * sw; ax, ay = L * math.cos(a), L * math.sin(a) * (.35 + .65 * tilt); X, Y = px * R, py * ry
        c.set_line_cap(cairo.LINE_CAP_ROUND)
        for q, wd, col in ((0, .092, INK), (0, .058, rgb(SPR[i % len(SPR)]))):
            c.set_source_rgb(*col); c.set_line_width(R * wd * sw); c.move_to(X - ax, Y - ay); c.line_to(X + ax, Y + ay); c.stroke()
        c.set_source_rgba(1, 1, 1, .75); c.set_line_width(R * .016 * sw); c.move_to(X - ax * .7 - R * .008, Y - ay * .7 - R * .012); c.line_to(X + ax * .2 - R * .008, Y + ay * .2 - R * .012); c.stroke()
    # the hole
    if tilt < .95:
        clip(c, hol); fill(c, ell(0, 0, R, R), dough[0]); fill(c, ell(0, R * .02, hx * 1.1, hy * .62), dough[1])
        fill(c, ell(0, T * .95, hx * .93, hy * .86), inside or '5b2b3f'); ink(c, ell(0, T * .95, hx * .93, hy * .86), w * .5); c.restore()
    else:
        c.set_operator(cairo.OPERATOR_CLEAR); poly(c, hol); c.fill(); c.set_operator(cairo.OPERATOR_OVER)
        clip(c, hol); fill_ring(c, ell(0, 0, R, R), ell(R * .035, R * .05, hx * .97, hy * .97), dough[1]); ink(c, ell(R * .035, R * .05, hx * .97, hy * .97), w * .4); c.restore()
    ink(c, hol, w * .8, seed=seed); ink(c, body, w, seed=seed)
    if bite:
        a, z = bite; cx, cy = R * .98 * math.cos(a), ry * .98 * math.sin(a); e = []
        k = 5
        for i in range(k):                         # teeth: a row of round marks
            t = a + math.pi + (i - (k - 1) / 2) * .62; e.append((cx + R * z * .72 * math.cos(t), cy + R * z * .72 * math.sin(t)))
        def cut(o):
            for q in e: c.new_sub_path(); c.arc(q[0], q[1], R * z * .40 + o, 0, 6.3)
            c.new_sub_path(); c.arc(cx, cy, R * z * .80 + o, 0, 6.3)
        c.push_group(); poly(c, body); c.clip()
        for o, col in ((w * 3.3, INK), (w * 2.5, rgb('ffe6ac')), (w * .9, rgb('eec07a'))): c.set_source_rgb(*col); c.new_path(); cut(o); c.fill()
        c.reset_clip(); c.pop_group_to_source(); c.paint()
        c.new_path(); cut(w * .55); c.set_source_rgb(*INK); poly_clip = body
        c.save(); poly(c, body); c.clip(); c.new_path(); cut(w * .5); c.fill(); c.restore()
        c.set_operator(cairo.OPERATOR_CLEAR); c.new_path(); cut(-w * .1); c.fill(); c.set_operator(cairo.OPERATOR_OVER)
    c.pop_group_to_source(); c.paint(); c.restore()
def fill_ring(c, a, b, col):
    c.set_fill_rule(cairo.FILL_RULE_EVEN_ODD); c.new_path()
    for ring in (a, b):
        c.new_sub_path()
        for p in ring: c.line_to(*p)
        c.close_path()
    c.set_source_rgb(*rgb(col)); c.fill(); c.set_fill_rule(cairo.FILL_RULE_WINDING)

def wash(c, stops, x=0, y=0, w=S, h=S):
    g = cairo.LinearGradient(0, y, 0, y + h)
    for t, col in stops: g.add_color_stop_rgb(t, *rgb(col))
    c.set_source(g); c.rectangle(x, y, w, h); c.fill()
def cloud(c, x, y, s, col='fdf3e6', sh='c9d3ea', line=0):
    b = [(-1.5, .28, .34), (-.95, 0, .48), (-.2, -.28, .62), (.6, -.05, .50), (1.2, .2, .36)]
    for o, k in ((0, sh), (-.10, col)):
        c.set_source_rgb(*rgb(k)); 
        clip(c, box(x - 3 * s, y - 2 * s, 6 * s, 2 * s + (.52 + o * 1.4) * s))
        for bx, by, br in b: c.arc(x + (bx + o * .5) * s, y + (by + o) * s, br * s, 0, 6.3); c.fill()
        c.rectangle(x - 1.55 * s, y + .1 * s, 2.85 * s, .5 * s); c.fill(); c.restore()
def shadow(c, x, y, rx, ry, a=.35): c.set_source_rgba(.12, .03, .15, a); poly(c, ell(x, y, rx, ry)); c.fill()

def n1(c):      # by day
    wash(c, [(0, '2f7fd0'), (1, '8ccdf0')]); cloud(c, 250, 215, 150); cloud(c, 800, 830, 190); cloud(c, 120, 900, 110)
    donut(c, 512, 505, 405, seed=3)
def n2(c):      # bitten
    wash(c, [(0, '4b2f86'), (.6, 'c0609c'), (1, 'f7a86a')]); cloud(c, 210, 800, 130, 'f8c0b4', 'b56aa6'); cloud(c, 850, 300, 120, 'e59ac0', '8a4f9f')
    donut(c, 500, 525, 400, seed=6, bite=(-.72, .46))
    for x, y, r in ((835, 160, 24), (905, 250, 15), (770, 95, 13)): shape(c, ell(x, y, r, r * .85, wob(x), .12, 24), 'eec07a', 9)
def n3(c):      # lying down
    wash(c, [(0, 'f7c94e'), (1, 'f08d3c')])
    for i in range(16):
        a = i * math.pi / 8; poly(c, [(512, 480), (512 + 1200 * math.cos(a), 480 + 1200 * math.sin(a)), (512 + 1200 * math.cos(a + .196), 480 + 1200 * math.sin(a + .196))]); c.set_source_rgba(1, .93, .6, .55); c.fill()
    shadow(c, 540, 790, 420, 105); donut(c, 512, 470, 430, tilt=.64, thick=.34, hole=.30, seed=11, spr=30, inside='8a4a2a')
def n4(c):      # a sign at night
    wash(c, [(0, '1b1746'), (.7, '4a2a7a'), (1, '8a3f8c')]); r = random.Random(4)
    for _ in range(26): x, y, z = r.uniform(60, 960), r.uniform(40, 800), r.uniform(3, 8); c.set_source_rgb(1, .95, .75); c.arc(x, y, z, 0, 6.3); c.fill()
    shape(c, box(462, 800, 100, 300), '7d86a8', 18); fill(c, box(525, 812, 28, 300), '565d82')
    shape(c, ell(512, 460, 432, 432), 'ffd23e', 20); fill_ring(c, ell(512, 460, 424, 424), ell(500, 446, 420, 420), 'd9962a')
    donut(c, 512, 460, 345, seed=8, spr=26, sw=1.1, w=19)
    clip(c, ell(520, 478, 97, 97)); fill(c, ell(512, 460, 120, 120), '2a1f5c'); c.restore()
    ink(c, ell(512, 460, 107, 107), 14)
    for i in range(24):
        a = i * math.pi / 12; x, y = 512 + 388 * math.cos(a), 460 + 388 * math.sin(a); on = i % 2 == 0
        if on: c.set_source_rgba(1, 1, .8, .55); c.arc(x, y, 34, 0, 6.3); c.fill()
        shape(c, ell(x, y, 19, 19, n=30), 'fffbe0' if on else 'f29a4a', 8)
def n5(c):      # on a plate, on a checked cloth
    wash(c, [(0, '5fb8b4'), (1, '8fd6c8')], h=430); fill(c, box(0, 430, S, 600), 'fff1dc')
    for j in range(7):
        y0, y1 = 430 + 594 * (j / 7) ** 1.5, 430 + 594 * ((j + 1) / 7) ** 1.5; k0, k1 = .55 + (y0 - 430) / 594, .55 + (y1 - 430) / 594
        for i in range(-9, 10):
            if (i + j) % 2: fill(c, [(512 + i * 130 * k0, y0), (512 + (i + 1) * 130 * k0, y0), (512 + (i + 1) * 130 * k1, y1), (512 + i * 130 * k1, y1)], 'd8433c')
    ink(c, [(k * 20, 430) for k in range(53)], 14, False); shadow(c, 530, 780, 470, 130, .3)
    shape(c, ell(512, 715, 455, 165), 'dfe8f2', 18); fill(c, ell(512, 705, 425, 142), 'ffffff'); fill(c, ell(520, 722, 345, 108), 'c3d0e2')
    donut(c, 512, 480, 365, tilt=.64, thick=.34, hole=.30, seed=14, spr=26, sw=1.1, inside='8a4a2a')
def n6(c):      # out of the box
    wash(c, [(0, '7fc7e8'), (1, 'bfe6ee')]); fill(c, box(0, 760, S, 300), 'b9773f'); fill(c, box(0, 760, S, 40), 'd99a58'); ink(c, [(k * 20, 760) for k in range(53)], 14, False)
    shape(c, [(150, 540), (90, 175), (934, 175), (874, 540)], 'ffb3d4', 20); fill(c, [(190, 520), (138, 215), (886, 215), (834, 520)], 'e988b8')
    donut(c, 512, 470, 345, tilt=.93, thick=.16, seed=17, spr=26, sw=1.12, inside='c0578f')
    shape(c, [(90, 545), (934, 545), (890, 935), (134, 935)], 'fdd9e8', 20); fill(c, [(760, 556), (922, 556), (880, 924), (735, 924)], 'e9a5c6')
    ink(c, [(90, 545), (934, 545)], 20, False); 
    r = 74; shape(c, ell(440, 742, 120, 120), 'fff6e6', 13); donut(c, 440, 742, 88, seed=2, spr=7, sw=2.0, w=11, hole=.32)
def n7(c):      # on television
    wash(c, [(0, '7a4c9c'), (1, 'b06cae')]); r = random.Random(9)
    for i in range(6):
        for j in range(7):
            x, y = 90 + i * 170 + (j % 2) * 85, 40 + j * 150; c.set_source_rgba(1, .85, .55, .28); c.arc(x, y, 24, 0, 6.3); c.fill()
    fill(c, box(0, 880, S, 200), '6b3d2a'); ink(c, [(k * 20, 880) for k in range(53)], 14, False)
    ink(c, [(500, 190), (340, 30)], 26, False); ink(c, [(520, 190), (690, 40)], 26, False); shape(c, ell(340, 34, 22, 22), 'dfe3ee', 10); shape(c, ell(690, 42, 22, 22), 'dfe3ee', 10)
    for x in (250, 720): shape(c, [(x, 860), (x + 60, 860), (x + 44, 950), (x + 16, 950)], '3c2620', 14)
    shape(c, box(105, 180, 814, 700, 80), 'a8642f', 22); clip(c, box(105, 180, 814, 700, 80)); fill(c, box(860, 180, 80, 700), '7c4420'); fill(c, box(105, 815, 814, 80), '7c4420'); c.restore(); ink(c, box(105, 180, 814, 700, 80), 22)
    scr = box(155, 235, 590, 580, 95); shape(c, scr, '54b7e6', 18); clip(c, scr); wash(c, [(0, '2f8fd6'), (1, '9ad9f2')], y=235, h=580); cloud(c, 255, 345, 62); cloud(c, 640, 740, 74); donut(c, 450, 525, 245, seed=21, spr=18, sw=1.35, w=18)
    c.set_source_rgba(1, 1, 1, .20); poly(c, [(180, 235), (330, 235), (190, 560), (150, 560)]); c.fill(); c.restore(); ink(c, scr, 18)
    for y in (330, 470): shape(c, ell(827, y, 48, 48), 'f2d9a0', 14); ink(c, [(827, y), (850, y - 30)], 15, False)
    for k in range(5): ink(c, [(785, 600 + k * 38), (869, 600 + k * 38)], 14, False)
def n8(c):      # with coffee
    wash(c, [(0, 'f3a55b'), (1, 'f9d08a')]); 
    for i in range(-1, 9): c.set_source_rgba(.85, .42, .22, .28); poly(c, box(i * 128, 0, 64, 720)); c.fill()
    fill(c, box(0, 720, S, 310), '3f9c98'); fill(c, box(0, 720, S, 34), '74c9bf'); ink(c, [(k * 20, 720) for k in range(53)], 15, False)
    for x in (640, 740): ink(c, smooth([(x, 235), (x - 40, 175), (x + 25, 115), (x - 10, 45)], close=False), 26, False, 'fff6e6', 5)
    ink(c, ell(875, 480, 95, 115), 62, seed=3); ink(c, ell(875, 480, 95, 115), 30, col='f6efe0', seed=3)
    mug = [(505, 300), (870, 300), (850, 800)] + [(850 - k * 20, 800 + 24 * math.sin(math.pi * k / 16)) for k in range(17)]; shadow(c, 700, 830, 270, 50); shape(c, mug, 'f6efe0', 20)
    clip(c, mug); fill(c, [(790, 290), (900, 290), (900, 860), (770, 860)], 'cdbfae'); fill(c, box(490, 520, 400, 70), 'd8433c'); fill(c, box(785, 520, 100, 70), 'a52c30'); c.restore(); ink(c, mug, 20)
    shape(c, ell(688, 300, 183, 46), 'dcd2c0', 18); clip(c, ell(688, 300, 165, 36)); fill(c, ell(688, 312, 165, 36), '5a2f1c'); c.restore()
    shadow(c, 400, 890, 340, 60); donut(c, 370, 590, 318, seed=24, spr=22, sw=1.2, w=20)
    clip(c, ell(381, 606, 88, 88)); c.restore()
def n9(c):      # rising over the roofs
    wash(c, [(0, '3f6fc4'), (.45, 'f08fa8'), (.8, 'ffd28a')])
    for i in range(18):
        a = math.pi + i * math.pi / 17 - .04; poly(c, [(512, 560), (512 + 1200 * math.cos(a), 560 + 1200 * math.sin(a)), (512 + 1200 * math.cos(a + .09), 560 + 1200 * math.sin(a + .09))]); c.set_source_rgba(1, .95, .75, .35); c.fill()
    donut(c, 512, 480, 365, seed=27, spr=28, sw=1.1)
    fill(c, smooth([(-60, 760), (180, 690), (420, 745), (700, 680), (1090, 750), (1090, 1100), (-60, 1100)]), '5a9a55'); ink(c, smooth([(-60, 760), (180, 690), (420, 745), (700, 680), (1090, 750)], close=False), 15, False)
    def house(x, y, s, wall, dark, roof):
        shape(c, box(x, y, 210 * s, 190 * s), wall, 15); fill(c, box(x + 165 * s, y + 6, 40 * s, 190 * s), dark); shape(c, [(x - 28 * s, y + 8), (x + 34 * s, y - 95 * s), (x + 176 * s, y - 95 * s), (x + 238 * s, y + 8)], roof, 15)
        shape(c, box(x + 40 * s, y + 50 * s, 62 * s, 62 * s), 'fff0a0', 11); ink(c, [(x + 71 * s, y + 50 * s), (x + 71 * s, y + 112 * s)], 8, False)
        shape(c, box(x + 150 * s, y - 135 * s, 30 * s, 62 * s), 'b5533c', 11)
    house(70, 800, 1.05, 'f2b8a0', 'cf8a7a', '8c4f9a'); house(405, 830, 1.0, 'f5dc9a', 'd3ae62', 'b8473c'); house(730, 795, 1.05, 'a9d6d8', '74a6b2', '3f5f9a')
def n10(c):     # very near
    wash(c, [(0, '1f9c9a'), (1, '5fd0b8')])
    donut(c, 512, 505, 500, seed=31, hole=.27, spr=24, sw=1.55, w=30)

ALL = [(n1, 'Blue sky'), (n2, 'One bite'), (n3, 'Lying down'), (n4, 'Sign at night'), (n5, 'Diner plate'), (n6, 'Bakery box'), (n7, 'On TV'), (n8, 'With coffee'), (n9, 'Donut sunrise'), (n10, 'Close-up')]
def film(im, seed):
    """what a painted cel on film looks like: brush marks and grain, colours a little warm"""
    a = np.asarray(im.convert('RGB')).astype(np.float32); r = np.random.default_rng(seed)
    b = Image.fromarray((r.random((48, 160)) * 255).astype('uint8')).resize((S, S), Image.BICUBIC); m = np.asarray(b).astype(np.float32) / 255 - .5
    a = a * (1 + .05 * m[..., None]); a = a * np.array([1.0, .985, .955]) + np.array([5, 3, 4])
    return Image.fromarray(np.clip(a, 0, 255).astype('uint8'))
def bubble(im, size, k=4):
    m = Image.new('L', (size * k, size * k)); ImageDraw.Draw(m).ellipse((k, k, size * k - k, size * k - k), fill=255); m = m.resize((size, size), Image.LANCZOS)
    return im.resize((size, size), Image.LANCZOS), m
if __name__ == '__main__':
    out = sys.argv[1]; pics = []
    for i, (f, name) in enumerate(ALL):
        s = cairo.ImageSurface(cairo.FORMAT_ARGB32, S, S); c = cairo.Context(s); f(c)
        im = film(Image.frombuffer('RGBA', (S, S), bytes(s.get_data()), 'raw', 'BGRA', 0, 1), i); im.save(f'{out}/{i + 1:02d}.png'); pics.append(im)
    font = lambda z: ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', z)
    W, H = 1760, 1130; sheet = Image.new('RGB', (W, H), (28, 34, 58)); d = ImageDraw.Draw(sheet)
    for i, im in enumerate(pics):
        x, y = 40 + (i % 5) * 340, 30 + (i // 5) * 390; p, m = bubble(im, 310); sheet.paste(p, (x, y), m)
        t = f'{i + 1}  {ALL[i][1]}'; d.text((x + 155, y + 336), t, font=font(24), fill=(255, 255, 255), anchor='mm')
    d.text((40, 838), 'Small, as in the bubble:', font=font(22), fill=(190, 200, 225))
    for i, im in enumerate(pics): p, m = bubble(im, 128); x = 66 + i * 165; sheet.paste(p, (x, 885), m); d.text((x + 64, 1040), str(i + 1), font=font(22), fill=(255, 255, 255), anchor='mm')
    sheet.save(f'{out}/sheet.png')
