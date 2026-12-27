"""Normalize & 2K-sharpen all 8 Turncoat soldier classes (4 Coalition + 4 OPFOR),
export to assets/models/characters/t{1,2}_{assault,engineer,support,recon}.glb
(plus soldier_t1.glb and soldier_t2.glb), and render an 8-soldier side-by-side lineup!

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/normalize_and_render_roster.py
"""
import math
import shutil
from pathlib import Path

import bpy
import numpy as np
from mathutils import Euler, Vector

RAW_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\raw_3d\roster")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\characters")
RENDER_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\renders")
OUT_DIR.mkdir(parents=True, exist_ok=True)
RENDER_DIR.mkdir(parents=True, exist_ok=True)

CLASSES = [
    ("t1_assault",  "COALITION ASSAULT"),
    ("t1_engineer", "COALITION ENGINEER"),
    ("t1_support",  "COALITION SUPPORT"),
    ("t1_recon",    "COALITION RECON"),
    ("t2_assault",  "OPFOR ASSAULT"),
    ("t2_engineer", "OPFOR ENGINEER"),
    ("t2_support",  "OPFOR SUPPORT"),
    ("t2_recon",    "OPFOR RECON"),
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
                    sharp = rgb + (rgb - blur) * 0.85
                    sharp = np.clip((sharp - 0.5) * 1.18 + 0.49, 0.0, 1.0)
                    arr[:, :, :3] = sharp
                    img.pixels[:] = arr.ravel().tolist()
                    img.pack()


def normalize_one(cname: str):
    src = RAW_DIR / f"{cname}_raw.glb"
    dst = OUT_DIR / f"{cname}.glb"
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

    verts = [obj.matrix_world @ v.co for v in obj.data.vertices]
    min_x, max_x = min(v.x for v in verts), max(v.x for v in verts)
    min_y, max_y = min(v.y for v in verts), max(v.y for v in verts)
    min_z, max_z = min(v.z for v in verts), max(v.z for v in verts)
    scale = 1.80 / max(1e-4, max_z - min_z)
    cx, cy = 0.5 * (min_x + max_x), 0.5 * (min_y + max_y)
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale, (v.co.z - min_z) * scale))
    obj.data.update()
    bpy.ops.object.shade_smooth()
    sharpen_albedo(obj)

    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=94,
    )
    print(f"Exported {dst.name}: {len(obj.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def render_team_row(team_classes: list[str], out_png: Path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = 2400
    scene.render.resolution_y = 920
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"

    world = bpy.data.worlds.new("RosterWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.04, 0.055, 0.075, 1.0)
        bg.inputs["Strength"].default_value = 0.90

    def add_area(name, loc, target, energy, color, size):
        ld = bpy.data.lights.new(name=name, type="AREA")
        ld.energy = energy
        ld.color = color
        ld.size = size
        lo = bpy.data.objects.new(name, ld)
        lo.location = Vector(loc)
        lo.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        scene.collection.objects.link(lo)

    add_area("Key",  ( 2.8, -4.5, 3.0), (0.0, 0.0, 1.0), 680.0, (1.0, 0.97, 0.93), 3.2)
    add_area("Fill", (-3.2, -3.2, 2.0), (0.0, 0.0, 1.0), 320.0, (0.74, 0.86, 1.0), 3.6)
    add_area("Rim",  ( 0.0,  3.6, 2.8), (0.0, 0.0, 1.1), 520.0, (0.62, 0.84, 1.0), 3.5)

    bpy.ops.mesh.primitive_plane_add(size=16.0, location=(0.0, 0.0, 0.0))
    floor = bpy.context.active_object
    fm = bpy.data.materials.new("Floor")
    fm.use_nodes = True
    fm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.055, 0.07, 0.09, 1.0)
    fm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.55
    floor.data.materials.append(fm)

    xs = [-1.95, -0.65, 0.65, 1.95]
    for cname, px in zip(team_classes, xs):
        glb = OUT_DIR / f"{cname}.glb"
        if not glb.exists():
            continue
        before = set(bpy.context.scene.objects)
        bpy.ops.import_scene.gltf(filepath=str(glb))
        added = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
        for o in added:
            o.rotation_mode = "XYZ"
            o.location = (px, 0.0, 0.0)
            o.rotation_euler = Euler((0.0, 0.0, math.radians(14.0)), "XYZ")

    cam_data = bpy.data.cameras.new("RowCam")
    cam_data.lens = 50.0
    cam_obj = bpy.data.objects.new("RowCam", cam_data)
    cam_obj.location = Vector((0.0, -8.4, 0.96))
    cam_obj.rotation_euler = (Vector((0.0, 0.0, 0.92)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    scene.render.filepath = str(out_png)
    bpy.ops.render.render(write_still=True)
    print(f"Rendered {out_png}")


def main():
    for cname, _ in CLASSES:
        normalize_one(cname)
    # Keep default soldier_t1.glb and soldier_t2.glb synced with V3 Assault models
    if (OUT_DIR / "t1_assault.glb").exists():
        shutil.copy2(OUT_DIR / "t1_assault.glb", OUT_DIR / "soldier_t1.glb")
    if (OUT_DIR / "t2_assault.glb").exists():
        shutil.copy2(OUT_DIR / "t2_assault.glb", OUT_DIR / "soldier_t2.glb")

    render_team_row(["t1_assault", "t1_engineer", "t1_support", "t1_recon"], RENDER_DIR / "roster_row_t1.png")
    render_team_row(["t2_assault", "t2_engineer", "t2_support", "t2_recon"], RENDER_DIR / "roster_row_t2.png")
    print("ROSTER_NORMALIZE_AND_RENDER_DONE")


if __name__ == "__main__":
    main()
