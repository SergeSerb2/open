"""World 1, Elsewhere: every Space is a door with its own weather behind it."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
from ob import *

a = args()
s = reset(a, look='AgX - Medium High Contrast', exposure=0.35, bounces=6)
random.seed(4)
ARR = a.shot == 'arrival'
outer = s.collection

# --- the dusk outside -------------------------------------------------------
def dusk(g):
    z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated'))
    x = z.outputs[0]
    h = z.outputs[2]
    sky = g.ramp(h, [(0.0, srgb('#c99a63', 0.55)), (0.035, srgb('#8f9c86', 0.42)), (0.12, srgb('#3f6d7c', 0.34)), (0.32, srgb('#123a5c', 0.26)), (0.8, srgb('#04142c', 0.2))])
    cool = g.ramp(h, [(0.0, srgb('#6f8c93', 0.42)), (0.05, srgb('#547c8c', 0.36)), (0.16, srgb('#235471', 0.3)), (0.4, srgb('#0b2c4e', 0.24)), (0.85, srgb('#04142c', 0.2))])
    col = g.mix(g.n('ShaderNodeMapRange', Value=x, From_Min=-0.5, From_Max=0.9).outputs[0], cool, sky)
    st = g.n('ShaderNodeTexVoronoi', Vector=g.coord('Generated'), Scale=190).outputs[0]
    star = g.math('MULTIPLY', g.math('LESS_THAN', st, 0.05), g.n('ShaderNodeMapRange', Value=h, From_Min=0.12, From_Max=0.5, To_Max=0.8).outputs[0])
    col = g.mix(star, col, (1, 0.95, 0.85, 1), 'ADD')
    diff = g.n('ShaderNodeLightPath').outputs['Is Diffuse Ray']
    return g.n('ShaderNodeBackground', Color=col, Strength=g.math('ADD', 1.0, g.math('MULTIPLY', diff, 4.0))).outputs[0]
world(dusk)
s.world.cycles.sampling_method = 'NONE'

moon = lamp('SUN', (0, 0, 20), (9, 6, 13.5), 1.5, '#a9cfe0', 0.35)

def salt(g, b):
    p = g.coord('Object')
    warp = g.n('ShaderNodeVectorMath', dict(operation='ADD'), i0=p, i1=g.n('ShaderNodeVectorMath', dict(operation='SCALE'), i0=g.n('ShaderNodeTexNoise', Vector=p, Scale=0.9, Detail=5).outputs[1], Scale=0.55).outputs[0]).outputs[0]
    d = g.n('ShaderNodeTexVoronoi', dict(feature='DISTANCE_TO_EDGE', voronoi_dimensions='2D'), Vector=warp, Scale=0.95).outputs[0]
    fine = g.noise(p, 26, 8, 0.7)
    ridge = g.ramp(d, [(0.0, (1, 1, 1)), (0.05, (0.7, 0.7, 0.7)), (0.16, (0, 0, 0))], 'EASE')
    ridge = g.math('MULTIPLY', ridge, g.n('ShaderNodeMapRange', Value=fine, From_Min=0.25, From_Max=0.7, To_Min=0.35, To_Max=1.15).outputs[0])
    pool = g.n('ShaderNodeMapRange', Value=g.noise(p, 0.16, 3), From_Min=0.44, From_Max=0.60).outputs[0]
    if ARR:
        pool = g.math('MAXIMUM', pool, 0.94)
    wet = g.math('MULTIPLY', g.math('SUBTRACT', 1.0, g.n('ShaderNodeMapRange', Value=ridge, From_Min=0.05, From_Max=0.4).outputs[0]), pool, True)
    g.link(g.mix(wet, srgb('#e6e0d3'), srgb('#b9beb6')), b.inputs['Base Color'])
    crust = g.math('ADD', 0.42, g.math('MULTIPLY', fine, 0.35))
    g.link(g.n('ShaderNodeMix', i0=wet, i2=crust, i3=0.025).outputs[0], b.inputs['Roughness'])
    h = g.math('ADD', ridge, g.math('MULTIPLY', g.math('MULTIPLY', fine, g.math('SUBTRACT', 1.0, wet)), 0.22))
    ripple = g.math('MULTIPLY', g.noise(p, 7, 2), 0.006)
    g.link(g.bump(g.math('ADD', h, ripple), 1.0, 0.045), b.inputs['Normal'])
M_salt = mat('salt', salt, spec=0.5)
mesh('ground', [(-3000, -200, 0), (3000, -200, 0), (3000, 5000, 0), (-3000, 5000, 0)], [(0, 1, 2, 3)], M_salt)

# far ridge line
pts = []
for i in range(400):
    x = -2600 + i * 13
    pts.append((x, 26 + 62 * noise.fractal(Vector((x * 0.0021, 3.3, 0)), 1.0, 2.1, 6) + 30 * math.exp(-((x + 900) / 500) ** 2)))
v = [(x, 2400, max(z, 0)) for x, z in pts] + [(x, 2400, -5) for x, z in pts]
mesh('ridge', v, [(i, i + 1, i + 401, i + 400) for i in range(399)], mat('ridge', emit=srgb('#2b4c5c', 0.33), emit_k=1.0, color=(0, 0, 0, 1), spec=0.0))

def plaster(g, b):
    p = g.coord('Object')
    n1, n2 = g.noise(p, 2.2, 6, 0.6), g.noise(p, 38, 6, 0.7)
    trowel = g.noise(g.n('ShaderNodeMapping', Vector=p, Scale=(3, 3, 14)).outputs[0], 1.4, 4, 0.6, 1.2)
    g.link(g.mix(n1, srgb('#f7f2e6'), srgb('#e4dac6')), b.inputs['Base Color'])
    g.link(g.bump(g.math('ADD', g.math('MULTIPLY', trowel, 0.5), g.math('MULTIPLY', n2, 0.12)), 0.5, 0.03), b.inputs['Normal'])
M_plaster = mat('plaster', plaster, rough=0.82)

def paint(hexa):
    def f(g, b):
        p = g.coord('Object')
        grain = g.noise(g.n('ShaderNodeMapping', Vector=p, Scale=(16, 0.7, 16)).outputs[0], 3.0, 6, 0.6, 0.4)
        wear = g.ramp(g.noise(p, 3.4, 8, 0.72), [(0.0, (0, 0, 0)), (0.66, (0, 0, 0)), (0.71, (1, 1, 1))])
        g.link(g.mix(wear, g.mix(grain, srgb(hexa), srgb(hexa, 0.62)), srgb('#b9a88c')), b.inputs['Base Color'])
        g.link(g.bump(grain, 0.25, 0.01), b.inputs['Normal'])
    return mat('paint' + hexa, f, rough=0.55, spec=0.25)
M_brass = mat('brass', color=srgb('#ffb02e'), metal=1.0, rough=0.22)

# --- worlds behind the doors ------------------------------------------------
def dome(offset, build, r=420):
    v, f, N, K = [], [], 48, 24
    for j in range(K + 1):
        t = math.pi * j / K
        for i in range(N):
            p = 2 * math.pi * i / N
            v.append((r * math.sin(t) * math.cos(p), r * math.sin(t) * math.sin(p), r * math.cos(t)))
    for j in range(K):
        for i in range(N):
            f.append((j * N + i, (j + 1) * N + i, (j + 1) * N + (i + 1) % N, j * N + (i + 1) % N))
    m = bpy.data.materials.new('dome')
    m.use_nodes = True
    m.node_tree.nodes.clear()
    m.node_tree.nodes.new('ShaderNodeOutputMaterial')
    g = G(m.node_tree)
    g.out(build(g))
    ob = mesh('dome', v, f, m, True)
    ob.location = offset
    ob.visible_shadow = False
    return ob

def sky(stops, k, cloud=0.0, tint=(1, 1, 1, 1), sun=None, sunk=30, scale=2.6):
    def f(g):
        d = g.n('ShaderNodeVectorMath', dict(operation='NORMALIZE'), i0=g.coord('Object')).outputs[0]
        z = g.n('ShaderNodeSeparateXYZ', Vector=d).outputs[2]
        col = g.ramp(z, [(p, srgb(c)) for p, c in stops])
        if cloud:
            q = g.n('ShaderNodeMapping', Vector=d, Scale=(1, 1, 2.6)).outputs[0]
            n = g.noise(q, scale, 10, 0.56, 0.25)
            up = g.noise(g.n('ShaderNodeMapping', Vector=q, Location=(0.03, -0.02, 0.085)).outputs[0], scale, 10, 0.56, 0.25)
            m = g.ramp(n, [(0.52, (0, 0, 0)), (0.60, (1, 1, 1))], 'EASE')
            shade = g.n('ShaderNodeMapRange', Value=g.math('SUBTRACT', n, up), From_Min=-0.07, From_Max=0.07).outputs[0]
            col = g.mix(g.math('MULTIPLY', m, cloud), col, g.mix(shade, srgb('#b9c3cc'), tint))
        if sun:
            c = g.n('ShaderNodeVectorMath', dict(operation='DOT_PRODUCT'), i0=d, i1=Vector(sun).normalized()).outputs[1]
            col = g.mix(g.math('MULTIPLY', g.math('POWER', g.math('MAXIMUM', c, 0.0), 260.0), 0.55), col, (sunk * 0.6, sunk * 0.3, sunk * 0.06, 1))
            col = g.mix(g.math('GREATER_THAN', c, 0.99952), col, (sunk, sunk * 0.24, 0.0, 1))
        return g.n('ShaderNodeEmission', Color=col, Strength=k).outputs[0]
    return f

def inner_sun(coll, direction, k, color):
    l = lamp('SUN', (0, 0, 0), direction, k, color, 0.009)
    l.light_linking.receiver_collection = coll
    return l

def field(off):
    """Barley at noon."""
    c = bpy.data.collections.new('field')
    s.collection.children.link(c)
    ox, oy, _ = off
    R = random.Random(9)
    def hill(x, y):
        return 0.0 if y < 14 else 0.0011 * (y - 14) ** 1.6 * (0.55 + 0.45 * math.sin(x * 0.03 + 0.8) + 0.25 * math.sin(x * 0.011 + y * 0.02))
    NX, NY = 90, 90
    v = [(-90 + 180 * i / NX, -4 + 170 * (j / NY) ** 1.7, 0) for j in range(NY + 1) for i in range(NX + 1)]
    v = [(x, y, hill(x, y) - 0.03) for x, y, _ in v]
    f = [(j * (NX + 1) + i, j * (NX + 1) + i + 1, (j + 1) * (NX + 1) + i + 1, (j + 1) * (NX + 1) + i) for j in range(NY) for i in range(NX)]
    def soil(g, b):
        p = g.coord('Object')
        row = g.noise(g.n('ShaderNodeMapping', Vector=p, Scale=(3.2, 0.5, 1)).outputs[0], 2.0, 8, 0.7)
        g.link(g.mix(row, srgb('#8a5a12'), srgb('#d99a2b')), b.inputs['Base Color'])
        g.link(g.bump(row, 1.0, 0.4), b.inputs['Normal'])
    gr = mesh('soil', v, f, mat('soil', soil, rough=0.9), True, coll=c)
    gr.location = off
    stalk = mat('stalk', lambda g, b: g.n('ShaderNodeMixShader', Fac=0.42, i1=b.outputs[0], i2=g.n('ShaderNodeBsdfTranslucent', Color=srgb('#ffcf4d')).outputs[0]).outputs[0], color=srgb('#e8b140'), rough=0.6)
    clumps = []
    for k in range(5):
        vv, ff = [], []
        for _ in range(46):
            x, y = R.gauss(0, 0.17), R.gauss(0, 0.17)
            h, t, w = R.uniform(0.62, 1.0), R.uniform(0, 6.28), 0.0065
            bend = R.uniform(0.08, 0.3)
            dx, dy = math.cos(t), math.sin(t)
            for q, wd in ((0, 1), (0.45, 0.9), (0.74, 0.8), (0.78, 2.6), (0.9, 2.9), (1.0, 1.4), (1.22, 0.15)):
                o = bend * q * q
                px, py, pz = x + dx * o, y + dy * o, h * q * (1 - 0.18 * bend * q)
                n = len(vv)
                vv += [(px - dy * w * wd, py + dx * w * wd, pz), (px + dy * w * wd, py - dx * w * wd, pz)]
                if q:
                    ff.append((n - 2, n - 1, n + 1, n))
        d = bpy.data.meshes.new('clump')
        d.from_pydata(vv, [], ff)
        d.materials.append(stalk)
        clumps.append(d)
    obs = []
    for _ in range(9500):
        y = 0.9 + 46 * R.random() ** 1.75
        x = R.uniform(-1, 1) * (2.6 + y * 0.72)
        if abs(x - 0.35 * math.sin(y * 0.22)) < 0.42 + 0.1 * math.sin(y * 3) and y < 40:
            continue
        o = bpy.data.objects.new('b', R.choice(clumps))
        o.location = (ox + x, oy + y, hill(x, y))
        o.rotation_euler = (R.uniform(-0.09, 0.09), R.uniform(-0.09, 0.09), R.uniform(0, 6.28))
        k = R.uniform(0.8, 1.15)
        o.scale = (k, k, k)
        c.objects.link(o)
        obs.append((o, o.rotation_euler.copy(), x, y))
    # one tree, far away on the path
    tr = mat('tree', lambda g, b: g.n('ShaderNodeMixShader', Fac=0.45, i1=b.outputs[0], i2=g.n('ShaderNodeBsdfTranslucent', Color=srgb('#b9a52e')).outputs[0]).outputs[0], color=srgb('#4f6a24'), rough=0.6)
    tx, ty = (-2.6, 58) if ARR else (3.4, 62)
    lv, lf_ = [], []
    puffs = [(R.gauss(0, 1.5), R.gauss(0, 1.5), R.gauss(0.2, 0.95), R.uniform(0.7, 1.25)) for _ in range(34)]
    for _ in range(16000):
        px, py, pz, pr = R.choice(puffs)
        d = Vector((R.gauss(0, 1), R.gauss(0, 1), R.gauss(0, 0.8))).normalized() * pr * R.random() ** 0.35
        u = Vector((R.gauss(0, 1), R.gauss(0, 1), R.gauss(0, 1))).normalized() * 0.085
        w_ = u.orthogonal().normalized() * 0.05
        c0 = Vector((px, py, pz)) + d
        n = len(lv)
        lv += [c0 - u, c0 + w_, c0 + u, c0 - w_]
        lf_.append((n, n + 1, n + 2, n + 3))
    tree = mesh('tree', lv, lf_, tr, coll=c)
    tree.location = (ox + tx, oy + ty, hill(tx, ty) + 5.0)
    bark = mat('bark', color=srgb('#3a2718'))
    for q in range(7):
        an = q * 0.9
        tube('limb', [(ox + tx, oy + ty, hill(tx, ty) + 1.6 + 0.2 * q), (ox + tx + 0.5 * math.cos(an), oy + ty + 0.5 * math.sin(an), hill(tx, ty) + 3.4), (ox + tx + 1.5 * math.cos(an), oy + ty + 1.5 * math.sin(an), hill(tx, ty) + 5.0)], 0.06, bark, coll=c)
    tube('trunk', [(ox + tx, oy + ty, hill(tx, ty) - 0.5), (ox + tx + 0.12, oy + ty, hill(tx, ty) + 2), (ox + tx, oy + ty, hill(tx, ty) + 4.4)], 0.17, bark, coll=c)
    inner_sun(c, (SUN[0], -1, -0.30), 4.2, '#ffcf8a')
    dome(off, sky([(0.0, '#ffd995'), (0.035, '#ffcf86'), (0.085, '#a5d3d2'), (0.17, '#4aa6d8'), (0.4, '#1f73c4'), (1, '#124c9c')], 0.8, 0.85, (1.25, 1.02, 0.72, 1), sun=(-SUN[0], 1, 0.158), sunk=1.55))
    return obs

def simple(off, stops, k, ground, sun=None, bumpy=0.0, cloud=0.0, light=None):
    c = bpy.data.collections.new('simple')
    s.collection.children.link(c)
    def f(g, b):
        n = g.noise(g.n('ShaderNodeMapping', Vector=g.coord('Object'), Scale=(1, 2.6, 1)).outputs[0], 0.35, 8, 0.6)
        g.link(g.mix(n, srgb(ground), srgb(ground, 0.55)), b.inputs['Base Color'])
        g.link(g.bump(n, 1.0, bumpy), b.inputs['Normal'])
    gr = mesh('g', [(-200, -4, 0), (200, -4, 0), (200, 300, 0), (-200, 300, 0)], [(0, 1, 2, 3)], mat('g', f, rough=0.45), coll=c)
    gr.location = off
    dome(off, sky(stops, k, cloud, sun=sun))
    if light:
        inner_sun(c, *light)
    return c

# --- a door -----------------------------------------------------------------
def door(loc, off, w=2.9, h=4.4, r=1.42, ring=0.44, yaw=0.0, beam=None, color='#1f5fe0', angle=112, depth=0.85, power=2.35, leaf=True):
    root = link(bpy.data.objects.new('door', None))
    root.location = loc
    root.rotation_euler[2] = yaw
    cz = h / 2 + 0.03
    hole = rounded(w, h, r, 16, power=power)
    rim = rounded(w + 2 * ring, h + 2 * ring, r + ring, 20, power=power)
    fr = extrude('ring', rim, depth, M_plaster, [hole], bev=0.035)
    fr.location = (0, depth / 2, cz)
    fr.parent = root
    # the portal: rays leave here and go on in another place
    m = bpy.data.materials.new('portal')
    m.use_nodes = True
    m.node_tree.nodes.clear()
    m.node_tree.nodes.new('ShaderNodeOutputMaterial')
    g = G(m.node_tree)
    geo = g.n('ShaderNodeNewGeometry')
    delta = Vector(off) - Vector((loc[0], loc[1], 0))
    pos = g.n('ShaderNodeVectorMath', dict(operation='ADD'), i0=geo.outputs['Position'], i1=delta).outputs[0]
    g.out(g.n('ShaderNodeBsdfRayPortal', Position=pos).outputs[0])
    po = extrude('portal', rounded(w + 0.02, h + 0.02, r, 16, power=power), 0, m)
    po.location = (0, depth * 0.55, cz)
    po.parent = root
    po.visible_shadow = False
    if leaf:
        st = extrude('ringstep', rounded(w + 1.5, 1.0, 0.28, 8), 0.12, M_plaster, bev=0.02, plane='XY')
        st.location, st.parent = (0, 0.05, 0.03), root
        for hz in (0.3, 0.7):
            q = tube('leafhinge', [(-w / 2 - 0.03, -0.07, h * hz - 0.16), (-w / 2 - 0.03, -0.07, h * hz + 0.16)], 0.045, M_brass)
            q.parent = root
    lf = None
    if leaf:
        hinge = link(bpy.data.objects.new('hinge', None))
        hinge.parent = root
        hinge.location = (-w / 2 + 0.02, -0.02, 0)
        lf = hinge
        slab = extrude('leaf', rounded(w - 0.05, h - 0.05, r, 16, power=power), 0.1, paint(color), bev=0.015)
        slab.parent = hinge
        slab.location = (w / 2 - 0.02, 0.0, cz)
        for sy in (-0.12, 0.12):
            kn = lathe('knob', [(0.001, 0.0), (0.05, 0.0), (0.04, 0.04), (0.085, 0.07), (0.1, 0.11), (0.08, 0.15), (0.001, 0.165)], M_brass, 32)
            kn.rotation_euler = (math.pi / 2 if sy < 0 else -math.pi / 2, 0, 0)
            kn.location = (w - 0.34, sy * 0.45, cz - 0.15)
            kn.parent = hinge
        hinge.rotation_euler[2] = -math.radians(angle)
    if beam:
        direction, k, col = beam
        d = Vector(direction).normalized()
        d.rotate(Euler((0, 0, yaw)))
        c = Vector((loc[0], loc[1], cz)) + Vector((0, depth * 0.3, 0))
        l = lamp('AREA', c - d * 9, c, k, col, w + 1.6, h + 1.2)
        l.data.spread = math.radians(1.6)
        l.visible_camera = False
        collar = extrude('collar', rounded(30, 30, 1, 2), 0, mat('black', color=(0, 0, 0, 1)), [rounded(w + 0.5, h + 0.5, r + 0.25, 16, power=power)])
        collar.location = (loc[0], loc[1], cz)
        collar.rotation_euler[2] = yaw
        collar.location += Vector((-math.sin(yaw), math.cos(yaw), 0)) * depth * 0.5
        for k_ in ('camera', 'diffuse', 'glossy', 'transmission', 'volume_scatter'):
            setattr(collar, 'visible_' + k_, False)
        blk = bpy.data.collections.new('collar')
        s.collection.children.link(blk)
        s.collection.objects.unlink(collar)
        blk.objects.link(collar)
        sh = mesh('shield', [(-15, depth * 0.5, 0.015), (15, depth * 0.5, 0.015), (15, 60, 0.015), (-15, 60, 0.015)], [(0, 1, 2, 3)], coll=blk)
        sh.location, sh.rotation_euler[2] = loc, yaw
        for k_ in ('camera', 'diffuse', 'glossy', 'transmission', 'volume_scatter'):
            setattr(sh, 'visible_' + k_, False)
        for o in root.children_recursive:
            if o.name.startswith(('ring', 'leaf', 'knob')):
                blk.objects.link(o)
        if ARR is False:
            for o in PROPS:
                blk.objects.link(o)
        l.light_linking.blocker_collection = blk
    return lf

PROPS = []
if not ARR:
    # a kitchen chair in the light, for scale
    wood = mat('chair', lambda g, b: g.link(g.mix(g.noise(g.n('ShaderNodeMapping', Vector=g.coord('Object'), Scale=(14, 14, 1.5)).outputs[0], 3, 6), srgb('#a5552a'), srgb('#5a2a12')), b.inputs['Base Color']), rough=0.5)
    cx, cy, cr = -0.75, -3.5, 0.75
    ch = link(bpy.data.objects.new('chair', None))
    parts = [box('seat', (0.44, 0.42, 0.035), (0, 0, 0.45), wood, bev=0.012)]
    for x in (-0.19, 0.19):
        parts.append(tube('leg', [(x * 1.08, -0.2, 0), (x, -0.17, 0.44)], 0.024, wood))
        parts.append(tube('leg', [(x * 1.08, 0.23, 0), (x, 0.18, 0.44), (x, 0.24, 0.92)], 0.024, wood))
        parts.append(tube('rung', [(x * 1.05, -0.185, 0.2), (x * 1.05, 0.21, 0.2)], 0.015, wood))
    for z in (0.6, 0.72, 0.85):
        parts.append(box('slat', (0.40, 0.016, 0.055), (0, 0.19 + (z - 0.44) * 0.125, z), wood, bev=0.006))
    for p in parts:
        p.parent = ch
    ch.location, ch.rotation_euler[2] = (cx, cy, 0), cr
    PROPS += parts

SUN = (-0.17, -1, -0.165) if ARR else (-0.30, -1, -0.165)
FIELD = (3000, 0, 0)
blades = field(FIELD)

def sway(f):
    for o, r0, x, y in blades:
        w = math.sin(f * 0.075 + x * 0.55 + y * 0.32) + 0.4 * math.sin(f * 0.17 + x * 1.7)
        o.rotation_euler = (r0.x + 0.035 * w, r0.y - 0.055 * w, r0.z)

if ARR:
    # the doorway widens to a window, its leaf lies flat and becomes the sidebar
    H, PW, SW = 3.4, 1146 / 900 * 3.4, 276 / 900 * 3.4
    door((0, 0, 0), FIELD, w=PW, h=H, r=0.10, ring=0.055, depth=0.5, leaf=False, power=2.0, beam=(SUN, 330, '#ffc46a'))
    def ui(name, x0, x1, w, x, y, y0=0):
        ob = mesh(name, [(-w / 2, -H / 2, 0), (w / 2, -H / 2, 0), (w / 2, H / 2, 0), (-w / 2, H / 2, 0)], [(0, 1, 2, 3)], uvs=[(x0 / 1440, y0 / 900), (x1 / 1440, y0 / 900), (x1 / 1440, 1 - y0 / 900), (x0 / 1440, 1 - y0 / 900)])
        ob.location, ob.rotation_euler = (x, y, H / 2 + 0.03), (math.pi / 2, 0, 0)
        return ob
    pg = ui('page', 285, 1431, PW, 0, 0.07, 9)
    pg.data.materials.append(mat('page', lambda g, b: (lambda t: (g.link(t.outputs[0], b.inputs['Base Color']), g.link(t.outputs[0], b.inputs['Emission Color']), g.link(t.outputs[1], b.inputs['Alpha']), None)[-1])(g.n('ShaderNodeTexImage', dict(image=image('ui-1-page.png')), Vector=g.coord('UV'))), rough=0.6, emit_k=0.95))
    sx = -PW / 2 - SW / 2 - 0.075
    slab = extrude('leaf', rounded(SW + 0.05, H + 0.10, 0.14, 12), 0.1, paint('#1f56d8'), bev=0.02)
    slab.location = (sx, 0.06, H / 2 + 0.03)
    sd = ui('side', 6, 286, SW - 0.02, sx, 0.003)
    def sideb(g, b):
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-1-side.png')), Vector=g.coord('UV'))
        g.link(t.outputs[0], b.inputs['Base Color'])
        g.link(t.outputs[0], b.inputs['Emission Color'])
        g.link(t.outputs[1], b.inputs['Alpha'])
        g.link(g.bump(t.outputs[1], 0.6, 0.01), b.inputs['Normal'])
    sd.data.materials.append(mat('side', sideb, rough=0.45, emit_k=0.7))
    lamp('AREA', (-5, -7, 5), (-2, 0, 1.6), 260, '#ffd9a8', 3)
    kn = lathe('knob', [(0.001, 0.0), (0.05, 0.0), (0.04, 0.04), (0.085, 0.07), (0.1, 0.11), (0.08, 0.15), (0.001, 0.165)], M_brass, 32)
    kn.scale = (0.8, 0.8, 0.8)
    kn.rotation_euler, kn.location = (math.pi / 2, 0, 0), (sx - SW / 2 + 0.17, 0.0, 0.42)
else:
    hinge = door((0, 0, 0), FIELD, beam=(SUN, 620, '#ffc46a'), color='#1b55d6')
    T = text('Which weather\nis yours?', 'Gloock.ttf', 0.42, mat('pigment', lambda g, b: g.link(g.mix(g.ramp(g.noise(g.coord('Object'), 9, 9, 0.75), [(0.60, (0, 0, 0)), (0.66, (1, 1, 1))]), srgb('#05103d'), srgb('#e6e0d3')), b.inputs['Base Color']), rough=1.0, spec=0.0), (-2.62, -8.3, 0.012), (0, 0, -0.29), 0.0, 0.0, 'CENTER', leading=0.95)
    T.scale = (1, 3.6, 1)

# the other Spaces
snow = (6000, 0, 0); red = (9000, 0, 0); sea = (12000, 0, 0); night = (15000, 0, 0)
simple(snow, [(0, '#dfe9ee'), (0.3, '#b9ccd6'), (1, '#8fa9b8')], 1.5, '#f4f8fb', bumpy=0.3)
simple(red, [(0, '#ffb35c'), (0.12, '#ff7a3c'), (0.4, '#d8402c'), (1, '#8c1f24')], 1.3, '#d8552c', bumpy=0.5)
simple(sea, [(0, '#cfe6cf'), (0.15, '#6fae9a'), (0.5, '#2a6f68'), (1, '#0f3f45')], 1.3, '#1c6a62', bumpy=2.0, cloud=0.8)
simple(night, [(0, '#1d5a43'), (0.2, '#0d3a33'), (1, '#04161a')], 1.0, '#0c2b22')
if not ARR:
    door((-7.4, 13, 0), red, yaw=0.10, beam=(SUN, 700, '#ff6a3a'), color='#f2b632')
    door((-15.5, 27, 0), snow, yaw=0.16, beam=(SUN, 700, '#dff0ff'), color='#d8452e')
    door((7.6, 25, 0), sea, yaw=-0.12, beam=(SUN, 600, '#8ff0c8'), color='#f4efe2', angle=100)
    door((-29, 50, 0), night, yaw=0.2, beam=(SUN, 420, '#58e08c'), color='#1c7a4c', angle=60)
    door((17.5, 62, 0), red, yaw=-0.16, beam=(SUN, 600, '#ffb05a'), color='#1b55d6')
    # and on to the horizon: a person can have as many as they want
    for i in range(13):
        y = 70 + 13 * i + (i % 3) * 5
        door((-34 - 5.2 * i + 9 * math.sin(i * 1.7), y, 0), (red, snow, sea, night)[(i * 3 + 1) % 4], yaw=0.24, leaf=False)
    for i in range(7):
        y = 96 + 19 * i
        door((25 + 4.6 * i + 6 * math.sin(i * 2.1), y, 0), (snow, sea, red, FIELD)[i % 4], yaw=-0.2, leaf=False)
    # snow leaves its door
    R = random.Random(2)
    fl = bpy.data.meshes.new('flake'); src = lathe('fl', [(0.001, -1), (0.8, -0.6), (1, 0), (0.8, 0.6), (0.001, 1)], mat('flake', color=(0.95, 0.97, 1, 1), emit=srgb('#dff0ff'), emit_k=0.6), 6)
    src.scale = (0.001,) * 3
    for _ in range(700):
        o = bpy.data.objects.new('flake', src.data)
        t = R.random() ** 1.3
        o.location = (-15.8 + R.gauss(0, 0.8 + 1.2 * t) - 6 * t, 26 - 12 * t, max(0.02, 0.3 + (2.6 + R.gauss(0, 1.2)) * (1 - t) ** 1.5))
        o.scale = [R.uniform(0.014, 0.04)] * 3
        outer.objects.link(o)

solid = bpy.data.collections.new('solid')
s.collection.children.link(solid)
for o in list(s.objects):
    if o.name.startswith(('ringstep', 'ring', 'leaf', 'knob', 'seat', 'leg', 'slat')) and o.type in ('MESH', 'CURVE'):
        solid.objects.link(o)
moon.light_linking.blocker_collection = solid

if ARR:
    camera((0.25, -8.2, 1.28), (-0.52, 0, 1.52), 40, focus=(0, 0, 1.7), fstop=8)
else:
    camera((-3.7, -14.6, 1.5), (-1.75, 0, 1.98), 29)

def update(f):
    t = f / 180
    hinge.rotation_euler[2] = -math.radians(3 + 111 * smooth((t - 0.01) / 0.58) - 4 * math.exp(-((t - 0.66) / 0.05) ** 2))
    k = smooth(t)
    camera((-4.1 + 0.4 * k, -17.0 + 2.4 * k, 1.5), (-1.85 + 0.1 * k, 0, 1.98), 29)
    sway(f)
render(a, update)
