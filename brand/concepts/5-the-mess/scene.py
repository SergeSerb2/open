"""World 5, The Mess: a heap of junk, lit from the right side, casts the shadow of a calm browser.

Every piece is cut along the light rays. Each wall shape is split into shards, and each shard is projected
from the lamp on to its own tilted plane at its own depth. So the shadow is exact and the heap is chaos.
"""
import sys, os, json
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
from ob import *
from mathutils.geometry import tessellate_polygon

a = args()
ARR = a.shot == 'arrival'
s = reset(a, look='AgX - Medium High Contrast', exposure=0.35, bounces=5)
R = random.Random(11)
flat_world('#0b0d10', 0.35)

L = Vector((0.0, -3.5, 1.30))       # the lamp
CW, CH = 2.40, 1.50                 # the window on the wall
CX, CZ = 0.0, 1.32
PIV = Vector((0, -1.55, 0))         # the turntable axis
heap = link(bpy.data.objects.new('heap', None))
heap.location = PIV

def wall(u, v):                     # UI pixels (1440 x 900) to the wall
    return Vector((CX + (u / 1440 - 0.5) * CW, 0, CZ + (0.5 - v / 900) * CH))

# --- junk materials -----------------------------------------------------------
def card(hexa, corr=True):
    def f(g, b):
        p = g.coord('Object')
        n = g.noise(p, 60, 6, 0.7)
        g.link(g.mix(n, srgb(hexa), srgb(hexa, 0.7)), b.inputs['Base Color'])
        w = g.n('ShaderNodeTexWave', Vector=p, Scale=36, Distortion=0.4).outputs[1]
        g.link(g.bump(w if corr else n, 0.35, 0.003), b.inputs['Normal'])
    return mat('card', f, rough=0.85)
def print_(hexa, ink, scale=26):
    """Offset print: columns of broken lines, like a scrap of a web page or a newspaper."""
    def f(g, b):
        p = g.coord('Object')
        x = g.n('ShaderNodeSeparateXYZ', Vector=p)
        line = g.math('GREATER_THAN', g.math('FRACT', g.math('MULTIPLY', x.outputs[2], scale * 2.2)), 0.45)
        word = g.math('GREATER_THAN', g.noise(g.n('ShaderNodeMapping', Vector=p, Scale=(scale * 1.6, 1, scale * 0.55)).outputs[0], 1.0, 2), 0.44)
        head = g.math('GREATER_THAN', g.noise(p, 3.0, 0), 0.62)
        ink_ = g.math('MAXIMUM', g.math('MULTIPLY', line, word), head)
        g.link(g.mix(g.math('MULTIPLY', ink_, 0.85), srgb(hexa), srgb(ink)), b.inputs['Base Color'])
    return mat('print', f, rough=0.6)
JUNK = [card('#b98a55'), card('#a87843'), card('#c39a68'), print_('#ece4d2', '#26221d'), print_('#ece4d2', '#26221d', 18), print_('#f2c230', '#1d1a16', 12), print_('#e8e4da', '#c8321f', 14),
        print_('#3d8f86', '#f2ecdc', 10), mat('red plastic', color=srgb('#d23a22'), rough=0.25, coat=0.4), mat('teal plastic', color=srgb('#12857c'), rough=0.3), mat('yellow', color=srgb('#f4b51e'), rough=0.35),
        mat('pink', color=srgb('#ef8fa2'), rough=0.5), mat('foil', color=(0.8, 0.8, 0.78, 1), metal=1, rough=0.28), mat('cream', color=srgb('#efe6d3'), rough=0.6), card('#2e5fae', False)]
STEEL = mat('steel', color=(0.75, 0.74, 0.72, 1), metal=1, rough=0.22)
WOODS = [mat('pencil' + h, color=srgb(h), rough=0.35) for h in ('#f0b21f', '#c7331f', '#1d6f62', '#e9e0cc', '#2b57a5', '#e27a9a')]
def acetate(hexa):
    def f(g, b):
        c = srgb(hexa)
        t = g.n('ShaderNodeBsdfTransparent', Color=c)
        gl = g.n('ShaderNodeBsdfGlossy', Color=(1, 1, 1, 1), Roughness=0.08)
        tr = g.n('ShaderNodeBsdfTranslucent', Color=c)
        m = g.n('ShaderNodeMixShader', Fac=0.10, i1=t.outputs[0], i2=tr.outputs[0])
        lp = g.n('ShaderNodeLightPath').outputs['Is Shadow Ray']
        m2 = g.n('ShaderNodeMixShader', Fac=0.10, i1=m.outputs[0], i2=gl.outputs[0])
        return g.n('ShaderNodeMixShader', Fac=lp, i1=m2.outputs[0], i2=t.outputs[0]).outputs[0]
    return mat('acetate', f)
