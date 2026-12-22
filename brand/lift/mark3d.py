"""The three marks as cloth objects above the clouds of the Lift scene. Blender, headless.

blender -b --factory-startup -P brand/lift/mark3d.py -- --shot gores --res 900x900 --spp 128 --out out.png
--shot is gores, wayout or flyaway. Units: the mark is 2 wide, x right, z up, the camera looks along +y.
"""
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'concepts', 'lib'))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
from ob import *
import numpy as np
import marks

a = args()
s = reset(a, bounces=6, view='Khronos PBR Neutral')
s.render.threads_mode, s.render.threads = 'FIXED', 4
CREAM, ORANGE = '#fff0d2', '#f4571f'


def cloth(name, color, trans=.45, weave=150.0, second=None, k=8.0):
    """Ripstop nylon: UV.x counts gores, UV.y runs along them."""
    def b(g, p):
        uv = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('UV'))
        u, v = uv.outputs[0], uv.outputs[1]
        col = srgb(color)
        if second:
            col = g.mix(g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', u, .5)), .5), srgb(color), srgb(second))
        fr = g.math('FRACT', u)
        seam = g.math('MAXIMUM', g.math('LESS_THAN', fr, .02), g.math('GREATER_THAN', fr, .98))
        th = g.math('ADD', g.math('SINE', g.math('MULTIPLY', u, weave)), g.math('SINE', g.math('MULTIPLY', v, weave)))
        fold = g.noise(g.n('ShaderNodeMapping', Vector=g.coord('UV'), Scale=(2.2, .8, 1)).outputs[0], 2.0, 4, .5, .5)
        nb = g.bump(g.math('ADD', g.math('MULTIPLY', fold, 1.0), g.math('MULTIPLY', th, .006)), .30, .05)
        dark = g.mix(g.math('MULTIPLY', seam, .45), col, (.25, .08, .02, 1))
        df = g.n('ShaderNodeBsdfDiffuse', Color=dark, Normal=nb)
        tr = g.n('ShaderNodeBsdfTranslucent', Color=dark, Normal=nb)
        gl = g.n('ShaderNodeBsdfGlossy', Color=(1, 1, 1, 1), Roughness=.5, Normal=nb)
        m1 = g.n('ShaderNodeMixShader', Fac=trans, i1=df.outputs[0], i2=tr.outputs[0])
        return g.n('ShaderNodeMixShader', Fac=.05, i1=m1.outputs[0], i2=gl.outputs[0]).outputs[0]
    return mat(name, b)


def grid(name, P, U, m, keep=None):
    n, k = P.shape[:2]
    idx = np.arange(n*k).reshape(n, k)
    f_ = np.stack([idx[:-1, :-1], idx[1:, :-1], idx[1:, 1:], idx[:-1, 1:]], -1).reshape(-1, 4)
    if keep is not None:
        ok = keep.reshape(-1)
        f_ = f_[ok[f_].all(1)]
    return mesh(name, P.reshape(-1, 3).tolist(), f_.tolist(), m, True, uvs=U.reshape(-1, 2).tolist())


BRASS = mat('brass', color=srgb('#e0a640'), metal=1.0, rough=.38)
ROPE = mat('rope', color=srgb('#b98a55'), rough=.9)


def _sun(g, b):
    z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated')).outputs[2]
    return g.n('ShaderNodeEmission', Color=g.ramp(z, [(0, srgb('#ffb31a')), (.55, srgb('#ffcf3f')), (1, srgb('#ffe68a'))]), Strength=1.08).outputs[0]


SUNM = mat('sun', _sun)


def sun(loc, r):
    ob = lathe('sun', [(r*math.sin(t)+1e-5, -r*math.cos(t)) for t in np.linspace(0, math.pi, 64)], SUNM, 128)
    ob.location = loc
    return ob


def ribbon(name, path, w, m):
    """A flat tape that follows a closed or open path in the xz plane."""
    return tube(name, path, w, m)


def gores():
    # Two halves of a round envelope, open in front and at the back, so you see through it.
    R, w = 1.0, math.asin(204/380)
    n, k, G_ = 240, 160, 5
    for side in (-1, 1):
        lon = np.linspace(w, math.pi-w, n)
        lat = np.linspace(-math.pi/2+.02, math.pi/2-.02, k)
        A, B = np.meshgrid(lon, lat, indexing='ij')
        u = (A-w)/(math.pi-2*w)*G_
        bulge = 1 + .035*np.abs(np.sin(math.pi*u))**.8*np.cos(B)
        # the split is pointed: near the poles the edge comes back to the axis faster than a meridian
        P = np.stack([side*np.sin(A)*np.cos(B)*R*bulge, -np.cos(A)*np.cos(B)*R*bulge, np.sin(B)*R*(1+.0*B)], -1)
        grid('half', P, np.stack([u, B*2], -1), cloth('c', CREAM, .35))
        for l0 in (w, math.pi-w):
            tube('hem', [(side*math.sin(l0)*math.cos(b)*1.0, -math.cos(l0)*math.cos(b), math.sin(b)) for b in np.linspace(-1.55, 1.55, 90)], .016, cloth('hem', '#ffdca0', .1))
    for z in (-1, 1):
        lathe('ring', [(.05, -.012), (.10, -.012), (.10, .012), (.05, .012), (.05, -.012)], BRASS, 48).location = (0, 0, z*1.0)
    sun((0, .0, -.36), .58)
    lamp('POINT', (0, -.0, .45), (0, 0, 0), 14, '#ff9a3a', .3)
    camera((-1.0, -6.4, -1.05), (0, 0, -.03), 82)


def wayout():
    n = 420
    W = 1.12
    xs = np.linspace(-W, W, n)
    X, Z = np.meshgrid(xs, xs, indexing='ij')
    r, t = np.hypot(X, Z), np.arctan2(Z, X)
    hole, hem = .52, .69
    # sag between the corners, wind in the middle, gathers round the hem
    edge = 1 - .06*(1-(Z/W)**2)
    X2, Z2 = X*(1-.055*(1-np.clip(Z/W, -1, 1)**2)*np.abs(X/W)**2), Z*(1-.055*(1-np.clip(X/W, -1, 1)**2)*np.abs(Z/W)**2)
    u = ((t-.1-.2*np.clip((r-hole), 0, 1))/math.tau*12) % 12
    pl = np.abs(np.sin(math.pi*u))**.8
    far = np.clip((r-hem)/.3, 0, 1)
    Y = -.10 + .10*far*np.clip(r-hem, 0, 1)/.7 - .05*pl*far + .06*np.sin(X*2.2+Z*1.3)*far
    q = (np.abs(X/W)**6+np.abs(Z/W)**6)
    grid('sail', np.stack([X2, Y, Z2], -1), np.stack([u, r*2], -1), cloth('sail', '#2a78d0', .38, second='#4a97e4'), (r > hole+.05) & (q < 1.0))
    m = cloth('hem', CREAM, .15)
    ob = lathe('hem', [(hole, .02), (hole+.015, .022), (hem-.02, .026), (hem, .0), (hem-.02, -.012), (hole+.015, -.012), (hole, .02)], m, 200)
    ob.rotation_euler, ob.location = (math.pi/2, 0, 0), (0, -.105, 0)
    for i in range(52):
        t0, t1 = i/52*math.tau, (i+.5)/52*math.tau
        rr_ = (hole+hem)/2
        tube('st', [(rr_*math.cos(q_), -.133, rr_*math.sin(q_)) for q_ in np.linspace(t0, t1, 5)], .006, mat('th', color=srgb('#c07a34'), rough=.8))
    for sx in (-1, 1):
        for sz in (-1, 1):
            c = .955
            e = lathe('eye', [(.035, -.02), (.06, -.02), (.06, .02), (.035, .02), (.035, -.02)], BRASS, 40)
            e.rotation_euler, e.location = (math.pi/2, 0, 0), (sx*c, -.0, sz*c)
            tube('rope', [(sx*c, 0, sz*c), (sx*(c+1.9), .3, sz*(c+1.5))], .012, ROPE)
    sun((.10, .62, -.30), .50)

    def dawn(g, b):
        z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated')).outputs[1]
        return g.n('ShaderNodeEmission', Color=g.ramp(z, [(0, srgb('#ffc07a')), (.5, srgb('#f8773a')), (1, srgb('#c93a1c'))]), Strength=.95).outputs[0]
    # the lit cloth of the balloon behind the sail, only seen through the opening
    d = lathe('dawn', [(.001, 0), (.66, 0)], mat('dawn', dawn), 96)
    d.rotation_euler, d.location = (math.pi/2, 0, 0), (.17, 1.2, .12)
    camera((-1.0, -6.3, -1.0), (0, 0, -.02), 80)


def flyaway():
    k = lambda p: ((p[0]-512)/512, -(p[1]-512)/512)
    n, h = 420, 900
    for side, col, amp, folds in (('left', CREAM, .085, 5), ('right', ORANGE, .06, 3.2)):
        e, f_ = (np.array([k(p) for p in c]) for c in marks.FLAP[side])
        t = np.linspace(0, 1, n)[:, None]
        B = np.concatenate([(1-t)**3, 3*(1-t)**2*t, 3*(1-t)*t*t, t**3], 1)
        E_, F_ = B @ e, B @ f_
        q = np.linspace(0, 1, h)**1.7
        P2 = E_[:, None, :]*(1-q[None, :, None]) + F_[:, None, :]*q[None, :, None]
        T, Q = np.meshgrid(t[:, 0], q, indexing='ij')
        w = np.sqrt(Q)
        rim = np.clip((1.05-(np.abs(P2[..., 0])**5.2+np.abs(P2[..., 1])**5.2))/.5, .12, 1)   # flat where it meets the frame
        Y = (-amp*np.sin(w*folds*math.tau+.6)*np.clip(T*1.7, 0.05, 1) - .10*np.exp(-Q*14)*T)*rim
        P = np.stack([P2[..., 0], Y+.012, P2[..., 1]], -1)
        keep = (np.abs(P[..., 0])**5.2 + np.abs(P[..., 2])**5.2) < 1.05
        grid(side, P, np.stack([w*folds, T*4], -1), cloth(side, col, .4), keep)
    pts = []
    for i in range(240):
        an = i/240*math.tau
        c, s_ = math.cos(an), math.sin(an)
        q = (abs(c)**5.2+abs(s_)**5.2)**(-1/5.2)
        pts.append((c*q, 0, s_*q))
    tube('frame', pts, .042, BRASS, True, 8)
    sun((k((640, 726))[0]*1.0+.09, .75, k((640, 726))[1]), 232/512*1.02)
    camera((-1.0, -6.3, -1.0), (0, 0, -.02), 80)


def sky():
    def b(g):
        z = g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Generated')).outputs[2]
        c = g.ramp(z, [(0, srgb('#ffe0b6')), (.01, srgb('#ffe0b6')), (.07, srgb('#a5d3ee')), (.18, srgb('#4a9ce0')), (.38, srgb('#1f68c4')), (1, srgb('#1450a8'))])
        return g.n('ShaderNodeBackground', Color=c, Strength=.85).outputs[0]
    world(b)

    def cloud(g, b):
        haze = g.math('SUBTRACT', 1.0, g.math('POWER', 2.71828, g.math('MULTIPLY', g.n('ShaderNodeCameraData').outputs['View Distance'], -.006)))
        df = g.n('ShaderNodeBsdfDiffuse', Color=srgb('#fffaf2'))
        em = g.n('ShaderNodeEmission', Color=srgb('#b9d2ea'), Strength=.22)
        m = g.n('ShaderNodeAddShader', i0=df.outputs[0], i1=em.outputs[0])
        return g.n('ShaderNodeMixShader', Fac=haze, i1=m.outputs[0], i2=g.n('ShaderNodeEmission', Color=srgb('#ffe2b4'), Strength=.95).outputs[0]).outputs[0]
    N = 420
    xs = np.linspace(-1, 1, N)
    gx, gy = np.meshgrid(np.sign(xs)*np.abs(xs)**1.4*140, 4+300*np.linspace(0, 1, N)**1.8, indexing='ij')

    def puffs(cell, seed):
        r_ = np.random.RandomState(seed)
        J = r_.uniform(.1, .9, (256, 256, 3))
        cx, cy = np.floor(gx/cell).astype(int), np.floor(gy/cell).astype(int)
        o = np.zeros_like(gx)
        for i in (-1, 0, 1):
            for j in (-1, 0, 1):
                q = J[(cx+i) % 256, (cy+j) % 256]
                d2 = ((cx+i+q[..., 0])-gx/cell)**2 + ((cy+j+q[..., 1])-gy/cell)**2
                rad = .55+.45*q[..., 2]
                o = np.maximum(o, rad*np.sqrt(np.clip(1-d2/rad**2, 0, 1)))
        return o
    H = 3.2*puffs(14, 3)+1.6*puffs(6.2, 5)+.75*puffs(2.8, 7)+.36*puffs(1.25, 11)
    P = np.stack([gx, gy, -6.2+H-H.mean()], -1)
    grid('cloud', P, np.zeros((N, N, 2)), mat('cloud', cloud))


sky()
lamp('SUN', (0, 0, 9), (.62, .60, 8.35), 4.6, '#fff0d8', .015)
lamp('SUN', (0, 0, 9), (-.9, .3, 9.2), .7, '#cfe4f0', .6)
{'gores': gores, 'wayout': wayout, 'flyaway': flyaway}[a.shot]()
render(a)
