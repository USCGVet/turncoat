"""Render a crisp 4-pose side-by-side proof of Turncoat's V3 sharp-camo soldier (t1_assault.glb)
armed with fp_assault.glb in all 4 TC stances:
  1. STANDING AIM
  2. ONE-KNEE KNEELING
  3. FULL PRONE
  4. MID-AIR JUMPING

Uses bone-segment distance weighting (so hip holsters/pouches stay locked to Pelvis/Thigh,
never pulled by arms) and IK-tracked arms onto the rifle for exact two-handed weapon holds.
"""
import math
from pathlib import Path

import bpy
from mathutils import Euler, Vector

SOLDIER_GLB = Path(r"C:\GithubProjs\turncoat\assets\models\characters\t1_assault.glb")
WEAPON_GLB  = Path(r"C:\GithubProjs\turncoat\assets\models\weapons\fp_assault.glb")
OUT_PNG     = Path(r"C:\GithubProjs\turncoat\asset_src\renders\soldier_4poses_proof.png")
OUT_PNG.parent.mkdir(parents=True, exist_ok=True)


def dist_point_to_seg(p: Vector, a: Vector, b: Vector) -> float:
    ab = b - a
    denom = ab.length_squared
    if denom < 1e-8:
        return (p - a).length
    t = max(0.0, min(1.0, (p - a).dot(ab) / denom))
    return (p - (a + ab * t)).length


def build_rigged_soldier(name_prefix: str):
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(SOLDIER_GLB))
    meshes = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    mesh_obj = bpy.context.view_layer.objects.active
    mesh_obj.name = f"{name_prefix}_mesh"
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.object.shade_smooth()

    arm_data = bpy.data.armatures.new(f"{name_prefix}_arm")
    arm_obj = bpy.data.objects.new(f"{name_prefix}_rig", arm_data)
    bpy.context.scene.collection.objects.link(arm_obj)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="EDIT")

    # Anatomical bone rest segments (Blender coords: +X soldier-left / viewer-right, -Y front, +Z up)
    segs = {
        "Pelvis":     (Vector(( 0.00, 0.0, 0.88)), Vector(( 0.00, 0.0, 1.08)), None),
        "Chest":      (Vector(( 0.00, 0.0, 1.08)), Vector(( 0.00, 0.0, 1.48)), "Pelvis"),
        "Head":       (Vector(( 0.00, 0.0, 1.48)), Vector(( 0.00, 0.0, 1.78)), "Chest"),
        "UpperArm.L": (Vector((-0.20, 0.0, 1.41)), Vector((-0.41, 0.0, 1.19)), "Chest"),
        "Forearm.L":  (Vector((-0.41, 0.0, 1.19)), Vector((-0.62, 0.0, 0.94)), "UpperArm.L"),
        "UpperArm.R": (Vector(( 0.20, 0.0, 1.41)), Vector(( 0.41, 0.0, 1.19)), "Chest"),
        "Forearm.R":  (Vector(( 0.41, 0.0, 1.19)), Vector(( 0.62, 0.0, 0.94)), "UpperArm.R"),
        "Thigh.L":    (Vector((-0.11, 0.0, 0.88)), Vector((-0.12, 0.0, 0.48)), "Pelvis"),
        "Shin.L":     (Vector((-0.12, 0.0, 0.48)), Vector((-0.12, 0.0, 0.04)), "Thigh.L"),
        "Thigh.R":    (Vector(( 0.11, 0.0, 0.88)), Vector(( 0.12, 0.0, 0.48)), "Pelvis"),
        "Shin.R":     (Vector(( 0.12, 0.0, 0.48)), Vector(( 0.12, 0.0, 0.04)), "Thigh.R"),
    }
    ebones = {}
    for bname, (h, t, par) in segs.items():
        b = arm_data.edit_bones.new(bname)
        b.head = h
        b.tail = t
        if par:
            b.parent = ebones[par]
        ebones[bname] = b
    bpy.ops.object.mode_set(mode="OBJECT")

    # Smooth inverse-distance bone-segment weighting (strictly keeps holsters/pouches on Pelvis/Thigh!)
    vgs = {bname: mesh_obj.vertex_groups.new(name=bname) for bname in segs}
    for v in mesh_obj.data.vertices:
        p = v.co
        scored = []
        for bname, (h, t, _) in segs.items():
            # Prevent left bones from grabbing right vertices and vice versa
            if bname.endswith(".L") and p.x > 0.02:
                continue
            if bname.endswith(".R") and p.x < -0.02:
                continue
            # Prevent arms from grabbing hip pouches/holsters (which sit near |x|<0.32, z<1.05)
            if ("Arm" in bname or "Forearm" in bname) and (p.z < 1.08 and abs(p.x) < 0.36):
                continue
            # Prevent legs from grabbing torso/arms
            if ("Thigh" in bname or "Shin" in bname) and p.z > 0.96:
                continue
            if bname == "Head" and p.z < 1.44:
                continue
            d = dist_point_to_seg(p, h, t)
            scored.append((d, bname))
        scored.sort(key=lambda x: x[0])
        top = scored[:3]
        # Sharp Gaussian falloff (sigma = 0.065m) gives crisp rigid limbs + smooth joints
        ws = [(bname, math.exp(-((d / 0.065) ** 2))) for d, bname in top]
        tot = sum(w for _, w in ws)
        if tot < 1e-8:
            vgs[top[0][1]].add([v.index], 1.0, "REPLACE")
        else:
            for bname, w in ws:
                if w / tot > 0.01:
                    vgs[bname].add([v.index], w / tot, "REPLACE")

    mesh_obj.parent = arm_obj
    mod = mesh_obj.modifiers.new("Rig", "ARMATURE")
    mod.object = arm_obj
    return arm_obj, mesh_obj


