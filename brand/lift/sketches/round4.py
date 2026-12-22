#!/usr/bin/env python3
"""Round 4: the cloth lifts. A third idea that is not a round hole. Usage: round4.py <out.html>"""
import sys
import sketches as s
from sketches import ring, disc, path, line, clip
s.K.clear()
sk = s.sk
FULL = '<rect width="100" height="100" fill="%s"/>'


@sk('F1 two flaps, tent')
def a(u): return FULL % 'B' + disc(50, 74, 24) + path('M0 0H50C50 42 34 72 8 100H0Z') + path('M100 0H50C50 42 66 72 92 100H100Z', 'D')
@sk('F2 one flap swings')
def a(u): return FULL % 'B' + disc(62, 70, 23) + path('M0 0H66C58 34 34 40 26 100H0Z') + path('M100 0H66C70 40 88 52 100 58Z', 'D')
@sk('F3 hem lifts in the middle')
def a(u): return FULL % 'B' + disc(50, 82, 25) + path('M0 0H100V88C74 88 72 40 50 40S26 88 0 88Z')
@sk('F4 corner lifts')
def a(u): return FULL % 'B' + disc(66, 68, 22) + path('M0 0H100V26C70 30 40 52 30 100H0Z')
@sk('F5 the sidebar is a curtain')
def a(u): return FULL % 'B' + disc(66, 54, 21) + path('M0 0H44C34 24 52 44 40 66C36 78 38 90 44 100H0Z')
@sk('F6 round, two flaps')
def a(u): return clip(u, '<circle cx="50" cy="50" r="40"/>', FULL % 'S' + path('M0 0H50C50 42 38 66 20 100H0Z') + path('M100 0H50C50 42 62 66 80 100H100Z', 'D'))
@sk('F7 cloth blown through an O')
def a(u): return ring(50, 50, 40, 26) + clip(u, '<circle cx="50" cy="50" r="26"/>', disc(50, 66, 20)) + path('M24 50A26 26 0 0 1 50 24C54 44 80 46 98 34C92 60 60 68 24 50Z', 'D')
@sk('F8 spinnaker')
def a(u): return disc(66, 68, 18) + path('M54 8C16 24 6 58 16 88C32 74 60 70 88 80C92 50 80 24 54 8Z') + path('M54 8C36 30 34 56 46 76.500L60 75C58 50 58 28 54 8Z', 'D')
@sk('F9 three layers part')
def a(u):
    return FULL % 'S' + ''.join(path(f'M0 0H50C50 {30+i*4} {40-i*10} {60} {30-i*13} 100H0Z', k) + path(f'M100 0H50C50 {30+i*4} {60+i*10} {60} {70+i*13} 100H100Z', k) for i, k in ((0, 'D'), (1, 'C'), (2, 'B')))
@sk('F10 flaps, round top')
def a(u): return FULL % 'B' + disc(50, 72, 22) + path('M0 0H50V16C30 24 32 56 12 100H0Z') + path('M100 0H50V16C70 24 68 56 88 100H100Z', 'D')
@sk('F11 O with a lifted hem')
def a(u): return clip(u, '<circle cx="50" cy="50" r="40"/>', FULL % 'B' + disc(50, 76, 19) + path('M0 0H100V78C76 84 70 36 50 36S24 84 0 78Z'))
@sk('F12 sail lifts off the sun')
def a(u): return disc(50, 60, 30) + path('M8 14Q50 30 92 14Q90 40 96 62Q50 26 4 62Q10 40 8 14Z')

if __name__ == '__main__':
    COL, MONO = ('#1f6fc4', '#fff1d6', '#f4582a', '#ffc53a'), ('#fff', '#111', '#111', '#111')
    cells = ''
    for i, (name, f) in enumerate(s.K):
        cells += f'<div><p>{name}</p>' + s.svg(f, f'a{i}', COL, 120) + s.svg(f, f'b{i}', MONO, 64) + '<span>' + s.svg(f, f'c{i}', COL, 32) + s.svg(f, f'd{i}', COL, 16) + s.svg(f, f'f{i}', MONO, 16) + '</span></div>'
    open(sys.argv[1], 'w').write('<meta charset=utf-8><style>body{margin:20px;background:#dcd9d2;font:13px sans-serif;display:grid;align-content:start;grid-template-columns:repeat(6,1fr);gap:16px 8px}p{margin:0 0 4px}div>svg{margin-right:6px}span{display:inline-flex;flex-direction:column;gap:5px}</style>' + cells)
