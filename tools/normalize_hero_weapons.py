"""Normalize TRELLIS.2-4B hero 1P/3P weapons into Turncoat's exact weapon coordinate space:
  - Engine +Z (Blender +Y) = barrel muzzle forward
  - Engine +Y (Blender +Z) = up (optic/top rail)
  - Engine +X (Blender +X) = right
  - Exact metric length per weapon class + 2K crisp contrast pass!

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/normalize_hero_weapons.py
"""
import math
from pathlib import Path
import bpy
import numpy as np
from mathutils import Euler, Vector

RAW_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\raw_3d\weapons")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\weapons")
OUT_DIR.mkdir(parents=True, exist_ok=True)

# (name, target_length_m, z_center_offset_m)
WEAPONS = [
    ("fp_assault",  0.92, 0.13),
    ("fp_support",  0.96, 0.14),
    ("fp_antitank", 1.06, 0.04),
    ("fp_sniper",   1.14, 0.20),
    ("fp_medic",    0.82, 0.12),
]


def sharpen_albedo(obj):
    for mat in obj.data.materials:
        if not mat or not mat.use_nodes:
            continue
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if not bsdf:
            continue
        bc_in = bsdf.inputs.get("Base Color")
        if bc_in and bc_in.is_linked:
            src_sock = bc_in.links[0].from_socket
            if src_sock.node.type == "TEX_IMAGE" and src_sock.node.image:
                img = src_sock.node.image
                w, h = img.size[0], img.size[1]
                if w >= 512 and h >= 512:
                    arr = np.array(img.pixels[:], dtype=np.float32).reshape((h, w, 4))
                    rgb = arr[:, :, :3]
                    pad = np.pad(rgb, ((1, 1), (1, 1), (0, 0)), mode="edge")
                    blur = (
                        pad[:-2, :-2] + pad[:-2, 1:-1] + pad[:-2, 2:] +
                        pad[1:-1, :-2] + pad[1:-1, 1:-1] + pad[1:-1, 2:] +
                        pad[2:, :-2] + pad[2:, 1:-1] + pad[2:, 2:]
                    ) / 9.0
                    sharp = np.clip((rgb + (rgb - blur) * 0.75 - 0.5) * 1.12 + 0.49, 0.0, 1.0)
                    arr[:, :, :3] = sharp
                    img.pixels[:] = arr.ravel().tolist()
                    img.pack()


def normalize_one(wname: str, target_len: float, fwd_shift: float):
    src = RAW_DIR / f"{wname}_raw.glb"
    dst = OUT_DIR / f"{wname}.glb"
    if not src.exists():
        print(f"MISSING {src}")
        return
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(src))
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Concept art was right-facing horizontal side profile -> TRELLIS.2 places weapon length along X (+X = muzzle).
    # Rotate +90 deg around Z so +X muzzle maps to Blender +Y (= Engine +Z forward)!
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
    length = max(1e-4, max_y - min_y)
    scale = target_len / length
    cx = 0.5 * (min_x + max_x)
    cy = 0.5 * (min_y + max_y)
    cz = 0.5 * (min_z + max_z)

    # Center receiver at origin, shifted slightly forward (+Y in Blender = +Z in Engine) to match 1P/3P bounds
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale + fwd_shift, (v.co.z - cz) * scale))
    obj.data.update()

    # Punch out solid AI-filled optic glass faces on holo/reflex sights so ADS looks cleanly through the hood!
    if wname in ("fp_assault", "fp_support", "fp_medic"):
        import bmesh
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        bm.faces.ensure_lookup_table()
        verts_now = [v.co for v in bm.verts]
        z_top = max(v.z for v in verts_now)
        # Keep top hood arch (top 1.1cm) & optic base (below z_top - 0.048) intact;
        # punch straight through the inner glass aperture (|x| < 0.017, z in [z_top - 0.046, z_top - 0.011])!
        y_lo, y_hi = (-0.15, 0.30)
        z_lo, z_hi = z_top - 0.046, z_top - 0.011
        to_del = []
        for f in bm.faces:
            c = f.calc_center_median()
            if abs(c.x) < 0.017 and y_lo <= c.y <= y_hi and z_lo <= c.z <= z_hi and abs(f.normal.z) < 0.65:
                to_del.append(f)
        if to_del:
            bmesh.ops.delete(bm, geom=to_del, context="FACES")
            bm.to_mesh(obj.data)
            obj.data.update()
            print(f"  Cut {len(to_del)} solid optic lens faces on {wname} (z=[{z_lo:.3f},{z_hi:.3f}])")
        bm.free()

    bpy.ops.object.shade_smooth()
    sharpen_albedo(obj)

    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=92,
    )
    print(f"Normalized {dst.name}: {len(obj.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def main():
    for wname, tlen, fsh in WEAPONS:
        normalize_one(wname, tlen, fsh)
    print("HERO_WEAPONS_NORMALIZED_DONE")


if __name__ == "__main__":
    main()
