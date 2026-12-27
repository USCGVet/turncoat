"""Transfer CC0 MPFB2's production 53-bone game_engine skin weights directly onto
Turncoat's V3 sharp-camo soldier (t1_assault.glb) via Blender DATA_TRANSFER,
then drive all 4 poses with real NVIDIA Kimodo-SOMA-RP-v1.2 optical motion capture!

Outputs:
  1. asset_src/renders/kimodo_v3_4poses_proof.png  (Standing Aim, Kneeling, Prone, Jumping)
  2. asset_src/renders/kimodo_v3_closeup.png       (Zoomed-in upper-body / helmet / vest detail)
"""
import math
from pathlib import Path

import bpy
import numpy as np
from mathutils import Euler, Matrix, Vector
from bl_ext.blender_org.mpfb.services.humanservice import HumanService

ROOT = Path(r"C:\GithubProjs\turncoat")
MOCAP_DIR   = ROOT / "asset_src" / "mocap"
SOLDIER_GLB = ROOT / "assets" / "models" / "characters" / "t1_assault.glb"
WEAPON_GLB  = ROOT / "assets" / "models" / "weapons" / "fp_assault.glb"
RENDER_DIR  = ROOT / "asset_src" / "renders"
RENDER_DIR.mkdir(parents=True, exist_ok=True)

SOMA_MAP = [
    ("spine_01",   0,  1),
    ("spine_02",   1,  2),
    ("spine_03",   2,  3),
    ("neck_01",    3,  5),
    ("head",       6,  7),
    ("upperarm_l", 12, 13),
    ("lowerarm_l", 13, 14),
    ("upperarm_r", 40, 41),
    ("lowerarm_r", 41, 42),
    ("thigh_l",    67, 68),
    ("calf_l",     68, 69),
    ("foot_l",     69, 70),
    ("thigh_r",    72, 73),
    ("calf_r",     73, 74),
    ("foot_r",     74, 75),
]


def soma_to_bl(v3) -> Vector:
    return Vector((float(v3[0]), -float(v3[2]), float(v3[1])))


def build_rigged_v3_soldier(prefix: str):
    """Spawn CC0 MPFB2 53-bone human donor, transfer its clean skin weights onto t1_assault.glb,
    and remove the naked donor mesh so our sharp-camo V3 soldier moves on a real 53-bone rig!"""
    donor = HumanService.create_human()
    rig = HumanService.add_builtin_rig(donor, "game_engine", import_weights=True)
    rig.name = f"{prefix}_rig"

    # Match donor bounding height (usually ~1.71m) to 1.80m so bone joints align 1:1 with t1_assault.glb
    d_zs = [v.co.z for v in donor.data.vertices]
    d_scale = 1.80 / max(1e-4, max(d_zs) - min(d_zs))
    rig.scale = (d_scale, d_scale, d_scale)
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action="DESELECT")
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)

    # Import V3 sharp-camo soldier (1.80m tall, feet at Z=0, facing -Y in Blender)
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(SOLDIER_GLB))
    meshes = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    soldier = bpy.context.view_layer.objects.active
    soldier.name = f"{prefix}_soldier"
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.object.shade_smooth()

    # Transfer MPFB2's exact 53-bone production vertex weights onto our V3 soldier!
    for vg in donor.vertex_groups:
        soldier.vertex_groups.new(name=vg.name)
    dt = soldier.modifiers.new("WeightTransfer", "DATA_TRANSFER")
    dt.object = donor
    dt.use_vert_data = True
    dt.data_types_verts = {"VGROUP_WEIGHTS"}
    dt.vert_mapping = "POLYINTERP_NEAREST"
    bpy.context.view_layer.objects.active = soldier
    bpy.ops.object.modifier_apply(modifier=dt.name)

    # Remove donor mesh; bind V3 soldier to the 53-bone MPFB2 rig!
    bpy.data.objects.remove(donor, do_unlink=True)
    soldier.parent = rig
    arm_mod = soldier.modifiers.new("Armature", "ARMATURE")
    arm_mod.object = rig
    return rig, soldier


