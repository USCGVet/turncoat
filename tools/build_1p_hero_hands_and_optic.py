"""Showdown #1: Upgrade Turncoat's 1P Assault Rifle with a machined hard-surface
CAD holographic sight (clean beveled shroud, 4 recessed screws, rear buttons,
100% open sight window) AND build original CC0 MPFB2 gloved 1P tactical hands
(fp_arms_t1.glb & fp_arms_t2.glb) gripping the handguard/foregrip and pistol grip!

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/build_1p_hero_hands_and_optic.py
"""
import math
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Euler, Matrix, Vector
from bl_ext.blender_org.mpfb.services.humanservice import HumanService

ROOT = Path(r"C:\GithubProjs\turncoat")
RAW_WEP = ROOT / "asset_src" / "raw_3d" / "weapons" / "fp_assault_raw.glb"
OUT_DIR = ROOT / "assets" / "models" / "weapons"
OUT_DIR.mkdir(parents=True, exist_ok=True)


def make_anodized_mat(name: str, base_rgba=(0.065, 0.070, 0.078, 1.0), metallic=0.72, rough=0.34):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = base_rgba
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = rough
    return mat


def make_textured_mat(name: str, img_name: str, rgb_fn, size=512, metallic=0.05, rough=0.78):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = rough

    img = bpy.data.images.new(img_name, width=size, height=size, alpha=True)
    y_g, x_g = np.mgrid[0:size, 0:size].astype(np.float32) / float(size)
    arr = rgb_fn(x_g, y_g)
    img.pixels[:] = arr.ravel().tolist()
    img.pack()

    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = img
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    return mat


def add_box(bm, cx, cy, cz, sx, sy, sz, mat_idx=0):
    ret = bmesh.ops.create_cube(bm, size=1.0)
    verts = ret["verts"]
    for v in verts:
        v.co = Vector((v.co.x * sx + cx, v.co.y * sy + cy, v.co.z * sz + cz))
    for f in bm.faces:
        if all(v in verts for v in f.verts):
            f.material_index = mat_idx
    return verts


def add_cyl(bm, cx, cy, cz, r, depth, axis="Y", segs=16, mat_idx=0):
    ret = bmesh.ops.create_cone(
        bm, cap_ends=True, cap_tris=False, segments=segs,
        radius1=r, radius2=r, depth=depth
    )
    verts = ret["verts"]
    rot = Matrix.Identity(3)
    if axis == "Y":
        rot = Matrix.Rotation(math.radians(90.0), 3, "X")
    elif axis == "X":
        rot = Matrix.Rotation(math.radians(90.0), 3, "Y")
    for v in verts:
        v.co = (rot @ v.co) + Vector((cx, cy, cz))
    for f in bm.faces:
        if all(v in verts for v in f.verts):
            f.material_index = mat_idx
    return verts


def add_rounded_frame(bm, y_center, length, half_w_in, half_w_out, z_lo_in, z_hi_in, z_lo_out, z_hi_out,
                      r_in=0.006, r_out=0.009, segs=8, mat_idx=1):
    """Extrude a smooth rounded-corner rectangular tubular hood/bezel along Y with true circular corner fillets!"""
    def rounded_rect_pts(hw, zlo, zhi, r):
        pts = []
        # 4 corners: top-right, top-left, bottom-left, bottom-right (CCW in X-Z)
        corners = [
            ( hw - r, zhi - r, 0.0,           0.5 * math.pi),
            (-hw + r, zhi - r, 0.5 * math.pi, math.pi),
            (-hw + r, zlo + r, math.pi,       1.5 * math.pi),
            ( hw - r, zlo + r, 1.5 * math.pi, 2.0 * math.pi),
        ]
        for cx, cz, a0, a1 in corners:
            for s in range(segs + 1):
                a = a0 + (a1 - a0) * (s / segs)
                pts.append((cx + r * math.cos(a), cz + r * math.sin(a)))
        return pts

    in_pts = rounded_rect_pts(half_w_in, z_lo_in, z_hi_in, r_in)
    out_pts = rounded_rect_pts(half_w_out, z_lo_out, z_hi_out, r_out)
    n = len(in_pts)
    y0 = y_center - 0.5 * length
    y1 = y_center + 0.5 * length

    v_in0  = [bm.verts.new((x, y0, z)) for (x, z) in in_pts]
    v_in1  = [bm.verts.new((x, y1, z)) for (x, z) in in_pts]
    v_out0 = [bm.verts.new((x, y0, z)) for (x, z) in out_pts]
    v_out1 = [bm.verts.new((x, y1, z)) for (x, z) in out_pts]

    for i in range(n):
        j = (i + 1) % n
        quads = [
            (v_out0[i], v_out0[j], v_in0[j], v_in0[i]),   # rear face
            (v_in1[i],  v_in1[j],  v_out1[j], v_out1[i]), # front face
            (v_out0[i], v_out1[i], v_out1[j], v_out0[j]), # outer wall
            (v_in0[j],  v_in1[j],  v_in1[i],  v_in0[i]),  # inner aperture wall
        ]
        for q in quads:
            try:
                f = bm.faces.new(q)
                f.material_index = mat_idx
            except ValueError:
                pass


