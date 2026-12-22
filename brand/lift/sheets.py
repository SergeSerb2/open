#!/usr/bin/env python3
"""The review sheets. sheets.py <pictures dir> <fonts dir> <out dir for html>

The pictures dir holds apple/, 3d/, day/ and states/ (tools/*.sh make them).
Every size on a sheet is in real pixels: look at the PNG at 100 %.
The neighbors in the Dock are simple stand-ins that we drew, not other apps.
"""
import os, re, sys
sys.dont_write_bytecode = True
import marks as m
import tokens as t
PIC, FONTS, OUT = sys.argv[1:4]
_n = 0


def uid(s):
    global _n
    _n += 1
    s = re.sub(r'id="(\w+)"', rf'id="u{_n}\1"', s)
    return re.sub(r'url\(#(\w+)\)', rf'url(#u{_n}\1)', s)


def icon(k, n, size=None):
    s = uid(m.icon(k, n))
    return re.sub(r'width="\d+" height="\d+"', f'width="{size or n}" height="{size or n}"', s, count=1)


def big(svg, n, z):
    return f'<canvas width="{n}" height="{n}" style="width:{n*z}px;height:{n*z}px"></canvas><script type="x">{svg}</script>'


def apple(k, r, size, src=256):
    return f'<img src="{PIC}/apple/{k}-{r}-{1024 if r != "Default" or src > 512 else src}.png" width="{size}" height="{size}">'


STAND = [('#fdfdfb,#e9e7e0', '<path d="M14 18h24M14 25h24M14 32h15" stroke="#8a857a" stroke-width="2.5"/>'),
         ('#39b36b,#1f8a4c', '<circle cx="26" cy="26" r="11" fill="#fff"/>'),
         ('#4a4f5c,#2b2f39', '<circle cx="26" cy="26" r="9" fill="none" stroke="#d6d9e0" stroke-width="5"/>'),
         ('#7ec3f7,#2f86e0', '<rect x="12" y="17" width="28" height="19" rx="3" fill="#fff"/><path d="m13 19 13 10 13-10" stroke="#5aa5ea" stroke-width="2" fill="none"/>'),
         ('#ff7f9f,#e2406d', '<path d="M22 35V16l13-3v18" stroke="#fff" stroke-width="3" fill="none"/><circle cx="19" cy="35" r="4" fill="#fff"/><circle cx="32" cy="31" r="4" fill="#fff"/>'),
         ('#f6f5f2,#dcd9d2', '<path d="M12 36 22 20l7 10 4-5 7 11z" fill="#5b8f6b"/>'),
         ('#a78bf0,#6a4fd0', '<path d="M26 13v26M13 26h26" stroke="#fff" stroke-width="4"/>')]


def stand(i, s):
    a, b = STAND[i % len(STAND)][0].split(',')
    g = uid(f'<svg width="{s}" height="{s}" viewBox="0 0 52 52"><defs><linearGradient id="g" x2="0" y2="1"><stop stop-color="{a}"/><stop offset="1" stop-color="{b}"/></linearGradient></defs><rect width="52" height="52" rx="13" fill="url(#g)"/>{STAND[i % len(STAND)][1]}</svg>')
    return g


def dock(keys, cell, slots):
    s = round(cell*824/1024)
    o, j = '', 0
    for i in range(slots):
        if i in keys:
            inner = apple(keys[i], 'Default', s, 256)
        else:
            inner = stand(j, s)
            j += 1
        o += f'<span style="width:{cell}px;height:{cell}px">{inner}</span>'
    return f'<div class="dock" style="border-radius:{cell*.36:.0f}px">{o}</div>'


def glyphs(z, ink):
    return f'<svg width="{54*z}" height="{16*z}" viewBox="0 0 54 16" fill="none" stroke="{ink}" stroke-width="1.6"><path d="M2 6.500a9 9 0 0 1 12 0M4.800 9.500a5 5 0 0 1 6.400 0"/><circle cx="8" cy="12.300" r=".8" fill="{ink}"/><rect x="25" y="4" width="20" height="9" rx="2.500"/><path d="M28 7v3h9V7z" fill="{ink}"/></svg>'


