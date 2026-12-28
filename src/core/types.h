#pragma once

#include "math.h"
#include "game_state.h"
#include "tc_ant_types.h"
#include "tc_destruction.h"
#include "tc_events.h"
#include "tc_fx_frame.h"
#include "tc_match_hud.h"
#include "tc_own_body.h"
#include "tc_own_hands.h"
#include "tc_moves.h"
#include "tc_people_paint.h"
#include "tc_power.h"
#include "tc_soldier_look.h"
#include "vehicle_damage.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace turncoat {

struct HeldModel;   // what soldiers carry on TC maps, see tc_held_model.h
struct CarriedSet;

// ============================================================================
// Engine-wide Capacity Constants
// ============================================================================
constexpr uint32_t kMaxSoldiers = 10000;
constexpr uint32_t kMaxTracers = 16384;
constexpr uint32_t kMaxParticles = 16384;
constexpr uint32_t kMaxVehicles = 128;
constexpr uint32_t kMaxControlPoints = 32;
constexpr uint32_t kMaxKillfeed = 8;

// ============================================================================
// Textures & Meshes (shared between assets and render)
// ============================================================================

// Numeric values match DXGI_FORMAT directly so render can static_cast<DXGI_FORMAT>.
enum class TextureFormat : uint32_t {
    Unknown = 0,
    RGBA8 = 28,       // DXGI_FORMAT_R8G8B8A8_UNORM
    RGBA8_SRGB = 29,  // DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
    BGRA8 = 87,       // DXGI_FORMAT_B8G8R8A8_UNORM
    BC1 = 71,         // DXGI_FORMAT_BC1_UNORM (DXT1)
    BC2 = 74,         // DXGI_FORMAT_BC2_UNORM (DXT3)
    BC3 = 77,         // DXGI_FORMAT_BC3_UNORM (DXT5)
    BC4 = 80,         // DXGI_FORMAT_BC4_UNORM (DXT5A / ATI1)
    BC5 = 83,         // DXGI_FORMAT_BC5_UNORM (DXN / ATI2)
    BC7 = 98          // DXGI_FORMAT_BC7_UNORM (BPTC)
};

struct TextureMip {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t row_pitch = 0;
    uint32_t slice_pitch = 0;
    uint32_t data_offset = 0;
    uint32_t data_size = 0;
};

struct TextureData {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_count = 0;
    TextureFormat format = TextureFormat::Unknown;
    std::vector<TextureMip> mips;
    std::vector<uint8_t> data;
    std::string name;
    bool numbers = false; // TC marks textures that hold numbers and not colours

    bool valid() const {
        return width > 0 && height > 0 && format != TextureFormat::Unknown && !data.empty();
    }
};

struct MeshVertex {
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
    Vec4 tangent = {1.0f, 0.0f, 0.0f, 1.0f};
};
static_assert(sizeof(MeshVertex) == 48, "MeshVertex must be 48 bytes");

struct SkinVertexData {
    uint8_t bone_indices[4] = {0u, 0u, 0u, 0u};
    uint8_t bone_weights[4] = {0u, 0u, 0u, 0u};
};
static_assert(sizeof(SkinVertexData) == 8, "SkinVertexData must be 8 bytes");

// Second texture coordinate (half floats) and colour of a vertex, for materials of TC levels that use them
struct GraphVertexData {
    uint16_t uv1[2] = {0u, 0u};
    uint8_t color[4] = {255u, 255u, 255u, 255u};
};
static_assert(sizeof(GraphVertexData) == 8, "GraphVertexData must be 8 bytes");

// Conjugates a row-major RH skinning matrix M by S = diag(-1, 1, 1, 1) -> S * M * S
// so RH skeleton palettes match X-mirrored LH weapon/vehicle vertices without touching vertices.
inline Mat4 ConjugateMirrorX(const Mat4& m) {
    Mat4 r;
    const __m128 but_first = _mm_set_ps(-0.0f, -0.0f, -0.0f, 0.0f), first = _mm_set_ps(0.0f, 0.0f, 0.0f, -0.0f);
    _mm_storeu_ps(r.m[0], _mm_xor_ps(_mm_loadu_ps(m.m[0]), but_first));
    for (int row = 1; row < 4; ++row) _mm_storeu_ps(r.m[row], _mm_xor_ps(_mm_loadu_ps(m.m[row]), first));
    return r;
}

enum class MaterialClass : uint8_t {
    Default = 0,
    CarcMatte = 1,
    BareMetal = 2,
    Clearcoat = 3,
    Foliage = 4,
    SoldierCloth = 5,
    OpticGlass = 6,
    Wood = 7,
    Concrete = 8,
    SightMark = 9,  // shines by itself: reticles and glowing dots of sights, black surround of a scope
    Painted = 10,   // TC's vehicles: dirt, wear and seams are in the pictures already (TcVehiclePaint), the shaders add none
    OwnPictures = 11 // our own guns: three pictures say it all. Colour, relief, and in the third how open to the light a spot lies (red),
                     // how rough it is (green) and how much of it is bare metal (blue). The shaders add nothing
};

struct SubMesh {
    uint32_t index_offset = 0;
    uint32_t index_count = 0;
    uint32_t material_id = 0;
    std::string material_name;
    std::string diffuse_tex_path;
    std::string normal_tex_path;
    int32_t diffuse_tex_id = -1; // index into LoadedLevel::textures (-1 = untextured)
    int32_t normal_tex_id = -1;
    bool alpha_test = false;
    bool double_sided = false;
    Vec4 base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    bool alpha_blend = false;    // Sprint 4: translucent alpha blending (e.g. glass, rotor blur discs)
    bool is_rotor_blur = false;  // Sprint 4: StealthHeli/heli spinning rotor disc radial translucency
    bool is_optic_glass = false; // Sprint 23: AR-coated transmissive see-through optical scope lens
    std::string detail_tex_path; // Sprint 46: TC2 StaticMesh BaseDetail (*_de.dds on TEXCOORD1)
    int32_t detail_tex_id = -1;
    bool normal_uses_uv1 = false; // Sprint 46: TC2 BaseDetailNDetail (*_deb.dds samples TEXCOORD1)
    int32_t specular_tex_id = -1;
    float roughness_scale = 1.0f;
    float metallic_scale = 0.0f;
    MaterialClass material_class = MaterialClass::Default;
    bool is_decal_overlay = false; // R2.3: TC2 StaticMesh alpha_mode==1 decal/dirt overlay -> depth-biased, depth-write OFF pass
    int32_t mask_tex_id = -1;      // M3 F6: Turncoat *_m* BC3 camo mask texture (Mask.a = primary camo blend)
    float camo_tile_factor = 14.0f; // M3 F6: ObjectVariation Shader.VectorParameters CamoTileFactor
    bool is_collision_proxy = false;
    bool skip_collision = false;
    float glow = 0.0f;             // lamps, signs and screens that shine by themselves on TC maps (0..15)
    bool leaves = false;           // greenery: hides who is behind it, but stops nobody
    int32_t graph = -1;            // TC levels: index into TcGraphData::materials
    int32_t paint = -1;            // things in hands on TC maps: index into HeldModel::paints
    int32_t wear = -1;             // people on TC maps: index into LoadedLevel::people_paints
    Vec3 mean_color{ -1.0f, 0.0f, 0.0f }; // TC levels: what its graph makes of it on average, linear; x < 0 = not known
    Vec3 mean_glow{};              // and the light it gives off
};

// Unified 1P Weapon Attachment & PEQ-15 Laser Mount Anchors (weapon-local meters, +X right, +Y up, +Z forward)
struct WeaponMountAnchors {
    bool valid = false;
    Vec3 top_rail_offset            = { 0.0f,  0.060f, 0.02f };  // Picatinny top-rail mount for optic_mesh
    Vec3 optic_offset               = { 0.0f,  0.000f, 0.00f };  // Fine optic mount offset relative to top_rail_offset
    float optic_scale               = 1.0f;                      // Uniform scale applied to mounted optic_mesh
    Vec3 barrel_muzzle_offset       = { 0.0f,  0.068f, 0.58f };  // Muzzle thread / bore mount for suppressor & heavy barrel
    Vec3 handguard_bottom_offset    = { 0.0f,  0.042f, 0.34f };  // Bottom handguard rail mount for foregrip & bipod
    Vec3 handguard_right_offset     = { 0.028f,0.068f, 0.37f };  // Right handguard rail mount for PEQ-15 laser sight
    float laser_mount_scale         = 0.76f;                     // Scale applied to PEQ-15 mesh at handguard_right_offset
    Vec3 laser_emitter_local_offset = { 0.004f,0.002f, 0.042f }; // PEQ-15 emitter tip in weapon-local space RELATIVE to handguard_right_offset

    Vec3 effective_optic_mount() const { return top_rail_offset + optic_offset; }
    Vec3 laser_emitter_weapon_pos() const { return handguard_right_offset + laser_emitter_local_offset; }
};

inline WeaponMountAnchors DefaultWeaponMountAnchors(KitId kit = KitId::Assault) {
    WeaponMountAnchors a{};
    switch (kit) {
    case KitId::Support:
        a.barrel_muzzle_offset    = { 0.0f,  0.070f, 0.62f };
        a.handguard_bottom_offset = { 0.0f,  0.038f, 0.36f };
        a.handguard_right_offset  = { 0.032f,0.068f, 0.39f };
        break;
    case KitId::Sniper:
        a.barrel_muzzle_offset    = { 0.0f,  0.068f, 0.74f };
        a.handguard_bottom_offset = { 0.0f,  0.040f, 0.42f };
        a.handguard_right_offset  = { 0.026f,0.066f, 0.44f };
        break;
    case KitId::AntiTank:
        a.barrel_muzzle_offset    = { 0.0f,  0.075f, 0.64f };
        a.handguard_bottom_offset = { 0.0f,  0.035f, 0.36f };
        a.handguard_right_offset  = { 0.034f,0.070f, 0.38f };
        break;
    default:
        break;
    }
    return a;
}

struct MeshLodLevel {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> submeshes;
    std::vector<SkinVertexData> skin_vertices;
    std::vector<GraphVertexData> graph_vertices;
    std::vector<Mat4> inv_bind_poses;
    std::vector<uint32_t> mesh_bone_to_skeleton;
    uint32_t bone_count = 0u;

    bool valid() const {
        return !vertices.empty() && !indices.empty() && !submeshes.empty();
    }

    bool skinning_valid() const {
        return !vertices.empty() && skin_vertices.size() == vertices.size();
    }
};

// Pure-C++ 6-plane frustum extraction & FOV/screen-size LOD selection (zero D3D/Win32 headers)
struct Frustum6Planes {
    Vec4 planes[6]{}; // (nx, ny, nz, d) where dot(n, p) + d >= 0 is inside

    static Frustum6Planes FromViewProj(const Mat4& vp) {
        Frustum6Planes f{};
        // Gribb-Hartmann extraction for D3D LH row-major row-vector VP (z in [0, w])
        f.planes[0] = { vp.m[0][3] + vp.m[0][0], vp.m[1][3] + vp.m[1][0], vp.m[2][3] + vp.m[2][0], vp.m[3][3] + vp.m[3][0] }; // Left
        f.planes[1] = { vp.m[0][3] - vp.m[0][0], vp.m[1][3] - vp.m[1][0], vp.m[2][3] - vp.m[2][0], vp.m[3][3] - vp.m[3][0] }; // Right
        f.planes[2] = { vp.m[0][3] + vp.m[0][1], vp.m[1][3] + vp.m[1][1], vp.m[2][3] + vp.m[2][1], vp.m[3][3] + vp.m[3][1] }; // Bottom
        f.planes[3] = { vp.m[0][3] - vp.m[0][1], vp.m[1][3] - vp.m[1][1], vp.m[2][3] - vp.m[2][1], vp.m[3][3] - vp.m[3][1] }; // Top
        f.planes[4] = { vp.m[0][2],              vp.m[1][2],              vp.m[2][2],              vp.m[3][2]              }; // Near
        f.planes[5] = { vp.m[0][3] - vp.m[0][2], vp.m[1][3] - vp.m[1][2], vp.m[2][3] - vp.m[2][2], vp.m[3][3] - vp.m[3][2] }; // Far
        for (auto& p : f.planes) {
            const float len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            if (len > 1e-8f) {
                const float inv = 1.0f / len;
                p.x *= inv;
                p.y *= inv;
                p.z *= inv;
                p.w *= inv;
            }
        }
        return f;
    }
};

inline Frustum6Planes ExtractFrustum6Planes(const Mat4& view_proj) {
    return Frustum6Planes::FromViewProj(view_proj);
}

inline bool TestSphereInFrustum(const Frustum6Planes& frustum, const Vec3& center, float radius) {
    const float r = std::max(0.0f, radius);
    for (int i = 0; i < 6; ++i) {
        const Vec4& p = frustum.planes[i];
        const float d = p.x * center.x + p.y * center.y + p.z * center.z + p.w;
        if (d < -r) return false;
    }
    return true;
}

inline bool TestAabbInFrustum(const Frustum6Planes& frustum, const Vec3& min_pt, const Vec3& max_pt) {
    for (int i = 0; i < 6; ++i) {
        const Vec4& p = frustum.planes[i];
        const float px = (p.x >= 0.0f) ? max_pt.x : min_pt.x;
        const float py = (p.y >= 0.0f) ? max_pt.y : min_pt.y;
        const float pz = (p.z >= 0.0f) ? max_pt.z : min_pt.z;
        if (p.x * px + p.y * py + p.z * pz + p.w < 0.0f) return false;
    }
    return true;
}

inline bool TestAabbInFrustum(const Frustum6Planes& frustum, const AABB& box) {
    if (!box.valid()) return false;
    return TestAabbInFrustum(frustum, box.min_pt, box.max_pt);
}

inline float ComputeProjectedScreenPx(float world_radius, float dist, float fov_y_rad, float viewport_h) {
    const float r = std::max(0.0f, world_radius);
    const float d = std::max(0.01f, dist);
    const float fov_clamped = clamp_val(fov_y_rad, deg_to_rad(1.0f), deg_to_rad(175.0f));
    const float vh = std::max(1.0f, viewport_h);
    const float half_tan = std::max(1e-4f, std::tan(fov_clamped * 0.5f));
    const float denom = std::max(0.5f, d * half_tan);
    return (r * vh) / denom;
}

// How much larger than its mesh something placed by this matrix is
inline float LargestScale(const Mat4& m) {
    float most = 0.0f;
    for (int r = 0; r < 3; ++r) most = std::max(most, m.m[r][0] * m.m[r][0] + m.m[r][1] * m.m[r][1] + m.m[r][2] * m.m[r][2]);
    return std::sqrt(most);
}

// MESH QUALITY of the options, set by the renderer: 1 = every mesh as it is meant to be
inline float& MeshDetail() {
    static float detail = 1.0f;
    return detail;
}

inline uint32_t SelectMeshLodIndex(float proj_px, uint32_t max_lod = 3u) {
    proj_px *= MeshDetail();
    uint32_t lod = 3u;
    if (proj_px >= 90.0f)      lod = 0u;
    else if (proj_px >= 36.0f) lod = 1u;
    else if (proj_px >= 14.0f) lod = 2u;
    return (lod < max_lod) ? lod : max_lod;
}

struct LoadedMesh {
    std::string name;
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> submeshes;
    AABB bounds;
    bool is_procedural_fallback = false;
    // Sprint 58: Explicit per-weapon 1P optic/iron-sight alignment (shared by DX12 & DX11 for dead-center ADS!)
    bool has_explicit_sight = false;
    bool fp_has_optic_lens = false;
    Vec3 fp_sight_anchor{ 0.0f, 0.08f, 0.02f };
    float fp_sight_rear_z = 0.0f;
    WeaponMountAnchors mount_anchors{};

    // M1a F4a: Multi-bone GPU skeletal skinning data (zero D3D headers)
    bool has_skinning = false;
    bool sways = false;                              // a tree or bush of a TC level: moves in the wind (LeanInWind)
    bool is_x_mirrored_lh = false;
    bool inv_bind_poses_are_lh = false; // True for mesh_type == 2 composite meshes whose inv_bind_poses were conjugated to LH at decode
    bool has_skin_post_transform = false;
    Mat4 skin_post_transform = Mat4::identity(); // Cumulative affine A applied to vertices after raw decode: v_loaded = v_raw * A
    std::vector<SkinVertexData> skin_vertices;       // Parallel to vertices when has_skinning
    std::vector<Mat4> inv_bind_poses;                // Per local mesh bone index
    std::vector<uint32_t> mesh_bone_to_skeleton;     // Local mesh bone index -> TcSkeleton bone index (UINT32_MAX if unmapped)
    std::string skeleton_name;                       // e.g. "veniceantske01", "venice1pske01", "weaponske01"
    uint32_t face_library = 0u;                      // of a TC soldier: what moves the face (TcFaceLibrary), 0 = nothing

    std::vector<GraphVertexData> graph_vertices;     // Parallel to vertices or empty

    // Wave A R6: Authentic TC MeshSet LOD1..LOD3 geometry (LOD0 remains directly on LoadedMesh)
    std::vector<MeshLodLevel> extra_lods;

    bool valid() const {
        return !vertices.empty() && !indices.empty() && !submeshes.empty();
    }

    bool skinning_valid() const {
        return has_skinning && !vertices.empty() && skin_vertices.size() == vertices.size();
    }

    bool needs_palette_mirror_x() const {
        return is_x_mirrored_lh && !inv_bind_poses_are_lh;
    }
};

// Moves a hand-held weapon mesh onto the weapon bone of a TC soldier (row vectors: mesh -> bone space). TC's own models
// go back to where they were modelled around the grip; a stand-in centred on its middle gets its stock to the shoulder.
inline Mat4 WeaponMeshOnBone(bool is_tc_model, const Mat4& inv_post_transform, const AABB& bounds) {
    (void)bounds;
    return is_tc_model ? inv_post_transform : Mat4::identity(); // Turncoat's guns: the pose knows where their grips are
}

