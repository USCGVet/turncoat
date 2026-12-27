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


def build_cad_holo_optic(y_center=0.04, z_rail=0.088):
    """Build a razor-sharp machined hard-surface holographic sight with:
      - Picatinny rail clamp & low-profile base
      - Beveled rectangular protective outer hood + inner optic frame
      - 100% open rectangular viewing window centered at (0, y_center, z_rail + 0.056)
      - 4 recessed rear Torx screws + NV/brightness buttons + side windage/elevation dials
    """
    mesh = bpy.data.meshes.new("cad_holo_optic")
    obj = bpy.data.objects.new("cad_holo_optic", mesh)
    bpy.context.scene.collection.objects.link(obj)

    mat_body = make_anodized_mat("holo_body", (0.045, 0.048, 0.054, 1.0), metallic=0.78, rough=0.32)
    mat_hood = make_anodized_mat("holo_hood", (0.032, 0.035, 0.040, 1.0), metallic=0.84, rough=0.28)
    mat_screw = make_anodized_mat("holo_screw", (0.14, 0.15, 0.16, 1.0), metallic=0.92, rough=0.24)
    mat_btn = make_anodized_mat("holo_btn", (0.08, 0.085, 0.095, 1.0), metallic=0.20, rough=0.65)
    for m in (mat_body, mat_hood, mat_screw, mat_btn):
        obj.data.materials.append(m)

    bm = bmesh.new()

    # 1. Picatinny clamp & lower battery housing (solid block below sight window)
    add_box(bm, 0.0, y_center + 0.012, z_rail + 0.010, 0.038, 0.092, 0.020, mat_idx=0)
    # Rear sloped control block (houses 4 screws + NV/up/down buttons)
    add_box(bm, 0.0, y_center - 0.026, z_rail + 0.024, 0.042, 0.024, 0.024, mat_idx=0)
    # Forward battery hood extension
    add_box(bm, 0.0, y_center + 0.042, z_rail + 0.019, 0.034, 0.036, 0.018, mat_idx=0)
    # Left QD throw lever + clamp nut
    add_box(bm, -0.023, y_center + 0.004, z_rail + 0.008, 0.008, 0.032, 0.013, mat_idx=2)

    # 2. Clean beveled rectangular protective outer hood (4 crisp bars framing a 100% OPEN window!)
    # Window opening: X in [-0.017, +0.017] (34mm wide), Z in [z_rail+0.035, z_rail+0.073] (38mm tall)
    # Center of open window = (0.0, y_center, z_rail + 0.054) = (0.0, 0.04, 0.142)!
    hood_y = y_center - 0.004
    hood_len = 0.054
    win_z_lo = z_rail + 0.035
    win_z_hi = z_rail + 0.073
    win_z_mid = 0.5 * (win_z_lo + win_z_hi)
    win_h = win_z_hi - win_z_lo
    wall_t = 0.0055
    top_t = 0.0055

    # Left & right vertical hood walls
    add_box(bm, -(0.0175 + wall_t * 0.5), hood_y, win_z_mid, wall_t, hood_len, win_h + top_t, mat_idx=1)
    add_box(bm, +(0.0175 + wall_t * 0.5), hood_y, win_z_mid, wall_t, hood_len, win_h + top_t, mat_idx=1)
    # Top protective arch bridge
    add_box(bm, 0.0, hood_y, win_z_hi + top_t * 0.5, 0.035 + 2 * wall_t, hood_len, top_t, mat_idx=1)
    # Inner subtle bezel frame (recessed 1.5mm inside outer hood for authentic dual-wall look!)
    in_len = 0.036
    in_t = 0.0028
    add_box(bm, -(0.0155 + in_t * 0.5), hood_y + 0.002, win_z_mid, in_t, in_len, win_h, mat_idx=0)
    add_box(bm, +(0.0155 + in_t * 0.5), hood_y + 0.002, win_z_mid, in_t, in_len, win_h, mat_idx=0)
    add_box(bm, 0.0, hood_y + 0.002, win_z_hi - in_t * 0.5, 0.031 + 2 * in_t, in_len, in_t, mat_idx=0)
    add_box(bm, 0.0, hood_y + 0.002, win_z_lo + in_t * 0.5, 0.031 + 2 * in_t, in_len, in_t, mat_idx=0)

    # 3. 4 machined recessed rear screws + NV & brightness buttons (clearly visible in ADS!)
    rear_y = y_center - 0.0385
    for sx in (-0.015, +0.015):
        for sz in (z_rail + 0.018, z_rail + 0.031):
            add_cyl(bm, sx, rear_y, sz, 0.0028, 0.0025, axis="Y", segs=12, mat_idx=2)
    # Center NV button + left/right brightness arrows
    add_cyl(bm, 0.0, rear_y, z_rail + 0.029, 0.0036, 0.0022, axis="Y", segs=14, mat_idx=3)
    add_box(bm, -0.007, rear_y, z_rail + 0.020, 0.006, 0.0022, 0.005, mat_idx=3)
    add_box(bm, +0.007, rear_y, z_rail + 0.020, 0.006, 0.0022, 0.005, mat_idx=3)

    # 4. Side windage & elevation adjustment dials
    add_cyl(bm, +0.022, y_center + 0.010, z_rail + 0.024, 0.0045, 0.005, axis="X", segs=14, mat_idx=2)
    add_cyl(bm, +0.022, y_center + 0.024, z_rail + 0.024, 0.0045, 0.005, axis="X", segs=14, mat_idx=2)

    # Subtle bevel on all sharp edges for crisp specular rim highlights!
    bmesh.ops.bevel(
        bm, geom=list(bm.edges), offset=0.0008, segments=2,
        affect="EDGES", clamp_overlap=True
    )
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

    # Cleanly remove ONLY the blobby AI holographic sight sitting on the middle top rail
    # (y in [-0.04, +0.27], z > 0.086), preserving the iron front sight post (y > 0.32) and receiver!
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    to_del = [f for f in bm.faces if -0.04 <= f.calc_center_median().y <= 0.27 and f.calc_center_median().z > 0.086]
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
        ("l", Vector((-0.042, 0.255, -0.025)), Vector((-0.26, 0.06, -0.30))),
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

    # Natural finger curl on both hands:
    # Left hand: 4 fingers curled tightly under handguard, thumb extended slightly forward along left rail!
    for finger in ("index", "middle", "ring", "pinky"):
        for seg, deg in [("01", 42.0), ("02", 52.0), ("03", 38.0)]:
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
                # Right index finger slightly straighter along trigger!
                ang = deg * 0.45 if finger == "index" else deg
                pb.rotation_euler = (math.radians(ang), 0.0, 0.0)

    # Left thumb pointing forward along left side of handguard (classic BF3 1P silhouette!)
    if "thumb_01_l" in rig.pose.bones:
        pb = rig.pose.bones["thumb_01_l"]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = (math.radians(-12.0), math.radians(15.0), math.radians(-22.0))
    if "thumb_02_l" in rig.pose.bones:
        pb = rig.pose.bones["thumb_02_l"]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = (math.radians(8.0), 0.0, 0.0)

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
