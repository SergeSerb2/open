"""World 3, Lift: the setup happens inside a hot-air balloon while it fills. Each stripe is a Space."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
from ob import *
import numpy as np

a = args()
ARR = a.shot == 'arrival'
s = reset(a, exposure=0.12 if a.shot != 'arrival' else 0.0, bounces=8, view='Khronos PBR Neutral')
s.cycles.transmission_bounces = 6
R = random.Random(3)
GORES = 16
# the person's Spaces: six colors, repeated round the balloon
COL = ['#ffb52b', '#e23b2e', '#fff3dc', '#1488c9', '#ff7a1a', '#1fa67a', '#fff3dc', '#24408f']

def nylon(colors, letters=None, ripstop=1.0, trans=0.78, see_k=0.24, tex=None):
    """Ripstop nylon. UV.x counts the stripes, UV.y runs along the cloth in metres."""
    def f(g, b):
        uv = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('UV'))
        u, v = uv.outputs[0], uv.outputs[1]
        idx = g.math('FLOOR', g.math('ADD', u, 0.0001))
        n = len(colors)
        fac = g.math('DIVIDE', g.math('ADD', g.math('MODULO', idx, float(n)), 0.5), float(n))
        col = g.ramp(fac, [(i / n, srgb(c)) for i, c in enumerate(colors)], 'CONSTANT')
        fr = g.math('FRACT', u)
        seam = g.math('MAXIMUM', g.math('LESS_THAN', fr, 0.028), g.math('GREATER_THAN', fr, 0.972))
        tape = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', v, 0.72)), 0.028)
        dens = g.math('MAXIMUM', g.math('MULTIPLY', seam, 0.95), g.math('MULTIPLY', tape, 0.5))
        gridu = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', u, 34.0)), 0.10)
        gridv = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', v, 11.0)), 0.10)
        dens = g.math('MAXIMUM', dens, g.math('MULTIPLY', g.math('MAXIMUM', gridu, gridv), 0.10 * ripstop))
        if letters:
            t = g.n('ShaderNodeTexImage', dict(image=image(letters[0]), extension='CLIP'), Vector=g.n('ShaderNodeCombineXYZ', X=g.math('DIVIDE', g.math('SUBTRACT', u, letters[1]), 5.0), Y=g.math('DIVIDE', g.math('SUBTRACT', letters[3], v), letters[3] - letters[2])).outputs[0])
            dens = g.math('MAXIMUM', dens, g.math('MULTIPLY', t.outputs[1], 0.93))
            col = g.mix(t.outputs[1], col, srgb('#2a0d08'))
        thin = g.mix(g.math('MULTIPLY', dens, 0.8), col, g.mix(0.78, col, (0, 0, 0, 1)))
        tr = g.n('ShaderNodeBsdfTranslucent', Color=thin)
        df = g.n('ShaderNodeBsdfDiffuse', Color=col)
        see = g.n('ShaderNodeBsdfTransparent', Color=thin)
        gl = g.n('ShaderNodeBsdfGlossy', Color=(1, 1, 1, 1), Roughness=0.42)
        fold = g.noise(g.n('ShaderNodeMapping', Vector=g.coord('UV'), Scale=(3.2, 0.55, 1)).outputs[0], 2.1, 5, 0.55, 0.8)
        fold = g.math('SUBTRACT', 1.0, g.math('ABSOLUTE', g.math('SUBTRACT', g.math('MULTIPLY', fold, 4.0), 2.0)))
        fine = g.math('ADD', g.math('MULTIPLY', fold, 0.9), g.math('MULTIPLY', g.noise(g.coord('UV'), 9.0, 6, 0.6), 0.5))
        nb = g.bump(g.math('ADD', g.math('MULTIPLY', fine, 0.6), g.math('MULTIPLY', dens, 0.7)), 0.55, 0.05)
        for q in (tr, df, gl):
            g.link(nb, q.inputs['Normal'])
        m1 = g.n('ShaderNodeMixShader', Fac=trans, i1=df.outputs[0], i2=tr.outputs[0])
        m2 = g.n('ShaderNodeMixShader', Fac=see_k, i1=m1.outputs[0], i2=see.outputs[0])
        fr2 = g.n('ShaderNodeFresnel', IOR=1.35).outputs[0]
        return g.n('ShaderNodeMixShader', Fac=g.math('MULTIPLY', fr2, 0.14), i1=m2.outputs[0], i2=gl.outputs[0]).outputs[0]
    return mat('nylon', f)

# --- the envelope, lying on its side, mouth toward us -----------------------------
NA, NL = GORES * 22, 300
LEN = 23.0
def prof(t):
    """Radius along the balloon: t=0 mouth, t=1 crown."""
    p = [(0, 1.75), (0.08, 2.6), (0.2, 4.4), (0.36, 6.5), (0.54, 7.9), (0.70, 8.2), (0.84, 7.1), (0.94, 4.6), (0.985, 2.15), (1.0, 1.25)]
    xs, ys = np.array([q[0] for q in p]), np.array([q[1] for q in p])
    # smooth interpolation
    out = np.interp(t, xs, ys)
    return out
tt = np.linspace(0, 1, NL)
rr = prof(tt)
ker = np.hanning(31); ker /= ker.sum()
rr[15:-15] = np.convolve(rr, ker, 'same')[15:-15]
yy = np.interp(tt, [0, 0.5, 0.8, 0.94, 1.0], [0, 13.0, 19.6, 21.6, 22.3])
ang = np.linspace(-np.pi, np.pi, NA + 1)
ph = np.random.RandomState(4)
waves = [(ph.uniform(0.5, 2.2), ph.randint(1, 6), ph.uniform(0, 6.28), ph.uniform(0.4, 1)) for _ in range(12)]
crk = [(ph.uniform(3, 9), ph.randint(8, 30), ph.uniform(0, 6.28), ph.uniform(0.3, 1)) for _ in range(16)]

def envelope(time, fill):
    A, T = np.meshgrid(ang, tt, indexing='ij')
    r = np.broadcast_to(rr, A.shape).copy()
    Y = np.broadcast_to(yy, A.shape).copy()
    g = A / (2 * np.pi) * GORES + 0.5
    bulge = np.abs(np.sin(np.pi * g)) ** 0.75
    r = r * (0.95 + 0.075 * bulge)
    big = sum(k * np.sin(f * Y * 0.55 + m * A + p - time * (1.1 + 0.25 * f)) for f, m, p, k in waves) / 6
    fine = sum(k * np.sin(f * Y * 0.6 + m * A * 1.0 + p - time * 2.2) for f, m, p, k in crk) / 8
    low = np.clip(-np.cos(A), 0, 1)        # A=0 is the top
    slack = (1 - fill) * (0.35 + 0.65 * (1 - low) ** 1.0)
    r = r + big * (0.10 + 0.95 * slack) * np.minimum(1, r / 4) + fine * (0.035 + 0.13 * slack) * (0.4 + 0.6 * bulge)
    # tension lines run from the seams to the crown
    r += 0.05 * np.sin(g * np.pi * 10) * np.clip((T - 0.72) / 0.28, 0, 1) ** 2 * (1 - bulge * 0.3)
    X = np.sin(A) * r
    Z = np.cos(A) * r
    X = X * (1 + 0.14 * (1 - fill))
    Z = Z * (0.62 + 0.38 * fill) + 1.2 * (1 - fill) * np.sin(Y * 0.7 - time * 1.4) * np.clip(np.cos(A), 0, 1)
    base = -2.05 - 0.10 * fine * (1 - low)
    soft = 0.9
    Z = base + soft * np.log1p(np.exp((Z - base) / soft))       # the cloth lies on the grass
    return np.stack([X, Y, Z - base.min() * 0 + 2.05], -1)

def envmesh(m):
    n1, n2 = NA + 1, NL
    idx = np.arange(n1 * n2).reshape(n1, n2)
    f = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    P = envelope(0, 0.7).reshape(-1, 3)
    d = bpy.data.meshes.new('envelope')
    d.from_pydata(P.tolist(), [], f.tolist())
    uv = d.uv_layers.new(name='UV')
    U = np.repeat((ang / (2 * np.pi) + 0.5) * GORES + 0.5, n2)
    run = np.concatenate([[0], np.cumsum(np.hypot(np.diff(rr), np.diff(yy)))])
    V = np.tile(run, n1)
    li = np.zeros(len(d.loops), int)
    d.loops.foreach_get('vertex_index', li)
    uv.data.foreach_set('uv', np.stack([U[li], V[li]], -1).ravel())
    ob = link(bpy.data.objects.new('envelope', d), m, True)
    return ob, run

SUNV = Vector((-0.70, -0.36, -0.50))
def morning(g):
    z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated')).outputs[2]
    c = g.ramp(z, [(0.0, srgb('#ffd79a')), (0.035, srgb('#ffe3b8')), (0.12, srgb('#c4e0de')), (0.34, srgb('#5aa7d6')), (1, srgb('#1f62ad'))])
    return g.n('ShaderNodeBackground', Color=c, Strength=0.85 if ARR else 1.0).outputs[0]
world(morning)

if not ARR:
    env, run = envmesh(nylon(COL, letters=('letters.png', 6.0, 10.6, 19.6)))
    lamp('SUN', (0, 0, 40), Vector((0, 0, 40)) + SUNV, 11.0, '#ffe6c0', 0.009)
    # the crown: a parachute valve that floats in the opening, the sun of this world
    crown = lathe('crown', [(0.02, 0.45), (0.5, 0.42), (1.0, 0.26), (1.32, 0.0)], mat('crown', lambda g, b: g.n('ShaderNodeAddShader', i0=b.outputs[0], i1=g.n('ShaderNodeEmission', Color=srgb('#ff8a00'), Strength=0.95).outputs[0]).outputs[0], color=(0, 0, 0, 1), spec=0.0), 96)
    crown.rotation_euler = (-math.pi / 2, 0, 0)
    crown.location = (0, 22.25, 2.05 + 1.2)
    # lines from the crown ring to the crown disc and the crown line to the hand of the crew
    ROPE = mat('rope', color=srgb('#f3e7cf'), rough=0.8)
    # grass outside, seen only through the cloth as a darker floor
    mesh('grass', [(-80, -60, -0.06), (80, -60, -0.06), (80, 90, -0.06), (-80, 90, -0.06)], [(0, 1, 2, 3)], mat('grass', color=srgb('#3c5a22'), rough=0.9))
    # other balloons rise outside. Inside, we only see their shadows on the cloth.
    BL = mat('shadow', color=(0.02, 0.02, 0.02, 1))
    SHADES = []
    def shade(k, colat):
        root = link(bpy.data.objects.new('shade', None))
        side = [(prof(q) * 0.92, y_) for q, y_ in zip(np.linspace(0, 1, 60), np.interp(np.linspace(0, 1, 60), tt, yy))]
        ring = [(r_, y_) for r_, y_ in side] + [(-r_, y_) for r_, y_ in reversed(side)]
        for shp in (ring, [(-1.0, -4.2), (1.0, -4.2), (1.15, -2.7), (-1.15, -2.7)], [(-1.05, -2.8), (-0.93, -2.8), (-1.6, 0.1), (-1.72, 0.1)], [(0.93, -2.8), (1.05, -2.8), (1.72, 0.1), (1.6, 0.1)]):
            o = extrude('shade', shp, 0.02, BL)
            o.parent = root
        root.scale, root.rotation_euler[2] = (k,) * 3, -1.096
        SHADES.append((root, colat))
        return root
    shade(0.15, (10.6, 8.8, 3.3))
    shade(0.085, (10.9, 13.6, 4.4))
    def drift(t):
        for i, (o, p_) in enumerate(SHADES):
            o.location = (p_[0], p_[1] + 0.10 * t, p_[2] + (0.42 + 0.2 * i) * (t - 1.4))
    lamp('AREA', (0, -5, 3.5), (0, 12, 1), 7500, '#fff1d8', 6)
    # inflation fan and a basket stand behind the camera; the line on the floor leads to the crown
    line = [(0.55 + 0.25 * math.sin(i * 0.31), 1.0 + i * 0.7, 0.14) for i in range(26)] + [(0.2, 19.6, 1.0), (0.1, 21.0, 1.5), (0, 22.0, 2.2)]
    tube('crownline', line, 0.022, ROPE, kind='NURBS')

def spec(f):
    fill = 0.62 + 0.38 * smooth(f / 170)
    return f / 30 * 1.0, fill
def pose(time, fill):
    drift(time)
    P = envelope(time, fill)
    env.data.vertices.foreach_set('co', P.reshape(-1, 3).ravel())
    env.data.update()
    # the crown rides on the end ring
    c = P[:-1, -1].mean(0)
    crown.location = (c[0], c[1] - 0.30, c[2])
    crown.scale = (1.0, 1.0, 0.75 + 0.25 * fill)

def balloon(loc, k, colors, yaw=0.0, seg=6):
    """The same envelope, upright and full."""
    n1, V, F, UVs = GORES * seg + 1, [], [], []
    K = 64
    tq = np.linspace(0, 1, K)
    r1, y1 = np.interp(tq, tt, rr), np.interp(tq, tt, yy)
    for i in range(n1):
        A = 2 * math.pi * i / (n1 - 1)
        g_ = i / seg
        bl = 0.95 + 0.075 * abs(math.sin(math.pi * g_)) ** 0.75
        for j in range(K):
            V.append((math.cos(A) * r1[j] * bl, math.sin(A) * r1[j] * bl, y1[j]))
            UVs.append((g_, y1[j]))
    F = [(i * K + j, (i + 1) * K + j, (i + 1) * K + j + 1, i * K + j + 1) for i in range(n1 - 1) for j in range(K - 1)]
    ob = mesh('balloon', V, F, nylon(colors, see_k=0.02, trans=0.6), True, uvs=UVs)
    ob.location, ob.scale, ob.rotation_euler[2] = loc, (k,) * 3, yaw
    cap = lathe('cap', [(0.01, 0.35), (0.7, 0.25), (1.5, 0.0)], mat('cap', color=srgb('#ff9500')), 48)
    cap.parent, cap.location = ob, (0, 0, y1[-1])
    return ob

if ARR:
    lamp('SUN', (0, 0, 40), Vector((0, 0, 40)) + Vector((-0.80, 0.22, -0.30)), 5.4, '#ffd9a2', 0.009)
    lamp('SUN', (0, 0, 40), Vector((0, 0, 40)) + Vector((0.35, 1.0, -0.25)), 0.9, '#cfe4f0', 0.6)
    # a sea of morning cloud, far below, with a few hills above it
    def cloud(g, b):
        p = g.coord('Object')
        dist = g.n('ShaderNodeCameraData').outputs['View Distance']
        haze = g.math('SUBTRACT', 1.0, g.math('POWER', 2.71828, g.math('MULTIPLY', dist, -0.00030)))
        n = g.noise(p, 0.02, 8, 0.6)
        nb = g.bump(n, 0.5, 5.0)
        df = g.n('ShaderNodeBsdfDiffuse', Color=srgb('#fffaf2'), Normal=nb)
        em = g.n('ShaderNodeEmission', Color=srgb('#d6e4ee'), Strength=0.34)
        m = g.n('ShaderNodeAddShader', i0=df.outputs[0], i1=em.outputs[0])
        return g.n('ShaderNodeMixShader', Fac=haze, i1=m.outputs[0], i2=g.n('ShaderNodeEmission', Color=srgb('#ffe2b4'), Strength=0.95).outputs[0]).outputs[0]
    NX = 640
    xs = (np.linspace(-1, 1, NX + 1))
    gx, gy = np.meshgrid(np.sign(xs) * np.abs(xs) ** 1.5 * 3600, 20 + 6500 * np.linspace(0, 1, NX + 1) ** 2.0, indexing='ij')
    def puffs(cell, seed):
        """Height of the nearest dome in a jittered grid: clouds seen from above are domes on domes."""
        r_ = np.random.RandomState(seed)
        J = r_.uniform(0.1, 0.9, (256, 256, 3))
        cx, cy = np.floor(gx / cell).astype(int), np.floor(gy / cell).astype(int)
        out = np.zeros_like(gx)
        for i in (-1, 0, 1):
            for j in (-1, 0, 1):
                q = J[(cx + i) % 256, (cy + j) % 256]
                d2 = ((cx + i + q[..., 0]) - gx / cell) ** 2 + ((cy + j + q[..., 1]) - gy / cell) ** 2
                rad = 0.55 + 0.45 * q[..., 2]
                out = np.maximum(out, rad * np.sqrt(np.clip(1 - d2 / rad ** 2, 0, 1)))
        return out
    h = 105 * puffs(460, 3) + 52 * puffs(205, 5) + 25 * puffs(92, 7) + 12 * puffs(41, 11)
    h -= h.mean()
    idx = np.arange((NX + 1) ** 2).reshape(NX + 1, NX + 1)
    fc = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    mesh('cloud', np.stack([gx, gy, -150 + h], -1).reshape(-1, 3).tolist(), fc.tolist(), mat('cloud', cloud), True)
    # the window, cut from the same cloth, hangs where the basket was
    W, H = 11.2, 7.0
    U_, V_ = 280, 175
    P, T_ = [], []
    for j in range(V_ + 1):
        for i in range(U_ + 1):
            u, v = i / U_, j / V_
            loose = max(0.0, (u - 0.45) / 0.55) ** 1.6 * (1.15 - v) ** 1.3 + 0.35 * max(0.0, (u - 0.8) / 0.2) ** 2
            q = 0.62 * loose * math.sin(u * 9.5 + (1 - v) * 4.2 + 0.6) + 0.22 * loose * math.sin(u * 23 - v * 9 + 1.0) + 0.10 * loose * math.sin(u * 41 + v * 27)
            sag = -0.05 * math.sin(math.pi * u) * v + 0.16 * loose * math.sin(u * 13 + 1.1)
            P.append(((u - 0.5) * W, -0.22 * math.sin(math.pi * u) * math.sin(math.pi * v) + q, (v - 0.5) * H + sag * v ** 0.5 + 0.22 * loose * math.sin(u * 17 + 2)))
            T_.append((u, v))
    def sail(g, b):
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-3-full.png'), extension='CLIP'), Vector=g.coord('UV'))
        c = t.outputs[0]
        uv = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('UV'))
        gx = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', uv.outputs[0], 128.0)), 0.07)
        gy = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', uv.outputs[1], 80.0)), 0.07)
        rip = g.math('MAXIMUM', gx, gy)
        hem = g.math('LESS_THAN', g.math('MINIMUM', g.math('MINIMUM', uv.outputs[0], g.math('SUBTRACT', 1.0, uv.outputs[0])), g.math('MULTIPLY', g.math('MINIMUM', uv.outputs[1], g.math('SUBTRACT', 1.0, uv.outputs[1])), 0.625)), 0.0062)
        c2 = g.mix(g.math('MULTIPLY', rip, 0.055), c, (0.2, 0.1, 0.05, 1))
        c2 = g.mix(g.math('MULTIPLY', hem, 0.35), c2, srgb('#8a3a12'))
        nb = g.bump(g.math('ADD', g.noise(g.coord('UV'), 46, 5, 0.6), g.math('MULTIPLY', rip, 0.4)), 0.22, 0.03)
        df = g.n('ShaderNodeBsdfDiffuse', Color=c2, Normal=nb)
        tr = g.n('ShaderNodeBsdfTranslucent', Color=c2, Normal=nb)
        m = g.n('ShaderNodeMixShader', Fac=0.5, i1=df.outputs[0], i2=tr.outputs[0])
        em = g.n('ShaderNodeEmission', Color=c2, Strength=0.10)
        m = g.n('ShaderNodeAddShader', i0=m.outputs[0], i1=em.outputs[0])
        return g.n('ShaderNodeMixShader', Fac=t.outputs[1], i1=g.n('ShaderNodeBsdfTransparent').outputs[0], i2=m.outputs[0]).outputs[0]
    sl = mesh('sail', P, [(j * (U_ + 1) + i, j * (U_ + 1) + i + 1, (j + 1) * (U_ + 1) + i + 1, (j + 1) * (U_ + 1) + i) for j in range(V_) for i in range(U_)], mat('sail', sail), True, uvs=T_)
    ROPE = mat('rope', color=srgb('#8a5a34'), rough=0.8)
    BR = mat('brass', color=srgb('#ffb648'), metal=1, rough=0.25)
    def corner(u, v):
        return Vector(P[round(v * V_) * (U_ + 1) + round(u * U_)])
    top = Vector((0, 1.2, 4.75))
    for u in (0.012, 0.18, 0.34, 0.5, 0.66, 0.82, 0.988):
        c = corner(u, 0.985)
        lathe('eye', [(0.045, -0.02), (0.085, -0.02), (0.085, 0.02), (0.045, 0.02), (0.045, -0.02)], BR, 24).matrix_world = Matrix.Translation(c) @ Matrix.Rotation(math.pi / 2, 4, 'X')
        ring = top + Vector((math.cos(u * math.pi) * -1.45, math.sin(u * math.pi) * -1.0, 0))
        tube('line', [c, c.lerp(ring, 0.5) + Vector((0, 0, -0.05)), ring], 0.022, ROPE, kind='NURBS')
    # burner and flame, the sun of this frame
    tube('loadring', [top + Vector((math.cos(i / 32 * 6.283) * 1.45, math.sin(i / 32 * 6.283) * 1.0, 0)) for i in range(32)], 0.05, BR, True)
    balloon((0, 1.2, 5.9), 1.0, COL, 0.3, 22)
    fl = lathe('flame', [(0.001, 0), (0.10, 0.03), (0.17, 0.25), (0.13, 0.7), (0.05, 1.3), (0.001, 1.7)], mat('flame', color=(0, 0, 0, 1), emit=(1.0, 0.42, 0.06, 1), emit_k=5), 32)
    fl.location = (0, 1.2, 5.2)
    lamp('POINT', (0, 1.2, 8.4), (0, 0, 0), 420, '#ffab52', 0.4)
    lathe('burner', [(0.001, 0), (0.2, 0), (0.2, 0.34), (0.15, 0.4), (0.001, 0.4)], BR, 40).location = (0, 1.2, 4.8)
    for q in range(8):
        an = q * math.pi / 4
        tube('fly', [top + Vector((math.cos(an) * 1.45, math.sin(an), 0)), Vector((math.cos(an) * 1.8, 1.2 + math.sin(an) * 1.8, 6.0))], 0.025, ROPE)
    for x, y, z, k, c in ((-62, 130, 6, 1.0, ['#e23b2e', '#fff3dc']), (70, 190, -22, 1.05, ['#1488c9', '#fff3dc', '#24408f']), (-150, 330, -40, 1.1, ['#1fa67a', '#ffb52b']), (124, 420, 52, 1.0, ['#ff7a1a', '#fff3dc', '#e23b2e']), (-34, 520, -78, 1.0, ['#24408f', '#ffb52b']), (28, 760, 26, 1.0, ['#e23b2e', '#ffb52b']), (23, 44, -17, 1.0, ['#e23b2e', '#ffb52b', '#fff3dc']), (-30, 72, 10, 1.0, ['#1488c9', '#fff3dc']), (52, 260, 24, 1.0, ['#1fa67a', '#fff3dc']), (-88, 240, 40, 1.0, ['#ff7a1a', '#24408f'])):
        balloon((x, y, z), k, c, x)
        box('basket', (1.7, 1.7, 1.3), (x, y, z - 3.4), mat('wicker', color=srgb('#8a5a2c')), bev=0.12)
        for q in range(8):
            an = q * math.pi / 4
            c8, s8 = math.cos(an), math.sin(an)
            tube('fly', [(x + 1.7 * k * c8, y + 1.7 * k * s8, z + 0.05), (x + max(-0.8, min(0.8, 1.2 * c8)), y + max(-0.8, min(0.8, 1.2 * s8)), z - 2.75)], 0.055, ROPE)
    camera((-3.2, -13.0, -0.6), (0.05, 0, 0.95), 22.5)
else:
    if a.shot == 'signature':
        pose(1.4, 0.93)
    camera((0.35, 2.6, 1.75), (0.1, 16, 4.1), 17)

def update(f):
    pose(*spec(f))
    k = smooth(f / 180)
    camera((0.35 - 0.2 * k, 1.2 + 3.0 * k, 1.6 + 0.25 * k), (0.1, 16, 3.5 + 0.9 * k), 17)
render(a, update)