def places(k, dark):
    ink = '#f3efe6' if dark else '#201c17'
    row = lambda name, kind, ic: f'<div class="frow"><span class="fi">{ic}</span><b>{name}</b><i>{kind}</i></div>'
    doc = '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M3.500 1.500h6l3 3v10h-9z" fill="#fff" stroke="#9a968c"/></svg>'
    fold = '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M1 3.500h5l1.500 1.500H15v8.500H1z" fill="#6fb0e8"/></svg>'
    bar = lambda z: f'<div class="menu" style="height:{24*z}px;font-size:{13*z}px;gap:{16*z}px;padding:0 {12*z}px"><b>Open</b><span>File</span><span>Edit</span><span style="flex:1"></span>{m.mono(k, 16*z, ink=ink)}{glyphs(z, ink)}</div>'
    return f'''<div class="place {'dk' if dark else 'lt'}">
<div class="lab">Dock, 1x and 2x</div>{dock({3: k}, 64, 7)}{dock({2: k}, 128, 5)}
<div class="lab">Menu bar, 1x and 2x</div>{bar(1)}{bar(2)}
<div class="two"><div><div class="lab">Browser tab and favicon</div><div class="tabs"><div class="tab on">{icon(k, 16)}<span>Open: start here</span></div><div class="tab">{doc}<span>Knots</span></div></div></div>
<div><div class="lab">File list</div><div class="finder">{row('Notes.txt', 'Text', doc)}{row('Open', 'Application', icon(k, 16))}{row('Plans', 'Folder', fold)}</div></div></div></div>'''


TEXT = {
    'gores': ('Two Gores', 'The letter O is two pieces of balloon cloth. The seam between them opens, and the sun comes up in the gap.',
              'It is a letter first: a round O with a thick left and right side, like a poster typeface. The opening is the counter of the O. The sun fills the foot of the opening, so it is a sunrise and not a pupil.',
              'It is a round O for a browser. One well-known browser also has a round O, in red with an oval counter. The pointed seam, the cream cloth and the sun make the difference, but a quick eye can connect the two. Orange around blue is also the color pair of another known browser.'),
    'wayout': ('Way Out', 'You are inside the balloon. The tile is the cloth, and a hemmed round opening shows the morning.',
               'It is a place first. It is the same picture as the first minute of the setup: gores that run to a bright round opening. The hem is the O.',
               'A sunrise in a circle is a common idea. In one color it is nearly the same as the mark of a known developer tool. At 16 px the cloth is gone and only a ring stays.'),
    'flyaway': ('Flyaway', 'Two flaps of cloth hang from one point. The wind takes one, and the sun is behind it.',
                'It is a moment first: the cloth lifts from your face. It is not a ring, so it looks like no other browser. The shape is the same at 16 px and at 1024 px.',
                'There is no letter. You read "opening", but you must learn "Open". In a crowded Dock the curves can look like a map.'),
}
CSS = f'''@font-face{{font-family:Brand;src:url({FONTS}/DelaGothicOne.ttf)}}@font-face{{font-family:Text;src:url({FONTS}/InstrumentSans.ttf);font-weight:400 700}}
*{{box-sizing:border-box;margin:0}}body{{background:#f4ecdd;color:#231a12;font:400 17px/1.45 Text;padding:56px;width:1800px}}
h1{{font:400 64px/1 Brand;letter-spacing:-.01em}}h2{{font:600 21px/1.2 Text;margin:44px 0 16px}}p{{max-width:62ch}}.lead{{font-size:24px;line-height:1.35;margin:18px 0 22px;max-width:34ch}}
.lab{{font:500 13px/1.3 Text;opacity:.75;margin:14px 0 8px}}.row{{display:flex;gap:26px;align-items:flex-end}}.row>div{{text-align:center;font:500 13px/1 Text}}.row>div>:first-child{{display:block;margin:0 auto 10px}}
canvas{{image-rendering:pixelated;display:block}}img,svg{{display:block}}.wall{{background:linear-gradient(120deg,#8fb6d8,#e8d7c0);padding:26px;border-radius:18px}}.nite{{background:linear-gradient(120deg,#1a2233,#40324a);padding:26px;border-radius:18px;color:#f3efe6}}
.place{{padding:16px 24px 24px;border-radius:18px;flex:1;min-width:0;overflow:hidden}}.lt{{background:linear-gradient(120deg,#8fb6d8,#e8d7c0)}}.dk{{background:linear-gradient(120deg,#1a2233,#40324a);color:#f3efe6}}
.dock{{display:inline-flex;background:rgba(255,255,255,.26);padding:4px;margin:0 14px 0 0;vertical-align:bottom}}.dk .dock{{background:rgba(255,255,255,.14)}}.dock span{{display:grid;place-items:center}}
.menu{{display:flex;align-items:center;background:rgba(255,255,255,.55);margin-bottom:8px;font-family:Text;border-radius:4px;white-space:nowrap;overflow:hidden}}.dk .menu{{background:rgba(0,0,0,.4)}}.menu b{{font-weight:700}}
.two{{display:grid;grid-template-columns:1fr 1fr;gap:18px}}.tabs{{display:flex;gap:4px;background:rgba(255,255,255,.4);padding:6px;border-radius:12px;font:500 13px/1 Text}}.dk .tabs{{background:rgba(0,0,0,.35)}}.tab{{display:flex;gap:8px;align-items:center;padding:9px 12px;border-radius:9px;white-space:nowrap}}.tab.on{{background:#fffcf5}}.dk .tab.on{{background:#3b4256}}
.finder{{background:#fff;color:#231a12;border-radius:10px;overflow:hidden;font:400 12.5px/1 Text}}.dk .finder{{background:#22252e;color:#f3efe6}}.frow{{display:flex;gap:8px;align-items:center;height:24px;padding:0 10px}}.frow:nth-child(2){{background:rgba(35,100,200,.13)}}.frow b{{font-weight:500;flex:1}}.frow i{{font-style:normal;opacity:.7}}
.cols{{display:flex;gap:28px}}'''
JS = '''<script>for(const c of document.querySelectorAll('canvas')){const n=c.nextElementSibling,i=new Image;i.onload=()=>{const g=c.getContext('2d');if(c.dataset.far){const s=+c.dataset.far,t=document.createElement('canvas');t.width=t.height=s;t.getContext('2d').drawImage(i,0,0,s,s);g.imageSmoothingQuality='high';g.drawImage(t,0,0,c.width,c.height)}else g.drawImage(i,0,0,c.width,c.height)};const x=n.textContent;i.src=x.startsWith('<')?'data:image/svg+xml,'+encodeURIComponent(x):x}</script>'''


