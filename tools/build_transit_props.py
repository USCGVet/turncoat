"""Build Turncoat's modular, PBR-textured 3D transit object library (15 standalone .glb files).

Run headless via Blender 5.2.2 LTS:
  blender --background --python tools/build_transit_props.py

All geometry is 100% original procedural Blender geometry; PBR textures are CC0 1K JPGs
from ambientCG (logged in docs/ASSET_MANIFEST.md).
"""
import math
from pathlib import Path

import bmesh
import bpy

TEX_ROOT = Path(r"C:\GithubProjs\turncoat\assets\textures\pbr")
OUT_DIR = Path(r"C:\GithubProjs\turncoat\assets\models\transit")
OUT_DIR.mkdir(parents=True, exist_ok=True)


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def find_tex(slot, kind):
    suffix = "color" if kind == "Color" else "normal"
    p = TEX_ROOT / f"{slot}_{suffix}.jpg"
    return str(p) if p.exists() else None


def make_pbr_mat(name, slot=None, tint=(1.0, 1.0, 1.0, 1.0), roughness=0.75, metallic=0.0):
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
            nmap.inputs["Strength"].default_value = 0.8
            nt.links.new(ntex.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def add_box(col, name, ex, ey, ez, sx, sy, sz, mat, bevel=0.0, uv_scale=0.35):
    """Engine coords (ex right, ey up, ez forward) -> Blender (ex, ez, ey)."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(sx, sz, sy), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=1, affect="EDGES")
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


def add_cyl(col, name, ex, ey, ez, radius, height, mat, segs=12):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=radius, radius2=radius, depth=height)
    uv_layer = bm.loops.layers.uv.new("UVMap")
    for f in bm.faces:
        for loop in f.loops:
            v = loop.vert.co
            loop[uv_layer].uv = (math.atan2(v.y, v.x) / math.pi, v.z * 0.5)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = (ex, ez, ey)
    obj.data.materials.append(mat)
    col.objects.link(obj)
    return obj


def export_glb(filename):
    path = OUT_DIR / filename
    bpy.ops.export_scene.gltf(
        filepath=str(path),
        export_format="GLB",
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="JPEG",
        export_jpeg_quality=82,
    )
    print(f"  {filename:<26} {path.stat().st_size / 1024:7.1f} KB")


def build_all():
    # 1. concourse_pillar.glb — beveled tiled pillar with metal kickplate, transit stripe, capital
    clear_scene()
    col = bpy.context.scene.collection
    m_tile = make_pbr_mat("tile", "plaster", tint=(0.84, 0.85, 0.83, 1.0), roughness=0.45)
    m_steel = make_pbr_mat("steel", "metal", tint=(0.65, 0.68, 0.72, 1.0), roughness=0.35, metallic=0.8)
    m_blue = make_pbr_mat("stripe_blue", "metal", tint=(0.14, 0.36, 0.62, 1.0), roughness=0.45, metallic=0.3)
    add_box(col, "base_kick",  0, 0.25, 0, 1.72, 0.50, 1.72, m_steel, bevel=0.04)
    add_box(col, "shaft",      0, 3.10, 0, 1.56, 5.40, 1.56, m_tile, bevel=0.06)
    add_box(col, "band_blue",  0, 2.75, 0, 1.66, 0.42, 1.66, m_blue, bevel=0.02)
    add_box(col, "capital",    0, 5.95, 0, 1.84, 0.50, 1.84, m_steel, bevel=0.04)
    export_glb("concourse_pillar.glb")

    # 2. ticket_booth.glb — station control booth with counter, glass upper, roof fascia
    clear_scene()
    col = bpy.context.scene.collection
    m_steel = make_pbr_mat("booth_steel", "metal", tint=(0.24, 0.27, 0.31, 1.0), roughness=0.40, metallic=0.75)
    m_blue = make_pbr_mat("booth_blue", "metal", tint=(0.12, 0.32, 0.54, 1.0), roughness=0.45, metallic=0.25)
    m_glass = make_pbr_mat("booth_glass", None, tint=(0.20, 0.34, 0.40, 1.0), roughness=0.12, metallic=0.15)
    m_desk = make_pbr_mat("booth_desk", "wood", roughness=0.55)
    add_box(col, "plinth",     0, 0.55, 0, 6.2, 1.10, 3.4, m_blue, bevel=0.04)
    add_box(col, "counter",    0, 1.16, 0, 6.5, 0.12, 3.7, m_desk, bevel=0.02)
    for cx in (-2.9, 2.9):
        for cz in (-1.5, 1.5):
            add_box(col, f"post_{cx}_{cz}", cx, 2.05, cz, 0.16, 1.70, 0.16, m_steel)
    add_box(col, "glass_n",    0, 2.00,  1.52, 5.6, 1.50, 0.06, m_glass)
    add_box(col, "glass_s",    0, 2.00, -1.52, 5.6, 1.50, 0.06, m_glass)
    add_box(col, "roof_box",   0, 3.05, 0, 6.6, 0.45, 3.8, m_steel, bevel=0.04)
    add_box(col, "fascia",     0, 3.05, 0, 6.7, 0.18, 3.9, m_blue)
    export_glb("ticket_booth.glb")

    # 3. turnstile_gate.glb — stainless transit gate with glass swing flaps & card pad
    clear_scene()
    col = bpy.context.scene.collection
    m_steel = make_pbr_mat("gate_steel", "metal", tint=(0.72, 0.75, 0.78, 1.0), roughness=0.30, metallic=0.85)
    m_dark = make_pbr_mat("gate_dark", "metal", tint=(0.14, 0.16, 0.18, 1.0), roughness=0.45, metallic=0.6)
    m_flap = make_pbr_mat("gate_flap", None, tint=(0.68, 0.18, 0.18, 1.0), roughness=0.15, metallic=0.1)
    add_box(col, "housing",    0, 0.52, 0, 0.34, 1.04, 1.65, m_steel, bevel=0.03)
    add_box(col, "top_reader", 0, 1.06, 0, 0.30, 0.06, 1.55, m_dark, bevel=0.01)
    add_box(col, "flap_l",  -0.36, 0.56, 0.05, 0.42, 0.72, 0.04, m_flap)
    add_box(col, "flap_r",   0.36, 0.56, 0.05, 0.42, 0.72, 0.04, m_flap)
    export_glb("turnstile_gate.glb")

    # 4. station_bench.glb — slatted wood & dark steel metro bench
    clear_scene()
    col = bpy.context.scene.collection
    m_wood = make_pbr_mat("bench_wood", "wood", roughness=0.60)
    m_steel = make_pbr_mat("bench_steel", "metal", tint=(0.18, 0.20, 0.22, 1.0), roughness=0.42, metallic=0.8)
    for lx in (-0.95, 0.0, 0.95):
        add_box(col, f"leg_{lx}", lx, 0.22, 0, 0.08, 0.44, 0.52, m_steel)
        add_box(col, f"arm_{lx}", lx, 0.56, 0, 0.06, 0.24, 0.52, m_steel)
    for sz in (-0.18, 0.0, 0.18):
        add_box(col, f"seat_{sz}", 0, 0.46, sz, 2.35, 0.06, 0.14, m_wood, bevel=0.01)
    for sy in (0.64, 0.80):
        add_box(col, f"back_{sy}", 0, sy, -0.25, 2.35, 0.12, 0.05, m_wood, bevel=0.01)
    export_glb("station_bench.glb")

    # 5. locker_bank.glb — 4-bay steel military/crew locker unit
    clear_scene()
    col = bpy.context.scene.collection
    m_lock = make_pbr_mat("locker_steel", "metal", tint=(0.30, 0.36, 0.34, 1.0), roughness=0.48, metallic=0.70)
    m_trim = make_pbr_mat("locker_trim", "metal", tint=(0.16, 0.18, 0.20, 1.0), roughness=0.40, metallic=0.80)
    add_box(col, "body", 0, 1.00, 0, 2.0, 2.0, 0.56, m_lock, bevel=0.02)
    for i, bx in enumerate((-0.74, -0.25, 0.25, 0.74)):
        add_box(col, f"door_{i}", bx, 1.00, 0.29, 0.45, 1.88, 0.03, m_lock, bevel=0.01)
        add_box(col, f"vent_{i}", bx, 1.72, 0.31, 0.30, 0.14, 0.02, m_trim)
        add_box(col, f"handle_{i}", bx + 0.16, 1.02, 0.32, 0.04, 0.14, 0.04, m_trim)
    export_glb("locker_bank.glb")

    # 6. concrete_barrier.glb — chamfered Jersey barrier with hazard band
    clear_scene()
    col = bpy.context.scene.collection
    m_conc = make_pbr_mat("jersey_conc", "concrete", roughness=0.88)
    m_amb = make_pbr_mat("jersey_amber", "concrete", tint=(0.85, 0.58, 0.10, 1.0), roughness=0.70)
    add_box(col, "base",  0, 0.16, 0, 3.2, 0.32, 0.74, m_conc, bevel=0.04)
    add_box(col, "mid",   0, 0.55, 0, 3.16, 0.52, 0.44, m_conc, bevel=0.04)
    add_box(col, "top",   0, 0.94, 0, 3.12, 0.28, 0.26, m_conc, bevel=0.04)
    add_box(col, "band",  0, 0.88, 0, 3.14, 0.10, 0.28, m_amb)
    export_glb("concrete_barrier.glb")

    # 7. sandbag_wall.glb — stacked fortification sandbag wall (3 courses)
    clear_scene()
    col = bpy.context.scene.collection
    m_bag = make_pbr_mat("sandbag_cloth", "fabric", tint=(0.68, 0.60, 0.46, 1.0), roughness=0.92)
    for row in range(4):
        y = 0.14 + row * 0.24
        count = 5 if row % 2 == 0 else 4
        start_x = -0.36 * (count - 1)
        for i in range(count):
            for dz in (-0.18, 0.18):
                add_box(col, f"bag_{row}_{i}_{dz}", start_x + i * 0.72, y, dz, 0.68, 0.22, 0.34, m_bag, bevel=0.06, uv_scale=0.8)
    export_glb("sandbag_wall.glb")

    # 8. supply_crate.glb — ribbed tactical shipping crate with metal brackets
    clear_scene()
    col = bpy.context.scene.collection
    m_wood = make_pbr_mat("crate_wood", "wood", tint=(0.56, 0.52, 0.40, 1.0), roughness=0.78)
    m_steel = make_pbr_mat("crate_steel", "metal", tint=(0.20, 0.22, 0.20, 1.0), roughness=0.45, metallic=0.8)
    add_box(col, "core", 0, 0.55, 0, 1.6, 1.1, 1.0, m_wood, bevel=0.02)
    for sx in (-0.78, 0.78):
        add_box(col, f"rib_x_{sx}", sx, 0.55, 0, 0.08, 1.14, 1.04, m_steel)
    for sy in (0.04, 1.06):
        add_box(col, f"rib_y_{sy}", 0, sy, 0, 1.64, 0.08, 1.04, m_steel)
    export_glb("supply_crate.glb")

    # 9. plaza_planter.glb — stone-rimmed urban planter with dark soil & low shrubs
    clear_scene()
    col = bpy.context.scene.collection
    m_stone = make_pbr_mat("planter_stone", "paving", roughness=0.85)
    m_soil = make_pbr_mat("planter_soil", "asphalt", tint=(0.32, 0.24, 0.18, 1.0), roughness=0.95)
    m_leaf = make_pbr_mat("planter_leaf", "fabric", tint=(0.18, 0.34, 0.16, 1.0), roughness=0.88)
    add_box(col, "rim",  0, 0.50, 0, 6.4, 1.0, 3.2, m_stone, bevel=0.06)
    add_box(col, "soil", 0, 0.96, 0, 5.8, 0.16, 2.6, m_soil)
    for bx in (-1.8, 0.0, 1.8):
        add_box(col, f"shrub_{bx}", bx, 1.38, 0, 1.3, 0.75, 1.3, m_leaf, bevel=0.22)
    export_glb("plaza_planter.glb")

    # 10. light_fixture.glb — suspended twin-tube industrial subway ceiling light
    clear_scene()
    col = bpy.context.scene.collection
    m_steel = make_pbr_mat("lamp_body", "metal", tint=(0.24, 0.26, 0.28, 1.0), roughness=0.45, metallic=0.8)
    m_glow = make_pbr_mat("lamp_tube", None, tint=(0.98, 0.98, 0.92, 1.0), roughness=0.15)
    add_box(col, "hood",   0, 0.14, 0, 0.42, 0.10, 3.6, m_steel, bevel=0.02)
    add_box(col, "tube_l", -0.10, 0.06, 0, 0.07, 0.06, 3.4, m_glow)
    add_box(col, "tube_r",  0.10, 0.06, 0, 0.07, 0.06, 3.4, m_glow)
    export_glb("light_fixture.glb")

    # 11. kiosk_booth.glb — surface plaza newsstand/cafe kiosk with awning
    clear_scene()
    col = bpy.context.scene.collection
    m_wall = make_pbr_mat("kiosk_wall", "plaster", tint=(0.76, 0.74, 0.68, 1.0), roughness=0.80)
    m_blue = make_pbr_mat("kiosk_awning", "fabric", tint=(0.14, 0.30, 0.50, 1.0), roughness=0.75)
    m_steel = make_pbr_mat("kiosk_frame", "metal", tint=(0.18, 0.20, 0.22, 1.0), roughness=0.40, metallic=0.8)
    add_box(col, "base",    0, 1.50, 0, 6.2, 3.0, 3.2, m_wall, bevel=0.04)
    add_box(col, "roof",    0, 3.12, 0, 6.8, 0.26, 3.8, m_steel, bevel=0.03)
    add_box(col, "awning",  0, 2.55, 1.95, 6.2, 0.22, 1.1, m_blue, bevel=0.02)
    add_box(col, "counter", 0, 1.05, 1.72, 5.4, 0.14, 0.45, m_steel)
    export_glb("kiosk_booth.glb")

    # 12. subway_car.glb — detailed 22m transit car with bogies, doors, seats, grab poles
    clear_scene()
    col = bpy.context.scene.collection
    m_body = make_pbr_mat("car_body", "metal", tint=(0.72, 0.75, 0.78, 1.0), roughness=0.35, metallic=0.72)
    m_stripe = make_pbr_mat("car_stripe", "metal", tint=(0.14, 0.34, 0.56, 1.0), roughness=0.40, metallic=0.45)
    m_floor = make_pbr_mat("car_floor", "asphalt", roughness=0.85)
    m_glass = make_pbr_mat("car_glass", None, tint=(0.16, 0.26, 0.32, 1.0), roughness=0.10, metallic=0.20)
    m_seat = make_pbr_mat("car_seat", "fabric", tint=(0.18, 0.26, 0.42, 1.0), roughness=0.85)
    m_bogie = make_pbr_mat("car_bogie", "metal", tint=(0.14, 0.15, 0.16, 1.0), roughness=0.60, metallic=0.85)
    # Undercarriage bogies
    for bz in (-7.2, 7.2):
        add_box(col, f"bogie_{bz}", 0, 0.28, bz, 2.4, 0.45, 3.2, m_bogie)
    # Floor & beveled roof
    add_box(col, "floor", 0, 0.58, 0, 3.0, 0.22, 22.0, m_floor)
    add_box(col, "roof",  0, 3.32, 0, 3.04, 0.28, 22.0, m_body, bevel=0.08)
    add_box(col, "hvac_a", 0, 3.55, -5.0, 1.8, 0.28, 3.4, m_bogie, bevel=0.04)
    add_box(col, "hvac_b", 0, 3.55,  5.0, 1.8, 0.28, 3.4, m_bogie, bevel=0.04)
    # End cabs (open center gangway)
    for sign, tag in ((-1, "s"), (1, "n")):
        ez = sign * 10.88
        add_box(col, f"end_{tag}_l", -1.02, 1.95, ez, 0.94, 2.55, 0.24, m_body, bevel=0.03)
        add_box(col, f"end_{tag}_r",  1.02, 1.95, ez, 0.94, 2.55, 0.24, m_body, bevel=0.03)
        add_box(col, f"end_{tag}_t",  0.00, 2.95, ez, 1.20, 0.55, 0.24, m_stripe)
    # Side panels with 3 open wide doorways per side + interior benches + grab poles
    for idx, dz in enumerate((-9.0, -3.0, 3.0, 9.0)):
        for sx_sign, stag in ((-1, "w"), (1, "e")):
            wx = sx_sign * 1.42
            add_box(col, f"side_{stag}_{idx}_lo", wx, 1.15, dz, 0.16, 1.05, 3.4, m_body, bevel=0.02)
            add_box(col, f"side_{stag}_{idx}_st", wx, 1.48, dz, 0.19, 0.22, 3.42, m_stripe)
            add_box(col, f"side_{stag}_{idx}_hi", wx, 2.94, dz, 0.16, 0.55, 3.4, m_body)
            add_box(col, f"win_{stag}_{idx}",     wx, 2.18, dz, 0.05, 0.95, 3.0, m_glass)
            # Interior bench along each solid wall segment
            add_box(col, f"iseat_{stag}_{idx}", sx_sign * 1.12, 0.96, dz, 0.44, 0.14, 2.8, m_seat, bevel=0.02)
        add_cyl(col, f"pole_{idx}", 0.0, 1.95, dz, 0.035, 2.55, m_body, segs=8)
    export_glb("subway_car.glb")

    # 13. escalator_rail.glb — stainless escalator side balustrade + dark handrail (22m slope!)
    clear_scene()
    col = bpy.context.scene.collection
    m_steel = make_pbr_mat("esc_steel", "metal", tint=(0.68, 0.72, 0.76, 1.0), roughness=0.30, metallic=0.85)
    m_rubber = make_pbr_mat("esc_rubber", "asphalt", tint=(0.10, 0.10, 0.11, 1.0), roughness=0.55)
    # Flat modular balustrade divider (placed horizontally or sloped)
    add_box(col, "rail_body", 0, 0.50, 0, 0.36, 1.00, 4.0, m_steel, bevel=0.03)
    add_box(col, "handrail",  0, 1.04, 0, 0.42, 0.09, 4.04, m_rubber, bevel=0.02)
    export_glb("escalator_rail.glb")

    # 14. oil_drum.glb — ribbed steel industrial drum (cover/prop)
    clear_scene()
    col = bpy.context.scene.collection
    m_drum = make_pbr_mat("drum_steel", "metal", tint=(0.52, 0.20, 0.16, 1.0), roughness=0.48, metallic=0.72)
    add_cyl(col, "drum_body", 0, 0.45, 0, 0.30, 0.90, m_drum, segs=14)
    add_cyl(col, "drum_rib1", 0, 0.28, 0, 0.315, 0.04, m_drum, segs=14)
    add_cyl(col, "drum_rib2", 0, 0.62, 0, 0.315, 0.04, m_drum, segs=14)
    export_glb("oil_drum.glb")

    # 15. trash_bin.glb — stainless urban transit waste bin
    clear_scene()
    col = bpy.context.scene.collection
    m_bin = make_pbr_mat("bin_steel", "metal", tint=(0.32, 0.35, 0.38, 1.0), roughness=0.38, metallic=0.80)
    add_cyl(col, "bin_body", 0, 0.48, 0, 0.26, 0.96, m_bin, segs=12)
    add_cyl(col, "bin_lid",  0, 0.98, 0, 0.29, 0.08, m_bin, segs=12)
    export_glb("trash_bin.glb")

    # 16. apartment_facade.glb — 4-story European stone apartment block (16m wide x 15m tall x 6m deep)
    clear_scene()
    col = bpy.context.scene.collection
    m_stone = make_pbr_mat("apt_stone", "plaster", tint=(0.82, 0.78, 0.70, 1.0), roughness=0.84)
    m_base  = make_pbr_mat("apt_base",  "concrete", tint=(0.56, 0.54, 0.50, 1.0), roughness=0.88)
    m_roof  = make_pbr_mat("apt_roof",  "metal", tint=(0.22, 0.26, 0.32, 1.0), roughness=0.48, metallic=0.55)
    m_win   = make_pbr_mat("apt_glass", None, tint=(0.14, 0.20, 0.26, 1.0), roughness=0.14, metallic=0.20)
    m_awn   = make_pbr_mat("apt_awning","fabric", tint=(0.48, 0.16, 0.16, 1.0), roughness=0.80)
    m_iron  = make_pbr_mat("apt_iron",  "metal", tint=(0.14, 0.15, 0.17, 1.0), roughness=0.45, metallic=0.80)
    # Ground floor shopfront + 3 upper stories + mansard roof
    add_box(col, "ground",  0, 2.0,  0, 16.0, 4.0, 6.0, m_base, bevel=0.04)
    add_box(col, "upper",   0, 8.5,  0, 15.8, 9.0, 5.8, m_stone, bevel=0.04)
    add_box(col, "cornice", 0, 13.1, 0, 16.4, 0.45, 6.4, m_base, bevel=0.04)
    add_box(col, "mansard", 0, 14.5, 0, 15.4, 2.4, 5.2, m_roof, bevel=0.18)
    # Shopfront windows & awnings on front (+Z)
    for sx in (-4.8, 0.0, 4.8):
        add_box(col, f"shop_win_{sx}", sx, 1.8, 3.02, 3.6, 2.4, 0.10, m_win)
        add_box(col, f"shop_awn_{sx}", sx, 3.25, 3.45, 4.0, 0.28, 0.95, m_awn, bevel=0.03)
    # Upper story windows + wrought-iron balcony ledges
    for floor_y in (5.6, 8.6, 11.4):
        add_box(col, f"ledge_{floor_y}", 0, floor_y - 1.05, 3.12, 16.0, 0.22, 0.55, m_base, bevel=0.02)
        for wx in (-5.6, -2.8, 0.0, 2.8, 5.6):
            add_box(col, f"win_{floor_y}_{wx}", wx, floor_y, 2.94, 1.4, 1.9, 0.12, m_win)
            add_box(col, f"rail_{floor_y}_{wx}", wx, floor_y - 0.55, 3.35, 1.65, 0.78, 0.06, m_iron)
    export_glb("apartment_facade.glb")

    # 17. street_lamp.glb — tall European twin-arm urban street lamp (6.5m)
    clear_scene()
    col = bpy.context.scene.collection
    m_iron = make_pbr_mat("lamp_iron", "metal", tint=(0.16, 0.18, 0.20, 1.0), roughness=0.45, metallic=0.80)
    m_bulb = make_pbr_mat("lamp_bulb", None, tint=(0.98, 0.94, 0.80, 1.0), roughness=0.15)
    add_cyl(col, "base", 0, 0.55, 0, 0.22, 1.1, m_iron, segs=10)
    add_cyl(col, "pole", 0, 3.55, 0, 0.09, 5.2, m_iron, segs=10)
    add_box(col, "arm",  0, 6.15, 0, 1.8, 0.10, 0.10, m_iron)
    for sx in (-0.85, 0.85):
        add_box(col, f"head_{sx}", sx, 6.00, 0, 0.36, 0.18, 0.28, m_iron, bevel=0.02)
        add_box(col, f"bulb_{sx}", sx, 5.88, 0, 0.28, 0.08, 0.22, m_bulb)
    export_glb("street_lamp.glb")

    print(f"Done! Built 17 modular PBR GLB objects in {OUT_DIR}")


if __name__ == "__main__":
    build_all()
