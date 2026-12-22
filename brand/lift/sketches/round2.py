#!/usr/bin/env python3
"""Round 2: variations of the three ideas that survived, plus the sail. Usage: round2.py <out.html>"""
import math, sys
import sketches as s
from sketches import ring, disc, path, line, clip
s.K.clear()
sk = s.sk
FULL = '<rect width="100" height="100" fill="%s"/>'


def gores2(cx, cy, R, w, l='C', r='D', wr=None):
    """Two crescents: w is the half width of the opening at the middle."""
    wr = w if wr is None else wr
    return (path(f'M{cx} {cy-R}A{R} {R} 0 0 0 {cx} {cy+R}A{w} {R} 0 0 1 {cx} {cy-R}Z', l)
            + path(f'M{cx} {cy-R}A{R} {R} 0 0 1 {cx} {cy+R}A{wr} {R} 0 0 0 {cx} {cy-R}Z', r))


# A: the letter is two gores
@sk('A1 even, sun behind')
def a(u): return disc(50, 60, 20) + gores2(50, 50, 39, 17)
@sk('A2 one cloth')
def a(u): return disc(50, 60, 20) + gores2(50, 50, 39, 17, 'C', 'C')
@sk('A3 big sun low')
def a(u): return clip(u, '<circle cx="50" cy="50" r="38.500"/>', disc(50, 72, 27)) + gores2(50, 50, 39, 19)
@sk('A4 turned to one side')
def a(u): return clip(u, '<circle cx="50" cy="50" r="38"/>', disc(56, 60, 17)) + path('M50 11A39 39 0 0 0 50 89A5 39 0 0 0 50 11Z') + path('M50 11A39 39 0 0 1 50 89A29 39 0 0 0 50 11Z', 'D')
@sk('A5 four gores')
def a(u):
    f = lambda a, b, sw, k: path(f'M50 11A{a} 39 0 0 {sw} 50 89A{b} 39 0 0 {1-sw} 50 11Z', k)
    return disc(50, 60, 17) + f(39, 29, 0, 'C') + f(28, 14, 0, 'D') + f(39, 29, 1, 'C') + f(28, 14, 1, 'D')
@sk('A6 flat mouth')
def a(u):
    return disc(50, 63, 18) + path('M50 10C26 10 11 27 11 47C11 65 27 74 34 88H42C36 72 33 62 33 49C33 32 40 18 50 10Z') + path('M50 10C74 10 89 27 89 47C89 65 73 74 66 88H58C64 72 67 62 67 49C67 32 60 18 50 10Z', 'D')
@sk('A7 wide O')
def a(u): return disc(50, 58, 17) + path('M50 16C24 16 8 30 8 50S24 84 50 84C38 76 34 64 34 50S38 24 50 16Z') + path('M50 16C76 16 92 30 92 50S76 84 50 84C62 76 66 64 66 50S62 24 50 16Z', 'D')
@sk('A8 tile is the light')
def a(u): return FULL % 'S' + disc(50, 60, 14, 'B') + gores2(50, 50, 39, 17)

# B: the O opens
def half(cx, cy, R, r, up, k):
    sw = 1 if up else 0
    return path(f'M{cx-R} {cy}A{R} {R} 0 0 {sw} {cx+R} {cy}H{cx+r}A{r} {r} 0 0 {1-sw} {cx-r} {cy}Z', k)
@sk('B1 sun on the horizon')
def a(u): return half(50, 43, 36, 19, 1, 'C') + half(50, 56, 36, 19, 0, 'D') + path('M34 56a16 16 0 0 1 32 0z', 'S')
@sk('B2 lower half full')
def a(u): return half(50, 45, 37, 20, 1, 'C') + path('M13 53H87A37 37 0 0 1 13 53Z', 'D') + path('M34 49a16 16 0 0 1 32 0z', 'S')
@sk('B3 dome of gores')
def a(u):
    return path('M13 47A37 37 0 0 1 87 47H69A19 19 0 0 0 31 47Z') + line('M37 34L27 14M63 34L73 14', 3) + half(50, 58, 37, 19, 0, 'C') + disc(50, 55, 13)
@sk('B4 small lift')
def a(u): return half(50, 47, 38, 19, 1, 'C') + half(50, 53, 38, 19, 0, 'C') + clip(u, '<rect width="100" height="53"/>', disc(50, 53, 15))
@sk('B5 crown shifts')
def a(u): return half(56, 45, 34, 17, 1, 'D') + half(44, 54, 34, 17, 0, 'C') + disc(50, 50, 11)
@sk('B6 sun lifts the lid')
def a(u): return disc(50, 50, 22) + path('M12 40A38 34 0 0 1 88 40A60 40 0 0 0 12 40Z') + path('M12 58A38 34 0 0 0 88 58A60 40 0 0 1 12 58Z', 'D')
@sk('B7 O in slices')
def a(u):
    return clip(u, f'<path clip-rule="evenodd" d="M12 50a38 38 0 1 1 76 0a38 38 0 1 1 -76 0zM32 50a18 18 0 1 0 36 0a18 18 0 1 0 -36 0z"/>', '<rect width="100" height="29" fill="C"/><rect y="32" width="100" height="22" fill="D"/><rect y="57" width="100" height="50" fill="C"/>') + disc(50, 50, 12)
