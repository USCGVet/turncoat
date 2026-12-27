#pragma once

#include "../core/types.h"

#include <cmath>
#include <vector>

namespace turncoat::render {

namespace detail {

inline void AppendBox(
    std::vector<MeshVertex>& verts,
    std::vector<uint32_t>& indices,
    const Vec3& center,
    const Vec3& half_ext,
    float part_id,
    float u_min = 0.0f, float u_max = 1.0f,
    float v_min = 0.0f, float v_max = 1.0f)
{
    const float hx = half_ext.x, hy = half_ext.y, hz = half_ext.z;
    const Vec3 c = center;

    struct FaceDef {
        Vec3 n;
        Vec3 p[4];
        Vec4 tan;
    };

    const FaceDef faces[6] = {
        // +Z front
        {{0, 0, 1}, {{c.x - hx, c.y - hy, c.z + hz}, {c.x + hx, c.y - hy, c.z + hz}, {c.x + hx, c.y + hy, c.z + hz}, {c.x - hx, c.y + hy, c.z + hz}}, {1, 0, 0, part_id}},
        // -Z back
        {{0, 0, -1}, {{c.x + hx, c.y - hy, c.z - hz}, {c.x - hx, c.y - hy, c.z - hz}, {c.x - hx, c.y + hy, c.z - hz}, {c.x + hx, c.y + hy, c.z - hz}}, {-1, 0, 0, part_id}},
        // +X right
        {{1, 0, 0}, {{c.x + hx, c.y - hy, c.z + hz}, {c.x + hx, c.y - hy, c.z - hz}, {c.x + hx, c.y + hy, c.z - hz}, {c.x + hx, c.y + hy, c.z + hz}}, {0, 0, -1, part_id}},
        // -X left
        {{-1, 0, 0}, {{c.x - hx, c.y - hy, c.z - hz}, {c.x - hx, c.y - hy, c.z + hz}, {c.x - hx, c.y + hy, c.z + hz}, {c.x - hx, c.y + hy, c.z - hz}}, {0, 0, 1, part_id}},
        // +Y top
        {{0, 1, 0}, {{c.x - hx, c.y + hy, c.z + hz}, {c.x + hx, c.y + hy, c.z + hz}, {c.x + hx, c.y + hy, c.z - hz}, {c.x - hx, c.y + hy, c.z - hz}}, {1, 0, 0, part_id}},
        // -Y bottom
        {{0, -1, 0}, {{c.x - hx, c.y - hy, c.z - hz}, {c.x + hx, c.y - hy, c.z - hz}, {c.x + hx, c.y - hy, c.z + hz}, {c.x - hx, c.y - hy, c.z + hz}}, {1, 0, 0, part_id}}
    };

    const Vec2 uvs[4] = {{u_min, v_min}, {u_max, v_min}, {u_max, v_max}, {u_min, v_max}};

    for (const auto& f : faces) {
        const uint32_t base = static_cast<uint32_t>(verts.size());
        for (int k = 0; k < 4; ++k) {
            MeshVertex mv;
            mv.pos = f.p[k];
            mv.normal = f.n;
            mv.uv = uvs[k];
            mv.tangent = f.tan;
            verts.push_back(mv);
        }
        // D3D LH clockwise winding when viewed from outside (+normal)
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 1);
        indices.push_back(base + 0);
        indices.push_back(base + 3);
        indices.push_back(base + 2);
    }
}

inline void AppendOctaPrism(
    std::vector<MeshVertex>& verts,
    std::vector<uint32_t>& indices,
    const Vec3& bottom_center,
    float height,
    float r_bottom,
    float r_top,
    int segments,
    float part_id,
    float v_min = 0.0f,
    float v_max = 1.0f)
{
    const uint32_t ring0 = static_cast<uint32_t>(verts.size());
    for (int i = 0; i <= segments; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segments);
        float a = t * kTwoPi;
        float ca = std::cos(a), sa = std::sin(a);
        Vec3 n = normalize({ca, 0.0f, sa});

        MeshVertex vb;
        vb.pos = {bottom_center.x + ca * r_bottom, bottom_center.y, bottom_center.z + sa * r_bottom};
        vb.normal = n;
        vb.uv = {t, v_min};
        vb.tangent = {-sa, 0.0f, ca, part_id};
        verts.push_back(vb);

        MeshVertex vt;
        vt.pos = {bottom_center.x + ca * r_top, bottom_center.y + height, bottom_center.z + sa * r_top};
        vt.normal = n;
        vt.uv = {t, v_max};
        vt.tangent = {-sa, 0.0f, ca, part_id};
        verts.push_back(vt);
    }