// Pure-C++ geometric fallback anchor extraction from normalized 1P weapon vertices (F-R3b / F-R5)
inline WeaponMountAnchors ComputeWeaponMountAnchors(const LoadedMesh& lm, const Vec3& sight_anchor) {
    WeaponMountAnchors a{};
    if (!lm.valid()) {
        a.top_rail_offset = { sight_anchor.x, sight_anchor.y - 0.015f, sight_anchor.z };
        return a;
    }

    AABB wb = lm.bounds;
    if (!wb.valid()) {
        for (const auto& v : lm.vertices) {
            wb.expand(v.pos);
        }
    }
    const float ext_z = std::max(0.10f, wb.max_pt.z - wb.min_pt.z);
    const float tip_z0 = wb.max_pt.z - ext_z * 0.045f;
    double sx = 0.0;
    double sy = 0.0;
    uint32_t sn = 0u;
    for (const auto& v : lm.vertices) {
        if (v.pos.z >= tip_z0) {
            sx += static_cast<double>(v.pos.x);
            sy += static_cast<double>(v.pos.y);
            ++sn;
        }
    }
    const float bx = (sn > 0u) ? static_cast<float>(sx / static_cast<double>(sn)) : 0.0f;
    const float by = (sn > 0u) ? static_cast<float>(sy / static_cast<double>(sn))
                               : (wb.min_pt.y + (wb.max_pt.y - wb.min_pt.y) * 0.78f);
    a.barrel_muzzle_offset = { bx, by, wb.max_pt.z - 0.018f };

    const float hg_z0 = wb.min_pt.z + ext_z * 0.56f;
    const float hg_z1 = wb.min_pt.z + ext_z * 0.72f;
    const float hg_zc = lerp(wb.min_pt.z, wb.max_pt.z, 0.64f);
    float bot_y = by - 0.025f;
    float right_x = bx + 0.022f;
    bool found_hg = false;
    for (const auto& v : lm.vertices) {
        if (v.pos.z >= hg_z0 && v.pos.z <= hg_z1 && v.pos.y >= by - 0.055f) {
            if (!found_hg) {
                bot_y = v.pos.y;
                right_x = v.pos.x;
                found_hg = true;
            } else {
                bot_y = std::min(bot_y, v.pos.y);
                right_x = std::max(right_x, v.pos.x);
            }
        }
    }
    a.handguard_bottom_offset = { bx, bot_y + 0.004f, hg_zc };
    a.handguard_right_offset  = { right_x + 0.005f, by + 0.002f, hg_zc + 0.032f };

    const float mx = sight_anchor.x;
    const float mz = sight_anchor.z;
    float rail_y = -1e9f;
    for (const auto& v : lm.vertices) {
        if (std::fabs(v.pos.x - mx) < 0.018f && std::fabs(v.pos.z - mz) < 0.09f) {
            if (v.pos.y > rail_y) rail_y = v.pos.y;
        }
    }
    if (rail_y < -1e8f) rail_y = sight_anchor.y - 0.015f;
    a.top_rail_offset = { mx, rail_y - 0.002f, mz };
    a.valid = true;
    return a;
}

// Unified 1P Viewmodel High-Ready / Patrol / Sprint Carry Euler Angles (radians, D3D LH row-major).
// Applied as: Mat4::rotation_z(roll_rad) * Mat4::rotation_x(pitch_rad) * Mat4::rotation_y(yaw_rad)
struct ViewmodelCarryAngles {
    float pitch_rad = 0.0f; // Negative pitches +Z barrel upward toward +Y
    float yaw_rad   = 0.0f; // Negative yaws +Z barrel leftward toward -X (across chest)
    float roll_rad  = 0.0f; // Positive rolls +Y weapon top leftward toward -X
};

inline ViewmodelCarryAngles ComputeViewmodelCarryAngles(
    float carry,
    float sprint,
    float ads,
    bool is_dx12)
{
    (void)is_dx12; // DX12 and DX11 share identical D3D LH row-major viewmodel conventions
    const float c = clamp_val(carry, 0.0f, 1.0f);
    const float s = clamp_val(sprint, 0.0f, 1.0f);
    const float not_ads = 1.0f - clamp_val(ads, 0.0f, 1.0f);
    const float active_carry = c * not_ads;

    const float pitch_deg = lerp(-20.0f, -28.0f, s) * active_carry;
    const float yaw_deg   = lerp(-12.0f, -18.0f, s) * active_carry;
    const float roll_deg  = lerp(  8.0f,  13.0f, s) * active_carry;

    return {
        deg_to_rad(pitch_deg),
        deg_to_rad(yaw_deg),
        deg_to_rad(roll_deg)
    };
}

// Slash for the rigid knife model, used when TC's animated arms are not installed.
// t runs 0..1 through the swing: drawn back to the right, across the view, back to rest.
struct ViewmodelSlashPose {
    Vec3 ofs{};
    float pitch_rad = 0.0f;
    float yaw_rad = 0.0f;
    float roll_rad = 0.0f;
};

inline ViewmodelSlashPose ComputeViewmodelSlashPose(float t) {
    if (!(t > 0.0f) || t >= 1.0f) return {};
    const auto ease = [](float a) {
        const float c = clamp_val(a, 0.0f, 1.0f);
        return c * c * (3.0f - 2.0f * c);
    };
    const float back = ease(t / 0.22f) * (1.0f - ease((t - 0.22f) / 0.14f));
    const float across = ease((t - 0.22f) / 0.22f) * (1.0f - ease((t - 0.50f) / 0.50f));
    ViewmodelSlashPose p;
    p.ofs = { 0.15f * back - 0.27f * across, 0.05f * back - 0.02f * across, 0.10f * across - 0.05f * back };
    p.pitch_rad = deg_to_rad(-14.0f * back + 10.0f * across);
    p.yaw_rad = deg_to_rad(34.0f * back - 58.0f * across);
    p.roll_rad = deg_to_rad(-28.0f * back + 46.0f * across);
    return p;
}

struct StaticPlacement {
    int32_t mesh_id = -1; // index into LoadedLevel::meshes
    std::string mesh_path;
    std::string template_name;
    Mat4 transform = Mat4::identity();
    Vec3 pos;
    Vec3 rotation_deg; // TC2 yaw, pitch, roll in degrees
    Vec3 scale = {1.0f, 1.0f, 1.0f};
    float radius = 1.0f;
    bool collider_only = false;
    bool start_hidden = false;      // what remains of an object: neither seen nor touched until that object breaks
    bool passable = false;          // TC has no physics for it: nobody is stopped by it
    uint8_t modes = kModeBitAll;    // game modes it stands in, see kModeBit...
    int32_t destruct_type = -1;     // index into LoadedLevel::destruction.types, -1 = nothing known about its parts
    int32_t look_mesh = -1;         // only for drawing: the same mesh in other colours, -1 = draw mesh_id
    int32_t ShownMesh() const { return look_mesh >= 0 ? look_mesh : mesh_id; }
    int32_t part_of = -1;           // only for drawing: a part of that placement, which moves on its own; the same light falls on it
};

// R1.2: TC2 CompiledRoads surface classification & terrain-draped PBR road mesh
enum class RoadSurfaceKind : uint8_t {
    Asphalt = 0,
    Dirt = 1,
    Cobble = 2,
    Concrete = 3,
    Runway = 4
};

struct RoadMesh {
    LoadedMesh mesh; // Terrain-draped road ribbon geometry + PBR SubMesh textures (tex IDs index LoadedLevel::textures)
    RoadSurfaceKind surface = RoadSurfaceKind::Asphalt;
    int32_t priority = 0;         // TC2 CompiledRoads layering priority at intersections
    float road_width_m = 8.0f;
    float shoulder_blend_m = 0.75f;
};

// ============================================================================
// World / Gameplay Definitions
// ============================================================================

struct ControlPointDef {
    std::string name;
    Vec3 pos;
    float radius = 18.0f;
    int32_t initial_team = 0; // 0 = neutral, 1 = Team 1 (US/AIX), 2 = Team 2 (MEC/OpFor)
    std::vector<Vec3> spawn_points;
    std::vector<float> spawn_yaws;      // rad, one for each of them; empty = unknown
    bool unable_to_change_team = false; // Sprint 42: permanent / uncapturable base flag (TC2 unableToChangeTeam 1)
};

enum class VehicleKind : uint32_t {
    StealthHeli = 0,
    Interceptor = 1,
    ATeamVan = 2,
    Tank = 3,
    Jeep = 4,
    Boat = 5,
    Heli = 6,
    Jet = 7,
    A10Warthog = 8,    // Sprint 12: AIX2 A-10 Thunderbolt II (GAU-8 30mm BRRRT!)
    BlackHawk = 9,     // Sprint 12: UH-60 Black Hawk transport/gunship
    MobileAA = 10      // Sprint 12: Active SAM / Tunguska / Linebacker AA threat!
};

struct VehicleSpawnDef {
    std::string name;
    std::string template_name;
    VehicleKind kind = VehicleKind::Jeep;
    Vec3 pos;
    float yaw_deg = 0.0f;
    int32_t team = 0;
    // What TC2 puts there for whichever side holds the flag it belongs to, and how long that takes (s, 0 = not said)
    std::string for_side[2];
    VehicleKind kinds[2] = { VehicleKind::Jeep, VehicleKind::Jeep };
    uint32_t flag_id = 0u;
    Vec3 flag_pos{};
    bool of_flag = false;
    float back_min_s = 0.0f, back_max_s = 0.0f;
};

// Sprint 29: Climbable Ladder Zone (e.g. USS Essex carrier island fly-bridge ladder)
struct LadderZone {
    Vec3 bottom_pos{};
    Vec3 top_pos{};
    Vec3 face_normal = {0.0f, 0.0f, 1.0f}; // outward from ladder face toward climber
    float half_width = 0.65f;
};

// ============================================================================
// Sprint 4+5: GPU-Ready Undergrowth & Scorch Decal Structs
// ============================================================================

struct alignas(16) UndergrowthInstance {
    Vec3 pos;
    float scale = 1.0f;
    float yaw = 0.0f;
    float color_tint = 1.0f;
    uint32_t atlas_tile = 0;
    float pad = 0.0f;
};
static_assert(sizeof(UndergrowthInstance) == 32, "UndergrowthInstance must be 32 bytes");

struct alignas(16) ScorchDecal {
    Vec3 pos;
    float radius = 3.0f;
    float age = 0.0f;
    float max_age = 45.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(ScorchDecal) == 32, "ScorchDecal must be 32 bytes");

// Sprint 51: Grounded Horizontal Explosion Blast Wave Ring (lies flat on XZ plane, dissipates completely by <= 20m!)
struct alignas(16) HorizontalBlastWave {
    Vec3 pos{};
    float radius = 1.5f;      // Current horizontal expansion radius (meters)
    float max_radius = 20.0f; // Maximum radius (clamped <= 20.0m, alpha reaches 0.0 here!)
    float alpha = 0.0f;       // Smooth dissipation envelope [0..1]
    float age_frac = 0.0f;    // [0..1]
    float pad0 = 0.0f;
};
static_assert(sizeof(HorizontalBlastWave) == 32, "HorizontalBlastWave must be 32 bytes");

// Sprint 29 + Sprint 31: Persistent 3D Oriented Bullet Impact & Parallax Wall-Breach Decals
struct alignas(16) BulletDecalInstance {
    Vec3 pos{};
    float size = 0.16f;    // Bullet holes: ~0.12..0.28 m; HeavyWallBreach (kind == 3): 1.1..2.6 m
    Vec3 normal = {0.0f, 1.0f, 0.0f};
    float age_frac = 0.0f; // 0..1
    uint32_t kind = 0;     // 0 = ConcreteWall, 1 = VehicleMetal, 2 = GroundDirt,
                           // 3 = HeavyWallBreach (parallax-occluded recessed concrete blast cavity
                           //     with exposed masonry & bent rusted rebar rods, size = 1.1..2.6 m)
    float seed = 0.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(BulletDecalInstance) == 48, "BulletDecalInstance must be 48 bytes");

// Sprint 31: Physical 3D Rigid Tumbling Rubble & Shrapnel Chunk Instance
struct alignas(16) DebrisInstance {
    Vec3 pos{};
    float scale = 0.22f;
    Vec3 rot_euler{};        // pitch, yaw, roll radians
    float ember_glow = 0.0f; // >0 for hot flaming metal shrapnel
    Vec4 color_kind = {0.62f, 0.59f, 0.54f, 0.0f}; // rgb = linear/srgb chunk tint, w = kind (0=Concrete, 1=Brick, 2=ScorchedMetal, 3=Wood)
};
static_assert(sizeof(DebrisInstance) == 48, "DebrisInstance must be 48 bytes");

// Sprint 9: Dynamic GPU Point Light (explosions, muzzle flashes, burning wrecks)
struct alignas(16) DynamicPointLight {
    Vec3 pos = {0.0f, 0.0f, 0.0f};
    float radius = 18.0f;
    Vec3 color = {1.0f, 0.7f, 0.3f};
    float intensity = 1.0f;
};
static_assert(sizeof(DynamicPointLight) == 32, "DynamicPointLight must be 32 bytes");

// Wave B R3: Static Level Point Light Definition (e.g., TC MP_Subway tunnel & station lights)
struct StaticPointLightDef {
    Vec3 pos = {0.0f, 0.0f, 0.0f};
    float radius = 12.0f;
    Vec3 color = {0.85f, 0.92f, 1.0f};
    float intensity = 1.5f;
    bool cast_shadow = false;
};

struct TcGraphData;
struct TcLookData; // core/tc_look_data.h: the level's own light, sky, colours and effects (TC maps)

// A light (index into LoadedLevel::static_lights) that belongs to a placed object and goes out with it
struct LampLink {
    uint32_t placement = 0; // index into LoadedLevel::static_placements
    uint32_t light = 0;
    float share = 1.0f;     // so much of the light goes with it: several lamps may feed one light
};

// Wave B R1/R3: World-space XZ bounds for tactical minimap / satellite overview alignment
struct MinimapWorldBounds {
    float min_x = 0.0f;
    float max_x = 0.0f;
    float min_z = 0.0f;
    float max_z = 0.0f;

    bool valid() const {
        return max_x > min_x && max_z > min_z;
    }
};

// Sprint 64: Physical 3D Deployed World Gadget Instance (AmmoBox, MedkitBag, C4, AT Mine, Claymore, T-UGS, Smoke)
// flags bit packing:
//   bit 0 (0x01): armed / active
//   bit 1 (0x02): attached to a vehicle (sticky C4)
//   bit 2 (0x04): owned by local player
//   bit 3 (0x08): spotted for player HUD / minimap
//   bit 4 (0x10): TC maps, own side: its owner leads a squad
//   bits 5-7    : TC maps, own side: its owner's place in the list of the player's squad, from 1; 0 = of another squad
struct alignas(16) DeployedGadgetRenderInstance {
    Vec3 pos{};                       // World position (meters)
    float yaw = 0.0f;                 // Radians around +Y (0 = +Z)
    Vec3 normal = {0.0f, 1.0f, 0.0f}; // Surface normal (sticky C4 on walls/vehicles)
    float pulse_phase = 0.0f;         // Continuous phase for T-UGS pulse / C4 LED blink / smoke glow
    uint32_t gadget_id = 0u;          // static_cast<uint32_t>(KitGadgetId)
    uint32_t team = 1u;               // Owning team (1 or 2)
    float health_frac = 1.0f;         // [0..1] remaining durability/lifetime
    uint32_t flags = 0u;              // bit0=armed, bit1=veh_attached, bit2=player_owned, bit3=spotted
};
static_assert(sizeof(DeployedGadgetRenderInstance) == 48, "DeployedGadgetRenderInstance must be 48 bytes");

// TC maps: a gadget that stands or lies somewhere, or a grenade, shell or rocket in the air (core/tc_things.h).
struct LooseThing {
    uint32_t id = 0u;                 // the same from picture to picture
    uint8_t gadget = 0u;              // KitGadgetId, 0 = hand grenade
    uint8_t team = 1u;
    Mat4 world = Mat4::identity();
};

// Sprint 64: Active Tactical Laser Sight & Repair Torch Spark Beam Render State
struct TacticalBeamRenderState {
    bool laser_active = false;
    Vec3 laser_start{};
    Vec3 laser_end{};
    Vec4 laser_color = {1.0f, 0.14f, 0.08f, 0.90f};

    bool repair_torch_active = false;
    bool repair_torch_damaging_enemy = false; // false=blue-white repair arc, true=amber cutting arc
    Vec3 repair_origin{};
    Vec3 repair_hit_pos{};
    bool repair_touches = true;          // there is something at repair_hit_pos: without it the flame burns in the air
    float repair_intensity = 0.0f;

    // F-R5: 1P PEQ-15 socket offset, converged camera-center target & sim pose telemetry
    Vec3 laser_emitter_offset{};         // Weapon-local PEQ-15 emitter tip (handguard_right_offset + laser_emitter_local_offset)
    bool has_converged_target = false;   // True when converged_target holds the camera-center raycast hit/far point
    Vec3 converged_target{};             // World-space convergence point for 1P laser alignment
    float viewmodel_ads_blend = 0.0f;    // Sim-authoritative [0..1] ADS blend for parity checks
    float viewmodel_carry_blend = 0.0f;  // Sim-authoritative [0..1] patrol/sprint high-ready carry blend
};

// Sprint 16 + Sprint 63: Destructible Buildings, Wall-Breach Panels, TC Ruin Swaps & 3D Terrain Craters
struct StaticDamageState {
    uint32_t placement_idx = 0; // Index into LoadedLevel::static_placements
    float damage_01 = 0.0f;     // [0..1] surface scorching & structural damage
    float collapse_01 = 0.0f;   // [0..1] physical sinking/tilting collapse progress
    float height_m = 6.0f;      // approximate building height for collapse drop
    float tilt_seed = 0.0f;     // deterministic tilt direction (radians)
    bool hide_mesh = false;     // Sprint 63: cleanly hide intact/breached panel or unrevealed TC ruin from G-Buffer & DXR TLAS!
};

// Sprint 63: 3-Bay Side-by-Side Destruction Proving Ground (Opt 1: Real TC Building, Opt 2: Real Interior+Wall Breach, Opt 3: Hybrid+TC Props)
struct DestructionLabInfo {
    bool valid = false;
    Vec3 origin{};                       // Center of the 3-bay proving ground (Bay 2 base center)
    Vec3 forward{ 0.0f, 0.0f, 1.0f };    // Direction from viewer apron toward the 3 bays
    Vec3 right{ 1.0f, 0.0f, 0.0f };      // Left-to-right axis across Bay 1 (-20m), Bay 2 (0m), Bay 3 (+20m)
    float bay_yaw = 0.0f;
    Vec3 viewer_pos{};                   // Flat apron spawn facing all 3 bays side-by-side
    float viewer_yaw = 0.0f;
    Vec3 bay_centers[3]{};               // World base center for Bay 1, Bay 2, Bay 3

    // Bay 1: Real TC MP_007 destructible building + real TC ruin mesh swap + M5a animated ANT collapse
    uint32_t bay1_intact_placement = 0xFFFFFFFFu;
    uint32_t bay1_ruin_placement   = 0xFFFFFFFFu;
    int32_t bay1_collapse_mesh_id  = -1;
    uint8_t bay1_collapse_anim_kind = 0u;
    bool bay1_real_tc = false;

    // Bay 2: TC2-style footprint retrofitted with permanent 2-story interior + 12 destructible thick wall panels + roof
    uint32_t bay2_roof_placement = 0xFFFFFFFFu;
    std::vector<uint32_t> bay2_wall_placements;
    std::vector<uint32_t> bay2_core_placements;

    // Bay 3: Hybrid (same 2-story interior + 12 wall panels + real TC MP_007 standalone destructible cover props out front)
    uint32_t bay3_roof_placement = 0xFFFFFFFFu;
    std::vector<uint32_t> bay3_wall_placements;
    std::vector<uint32_t> bay3_core_placements;
    std::vector<uint32_t> bay3_prop_placements;
    bool bay3_real_tc_props = false;
};

