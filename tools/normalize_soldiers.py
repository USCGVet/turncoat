"""Normalize & pose TRELLIS.2-4B raw soldier GLBs for Turncoat:
  - Center X/Y at origin, place feet cleanly at Z=0 (Engine Y=0), scale height to 1.80m
  - Deterministic smooth analytical shoulder & elbow bending (never fails on remeshed scans)
    to bring the wide A-pose arms down & forward into a natural tactical rifle-ready stance.

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/normalize_soldiers.py
"""
import math
from pathlib import Path
import bpy
from mathutils import Euler, Vector

RAW_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\raw_3d")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\characters")
OUT_DIR.mkdir(parents=True, exist_ok=True)

JOBS = [
    ("soldier_t1_raw.glb", "soldier_t1.glb"),
    ("soldier_t2_raw.glb", "soldier_t2.glb"),
]


def smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = max(0.0, min(1.0, (x - edge0) / max(1e-6, edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def pose_combat_stance(obj):
    """Smoothly bend left & right arms from wide A-pose into a natural rifle-ready posture."""
    # In normalized Blender coords: X=left(-)/right(+), Y=front(-)/back(+), Z=up (0..1.80m)
    # Shoulder pivots at (side * 0.19, 0.0, 1.43), elbow pivots around (side * 0.40, 0.0, 1.19)
    for v in obj.data.vertices:
        p = v.co.copy()
        ax = abs(p.x)
        if p.z < 0.85 or ax < 0.17:
            continue
        side = -1.0 if p.x < 0.0 else 1.0
        # Smooth blend weight from shoulder seam (0.17m) to upper arm (0.27m)
        w_arm = smoothstep(0.17, 0.27, ax) * smoothstep(0.85, 1.02, p.z)
        if w_arm <= 0.0:
            continue

        # 1. Gently relax upper arm downward (+side*22 deg around Y drops arms cleanly toward torso)
        sh = Vector((side * 0.19, 0.0, 1.43))
        rel = p - sh
        rot_sh = Euler((math.radians(12.0 * w_arm), math.radians(side * 22.0 * w_arm), 0.0), "XYZ").to_matrix()
        p_posed = sh + rot_sh @ rel

        # 2. Gentle natural forearm bend forward toward weapon grip
        w_fore = smoothstep(0.36, 0.48, ax) * w_arm
        if w_fore > 0.0:
            elb_orig = Vector((side * 0.40, 0.0, 1.19))
            elb = sh + rot_sh @ (elb_orig - sh)
            rel_f = p_posed - elb
            rot_elb = Euler((math.radians(24.0 * w_fore), 0.0, math.radians(-side * 16.0 * w_fore)), "XYZ").to_matrix()
            p_posed = elb + rot_elb @ rel_f

        v.co = p_posed
    obj.data.update()


def normalize_one(src: Path, dst: Path):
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

    scale = 1.80 / max(1e-4, max_z - min_z)
    cx, cy = 0.5 * (min_x + max_x), 0.5 * (min_y + max_y)
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale, (v.co.z - min_z) * scale))
    obj.data.update()

    pose_combat_stance(obj)

    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=85,
    )
    print(f"Normalized & posed {dst.name}: {len(obj.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def main():
    for src_name, dst_name in JOBS:
        src = RAW_DIR / src_name
        if not src.exists():
            print(f"Missing {src}, skipping")
            continue
        normalize_one(src, OUT_DIR / dst_name)
    print("NORMALIZE_SOLDIERS_DONE")


if __name__ == "__main__":
    main()