def add_arm_ik(arm_obj, side: str, target_world: Vector, pole_world: Vector):
    """Add a 2-bone IK constraint to Forearm.{side} so hands grip the exact rifle position."""
    t_empty = bpy.data.objects.new(f"{arm_obj.name}_ik_{side}", None)
    t_empty.location = target_world
    bpy.context.scene.collection.objects.link(t_empty)

    p_empty = bpy.data.objects.new(f"{arm_obj.name}_pole_{side}", None)
    p_empty.location = pole_world
    bpy.context.scene.collection.objects.link(p_empty)

    pb = arm_obj.pose.bones[f"Forearm.{side}"]
    ik = pb.constraints.new("IK")
    ik.target = t_empty
    ik.pole_target = p_empty
    ik.pole_angle = math.radians(0.0)
    ik.chain_count = 2


def import_weapon(name_prefix: str):
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(WEAPON_GLB))
    meshes = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    wobj = bpy.context.view_layer.objects.active
    wobj.name = f"{name_prefix}_rifle"
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    wobj.rotation_mode = "XYZ"
    return wobj


def apply_pose(arm_obj, root_loc, root_rot_deg, bone_rots_deg):
    arm_obj.rotation_mode = "XYZ"
    arm_obj.location = Vector(root_loc)
    arm_obj.rotation_euler = Euler(tuple(math.radians(a) for a in root_rot_deg), "XYZ")
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="POSE")
    for bname, deg in bone_rots_deg.items():
        pb = arm_obj.pose.bones[bname]
        pb.rotation_mode = "XYZ"
        pb.rotation_euler = Euler(tuple(math.radians(a) for a in deg), "XYZ")
    bpy.ops.object.mode_set(mode="OBJECT")


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = 2400
    scene.render.resolution_y = 1000
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"

    world = bpy.data.worlds.new("PoseWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.045, 0.06, 0.082, 1.0)
        bg.inputs["Strength"].default_value = 0.95

    def add_area(name, loc, target, energy, color, size):
        ld = bpy.data.lights.new(name=name, type="AREA")
        ld.energy = energy
        ld.color = color
        ld.size = size
        lo = bpy.data.objects.new(name, ld)
        lo.location = Vector(loc)
        lo.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        scene.collection.objects.link(lo)

    add_area("Key",  ( 2.8, -5.2, 3.5), (0.0, 0.0, 0.9), 860.0, (1.0, 0.97, 0.93), 3.8)
    add_area("Fill", (-4.0, -3.6, 2.2), (0.0, 0.0, 0.9), 400.0, (0.72, 0.86, 1.0), 4.2)
    add_area("Rim",  ( 0.0,  4.2, 3.0), (0.0, 0.0, 1.0), 620.0, (0.60, 0.82, 1.0), 4.4)

    bpy.ops.mesh.primitive_plane_add(size=22.0, location=(0.0, 0.0, 0.0))
    floor = bpy.context.active_object
    fm = bpy.data.materials.new("StudioFloor")
    fm.use_nodes = True
    fm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.055, 0.072, 0.095, 1.0)
    fm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.50
    floor.data.materials.append(fm)

    # 1. STANDING COMBAT AIM (x = -2.35, angled +24 deg toward viewer-right)
    a1, _ = build_rigged_soldier("stand")
    apply_pose(a1, (-2.35, 0.0, -0.02), (0.0, 0.0, 24.0), {
        "Pelvis":  (  4.0, 0.0,  0.0),
        "Chest":   (  6.0, 0.0, -10.0),
        "Head":    ( -4.0, 0.0,  10.0),
        "Thigh.L": ( 12.0, 0.0,  0.0),
        "Shin.L":  (-14.0, 0.0,  0.0),
        "Thigh.R": (-10.0, 0.0,  0.0),
        "Shin.R":  ( -8.0, 0.0,  0.0),
    })
    w1 = import_weapon("stand")
    w1.location = Vector((-2.25, -0.34, 1.27))
    w1.rotation_euler = Euler((0.0, 0.0, math.radians(180.0 + 24.0)), "XYZ")
    # IK hands directly onto rifle pistol grip & foregrip (elbows naturally down!)
    add_arm_ik(a1, "L", Vector((-2.31, -0.28, 1.20)), Vector((-2.65,  0.15, 0.70)))
    add_arm_ik(a1, "R", Vector((-2.14, -0.48, 1.22)), Vector((-1.95,  0.15, 0.70)))

    # 2. ONE-KNEE KNEELING / CROUCH (x = -0.85)
    a2, _ = build_rigged_soldier("kneel")
    apply_pose(a2, (-0.85, 0.0, -0.44), (0.0, 0.0, 22.0), {
        "Pelvis":  (  8.0, 0.0,  0.0),
        "Chest":   (  6.0, 0.0, -8.0),
        "Head":    (-10.0, 0.0,  8.0),
        "Thigh.L": ( 84.0, 0.0,  0.0),
        "Shin.L":  (-84.0, 0.0,  0.0),
        "Thigh.R": (-12.0, 0.0,  0.0),
        "Shin.R":  (-82.0, 0.0,  0.0),
    })
    w2 = import_weapon("kneel")
    w2.location = Vector((-0.76, -0.34, 0.85))
    w2.rotation_euler = Euler((0.0, 0.0, math.radians(180.0 + 22.0)), "XYZ")
    add_arm_ik(a2, "L", Vector((-0.82, -0.28, 0.78)), Vector((-1.15,  0.15, 0.35)))
    add_arm_ik(a2, "R", Vector((-0.66, -0.48, 0.80)), Vector((-0.45,  0.15, 0.35)))

    # 3. FULL PRONE (lying flat on BELLY facing viewer-right at x = +0.55!)
    a3, _ = build_rigged_soldier("prone")
    apply_pose(a3, (0.30, 0.05, 0.16), (82.0, 0.0, 72.0), {
        "Pelvis":  (  0.0,  0.0, 0.0),
        "Chest":   (-18.0,  0.0, 0.0),
        "Head":    (-48.0,  0.0, 0.0),
        "Thigh.L": (  4.0, -8.0, 0.0),
        "Shin.L":  ( -6.0,  0.0, 0.0),
        "Thigh.R": (  4.0,  8.0, 0.0),
        "Shin.R":  ( -6.0,  0.0, 0.0),
    })
    w3 = import_weapon("prone")
    w3.location = Vector((1.12, -0.20, 0.28))
    w3.rotation_euler = Euler((0.0, 0.0, math.radians(180.0 + 72.0)), "XYZ")
    add_arm_ik(a3, "L", Vector((1.00, -0.24, 0.22)), Vector((0.80, -0.55, 0.08)))
    add_arm_ik(a3, "R", Vector((1.22, -0.16, 0.23)), Vector((0.95,  0.22, 0.08)))

    # 4. MID-AIR JUMPING (x = +2.45, airborne +0.50m!)
    a4, _ = build_rigged_soldier("jump")
    apply_pose(a4, (2.45, 0.0, 0.48), (0.0, 0.0, -20.0), {
        "Pelvis":  ( 10.0, 0.0, 0.0),
        "Chest":   (  8.0, 0.0, 0.0),
        "Head":    (-12.0, 0.0, 0.0),
        "Thigh.L": ( 64.0, 0.0, 0.0),
        "Shin.L":  (-74.0, 0.0, 0.0),
        "Thigh.R": (-22.0, 0.0, 0.0),
        "Shin.R":  (-50.0, 0.0, 0.0),
    })
    w4 = import_weapon("jump")
    w4.location = Vector((2.36, -0.34, 1.72))
    w4.rotation_euler = Euler((math.radians(-10.0), 0.0, math.radians(180.0 - 20.0)), "XYZ")
    add_arm_ik(a4, "L", Vector((2.26, -0.44, 1.66)), Vector((2.05,  0.15, 1.20)))
    add_arm_ik(a4, "R", Vector((2.42, -0.28, 1.64)), Vector((2.78,  0.15, 1.20)))

    cam_data = bpy.data.cameras.new("PoseCam")
    cam_data.lens = 48.0
    cam_obj = bpy.data.objects.new("PoseCam", cam_data)
    cam_obj.location = Vector((0.0, -9.2, 1.35))
    cam_obj.rotation_euler = (Vector((0.0, 0.0, 1.00)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    scene.render.filepath = str(OUT_PNG)
    bpy.ops.render.render(write_still=True)
    print(f"POSES_PROOF_DONE {OUT_PNG}")


if __name__ == "__main__":
    main()
