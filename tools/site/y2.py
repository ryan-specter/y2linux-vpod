#!/usr/bin/env python3
"""Cut the player out of a product picture and give it sharp wheel symbols.

Usage: python3 tools/site/y2.py PICTURE.png GLYPH_DIR
Reads the 1600 x 1600 front view of the silver player and btn_back, btn_prev, btn_next and btn_play_pause.png
from GLYPH_DIR. Writes www/assets/y2.webp (1222 px wide) and y2-611.webp, and prints where the screen and the
wheel sit, in per cent of the picture, for www/shared/poster.css. The numbers below are measured in that one
picture; another picture needs new ones. Needs Pillow.
"""
import math, os, sys
from PIL import Image, ImageDraw

SRC, GLYPHS = sys.argv[1:3]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../www/assets/')
LEFT, RIGHT, TOP, BOTTOM = 201.9, 796.3, 439.6, 1449.2   # the body's outline
X0, X1 = 193.5, 804.5                                    # the picture: both sides as wide as the side buttons need
SQUEEZE = .98                                            # the picture is 2 % too tall: this makes the wheel round
CORNER = [75.5, 74.6, 73.9, 73.3, 73.4, 73.4, 73.3, 73.9, 74.1, 75.5]   # edge distance from (76, 76), every 10 degrees
WHEEL, RADIUS, INK = (498.0, 1164.6), 182.6, (70, 72, 76)
SYMBOLS = {'back': (496.0, 1052.4, 29), 'prev': (378.0, 1163.0, 22.6), 'next': (621.0, 1162.6, 22.6), 'play_pause': (500.5, 1275.4, 22.6)}
GLASS, SCREEN_W = (248, 484, 751, 900), 458

im = Image.open(SRC).convert('RGB'); px = im.load()
for y in range(781, 804):                                # a callout's ring sits on the edge between the side buttons
    for x in range(786, 808): px[x, y] = px[x, y - 22]
for x in range(262, 737):                                # the old screen: carry the glass on, top half and bottom half
    for y in range(503, 881): px[x, y] = px[x, 500 if y < 692 else 884]
for cx, cy, h in SYMBOLS.values():                       # the soft printed symbols: wheel colour from both sides
    w = h * 1.55 + 4 if h < 25 else h * 1.45 + 4
    a, b = int(cx - w), int(cx + w)
    for y in range(int(cy - h / 2 - 5), int(cy + h / 2 + 6)):
        l, r = px[a, y], px[b, y]
        for x in range(a + 1, b): px[x, y] = tuple(round(l[i] + (r[i] - l[i]) * (x - a) / (b - a)) for i in range(3))

W = 1222; k = W / (X1 - X0); H = round((BOTTOM - TOP) * SQUEEZE * k)
pt = lambda x, y, s=1: ((x - X0) * k * s, (y - TOP) * SQUEEZE * k * s)
pic = im.resize((W, H), Image.LANCZOS, box=(X0, TOP, X1, BOTTOM))

S = 4; mask = Image.new('L', (W * S, H * S)); d = ImageDraw.Draw(mask)
def corner(cx, cy, sx, sy, back):
    """The points of one rounded corner, from the side to the end, or the other way round."""
    out = []
    for t in range(0, 91):
        i = min(t // 10, 8); r = CORNER[i] + (CORNER[i + 1] - CORNER[i]) * (t / 10 - i) - .4
        out.append(pt(cx + sx * r * math.cos(math.radians(t)), cy + sy * r * math.sin(math.radians(t)), S))
    return out[::-1] if back else out
l, r, t, b = LEFT + 75.1, RIGHT - 75.1, TOP + 75.1, BOTTOM - 75.1
d.polygon(corner(l, t, -1, -1, False) + corner(r, t, 1, -1, True) + corner(r, b, 1, 1, False) + corner(l, b, -1, 1, True), fill=255)
for y0, y1 in ((571.5, 755), (831, 915.5)):
    d.rounded_rectangle([pt(785, y0, S), pt(802.6, y1, S)], 3 * k * S, fill=255)
pic.putalpha(mask.resize((W, H), Image.LANCZOS))

for name, (cx, cy, h) in SYMBOLS.items():
    g = Image.open(os.path.join(GLYPHS, 'sol_%s.png' % name if os.path.exists(os.path.join(GLYPHS, 'sol_%s.png' % name)) else 'btn_%s.png' % name)).convert('RGBA').split()[3]
    gh = round(h * k); g = g.resize((round(g.width * gh / g.height), gh), Image.LANCZOS)
    x, y = pt(cx, cy); ink = Image.new('RGBA', g.size, INK + (255,)); ink.putalpha(g)
    pic.alpha_composite(ink, (round(x - g.width / 2), round(y - gh / 2)))

pic.save(OUT + 'y2.webp', quality=80, alpha_quality=90, method=6)
pic.resize((611, round(H / 2)), Image.LANCZOS).save(OUT + 'y2-611.webp', quality=82, alpha_quality=90, method=6)
pc = lambda v, of: '%.2f%%' % (100 * v / of)
sw = SCREEN_W * k; gx = (GLASS[0] + GLASS[2]) / 2; gy = pt(0, (GLASS[1] + GLASS[3]) / 2)[1]; wx, wy = pt(*WHEEL); R = RADIUS * k
print('aspect-ratio: %d / %d' % (W, H))
print('screen: left', pc(pt(gx, 0)[0] - sw / 2, W), 'top', pc(gy - sw * 3 / 8, H), 'width', pc(sw, W))
print('wheel: left', pc(wx - R, W), 'top', pc(wy - R, H), 'width', pc(2 * R, W), 'button inset', pc(R - 66.5 * k, 2 * R))
for f in ('y2.webp', 'y2-611.webp'): print(f, os.path.getsize(OUT + f))