    for (int i = 0; i < segments; ++i) {
        uint32_t b0 = ring0 + static_cast<uint32_t>(i * 2);
        uint32_t t0 = b0 + 1;
        uint32_t b1 = b0 + 2;
        uint32_t t1 = b0 + 3;
        indices.push_back(b0);
        indices.push_back(t0);
        indices.push_back(b1);
        indices.push_back(b1);
        indices.push_back(t0);
        indices.push_back(t1);
    }

    // Top cap
    const uint32_t top_center = static_cast<uint32_t>(verts.size());
    verts.push_back({{bottom_center.x, bottom_center.y + height, bottom_center.z}, {0, 1, 0}, {0.5f, v_max}, {1, 0, 0, part_id}});
    for (int i = 0; i < segments; ++i) {
        uint32_t t0 = ring0 + static_cast<uint32_t>(i * 2 + 1);
        uint32_t t1 = ring0 + static_cast<uint32_t>((i + 1) * 2 + 1);
        indices.push_back(top_center);
        indices.push_back(t1);
        indices.push_back(t0);
    }
}

} // namespace detail

// Generates a crisp, unmistakable 1.82m tall articulated 3D tactical soldier
// with helmet, visor, chest plate, backpack, team shoulder/helmet accents,
// articulated legs/boots, arms, assault rifle, and dynamic muzzle-flash star.
// Part IDs encoded in tangent.w:
//   0 = torso/plate carrier/backpack
//   1 = head/helmet
//   2 = left leg + boot
//   3 = right leg + boot
//   4 = left arm (supporting rifle)
//   5 = right arm + assault rifle (u > 0.5 = dark gun metal)
//   6 = muzzle flash star at barrel tip
//   7 = team color accent band (helmet band + shoulder patches)
inline LoadedMesh BuildArticulatedSoldierMesh() {
    LoadedMesh mesh;
    mesh.name = "procedural_tactical_soldier";
    mesh.is_procedural_fallback = true;
    auto& v = mesh.vertices;
    auto& idx = mesh.indices;

    // 1. Torso + Armored Plate Carrier + Tactical Backpack (part 0)
    detail::AppendBox(v, idx, {0.0f, 1.02f, 0.0f}, {0.17f, 0.14f, 0.11f}, 0.0f, 0.0f, 0.5f, 0.0f, 0.30f); // waist/pelvis
    detail::AppendBox(v, idx, {0.0f, 1.30f, 0.01f}, {0.20f, 0.21f, 0.14f}, 0.0f, 0.0f, 0.5f, 0.40f, 0.90f); // armored chest rig
    detail::AppendBox(v, idx, {0.0f, 1.32f, -0.17f}, {0.15f, 0.19f, 0.08f}, 0.0f, 0.0f, 0.5f, 0.45f, 0.85f); // backpack

    // 2. Team Accent Shoulder Pads & Helmet Band (part 7 - crisp team readability from ground & air!)
    detail::AppendBox(v, idx, {-0.23f, 1.44f, 0.0f}, {0.06f, 0.075f, 0.10f}, 7.0f); // left shoulder insignia
    detail::AppendBox(v, idx, { 0.23f, 1.44f, 0.0f}, {0.06f, 0.075f, 0.10f}, 7.0f); // right shoulder insignia
    detail::AppendOctaPrism(v, idx, {0.0f, 1.71f, 0.0f}, 0.045f, 0.152f, 0.152f, 8, 7.0f); // helmet tactical band

    // 3. Head + Tactical Combat Helmet + Visor Brim (part 1)
    detail::AppendOctaPrism(v, idx, {0.0f, 1.54f, 0.0f}, 0.16f, 0.105f, 0.105f, 8, 1.0f, 0.0f, 0.38f); // face/neck
    detail::AppendOctaPrism(v, idx, {0.0f, 1.67f, -0.01f}, 0.13f, 0.145f, 0.115f, 8, 1.0f, 0.55f, 1.0f); // helmet dome
    detail::AppendBox(v, idx, {0.0f, 1.70f, 0.11f}, {0.11f, 0.025f, 0.055f}, 1.0f, 0.0f, 1.0f, 0.65f, 1.0f); // helmet brim/NVG mount

    // 4. Left Leg + Combat Boot (part 2)
    detail::AppendBox(v, idx, {-0.11f, 0.64f, 0.0f}, {0.085f, 0.24f, 0.095f}, 2.0f, 0.0f, 0.45f, 0.0f, 0.30f); // thigh
    detail::AppendBox(v, idx, {-0.11f, 0.27f, -0.01f}, {0.072f, 0.20f, 0.082f}, 2.0f, 0.0f, 0.45f, 0.0f, 0.30f); // shin
    detail::AppendBox(v, idx, {-0.11f, 0.06f, 0.05f}, {0.075f, 0.06f, 0.13f}, 2.0f, 0.55f, 1.0f, 0.50f, 1.0f); // boot

    // 5. Right Leg + Combat Boot (part 3)
    detail::AppendBox(v, idx, {0.11f, 0.64f, 0.0f}, {0.085f, 0.24f, 0.095f}, 3.0f, 0.0f, 0.45f, 0.0f, 0.30f); // thigh
    detail::AppendBox(v, idx, {0.11f, 0.27f, -0.01f}, {0.072f, 0.20f, 0.082f}, 3.0f, 0.0f, 0.45f, 0.0f, 0.30f); // shin
    detail::AppendBox(v, idx, {0.11f, 0.06f, 0.05f}, {0.075f, 0.06f, 0.13f}, 3.0f, 0.55f, 1.0f, 0.50f, 1.0f); // boot

    // 6. Left Arm reaching forward to rifle handguard (part 4)
    detail::AppendBox(v, idx, {-0.23f, 1.32f, 0.08f}, {0.062f, 0.13f, 0.068f}, 4.0f, 0.0f, 0.45f, 0.0f, 0.30f);
    detail::AppendBox(v, idx, {-0.08f, 1.29f, 0.28f}, {0.058f, 0.062f, 0.16f}, 4.0f, 0.0f, 0.45f, 0.0f, 0.30f);

    // 7. Right Arm + Detailed Assault Rifle (part 5; uv.x > 0.5 renders as gunmetal)
    detail::AppendBox(v, idx, {0.23f, 1.32f, 0.08f}, {0.062f, 0.13f, 0.068f}, 5.0f, 0.0f, 0.45f, 0.0f, 0.30f);
    detail::AppendBox(v, idx, {0.17f, 1.29f, 0.22f}, {0.055f, 0.058f, 0.13f}, 5.0f, 0.0f, 0.45f, 0.0f, 0.30f);
    // Rifle receiver, stock, barrel, magazine, optic
    detail::AppendBox(v, idx, {0.14f, 1.32f, 0.28f}, {0.032f, 0.052f, 0.24f}, 5.0f, 0.6f, 1.0f, 0.5f, 1.0f); // receiver + handguard
    detail::AppendBox(v, idx, {0.14f, 1.33f, 0.60f}, {0.018f, 0.018f, 0.18f}, 5.0f, 0.6f, 1.0f, 0.5f, 1.0f); // barrel
    detail::AppendBox(v, idx, {0.14f, 1.23f, 0.32f}, {0.022f, 0.085f, 0.038f}, 5.0f, 0.6f, 1.0f, 0.5f, 1.0f); // magazine
    detail::AppendBox(v, idx, {0.14f, 1.39f, 0.24f}, {0.024f, 0.028f, 0.075f}, 5.0f, 0.6f, 1.0f, 0.5f, 1.0f); // optic scope

    // 8. Muzzle Flash Star at barrel tip (part 6, collapsed to 0 unless firing!)
    const Vec3 mf = {0.14f, 1.33f, 0.78f};
    detail::AppendBox(v, idx, mf, {0.16f, 0.035f, 0.035f}, 6.0f);
    detail::AppendBox(v, idx, mf, {0.035f, 0.16f, 0.035f}, 6.0f);
    detail::AppendBox(v, idx, mf + Vec3{0.0f, 0.0f, 0.09f}, {0.05f, 0.05f, 0.14f}, 6.0f);

    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(idx.size());
    sm.material_name = "soldier_tactical";
    mesh.submeshes.push_back(sm);
    for (const auto& vert : v) mesh.bounds.expand(vert.pos);
    return mesh;
}

