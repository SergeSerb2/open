"""World 2, Your Tune: pinned tabs are the pins of a music box. The comb is the sidebar."""
import sys, os
sys.path[:0] = [os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'), os.path.dirname(os.path.abspath(__file__))]
from ob import *
import tune

a = args()
ARR = a.shot == 'arrival'
s = reset(a, exposure=0.0, bounces=8, view='Khronos PBR Neutral')
R = random.Random(21)
RAD, PITCH, N = 1.9, 0.34, tune.TEETH
Z0 = -PITCH * (N - 1) / 2
START = 0.1

# --- a bright studio: warm white boxes with dark cards, so the steel has something to show
def studio(g):
    d = g.coord('Generated')
    x = g.n('ShaderNodeSeparateXYZ', Vector=d)
    z = g.ramp(g.n('ShaderNodeMapRange', Value=x.outputs[2], From_Min=-1, From_Max=1).outputs[0], [(0.0, (0.10, 0.11, 0.11)), (0.40, (0.34, 0.35, 0.34)), (0.49, (0.62, 0.63, 0.60)), (0.56, (0.95, 0.93, 0.88)), (0.66, (0.62, 0.62, 0.60)), (0.73, (0.16, 0.17, 0.16)), (0.8, (1.7, 1.66, 1.55, 1)), (1.0, (1.3, 1.3, 1.24, 1))])
    band = g.ramp(g.n('ShaderNodeMapRange', Value=x.outputs[0], From_Min=-1, From_Max=1).outputs[0], [(0.0, (0.95, 0.95, 0.95)), (0.18, (0.16, 0.19, 0.17)), (0.27, (1.25, 1.22, 1.15)), (0.55, (0.8, 0.82, 0.78)), (0.78, (0.22, 0.24, 0.22)), (0.86, (1.2, 1.2, 1.15))])
    c = g.mix(0.65, z, band, 'MULTIPLY')
    cam = g.n('ShaderNodeLightPath').outputs['Is Camera Ray']
    return g.n('ShaderNodeBackground', Color=g.mix(cam, c, srgb('#bfe0c4')), Strength=0.8).outputs[0]
world(studio)

def steel(g, b):
    p = g.coord('Object')
    n = g.noise(g.n('ShaderNodeMapping', Vector=p, Scale=(1.2, 60, 60)).outputs[0], 3.0, 4)
    g.link(g.math('ADD', 0.10, g.math('MULTIPLY', n, 0.16)), b.inputs['Roughness'])
    y = g.n('ShaderNodeSeparateXYZ', Vector=p).outputs[1]
    crown_ = g.math('MULTIPLY', g.math('MULTIPLY', y, y), -1.6)
    g.link(g.bump(g.math('ADD', crown_, g.math('MULTIPLY', n, 0.0006)), 1.0, 1.0), b.inputs['Normal'])
M_steel = mat('steel', steel, color=(0.82, 0.82, 0.80, 1), metal=1)
M_edge = mat('steel2', color=(0.72, 0.73, 0.72, 1), metal=1, rough=0.12)
M_brass = mat('brass', color=srgb('#ffd27a'), metal=1, rough=0.16)
M_ruby = mat('ruby', color=srgb('#ff2f3c'), rough=0.03, trans=0.55, ior=1.76, coat=0.5, emit=srgb('#d0102a'), emit_k=0.12)
M_blue = mat('blued', color=srgb('#2145a8'), metal=1, rough=0.18)
M_ink = mat('ink', color=srgb('#2a1712'), rough=0.6)
M_enam = mat('enamel', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 0.9, 3), 0.05, 0.05), b.inputs['Normal']), color=srgb('#fbfaf3'), rough=0.09, coat=0.7)
def lacquer(g, b):
    p = g.coord('Object')
    z = g.n('ShaderNodeSeparateXYZ', Vector=p).outputs[2]
    ring = g.math('LESS_THAN', g.math('FRACT', g.math('DIVIDE', g.math('SUBTRACT', z, Z0 + PITCH / 2), PITCH)), 0.035)
    fl = g.noise(p, 210, 2)
    g.link(g.mix(ring, g.mix(g.math('MULTIPLY', fl, 0.5), srgb('#e8452a'), srgb('#f4633f')), srgb('#8d1c0c')), b.inputs['Base Color'])
    g.link(g.bump(ring, 0.4, -0.006), b.inputs['Normal'])
M_lac = mat('lacquer', lacquer, rough=0.22, coat=1.0, coat_rough=0.03, spec=0.5)

