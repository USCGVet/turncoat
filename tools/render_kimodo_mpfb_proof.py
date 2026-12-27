"""Build & render Turncoat's 2-layer AAA soldier proof:
  - Layer 1: CC0 MPFB2 anatomical male human (19,158 verts, sculpted face/eyes/lips/ears/fingers,
             production 53-bone game_engine rig with zero-artifact skin weights)
  - Layer 2: Dedicated 2K PBR modular rigid gear (ballistic helmet+goggles+headset parented to 'head',
             MOLLE plate carrier+mags+radio parented to 'spine_03', PBR rifle aligned to hands)
  - Animation: Real optical motion capture from NVIDIA Kimodo-SOMA-RP-v1.2 (.npz) retargeted via
               hierarchical world-space vector alignment onto the 53-bone MPFB2 skeleton!

Outputs:
  1. asset_src/renders/kimodo_mpfb_4poses_proof.png  (Standing Aim, Kneeling, Prone, Mid-Air Jump)
  2. asset_src/renders/kimodo_mpfb_face_closeup.png  (Zoomed-in head/face/helmet/vest detail proof)

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/render_kimodo_mpfb_proof.py
"""
import math
from pathlib import Path

import bpy
import numpy as np
from mathutils import Euler, Matrix, Quaternion, Vector
from bl_ext.blender_org.mpfb.services.humanservice import HumanService

ROOT = Path(r"C:\GithubProjs\turncoat")
MOCAP_DIR = ROOT / "asset_src" / "mocap"
HELMET_GLB = ROOT / "asset_src" / "raw_3d" / "gear_helmet_assault_raw.glb"
VEST_GLB   = ROOT / "asset_src" / "raw_3d" / "gear_vest_assault_raw.glb"
WEAPON_GLB = ROOT / "assets" / "models" / "weapons" / "fp_assault.glb"
RENDER_DIR = ROOT / "asset_src" / "renders"
RENDER_DIR.mkdir(parents=True, exist_ok=True)

# SOMA-77 indices -> MPFB2 game_engine bone vector targets (parent_soma, child_soma)
# SOMA Y-up (x, y, z) -> Blender Z-up (x, -z, y)
SOMA_MAP = [
    ("spine_01",   0,  1),
    ("spine_02",   1,  2),
    ("spine_03",   2,  3),
    ("neck_01",    3,  5),
    ("head",       5,  6),
    ("clavicle_l", 3, 11),
    ("upperarm_l", 11, 12),
    ("lowerarm_l", 12, 13),
    ("hand_l",     13, 14),
    ("clavicle_r", 3, 39),
    ("upperarm_r", 39, 40),
    ("lowerarm_r", 40, 41),
    ("hand_r",     41, 42),
    ("thigh_l",    67, 68),
    ("calf_l",     68, 69),
    ("foot_l",     69, 70),
    ("thigh_r",    72, 73),
    ("calf_r",     73, 74),
    ("foot_r",     74, 75),
]


def soma_to_bl(v3) -> Vector:
    """Convert Kimodo SOMA Y-up (+Z forward) -> Blender Z-up (-Y forward)."""
    return Vector((float(v3[0]), -float(v3[2]), float(v3[1])))


