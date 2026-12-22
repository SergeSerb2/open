#!/usr/bin/env python3
"""The three finished marks for Open, drawn from numbers.

  1 gores   The letter O is two gores of cloth, and the light is between them.
  2 wayout  The tile is blue cloth. A hemmed round opening shows the sunrise.
  3 flyaway The tile is two flaps of cloth. The wind takes one, and the sun is behind it.

art(key, n)    -> list of layers (name, body, defs) in n x n units
svg(key, n)    -> one flat square SVG (the system or the caller cuts the corners)
mono(key, n)   -> the one-color version on a transparent ground, ink = currentColor

512 and 1024 share one drawing with all details. 128 drops the folds and
stitches. 64, 32 and 16 are separate drawings with edges on whole pixels.
"""
import math

KEYS = ('gores', 'wayout', 'flyaway')
TITLE = {'gores': 'Two Gores', 'wayout': 'Way Out', 'flyaway': 'Flyaway'}
CREAM, CREAM2 = '#fff3dc', '#f0d3a4'
f = lambda v: f'{v:.2f}'.rstrip('0').rstrip('.')


def P(d, fill, extra=''):
    return f'<path d="{d}" fill="{fill}"{" " + extra if extra else ""}/>'


def C(x, y, r, fill, extra=''):
    return f'<circle cx="{f(x)}" cy="{f(y)}" r="{f(r)}" fill="{fill}"{" " + extra if extra else ""}/>'


def L(d, w, ink, extra=''):
    return f'<path d="{d}" fill="none" stroke="{ink}" stroke-width="{f(w)}" stroke-linecap="round"{" " + extra if extra else ""}/>'


def lin(i, stops, x1=0, y1=0, x2=0, y2=1024):
    s = ''.join(f'<stop offset="{o}" stop-color="{c[:7]}"' + (f' stop-opacity="{int(c[7:9], 16)/255:.2f}"' if len(c) > 7 else '') + '/>' for o, c in stops)
    return f'<linearGradient id="{i}" gradientUnits="userSpaceOnUse" x1="{f(x1)}" y1="{f(y1)}" x2="{f(x2)}" y2="{f(y2)}">{s}</linearGradient>'


def rad(i, stops, cx, cy, r):
    return lin(i, stops).replace('linearGradient', 'radialGradient').replace('x1="0" y1="0" x2="0" y2="1024"', f'cx="{f(cx)}" cy="{f(cy)}" r="{f(r)}"')


def full(n, ink):
    return f'<rect width="{n}" height="{n}" fill="{ink}"/>'


def rho(R, w):
    """Radius of the arc that goes through both poles and is w from the axis at the middle."""
    return (R*R + w*w) / (2*w)


def gore(cx, cy, R, a, b, side, r=None):
    """Cloth between two arcs; a > b are the half widths, side is -1 (left) or 1.
    r < R moves the poles of the inner arc in, so the ring stays closed."""
    s, r = (0 if side < 0 else 1), r or R
    return (f'M{f(cx)} {f(cy-R)}A{f(rho(R, a))} {f(rho(R, a))} 0 0 {s} {f(cx)} {f(cy+R)}V{f(cy+r)}'
            f'A{f(rho(r, b))} {f(rho(r, b))} 0 0 {1-s} {f(cx)} {f(cy-r)}Z')


def split_sun(cx, cy, r, w, sy, sr):
    """The sun (cx, sy, sr) where it shows inside a split with poles r and half width w."""
    q = rho(r, w)
    half = lambda y: math.sqrt(q*q - (y-cy)**2) - (q - w)
    lo, hi = sy-sr, sy
    for _ in range(60):
        y = (lo+hi)/2
        if math.sqrt(max(0, sr*sr-(y-sy)**2)) < half(y):
            lo = y
        else:
            hi = y
    x = half(lo)
    return f'M{f(cx-x)} {f(lo)}A{f(sr)} {f(sr)} 0 0 1 {f(cx+x)} {f(lo)}A{f(q)} {f(q)} 0 0 1 {f(cx)} {f(cy+r)}A{f(q)} {f(q)} 0 0 1 {f(cx-x)} {f(lo)}Z'


