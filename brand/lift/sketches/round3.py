#!/usr/bin/env python3
"""Round 3: the balloon close up, the lifted counter, and a second try for the lid. Usage: round3.py <out.html>"""
import math, sys
import sketches as s
from sketches import ring, disc, path, line, clip
s.K.clear()
sk = s.sk
FULL = '<rect width="100" height="100" fill="%s"/>'


def balloon(cx, top, my, mrx, mry, R, n, inks, eq=.42, gap=0):
    """Front half of an envelope, cut by the tile. Gores meet the mouth ellipse at my."""
    o = ''
    H = my - top
    ey = top + H * eq
    def P(l, side=0):
        x = math.sin(l)
        return cx + R * x, cx + mrx * x, my + mry * math.cos(l)
    for i in range(n):
        a, b = (-math.pi/2 + math.pi*(i+gap)/n), (-math.pi/2 + math.pi*(i+1-gap)/n)
        x0, m0, y0 = P(a); x1, m1, y1 = P(b)
        o += path(f'M{x0:.1f} {top:.1f}V{ey:.1f}C{x0:.1f} {ey+H*.30:.1f} {m0:.1f} {y0-H*.26:.1f} {m0:.1f} {y0:.1f}'
                  f'Q{(m0+m1)/2:.1f} {my+mry*math.cos((a+b)/2)*1.02+ .6:.1f} {m1:.1f} {y1:.1f}C{m1:.1f} {y1-H*.26:.1f} {x1:.1f} {ey+H*.30:.1f} {x1:.1f} {ey:.1f}V{top:.1f}Z', inks[i % len(inks)])
    return o


@sk('B1 five gores, sun in the mouth')
def a(u): return balloon(50, -20, 66, 21, 9, 60, 5, 'CD') + '<ellipse cx="50" cy="66" rx="21" ry="9" fill="B"/>' + disc(50, 70, 12)
@sk('B2 three gores')
def a(u): return balloon(50, -20, 64, 22, 8, 56, 3, 'CD') + disc(50, 74, 13)
@sk('B3 seen from lower')
def a(u): return balloon(50, -30, 58, 26, 20, 66, 5, 'CD') + '<ellipse cx="50" cy="58" rx="26" ry="20" fill="B"/>' + clip(u, '<ellipse cx="50" cy="58" rx="26" ry="20"/>', disc(50, 66, 16))
@sk('B4 round mouth, one gore')
def a(u): return balloon(50, -30, 56, 28, 26, 70, 7, 'CD') + disc(50, 56, 27, 'B') + clip(u, '<circle cx="50" cy="56" r="27"/>', disc(50, 70, 20))
@sk('B5 one cloth, seams')
def a(u): return balloon(50, -30, 58, 27, 22, 70, 5, 'C', gap=.03) + '<ellipse cx="50" cy="58" rx="27" ry="22" fill="B"/>' + clip(u, '<ellipse cx="50" cy="58" rx="27" ry="22"/>', disc(50, 70, 18))
@sk('B6 whole, round, three gores')
def a(u):
    return disc(50, 46, 37, 'C') + path('M50 9A14 37 0 0 0 40 72H60A14 37 0 0 0 50 9Z', 'D') + '<ellipse cx="50" cy="74" rx="20" ry="13" fill="B"/>' + disc(50, 76, 11)
@sk('E1 counter lifts')
def a(u): return disc(50, 50, 39, 'C') + disc(50, 40, 22, 'B') + clip(u, '<circle cx="50" cy="40" r="22"/>', disc(50, 58, 21))
@sk('E2 counter lifts, seams')
def a(u): return disc(50, 50, 39, 'C') + line('M50 50L50 100M50 40L88 74M50 40L12 74', 2.4) + disc(50, 40, 23, 'B') + clip(u, '<circle cx="50" cy="40" r="23"/>', disc(50, 57, 20))
@sk('E3 lid slides up')
def a(u): return disc(50, 58, 32, 'S') + '<g>' + disc(50, 41, 32.5, 'B') + disc(50, 38, 31, 'C') + '</g>'
@sk('E4 cloth lifted from below')
def a(u):
    return clip(u, '<circle cx="50" cy="50" r="39"/>', FULL % 'C' + path('M0 100V84C24 84 26 46 50 46S76 84 100 84V100Z', 'B') + disc(50, 80, 17))
@sk('E5 tile lifted from below')
def a(u):
    return FULL % 'C' + path('M8 100C24 92 22 38 50 38S76 92 92 100Z', 'B') + disc(50, 78, 19)
@sk('E6 O with a hem')
def a(u):
    return clip(u, '<circle cx="50" cy="50" r="39"/>', FULL % 'C' + path('M50 24C64 24 70 40 72 56C73 70 66 100 50 100S27 70 28 56C30 40 36 24 50 24Z', 'B') + disc(50, 76, 22))
@sk('A9 letter, thicker')
def a(u): return clip(u, '<circle cx="50" cy="50" r="38.500"/>', disc(50, 74, 27)) + path('M50 11A39 39 0 0 0 50 89A17 39 0 0 1 50 11Z') + path('M50 11A39 39 0 0 1 50 89A17 39 0 0 0 50 11Z')
@sk('A10 letter, two-tone gores')
def a(u):
    f = lambda a, b, sw, k: path(f'M50 11A{a} 39 0 0 {sw} 50 89A{b} 39 0 0 {1-sw} 50 11Z', k)
    return clip(u, '<circle cx="50" cy="50" r="38.500"/>', disc(50, 72, 26)) + f(39, 31, 0, 'C') + f(31.5, 18, 0, 'D') + f(39, 31, 1, 'D') + f(31.5, 18, 1, 'C')
@sk('A11 tall, balloon foot')
def a(u): return clip(u, '<rect width="100" height="88"/>', disc(50, 72, 20)) + path('M50 8C25 8 12 26 12 46C12 66 28 74 36 88H50C38 76 32 62 32 46S40 14 50 8Z') + path('M50 8C75 8 88 26 88 46C88 66 72 74 64 88H50C62 76 68 62 68 46S60 14 50 8Z')
@sk('A12 fat face')
def a(u): return clip(u, '<ellipse cx="50" cy="50" rx="30" ry="37"/>', disc(50, 70, 22)) + path('M50 13C24 13 9 28 9 50S24 87 50 87C39 82 35 66 35 50S39 18 50 13Z') + path('M50 13C76 13 91 28 91 50S76 87 50 87C61 82 65 66 65 50S61 18 50 13Z')

if __name__ == '__main__':
    COL, MONO = ('#1f6fc4', '#fff1d6', '#f4582a', '#ffc53a'), ('#fff', '#111', '#111', '#111')
    cells = ''
    for i, (name, f) in enumerate(s.K):
        cells += f'<div><p>{name}</p>' + s.svg(f, f'a{i}', COL, 120) + s.svg(f, f'b{i}', MONO, 64) + '<span>' + s.svg(f, f'c{i}', COL, 32) + s.svg(f, f'd{i}', COL, 16) + s.svg(f, f'f{i}', MONO, 16) + '</span></div>'
    open(sys.argv[1], 'w').write('<meta charset=utf-8><style>body{margin:20px;background:#dcd9d2;font:13px sans-serif;display:grid;align-content:start;grid-template-columns:repeat(6,1fr);gap:16px 8px}p{margin:0 0 4px}div>svg{margin-right:6px}span{display:inline-flex;flex-direction:column;gap:5px}</style>' + cells)