// Tags an existing real TC2 .skinnedmesh with procedural part IDs in tangent.w
// based on vertex Y/X/Z so even real TC2 soldier meshes run, crouch, aim, and fall!
inline LoadedMesh TagRealSoldierMeshForProceduralAnim(const LoadedMesh& src) {
    LoadedMesh out = src;
    if (out.vertices.empty()) return out;

    AABB b;
    for (const auto& vert : out.vertices) b.expand(vert.pos);
    const float h = std::max(0.5f, b.max_pt.y - b.min_pt.y);
    const float min_y = b.min_pt.y;

    for (auto& vert : out.vertices) {
        // Normalize feet to y=0 and scale to ~1.82m if needed
        float ny = (vert.pos.y - min_y) / h;
        float part_id = 0.0f;
        if (ny > 0.84f) {
            part_id = (ny > 0.90f && ny < 0.94f) ? 7.0f : 1.0f; // helmet + team band
        } else if (ny < 0.48f) {
            part_id = (vert.pos.x < 0.0f) ? 2.0f : 3.0f; // left/right leg
        } else if (std::abs(vert.pos.x) > 0.20f) {
            part_id = (vert.pos.x < 0.0f) ? 4.0f : 5.0f; // left/right arm
        }
        vert.tangent.w = part_id;
    }

    // Add a dynamic muzzle flash star (part 6) so real TC2 soldiers also show muzzle flashes
    const Vec3 mf = {0.14f, min_y + h * 0.73f, 0.72f};
    const uint32_t start_idx = static_cast<uint32_t>(out.indices.size());
    detail::AppendBox(out.vertices, out.indices, mf, {0.15f, 0.035f, 0.035f}, 6.0f);
    detail::AppendBox(out.vertices, out.indices, mf, {0.035f, 0.15f, 0.035f}, 6.0f);
    if (!out.submeshes.empty()) {
        out.submeshes[0].index_count += (static_cast<uint32_t>(out.indices.size()) - start_idx);
    }
    return out;
}