def pin_mesh(h=0.15, r=0.026):
    o = lathe('pin', [(0.001, h), (r * 0.7, h - 0.004), (r, h - 0.022), (r, 0.012), (r * 1.7, 0.0), (r * 1.7, -0.02)], M_brass, 14)
    d = o.data
    bpy.data.objects.remove(o)
    return d

def screw(loc, r, rot=(math.pi / 2, 0, 0), m=None, slot=0.4):
    o = lathe('screw', [(0.001, 0.09), (r * 0.72, 0.09), (r * 0.96, 0.05), (r, 0.0), (r, -0.05)], m or M_blue, 48)
    o.location, o.rotation_euler = loc, rot
    k = box('slot', (r * 1.7, r * 0.22, 0.02), (0, 0, 0.083), M_ink, (0, 0, slot))
    k.parent = o
    return o
def jewel(loc, r):
    c = lathe('chaton', [(r * 0.92, 0.0), (r * 1.0, 0.07), (r * 1.38, 0.07), (r * 1.46, 0.02), (r * 1.46, -0.05)], M_brass, 64)
    j = lathe('jewel', [(0.001, 0.02), (r * 0.18, 0.02), (r * 0.24, 0.05), (r * 0.7, 0.075), (r * 0.95, 0.03), (r * 0.95, -0.03)], M_ruby, 64)
    for o in (c, j):
        o.location, o.rotation_euler = loc, (math.pi / 2, 0, 0)

NAMES = ['Night bus', 'Rent', 'Tide table', 'Allotment', 'Radio', 'Lathe manual', 'Bread, day 2', 'Ferry times', 'Plans', 'Gear ratios', 'Choir', 'Cylinder No. 4', 'Spring steel', 'Letters', 'Weather', 'Film club', 'Tuning a comb', 'Trains', 'Garden', 'Birds', 'Small Machines', 'Hello']

