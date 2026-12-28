"""From a design to what the game needs:  blender -b -P make.py -- <gun> <folder> [size of the pictures]
   writes <folder>/<gun>.npz (points of the near and of the far gun) and the raw pictures <gun>_colour.png, _pack.png, _normal.png; files.py makes the rest of it"""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paint import *; import importlib
a = sys.argv[sys.argv.index('--')+1:]; name, out = a[:2]; SIZE = int(a[2]) if len(a) > 2 else 4096; T0 = time.time()
def say(*x): print('%5.1f s' % (time.time()-T0), *x, flush=True)
sc = fresh(); mod = importlib.import_module(name); g = Gun(name); mod.design(g); mk = getattr(mod, 'MARKS', None); mk = dict(mk, file=os.path.join(HERE, name+'_%s_%s.png')) if mk else None; ps = paints(g, mk); names = sorted(ps)
ALONE = ('glass', 'mark'); say(len(g.parts), 'parts')
# ---- every part once, as plain lists, and all its copies
class U: pass
units = []
for k, p in enumerate(g.parts):
    u = U(); u.p, u.k = p, k; bm = half(p); bm.normal_update(); bm.verts.index_update(); bm.faces.index_update(); lim = math.cos(math.radians(p.flat))
    for e in bm.edges: e.seam = e.seam or len(e.link_faces) != 2 or e.link_faces[0].normal.dot(e.link_faces[1].normal) < lim
    u.v = np.array([v.co for v in bm.verts]); u.f = [[v.index for v in f.verts] for f in bm.faces]; u.area = np.array([f.calc_area() for f in bm.faces]); u.seam = {tuple(sorted(v.index for v in e.verts)) for e in bm.edges if e.seam}; bm.free()
    u.places = [(m, False) for m in p.copies]+([(m, True) for m in p.copies] if p.sym else []); u.seen = np.zeros((len(u.places), len(u.f)), bool); units.append(u)
def put(u, i):
    m, mir = u.places[i]; M = np.array(m @ FLIP if mir else m); return u.v @ M[:3, :3].T+M[:3, 3], np.linalg.det(M[:3, :3]) < 0
def tree(us):
    V_, F_ = [], []; n = 0
    for u in us:
        for i in range(len(u.places)):
            v, _ = put(u, i); V_ += [tuple(x) for x in v]; F_ += [[n+q for q in f] for f in u.f]; n += len(v)
    return BVHTree.FromPolygons(V_, F_) if F_ else None
hard = [u for u in units if u.p.mat not in ALONE]; trees = {b: tree([u for u in hard if u.p.bone == b]) for b in range(5)}
rng = np.random.default_rng(5); q = rng.random((40, 2)); DIRS = np.stack([np.sqrt(q[:, 0])*np.cos(2*np.pi*q[:, 1]), np.sqrt(q[:, 0])*np.sin(2*np.pi*q[:, 1]), np.sqrt(1-q[:, 0])], 1); DIRS = DIRS[np.argsort(-DIRS[:, 2])]
def visible(o, n, bone):
    w = Vector((1, 0, 0)) if abs(n.x) < 0.8 else Vector((0, 1, 0)); t = n.cross(w).normalized(); b = n.cross(t); o = o+n*2e-5
    for d in DIRS:
        r = t*d[0]+b*d[1]+n*d[2]
        if bone == 3:
            if trees[3].ray_cast(o, r, 3.0)[0] is None and any(trees[0].ray_cast(o+Vector((0, s, 0)), r, 3.0)[0] is None for s in (0, -0.030, -0.062)): return True
        elif trees[bone].ray_cast(o, r, 3.0)[0] is None: return True
    return False
for u in units:
    if u.p.mat in ALONE:                                    # of a pane only the side that looks at the eye; the game shows it from both
        for i in range(len(u.places)):
            v, inside = put(u, i)
            for j, f in enumerate(u.f): c = v[f].mean(0); n = sum(np.cross(a_-c, b_-c) for a_, b_ in zip(v[f], np.roll(v[f], -1, 0)))*(-1 if inside else 1); u.seen[i, j] = n[1] < -0.6*np.linalg.norm(n)
        continue
    for i in range(len(u.places)):
        v, inside = put(u, i)
        for j, f in enumerate(u.f):
            P = v[f]; c = P.mean(0); n = np.zeros(3)
            for a_, b_ in zip(P, np.roll(P, -1, 0)): n += np.cross(a_-c, b_-c)
            ln = np.linalg.norm(n)
            if ln < 1e-14: continue
            n = n/ln*(-1 if inside else 1); pts = [c]; many = min(24, 3+int(u.area[j]*1e6/60)); w = rng.random((many*2, len(f)))**3
            pts += list((w/w.sum(1, keepdims=True)) @ P); pts += [c*0.12+x*0.88 for x in P[:12]]
            # corners of a face that is not convex can lie outside of it; they only make a face more visible, never less
            u.seen[i, j] = any(visible(Vector(x), Vector(n), u.p.bone) for x in pts)