GEL = [acetate(h) for h in ('#ff7a55', '#ff6a45', '#ff8a60')]

# --- shards --------------------------------------------------------------------
def area(p):
    return 0.5 * sum(p[i][0] * p[(i + 1) % len(p)][1] - p[(i + 1) % len(p)][0] * p[i][1] for i in range(len(p)))

def split(poly, n):
    """Cut a convex polygon into about n pieces with random straight cuts."""
    out = [poly]
    while len(out) < n:
        out.sort(key=lambda p: abs(area(p)))
        p = out.pop()
        cx, cy = sum(q[0] for q in p) / len(p), sum(q[1] for q in p) / len(p)
        w = max(q[0] for q in p) - min(q[0] for q in p)
        h = max(q[1] for q in p) - min(q[1] for q in p)
        t = (0 if w < h else math.pi / 2) + R.uniform(-0.5, 0.5)
        nx, ny = -math.sin(t), math.cos(t)
        o = nx * (cx + R.uniform(-.12, .12) * w) + ny * (cy + R.uniform(-.12, .12) * h)
        A, B = [], []
        for i in range(len(p)):
            q, r = p[i], p[(i + 1) % len(p)]
            dq, dr = nx * q[0] + ny * q[1] - o, nx * r[0] + ny * r[1] - o
            (A if dq >= 0 else B).append(q)
            if dq * dr < 0:
                k = dq / (dq - dr)
                m = (q[0] + (r[0] - q[0]) * k, q[1] + (r[1] - q[1]) * k)
                A.append(m)
                B.append(m)
        out += [A, B] if len(A) > 2 and len(B) > 2 else [p]
    return out

FALL = []
ZONE = ['']
def shard(poly, m, k=None, tilt=0.9, thick=0.004, name='shard'):
    """poly in UI pixels. k is the distance from the lamp, 0 to 1 (1 is the wall)."""
    k = k or R.uniform(0.46, 0.84)
    pts = [wall(*p) for p in poly]
    c = sum(pts, Vector()) / len(pts)
    ctr = L + (c - L) * k
    view = (c - L).normalized()
    n = (view + Vector((R.gauss(0, tilt), R.gauss(0, tilt * 0.4), R.gauss(0, tilt)))).normalized()
    if abs(n.dot(view)) < 0.38:
        n = (n + view * 0.7).normalized()
    v = []
    for p in pts:
        d = p - L
        v.append(L + d * ((ctr - L).dot(n) / d.dot(n)))
    off = n * thick
    w = [q - ctr for q in v] + [q - ctr + off for q in v]
    N = len(v)
    tri = tessellate_polygon([[Vector(p) for p in v]])
    f = [t for t in tri] + [tuple(i + N for i in reversed(t)) for t in tri] + [(i, (i + 1) % N, (i + 1) % N + N, i + N) for i in range(N)]
    ob = mesh(name, w, f, m)
    ob.location = ctr - PIV
    ob.parent = heap
    FALL.append((ob, ZONE[0]))
    return ob, ctr

anchors = []
def shape(poly, n, mats, **kw):
    for q in split(poly, n):
        c = [(x, y) for x, y in q]
        _, ctr = shard(c, R.choice(mats), **kw)
        anchors.append(ctr)

def rr(x, y, w, h, r, n=5):
    return rounded(w, h, r, n, x + w / 2, y + h / 2)

# sidebar: colored film, so the shadow is in the person's color
ZONE[0] = 'side'
shape(rr(0, 0, 286, 900, 20), 13, GEL, tilt=0.55, thick=0.001)
# window outline: one long red cable, bent in depth, that lands on a clean rounded frame
def rayline(pts, kfun, rad, m, cyclic=False):
    out, rs = [], []
    for i, p in enumerate(pts):
        k = kfun(i / len(pts))
        out.append(L + (wall(*p) - L) * k - PIV)
        rs.append(k)
    o = tube('cable', out, rad, m, cyclic, radii=rs)
    o.parent = heap
    return o
def dense(ring, step=12):
    out = []
    for i in range(len(ring)):
        p, q = ring[i], ring[(i + 1) % len(ring)]
        n = max(1, int(math.dist(p, q) / step))
        out += [(p[0] + (q[0] - p[0]) * j / n, p[1] + (q[1] - p[1]) * j / n) for j in range(n)]
    return out
