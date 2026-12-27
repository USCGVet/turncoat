"""Pose all 8 sharp-camo 2K-PBR Turncoat class soldiers into an authentic
two-handed combat rifle hold using CC0 MPFB2's 53-bone game_engine rig + 2-bone IK!

In Turncoat's Blender->glTF->Engine coordinate chain:
  Blender (X, Y, Z) -> Engine (-X, +Z, -Y)
  Engine 3P rifle receiver sits at (+0.13, 1.28, +0.32):
    Right hand (pistol grip): Engine (+0.13, 1.22, +0.24) -> Blender (-0.13, -0.24, 1.22)
    Left hand  (foregrip):    Engine (+0.08, 1.26, +0.46) -> Blender (-0.08, -0.46, 1.26)

Backs up A-pose meshes to asset_src/apose_characters/ before overwriting
assets/models/characters/t{1,2}_{assault,engineer,support,recon}.glb + soldier_t{1,2}.glb.

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/pose_roster_combat_hold.py
"""
import math
import shutil
from pathlib import Path

import bpy
from mathutils import Vector
from bl_ext.blender_org.mpfb.services.humanservice import HumanService

ROOT = Path(r"C:\GithubProjs\turncoat")
CHAR_DIR = ROOT / "assets" / "models" / "characters"
BACKUP_DIR = ROOT / "asset_src" / "apose_characters"
BACKUP_DIR.mkdir(parents=True, exist_ok=True)

ROSTER = [
    "t1_assault", "t1_engineer", "t1_support", "t1_recon",
    "t2_assault", "t2_engineer", "t2_support", "t2_recon",
]


def pose_one(name: str):
    dst = CHAR_DIR / f"{name}.glb"
    bak = BACKUP_DIR / f"{name}_apose.glb"
    if not bak.exists():
        if not dst.exists():
            print(f"MISSING {dst}")
            return
        shutil.copy2(dst, bak)

    bpy.ops.wm.read_factory_settings(use_empty=True)

    # 1. Spawn CC0 MPFB2 53-bone human donor & scale to 1.80m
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

    # 2. Import A-pose sharp-camo soldier (1.80m tall, feet at Z=0, facing -Y)
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(bak))
    meshes = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    soldier = bpy.context.view_layer.objects.active
    soldier.name = name
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.object.shade_smooth()

    # 3. Transfer MPFB2's smooth 53-bone vertex weights onto the TRELLIS.2 soldier
    for vg in donor.vertex_groups:
        soldier.vertex_groups.new(name=vg.name)
    dt = soldier.modifiers.new("WeightTransfer", "DATA_TRANSFER")
    dt.object = donor
    dt.use_vert_data = True
    dt.data_types_verts = {"VGROUP_WEIGHTS"}
    dt.vert_mapping = "POLYINTERP_NEAREST"
    bpy.context.view_layer.objects.active = soldier
    bpy.ops.object.modifier_apply(modifier=dt.name)

    # Remove donor mesh; bind soldier to 53-bone rig
    bpy.data.objects.remove(donor, do_unlink=True)
    soldier.parent = rig
    arm_mod = soldier.modifiers.new("Armature", "ARMATURE")
    arm_mod.object = rig

    # 4. Pose arms into exact two-handed combat rifle hold via 2-bone IK!
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="POSE")

    sh_r = rig.matrix_world @ rig.pose.bones["upperarm_r"].head
    sh_l = rig.matrix_world @ rig.pose.bones["upperarm_l"].head

    # Slight natural forward torso lean + right-shoulder pocket tuck
    for bname, rx in [("spine_01", 3.0), ("spine_02", 4.0), ("spine_03", 3.0)]:
        if bname in rig.pose.bones:
            pb = rig.pose.bones[bname]
            pb.rotation_mode = "XYZ"
            pb.rotation_euler = (math.radians(rx), 0.0, 0.0)

    # Exact pistol-grip (right hand) and foregrip (left hand) positions matching dx11/dx12 3P rifle!
    # Blender (-X = anatomical right, -Y = forward, +Z = up)
    grip_r = Vector((-0.125, -0.245, 1.225))
    grip_l = Vector((-0.075, -0.455, 1.265))
    pole_r = sh_r + Vector((-0.34, +0.10, -0.44))
    pole_l = sh_l + Vector((+0.34, -0.10, -0.44))

    def bind_ik(side: str, target_w: Vector, pole_w: Vector):
        t_obj = bpy.data.objects.new(f"ik_{side}", None)
        t_obj.location = target_w
        bpy.context.scene.collection.objects.link(t_obj)
        p_obj = bpy.data.objects.new(f"pole_{side}", None)
        p_obj.location = pole_w
        bpy.context.scene.collection.objects.link(p_obj)
        pb = rig.pose.bones[f"lowerarm_{side}"]
        ik = pb.constraints.new("IK")
        ik.target = t_obj
        ik.pole_target = p_obj
        ik.pole_angle = math.radians(-90.0)
        ik.chain_count = 2

    bind_ik("r", grip_r, pole_r)
    bind_ik("l", grip_l, pole_l)
    bpy.context.view_layer.update()
    bpy.ops.object.mode_set(mode="OBJECT")

    # 5. Bake deformed combat-hold mesh & unparent cleanly
    bpy.ops.object.select_all(action="DESELECT")
    soldier.select_set(True)
    bpy.context.view_layer.objects.active = soldier
    bpy.ops.object.modifier_apply(modifier=arm_mod.name)
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Remove rig and empties so only the clean combat-posed mesh is exported
    for o in list(bpy.context.scene.objects):
        if o != soldier:
            bpy.data.objects.remove(o, do_unlink=True)

    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=92,
    )
    print(f"Posed {dst.name}: {len(soldier.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def main():
    for name in ROSTER:
        pose_one(name)
    shutil.copy2(CHAR_DIR / "t1_assault.glb", CHAR_DIR / "soldier_t1.glb")
    shutil.copy2(CHAR_DIR / "t2_assault.glb", CHAR_DIR / "soldier_t2.glb")
    print("ROSTER_COMBAT_HOLD_DONE")


if __name__ == "__main__":
    main()
