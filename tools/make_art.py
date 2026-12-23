#!/usr/bin/env python3
"""make_art.py -- the app's icon and LiveArea pictures (original art: a frosted ring donut over a sky,
no characters from the game). Writes sce_sys/icon0.png, livearea bg.png and startup.png (8-bit palette,
as the Vita wants) and template.xml."""
import math, os, random, sys
import cairocffi as cairo
from PIL import Image

root = sys.argv[1] if len(sys.argv) > 1 else '.'
random.seed(7)

def sky(ctx, w, h):
    g = cairo.LinearGradient(0, 0, 0, h)
    g.add_color_stop_rgb(0, 0.33, 0.66, 0.95)
    g.add_color_stop_rgb(1, 0.62, 0.85, 1.0)
    ctx.set_source(g); ctx.paint()
    for (cx, cy, r) in [(0.2, 0.25, 0.09), (0.32, 0.22, 0.07), (0.78, 0.7, 0.1), (0.9, 0.72, 0.07)]:
        ctx.set_source_rgba(1, 1, 1, 0.85)
        for dx in (-1, 0, 1):
            ctx.arc(w * cx + dx * r * w * 0.8, h * cy + (0 if dx == 0 else r * h * 0.3), r * min(w, h) * (1.3 if dx == 0 else 1.0), 0, 2 * math.pi)
            ctx.fill()

def donut(ctx, cx, cy, R):
    # dough
    ctx.set_source_rgb(0.86, 0.6, 0.33); ctx.arc(cx, cy, R, 0, 2 * math.pi); ctx.fill()
    # frosting with a wavy edge
    ctx.new_path()
    for i in range(361):
        a = math.radians(i); rr = R * (0.9 + 0.035 * math.sin(a * 9))
        (ctx.move_to if i == 0 else ctx.line_to)(cx + rr * math.cos(a), cy + rr * math.sin(a))
    ctx.close_path(); ctx.set_source_rgb(0.98, 0.45, 0.7); ctx.fill()
    # sprinkles
    cols = [(1, 1, 0.3), (0.3, 0.8, 1), (1, 1, 1), (0.5, 1, 0.5), (1, 0.6, 0.2)]
    for _ in range(int(R * 0.6)):
        a = random.uniform(0, 2 * math.pi); d = random.uniform(R * 0.42, R * 0.82)
        x, y = cx + d * math.cos(a), cy + d * math.sin(a); t = random.uniform(0, math.pi)
        ctx.set_source_rgb(*random.choice(cols)); ctx.set_line_width(R * 0.045); ctx.set_line_cap(cairo.LINE_CAP_ROUND)
        ctx.move_to(x - math.cos(t) * R * 0.05, y - math.sin(t) * R * 0.05); ctx.line_to(x + math.cos(t) * R * 0.05, y + math.sin(t) * R * 0.05); ctx.stroke()
    # hole and shine
    ctx.set_operator(cairo.OPERATOR_CLEAR); ctx.arc(cx, cy, R * 0.3, 0, 2 * math.pi); ctx.fill()
    ctx.set_operator(cairo.OPERATOR_OVER)
    ctx.set_source_rgba(1, 1, 1, 0.35); ctx.set_line_width(R * 0.06)
    ctx.arc(cx, cy, R * 0.72, math.radians(200), math.radians(250)); ctx.stroke()

def picture(w, h, draw):
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h); ctx = cairo.Context(s); draw(ctx, w, h)
    return Image.frombuffer('RGBA', (w, h), bytes(s.get_data()), 'raw', 'BGRA', 0, 1)

def layered(ctx, w, h, R, cx, cy, title=None, size=0):
    sky(ctx, w, h)
    d = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h); dc = cairo.Context(d); donut(dc, cx, cy, R)
    ctx.set_source_surface(d); ctx.paint()
    if title:
        ctx.select_font_face('DejaVu Sans', cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD); ctx.set_font_size(size)
        ext = ctx.text_extents(title)
        x = (w - ext[2]) / 2 - ext[0]; y = h * 0.9
        ctx.set_source_rgba(0, 0, 0.2, 0.5); ctx.move_to(x + 3, y + 3); ctx.show_text(title)
        ctx.set_source_rgb(1, 0.92, 0.2); ctx.move_to(x, y); ctx.show_text(title)

def save(img, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    img.convert('RGB').quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(path)

save(picture(128, 128, lambda c, w, h: layered(c, w, h, 50, 64, 64)), f'{root}/sce_sys/icon0.png')
save(picture(840, 500, lambda c, w, h: layered(c, w, h, 160, 420, 220, 'TSTO Vita', 54)), f'{root}/sce_sys/livearea/contents/bg.png')
save(picture(280, 158, lambda c, w, h: layered(c, w, h, 52, 140, 66, 'TSTO Vita', 24)), f'{root}/sce_sys/livearea/contents/startup.png')
open(f'{root}/sce_sys/livearea/contents/template.xml', 'w').write('''<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
</livearea>
''')
print('art written')