CABLE = mat('cable', color=srgb('#d8301c'), rough=0.35)
rayline(dense(rr(4, 4, 1432, 892, 20)), lambda t: (0.86 + 0.05 * math.sin(t * 6.28 * 3)) if ARR else 0.60 + 0.15 * math.sin(t * 6.28 * 3) + 0.07 * math.sin(t * 6.28 * 11 + 1), 0.0095, CABLE, True)
# Essentials: eight little objects
for i in range(8):
    x, y = 20 + (i % 4) * 64, 107 + (i // 4) * 53
    shape(rr(x, y, 56, 46, 12), 1, JUNK, tilt=0.8, thick=0.02, k=R.uniform(0.38, 0.72))
shape(rr(20, 59, 250, 36, 12), 2, JUNK, tilt=0.6)
rows = [(253, 20, 140), (293, 20, 96), (333, 44, 124), (373, 44, 150), (435, 20, 118), (475, 12, 262), (515, 20, 132), (555, 20, 166)]
STICKS = []
def stick(x, y, w, h, m=None, k0=None, k1=None):
    """A pencil, ruler or straw that lands on one line of text."""
    k0, k1 = k0 or R.uniform(0.38, 0.76), k1 or R.uniform(0.38, 0.76)
    A, B = wall(x + h / 2, y + h / 2), wall(x + w - h / 2, y + h / 2)
    r = h / 1440 * CW / 2
    P, Q = L + (A - L) * k0 - PIV, L + (B - L) * k1 - PIV
    o = tube('stick', [P, P + (Q - P) * 0.965, P + (Q - P) * 0.985, Q], 1.0, m or R.choice(WOODS), res=2, radii=[r * k0, r * k1, r * k1 * 0.9, r * k1 * 0.25] if m is None else [r * k0, r * k1, r * k1, r * k1])
    o.parent = heap
    FALL.append((o, 'line' if x > 600 else 'side'))
    anchors.append((P + Q) / 2 + PIV)
for y, x, w in rows:
    if w > 200:
        shape(rr(x, y, w, 37, 12), 2, JUNK, tilt=0.7)
    else:
        stick(x + 14, y + 10, w, 15)
shape(rr(20, 868, 24, 10, 5), 1, JUNK)
for x in (62, 86):
    shape(rr(x, 868, 10, 10, 5), 1, JUNK)

# headline: real letters, each one broken off at its own depth
def glyphs(body, x, y, size):
    ob = text(body, 'SairaStencilOne.ttf', size)
    ob.data.resolution_u = 3
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    bpy.data.objects.remove(ob)
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.01)
    seen = set()
    for f0 in bm.faces:
        if f0 in seen:
            continue
        isl, st = [], [f0]
        seen.add(f0)
        while st:
            f = st.pop()
            isl.append(f)
            for e in f.edges:
                for g in e.link_faces:
                    if g not in seen:
                        seen.add(g)
                        st.append(g)
        vs = list({v for f in isl for v in f.verts})
        ix = {v: i for i, v in enumerate(vs)}
        pts = [wall(x + v.co.x, y - v.co.y) for v in vs]
        k = R.uniform(0.48, 0.84)
        c = sum(pts, Vector()) / len(pts)
        ctr = L + (c - L) * k
        view = (c - L).normalized()
        n = (view + Vector((R.gauss(0, .6), 0, R.gauss(0, .6)))).normalized()
        q = [L + (p - L) * ((ctr - L).dot(n) / (p - L).dot(n)) - ctr for p in pts]
        N, off = len(q), n * 0.012
        faces = [tuple(ix[v] for v in f.verts) for f in isl]
        rim = [(ix[e.verts[0]], ix[e.verts[1]]) for f in isl for e in f.edges if len(e.link_faces) == 1]
        o = mesh('glyph', q + [p + off for p in q], faces + [tuple(i + N for i in reversed(f)) for f in faces] + [(i, j, j + N, i + N) for i, j in rim], R.choice(JUNK[5:]))
        o.location = ctr - PIV
        o.parent = heap
        FALL.append((o, 'head'))
        anchors.append(ctr)
rayline(dense(rounded(66, 66, 33, 10, 1384, 74), 6), lambda t: 0.62, 0.0075, mat('tape', color=srgb('#e8b23c'), rough=0.3, coat=0.4), True)   # a roll of tape casts the mark
glyphs('NOTHING', 332, 245, 176)
glyphs('IS ON FIRE', 332, 400, 176)
# text lines
for i, w in enumerate((400, 372, 410, 210)):
    stick(934, 470 + i * 38, w, 13, STEEL if i == 1 else None)
