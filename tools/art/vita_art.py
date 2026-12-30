"""The app's bubble and the page behind it, in the hand B of rough.py: a bitten donut in the evening. Our own drawing, nothing of the game's.
python3 tools/art/vita_art.py  (from the project's folder; numpy, scipy, shapely, cairocffi, Pillow). Writes sce_sys/icon0.png, bg.png and startup.png: 8-bit palettes, as the Vita wants"""
import os, sys
import numpy as np
from PIL import Image, ImageFilter
os.environ.pop('WIDE', None); sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rough as r
def small(im):
    """256 colours, also for what is seldom (a few sprinkles)"""
    im = im.convert('RGB'); a = np.asarray(im).reshape(-1, 3); k = (a >> 3).astype(np.int64) @ np.array([1024, 32, 1]); n = np.bincount(k, minlength=32768); p = 1 / n[k] ** .62; p /= p.sum()
    few = a[np.random.default_rng(1).choice(len(a), 65536, p=p)].reshape(256, 256, 3); return im.quantize(palette=Image.fromarray(few).quantize(256, Image.MEDIANCUT, kmeans=4), dither=Image.FLOYDSTEINBERG)
def piece(name, w): i = Image.open(f'docs/pictures/site/{name}-night.webp').convert('RGBA'); return i.resize((w, round(i.height * w / i.width)), Image.LANCZOS)
def evening(w, h):
    y = np.linspace(0, 1, h)[:, None, None]; a, b, c = (np.array(k, float) for k in ((74, 58, 134), (184, 98, 156), (235, 160, 111)))
    p = np.where(y < .56, a + (b - a) * y / .56, b + (c - b) * (y - .56) / .44) * np.ones((h, w, 1)) + np.random.default_rng(4).normal(0, 4, (h, w, 1)); return Image.fromarray(np.clip(p, 0, 255).astype('uint8')).convert('RGBA')
def put(im, what, x, y): im.alpha_composite(what, (max(x, 0), max(y, 0)), (max(-x, 0), max(-y, 0)))

G = r.make(9); icon = Image.fromarray(np.clip(r.b_season(G, r.outlines(G)), 0, 255).astype('uint8')).resize((128, 128), Image.LANCZOS).filter(ImageFilter.UnsharpMask(.8, 60, 0)); small(icon).save('sce_sys/icon0.png', optimize=True)
L = 'sce_sys/livearea/contents/'
im = evening(840, 500); put(im, piece('cloud', 200), -40, 60); put(im, piece('cloud', 230), 660, 40); put(im, piece('cloud', 150), 610, 175); put(im, piece('town', 1160), -90, 500 - 104); put(im, piece('donut', 260), -28, 190); put(im, piece('title', 440), 200, 28); small(im).save(L + 'bg.png', optimize=True)
im = evening(280, 158); put(im, piece('cloud', 80), 214, 14); put(im, piece('cloud', 70), -22, 28); put(im, piece('town', 560), -70, 158 - 48); put(im, piece('donut', 104), 88, 4); put(im, piece('title', 200), 40, 92); small(im).save(L + 'startup.png', optimize=True)
