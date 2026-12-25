#!/usr/bin/env python3
"""Draws the menus' other looks and packs each into a file of its own (src/ui/player.c reads the one that is chosen):

    python3 tools/ui/make_looks.py [FOLDER]        ui/icons.bin (for the first look), ui/donut.bin, ui/covers.bin, ui/desktop.bin

Needs cairocffi. Everything is drawn here, our own design: nothing in it comes from the game, the show or a maker of players. The files
are like ui.bin (make_ui.py). "back": the player, or the whole picture. "tray": what the dock stands on. "tile", "cover", "large", "dock", "dockbig":
the signs of the rows in one size each, one below the other, in the order of ICONS, which is that of UI_GO_ON ... in src/ui/player.h.
Where things are is in player.c as well: g_looks.
"""
import math, os, random, struct, sys, zlib
import cairocffi as C

ICONS = ("play", "event", "donut", "pad", "pic", "size", "tips", "fps", "look", "town", "save", "touch", "cheat", "video")
W, H, PI, INK = 960, 544, math.pi, (.08, .07, .13)

SQ = {'play':('ffffff','cfe8f8'),'event':('ff8066','e0503c'),'donut':('ffd84a','f2b616'),'pad':('8fc8ff','5a9fe8'),'pic':('c79aff','9f6ae0'),'town':('ff9fce','ee6cab'),'save':('ffb056','ee8424'),'size':('ffe9a8','f2c45c'),'tips':('7fe0d2','42b8aa'),'fps':('b8c2d8','8a96b4'),'look':('ffd0a0','f0a860'),'touch':('a8e89a','62c04f'),'cheat':('d8b0ff','a874ee'),'video':('8fd8ff','4fb0ee')}

def rgb(h): return tuple(int(h[i:i+2],16)/255 for i in (0,2,4))
def setc(c,k,a=1):
    if isinstance(k,str): k=rgb(k)
    if isinstance(k,tuple): c.set_source_rgba(*k,a)
    else: c.set_source(k)
def lin(x0,y0,x1,y1,*st):
    g=C.LinearGradient(x0,y0,x1,y1)
    for i,s in enumerate(st): g.add_color_stop_rgb(i/(len(st)-1),*rgb(s))
    return g
def rr(c,x,y,w,h,r):
    r=min(r,w/2,h/2); c.new_sub_path()
    for a,b,k in ((x+w-r,y+r,-1),(x+w-r,y+h-r,0),(x+r,y+h-r,1),(x+r,y+r,2)): c.arc(a,b,r,k*PI/2,(k+1)*PI/2)
    c.close_path()
def fs(c,f,lw=4,ink=INK):
    if f is not None: setc(c,f); c.fill_preserve() if lw else c.fill()
    if lw: setc(c,ink); c.set_line_width(lw); c.stroke()
def box(c,x,y,w,h,r,f,lw=4): rr(c,x,y,w,h,r); fs(c,f,lw)
def circ(c,x,y,r,f,lw=4): c.new_path(); c.arc(x,y,r,0,2*PI); fs(c,f,lw)
def poly(c,p,f,lw=4):
    c.new_path(); c.move_to(*p[0]); [c.line_to(*q) for q in p[1:]]; c.close_path(); c.set_line_join(C.LINE_JOIN_ROUND); fs(c,f,lw)
def shadow(c,x,y,w,h,r):
    for i in range(7): rr(c,x-6+i,y+8+i,w+12-2*i,h+8-2*i,r+4); c.set_source_rgba(0,0,0,.06); c.fill()
