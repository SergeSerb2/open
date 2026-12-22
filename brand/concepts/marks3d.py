"""The five marks as objects. blender -b -P marks3d.py -- --shot 1..5 --res 1024x1024 --spp 128 --out x.png"""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lib'))
from ob import *
import numpy as np

a = args()
W = int(a.shot)
s = reset(a, view='Khronos PBR Neutral', bounces=8)


def floor(color, rough=0.6, y=30, z=0.0):
    """A studio sweep: floor and back wall without an edge."""
    pts = [(-9, z), (4, z)] + [(4 + 4 * math.sin(t), z + 4 - 4 * math.cos(t)) for t in np.linspace(0.1, math.pi / 2, 16)] + [(8, z + 40)]
    v = [(x, yy, zz) for yy, zz in pts for x in (-60, 60)]
    f = [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(len(pts) - 1)]
    return mesh('sweep', v, f, mat('sweep', color=srgb(color), rough=rough), True)


if W == 1:
    floor('#1c4a86', 0.42)
    cream = mat('plaster', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 14, 6, 0.6), 0.15, 0.02), b.inputs['Normal']), color=srgb('#fbeed2'), rough=0.6)
    ring = extrude('ring', rounded(2.9, 3.6, 1.42, 24), 0.62, cream, (rounded(1.92, 2.62, 0.94, 24)[::-1],), bev=0.07)
    ring.location = (0, 0, 1.8)

    def day(g, b):
        z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs
        sky = g.ramp(g.math('DIVIDE', z[2], 3.0), [(0.30, srgb('#ffe2a6')), (0.55, srgb('#a9dcf6')), (1.0, srgb('#4aa3ea'))])
        wheat = g.mix(g.noise(g.n('ShaderNodeMapping', Vector=g.coord('Object'), Scale=(26, 1, 3)).outputs[0], 2.0, 4), srgb('#c97a12'), srgb('#ffc93f'))
        c = g.mix(g.math('LESS_THAN', g.math('ADD', z[2], g.math('MULTIPLY', g.noise(g.coord('Object'), 9, 4), 0.10)), 1.22), sky, wheat)
        return g.n('ShaderNodeEmission', Color=c, Strength=1.0).outputs[0]
    o_ = rounded(2.3, 3.0, 1.12, 24)
    mesh('day', [(x, 0.24, 1.8 + z) for x, z in o_], [tuple(range(len(o_)))], mat('day', day))
    sun = lathe('sun', [(0.001, 0.0), (0.36, 0.0), (0.36, 0.02), (0.001, 0.02)], mat('sun', color=(0, 0, 0, 1), emit=srgb('#ff5a14'), emit_k=1.15), 64)
    sun.rotation_euler, sun.location = (math.pi / 2, 0, 0), (0.42, 0.2, 2.36)
    piv = bpy.data.objects.new('piv', None); link(piv)
    leaf = extrude('leaf', rounded(1.88, 2.58, 0.92, 24, cx=0.96), 0.12, mat('leaf', color=srgb('#1d4fd8'), rough=0.35, coat=0.5), bev=0.03)
    leaf.location, leaf.parent = (0, 0, 1.8), piv
    kn = lathe('knob', [(0.001, 0), (0.05, 0), (0.05, 0.06), (0.10, 0.10), (0.10, 0.17), (0.001, 0.22)], mat('brass', color=srgb('#ffc65a'), metal=1, rough=0.22), 32)
    kn.rotation_euler, kn.location, kn.parent = (math.pi / 2, 0, 0), (1.66, -0.06, 1.75), piv
    piv.location, piv.rotation_euler = (-0.98, -0.30, 0), (0, 0, -math.radians(118))
    beam = lamp('AREA', (0.1, 0.18, 1.75), (-0.1, -3, 0), 230, '#ffcf80', 1.7, 2.2, spread=math.radians(75))
    lamp('AREA', (-5, -5, 7), (0, 0, 1.4), 900, '#fff0dc', 4)
    lamp('AREA', (6, -3, 3), (0.5, 0, 1.6), 180, '#ffd9a8', 3)
    flat_world('#1a3a70', 0.5)
    camera((1.7, -9.6, 2.5), (-0.28, 0, 1.62), 66)

