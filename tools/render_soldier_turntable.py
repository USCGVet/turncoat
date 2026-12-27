"""Normalize the 25K-tri 2K-PBR hero soldier to 1.80m, apply smooth shading + clean export,
and render a 4-angle studio turntable proof sheet (Front, 3/4 Front, Side, Back) in Blender!

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/render_soldier_turntable.py
"""
import math
import sys
from pathlib import Path
import bpy
from mathutils import Euler, Vector

RAW_GLB = Path(r"C:\GithubProjs\turncoat\asset_src\raw_3d\hero_soldier_v3_sharpcamo_raw.glb")
OUT_GLB = Path(r"C:\GithubProjs\turncoat\assets\models\characters\soldier_t1.glb")
RENDER_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\renders")
RENDER_DIR.mkdir(parents=True, exist_ok=True)
OUT_GLB.parent.mkdir(parents=True, exist_ok=True)


def setup_studio(scene):
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = 1920
    scene.render.resolution_y = 1080
    scene.render.film_transparent = False
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"

    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.04, 0.055, 0.075, 1.0)
        bg.inputs["Strength"].default_value = 0.85

    def add_area(name, loc, target, energy, color, size):
        ld = bpy.data.lights.new(name=name, type="AREA")
        ld.energy = energy
        ld.color = color
        ld.size = size
        lo = bpy.data.objects.new(name, ld)
        lo.location = Vector(loc)
        direction = Vector(target) - Vector(loc)
        lo.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
        scene.collection.objects.link(lo)

    # 3-point AAA tactical studio lighting (cool steel-blue rim + warm neutral key)
    add_area("KeyLight",  ( 2.2, -3.2, 2.5), (0.0, 0.0, 1.0), 420.0, (1.0, 0.96, 0.92), 2.2)
    add_area("FillLight", (-2.6, -2.2, 1.6), (0.0, 0.0, 1.0), 180.0, (0.72, 0.85, 1.0), 2.8)
    add_area("RimLight",  ( 0.0,  2.8, 2.4), (0.0, 0.0, 1.1), 360.0, (0.60, 0.82, 1.0), 2.4)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(RAW_GLB))

    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Normalize to exact 1.80m tall, feet at Z=0
    verts = [obj.matrix_world @ v.co for v in obj.data.vertices]
    min_x, max_x = min(v.x for v in verts), max(v.x for v in verts)
    min_y, max_y = min(v.y for v in verts), max(v.y for v in verts)
    min_z, max_z = min(v.z for v in verts), max(v.z for v in verts)
    scale = 1.80 / max(1e-4, max_z - min_z)
    cx, cy = 0.5 * (min_x + max_x), 0.5 * (min_y + max_y)
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * scale, (v.co.y - cy) * scale, (v.co.z - min_z) * scale))
    obj.data.update()

    # Smooth shading for crisp organic & hard-surface curvature
    bpy.ops.object.shade_smooth()

    # Subtle 2011 AAA crevice-contrast & detail-pop pass on the 2K albedo texture (enhances dark seam outlines & rivets)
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
                    # Crisp 2011 AAA detail-pop: gentle S-curve contrast + 3x3 unsharp-mask sharpen in-place
                    import numpy as np
                    arr = np.array(img.pixels[:], dtype=np.float32).reshape((h, w, 4))
                    rgb = arr[:, :, :3]
                    # Fast 3x3 box blur for unsharp mask
                    pad = np.pad(rgb, ((1, 1), (1, 1), (0, 0)), mode="edge")
                    blur = (
                        pad[:-2, :-2] + pad[:-2, 1:-1] + pad[:-2, 2:] +
                        pad[1:-1, :-2] + pad[1:-1, 1:-1] + pad[1:-1, 2:] +
                        pad[2:, :-2] + pad[2:, 1:-1] + pad[2:, 2:]
                    ) / 9.0
                    sharp = rgb + (rgb - blur) * 0.85
                    # Boost light-vs-dark separation slightly
                    sharp = np.clip((sharp - 0.5) * 1.18 + 0.49, 0.0, 1.0)
                    arr[:, :, :3] = sharp
                    img.pixels[:] = arr.ravel().tolist()
                    img.pack()

    # Export clean high-quality GLB directly to Turncoat (94% JPEG keeps 2K crisp & ~1.4 MB)
    bpy.ops.export_scene.gltf(
        filepath=str(OUT_GLB),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=94,
    )
    print(f"Exported {OUT_GLB}: {len(obj.data.polygons)} polys, {OUT_GLB.stat().st_size / 1024:.1f} KB")

    # Duplicate 4 copies side-by-side at 4 turntable angles (Front, 3/4, Side, Back) for a 1-image proof sheet!
    angles_x = [
        (-1.65,   0.0),   # Front
        (-0.55,  38.0),   # 3/4 Front
        ( 0.55,  90.0),   # Profile
        ( 1.65, 180.0),   # Back
    ]
    obj.rotation_mode = "XYZ"
    obj.location = (angles_x[0][0], 0.0, 0.0)
    obj.rotation_euler = Euler((0.0, 0.0, math.radians(angles_x[0][1])), "XYZ")
    for idx, (px, deg) in enumerate(angles_x[1:], 1):
        dup = obj.copy()
        dup.data = obj.data
        dup.rotation_mode = "XYZ"
        dup.location = (px, 0.0, 0.0)
        dup.rotation_euler = Euler((0.0, 0.0, math.radians(deg)), "XYZ")
        bpy.context.scene.collection.objects.link(dup)

    # Subtle studio floor disc
    bpy.ops.mesh.primitive_plane_add(size=12.0, location=(0.0, 0.0, 0.0))
    floor = bpy.context.active_object
    fm = bpy.data.materials.new("StudioFloor")
    fm.use_nodes = True
    fm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.06, 0.075, 0.095, 1.0)
    fm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.55
    floor.data.materials.append(fm)

    scene = bpy.context.scene
    setup_studio(scene)

    cam_data = bpy.data.cameras.new("TurntableCam")
    cam_data.lens = 58.0
    cam_obj = bpy.data.objects.new("TurntableCam", cam_data)
    cam_obj.location = Vector((0.0, -5.6, 1.05))
    cam_obj.rotation_euler = (Vector((0.0, 0.0, 0.92)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    out_png = RENDER_DIR / "hero_soldier_turntable_4view.png"
    scene.render.filepath = str(out_png)
    bpy.ops.render.render(write_still=True)
    print(f"TURNTABLE_DONE {out_png}")


if __name__ == "__main__":
    main()
