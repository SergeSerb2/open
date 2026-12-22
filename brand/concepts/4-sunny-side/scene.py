"""World 4, Sunny Side: crack an egg. The yolk is the sun and the white sets into the browser window."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
from ob import *
import numpy as np

a = args()
ARR = a.shot == 'arrival'
s = reset(a, exposure=0.0, bounces=12, view='Khronos PBR Neutral')
s.cycles.transmission_bounces = 12
R = random.Random(6)
# unit: 1 = 10 cm

def tilec(g, b):
    """Glazed wall tiles."""
    p = g.coord('Object')
    x = g.n('ShaderNodeSeparateXYZ', Vector=p)
    S = 1.25
    fx, fz = g.math('FRACT', g.math('DIVIDE', x.outputs[0], S)), g.math('FRACT', g.math('DIVIDE', x.outputs[2], S))
    e = g.math('MINIMUM', g.math('MINIMUM', fx, g.math('SUBTRACT', 1.0, fx)), g.math('MINIMUM', fz, g.math('SUBTRACT', 1.0, fz)))
    gro = g.math('LESS_THAN', e, 0.014)
    cell = g.n('ShaderNodeTexWhiteNoise', dict(noise_dimensions='2D'), Vector=g.n('ShaderNodeCombineXYZ', X=g.math('FLOOR', g.math('DIVIDE', x.outputs[0], S)), Y=g.math('FLOOR', g.math('DIVIDE', x.outputs[2], S))).outputs[0]).outputs[0]
    c = g.mix(cell, srgb('#8fd0c8'), srgb('#a9ddd4'))
    g.link(g.mix(gro, c, srgb('#f7f5ea')), b.inputs['Base Color'])
    g.link(g.math('ADD', 0.10, g.math('MULTIPLY', gro, 0.7)), b.inputs['Roughness'])
    h = g.math('ADD', g.n('ShaderNodeMapRange', Value=e, From_Min=0.0, From_Max=0.06).outputs[0], g.math('MULTIPLY', g.noise(p, 1.1, 2), 0.7))
    g.link(g.bump(h, 0.35, 0.05), b.inputs['Normal'])

EGG = lambda th, k=1.0: (math.sin(th) * 0.222 * (1 + 0.115 * math.cos(th)) * k, -math.cos(th) * 0.295 * k)
def shellmat(hexa, speck='#7a3a1c', inner=False):
    def f(g, b):
        p = g.coord('Object')
        n = g.noise(p, 9, 6, 0.6)
        sp = g.math('GREATER_THAN', g.noise(p, 38, 3, 0.7), 0.69)
        g.link(g.mix(g.math('MULTIPLY', sp, 0.55), g.mix(n, srgb(hexa), srgb(hexa, 0.86)), srgb(speck)), b.inputs['Base Color'])
        g.link(g.bump(g.noise(p, 130, 3), 0.14, 0.004), b.inputs['Normal'])
    return mat('shell', f if not inner else None, rough=0.42 if not inner else 0.55, sss=0.12, sss_radius=(1, .85, .7), sss_scale=0.02, **(dict(color=srgb('#fffaf0')) if inner else {}))

def shell(hexa, half, seed, k=1.0, zoom=1.0):
    """Half a shell with a jagged break. half=+1 is the upper part."""
    P = random.Random(seed)
    N, K = 150, 46
    jag = [0.0]
    for i in range(1, N):
        jag.append(jag[-1] * 0.55 + P.gauss(0, 0.055))
    for q in range(9):
        c, w, h_ = P.randrange(N), P.randint(2, 6), P.uniform(-0.17, 0.17)
        for d in range(-w, w + 1):
            jag[(c + d) % N] += h_ * (1 - abs(d) / (w + 1))
    jag = [jag[i] * min(1, (N - i) / 10) for i in range(N)]
    vo, f = [], []
    for ly, sc in ((0, 1.0), (1, 0.972)):
        for i in range(N):
            an = 2 * math.pi * i / N
            th0 = 1.72 + jag[i] * (1 if half > 0 else 1)
            for j in range(K):
                t = j / (K - 1)
                th = math.pi - (math.pi - th0) * t if half > 0 else th0 * t
                r, z = EGG(max(th, 1e-4) if th < 1 else min(th, math.pi - 1e-4), sc)
                vo.append((r * math.cos(an) * zoom, r * math.sin(an) * zoom, z * zoom))
    def id_(ly, i, j):
        return ly * N * K + (i % N) * K + j
    for i in range(N):
        for j in range(K - 1):
            f.append((id_(0, i, j), id_(0, i + 1, j), id_(0, i + 1, j + 1), id_(0, i, j + 1)))
            f.append((id_(1, i, j), id_(1, i, j + 1), id_(1, i + 1, j + 1), id_(1, i + 1, j)))
        f.append((id_(0, i, K - 1), id_(0, i + 1, K - 1), id_(1, i + 1, K - 1), id_(1, i, K - 1)))
    ob = mesh('shell', vo, f, None, True)
    ob.data.materials.append(shellmat(hexa))
    ob.data.materials.append(shellmat(hexa, inner=True))
    mi = []
    for i in range(N):
        mi += [0, 1] * (K - 1) + [1]
    ob.data.polygons.foreach_set('material_index', mi)
    return ob

M_yolk = mat('yolk', lambda g, b: g.link(g.mix(g.noise(g.coord('Object'), 5, 3), srgb('#ffc01c'), srgb('#ffa300')), b.inputs['Base Color']), rough=0.06, coat=1.0, coat_rough=0.02, sss=0.5, sss_radius=(1.0, 0.62, 0.14), sss_scale=0.09, spec=0.6, emit=srgb('#ff8c00'), emit_k=0.16)
def rawwhite(tint='#fff6cf'):
    m = mat('raw', color=srgb('#fffdf2'), rough=0.02, trans=1.0, ior=1.34)
    g = G(m.node_tree)
    b = m.node_tree.nodes['Principled BSDF']
    lp = g.n('ShaderNodeLightPath')
    thru = g.math('MAXIMUM', lp.outputs['Is Shadow Ray'], lp.outputs['Is Diffuse Ray'])
    milk = g.n('ShaderNodeMixShader', Fac=0.05, i1=b.outputs[0], i2=g.n('ShaderNodeBsdfTranslucent', Color=srgb('#fffdf2')).outputs[0]).outputs[0]
    g.out(g.n('ShaderNodeMixShader', Fac=thru, i1=milk, i2=g.n('ShaderNodeBsdfTransparent', Color=srgb('#fff4d4')).outputs[0]).outputs[0])
    return m
M_raw = rawwhite()

def blob(points, m, thr=0.6, res=0.011, name='blob'):
    """Metaballs to a smooth mesh. points = [(x, y, z, r)]"""
    mb = bpy.data.metaballs.new(name)
    mb.resolution = mb.render_resolution = res
    mb.threshold = thr
    for x, y, z, r in points:
        e = mb.elements.new()
        e.co, e.radius, e.stiffness = (x, y, z), r, 2.0
    ob = link(bpy.data.objects.new(name, mb))
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    bpy.data.objects.remove(ob)
    o = link(bpy.data.objects.new(name, me), m, True)
    sm = o.modifiers.new('s', 'CORRECTIVE_SMOOTH')
    sm.iterations, sm.use_only_smooth, sm.smooth_type = 8, True, 'SIMPLE'
    return o

def pan(w, h, m, loc, wall=0.34, handle=True, r=0.38):
    """A square pan with the proportions of a window."""
    root = link(bpy.data.objects.new('pan', None))
    n = 14
    levels = [(0.0, 0.0, 0.06), (0.0, 0.0, 0.0), (0.06, 0.06, 0.0), (0.16, 0.16, wall), (0.20, 0.20, wall + 0.015), (0.18, 0.18, wall + 0.02), (0.13, 0.13, wall), (0.05, 0.05, 0.055), (-0.02, -0.02, 0.045)]
    rings = [(0.02, 0.045)]
    V, F = [], []
    seq = [(-0.05, 0.0), (0.05, 0.0), (0.17, wall), (0.20, wall + 0.02), (0.17, wall + 0.035), (0.13, wall + 0.02), (0.03, 0.07), (-0.05, 0.05)]
    for off, z in seq:
        ring = rounded(w + 2 * off, h + 2 * off, r + off, n)
        V += [(x, y, z) for x, y in ring]
    M_ = len(ring)
    for q in range(len(seq) - 1):
        for i in range(M_):
            F.append((q * M_ + i, q * M_ + (i + 1) % M_, (q + 1) * M_ + (i + 1) % M_, (q + 1) * M_ + i))
    F.append(tuple(range((len(seq) - 1) * M_, len(seq) * M_)))
    F.append(tuple(reversed(range(M_))))
    ob = mesh('panbody', V, F, m, True)
    ob.parent = root
    ed = ob.modifiers.new('es', 'EDGE_SPLIT')
    ed.split_angle = 0.9
    root.location = loc
    return root

TERR = mat('terrazzo', lambda g, b: g.link(g.mix(g.math('GREATER_THAN', g.n('ShaderNodeTexVoronoi', Vector=g.coord('Object'), Scale=3.2).outputs[0], 0.34), g.ramp(g.n('ShaderNodeSeparateColor', Color=g.n('ShaderNodeTexVoronoi', Vector=g.coord('Object'), Scale=3.2).outputs[1]).outputs[0], [(0, srgb('#f7f0e4')), (0.3, srgb('#e8503a')), (0.45, srgb('#f7f0e4')), (0.7, srgb('#b9d3d8')), (0.85, srgb('#ffc531'))], 'CONSTANT'), srgb('#f5a197')), b.inputs['Base Color']), rough=0.22, coat=0.4)
SUN = lamp('SUN', (0, 0, 10), (-2.6, 2.4, 6.3) if not ARR else (2.4, -1.5, 7.2), 4.6, '#fff0d8', 0.006)
flat_world('#eef1ee', 0.55)
lamp('AREA', (-7, -6, 9), (0, 0, 0), 520, '#fff6e8', 5, 5)

if not ARR:
    # --- the crack, one two-hundredth of a second -----------------------------
    mesh('wall', [(-30, 3.2, -8), (30, 3.2, -8), (30, 3.2, 20), (-30, 3.2, 20)], [(0, 1, 2, 3)], mat('tile', tilec, coat=0.5))
    Z = 2.55
    top = shell('#f8f0e2', 1, 3)
    bot = shell('#f8f0e2', -1, 3)
    def halves(k, t=0.0):
        """k=0 is a whole egg, k=1 is open. t adds slow drift."""
        def mix(p, q):
            return [p[i] + (q[i] - p[i]) * k for i in range(3)]
        for o in (bot, top):
            o.scale = (4.4,) * 3
        c = (0.0, 0.03, Z + 0.55)
        bot.location = mix(c, (-0.98 - 0.10 * t, 0.05, Z + 0.55 + 0.05 * t))
        top.location = mix(c, (1.04 + 0.10 * t, 0.02, Z + 0.65 + 0.05 * t))
        bot.rotation_euler = mix((0.05, math.radians(90), 0.0), (0.10, math.radians(67 + 5 * t), 0.0))
        top.rotation_euler = mix((0.05, math.radians(90), 0.0), (0.06, math.radians(69 + 5 * t), 0.18))
    halves(1.0)
    yolk = blob([(0, 0, 0, 0.86), (0, 0, 0.16, 0.66)], M_yolk, res=0.03, name='yolk')
    yolk.location = (0.03, -0.05, Z - 0.62)
    P = random.Random(12)
    pts = [(0.03, -0.05, Z - 0.66, 1.26), (0.03, -0.05, Z - 0.30, 0.98)]
    def strand(p0, p1, r0, r1, n=16, sag=0.0, wob=0.02):
        for i in range(n):
            t = i / (n - 1)
            q = Vector(p0).lerp(Vector(p1), t)
            pinch = 1 - 0.42 * math.sin(math.pi * t)
            pts.append((q.x + P.gauss(0, wob), q.y + P.gauss(0, wob), q.z - sag * math.sin(math.pi * t), (r0 + (r1 - r0) * t) * pinch))
    for dy in (-0.42, -0.2, 0.05, 0.3):
        strand((-1.0, dy * 0.9, Z + 0.42 - abs(dy) * 0.5), (-0.36, dy * 0.8, Z - 0.34), 0.24, 0.34, 22, sag=0.10, wob=0.008)
        strand((1.08, dy * 0.9, Z + 0.46 - abs(dy) * 0.5), (0.42, dy * 0.8, Z - 0.32), 0.24, 0.34, 22, sag=0.12, wob=0.008)
    pts += [(-0.30, -0.1, Z - 0.95, 0.62), (0.30, 0.0, Z - 1.02, 0.55), (0.0, -0.1, Z - 1.15, 0.6)]
    strand((0.03, -0.05, Z - 1.2), (0.10, -0.03, Z - 2.0), 0.46, 0.17, 18, wob=0.012)
    strand((0.10, -0.03, Z - 2.0), (0.08, -0.03, Z - 2.36), 0.17, 0.12, 8, wob=0.004)
    for x, y, z, r_ in ((0.08, -0.03, -2.56, 0.26), (0.05, -0.02, -2.86, 0.17), (-0.62, 0.05, -0.62, 0.15), (0.74, -0.05, -0.75, 0.13), (-0.86, -0.1, -1.1, 0.09), (0.52, 0.0, -1.38, 0.09), (-0.4, 0, -1.55, 0.11)):
        pts.append((x, y, Z + z, r_))
    white = blob(pts, M_raw, res=0.02, name='white')
    # shell crumbs in the air
    CRUMBS = []
    for i in range(26):
        an, d = P.uniform(0, 6.28), P.uniform(0.35, 1.5)
        c = extrude('crumb', [(P.uniform(.02, .06) * math.cos(q * 1.1), P.uniform(.02, .06) * math.sin(q * 1.1)) for q in range(6)], 0.008, bot.data.materials[P.random() < .4])
        c.location = (d * math.cos(an), P.uniform(-0.5, 0.4), Z + 0.35 + 0.55 * d * math.sin(an))
        c.rotation_euler = [P.uniform(0, 6) for _ in range(3)]
        CRUMBS.append((c, c.location.copy(), c.rotation_euler.copy()))
    # a carton of Spaces on the counter, and the square pan
    ENAM = mat('enamel', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 3, 3), 0.06, 0.02), b.inputs['Normal']), color=srgb('#1f5fc4'), rough=0.14, coat=0.8)
    ENIN = mat('enamel in', color=srgb('#12233f'), rough=0.2, coat=0.6)
    pn = pan(4.2, 2.6, ENAM, (0.1, -0.1, -1.55))
    mesh('counter', [(-30, -12, -1.6), (30, -12, -1.6), (30, 3.2, -1.6), (-30, 3.2, -1.6)], [(0, 1, 2, 3)], TERR)
    pulp = mat('pulp', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 30, 6, 0.7), 0.5, 0.02), b.inputs['Normal']), color=srgb('#8fa9b5'), rough=0.95)
    for i, h in enumerate(('#ffd23f', '#f6f0e2', '#5fa8d3', '#e8503a')):
        x = -4.6 - 0.02 * i if i < 1 else (3.5 + (i - 1) * 0.72)
        if i == 0:
            x = 2.78
        e = lathe('egg', [EGG(math.pi * j / 40) if 0 < j < 40 else (1e-4, -0.295 if j == 0 else 0.295) for j in range(41)], shellmat(h), 64)
        e.scale = (1.28,) * 3
        e.location = (x, 1.7, -0.86)
        cup = lathe('cup', [(0.18, -0.36), (0.34, 0.0), (0.37, 0.02), (0.355, 0.03), (0.32, 0.0), (0.17, -0.33), (0.001, -0.33)], pulp, 40)
        cup.location = (x, 1.7, -1.22)
    box('tray', (3.1, 0.86, 0.12), (3.86, 1.7, -1.24), pulp, bev=0.05)
    camera((0.0, -13.6, 1.75), (0.10, 0, 1.52), 50, focus=(0, -0.3, 1.9), fstop=0.5)
    import numpy as np
    base_co = np.zeros(len(white.data.vertices) * 3)
    white.data.vertices.foreach_get('co', base_co)
    base_co = base_co.reshape(-1, 3)

    def update(f):
        """120 frames per real twentieth of a second: the halves part, the yolk drops and wobbles."""
        t = f / 180
        q = max(0.0, (t - 0.10) / 0.90)                    # the crack comes at 0.6 s
        k = 1 - math.exp(-q * 6.5)
        k = k / (1 - math.exp(-6.5))
        halves(k, 1.6 * (q - 0.6))
        c = Vector((0, 0.03, Z + 0.55))
        w = 0.085 * math.exp(-3.0 * q) * math.sin(q * 34) if q else 0.0
        sink = 1.75 * max(0.0, (q - 0.16) / 0.84) ** 2.1      # the yolk leaves, the white stretches after it
        fall = Vector((0.03, -0.05, Z - 0.62 - sink))
        w_ = np.clip((Z + 0.32 - base_co[:, 2]) / 0.62, 0, 1)
        w_ = w_ * w_ * (3 - 2 * w_)
        co = base_co.copy()
        co[:, 2] -= sink * w_
        thin = 1 - 0.55 * min(1, sink) * 4 * w_ * (1 - w_)
        cx = np.where(base_co[:, 0] > 0, 0.72, -0.62)
        co[:, 0] = cx * (1 - thin) * (4 * w_ * (1 - w_) > 0.02) + co[:, 0] * np.where(4 * w_ * (1 - w_) > 0.02, thin, 1)
        white.data.vertices.foreach_set('co', co.ravel())
        white.data.update()
        yolk.location = c.lerp(fall, k)
        yolk.scale = (1 + w, 1 + w, 1 - 1.6 * w)
        g_ = 0.40 + 0.60 * k
        sc = Vector((g_ + 0.4 * w, g_ + 0.4 * w, g_ * (0.55 + 0.45 * k)))
        white.scale = sc
        base = Vector((0.03, -0.05, Z - 0.62))
        at0 = c.lerp(Vector((0.03, -0.05, Z - 0.62)), k)
        white.location = at0 - Vector((base.x * sc.x, base.y * sc.y, base.z * sc.z))
        for o, l0, r0 in CRUMBS:
            o.location = c.lerp(l0, min(1.35, 1.25 * k + 0.1 * q)) - Vector((0, 0, 0.55 * q * q))
            o.scale = (1.0 if q > 0.004 else 0.0,) * 3
            o.rotation_euler = [r0[i] + 2.2 * k * (i - 1) for i in range(3)]
        camera((-1.2 + 1.4 * smooth(t), -14.4 + 0.8 * smooth(t), 1.75), (0.08, 0, 1.36), 47, focus=(0, -0.3, 1.9), fstop=0.5)
else:
    # --- the pan, the white and the page. 1 unit = 100 UI pixels ----------------
    PX = lambda u, v, z=0.0: Vector((u / 100 - 7.2, 4.5 - v / 100, z))
    counter = TERR
    mesh('counter', [(-40, -30, -0.30), (40, -30, -0.30), (40, 30, -0.30), (-40, 30, -0.30)], [(0, 1, 2, 3)], counter)
    def enamel(g, b):
        p = g.coord('Object')
        uv = g.n('ShaderNodeMapping', Vector=p, Location=(0.5, 0.5, 0), Scale=(1 / 14.4, 1 / 9.0, 1)).outputs[0]
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-4-side.png'), extension='CLIP'), Vector=uv)
        z = g.n('ShaderNodeSeparateXYZ', Vector=p).outputs[2]
        flat = g.math('MULTIPLY', t.outputs[1], g.math('LESS_THAN', z, 0.1))
        sp = g.math('GREATER_THAN', g.noise(p, 5.5, 3, 0.6), 0.735)
        base = g.mix(g.math('MULTIPLY', sp, 0.0), srgb('#1f5fc4'), srgb('#0d2c66'))
        g.link(g.mix(flat, base, t.outputs[0]), b.inputs['Base Color'])
        g.link(g.bump(g.math('ADD', g.math('MULTIPLY', g.noise(p, 1.6, 3), 0.4), g.math('MULTIPLY', flat, 0.25)), 0.12, 0.03), b.inputs['Normal'])
    pn = pan(14.4, 9.0, mat('enamel', enamel, rough=0.13, coat=0.7), (0, 0, -0.05), wall=0.62, r=0.22)
    tube('rim', [(x, y, 0.59) for x, y in rounded(14.4 + 0.36, 9.0 + 0.36, 0.4, 14)], 0.035, mat('steel rim', color=(0.8, 0.8, 0.8, 1), metal=1, rough=0.2), True)
    tube('tang', [(7.40, 0.4, 0.46), (8.2, 0.4, 0.66)], 0.17, mat('tang', color=(0.8, 0.8, 0.8, 1), metal=1, rough=0.25))
    hd = tube('handle', [(7.60, 0.4, 0.50), (8.7, 0.4, 0.80), (14, 0.4, 1.1)], 0.42, mat('handle', color=srgb('#ffc531'), rough=0.3, coat=0.5), kind='NURBS')
    hd.scale = (1, 1, 0.7)

    # cooked white: a height field with a soft lip. The far corner has not set yet.
    X0, X1, Y0, Y1 = 2.85 - 7.2, 14.31 - 7.2, 0.09 - 4.5, 8.91 - 4.5
    NX, NY = 760, 590
    gx = np.linspace(X0 - 0.12, X1 + 0.12, NX)
    gy = np.linspace(Y0 - 0.12, Y1 + 0.12, NY)
    GX, GY = np.meshgrid(gx, gy, indexing='ij')
    def sdf(x, y, x0, x1, y0, y1, r):
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
        qx, qy = np.abs(x - cx) - (x1 - x0) / 2 + r, np.abs(y - cy) - (y1 - y0) / 2 + r
        return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - r
    d = sdf(GX, GY, X0, X1, Y0, Y1, 0.13)
    # runny corner: how far a point is from the bottom right
    c = np.clip(1 - np.hypot((X1 - GX) / 5.4, (GY - Y0) / 5.0), 0, 1)
    rs = np.random.RandomState(5)
    lob = sum(k * np.sin(fx * GX + fy * GY + p) for fx, fy, p, k in [(rs.uniform(-2.4, 2.4), rs.uniform(-2.4, 2.4), rs.uniform(0, 6), rs.uniform(.3, 1)) for _ in range(9)]) / 3
    d = d + c ** 0.8 * (0.62 + 0.42 * lob)
    lip = 0.17 * np.sqrt(np.clip(1 - np.clip(1 + d / 0.24, 0, 1) ** 2, 0, 1))
    bub = sum(k * np.sin(fx * GX + fy * GY + p) for fx, fy, p, k in [(rs.uniform(-9, 9), rs.uniform(-9, 9), rs.uniform(0, 6), rs.uniform(.3, 1)) for _ in range(20)]) / 8
    wet = np.clip(c * 2.0 - 0.25, 0, 1)
    ZH = lip * (1 + 0.10 * bub * (0.25 + 1.3 * wet))
    YK = Vector((4.35, -2.35, 0))
    ring_ = np.exp(-((np.hypot(GX - YK.x, GY - YK.y) - 1.5) / 0.55) ** 2)
    ZH = np.where(d < 0, ZH + 0.10 * ring_, -0.03)
    for _ in range(70):                                                  # bubbles at the wet edge
        q = rs.randint(0, NX * NY)
        for _t in range(900):
            q = rs.randint(0, NX * NY)
            if -0.55 < d.ravel()[q] < -0.06 and wet.ravel()[q] > 0.35:
                break
        else:
            continue
        bx, by, br = GX.ravel()[q], GY.ravel()[q], rs.uniform(0.05, 0.17)
        rr_ = np.hypot(GX - bx, GY - by) / br
        ZH = ZH + np.where((rr_ < 1) & (d < 0), 0.6 * br * np.sqrt(np.clip(1 - rr_ ** 2, 0, 1)), 0)
    idx = np.arange(NX * NY).reshape(NX, NY)
    fc = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    keep = (d.ravel()[fc] < 0.03).any(1)
    me = bpy.data.meshes.new('white')
    me.from_pydata(np.stack([GX, GY, ZH + 0.012], -1).reshape(-1, 3).tolist(), [], fc[keep].tolist())
    at = me.attributes.new('wet', 'FLOAT', 'POINT')
    at.data.foreach_set('value', np.clip(wet * 1.0 + np.clip(d / 0.5 + 1, 0, 1) * c * 0.8, 0, 1).ravel())
    ed = me.attributes.new('edge', 'FLOAT', 'POINT')
    ed.data.foreach_set('value', np.clip(1 + d / 0.30, 0, 1).ravel())
    def cooked(g, b):
        p = g.coord('Object')
        uv = g.n('ShaderNodeMapping', Vector=p, Location=(0.5, 0.5, 0), Scale=(1 / 14.4, 1 / 9.0, 1)).outputs[0]
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-4-page.png'), extension='EXTEND'), Vector=uv)
        w = g.n('ShaderNodeAttribute', dict(attribute_name='wet')).outputs['Fac']
        e = g.n('ShaderNodeAttribute', dict(attribute_name='edge')).outputs['Fac']
        ink = g.ramp(g.math('ADD', w, g.math('MULTIPLY', g.math('SUBTRACT', g.noise(p, 3.0, 6, 0.65), 0.5), 0.5)), [(0.30, (1, 1, 1)), (0.55, (0, 0, 0))])
        col = g.mix(g.math('MULTIPLY', ink, t.outputs[1]), srgb('#fffdf3'), t.outputs[0])
        crisp = g.math('MULTIPLY', g.math('POWER', e, 3.0), g.ramp(g.noise(p, 3.4, 6, 0.7), [(0.48, (0, 0, 0)), (0.66, (1, 1, 1))]))
        col = g.mix(g.math('MULTIPLY', crisp, g.math('ADD', 0.10, g.math('MULTIPLY', w, 0.9))), col, srgb('#b8651c'))
        g.link(col, b.inputs['Base Color'])
        g.link(g.math('SUBTRACT', 0.34, g.math('MULTIPLY', w, 0.28)), b.inputs['Roughness'])
        g.link(g.bump(g.math('ADD', g.noise(p, 3.5, 5, 0.55), g.math('MULTIPLY', g.noise(p, 22, 3), 0.12)), 0.16, 0.05), b.inputs['Normal'])
        clear = g.n('ShaderNodeBsdfPrincipled', **{'Base_Color': srgb('#fffbea'), 'Roughness': 0.04, 'Transmission_Weight': 1.0, 'IOR': 1.34})
        g.link(g.bump(g.noise(p, 2.4, 4, 0.5), 0.2, 0.05), clear.inputs['Normal'])
        lp = g.n('ShaderNodeLightPath')
        thru = g.math('MAXIMUM', lp.outputs['Is Shadow Ray'], lp.outputs['Is Diffuse Ray'])
        clear = g.n('ShaderNodeMixShader', Fac=thru, i1=clear.outputs[0], i2=g.n('ShaderNodeBsdfTransparent', Color=srgb('#fff4d8')).outputs[0])
        k = g.ramp(g.math('ADD', w, g.math('MULTIPLY', g.math('SUBTRACT', g.noise(p, 1.6, 7, 0.62), 0.5), 0.9)), [(0.66, (0, 0, 0)), (0.95, (0.96, 0.96, 0.96))], 'EASE')
        return g.n('ShaderNodeMixShader', Fac=k, i1=b.outputs[0], i2=clear.outputs[0]).outputs[0]
    W = link(bpy.data.objects.new('white', me), mat('cooked', cooked, sss=0.35, sss_radius=(1, 0.9, 0.7), sss_scale=0.12, coat=0.25, coat_rough=0.15), True)
    # the yolk, the sun of the page
    yk = [(1.22 * math.sin(math.pi / 2 * j / 40) ** 0.82, 0.80 * math.cos(math.pi / 2 * j / 40) ** 0.80) for j in range(41)]
    y_ = lathe('yolk', [(max(r_, 1e-3), z_) for r_, z_ in yk] + [(1.12, -0.05)], M_yolk, 128)
    y_.location = (YK.x, YK.y, 0.13)
    M_yolk.node_tree.nodes['Principled BSDF'].inputs['Subsurface Scale'].default_value = 0.4

    # tabs: toast soldiers with the title burnt in. The open tab is a slice of butter.
    def toast(g, b):
        p = g.coord('Object')
        w = g.n('ShaderNodeNewGeometry').outputs['Position']
        uv = g.n('ShaderNodeMapping', Vector=w, Location=(0.5, 0.5, 0), Scale=(1 / 14.4, 1 / 9.0, 1)).outputs[0]
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-4-side.png'), extension='CLIP'), Vector=uv)
        n = g.noise(w, 4.2, 8, 0.7)
        hole = g.n('ShaderNodeMapRange', Value=g.n('ShaderNodeTexVoronoi', Vector=w, Scale=15.0).outputs[0], From_Min=0.08, From_Max=0.30).outputs[0]
        crumb = g.mix(n, srgb('#fbdc97'), srgb('#d8963f'))
        z = g.n('ShaderNodeSeparateXYZ', Vector=g.n('ShaderNodeNewGeometry').outputs['Normal']).outputs[2]
        crust = g.math('LESS_THAN', z, 0.75)
        col = g.mix(crust, crumb, srgb('#6e330c'))
        g.link(g.mix(g.math('MULTIPLY', t.outputs[1], 1.7, True), col, srgb('#1c0802')), b.inputs['Base Color'])
        g.link(g.bump(g.math('SUBTRACT', g.math('ADD', g.math('MULTIPLY', hole, 0.5), g.math('MULTIPLY', n, 0.8)), g.math('MULTIPLY', t.outputs[1], 0.35)), 0.9, 0.08), b.inputs['Normal'])
    M_toast = mat('toast', toast, rough=0.75, sss=0.1, sss_scale=0.05)
    def row(y, x0, x1, m, h_=0.17, bev=0.055):
        c_ = PX((x0 + x1) / 2, y + 21, 0.0 + h_ / 2)
        return box('row', ((x1 - x0) / 100, 0.35, h_), c_, m, (0, 0, R.uniform(-0.006, 0.006)), bev=bev, seg=4)
    for y, x0, x1 in ((253, 18, 273), (293, 18, 273), (333, 37, 273), (373, 37, 273), (515.5, 18, 273), (555.5, 18, 273)):
        row(y, x0, x1 - R.uniform(0, 6), M_toast)
    def butter(g, b):
        w = g.n('ShaderNodeNewGeometry').outputs['Position']
        uv = g.n('ShaderNodeMapping', Vector=w, Location=(0.5, 0.5, 0), Scale=(1 / 14.4, 1 / 9.0, 1)).outputs[0]
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-4-side.png'), extension='CLIP'), Vector=uv)
        lum = g.ramp(g.n('ShaderNodeRGBToBW', Color=t.outputs[0]).outputs[0], [(0.30, (0.05, 0.02, 0.01)), (0.58, (1, 1, 1))])
        g.link(g.mix(1.0, t.outputs[0], lum, 'MULTIPLY'), b.inputs['Base Color'])
        g.link(g.bump(g.noise(w, 5, 4), 0.15, 0.04), b.inputs['Normal'])
    row(475.5, 17, 274, mat('butter', butter, rough=0.4, sss=0.12, sss_scale=0.08, spec=0.3), 0.21, 0.05)
    # salt, crumbs, shell halves, a fork and a napkin around the pan
    salt = mat('salt', color=(1, 1, 1, 1), rough=0.15, trans=0.5, ior=1.5)
    for _ in range(190):
        q = (R.gauss(2.4, 0.9), R.gauss(-1.7, 0.7), 0.24) if R.random() < 0.18 else ((R.gauss(-6, 3.5), R.gauss(-5.6, 0.7), -0.27))
        if abs(q[0]) < 7.6 and abs(q[1]) < 4.9 and q[2] < 0 or q[2] > 0 and not (-4 < q[0] < 6.9 and -4.3 < q[1] < 4.3):
            continue
        k = R.uniform(0.025, 0.07)
        box('salt', (k, k * R.uniform(.6, 1), k * 0.6), q, salt, [R.uniform(0, 6) for _ in range(3)])
    for loc, rot, hexa, sd in (((-8.7, 3.4, 0.55), (2.7, 0.35, 0.4), '#f8f0e2', 3), ((-9.0, 0.7, 0.5), (0.3, 0.5, 2.0), '#f8f0e2', 4)):
        q = shell(hexa, -1, sd)
        q.scale, q.location, q.rotation_euler = (4.6,) * 3, loc, rot
    ST = mat('silver', color=(0.85, 0.85, 0.83, 1), metal=1, rough=0.12)
    camera((0.25, -5.2, 16.4), (0.22, -0.42, 0), 33.5)
    lamp('AREA', (6, 7, 9), (4, -2, 0), 300, '#ffffff', 1.6, 4)
if a.shot == 'signature':
    update(96)
render(a, update if not ARR else None)