// Sprint 64 + M5a F12: Full-Map Hybrid Destructible Architecture (TC Animated ANT Collapse + Ruin Swaps + Walkable 12-Panel Breach Buildings)
struct MapRuinSwapPair {
    uint32_t intact_placement = 0xFFFFFFFFu;
    uint32_t ruin_placement = 0xFFFFFFFFu;
    int32_t collapse_mesh_id = -1;
    int32_t collapse_wires_mesh_id = -1;
    uint8_t collapse_anim_kind = 0u; // 0=None, 1=MeHouseLarge, 2=MeHouseMedium, 3=Office02, 4=OfficeAnnex01, 5=BigRadioTower, 6=RadioTower01, 7=WaterTower, 8=Low03Static
    float max_hp = 520.0f;
};

struct MapWallBreachBuilding {
    Vec3 center{};
    uint32_t roof_placement = 0xFFFFFFFFu;
    std::vector<uint32_t> wall_placements;
    std::vector<uint32_t> core_placements;
};

struct TerrainCraterEvent {
    Vec3 pos = {0.0f, 0.0f, 0.0f};
    float radius = 6.0f;
    float depth = 1.6f;
};

struct TerrainData {
    uint32_t width = 0;
    uint32_t height = 0;
    float world_size_x = 1024.0f; // World X spans [-world_size_x/2, +world_size_x/2]
    float world_size_z = 1024.0f; // World Z spans [-world_size_z/2, +world_size_z/2]
    float height_scale = 1.0f;
    float min_height = 0.0f;
    float max_height = 100.0f;
    std::vector<float> heights;   // [z * width + x], world-space meters

    TextureData colormap;         // Stitched real TC2 Colormaps/tx*.dds
    TextureData detailmap;        // Optional legacy detail texture
    TextureData detail_tex;       // Sprint 4: high-res terrain detail texture (lowdetailtexture.dds / Detailmaps)
    TextureData undergrowth_atlas;// Sprint 4: UndergrowthAtlas0.dds grass/fern atlas
    std::vector<UndergrowthInstance> undergrowth_instances; // Sprint 4: GPU-instanced grass/undergrowth

    float water_height = 0.0f;
    // TC: water that lies below the streets, a river between its quays. Only who is under its surface is in it
    struct River {
        std::vector<Vec2> outline; // x, z
        Vec2 low{}, high{};        // the box round it
        float y = 0.0f;
    };
    std::vector<River> rivers;
    float WaterAt(float x, float z) const {
        for (const River& r : rivers) {
            if (x < r.low.x || x > r.high.x || z < r.low.y || z > r.high.y) continue;
            bool in = false;
            for (size_t i = 0u, j = r.outline.size() - 1u; i < r.outline.size(); j = i++) {
                const Vec2 &a = r.outline[i], &b = r.outline[j];
                if ((a.y > z) != (b.y > z) && x < (b.x - a.x) * (z - a.y) / (b.y - a.y) + a.x) in = !in;
            }
            if (in) return r.y;
        }
        return water_height;
    }
    Vec3 sun_dir = {0.45f, 0.72f, -0.53f}; // Normalized vector TOWARD sun
    Vec3 sun_color = {1.0f, 0.94f, 0.84f};
    Vec3 ambient_color = {0.26f, 0.34f, 0.44f};
    Vec3 sky_top = {0.12f, 0.36f, 0.78f};
    Vec3 sky_horizon = {0.66f, 0.82f, 0.96f};
    Vec3 fog_color = {0.60f, 0.75f, 0.88f};
    float fog_start = 180.0f;
    float fog_end = 1350.0f;
    // TC: everything else stands on or above this ground, the floors of rooms and tunnels too. Where a corner of a
    // square lies at `open_height` there is no ground at all: streets and stations have only their own floors.
    bool lowest_floor = false;
    float open_height = -1000.0f;

    bool valid() const {
        return width >= 2 && height >= 2 && heights.size() == static_cast<size_t>(width) * height;
    }

    bool is_open(float h00, float h10, float h01, float h11) const {
        return lowest_floor && std::min(std::min(h00, h10), std::min(h01, h11)) <= open_height + 0.01f;
    }
    // Is there no ground at this spot?
    bool is_open_at(float wx, float wz) const {
        if (!lowest_floor || !valid()) return false;
        const float fx = clamp_val(wx / world_size_x + 0.5f, 0.0f, 1.0f) * static_cast<float>(width - 1);
        const float fz = clamp_val(wz / world_size_z + 0.5f, 0.0f, 1.0f) * static_cast<float>(height - 1);
        const uint32_t x0 = std::min(static_cast<uint32_t>(fx), width - 2), z0 = std::min(static_cast<uint32_t>(fz), height - 2);
        const float* row = &heights[static_cast<size_t>(z0) * width + x0];
        return is_open(row[0], row[1], row[width], row[width + 1]);
    }

    // Exact bilinear height sampling (TC2 world coords centered at origin).
    // Note: TC2 terrain Z maps grid row 0 to +world_size_z/2 or -world_size_z/2 depending
    // on raw orientation; assets normalizes heights[] so row 0 = -world_size_z/2 and
    // row (height-1) = +world_size_z/2, col 0 = -world_size_x/2 and col (width-1) = +world_size_x/2.
    float sample_height(float wx, float wz) const {
        if (!valid()) return 0.0f;
        float u = (wx / world_size_x) + 0.5f;
        float v = (wz / world_size_z) + 0.5f;
        u = clamp_val(u, 0.0f, 1.0f);
        v = clamp_val(v, 0.0f, 1.0f);

        float fx = u * static_cast<float>(width - 1);
        float fz = v * static_cast<float>(height - 1);
        uint32_t x0 = static_cast<uint32_t>(fx);
        uint32_t z0 = static_cast<uint32_t>(fz);
        uint32_t x1 = std::min(x0 + 1, width - 1);
        uint32_t z1 = std::min(z0 + 1, height - 1);
        float tx = fx - static_cast<float>(x0);
        float tz = fz - static_cast<float>(z0);

        float h00 = heights[static_cast<size_t>(z0) * width + x0];
        float h10 = heights[static_cast<size_t>(z0) * width + x1];
        float h01 = heights[static_cast<size_t>(z1) * width + x0];
        float h11 = heights[static_cast<size_t>(z1) * width + x1];
        if (is_open(h00, h10, h01, h11)) return open_height;

        float h0 = lerp(h00, h10, tx);
        float h1 = lerp(h01, h11, tx);
        return lerp(h0, h1, tz);
    }

    Vec3 sample_normal(float wx, float wz) const {
        if (!valid()) return {0.0f, 1.0f, 0.0f};
        float step_x = world_size_x / static_cast<float>(width - 1);
        float step_z = world_size_z / static_cast<float>(height - 1);
        float hL = sample_height(wx - step_x, wz);
        float hR = sample_height(wx + step_x, wz);
        float hD = sample_height(wx, wz - step_z);
        float hU = sample_height(wx, wz + step_z);
        return normalize({hL - hR, 2.0f * std::max(step_x, 0.25f), hD - hU});
    }

    // Sprint 57: Real TC2 Colormap + Slope + Static Deck Ground Material Classifier for TC Foley!
    //   0=Sand, 1=Dirt, 2=Grass, 3=Gravel, 4=Concrete/Tarmac, 5=Metal, 6=Wood, 7=Water
    uint8_t detect_ground_material(float wx, float wz, float entity_y, float water_depth) const {
        if (water_depth > 0.06f) return 7u; // Water
        if (!valid()) return 1u;            // Dirt fallback
        const float terr_y = sample_height(wx, wz);
        const bool on_static = (entity_y > terr_y + 0.18f);
        if (on_static) {
            if (terr_y < water_height - 0.35f) return 5u; // Carrier deck / steel pier over water -> Metal
            return 4u;                                     // Buildings / bunkers / bridges -> Concrete
        }
        // Sample stitched RGBA8 TC2 terrain colormap when available!
        if (colormap.valid() && colormap.format == TextureFormat::RGBA8 &&
            colormap.width >= 4u && colormap.height >= 4u &&
            colormap.data.size() >= static_cast<size_t>(colormap.width) * colormap.height * 4u)
        {
            const float u = clamp_val((wx / std::max(1.0f, world_size_x)) + 0.5f, 0.0f, 0.9999f);
            const float v = clamp_val(0.5f - (wz / std::max(1.0f, world_size_z)), 0.0f, 0.9999f);
            const uint32_t px = static_cast<uint32_t>(u * static_cast<float>(colormap.width));
            const uint32_t py = static_cast<uint32_t>(v * static_cast<float>(colormap.height));
            const size_t off = (static_cast<size_t>(py) * colormap.width + px) * 4u;
            const float r = static_cast<float>(colormap.data[off + 0u]) / 255.0f;
            const float g = static_cast<float>(colormap.data[off + 1u]) / 255.0f;
            const float b = static_cast<float>(colormap.data[off + 2u]) / 255.0f;
            const float cmax = std::max({ r, g, b });
            const float cmin = std::min({ r, g, b });
            const float sat  = (cmax > 0.001f) ? ((cmax - cmin) / cmax) : 0.0f;
            const float lum  = 0.299f * r + 0.587f * g + 0.114f * b;

            // 1. Paved runway / asphalt road / stone plaza (low saturation grey-tarmac)
            if (sat < 0.14f && lum >= 0.16f && lum <= 0.68f) {
                return 4u; // Concrete / Tarmac
            }
            // 2. Lush grass / jungle foliage
            if (g > r * 1.03f && g > b * 1.10f && g > 0.18f) {
                return 2u; // Grass
            }
            // 3. Steep rocky hillside / cliff -> Gravel
            const Vec3 n = sample_normal(wx, wz);
            if (n.y < 0.89f) {
                return 3u; // Gravel
            }
            // 4. Beach / coastal / bright warm desert sand
            if ((r > 0.50f && g > 0.42f && r > b * 1.12f) || (terr_y < water_height + 2.4f)) {
                return 0u; // Sand
            }
            // 5. Earthy inland soil / mud / trail
            return 1u; // Dirt
        }
        if (terr_y < water_height + 2.4f) return 0u; // Coastal Sand
        return 1u; // Dirt
    }
};

inline const char* ground_material_step_clip(uint8_t mat, bool sprint) {
    switch (mat) {
        case 0u: return sprint ? "step_sand_sprint"     : "step_sand";
        case 1u: return sprint ? "step_dirt_sprint"     : "step_dirt";
        case 2u: return sprint ? "step_grass_sprint"    : "step_grass";
        case 3u: return sprint ? "step_gravel_sprint"   : "step_gravel";
        case 4u: return sprint ? "step_concrete_sprint" : "step_concrete";
        case 5u: return sprint ? "step_metal_sprint"    : "step_metal";
        case 6u: return sprint ? "step_wood_sprint"     : "step_wood";
        case 7u: return sprint ? "step_water_sprint"    : "step_water";
        default: return sprint ? "step_dirt_sprint"     : "step_dirt";
    }
}

inline const char* ground_material_scuff_clip(uint8_t mat) {
    switch (mat) {
        case 0u: return "step_sand";
        case 1u: return "scuff_dirt";
        case 2u: return "scuff_grass";
        case 3u: return "step_gravel";
        case 4u: return "scuff_tarmac";
        case 5u: return "step_metal";
        case 6u: return "step_wood";
        case 7u: return "step_water";
        default: return "scuff_dirt";
    }
}

// Reusable TC2 QTR Compressed Sparse Row (CSR) NavMesh polygon graph
struct NavMeshData {
    uint32_t num_polys = 0;
    std::vector<Vec3> centroids;          // size: num_polys
    std::vector<float> poly_radii;        // size: num_polys (optional)
    std::vector<uint32_t> adj_offsets;    // size: num_polys + 1
    std::vector<uint32_t> adj_neighbors;  // CSR neighbor poly indices
    std::vector<float> adj_costs;         // CSR traversal costs (distance)
    std::vector<uint8_t> poly_flags;      // optional flags (0=normal, 1=water, 2=bridge)
    AABB bounds;

    bool valid() const {
        return num_polys > 0 &&
               centroids.size() == num_polys &&
               adj_offsets.size() == static_cast<size_t>(num_polys) + 1;
    }
};

struct WavSoundData {
    std::string name;
    uint16_t format_tag = 1; // 1 = PCM, 3 = IEEE_FLOAT
    uint16_t channels = 1;
    uint32_t sample_rate = 22050;
    uint16_t bits_per_sample = 16;
    std::vector<uint8_t> pcm_data;

    bool valid() const {
        return !pcm_data.empty() && channels > 0 && sample_rate > 0;
    }
};

struct VehicleHardpoint {
    Vec3 local_pos{};             // Vehicle-local mount offset (meters)
    Vec3 local_rot_deg{};         // Local (yaw, pitch, roll) in degrees
    int32_t missile_mesh_id = -1; // Index into LoadedLevel::meshes (-1 = none / load_vehicle_meshes=false)
    uint8_t weapon_slot = 0u;     // 0 = secondary ordnance (AIM-9/Hydra/SAM), 1 = alt ordnance (Mk-82/Hellfire)
    uint8_t pylon_index = 0u;     // Bit index [0..31] in VehicleRenderState::mounted_missile_mask
};

// M5a F11: CompositeMesh Bone Role Classification, AnimTrack Key & Occupant Seat Anchors
enum class VehicleBoneRole : uint8_t {
    Hull = 0,
    Wheel = 1,
    SteerWheel = 2,
    Turret = 3,
    Barrel = 4,
    MainRotor = 5,
    TailRotor = 6,
    LeftAileron = 7,
    RightAileron = 8,
    Elevator = 9,
    Rudder = 10,
    LandingGear = 11,
    Pod = 12,
    Radar = 13,
    HoverNozzle = 14,
    TrackLeft = 15,       // Bones of a track: they go up and down with the wheels, and its picture runs along
    TrackRight = 16,
    TrackWheelLeft = 17,  // The same bones once more, for wheels that are part of the model of the track
    TrackWheelRight = 18
};

enum class TcVehicleBankKey : uint8_t {
    None = 0,
    Humvee,
    Vodnik,
    Venom,
    Ka60,
    Dpv,
    Growler,
    Rhib,
    VdvBuggy,
    Ah6LittleBird,
    Z11w,
    Ah1z,
    Mi28,
    F18f,
    Su35,
    F35b,
    A10,
    Su25,
    Technical,
    Skidloader,
    Suv,
    Kornet,
    Tow2,
    Count
};

enum class TcVehicleAnimTrackKey : uint8_t {
    None = 0,
    F18,
    Su35,
    F35B,
    A10,
    Su25,
    Lav25,
    Tunguska,
    Growler,
    VdvBuggy,
    Count
};

struct TcVehicleSeatAnchor {
    Vec3 local_pos{};
    float yaw_offset_rad = 0.0f;
    uint8_t seat_role = 0u; // 0=Driver/Pilot, 1=OpenGunner, 2=Passenger, 3=LeftDoorGunner, 4=RightDoorGunner
    bool attach_to_turret = false;
};

struct TcVehicleBoneRoles {
    uint32_t body_bone_count = 0u;
    std::vector<uint8_t> body_roles;       // VehicleBoneRole per body bone
    std::vector<Vec3> body_pivots_lh;      // Raw LH inv_bind_poses[b].inverse() translation
    std::array<float, 2> track_v_per_m{};  // Texture V along the ground run of the left and right track, per metre to the front
    std::vector<float> body_wheel_radii;   // Effective tire/roadwheel radius per bone
    uint32_t turret_bone_count = 0u;
    std::vector<uint8_t> turret_roles;     // VehicleBoneRole per combined_t bone (Barrel vs Turret)
    std::vector<Vec3> turret_pivots_lh;
    bool has_independent_barrel_bone = false;
    bool closed_armor_interior = false;    // True for M1A2/T-90/LAV-25/BMP-2/BTR-90/Tunguska/LAV-AD/AAV-7A1 (no b_vehicle_* exterior crew)
    TcVehicleBankKey ant_bank_key = TcVehicleBankKey::None;
    TcVehicleAnimTrackKey anim_track_key = TcVehicleAnimTrackKey::None;
    std::vector<TcVehicleSeatAnchor> seats;
};

struct VehicleMeshSet {
    int32_t body_mesh_id = -1;
    int32_t main_rotor_mesh_id = -1;
    int32_t tail_rotor_mesh_id = -1;
    Vec3 main_rotor_offset = {0.0f, 2.2f, 0.2f};
    Vec3 tail_rotor_offset = {0.35f, 1.7f, -6.4f};
    float scale = 1.0f;
    // Sprint 13: Real 3D 1P Cockpit mesh & camera offset
    int32_t cockpit_mesh_id = -1;
    Vec3 cockpit_cam_offset = {0.0f, 1.35f, 1.60f};
    // Sprint 17: Independent Rotating Tank / Mobile AA Turret mesh & pivot offset
    int32_t turret_mesh_id = -1;
    Vec3 turret_offset = {0.0f, 1.55f, 0.0f};
    // Sprint 18: Exact distance from mesh local origin y=0 down to bottom of wheels/treads/skids/landing gear
    float ground_offset_y = 0.0f;
    // Articulated cannon/gun barrel mesh & pivot offset (e.g., Tank / IFV)
    int32_t barrel_mesh_id = -1;
    Vec3 barrel_offset{0.0f, 0.0f, 0.0f};
    // F-R3d: Optional separate 3P walk-around interior mesh (-1 when merged into body_mesh_id)
    int32_t interior_mesh_id = -1;
    // F-R4: Aircraft wing/fuselage hardpoints & mounted ordnance pylons
    std::vector<VehicleHardpoint> hardpoints;
    // M5a F11: Bone roles, AnimTrack key & occupant seat metadata
    TcVehicleBoneRoles bone_roles;
    int32_t damage_id = -1; // index into LoadedLevel::vehicle_damage
};

// Headless-safe vehicle metadata (populated even when load_vehicle_meshes=false for server & test_all_maps)
struct VehicleTemplateSpec {
    VehicleKind kind = VehicleKind::Jeep;
    int32_t team = 0; // 0 = any/default, 1 = US/AIX, 2 = OPFOR
    std::string template_name;
    Vec3 half_extents = { 1.5f, 1.2f, 2.8f }; // F-R3c: OBB half-extents for player-vs-vehicle collision
    std::vector<VehicleHardpoint> hardpoints;   // F-R4: Hardpoint layout & count (missile_mesh_id=-1 if headless)
};

// TC: where a game mode is played, as an outline on the ground (x, z)
struct PlayArea {
    std::vector<Vec2> outline;
    uint8_t modes = kModeBitAll;
};

// TC: an M-COM station of Rush, as indices of its objects in static_placements (-1 = missing). Charges and lamps only show
// while it is armed; piece 0 of a lamp is the dark one, piece 1 the lit one.
struct McomObjects {
    uint8_t modes = 0u;
    uint8_t stage = 0u;
    uint8_t index = 0u; // A, B
    int32_t station = -1;
    std::array<int32_t, 4> charges{ -1, -1, -1, -1 };
    std::array<int32_t, 4> lamps{ -1, -1, -1, -1 };
};

