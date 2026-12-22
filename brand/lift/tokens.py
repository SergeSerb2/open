#!/usr/bin/env python3
"""The Lift colors: contrast and color-blindness tables, made from the real files.

tokens.py            check the native copy and print the tables as Markdown
tokens.py --json     print the cloths as the browser resolves them

A cloth is one color. The browser turns it into a light and a dark sidebar
(Desktop/src/open/space_theme.h). resolve() is the same formula.
"""
import itertools, json, math, pathlib, re, sys

DESKTOP = pathlib.Path(__file__).resolve().parents[2] / 'Desktop'
# The build wants #fff for #ffffff.
css = re.sub(r'#(\w)(\w)(\w)\b', r'#\1\1\2\2\3\3', (DESKTOP / 'webui/sidebar/tokens.css').read_text())
CLOTH = {k.lower(): v for k, v in re.findall(r"(\w+): '(#\w{6})'", (DESKTOP / 'webui/sidebar/cloths.ts').read_text())}
BASE = {k: (a, b) for k, a, b in re.findall(r'--open-([\w-]+): light-dark\((#\w{6}), (#\w{6})\)', css)}
BASE['ground'] = BASE.pop('window-bg')
BASE['sun'], BASE['on-sun'] = ([re.search(rf'--open-{k}: (#\w{{6}})', css)[1]] * 2 for k in ('sun', 'on-sun'))
share = lambda k: int(re.search(rf'--open-{k}: color-mix\(in srgb, var\(--open-ink\) (\d+)%', css)[1]) / 100
INK_A, SOFT = share('text'), share('text-quiet')    # alpha of text and of quiet text
FILL = {k: [int(v) / 100 for v in re.search(rf'--open-{k}: light-dark\(.*?ink\) (\d+)%.*?ink\) (\d+)%', css).groups()]
        for k in ('hover-bg', 'active-bg', 'element-bg', 'element-bg-hover')}

native = (DESKTOP / 'src/open/space_theme.h').read_text()
for role in ('ground', 'sail', 'ink', 'sky'):
    found = re.search(rf'k{role.capitalize()} = \{{0x(\w{{6}}), 0x(\w{{6}})\}}', native).groups()
    assert tuple('#' + v.lower() for v in found) == BASE[role], f'space_theme.h and tokens.css differ: {role}'

unhex = lambda h: [int(h[i:i+2], 16) for i in (1, 3, 5)]
tohex = lambda c: '#' + ''.join(f'{round(max(0, min(255, v))):02x}' for v in c)
mix = lambda a, b, t: [x+(y-x)*t for x, y in zip(a, b)]
luma = lambda c: .2126*c[0] + .7152*c[1] + .0722*c[2]
lin = lambda v: v/12.92 if v <= .03928 else ((v+.055)/1.055)**2.4
lum = lambda c: luma([lin(v/255) for v in c])


def resolve(c, opacity=.5, low=.30):
    """space_theme.h Resolve: (light, dark) of a Space. A new Space has strength 0.5 (space_colors.cc)."""
    k = max(0, min(1, (opacity-low)/(.8-low)))
    al = .2 + .68*k*k
    light = mix([255]*3, c, al)
    if luma(light) < 220:
        light = mix(light, [255]*3, (220-luma(light))/(255-luma(light)))
    t, dark = al, mix([19]*3, c, al)
    while lum(dark) > .0319:
        dark = mix([19]*3, c, t)
        t *= .98
    return light, dark


def field_at(x, y):
    """Exact OKLCH field formula at(x, y) of the Space color picker."""
    h = (x * 345 + 2) * math.pi / 180
    L = .955 - .31 * y
    C = .018 + .175 * (y ** .8)
    def ok(l_v, c_v):
        a, b = c_v * math.cos(h), c_v * math.sin(h)
        l = (l_v + .3963377774 * a + .2158037573 * b) ** 3
        m = (l_v - .1055613458 * a - .0638541728 * b) ** 3
        s = (l_v - .0894841775 * a - 1.291485548 * b) ** 3
        raw = (
            4.0767416621 * l - 3.3077115913 * m + .2309699292 * s,
            -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s,
            -.0041960863 * l - .7034186147 * m + 1.707614701 * s,
        )
        return [12.92 * v if v <= .0031308 else 1.055 * (max(0.0, v) ** (1 / 2.4)) - .055 if v >= 0 else 12.92 * v for v in raw]
    c = ok(L, C)
    while any(v < -.001 or v > 1.001 for v in c) and C > 0:
        C -= .002
        c = ok(L, C)
    return [max(0.0, min(1.0, v)) * 255 for v in c]


