#!/usr/bin/env python3
"""Draw the five mark proposals: separate artwork for 512, 64 and 16 px.

Usage: python3 marks.py   -> writes <n>-<name>/mark-{512,64,16}.svg
Small sizes are not scaled copies: they have fewer parts and edges on whole pixels.
"""
import math, os, random
HERE = os.path.dirname(os.path.abspath(__file__))


def svg(n, body, defs=''):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{n}" height="{n}" viewBox="0 0 {n} {n}">{"<defs>" + defs + "</defs>" if defs else ""}{body}</svg>\n'


def tile(n, c):
    r = {512: 115, 64: 14, 16: 3.5}[n]
    return f'<rect width="{n}" height="{n}" rx="{r}" fill="{c}"/>'


def circ(x, y, r, c, extra=''):
    return f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{c}"{extra}/>'


def rr(x, y, w, h, r, c, extra=''):
    return f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r:g}" fill="{c}"{extra}/>'


def poly(p, c, extra=''):
    return '<path d="M' + 'L'.join(f'{x:.1f} {y:.1f}' for x, y in p) + f'Z" fill="{c}"{extra}/>'


# --- 1 Elsewhere: a closed doorway is the O, and it is day behind it ----------
def m1(n):
    blue, cream, sky, wheat, sun = '#1d45b8', '#fff4dc', '#7cc0f2', '#f4b63f', '#ff6a1a'
    if n == 512:
        d = '<clipPath id="o"><rect x="194" y="112" width="180" height="260" rx="90"/></clipPath>'
        return svg(n, tile(n, blue)
                   + '<path d="M160 400H408L452 512H92Z" fill="#fff4dc" opacity=".9" clip-path="url(#t)"/>'
                   + rr(148, 66, 272, 352, 136, cream)
                   + f'<g clip-path="url(#o)">{rr(190, 100, 190, 280, 0, sky)}{rr(190, 290, 190, 90, 0, wheat)}{circ(312, 186, 40, sun)}</g>'
                   + '<path d="M194 200C194 130 158 92 122 92C86 92 74 150 74 242C74 334 86 392 122 392C158 392 194 354 194 284Z" fill="#0f2c86"/>'
                   + circ(164, 246, 12, '#ffcf5a'),
                   d + '<clipPath id="t"><rect width="512" height="512" rx="115"/></clipPath>')
    if n == 64:
        return svg(n, tile(n, blue) + rr(12, 8, 40, 48, 19, cream)
                   + f'<g clip-path="url(#o)">{rr(18, 14, 28, 36, 0, sky)}{rr(18, 39, 28, 12, 0, wheat)}{circ(36, 25, 6, sun)}</g>',
                   '<clipPath id="o"><rect x="19" y="15" width="26" height="34" rx="12.5"/></clipPath>')
    return svg(n, tile(n, blue) + rr(2, 1, 12, 14, 5.8, cream) + rr(4, 3, 8, 10, 3.8, '#12307f') + circ(8.5, 6.5, 2, '#ff8a1f'))


def gem(cx, cy, R, r, k, tones):
    """A cut stone seen from above: a flat table and k facets. It must not look like a yolk."""
    P = lambda q, i: (cx + q * math.cos((i + 0.5) / k * math.tau), cy + q * math.sin((i + 0.5) / k * math.tau))
    out = ''.join(poly([P(R, i), P(R, i + 1), P(r, i + 1), P(r, i)], tones[i % len(tones)]) for i in range(k))
    return out + poly([P(r, i) for i in range(k)], tones[-1])