elif W == 2:
    floor('#f6cdbb', 0.5, z=-3.3)
    coral = mat('lacquer', color=srgb('#ea3d22'), rough=0.2, coat=1.0, coat_rough=0.05)

    def rings(g, b):
        o = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs
        rad = g.math('SQRT', g.math('ADD', g.math('MULTIPLY', o[0], o[0]), g.math('MULTIPLY', o[1], o[1])))
        g.link(g.bump(g.math('SINE', g.math('MULTIPLY', rad, 210.0)), 0.16, 0.004), b.inputs['Normal'])
    turned = mat('turned brass', rings, color=srgb('#f0b850'), metal=1, rough=0.30)
    gold = mat('brass', color=srgb('#ffc04a'), metal=1, rough=0.2)
    steel = mat('steel', color=(0.86, 0.87, 0.88, 1), metal=1, rough=0.34)
    amber = mat('jewel', color=srgb('#c95a00'), rough=0.05, coat=1, emit=srgb('#ff9000'), emit_k=0.45)
    top = Vector((0, 0, 0))
    lathe('cyl', [(1.62, -3.2), (1.62, -0.06), (1.56, 0.0), (1.30, 0.0)], coral, 160)
    lathe('cap', [(1.30, 0.0), (1.30, 0.035), (1.26, 0.06), (0.62, 0.06), (0.58, 0.03), (0.56, -0.16), (0.001, -0.16)], turned, 160)
    j = lathe('jewel', [(0.001, 0.34), (0.26, 0.34), (0.44, 0.18), (0.50, 0.04), (0.50, -0.2)], amber, 10)
    j.data.polygons.foreach_set('use_smooth', [False] * len(j.data.polygons))
    R = random.Random(8)
    for i in range(150):
        z, t = -0.17 - 0.2 * R.randint(0, 13), R.uniform(0, math.tau)
        c, q = math.cos(t), math.sin(t)
        tube('pin', [(1.58 * c, 1.58 * q, z), (1.80 * c, 1.80 * q, z)], 0.030, gold)
    for i in range(14):
        z = -0.17 - 0.2 * i
        t = extrude('tooth', [(-9, -0.082), (-2.5, -0.082), (-1.84, -0.03), (-1.84, 0.03), (-2.5, 0.082), (-9, 0.082)], 0.34, steel, bev=0.012)
        t.location = (0, 0, z)
    lamp('AREA', (-4, -4, 7), (0, 0, 0), 520, '#fff2e0', 3.2)
    lamp('AREA', (5, -4, 3), (0, 0, -0.5), 260, '#ffe2c8', 2, 5)
    flat_world('#ffd9c8', 0.55)
    camera((-1.2, -6.2, 7.6), (-0.22, 0, -0.45), 74)