def three_stops(colors, opacity=.5, low=.30):
    """space_theme.h Resolve for 1..3 colors -> three (light, dark) stops."""
    resolved = [resolve(c, opacity, low) for c in colors[:3]]
    if len(resolved) == 1:
        return [resolved[0], resolved[0], resolved[0]]
    if len(resolved) == 2:
        mid = (mix(resolved[0][0], resolved[1][0], .5), mix(resolved[0][1], resolved[1][1], .5))
        return [resolved[0], mid, resolved[1]]
    return resolved


def gradient_stops_check():
    """Verify all three stops keep >= 4.5:1 contrast for the 8 cloths and 200 field points, light and dark."""
    cloth_rgbs = [unhex(v) for v in CLOTH.values()]
    field_rgbs = [field_at(ix / 19, iy / 9) for iy in range(10) for ix in range(20)]
    assert len(field_rgbs) == 200
    samples = cloth_rgbs + field_rgbs
    n = len(samples)
    out = {}
    for mode, i in (('light', 0), ('dark', 1)):
        ink = unhex(BASE['ink'][i])
        min_text, min_quiet = 99.0, 99.0
        for idx, c0 in enumerate(samples):
            c1 = samples[(idx + 37) % n]
            c2 = samples[(idx + 113) % n]
            for colors in ((c0,), (c0, c1), (c0, c1, c2)):
                for strength, low in ((.3, .3), (.5, .3), (.8, .3), (.25, .25), (.8, .25)):
                    for stop in three_stops(colors, strength, low):
                        bg = stop[i]
                        fl = fills(bg, mode)
                        t = min(cr(mix(v, ink, INK_A), v) for v in fl.values())
                        q = min(cr(mix(fl[k], ink, SOFT), fl[k]) for k in ('cloth', 'hover'))
                        min_text = min(min_text, t)
                        min_quiet = min(min_quiet, q)
        assert min_text >= 4.5 and min_quiet >= 4.5, (mode, min_text, min_quiet)
        out[mode] = (min_text, min_quiet)
    return out


def cr(a, b):
    a, b = sorted((lum(a), lum(b)), reverse=True)
    return (a+.05)/(b+.05)


# Machado, Oliveira, Fernandes 2009, severity 1.0, on linear RGB
CVD = {
    'normal': ((1, 0, 0), (0, 1, 0), (0, 0, 1)),
    'protan': ((.152286, 1.052583, -.204868), (.114503, .786281, .099216), (-.003882, -.048116, 1.051998)),
    'deutan': ((.367322, .860646, -.227968), (.280085, .672501, .047413), (-.011820, .042940, .968881)),
    'tritan': ((1.255528, -.076749, -.178779), (-.078411, .930809, .147602), (.004733, .691367, .303900)),
}


def oklab(c, kind='normal'):
    v = [lin(x/255) for x in c]
    r, g, b = [max(0, min(1, sum(m*x for m, x in zip(row, v)))) for row in CVD[kind]]
    l, m, s = (.4122214708*r+.5363325363*g+.0514459929*b)**(1/3), (.2119034982*r+.6806995451*g+.1073969566*b)**(1/3), (.0883024619*r+.2817188376*g+.6299787005*b)**(1/3)
    return (.2104542553*l+.7936177850*m-.0040720468*s, 1.9779984951*l-2.4285922050*m+.4505937099*s, .0259040371*l+.7827717662*m-.8086757660*s)


dist = lambda a, b, kind: 100*math.dist(oklab(a, kind), oklab(b, kind))


def grounds(mode):
    i = 0 if mode == 'light' else 1
    g = {'ground': unhex(BASE['ground'][i])}
    g['sail'] = unhex(BASE['sail'][i])
    g.update({k: resolve(unhex(v))[i] for k, v in CLOTH.items()})
    return g


def fills(bg, mode):
    """The surfaces that text sits on, flattened over a cloth."""
    i = 0 if mode == 'light' else 1
    ink, sail = unhex(BASE['ink'][i]), unhex(BASE['sail'][i])
    return {'cloth': bg, 'field': mix(bg, ink, FILL['element-bg'][i]), 'hover': mix(bg, ink, FILL['hover-bg'][i]),
            'active': mix(bg, sail, .92) if i == 0 else mix(bg, ink, .20), 'chosen': mix(bg, sail, .55) if i == 0 else mix(bg, ink, .15)}