# --- 2 Your Tune: comb on the left, cylinder on the right, the jewel between ---
def m2(n):
    coral, cream, amber = '#e8452a', '#fff3e2', '#ffb21e'
    if n == 512:
        R = 186
        slits = ''.join(rr(40, 116 + i * 48, 210, 15, 0, coral) for i in range(7))
        pins = ''.join(circ(256 + R * math.cos(a), 256 + R * math.sin(a), 11, '#ffc64a') for a in (-1.18, -0.62, -0.30, 0.22, 0.78, 1.06))
        return svg(n, tile(n, coral) + pins + circ(256, 256, R, cream) + slits + circ(256, 256, 88, coral) + gem(256, 256, 64, 36, 8, ('#ff9d0a', '#ffc23a', '#ffd766', '#ffb21e')))
    if n == 64:
        return svg(n, tile(n, coral) + circ(32, 32, 24, cream) + ''.join(rr(7, y, 25, 3, 0, coral) for y in (17, 26, 35, 44)) + circ(32, 32, 12, coral) + gem(32, 32, 8.4, 5, 8, ('#ffa816', '#ffc84a', '#ffb21e')))
    return svg(n, tile(n, coral) + circ(8, 8, 6.5, cream) + rr(1, 5, 4, 1, 0, '#f0927a') + rr(1, 10, 4, 1, 0, '#f0927a') + circ(8, 8, 3.8, coral) + circ(8, 8, 2.2, amber))


# --- 3 Lift: you stand under the balloon and look up; the mouth is the counter --
def gores(cx, cy, R, tilt, mouth, k, cols, turn=0.0):
    """Orthographic view of a striped balloon that leans over you: real meridians, so the stripes bend."""
    ct, st = math.cos(tilt), math.sin(tilt)

    def P(a, l):
        x, y, z = math.sin(a) * math.sin(l), math.sin(a) * math.cos(l), math.cos(a)
        return cx + R * x, cy + R * (y * ct + z * st), z * ct - y * st

    def limb(l):
        a = mouth
        while a < math.pi and P(a, l)[2] > 0:
            a += 0.004
        return a
    out = ''
    for i in range(k):
        L = [(turn + i + j / 12) / k * math.tau for j in range(13)]
        A, B = limb(L[0]), limb(L[-1])
        pts = [P(mouth + (A - mouth) * j / 16, L[0])[:2] for j in range(17)] + [P(limb(l), l)[:2] for l in L[1:-1]]
        pts += [P(B + (mouth - B) * j / 16, L[-1])[:2] for j in range(17)] + [P(mouth, l)[:2] for l in L[::-1][1:-1]]
        out += poly(pts, cols[i % len(cols)])
    hole = [P(mouth, j / 48 * math.tau)[:2] for j in range(48)]
    return out, hole, P(0, 0)[:2]


def m3(n):
    sky, navy, sun = '#1f7ad0', '#0b2a55', '#ffd23f'
    cols = ('#f7a81b', '#fff0d0', '#ef5a24', '#fff0d0')
    if n == 512:
        g, hole, c = gores(256, 252, 192, 0.50, 0.50, 12, cols, 0.5)
        return svg(n, tile(n, sky) + circ(256, 252, 191, '#c9461a') + g + poly(hole, navy) + circ(c[0], c[1] + 2, 50, sun) + circ(c[0], c[1] + 10, 24, '#fff6dc'))
    if n == 64:
        g, hole, c = gores(32, 32, 25, 0.42, 0.52, 8, cols, 0.5)
        return svg(n, tile(n, sky) + circ(32, 32, 24.8, '#c9461a') + g + poly(hole, navy) + circ(c[0], c[1], 7, sun))
    return svg(n, tile(n, sky) + circ(8, 8, 6.6, '#ffe3ab') + '<path d="M8 1.400A6.600 6.600 0 0 0 1.400 8L5 8.500 7.500 5z" fill="#f7a81b"/><path d="M14.600 8A6.600 6.600 0 0 1 8 14.600L8.500 11 11 8.500z" fill="#f7a81b"/>'
               + circ(8, 8.5, 3.7, navy) + circ(8, 8.5, 2.2, sun))


