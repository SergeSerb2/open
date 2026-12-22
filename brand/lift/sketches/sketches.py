#!/usr/bin/env python3
"""Rough marks, 100 x 100 units. Usage: sketches.py <out.html>

Every sketch uses four inks: B tile, C cloth, D second cloth, S sun. The
one-color column sets C, D and S to the same ink, so an idea that lives only
in its colors falls apart there. That is the test.
"""
import math, sys


def ring(cx, cy, R, r, dy=0, ink='C', ry=None, iry=None):
    ry, iry = ry or R, iry or r
    return (f'<path fill="{ink}" fill-rule="evenodd" d="M{cx-R} {cy}a{R} {ry} 0 1 1 {2*R} 0a{R} {ry} 0 1 1 {-2*R} 0z'
            f'M{cx-r} {cy+dy}a{r} {iry} 0 1 0 {2*r} 0a{r} {iry} 0 1 0 {-2*r} 0z"/>')


def disc(x, y, r, ink='S', extra=''):
    return f'<circle cx="{x}" cy="{y}" r="{r}" fill="{ink}" {extra}/>'


def path(d, ink='C', extra=''):
    return f'<path d="{d}" fill="{ink}" {extra}/>'


def line(d, w=2.4, ink='B', extra=''):
    return f'<path d="{d}" fill="none" stroke="{ink}" stroke-width="{w}" {extra}/>'


def clip(i, shape, body):
    return f'<clipPath id="{i}">{shape}</clipPath><g clip-path="url(#{i})">{body}</g>'


def merid(cx, cy, R, ry, s):
    """Meridian from the top pole to the bottom pole; s = sine of the longitude."""
    return f'M{cx} {cy-ry}A{abs(s)*R:.2f} {ry} 0 0 {1 if s > 0 else 0} {cx} {cy+ry}'


BAL = 'M50 14C71 14 84 29 84 47C84 64 68 74 62 86H38C32 74 16 64 16 47C16 29 29 14 50 14Z'
K = []


def sk(name):
    def add(f):
        K.append((name, f))
        return f
    return add


@sk('Sunrise in the O')
def a(u):
    return ring(50, 50, 38, 21) + clip(u, '<circle cx="50" cy="50" r="17.500"/>', disc(50, 64, 15))

@sk('Sunrise, three gores')
def a(u):
    return ring(50, 50, 38, 21) + line(merid(50, 50, 38, 38, -.5)) + line(merid(50, 50, 38, 38, .5)) + ring(50, 50, 21, .01, ink='B') + clip(u, '<circle cx="50" cy="50" r="21"/>', disc(50, 66, 17))

@sk('Balloon is the counter')
def a(u):
    return disc(50, 50, 39, 'C') + path('M50 24C63 24 69 33 69 43C69 54 60 60 57 69H43C40 60 31 54 31 43C31 33 37 24 50 24Z', 'B') + disc(50, 45, 9)

@sk('Sun through a hoop')
def a(u):
    b = 'M12 60a38 17 0 0 0 76 0l-8 0a30 9.500 0 0 1 -60 0z'
    return path('M12 60a38 17 0 0 1 76 0h-8a30 9.500 0 0 0 -60 0z', 'D') + disc(50, 45, 23) + path(b)

@sk('Valve: the lid lifts off')
def a(u):
    return disc(50, 56, 34, 'C') + disc(50, 56, 25, 'S') + disc(58, 40, 25, 'B') + disc(58, 38, 22, 'D')

@sk('Tile is cloth, round way out')
def a(u):
    return '<rect width="100" height="100" fill="C"/>' + ''.join(line(f'M50 46Q{50+60*math.cos(t+.35):.1f} {46+60*math.sin(t+.35):.1f} {50+100*math.cos(t):.1f} {46+100*math.sin(t):.1f}', 1.8, 'D') for t in [i*math.pi/4 for i in range(8)]) + disc(50, 46, 24, 'B') + clip(u, '<circle cx="50" cy="46" r="24"/>', disc(50, 62, 18))

@sk('Tile is cloth, a slit')
def a(u):
    return '<rect width="100" height="100" fill="C"/>' + path('M50 6C76 30 76 70 50 94C24 70 24 30 50 6Z', 'B') + clip(u, '<path d="M50 6C76 30 76 70 50 94C24 70 24 30 50 6Z"/>', disc(50, 62, 15))