// Procedural control point flagpole + banner mesh (height ~14m so readable from StealthHeli)
// The boxes above list their corners the wrong way round, so that DX12 draws and lights them inside out
inline void TurnTrianglesOutward(LoadedMesh& mesh) {
    for (size_t i = 0u; i + 2u < mesh.indices.size(); i += 3u) {
        const MeshVertex& a = mesh.vertices[mesh.indices[i]];
        const Vec3 u = mesh.vertices[mesh.indices[i + 1u]].pos - a.pos, v = mesh.vertices[mesh.indices[i + 2u]].pos - a.pos;
        if (dot(cross(u, v), a.normal) < 0.0f) std::swap(mesh.indices[i + 1u], mesh.indices[i + 2u]);
    }
}

inline LoadedMesh BuildFlagPoleMesh() {
    LoadedMesh mesh;
    mesh.name = "control_point_pole";
    mesh.is_procedural_fallback = true;
    detail::AppendOctaPrism(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, 14.0f, 0.16f, 0.09f, 8, 0.0f);
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.25f, 0.0f}, {0.9f, 0.25f, 0.9f}, 0.0f);
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    mesh.submeshes.push_back(sm);
    TurnTrianglesOutward(mesh);
    return mesh;
}

inline LoadedMesh BuildFlagBannerMesh() {
    LoadedMesh mesh;
    mesh.name = "control_point_banner";
    mesh.is_procedural_fallback = true;
    // Flag banner 3.6m wide x 2.0m tall attached to pole
    detail::AppendBox(mesh.vertices, mesh.indices, {1.85f, 0.0f, 0.0f}, {1.85f, 1.0f, 0.05f}, 0.0f);
    TurnTrianglesOutward(mesh);
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    sm.double_sided = true;
    mesh.submeshes.push_back(sm);
    return mesh;
}