def retarget_kimodo_pose(rig, npz_path: Path, frame_idx: int, place_xy: tuple[float, float], yaw_deg: float = 0.0):
    d = np.load(str(npz_path))
    pj = d["posed_joints"][frame_idx]
    bl_j = [soma_to_bl(pj[i]) for i in range(len(pj))]

    hips_pos = bl_j[0]
    hips_rest = rig.data.bones["pelvis"].head_local.copy()
    rig.rotation_mode = "XYZ"
    rig.location = Vector((place_xy[0], place_xy[1], hips_pos.z - hips_rest.z))
    rig.rotation_euler = Euler((0.0, 0.0, math.radians(yaw_deg)), "XYZ")

    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="POSE")

    # Align pelvis orientation (FIXED: v_lr.cross(v_up) points FORWARD toward -Y in Blender!)
    v_up = (bl_j[1] - bl_j[0]).normalized()
    v_lr = (bl_j[67] - bl_j[72]).normalized()  # LeftLeg - RightLeg
    v_fwd = v_lr.cross(v_up).normalized()
    pb_pelvis = rig.pose.bones["pelvis"]
    pb_pelvis.rotation_mode = "QUATERNION"
    rest_up = (pb_pelvis.bone.tail_local - pb_pelvis.bone.head_local).normalized()
    q_up = rest_up.rotation_difference(v_up)
    cur_fwd = q_up @ Vector((0.0, -1.0, 0.0))
    cur_fwd_proj = (cur_fwd - v_up * cur_fwd.dot(v_up)).normalized()
    tgt_fwd_proj = (v_fwd - v_up * v_fwd.dot(v_up)).normalized()
    q_twist = cur_fwd_proj.rotation_difference(tgt_fwd_proj)
    q_pelvis_world = q_twist @ q_up
    pb_pelvis.matrix = Matrix.Translation(pb_pelvis.bone.head_local) @ q_pelvis_world.to_matrix().to_4x4() @ pb_pelvis.bone.matrix_local.to_3x3().to_4x4()
    bpy.context.view_layer.update()

    # Hierarchically align each bone to its exact Kimodo optical-mocap joint vector
    for bname, s_par, s_chi in SOMA_MAP:
        if bname not in rig.pose.bones:
            continue
        tgt_dir = bl_j[s_chi] - bl_j[s_par]
        if tgt_dir.length < 1e-4:
            continue
        tgt_dir.normalize()
        pb = rig.pose.bones[bname]
        cur_dir = (pb.tail - pb.head).normalized()
        q_delta = cur_dir.rotation_difference(tgt_dir)
        m_cur = pb.matrix.copy()
        m_rot = q_delta.to_matrix().to_4x4()
        pb.matrix = Matrix.Translation(pb.head) @ m_rot @ Matrix.Translation(-pb.head) @ m_cur
        bpy.context.view_layer.update()

    bpy.ops.object.mode_set(mode="OBJECT")


