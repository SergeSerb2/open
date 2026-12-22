#!/usr/bin/env python3
"""The review sheet of the daily look. sheets.py <pictures dir> <fonts dir> <out dir for html>

The pictures dir holds day/ and states/ (tools/shoot-*.sh and .mjs make them).
"""
import os, re, sys
sys.dont_write_bytecode = True
import tokens as t
PIC, FONTS, OUT = sys.argv[1:4]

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


daily()