// Fallback sleek StealthHeli helicopter fuselage + rotors (only used if real TC2/AIX2 mesh failed to load)
inline LoadedMesh BuildFallbackStealthHeliBody() {
    LoadedMesh mesh;
    mesh.name = "fallback_stealth_heli_body";
    mesh.is_procedural_fallback = true;
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.95f, 0.3f}, {0.85f, 0.72f, 2.7f}, 0.0f);   // main fuselage
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.78f, 3.6f}, {0.55f, 0.42f, 1.2f}, 0.0f);   // sleek nose cone
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 1.15f, -4.2f}, {0.26f, 0.34f, 2.9f}, 0.0f);  // tail boom
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 1.75f, -6.5f}, {0.10f, 0.95f, 0.55f}, 0.0f); // vertical tail fin
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.75f, 0.1f}, {1.85f, 0.26f, 0.85f}, 0.0f);  // side weapon pods / turbine intakes
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 1.95f, 0.2f}, {0.22f, 0.35f, 0.22f}, 0.0f);  // rotor mast
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    mesh.submeshes.push_back(sm);
    return mesh;
}

inline LoadedMesh BuildFallbackRotorMesh(float radius, bool is_tail) {
    LoadedMesh mesh;
    mesh.name = is_tail ? "fallback_tail_rotor" : "fallback_main_rotor";
    mesh.is_procedural_fallback = true;
    if (!is_tail) {
        detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {radius, 0.04f, 0.16f}, 0.0f);
        detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.16f, 0.04f, radius}, 0.0f);
    } else {
        detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.04f, radius, 0.10f}, 0.0f);
        detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.04f, 0.10f, radius}, 0.0f);
    }
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    mesh.submeshes.push_back(sm);
    return mesh;
}

inline LoadedMesh BuildFallbackCarMesh(const Vec3& half_ext) {
    LoadedMesh mesh;
    mesh.name = "fallback_vehicle";
    mesh.is_procedural_fallback = true;
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, half_ext.y * 0.7f, 0.0f}, {half_ext.x, half_ext.y * 0.55f, half_ext.z}, 0.0f);
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, half_ext.y * 1.45f, -half_ext.z * 0.12f}, {half_ext.x * 0.85f, half_ext.y * 0.42f, half_ext.z * 0.48f}, 0.0f);
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    mesh.submeshes.push_back(sm);
    return mesh;
}

// 3D M67-style fragmentation grenade body + fuse assembly (for flying active_grenades!)
inline LoadedMesh BuildFragGrenadeMesh() {
    LoadedMesh mesh;
    mesh.name = "frag_grenade_3d";
    mesh.is_procedural_fallback = true;
    // Rounded olive-drab frag sphere/cylinder body (radius ~0.11m for crisp visibility in flight)
    detail::AppendOctaPrism(mesh.vertices, mesh.indices, {0.0f, -0.11f, 0.0f}, 0.06f, 0.055f, 0.105f, 8, 0.0f);
    detail::AppendOctaPrism(mesh.vertices, mesh.indices, {0.0f, -0.05f, 0.0f}, 0.10f, 0.105f, 0.105f, 8, 0.0f);
    detail::AppendOctaPrism(mesh.vertices, mesh.indices, {0.0f,  0.05f, 0.0f}, 0.06f, 0.105f, 0.050f, 8, 0.0f);
    // Fuse striker cap & safety lever spoon
    detail::AppendOctaPrism(mesh.vertices, mesh.indices, {0.0f,  0.11f, 0.0f}, 0.045f, 0.036f, 0.036f, 8, 0.0f);
    detail::AppendBox(mesh.vertices, mesh.indices, {0.075f, 0.04f, 0.0f}, {0.015f, 0.085f, 0.022f}, 0.0f);
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    sm.double_sided = true;
    sm.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    mesh.submeshes.push_back(sm);
    return mesh;
}

// Subtle pulsing HDR red danger glint star/core attached to flying grenades
inline LoadedMesh BuildGrenadeGlintMesh() {
    LoadedMesh mesh;
    mesh.name = "frag_grenade_glint";
    mesh.is_procedural_fallback = true;
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.14f, 0.022f, 0.022f}, 0.0f);
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.022f, 0.14f, 0.022f}, 0.0f);
    detail::AppendBox(mesh.vertices, mesh.indices, {0.0f, 0.0f, 0.0f}, {0.022f, 0.022f, 0.14f}, 0.0f);
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(mesh.indices.size());
    sm.double_sided = true;
    sm.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    mesh.submeshes.push_back(sm);
    return mesh;
}

} // namespace turncoat::render