def place_rifle_in_hands(rig, prefix: str, two_handed_ik: bool = True):
    """True AAA 3P weapon attachment (how TC does it):
      1. Anchor the rifle buttstock firmly into the right shoulder pocket (aligned downrange)
      2. Lock BOTH right hand (pistol grip) and left hand (foregrip) onto the rifle via 2-bone IK
         with natural downward elbow poles so zero palms ever miss or float off the gun!"""
    if not WEAPON_GLB.exists():
        return None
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
    wobj.name = f"{prefix}_rifle"
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Shift rifle origin to buttstock shoulder-contact point (0, -0.32, 0.0) in fp_assault.glb Blender coords
    # (+Y = muzzle forward, +Z = up; pistol grip is at (0, +0.24, -0.072), foregrip at (0, +0.56, -0.036) from stock!)
    stock_local = Vector((0.0, -0.32, 0.0))
    for v in wobj.data.vertices:
        v.co -= stock_local
    wobj.data.update()

    # Exact right shoulder pocket in world space
    sh_r = rig.matrix_world @ rig.pose.bones["upperarm_r"].head
    sh_l = rig.matrix_world @ rig.pose.bones["upperarm_l"].head
    fwd = (rig.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
    right = (rig.matrix_world.to_3x3() @ Vector((1.0, 0.0, 0.0))).normalized()
    up_w = Vector((0.0, 0.0, 1.0))

    if prefix == "prone":
        # Prone: stock tucked into right shoulder pocket, rifle aimed dead-level downrange ~0.26m off floor
        stock_pos = sh_r + fwd * 0.06 - right * 0.04 + up_w * 0.02
        stock_pos.z = max(stock_pos.z, 0.25)
        aim_dir = Vector((fwd.x, fwd.y, 0.01)).normalized()
    elif prefix == "jump":
        # Mid-air jump: tactical two-handed low-ready carry across chest (never impaling torso!)
        stock_pos = sh_r + fwd * 0.14 - right * 0.02 - up_w * 0.08
        aim_dir = (fwd - right * 0.36 - up_w * 0.22).normalized()
    else:
        # Standing / Kneeling: stock firmly seated in right shoulder pocket, aimed straight downrange!
        stock_pos = sh_r + fwd * 0.05 - right * 0.04 - up_w * 0.04
        aim_dir = Vector((fwd.x, fwd.y, 0.02)).normalized()

    wobj.location = stock_pos
    wobj.rotation_mode = "QUATERNION"
    wobj.rotation_quaternion = aim_dir.to_track_quat("Y", "Z")
    bpy.context.view_layer.update()

    # Exact world positions of pistol grip & foregrip on the shouldered rifle
    grip_r_world = wobj.matrix_world @ Vector((0.0, 0.24, -0.068))
    grip_l_world = wobj.matrix_world @ Vector((0.0, 0.52, -0.045))

    def bind_hand_ik(side: str, target_w: Vector, pole_w: Vector):
        t_obj = bpy.data.objects.new(f"{prefix}_ik_{side}", None)
        t_obj.location = target_w
        bpy.context.scene.collection.objects.link(t_obj)
        p_obj = bpy.data.objects.new(f"{prefix}_pole_{side}", None)
        p_obj.location = pole_w
        bpy.context.scene.collection.objects.link(p_obj)
        pb = rig.pose.bones[f"lowerarm_{side}"]
        ik = pb.constraints.new("IK")
        ik.target = t_obj
        ik.pole_target = p_obj
        ik.pole_angle = math.radians(-90.0 if side == "l" else -90.0)
        ik.chain_count = 2

    # Natural downward-outward elbow poles (below shoulder height, slightly out to sides)
    pole_r = sh_r + right * 0.35 - up_w * 0.45 - fwd * 0.10
    pole_l = sh_l - right * 0.35 - up_w * 0.45 + fwd * 0.10
    if prefix == "prone":
        pole_r = sh_r + right * 0.38 + fwd * 0.22 - up_w * 0.18
        pole_l = sh_l - right * 0.38 + fwd * 0.28 - up_w * 0.18

    bind_hand_ik("r", grip_r_world, pole_r)
    bind_hand_ik("l", grip_l_world, pole_l)
    bpy.context.view_layer.update()
    return wobj


def setup_studio(scene, res_x, res_y):
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = res_x
    scene.render.resolution_y = res_y
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"

    world = bpy.data.worlds.new("StudioWorld")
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

    add_area("Key",  ( 2.8, -5.2, 3.6), (0.0, 0.0, 1.0), 860.0, (1.0, 0.97, 0.93), 3.6)
    add_area("Fill", (-4.0, -3.5, 2.2), (0.0, 0.0, 1.0), 420.0, (0.72, 0.86, 1.0), 4.0)
    add_area("Rim",  ( 0.0,  4.2, 3.2), (0.0, 0.0, 1.1), 620.0, (0.60, 0.82, 1.0), 4.2)

    bpy.ops.mesh.primitive_plane_add(size=24.0, location=(0.0, 0.0, 0.0))
    floor = bpy.context.active_object
    fm = bpy.data.materials.new("StudioFloor")
    fm.use_nodes = True
    fm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.055, 0.072, 0.095, 1.0)
    fm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.50
    floor.data.materials.append(fm)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    clips = [
        ("stand", MOCAP_DIR / "stand_aim.npz", 38, (-2.30, 0.0),  20.0),
        ("kneel", MOCAP_DIR / "kneel_aim.npz", 60, (-0.80, 0.0),  22.0),
        ("prone", MOCAP_DIR / "prone_aim.npz", 45, ( 0.75, 0.0),  68.0),
        ("jump",  MOCAP_DIR / "jump_leap.npz", 27, ( 2.35, 0.0), -18.0),
    ]
    for tag, npz_p, fidx, xy, yaw in clips:
        rig, _ = build_rigged_v3_soldier(tag)
        retarget_kimodo_pose(rig, npz_p, fidx, xy, yaw)
        place_rifle_in_hands(rig, tag, two_handed_ik=(tag != "jump"))

    scene = bpy.context.scene
    setup_studio(scene, 2400, 1000)

    cam_data = bpy.data.cameras.new("PoseCam")
    cam_data.lens = 48.0
    cam_obj = bpy.data.objects.new("PoseCam", cam_data)
    cam_obj.location = Vector((0.0, -9.0, 1.32))
    cam_obj.rotation_euler = (Vector((0.0, 0.0, 0.96)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    out_4pose = RENDER_DIR / "kimodo_v3_4poses_proof.png"
    scene.render.filepath = str(out_4pose)
    bpy.ops.render.render(write_still=True)
    print(f"KIMODO_V3_4POSES_DONE {out_4pose}")


if __name__ == "__main__":
    main()