@sk('B8 arch over a bowl')
def a(u): return path('M16 52V44A34 34 0 0 1 84 44V52H67V44A17 17 0 0 0 33 44V52Z') + path('M16 59H84A34 30 0 0 1 16 59Z', 'D') + disc(50, 46, 11)

# C: the tile is the cloth
def rays(cx, cy, n, off, w, ink, bend=.12, r0=0):
    o = ''
    for i in range(n):
        t = off + i * math.tau / n
        o += line(f'M{cx+r0*math.cos(t):.1f} {cy+r0*math.sin(t):.1f}Q{cx+50*math.cos(t+bend):.1f} {cy+50*math.sin(t+bend):.1f} {cx+110*math.cos(t):.1f} {cy+110*math.sin(t):.1f}', w, ink)
    return o
def hole(u, cx, cy, r, sy, sr): return disc(cx, cy, r, 'B') + clip(u, f'<circle cx="{cx}" cy="{cy}" r="{r}"/>', disc(cx, sy, sr))
@sk('C1 high way out')
def a(u): return FULL % 'C' + rays(50, 40, 7, .22, 1.6, 'D') + hole(u, 50, 40, 25, 62, 24)
@sk('C2 gores, two cloths')
def a(u):
    o = FULL % 'C'
    for i in range(0, 8, 2):
        t, d = i*math.pi/4 + .39, math.pi/4
        o += path(f'M50 42L{50+120*math.cos(t):.0f} {42+120*math.sin(t):.0f}L{50+120*math.cos(t+d):.0f} {42+120*math.sin(t+d):.0f}Z', 'D')
    return o + hole(u, 50, 42, 26, 62, 23)
@sk('C3 big hole')
def a(u): return FULL % 'C' + hole(u, 50, 50, 35, 74, 32)
@sk('C4 pulled open')
def a(u):
    d = 'M50 18C68 18 82 34 82 54C82 72 68 82 50 82S18 72 18 54C18 34 32 18 50 18Z'
    return FULL % 'C' + path('M50 -5C49 10 48 14 50 18C52 14 51 10 50 -5Z', 'D') + path(d, 'B') + clip(u, f'<path d="{d}"/>', disc(50, 74, 24))
@sk('C5 two flaps, round')
def a(u):
    d = 'M50 0C52 20 80 28 80 56A30 30 0 0 1 20 56C20 28 48 20 50 0Z'
    return FULL % 'C' + '<rect x="50" width="50" height="100" fill="D"/>' + path(d, 'B') + clip(u, f'<path d="{d}"/>', disc(50, 72, 24)) + line('M50 86V100', 2)
@sk('C6 rim')
def a(u): return FULL % 'D' + ring(50, 46, 36, 25) + hole(u, 50, 46, 25, 66, 22)
# D: the sail
@sk('D1 sail with a round opening')
def a(u): return path('M12 20Q50 30 88 16Q94 50 86 84Q50 76 14 88Q8 52 12 20Z') + hole(u, 50, 52, 20, 66, 17)
@sk('D2 window full of wind')
def a(u): return path('M36 16Q64 22 88 14Q96 50 86 84Q62 78 34 86Q44 50 36 16Z') + path('M12 18Q22 20 31 17Q39 50 29 86Q20 88 12 86Q4 52 12 18Z', 'D') + disc(64, 50, 13)

if __name__ == '__main__':
    COL, MONO = ('#1f6fc4', '#fff1d6', '#f4582a', '#ffc53a'), ('#fff', '#111', '#111', '#111')
    cells = ''
    for i, (name, f) in enumerate(s.K):
        cells += f'<div><p>{name}</p>' + s.svg(f, f'a{i}', COL, 120) + s.svg(f, f'b{i}', MONO, 64) + '<span>' + s.svg(f, f'c{i}', COL, 32) + s.svg(f, f'd{i}', COL, 16) + s.svg(f, f'f{i}', MONO, 16) + '</span></div>'
    open(sys.argv[1], 'w').write('<meta charset=utf-8><style>body{margin:20px;background:#dcd9d2;font:13px sans-serif;display:grid;align-content:start;grid-template-columns:repeat(6,1fr);gap:16px 8px}p{margin:0 0 4px}div>svg{margin-right:6px}span{display:inline-flex;flex-direction:column;gap:5px}</style>' + cells)