def meet(cx, cy, r, sy, sr):
    """Where a sun (cx, sy, sr) crosses a round opening: half chord and height."""
    d = sy - cy
    y = (r*r - sr*sr + d*d) / (2*d)
    return math.sqrt(r*r - y*y), cy + y


def cap(cx, cy, r, sy, sr):
    """The part of the sun that shows in the opening."""
    x, y = meet(cx, cy, r, sy, sr)
    return f'M{f(cx-x)} {f(y)}A{f(sr)} {f(sr)} 0 {0 if y < sy else 1} 1 {f(cx+x)} {f(y)}A{f(r)} {f(r)} 0 {0 if y > cy else 1} 1 {f(cx-x)} {f(y)}Z'


def above(cx, cy, r, sy, sr):
    """The sky that is left in the opening above the sun."""
    x, y = meet(cx, cy, r, sy, sr)
    return f'M{f(cx-x)} {f(y)}A{f(r)} {f(r)} 0 {1 if y > cy else 0} 1 {f(cx+x)} {f(y)}A{f(sr)} {f(sr)} 0 {0 if y < sy else 1} 0 {f(cx-x)} {f(y)}Z'


# --- 1 Two Gores -------------------------------------------------------------
def ellip(cx, cy, r, w):
    """The whole opening between the two gores."""
    q = f(rho(r, w))
    return f'M{f(cx)} {f(cy-r)}A{q} {q} 0 0 1 {f(cx)} {f(cy+r)}A{q} {q} 0 0 1 {f(cx)} {f(cy-r)}Z'


def gores(n):
    b = 1024 if n >= 128 else n
    tile = ('tile', full(b, 'url(#tile)'), lin('tile', [(0, '#ff8a3a'), (1, '#ea4c17')], y2=b))
    sky = lin('sky', [(0, '#0f47a6'), (1, '#5fb0ee')], y1=b*.14, y2=b*.86)
    if n >= 128:
        cx, cy, R, r, w = 512, 512, 380, 366, 204
        out = [tile, ('opening', P(ellip(cx, cy, r+4, w+6), 'url(#sky)'), sky),
               ('sun', C(cx, cy+130, 244, 'url(#sun)'), lin('sun', [(0, '#ffe27a'), (1, '#ffbf28')], y1=cy-114, y2=cy+R))]
        # Each fold is drawn whole, from the outside in, so no hairline shows between two folds.
        folds = ((R, '#f6dcb0'), (326, '#fff6e6'), (258, '#ffe3b0')) if n >= 512 else ((R, '#fff3dc'), (262, '#ffe3b0'))
        out.append(('cloth', ''.join(P(gore(cx, cy, R, a, w, side, r), ink) for a, ink in folds for side in (-1, 1)), ''))
        return out
    c = n/2
    R, r, w, sr, sy = {64: (25, 24, 13.5, 16, 8.5), 32: (13, 12, 7, 8.2, 4.5), 16: (7, 6.4, 4, 4.6, 2.6)}[n]
    return [tile, ('opening', P(ellip(c, c, r, w+.2), '#1757b8'), ''), ('sun', C(c, c+sy, sr, '#ffcb35'), ''),
            ('cloth', P(gore(c, c, R, R, w, -1, r), CREAM) + P(gore(c, c, R, R, w, 1, r), CREAM), '')]


# --- 2 Way Out ---------------------------------------------------------------
def panels(cx, cy, n, off, bend, tones):
    """Gores that run into the opening, one flat tint each."""
    q = lambda r, a: f'{f(cx+r*math.cos(a))} {f(cy+r*math.sin(a))}'
    e = lambda t: (q(60, t), q(430, t+bend), q(1100, t+bend*.4))
    body = ''
    for i in range(n):
        a, b = e(off+i/n*math.tau), e(off+(i+1)/n*math.tau)
        body += P(f'M{a[0]}Q{a[1]} {a[2]}L{b[2]}Q{b[1]} {b[0]}Z', tones[i % len(tones)])
    return body