for i, w in enumerate((386, 408, 260)):
    stick(934, 652 + i * 38, w, 13)
# the picture block hides the big junk
ZONE[0] = 'pic'
shape(rr(329, 452, 560, 330, 10, 3), 24, JUNK, tilt=0.8, thick=0.006)

def inside(u, v, k, r):
    """Put a real object of radius r on the ray through UI pixel (u, v)."""
    return L + (wall(u, v) - L) * k - PIV
def put(ob, u, v, k, sc=1.0):
    ob.location = inside(u, v, k, 0)
    ob.rotation_euler = [R.uniform(0, 6.28) for _ in range(3)]
    ob.scale = (sc,) * 3
    ob.parent = heap
    FALL.append((ob, 'pic'))
    anchors.append(ob.location + PIV)
def mug(m):
    return lathe('mug', [(0.001, -0.045), (0.036, -0.045), (0.04, -0.03), (0.04, 0.045), (0.036, 0.045), (0.035, -0.036), (0.001, -0.038)], m, 40)
def can(m):
    return lathe('can', [(0.001, -0.06), (0.026, -0.06), (0.033, -0.052), (0.033, 0.046), (0.027, 0.058), (0.026, 0.056), (0.001, 0.054)], m, 40)
def crumple(m, sz=0.055):
    """A paper ball: few, flat, sharp facets."""
    ob = lathe('paper', [(max(0.001, math.sin(math.pi * j / 9)), -math.cos(math.pi * j / 9)) for j in range(10)], m, 13)
    for v in ob.data.vertices:
        d = v.co.normalized()
        v.co = (d + Vector((R.uniform(-.2, .2), R.uniform(-.2, .2), R.uniform(-.2, .2)))) * sz * R.uniform(0.72, 1.08)
    ob.data.polygons.foreach_set('use_smooth', [False] * len(ob.data.polygons))
    sub = ob.modifiers.new('sub', 'SUBSURF')
    sub.subdivision_type, sub.levels, sub.render_levels = 'SIMPLE', 2, 2
    tx = bpy.data.textures.new('crease', 'VORONOI')
    tx.noise_scale = 0.022
    dp = ob.modifiers.new('crease', 'DISPLACE')
    dp.texture, dp.strength = tx, 0.016
    return ob
def spring(m):
    return tube('spring', [(0.022 * math.cos(i * 0.5), 0.022 * math.sin(i * 0.5), i * 0.0009 - 0.05) for i in range(112)], 0.0022, m, res=2)
def key(m):
    o = extrude('key', rounded(0.034, 0.034, 0.017, 8), 0.004, m, [rounded(0.012, 0.012, 0.006, 6, 0, 0.004)], bev=0.0006)
    o2 = extrude('blade', [(-0.005, -0.015), (0.005, -0.015), (0.005, -0.06), (0.011, -0.062), (0.011, -0.068), (0.005, -0.068), (0.005, -0.078), (-0.005, -0.078)], 0.003, m)
    o2.parent, o2.rotation_euler = o, (0, 0, 0)
    return o
def duck():
    m = mat('duck', color=srgb('#ffc21a'), rough=0.25, coat=0.5)
    o = lathe('duck', [(0.001, -1), (0.6, -0.85), (0.95, -0.3), (1, 0.1), (0.75, 0.6), (0.3, 0.85), (0.001, 0.9)], m, 32)
    o.data.transform(Matrix.Diagonal((0.05, 0.036, 0.03, 1)))
    h = lathe('duckhead', [(max(0.001, math.sin(math.pi * j / 14)), -math.cos(math.pi * j / 14)) for j in range(15)], m, 24)
    h.scale, h.location, h.parent = (0.025,) * 3, (0.03, 0, 0.042), o
    b = lathe('beak', [(0.001, -1), (1, -0.4), (0.001, 1)], mat('beak', color=srgb('#f0641e'), rough=0.4), 16)
    b.scale, b.location, b.parent = (0.012, 0.014, 0.004), (0.056, 0, 0.04), o
    return o