@sk('Two flaps')
def a(u):
    return '<rect width="100" height="100" fill="B"/>' + disc(50, 74, 20) + path('M0 0H52C50 40 34 66 10 100H0Z') + path('M100 0H48C50 40 66 66 90 100H100Z', 'D')

@sk('Sail before the sun')
def a(u):
    return disc(64, 38, 24) + path('M14 34Q40 46 72 34Q66 60 74 86Q44 76 16 86Q24 60 14 34Z')

@sk('Corner of the sail lifts')
def a(u):
    return disc(68, 33, 19) + path('M14 24Q14 14 24 14H50Q52 48 86 50V76Q86 86 76 86H24Q14 86 14 76Z') + path('M50 14Q52 48 86 50Q58 44 50 14Z', 'D')

@sk('Two gores hold the light')
def a(u):
    return path('M50 10A40 40 0 0 0 50 90A21 40 0 0 1 50 10Z') + path('M50 10A40 40 0 0 1 50 90A21 40 0 0 0 50 10Z', 'D') + disc(50, 58, 12)

@sk('Fan of gores')
def a(u):
    o = ''
    for i in range(5):
        t0, t1 = math.pi + i*math.pi/5 + .05, math.pi + (i+1)*math.pi/5 - .05
        P = lambda r, t: f'{50+r*math.cos(t):.1f} {76+r*math.sin(t):.1f}'
        o += path(f'M{P(20,t0)}L{P(40,t0)}Q{P(56,(t0+t1)/2)} {P(40,t1)}L{P(20,t1)}Z', 'C' if i % 2 == 0 else 'D')
    return o + path('M34 76a16 16 0 0 1 32 0z', 'S')

@sk('Ribbon, one end lifts')
def a(u):
    return line('M78 20C62 20 50 24 38 32A28 28 0 1 0 64 34', 17, 'C') + disc(50, 57, 11)

@sk('Balloon carries a window')
def a(u):
    return ring(50, 40, 30, 14) + '<rect x="37" y="77" width="26" height="15" rx="4" fill="S"/>' + line('M40 68V78M60 68V78', 3, 'C')

@sk('O leaves the clouds')
def a(u):
    return clip(u, '<path d="M0 0H100V70Q80 60 66 70T36 72T0 70Z"/>', ring(50, 50, 38, 20) + disc(50, 60, 13)) + line('M6 82Q22 74 36 82T66 80T96 82', 5, 'D')

@sk('Wide slab O')
def a(u):
    return ring(50, 50, 42, 13, ry=34, iry=22) + clip(u, '<ellipse cx="50" cy="50" rx="10" ry="19"/>', disc(50, 64, 11))

@sk('Domes inside domes')
def a(u):
    return ''.join(path(f'M{50-r} {70}a{r} {r*1.25:.0f} 0 0 1 {2*r} 0z', k) for r, k in ((40, 'C'), (31, 'B'), (26, 'D'), (17, 'B'), (12, 'S')))

@sk('Petal ring')
def a(u):
    return ''.join(f'<path transform="rotate({i*60} 50 50)" d="M50 12C66 12 74 22 70 38L50 32Z" fill="{"C" if i%2 else "D"}"/>' for i in range(6)) + disc(50, 50, 10)

@sk('Slices rise')
def a(u):
    return clip(u, '<circle cx="50" cy="52" r="38"/>', '<rect y="70" width="100" height="30" fill="C"/><rect y="50" width="100" height="15" fill="D"/><rect y="33" width="100" height="11" fill="C"/>') + disc(50, 20, 9)

@sk('Top half lifts')
def a(u):
    return path('M12 44A38 38 0 0 1 88 44H69A19 19 0 0 0 31 44Z') + path('M12 58A38 38 0 0 0 88 58H69A19 19 0 0 1 31 58Z', 'D') + disc(50, 51, 11)

@sk('Crown lifts on one side')
def a(u):
    return path('M12 54A38 38 0 0 0 88 54H69A19 19 0 0 1 31 54Z') + f'<g transform="rotate(-16 12 50) translate(0 -3)">{path("M12 50A38 38 0 0 1 88 50H69A19 19 0 0 0 31 50Z", "D")}</g>' + disc(50, 50, 11)

@sk('Doorway in the balloon')
def a(u):
    return path(BAL) + path('M37 86V56a13 13 0 0 1 26 0V86Z', 'B') + disc(50, 60, 8.5)