def wayout(n):
    if n >= 128:
        cx, cy, R, r = 512, 512, 322, 242
        sy, sr = cy+172, 218
        body, defs = full(1024, '#2a75cc') + panels(cx, cy, 12, .10, .20, ('#2f7fd8', '#246bc0')), ''
        out = [('cloth', body, defs)]
        out.append(('sky', C(cx, cy, r+6, 'url(#sky)'), lin('sky', [(0, '#c93a1c'), (.5, '#f8773a'), (1, '#ffc07a')], y1=cy-r, y2=cy+r)))
        out.append(('sun', P(cap(cx, cy, r+6, sy, sr), 'url(#sun)'), lin('sun', [(0, '#fff0a0'), (1, '#ffc93a')], y1=sy-sr, y2=cy+r)))
        hem = f'M{cx-R} {cy}a{R} {R} 0 1 1 {2*R} 0a{R} {R} 0 1 1 {-2*R} 0zM{cx-r} {cy}a{r} {r} 0 1 0 {2*r} 0a{r} {r} 0 1 0 {-2*r} 0z'
        h = P(hem, 'url(#hem)', 'fill-rule="evenodd"')
        if n >= 512:
            m = (R + r)/2
            k = math.tau*m/52
            h += C(cx, cy, m, 'none', f'stroke="#c98f4c" stroke-width="7" stroke-linecap="round" stroke-dasharray="{f(k*.52)} {f(k*.48)}"')
        out.append(('hem', h, rad('hem', [(0, '#ffcf8c'), (r/R, '#ffe2b4'), (r/R+.1, '#fff6e4'), (.93, '#fff1d8'), (1, '#e6c08a')], cx, cy, R)))
        return out
    c = n/2
    R, r, sy, sr = {64: (22, 16, 12, 15), 32: (11, 8, 6, 7.5), 16: (6, 4.2, 3.4, 4.2)}[n]
    return [('cloth', full(n, 'url(#cloth)'), lin('cloth', [(0, '#3585de'), (1, '#1d5cb0')], y2=n)),
            ('hem', C(c, c, R, CREAM), ''), ('sky', C(c, c, r, '#ea5a26'), ''),
            ('sun', P(cap(c, c, r, c+sy, sr), '#ffcb35'), '')]


# --- 3 Flyaway ---------------------------------------------------------------
# Two flaps hang from one point. Each fold is a cubic from that point; the folds
# of a flap are steps between its free edge and its far edge.
FLAP = {
    'left': (((680, -30), (610, 340), (344, 404), (270, 1060)), ((560, -200), (300, -140), (-300, 60), (-1100, 900))),
    'right': (((680, -30), (724, 372), (866, 520), (1080, 604)), ((760, -200), (860, 0), (980, 60), (1300, 120))),
}
TONES = {'left': ('#fff5e2', '#fae8c8', '#fff5e2'), 'right': ('#f4571f', '#de4513')}


def mix(a, b, t):
    return [(p[0]+(q[0]-p[0])*t, p[1]+(q[1]-p[1])*t) for p, q in zip(a, b)]


def bez(c, t):
    k = ((1-t)**3, 3*(1-t)**2*t, 3*(1-t)*t*t, t**3)
    return tuple(sum(k[i]*c[i][j] for i in range(4)) for j in (0, 1))


def cub(c, rev=False, move=True):
    c = c[::-1] if rev else c
    return (f'M{f(c[0][0])} {f(c[0][1])}' if move else f'L{f(c[0][0])} {f(c[0][1])}') + 'C' + ' '.join(f'{f(x)} {f(y)}' for x, y in c[1:])


