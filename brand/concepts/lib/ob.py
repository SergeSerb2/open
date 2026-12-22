"""Shared helpers for the five concept scenes. Blender 5.2, Cycles."""
import bpy, sys, os, math, random, argparse, time
from mathutils import Vector, Matrix, Euler, noise

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.environ.get('OB_ASSETS', os.path.join(ROOT, 'assets'))  # fonts and UI plates, not committed


def args():
    p = argparse.ArgumentParser()
    p.add_argument('--shot', default='signature')
    p.add_argument('--res', default='960x540')
    p.add_argument('--spp', type=int, default=48)
    p.add_argument('--out', default='/tmp/ob.png')
    p.add_argument('--frames', default='')  # start:end:step for the motion test
    return p.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])


def reset(a, look='AgX - Medium High Contrast', exposure=0.0, bounces=8, view='AgX'):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene
    s.render.engine = 'CYCLES'
    c = s.cycles
    prefs = bpy.context.preferences.addons['cycles'].preferences
    try:
        prefs.compute_device_type = 'METAL'
        prefs.get_devices()
        for d in prefs.devices:
            d.use = d.type == 'METAL'
        c.device = 'GPU'
    except TypeError:
        c.device = 'CPU'
    c.samples = a.spp
    c.use_adaptive_sampling = True
    c.adaptive_threshold = 0.015
    c.use_denoising = True
    c.denoiser = 'OPENIMAGEDENOISE'
    c.denoising_input_passes = 'RGB_ALBEDO_NORMAL'
    c.denoising_use_gpu = c.device == 'GPU'
    c.max_bounces = bounces
    c.transparent_max_bounces = 24
    c.sample_clamp_indirect = 6
    c.caustics_reflective = False
    c.caustics_refractive = False
    w, h = a.res.split('x')
    s.render.resolution_x, s.render.resolution_y, s.render.resolution_percentage = int(w), int(h), 100
    s.render.image_settings.file_format = 'PNG'
    s.render.image_settings.color_mode = 'RGB'
    s.render.fps = 30
    s.view_settings.view_transform = view
    if view == 'AgX':
        s.view_settings.look = look
    s.view_settings.exposure = exposure
    s.render.use_persistent_data = True
    return s


def render(a, update=None):
    s = bpy.context.scene
    if a.frames:
        f0, f1, st = (list(map(int, a.frames.split(':'))) + [1])[:3]
        for f in range(f0, f1, st):
            path = os.path.join(a.out, 'f%04d.png' % f)
            if os.path.exists(path):
                continue
            t = time.time()
            s.frame_set(f)
            update(f)
            s.render.filepath = path
            bpy.ops.render.render(write_still=True)
            print('FRAME', f, round(time.time() - t, 1), flush=True)
    else:
        t = time.time()
        s.render.filepath = a.out
        bpy.ops.render.render(write_still=True)
        print('STILL', a.shot, round(time.time() - t, 1), flush=True)


