"""Export all 8 sharp-camo 2K-PBR soldiers with real 53-bone MPFB2 GPU skinning
(JOINTS_0 + WEIGHTS_0 in .glb) AND bake 10 NVIDIA Kimodo-SOMA-RP-v1.2 optical-mocap
clips (stand_idle, stand_aim, walk_fwd, run_fwd, sprint, jump_leap, kneel_aim,
crouch_walk, prone_aim, prone_crawl) into assets/animations/soldier_clips.tcanim!

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/build_skinned_soldiers_and_anims.py
"""
import math
import shutil
import struct
from pathlib import Path

import bpy
import numpy as np
from mathutils import Euler, Matrix, Quaternion, Vector
from bl_ext.blender_org.mpfb.services.humanservice import HumanService

ROOT = Path(r"C:\GithubProjs\turncoat")
MOCAP_DIR = ROOT / "asset_src" / "mocap"
BACKUP_DIR = ROOT / "asset_src" / "apose_characters"
CHAR_DIR = ROOT / "assets" / "models" / "characters"
ANIM_DIR = ROOT / "assets" / "animations"
ANIM_DIR.mkdir(parents=True, exist_ok=True)

ROSTER = [
    "t1_assault", "t1_engineer", "t1_support", "t1_recon",
    "t2_assault", "t2_engineer", "t2_support", "t2_recon",
]

# Blender (-Y fwd, -X right, +Z up) -> Engine LH (+Z fwd, +X right, +Y up):
#   p_eng = (-p_bl.x, +p_bl.z, -p_bl.y)
C_BL_TO_ENG = Matrix((
    (-1.0,  0.0,  0.0, 0.0),
    ( 0.0,  0.0,  1.0, 0.0),
    ( 0.0, -1.0,  0.0, 0.0),
    ( 0.0,  0.0,  0.0, 1.0),
))
C_INV = C_BL_TO_ENG.inverted()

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

# (clip_name, npz_stem, rifle_mode, frame_stride)
CLIPS_SPEC = [
    ("stand_idle",  "stand_idle",  "low_ready", 2),
    ("stand_aim",   "stand_aim",   "aim",       2),
    ("walk_fwd",    "walk_fwd",    "aim",       2),
    ("run_fwd",     "run_fwd",     "sprint",    2),
    ("sprint",      "sprint",      "sprint",    2),
    ("jump_leap",   "jump_leap",   "sprint",    2),
    ("kneel_aim",   "kneel_aim",   "aim",       2),
    ("crouch_walk", "crouch_walk", "aim",       2),
    ("prone_aim",   "prone_aim",   "prone",     2),
    ("prone_crawl", "prone_crawl", "prone",     2),
]


def soma_to_bl(v3) -> Vector:
    return Vector((float(v3[0]), -float(v3[2]), float(v3[1])))


def bl_col_to_eng_row(m_bl: Matrix) -> Matrix:
    """Convert Blender 4x4 column-vector affine matrix to Engine LH 4x4 row-vector Mat4."""
    return (C_BL_TO_ENG @ m_bl @ C_INV).transposed()


def eng_row_to_trs(m_row: Matrix):
    """Decompose Engine LH row-vector Mat4 into (tx,ty,tz, qx,qy,qz,qw).
    Note: in row-vector convention v' = v * R, so column-vector R_col = R^T!
    Quaternion q in Turncoat uses standard row-vector Mat4::from_quat(q):
      Verify: in src/core/types.h, check whether q matches R_col = m_row.transposed().
    """
    tx, ty, tz = m_row[3][0], m_row[3][1], m_row[3][2]
    # Convert row-vector 3x3 to column-vector 3x3 for Blender's to_quaternion()
    rot_col = m_row.to_3x3().transposed()
    q = rot_col.to_quaternion().normalized()
    return (tx, ty, tz, q.x, q.y, q.z, q.w)