put(mug(mat('mug', color=srgb('#e9e2d2'), rough=0.25, coat=0.5)), 470, 560, 0.44)
put(mug(mat('mug2', color=srgb('#1d6f62'), rough=0.25, coat=0.5)), 780, 690, 0.60)
put(can(mat('can', lambda g, b: g.link(g.ramp(g.n('ShaderNodeSeparateXYZ', Vector=g.coord('Object')).outputs[2], [(0.0, srgb('#d23a22')), (0.005, srgb('#f3ead6')), (0.02, srgb('#d23a22'))], 'CONSTANT'), b.inputs['Base Color']), metal=0.7, rough=0.3)), 640, 560, 0.50)
put(can(STEEL), 420, 700, 0.70)
put(crumple(mat('receipt', color=srgb('#f4f0e6'), rough=0.8)), 560, 690, 0.46)
put(crumple(print_('#f2c230', '#1d1a16', 30)), 800, 540, 0.68)
put(crumple(mat('receipt2', color=srgb('#ef8fa2'), rough=0.8)), 690, 700, 0.75, 0.9)
put(duck(), 560, 610, 0.72, 1.15)
put(spring(STEEL), 700, 640, 0.42)
for u, v, k in ((500, 480, 0.55), (840, 620, 0.40), (150, 516, 0.5)):
    put(key(M := mat('keybrass', color=srgb('#e8a93c'), metal=1, rough=0.25)), u, v, k, 0.8)

if ARR:
    keep = []
    for (ob, zone), c in zip(FALL, anchors):
        if zone == 'line':
            keep.append(c)
            continue
        d = R.uniform(0.62, 1.25)
        ob.location.z -= d
        ob.location += Vector((R.gauss(0, 0.05), R.gauss(0, 0.05), 0))
        ob.rotation_euler = [ob.rotation_euler[i] + R.gauss(0, 0.9) for i in range(3)]
        ob.visible_shadow = zone != 'side'
    anchors = keep

# one quiet line of type, from a stencil close to the lamp
def caption(body, u, v, size):
    ob = text(body, 'SairaStencilOne.ttf', size, align='CENTER', track=1.06)
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    bpy.data.objects.remove(ob)
    for q in me.vertices:
        q.co = L + (wall(u + q.co.x, v - q.co.y) - L) * 0.42
    o = link(bpy.data.objects.new('caption', me), mat('black card', color=(0.01, 0.01, 0.01, 1), rough=0.9))
    o.visible_camera = o.visible_glossy = False
if a.shot in ('signature', 'motion'):
    caption('214 TABS. TURN THE MESS UNTIL IT IS QUIET.', 720, 990, 58)

# threads up to the turning disc
THR = mat('thread', color=srgb('#d8cbb0'), rough=0.6, emit=srgb('#d8cbb0'), emit_k=0.03)
for c in anchors:
    top = Vector((PIV.x + (c.x - PIV.x) * 0.55, PIV.y + (c.y - PIV.y) * 0.55, 2.78))
    t = tube('thread', [c - PIV, top - PIV], 0.0005, THR, res=1)
    t.parent = heap
    t.visible_shadow = False
disc = lathe('disc', [(0.001, 2.78), (0.62, 2.78), (0.62, 2.80), (0.001, 2.80)], mat('disc', color=srgb('#3a2417'), rough=0.5), 64)
disc.parent = heap
tube('pole', [PIV + Vector((0, 0, 2.79)), PIV + Vector((0, 0, 4))], 0.012, STEEL)