def add_phillips_screw(bm, cx, rear_y, cz, r=0.0030, mat_rim=2, mat_slot=1):
    """Build a crisp machined Phillips-head screw on the rear face (-Y) with outer washer rim + recessed '+' cross slot."""
    # Recessed washer bezel + flat screw head
    add_cyl(bm, cx, rear_y + 0.0002, cz, r * 1.18, 0.0008, axis="Y", segs=16, mat_idx=mat_slot)
    add_cyl(bm, cx, rear_y - 0.0003, cz, r * 0.96, 0.0010, axis="Y", segs=16, mat_idx=mat_rim)
    # Crisp dark '+' Phillips cross-slot on the front (-Y) face of the screw head
    slot_w = r * 0.34
    slot_l = r * 1.48
    add_box(bm, cx, rear_y - 0.00085, cz, slot_l, 0.0005, slot_w, mat_idx=mat_slot)
    add_box(bm, cx, rear_y - 0.00085, cz, slot_w, 0.0005, slot_l, mat_idx=mat_slot)


def add_unified_housing_shell(bm, y0, y1, half_w_bot, half_w_top, z_bot, z_top,
                              r_top=0.0085, r_bot=0.0045, top_bow=0.0040, segs=8, mat_idx=1):
    """Build a single unified monolithic optic chassis with a gentle upward-bowed top arch!"""
    pts = []
    # Top-right rounded corner
    cx, cz = half_w_top - r_top, z_top - r_top
    for s in range(segs + 1):
        a = 0.0 + 0.5 * math.pi * (s / segs)
        pts.append((cx + r_top * math.cos(a), cz + r_top * math.sin(a)))
    # Top arch intermediate points (smooth upward bow across top edge!)
    x_tr = half_w_top - r_top
    x_tl = -half_w_top + r_top
    for s in range(1, segs):
        u = s / segs
        x = x_tr * (1.0 - u) + x_tl * u
        pts.append((x, z_top))
    # Top-left rounded corner
    cx, cz = -half_w_top + r_top, z_top - r_top
    for s in range(segs + 1):
        a = 0.5 * math.pi + 0.5 * math.pi * (s / segs)
        pts.append((cx + r_top * math.cos(a), cz + r_top * math.sin(a)))
    # Bottom-left subtle chamfered corner
    cx, cz = -half_w_bot + r_bot, z_bot + r_bot
    for s in range(segs + 1):
        a = math.pi + 0.5 * math.pi * (s / segs)
        pts.append((cx + r_bot * math.cos(a), cz + r_bot * math.sin(a)))
    # Bottom-right subtle chamfered corner
    cx, cz = half_w_bot - r_bot, z_bot + r_bot
    for s in range(segs + 1):
        a = 1.5 * math.pi + 0.5 * math.pi * (s / segs)
        pts.append((cx + r_bot * math.cos(a), cz + r_bot * math.sin(a)))

    # Apply smooth parabolic upward bow to upper half of profile so top edge curves gracefully upward
    if top_bow != 0.0:
        z_mid = 0.5 * (z_bot + z_top)
        hw = max(1e-4, half_w_top)
        bowed = []
        for (x, z) in pts:
            if z > z_mid:
                w_z = (z - z_mid) / max(1e-4, z_top - z_mid)
                w_x = max(0.0, 1.0 - (x / hw) ** 2)
                z = z + top_bow * (w_z ** 1.6) * w_x
            bowed.append((x, z))
        pts = bowed
    return pts


