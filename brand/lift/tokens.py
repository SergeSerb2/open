#!/usr/bin/env python3
"""The Lift colors: the source of tokens, contrast and color-blindness tables.

tokens.py            print the tables as Markdown
tokens.py --json     print the resolved values

A cloth is one dye. The browser already turns a Space color into a light and a
dark sidebar (Desktop/src/open/space_theme.h). resolve() is the same formula, so
a cloth needs no change in the browser.
"""
import itertools, json, math, sys

CLOTH = {  # role name: (dye, strength 0..1 given to the Space)
    'dawn': ('#ec6a9c', .45), 'flame': ('#ff5e0a', .46), 'sun': ('#f9b939', .52), 'meadow': ('#2b7d44', .45),
    'lagoon': ('#10d6c6', .46), 'sky': ('#5ca4e0', .45), 'dusk': ('#6941ea', .80), 'canvas': ('#ccbb86', .45),
}
BASE = {  # role: (light, dark)
    'ground': ('#f4ecdd', '#141a29'),    # the window with no Space color
    'sail': ('#fffcf5', '#2f384c'),      # the active tab, cards, menus
    'ink': ('#231a12', '#fbf3e4'),       # text
    'sky': ('#155bb5', '#86bcf7'),       # focus ring, links, the main button
    'on-sky': ('#ffffff', '#0b1a33'),    # text on sky
    'flame': ('#a5330a', '#ff9a66'),     # needs you: a prompt, an error, text on the ground
    'sun': ('#ffbf28', '#ffcf4a'),       # a finished download, a selection in text
}
INK_A, SOFT = .94, .74                   # alpha of text, share of it that quiet text keeps

unhex = lambda h: [int(h[i:i+2], 16) for i in (1, 3, 5)]
tohex = lambda c: '#' + ''.join(f'{round(max(0, min(255, v))):02x}' for v in c)
mix = lambda a, b, t: [x+(y-x)*t for x, y in zip(a, b)]
luma = lambda c: .2126*c[0] + .7152*c[1] + .0722*c[2]
lin = lambda v: v/12.92 if v <= .03928 else ((v+.055)/1.055)**2.4
lum = lambda c: luma([lin(v/255) for v in c])


def resolve(dye, opacity, low=.30):
    """space_theme.h Resolve: (light, dark) of a Space."""
    c = unhex(dye)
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
    g.update({k: resolve(*v)[i] for k, v in CLOTH.items()})
    return g


def fills(bg, mode):
    """The surfaces that text sits on, flattened over a cloth. The same mixes are in tokens-lift.css."""
    i = 0 if mode == 'light' else 1
    ink, sail = unhex(BASE['ink'][i]), unhex(BASE['sail'][i])
    return {'cloth': bg, 'field': mix(bg, ink, .07 if i == 0 else .12), 'hover': mix(bg, ink, .08 if i == 0 else .11),
            'active': mix(bg, sail, .92) if i == 0 else mix(bg, ink, .20), 'chosen': mix(bg, sail, .55) if i == 0 else mix(bg, ink, .15)}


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
            q = [cr(mix(fl[k], ink, INK_A*SOFT), fl[k]) for k in ('cloth', 'hover')]
            x = [cr(flame, bg)]
            r = [cr(sky, fl[k]) for k in ('cloth', 'active')]
            w = min(t+q+x)
            worst = min(worst, w)
            cell = lambda v: f'**{v:.1f}**' if v == w else f'{v:.1f}'
            out.append(f'| {name} | `{tohex(bg)}` | ' + ' | '.join(cell(v) for v in t+q+x+r) + ' |')
        out.append(f'\nText on the main button: {cr(unhex(BASE["on-sky"][i]), sky):.1f}. Ink on sun: {cr(unhex(BASE["ink"][0]), unhex(BASE["sun"][i])):.1f}.')
    out.append(f'\nSmallest text contrast in both modes: **{worst:.2f}** (needed: 4.5).')
    out += ['\n**Color blindness.** Distance between two cloths (OKLab x 100). Under 2 is hard to tell apart side by side.\n',
            '| Vision | Light: closest pair | Distance | Dark: closest pair | Distance | Dyes: closest pair | Distance |', '|---|---|---:|---|---:|---|---:|']
    sets = [{k: v for k, v in grounds(m).items() if k != 'ground'} for m in ('light', 'dark')] + [{k: unhex(v[0]) for k, v in CLOTH.items()}]
    for kind in CVD:
        row = []
        for g in sets:
            d, a, b = min((dist(g[a], g[b], kind), a, b) for a, b in itertools.combinations(g, 2))
            row += [f'{a} / {b}', f'{d:.1f}']
        out.append(f'| {kind} | ' + ' | '.join(row) + ' |')
    out += ['\nAll pairs, smallest distance over the four kinds of vision (light above, dark below):\n', '| | ' + ' | '.join(CLOTH) + ' |', '|---|' + '---:|'*len(CLOTH)]
    for r, a in enumerate(CLOTH):
        out.append(f'| {a} | ' + ' | '.join('' if a == b else f'{min(dist(sets[0 if c > r else 1][a], sets[0 if c > r else 1][b], k) for k in CVD):.1f}' for c, b in enumerate(CLOTH)) + ' |')
    return '\n'.join(out)


if __name__ == '__main__':
    if '--json' in sys.argv:
        print(json.dumps({k: dict(dye=v[0], light=tohex(resolve(*v)[0]), dark=tohex(resolve(*v)[1])) for k, v in CLOTH.items()}, indent=1))
    else:
        print(tables())
