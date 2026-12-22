#!/usr/bin/env python3
"""Writes Twist over the Chromium product logos of a source tree as .icon files.

    icons.py <copy of chromium/src>

Input: one-color-small.svg. Patch 0178 holds the result. The lines are 1.6 times
as wide as in the SVG because these icons are 16 to 24 pixels large.
"""
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).parent
WIDER = 1.6
MARGIN = 0.04  # Of the canvas, on each side.
FLAME, WICKER = 0xF4511A, 0xC07A35
# File, canvas (the default size of the icon), two colors or the color of the caller.
ICONS = [
    ('chrome/app/vector_icons/chrome_product.icon', 16, False),
    ('components/omnibox/browser/vector_icons/chrome_product.icon', 24, False),
    ('components/omnibox/browser/vector_icons/product_chrome_refresh_old.icon', 15, False),
    ('components/omnibox/browser/vector_icons/product_old.icon', 16, False),
    ('components/vector_icons/chromium/product.icon', 24, False),
    ('components/vector_icons/chromium/product_refresh.icon', 24, True),
    ('ui/message_center/vector_icons/chrome_product.icon', 24, False),
    ('ui/message_center/vector_icons/product_old.icon', 96, False),
]
COMMANDS = {'M': 'MOVE_TO', 'L': 'LINE_TO', 'C': 'CUBIC_TO', 'Q': 'QUADRATIC_TO', 'Z': 'CLOSE'}


def icon(svg, canvas, colored):
    scale = canvas * (1 - 2 * MARGIN) / 1024
    number = lambda value: f'{value:.3f}'.rstrip('0').rstrip('.')
    place = lambda value: number(float(value) * scale + canvas * MARGIN)
    lines = [f'CANVAS_DIMENSIONS, {canvas},']
    paths = re.findall(r'<path d="([^"]*)" ([^>]*)/>', svg)
    for index, (path, style) in enumerate(paths):
        if index:
            lines.append('NEW_PATH,')
        if colored:
            # The last paths are the ropes and the basket.
            color = FLAME if index < 5 else WICKER
            lines.append('PATH_COLOR_ARGB, 0xFF, ' + ', '.join(
                f'0x{color >> shift & 255:02X}' for shift in (16, 8, 0)) + ',')
        width = re.search(r'stroke-width="([\d.]+)"', style)
        lines.append(f'STROKE, {number(float(width[1]) * WIDER * scale)},' if width else 'FILL_RULE_NONZERO,')
        for command, values in re.findall(r'([MLCQZ])([^MLCQZ]*)', path):
            lines.append(', '.join([COMMANDS[command]] + [place(v) for v in values.split()]) + ',')
    return '\n'.join(lines).rstrip(',') + '\n'


def main():
    svg = (HERE / 'one-color-small.svg').read_text()
    for name, canvas, colored in ICONS:
        file = pathlib.Path(sys.argv[1]) / name
        file.write_text('// The mark of Open Desktop, written by brand/lift/mark/icons.py.\n\n'
                        + icon(svg, canvas, colored))


main()