def icon(c,n,x,y,s=1,lw=3):
    c.save(); c.translate(x,y); c.scale(s,s)
    if n=='play': poly(c,[(-11,-15),(16,0),(-11,15)],'58c04f',lw)
    if n=='event':
        box(c,-16,-13,32,29,5,'ffffff',lw); rr(c,-16,-13,32,10,4); fs(c,'e8504a',lw)
        for a in (-8,8): box(c,a-2,-18,4,9,2,'cccccc',2)
        for i in range(3):
            for j in range(2): c.rectangle(-10+i*8,1+j*7,4,4); fs(c,'8a93a8',0)
    if n=='donut': donut(c,0,0,17,7,lw); circ(c,0,0,5.2,'fff6e6',lw*.8)
    if n=='pad':
        box(c,-20,-11,40,22,11,'8c96b0',lw); setc(c,INK); c.rectangle(-14,-2,10,4); c.rectangle(-11,-5,4,10); c.fill(); circ(c,8,-3,2.6,'e8504a',0); circ(c,13,3,2.6,'ffd84a',0)
    if n=='pic':
        box(c,-18,-14,36,28,4,'9adcff',lw); poly(c,[(-15,11),(-5,-4),(3,6),(8,0),(15,11)],'58c04f',2); circ(c,8,-7,4,'ffd84a',0)
    if n=='town': box(c,-13,-4,26,20,2,'ffd27a',lw); poly(c,[(-18,-3),(0,-18),(18,-3)],'d9604f',lw); box(c,-4,4,8,12,1,'8a5030',2)
    if n=='save':
        circ(c,0,0,16,'e8504a',lw); c.set_line_width(4); c.set_line_cap(C.LINE_CAP_ROUND); setc(c,'ffffff'); c.arc(0,1,8,-PI/3,PI*4/3); c.stroke(); c.move_to(0,-10); c.line_to(0,-1); c.stroke()
    if n=='size': box(c,-18,-3,14,14,4,'ffd84a',lw); box(c,-3,-15,21,26,6,'ff8a5c',lw)
    if n=='tips':
        c.new_path(); rr(c,-18,-16,36,25,8); fs(c,'ffffff',lw); poly(c,[(-7,7),(-9,17),(3,8)],'ffffff',lw); c.rectangle(-8,3,12,5); fs(c,'ffffff',0)
        c.set_line_width(4); c.set_line_cap(C.LINE_CAP_ROUND); setc(c,'3a78d8'); c.move_to(-5,-9); c.line_to(5,1); c.move_to(5,-9); c.line_to(-5,1); c.stroke()
    if n=='fps':
        circ(c,0,0,17,'ffffff',lw); c.set_line_cap(C.LINE_CAP_BUTT)
        for a,k in ((PI,'58c04f'),(PI*1.34,'ffd84a'),(PI*1.67,'e8504a')): c.new_path(); c.arc(0,2,11,a,a+PI/3); setc(c,k); c.set_line_width(5); c.stroke()
        c.set_line_cap(C.LINE_CAP_ROUND); setc(c,INK); c.set_line_width(3.4); c.move_to(0,4); c.line_to(6,-6); c.stroke(); circ(c,0,4,2.6,INK,0)
    if n=='look':
        c.save(); c.scale(1,.84); circ(c,0,0,18,'f0c890',lw); c.restore()
        for x,y,k in ((-9,-4,'e8504a'),(-1,-9,'ffd84a'),(8,-5,'58c04f'),(-7,6,'3a9cf0')): circ(c,x,y,3.4,k,0)
        circ(c,6,6,3.6,'ffffff',2)
    if n=='touch':                               # a screen with a cross of buttons and a finger's ring
        box(c,-20,-13,40,26,6,'2c3158',lw)
        for dx,dy in ((0,-6),(6,0),(0,6),(-6,0)): c.rectangle(-9+dx-2.6,dy-2.6,5.2,5.2); setc(c,'ffffff'); c.fill()
        circ(c,9,0,6.5,None,0); c.new_path(); c.arc(9,0,6.2,0,2*PI); setc(c,'ffd84a'); c.set_line_width(2.6); c.stroke(); circ(c,9,0,2.4,'ffd84a',0)
    if n=='cheat':                               # a wand with a star
        c.set_line_cap(C.LINE_CAP_ROUND)
        for q,l in ((INK,9),('ffffff',4.4)): c.new_path(); c.move_to(-14,15); c.line_to(2,-1); setc(c,q); c.set_line_width(l); c.stroke()
        poly(c,[((13.5 if i%2==0 else 5.8)*math.sin(i*PI/5)+6,-(13.5 if i%2==0 else 5.8)*math.cos(i*PI/5)-6) for i in range(10)],'ffd84a',lw)
        for x,y,r in ((-13,-9,2.6),(15,12,2.6),(-4,-16,1.9)): circ(c,x,y,r,'ffffff',1.6)
    if n=='video':                               # a television with ears
        c.set_line_cap(C.LINE_CAP_ROUND); setc(c,INK); c.set_line_width(3.4); c.new_path(); c.move_to(-9,-19); c.line_to(-1,-10); c.line_to(8,-19); c.stroke()
        box(c,-19,-11,38,27,5,'c98a55',lw); box(c,-14,-7,21,18,5,'bdf0ff',2.4)
        c.new_path(); c.arc(-6,0,5,PI*1.02,PI*1.5); setc(c,'ffffff'); c.set_line_width(2.4); c.stroke(); circ(c,13,-3,2.5,'ffd84a',1.6); circ(c,13,5,2.5,'e8504a',1.6)
    c.restore()