def page(name, body, css=''):
    open(f'{OUT}/{name}.html', 'w').write(f'<!doctype html><meta charset="utf-8"><title>{name}</title><style>{CSS}{css}</style>{body}{JS}')


def far(k, s):
    return f'<canvas data-far="{s}" width="128" height="128" style="image-rendering:auto"></canvas><script type="x">{m.icon(k, 128)}</script>'


def candidate(k):
    title, lead, why, weak = TEXT[k]
    cell = lambda c, l: f'<div>{c}{l}</div>'
    b = f'''<div class="cols"><img src="{PIC}/3d/3d-{k}.png" width="640" height="640" style="border-radius:24px">
<div style="flex:1"><h1>{title}</h1><p class="lead">{lead}</p><p><b>Why.</b> {why}</p><p style="margin-top:14px"><b>Weak point.</b> {weak}</p>
<div style="display:flex;gap:36px;align-items:center;margin-top:34px">{apple(k, 'Default', 208, 1024)}<div style="display:flex;gap:22px;align-items:center">{m.mono(k, 1024, 92)}<span style="font:400 92px/1 Brand;letter-spacing:-.02em">Open</span></div></div></div></div>
<h2>Five drawings, one for each size, in real pixels. 1024 uses the drawing of 512.</h2><div class="row">'''
    b += cell(icon(k, 512, 512), '512') + cell(icon(k, 128), '128') + cell(icon(k, 64), '64') + cell(icon(k, 32), '32') + cell(icon(k, 16), '16')
    b += cell(big(m.icon(k, 32), 32, 7), '32, enlarged 7 times') + cell(big(m.icon(k, 16), 16, 14), '16, enlarged 14 times')
    b += f'''</div><h2>The system looks, made by the icon tool of macOS from the layers in icons/Open-{k}.icon</h2><div class="cols"><div class="wall row">'''
    for r, l in (('Default', 'Default'), ('Dark', 'Dark'), ('ClearLight', 'Clear, light'), ('ClearDark', 'Clear, dark'), ('TintedLight', 'Tinted, light'), ('TintedDark', 'Tinted, dark')):
        b += cell(apple(k, r, 176, 1024), l)
    b += f'''</div><div class="row" style="padding:26px 0">{cell(f'<canvas width="16" height="16" style="width:176px;height:176px"></canvas><script type="x">{PIC}/apple/{k}-Default-16.png</script>', 'What macOS makes at 16 px')}</div></div>
<h2>In place</h2><div class="cols">{places(k, False)}{places(k, True)}</div>
<div class="cols"><div><h2>One color</h2><div class="row"><div style="background:#fff;padding:20px;border-radius:14px">{m.mono(k, 1024, 150, '#111')}</div><div style="background:#111;padding:20px;border-radius:14px">{m.mono(k, 1024, 150, '#fff')}</div>{cell(m.mono(k, 32), '32')}{cell(m.mono(k, 16), '16')}{cell(big(m.mono(k, 16, ink='#231a12'), 16, 10), '16, enlarged')}</div></div>
<div style="margin-left:40px"><h2>Out of focus, and from far away</h2><div class="row">{cell(f'<div style="filter:blur(3px)">{icon(k, 128)}</div>', 'Blur 3 px')}{cell(f'<div style="filter:blur(7px)">{icon(k, 128)}</div>', 'Blur 7 px')}{cell(far(k, 20), 'As 20 px')}{cell(far(k, 10), 'As 10 px')}</div></div></div>'''
    page('mark-' + k, b)


