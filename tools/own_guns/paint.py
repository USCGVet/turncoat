"""What the parts are made of, pictures of a design, and the way from the design to the file for the game"""
from kit import *

class Net:
    """a few words for shader nodes"""
    def __init__(s, t): s.t = t; s.t.nodes.clear()
    def n(s, kind, **k):
        o = s.t.nodes.new(kind)
        for a, b in k.items(): setattr(o, a, b)
        return o
    def put(s, sock, v):
        if isinstance(v, bpy.types.NodeSocket): s.t.links.new(v, sock)
        elif isinstance(v, (tuple, list)): sock.default_value = tuple(v)+((1.0,) if len(v) == 3 and sock.type == 'RGBA' else ())
        else: sock.default_value = v
    def m(s, op, a, b=None, c=None, clamp=False):
        o = s.n('ShaderNodeMath', operation=op, use_clamp=clamp)
        for i, v in enumerate((a, b, c)):
            if v is not None: s.put(o.inputs[i], v)
        return o.outputs[0]
    def step(s, v, lo, hi, a=0.0, b=1.0):
        o = s.n('ShaderNodeMapRange', interpolation_type='SMOOTHSTEP', clamp=True)
        for i, x in enumerate((v, lo, hi, a, b)): s.put(o.inputs[i], x)
        return o.outputs[0]
    def mix(s, f, a, b, blend='MIX'):
        o = s.n('ShaderNodeMix', data_type='RGBA', blend_type=blend, clamp_factor=True)
        for i, x in ((0, f), (6, a), (7, b)): s.put(o.inputs[i], x)
        return o.outputs[2]
    def lerp(s, f, a, b):
        o = s.n('ShaderNodeMix', data_type='FLOAT', clamp_factor=True)
        for i, x in ((0, f), (2, a), (3, b)): s.put(o.inputs[i], x)
        return o.outputs[0]
    def noise(s, scale, detail=3.0, rough=0.55, vec=None, stretch=None):
        o = s.n('ShaderNodeTexNoise'); p = vec or s.pos
        if stretch: q = s.n('ShaderNodeVectorMath', operation='MULTIPLY'); s.put(q.inputs[0], p); q.inputs[1].default_value = stretch; p = q.outputs[0]
        s.put(o.inputs['Vector'], p); o.inputs['Scale'].default_value = scale; o.inputs['Detail'].default_value = detail; o.inputs['Roughness'].default_value = rough; return o.outputs[0]