say('seen: %d of %d faces' % (sum(int(u.seen.sum()) for u in units), sum(u.seen.size for u in units)))
# ---- unwrap every part once
bm = bmesh.new(); pid = bm.faces.layers.int.new('pid'); fid = bm.faces.layers.int.new('fid')
for u in hard:
    keep = u.seen.any(0); u.best = int((u.seen*u.area).sum(1).argmax()); used = sorted({x for j, f in enumerate(u.f) if keep[j] for x in f}); vs = {x: bm.verts.new(u.v[x]+np.array((u.k*0.0, 0, 0))) for x in used}
    for j, f in enumerate(u.f):
        if keep[j]: h = bm.faces.new([vs[x] for x in f]); h[pid] = u.k; h[fid] = j; h.smooth = True
    for e in {e for x in vs.values() for e in x.link_edges}:
        back = {id(v): x for x, v in vs.items()} if not hasattr(u, 'back') else u.back; u.back = back; e.seam = tuple(sorted(back[id(v)] for v in e.verts)) in u.seam or len(e.link_faces) != 2
me = bpy.data.meshes.new('all'); bm.to_mesh(me); bm.free(); ob = bpy.data.objects.new('all', me); sc.collection.objects.link(ob); bpy.context.view_layer.objects.active = ob; ob.select_set(True); me.uv_layers.new(name='uv')
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.ops.uv.select_all(action='SELECT'); bpy.ops.uv.unwrap(method='ANGLE_BASED', margin=0.0); bpy.ops.uv.average_islands_scale(); bpy.ops.object.mode_set(mode='OBJECT'); say('unwrapped', len(me.polygons), 'faces')
uv = np.zeros(len(me.loops)*2); me.uv_layers[0].data.foreach_get('uv', uv); uv = uv.reshape(-1, 2); P_ = np.zeros(len(me.polygons), int); me.attributes['pid'].data.foreach_get('value', P_); n_ = np.zeros(len(me.polygons), int); me.polygons.foreach_get('loop_total', n_); uv *= np.repeat([g.parts[k].den for k in P_], n_)[:, None]; me.uv_layers[0].data.foreach_set('uv', uv.ravel())
bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.ops.uv.select_all(action='SELECT'); bpy.ops.uv.pack_islands(rotate=True, scale=True, margin_method='FRACTION', margin=3.0/2048, shape_method='CONCAVE'); bpy.ops.object.mode_set(mode='OBJECT')
me.uv_layers[0].data.foreach_get('uv', uv_ := np.zeros(len(me.loops)*2)); uv = uv_.reshape(-1, 2); F_ = np.zeros(len(me.polygons), int); me.attributes['fid'].data.foreach_get('value', F_); s_ = np.zeros(len(me.polygons), int); me.polygons.foreach_get('loop_start', s_)
for u in units: u.uv = {}
for k, j, s0, n in zip(P_, F_, s_, n_):
    u = units[k]
    u.uv[int(j)] = uv[s0:s0+n]
bpy.data.objects.remove(ob, do_unlink=True)
def area2(q): x, y = q[:, 0], q[:, 1]; return abs(np.dot(x, np.roll(y, -1))-np.dot(y, np.roll(x, -1)))/2
A = sum(area2(q) for u in hard for q in u.uv.values()); real = sum(u.area[list(u.uv)].sum() for u in hard); say('packed: %.0f %% of the picture used, %.1f dots per mm at 2048' % (100*A, 2048*math.sqrt(A/real)/1000))
# ---- the whole gun in its movable pieces
def build(title, us, far=False):
    V_, F_, U_, M_, B_, S_, K_ = [], [], [], [], [], [], []
    for u in us:
        for c in range(len(u.p.copies)):
            shared = {}
            for i in ([c, c+len(u.p.copies)] if u.p.sym else [c]):
                v, inside = put(u, i); idx = {}
                for j, f in enumerate(u.f):
                    if not u.seen[i, j]: continue
                    row = []
                    for x in f:
                        if x not in idx:
                            key = x if u.p.sym and abs(u.v[x, 0]) < 2e-6 else None
                            if key is not None and key in shared: idx[x] = shared[key]
                            else:
                                idx[x] = len(V_); V_.append(tuple(v[x]))
                                if key is not None: shared[key] = idx[x]
                        row.append(idx[x])
                    q = np.asarray(u.uv[j]) if u.p.mat not in ALONE else np.zeros((len(f), 2)); q = q+np.array([0.0 if i == getattr(u, 'best', i) else 1.0, 0.0])
                    if inside: row, q = row[::-1], q[::-1]
                    F_.append(row); U_.append(q); M_.append(names.index(u.p.mat)); B_.append(u.p.bone); S_.append(math.cos(math.radians(u.p.flat)))
    me = bpy.data.meshes.new(title); me.from_pydata(V_, [], F_); me.uv_layers.new(name='uv').data.foreach_set('uv', np.concatenate(U_).ravel()); me.polygons.foreach_set('material_index', M_); me.polygons.foreach_set('use_smooth', [True]*len(F_)); me.attributes.new('bone', 'INT', 'FACE').data.foreach_set('value', B_)
    for n in names: me.materials.append(ps[n].mat)
    bm = bmesh.new(); bm.from_mesh(me); bm.normal_update(); bm.faces.ensure_lookup_table()
    for e in bm.edges: f = e.link_faces; e.smooth = len(f) == 2 and f[0].normal.dot(f[1].normal) >= S_[f[0].index]
    bm.to_mesh(me); bm.free(); ob = bpy.data.objects.new(title, me); sc.collection.objects.link(ob); return weigh(ob)