def compare():
    cell = lambda c, l='': f'<div>{c}{l}</div>'
    b = '<h1>Three marks</h1><p class="lead" style="max-width:none">Each one starts from another idea: a letter, a place, a moment. All sizes are real pixels.</p>'
    for i, k in enumerate(m.KEYS):
        title, lead, _, _ = TEXT[k]
        b += f'<div class="cols" style="align-items:flex-end;border-top:2px solid #231a12;padding:22px 0;margin-top:18px"><div style="width:236px;align-self:flex-start"><div style="font:400 30px/1 Brand;margin-bottom:12px">{title}</div><p style="font-size:16px">{lead}</p><img src="{PIC}/3d/3d-{k}.png" width="236" height="236" style="border-radius:14px;margin-top:16px"></div><div class="row">'
        b += cell(icon(k, 512, 512), '512') + cell(icon(k, 128), '128') + cell(icon(k, 64), '64') + cell(icon(k, 32), '32') + cell(icon(k, 16), '16')
        b += cell(big(m.icon(k, 16), 16, 10), '16, enlarged') + cell(m.mono(k, 1024, 128), 'One color') + cell(m.mono(k, 16), '16') + '</div></div>'
    d = {1: 'gores', 5: 'wayout', 9: 'flyaway'}
    b += '<h2>Together in one Dock, 1x and 2x</h2>'
    for c in ('lt', 'dk'):
        b += f'<div class="place {c}" style="margin-bottom:16px">{dock(d, 64, 11)}<br><br>{dock(d, 128, 11)}</div>'
    b += '<h2>Dark, clear and tinted</h2><div class="wall" style="display:grid;grid-template-columns:repeat(9,1fr);gap:18px">'
    for r in ('Dark', 'ClearLight', 'TintedDark'):
        for k in m.KEYS:
            b += apple(k, r, 160, 1024)
    page('compare', b + '</div>')