#            colour (linear)          rough metal  wear  what shows where it is worn           grain (strength, per metre)   edge
KINDS = {
 'alu':     ((0.030, 0.031, 0.034), 0.54, 0.25, 0.60, ((0.300, 0.300, 0.305), 0.34, 1.0), (0.10, 2600), 0.7),
 'alu2':    ((0.047, 0.047, 0.049), 0.55, 0.25, 0.55, ((0.300, 0.300, 0.305), 0.34, 1.0), (0.10, 2600), 0.7),
 'matte':   ((0.024, 0.024, 0.026), 0.84, 0.00, 0.50, ((0.200, 0.200, 0.205), 0.45, 0.8), (0.55, 1700), 0.8),
 'steel':   ((0.046, 0.045, 0.044), 0.45, 0.75, 0.70, ((0.360, 0.350, 0.340), 0.28, 1.0), (0.08, 2200), 0.6),
 'bare':    ((0.440, 0.430, 0.415), 0.30, 1.00, 0.30, ((0.560, 0.550, 0.540), 0.24, 1.0), (0.05, 1800), 0.5),
 'plastic': ((0.021, 0.021, 0.022), 0.62, 0.00, 0.45, ((0.070, 0.070, 0.072), 0.48, 0.0), (0.45, 1500), 1.0),
 'grip':    ((0.019, 0.019, 0.020), 0.72, 0.00, 0.30, ((0.055, 0.055, 0.056), 0.55, 0.0), (0.50, 1500), 1.2),
 'tan':     ((0.200, 0.150, 0.096), 0.66, 0.00, 0.45, ((0.300, 0.240, 0.170), 0.55, 0.0), (0.45, 1500), 1.0),
 'tangrip': ((0.185, 0.138, 0.088), 0.74, 0.00, 0.30, ((0.280, 0.225, 0.160), 0.60, 0.0), (0.50, 1500), 1.2),
 'earth':   ((0.098, 0.070, 0.047), 0.64, 0.00, 0.45, ((0.190, 0.145, 0.105), 0.52, 0.0), (0.45, 1500), 1.0),
 'earthgrip': ((0.088, 0.063, 0.042), 0.74, 0.00, 0.30, ((0.170, 0.130, 0.095), 0.60, 0.0), (0.50, 1500), 1.2),
 'olive':   ((0.062, 0.066, 0.040), 0.62, 0.00, 0.50, ((0.150, 0.150, 0.110), 0.50, 0.0), (0.40, 1500), 1.0),
 'odpaint': ((0.060, 0.066, 0.038), 0.58, 0.05, 0.75, ((0.210, 0.205, 0.190), 0.40, 0.9), (0.22, 1200), 0.8),
 'rubber':  ((0.013, 0.013, 0.013), 0.86, 0.00, 0.12, ((0.035, 0.035, 0.035), 0.75, 0.0), (0.35, 1700), 1.4),
 'brass':   ((0.560, 0.370, 0.130), 0.30, 1.00, 0.20, ((0.700, 0.520, 0.260), 0.22, 1.0), (0.03, 1500), 0.3),
 'copper':  ((0.500, 0.235, 0.110), 0.30, 1.00, 0.10, ((0.640, 0.360, 0.200), 0.24, 1.0), (0.03, 1500), 0.3),
 'follow':  ((0.250, 0.350, 0.130), 0.55, 0.00, 0.10, ((0.330, 0.430, 0.200), 0.50, 0.0), (0.12, 1500), 0.5),
 'dark':    ((0.008, 0.008, 0.009), 0.70, 0.10, 0.00, ((0.030, 0.030, 0.030), 0.60, 0.0), (0.05, 1500), 0.4),
 'white':   ((0.620, 0.620, 0.600), 0.60, 0.00, 0.10, ((0.300, 0.300, 0.300), 0.60, 0.0), (0.05, 1500), 0.3),
 'red':     ((0.500, 0.030, 0.018), 0.45, 0.00, 0.20, ((0.200, 0.030, 0.020), 0.60, 0.0), (0.05, 1500), 0.3),
 'glass':   ((0.020, 0.030, 0.032), 0.05, 0.00, 0.00, ((0.020, 0.030, 0.032), 0.05, 0.0), (0.00, 1500), 0.3),
 'lens':    ((0.010, 0.016, 0.030), 0.07, 0.00, 0.00, ((0.010, 0.016, 0.030), 0.07, 0.0), (0.00, 1500), 0.3),
 'mark':    ((1.000, 0.100, 0.030), 0.60, 0.00, 0.00, ((1.000, 0.100, 0.030), 0.60, 0.0), (0.00, 1500), 0.3),
}
STIPPLED = {'grip', 'tangrip', 'earthgrip'}
class Paint:
    def __init__(s, name, marks):
        base, rough, metal, wear, worn, grain, edge = KINDS[name]; s.name = name; s.mat = bpy.data.materials.new(name); s.mat.use_nodes = True; k = s.k = Net(s.mat.node_tree); geo = k.n('ShaderNodeNewGeometry'); k.pos = geo.outputs['Position']; nrm = geo.outputs['Normal']
        patch, large, fine = k.noise(210, 5, 0.62), k.noise(38, 3), k.noise(grain[1]*0.42, 1)
        bev = k.n('ShaderNodeBevel', samples=12); bev.inputs['Radius'].default_value = edge*MM; d = k.n('ShaderNodeVectorMath', operation='DOT_PRODUCT'); k.put(d.inputs[0], bev.outputs[0]); k.put(d.inputs[1], nrm); off = k.m('SUBTRACT', 1.0, d.outputs['Value'])
        near = k.n('ShaderNodeAmbientOcclusion', samples=8); near.inputs['Distance'].default_value = 1.6*MM; far = k.n('ShaderNodeAmbientOcclusion', samples=24); far.inputs['Distance'].default_value = 26*MM; s.ao = k.m('POWER', far.outputs['AO'], 1.0)
        out = k.m('MULTIPLY', k.step(off, 0.015, 0.16), k.step(near.outputs['AO'], 0.70, 0.94)); rub = k.m('MULTIPLY', out, k.step(patch, 0.66-0.36*wear, 0.80-0.36*wear)); rub = k.m('MULTIPLY', rub, min(1.0, wear*1.5), clamp=True)
        # rubbed a little also where hands and gear pass: broad patches, very faint
        broad = k.m('MULTIPLY', k.step(large, 0.52, 0.78), 0.16*wear); worn_ = k.m('MAXIMUM', rub, k.m('MULTIPLY', broad, k.step(patch, 0.45, 0.75)))
        c = k.mix(worn_, k.mix(k.step(large, 0.30, 0.72), tuple(x*0.95 for x in base), tuple(x*1.05 for x in base)), worn[0]); r = k.m('ADD', k.lerp(worn_, rough, worn[1]), k.m('MULTIPLY', k.m('SUBTRACT', large, 0.5), 0.20)); m = k.lerp(worn_, metal, worn[2])
        deep = k.step(far.outputs['AO'], 0.35, 0.85, 1.0, 0.0); c = k.mix(k.m('MULTIPLY', deep, 0.35), c, (0.050, 0.044, 0.036)) if name not in ('glass', 'lens', 'mark', 'white', 'red', 'brass', 'copper') else c; r = k.m('ADD', r, k.m('MULTIPLY', deep, 0.12), clamp=True)
        h = k.m('MULTIPLY', fine, grain[0])
        if name in STIPPLED:
            v = k.n('ShaderNodeTexVoronoi', feature='F1'); k.put(v.inputs['Vector'], k.pos); v.inputs['Scale'].default_value = 640; h = k.m('ADD', h, k.m('MULTIPLY', k.step(v.outputs['Distance'], 0.15, 0.62, 1.0, 0.0), 1.6))
        if marks:
            xyz = k.n('ShaderNodeSeparateXYZ'); k.put(xyz.inputs[0], k.pos); nx = k.n('ShaderNodeSeparateXYZ'); k.put(nx.inputs[0], nrm); z0, z1, y0, y1 = (q*MM for q in marks['region']); tall = k.m('DIVIDE', k.m('SUBTRACT', xyz.outputs[2], y0), y1-y0); along = k.m('DIVIDE', k.m('SUBTRACT', xyz.outputs[1], z0), z1-z0)
            for side, u, look in (('l', k.m('SUBTRACT', 1.0, along), k.step(nx.outputs[0], -0.70, -0.60, 1.0, 0.0)), ('r', along, k.step(nx.outputs[0], 0.60, 0.70))):
                uv = k.n('ShaderNodeCombineXYZ'); k.put(uv.inputs[0], u); k.put(uv.inputs[1], tall)
                for kind in ('paint', 'relief'):
                    f = marks['file'] % (kind, side)
                    if not os.path.exists(f): continue
                    im = bpy.data.images.load(f, check_existing=True); im.colorspace_settings.name = 'sRGB' if kind == 'paint' else 'Non-Color'; t = k.n('ShaderNodeTexImage', image=im, extension='CLIP', interpolation='Cubic'); k.put(t.inputs[0], uv.outputs[0])
                    if kind == 'paint': a = k.m('MULTIPLY', k.m('MULTIPLY', t.outputs[1], look), k.step(patch, 0.30, 0.42, 0.45, 1.0)); c = k.mix(a, c, t.outputs[0]); m = k.lerp(a, m, 0.0); r = k.lerp(a, r, 0.6)
                    else: a = k.m('MULTIPLY', k.m('MULTIPLY', t.outputs[0], t.outputs[1]), look); g = k.m('SUBTRACT', 0.0, a); h = k.m('ADD', h, k.m('MULTIPLY', g, 4.0)); c = k.mix(k.m('MULTIPLY', a, 0.55), c, tuple(x*0.35 for x in base))
        b = k.n('ShaderNodeBump'); b.inputs['Strength'].default_value = 1.0; b.inputs['Distance'].default_value = 0.10*MM; k.put(b.inputs['Height'], h); k.put(b.inputs['Normal'], bev.outputs[0]); s.c, s.r, s.m, s.nrm = c, r, m, b.outputs[0]
        s.end = k.n('ShaderNodeOutputMaterial'); s.look = k.n('ShaderNodeBsdfPrincipled'); k.put(s.look.inputs['Base Color'], c); k.put(s.look.inputs['Roughness'], r); k.put(s.look.inputs['Metallic'], m); k.put(s.look.inputs['Normal'], s.nrm)
        if name == 'mark': s.look.inputs['Emission Color'].default_value = (1, .1, .03, 1); s.look.inputs['Emission Strength'].default_value = 6
        if name == 'glass': s.look.inputs['Transmission Weight'].default_value = 0.95; s.look.inputs['IOR'].default_value = 1.02
        s.give = k.n('ShaderNodeEmission'); s.pack = k.n('ShaderNodeCombineColor')
        for i, x in enumerate((s.ao, r, m)): k.put(s.pack.inputs[i], x)
        s.show('look')
    def show(s, what):
        k = s.k
        if what in ('look', 'normal'): k.put(s.end.inputs[0], s.look.outputs[0]); return
        k.put(s.give.inputs[0], s.c if what == 'colour' else s.pack.outputs[0]); k.put(s.end.inputs[0], s.give.outputs[0])