# --- the pile -------------------------------------------------------------------
def pile():
    P = random.Random(5)
    kinds = []
    pap = [mat('paper' + h, color=srgb(h), rough=0.85) for h in ('#efe8d8', '#e7dcc4', '#f1c53a', '#e58d9c', '#8fb7b0')] + [print_('#ece4d2', '#26221d', 20), print_('#f0ead9', '#c8321f', 16), print_('#e4d9c0', '#1d3f7a', 13)]
    for i in range(16):
        kinds.append((crumple(pap[i % len(pap)], P.uniform(0.05, 0.085)), 6))
    for h in ('#b98a55', '#a87843', '#c39a68', '#96683a'):
        kinds.append((box('carton', (P.uniform(.16, .30), P.uniform(.12, .2), P.uniform(.08, .16)), (0, 0, 0), card(h), bev=0.003), 5))
    for h, k in (('#2b57a5', '#f0e8d6'), ('#c7331f', '#f4e6c4'), ('#1d6f62', '#f2e2b8'), ('#e8b02a', '#2a1c10'), ('#e9e0cc', '#8c2f1d')):
        kinds.append((box('book', (0.15, 0.21, P.uniform(.015, .04)), (0, 0, 0), print_(h, k, 6), bev=0.002), 6))
        kinds.append((box('photo', (0.10, 0.12, 0.0025), (0, 0, 0), print_(k, h, 9)), 9))
    for i in range(6):
        kinds.append((box('flat', (P.uniform(.12, .26), P.uniform(.1, .2), 0.003), (0, 0, 0), JUNK[i]), 9))
    kinds.append((can(mat('canr', color=srgb('#d23a22'), metal=0.6, rough=0.3)), 7))
    kinds.append((can(mat('cant', color=srgb('#12857c'), metal=0.6, rough=0.3)), 6))
    kinds.append((can(STEEL), 5))
    kinds.append((mug(mat('mugw', color=srgb('#ece5d6'), rough=0.25, coat=0.5)), 5))
    kinds.append((mug(mat('mugb', color=srgb('#2b57a5'), rough=0.25, coat=0.5)), 4))
    y = mat('duck', color=srgb('#ffc21a'), rough=0.25, coat=0.5)
    dk = duck()
    kinds.append((dk, 5))
    kinds.append((lathe('ball', [(max(1e-3, 0.045 * math.sin(math.pi * j / 20)), -0.045 * math.cos(math.pi * j / 20)) for j in range(21)], mat('ball', color=srgb('#e2532f'), rough=0.4), 32), 6))
    kinds.append((lathe('reel', [(0.02, -.012), (0.055, -.012), (0.055, .012), (0.02, .012), (0.02, -.012)], mat('tape', color=srgb('#d8b07a'), rough=0.3, coat=0.3), 40), 7))
    for h in ('#1c1b1a', '#2b57a5', '#d23a22', '#12857c', '#f4b51e', '#e9e0cc'):
        o = box('floppy', (0.09, 0.094, 0.0035), (0, 0, 0), mat('fl' + h, color=srgb(h), rough=0.35), bev=0.001)
        for q in (box('label', (0.07, 0.052, 0.0039), (0, -0.018, 0), print_('#f0ead9', '#26221d', 24)), box('slider', (0.05, 0.03, 0.0043), (0.004, 0.031, 0), STEEL)):
            q.parent = o
        kinds.append((o, 7))
    cd = mat('cd', lambda g, b: g.link(g.ramp(g.math('FRACT', g.math('MULTIPLY', g.n('ShaderNodeLayerWeight', Blend=0.4).outputs[1], 2.2)), [(0, srgb('#f0b8b0')), (0.33, srgb('#f3ecb0')), (0.66, srgb('#a8e0cc')), (1, srgb('#a9c4ea'))]), b.inputs['Base Color']), metal=1, rough=0.12)
    kinds.append((lathe('cd', [(0.0075, -.0007), (0.06, -.0007), (0.06, .0007), (0.0075, .0007), (0.0075, -.0007)], cd, 64), 16))
    kb = box('keyboard', (0.36, 0.13, 0.018), (0, 0, 0), mat('beige', color=srgb('#d9cfb8'), rough=0.5), bev=0.004)
    kc = mat('keycap', color=srgb('#efe8d6'), rough=0.45)
    for a_ in range(15):
        for b_ in range(5):
            q = box('cap', (0.019, 0.019, 0.011), (-0.156 + a_ * 0.0222, -0.046 + b_ * 0.0222, 0.013), kc if R.random() > .12 else JUNK[8], bev=0.002, seg=1)
            q.parent = kb
    kinds.append((kb, 3))
    ms = lathe('mouse', [(max(1e-3, math.sin(math.pi * j / 16)), -math.cos(math.pi * j / 16)) for j in range(17)], mat('beige2', color=srgb('#e2d8c2'), rough=0.4), 32)
    ms.data.transform(Matrix.Diagonal((0.03, 0.052, 0.019, 1)))
    kinds.append((ms, 4))
    obs = []
    for src, n in kinds:
        for _ in range(n):
            o = src.copy()
            s.collection.objects.link(o)
            for ch in src.children:
                c = ch.copy()
                s.collection.objects.link(c)
                c.parent = o
            obs.append(o)
        for ch in src.children:
            bpy.data.objects.remove(ch)
        bpy.data.objects.remove(src)
    P.shuffle(obs)
    for o in obs:
        o.scale = [P.uniform(1.15, 1.6)] * 3
    return obs
PILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pile.json')
junk = pile()
if a.shot == 'sim':
    bpy.ops.rigidbody.world_add()
    s.rigidbody_world.point_cache.frame_end = 420
    P = random.Random(8)
    def rb(o, kind, shape):
        bpy.context.view_layer.objects.active = o
        o.select_set(True)
        bpy.ops.rigidbody.object_add(type=kind)
        o.rigid_body.mass = 0.2
        o.rigid_body.collision_shape, o.rigid_body.friction, o.rigid_body.restitution = shape, 1.0, 0.0
        o.rigid_body.use_margin, o.rigid_body.collision_margin = True, 0.001
        o.rigid_body.linear_damping, o.rigid_body.angular_damping = 0.2, 0.75
        o.select_set(False)
    fl = box('simfloor', (12, 12, 0.4), (0, -3, -0.2))
    rb(fl, 'PASSIVE', 'BOX')
    rb(box('simwall', (12, 0.4, 6), (0, 0.2, 3)), 'PASSIVE', 'BOX')
    for i, o in enumerate(junk):
        q = i / len(junk)
        o.location = (PIV.x + P.gauss(0, 0.26), PIV.y + 0.1 + P.gauss(0, 0.20), 0.15 + q * 7.5)
        o.rotation_euler = [P.uniform(0, 6.28) for _ in range(3)]
        rb(o, 'ACTIVE', 'CONVEX_HULL')
    for f in range(1, 420):
        s.frame_set(f)
    dg = bpy.context.evaluated_depsgraph_get()
    json.dump([[round(v, 4) for row in o.evaluated_get(dg).matrix_world for v in row] for o in junk], open(PILE, 'w'))
    print('STILL sim', len(junk), 'top', max(o.evaluated_get(dg).matrix_world.translation.z for o in junk))
    sys.exit(0)
for o, mw in zip(junk, json.load(open(PILE))):
    o.matrix_world = Matrix([mw[i:i + 4] for i in (0, 4, 8, 12)])

# --- the room --------------------------------------------------------------------
def lime(g, b):
    p = g.coord('Object')
    n = g.noise(p, 1.4, 8, 0.62)
    f = g.noise(p, 34, 8, 0.7)
    base = g.mix(n, srgb('#efe4cd'), srgb('#dccdb0'))
    g.link(g.bump(g.math('ADD', g.math('MULTIPLY', n, 0.6), g.math('MULTIPLY', f, 0.12)), 0.35, 0.02), b.inputs['Normal'])
    if ARR:
        # the shadow develops into the window, from the left
        uv = g.n('ShaderNodeMapping', Vector=p, Location=(0.5 - CX / CW, 0, 0.5 - CZ / CH), Scale=(1 / CW, 1, 1 / CH)).outputs[0]
        q = g.n('ShaderNodeSeparateXYZ', Vector=uv)
        vec = g.n('ShaderNodeCombineXYZ', X=q.outputs[0], Y=q.outputs[2]).outputs[0]
        t = g.n('ShaderNodeTexImage', dict(image=image('ui-5-full.png'), extension='CLIP'), Vector=vec)
        edge = g.math('ADD', q.outputs[0], g.math('MULTIPLY', g.math('SUBTRACT', g.noise(p, 2.6, 7, 0.65), 0.5), 0.55))
        edge = g.math('ADD', edge, g.math('MULTIPLY', g.math('SUBTRACT', 0.5, q.outputs[2]), 0.30))
        dev = g.ramp(edge, [(0.60, (1, 1, 1)), (0.72, (0, 0, 0))], 'EASE')
        k = g.math('MULTIPLY', dev, t.outputs[1])
        g.link(g.mix(k, base, g.mix(0.12, t.outputs[0], base, 'MULTIPLY')), b.inputs['Base Color'])
        g.link(t.outputs[0], b.inputs['Emission Color'])
        g.link(g.math('MULTIPLY', k, 0.42), b.inputs['Emission Strength'])
    else:
        g.link(base, b.inputs['Base Color'])
mesh('wall', [(-6, 0, -0.1), (6, 0, -0.1), (6, 0, 5), (-6, 0, 5)], [(0, 1, 2, 3)], mat('wall', lime, rough=0.9))
def boards(g, b):
    p = g.coord('Object')
    x = g.n('ShaderNodeSeparateXYZ', Vector=p).outputs[0]
    i = g.math('FLOOR', g.math('MULTIPLY', x, 6.5))
    gap = g.math('LESS_THAN', g.math('FRACT', g.math('MULTIPLY', x, 6.5)), 0.025)
    off = g.n('ShaderNodeCombineXYZ', X=g.math('MULTIPLY', i, 3.7), Y=g.math('MULTIPLY', i, 9.1)).outputs[0]
    gr = g.noise(g.n('ShaderNodeMapping', Vector=g.n('ShaderNodeVectorMath', dict(operation='ADD'), i0=p, i1=off).outputs[0], Scale=(14, 0.8, 1)).outputs[0], 2.2, 8, 0.65, 0.6)
    g.link(g.mix(gap, g.mix(gr, srgb('#6b4226'), srgb('#2b170c')), (0, 0, 0, 1)), b.inputs['Base Color'])
    g.link(g.math('ADD', 0.28, g.math('MULTIPLY', gr, 0.3)), b.inputs['Roughness'])
    g.link(g.bump(g.math('SUBTRACT', g.math('MULTIPLY', gr, 0.2), gap), 0.5, 0.01), b.inputs['Normal'])