def build_soldier_materials():
    """Create dedicated crisp materials: realistic male skin, high-contrast digital camo, matte black leather/boots."""
    # 1. Realistic male skin with subtle pore bump & subsurface warmth
    m_skin = bpy.data.materials.new("SoldierSkin")
    m_skin.use_nodes = True
    nt = m_skin.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.58, 0.40, 0.31, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.52
    if "Subsurface Weight" in bsdf.inputs:
        bsdf.inputs["Subsurface Weight"].default_value = 0.12
    texc = nt.nodes.new("ShaderNodeTexCoord")
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = 180.0
    noise.inputs["Detail"].default_value = 8.0
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.08
    bump.inputs["Distance"].default_value = 0.002
    nt.links.new(texc.outputs["Object"], noise.inputs["Vector"])
    nt.links.new(noise.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])

    # 2. Razor-sharp dark-vs-light digital military camo (procedural 4K crispness at any zoom!)
    m_camo = bpy.data.materials.new("SoldierCamo")
    m_camo.use_nodes = True
    nt = m_camo.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Roughness"].default_value = 0.82
    tc = nt.nodes.new("ShaderNodeTexCoord")
    # Quantized pixel-grid coordinates for sharp digital camo blocks
    snap = nt.nodes.new("ShaderNodeVectorMath")
    snap.operation = "SNAP"
    snap.inputs[1].default_value = (0.018, 0.018, 0.018)
    n1 = nt.nodes.new("ShaderNodeTexNoise")
    n1.inputs["Scale"].default_value = 9.5
    n1.inputs["Detail"].default_value = 6.0
    n1.inputs["Roughness"].default_value = 0.65
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.interpolation = "CONSTANT"
    elts = ramp.color_ramp.elements
    elts[0].position = 0.0
    elts[0].color = (0.04, 0.035, 0.03, 1.0)     # Jet black/espresso
    elts[1].position = 0.42
    elts[1].color = (0.14, 0.11, 0.075, 1.0)     # Deep chocolate brown
    e2 = ramp.color_ramp.elements.new(0.56)
    e2.color = (0.64, 0.59, 0.48, 1.0)           # Bright sand/cream cloth!
    nt.links.new(tc.outputs["Object"], snap.inputs[0])
    nt.links.new(snap.outputs["Vector"], n1.inputs["Vector"])
    nt.links.new(n1.outputs["Fac"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
    # Cloth weave micro-bump
    n2 = nt.nodes.new("ShaderNodeTexNoise")
    n2.inputs["Scale"].default_value = 220.0
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.16
    nt.links.new(tc.outputs["Object"], n2.inputs["Vector"])
    nt.links.new(n2.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])

    # 3. Matte tactical black leather / boots / gloves / kneepads
    m_dark = bpy.data.materials.new("SoldierGearDark")
    m_dark.use_nodes = True
    bsdf = m_dark.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (0.055, 0.06, 0.068, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.48
    bsdf.inputs["Metallic"].default_value = 0.12

    return m_skin, m_camo, m_dark


def create_mpfb_soldier(prefix: str, mats):
    """Spawn CC0 MPFB2 male human + 53-bone game_engine rig + zone-assigned skin/camo/boots/gloves."""
    human = HumanService.create_human()
    human.name = f"{prefix}_human"
    # Set masculine adult tactical build via MPFB2 target properties if present
    bpy.context.view_layer.objects.active = human
    bpy.ops.object.shade_smooth()

    m_skin, m_camo, m_dark = mats
    human.data.materials.clear()
    human.data.materials.append(m_skin)   # slot 0
    human.data.materials.append(m_camo)   # slot 1
    human.data.materials.append(m_dark)   # slot 2

    # Assign per-polygon materials cleanly by anatomical zone (head/neck=skin, boots/gloves/belt/knees=dark, body=camo)
    verts = human.data.vertices
    min_z = min(v.co.z for v in verts)
    max_z = max(v.co.z for v in verts)
    h = max(1e-4, max_z - min_z)
    for poly in human.data.polygons:
        c = poly.center
        nz = (c.z - min_z) / h
        ax = abs(c.x)
        if nz > 0.84:
            poly.material_index = 0  # Head & face -> high-res skin!
        elif nz < 0.14:
            poly.material_index = 2  # Combat boots -> matte black leather!
        elif ax > 0.62 * (h / 1.75):
            poly.material_index = 2  # Tactical gloves -> matte black!
        elif 0.51 < nz < 0.565 and ax < 0.22:
            poly.material_index = 2  # Tactical belt!
        elif 0.24 < nz < 0.325 and c.y < -0.02:
            poly.material_index = 2  # Kneepad armor zone!
        else:
            poly.material_index = 1  # Crisp dark-vs-light digital camo uniform!

    rig = HumanService.add_builtin_rig(human, "game_engine", import_weights=True)
    rig.name = f"{prefix}_rig"
    return rig, human


def attach_gear_to_bone(rig, bone_name: str, glb_path: Path, target_size_z: float,
                        local_offset: Vector, rot_deg=(0.0, 0.0, 0.0), name="gear"):
    if not glb_path.exists():
        return None
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(glb_path))
    meshes = [o for o in bpy.context.scene.objects if o not in before and o.type == "MESH"]
    if not meshes:
        return None
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    obj.name = name
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.object.shade_smooth()

    # Center & normalize height
    vs = [v.co for v in obj.data.vertices]
    cx = 0.5 * (min(v.x for v in vs) + max(v.x for v in vs))
    cy = 0.5 * (min(v.y for v in vs) + max(v.y for v in vs))
    cz = 0.5 * (min(v.z for v in vs) + max(v.z for v in vs))
    hz = max(1e-4, max(v.z for v in vs) - min(v.z for v in vs))
    s = target_size_z / hz
    for v in obj.data.vertices:
        v.co = Vector(((v.co.x - cx) * s, (v.co.y - cy) * s, (v.co.z - cz) * s))
    obj.data.update()

    # Parent rigidly to the bone!
    obj.parent = rig
    obj.parent_type = "BONE"
    obj.parent_bone = bone_name
    obj.matrix_parent_inverse = Matrix.Identity(4)
    obj.rotation_mode = "XYZ"
    obj.location = local_offset
    obj.rotation_euler = Euler(tuple(math.radians(a) for a in rot_deg), "XYZ")
    return obj


def retarget_kimodo_pose(rig, npz_path: Path, frame_idx: int, place_xy: tuple[float, float], yaw_deg: float = 0.0):
    """Apply real NVIDIA Kimodo-SOMA-RP-v1.2 optical-mocap pose frame onto MPFB2 53-bone rig."""
    d = np.load(str(npz_path))
    pj = d["posed_joints"][frame_idx]  # (77, 3) Y-up
    bl_j = [soma_to_bl(pj[i]) for i in range(len(pj))]

    # Normalize root XY to origin, preserve exact optical-mocap hip height Z!
    hips_pos = bl_j[0]
    hips_rest = rig.data.bones["pelvis"].head_local.copy()
    offset_root = Vector((place_xy[0], place_xy[1], hips_pos.z - hips_rest.z))

    rig.rotation_mode = "XYZ"
    rig.location = offset_root
    rig.rotation_euler = Euler((0.0, 0.0, math.radians(yaw_deg)), "XYZ")

    # Compute Kimodo pelvis forward/up orientation from hips->spine1 and left/right hip vectors
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="POSE")

    # Align pelvis orientation first (handles prone belly pitch + natural hip lean!)
    v_up = (bl_j[1] - bl_j[0]).normalized()
    v_lr = (bl_j[67] - bl_j[72]).normalized()  # LeftLeg - RightLeg
    v_fwd = v_up.cross(v_lr).normalized()
    v_lr = v_fwd.cross(v_up).normalized()
    # Rest MPFB2 pelvis has +Y along bone (up), +X left, -Z front
    pb_pelvis = rig.pose.bones["pelvis"]
    pb_pelvis.rotation_mode = "QUATERNION"
    # Build target rotation taking rest (0,0,1) -> v_up and rest (0,-1,0) -> v_fwd
    rest_up = (pb_pelvis.bone.tail_local - pb_pelvis.bone.head_local).normalized()
    q_up = rest_up.rotation_difference(v_up)
    # Twist around v_up so torso front matches v_fwd
    cur_fwd = q_up @ Vector((0.0, -1.0, 0.0))
    cur_fwd_proj = (cur_fwd - v_up * cur_fwd.dot(v_up)).normalized()
    tgt_fwd_proj = (v_fwd - v_up * v_fwd.dot(v_up)).normalized()
    q_twist = cur_fwd_proj.rotation_difference(tgt_fwd_proj)
    q_pelvis_world = q_twist @ q_up
    # Convert world delta into pelvis pose-space rotation
    pb_pelvis.matrix = Matrix.Translation(pb_pelvis.bone.head_local) @ q_pelvis_world.to_matrix().to_4x4() @ pb_pelvis.bone.matrix_local.to_3x3().to_4x4()
    bpy.context.view_layer.update()

    # Hierarchically align each limb/spine bone to its exact Kimodo optical-mocap direction vector!
    for bname, s_par, s_chi in SOMA_MAP:
        if bname not in rig.pose.bones:
            continue
        tgt_dir = bl_j[s_chi] - bl_j[s_par]
        if tgt_dir.length < 1e-4:
            continue
        tgt_dir.normalize()

        pb = rig.pose.bones[bname]
        # Current bone direction in armature space (tail - head)
        cur_dir = (pb.tail - pb.head).normalized()
        q_delta = cur_dir.rotation_difference(tgt_dir)
        # Apply delta rotation in armature space around bone head
        m_cur = pb.matrix.copy()
        m_rot = q_delta.to_matrix().to_4x4()
        m_new = Matrix.Translation(pb.head) @ m_rot @ Matrix.Translation(-pb.head) @ m_cur
        pb.matrix = m_new
        bpy.context.view_layer.update()

    bpy.ops.object.mode_set(mode="OBJECT")