// TC: a flag of Conquest. The pole stands in static_placements, the cloth is drawn where it has been hoisted to
// (core/tc_flags.h).
struct FlagPole {
    uint32_t point = 0u;            // index into control_points
    Mat4 at = Mat4::identity();     // foot of the pole
    float low = 0.0f, high = 0.0f;  // the middle of the cloth above the foot, taken by nobody and taken completely
};
struct FlagCloths {
    std::vector<FlagPole> poles;
    int32_t first_mesh[3] = { -1, -1, -1 }; // of nobody, team 1, team 2; the other pictures follow
    uint32_t pictures = 0u;                 // of the waving cloth, one mesh each
    float per_second = 30.0f;
    AABB size{};                            // of all of them together
};

// TC maps: where the level lies in TC's own world, and where in it people walk
struct TcPlace {
    float middle_x = -110.0f, middle_z = -220.0f; // TC's x and z of our origin
    float low = 45.0f, high = 120.0f;             // nobody's feet get below or above
    float sight = 3500.0f;                        // as far as there is anything to see (m)
    // Rooms and passages everywhere, which the bots look at closely: TC's x and z, and only below that height
    float close_x0 = -220.0f, close_x1 = -80.0f, close_z0 = -520.0f, close_z1 = -115.0f, close_below = 70.5f;
    bool one_building = false;                    // nobody leaves that box: all the rest is only there to be looked at
    // Behind the main menu: a slow flight around a point, that high over the ground (or over sea level), looking at another point
    Vec3 flight{ 2.0f, 18.0f, 118.0f }, flight_look{ -6.0f, 71.0f, 18.0f };
    float flight_x = 26.0f, flight_z = 18.0f;
    bool flight_over_ground = true;
};

struct LoadedLevel {
    std::string map_name;
    std::string mod_name;
    std::string game_root;
    bool tc_rules = false;                      // a map of TC2 or AIX2 that is played by TC's rules ...
    std::shared_ptr<const struct TcRules> own_rules; // ... with its own places in them; TC's levels have theirs in TcRulesFor()
    std::string air_from;                             // ... and the level of TC it sounds like where nothing happens
    bool in_town = false;
    TcPlace tc_place;
    bool shop_doors = false; // TC: closed doors of shops are in the bots' way, and they break them (TcLevelInfo::shop_doors)
    std::array<float, 6> rush_wait{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // TcLevelInfo::rush_wait
    std::array<float, 6> squad_rush_wait{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // TcLevelInfo::squad_rush_wait

    TerrainData terrain;
    NavMeshData navmesh;
    std::vector<PlayArea> play_areas;
    std::vector<McomObjects> mcoms;
    FlagCloths flags;
    std::vector<LevelSequence> sequences;        // TC: doors that open by themselves
    std::vector<LevelLift> lifts;                // and lifts, each with a sequence of its own
    std::vector<LevelBelt> belts;                // escalators
    LevelPower power;                            // and what cuts their current
    std::vector<LevelHurt> hurts;                // TC: fires
    std::vector<LevelSmoke> smokes;              // around them

    std::vector<TextureData> textures;
    std::vector<LoadedMesh> meshes;
    std::vector<StaticPlacement> static_placements;
    std::vector<RoadMesh> road_meshes;           // R1.2: Parsed TC2 CompiledRoads / terrain-draped PBR road meshes
    std::vector<VehicleTemplateSpec> vehicle_specs; // F-R3c / F-R4: Headless-safe vehicle extents & hardpoints
    std::vector<VehicleDamageDef> vehicle_damage;   // how vehicles take damage and what is left of them

    VehicleMeshSet stealth_heli_meshes;
    VehicleMeshSet interceptor_meshes;
    VehicleMeshSet ateam_van_meshes;
    VehicleMeshSet tank_meshes;
    VehicleMeshSet jeep_meshes;
    VehicleMeshSet jet_meshes;         // US Fighter Jet (F/A-18 Hornet / F-15E / F-16)
    VehicleMeshSet opfor_jet_meshes;   // OPFOR Fighter Jet (MiG-29 / Su-47 / J-10)
    VehicleMeshSet attack_heli_meshes; // Attack Helicopter (AH-64 Apache / AH-1Z Cobra + rotors)
    VehicleMeshSet a10_meshes;         // AIX2 A-10 Warthog
    VehicleMeshSet su47_meshes;        // AIX2 Su-47 Berkut OPFOR elite fighter
    VehicleMeshSet hind_meshes;        // AIX2 Mi-24 Hind OPFOR attack chopper + rotors
    VehicleMeshSet blackhawk_meshes;   // TC2 UH-60 Black Hawk + rotors
    VehicleMeshSet mobile_aa_meshes;   // TC2/AIX2 Mobile AA / SAM launcher
    VehicleMeshSet boat_meshes;        // Sprint 17: TC2/AIX2 Naval Patrol Boat / RIB
    VehicleMeshSet opfor_tank_meshes;       // OPFOR Tank (e.g., TC T-90)
    VehicleMeshSet opfor_jeep_meshes;       // OPFOR Jeep / light utility
    VehicleMeshSet lav_meshes;              // US/NATO Wheeled IFV (e.g., TC LAV-25)
    VehicleMeshSet opfor_ifv_meshes;        // OPFOR Tracked/Wheeled IFV (e.g., TC BMP-2)
    VehicleMeshSet opfor_blackhawk_meshes;  // OPFOR Transport Helicopter (e.g., TC Ka-60 Kasatka)
    VehicleMeshSet opfor_boat_meshes;       // OPFOR Naval Patrol Boat / RHIB variant
    VehicleMeshSet f35b_meshes;             // R1.1 (B2K): US F-35B STOVL fighter
    VehicleMeshSet btr90_meshes;            // R1.1 (B2K): OPFOR BTR-90 wheeled APC/IFV
    VehicleMeshSet dpv_meshes;              // R1.1 (B2K): Desert Patrol Vehicle / Growler buggy
    VehicleMeshSet opfor_attack_jet_meshes; // M5a F11: OPFOR Su-25TM attack jet
    VehicleMeshSet opfor_mobile_aa_meshes;  // M5a F11: OPFOR 9K22 Tunguska-M Mobile AA
    VehicleMeshSet scout_heli_meshes;       // M5a F11: US AH-6J Little Bird scout helicopter
    VehicleMeshSet opfor_scout_heli_meshes; // M5a F11: OPFOR Z-11W scout helicopter
    VehicleMeshSet vdv_buggy_meshes;        // M5a F11: OPFOR VDV Buggy
    VehicleMeshSet aav_meshes;              // M5a F11: US AAV-7A1 Amphibious Assault Vehicle
    VehicleMeshSet growler_meshes;          // M5a F11: US Growler ITV light tactical buggy
    VehicleMeshSet tow_meshes, kornet_meshes; // the launchers on tripods of TC's own maps

    int32_t soldier_mesh_id = -1; // optional real TC2 .skinnedmesh; -1 = renderer articulated soldier
    int32_t parachute_mesh_id = -1; // Sprint 10: real TC2 parachute canopy mesh index in LoadedLevel::meshes
    LoadedMesh soldier_mesh_t1;   // Real US soldier .skinnedmesh with diffuse texture (Assault var 0)
    LoadedMesh soldier_mesh_t2;   // Real MEC/OPFOR soldier .skinnedmesh with diffuse texture (Assault var 0)
    // M3 F6: Full US & RU 4-class (Assault/Engineer/Support/Recon) x 3 head/headgear/rig variant skinned meshes (up to 24)
    std::vector<LoadedMesh> soldier_variant_meshes;
    int32_t soldier_variant_map[2][4][3] = {
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } },
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } }
    };
    int32_t soldier_camo_tex_ids[2][19] = {
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 },
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }
    };
    const LoadedMesh* resolve_soldier_variant_mesh(uint8_t team, TcSoldierClass cls, uint8_t sub_variant) const {
        const size_t t = (team == 2) ? 1u : 0u;
        const size_t c = std::min<size_t>(static_cast<size_t>(cls), 3u);
        const size_t v = static_cast<size_t>(sub_variant % 3u);
        int32_t idx = soldier_variant_map[t][c][v];
        if (idx < 0 || static_cast<size_t>(idx) >= soldier_variant_meshes.size()) {
            idx = soldier_variant_map[t][c][0];
        }
        if (idx < 0 || static_cast<size_t>(idx) >= soldier_variant_meshes.size()) {
            idx = soldier_variant_map[t][0][0];
        }
        if (idx >= 0 && static_cast<size_t>(idx) < soldier_variant_meshes.size() && soldier_variant_meshes[static_cast<size_t>(idx)].valid()) {
            return &soldier_variant_meshes[static_cast<size_t>(idx)];
        }
        return (team == 2 && soldier_mesh_t2.valid()) ? &soldier_mesh_t2 : (soldier_mesh_t1.valid() ? &soldier_mesh_t1 : nullptr);
    }
    LoadedMesh fp_weapon_meshes[static_cast<size_t>(KitId::Count)];    // Real TC2/TC 1P weapon mesh per kit (with default optic)
    LoadedMesh tp_weapon_meshes_t1[static_cast<size_t>(KitId::Count)]; // Sprint 23: Kit-accurate 3P weapons for US/Team 1 bots
    LoadedMesh tp_weapon_meshes_t2[static_cast<size_t>(KitId::Count)]; // Sprint 23: Kit-accurate 3P weapons for OPFOR/Team 2 bots

    // Sprint 64: Dynamic 1P Weapon Base Meshes, Optics, Attachments, Sidearm & Class Gadgets
    LoadedMesh fp_sidearm_mesh;                                             // Real TC M9 pistol (1P)
    LoadedMesh tp_sidearm_mesh;                                             // F-R3a: Real TC M9 pistol (3P)
    std::vector<LoadedMesh> extra_weapon_meshes;                            // R1.1: Additional B2K/CQ TC weapon meshes (40 entries: 20x 1P+3P)
    // M4 F8/F9/F10: 1P gloved arms + ANT-remapped unshifted 1P weapons, gadgets, and extra B2K+CQ weapons
    LoadedMesh fp_arms_mesh_t1;                                             // US 1P gloved arms (arms1p_bareglove03, venice1pske01)
    LoadedMesh fp_arms_mesh_t2;                                             // RU 1P gloved arms (arms1p_rus, venice1pske01)
    int32_t fp_arms_camo_tex_ids_t2[19] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };
    std::vector<PeoplePaint> people_paints;                                 // TC maps: SubMesh::wear
    // The player's arms are one mesh for all classes, SubMesh::wear of theirs counts from here (side, TcSoldierClass)
    int32_t fp_arms_paints[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };
    LoadedMesh fp_weapon_ant_meshes[static_cast<size_t>(KitId::Count)];     // ANT-ready kit default 1P weapons (remapped to venice1pske01)
    LoadedMesh fp_sidearm_ant_mesh;                                         // ANT-ready M9 1P sidearm (no static piecewise shifts)
    LoadedMesh fp_gadget_ant_meshes[static_cast<size_t>(KitGadgetId::Count)]; // ANT-ready 1P kit gadgets (no static repairtool rot)
    LoadedMesh fp_grenade_ant_mesh;                                         // ANT-ready M67 1P grenade mesh (shared fallback for SmokeGrenade)
    std::vector<LoadedMesh> extra_weapon_ant_meshes;                        // ANT-ready 1P B2K+CQ weapons (indexed parallel to extra_weapon_meshes where 1P)
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_1p_idx; // PrimaryWeaponId -> index into extra_weapon_meshes / extra_weapon_ant_meshes
    std::shared_ptr<const CarriedSet> tc_carried; // third-person models of everything TC's classes carry, TC maps only
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_3p_idx; // PrimaryWeaponId -> index into extra_weapon_meshes for 3P world/shadow mesh
    WeaponMountAnchors fp_ant_mount_anchors[static_cast<size_t>(KitId::Count)]{}; // Wep_Root 1:1 meter rail/barrel/underbarrel anchors
    WeaponMountAnchors extra_weapon_ant_anchors[static_cast<size_t>(PrimaryWeaponId::Count)]{}; // Wep_Root 1:1 meter anchors per PrimaryWeaponId
    LoadedMesh fp_base_weapon_meshes[static_cast<size_t>(KitId::Count)];    // Clean 1P base rifles WITHOUT baked-in optics
    LoadedMesh fp_optic_meshes[kOpticSlots];       // Indexed by OpticAttachment: 0=Iron(empty), 1=EOTech, 2=RX01, 3=Kobra, 4=M145, 5=ACOG, 6=8xScope
    LoadedMesh fp_barrel_meshes[kBarrelSlots];      // Indexed by BarrelAttachment: 0=Standard(empty), 1=Suppressor, 2=HeavyBarrel/FlashSupp
    LoadedMesh fp_underbarrel_meshes[kUnderbarrelSlots]; // Indexed by UnderbarrelAttachment: 0=None(empty), 1=Foregrip, 2=LaserSight, 3=Bipod
    LoadedMesh gadget_meshes[static_cast<size_t>(KitGadgetId::Count)];        // Indexed by KitGadgetId
    IndexTable<static_cast<size_t>(KitGadgetId::Count)> gadget_mesh_ids; // Registered indices in LoadedLevel::meshes
    WeaponMountAnchors fp_mount_anchors[static_cast<size_t>(KitId::Count)]{}; // F-R3b / F-R5: Unified 1P attachment & emitter anchors per kit

    std::vector<ControlPointDef> control_points;
    std::vector<VehicleSpawnDef> vehicle_spawns;
    std::vector<VehicleSpawnDef> boat_spawns; // not among those above; TC's rules on a map of TC2 take them as well
    std::vector<LadderZone> ladders;
    DestructionLabInfo destruction_lab; // Sprint 63: 3-Bay Side-by-Side Destruction Proving Ground
    DestructionData destruction;        // TC maps: what every object is made of and how it breaks

    // Sprint 64: Full-Map Hybrid Building Architecture & TC Micro-Destructible Cover Props
    std::vector<MapRuinSwapPair> map_ruin_swaps;
    std::vector<MapWallBreachBuilding> map_breach_buildings;
    std::vector<uint32_t> map_destructible_props;
    std::vector<int32_t> tc_foliage_mesh_ids;
    std::vector<int32_t> tc_prop_mesh_ids;
    std::vector<int32_t> tc_arch_mesh_ids; // R1.1: TC Middle Eastern / Close Quarters architecture & interior props

    // Logical keys: "stealth_heli_rotor", "rifle", "mg", "rocket", "sniper",
    // "explosion", "hitmarker", "interceptor_turbo", "stealth_heli_cannon"
    std::unordered_map<std::string, WavSoundData> wav_sounds;

    // Sprint 5: Raw .ogg Vorbis bytes from TC2/AIX2 ZIPs keyed by logical name:
    // "music_menu", "music_loading", "radio_flag_captured", "radio_flag_lost",
    // "radio_enemy_spotted", "radio_victory", "radio_defeat", "radio_artillery"
    std::unordered_map<std::string, std::vector<uint8_t>> ogg_sounds;

    // Wave B R3: TC level tunnel lights, minimap bounds, and RGBA8 UI texture overrides
    std::vector<StaticPointLightDef> static_lights;
    std::vector<LampLink> lamp_links; // sorted by placement
    std::shared_ptr<const TcLookData> tc_look;
    std::shared_ptr<const TcGraphData> tc_graphs; // its materials (tc_graph_data.h)
    std::shared_ptr<const struct TcFxData> tc_fx;
    std::shared_ptr<const struct TcLogicData> tc_logic; // what starts and stops some of them (tc_logic_data.h)
    MinimapWorldBounds minimap_bounds{};
    TextureData minimap_override{};
    TextureData loading_bg_override{};

    std::string load_summary;
};

// All of them, always in the same order: a server says by number which one a vehicle has
inline std::array<const VehicleMeshSet*, 32> VehicleMeshSets(const LoadedLevel& l) {
    return { &l.stealth_heli_meshes, &l.interceptor_meshes, &l.ateam_van_meshes, &l.tank_meshes, &l.jeep_meshes, &l.jet_meshes, &l.opfor_jet_meshes,
             &l.attack_heli_meshes, &l.a10_meshes, &l.su47_meshes, &l.hind_meshes, &l.blackhawk_meshes, &l.mobile_aa_meshes, &l.boat_meshes,
             &l.opfor_tank_meshes, &l.opfor_jeep_meshes, &l.lav_meshes, &l.opfor_ifv_meshes, &l.opfor_blackhawk_meshes, &l.opfor_boat_meshes,
             &l.f35b_meshes, &l.btr90_meshes, &l.dpv_meshes, &l.opfor_attack_jet_meshes, &l.opfor_mobile_aa_meshes, &l.scout_heli_meshes,
             &l.opfor_scout_heli_meshes, &l.vdv_buggy_meshes, &l.aav_meshes, &l.growler_meshes, &l.tow_meshes, &l.kornet_meshes };
}

inline bool PlaysTcRules(const LoadedLevel& level) { return level.tc_rules || IsTcMap(level.mod_name, level.map_name); }

// Which objects of a TC map belong to a game mode; in Rush the park entrance falls together with the first base.
inline uint8_t TcModeBit(GameMode mode, uint32_t stage = 0u) {
    switch (mode) {
    case GameMode::Rush: return stage == 0u ? kModeBitRush : kModeBitRushLater;
    case GameMode::SquadRush: return kModeBitSquadRush;
    case GameMode::TeamDeathmatch: return kModeBitTeamDeathmatch;
    case GameMode::SquadDeathmatch: return kModeBitSquadDeathmatch;
    case GameMode::Domination: return kModeBitDomination;
    case GameMode::GunMaster: return kModeBitGunMaster;
    default: return kModeBitConquest;
    }
}

// Pieces of every placement that cannot be seen when the map starts
inline std::vector<uint64_t> InitialPieceMasks(const LoadedLevel& level) {
    std::vector<uint64_t> masks(level.static_placements.size(), 0ull);
    for (size_t i = 0u; i < masks.size(); ++i) {
        const StaticPlacement& sp = level.static_placements[i];
        if (sp.start_hidden) masks[i] = kAllPiecesHidden;
        else if (sp.destruct_type >= 0 && static_cast<size_t>(sp.destruct_type) < level.destruction.types.size()) {
            masks[i] = level.destruction.types[static_cast<size_t>(sp.destruct_type)].hidden;
        }
    }
    return masks;
}

// The objects of a level that move by themselves, all where they are when the map starts
inline LevelMovers InitialMovers(const LoadedLevel& level, bool scenery) {
    LevelMovers movers;
    movers.Reset(level.sequences, scenery, [&](uint32_t p) { return level.static_placements[p].transform; });
    for (uint32_t p = 0u; scenery && p < static_cast<uint32_t>(level.static_placements.size()); ++p) { // cars, see RenderFrameData::sunken
        const StaticPlacement& sp = level.static_placements[p];
        if (sp.destruct_type >= 0 && !level.destruction.types[static_cast<size_t>(sp.destruct_type)].sinks.empty()) movers.Stand(p, sp.transform);
    }
    return movers;
}