def build_cad_holo_optic(y_center=0.055, z_rail=0.086):
    """Build a single unified, wide-landscape hard-surface holographic sight:
      - One continuous monolithic tapered chassis from Picatinny clamp up through the rounded hood (no box-on-box seam!)
      - Wide LANDSCAPE viewing window (48mm wide x 30mm tall) with smooth rounded corners
      - 4 machined Phillips-head screws ('+' cross-slots!) on the rear face + flush NV/brightness controls
      - Razor-sharp 1-MOA pinpoint red-orange dot + thin 65-MOA holographic ring dead-center in the window!
    """
    mesh = bpy.data.meshes.new("cad_holo_optic")
    obj = bpy.data.objects.new("cad_holo_optic", mesh)
    bpy.context.scene.collection.objects.link(obj)

    mat_body  = make_anodized_mat("holo_body",  (0.030, 0.033, 0.038, 1.0), metallic=0.76, rough=0.36)
    mat_hood  = make_anodized_mat("holo_hood",  (0.022, 0.025, 0.029, 1.0), metallic=0.82, rough=0.30)
    mat_screw = make_anodized_mat("holo_screw", (0.062, 0.066, 0.072, 1.0), metallic=0.90, rough=0.28)
    mat_slot  = make_anodized_mat("holo_slot",  (0.008, 0.009, 0.011, 1.0), metallic=0.40, rough=0.80)
    mat_btn   = make_anodized_mat("holo_btn",   (0.038, 0.041, 0.046, 1.0), metallic=0.18, rough=0.70)

    mat_dot = bpy.data.materials.new("holo_red_dot")
    mat_dot.use_nodes = True
    nt = mat_dot.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (1.0, 0.16, 0.05, 1.0)
    if "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value = (1.0, 0.18, 0.04, 1.0)
        bsdf.inputs["Emission Strength"].default_value = 9.0
    bsdf.inputs["Roughness"].default_value = 0.1

    for m in (mat_body, mat_hood, mat_screw, mat_slot, mat_btn, mat_dot):
        obj.data.materials.append(m)

    bm = bmesh.new()

    # Window geometry: EXPANSIVE WIDE LANDSCAPE (54mm wide x 34mm tall) with slim 3.2mm sleek enclosure
    # and a graceful upward-bowed top arch!
    hood_y = y_center - 0.002
    hood_len = 0.052
    z_win_mid = z_rail + 0.056  # 0.142 (matches engine sight.y = 0.142!)
    win_half_w = 0.0272         # 54.4mm wide lens!
    win_half_h = 0.0170         # 34.0mm tall lens! (1.6:1 landscape)
    z_lo_in = z_win_mid - win_half_h  # z_rail + 0.039
    z_hi_in = z_win_mid + win_half_h  # z_rail + 0.073

    # 1. SINGLE UNIFIED SLEEK MONOLITHIC CHASSIS (thin 3.2mm side/top walls, bowed upward top arch!)
    z_base_bot = z_rail + 0.009
    z_hood_top = z_hi_in + 0.0036
    out_pts = add_unified_housing_shell(
        bm, hood_y - 0.5 * hood_len, hood_y + 0.5 * hood_len,
        half_w_bot=0.0312, half_w_top=0.0304,
        z_bot=z_base_bot, z_top=z_hood_top,
        r_top=0.0095, r_bot=0.0045, top_bow=0.0046, segs=8, mat_idx=1,
    )
    # Inner landscape window cutout (matching vertex count & matching upward top bow!)
    in_pts = add_unified_housing_shell(
        bm, hood_y - 0.5 * hood_len, hood_y + 0.5 * hood_len,
        half_w_bot=win_half_w, half_w_top=win_half_w,
        z_bot=z_lo_in, z_top=z_hi_in,
        r_top=0.0072, r_bot=0.0052, top_bow=0.0042, segs=8, mat_idx=1,
    )
    n = len(out_pts)
    y0 = hood_y - 0.5 * hood_len
    y1 = hood_y + 0.5 * hood_len
    v_out0 = [bm.verts.new((x, y0, z)) for (x, z) in out_pts]
    v_out1 = [bm.verts.new((x, y1, z)) for (x, z) in out_pts]
    v_in0  = [bm.verts.new((x, y0, z)) for (x, z) in in_pts]
    v_in1  = [bm.verts.new((x, y1, z)) for (x, z) in in_pts]

    for i in range(n):
        j = (i + 1) % n
        quads = [
            (v_out0[i], v_out0[j], v_in0[j], v_in0[i]),   # unified rear face (control panel + slim hood bezel)
            (v_in1[i],  v_in1[j],  v_out1[j], v_out1[i]), # unified front face
            (v_out0[i], v_out1[i], v_out1[j], v_out0[j]), # continuous smooth outer housing wall
            (v_in0[j],  v_in1[j],  v_in1[i],  v_in0[i]),  # smooth inner landscape lens aperture
        ]
        for q in quads:
            try:
                f = bm.faces.new(q)
                f.material_index = 1
            except ValueError:
                pass

    # Subtle recessed inner lens bezel lip matching the bowed landscape arch!
    in_lip_out = add_unified_housing_shell(
        bm, hood_y - 0.010, hood_y + 0.016,
        half_w_bot=win_half_w + 0.0008, half_w_top=win_half_w + 0.0008,
        z_bot=z_lo_in - 0.0008, z_top=z_hi_in + 0.0008,
        r_top=0.0074, r_bot=0.0054, top_bow=0.0042, segs=8, mat_idx=0,
    )
    in_lip_in = add_unified_housing_shell(
        bm, hood_y - 0.010, hood_y + 0.016,
        half_w_bot=win_half_w - 0.0009, half_w_top=win_half_w - 0.0009,
        z_bot=z_lo_in + 0.0009, z_top=z_hi_in - 0.0009,
        r_top=0.0068, r_bot=0.0048, top_bow=0.0042, segs=8, mat_idx=0,
    )
    ly0, ly1 = hood_y - 0.009, hood_y + 0.015
    vo0 = [bm.verts.new((x, ly0, z)) for (x, z) in in_lip_out]
    vo1 = [bm.verts.new((x, ly1, z)) for (x, z) in in_lip_out]
    vi0 = [bm.verts.new((x, ly0, z)) for (x, z) in in_lip_in]
    vi1 = [bm.verts.new((x, ly1, z)) for (x, z) in in_lip_in]
    for i in range(len(in_lip_out)):
        j = (i + 1) % len(in_lip_out)
        for q in [(vo0[i], vo0[j], vi0[j], vi0[i]), (vi1[i], vi1[j], vo1[j], vo1[i]), (vi0[j], vi1[j], vi1[i], vi0[i])]:
            try:
                f = bm.faces.new(q)
                f.material_index = 0
            except ValueError:
                pass

    # Integrated forward battery compartment + low-profile Picatinny rail clamp underneath
    add_box(bm, 0.0, y1 + 0.015, z_rail + 0.019, 0.044, 0.034, 0.020, mat_idx=0)
    add_box(bm, 0.0, hood_y + 0.010, z_rail + 0.005, 0.044, 0.080, 0.009, mat_idx=0)
    # Left QD clamp lever + right windage/elevation turrets
    add_box(bm, -0.032, hood_y + 0.005, z_rail + 0.014, 0.005, 0.028, 0.011, mat_idx=2)
    add_cyl(bm, +0.031, hood_y + 0.006, z_rail + 0.024, 0.0038, 0.004, axis="X", segs=14, mat_idx=2)
    add_cyl(bm, +0.031, hood_y + 0.018, z_rail + 0.024, 0.0038, 0.004, axis="X", segs=14, mat_idx=2)

    # 2. 4 MACHINED PHILLIPS-HEAD SCREWS ('+' cross-slots!) on the compact rear control face!
    rear_y = y0
    for sx in (-0.0225, +0.0225):
        for sz in (z_rail + 0.0165, z_rail + 0.0320):
            add_phillips_screw(bm, sx, rear_y, sz, r=0.0030, mat_rim=2, mat_slot=3)

    # Flush recessed NV circle button & subtle left/right brightness control pads between the screws
    add_cyl(bm, 0.0, rear_y - 0.0004, z_rail + 0.0295, 0.0038, 0.0008, axis="Y", segs=16, mat_idx=4)
    add_box(bm, -0.0085, rear_y - 0.0004, z_rail + 0.0195, 0.0070, 0.0008, 0.0050, mat_idx=4)
    add_box(bm, +0.0085, rear_y - 0.0004, z_rail + 0.0195, 0.0070, 0.0008, 0.0050, mat_idx=4)

    # 3. Clean machined MIL-STD-1913 Picatinny top rail capping the entire upper receiver & handguard
    #    (eliminates any jagged AI mesh seam along the top of the barrel/handguard!)
    add_box(bm, 0.0, 0.165, z_rail - 0.005, 0.025, 0.50, 0.012, mat_idx=0)  # solid beveled upper receiver spine
    add_box(bm, 0.0, 0.165, z_rail + 0.001, 0.021, 0.48, 0.005, mat_idx=1)  # Picatinny rail base
    for ri in range(28):
        ry = -0.065 + ri * 0.0165
        if 0.015 <= ry <= 0.110:
            continue  # under optic clamp
        add_box(bm, 0.0, ry, z_rail + 0.0038, 0.0225, 0.0095, 0.0035, mat_idx=1)
    # Clean low-profile folded front gas block & steel barrel collar at front of handguard
    add_box(bm, 0.0, 0.425, z_rail - 0.010, 0.024, 0.042, 0.022, mat_idx=0)
    add_cyl(bm, 0.0, 0.495, z_rail - 0.018, 0.0095, 0.145, axis="Y", segs=18, mat_idx=1)  # clean steel barrel
    add_cyl(bm, 0.0, 0.568, z_rail - 0.018, 0.0120, 0.042, axis="Y", segs=16, mat_idx=2)  # machined flash hider

    # 4. Razor-sharp 1-MOA pinpoint red-orange dot + thin 65-MOA holographic ring dead-center in landscape window!
    ret_z = z_win_mid
    ret_y = hood_y + 0.004
    # Pinpoint 1-MOA center dot (0.52mm radius — crisp, never covers the target!)
    add_cyl(bm, 0.0, ret_y, ret_z, 0.00052, 0.0004, axis="Y", segs=12, mat_idx=5)
    # Thin outer holographic ring (4.6mm radius, 0.42mm stroke) + 4 fine cardinal ticks
    ring_segs = 32
    r0, r1 = 0.0043, 0.00475
    r_v0 = [bm.verts.new((r0 * math.cos(2 * math.pi * i / ring_segs), ret_y, ret_z + r0 * math.sin(2 * math.pi * i / ring_segs))) for i in range(ring_segs)]
    r_v1 = [bm.verts.new((r1 * math.cos(2 * math.pi * i / ring_segs), ret_y, ret_z + r1 * math.sin(2 * math.pi * i / ring_segs))) for i in range(ring_segs)]
    for i in range(ring_segs):
        j = (i + 1) % ring_segs
        try:
            f1 = bm.faces.new((r_v0[i], r_v1[i], r_v1[j], r_v0[j]))
            f1.material_index = 5
            f2 = bm.faces.new((r_v0[j], r_v1[j], r_v1[i], r_v0[i]))
            f2.material_index = 5
        except ValueError:
            pass
    add_box(bm,  0.0,    ret_y, ret_z + 0.0054, 0.00045, 0.0003, 0.0014, mat_idx=5)
    add_box(bm,  0.0,    ret_y, ret_z - 0.0054, 0.00045, 0.0003, 0.0014, mat_idx=5)
    add_box(bm, -0.0054, ret_y, ret_z,          0.0014, 0.0003, 0.00045, mat_idx=5)
    add_box(bm, +0.0054, ret_y, ret_z,          0.0014, 0.0003, 0.00045, mat_idx=5)

    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.shade_smooth()
    return obj