def donut(c,x,y,r,h,lw=4,col='ff8fc4',n=9,seed=2):
    circ(c,x,y,r,'e0a55c',lw); rnd=random.Random(seed); c.new_path()
    for i in range(0,73): a=i*PI/36; q=r*(.87+.045*math.sin(a*7)); c.line_to(x+q*math.cos(a),y+q*math.sin(a))
    fs(c,col,lw*.6)
    for i in range(n):
        a=i*2*PI/n+rnd.uniform(-.2,.2); q=rnd.uniform(h+(r-h)*.3,r*.76); b=rnd.uniform(0,PI); L=r*.07
        px,py=x+q*math.cos(a),y+q*math.sin(a); c.set_line_cap(C.LINE_CAP_ROUND); c.set_line_width(max(1.6,r*.05)); setc(c,rnd.choice(('ffffff','ffe14a','5fd0ff','8be070','a070f0')))
        c.move_to(px-L*math.cos(b),py-L*math.sin(b)); c.line_to(px+L*math.cos(b),py+L*math.sin(b)); c.stroke()
def tri(c,x,y,a,s,k=INK):
    c.save(); c.translate(x,y); c.rotate(a); c.new_path(); c.move_to(s,0); c.line_to(-s*.6,-s*.8); c.line_to(-s*.6,s*.8); c.close_path(); setc(c,k); c.fill(); c.restore()
def wheel(c,x,y,r,f,m,mr=.4,k=INK,lw=5,ticks=False):
    circ(c,x,y,r,f,lw)
    if ticks:
        setc(c,k); c.set_line_width(2.5)
        for i in range(48):
            a=i*PI/24; c.move_to(x+r*.9*math.cos(a),y+r*.9*math.sin(a)); c.line_to(x+r*.96*math.cos(a),y+r*.96*math.sin(a)); c.stroke()
    circ(c,x,y,r*mr,m,lw)
    q=r*(1+mr)/2
    for a in range(4): tri(c,x+q*math.cos(a*PI/2),y+q*math.sin(a*PI/2),a*PI/2,r*.09,k)
    c.new_path(); c.arc(x,y,r*mr*.68,PI*1.05,PI*1.45); c.set_source_rgba(1,1,1,.65); c.set_line_width(r*.05); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke()
def screen(c,x,y,w,h,f='f3f7fd',r=12):
    box(c,x-9,y-9,w+18,h+18,r+7,'2d2b45',4); rr(c,x,y,w,h,r); setc(c,f); c.fill()
def cable(c,p,k,lw=9):
    for q,l in ((INK,lw+7),(k,lw)): c.new_path(); c.move_to(*p[0]); c.curve_to(*p[1],*p[2],*p[3]); setc(c,q); c.set_line_width(l); c.stroke()