mesh('floor', [(-6, -9, 0), (6, -9, 0), (6, 0, 0), (-6, 0, 0)], [(0, 1, 2, 3)], mat('floor', boards))
box('skirting', (12, 0.02, 0.12), (0, -0.01, 0.06), mat('skirt', color=srgb('#d8c9ab'), rough=0.5), bev=0.004)

# --- the lamp ----------------------------------------------------------------------
bulb = lamp('SPOT', L, (CX, 0, CZ), 430, '#ffe0b6', 0.0045)
bulb.data.spot_size, bulb.data.spot_blend = math.radians(60), 0.25
hous = link(bpy.data.objects.new('lampbody', None))
hous.location = L
aim(hous, (CX, 0, CZ))
RED = mat('lamp enamel', color=srgb('#c22a17'), rough=0.22, coat=0.6)
sh = lathe('shade', [(0.075, -0.05), (0.078, -0.045), (0.074, 0.03), (0.055, 0.10), (0.03, 0.13), (0.022, 0.17), (0.001, 0.172)], RED, 64)
sh.parent = hous
inn = lathe('shadein', [(0.073, -0.048), (0.070, 0.03), (0.05, 0.095), (0.001, 0.10)], mat('inner', color=srgb('#fff4dd'), rough=0.4, emit=srgb('#ffc987'), emit_k=9), 64)
inn.parent = hous
for o in (sh, inn):
    o.visible_shadow = False
BR = mat('brass', color=srgb('#d9a441'), metal=1, rough=0.25)
back = L + (L - Vector((CX, 0, CZ))).normalized() * 0.16
tube('arm', [back, Vector((0.10, -4.05, 0.92)), Vector((0.02, -3.98, 0.02))], 0.009, BR)
lathe('foot', [(0.001, 0.0), (0.14, 0.0), (0.14, 0.02), (0.12, 0.032), (0.001, 0.034)], RED, 64).location = (0.02, -3.98, 0)

if ARR:
    lamp('AREA', (2.6, -4.6, 2.8), (0, -1.5, 1.2), 9, '#8fb4d8', 1.4)
    camera((0.55, -3.55, 1.40), (0.03, 0, 1.17), 38, focus=(0, 0, 1.3), fstop=2.0)
else:
    lamp('AREA', (3.2, -1.4, 2.9), (0, -1.6, 1.3), 16, '#9cc0e0', 1.2)
    lamp('AREA', (1.3, -5.2, 2.4), L, 7, '#ffd9b0', 0.5)
    camera((3.25, -4.5, 1.5), (-0.24, -1.35, 1.0), 25, focus=(0.2, -1.4, 1.2), fstop=6.3)

# dust in the beam
def dust(g):
    return g.n('ShaderNodeVolumeScatter', Color=(1, 0.95, 0.88, 1), Density=0.035, Anisotropy=0.45).outputs[0]
vm = bpy.data.materials.new('dust')
vm.use_nodes = True
vm.node_tree.nodes.clear()
vm.node_tree.nodes.new('ShaderNodeOutputMaterial')
vg = G(vm.node_tree)
vg.out(dust(vg), 'Volume')
if not ARR:
    box('air', (11.9, 8.8, 4.8), (0, -4.42, 2.42), vm)
    s.cycles.volume_bounces = 0

def update(f):
    t = max(0.0, min(1.0, (f - 8) / 132))
    k = 1 - (1 - t) ** 3.2
    over = 0.045 * math.sin((t - 0.72) / 0.28 * math.pi) if t > 0.72 else 0
    heap.rotation_euler[2] = math.radians(196) * (1 - k) - over * (1 - t) * 3
    m = smooth(f / 180)
    camera((3.25 - 0.45 * m, -4.5, 1.5 - 0.05 * m), (-0.24 + 0.1 * m, -1.35 + 0.1 * m, 1.0), 25, focus=(0.2, -1.4, 1.2), fstop=6.3)
render(a, update)