// ============================================================================
// GPU-Ready Per-Frame Render Instance Structs
// ============================================================================

// Bit packing for SoldierInstance::team_and_flags:
//   bits  0..1  : team (1 = Team 1 US/AIX, 2 = Team 2 MEC/OpFor)
//   bits  2..3  : what is in the soldier's hands (see soldier_held_item: 0=own gun, 1=pistol, 2=rocket launcher, 3=knife)
//   bit   4     : firing / muzzle flash active
//   bit   5     : hit_flash active
//   bit   6     : dead / dying
//   bit   7     : if alive: crouched; if dead: was_prone_death (1 = killed while prone!)
//   bits  8..11 : if alive: squad_low & 0x0F (low 4 bits of squad id)
//                 if dead : Sprint 56 TC directional death telemetry:
//                   bits  8..10 (3 bits): death_dir_mode (0=FallBack, 1=FallFwd, 2=CrumpleLeft,
//                                         3=CrumpleRight, 4=HeadshotDrop, 5=ProneFlipBack,
//                                         6=ProneRollSide, 7=Explosive3DRagdoll)
//                   bit  11             : death_side_sign (0 = +roll, 1 = -roll)
//   bits 12..14 : kit_id (0=Assault, 1=Support, 2=AntiTank, 3=Sniper, 4=Medic; matches KitId)
//   bit  15     : swimming (1 = chest-deep swimming in deep water, 0 = on land / wading)
//   bits 16..23 : if dead (bit 6 == 1): death_progress (0..255 -> 0.0..1.0 fall-over)
//                 if alive (bit 6 == 0): Sprint 24 humanistic posture & weapon-handling telemetry:
//                   bit  16     (0x10000u): prone (1 = full prone sniping/MG/suppressed)
//                   bit  17     (0x20000u): aiming (1 = combat aiming/firing down-range, 0 = patrol/walk high-ready)
//                   bits 18..20 (3 bits)  : strafe_code (3 = neutral, 0..2 = left, 4..6 = right -> clamp((code-3)/3.0f, -1, 1))
//                   bits 21..23 (3 bits)  : aim_blend_3bit (0 = full patrol High-Ready barrel UP, 7 = full level shouldered Aim)
//   bits 24..31 : if alive: speed_norm (0..255 -> 0.0=idle .. 1.0=sprint)
//                 if dead : where an explosion threw the body (see soldier_throw_code; 0 = it was not thrown)
inline uint32_t pack_soldier_flags(
    uint32_t team,
    uint32_t weapon_type,
    bool firing,
    bool hit_flash,
    bool dead,
    bool crouched,
    uint32_t squad_low,
    float death_progress_01,
    float speed_norm_01,
    uint32_t kit_id = 0xFFu,
    bool swimming = false,
    bool prone = false,
    bool aiming = false,
    float strafe_norm = 0.0f,
    float aim_blend_01 = 1.0f,
    uint32_t death_dir_mode = 0u,
    bool death_side_neg = false)
{
    uint32_t bits16_23 = 0u;
    uint32_t bit7_val = crouched ? 1u : 0u;
    uint32_t bits8_11 = squad_low & 0x0Fu;
    if (dead) {
        bits16_23 = static_cast<uint32_t>(clamp_val(death_progress_01, 0.0f, 1.0f) * 255.0f + 0.5f) & 0xFFu;
        bit7_val = prone ? 1u : 0u;
        bits8_11 = (death_dir_mode & 0x07u) | (death_side_neg ? 0x08u : 0x00u);
    } else {
        uint32_t strafe_code = static_cast<uint32_t>(
            clamp_val(strafe_norm, -1.0f, 1.0f) * 3.0f + 3.0f + 0.5f);
        if (strafe_code > 6u) strafe_code = 6u;
        uint32_t aim_3b = static_cast<uint32_t>(
            clamp_val(aim_blend_01, 0.0f, 1.0f) * 7.0f + 0.5f);
        if (aim_3b > 7u) aim_3b = 7u;
        bits16_23 = (prone ? 1u : 0u) |
                    (aiming ? (1u << 1) : 0u) |
                    ((strafe_code & 0x07u) << 2) |
                    ((aim_3b & 0x07u) << 5);
    }
    uint32_t sp = static_cast<uint32_t>(clamp_val(speed_norm_01, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t resolved_kit = (kit_id < static_cast<uint32_t>(KitId::Count)) ? kit_id : (weapon_type & 0x3u);
    return (team & 0x3u) |
           ((weapon_type & 0x3u) << 2) |
           (firing ? (1u << 4) : 0u) |
           (hit_flash ? (1u << 5) : 0u) |
           (dead ? (1u << 6) : 0u) |
           (bit7_val << 7) |
           ((bits8_11 & 0x0Fu) << 8) |
           ((resolved_kit & 0x07u) << 12) |
           (swimming ? (1u << 15) : 0u) |
           ((bits16_23 & 0xFFu) << 16) |
           ((sp & 0xFFu) << 24);
}

// Sprint 56: TC Directional Death Mode constants (encoded in bits 8..10 when dead == true)
inline constexpr uint32_t kDeathModeFallBackwards    = 0u; // Shot from front -> snaps back onto back
inline constexpr uint32_t kDeathModeFallForward      = 1u; // Shot from behind -> pitches face-down
inline constexpr uint32_t kDeathModeCrumpleLeft      = 2u; // Shot from right flank -> crumples left
inline constexpr uint32_t kDeathModeCrumpleRight     = 3u; // Shot from left flank -> crumples right
inline constexpr uint32_t kDeathModeHeadshotCollapse = 4u; // Headshot -> instant neck-snap knee-buckle
inline constexpr uint32_t kDeathModeProneFlipBack    = 5u; // Killed while prone (front/above) -> flips 180 deg onto back!
inline constexpr uint32_t kDeathModeProneRollSide    = 6u; // Killed while prone (flank) -> violently rolls sideways!
inline constexpr uint32_t kDeathModeExplosiveRagdoll = 7u; // Explosion / blast push -> full 3D pitch+roll ragdoll!

// Which way an explosion sent a dead soldier, as pack_soldier_flags takes it instead of a speed. Joined players only hear
// where the body is; with this they can work out the same fall for themselves.
inline float soldier_throw_code(float heading_rad) {
    constexpr float kFull = 6.28318531f;
    const float turns = heading_rad / kFull;
    return (1.0f + std::floor((turns - std::floor(turns)) * 254.0f + 0.5f)) / 255.0f;
}
inline bool unpack_soldier_throw(uint32_t team_and_flags, float& heading_rad) {
    if ((team_and_flags & (1u << 6)) == 0u || (team_and_flags >> 24) == 0u) return false;
    heading_rad = static_cast<float>((team_and_flags >> 24) - 1u) * (6.28318531f / 254.0f);
    return true;
}

inline uint32_t unpack_soldier_death_mode(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) == 0u) return 0u;
    return (team_and_flags >> 8) & 0x07u;
}

inline bool unpack_soldier_was_prone_death(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) == 0u) return false;
    return (team_and_flags & (1u << 7)) != 0u;
}

// Sprint 56: Computes authentic Turncoat directional death mode from victim yaw, stance & hit origin!
//   - Shot from front  -> FallBackwards (0)
//   - Shot from behind -> FallForward (1)
//   - Shot from flank  -> CrumpleLeft (2) / CrumpleRight (3)
//   - Headshot         -> HeadshotCollapse (4)
//   - Killed while PRONE -> ProneFlipBack 180 deg onto back (5) or ProneRollSide away from flank shot (6)!
//   - Explosion / Blast -> ExplosiveRagdoll (7)
inline uint32_t compute_tc_death_mode(
    float victim_yaw,
    bool was_prone,
    bool was_headshot,
    bool is_explosive,
    const Vec3& hit_from_pos,
    const Vec3& victim_pos,
    bool& out_side_neg)
{
    const Vec3 fwd{ std::sin(victim_yaw), 0.0f, std::cos(victim_yaw) };
    const Vec3 rgt{ std::cos(victim_yaw), 0.0f, -std::sin(victim_yaw) };
    Vec3 to_att{ hit_from_pos.x - victim_pos.x, 0.0f, hit_from_pos.z - victim_pos.z };
    const float hlen = std::sqrt(to_att.x * to_att.x + to_att.z * to_att.z);
    if (hlen > 1e-3f) {
        to_att.x /= hlen;
        to_att.z /= hlen;
    } else {
        to_att = fwd; // Default front impact
    }
    const float dot_fwd = to_att.x * fwd.x + to_att.z * fwd.z;
    const float dot_rgt = to_att.x * rgt.x + to_att.z * rgt.z;
    out_side_neg = (dot_rgt > 0.0f);

    if (is_explosive) return kDeathModeExplosiveRagdoll;
    if (was_prone) {
        if (std::abs(dot_rgt) > 0.65f) {
            return kDeathModeProneRollSide;
        }
        return kDeathModeProneFlipBack;
    }
    if (was_headshot) return kDeathModeHeadshotCollapse;
    if (dot_fwd > 0.35f)  return kDeathModeFallBackwards;
    if (dot_fwd < -0.35f) return kDeathModeFallForward;
    return (dot_rgt >= 0.0f) ? kDeathModeCrumpleLeft : kDeathModeCrumpleRight;
}

inline uint32_t unpack_soldier_kit(uint32_t team_and_flags) {
    uint32_t k = (team_and_flags >> 12) & 0x07u;
    return (k < static_cast<uint32_t>(KitId::Count)) ? k : ((team_and_flags >> 2) & 0x03u);
}

// What a soldier visibly has in hand: 0 = the gun of its kit, 1 = pistol, 2 = rocket launcher, 3 = knife, which comes out
// only for the slash itself. Other gear has no third-person pose, so the gun stays up.
inline uint32_t soldier_held_item(KitId kit, KitEquipSlot slot, float slash_age_s = 99.0f, bool prone = false) {
    if (slot == KitEquipSlot::Sidearm) return 1u;
    if (slot == KitEquipSlot::Gadget1 && kit == KitId::AntiTank) return 2u;
    if (slot == KitEquipSlot::Knife && slash_age_s < (prone ? 0.62f : 0.90f)) return 3u;
    return 0u;
}

inline uint32_t unpack_soldier_held_item(uint32_t team_and_flags) {
    return (team_and_flags >> 2) & 3u;
}

inline bool unpack_soldier_swimming(uint32_t team_and_flags) {
    return (team_and_flags & (1u << 15)) != 0u;
}

inline bool unpack_soldier_prone(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) != 0u) return false;
    return (team_and_flags & (1u << 16)) != 0u;
}

inline bool unpack_soldier_aiming(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) != 0u) return false;
    return (team_and_flags & (1u << 17)) != 0u;
}

inline float unpack_soldier_strafe_norm(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) != 0u) return 0.0f;
    int32_t code = static_cast<int32_t>((team_and_flags >> 18) & 0x07u);
    return clamp_val(static_cast<float>(code - 3) / 3.0f, -1.0f, 1.0f);
}

// How a soldier's legs go. TC has loops for walking, running and sprinting in four directions and mixes those next to what is
// asked for; the pose and the length of a step both go by this, so the feet stay where they are put down.
struct SoldierGait {
    struct Step {               // two movements side by side, and how much of the second one: together they go exactly where the soldier goes
        uint8_t a = 0u, b = 0u;
        float share = 0.0f, metres = 1.0f;
    };
    Step walk, run;             // of eight directions, clockwise from straight ahead (crawling: of four); `walk` also crouched and crawling
    float runs = 0.0f;          // 0 = walking, 1 = running (standing only)
    float sprints = 0.0f;
    float stretch = 1.0f;       // how much longer the steps are than in the recording
    float stride = 1.0f;        // m covered by one full left + right step
};