def upgrade_fp_assault_with_cad_optic():
    """Replace the blobby AI optic on fp_assault.glb with our razor-sharp CAD holo sight."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(RAW_WEP))
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    verts = [v.co for v in obj.data.vertices]
    span_x = max(v.x for v in verts) - min(v.x for v in verts)
    span_y = max(v.y for v in verts) - min(v.y for v in verts)
    if span_x > span_y:
        obj.rotation_mode = "XYZ"
        obj.rotation_euler = Euler((0.0, 0.0, math.radians(90.0)), "XYZ")
        bpy.ops.object.transform_apply(location=False, rotation=True, scale=False)

    verts = [v.co for v in obj.data.vertices]
    min_x, max_x = min(v.x for v in verts), max(v.x for v in verts)
    min_y, max_y = min(v.y for v in verts), max(v.y for v in verts)
    min_z, max_z = min(v.z for v in verts), max(v.z for v in verts)
    scale = 0.92 / max(1e-4, max_y - min_y)
    cx, cy, cz = 0.5 * (min_x + max_x), 0.5 * (min_y + max_y), 0.5 * (min_z + max_z)
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale + 0.13, (v.co.z - cz) * scale))
    obj.data.update()

    # Sharpen the TRELLIS.2 rifle body PBR albedo
    for mat in obj.data.materials:
        if not mat or not mat.use_nodes:
            continue
        bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf and bsdf.inputs["Base Color"].is_linked:
            src = bsdf.inputs["Base Color"].links[0].from_socket.node
            if src.type == "TEX_IMAGE" and src.image and src.image.size[0] >= 512:
                img = src.image
                w, h = img.size[0], img.size[1]
                arr = np.array(img.pixels[:], dtype=np.float32).reshape((h, w, 4))
                rgb = arr[:, :, :3]
                pad = np.pad(rgb, ((1, 1), (1, 1), (0, 0)), mode="edge")
                blur = (
                    pad[:-2, :-2] + pad[:-2, 1:-1] + pad[:-2, 2:] +
                    pad[1:-1, :-2] + pad[1:-1, 1:-1] + pad[1:-1, 2:] +
                    pad[2:, :-2] + pad[2:, 1:-1] + pad[2:, 2:]
                ) / 9.0
                arr[:, :, :3] = np.clip((rgb + (rgb - blur) * 0.85 - 0.5) * 1.14 + 0.49, 0.0, 1.0)
                img.pixels[:] = arr.ravel().tolist()
                img.pack()

    # Cleanly remove the blobby AI holographic sight, jagged top rail & tall front iron sight post
    # (y >= -0.08, z > 0.074) — replaced cleanly by our machined Picatinny top rail + gas block + barrel!
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    to_del = [f for f in bm.faces if f.calc_center_median().y >= -0.08 and f.calc_center_median().z > 0.074]
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context="FACES")
        bm.to_mesh(obj.data)
        obj.data.update()
        print(f"Removed {len(to_del)} blobby AI optic faces from fp_assault")
    bm.free()
    bpy.ops.object.shade_smooth()

    # Mount our razor-sharp machined CAD holographic sight on the top rail!
    optic = build_cad_holo_optic(y_center=0.055, z_rail=0.086)

    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    optic.select_set(True)
    bpy.context.view_layer.objects.active = obj
    dst = OUT_DIR / "fp_assault.glb"
    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        use_selection=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=92,
    )
    print(f"Exported upgraded {dst.name}: {dst.stat().st_size / 1024:.1f} KB")


def build_gloved_1p_arms(team: int):
    """Build original 1P gloved tactical forearms + hands gripping fp_assault.glb
    using CC0 MPFB2's real 5-finger hand geometry + tactical glove/sleeve PBR."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    donor = HumanService.create_human()
    rig = HumanService.add_builtin_rig(donor, "game_engine", import_weights=True)
    d_zs = [v.co.z for v in donor.data.vertices]
    d_scale = 1.80 / max(1e-4, max(d_zs) - min(d_zs))
    rig.scale = (d_scale, d_scale, d_scale)
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action="DESELECT")
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)

    # Keep ONLY left & right forearms + hands (vertices weighted to lowerarm/hand/finger bones!)
    arm_groups = {
        vg.index for vg in donor.vertex_groups
        if any(k in vg.name for k in ("lowerarm_", "hand_", "thumb_", "index_", "middle_", "ring_", "pinky_", "upperarm_"))
    }
    hand_groups = {
        vg.index for vg in donor.vertex_groups
        if any(k in vg.name for k in ("hand_", "thumb_", "index_", "middle_", "ring_", "pinky_"))
    }

    # Pose arms cleanly in Blender 1P weapon space:
    # Note: fp_assault.glb has +Y = barrel forward, +Z = up, +X = right!
    # MPFB2 human faces -Y, so rotate rig 180 deg around Z so human faces +Y (same as 1P weapon)!
    rig.rotation_mode = "XYZ"
    rig.rotation_euler = (0.0, 0.0, math.radians(180.0))
    # Position human chest/shoulders behind & slightly below rifle origin (0,0,0)
    rig.location = Vector((-0.07, -0.34, -1.36))
    bpy.context.view_layer.update()

    # Pose left hand wrapping under/left of handguard (y=+0.24, x=-0.032, z=-0.015) with thumb forward along left rail!
    # Pose right hand gripping pistol grip (y=-0.06, x=+0.015, z=-0.085)!
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="POSE")

    ik_targets = [
        # Left hand cradling directly under the front handguard so upturned palm + straightened fingers are clearly visible!
        ("l", Vector((-0.024, 0.335, -0.012)), Vector((-0.24, 0.12, -0.26))),
        ("r", Vector(( 0.022, -0.075, -0.095)), Vector(( 0.24, -0.22, -0.34))),
    ]
    for side, tgt, pole in ik_targets:
        t_obj = bpy.data.objects.new(f"fp_ik_{side}", None)
        t_obj.location = tgt
        bpy.context.scene.collection.objects.link(t_obj)
        p_obj = bpy.data.objects.new(f"fp_pole_{side}", None)
        p_obj.location = pole
        bpy.context.scene.collection.objects.link(p_obj)
        pb = rig.pose.bones[f"lowerarm_{side}"]
        ik = pb.constraints.new("IK")
        ik.target = t_obj
        ik.pole_target = p_obj
        ik.pole_angle = math.radians(-90.0)
        ik.chain_count = 2

    # Supinate left wrist/hand (+Y roll) so PALM faces UPWARD cradling the underside of the handguard!
    if "hand_l" in rig.pose.bones:
        pb = rig.pose.bones["hand_l"]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = (math.radians(-6.0), math.radians(+72.0), math.radians(-12.0))

    # Left hand: straightened, gently relaxed fingers cradling the underside/right of the handguard;
    # Right hand: firm combat grip around pistol grip (index slightly straighter on trigger).
    for finger in ("index", "middle", "ring", "pinky"):
        for seg, deg in [("01", 12.0), ("02", 14.0), ("03", 10.0)]:
            bname = f"{finger}_{seg}_l"
            if bname in rig.pose.bones:
                pb = rig.pose.bones[bname]
                pb.rotation_mode = "XYZ"
                pb.rotation_euler = (math.radians(deg), 0.0, 0.0)
        for seg, deg in [("01", 50.0), ("02", 58.0), ("03", 42.0)]:
            bname = f"{finger}_{seg}_r"
            if bname in rig.pose.bones:
                pb = rig.pose.bones[bname]
                pb.rotation_mode = "XYZ"
                ang = deg * 0.45 if finger == "index" else deg
                pb.rotation_euler = (math.radians(ang), 0.0, 0.0)

    # Left thumb straightened forward cleanly along the left side of the handguard
    if "thumb_01_l" in rig.pose.bones:
        pb = rig.pose.bones["thumb_01_l"]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = (math.radians(-6.0), math.radians(10.0), math.radians(-10.0))
    if "thumb_02_l" in rig.pose.bones:
        pb = rig.pose.bones["thumb_02_l"]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = (math.radians(4.0), 0.0, 0.0)

    bpy.context.view_layer.update()
    bpy.ops.object.mode_set(mode="OBJECT")

    # Bake armature deformation into mesh (clear MPFB2 shape keys first!)
    bpy.ops.object.select_all(action="DESELECT")
    donor.select_set(True)
    bpy.context.view_layer.objects.active = donor
    if donor.data.shape_keys:
        donor.shape_key_clear()
    for mod in list(donor.modifiers):
        if mod.type == "ARMATURE":
            bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Delete all non-arm vertices (keep forearms + hands only) and assign glove vs sleeve materials!
    # Also inflate slightly (1.5mm) for realistic padded tactical glove/sleeve thickness.
    sleeve_rgb = (lambda x, y: np.stack([
        0.24 + 0.06 * np.sin(x * 48) * np.cos(y * 36) + 0.03 * np.sin(x * 160),
        0.23 + 0.05 * np.sin(x * 48) * np.cos(y * 36) + 0.02 * np.sin(y * 160),
        0.18 + 0.04 * np.sin(x * 48) * np.cos(y * 36),
        np.ones_like(x),
    ], axis=-1).clip(0.0, 1.0)) if team == 1 else (lambda x, y: np.stack([
        0.13 + 0.04 * np.sin(x * 52) * np.cos(y * 40),
        0.14 + 0.04 * np.sin(x * 52) * np.cos(y * 40),
        0.16 + 0.05 * np.sin(x * 52) * np.cos(y * 40),
        np.ones_like(x),
    ], axis=-1).clip(0.0, 1.0))

    glove_rgb = (lambda x, y: np.stack([
        0.17 + 0.035 * np.sin(x * 140) * np.cos(y * 140),
        0.18 + 0.035 * np.sin(x * 140) * np.cos(y * 140),
        0.14 + 0.025 * np.sin(x * 140) * np.cos(y * 140),
        np.ones_like(x),
    ], axis=-1).clip(0.0, 1.0)) if team == 1 else (lambda x, y: np.stack([
        0.09 + 0.025 * np.sin(x * 140) * np.cos(y * 140),
        0.095 + 0.025 * np.sin(x * 140) * np.cos(y * 140),
        0.105 + 0.025 * np.sin(x * 140) * np.cos(y * 140),
        np.ones_like(x),
    ], axis=-1).clip(0.0, 1.0))

    mat_sleeve = make_textured_mat(f"fp_sleeve_t{team}", f"fp_sleeve_t{team}_tex", sleeve_rgb, size=512, metallic=0.02, rough=0.84)
    mat_glove  = make_textured_mat(f"fp_glove_t{team}",  f"fp_glove_t{team}_tex",  glove_rgb,  size=512, metallic=0.06, rough=0.72)
    donor.data.materials.clear()
    donor.data.materials.append(mat_sleeve)
    donor.data.materials.append(mat_glove)

    # Identify which vertices belong to arm/forearm vs hand/glove before deleting body
    vert_keep = set()
    vert_is_glove = set()
    for v in donor.data.vertices:
        arm_w = sum(g.weight for g in v.groups if g.group in arm_groups)
        hand_w = sum(g.weight for g in v.groups if g.group in hand_groups)
        if arm_w > 0.35 and v.co.y > -0.30:
            vert_keep.add(v.index)
            if hand_w > 0.25 or v.co.y > 0.14:
                vert_is_glove.add(v.index)

    bm = bmesh.new()
    bm.from_mesh(donor.data)
    bm.verts.ensure_lookup_table()
    # Slight outward normal offset for glove/sleeve thickness
    for v in bm.verts:
        if v.index in vert_is_glove:
            v.co += v.normal * 0.0022
        elif v.index in vert_keep:
            v.co += v.normal * 0.0040
    for f in bm.faces:
        if any(v.index in vert_is_glove for v in f.verts):
            f.material_index = 1
        else:
            f.material_index = 0
    del_verts = [v for v in bm.verts if v.index not in vert_keep]
    bmesh.ops.delete(bm, geom=del_verts, context="VERTS")
    bm.to_mesh(donor.data)
    bm.free()
    donor.data.update()
    bpy.ops.object.shade_smooth()

    # Clean scene to only donor arms
    for o in list(bpy.context.scene.objects):
        if o != donor:
            bpy.data.objects.remove(o, do_unlink=True)

    dst = OUT_DIR / f"fp_arms_t{team}.glb"
    bpy.ops.object.select_all(action="DESELECT")
    donor.select_set(True)
    bpy.context.view_layer.objects.active = donor
    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        use_selection=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=92,
    )
    print(f"Exported {dst.name}: {len(donor.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def main():
    upgrade_fp_assault_with_cad_optic()
    build_gloved_1p_arms(1)
    build_gloved_1p_arms(2)
    print("HERO_1P_HANDS_AND_OPTIC_DONE")


if __name__ == "__main__":
    main()