# --- 4 Sunny Side: the white is the O, the yolk is the counter and the sun ----
def m4(n):
    blue, white, yolk = '#123fc4', '#fffaf0', '#ff9417'

    def white_(cx, cy, R, w):
        """Set in a square pan: a rounded square that did not quite make it."""
        p = []
        for i in range(160):
            t = i / 160 * math.tau
            c, s_ = math.cos(t), math.sin(t)
            r = R / (abs(c) ** 3.2 + abs(s_) ** 3.2) ** (1 / 3.2) * (1 + w * (math.sin(2 * t + 0.9) + 0.8 * math.sin(3 * t + 2.0) + 0.5 * math.sin(5 * t)))
            p.append((cx + r * c, cy + r * s_))
        return p
    if n == 512:
        return svg(n, tile(n, blue) + poly(white_(264, 276, 176, 0.022), '#0b2c93') + poly(white_(254, 256, 176, 0.022), white)
                   + circ(268, 242, 112, '#ffe6b8') + circ(270, 238, 94, yolk)
                   + '<path d="M218 218a60 60 0 0 1 36-37" stroke="#fff3cf" stroke-width="18" stroke-linecap="round" fill="none"/>' + circ(208, 252, 9, '#fff3cf'))
    if n == 64:
        return svg(n, tile(n, blue) + poly(white_(32, 32, 22, 0.022), white) + circ(33, 31, 12, yolk)
                   + '<path d="M26.500 28.500a7.500 7.500 0 0 1 4.500-4.500" stroke="#fff3cf" stroke-width="2.600" stroke-linecap="round" fill="none"/>')
    return svg(n, tile(n, blue) + rr(2, 2, 12, 12, 4.6, white) + circ(8.3, 7.7, 3.3, yolk))


# --- 5 The Mess: junk on threads, and the shadow is a perfect O --------------
def m5(n):
    dark, light, ink, red, amber = '#1b120d', '#f6dfb4', '#17100c', '#e23c1e', '#ffb02e'
    if n == 512:
        R = random.Random(11)
        cx, cy, r0, r1 = 256, 268, 78, 158
        cols = [ink, ink, '#1f7d63', ink, ink, ink, ink, '#e9a52c', ink, red, ink, ink, '#2f57c8', ink, ink, ink]
        out, k = '', 16
        th = ''
        for i in range(k):
            a, b = i / k * math.tau, (i + 1) / k * math.tau
            a -= R.uniform(-0.02, 0.09); b += R.uniform(-0.02, 0.09)
            o0, o1, i0, i1 = (R.uniform(-15, 15) for _ in range(4))
            pts = [(cx + (r1 + (o0 * (1 - j / 5) + o1 * j / 5) * 1.0) * math.cos(a + (b - a) * j / 5), cy + (r1 + (o0 * (1 - j / 5) + o1 * j / 5) * 1.0) * math.sin(a + (b - a) * j / 5)) for j in range(6)]
            pts += [(cx + (r0 + i0 * 0.7) * math.cos(b), cy + (r0 + i0 * 0.7) * math.sin(b)), (cx + (r0 + i1 * 0.7) * math.cos(a), cy + (r0 + i1 * 0.7) * math.sin(a))]
            out += poly(pts, cols[i])
            m = (a + b) / 2
            if math.sin(m) < 0.1:
                x, y = cx + (r1 - 8) * math.cos(m), cy + (r1 - 8) * math.sin(m)
                th += f'<path d="M{x:.1f} {y:.1f}L{x + (x - cx) * 0.10:.1f} 0" stroke="{ink}" stroke-width="3"/>'
        return svg(n, tile(n, dark) + f'<g clip-path="url(#t)">{circ(256, 268, 218, light)}{th}</g>' + out + circ(cx, cy, 44, amber),
                   '<clipPath id="t"><rect width="512" height="512" rx="115"/></clipPath>')
    if n == 64:
        a = [32 + r * f(x) for x in (-1.15, -0.45) for r, f in ((22, math.cos), (22, math.sin), (10, math.cos), (10, math.sin))]
        shard = f'<path d="M{a[0]:.1f} {a[1]:.1f}L{a[4]:.1f} {a[5]:.1f}L{a[6]:.1f} {a[7]:.1f}L{a[2]:.1f} {a[3]:.1f}Z" fill="{red}"/>'
        return svg(n, tile(n, dark) + circ(32, 32, 29, light) + circ(32, 32, 21, ink) + shard + circ(32, 32, 10.5, light) + circ(32, 32, 6.5, amber))
    return svg(n, tile(n, light) + circ(8, 8, 6.5, ink) + circ(8, 8, 3.5, light) + circ(8, 8, 2, '#ff9a14'))


for i, (name, f) in enumerate((('elsewhere', m1), ('your-tune', m2), ('lift', m3), ('sunny-side', m4), ('the-mess', m5)), 1):
    for n in (512, 64, 16):
        with open(os.path.join(HERE, f'{i}-{name}', f'mark-{n}.svg'), 'w') as fh:
            fh.write(f(n))
