#!/usr/bin/env python3
"""Write one Icon Composer bundle per candidate: icons/Open-<key>.icon

The bundle holds the layers without the tile corners; macOS cuts the corners and
makes the dark, tinted and clear looks. Render them on a Mac with
tools/render-icons.sh.
"""
import json, os, sys
sys.dont_write_bytecode = True
import marks as m
HERE = os.path.dirname(os.path.abspath(__file__))


def rgb(h):
    return 'srgb:' + ','.join(f'{int(h[i:i+2], 16)/255:.5f}' for i in (1, 3, 5)) + ',1.00000'


def grad(a, b):
    return {'linear-gradient': [rgb(a), rgb(b)], 'orientation': {'start': {'x': .5, 'y': 0}, 'stop': {'x': .5, 'y': 1}}}


def layer(name, dark=None, glass=True, **kw):
    out = {'image-name': name + '.svg', 'name': name, 'glass': glass}
    if dark:
        out = {'image-name-specializations': [{'value': name + '.svg'}, {'appearance': 'dark', 'value': name + '-dark.svg'}], 'name': name, 'glass': glass}
    out.update(kw)
    return out


def group(layers, shadow=.5, spec=True, trans=0):
    return {'layers': layers, 'shadow': {'kind': 'neutral', 'opacity': shadow}, 'specular': spec,
            'translucency': {'enabled': bool(trans), 'value': trans}}


# The dark tile keeps the cloth and the sun and takes the light out of the sky.
SPEC = {
    'gores': dict(bg=('#ff8a3a', '#ea4c17'), dark=('#2a1510', '#140906'), groups=lambda: [group([layer('cloth')]), group([layer('sun')], .3), group([layer('opening', dark=True, glass=False)], 0, False)]),
    'wayout': dict(bg=('#2f7fd8', '#246bc0'), dark=('#101c3a', '#070d1f'), groups=lambda: [group([layer('hem')]), group([layer('sun')], .2), group([layer('sky', dark=True, glass=False), layer('cloth', dark=True, glass=False)], 0, False)]),
    'flyaway': dict(bg=('#0f47a6', '#7cc0f0'), dark=('#0a1430', '#1b3a78'), groups=lambda: [group([layer('left', dark=True)]), group([layer('right', dark=True)]), group([layer('sun')], .3)]),
}
DARK = {'#0f47a6': '#0b1f55', '#5fb0ee': '#2f6fbe',
        '#2a75cc': '#13223f', '#2f7fd8': '#172a4d', '#246bc0': '#111e39', '#c93a1c': '#7a1f14', '#f8773a': '#d8521f', '#ffc07a': '#f59a4a',
        '#fff5e2': '#3a4256', '#fae8c8': '#303749', '#f4571f': '#e04c18', '#de4513': '#c23c10'}


def write(key):
    d = os.path.join(HERE, 'icons', f'Open-{key}.icon')
    os.makedirs(d + '/Assets', exist_ok=True)
    s = SPEC[key]
    for name, body, defs in m.art(key, 1024):
        if name == 'tile' or (name == 'sky' and key == 'flyaway'):
            continue
        t = f'<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024"><defs>{defs}</defs>{body}</svg>\n'
        open(f'{d}/Assets/{name}.svg', 'w').write(t)
        if f'"{name}-dark.svg"' in json.dumps(s['groups']()):
            for a, b in DARK.items():
                t = t.replace(a, b)
            open(f'{d}/Assets/{name}-dark.svg', 'w').write(t)
    json.dump({'fill-specializations': [{'value': grad(*s['bg'])}, {'appearance': 'dark', 'value': grad(*s['dark'])}],
               'groups': s['groups'](), 'supported-platforms': {'squares': 'shared'}}, open(d + '/icon.json', 'w'), indent=2)


if __name__ == '__main__':
    for k in m.KEYS:
        write(k)