def any_color():
    """The smallest contrast of text and quiet text over every color that a person can have: 13 steps per channel, 6 strengths."""
    steps = [min(255, v * 21.25) for v in range(13)]
    out = {}
    for mode, i in (('light', 0), ('dark', 1)):
        ink = unhex(BASE['ink'][i])
        rows = []
        for c in itertools.product(steps, repeat=3):
            for strength in (.3, .4, .5, .6, .7, .8):
                fl = fills(resolve(c, strength)[i], mode)
                rows.append((min(cr(mix(v, ink, INK_A), v) for v in fl.values()),
                             min(cr(mix(fl[k], ink, SOFT), fl[k]) for k in ('cloth', 'hover')), tohex(c), strength))
        out[mode] = min(rows)[:1] + min((r[1:] for r in rows))
    return out


def tables():
    out, worst = [], 99
    for mode in ('light', 'dark'):
        i = 0 if mode == 'light' else 1
        ink, sky, flame = (unhex(BASE[k][i]) for k in ('ink', 'sky', 'flame'))
        out += [f'\n**{mode.capitalize()}**: smallest of all fills is in bold.\n',
                '| Ground | Color | Text: cloth | field | hover | active | chosen | Quiet text: cloth | hover | Flame text | Focus ring: cloth | active |', '|---|---|' + '---:|'*10]
        for name, bg in grounds(mode).items():
            fl = fills(bg, mode)
            t = [cr(mix(v, ink, INK_A), v) for v in fl.values()]
            q = [cr(mix(fl[k], ink, SOFT), fl[k]) for k in ('cloth', 'hover')]
            x = [cr(flame, bg)]
            r = [cr(sky, fl[k]) for k in ('cloth', 'active')]
            w = min(t+q+x)
            worst = min(worst, w)
            cell = lambda v: f'**{v:.1f}**' if v == w else f'{v:.1f}'
            out.append(f'| {name} | `{tohex(bg)}` | ' + ' | '.join(cell(v) for v in t+q+x+r) + ' |')
        out.append(f'\nText on the main button: {cr(unhex(BASE["on-sky"][i]), sky):.1f}. Ink on sun: {cr(unhex(BASE["ink"][0]), unhex(BASE["sun"][i])):.1f}.')
    out.append(f'\nSmallest text contrast in both modes: **{worst:.2f}** (needed: 4.5).')
    for mode, (text, quiet, color, strength) in any_color().items():
        out.append(f'\nAny other Space color in {mode}: text {text:.2f} or more, quiet text {quiet:.2f} or more (at `{color}`, strength {strength}).')
    for mode, (text, quiet) in gradient_stops_check().items():
        out.append(f'\nThree-stop gradients (8 cloths + 200 field points) in {mode}: text {text:.2f} or more, quiet text {quiet:.2f} or more.')
    out += ['\n**Color blindness.** Distance between two cloths (OKLab x 100). Under 2 is hard to tell apart side by side.\n',
            '| Vision | Light: closest pair | Distance | Dark: closest pair | Distance | Dyes: closest pair | Distance |', '|---|---|---:|---|---:|---|---:|']
    sets = [{k: v for k, v in grounds(m).items() if k in CLOTH} for m in ('light', 'dark')] + [{k: unhex(v) for k, v in CLOTH.items()}]
    for kind in CVD:
        row = []
        for g in sets:
            d, a, b = min((dist(g[a], g[b], kind), a, b) for a, b in itertools.combinations(g, 2))
            row += [f'{a} / {b}', f'{d:.1f}']
        out.append(f'| {kind} | ' + ' | '.join(row) + ' |')
    out += ['\nAll pairs, smallest distance over the four kinds of vision (light above, dark below):\n', '| | ' + ' | '.join(CLOTH) + ' |', '|---|' + '---:|'*len(CLOTH)]
    for r, a in enumerate(CLOTH):
        out.append(f'| {a} | ' + ' | '.join('' if a == b else f'{min(dist(sets[0 if c > r else 1][a], sets[0 if c > r else 1][b], k) for k in CVD):.1f}' for c, b in enumerate(CLOTH)) + ' |')
    assert worst >= 4.5, worst
    return '\n'.join(out)


if __name__ == '__main__':
    if '--json' in sys.argv:
        print(json.dumps({k: dict(dye=v, light=tohex(resolve(unhex(v))[0]), dark=tohex(resolve(unhex(v))[1])) for k, v in CLOTH.items()}, indent=1))
    else:
        print(tables())