def flap(side, folds):
    edge, far = FLAP[side]
    body = ''
    for i, (t0, t1) in enumerate(zip(folds, folds[1:])):
        a, b = mix(edge, far, max(0, t0-.003)), mix(edge, far, t1)
        body = P(cub(a) + cub(b, True, False) + 'Z', TONES[side][i]) + body
    return body


def flyaway(n):
    if n >= 128:
        sx, sy, sr = 640, 726, 232
        out = [('sky', full(1024, 'url(#sky)'), lin('sky', [(0, '#0d3f9c'), (.5, '#2377d2'), (1, '#8cc9f2')])),
               ('sun', C(sx, sy, sr, 'url(#sun)'), lin('sun', [(0, '#fff0a8'), (.5, '#ffd84a'), (1, '#ffbf28')], y1=sy-sr, y2=sy+sr))]
        fl, fr = ((0, .13, .34, 1), (0, .36, 1)) if n >= 512 else ((0, .16, 1), (0, 1))
        out.append(('right', flap('right', fr), ''))
        out.append(('left', flap('left', fl), ''))
        return out
    k = n/1024
    pt = lambda c: [(x*k, y*k) for x, y in c]
    e, r = pt(FLAP['left'][0]), pt(FLAP['right'][0])
    sx, sy, sr = {64: (40, 45, 14.5), 32: (20, 22.5, 7.5), 16: (10, 11.5, 4)}[n]
    return [('sky', full(n, '#1a63c4'), ''), ('sun', C(sx, sy, sr, '#ffd23c'), ''),
            ('right', P(cub(r) + f'V{-n}Z', '#ee4d1c'), ''), ('left', P(cub(e) + f'H{-n}V{-n}H{f(e[0][0])}Z', CREAM), '')]


ART = {'gores': gores, 'wayout': wayout, 'flyaway': flyaway}


def mono(key, n, size=None, ink='currentColor'):
    """One ink, no tile. Three drawings: 16, 32 and large."""
    b = 16 if n <= 20 else 32 if n <= 40 else 1024
    c = b/2
    if key == 'gores':
        # The sun grows out of the foot. With a gap around it, it became a dot in a ring at 16 px and a slit eye above.
        R, r, w, sy, sr = {16: (7.5, 6.7, 4.4, 6, 5.2), 32: (15, 13.6, 9, 12, 10.4), 1024: (470, 430, 285, 370, 330)}[b]
        body = P(gore(c, c, R, R, w, -1, r) + gore(c, c, R, R, w, 1, r), ink) + P(split_sun(c, c, r+.02*b, w+.012*b, c+sy, sr), ink)
    elif key == 'wayout':
        R, r, sy, sr = {16: (7.5, 5.4, 5, 5.2), 32: (15, 10.6, 9.5, 10), 1024: (470, 336, 280, 300)}[b]
        body = P(f'M{f(c-R)} {f(c)}a{f(R)} {f(R)} 0 1 1 {f(2*R)} 0a{f(R)} {f(R)} 0 1 1 {f(-2*R)} 0z' + above(c, c, r, c+sy, sr), ink, 'fill-rule="evenodd"')
    else:
        # The tile itself, cut by the opening. The corner radius belongs to the mark here.
        m, q, sx, sy, sr = {16: (.5, 3.6, 10.2, 11.2, 3.3), 32: (1, 7.2, 20.3, 22.3, 6.6), 1024: (42, 226, 648, 716, 212)}[b]
        k = b/1024
        e = [(x*k, y*k) for x, y in ((676, 42), (606, 372), (352, 420), (282, 982))]
        r = [(x*k, y*k) for x, y in ((746, 42), (776, 352), (880, 476), (982, 532))]
        lo, hi = m, b-m
        body = P(f'M{f(lo+q)} {f(lo)}H{f(e[0][0])}C' + ' '.join(f'{f(x)} {f(y)}' for x, y in e[1:3]) + f' {f(e[3][0])} {f(hi)}H{f(lo+q)}A{f(q)} {f(q)} 0 0 1 {f(lo)} {f(hi-q)}V{f(lo+q)}A{f(q)} {f(q)} 0 0 1 {f(lo+q)} {f(lo)}Z'
                 f'M{f(r[0][0])} {f(lo)}C' + ' '.join(f'{f(x)} {f(y)}' for x, y in r[1:3]) + f' {f(hi)} {f(r[3][1])}V{f(lo+q)}A{f(q)} {f(q)} 0 0 0 {f(hi-q)} {f(lo)}Z', ink) + C(sx, sy, sr, ink)
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{size or n}" height="{size or n}" viewBox="0 0 {b} {b}">{body}</svg>'