def srgb(h, k=1.0):
    h = h.lstrip('#')
    v = [int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    v = [(x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4) * k for x in v]
    return (*v, 1.0)


# --- node graph sugar -------------------------------------------------------
class G:
    """Tiny builder: g.n('ShaderNodeX', input=value_or_socket, prop=...)"""
    def __init__(self, tree):
        self.t = tree

    def n(self, kind, props=None, **inputs):
        node = self.t.nodes.new(kind)
        for k, v in (props or {}).items():
            setattr(node, k, v)
        for k, v in inputs.items():
            key = int(k[1:]) if k[0] == 'i' and k[1:].isdigit() else k.replace('_', ' ')
            sock = node.inputs[key]
            if hasattr(v, 'is_output'):
                self.t.links.new(v, sock)
            else:
                sock.default_value = v
        return node

    def link(self, a, b):
        self.t.links.new(a, b)

    def math(self, op, a, b=0.0, clamp=False):
        return self.n('ShaderNodeMath', dict(operation=op, use_clamp=clamp), i0=a, i1=b).outputs[0]

    def ramp(self, fac, stops, interp='LINEAR'):
        r = self.n('ShaderNodeValToRGB', Fac=fac)
        e = r.color_ramp
        e.interpolation = interp
        while len(e.elements) < len(stops):
            e.elements.new(0.5)
        for el, (p, c) in zip(e.elements, stops):
            el.position = p
            el.color = c if len(c) == 4 else (*c, 1)
        return r.outputs[0]

    def mix(self, f, a, b, blend='MIX'):
        m = self.n('ShaderNodeMix', dict(data_type='RGBA', blend_type=blend, clamp_factor=True))
        for sock, v in ((m.inputs[0], f), (m.inputs[6], a), (m.inputs[7], b)):
            if hasattr(v, 'is_output'):
                self.link(v, sock)
            else:
                sock.default_value = v
        return m.outputs[2]

    def noise(self, vec, scale, detail=4, rough=0.55, dist=0.0):
        return self.n('ShaderNodeTexNoise', Vector=vec, Scale=scale, Detail=detail, Roughness=rough, Distortion=dist).outputs[0]

    def bump(self, height, strength, distance=0.02, normal=None):
        k = dict(Height=height, Strength=strength, Distance=distance)
        if normal:
            k['Normal'] = normal
        return self.n('ShaderNodeBump', **k).outputs[0]

    def coord(self, which='Object'):
        return self.n('ShaderNodeTexCoord').outputs[which]

    def out(self, shader, socket='Surface'):
        o = next((x for x in self.t.nodes if x.type in ('OUTPUT_MATERIAL', 'OUTPUT_WORLD')), None)
        self.link(shader, o.inputs[socket])


def mat(name, build=None, **p):
    """Principled material. build(g, bsdf) may add texture."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    t = m.node_tree
    t.nodes.clear()
    t.nodes.new('ShaderNodeOutputMaterial')
    g = G(t)
    b = g.n('ShaderNodeBsdfPrincipled')
    names = dict(color='Base Color', rough='Roughness', metal='Metallic', spec='Specular IOR Level', trans='Transmission Weight',
                 ior='IOR', coat='Coat Weight', coat_rough='Coat Roughness', sss='Subsurface Weight', sss_radius='Subsurface Radius',
                 sss_scale='Subsurface Scale', sheen='Sheen Weight', emit='Emission Color', emit_k='Emission Strength', alpha='Alpha', aniso='Anisotropic')
    for k, v in p.items():
        b.inputs[names[k]].default_value = v
    g.out(b.outputs[0])
    if build:
        r = build(g, b)
        if r is not None:
            g.out(r)
    return m


def image(path, **kw):
    img = bpy.data.images.load(path if os.path.isabs(path) else os.path.join(ASSETS, path), check_existing=True)
    return img


# --- objects ----------------------------------------------------------------
def link(ob, m=None, smooth=False, coll=None):
    (coll or bpy.context.scene.collection).objects.link(ob)
    if m:
        ob.data.materials.append(m)
    if smooth and ob.type == 'MESH':
        ob.data.polygons.foreach_set('use_smooth', [True] * len(ob.data.polygons))
    return ob


def mesh(name, verts, faces, m=None, smooth=False, uvs=None, coll=None):
    d = bpy.data.meshes.new(name)
    d.from_pydata(verts, [], faces)
    if uvs:
        l = d.uv_layers.new(name='UV')
        for poly in d.polygons:
            for li in poly.loop_indices:
                l.data[li].uv = uvs[d.loops[li].vertex_index]
    d.update()
    return link(bpy.data.objects.new(name, d), m, smooth, coll)


def bevel(ob, w, seg=3, angle=0.6):
    b = ob.modifiers.new('bevel', 'BEVEL')
    b.width, b.segments, b.limit_method, b.angle_limit = w, seg, 'ANGLE', angle
    b.harden_normals = False
    return ob


def box(name, size, loc, m=None, rot=(0, 0, 0), bev=0.0, seg=3, coll=None):
    x, y, z = (v / 2 for v in size)
    v = [(-x, -y, -z), (x, -y, -z), (x, y, -z), (-x, y, -z), (-x, -y, z), (x, -y, z), (x, y, z), (-x, y, z)]
    f = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
    ob = mesh(name, v, f, m, coll=coll)
    ob.location, ob.rotation_euler = loc, rot
    if bev:
        bevel(ob, bev, seg)
        ob.data.polygons.foreach_set('use_smooth', [True] * len(ob.data.polygons))
    return ob


def lathe(name, profile, m=None, seg=96, axis='Z', cap=True, coll=None):
    """Revolve (radius, height) pairs."""
    v, f = [], []
    n = len(profile)
    for i in range(seg):
        a = 2 * math.pi * i / seg
        for r, h in profile:
            p = (r * math.cos(a), r * math.sin(a), h)
            v.append(p if axis == 'Z' else (h, p[0], p[1]))
    for i in range(seg):
        for j in range(n - 1):
            a, b = i * n + j, ((i + 1) % seg) * n + j
            f.append((a, b, b + 1, a + 1))
    return mesh(name, v, f, m, True, coll=coll)


def rounded(w, h, r, n=10, cx=0.0, cy=0.0, power=2.0):
    """Rounded rectangle outline, counterclockwise."""
    r = min(r, w / 2 - 1e-5, h / 2 - 1e-5)
    pts = []
    for sx, sy, a0 in ((1, 1, 0), (-1, 1, 90), (-1, -1, 180), (1, -1, 270)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            c, s = math.cos(a), math.sin(a)
            q = (abs(c) ** power + abs(s) ** power) ** (1 / power)
            pts.append((cx + sx * (w / 2 - r) + r * c / q, cy + sy * (h / 2 - r) + r * s / q))
    return pts


def extrude(name, outer, depth, m=None, holes=(), bev=0.0, res=3, plane='XZ', coll=None):
    """Filled 2D shape with holes, given thickness."""
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions, cu.fill_mode = '2D', 'BOTH'
    cu.extrude = max(depth / 2 - bev, 0)
    cu.bevel_depth, cu.bevel_resolution = bev, res
    for ring in (outer, *holes):
        sp = cu.splines.new('POLY')
        sp.points.add(len(ring) - 1)
        for p, (x, y) in zip(sp.points, ring):
            p.co = (x, y, 0, 1)
        sp.use_cyclic_u = True
    if bev:
        cu.offset = -bev
    ob = link(bpy.data.objects.new(name, cu), m, coll=coll)
    if plane == 'XZ':
        ob.rotation_euler = (math.pi / 2, 0, 0)
    return ob


def tube(name, pts, radius, m=None, cyclic=False, res=4, coll=None, kind='POLY', radii=None):
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions = '3D'
    cu.bevel_depth, cu.bevel_resolution = radius, res
    cu.use_fill_caps = True
    sp = cu.splines.new(kind)
    sp.points.add(len(pts) - 1)
    for i, (p, c) in enumerate(zip(sp.points, pts)):
        p.co = (*c, 1)
        if radii:
            p.radius = radii[i]
    if kind == 'NURBS':
        sp.order_u, sp.use_endpoint_u = 4, True
        sp.resolution_u = 8
    sp.use_cyclic_u = cyclic
    return link(bpy.data.objects.new(name, cu), m, coll=coll)


def text(body, font, size, m=None, loc=(0, 0, 0), rot=(0, 0, 0), extrude=0.0, bev=0.0, align='LEFT', track=1.0, leading=1.0, valign='TOP_BASELINE', coll=None):
    cu = bpy.data.curves.new('t:' + body[:12], 'FONT')
    cu.body, cu.size, cu.extrude, cu.bevel_depth = body, size, extrude, bev
    cu.font = bpy.data.fonts.load(os.path.join(ASSETS, 'fonts', font), check_existing=True)
    cu.align_x, cu.align_y = align, valign
    cu.space_character, cu.space_line = track, leading
    ob = link(bpy.data.objects.new('t:' + body[:12], cu), m, coll=coll)
    ob.location, ob.rotation_euler = loc, rot
    return ob


def plate(name, img, w, h, loc, rot=(math.pi / 2, 0, 0), emit=0.0, rough=0.5, alpha=False, m=None, coll=None):
    """Image plane, w by h, facing -Y by default."""
    ob = mesh(name, [(-w / 2, -h / 2, 0), (w / 2, -h / 2, 0), (w / 2, h / 2, 0), (-w / 2, h / 2, 0)], [(0, 1, 2, 3)], uvs=[(0, 0), (1, 0), (1, 1), (0, 1)], coll=coll)
    ob.location, ob.rotation_euler = loc, rot
    if m is None:
        def b(g, p):
            t = g.n('ShaderNodeTexImage', dict(image=image(img), extension='CLIP'), Vector=g.coord('UV'))
            g.link(t.outputs[0], p.inputs['Base Color'])
            p.inputs['Roughness'].default_value = rough
            if emit:
                g.link(t.outputs[0], p.inputs['Emission Color'])
                p.inputs['Emission Strength'].default_value = emit
            if alpha:
                g.link(t.outputs[1], p.inputs['Alpha'])
        m = mat(name, b)
    ob.data.materials.append(m)
    return ob


# --- light and camera -------------------------------------------------------
def aim(ob, target):
    ob.rotation_euler = (Vector(target) - ob.location).to_track_quat('-Z', 'Y').to_euler()
    return ob


def lamp(kind, loc, target, power, color='#ffffff', size=1.0, size_y=None, **kw):
    l = bpy.data.lights.new(kind, kind)
    l.energy, l.color = power, srgb(color)[:3]
    if kind == 'AREA':
        l.size = size
        if size_y:
            l.shape, l.size_y = 'RECTANGLE', size_y
    elif kind == 'SUN':
        l.angle = size
    else:
        l.shadow_soft_size = size
    for k, v in kw.items():
        setattr(l, k, v)
    ob = link(bpy.data.objects.new(kind, l))
    ob.location = loc
    return aim(ob, target)


def camera(loc, target, lens=35, focus=None, fstop=0.0, roll=0.0, shift=(0, 0)):
    s = bpy.context.scene
    ob = s.camera or link(bpy.data.objects.new('cam', bpy.data.cameras.new('cam')))
    s.camera = ob
    ob.location = loc
    aim(ob, target)
    if roll:
        ob.rotation_euler = (ob.rotation_euler.to_matrix() @ Matrix.Rotation(roll, 3, 'Z')).to_euler()
    c = ob.data
    c.lens, c.shift_x, c.shift_y = lens, *shift
    c.clip_end, c.clip_start = 5000, 0.001
    c.dof.use_dof = bool(fstop)
    if fstop:
        c.dof.aperture_fstop = fstop
        c.dof.focus_distance = (Vector(focus or target) - Vector(loc)).length
    return ob


def world(build):
    w = bpy.data.worlds.new('w')
    bpy.context.scene.world = w
    w.use_nodes = True
    w.node_tree.nodes.clear()
    w.node_tree.nodes.new('ShaderNodeOutputWorld')
    g = G(w.node_tree)
    g.out(build(g))
    return w


def flat_world(color, k=1.0):
    return world(lambda g: g.n('ShaderNodeBackground', Color=srgb(color), Strength=k).outputs[0])


def ease(t, p=3):
    t = max(0.0, min(1.0, t))
    return 1 - (1 - t) ** p


def smooth(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3 - 2 * t)
