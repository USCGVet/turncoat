"""Build Turncoat's original, multi-part PBR 1P/3P weapon library (5 kits + Spy knife).

All weapons are oriented in Turncoat's exact 1P/3P LH weapon space:
  +X = right, +Y = up, +Z = muzzle forward (mapped to Blender X, Z, Y).
  Receiver origin sits at (0, 0, 0) with sight anchors matching turncoat_open_loader.cpp.

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/build_weapons.py
"""
import math
from pathlib import Path

import bmesh
import bpy

TEX_ROOT = Path(r"C:\GithubProjs\turncoat\assets\textures\pbr")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\weapons")
OUT_DIR.mkdir(parents=True, exist_ok=True)


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def find_tex(slot, kind):
    suffix = "color" if kind == "Color" else "normal"
    p = TEX_ROOT / f"{slot}_{suffix}.jpg"
    return str(p) if p.exists() else None


def make_mat(name, slot=None, tint=(1.0, 1.0, 1.0, 1.0), roughness=0.45, metallic=0.6):
    m = bpy.data.materials.new(name=name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = tint
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    if slot:
        col_path = find_tex(slot, "Color")
        nrm_path = find_tex(slot, "NormalGL")
        if col_path:
            img = bpy.data.images.load(col_path, check_existing=True)
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = img
            if tint != (1.0, 1.0, 1.0, 1.0):
                mix = nt.nodes.new("ShaderNodeMix")
                mix.data_type = "RGBA"
                mix.blend_type = "MULTIPLY"
                mix.inputs["Factor"].default_value = 1.0
                mix.inputs[7].default_value = tint
                nt.links.new(tex.outputs["Color"], mix.inputs[6])
                nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
            else:
                nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        if nrm_path:
            nimg = bpy.data.images.load(nrm_path, check_existing=True)
            nimg.colorspace_settings.name = "Non-Color"
            ntex = nt.nodes.new("ShaderNodeTexImage")
            ntex.image = nimg
            nmap = nt.nodes.new("ShaderNodeNormalMap")
            nmap.inputs["Strength"].default_value = 0.65
            nt.links.new(ntex.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def add_box(col, name, ex, ey, ez, sx, sy, sz, mat, bevel=0.002, pitch_deg=0.0):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(sx, sz, sy), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=min(bevel, min(sx, sy, sz) * 0.25), segments=1, affect="EDGES")
    uv_layer = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        n = f.normal
        for loop in f.loops:
            v = loop.vert.co
            if abs(n.z) > 0.5:
                loop[uv_layer].uv = (v.x * 4.0, v.y * 4.0)
            elif abs(n.x) > 0.5:
                loop[uv_layer].uv = (v.y * 4.0, v.z * 4.0)
            else:
                loop[uv_layer].uv = (v.x * 4.0, v.z * 4.0)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = (ex, ez, ey)
    if pitch_deg != 0.0:
        obj.rotation_euler = (math.radians(pitch_deg), 0.0, 0.0)
    obj.data.materials.append(mat)
    col.objects.link(obj)
    return obj


def add_barrel(col, name, ex, ey, ez, radius, length, mat, segs=14):
    """Cylinder aligned along Engine +Z (Blender +Y)."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=radius, radius2=radius, depth=length)
    uv_layer = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            v = loop.vert.co
            loop[uv_layer].uv = (v.x * 8.0, v.z * 3.0)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = (ex, ez, ey)
    obj.rotation_euler = (math.radians(90.0), 0.0, 0.0)
    obj.data.materials.append(mat)
    col.objects.link(obj)
    return obj


def add_rail(col, prefix, y_top, z_start, z_end, mat, width=0.021):
    z = z_start
    idx = 0
    while z <= z_end:
        add_box(col, f"{prefix}_{idx}", 0.0, y_top, z, width, 0.005, 0.008, mat, bevel=0.0008)
        z += 0.015
        idx += 1


def export_glb(filename):
    path = OUT_DIR / filename
    bpy.ops.export_scene.gltf(
        filepath=str(path),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=85,
    )
    print(f"  {filename:<22} {path.stat().st_size / 1024:7.1f} KB")


def weapon_palette():
    return {
        "steel":   make_mat("w_steel",   "metal",   tint=(0.18, 0.19, 0.21, 1.0), roughness=0.36, metallic=0.88),
        "dark":    make_mat("w_dark",    "metal",   tint=(0.10, 0.11, 0.12, 1.0), roughness=0.42, metallic=0.82),
        "polymer": make_mat("w_polymer", "asphalt", tint=(0.14, 0.15, 0.16, 1.0), roughness=0.62, metallic=0.08),
        "tan":     make_mat("w_tan",     "plaster", tint=(0.56, 0.50, 0.39, 1.0), roughness=0.58, metallic=0.05),
        "olive":   make_mat("w_olive",   "metal",   tint=(0.24, 0.28, 0.20, 1.0), roughness=0.52, metallic=0.35),
        "lens":    make_mat("w_lens",    None,      tint=(0.12, 0.42, 0.55, 1.0), roughness=0.08, metallic=0.25),
        "brass":   make_mat("w_brass",   "metal",   tint=(0.76, 0.60, 0.24, 1.0), roughness=0.28, metallic=0.92),
    }


def build_assault():
    """Kit 0: TC-416 Tactical Assault Rifle w/ Holo Reflex Optic & Quad Rail."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    # Upper & lower receiver
    add_box(col, "upper", 0.0, 0.022, 0.02, 0.040, 0.044, 0.24, p["steel"], bevel=0.004)
    add_box(col, "lower", 0.0, -0.014, 0.00, 0.036, 0.038, 0.21, p["dark"], bevel=0.003)
    add_box(col, "ejection", 0.021, 0.022, 0.04, 0.004, 0.018, 0.055, p["dark"])
    # Quad-rail ventilated handguard
    add_box(col, "handguard", 0.0, 0.020, 0.24, 0.046, 0.048, 0.23, p["polymer"], bevel=0.005)
    add_rail(col, "rail", 0.046, -0.08, 0.34, p["dark"])
    # Barrel, gas block, flash hider
    add_barrel(col, "barrel", 0.0, 0.022, 0.44, 0.010, 0.24, p["steel"])
    add_box(col, "gas_block", 0.0, 0.026, 0.37, 0.024, 0.036, 0.030, p["dark"])
    add_barrel(col, "flash_hider", 0.0, 0.022, 0.57, 0.013, 0.052, p["dark"])
    # Collapsible tactical stock + buffer tube
    add_barrel(col, "buffer", 0.0, 0.020, -0.19, 0.015, 0.18, p["steel"])
    add_box(col, "stock_body", 0.0, 0.002, -0.27, 0.038, 0.095, 0.12, p["polymer"], bevel=0.005)
    add_box(col, "buttpad", 0.0, -0.002, -0.33, 0.040, 0.105, 0.018, p["dark"], bevel=0.003)
    # Ergonomic pistol grip + trigger guard + curved 30-rd magazine
    add_box(col, "grip", 0.0, -0.072, -0.078, 0.030, 0.105, 0.038, p["polymer"], bevel=0.004, pitch_deg=-18.0)
    add_box(col, "mag_top", 0.0, -0.075, 0.055, 0.026, 0.095, 0.058, p["dark"], bevel=0.003, pitch_deg=6.0)
    add_box(col, "mag_bot", 0.0, -0.145, 0.068, 0.025, 0.065, 0.056, p["dark"], bevel=0.003, pitch_deg=14.0)
    # Tactical holographic optic aligned to sight=(0.0, 0.082, -0.080)
    add_box(col, "holo_base", 0.0, 0.056, -0.04, 0.034, 0.018, 0.082, p["dark"], bevel=0.002)
    add_box(col, "holo_hood_l", -0.018, 0.080, -0.04, 0.005, 0.034, 0.066, p["steel"])
    add_box(col, "holo_hood_r",  0.018, 0.080, -0.04, 0.005, 0.034, 0.066, p["steel"])
    add_box(col, "holo_hood_t",  0.000, 0.096, -0.04, 0.040, 0.005, 0.066, p["steel"])
    add_box(col, "holo_lens",    0.000, 0.080, -0.04, 0.030, 0.026, 0.004, p["lens"])
    # Vertical foregrip
    add_box(col, "foregrip", 0.0, -0.036, 0.24, 0.026, 0.082, 0.028, p["polymer"], bevel=0.004)
    export_glb("fp_assault.glb")


def build_support():
    """Kit 1: TC-249 Squad Automatic LMG w/ 200-rd Box Mag, Feed Cover & Bipod."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    add_box(col, "receiver", 0.0, 0.018, 0.02, 0.058, 0.064, 0.28, p["steel"], bevel=0.005)
    add_box(col, "feed_cover", 0.0, 0.056, 0.00, 0.054, 0.018, 0.22, p["dark"], bevel=0.003)
    add_rail(col, "rail", 0.068, -0.09, 0.09, p["dark"])
    # Perforated heat shield & heavy barrel
    add_box(col, "shroud", 0.0, 0.020, 0.27, 0.052, 0.054, 0.24, p["dark"], bevel=0.005)
    add_barrel(col, "barrel", 0.0, 0.024, 0.45, 0.014, 0.26, p["steel"])
    add_barrel(col, "muzzle", 0.0, 0.024, 0.59, 0.017, 0.055, p["dark"])
    # Heavy solid stock
    add_box(col, "stock", 0.0, 0.004, -0.23, 0.046, 0.092, 0.22, p["polymer"], bevel=0.006)
    add_box(col, "grip", 0.0, -0.068, -0.08, 0.032, 0.100, 0.040, p["polymer"], bevel=0.004, pitch_deg=-16.0)
    # 200-round olive ammo box magazine + visible brass belt links
    add_box(col, "box_mag", -0.012, -0.085, 0.06, 0.096, 0.125, 0.085, p["olive"], bevel=0.005)
    for bi in range(4):
        add_barrel(col, f"belt_{bi}", -0.034, 0.010 + bi * 0.010, 0.045 + bi * 0.008, 0.005, 0.040, p["brass"], segs=8)
    # Folded bipod legs under shroud
    for side in (-1, 1):
        add_barrel(col, f"bipod_{side}", side * 0.030, -0.020, 0.30, 0.007, 0.18, p["dark"], segs=8)
    # Prism optic aligned to sight=(0.0, 0.092, -0.095)
    add_barrel(col, "optic_tube", 0.0, 0.092, -0.03, 0.019, 0.11, p["dark"], segs=14)
    add_box(col, "optic_mount", 0.0, 0.072, -0.03, 0.028, 0.020, 0.070, p["steel"])
    add_barrel(col, "optic_lens", 0.0, 0.092, 0.026, 0.016, 0.005, p["lens"], segs=12)
    export_glb("fp_support.glb")


def build_antitank():
    """Kit 2: TC-84 Recoilless Anti-Tank Launcher w/ Side Optic & Flared Venturi."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    # Main olive-drab launch tube
    add_barrel(col, "tube", 0.0, 0.015, 0.05, 0.048, 0.96, p["olive"], segs=18)
    # Front & rear reinforced bumper rings
    add_barrel(col, "front_ring", 0.0, 0.015, 0.54, 0.058, 0.055, p["dark"], segs=18)
    add_barrel(col, "rear_venturi", 0.0, 0.015, -0.45, 0.062, 0.080, p["dark"], segs=18)
    add_box(col, "shoulder_rest", 0.0, -0.048, -0.14, 0.064, 0.032, 0.16, p["polymer"], bevel=0.005)
    # Pistol grip + forward vertical grip
    add_box(col, "grip_rear", 0.0, -0.088, 0.06, 0.032, 0.105, 0.040, p["polymer"], bevel=0.004, pitch_deg=-12.0)
    add_box(col, "grip_fwd",  0.0, -0.082, 0.28, 0.030, 0.095, 0.036, p["polymer"], bevel=0.004)
    # Left-side optical rangefinder aligned to sight=(-0.055, 0.068, 0.0)
    add_box(col, "sight_arm", -0.044, 0.046, 0.04, 0.032, 0.032, 0.055, p["steel"])
    add_barrel(col, "sight_tube", -0.055, 0.068, 0.04, 0.016, 0.11, p["dark"], segs=12)
    add_barrel(col, "sight_lens", -0.055, 0.068, 0.096, 0.013, 0.004, p["lens"], segs=12)
    export_glb("fp_antitank.glb")


def build_sniper():
    """Kit 3: TC-338 Long-Range Bolt-Action Sniper Rifle w/ High-Power Scope & Bipod."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    # Tan precision chassis + dark fluted barrel + muzzle brake
    add_box(col, "chassis", 0.0, 0.006, 0.04, 0.042, 0.052, 0.34, p["tan"], bevel=0.005)
    add_box(col, "receiver", 0.0, 0.032, -0.02, 0.036, 0.034, 0.22, p["steel"], bevel=0.004)
    add_box(col, "bolt_handle", 0.030, 0.028, -0.05, 0.036, 0.012, 0.012, p["steel"])
    add_barrel(col, "barrel", 0.0, 0.034, 0.44, 0.012, 0.56, p["dark"])
    add_box(col, "muzzle_brake", 0.0, 0.034, 0.75, 0.030, 0.026, 0.062, p["steel"], bevel=0.003)
    # Precision adjustable stock & cheek riser
    add_box(col, "stock_main", 0.0, -0.002, -0.25, 0.040, 0.088, 0.22, p["tan"], bevel=0.005)
    add_box(col, "cheek_rest", 0.0, 0.048, -0.23, 0.038, 0.024, 0.11, p["polymer"], bevel=0.004)
    add_box(col, "grip", 0.0, -0.068, -0.10, 0.032, 0.096, 0.038, p["polymer"], bevel=0.004, pitch_deg=-14.0)
    add_box(col, "mag", 0.0, -0.062, 0.03, 0.026, 0.088, 0.072, p["dark"], bevel=0.003)
    # Folded bipod at chassis front
    for side in (-1, 1):
        add_barrel(col, f"bipod_{side}", side * 0.028, -0.024, 0.30, 0.007, 0.19, p["dark"], segs=8)
    # Long 8x tactical scope aligned to sight=(0.0, 0.096, -0.105)
    add_barrel(col, "scope_body", 0.0, 0.096, 0.00, 0.016, 0.24, p["dark"], segs=16)
    add_barrel(col, "scope_bell", 0.0, 0.096, 0.14, 0.024, 0.07, p["dark"], segs=16)
    add_barrel(col, "scope_eye",  0.0, 0.096, -0.12, 0.020, 0.05, p["dark"], segs=16)
    add_barrel(col, "scope_lens", 0.0, 0.096, 0.176, 0.021, 0.005, p["lens"], segs=14)
    for rz in (-0.06, 0.06):
        add_box(col, f"ring_{rz}", 0.0, 0.068, rz, 0.028, 0.032, 0.018, p["steel"])
    export_glb("fp_sniper.glb")


def build_medic():
    """Kit 4: TC-9 Compact Tactical Carbine w/ Iron Sights & Suppressor."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    add_box(col, "upper", 0.0, 0.022, 0.01, 0.038, 0.042, 0.22, p["steel"], bevel=0.004)
    add_box(col, "lower", 0.0, -0.012, -0.01, 0.034, 0.036, 0.19, p["polymer"], bevel=0.003)
    add_box(col, "handguard", 0.0, 0.020, 0.20, 0.044, 0.046, 0.18, p["tan"], bevel=0.005)
    add_rail(col, "rail", 0.045, -0.08, 0.27, p["dark"])
    # Compact suppressor
    add_barrel(col, "suppressor", 0.0, 0.022, 0.42, 0.018, 0.24, p["dark"], segs=16)
    # Compact PDW stock
    add_barrel(col, "stock_rod_l", -0.016, 0.014, -0.19, 0.005, 0.18, p["steel"], segs=8)
    add_barrel(col, "stock_rod_r",  0.016, 0.014, -0.19, 0.005, 0.18, p["steel"], segs=8)
    add_box(col, "buttpad", 0.0, 0.002, -0.29, 0.038, 0.095, 0.022, p["polymer"], bevel=0.004)
    add_box(col, "grip", 0.0, -0.070, -0.072, 0.028, 0.098, 0.036, p["polymer"], bevel=0.004, pitch_deg=-18.0)
    add_box(col, "mag",  0.0, -0.095, 0.045, 0.024, 0.135, 0.046, p["dark"], bevel=0.003, pitch_deg=10.0)
    # Flip-up tactical iron sights aligned to sight=(0.0, 0.084, -0.075)
    add_box(col, "rear_sight_l", -0.010, 0.072, -0.075, 0.005, 0.030, 0.016, p["steel"])
    add_box(col, "rear_sight_r",  0.010, 0.072, -0.075, 0.005, 0.030, 0.016, p["steel"])
    add_box(col, "front_post",    0.000, 0.072,  0.265, 0.004, 0.030, 0.012, p["steel"])
    export_glb("fp_medic.glb")


def build_spy_knife():
    """Turncoat Signature Spy Combat Knife (dark carbon-steel tanto blade + polymer grip)."""
    clear_scene()
    col = bpy.context.scene.collection
    p = weapon_palette()
    add_box(col, "handle", 0.0, 0.0, -0.07, 0.022, 0.030, 0.125, p["polymer"], bevel=0.004)
    add_box(col, "guard",  0.0, 0.0,  0.00, 0.028, 0.056, 0.012, p["dark"], bevel=0.002)
    add_box(col, "blade",  0.0, 0.003, 0.09, 0.005, 0.030, 0.170, p["steel"], bevel=0.0015)
    add_box(col, "tip",    0.0, 0.006, 0.19, 0.004, 0.020, 0.040, p["steel"], bevel=0.001, pitch_deg=-15.0)
    export_glb("spy_knife.glb")


def main():
    build_assault()
    build_support()
    build_antitank()
    build_sniper()
    build_medic()
    build_spy_knife()
    print(f"Done! Built 6 modular PBR weapon GLBs in {OUT_DIR}")


if __name__ == "__main__":
    main()