def art(key, n):
    return ART[key](n)


def svg(key, n, size=None, uid=''):
    base = 1024 if n >= 128 else n
    ls = art(key, n)
    s = f'<svg xmlns="http://www.w3.org/2000/svg" width="{size or n}" height="{size or n}" viewBox="0 0 {base} {base}"><defs>' + ''.join(d for _, _, d in ls) + '</defs>' + ''.join(b for _, b, _ in ls) + '</svg>'
    if uid:
        import re
        s = re.sub(r'id="(\w+)"', rf'id="{uid}\1"', s)
        s = re.sub(r'url\(#(\w+)\)', rf'url(#{uid}\1)', s)
    return s


# --- files -------------------------------------------------------------------
SIZES = (16, 32, 64, 128, 512, 1024)


def outline(n):
    """The tile of the web, Windows and Linux files. macOS cuts its own corners."""
    if n < 128:
        r = {16: 3.5, 32: 7, 64: 14}[n]
        return f'<rect width="{n}" height="{n}" rx="{r}"/>'
    R = 265     # fits the corner that Apple's icon tool cuts: 1 px of 1024, 7 px in the first two rows
    a, b, c, d, e, g, h = (R*v for v in (1.528665, 1.08849296, .86840694, .63149379, .07491139, .37282383, .16905956))
    q = [(a, 0), (b, 0), (c, 0), (d, e), (g, h), (h, g), (e, d), (0, c), (0, b), (0, a)]    # one corner, from the top edge to the left edge
    out = 'M'
    for i in range(4):
        pts = q
        for _ in range(i):
            pts = [(y, 1024-x) for x, y in pts]
        out += ('L' if i else '') + f'{f(pts[0][0])} {f(pts[0][1])}C' + ' '.join(f'{f(x)} {f(y)}' for x, y in pts[1:])
    return f'<path d="{out}Z"/>'


def trimmed(key, n):
    """The layers for a flat picture. Flyaway's sky ends under the flaps, so no blue shows at the edge of the tile."""
    ls = art(key, n)
    if key == 'flyaway':
        k = (1024 if n >= 128 else n)/1024
        e, r = ([(x*k+d*k, y*k) for x, y in FLAP[side][0]] for side, d in (('left', -24), ('right', 24)))
        fill = 'url(#sky)' if n >= 128 else '#1a63c4'
        ls = [('sky', P(cub(e) + f'H{f(r[3][0])}' + cub(r, True, False) + 'Z', fill), ls[0][2])] + ls[1:]
    return ls


def icon(key, n):
    base = 1024 if n >= 128 else n
    ls = trimmed(key, n)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{n}" height="{n}" viewBox="0 0 {base} {base}"><title>Open</title><defs><clipPath id="edge">{outline(n)}</clipPath>'
            + ''.join(d for _, _, d in ls) + '</defs><g clip-path="url(#edge)">' + ''.join(b for _, b, _ in ls) + '</g></svg>\n')


if __name__ == '__main__':
    import os
    here = os.path.dirname(os.path.abspath(__file__))
    for key in KEYS:
        d = f'{here}/svg/{key}'
        os.makedirs(d, exist_ok=True)
        for n in SIZES:
            open(f'{d}/icon-{n}.svg', 'w').write(icon(key, n))
        for n in (16, 32, 1024):
            open(f'{d}/one-color-{n}.svg', 'w').write(mono(key, n) + '\n')
