"""Build Turncoat's 'Central Transit' (tc_transit) 3-level Conquest map:
  - Architectural shell (transit_shell.glb) with shared CC0 1K PBR textures
  - True 3-level verticality:
      * Street Level (y = 8.4m): South Café Plaza (Flag A) & North Boulevard (OPFOR Base)
      * Mid Level    (y = 4.2m): Ticket Hall Mezzanine (Flag B), Locker Flank, Spy Corridor,
                                 balcony overlook & twin escalator banks descending to platforms
      * Lower Level  (y = 0.0m): Vaulted Train Platforms (Flag C), track beds (y = -1.0m),
                                 ceiling ribs, and 2 walkable articulated subway cars
  - Rich interior fluorescent, Spy-corridor accent, and warm street-lamp point lights
  - Modular placements referencing standalone assets/models/transit/*.glb

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/build_transit_map.py
"""
import json
import math
from pathlib import Path

import bmesh
import bpy

TEX_ROOT = Path(r"C:\GithubProjs\turncoat\assets\textures\pbr")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\maps\tc_transit")
OUT_DIR.mkdir(parents=True, exist_ok=True)


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def find_tex(slot, kind):
    suffix = "color" if kind == "Color" else "normal"
    p = TEX_ROOT / f"{slot}_{suffix}.jpg"
    return str(p) if p.exists() else None


