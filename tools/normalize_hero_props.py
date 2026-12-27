"""Normalize TRELLIS.2-4B hero transit props to real-world metric height & grounded pivot.

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/normalize_hero_props.py
"""
from pathlib import Path
import bpy
from mathutils import Vector

RAW_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\raw_3d")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\transit")
OUT_DIR.mkdir(parents=True, exist_ok=True)

# (raw_glb, out_glb, target_height_m)
JOBS = [
    ("hero_cafe_set_raw.glb",       "hero_cafe_set.glb",       0.92),
    ("hero_ticket_machine_raw.glb", "hero_ticket_machine.glb", 2.05),
    ("hero_rubble_cover_raw.glb",   "hero_rubble_cover.glb",   1.25),
]


def normalize_one(src: Path, dst: Path, target_h: float):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(src))

    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if not meshes:
        raise RuntimeError(f"No mesh objects in {src}")

    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    verts = [obj.matrix_world @ v.co for v in obj.data.vertices]
    min_x, max_x = min(v.x for v in verts), max(v.x for v in verts)
    min_y, max_y = min(v.y for v in verts), max(v.y for v in verts)
    min_z, max_z = min(v.z for v in verts), max(v.z for v in verts)

    scale = target_h / max(1e-4, max_z - min_z)
    cx, cy = 0.5 * (min_x + max_x), 0.5 * (min_y + max_y)
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale, (v.co.z - min_z) * scale))
    obj.data.update()

    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=85,
    )
    print(f"Normalized {dst.name}: {len(obj.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def main():
    for src_name, dst_name, target_h in JOBS:
        src = RAW_DIR / src_name
        if not src.exists():
            print(f"Missing {src}, skipping")
            continue
        normalize_one(src, OUT_DIR / dst_name, target_h)
    print("NORMALIZE_HERO_PROPS_DONE")


if __name__ == "__main__":
    main()