elif W == 3:
    world(lambda g: g.n('ShaderNodeBackground', Color=g.ramp(g.math('ADD', g.math('MULTIPLY', g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated')).outputs[2], 0.5), 0.5),
                                                             [(0.5, srgb('#bfe4f5')), (0.8, srgb('#4b9fdf')), (1, srgb('#1f6fc4'))]), Strength=0.95).outputs[0])
    K, NU, NV = 16, 16 * 14, 120
    cols = ['#ffa20a', '#fff0d2', '#e63a12', '#fff0d2']
    t = np.linspace(0, 1, NV)
    ys = np.interp(t, [0, 0.5, 1], [0, 0.5, 1])
    A, T = np.meshgrid(np.linspace(0, math.tau, NU + 1), t, indexing='ij')
    al = 0.50 + (math.pi - 0.50) * T
    r = np.sin(al) * (1 + 0.10 * np.cos(al)) * 2.0
    z = -np.cos(al) * 2.15
    gf = A / math.tau * K
    puff = np.abs(np.sin(np.pi * gf)) ** 0.7
    r = r * (0.955 + 0.06 * puff)
    P = np.stack([r * np.cos(A), r * np.sin(A), z], -1).reshape(-1, 3)
    idx = np.arange((NU + 1) * NV).reshape(NU + 1, NV)
    f = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    uvs = np.stack([gf, T * 4], -1).reshape(-1, 2)

    def cloth(g, b):
        uv = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('UV')).outputs
        n = len(cols)
        k = g.math('DIVIDE', g.math('ADD', g.math('MODULO', g.math('FLOOR', uv[0]), float(n)), 0.5), float(n))
        c = g.ramp(k, [(i / n, srgb(q)) for i, q in enumerate(cols)], 'CONSTANT')
        fr = g.math('FRACT', uv[0])
        seam = g.math('MAXIMUM', g.math('LESS_THAN', fr, 0.035), g.math('GREATER_THAN', fr, 0.965))
        tape = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', uv[1], 2.0)), 0.03)
        d = g.math('MAXIMUM', g.math('MULTIPLY', seam, 0.5), g.math('MULTIPLY', tape, 0.35))
        thin = g.mix(d, c, g.mix(0.7, c, (0, 0, 0, 1)))
        nb = g.bump(g.noise(g.coord('UV'), 6, 5, 0.6), 0.35, 0.04)
        m = g.n('ShaderNodeMixShader', Fac=0.55, i1=g.n('ShaderNodeBsdfDiffuse', Color=thin, Normal=nb).outputs[0], i2=g.n('ShaderNodeBsdfTranslucent', Color=thin, Normal=nb).outputs[0])
        gl = g.n('ShaderNodeBsdfGlossy', Roughness=0.4, Normal=nb)
        return g.n('ShaderNodeMixShader', Fac=0.05, i1=m.outputs[0], i2=gl.outputs[0]).outputs[0]
    env = mesh('env', P.tolist(), f.tolist(), mat('cloth', cloth), True, uvs=uvs.tolist())
    tilt = math.radians(-52)
    root = bpy.data.objects.new('root', None); link(root)
    env.parent = root
    brass = mat('brass', color=srgb('#e8b04a'), metal=1, rough=0.25)
    mr = float(r.reshape(NU + 1, NV)[:, 0].mean())
    rg = tube('hoop', [(mr * 1.0 * math.cos(q), mr * 1.0 * math.sin(q), float(z.min())) for q in np.linspace(0, math.tau, 65)[:-1]], 0.045, mat('hem', color=srgb('#0d2c58'), rough=0.6), True)
    rg.parent = root
    fl = lathe('sun', [(0.52 * math.sin(q), 0.52 * -math.cos(q)) for q in np.linspace(0.001, math.pi - 0.001, 40)], mat('sun', color=(0, 0, 0, 1), emit=srgb('#ffc021'), emit_k=1.5), 64)
    fl.location, fl.parent = (0, 0, -1.35), root
    li = lamp('POINT', (0, 0, -0.5), (0, 0, 1), 30, '#ffb052', 0.3); li.parent = root
    net = lathe('dark', [(0.001, -0.75), (1.52, -0.75)], mat('dark', color=srgb('#0a2450'), rough=0.9), 64); net.parent = root   # the shade inside
    root.rotation_euler = (tilt, 0, math.radians(8))
    lamp('SUN', (0, 0, 10), (5, 9, 4), 3.0, '#fff0d8', 0.03)
    camera((0, -11, -0.2), (0, 0, 0.02), 78)

elif W == 4:
    flat_world('#dff1ea', 0.75)
    blue = mat('enamel', color=srgb('#0f3fd0'), rough=0.14, coat=0.8)
    mesh('pan', [(-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0)], [(0, 1, 2, 3)], blue)
    N = 760
    xs = np.linspace(-2.6, 2.6, N)
    X, Y = np.meshgrid(xs, xs, indexing='ij')
    th = np.arctan2(Y, X)
    rad = np.hypot(X, Y) / (np.abs(np.cos(th)) ** 3.2 + np.abs(np.sin(th)) ** 3.2) ** (-1 / 3.2)
    edge = 2.02 * (1 + 0.022 * (np.sin(2 * th + 0.9) + 0.8 * np.sin(3 * th + 2.0) + 0.5 * np.sin(5 * th)) + 0.006 * np.sin(17 * th + 1) + 0.004 * np.sin(29 * th))
    d = edge - rad
    yx, yy_ = 0.15, 0.17
    dy = np.hypot(X - yx, Y - yy_)
    rs = np.random.RandomState(6)
    lump = sum(q * np.sin(k * (X * math.cos(w) + Y * math.sin(w)) + p) for q, k, w, p in zip(rs.uniform(0.3, 1, 12), rs.uniform(2, 9, 12), rs.uniform(0, 6.28, 12), rs.uniform(0, 6.28, 12))) / 12
    h = 0.17 * np.clip(d / 0.22, 0, 1) ** 0.5 + 0.10 * np.exp(-((d - 0.22) / 0.16) ** 2) + 0.20 * np.exp(-((dy - 1.02) / 0.30) ** 2) + 0.10 * lump * np.clip(d / 0.5, 0, 1)
    ok = d > 0
    idx = -np.ones((N, N), int); idx[ok] = np.arange(ok.sum())
    F = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    F = F[(F >= 0).all(1)]

    def cooked(g, b):
        o = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs
        lace = g.ramp(o[2], [(0.02, srgb('#c9772a')), (0.09, srgb('#ffe9c4')), (0.16, srgb('#fffaf0'))])
        g.link(lace, b.inputs['Base Color'])
        g.link(g.bump(g.noise(g.coord('Object'), 5.0, 6, 0.6), 0.25, 0.05), b.inputs['Normal'])
    mesh('white', np.stack([X, Y, h], -1)[ok].tolist(), F.tolist(), mat('white', cooked, rough=0.3, sss=0.3, sss_radius=(1, 0.9, 0.7), sss_scale=0.1, coat=0.35, coat_rough=0.12), True)
    y = lathe('yolk', [(1.02 * math.cos(q) ** 0.8, 0.62 * math.sin(q)) for q in np.linspace(0, math.pi / 2 - 0.001, 40)], mat('yolk', color=srgb('#ff8a0c'), rough=0.16, sss=0.45, sss_radius=(1, 0.45, 0.1), sss_scale=0.35, coat=1, coat_rough=0.03), 120)
    y.location = (yx, yy_, 0.12)
    lamp('SUN', (0, 0, 10), (3.4, -4.2, 0), 3.6, '#fff0d2', 0.02)
    lamp('AREA', (-1.0, 9.5, 6.5), (0, 0, 0), 420, '#ffffff', 2.4, 1.6)
    camera((0.3, -5.6, 11.2), (0.04, -0.08, 0), 82)

else:
    flat_world('#20160f', 0.35)
    wall = mat('wall', lambda g, b: g.link(g.bump(g.noise(g.coord('Object'), 30, 5, 0.6), 0.08, 0.01), b.inputs['Normal']), color=srgb('#f3dcb2'), rough=0.85)
    mesh('wall', [(-20, 0, -20), (20, 0, -20), (20, 0, 20), (-20, 0, 20)], [(0, 1, 2, 3)], wall)
    L = Vector((-4.3, -8.6, 1.7))                       # the lamp
    C = Vector((0.66, 0, -0.10))                        # the shadow's center on the wall
    r0, r1, k = 0.62, 1.30, 15
    R = random.Random(5)
    paint = [mat('p%d' % i, color=srgb(c), rough=0.45, coat=0.3) for i, c in enumerate(('#e23c1e', '#f2b02c', '#2f57c8', '#1f8a68', '#f4e8d0', '#ef8fb0', '#c08a50'))]
    thr = mat('thread', color=srgb('#f3e4c6'), rough=0.6)
    for i in range(k):
        a0, a1 = i / k * math.tau - 0.02, (i + 1) / k * math.tau + 0.02
        ring = [(r1 * math.cos(q), r1 * math.sin(q)) for q in np.linspace(a0, a1, 10)] + [(r0 * math.cos(q), r0 * math.sin(q)) for q in np.linspace(a1, a0, 8)]
        q = R.uniform(0.14, 0.44)                       # how far this piece hangs from the wall, toward the lamp
        front, back = [], []
        th = 0.012
        for x, zz in ring:
            w = C + Vector((x, 0, zz))
            tw = 0.045 * ((x * math.cos(i * 2.1) + zz * math.sin(i * 2.1)))     # tilted, but every corner stays on its light ray
            front.append(tuple(w.lerp(L, q + tw + th))); back.append(tuple(w.lerp(L, q + tw)))
        n = len(ring)
        F = [tuple(range(n)), tuple(range(2 * n - 1, n - 1, -1))] + [(j, j + n, (j + 1) % n + n, (j + 1) % n) for j in range(n)]
        mesh('shard', front + back, F, paint[(i * 3) % len(paint)])
        tp = max(front, key=lambda v: v[2])
        tube('thread', [tp, (tp[0], tp[1], 9)], 0.004, thr)
    sp = lamp('SPOT', L, (0.35, 0, -0.05), 5200, '#ffdca2', 0.012, spot_size=math.radians(25), spot_blend=0.10)
    lamp('AREA', (4, -6, 5), (0, -2, 0), 60, '#9fb8e8', 3)
    camera((2.3, -10.2, 0.55), (0.02, 0, 0.0), 78)

render(a)