body = build('body', [u for u in hard if u.p.bone in (0, 3)]); mag = [u for u in hard if u.p.bone == 1]; mag = build('magazine', mag) if mag else None; one = [u for u in hard if u.p.bone == 2]; one = build('round', one) if one else None; rest = [u for u in hard if u.p.bone == 4]; rest = build('rest', rest) if rest else None; alone = {n: build(n, [u for u in units if u.p.mat == n]) for n in ALONE if any(u.p.mat == n for u in units)}
say('built', {o.name: sum(len(p.vertices)-2 for p in o.data.polygons) for o in [body, mag, one, rest, *alone.values()] if o})
# ---- bake
pics = {}
for kind in ('colour', 'pack', 'normal'):
    im = bpy.data.images.new(kind, SIZE, SIZE, alpha=True, float_buffer=False, is_data=kind != 'colour'); im.generated_color = (0, 0, 0, 0); pics[kind] = im
    for p in ps.values(): p.show(kind); t = getattr(p, 'target', None) or p.k.n('ShaderNodeTexImage'); p.target = t; t.image = im; t.select = True; p.k.t.nodes.active = t
    sc.cycles.samples = 24 if kind != 'normal' else 32; sc.cycles.use_denoising = False
    for o in (body, mag, one, rest):
        if not o: continue
        for x in (body, mag, one, rest, *alone.values()):
            if x: x.hide_render = x.name in ALONE or (o is not body and x is not o); x.select_set(False)
        bpy.context.view_layer.objects.active = o; o.select_set(True); kw = dict(margin=0, use_clear=False)
        if kind == 'normal': bpy.ops.object.bake(type='NORMAL', normal_space='TANGENT', normal_r='POS_X', normal_g='NEG_Y', normal_b='POS_Z', **kw)
        else: bpy.ops.object.bake(type='EMIT', **kw)
    im.filepath_raw = os.path.join(out, f'{name}_{kind}.png'); im.file_format = 'PNG'; im.save(); say('baked', kind)
# ---- points for the file
def points(o, tri=None):
    me = o.data; me.calc_loop_triangles(); n = len(me.loop_triangles); L = np.zeros(n*3, int); me.loop_triangles.foreach_get('loops', L); pl = np.zeros(n, int); me.loop_triangles.foreach_get('polygon_index', pl); vi = np.zeros(len(me.loops), int); me.loops.foreach_get('vertex_index', vi); co = np.zeros(len(me.vertices)*3); me.vertices.foreach_get('co', co); co = co.reshape(-1, 3); N = np.array([c.vector for c in me.corner_normals]); q = np.zeros(len(me.loops)*2); me.uv_layers[0].data.foreach_get('uv', q); q = q.reshape(-1, 2); bn = np.zeros(len(me.polygons), int); me.attributes['bone'].data.foreach_get('value', bn)
    g_ = lambda a: a[:, [0, 2, 1]]; return g_(co[vi[L]]), g_(N[L]), q[L]*[1, -1]+[0, 1], np.repeat(bn[pl], 3)
data = {}
for title, os_ in (('gun', [body, mag, one, rest]), *((n, [o]) for n, o in alone.items())):
    r = [points(o) for o in os_ if o]
    for i, k in enumerate(('P', 'N', 'U', 'B')): data[f'{title}_{k}'] = np.concatenate([x[i] for x in r])
# ---- the far gun: without the smallest parts, then thinned out
big = []
for u in hard:
    v = np.concatenate([put(u, i)[0] for i in range(len(u.places))][:1]); s = np.sort(v.max(0)-v.min(0)); big += [u] if s[2] > 0.013 and s[1] > 0.005 and (u.p.bone not in (2, 4) or u.p.name in getattr(mod, 'SEEN', ())) and u.p.mat not in ('white', 'follow') else []
far = build('far', big); goal = getattr(mod, 'FAR', 3200); n = sum(len(p.vertices)-2 for p in far.data.polygons); m = far.modifiers.new('t', 'TRIANGULATE'); m = far.modifiers.new('d', 'DECIMATE'); m.ratio = min(1.0, goal/n); m.use_collapse_triangulate = True; bpy.context.view_layer.update(); f2 = bpy.data.meshes.new_from_object(far.evaluated_get(bpy.context.evaluated_depsgraph_get())); far.modifiers.clear(); far.data = f2; f2.set_sharp_from_angle(angle=math.radians(38)); far = weigh(far); r = points(far)
for i, k in enumerate(('P', 'N', 'U', 'B')): data[f'far_{k}'] = r[i]
data['aim'] = np.array('own_'+getattr(mod, 'MARK', 'mark')); np.savez(os.path.join(out, name+'.npz'), **data); say('done: near', len(data['gun_P'])//3, 'far', len(data['far_P'])//3, 'triangles')