def make_pbr_mat(name, slot=None, tint=(1.0, 1.0, 1.0, 1.0), roughness=0.78, metallic=0.0):
    m = bpy.data.materials.new(name=name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = tint
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    if slot:
        col_path = find_tex(slot, "Color")
        nrm_path = find_tex(slot, "NormalGL")
        if col_path:
            img = bpy.data.images.load(col_path, check_existing=True)
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = img
            if tint != (1.0, 1.0, 1.0, 1.0):
                mix = nt.nodes.new("ShaderNodeMix")
                mix.data_type = "RGBA"
                mix.blend_type = "MULTIPLY"
                mix.inputs["Factor"].default_value = 1.0
                mix.inputs[7].default_value = tint
                nt.links.new(tex.outputs["Color"], mix.inputs[6])
                nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
            else:
                nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        if nrm_path:
            nimg = bpy.data.images.load(nrm_path, check_existing=True)
            nimg.colorspace_settings.name = "Non-Color"
            ntex = nt.nodes.new("ShaderNodeTexImage")
            ntex.image = nimg
            nmap = nt.nodes.new("ShaderNodeNormalMap")
            nmap.inputs["Strength"].default_value = 0.75
            nt.links.new(ntex.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def add_box(col, name, ex, ey, ez, sx, sy, sz, mat, uv_scale=0.22):
    """Engine LH (ex right, ey up, ez forward) -> Blender (ex, ez, ey)."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(sx, sz, sy), verts=bm.verts)
    uv_layer = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        n = f.normal
        for loop in f.loops:
            v = loop.vert.co
            if abs(n.z) > 0.5:
                loop[uv_layer].uv = (v.x * uv_scale, v.y * uv_scale)
            elif abs(n.x) > 0.5:
                loop[uv_layer].uv = (v.y * uv_scale, v.z * uv_scale)
            else:
                loop[uv_layer].uv = (v.x * uv_scale, v.z * uv_scale)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = (ex, ez, ey)
    obj.data.materials.append(mat)
    col.objects.link(obj)
    return obj


def add_ramp(col, name, x0, x1, z0, z1, y0, y1, thickness, mat, uv_scale=0.25):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    pts = [
        (x0, z0, y0), (x1, z0, y0), (x1, z1, y1), (x0, z1, y1),
        (x0, z0, y0 - thickness), (x1, z0, y0 - thickness),
        (x1, z1, y1 - thickness), (x0, z1, y1 - thickness),
    ]
    verts = [bm.verts.new(p) for p in pts]
    for f in ((0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)):
        bm.faces.new([verts[i] for i in f])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    uv_layer = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            co = loop.vert.co
            loop[uv_layer].uv = (co.x * uv_scale, co.y * uv_scale)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.data.materials.append(mat)
    col.objects.link(obj)
    return obj


def main():
    clear_scene()
    col = bpy.context.scene.collection

    # Shared CC0 1K PBR materials
    m_asphalt  = make_pbr_mat("shell_asphalt",  "asphalt",  roughness=0.90)
    m_paving   = make_pbr_mat("shell_paving",   "paving",   roughness=0.86)
    m_concrete = make_pbr_mat("shell_concrete", "concrete", roughness=0.84)
    m_plaster  = make_pbr_mat("shell_plaster",  "plaster",  tint=(0.82, 0.84, 0.82, 1.0), roughness=0.45)
    m_floor    = make_pbr_mat("shell_floor",    "concrete", tint=(0.72, 0.74, 0.76, 1.0), roughness=0.52)
    m_accent   = make_pbr_mat("shell_blue",     "metal",    tint=(0.14, 0.34, 0.58, 1.0), roughness=0.48, metallic=0.35)
    m_spy      = make_pbr_mat("shell_spy_red",  "metal",    tint=(0.56, 0.16, 0.14, 1.0), roughness=0.48, metallic=0.30)
    m_amber    = make_pbr_mat("shell_amber",    "concrete", tint=(0.88, 0.62, 0.10, 1.0), roughness=0.58)
    m_steel    = make_pbr_mat("shell_steel",    "metal",    tint=(0.45, 0.48, 0.52, 1.0), roughness=0.35, metallic=0.80)

    # =========================================================================
    # TIER 1: STREET LEVEL (y = 8.4m) — South Café Plaza (Flag A)
    # =========================================================================
    add_box(col, "south_plaza_floor", 0, 8.15, -82, 92, 0.5, 80, m_paving, uv_scale=0.18)

    # 3 sunken metro entrances descending from Street (y=8.4m) -> Mid Ticket Hall (y=4.2m)
    add_ramp(col, "ramp_s_center", -7.5,  7.5, -44, -24, 8.4, 4.2, 0.5, m_floor)
    add_ramp(col, "ramp_s_west",  -27.0, -19.0, -44, -24, 8.4, 4.2, 0.5, m_concrete)
    add_ramp(col, "ramp_s_east",   19.0,  27.0, -44, -24, 8.4, 4.2, 0.5, m_concrete)
    # Divider bulkheads & metro entrance canopies
    add_box(col, "south_div_w", -13.25, 6.8, -34, 11.5, 6.2, 20, m_concrete)
    add_box(col, "south_div_e",  13.25, 6.8, -34, 11.5, 6.2, 20, m_concrete)
    add_box(col, "south_outer_w", -35.5, 7.6, -34, 17.0, 8.0, 20, m_concrete)
    add_box(col, "south_outer_e",  35.5, 7.6, -34, 17.0, 8.0, 20, m_concrete)
    add_box(col, "south_entry_roof", 0, 10.6, -34, 88, 0.9, 20, m_concrete)
    add_box(col, "south_entry_fascia", 0, 10.6, -44.2, 56, 1.1, 0.4, m_accent)

    # =========================================================================
    # TIER 2: MID TICKET HALL MEZZANINE (y = 4.2m, ceiling = 10.2m, z = -24..+14)
    # =========================================================================
    add_box(col, "mezz_floor",   0, 3.95, -5, 70, 0.5, 38, m_floor, uv_scale=0.28)
    add_box(col, "mezz_ceiling", 0, 10.45, -5, 70, 0.5, 38, m_concrete)
    add_box(col, "mezz_wall_w", -34.5, 7.2, -5, 1.0, 6.4, 38, m_plaster)
    add_box(col, "mezz_wall_e",  34.5, 7.2, -5, 1.0, 6.4, 38, m_plaster)
    # Structural ceiling beams across Ticket Hall
    for bz in (-18, -8, 2, 12):
        add_box(col, f"mezz_beam_{bz}", 0, 9.95, bz, 68, 0.55, 0.85, m_concrete)

    # West Locker Flank (x=-28) & East Spy Service Corridor (x=+28) partition walls (3 wide doors each)
    for side_x, tag, trim in ((-22.5, "west_locker", m_accent), (22.5, "east_spy", m_spy)):
        for seg_i, (za, zb) in enumerate(((-24, -15), (-11, -3), (3, 10))):
            add_box(col, f"{tag}_wall_{seg_i}", side_x, 7.2, 0.5 * (za + zb), 0.7, 6.0, zb - za, m_plaster)
        for d_i, dz in enumerate((-13, 0, 12)):
            add_box(col, f"{tag}_lintel_{d_i}", side_x, 8.8, dz, 0.78, 2.8, 4.0, trim)

    # Balcony overlook parapet walls along z = +14 (between escalators & stairs)
    for px0, px1, tag in ((-22.0, -14.5, "ov_w"), (-3.0, 3.0, "ov_c"), (14.5, 22.0, "ov_e")):
        add_box(col, f"balcony_{tag}", 0.5 * (px0 + px1), 4.75, 13.8, px1 - px0, 1.1, 0.45, m_plaster)
        add_box(col, f"balcony_rail_{tag}", 0.5 * (px0 + px1), 5.36, 13.8, px1 - px0, 0.10, 0.52, m_steel)

    # =========================================================================
    # ESCALATOR & STAIR CHOKE ZONE (z = +14..+28, y = 4.2m -> 0.0m)
    # Iconic 4-lane Metro choke: West Locker Stairs, Twin Central Escalators, East Spy Stairs
    # =========================================================================
    add_ramp(col, "esc_center_w", -13.5, -3.5, 14.0, 28.0, 4.2, 0.0, 0.5, m_steel)
    add_ramp(col, "esc_center_e",   3.5, 13.5, 14.0, 28.0, 4.2, 0.0, 0.5, m_steel)
    # Stainless-steel escalator side balustrades & dark rubber handrails (matching 4.2m -> 0.0m slope!)
    for bx in (-13.3, -8.5, -3.7, 3.7, 8.5, 13.3):
        add_ramp(col, f"esc_bal_{bx}", bx - 0.16, bx + 0.16, 14.0, 28.0, 5.15, 0.95, 0.95, m_steel)
        add_ramp(col, f"esc_rail_{bx}", bx - 0.19, bx + 0.19, 14.0, 28.0, 5.26, 1.06, 0.11, m_asphalt)
    add_ramp(col, "stair_locker_w", -31.5, -24.0, 14.0, 28.0, 4.2, 0.0, 0.5, m_concrete)
    add_ramp(col, "stair_spy_e",     24.0,  31.5, 14.0, 28.0, 4.2, 0.0, 0.5, m_concrete)
    # Escalator center spine & side divider walls
    add_box(col, "esc_spine_c", 0.0, 2.6, 21.0, 6.2, 5.2, 14.0, m_concrete)
    add_box(col, "esc_wall_w", -18.5, 3.2, 21.0, 8.8, 6.4, 14.0, m_plaster)
    add_box(col, "esc_wall_e",  18.5, 3.2, 21.0, 8.8, 6.4, 14.0, m_plaster)
    add_box(col, "esc_ceiling", 0.0, 10.45, 21.0, 70, 0.5, 14.0, m_concrete)
    add_box(col, "esc_outer_w", -34.5, 5.2, 21.0, 1.0, 10.4, 14.0, m_plaster)
    add_box(col, "esc_outer_e",  34.5, 5.2, 21.0, 1.0, 10.4, 14.0, m_plaster)

    # =========================================================================
    # TIER 3: LOWER VAULTED TRAIN PLATFORMS (y = 0.0m, tracks y = -1.0m, z = +28..+82)
    # =========================================================================
    add_box(col, "plat_west",   -24.5, -0.25, 55, 19, 0.5, 54, m_concrete)
    add_box(col, "plat_center",   0.0, -0.25, 55, 18, 0.5, 54, m_floor, uv_scale=0.26)
    add_box(col, "plat_east",    24.5, -0.25, 55, 19, 0.5, 54, m_concrete)
    add_box(col, "track_bed_w", -12.0, -1.25, 55, 6.5, 0.5, 54, m_asphalt)
    add_box(col, "track_bed_e",  12.0, -1.25, 55, 6.5, 0.5, 54, m_asphalt)
    # Yellow platform safety strips + steel diamond-plate edge trim
    for ex in (-15.1, -8.9, 8.9, 15.1):
        add_box(col, f"plat_edge_{ex}", ex, 0.02, 55, 0.35, 0.06, 54, m_amber)
    # Real 3D steel subway rails + concrete railroad ties along both track beds!
    for tx in (-12.0, 12.0):
        for rx_ofs, rtag in ((-0.72, "l"), (0.72, "r")):
            add_box(col, f"rail_{tx}_{rtag}", tx + rx_ofs, -0.88, 55.0, 0.10, 0.16, 50.0, m_steel)
        for tz in range(31, 80, 2):
            add_box(col, f"tie_{tx}_{tz}", tx, -0.97, float(tz), 2.35, 0.10, 0.24, m_concrete)
    # Smooth ramps into & out of track beds
    for tx in (-12.0, 12.0):
        add_ramp(col, f"track_ramp_s_{tx}", tx - 2.8, tx + 2.8, 28.0, 33.0, 0.0, -1.0, 0.4, m_concrete)
        add_ramp(col, f"track_ramp_n_{tx}", tx - 2.8, tx + 2.8, 77.0, 82.0, -1.0, 0.0, 0.4, m_concrete)
    # True curved semicircular vaulted subway tunnel ceiling + curved concrete arch ribs!
    add_box(col, "plat_wall_w", -34.5, 2.4, 55, 1.0, 4.8, 54, m_plaster)
    add_box(col, "plat_wall_e",  34.5, 2.4, 55, 1.0, 4.8, 54, m_plaster)
    add_box(col, "plat_stripe_w", -33.9, 2.2, 55, 0.12, 0.45, 54, m_accent)
    add_box(col, "plat_stripe_e",  33.9, 2.2, 55, 0.12, 0.45, 54, m_accent)
    vault_segs = 12
    for si in range(vault_segs):
        a0 = math.pi * (si / vault_segs)
        a1 = math.pi * ((si + 1) / vault_segs)
        am = 0.5 * (a0 + a1)
        x0, x1 = -34.5 * math.cos(a0), -34.5 * math.cos(a1)
        y0, y1 = 4.6 + 4.4 * math.sin(a0), 4.6 + 4.4 * math.sin(a1)
        seg_w = math.hypot(x1 - x0, y1 - y0) + 0.35
        cx, cy = 0.5 * (x0 + x1), 0.5 * (y0 + y1)
        tilt = math.atan2(y1 - y0, x1 - x0)
        vo = add_box(col, f"vault_seg_{si}", cx, cy, 55.0, seg_w, 0.45, 54.0, m_plaster, uv_scale=0.35)
        vo.rotation_euler = (0.0, -tilt, 0.0)
        # Curved structural concrete arch ribs every 8m along the train hall
        for rz in (34, 42, 50, 58, 66, 74):
            ro = add_box(col, f"vault_rib_{rz}_{si}", cx * 0.985, cy - 0.28, float(rz), seg_w, 0.48, 0.72, m_concrete)
            ro.rotation_euler = (0.0, -tilt, 0.0)
    # Hanging illuminated Metro station signboards over center platform
    for sz in (38.0, 62.0):
        add_box(col, f"sign_board_{sz}", 0.0, 5.2, sz, 6.4, 0.85, 0.22, m_accent)
        add_box(col, f"sign_trim_{sz}",  0.0, 4.82, sz, 6.42, 0.10, 0.24, m_amber)
        add_box(col, f"sign_rod_l_{sz}", -2.4, 6.9, sz, 0.08, 3.2, 0.08, m_steel)
        add_box(col, f"sign_rod_r_{sz}",  2.4, 6.9, sz, 0.08, 3.2, 0.08, m_steel)

    # =========================================================================
    # NORTH ASCENT TUNNELS (y=0.0m -> y=8.4m) & NORTH BOULEVARD (OPFOR Base)
    # =========================================================================
    add_ramp(col, "ramp_n_center", -8.0,  8.0, 82, 108, 0.0, 8.4, 0.5, m_floor)
    add_ramp(col, "ramp_n_west",  -27.0, -19.0, 82, 108, 0.0, 8.4, 0.5, m_concrete)
    add_ramp(col, "ramp_n_east",   19.0,  27.0, 82, 108, 0.0, 8.4, 0.5, m_concrete)
    add_box(col, "north_div_w", -13.5, 4.8, 95, 11.0, 9.6, 26, m_concrete)
    add_box(col, "north_div_e",  13.5, 4.8, 95, 11.0, 9.6, 26, m_concrete)
    add_box(col, "north_outer_w", -35.5, 5.5, 95, 17.0, 11.0, 26, m_concrete)
    add_box(col, "north_outer_e",  35.5, 5.5, 95, 17.0, 11.0, 26, m_concrete)
    add_box(col, "north_tunnel_roof", 0, 10.6, 95, 88, 0.9, 26, m_concrete)
    add_box(col, "north_entry_fascia", 0, 10.6, 108.2, 56, 1.1, 0.4, m_accent)
    add_box(col, "north_blvd_floor", 0, 8.15, 124, 92, 0.5, 36, m_asphalt)

    shell_path = OUT_DIR / "transit_shell.glb"
    bpy.ops.export_scene.gltf(
        filepath=str(shell_path),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=82,
    )

    meshes = [
        {"id": "sub_transit_shell",       "file": "transit_shell.glb"},
        {"id": "sub_concourse_pillar",    "file": "models/transit/concourse_pillar.glb"},
        {"id": "sub_ticket_booth",        "file": "models/transit/ticket_booth.glb"},
        {"id": "sub_turnstile_gate",      "file": "models/transit/turnstile_gate.glb"},
        {"id": "sub_station_bench",       "file": "models/transit/station_bench.glb"},
        {"id": "sub_locker_bank",         "file": "models/transit/locker_bank.glb"},
        {"id": "sub_concrete_barrier",    "file": "models/transit/concrete_barrier.glb"},
        {"id": "sub_sandbag_wall",        "file": "models/transit/sandbag_wall.glb"},
        {"id": "sub_supply_crate",        "file": "models/transit/supply_crate.glb"},
        {"id": "sub_plaza_planter",       "file": "models/transit/plaza_planter.glb"},
        {"id": "light_fixture",           "file": "models/transit/light_fixture.glb"},
        {"id": "sub_kiosk_booth",         "file": "models/transit/kiosk_booth.glb"},
        {"id": "subway_car",              "file": "models/transit/subway_car.glb"},
        {"id": "sub_escalator_rail",      "file": "models/transit/escalator_rail.glb"},
        {"id": "sub_oil_drum",            "file": "models/transit/oil_drum.glb"},
        {"id": "trash_bin",               "file": "models/transit/trash_bin.glb"},
        {"id": "sub_apartment_facade",    "file": "models/transit/apartment_facade.glb"},
        {"id": "street_lamp",             "file": "models/transit/street_lamp.glb"},
        {"id": "sub_hero_cafe_set",       "file": "models/transit/hero_cafe_set.glb"},
        {"id": "sub_hero_ticket_machine", "file": "models/transit/hero_ticket_machine.glb"},
        {"id": "sub_hero_rubble_cover",   "file": "models/transit/hero_rubble_cover.glb"},
    ]

    placements = [{"mesh": "sub_transit_shell", "pos": [0.0, 0.0, 0.0], "rot_deg": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]}]
    lights = []
    solid_ids = {m["id"] for m in meshes}

    def place(mid, x, y, z, yaw=0.0, scale=1.0, passable=False):
        resolved = mid if mid in solid_ids else f"sub_{mid}"
        p = {
            "mesh": resolved,
            "pos": [round(x, 2), round(y, 2), round(z, 2)],
            "rot_deg": [round(yaw, 1), 0.0, 0.0],
            "scale": [scale, scale, scale],
        }
        if passable:
            p["passable"] = True
        placements.append(p)

    def add_light(x, y, z, color, radius=18.0, intensity=2.2):
        lights.append({
            "pos": [round(x, 2), round(y, 2), round(z, 2)],
            "color": [round(c, 3) for c in color],
            "radius": round(radius, 1),
            "intensity": round(intensity, 2),
        })

    # --- TIER 1: South Café Plaza (Flag A, y = 8.4m) ---
    # European stone apartment blocks facing INWARD onto the plaza!
    for fz in (-104.0, -86.0, -68.0, -50.0):
        place("apartment_facade", -45.5, 8.4, fz, yaw=90.0)
        place("apartment_facade",  45.5, 8.4, fz, yaw=-90.0)
    for fx in (-32.0, -16.0, 0.0, 16.0, 32.0):
        place("apartment_facade", fx, 8.4, -121.5, yaw=0.0)
    for lx in (-28.0, 28.0):
        for lz in (-96.0, -76.0, -56.0):
            place("street_lamp", lx, 8.4, lz)
            add_light(lx, 13.8, lz, (1.0, 0.82, 0.56), radius=18.0, intensity=1.6)
    place("kiosk_booth", 0.0, 8.4, -61.0, yaw=180.0)
    for sx in (-17.0, 17.0):
        place("plaza_planter", sx, 8.4, -72.0)
        place("concrete_barrier", sx * 0.72, 8.4, -86.0)
        place("sandbag_wall", sx * 0.55, 8.4, -67.0, yaw=15.0 if sx < 0 else -15.0)
        place("trash_bin", sx + (4.2 if sx < 0 else -4.2), 8.4, -72.0)
    for bx in (-6.5, 6.5):
        place("concrete_barrier", bx, 8.4, -76.5)
    place("supply_crate", -26.0, 8.4, -82.0, yaw=20.0)
    place("supply_crate",  26.0, 8.4, -82.0, yaw=-15.0)
    place("oil_drum", -24.5, 8.4, -80.5)
    place("oil_drum",  24.5, 8.4, -80.5)
    # Parisian outdoor cafe bistro table sets along the apartment storefronts!
    for cz in (-92.0, -80.0, -68.0, -56.0):
        place("hero_cafe_set", -37.5, 8.4, cz, yaw=90.0)
        place("hero_cafe_set",  37.5, 8.4, cz, yaw=-90.0)
    # War-torn concrete rubble cover piles guarding the plaza approach
    place("hero_rubble_cover", -11.0, 8.4, -56.0, yaw=12.0)
    place("hero_rubble_cover",  11.0, 8.4, -56.0, yaw=-14.0)

    # --- TIER 2: Mid Ticket Hall Mezzanine (Flag B, y = 4.2m) ---
    place("ticket_booth", 0.0, 4.2, -4.0)
    for px in (-12.0, 0.0, 12.0):
        for pz in (-16.0, -4.0, 8.0):
            if px == 0.0 and pz == -4.0:
                continue
            place("concourse_pillar", px, 4.2, pz)
    # Turnstile row across south mezzanine
    for tx in (-18.0, -15.6, -9.6, -7.2, 7.2, 9.6, 15.6, 18.0):
        place("turnstile_gate", tx, 4.2, -11.0)
    # Automatic metro ticket vending machines lining the Ticket Hall walls
    for mx in (-19.5, -17.5, 17.5, 19.5):
        place("hero_ticket_machine", mx, 4.2, -18.5, yaw=0.0)
    # War-torn rubble cover at the top of the twin escalators
    place("hero_rubble_cover", -7.5, 4.2, 11.2, yaw=8.0)
    place("hero_rubble_cover",  7.5, 4.2, 11.2, yaw=-8.0)
    # Sandbags & cover overlooking the escalators
    for sx in (-10.0, 10.0):
        place("sandbag_wall", sx, 4.2, 11.5)
    for bx in (-16.0, 16.0):
        place("station_bench", bx, 4.2, 4.0, yaw=180.0)
        place("trash_bin", bx + 2.0, 4.2, 4.0)
    # West Locker Flank (x=-28, y=4.2)
    for dz in (-18.0, -6.0, 6.0):
        place("locker_bank", -33.6, 4.2, dz, yaw=90.0)
        place("supply_crate", -27.5, 4.2, dz + 2.0, yaw=10.0)
    # East Spy Service Corridor (x=+28, y=4.2) — red tactical accent lights!
    for dz in (-18.0, -6.0, 6.0):
        place("locker_bank", 33.6, 4.2, dz, yaw=-90.0)
        place("oil_drum", 28.5, 4.2, dz - 1.5)
        place("supply_crate", 27.2, 4.2, dz + 1.5, yaw=-20.0)
        add_light(28.0, 9.2, dz, (1.0, 0.42, 0.28), radius=14.0, intensity=2.0)
    # Mezzanine overhead fluorescent fixtures + iconic cool steel-blue point lights
    for lx in (-14.0, 0.0, 14.0):
        for lz in (-16.0, -4.0, 8.0):
            place("light_fixture", lx, 10.0, lz, passable=True)
            add_light(lx, 9.3, lz, (0.62, 0.85, 1.0), radius=20.0, intensity=2.7)
    # Escalator hall overhead lights (cool-blue + warm amber choke contrast)
    for lx in (-8.5, 8.5):
        place("light_fixture", lx, 10.0, 21.0, passable=True)
        add_light(lx, 8.8, 21.0, (0.68, 0.88, 1.0), radius=22.0, intensity=2.8)

    # --- TIER 3: Lower Vaulted Train Platforms (Flag C, y = 0.0m, tracks y = -1.0m) ---
    place("subway_car", -12.0, -1.0, 48.0)
    place("subway_car",  12.0, -1.0, 62.0)
    for pz in (36.0, 52.0, 68.0):
        place("concourse_pillar", -22.0, 0.0, pz)
        place("concourse_pillar",  22.0, 0.0, pz)
        place("sandbag_wall", 0.0, 0.0, pz)
        place("station_bench", -18.0, 0.0, pz + 4.0, yaw=90.0)
        place("station_bench",  18.0, 0.0, pz - 4.0, yaw=-90.0)
    for lx in (-22.0, 0.0, 22.0):
        for lz in (36.0, 52.0, 68.0):
            place("light_fixture", lx, 7.2, lz, passable=True)
            col_rgb = (0.58, 0.84, 1.0) if lx == 0.0 else (0.96, 0.72, 0.44)
            add_light(lx, 6.5, lz, col_rgb, radius=21.0, intensity=2.7)

    # --- TIER 1 (NORTH): North Boulevard (OPFOR Base, y = 8.4m) ---
    for fz in (116.0, 132.0):
        place("apartment_facade", -45.5, 8.4, fz, yaw=90.0)
        place("apartment_facade",  45.5, 8.4, fz, yaw=-90.0)
    for fx in (-32.0, -16.0, 0.0, 16.0, 32.0):
        place("apartment_facade", fx, 8.4, 141.5, yaw=180.0)
    for lx in (-28.0, 28.0):
        place("street_lamp", lx, 8.4, 122.0)
        add_light(lx, 13.8, 122.0, (1.0, 0.82, 0.56), radius=18.0, intensity=1.6)
    for bx in (-14.0, 0.0, 14.0):
        place("concrete_barrier", bx, 8.4, 118.0)
    place("kiosk_booth", -24.0, 8.4, 124.0, yaw=90.0)
    place("kiosk_booth",  24.0, 8.4, 124.0, yaw=-90.0)

    level_json = {
        "name": "Central Transit",
        "id": "tc_transit",
        "mode": "conquest",
        "description": "3-level urban subway transit hub: Street Café Plaza -> Mid Ticket Hall Mezzanine & Twin Escalators -> Lower Vaulted Train Platforms.",
        "world_size": 512.0,
        "base_height": 8.32,
        "ground_y": 8.32,
        "water_level": -50.0,
        "terrain_profile_z": [
            [-256.0,  8.32],
            [-44.0,   8.32],
            [-24.0,   4.12],
            [ 14.0,   4.12],
            [ 28.0,  -0.08],
            [ 82.0,  -0.08],
            [108.0,   8.32],
            [256.0,   8.32],
        ],
        "sun_dir": [0.38, 0.72, 0.56],
        "sun_color": [0.76, 0.88, 1.0],
        "ambient_color": [0.22, 0.34, 0.48],
        "sky_top": [0.10, 0.24, 0.48],
        "sky_horizon": [0.46, 0.62, 0.78],
        "fog_color": [0.40, 0.54, 0.68],
        "fog_start": 68.0,
        "fog_end": 265.0,
        "meshes": meshes,
        "placements": placements,
        "lights": lights,
        "conquest": {
            "tickets_t1": 350,
            "tickets_t2": 350,
            "combat_area": {"min": [-52.0, -2.0, -126.0], "max": [52.0, 28.0, 146.0]},
            "flags": [
                {
                    "name": "South Plaza",
                    "code": "A",
                    "pos": [0.0, 8.4, -76.0],
                    "radius": 13.0,
                    "owner": 1,
                    "spawns_t1": [[-14.0, 8.4, -92.0], [14.0, 8.4, -92.0], [0.0, 8.4, -104.0]],
                    "spawns_t2": [[-22.0, 8.4, -64.0], [22.0, 8.4, -64.0]],
                },
                {
                    "name": "Ticket Mezzanine",
                    "code": "B",
                    "pos": [0.0, 4.2, -4.0],
                    "radius": 14.0,
                    "owner": 0,
                    "spawns_t1": [[-16.0, 4.2, -16.0], [16.0, 4.2, -16.0], [-28.0, 4.2, -8.0]],
                    "spawns_t2": [[-16.0, 4.2, 8.0], [16.0, 4.2, 8.0], [28.0, 4.2, 4.0]],
                },
                {
                    "name": "Train Platforms",
                    "code": "C",
                    "pos": [0.0, 0.0, 52.0],
                    "radius": 14.0,
                    "owner": 2,
                    "spawns_t1": [[-22.0, 0.0, 36.0], [22.0, 0.0, 36.0]],
                    "spawns_t2": [[-18.0, 0.0, 68.0], [18.0, 0.0, 68.0], [0.0, 8.4, 126.0]],
                },
            ],
        },
    }

    (OUT_DIR / "level.json").write_text(json.dumps(level_json, indent=2), encoding="utf-8")
    print(f"Wrote {shell_path} ({shell_path.stat().st_size / 1024:.1f} KB) + level.json ({len(placements)} placements, {len(lights)} lights)")


if __name__ == "__main__":
    main()