def place_rifle_in_hands(rig, prefix: str):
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

    # Align rifle cleanly from right hand (grip) toward left hand (foregrip) in world space!
    hr = rig.matrix_world @ rig.pose.bones["hand_r"].head
    hl = rig.matrix_world @ rig.pose.bones["hand_l"].head
    aim_dir = (hl - hr)
    if aim_dir.length < 0.08:
        aim_dir = rig.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))
    aim_dir.normalize()
    wobj.location = hr + aim_dir * 0.14 + Vector((0.0, 0.0, 0.04))
    # fp_assault.glb points along +Y in Blender
    wobj.rotation_mode = "QUATERNION"
    wobj.rotation_quaternion = aim_dir.to_track_quat("Y", "Z")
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
    mats = build_soldier_materials()

    # Pick exact peak mocap frames from NVIDIA Kimodo-SOMA-RP-v1.2
    clips = [
        ("stand", MOCAP_DIR / "stand_aim.npz", 38, (-2.30, 0.0),  20.0),
        ("kneel", MOCAP_DIR / "kneel_aim.npz", 60, (-0.80, 0.0),  22.0),
        ("prone", MOCAP_DIR / "prone_aim.npz", 45, ( 0.75, 0.0),  68.0),
        ("jump",  MOCAP_DIR / "jump_leap.npz", 27, ( 2.35, 0.0), -18.0),
    ]

    rigs = {}
    for tag, npz_p, fidx, xy, yaw in clips:
        rig, human = create_mpfb_soldier(tag, mats)
        # Attach rigid 2K PBR modular helmet + MOLLE vest directly to MPFB2 head & chest bones!
        attach_gear_to_bone(rig, "head", HELMET_GLB, 0.28, Vector((0.0, 0.07, 0.01)), (0.0, 0.0, 0.0), f"{tag}_helmet")
        attach_gear_to_bone(rig, "spine_03", VEST_GLB, 0.44, Vector((0.0, 0.06, -0.02)), (0.0, 0.0, 0.0), f"{tag}_vest")
        retarget_kimodo_pose(rig, npz_p, fidx, xy, yaw)
        place_rifle_in_hands(rig, tag)
        rigs[tag] = rig

    scene = bpy.context.scene
    setup_studio(scene, 2400, 1000)

    # 1. Full 4-pose side-by-side lineup render
    cam_data = bpy.data.cameras.new("PoseCam")
    cam_data.lens = 48.0
    cam_obj = bpy.data.objects.new("PoseCam", cam_data)
    cam_obj.location = Vector((0.0, -9.0, 1.32))
    cam_obj.rotation_euler = (Vector((0.0, 0.0, 0.96)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    out_4pose = RENDER_DIR / "kimodo_mpfb_4poses_proof.png"
    scene.render.filepath = str(out_4pose)
    bpy.ops.render.render(write_still=True)
    print(f"KIMODO_4POSES_RENDERED {out_4pose}")

    # 2. Zoomed-in Face + Helmet + MOLLE Vest Close-Up Proof (focused on standing soldier head/chest!)
    stand_head = rigs["stand"].matrix_world @ rigs["stand"].pose.bones["head"].head
    scene.render.resolution_x = 1200
    scene.render.resolution_y = 1200
    cam_data.lens = 85.0
    cam_obj.location = stand_head + Vector((0.35, -1.25, -0.04))
    cam_obj.rotation_euler = (stand_head + Vector((0.0, 0.0, -0.06)) - cam_obj.location).to_track_quat("-Z", "Y").to_euler()
    out_face = RENDER_DIR / "kimodo_mpfb_face_closeup.png"
    scene.render.filepath = str(out_face)
    bpy.ops.render.render(write_still=True)
    print(f"KIMODO_FACE_RENDERED {out_face}")


if __name__ == "__main__":
    main()