def daily():
    shot = lambda n, w=560: f'<img src="{PIC}/day/{n}.png" width="{w}">'
    crop = lambda n, x, y, w, h, z=2: f'<div style="width:{w*z}px;height:{h*z}px;background:url({PIC}/states/{n}.png) {-x*z}px {-y*z}px/{186*z}px auto;border-radius:10px"></div>'
    cell = lambda c, l: f'<div>{c}{l}</div>'
    b = '''<h1>The daily look</h1><p class="lead" style="max-width:60ch">The real sidebar page, on macOS with the system font. "Today" is the look of the app now. "Lift" is the proposal. It is off until you agree.</p>'''
    for th in ('light', 'dark'):
        b += f'<h2>{th.capitalize()}, sidebar left and right, at 2x</h2><div class="g4">'
        for side in ('left', 'right'):
            for br, l in (('none', 'Today'), ('lift', 'Lift')):
                b += f'<div><div class="crop {side}"><img src="{PIC}/day/{th}-{br}-{side}.png" width="1120"></div><p class="lab">{l}, {side}</p></div>'
        b += '</div>'
    b += '<h2>The parts, at 2x</h2><div class="row" style="align-items:flex-start;flex-wrap:wrap">'
    for th in ('light', 'dark'):
        b += cell(crop(f'{th}-focus', 0, 424, 186, 152), f'Seam, focus ring on the active tab, a chosen tab')
    for ms in (0, 90, 162, 260):
        b += cell(crop(f'light-lift-{ms}', 0, 576, 62, 44, 3), f'Download done, {ms} ms')
    b += '</div><p class="lab" style="max-width:none">The download lift is drawn, but the browser does not send its signal yet.</p><h2>The light when a Space opens: 300 ms, once</h2><div class="row">'
    for th in ('light', 'dark'):
        for ms in (0, 100, 200, 300):
            b += cell(crop(f'{th}-light-{ms}', 0, 0, 186, 400, 1), f'{ms} ms')
    b += '</div><h2>The cloths. Dye in the balloon, light sidebar, dark sidebar</h2><div class="sw">'
    for k, v in t.CLOTH.items():
        li, dk = t.resolve(*v)
        b += f'<div><div style="background:{v[0]};height:120px"></div><div style="background:{t.tohex(li)};height:64px;padding:10px;font:600 17px Text">{k.capitalize()}</div><div style="background:{t.tohex(dk)};color:#fbf3e4;height:64px;padding:10px;font:600 17px Text">{k.capitalize()}</div><p class="lab">{v[0]}<br>{t.tohex(li)}<br>{t.tohex(dk)}</p></div>'
    b += '</div><h2>The same cloths for people with color blindness</h2><div class="cvd">'
    import math
    enc = lambda v: 255*(12.92*v if v <= .0031308 else 1.055*v**(1/2.4)-.055)
    for kind in t.CVD:
        for i in (None, 0, 1):
            b += '<div>' + ''.join(f'<span style="background:{t.tohex([enc(max(0, min(1, sum(a*c for a, c in zip(row, [t.lin(x/255) for x in (t.unhex(v[0]) if i is None else t.resolve(*v)[i])]))))) for row in t.CVD[kind]])}"></span>' for v in t.CLOTH.values()) + '</div>'
        b += f'<p>{ {"normal": "Full color vision", "protan": "No red cones", "deutan": "No green cones", "tritan": "No blue cones"}[kind]}</p>'
    b += '</div><h2>Base colors by role</h2><div class="sw">'
    say = {'ground': 'Window without a Space color', 'sail': 'Active tab, cards, menus', 'ink': 'Text', 'sky': 'Focus ring, links, main button', 'on-sky': 'Text on sky', 'flame': 'It needs you', 'sun': 'It is done; marked text'}
    for k, (a, c) in t.BASE.items():
        b += f'<div><div style="background:{a};height:72px;border:1px solid #0002"></div><div style="background:{c};height:72px"></div><p class="lab"><b>{k}</b><br>{say[k]}<br>{a} {c}</p></div>'
    b += '''</div><h2>Type</h2><div class="cols" style="align-items:flex-start"><div style="flex:1.2"><div style="font:400 88px/1.02 Brand;letter-spacing:-.015em">Hello.<br>This one lifts.</div><p class="lab">Dela Gothic One, for the brand: setup, site, film. Open Font License.</p></div>
<div style="flex:1"><div style="font:600 34px/1.2 Text">Choose the colors of your first Space</div><p style="font-size:20px;margin-top:10px">Instrument Sans, for short text next to it. Open Font License.</p><p class="lab" style="margin-top:22px">The interface keeps the font of the system. It is sharper in small sizes, it covers more languages, and there is nothing to load.</p></div></div>'''
    page('daily', b, '''.g4{display:grid;grid-template-columns:repeat(4,1fr);gap:22px}.crop{height:1180px;overflow:hidden;border-radius:14px;position:relative}.crop img{position:absolute;top:0}.crop.left img{left:0}.crop.right img{right:0}
.sw{display:grid;grid-template-columns:repeat(8,1fr);gap:16px}.sw>div>div:first-child{border-radius:12px 12px 0 0}.cvd{display:grid;grid-template-columns:repeat(3,1fr) 220px;gap:10px 18px;align-items:center}.cvd>div{display:flex;height:46px;border-radius:8px;overflow:hidden}.cvd span{flex:1}''')


for key in m.KEYS:
    candidate(key)
compare()
daily()