def paints(gun, marks=None): return {n: Paint(n, marks if marks and n in marks.get('on', {n}) else None) for n in sorted({p.mat for p in gun.parts})}
def fresh():
    bpy.ops.wm.read_factory_settings(use_empty=True); sc = bpy.context.scene; sc.render.engine = 'CYCLES'; pr = bpy.context.preferences.addons['cycles'].preferences
    try:
        pr.compute_device_type = 'OPTIX'; pr.get_devices()
        for d in pr.devices: d.use = d.type == 'OPTIX'
        sc.cycles.device = 'GPU'
    except Exception as e: print('no OptiX', e)
    return sc

def half(p):
    """the part's own mesh: of a symmetrical part only the right half"""
    bm = bmesh.new(); bm.from_mesh(p.ob.data)
    if p.sym: bmesh.ops.bisect_plane(bm, geom=bm.verts[:]+bm.edges[:]+bm.faces[:], dist=1e-6, plane_co=(0, 0, 0), plane_no=(1, 0, 0), clear_inner=True)
    return bm
FLIP = Matrix.Scale(-1, 4, (1, 0, 0))
def solid(p, m):
    """one copy of a part, whole, as a bmesh"""
    bm = half(p)
    if p.sym:
        b = half(p); b.transform(FLIP); bmesh.ops.reverse_faces(b, faces=b.faces); me = bpy.data.meshes.new('t'); b.to_mesh(me); b.free(); bm.from_mesh(me); bpy.data.meshes.remove(me); bmesh.ops.remove_doubles(bm, verts=[v for v in bm.verts if abs(v.co.x) < 2e-6], dist=2e-6)
    bm.transform(m)
    if m.determinant() < 0: bmesh.ops.reverse_faces(bm, faces=bm.faces)
    return bm