def cloud(c,x,y,z,lw=3.5):
    P=((-62,10,26),(-30,-8,32),(8,-20,38),(44,-4,30),(70,12,22)); c.new_path()
    for a,b,r in P: c.new_sub_path(); c.arc(x+a*z,y+b*z,r*z,0,2*PI)
    c.rectangle(x-62*z,y+8*z,132*z,28*z); setc(c,INK); c.set_line_width(lw*2); c.set_line_join(C.LINE_JOIN_ROUND); c.stroke_preserve(); setc(c,'ffffff'); c.fill()
    c.save(); c.rectangle(x-110*z,y+16*z,230*z,24*z); c.clip()
    for a,b,r in P: circ(c,x+a*z,y+b*z,r*z,'d9ecfa',0)
    c.rectangle(x-62*z,y+8*z,132*z,28*z); fs(c,'d9ecfa',0); c.restore()
def tower(c,x,y,h,w):
    c.new_path(); c.move_to(x-w,y); c.curve_to(x-w*.5,y-h*.5,x-w*.55,y-h*.8,x-w*.68,y-h); c.line_to(x+w*.68,y-h); c.curve_to(x+w*.55,y-h*.8,x+w*.5,y-h*.5,x+w,y); c.close_path(); fs(c,'d5d8e6',4)
    c.save(); c.new_path(); c.move_to(x+w*.15,y-2); c.line_to(x+w*.1,y-h+4); c.line_to(x+w*.62,y-h+4); c.curve_to(x+w*.5,y-h*.8,x+w*.46,y-h*.5,x+w*.92,y-2); c.close_path(); fs(c,'b3b7cd',0); c.restore()
    c.save(); c.translate(x,y-h); c.scale(1,.2); circ(c,0,0,w*.68,'8a8fa8',0); c.restore(); c.save(); c.translate(x,y-h); c.scale(1,.2); c.new_path(); c.arc(0,0,w*.68,0,2*PI); c.restore(); setc(c,INK); c.set_line_width(4); c.stroke()
def house(c,x,y,k,rf,z=1):
    c.save(); c.translate(x,y); c.scale(z,z); box(c,-46,-44,92,46,3,k,4); poly(c,[(-58,-42),(-30,-78),(30,-78),(58,-42)],rf,4)
    box(c,-34,-32,20,18,2,'bfe8ff',3); box(c,14,-32,20,18,2,'bfe8ff',3); box(c,-9,-30,18,32,2,'a0522d',3); circ(c,4,-13,1.8,'ffd84a',0); c.restore()
def bub(c,x,y,r):
    circ(c,x,y,r,None,3); c.new_path(); c.arc(x,y,r-1.5,0,2*PI); c.set_source_rgba(.8,.95,1,.35); c.fill(); c.new_path(); c.arc(x,y,r*.68,PI*1.05,PI*1.5); setc(c,'ffffff'); c.set_line_width(r*.14); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke(); circ(c,x+r*.42,y+r*.4,r*.08,'ffffff',0)
def hill(c,y,a,p,l,k):
    c.new_path(); c.move_to(-9,H+9)
    for x in range(-9,970,8): c.line_to(x,y+a*math.sin(x/l+p))
    c.line_to(970,H+9); c.close_path(); fs(c,k,4)
def wall(c):
    c.rectangle(0,0,W,H); setc(c,lin(0,0,0,400,'3fa4ee','6cc0f8','a5dcfb')); c.fill()
    for x,y,z in ((250,112,1.05),(600,92,.8),(840,190,1),(60,235,.8),(470,230,.65)): cloud(c,x,y,z)
    cloud(c,712,196,.42,3); cloud(c,788,176,.5,3); hill(c,366,12,.5,170,'9be066'); tower(c,716,362,120,40); tower(c,796,366,140,46); box(c,836,322,74,42,2,'e8c79a',4); box(c,852,280,14,44,2,'d9604f',4)
    hill(c,392,14,2.2,210,'7fd04c')
    for x,y,k,r,z in ((70,424,'ffb8a0','8a4a9c',.9),(196,414,'ffe08a','c8553d',.85),(340,418,'a8e0d0','6b5fb0',.85),(560,412,'ffc9e0','a0522d',.85),(884,424,'fff0b0','4a8f6a',.95)): house(c,x,y,k,r,z)
    hill(c,440,10,4,240,'5fbb38')
    for x in (30,150,262,430,640,762,930):
        c.new_path(); y=478+(x*37%40)
        for i in range(3): c.move_to(x+i*8-8,y); c.line_to(x+i*8-11+i*3,y-13)
        setc(c,'3c8f22'); c.set_line_width(4); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke()
    for x,y,r in ((58,330,34),(905,96,26),(922,420,38),(148,450,15),(40,130,14)): bub(c,x,y,r)
