"""The gun workshop: parts, paint, unwrapping, baking and the file for the game. Runs inside Blender.
Everything is given in millimetres and in the game's axes: x to the right, y up, z ahead. Blender gets (x, z, y), which is right-handed."""
import bpy, bmesh, math, os, sys, json, struct, time
import numpy as np
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree
MM = 0.001
HERE = os.path.dirname(os.path.abspath(__file__))
def V(x, y, z): return Vector((x*MM, z*MM, y*MM))

# ---------------------------------------------------------------- outlines
def arc(pts, seg=4):
    """[(a, b[, r])]: a polygon whose corners are rounded with the radius r, or cut off by -r"""
    out = []; n = len(pts)
    for i, p in enumerate(pts):
        r = p[2] if len(p) > 2 else 0.0; a = Vector(p[:2])
        if abs(r) < 1e-6: out.append((a.x, a.y)); continue
        b, c = Vector(pts[i-1][:2]), Vector(pts[(i+1) % n][:2]); u, v = (b-a), (c-a); lu, lv = u.length, v.length; u /= lu; v /= lv
        if r < 0: out += [tuple(a+u*min(-r, lu*0.499)), tuple(a+v*min(-r, lv*0.499))]; continue
        ang = u.angle(v); t = math.tan(ang/2); d = min(r/t, 0.499*min(lu, lv)); r = d*t; m = a+(u+v).normalized()*(r/math.sin(ang/2)); s, e = a+u*d-m, a+v*d-m
        k = max(1, math.ceil(seg*(math.pi-ang)/(math.pi/2))); w = s.angle_signed(e)
        for q in range(k+1): x = s.copy(); x.rotate(Matrix.Rotation(-w*q/k, 2)); out.append((m.x+x.x, m.y+x.y))
    return out
def rr(w, h, r, cx=0.0, cy=0.0, seg=3): return arc([(cx-w/2, cy-h/2, r), (cx+w/2, cy-h/2, r), (cx+w/2, cy+h/2, r), (cx-w/2, cy+h/2, r)], seg)
def both(half): return [(-a, b, *r) for a, b, *r in half[::-1] if a > 1e-6]+[tuple(p) for p in half] if half[0][0] > 1e-6 else [(-a, b, *r) for a, b, *r in half[::-1] if a > 1e-6]+[tuple(p) for p in half if True]
def slot(a, b, l, h, ang=0.0, seg=4):
    q = arc([(-l/2, -h/2, h/2), (l/2, -h/2, h/2), (l/2, h/2, h/2), (-l/2, h/2, h/2)], seg); c, s = math.cos(math.radians(ang)), math.sin(math.radians(ang)); return [(a+x*c-y*s, b+x*s+y*c) for x, y in q]
def ring(r, n, a=0.0, b=0.0, off=0.0): return [(a+r*math.cos(2*math.pi*(k+off)/n), b+r*math.sin(2*math.pi*(k+off)/n)) for k in range(n)]

# ---------------------------------------------------------------- parts
def volume(me): bm = bmesh.new(); bm.from_mesh(me); v = bm.calc_volume(signed=True); bm.free(); return v
class Part:
    def __init__(s, gun, name, me, mat, bone=0, sym=False, den=1.0, copies=None, flat=32.0):
        s.gun, s.name, s.mat, s.bone, s.sym, s.den, s.flat = gun, name, mat, bone, sym, den, flat; s.copies = copies or [Matrix.Identity(4)]; s.ob = bpy.data.objects.new(name, me); bpy.context.scene.collection.objects.link(s.ob); s.ob.hide_render = True; gun.parts.append(s)
    def cut(s, *others):
        for o in others:
            was = volume(s.ob.data); best = None
            for solver in ('MANIFOLD', 'EXACT'):
                m = s.ob.modifiers.new('cut', 'BOOLEAN'); m.operation = 'DIFFERENCE'; m.solver = solver; m.object = o.ob; bpy.context.view_layer.update(); me = bpy.data.meshes.new_from_object(s.ob.evaluated_get(bpy.context.evaluated_depsgraph_get())); s.ob.modifiers.clear(); v = volume(me)
                if 0 < v < was-1e-13: best = me; break
            if best is None: print('NOT CUT', s.name, o.name, was*1e9, v*1e9)
            else: s.ob.data = best
            o.drop()
        bm = bmesh.new(); bm.from_mesh(s.ob.data); bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=2e-6); bmesh.ops.dissolve_limit(bm, angle_limit=math.radians(0.4), verts=bm.verts, edges=bm.edges); bm.to_mesh(s.ob.data); bm.free(); return s
    def drop(s): s.gun.parts.remove(s); bpy.data.objects.remove(s.ob, do_unlink=True)
    def move(s, m): s.ob.data.transform(m); return s
    def turn(s, axis, deg, at=(0, 0, 0)):
        """turned about an axis of the game through a point; counter-clockwise seen from the tip of the axis"""
        c = V(*at); a = V(*axis).normalized(); s.ob.data.transform(Matrix.Translation(c) @ Matrix.Rotation(math.radians(deg), 4, a) @ Matrix.Translation(-c)); return s
    def shift(s, x=0, y=0, z=0): s.ob.data.transform(Matrix.Translation(V(x, y, z))); return s
    def twin(s): s.copies = s.copies+[Matrix.Scale(-1, 4, (1, 0, 0)) @ m for m in s.copies]; return s
    def row(s, n, step): s.copies = [Matrix.Translation(V(*step)*k) @ m for k in range(n) for m in s.copies]; return s
    def also(s, *ms): s.copies = s.copies+[m @ c for m in ms for c in s.copies]; return s