if not ARR:
    cyl = link(bpy.data.objects.new('cyl', None))
    H = PITCH * N + 0.5
    drum = lathe('drum', [(0.001, -H / 2), (RAD - 0.05, -H / 2), (RAD, -H / 2 + 0.05), (RAD, H / 2 - 0.05), (RAD - 0.05, H / 2), (1.62, H / 2), (1.58, H / 2 - 0.12), (0.75, H / 2 - 0.12)], M_lac, 256)
    drum.parent = cyl
    # the end cap: a turned brass ring with a cut amber jewel in its opening. This is the mark of this world.
    def turned(g, b):
        o = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs
        rad = g.math('SQRT', g.math('ADD', g.math('MULTIPLY', o[0], o[0]), g.math('MULTIPLY', o[1], o[1])))
        g.link(g.bump(g.math('SINE', g.math('MULTIPLY', rad, 210.0)), 0.16, 0.004), b.inputs['Normal'])
    M_turned = mat('turned brass', turned, color=srgb('#f0b850'), metal=1, rough=0.30)
    cap = lathe('cap', [(1.50, H / 2 - 0.12), (1.50, H / 2 + 0.05), (1.44, H / 2 + 0.10), (0.70, H / 2 + 0.10), (0.64, H / 2 + 0.05), (0.64, H / 2 - 0.12), (0.30, H / 2 - 0.12)], M_turned, 128)
    cap.parent = cyl
    M_amber = mat('amber', color=srgb('#c95a00'), rough=0.04, coat=1.0, emit=srgb('#ff9000'), emit_k=0.45)
    axle_p = [(0.001, H / 2 + 0.40), (0.24, H / 2 + 0.40), (0.41, H / 2 + 0.26), (0.47, H / 2 + 0.12), (0.47, H / 2 - 0.1)]
    axle = lathe('axle', axle_p, M_amber, 10)
    axle.data.polygons.foreach_set('use_smooth', [False] * len(axle.data.polygons))
    axle.parent = cyl
    pm = pin_mesh()
    def add_pin(t, k, off):
        an = math.pi - 2 * math.pi * t / tune.REV
        o = bpy.data.objects.new('pin', pm)
        o.location = (RAD * math.cos(an), RAD * math.sin(an), Z0 + PITCH * k + off)
        o.rotation_euler = (math.pi / 2, 0, an + math.pi / 2)
        o.parent = cyl
        s.collection.objects.link(o)
    for t, k, v in tune.NOTES:
        add_pin(t, k, 0)
    # the other two tunes sit between the teeth. Move the cylinder by a hair to play them.
    for q, off in ((1, 0.115), (2, -0.115), (3, 0.075), (4, -0.075), (5, 0.115), (6, -0.115)):
        T = random.Random(q)
        for t, k, v in tune.NOTES:
            add_pin(t + T.choice((0.2, 0.43, 0.65, -0.3)), (k * 3 + q * 5 + int(t * 2)) % N, off)
    # the comb: one tooth is one tab
    teeth = []
    TIP = -RAD - 0.055
    for k in range(N):
        L = 5.0 - 0.10 * k
        root = link(bpy.data.objects.new('tooth', None))
        root.location = (TIP - L, 0, Z0 + PITCH * k)
        w0, w1 = PITCH * 0.80, PITCH * 0.52
        prof = [(0, -w0 / 2), (L * 0.80, -w0 / 2), (L * 0.90, -w1 / 2), (L - 0.05, -w1 / 2), (L, -w1 / 2 + 0.05), (L, w1 / 2 - 0.05), (L - 0.05, w1 / 2), (L * 0.90, w1 / 2), (L * 0.80, w0 / 2), (0, w0 / 2)]
        o = extrude('blade', prof, 0.10, M_steel, bev=0.012)
        o.parent = root
        lab = text(NAMES[k], 'BarlowSC-SemiBold.ttf', 0.205, M_ink, (L * 0.80 - 0.10, -0.0525, -0.066), (math.pi / 2, 0, 0), 0.0, 0.0, 'RIGHT', track=1.03)
        lab.parent = root
        teeth.append((root, L))
    box('spine', (3.2, 0.34, PITCH * N + 0.7), (TIP - 6.4, 0.10, 0), M_steel, bev=0.05)
    for z in (-2.7, 0, 2.7):
        screw((TIP - 5.85, -0.09, z), 0.30, slot=0.5 + z)
    # the white enamel plate behind, with jewels and blued screws
    extrude('plate', rounded(19, 12.4, 0.5, 12), 0.3, M_enam, bev=0.05).location = (-0.4, 3.1, 0.1)
    text('OPEN\nMOVEMENT\nNo. 1', 'BarlowSC-SemiBold.ttf', 0.56, M_ink, (4.32, 2.93, 2.75), (math.pi / 2, 0, 0), track=1.04, leading=0.92)
    jewel((5.6, 2.9, -0.9), 0.42)
    jewel((3.6, 2.9, -2.9), 0.30)
    for x, z in ((8.4, 5.4), (8.4, -5.2)):
        screw((x, 2.93, z), 0.36)
    # a train of two wheels on the plate
    def gear(x, y, z, r, n, m, spokes=5):
        out = []
        for i in range(n):
            for dt, rr_ in ((0.0, 0.93), (0.22, 0.95), (0.36, 1.0), (0.62, 1.0), (0.78, 0.95)):
                an = (i + dt) / n * 2 * math.pi
                out.append((r * rr_ * math.cos(an), r * rr_ * math.sin(an)))
        holes = []
        for q in range(spokes):
            a0, a1 = (q + 0.09) / spokes * 6.2832, (q + 0.91) / spokes * 6.2832
            ho = [(r * 0.78 * math.cos(a0 + (a1 - a0) * j / 14), r * 0.78 * math.sin(a0 + (a1 - a0) * j / 14)) for j in range(15)]
            b0, b1 = a0 + 0.22, a1 - 0.22
            ho += [(r * 0.28 * math.cos(b1 + (b0 - b1) * j / 8), r * 0.28 * math.sin(b1 + (b0 - b1) * j / 8)) for j in range(9)]
            holes.append(ho)
        piv = link(bpy.data.objects.new('gear', None))
        piv.location = (x, y, z)
        o = extrude('wheel', out, 0.12, m, holes, bev=0.012)
        o.parent = piv
        return piv
    g1 = gear(5.6, 2.6, -0.9, 2.0, 60, M_brass)
    g2 = gear(3.6, 2.45, -2.9, 1.02, 30, M_brass, 4)

    lamp('AREA', (-6, -8, 9), (-1, 0, 0), 760, '#fff4e2', 5, 3)
    lamp('AREA', (9, -5, 3), (0, 0, 0), 330, '#eaf6ff', 2, 7)
    lamp('AREA', (-9, -3, -5), (-2, 0, 0), 120, '#ffffff', 4, 4)

    def play(t):
        cyl.rotation_euler[2] = 2 * math.pi * t / tune.REV
        g1.rotation_euler[1] = t * 0.5
        g2.rotation_euler[1] = -t * 1.0
        for k, (root, L) in enumerate(teeth):
            y = 0.0
            for q in (-tune.REV, 0, tune.REV):
                for tn, kk, v in tune.NOTES:
                    if kk != k:
                        continue
                    d = t - (tn + q)
                    lift = 0.17
                    if -lift < d <= 0:
                        y = max(y, 0.125 * (1 + d / lift))
                    elif 0 < d < 1.0:
                        y += 0.055 * math.exp(-d * 6.0) * math.cos(d * 2 * math.pi * 11)
            root.rotation_euler[2] = -y / L
    play(tune.NOTES[2][0] + 1.32 * 3 - 0.02)
    camera((-3.7, -9.9, 5.9), (-0.88, -0.3, 2.14), 44, focus=(-1.95, -0.25, 1.9), fstop=0.18)