def whole(gun, ps, only=None):
    """all copies of all parts as one object with one material per kind: for pictures"""
    names = sorted(ps); bm = bmesh.new()
    for p in gun.parts:
        if only and not only(p): continue
        for m in p.copies:
            b = solid(p, m); me = bpy.data.meshes.new('t'); lim = math.cos(math.radians(p.flat))
            for f in b.faces: f.material_index = names.index(p.mat); f.smooth = True
            for e in b.edges: e.smooth = not (len(e.link_faces) == 2 and e.link_faces[0].normal.dot(e.link_faces[1].normal) < lim)
            b.to_mesh(me); b.free(); bm.from_mesh(me); bpy.data.meshes.remove(me)
    me = bpy.data.meshes.new(gun.name); bm.to_mesh(me); bm.free()
    for n in names: me.materials.append(ps[n].mat)
    ob = bpy.data.objects.new(gun.name, me); bpy.context.scene.collection.objects.link(ob); return weigh(ob)
def weigh(ob):
    """large faces keep their own direction, only the narrow ones at their rims turn from one to the next"""
    m = ob.modifiers.new('w', 'WEIGHTED_NORMAL'); m.mode = 'FACE_AREA'; m.weight = 90; m.thresh = 0.02; m.keep_sharp = True; bpy.context.view_layer.update(); me = bpy.data.meshes.new_from_object(ob.evaluated_get(bpy.context.evaluated_depsgraph_get())); ob.modifiers.clear(); ob.data = me; return ob