inline SoldierGait soldier_gait(uint32_t stance, float speed_mps, float forward_dot, float right_dot) {
    // Metres per loop of Turncoat's own movements (assets/animations/soldier_moves.tcmove), in steps of 45 degrees to the right
    constexpr float kWalk[8] = { 1.47f, 1.02f, 1.08f, 1.16f, 1.12f, 1.21f, 0.74f, 0.96f }, kRun[8] = { 2.14f, 2.10f, 1.37f, 1.60f, 1.18f, 1.62f, 1.19f, 1.94f };
    constexpr float kSneak[8] = { 1.19f, 1.45f, 0.81f, 1.08f, 0.92f, 0.97f, 1.04f, 1.25f }, kCrawl[4] = { 0.99f, 0.85f, 0.71f, 0.86f }, kSprint = 3.09f;
    const auto eased = [](float x) { x = clamp_val(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    const float len = std::sqrt(forward_dot * forward_dot + right_dot * right_dot);
    const float ahead = len > 1e-3f ? forward_dot / len : 1.0f;
    float way = len > 1e-3f ? std::atan2(right_dot, forward_dot) : 0.0f;
    if (way < 0.0f) way += 6.2831853f;
    const auto step = [&](const float* metres, uint8_t of) {
        SoldierGait::Step s;
        const float each = 6.2831853f / static_cast<float>(of), at = way / each;
        s.a = static_cast<uint8_t>(static_cast<uint32_t>(at) % of);
        s.b = static_cast<uint8_t>((s.a + 1u) % of);
        const float past = (at - std::floor(at)) * each, to = each - past;
        const float x = metres[s.a] * std::sin(past), y = metres[s.b] * std::sin(to);
        s.share = x + y > 1e-5f ? x / (x + y) : 0.0f;
        s.metres = (1.0f - s.share) * metres[s.a] * std::cos(past) + s.share * metres[s.b] * std::cos(to);
        return s;
    };
    SoldierGait g;
    if (stance != 0u) {
        g.walk = stance == 2u ? step(kCrawl, 4u) : step(kSneak, 8u);
        g.stretch = stance == 2u ? 1.0f : clamp_val(speed_mps / (1.25f * g.walk.metres), 1.0f, 1.22f);
        g.stride = g.walk.metres * g.stretch;
        return g;
    }
    const float slow = 1.0f - std::max(0.0f, ahead);        // nobody runs as fast sideways
    const float from = 2.4f - 0.7f * slow, to = 3.4f - 1.0f * slow;
    g.runs = eased((speed_mps - from) / (to - from));
    g.sprints = eased((speed_mps - 4.6f) / 0.8f) * eased((ahead - 0.45f) / 0.3f);
    g.walk = step(kWalk, 8u);
    g.run = step(kRun, 8u);
    const float metres = lerp(lerp(g.walk.metres, g.run.metres, g.runs), kSprint, g.sprints), often = lerp(lerp(1.05f, 1.50f, g.runs), 1.75f, g.sprints); // steps a second one would like to take
    g.stretch = clamp_val(speed_mps / (often * metres), 1.0f, 1.25f);
    g.stride = metres * g.stretch;
    return g;
}

inline float unpack_soldier_aim_blend(uint32_t team_and_flags) {
    if ((team_and_flags & (1u << 6)) != 0u) return 0.0f;
    uint32_t aim_3b = (team_and_flags >> 21) & 0x07u;
    return static_cast<float>(aim_3b) / 7.0f;
}

struct alignas(16) SoldierInstance {
    Vec3 pos;                   // World feet position
    float yaw = 0.0f;           // Radians around +Y (0 = +Z)
    uint32_t team_and_flags = 1;
    float anim_phase = 0.0f;    // Continuous run-cycle radians
    // Aim pitch (rad), or muzzle flash intensity while firing, or seconds into the slash while the knife is out;
    // when dead (bit 6) is set, encodes explosive ragdoll tumble angle in radians (0.0 = standard fall-over,
    // abs > 0.05 = airborne/tumbling 3D ragdoll).
    float pitch_or_muzzle = 0.0f;
    float hp_frac = 1.0f;       // [0..1]
};
static_assert(sizeof(SoldierInstance) == 32, "SoldierInstance must be 32 bytes");

struct alignas(16) TracerInstance {
    Vec3 start;
    float thickness = 0.08f;
    Vec3 end;
    float intensity = 3.5f;     // HDR emissive multiplier
    Vec4 color = {1.0f, 0.85f, 0.35f, 1.0f};
};
static_assert(sizeof(TracerInstance) == 48, "TracerInstance must be 48 bytes");

enum class ParticleType : uint32_t {
    MuzzleFlash = 0,
    ExplosionFire = 1,
    Smoke = 2,
    DirtPuff = 3,
    SparkBlood = 4,
    WaterSplash = 5,
    // A flame that shoots out of a muzzle: `pos` is there, color.xyz the way to its tip and color.w how much of it there is, size
    // its width, rotation the number of its shape, emissive 0 = a thin flame .. 1 = a blast. Only the picture has them (tc_gunfire.cpp)
    GunFlame = 6
};

struct alignas(16) ParticleInstance {
    Vec3 pos;
    float size = 1.0f;
    Vec4 color = {1.0f, 0.6f, 0.2f, 1.0f};
    float age_frac = 0.0f;      // [0..1]
    uint32_t type = 0;          // ParticleType
    float rotation = 0.0f;      // Radians
    float emissive = 1.0f;      // 0 = alpha smoke/dust, >0 = additive HDR glow
};
static_assert(sizeof(ParticleInstance) == 48, "ParticleInstance must be 48 bytes");

// The flash at the muzzle of a gun lasts three pictures, and no two look alike (tc_flash_hlsl.h). Sixteen whole turns on top of
// its `rotation` tell it from embers and the like, and the angle itself is the number of its shape: 1 .. 256, 0 = none. Before it
// is drawn one of a pistol gets 256 more, one of a machine gun 512: those of each kind of gun look different.
constexpr float kFlashMark = 16.0f * kTwoPi;
enum class FlashLook : uint32_t { Rifle = 0, Pistol = 1, Heavy = 2 };
inline uint32_t FlashShapeOf(const ParticleInstance& p) {
    if (p.type != static_cast<uint32_t>(ParticleType::MuzzleFlash) || p.rotation < kFlashMark - 1.0f) return 0u;
    return 1u + static_cast<uint32_t>(clamp_val((p.rotation - kFlashMark) / kTwoPi * 255.0f + 0.5f, 0.0f, 767.0f));
}
inline FlashLook FlashLookOf(uint32_t shape) { return shape == 0u ? FlashLook::Rifle : static_cast<FlashLook>((shape - 1u) / 256u); }
inline void SetFlashLook(ParticleInstance& p, FlashLook look) {
    const uint32_t shape = FlashShapeOf(p);
    if (shape != 0u) p.rotation = kFlashMark + static_cast<float>((shape - 1u) % 256u + 256u * static_cast<uint32_t>(look)) * (kTwoPi / 255.0f);
}
// Through the sights their own flash must not hide what they aim at. That of a machine gun is seen all around them (tc_gunfire.cpp)
inline void DimFlash(ParticleInstance& p) {
    const bool heavy = FlashLookOf(FlashShapeOf(p)) == FlashLook::Heavy;
    p.color.w *= 0.28f;
    p.emissive = std::min(p.emissive, heavy ? 2.2f : 1.25f);
    p.size = std::min(p.size, heavy ? 0.34f : 0.16f);
    if (!heavy) p.color = { std::min(p.color.x, 1.0f), std::min(p.color.y, 0.56f), std::min(p.color.z, 0.16f), p.color.w };
}
// How large it is, as a share of the largest one; the shaders count the same way (FlashSize in render/tc_flash_hlsl.h)
inline float FlashSizeOf(uint32_t shape) {
    const uint32_t n = shape % 8u;
    if (FlashLookOf(shape) == FlashLook::Pistol) return n < 3u ? 0.55f : n < 6u ? 0.75f : 1.0f;
    if (FlashLookOf(shape) == FlashLook::Heavy) return n < 4u ? 0.85f : 1.0f;
    return shape == 0u ? 1.0f : n < 1u ? 0.38f : n < 3u ? 0.50f : n < 5u ? 0.67f : n < 6u ? 0.85f : 1.0f;
}
// Some of them light up more around them than others, a small one less than a large one, and that of a machine gun most of all
inline float FlashGlowOf(uint32_t shape) {
    const float f = static_cast<float>(shape) * 0.6180340f;
    const float gun = FlashLookOf(shape) == FlashLook::Pistol ? 0.70f : FlashLookOf(shape) == FlashLook::Heavy ? 1.80f : 1.0f;
    return shape == 0u ? 1.0f : (0.80f + 0.40f * (f - std::floor(f))) * (0.55f + 0.45f * FlashSizeOf(shape)) * gun;
}

struct VehicleRenderState {
    int32_t vehicle_id = -1;
    VehicleKind kind = VehicleKind::Jeep;
    int32_t body_mesh_id = -1;
    int32_t main_rotor_mesh_id = -1;
    int32_t tail_rotor_mesh_id = -1;
    Vec3 main_rotor_offset = {0.0f, 2.2f, 0.2f};
    Vec3 tail_rotor_offset = {0.35f, 1.7f, -6.4f};
    Mat4 transform = Mat4::identity();
    Vec3 pos;
    float yaw = 0.0f;
    float rotor_angle = 0.0f;
    float speed = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    int32_t team = 0;
    bool player_occupied = false;
    bool turbo_active = false;
    bool is_wreck = false;      // Charred/burning wreck until respawn
    bool broke_up = false;      // ... which lies around in pieces (RenderFrameData::loose_meshes): nothing to draw here
    // Sprint 30: Progressive Vehicle Damage, Engine Fire & Wreck Telemetry
    float damage_frac = 0.0f;   // 0.0=healthy, 0.35..0.65=smoking/damaged, 0.65..0.99=critical on-fire, 1.0=burning wreck
    bool on_fire = false;       // true when critical (<35% HP) or burning wreck
    // Sprint 17: Independent Rotating Tank / Mobile AA Turret render state
    int32_t turret_mesh_id = -1;
    Vec3 turret_offset = {0.0f, 1.55f, 0.0f};
    float turret_yaw = 0.0f;
    float turret_pitch = 0.0f;
    // Sprint 59: Authentic Turncoat Vehicle Spotting state (3D Red-Orange Dorito + Minimap)
    bool spotted_for_player = false;
    float spotted_timer = 0.0f;
    std::string name;
    int32_t interior_mesh_id = -1;               // F-R3d: Optional separate 3P interior mesh (-1 if merged or none)
    uint32_t mounted_missile_mask = 0xFFFFFFFFu; // F-R4: Bit i (1<<pylon_index) = missile still mounted on pylon i
    uint8_t hardpoint_count = 0u;                // F-R4: Active hardpoint count (<= 32)
    uint32_t palette_offset = UINT32_MAX;        // M2: Index into RenderFrameData::skin_palettes (body)
    uint32_t prev_palette_offset = UINT32_MAX;   // M2: Index into RenderFrameData::prev_skin_palettes (body)
    uint32_t bone_count = 0u;
    bool has_skinning = false;
    // M5a F11: Per-part vehicle skinning palettes (turret+barrel independence, rotors, interior)
    uint32_t turret_palette_offset = UINT32_MAX;
    uint32_t turret_prev_palette_offset = UINT32_MAX;
    uint32_t turret_bone_count = 0u;
    bool turret_has_skinning = false;
    bool turret_barrel_skinned_independently = false; // When true, renderer rotates turret_xf by yaw ONLY (barrel bone handles pitch+recoil)
    uint32_t main_rotor_palette_offset = UINT32_MAX;
    uint32_t main_rotor_prev_palette_offset = UINT32_MAX;
    uint32_t main_rotor_bone_count = 0u;
    bool main_rotor_has_skinning = false;
    uint32_t tail_rotor_palette_offset = UINT32_MAX;
    uint32_t tail_rotor_prev_palette_offset = UINT32_MAX;
    uint32_t tail_rotor_bone_count = 0u;
    bool tail_rotor_has_skinning = false;
    uint32_t interior_palette_offset = UINT32_MAX;
    uint32_t interior_prev_palette_offset = UINT32_MAX;
    uint32_t interior_bone_count = 0u;
    bool interior_has_skinning = false;
    int16_t tc_no = -1;                         // by TC's rules: of TcWheelData::specs. `team` is 0 then while nobody sits in it
    uint8_t mesh_set = 0xFFu;                    // which of VehicleMeshSets it has, 0xFF = not known
    uint8_t spotted_by = 0u;                     // bit 0: the first side knows where it is, bit 1: the second one
    bool absent = false;                         // by TC's rules: none is there just now, and no wreck either
    std::array<uint16_t, 8> crew{ 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu }; // and who sits in it: soldiers, 0xFFFF = nobody
    std::array<float, 8> crew_yaw{}, crew_pitch{}; // where they look, in the world (radians)
    float recoil = 0.0f;                         // 1: its gun has just gone off
};

// Sprint 59: Turncoat 3D World-Space IFF & Spotting Marker (Friendlies, Squadmates & Spotted Enemy Doritos!)
struct WorldIffMarker {
    Vec3 world_pos{};          // Hover anchor directly above soldier head or vehicle roof
    float yaw = 0.0f;
    float dist_m = 0.0f;
    float hp_frac = 1.0f;      // [0..1]
    float spot_timer = 0.0f;   // Remaining spot duration (seconds)
    float spot_age = 0.0f;     // Seconds since freshly spotted (for TC pop-in pulse!)
    uint8_t team = 1u;         // 1 or 2
    uint8_t kit_id = 0u;       // KitId (0..4) for infantry class badge
    VehicleKind vehicle_kind = VehicleKind::Jeep;
    bool is_enemy = false;     // true = Spotted Enemy (TC Red-Orange Dorito!), false = Friendly
    bool is_squadmate = false; // true = Player's Squad (TC Bright Lime-Green!)
    bool is_vehicle = false;   // true = Vehicle marker
    bool los_visible = true;   // false = target ducked behind cover -> smooth TC dorito fade (no wallhacks!)
    bool is_spy = false;       // the spy of the player's side
    bool is_leader = false;    // of a squad
    uint8_t needs = 0u;        // a comrade badly needs: 1 a medic, 2 ammunition
    bool is_lab_banner = false; // Sprint 63: 3D world-space Destruction Proving Ground bay banner
    char tag[48] = "";         // Optional compact class/vehicle or bay label
    int32_t soldier = -1;      // Index in the army for infantry
    char name[kTcNameRoom] = ""; // Player or bot name, shown on TC maps
};

struct ControlPointState {
    Vec3 pos;
    float radius = 18.0f;
    int32_t owner_team = 0;
    float capture_progress = 0.0f; // -1.0 (Team 2) .. 0.0 (Neutral) .. +1.0 (Team 1)
    int32_t team1_count = 0;
    int32_t team2_count = 0;
    std::string name;
    bool unable_to_change_team = false; // Sprint 42: permanent / uncapturable base flag
};

// ============================================================================
// Audio Events, HUD State, Stats, Input, and RenderFrameData
// ============================================================================

enum class SoundEventType : uint32_t {
    RifleShot = 0,
    MgShot = 1,
    RocketLaunch = 2,
    SniperShot = 3,
    Explosion = 4,
    Hitmarker = 5,
    KillConfirm = 6,
    StealthHeliCannon = 7,
    InterceptorTurbo = 8,
    GrenadeThrow = 9,
    RadioCallout = 10,
    CustomSound = 11,
    PlayerHitImpact = 12,
    BulletWhiz = 13,
    HeadshotKill = 14,
    BodyFallThud = 15,
    MedicRevive = 16
};
using AudioEventType = SoundEventType;

// R1.5: Acoustic environment zone for XAudio2 environmental reverb submix
enum class AudioEnvZone : uint8_t {
    Open = 0,
    UrbanCanyon = 1,
    Interior = 2,
    Coast = 3
};

struct AudioEvent {
    SoundEventType type = SoundEventType::RifleShot;
    Vec3 pos;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool is_player = false;
    // Sprint 5 extensions (defaulted to keep 5-field aggregate initialization valid)
    std::string sound_name;              // Explicit sound or radio clip key (e.g. "radio_flag_captured")
    Vec3 velocity = {0.0f, 0.0f, 0.0f};  // Optional world velocity for 3D Doppler
    float max_dist = 350.0f;             // Spatial attenuation max distance (meters)
    bool is_radio = false;               // True => routed to dedicated non-overlapping radio channel
    // Wave A R4: 1:1 TC weapon/gadget audio routing metadata (defaulted for full aggregate compat)
    uint8_t primary_weapon_id = 0u;      // PrimaryWeaponId (0 = KitDefault); with gadget_id the gun this launcher hangs under
    uint8_t gadget_id = 0u;              // KitGadgetId (0 = None)
    uint8_t silenced = 0u;               // 1 = suppressed weapon shot
    uint8_t is_reload_empty = 0u;        // 1 = empty reload, 0 = tactical reload
    uint8_t team = 0u;                   // 0 = unspecified/use player_team, 1 = US, 2 = OPFOR/RU
    uint8_t barrel = 0u;                 // BarrelAttachment on the gun that fired (0 = standard)
    uint8_t tc_surface = 0xFFu;         // TcSurface under a boot, a body or a grenade, 0xFF = unknown
    uint8_t sidearm_id = 0u;             // SidearmId, when gadget_id says that it is a pistol (0 = the one of the side)
    uint32_t owner = 0xFFFFFFFFu;        // on a server with several people: whose own sound this is, for them is_player
};

// ============================================================================
// Sprint 6: Squad Orders, Commander (Artillery / UAV), Zombie Horde & Commo-Rose
// ============================================================================

enum class SquadOrderType : uint8_t {
    None = 0,
    AttackFlag = 1,
    DefendFlag = 2,
    FollowMe = 3
};

struct SquadOrderState {
    SquadOrderType type = SquadOrderType::None;
    Vec3 target_pos = {0.0f, 0.0f, 0.0f};
    int32_t target_cp_idx = -1;
    char target_name[32] = "";
    uint32_t obeying_count = 0;
    float banner_timer = 0.0f;
};

struct CommanderState {
    float arty_cooldown = 0.0f;
    float arty_max_cooldown = 30.0f;
    bool arty_active = false;
    Vec3 arty_target = {0.0f, 0.0f, 0.0f};
    float arty_remaining = 0.0f;
    float uav_cooldown = 0.0f;
    float uav_max_cooldown = 25.0f;
    bool uav_active = false;
    Vec3 uav_center = {0.0f, 0.0f, 0.0f};
    float uav_radius = 220.0f;
    float uav_remaining = 0.0f;
};

struct HordeState {
    bool active = false;
    uint32_t wave_number = 1;
    uint32_t wave_enemies_remaining = 0;
    uint32_t wave_total_enemies = 0;
    float wave_banner_timer = 0.0f;
};

struct CommoRoseResult {
    bool close_requested = false;
    SquadOrderType order = SquadOrderType::None;
    bool call_arty = false;
    bool call_uav = false;
    bool request_gadget = false;
};

// ============================================================================
// Sprint 7: Flight HUD Telemetry & Hardware Force Feedback State
// ============================================================================

struct FlightHudTelemetry {
    bool active = false;
    bool is_jet = false;
    float pitch_rad = 0.0f;
    float roll_rad = 0.0f;
    float heading_deg = 0.0f;
    float airspeed_kts = 0.0f;
    float altitude_m = 0.0f;
    float climb_rate_mps = 0.0f;
    float throttle_pct = 0.0f;
    float g_load = 1.0f;
    bool stall_warning = false;
    bool flares_ready = true;
    float flares_cooldown = 0.0f;
    bool missile_locked = false;
    Vec3 lock_world_pos = {0.0f, 0.0f, 0.0f};
    char lock_target_name[32] = "";
    bool ffb_connected = false;
    bool flight_stick_active = false; // true = Full 6-DOF Stick Dynamics, false = Auto-Stable Mouse/KB
    char stick_name[48] = "";

    // Sprint 8: Live 3D-projected reticle world positions & stick deflection telemetry
    Vec3 nose_aim_world_pos = {0.0f, 0.0f, 0.0f};    // aircraft nose boresight 400m ahead
    bool nose_aim_valid = false;
    Vec3 velocity_world_pos = {0.0f, 0.0f, 0.0f};    // Flight Path Marker / Velocity Vector 400m along vel
    bool velocity_valid = false;
    Vec3 ccip_world_pos = {0.0f, 0.0f, 0.0f};        // Ballistic CCIP ground/rocket/bomb impact point
    bool ccip_valid = false;
    Vec3 lead_pipper_world_pos = {0.0f, 0.0f, 0.0f}; // Air-to-air lead-computing gun pipper on locked target
    bool lead_pipper_valid = false;
    float stick_x = 0.0f;                            // live stick roll (-1..+1)
    float stick_y = 0.0f;                            // live stick pitch (-1..+1)
    float stick_rz = 0.0f;                           // live twist rudder (-1..+1)
    float aoa_deg = 0.0f;                            // angle of attack (degrees)

    // Sprint 12: RWR (Radar Warning Receiver) & Incoming Missile Threat Telemetry
    bool rwr_lock_warning = false;        // enemy radar acquiring / holding lock on player!
    bool rwr_missile_inbound = false;     // enemy heat-seeking/SAM missile actively chasing player!
    float rwr_threat_bearing_rad = 0.0f;  // relative angle to nearest lock/missile (0 = ahead, +pi/2 = right, pi = behind)
    float rwr_missile_dist_m = 0.0f;      // distance in meters to closest inbound enemy missile
    uint32_t rwr_threat_count = 0;        // number of enemy missiles currently chasing player
    float flare_spoof_banner_timer = 0.0f;// flashes "MISSILE SPOOFED BY FLARES!" for 2.5s when a flare decoys a missile!
    bool is_a10 = false;                  // true when flying A-10 Warthog (shows GAU-8 30MM HUD badge!)
    bool warnings_only = false;           // Joined client: the warning flags are live, the instruments are not
};

struct ForceFeedbackState {
    bool active = false;
    bool is_jet = false;
    bool is_heli = false;
    float spring_gain = 0.35f;   // 0..1 aerodynamic centering spring
    float damper_gain = 0.25f;   // 0..1 hydraulic stick damping
    float buffet_mag = 0.0f;     // 0..1 rotor hum / stall buffet / high-G shudder
    float buffet_freq_hz = 16.0f;
    float recoil_kick = 0.0f;    // 0..1 cannon / missile kick
    float jolt_x = 0.0f;         // -1..+1 explosion/flak/touchdown directional jolt
    float jolt_y = 0.0f;
};

// ============================================================================
// Sprint 22: Tactical AI Inspector & Minimap Danger Heatmap Snapshot (POD)
// ============================================================================

struct TacticalAiHudSnapshot {
    bool show_ai_inspector = false;
    uint8_t heatmap_danger[32 * 32] = {};   // 0..255 combined live turncoat danger density (row=Z, col=X matching minimap)
    uint8_t heatmap_friendly[32 * 32] = {}; // 0..255 optional local force ratio / friendly presence
    char t1_strategy[64] = {};              // e.g. "FLANK + AIR ASSAULT"
    char t2_strategy[64] = {};              // e.g. "COUNTER-AIR + BREACH"
    char ace_bfm_status[64] = {};           // e.g. "SU-47: DEF BREAK | F/A-18: LEAD"
    uint16_t squads_assault = 0;
    uint16_t squads_flank = 0;
    uint16_t squads_defend = 0;
    uint16_t squads_breach = 0;
    uint16_t squads_overwatch = 0;
    uint16_t active_air_assaults = 0;
    float rl_flank_weight = 1.0f;
    float rl_breach_weight = 1.0f;
    float rl_air_weight = 1.0f;
    float rl_aa_weight = 1.0f;
    uint32_t rl_adaptations = 0;
};

// ============================================================================
// Sprint 27: TC Kill Score Ticker Event (POD)
// ============================================================================

struct TcScoreEvent {
    char label[48] = {};    // e.g. "ENEMY KILLED", "HEADSHOT BONUS", "VEHICLE DESTROYED"
    int32_t points = 100;   // e.g. 100, 50, 150
    float age_sec = 0.0f;   // 0.0 .. 3.8s
    bool is_bonus = false;  // gold/amber accent for Headshot / Multi-Kill / Vehicle
};

// Wave B R3: Rush M-COM Station State (POD)
// state: 0 = Intact, 1 = Armed, 2 = Destroyed
struct RushMcomState {
    Vec3 pos{};
    uint8_t sector = 0u;
    uint8_t index = 0u;
    uint8_t state = 0u;
    char label[8] = "";
    float arm_progress = 0.0f;
    float fuse_timer = 0.0f;
    float defuse_progress = 0.0f;
    float yaw = 0.0f;
};

struct PlayerHudState {
    Vec3 pos;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    int32_t team = 1;
    int32_t ammo = 30;
    int32_t max_ammo = 30;
    int32_t weapon_idx = 0; // 0=AR, 1=MG, 2=AT Rocket, 3=Sniper
    std::string weapon_name = "M4A1 CARBINE";
    int32_t in_vehicle_idx = -1; // -1 = on foot
    VehicleKind in_vehicle_kind = VehicleKind::Jeep;
    std::string vehicle_name;
    float vehicle_speed = 0.0f; // m/s
    float vehicle_alt = 0.0f;   // meters
    float turbo_energy = 1.0f;  // [0..1]
    bool turbo_active = false;
    bool free_cam = false;
    bool show_minimap = true;
    bool near_vehicle_prompt = false;
    std::string interact_prompt;
    float hitmarker_timer = 0.0f;
    bool hitmarker_kill = false;
    float damage_flash_timer = 0.0f;
    float muzzle_flash_timer = 0.0f;
    int32_t score = 0;
    int32_t kills = 0;
    int32_t deaths = 0;
    std::vector<std::string> killfeed;

    // TC2 Next v2 Gameplay, Kit, Deploy, Scoreboard & Net extensions
    KitId kit = KitId::Assault;
    uint8_t player_team = 1;
    bool player_alive = true;
    bool ads_active = false;
    float death_timer = 0.0f;
    float weapon_recoil = 0.0f;
    float weapon_bob = 0.0f;
    bool round_over = false;
    uint8_t winner_team = 0;
    bool show_scoreboard = false;
    uint32_t scoreboard_count = 0;
    ScoreboardEntry scoreboard[24] = {};
    float ping_ms = 0.0f;
    bool poor_connection = false; // NetClient::IsPoor
    bool is_multiplayer = false;
    std::string killer_name;
    float hit_dir_angle = 0.0f;

    // Sprint 3: Grenades, Reload, Vehicle 1P/3P Camera & Gadget HUD extensions
    uint32_t grenades = 3;
    uint32_t max_grenades = 3;
    float reload_progress = 0.0f;        // 0.0 = not reloading, 0.01..1.0 = reload phase
    float knife_swing01 = 0.0f;          // 0.0 = no slash, 0..1 = progress of the current knife slash
    bool vehicle_third_person = true;    // [C] toggle display (1P cockpit vs 3P chase)
    uint8_t vehicle_cam_mode = 0;        // Sprint 35: 0=Cockpit+Dash, 1=Virtual HUD (No Dash), 2=External Follow Close, 3=External Follow Wide
    float vehicle_hp_frac = 1.0f;
    char gadget_label[32] = "";          // e.g. "[Q] MEDKIT" / "[Q] AMMO BOX" / "[G] FRAG x3"

    // Sprint 6: Squad Orders, Commander, Zombie Horde & Commo-Rose HUD state
    SquadOrderState squad_order;
    CommanderState commander;
    HordeState horde;
    bool commo_rose_open = false;

    // Sprint 7: Jet & Attack Chopper Flight HUD Telemetry
    FlightHudTelemetry flight;

    // Sprint 10: Parachute, Aircraft Ordnance Mode & Airfield Resupply HUD State
    bool parachuting = false;
    bool can_deploy_parachute = false;
    float parachute_alt_m = 0.0f;
    uint8_t aircraft_ordnance_mode = 0; // Jet: 0=AIM-9 Homing, 1=Mk-82 CCIP Bombs; Heli: 0=Hydra Rockets, 1=AGM-114 Hellfire
    bool airfield_resupply_active = false;

    // Sprint 13: Multi-Seat Pilot/Gunner, FLIR Thermal & Wire-Guided TV-Missile HUD State
    uint8_t vehicle_seat = 0;         // 0 = PILOT (F1), 1 = GUNNER (F2)
    uint8_t flir_mode = 0;            // 0 = OFF, 1 = WHITE-HOT FLIR, 2 = BLACK-HOT FLIR
    bool tv_missile_active = false;
    float tv_missile_fuel_frac = 0.0f;
    float tv_missile_dist_m = 0.0f;

    // Sprint 17: Soldier Stance (Prone/Crouch) & In-Game Chat Overlay HUD State
    bool prone = false;
    bool crouched = false;
    bool chat_open = false;
    bool chat_team_only = false;
    char chat_input_buf[96] = "";
    std::vector<std::string> chat_log;

    // Sprint 22: Optional [F7] Tactical AI Inspector & Live Minimap Danger Heatmap
    TacticalAiHudSnapshot ai_inspector{};

    // Sprint 23: True Water Wading & Swimming Physics HUD State
    bool swimming = false;
    float water_depth = 0.0f;

    // Sprint 24: Humanistic 1P High-Ready Patrol vs Combat Aiming Weapon Handling
    float weapon_ready_blend = 0.0f; // 0.0 = Patrol/Walk/Sprint High-Ready barrel angled upward, 1.0 = Combat Aiming/Firing leveled down-range
    float move_speed_norm = 0.0f;    // 0..1 walking/sprinting speed for 1P natural weapon sway & high-ready angle
    bool sprinting = false;

    // Sprint 26+53: Pinpoint Optics, Visceral Player Hit Feel, Vehicle Armor Hitmarker & Headshot Feedback
    bool hitmarker_headshot = false;
    bool hitmarker_vehicle = false; // Sprint 53: Distinct TC orange-amber armor/vehicle hitmarker!
    bool hitmarker_heavy = false;   // TC's third kind: the shot took a lot
    float damage_punch_intensity = 0.0f;
    float near_miss_flash = 0.0f;

    // Sprint 27+53: TC Kill Score Ticker, Running Streak Accumulator, Killcam Card & Tactical Radar Zoom
    TcScoreEvent tc_score_events[5] = {};
    uint8_t tc_score_count = 0;
    int32_t tc_streak_points = 0;    // Sprint 53: TC cumulative combo score total (+350) during active streak
    float tc_streak_timer = 0.0f;
    char tc_last_victim[64] = {};
    char tc_last_weapon[48] = {};
    float tc_kill_banner_timer = 0.0f;
    bool tc_kill_was_headshot = false;
    char killer_weapon[48] = {};
    char killer_kit[32] = {};
    float killer_hp_frac = 0.0f;
    float killer_dist_m = 0.0f;
    bool killer_headshot = false;
    float death_fall_progress = 0.0f;
    float injury_pink_amount = 0.0f;  // 0..1, soft pink arterial edge tint when injured 75..30 HP
    float injury_grey_desat = 0.0f;   // 0..1, progressive TC monochrome greyscale desaturation 55..0 HP, 0.92 on death
    uint8_t radar_zoom_mode = 0;      // 0 = Close 220m radius DEFAULT, 1 = Tactical 420m, 2 = Full Map

    // Sprint 29: AI Medic Revive Status & Climbable Ladder State
    bool waiting_for_medic = false;
    float medic_nearest_dist_m = 999.0f;
    float medic_revived_banner_timer = 0.0f;
    bool on_ladder = false;

    // Sprint 30: Progressive Vehicle Damage Tier for HUD Caution / Critical Fire Alarm & Audio
    uint8_t vehicle_damage_tier = 0; // 0 = healthy (>65%), 1 = damaged (35..65% amber caution), 2 = critical/on-fire (<35% pulsing crimson alarm)

    // Sprint 46/47: TC Peripheral Suppression Blur & Vignette Intensity [0..1]
    float suppression = 0.0f;
    float night_eyes = 0.0f; // where the current is cut (core/tc_power.h): how far the eyes have got used to the dark, 0..1

    // Sprint 48: Realistic TC2/AIX2 Finite Infantry Reserve & Vehicle Ordnance HUD Readouts
    int32_t reserve_ammo = 180;
    int32_t veh_primary_ammo = 0;
    int32_t veh_primary_ammo_max = 0;
    int32_t veh_secondary_ammo = 0;
    int32_t veh_secondary_ammo_max = 0;
    char veh_secondary_label[24] = "";

    // Sprint 59: Authentic Turncoat Spotting & IFF HUD Feedback
    float spot_banner_timer = 0.0f;
    char spot_banner_text[48] = "";
    bool player_is_spotted = false;
    uint32_t spotted_enemy_count = 0;

    // Sprint 64 + Wave A R5: TC Kit Loadout, Attachments & 1-9 Slot Gadget Telemetry
    uint8_t active_slot = 0u; // 0..8 matching KitEquipSlot (0=Primary, 1=Sidearm, 2=Gadget1, 3=Gadget2, 4=Grenade, 5=Knife, 6=Gadget3, 7=SpecialTool, 8=TacticalGear)
    uint16_t available_slots_mask = 0x1FFu; // Bitmask of populated KitEquipSlot bits (0..8)
    OpticAttachment active_optic = OpticAttachment::IronSights;
    BarrelAttachment active_barrel = BarrelAttachment::Standard;
    UnderbarrelAttachment active_underbarrel = UnderbarrelAttachment::None;
    bool laser_sight_on = false;
    bool weapon_suppressed = false;
    bool bipod_deployed = false;
    KitGadgetId gadget1_id = KitGadgetId::M320GrenadeLauncher;
    KitGadgetId gadget2_id = KitGadgetId::SmokeGrenade;
    KitGadgetId gadget3_id = KitGadgetId::None;
    int32_t sidearm_ammo = 15;
    int32_t sidearm_max_ammo = 15;
    int32_t sidearm_reserve = 60;
    char sidearm_name[24] = "M9 PISTOL";
    int32_t gadget1_ammo = 4;
    int32_t gadget1_max_ammo = 4;
    float gadget1_cooldown = 0.0f;
    int32_t gadget2_ammo = 3;
    int32_t gadget2_max_ammo = 3;
    float gadget2_cooldown = 0.0f;
    int32_t gadget3_ammo = 0;
    int32_t gadget3_max_ammo = 0;
    float gadget3_cooldown = 0.0f;
    int32_t special_tool_ammo = 0;
    int32_t tactical_gear_ammo = 0;
    char primary_name[24] = "";       // Kit bar row 1 shows the primary weapon whatever slot is in hand
    int32_t primary_ammo = 0;
    int32_t primary_reserve = 0;
    uint8_t c4_planted_count = 0u;
    bool defib_target_in_range = false;
    bool repair_target_in_range = false;
    bool repair_target_is_enemy = false;
    float repair_target_hp_frac = 1.0f;
    char attachment_summary[48] = "";   // e.g. "ACOG 4X + SUPP + GRIP"
    char gadget_status_banner[48] = ""; // e.g. "C4 ARMED (2) - [RMB] DETONATE"
    float gadget_status_timer = 0.0f;
    uint8_t soldier_camo = 0u;          // M3 F6: SoldierCamoId of deployed player
    uint8_t primary_weapon_id = 0u;     // M4 F9: PrimaryWeaponId (0 = KitDefault, 1..26)

    // Wave B R2/R3: Rush M-COM telemetry & chat fade timestamps
    RushMcomState rush_mcoms[8]{};
    uint8_t rush_mcom_count = 0u;
    bool rush_active = false;
    uint8_t rush_sector = 0u;
    uint8_t rush_total_sectors = 4u;
    uint16_t rush_attacker_tickets = 0u;
    uint8_t chat_channel = 0u; // 0 = All, 1 = Team, 2 = Squad
    std::vector<float> chat_log_times;

    TcMatchHud tc;           // squad, spawns, capture, kill card, scoreboard ... on TC maps

    void push_chat_line(const std::string& msg, float time_sec) {
        if (chat_log_times.size() < chat_log.size()) {
            chat_log_times.resize(chat_log.size(), time_sec);
        } else if (chat_log_times.size() > chat_log.size()) {
            chat_log_times.resize(chat_log.size());
        }
        chat_log.push_back(msg);
        chat_log_times.push_back(time_sec);
        while (chat_log.size() > 10u) {
            chat_log.erase(chat_log.begin());
            chat_log_times.erase(chat_log_times.begin());
        }
    }
};

inline KitToolKind HudSpecialTool(const PlayerHudState& hud) {
    return KitSpecialTool(hud.gadget1_id, hud.gadget2_id, hud.gadget3_id, hud.active_underbarrel, hud.active_barrel);
}

// The laser switch sits on the primary weapon, so that one stays in the player's hands
inline bool HudHoldsPrimary(const PlayerHudState& hud) {
    return hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Primary) ||
           (hud.active_slot == static_cast<uint8_t>(KitEquipSlot::SpecialTool) &&
            HudSpecialTool(hud) == KitToolKind::LaserSwitch);
}

// Gadget model in the player's hands; None for guns and the frag grenade
inline KitGadgetId HudHeldGadget(const PlayerHudState& hud) {
    switch (static_cast<KitEquipSlot>(hud.active_slot)) {
    case KitEquipSlot::Gadget1:      return hud.gadget1_id;
    case KitEquipSlot::Gadget2:      return hud.gadget2_id;
    case KitEquipSlot::Knife:        return KitGadgetId::Knife;
    case KitEquipSlot::Gadget3:      return hud.gadget3_id;
    case KitEquipSlot::SpecialTool:  return KitToolGadget(HudSpecialTool(hud));
    case KitEquipSlot::TacticalGear: return KitGadgetId::Binoculars;
    default:                         return KitGadgetId::None;
    }
}

inline bool HudUsesBinoculars(const PlayerHudState& hud) {
    return hud.ads_active && hud.player_alive && hud.in_vehicle_idx < 0 && !hud.free_cam &&
           hud.active_slot == static_cast<uint8_t>(KitEquipSlot::TacticalGear);
}

struct WarStats {
    uint32_t total_soldiers = 0;
    uint32_t team1_alive = 0;
    uint32_t team2_alive = 0;
    uint32_t team1_casualties = 0;
    uint32_t team2_casualties = 0;
    int32_t team1_tickets = 2000;
    int32_t team2_tickets = 2000;
    float sim_ms = 0.0f;
    float path_ms = 0.0f;
    float combat_ms = 0.0f;
    float ant_eval_ms = 0.0f;
    float fps = 0.0f;
    float frame_ms = 0.0f;
    uint32_t active_threads = 1;
    uint32_t active_projectiles = 0;
    uint32_t active_particles = 0;
    uint32_t visible_soldiers = 0;
    std::string map_name;
};

struct SkinningRuntimeStats {
    uint32_t skinned_draw_calls = 0u;
    uint32_t non_identity_palette_matrices = 0u;
    uint32_t nonzero_skinned_vertices = 0u;
    uint32_t total_palette_matrices_uploaded = 0u;
    uint32_t compute_skinned_blas_updates = 0u;
    uint64_t palette_hash = 0ull;
    float    palette_frame_delta = 0.0f;
    std::vector<std::string> active_clip_names;
    Mat4     fp_weapon_world_resolved = Mat4::identity();
    bool     has_fp_weapon_world_resolved = false;
};

struct RenderPerfStats {
    uint32_t static_total = 0u;
    uint32_t static_drawn = 0u;
    uint32_t static_culled = 0u;
    uint32_t soldier_total = 0u;
    uint32_t soldier_drawn = 0u;
    uint32_t soldier_culled = 0u;
    uint32_t lod_draws[4] = { 0u, 0u, 0u, 0u };
    uint32_t skin_dispatch_count = 0u;
    uint32_t skin_barrier_batches = 0u;
    uint32_t dynamic_blas_refits = 0u;
    uint32_t tlas_instances = 0u;
    float cpu_render_ms = 0.0f;
    float waited_ms = 0.0f;         // of it: for the graphics card or the screen
    float gpu_ms = 0.0f;            // GPU time of the last frame that has been read back
    float exposure = 0.0f; // TC levels: factor between scene light and the picture, and the mean brightness it was made from
    float mean_light = 0.0f;
};

enum class SkinnedMeshSlot : uint8_t {
    LevelMesh = 0,
    SoldierT1 = 1,
    SoldierT2 = 2,
    FpWeapon  = 3,
    TpWeaponT1 = 4,
    TpWeaponT2 = 5,
    ExtraWeapon = 6,
    FpArmsT1 = 7,
    FpArmsT2 = 8,
    FpSidearm = 9,
    FpGadget = 10,
    FpOptic = 11,
    FpBarrel = 12,
    FpUnderbarrel = 13,
    FpGrenade = 14,
    Vehicle = 15,
    HeldItem = 16   // RenderFrameData::held_model, mesh_id = HeldModel::Part
};

// A piece of a soldier's gear, third person. Mesh and place are indices into CarriedSet.
struct CarriedMeshInstance {
    static constexpr uint32_t kDropped = 0x80000000u;
    uint32_t soldier = 0u;  // index into RenderFrameData::soldiers; UINT32_MAX = the player's own body; with kDropped into ::dropped
    uint16_t mesh = 0u;
    uint16_t place = 0u;
    uint16_t coat = 0u;     // 0 = painted like all of its kind, n = with RenderFrameData::coats[n - 1]
};

// A light on the gun of one of the soldiers, or a scope that flashes in the eyes of whoever it points at
struct GunLight {
    enum class Kind : uint8_t { Lamp, Laser, Glint };
    uint32_t soldier = 0u;  // index into RenderFrameData::soldiers
    Kind kind = Kind::Lamp;
    bool seen = false;      // no wall between it and the camera
    bool spot_seen = false; // the same for what a lamp shines on
    Vec3 pos{}, dir{};      // of the glass, and where it points
    float reach = 0.0f;     // metres to what it shines on, 0 = not looked up
    Vec3 normal{};          // of the surface there, 0 = nothing within its reach
};

// The gun of somebody who has fallen
struct DroppedGun {
    uint32_t id = 0u;       // the same from picture to picture
    Mat4 world = Mat4::identity();
};

struct SkinnedMeshDraw {
    SkinnedMeshSlot slot = SkinnedMeshSlot::LevelMesh;
    int32_t mesh_id = -1;
    Mat4 world = Mat4::identity();
    Mat4 prev_world = Mat4::identity();
    uint32_t palette_offset = UINT32_MAX;
    uint32_t prev_palette_offset = UINT32_MAX;
    uint32_t bone_count = 0u;
    bool has_skinning = false;
    bool palette_in_mesh_space = false; // false (default): raw BuildSkinningPalette space -> renderer applies needs_palette_mirror_x() + skin_post_transform
    bool is_1p_overlay = false;
    bool cast_rt_shadows = true;
    float roughness = 0.72f;
    float metallic = 0.08f;
    Vec4 color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
    uint8_t camo = 0u;          // people: their uniform (SoldierCamoId)
    std::string clip_name;
    Mat4 weapon_root_cam = Mat4::identity(); // M6: camera-local Wep_Root LH transform for 1P ANT weapon draws
    bool has_weapon_root_cam = false;
};

// How far the light of a fire gets, by the size of its flames (m): a burning car hardly shows on sunlit ground, while the
// fireball of an explosion lights up everything around it.
struct FireLight { float radius, strength; };
inline FireLight FireLightOf(float flame_size, WeatherPreset weather) {
    const float ball = clamp_val((flame_size - 1.4f) / 1.2f, 0.0f, 1.0f);
    const float dark = weather == WeatherPreset::NightNvgOps ? 1.0f : weather == WeatherPreset::GoldenSunset ? 0.55f : 0.28f;
    return { lerp(6.5f + 3.0f * flame_size, clamp_val(28.0f + flame_size * 2.25f, 28.0f, 46.0f), ball), lerp(0.55f * dark, 2.85f, ball) };
}

// A fire that goes on for as long as it is in the list. TC's effects know it by the name's number.
struct BurningFx {
    uint64_t key = 0ull;                    // the same for the same fire in every picture
    uint32_t fx = 0u;
    Mat4 at = Mat4::identity();
};

// Who gets to read a line of RenderFrameData::server_lines
struct ServerLineFor {
    uint8_t team = 0u;                      // everybody,
    uint8_t squad = 0u;                     // all of that side, or only this one, counted from 1 as in the picture
};

struct RenderFrameData {
    Mat4 camera_view = Mat4::identity();
    Mat4 camera_proj = Mat4::identity();
    Mat4 camera_view_proj = Mat4::identity();
    Vec3 camera_pos;
    Vec3 camera_fwd = {0.0f, 0.0f, 1.0f};
    Vec3 camera_right = {1.0f, 0.0f, 0.0f};
    Vec3 camera_up = {0.0f, 1.0f, 0.0f};
    float camera_fov_deg = 70.0f;
    float exposure_area = 1.0f;             // the exposure is measured on this share of the picture (TC's sights)
    float near_plane = 0.25f;
    float far_plane = 3500.0f;
    float time_sec = 0.0f;
    float dt_sec = 0.0166f;

    std::vector<SoldierInstance> soldiers;
    std::vector<uint32_t> soldier_ids;          // who each of them is, the same number in every picture; empty = not known
    int32_t own_soldier = -1;                   // on the computer of somebody who has joined a server: their own number. In the list only when they are seen from outside
    bool IsOwnSoldier(size_t i) const { return own_soldier >= 0 && i < soldier_ids.size() && soldier_ids[i] == static_cast<uint32_t>(own_soldier); }
    std::vector<SoldierLook> soldier_looks;     // matches of several people: what they hold and do; on a server and on every joined computer
    std::vector<LyingGun> lying_guns;           // ... and the guns of the fallen
    // Sprint 59: 1:1 per-soldier TC IFF/Spot flags for Minimap (bit0=squadmate, bit1=spotted, bit2=fire_reveal, bit3=fresh_spot).
    // On TC maps bit1 and bit2 of somebody of the player's own side: badly in need of a medic, of ammunition
    std::vector<uint8_t> soldier_iff_flags;
    // Sprint 59: Prioritized 3D World IFF & TC Spotted Dorito Markers (Friendlies, Squadmates, Spotted Enemies & Vehicles!)
    std::vector<WorldIffMarker> world_markers;
    std::vector<TracerInstance> tracers;
    std::vector<ParticleInstance> particles;
    std::vector<VehicleRenderState> vehicles;
    std::vector<ControlPointState> control_points;
    std::vector<AudioEvent> audio_events;
    // TC maps: what happened since the last frame (see tc_events.h)
    std::vector<TcFxEvent> fx_events;
    std::vector<TcNamedSound> named_sounds;
    std::vector<TcImpactEvent> impacts;
    std::vector<TcVoiceEvent> voices;
    std::vector<TcAnnounceEvent> announcements;
    // What the server says to everybody: its last lines, and how many there have been. Whoever shows them keeps count, also of those that
    // are empty because they are not for them
    std::vector<std::string> server_lines;
    std::vector<ServerLineFor> server_lines_for;
    uint32_t server_line_count = 0u;
    std::vector<TcShotEvent> shots;        // every round that leaves a barrel
    std::vector<TcFlight> flights;         // rockets, grenades and shells in the air
    bool tc_lamp_on = false;               // the one under the player's barrel
    std::vector<BurningFx> burning;         // vehicles and wrecks, where TC's own fire is there for them
    TcFxFrame fx;                          // filled by render::TcEffects, not by the simulation
    std::vector<Vec3> active_grenades;      // Flying 3D grenades for world rendering & warning glint
    std::vector<ScorchDecal> scorch_decals; // Sprint 4/5: persistent ground explosion scorch craters
    std::vector<HorizontalBlastWave> blast_waves; // Sprint 51: horizontal XZ ground blast rings (<= 20m max radius!)
    std::vector<BulletDecalInstance> bullet_decals; // Sprint 29+31: persistent 3D oriented bullet impact & wall-breach decals
    std::vector<DebrisInstance> debris_chunks; // Sprint 31: GPU-instanced 3D rigid tumbling concrete/brick/shrapnel debris
    std::vector<DynamicPointLight> point_lights; // Sprint 9: dynamic GPU point lights
    WeatherPreset weather = WeatherPreset::TropicalNoon; // Sprint 9: active weather / time-of-day preset
    bool weather_chosen = false; // the player asked for it; otherwise a TC level keeps the light it was made with
    float combat_intensity = 0.0f;          // Sprint 5: [0..1] nearby battle density for ambient war-roar audio

    // Sprint 10: 3D Parachute Canopy Render State
    bool player_parachuting = false;
    Vec3 player_parachute_pos = {0.0f, 0.0f, 0.0f};
    float player_parachute_yaw = 0.0f;

    // Sprint 13: Real 3D 1P Cockpit, FLIR Thermal & Wire-Guided TV-Missile Render State
    int32_t active_cockpit_mesh_id = -1;
    Mat4 active_cockpit_transform = Mat4::identity();
    uint8_t flir_mode = 0;            // 0 = Normal, 1 = White-Hot FLIR, 2 = Black-Hot FLIR, 3 = infrared sight of a gun (sensor_colors)
    bool tv_missile_cam = false;

    // Sprint 16: Destructible Buildings & 3D Terrain Crater Deformation
    std::vector<StaticDamageState> damaged_statics;
    // TC maps: objects break piece by piece, and what broke off flies about
    std::vector<PieceMaskState> piece_masks;  // every placement that has lost pieces
    uint32_t piece_mask_version = 0u;         // changes whenever piece_masks does
    std::vector<TcBreak> breaks;             // what has given way in this tick, for whoever has joined a server
    uint8_t piece_mode_bit = 0u;              // kModeBit... whose objects stand on the map
    std::vector<float> sequence_times;        // how far LoadedLevel::sequences have got (s), below 0 = doors shut
    std::vector<PowerState> power;            // the current of LoadedLevel::power.sections; empty: every light burns as always
    uint32_t round = 0u;                      // changes when a match begins anew on the same map
    std::vector<MeshInstance> loose_meshes;   // debris and pushed furniture
    std::vector<MovedObject> sunken;          // cars on flat tyres, filled by render/tc_effects.cpp
    std::vector<TcLooseTouch> loose_touches; // ... and which of them are to be heard
    std::vector<TerrainCraterEvent> new_terrain_craters;
    uint32_t destroyed_buildings_count = 0;

    // Sprint 29 + Sprint 56: 3rd-Person Downed Player TC Character Body (Killcam + Directional Ragdoll)
    bool player_downed_3p = false;
    Vec3 player_downed_pos{};
    float player_downed_yaw = 0.0f;
    float player_downed_fall_prog = 1.0f;
    uint8_t player_uniform = 0u; // side whose uniform the player wears if it is not their own
    TcOwnBody own_body;         // TC maps
    TcOwnHands own_hands;       // the same
    uint8_t player_downed_team = 1;
    uint8_t player_downed_kit = 0;
    uint8_t player_downed_death_mode = 0;
    bool player_downed_was_prone = false;
    bool player_downed_side_neg = false;
    float player_downed_ragdoll_pitch = 0.0f;
    float player_downed_ragdoll_roll = 0.0f;
    uint8_t player_downed_camo = 0u;
    // Its bones inside skin_palettes (count 0 = none), its soldier model (-1 = by kit), and where its gun lies
    uint32_t player_downed_palette_offset = 0u;
    uint32_t player_downed_prev_palette_offset = 0u;
    uint32_t player_downed_palette_count = 0u;
    int32_t player_downed_variant = -1;
    bool player_downed_has_weapon = false;
    Mat4 player_downed_weapon{};
    bool player_ads_muzzle_light = false;
    Vec3 player_ads_muzzle_light_pos{};
    // The player seen from outside although they live (sim/outside_view.inl). Their body is player_downed_... above.
    struct Outside {
        bool on = false;
        float circle01 = 0.0f;      // the camera has gone off to circle them, for nobody touches anything
        Vec3 eye{}, dir{ 0.0f, 0.0f, 1.0f }; // where they look from and to
        Vec3 aim{};                 // where a shot without spread would end
    } outside;

    // Sprint 34: Speed-of-sound radial blast shockwave & fire heat shimmer
    float shockwave_intensity = 0.0f;         // 0..1 physical blast pressure-wave ripple (0 when idle)
    Vec2  shockwave_screen_uv = {0.5f, 0.5f}; // Projected blast center in [0..1] screen UV
    float shockwave_radius = 0.0f;            // 0..1.4 expanding ring radius in UV distance
    float heat_haze_strength = 0.0f;          // 0..1 subtle fire heat-shimmer near raging burning vehicles/blasts

    // Sprint 64: Physical 3D Deployed World Gadgets, Laser Sight Beam & Repair Torch Arc
    std::vector<DeployedGadgetRenderInstance> deployed_gadgets;
    TacticalBeamRenderState tactical_beam;

    PlayerHudState hud;
    WarStats stats;
    ForceFeedbackState ffb;

    // TC2 Next v2 App Screen & 2D Menu/Deploy Overlay
    AppScreen screen = AppScreen::Playing;
    bool render_3d_world = true;
    UiDrawList ui_draw;
    AudioEnvZone audio_env_zone = AudioEnvZone::Open; // R1.5: Active acoustic reverb zone

    // M2: Dual-backend GPU skeletal skinning frame payloads
    std::vector<Mat4> skin_palettes;
    std::vector<Mat4> prev_skin_palettes;
    std::vector<uint32_t> soldier_palette_offsets;
    std::vector<uint32_t> soldier_prev_palette_offsets; // UINT32_MAX: the pose is the same as in skin_palettes
    std::vector<uint32_t> soldier_palette_counts;
    std::vector<SkinnedMeshDraw> skinned_draws;
    std::vector<std::string> active_skin_clip_names;
    // M3 F6+F7: Per-soldier variant index, camo id, and RightHand weapon world transform (aligned with soldiers[])
    std::vector<uint16_t> soldier_variant_indices;
    std::vector<uint8_t> soldier_camo_ids;
    std::vector<Mat4> soldier_weapon_transforms;
    // TC maps: the thing in the player's own hands (null = the models in skinned_draws) and the field of view it is
    // drawn with, and the pieces of what the soldiers carry, in the order of `soldiers`
    std::shared_ptr<const HeldModel> held_model;
    float held_fov_deg = 55.0f;
    // Games without recorded hands: how the gun of skinned_draws' stand-in moves before the eyes (sim/tc_gun_moves.h)
    Vec3 own_muzzle{};                      // where a shot leaves it
    bool own_gun_moves = false;
    bool through_scope = false;             // their eye is at a telescope: what it shows is the picture, the gun is not to be seen
    Mat4 gun_moves = Mat4::identity();
    std::array<Vec4, 8> sensor_colors{};    // flir_mode 3: from cold to hot
    // flir_mode 3: the glass with the infrared picture, everything around it stays as it is. Its middle to the right of and
    // above the middle of the screen and its radius, all in half heights of the screen; how far it is switched on
    Vec4 sight_glass{};
    // The display of the launcher in hand: upper left, upper right and lower left corner of its picture, measured like sight_glass
    bool has_held_screen = false;
    std::array<Vec2, 3> held_screen{};
    std::vector<CarriedMeshInstance> carried;
    std::vector<std::shared_ptr<const HeldModel>> coats;    // guns in one of their patterns: only paints, by SubMesh::material_id of the gun's mesh
    std::vector<GunLight> gun_lights;       // near enough to matter
    std::vector<DroppedGun> dropped;
    std::vector<LooseThing> things;
    // Wave A R6: CPU ANT evaluation & cache hit telemetry
    uint32_t ant_eval_count = 0u;
    uint32_t ant_cache_hits = 0u;

    // Wave B R1/R3: UI scale, minimap world bounds & static tunnel lights
    float ui_scale = 1.0f;
    float hud_size = 1.0f;                  // what the player set in the options, for TC's HUD
    Vec3 view_shake{};                      // PlayerInputState::view_shake of this picture
    MinimapWorldBounds minimap_bounds{};
    std::vector<DynamicPointLight> static_point_lights;
};

// The arms are in front of the player's eyes
inline bool ShowsOwnArms(const RenderFrameData& f) {
    for (const SkinnedMeshDraw& d : f.skinned_draws) if (d.is_1p_overlay) return true;
    return false;
}

struct NetWorldSnapshot {
    uint32_t server_tick = 0;
    float time_sec = 0.0f;
    WarStats stats;
    PlayerHudState hud;
    std::vector<ControlPointState> control_points;
    std::vector<VehicleRenderState> vehicles;
    std::vector<SoldierInstance> soldiers;
    // Sprint 59: 1:1 per-soldier TC IFF/Spot flags for Minimap (bit0=squadmate, bit1=spotted, bit2=fire_reveal, bit3=fresh_spot).
    // On TC maps bit1 and bit2 of somebody of the player's own side: badly in need of a medic, of ammunition
    std::vector<uint8_t> soldier_iff_flags;
    // Sprint 59: Prioritized 3D World IFF & TC Spotted Dorito Markers (Friendlies, Squadmates, Spotted Enemies & Vehicles!)
    std::vector<WorldIffMarker> world_markers;
    std::vector<TracerInstance> tracers;
    std::vector<ParticleInstance> particles;
    std::vector<AudioEvent> audio_events;
    AudioEnvZone audio_env_zone = AudioEnvZone::Open;
    TacticalBeamRenderState tactical_beam;
    std::vector<DeployedGadgetRenderInstance> deployed_gadgets;
};

struct PlayerInputState {
    float move_forward = 0.0f;     // W=+1, S=-1
    float move_right = 0.0f;       // D=+1, A=-1
    float mouse_dx = 0.0f;         // raw mouse delta (pixels)
    float mouse_dy = 0.0f;
    bool fire = false;             // LMB
    bool alt_fire = false;         // RMB (iron-sight ADS / secondary fire)
    bool sprint = false;           // Shift
    bool turbo_shift = false;      // Shift (vehicles/StealthHeli turbo)
    bool jump = false;             // Space
    bool crouch = false;           // Ctrl / C: wants to be down
    bool crouch_key = false;       // the key has just been pressed (see app/stance_keys.h)
    bool reload = false;           // R
    bool reload_held = false;      // picks up a kit on TC's maps
    bool interact_e = false;       // E (edge-triggered: enter/exit vehicle)
    bool interact_held = false;    // E is down
    bool spot_held = false;        // Q is down
    bool toggle_freecam_f = false; // F (edge-triggered)
    bool toggle_minimap_tab = false; // Tab (edge-triggered)
    bool respawn_key = false;      // K / Backspace (edge-triggered)
    bool heal_q = false;           // Q (Medic self/nearby heal / Support ammo)
    bool throw_grenade_g = false;  // G or the rear thumb button of the mouse (edge-triggered: throw frag grenade)
    bool grenade_held = false;     // it is still down: the pin is out, the grenade stays in the hand
    bool melee = false;            // front thumb button (edge-triggered): one stab, then back to what was in hand
    bool melee_held = false;       // it is still down: on TC's maps the knife stays in hand
    bool toggle_veh_cam_c = false; // C (edge-triggered: cycle 1P cockpit / Virtual HUD / 3P follow cam)
    int32_t vehicle_cam_select = -1; // -1=unchanged, 0=Cockpit+Dash (Btn4), 1=Virtual HUD (POV Up), 2=External Follow Close/Wide (POV Down)
    bool scoreboard_held = false;  // Tab held for scoreboard overlay
    int32_t weapon_slot = 0;       // 0=unchanged, 1..5 selects weapon/kit slot
    float collective = 0.0f;       // Space=+1, Ctrl=-1 for StealthHeli
    int32_t bot_count_delta = 0;   // +/- keys (e.g. +500 or -500)
    float aspect_ratio = 16.0f / 9.0f;
    float mouse_sens = 0.0022f;
    uint8_t field_of_view = kFovUsual; // PictureOptions

    // Sprint 6: Commo-Rose, Squad Orders & Commander edge-triggered inputs
    bool toggle_commo_t = false;
    SquadOrderType requested_order = SquadOrderType::None;
    bool call_arty_b = false;
    bool call_uav_u = false;
    bool request_support_voice = false;

    // Sprint 7: DirectInput 8 Flight Stick (SideWinder FF2) & Countermeasures
    bool joy_active = false;
    float joy_roll = 0.0f;        // -1 left .. +1 right
    float joy_pitch = 0.0f;       // -1 nose down (push) .. +1 nose up (pull)
    float joy_yaw = 0.0f;         // -1 twist left .. +1 twist right
    float joy_throttle = 0.5f;    // 0 idle .. 1 full throttle/collective
    bool joy_throttle_valid = false;
    float joy_hat_yaw = 0.0f;     // -1..+1 POV hat cockpit look
    float joy_hat_pitch = 0.0f;   // -1..+1 POV hat cockpit look
    bool deploy_flares_x = false; // edge-triggered X key or Joy Button 3

    // Sprint 10: Aircraft Ordnance Toggle (V / MMB / key 2)
    bool toggle_ordnance_v = false;

    // Sprint 13: Multi-Seat Select (F1/F2) & FLIR Thermal Toggle (N)
    int32_t seat_select = 0;          // 0 = unchanged, 1 = F1 Pilot, 2 = F2 Gunner
    bool toggle_flir_n = false;       // edge-triggered N key

    // Sprint 17: Soldier Prone Toggle (Z)
    bool toggle_prone_z = false;      // edge-triggered Z key

    // Sprint 64 + Wave A R5: TC Kit Equipment Slots & Gadget Controls (weapon_slot 1..5 stays kit-switch compatible!)
    int32_t equip_slot = 0;           // 0=unchanged, 1..9: 1=Primary, 2=Sidearm(M9), 3=Gadget1, 4=Gadget2, 5=Grenade, 6=Knife, 7=Gadget3, 8=SpecialTool, 9=TacticalGear
    int8_t scroll_slot_delta = 0;     // Mouse wheel notches: +n = n populated slots down the kit bar, -n = up
    bool use_gadget_1 = false;        // edge-triggered: quick-deploy/use Gadget 1
    bool use_gadget_2 = false;        // edge-triggered: quick-deploy/use Gadget 2
    bool detonate_c4 = false;         // edge-triggered: remote-detonate planted C4 charges
    bool toggle_laser = false;        // edge-triggered: toggle underbarrel laser sight beam
    bool toggle_outside = false;      // H (edge-triggered): the camera over the shoulder and back
    bool touched = false;             // any key, button or movement of the mouse at all, also in a menu

    // TC maps, for one frame: squad screen, game menu and the wheel of calls
    uint8_t tc_squad_op = 0u;        // 1 = join tc_squad_id, 2 = leave, 3 = found a new squad, 4 = whoever leads it: private (id 1) or public (0)
    uint8_t tc_squad_id = 0u;        // 1 = ALPHA
    bool tc_give_up = false;         // "suicide" in the game menu
    uint8_t tc_call = 0u;            // 1 + index in core/tc_rose.h, 0 = nothing called
    uint8_t tc_side = 0u;            // deploy screen: the side chosen there, 0 = the screen is not up
    int32_t tc_watch = -1;           // deploy screen: the squad mate chosen there, to look at them; a flag as -2 and below
    uint8_t tc_to_spy = 0u;          // deploy screen: 1 = waits there to join the spy, 2 = to be the spy
    float tc_behind = 0.0f;          // s: somebody who has joined sees the match this late; their shots hit what they saw
    Vec3 view_shake{};                // what the sounds of explosions do to the view, in degrees: pitch, yaw, roll
};

} // namespace turncoat