@sk('Window O in the wind')
def a(u):
    return f'<path fill="C" fill-rule="evenodd" d="M14 22Q50 34 86 18Q94 50 86 84Q50 72 14 84Q6 50 14 22ZM30 40Q50 46 71 37Q76 52 71 65Q50 58 30 66Q26 54 30 40Z"/>' + disc(50, 53, 7)

@sk('One gore is the sidebar')
def a(u):
    return ring(50, 50, 38, 20, ink='D') + clip(u, f'<path d="M50 12A38 38 0 0 0 50 88A24 38 0 0 1 50 12Z"/>', ring(50, 50, 38, 20, ink='C')) + disc(56, 57, 11)

@sk('Eclipse')
def a(u):
    return disc(50, 50, 38, 'S') + disc(50, 43, 31, 'C')

@sk('Look up, five gores')
def a(u):
    o = disc(50, 50, 39, 'C')
    for t in (-150, -100, -45, 20, 90, 160):
        x, y = 50+39*math.cos(math.radians(t)), 50+39*math.sin(math.radians(t))
        o += line(f'M50 62Q{(50+x)/2+(x-50)*.25:.1f} {(62+y)/2+(y-62)*.05:.1f} {x:.1f} {y:.1f}', 2.6)
    return o + '<ellipse cx="50" cy="62" rx="17" ry="14" fill="B"/><ellipse cx="50" cy="62" rx="13" ry="10.500" fill="S"/>'

@sk('Close to the mouth')
def a(u):
    o = ''
    for i, (x0, x1) in enumerate(((-60, -20), (-20, 25), (25, 75), (75, 120), (120, 160))):
        m = lambda x: 50 + (x-50)*.22
        o += path(f'M{x0} -5C{x0} 34 {m(x0)} 48 {m(x0)} 68H{m(x1)}C{m(x1)} 48 {x1} 34 {x1} -5Z', 'C' if i % 2 else 'D')
    return o + disc(50, 83, 10)

@sk('Balloon as sunrise')
def a(u):
    return clip(u, '<rect width="100" height="100"/>', disc(50, 92, 58, 'C') + ''.join(path(f'M50 34A{58*a} 58 0 0 {s} 50 150A{58*b} 58 0 0 {1-s} 50 34Z', 'D') for a, b, s in ((.75, .3, 0), (.75, .3, 1))) + disc(50, 92, 14))

@sk('O lifts off its shadow')
def a(u):
    return ring(50, 42, 32, 17) + clip(u, '<circle cx="50" cy="42" r="14"/>', disc(50, 53, 12)) + '<ellipse cx="50" cy="88" rx="24" ry="4" fill="D"/>'

@sk('Seam opens')
def a(u):
    return disc(50, 50, 39, 'C') + path('M50 11C58 32 66 42 66 56A16 16 0 0 1 34 56C34 42 42 32 50 11Z', 'B') + disc(50, 57, 11)


def ink(body, c):
    for k, v in zip('BCDS', c):
        body = body.replace(f'"{k}"', f'"{v}"')
    return body


def svg(f, u, c, n):
    return f'<svg width="{n}" height="{n}" viewBox="0 0 100 100"><clipPath id="t{u}"><rect width="100" height="100" rx="22"/></clipPath><g clip-path="url(#t{u})">' + ink('<rect width="100" height="100" fill="B"/>' + f('c'+u), c) + '</g></svg>'


if __name__ == '__main__':
    COL, MONO = ('#1f6fc4', '#fff1d6', '#f4582a', '#ffc53a'), ('#fff', '#111', '#111', '#111')
    cells = ''
    for i, (name, f) in enumerate(K):
        cells += f'<div><p><b>{i+1}</b> {name}</p>' + svg(f, f'a{i}', COL, 130) + svg(f, f'b{i}', MONO, 90) + '<span>' + svg(f, f'c{i}', COL, 32) + svg(f, f'd{i}', COL, 16) + svg(f, f'e{i}', MONO, 32) + svg(f, f'f{i}', MONO, 16) + '</span></div>'
    open(sys.argv[1], 'w').write('<meta charset=utf-8><style>body{margin:20px;background:#dcd9d2;font:13px sans-serif;display:grid;align-content:start;grid-template-columns:repeat(5,1fr);gap:16px}p{margin:0 0 4px}div>svg{margin-right:6px}span{display:inline-flex;flex-direction:column;gap:5px}</style>' + cells)