def sky(sc, strength=0.55):
    w = bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True; k = Net(w.node_tree); g = k.n('ShaderNodeTexGradient'); c = k.n('ShaderNodeTexCoord'); m = k.n('ShaderNodeSeparateXYZ'); k.put(m.inputs[0], c.outputs['Generated']); r = k.n('ShaderNodeValToRGB'); k.put(r.inputs[0], k.m('ADD', k.m('MULTIPLY', m.outputs[2], 0.5), 0.5)); e = r.color_ramp.elements
    e[0].position, e[0].color = 0.35, (0.10, 0.095, 0.085, 1); e[1].position, e[1].color = 1.0, (0.30, 0.45, 0.75, 1)
    for p, q in ((0.49, (0.20, 0.19, 0.17, 1)), (0.515, (0.85, 0.88, 0.92, 1)), (0.62, (0.62, 0.74, 0.92, 1))): x = e.new(p); x.color = q
    b = k.n('ShaderNodeBackground'); k.put(b.inputs[0], r.outputs[0]); b.inputs[1].default_value = strength; o = k.n('ShaderNodeOutputWorld'); k.put(o.inputs[0], b.outputs[0])
    for name, e_, way, size in (('sun', 4.2, (0.62, -0.62, 0.42), 0.03), ('fill', 0.8, (-0.7, -0.35, -0.5), 0.5)): l = bpy.data.lights.new(name, 'SUN'); l.energy = e_; l.angle = size; o = bpy.data.objects.new(name, l); o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = V(*way).to_track_quat('-Z', 'Y'); sc.collection.objects.link(o)
def picture(sc, out, eye, at, lens=None, wide=None, W=1600, H=700, samples=40, up=(0, 1, 0)):
    """from a point of the game to another: lens = vertical angle of view in degrees, or wide = millimetres across without perspective"""
    c = bpy.data.cameras.new('c'); o = bpy.data.objects.new('c', c); sc.collection.objects.link(o); a, b = V(*eye), V(*at); f = (b-a).normalized(); r = f.cross(V(*up).normalized()).normalized(); u = r.cross(f); o.matrix_world = Matrix(((r.x, u.x, -f.x, a.x), (r.y, u.y, -f.y, a.y), (r.z, u.z, -f.z, a.z), (0, 0, 0, 1))); c.clip_start = 0.005
    if wide: c.type = 'ORTHO'; c.ortho_scale = wide*MM
    else: c.sensor_fit = 'VERTICAL'; c.angle = math.radians(lens)
    sc.camera = o; sc.render.resolution_x, sc.render.resolution_y = W, H; sc.cycles.samples = samples; sc.cycles.use_denoising = True; sc.view_settings.view_transform = 'Standard'; sc.render.image_settings.file_format = 'JPEG'; sc.render.image_settings.quality = 93; sc.render.filepath = out; sc.render.film_transparent = False; bpy.ops.render.render(write_still=True)