def ic(c,n,x,y,z,on=False):
    a,b=SQ[n]; q=z/2; box(c,x-q,y-q,z,z,z*.25,a,max(3,z*.065)); c.save(); rr(c,x-q,y-q,z,z,z*.25); c.clip(); c.rectangle(x-q,y+q*.45,z,q); setc(c,b); c.fill(); c.new_path(); c.arc(x-q*.3,y-q*.3,q*.48,PI*1.02,PI*1.48); c.set_source_rgba(1,1,1,.75); c.set_line_width(z*.07); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke(); c.restore(); rr(c,x-q,y-q,z,z,z*.25); setc(c,INK); c.set_line_width(max(3,z*.065)); c.stroke(); icon(c,n,x,y,z/54,3)
def pane(c,x,y,w,h,r,k='ffd521',d='f0b400'):
    rr(c,x+5,y+9,w,h,r); c.set_source_rgba(.05,.04,.12,.35); c.fill(); box(c,x,y,w,h,r,k,6); c.save(); rr(c,x+3,y+3,w-6,h-6,r-3); c.clip(); c.rectangle(x,y+h-14,w,14); setc(c,d); c.fill(); c.restore(); rr(c,x,y,w,h,r); setc(c,INK); c.set_line_width(6); c.stroke()
    c.new_path(); c.arc(x+r+2,y+r+2,r-7,PI*1.04,PI*1.46); setc(c,'fff7c0'); c.set_line_width(5); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke()
def burst(c,x,y,r1,r2,n,k):
    poly(c,[((r1 if i%2 else r2)*math.cos(i*PI/n)+x,(r1 if i%2 else r2)*math.sin(i*PI/n)+y) for i in range(2*n)],k,4)


def new(w, h, x=0, y=0):
    s = C.ImageSurface(C.FORMAT_ARGB32, w, h); c = C.Context(s); c.translate(-x, -y); return s, c


def strip(size, draw):
    """All the signs in one size, one below the other."""
    s, c = new(size, size * len(ICONS))
    for i, n in enumerate(ICONS): c.save(); c.translate(size / 2, size * i + size / 2); draw(c, n); c.restore()
    return s, size


def back_donut():
    s, c = new(880, 500, 40)
    X, Y, w, h = 54, 60, 852, 424
    cable(c, [(760, 66), (780, 10), (660, 40), (700, -30)], "ff8fc4"); shadow(c, X, Y, w, h, 70)
    box(c, X, Y, w, h, 74, lin(0, Y, 0, Y + h, "a9e2ff", "6cc4f5", "4aa6dd"), 6)
    c.new_path(); c.arc(X + 74, Y + 74, 56, PI * 1.02, PI * 1.45); c.set_source_rgba(1, 1, 1, .7); c.set_line_width(8); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke()
    screen(c, 98, 104, 466, 336, "fff8ea", 22)
    donut(c, 738, 268, 142, 52, 6, n=44, seed=7); circ(c, 738, 268, 54, lin(0, 214, 0, 322, "fff3d6", "ffd27a"), 6); icon(c, "play", 741, 268, 1.35, 2.5)
    for a in range(4):
        x, y = 738 + 98 * math.cos(a * PI / 2), 268 + 98 * math.sin(a * PI / 2); circ(c, x, y, 17, "ffffff", 4); tri(c, x, y, a * PI / 2, 8)
    return s