class Gun:
    def __init__(s, name): s.name, s.parts, s.k = name, [], 0
    def _add(s, name, bm, mat, seams=None, **k):
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6); bmesh.ops.recalc_face_normals(bm, faces=bm.faces); bmesh.ops.dissolve_limit(bm, angle_limit=math.radians(0.3), verts=bm.verts, edges=bm.edges, delimit={'SEAM'}); me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); return Part(s, name, me, mat, **k)
    def slab(s, name, out, t0, t1, mat, holes=(), bevel=0.0, seg=1, plane='side', arcs=4, **k):
        """An outline with thickness. side: (z, y), thick along x; top: (x, z), thick along y; front: (x, y), thick along z"""
        cu = bpy.data.curves.new(name, 'CURVE'); cu.dimensions = '2D'; cu.fill_mode = 'BOTH'; cu.extrude = max((t1-t0)/2-bevel, 0)*MM; cu.bevel_depth = bevel*MM; cu.bevel_resolution = max(seg-1, 0); cu.offset = -bevel*MM
        for q in (out, *holes):
            q = arc(q, arcs); sp = cu.splines.new('POLY'); sp.points.add(len(q)-1); sp.use_cyclic_u = True
            for a, b in zip(sp.points, q): a.co = (b[0]*MM, b[1]*MM, 0, 1)
        ob = bpy.data.objects.new(name, cu); bpy.context.scene.collection.objects.link(ob); bpy.context.view_layer.update(); me = bpy.data.meshes.new_from_object(ob.evaluated_get(bpy.context.evaluated_depsgraph_get())); bpy.data.objects.remove(ob, do_unlink=True); bpy.data.curves.remove(cu)
        m = (t0+t1)/2*MM; R = {'side': ((0, 0, 1, m), (1, 0, 0, 0), (0, 1, 0, 0)), 'top': ((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, m)), 'front': ((1, 0, 0, 0), (0, 0, 1, m), (0, 1, 0, 0))}[plane]; me.transform(Matrix((*R, (0, 0, 0, 1))))
        bm = bmesh.new(); bm.from_mesh(me); bpy.data.meshes.remove(me); return s._add(name, bm, mat, **k)
    def loft(s, name, rings, mat, caps=(True, True), seam=None, **k):
        """rings of points (x, y, z), all with the same number of points"""
        bm = bmesh.new(); L = [[bm.verts.new(V(*p)) for p in r] for r in rings]; n = len(rings[0])
        for a, b in zip(L, L[1:]):
            for i in range(n):
                j = (i+1) % n; f = [a[i], a[j], b[j], b[i]]; bm.faces.new(f)
        if caps[0]: bm.faces.new(L[0][::-1])
        if caps[1]: bm.faces.new(L[-1])
        if seam is not None:
            for a, b in zip(L, L[1:]): bm.edges.get((a[seam], b[seam])).seam = True
        return s._add(name, bm, mat, **k)
    def lathe(s, name, prof, mat, at=(0, 0, 0), axis=(0, 0, 1), n=32, start=0.0, seam=True, **k):
        """A turned part: [(along, radius)] about an axis through a point"""
        a = Vector(axis).normalized(); up = Vector((0, 1, 0)) if abs(a.y) < 0.9 else Vector((0, 0, 1)); u = up.cross(a).normalized(); w = a.cross(u); o = Vector(at); bm = bmesh.new(); L = []
        whole = len(prof) > 3 and prof[0] == prof[-1]           # a pipe: its way comes back to where it began
        for t, r in (prof[:-1] if whole else prof):
            if r < 1e-6: L.append([bm.verts.new(V(*(o+a*t)))]*n); continue
            L.append([bm.verts.new(V(*(o+a*t+(u*math.cos(q)+w*math.sin(q))*r))) for q in ((i+start)*2*math.pi/n-math.pi/2 for i in range(n))])
        if whole: L.append(L[0])
        for A, B in zip(L, L[1:]):
            for i in range(n):
                j = (i+1) % n; f = []
                for v in (A[i], A[j], B[j], B[i]):
                    if v not in f: f.append(v)
                if len(f) > 2: bm.faces.new(f)
            if seam and A[0] is not A[1] and B[0] is not B[1]: bm.edges.get((A[0], B[0])).seam = True
        for r in (L[0], L[-1]):
            if r[0] is not r[1] and L[0] is not L[-1]: bm.faces.new(r)
        return s._add(name, bm, mat, **k)
    def box(s, name, c, size, mat, bevel=0.0, seg=1, **k):
        bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0); bm.transform(Matrix.Translation(V(*c)) @ Matrix.Diagonal((size[0]*MM, size[2]*MM, size[1]*MM, 1)))
        if bevel > 0: bmesh.ops.bevel(bm, geom=bm.edges[:]+bm.verts[:], offset=bevel*MM, segments=seg, profile=0.5, affect='EDGES')
        return s._add(name, bm, mat, **k)
    def sweep(s, name, path, section, mat, width=None, **k):
        """A section (x, d) carried along a way (z, y) in the side plane; d points to the left of the way as seen with z to the right"""
        rings = []
        for i, p in enumerate(path):
            a, b = Vector(path[max(i-1, 0)][:2]), Vector(path[min(i+1, len(path)-1)][:2]); t = (b-a).normalized(); nrm = Vector((-t.y, t.x)); q = p[2] if len(p) > 2 else 1.0; w = p[3] if len(p) > 3 else q
            rings.append([(x*w, p[1]+nrm.y*d*q, p[0]+nrm.x*d*q) for x, d in section])
        return s.loft(name, rings, mat, **k)
    def wire(s, name, pts, r, mat, n=8, closed=False, **k):
        cu = bpy.data.curves.new(name, 'CURVE'); cu.dimensions = '3D'; cu.bevel_depth = r*MM; cu.bevel_resolution = max(1, n//4-1); cu.use_fill_caps = True; sp = cu.splines.new('POLY'); sp.points.add(len(pts)-1); sp.use_cyclic_u = closed
        for a, p in zip(sp.points, pts): a.co = (*V(*p), 1)
        ob = bpy.data.objects.new(name, cu); bpy.context.scene.collection.objects.link(ob); bpy.context.view_layer.update(); me = bpy.data.meshes.new_from_object(ob.evaluated_get(bpy.context.evaluated_depsgraph_get())); bpy.data.objects.remove(ob, do_unlink=True); bm = bmesh.new(); bm.from_mesh(me)
        return s._add(name, bm, mat, **k)
    def screw(s, name, at, axis, r, h, mat, kind='hex', n=18, **k):
        """head of a screw or pin: hex, slot, pin, dome"""
        a = Vector(axis).normalized(); up = Vector((0, 1, 0)) if abs(a.y) < 0.9 else Vector((0, 0, 1)); u = up.cross(a).normalized(); w = a.cross(u); o = Vector(at); bm = bmesh.new()
        def R(t, f): return [bm.verts.new(V(*(o+a*t+u*(f(q)*math.cos(q))+w*(f(q)*math.sin(q))))) for q in (2*math.pi*i/n for i in range(n))]
        six = lambda R_: (lambda q: R_*math.cos(math.pi/6)/math.cos((q % (math.pi/3))-math.pi/6)); c = min(0.35*h, 0.12*r)
        L = [R(0, lambda q: r), R(h-c, lambda q: r), R(h, lambda q: r-c)]
        if kind == 'hex': L += [R(h, six(r*0.56)), R(h*0.25, six(r*0.54))]
        elif kind == 'pin': L += [R(h, lambda q: r*0.55), R(h-0.12*r, lambda q: r*0.48)]
        elif kind == 'dome': L = [R(0, lambda q: r), R(h*0.45, lambda q: r*0.94), R(h*0.8, lambda q: r*0.72), R(h, lambda q: r*0.36)]
        for A, B in zip(L, L[1:]):
            for i in range(n): bm.faces.new([A[i], A[(i+1) % n], B[(i+1) % n], B[i]])
        bm.faces.new(L[-1]); bm.faces.new(L[0][::-1]); p = s._add(name, bm, mat, **k)
        if kind == 'slot': p.cut(s.box('c', tuple(o+a*h), (r*3, r*0.36, r*3), mat) if abs(a.x) > 0.7 else s.box('c', tuple(o+a*h), (r*0.36, r*0.9, r*3), mat))
        return p
    def rail(s, z0, z1, top, mat, at=(0, 0), turn=0.0, den=1.0, start=True):
        """A Picatinny rail (an open standard): top of the rail at the height top, slots every 10 mm"""
        n = int((z1-z0)//10.0); base = [(7.9, -9.6), (7.9, -5.7), (10.5, -3.1)]; tooth = [(10.6, -3.1), (10.6, -2.7), (7.8, 0.0)]; full = lambda h: h+[(-a, b) for a, b in h[::-1]]
        a = s.slab('rail', full(base), z0, z1, mat, plane='front', sym=not turn and not at[0], den=den*0.8); b = s.slab('tooth', full(tooth), z0, z0+4.8, mat, plane='front', sym=not turn and not at[0], den=den)
        for p in (a, b):
            if turn: p.turn((0, 0, 1), turn)
            p.shift(at[0], at[1]+top, 0)
        b.row(n+1 if z0+10*n+4.8 <= z1+0.01 else n, (0, 0, 10.0)); return a, b
