"""The website's pictures in the hands B (night) and E (day): loose pieces that the page puts together. WIDE=1024|2400 python3 site_art.py FREDOKA-FONT OUT-FOLDER"""
import math, sys
import numpy as np
import rough as r, banner as b
from rough import S, W, again, grain, mask, polys, strokes, rgb
from PIL import Image
from shapely import affinity
from shapely.geometry import Point, Polygon, box as sbox
from shapely.ops import unary_union
OUT = sys.argv[2]; r.DUST = False
def loose(night, G, behind=None, front=None):
    """a picture without what is behind it: painted once on black and once on white, and what differs shines through"""
    f = r.b_season if night else r.e_comic; two = []
    for v in (0, 255):
        def before(p, *a):
            p.a = np.ones_like(p.a, np.float32) * v
            if behind: behind(p, *a)
        two.append(f(G, r.outlines(G), before, front or (lambda *a: None)))
    k = np.array([1.02, .98, .92]) if night else np.ones(3); al = np.clip(1 - ((two[1] - two[0]) / (255 * k)).mean(-1), 0, 1); al[al < .02] = 0
    c = np.clip(two[0] / np.maximum(al, .05)[..., None], 0, 255); return Image.fromarray(np.dstack([c, al * 255]).astype('uint8'), 'RGBA')
def save(im, name, width=None, q=84, box=None):
    im = im.crop(box or im.getchannel('A').point(lambda v: 255 * (v > 12)).getbbox())
    if width: im = im.resize((width, round(im.height * width / im.width)), Image.LANCZOS)
    im.save(f'{OUT}/{name}.webp', quality=q, alpha_quality=90, method=6); print(name, im.size)
def nothing():
    G = r.make(5); e = Polygon()
    for k in G: G[k] = [] if isinstance(G[k], list) else e
    return G
if W == 1024:
    r.X, r.Y, r.R = 512, 512, 455; r.CLOUDS = ()
    for night in (0, 1):
        G = r.make(9 if night else 7); G['crumbs'] = []; save(loose(night, G), f'donut-{("day", "night")[night]}', 960, box=(12, 12, 1012, 1012))
    # the printed sky: three screens of dots that fit side by side every 45 points
    P, H, q = 45, 2000, 4; yy, xx = (np.mgrid[0:H * q, 0:P * q].astype(np.float32) + .5) / q; st = P / math.sqrt(5); a = np.ones((H * q, P * q, 3), np.float32) * rgb('efe3c4')
    def dots(an, step, size, col, ox=0):
        u, v = ((xx + ox) * math.cos(an) + yy * math.sin(an)) / step, (yy * math.cos(an) - (xx + ox) * math.sin(an)) / step; m = np.hypot(u - np.round(u), v - np.round(v)) < size; a[m] *= .06 + .94 * rgb(col) / 255
    t = yy / H; dots(math.atan2(1, 2), st, .66 - .50 * t ** .8, '5fa8dc'); dots(math.atan2(2, 1), st, np.clip(.13 + .46 * t - .25 * np.clip(t - .8, 0, 1), 0, 1), 'f287b4', 6); dots(0, P / 2, np.clip((t - .42) * 1.25, 0, .78), 'fbc94e', 4)
    a = a.reshape(H, q, P, q, 3).mean((1, 3)); Image.fromarray(a.astype('uint8')).quantize(128).save(f'{OUT}/sky-day.png', optimize=True)
    n = np.random.default_rng(2).normal(0, 1, (256, 256)); from scipy.ndimage import gaussian_filter; n = gaussian_filter(n, .9, mode='wrap'); n /= n.std()                             # film grain, to lie over everything at night
    Image.fromarray(np.dstack([np.where(n > 0, 255, 0)] * 3 + [np.clip(np.abs(n) * 13, 0, 60)]).astype('uint8'), 'RGBA').quantize(24).save(f'{OUT}/grain.png', optimize=True)
    day = Image.open(f'{OUT}/donut-day.webp'); day.resize((96, 96), Image.LANCZOS).save(f'{OUT}/favicon.png', optimize=True)
    def edge(seed, w):                                 # a drawn border: each side can be laid end to end
        g = np.random.default_rng(seed); am = g.normal(0, 1, (4, 4)) / np.arange(1, 5) ** .9; ph = g.uniform(0, 6.28, (4, 4)); path = ''
        for s in range(4):
            def pt(x, side):
                z = (x - 60) / 600 * 2 * math.pi; o = 15 + sum(am[s, k] * 2.6 * math.sin((k + 1) * z + ph[s, k]) for k in range(4)); t = w * (1 + .22 * math.sin(2 * z + ph[s, 0]) + .12 * math.sin(5 * z)); y = o + side * t / 2
                return ((x, y), (720 - y, x), (720 - x, 720 - y), (y, 720 - x))[s]
            xs = np.arange(4 + 3 * s, 716, 8); path += 'M' + 'L'.join('%.1f %.1f' % tuple(pt(x, -1)) for x in xs) + 'L' + 'L'.join('%.1f %.1f' % tuple(pt(x, 1)) for x in xs[::-1]) + 'Z'
        return path
    open(f'{OUT}/frame.svg', 'w').write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 720 720" width="720" height="720"><path fill="#1b1418" d="{edge(3, 9)}{edge(8, 2.6)}"/></svg>')
else:
    N = nothing()
    for night in (0, 1):
        T = ('day', 'night')[night]
        save(loose(night, N, front=b.b_title if night else b.e_title), f'title-{T}')
        real = b.town; b.town = lambda seed: real(11, -60)
        im = loose(night, N, behind=b.b_behind if night else b.e_behind); b.town = real; im.paste((0, 0, 0, 0), (0, 0, W, 800)); save(im, f'town-{T}', box=(20, 800, W - 20, 1012))
        cl = Point(0, 0).buffer(1); s = 200; cloud = unary_union([Point(700 + a * s, 500 + d * s).buffer(e * s) for a, d, e in ((-1.4, .25, .33), (-.85, 0, .46), (-.15, -.28, .58), (.6, -.05, .48), (1.2, .22, .34))] + [sbox(700 - 1.4 * s, 500 + .1 * s, 700 + 1.2 * s, 500 + .56 * s)]).difference(sbox(0, 500 + .5 * s, 2000, 1000))
        if night: f = lambda p, G: (p.lay(mask(cloud) * .96, 'e59ab4'), p.lay(mask(cloud.difference(affinity.translate(cloud, -8, -34))) * .92, 'a3609f'))
        else: f = lambda p, G, pr, dots: (p.lay(mask(cloud), 'f2e6ca'), pr(cloud.difference(affinity.translate(cloud, -10, -40)), '8fc3dc', .8, dots(35, 19, .36)), [p.darken(grain(strokes(again(b.rings([cloud]), a, 8 + a, 20), w, 8 + a, .8), 5, .35), '1b1418') for a, w in ((5, 12), (9, 5))])
        save(loose(night, N, behind=f), f'cloud-{T}')