def back_covers():
    s, c = new(888, 512, 36)
    X, Y, w, h = 50, 54, 860, 436
    cable(c, [(200, 60), (180, 10), (290, 30), (270, -30)], "ff7a3c"); shadow(c, X, Y, w, h, 50)
    box(c, X, Y, w, h, 50, lin(0, Y, 0, Y + h, "74e0d2", "34b8ae", "1f918f"), 6)
    screen(c, 84, 88, 590, 368, "12131f", 14); rr(c, 84, 88, 590, 368, 14); setc(c, lin(0, 88, 0, 456, "2c3158", "12131f")); c.fill()
    wheel(c, 794, 240, 82, "fff3d6", "ff7a3c", .4)
    for i, k in enumerate(("ffd84a", "ffffff", "ff8fc4")): box(c, 728 + i * 48, 384, 36, 36, 12, k, 4)
    return s


def back_desktop():
    s, c = new(W, H)
    wall(c)
    c.rectangle(-6, -6, 972, 38); fs(c, "ffd521", 4); c.rectangle(0, 0, W, 9); setc(c, "ffe96b"); c.fill(); donut(c, 24, 15, 11, 4, 2.5, n=5); circ(c, 24, 15, 3.4, "fff6e6", 2)
    pane(c, 140, 46, 680, 384, 26)
    for i, k in enumerate(("ff5a4a", "ffffff", "6ad04a")): circ(c, 170 + i * 25, 70, 9, k, 3.5)
    return s


def tray():
    s, c = new(680, 52, 140, 490)
    x0, tot, y = 206, 548, H
    poly(c, [(x0 - 36, y - 10), (x0 - 8, y - 42), (x0 + tot + 8, y - 42), (x0 + tot + 36, y - 10)], "ff9fce", 5); box(c, x0 - 38, y - 16, tot + 76, 11, 5, "ee6cab", 4)
    for i in range(16):
        a = x0 + 10 + i * (tot - 20) / 15; c.move_to(a - 4, y - 37 + (i % 3) * 2); c.line_to(a + 4, y - 34 - (i % 2) * 4)
        setc(c, ("ffffff", "ffe14a", "5fd0ff", "8be070")[i % 4]); c.set_line_width(4); c.set_line_cap(C.LINE_CAP_ROUND); c.stroke()
    return s


def big(c, n):
    burst(c, 0, 0, 58, 78, 14, "ffffff")
    if n == "donut": donut(c, 0, 0, 50, 18, 5, n=18, seed=5); circ(c, 0, 0, 17, "ffffff", 5)
    else: icon(c, n, 0, 0, 2.1, 2.4)


def cover(c, n):
    k = SQ[n][0] if n != "play" else "a8e07a"
    box(c, -82, -82, 164, 164, 10, k, 5); circ(c, 0, 0, 58, "ffffff", 0); icon(c, n, 0, 0, 3 if n == "donut" else 2.6, 2.4)


def write(path, parts):
    raw = struct.pack("<I", len(parts))
    for name, s, h in parts:
        d = bytes(s.get_data()); px = bytearray(d); px[0::4], px[2::4] = d[2::4], d[0::4]                    # (blue first there, red first here)
        raw += struct.pack("<8s3I", name, s.get_width(), h, len(px)) + bytes(px)
    open(path, "wb").write(b"TSTOui02" + struct.pack("<I", len(raw)) + zlib.compress(raw, 9)); print(path, os.path.getsize(path), "bytes;", len(raw), "unpacked")


def main():
    to = sys.argv[1] if len(sys.argv) > 1 else "ui"
    whole = lambda name, s: (name, s, s.get_height())
    tile = (b"tile", *strip(36, lambda c, n: ic(c, n, 0, 0, 32))); plain = (b"tile", *strip(40, lambda c, n: icon(c, n, 0, 0, .92)))
    write(os.path.join(to, "icons.bin"), [plain])
    write(os.path.join(to, "donut.bin"), [whole(b"back", back_donut()), plain])
    write(os.path.join(to, "covers.bin"), [whole(b"back", back_covers()), tile, (b"cover", *strip(172, cover))])
    write(os.path.join(to, "desktop.bin"), [whole(b"back", back_desktop()), whole(b"tray", tray()), tile, (b"large", *strip(164, big)),
          (b"dock", *strip(44, lambda c, n: ic(c, n, 0, 0, 40))), (b"dockbig", *strip(62, lambda c, n: ic(c, n, 0, 0, 58)))])


main()