def build_mpfb2_template():
    """Spawn CC0 MPFB2 53-bone human + game_engine rig scaled to 1.80m."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    donor = HumanService.create_human()
    rig = HumanService.add_builtin_rig(donor, "game_engine", import_weights=True)
    rig.name = "tc_soldier_rig"
    d_zs = [v.co.z for v in donor.data.vertices]
    d_scale = 1.80 / max(1e-4, max(d_zs) - min(d_zs))
    rig.scale = (d_scale, d_scale, d_scale)
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action="DESELECT")
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return donor, rig


def get_topological_bones(rig) -> list[str]:
    """Return all bones in strict parent-first topological order."""
    order = []
    visited = set()

    def visit(b):
        if b.name in visited:
            return
        if b.parent is not None:
            visit(b.parent)
        visited.add(b.name)
        order.append(b.name)

    for b in rig.data.bones:
        visit(b)
    return order


def export_skinned_soldier(name: str, bone_order: list[str]):
    """Transfer MPFB2 53-bone weights onto A-pose soldier and export skinned .glb."""
    src = BACKUP_DIR / f"{name}_apose.glb"
    dst = CHAR_DIR / f"{name}.glb"
    if not src.exists():
        print(f"MISSING A-pose backup {src}")
        return

    donor, rig = build_mpfb2_template()
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(src))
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

    # Create vertex groups in exact bone_order so joint indices are deterministic
    for bname in bone_order:
        soldier.vertex_groups.new(name=bname)
    dt = soldier.modifiers.new("WeightTransfer", "DATA_TRANSFER")
    dt.object = donor
    dt.use_vert_data = True
    dt.data_types_verts = {"VGROUP_WEIGHTS"}
    dt.vert_mapping = "POLYINTERP_NEAREST"
    bpy.context.view_layer.objects.active = soldier
    bpy.ops.object.modifier_apply(modifier=dt.name)

    # Limit to 4 bone influences per vertex and normalize to sum=1.0 for GPU 4-bone skinning
    bpy.ops.object.mode_set(mode="WEIGHT_PAINT")
    bpy.ops.object.vertex_group_limit_total(group_select_mode="ALL", limit=4)
    bpy.ops.object.vertex_group_normalize_all(group_select_mode="ALL", lock_active=False)
    bpy.ops.object.mode_set(mode="OBJECT")

    bpy.data.objects.remove(donor, do_unlink=True)
    soldier.parent = rig
    arm_mod = soldier.modifiers.new("Armature", "ARMATURE")
    arm_mod.object = rig

    bpy.ops.object.select_all(action="DESELECT")
    rig.select_set(True)
    soldier.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.export_scene.gltf(
        filepath=str(dst),
        export_format="GLB",
        export_yup=True,
        use_selection=True,
        export_skins=True,
        export_all_influences=False,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=92,
    )
    print(f"Exported skinned {dst.name}: {len(soldier.data.polygons)} polys, {dst.stat().st_size / 1024:.1f} KB")


def bake_animations(bone_order: list[str]):
    """Bake all 10 Kimodo-SOMA optical-mocap clips + dual-hand rifle IK into soldier_clips.tcanim."""
    donor, rig = build_mpfb2_template()
    bpy.data.objects.remove(donor, do_unlink=True)

    # 53 MPFB2 bones + 1 virtual "wep_root" bone (index 53, parent = -1)
    all_bones = list(bone_order) + ["wep_root"]
    name_to_idx = {n: i for i, n in enumerate(all_bones)}
    parent_indices = []
    model_bind_eng = []
    inv_bind_eng = []
    local_bind_eng = []

    for bname in bone_order:
        b = rig.data.bones[bname]
        p_idx = name_to_idx[b.parent.name] if b.parent else -1
        parent_indices.append(p_idx)
        m_eng = bl_col_to_eng_row(b.matrix_local)
        model_bind_eng.append(m_eng)
        inv_bind_eng.append(m_eng.inverted())
        if p_idx >= 0:
            local_bind_eng.append(m_eng @ model_bind_eng[p_idx].inverted())
        else:
            local_bind_eng.append(m_eng.copy())

    # Virtual bone 53: wep_root (identity bind pose, root-level)
    parent_indices.append(-1)
    model_bind_eng.append(Matrix.Identity(4))
    inv_bind_eng.append(Matrix.Identity(4))
    local_bind_eng.append(Matrix.Identity(4))

    # Create persistent IK empties for right & left hands
    ik_r_t = bpy.data.objects.new("ik_r_t", None)
    ik_r_p = bpy.data.objects.new("ik_r_p", None)
    ik_l_t = bpy.data.objects.new("ik_l_t", None)
    ik_l_p = bpy.data.objects.new("ik_l_p", None)
    for o in (ik_r_t, ik_r_p, ik_l_t, ik_l_p):
        bpy.context.scene.collection.objects.link(o)

    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="POSE")
    for side, t_obj, p_obj in [("r", ik_r_t, ik_r_p), ("l", ik_l_t, ik_l_p)]:
        pb = rig.pose.bones[f"lowerarm_{side}"]
        ik = pb.constraints.new("IK")
        ik.target = t_obj
        ik.pole_target = p_obj
        ik.pole_angle = math.radians(-90.0)
        ik.chain_count = 2
    bpy.ops.object.mode_set(mode="OBJECT")

    baked_clips = []
    hips_rest_z = rig.data.bones["pelvis"].head_local.z

    for clip_name, npz_stem, rifle_mode, stride in CLIPS_SPEC:
        npz_path = MOCAP_DIR / f"{npz_stem}.npz"
        if not npz_path.exists():
            print(f"MISSING mocap {npz_path}, skipping")
            continue
        d = np.load(str(npz_path))
        pj_all = d["posed_joints"]
        fps = float(d["fps"]) / stride if "fps" in d else 30.0 / stride
        frame_indices = list(range(0, len(pj_all), stride))
        # Trim very end if > 45 frames to keep loops crisp & compact
        if len(frame_indices) > 45:
            frame_indices = frame_indices[:45]

        # Compute base facing yaw from frame 0 so every clip faces Blender -Y (= Engine +Z)
        bl0 = [soma_to_bl(pj_all[frame_indices[0]][j]) for j in range(len(pj_all[0]))]
        v_up0 = (bl0[1] - bl0[0]).normalized()
        v_lr0 = (bl0[67] - bl0[72]).normalized()
        v_fwd0 = v_lr0.cross(v_up0)
        v_fwd0.z = 0.0
        if v_fwd0.length > 1e-4:
            v_fwd0.normalize()
            yaw_fix = math.atan2(v_fwd0.x, -v_fwd0.y)  # angle from -Y
        else:
            yaw_fix = 0.0
        rot_fix = Matrix.Rotation(-yaw_fix, 3, "Z")

        frames_data = []
        bpy.context.view_layer.objects.active = rig
        bpy.ops.object.mode_set(mode="POSE")

        for fi in frame_indices:
            # Reset all pose bones cleanly each frame
            for pb in rig.pose.bones:
                pb.matrix_basis = Matrix.Identity(4)

            pj = pj_all[fi]
            bl_j = [rot_fix @ soma_to_bl(pj[j]) for j in range(len(pj))]
            hips_xy = Vector((bl_j[0].x, bl_j[0].y, 0.0))
            bl_j = [p - hips_xy for p in bl_j]  # in-place locomotion!

            # Clamp feet so character never sinks below floor Z=0
            min_foot_z = min(bl_j[69].z, bl_j[70].z, bl_j[74].z, bl_j[75].z)
            z_lift = max(0.0, 0.03 - min_foot_z) if rifle_mode != "prone" else max(0.0, 0.04 - min(p.z for p in bl_j))
            hips_z = bl_j[0].z + z_lift

            # Align pelvis root position + orientation
            v_up = (bl_j[1] - bl_j[0]).normalized()
            v_lr = (bl_j[67] - bl_j[72]).normalized()
            v_fwd = v_lr.cross(v_up).normalized()
            pb_pelvis = rig.pose.bones["pelvis"]
            pb_pelvis.rotation_mode = "QUATERNION"
            rest_up = (pb_pelvis.bone.tail_local - pb_pelvis.bone.head_local).normalized()
            q_up = rest_up.rotation_difference(v_up)
            cur_fwd = q_up @ Vector((0.0, -1.0, 0.0))
            cur_fwd_p = (cur_fwd - v_up * cur_fwd.dot(v_up)).normalized()
            tgt_fwd_p = (v_fwd - v_up * v_fwd.dot(v_up)).normalized()
            q_pelvis = cur_fwd_p.rotation_difference(tgt_fwd_p) @ q_up
            pelvis_loc = Vector((0.0, 0.0, hips_z))
            pb_pelvis.matrix = Matrix.Translation(pelvis_loc) @ q_pelvis.to_matrix().to_4x4() @ pb_pelvis.bone.matrix_local.to_3x3().to_4x4()
            bpy.context.view_layer.update()

            # Retarget spine, head, legs (skip arms since 2-bone IK locks arms onto rifle!)
            for bname, s_par, s_chi in SOMA_MAP:
                if bname.startswith("upperarm") or bname.startswith("lowerarm"):
                    continue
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
                pb.matrix = Matrix.Translation(pb.head) @ q_delta.to_matrix().to_4x4() @ Matrix.Translation(-pb.head) @ m_cur
                bpy.context.view_layer.update()

            # Compute exact rifle world matrix & dual-hand IK targets!
            sh_r = rig.pose.bones["upperarm_r"].head.copy()
            sh_l = rig.pose.bones["upperarm_l"].head.copy()
            fwd = Vector((0.0, -1.0, 0.0))   # Blender -Y = Engine +Z
            right = Vector((-1.0, 0.0, 0.0)) # Blender -X = Engine +X
            up_w = Vector((0.0, 0.0, 1.0))   # Blender +Z = Engine +Y

            if rifle_mode == "prone":
                wep_pos = sh_r + fwd * 0.34 - right * 0.03 + up_w * 0.02
                wep_pos.z = max(wep_pos.z, 0.24)
                aim_dir = Vector((0.0, -1.0, 0.02)).normalized()
            elif rifle_mode == "low_ready":
                wep_pos = sh_r + fwd * 0.28 - right * 0.06 - up_w * 0.14
                aim_dir = (fwd - right * 0.32 - up_w * 0.24).normalized()
            elif rifle_mode == "sprint":
                wep_pos = sh_r + fwd * 0.26 - right * 0.08 - up_w * 0.12
                aim_dir = (fwd - right * 0.45 - up_w * 0.15).normalized()
            else:  # "aim" (stand_aim, walk_fwd, kneel_aim, crouch_walk)
                wep_pos = sh_r + fwd * 0.32 - right * 0.03 - up_w * 0.05
                aim_dir = Vector((0.0, -1.0, 0.01)).normalized()

            # Rifle frame in Blender: +Y = barrel forward, +Z = up, +X = right
            wep_rot = aim_dir.to_track_quat("Y", "Z").to_matrix().to_4x4()
            # Flip local X/Y so +Y matches aim_dir and +Z is up -> standard rifle basis
            wep_m_bl = Matrix.Translation(wep_pos) @ wep_rot

            # Grip offsets from rifle receiver center (fp_assault.glb: receiver at origin, +Y=muzzle)
            # Right hand on pistol grip: (0, -0.09, -0.07); Left hand on foregrip: (0, +0.16, -0.04)
            ik_r_t.location = wep_m_bl @ Vector((0.0, -0.09, -0.065))
            ik_l_t.location = wep_m_bl @ Vector((0.0, +0.16, -0.040))
            ik_r_p.location = sh_r + right * 0.34 - up_w * 0.44 - fwd * 0.10
            ik_l_p.location = sh_l - right * 0.34 - up_w * 0.44 + fwd * 0.10
            bpy.context.view_layer.update()

            # Extract exact Engine LH local BoneTrs for all 53 bones + wep_root!
            model_pose_eng = []
            local_trs_frame = []
            for bi, bname in enumerate(bone_order):
                m_bl = rig.pose.bones[bname].matrix.copy()
                m_eng = bl_col_to_eng_row(m_bl)
                model_pose_eng.append(m_eng)
                p_idx = parent_indices[bi]
                m_loc = (m_eng @ model_pose_eng[p_idx].inverted()) if p_idx >= 0 else m_eng
                local_trs_frame.append(eng_row_to_trs(m_loc))

            # Bone 53: wep_root in Engine LH (note: rifle +Y in Blender maps to +Z in Engine when oriented with +Y=-Y!)
            # Convert weapon basis directly to Engine LH:
            # Engine weapon space has +Z = barrel forward, +Y = up, +X = right.
            # In Blender, wep_m_bl has +Y = barrel forward, +Z = up, +X = right.
            # Map weapon local (x_e, y_e, z_e) -> Blender (x_e, z_e, y_e) -> wait: C_BL_TO_ENG maps
            # Blender (-x, z, -y) to Engine (x, y, z), so in Engine:
            #   fwd_e = (-aim_dir.x, aim_dir.z, -aim_dir.y)
            #   up_e  = (0, 1, 0)
            #   right_e = up_e.cross(fwd_e).normalized()
            fwd_e = Vector((-aim_dir.x, aim_dir.z, -aim_dir.y)).normalized()
            up_e = Vector((0.0, 1.0, 0.0))
            right_e = up_e.cross(fwd_e).normalized()
            up_e = fwd_e.cross(right_e).normalized()
            pos_e = Vector((-wep_pos.x, wep_pos.z, -wep_pos.y))
            wep_eng_row = Matrix((
                (right_e.x, right_e.y, right_e.z, 0.0),
                (up_e.x,    up_e.y,    up_e.z,    0.0),
                (fwd_e.x,   fwd_e.y,   fwd_e.z,   0.0),
                (pos_e.x,   pos_e.y,   pos_e.z,   1.0),
            ))
            local_trs_frame.append(eng_row_to_trs(wep_eng_row))
            frames_data.append(local_trs_frame)

        bpy.ops.object.mode_set(mode="OBJECT")
        baked_clips.append((clip_name, fps, frames_data))
        print(f"Baked clip '{clip_name}': {len(frames_data)} frames @ {fps:.1f} fps")

    # Write compact binary pack: assets/animations/soldier_clips.tcanim
    out_path = ANIM_DIR / "soldier_clips.tcanim"
    with open(out_path, "wb") as f:
        # Header: magic="TCAN", version=1, bone_count, clip_count
        f.write(struct.pack("<4sIII", b"TCAN", 1, len(all_bones), len(baked_clips)))
        # Skeleton section
        for bi, bname in enumerate(all_bones):
            nb = bname.encode("utf-8")
            f.write(struct.pack("<Hi", len(nb), parent_indices[bi]))
            f.write(nb)
            # 16 floats local_bind_pose + 16 floats model_bind_pose + 16 floats inv_bind_pose (row-major)
            for mat in (local_bind_eng[bi], model_bind_eng[bi], inv_bind_eng[bi]):
                vals = [mat[r][c] for r in range(4) for c in range(4)]
                f.write(struct.pack("<16f", *vals))
        # Clips section
        for clip_name, fps, frames_data in baked_clips:
            cn = clip_name.encode("utf-8")
            f.write(struct.pack("<HIf", len(cn), len(frames_data), float(fps)))
            f.write(cn)
            for frame in frames_data:
                for trs in frame:
                    f.write(struct.pack("<7f", *trs))

    print(f"Wrote {out_path} ({out_path.stat().st_size / 1024:.1f} KB, {len(all_bones)} bones, {len(baked_clips)} clips)")


def main():
    donor, rig = build_mpfb2_template()
    bone_order = get_topological_bones(rig)
    print(f"MPFB2 skeleton: {len(bone_order)} bones (root={bone_order[0]})")

    for name in ROSTER:
        export_skinned_soldier(name, bone_order)
    shutil.copy2(CHAR_DIR / "t1_assault.glb", CHAR_DIR / "soldier_t1.glb")
    shutil.copy2(CHAR_DIR / "t2_assault.glb", CHAR_DIR / "soldier_t2.glb")

    bake_animations(bone_order)
    print("SKINNED_SOLDIERS_AND_ANIMS_DONE")


if __name__ == "__main__":
    main()
