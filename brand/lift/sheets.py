#!/usr/bin/env python3
"""One picture per surface: before and after, light and dark. Needs Pillow.

sheets.py <before dir> <after dir> <out dir>    the dirs come from tools/surfaces.mjs
"""
import pathlib, sys
from PIL import Image, ImageDraw, ImageFont

before, after, out = map(pathlib.Path, sys.argv[1:4])
out.mkdir(parents=True, exist_ok=True)
GAP, TOP = 24, 56
for light in sorted(after.glob('*-light.png')):
    name = light.name.removesuffix('-light.png')
    shots = [[Image.open(d / f'{name}-{theme}.png').convert('RGB') for d in (before, after)] for theme in ('light', 'dark')]
    w, h = shots[0][0].size
    # Narrow surfaces go in one row, wide ones in two.
    wide = w > 1000
    sheet = Image.new('RGB', (GAP + (w + GAP) * (2 if wide else 4), (TOP + h + GAP) * (2 if wide else 1)), '#8a8a8a')
    draw, font = ImageDraw.Draw(sheet), ImageFont.load_default(26)
    for r, theme in enumerate(('light', 'dark')):
        for c, when in enumerate(('Before', 'After')):
            x, y = GAP + (w + GAP) * (c if wide else c + 2 * r), (TOP + h + GAP) * (r if wide else 0)
            draw.text((x, y + 14), f'{when}, {theme}', '#fff', font)
            sheet.paste(shots[r][c], (x, y + TOP))
    sheet.save(out / f'{name}.png', optimize=True)