else:
    # --- the comb widens into the sidebar, the cylinder unrolls into the page. 1 unit = 100 UI px
    PX = lambda u, v, y=0.0: Vector((u / 100 - 7.2, y, 4.5 - v / 100))
    def uvmap(g, img):
        w = g.n('ShaderNodeNewGeometry').outputs['Position']
        q = g.n('ShaderNodeSeparateXYZ', Vector=w)
        v = g.n('ShaderNodeCombineXYZ', X=g.math('ADD', g.math('DIVIDE', q.outputs[0], 14.4), 0.5), Y=g.math('ADD', g.math('DIVIDE', q.outputs[2], 9.0), 0.5)).outputs[0]
        return g.n('ShaderNodeTexImage', dict(image=image(img), extension='CLIP'), Vector=v)
    # sidebar body: one lacquered plate
    def sidep(g, b):
        t = uvmap(g, 'ui-2-side.png')
        g.link(g.mix(t.outputs[1], srgb('#e5482d'), t.outputs[0]), b.inputs['Base Color'])
        g.link(g.bump(g.math('ADD', g.noise(g.coord('Object'), 1.2, 3), g.math('MULTIPLY', t.outputs[1], 0.12)), 0.06, 0.04), b.inputs['Normal'])
    pl = extrude('sidebody', rounded(2.95, 9.0, 0.2, 12), 0.16, mat('sidep', sidep, rough=0.2, coat=1.0, coat_rough=0.03), bev=0.03)
    pl.location = PX(147.5, 450, 0.10)
    # rows are still teeth: steel edges, lacquer face, and each one its own length
    def rowm(sel):
        def f(g, b):
            t = uvmap(g, 'ui-2-side.png')
            n = g.n('ShaderNodeSeparateXYZ', Vector=g.n('ShaderNodeNewGeometry').outputs['Normal']).outputs[1]
            face = g.math('LESS_THAN', n, -0.8)
            col = g.mix(t.outputs[1], srgb('#ee5b3e') if not sel else srgb('#fffdf6'), t.outputs[0])
            g.link(g.mix(face, (0.8, 0.8, 0.79, 1), col), b.inputs['Base Color'])
            g.link(g.math('SUBTRACT', 1.0, face), b.inputs['Metallic'])
        return mat('row', f, rough=0.17, coat=0.6, coat_rough=0.03)
    M0, M1 = rowm(False), rowm(True)
    rows = [(253, 0, 0), (293, 0, 0), (333, 1, 0), (373, 1, 0), (435.5, 0, 0), (475.5, 0, 1), (515.5, 0, 0), (555.5, 0, 0)]
    for i, (y, ind, sel) in enumerate(rows):
        x0, x1 = 17 + 19 * ind, 274
        o = extrude('row', rounded((x1 - x0) / 100, 0.355, 0.12, 8), 0.14, M1 if sel else M0, bev=0.022)
        o.location = PX((x0 + x1) / 2, y + 18.5, -0.07 - 0.02 * sel)
    # teeth that are not needed yet slide back under the page, still steel
    for i in range(7):
        y = 628 + i * 31
        L = 2.45 - 0.05 * i - 0.10 * (i % 3)
        o = extrude('blade', [(-L, -0.105), (0.15, -0.105), (0.40, -0.07), (0.62, -0.07), (0.66, -0.03), (0.66, 0.03), (0.62, 0.07), (0.40, 0.07), (0.15, 0.105), (-L, 0.105)], 0.09, M_steel, bev=0.012)
        o.location = PX(262, y, -0.075)
    # the page: enamel sheet, unrolled up to XR, the rest still a cylinder with its pins
    X0, XR, Zt, Zb = 2.85 - 7.2, 5.05, 4.41, -4.41
    RR = 1.02
    NS, seg = 260, []
    flat = XR - X0
    total = flat + 2 * math.pi * RR * 1.18
    ps, us = [], []
    for i in range(NS + 1):
        q = total * i / NS
        if q <= flat:
            ps.append((X0 + q, 0.0)); us.append(X0 + q)
        else:
            th = (q - flat) / RR
            r = RR * (1 - 0.012 * th)
            ps.append((XR + r * math.sin(th), -(RR - r * math.cos(th)) )); us.append(X0 + q)
    V, F, UV = [], [], []
    for (x, y), u in zip(ps, us):
        for z in (Zb, Zt):
            V.append((x, y, z)); UV.append(((u + 7.2) / 14.4, (z + 4.5) / 9.0))
    F = [(2 * i, 2 * i + 2, 2 * i + 3, 2 * i + 1) for i in range(NS)]
    def sheet(g, b):
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-2-page.png'), extension='CLIP'), Vector=g.coord('UV'))
        bf = g.n('ShaderNodeNewGeometry').outputs['Backfacing']
        page = g.mix(t.outputs[1], srgb('#fbfaf5'), t.outputs[0])
        z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs[2]
        ring = g.math('LESS_THAN', g.math('FRACT', g.math('DIVIDE', z, PITCH)), 0.035)
        lac = g.mix(ring, srgb('#e8452a'), srgb('#8d1c0c'))
        g.link(g.mix(bf, page, lac), b.inputs['Base Color'])
        g.link(g.bump(g.noise(g.coord('Object'), 0.8, 3), 0.04, 0.05), b.inputs['Normal'])
    sh = mesh('page', V, F, mat('sheet', sheet, rough=0.15, coat=0.8, coat_rough=0.03), True, uvs=UV)
    # pins on the outside of the roll
    pm = pin_mesh(0.15, 0.034)
    T = random.Random(4)
    for _ in range(330):
        an = T.uniform(0.9, 6.0)
        o = bpy.data.objects.new('pin', pm)
        rad = RR * (1 - 0.012 * an) 
        z = PITCH * round(T.uniform(Zb + 0.25, Zt - 0.25) / PITCH) + T.choice((0.07, 0.17, 0.27))
        nx, ny = math.sin(an), math.cos(an)
        o.location = (XR + rad * nx, -(RR - rad * ny), z)
        o.rotation_euler = (Vector((nx, ny, 0))).to_track_quat('Z', 'Y').to_euler()
        s.collection.objects.link(o)
    # the notes of the page stay real pins, domed
    dome = lathe('dome', [(0.001, 0.075), (0.03, 0.07), (0.058, 0.045), (0.068, 0.0)], mat('domered', color=srgb('#e8452a'), rough=0.2, coat=1.0), 28)
    dd = dome.data
    bpy.data.objects.remove(dome)
    # same formula as ui.html: 44 notes in the roll block
    rx, rw, ry = 285 + 44, 1146 - 88, None
    top = 9 + 72 + 22 + 2 * 128 * 0.86 + 26 + 12 + 2
    for i in range(44):
        u = rx + rw * (1 + i * 2.24) / 100 + 6.5
        v = top + 18 + math.floor(4.4 + 4.2 * math.sin(i * .52) * math.cos(i * .21)) * 28 + 6.5
        p = PX(u, v, -0.002)
        if p.x > XR - 0.1:
            continue
        o = bpy.data.objects.new('dome', dd)
        o.location, o.rotation_euler = p, (math.pi / 2, 0, 0)
        s.collection.objects.link(o)
    # ground: the movement plate
    extrude('plate', rounded(60, 40, 0.5, 4), 0.3, mat('ground', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 0.5, 3), 0.03, 0.05), b.inputs['Normal']), color=srgb('#cdebcf'), rough=0.4, coat=0.2)).location = (0, 1.35, 0)
    for x, z in ((-8.6, 4.2), (-8.6, -4.2)):
        screw((x, 1.12, z), 0.34, slot=0.7)
    lamp('AREA', (-7, -9, 9), (0, 0, 0), 1250, '#fff4e2', 4, 4)
    lamp('AREA', (9, -7, 3), (3, 0, 0), 330, '#eaf6ff', 2, 8)
    camera((-2.6, -21.0, 2.6), (0.12, 0, -0.05), 43)

def update(f):
    t = START + f / 30
    play(t)
    k = smooth(f / 180)
    camera((-4.4 + 0.7 * k, -9.0 - 0.9 * k, 3.9 + 2.0 * k), (-1.6 + 0.72 * k, -0.3, 0.9 + 1.12 * k), 44, focus=(-1.95, -0.25, 0.9 + 1.0 * k), fstop=0.18)
render(a, update if not ARR else None)
