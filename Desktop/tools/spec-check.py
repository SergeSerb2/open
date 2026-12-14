#!/usr/bin/env python3
"""Check every `path:line` citation in docs/desktop/spec/*.md against the Zen 1.26b clone.

Usage: python3 -I Desktop/tools/spec-check.py [spec files...]
Exit 1 if any citation names a missing file or a line past its end, or a file cites nothing.
"""
import re, sys, pathlib
ZEN = pathlib.Path('/home/serge/.cache/open-desktop/zen-src')
CITE = re.compile(r'`?(?<![\w/])((?:src|prefs|configs|surfer|scripts|locales|build|tools)/[\w./@+-]+?\.\w+):(\d+)(?:[-–](\d+))?`?')
files = [pathlib.Path(a) for a in sys.argv[1:]] or sorted(pathlib.Path('docs/desktop/spec').glob('*.md'))
bad = 0
for f in files:
    if f.name == 'README.md':
        continue
    cites = CITE.findall(f.read_text())
    errs = []
    for path, a, b in cites:
        p = ZEN / path
        if not p.is_file():
            errs.append(f'missing file {path}')
            continue
        n = sum(1 for _ in p.open(errors='replace'))
        if int(b or a) > n:
            errs.append(f'{path}:{b or a} past end ({n} lines)')
    status = 'FAIL' if errs or not cites else 'ok'
    print(f'{status:4} {f.name}: {len(cites)} citations, {len(errs)} bad')
    for e in errs[:8]:
        print('     ', e)
    bad += status == 'FAIL'
sys.exit(1 if bad else 0)
