#include "player_and_vehicles.h"
#include "vehicle_wrecks.h"
#include "kit_loadout.h"
#include "../assets/tc_arsenal_models.h"
#include "../assets/tc_turncoat_loader.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace turncoat::sim {

namespace {

inline uint64_t pv_next_u64(uint64_t& state) {
    uint64_t x = state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 2685821657736338717ULL;
}

inline float pv_next_f01(uint64_t& state) {
    return static_cast<float>((pv_next_u64(state) >> 40) & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

inline float pv_rand_signed(uint64_t& state) {
    return pv_next_f01(state) * 2.0f - 1.0f;
}

inline Vec3 forward_from_yaw_pitch(float yaw, float pitch) {
    const float cp = std::cos(pitch);
    return { std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp };
}

inline Vec3 forward_xz(float yaw) {
    return { std::sin(yaw), 0.0f, std::cos(yaw) };
}

inline Vec3 right_xz(float yaw) {
    return { std::cos(yaw), 0.0f, -std::sin(yaw) };
}

inline Vec3 pv_clamp_spawn_origin_los(
    const StaticCollider* collider,
    const Vec3& eye,
    const Vec3& desired,
    bool* out_hit = nullptr,
    float* out_ht = nullptr,
    Vec3* out_hn = nullptr)
{
    if (out_hit) *out_hit = false;
    if (out_ht) *out_ht = 1.0f;
    if (out_hn) *out_hn = { 0.0f, 1.0f, 0.0f };
    if (!collider) return desired;

    float ht = 1.0f;
    Vec3 hn{ 0.0f, 1.0f, 0.0f };
    if (!collider->RaycastStaticAndTerrain(eye, desired, ht, hn, nullptr, true, true)) {
        return desired;
    }
    if (out_hit) *out_hit = true;
    if (out_ht) *out_ht = ht;
    if (out_hn) *out_hn = hn;
    return eye + (desired - eye) * std::max(0.0f, ht - 0.08f);
}

inline bool is_ifv_vehicle_entity(const VehicleEntity& v) {
    if (v.kind != VehicleKind::Tank) return false;
    auto has_tok = [](const std::string& s) -> bool {
        if (s.empty()) return false;
        std::string lo = s;
        for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return lo.find("lav") != std::string::npos ||
               lo.find("bmp") != std::string::npos ||
               lo.find("btr") != std::string::npos ||
               lo.find("aav") != std::string::npos ||
               lo.find("apc") != std::string::npos;
    };
    return has_tok(v.name) || has_tok(v.template_name);
}

inline TcVehicleWeaponRole player_veh_primary_role(const VehicleEntity& v, uint8_t seat) {
    if (v.kind == VehicleKind::A10Warthog) return TcVehicleWeaponRole::Gau8Cannon;
    if (v.kind == VehicleKind::Jet) return TcVehicleWeaponRole::JetCannon;
    if (v.kind == VehicleKind::BlackHawk) return TcVehicleWeaponRole::MountedMinigun;
    if (is_rotorcraft_kind(v.kind)) {
        return (seat == 1u) ? TcVehicleWeaponRole::HeliGunnerCannon : TcVehicleWeaponRole::HeliAutocannon;
    }
    if (v.kind == VehicleKind::Boat) return TcVehicleWeaponRole::MountedM2hb;
    if (v.kind == VehicleKind::MobileAA) return TcVehicleWeaponRole::VulcanAa;
    if (v.kind == VehicleKind::Tank) return TcVehicleWeaponRole::CoaxLmg;
    return TcVehicleWeaponRole::CoaxHmg;
}

constexpr PlayerWeaponDef kPlayerWeapons[5] = {
    {
        // Assault: M4A1 Carbine (30-rd mag + 180 reserve, authentic TC 650 RPM & 1.95s reload)
        "M4A1 CARBINE", 30, 180, 0.092f, 1.95f, 430.0f, 38.0f, 0.0f, 0.0f, 0.008f,
        54.0f, 0.28f,
        0.012f, 1.25f, { 1.0f, 0.86f, 0.52f, 0.72f }, 0u, SoundEventType::RifleShot
    },
    {
        // Support: M249 SAW (150-rd belt + 450 reserve, authentic TC 800 RPM & 3.10s reload)
        "M249 SAW", 150, 450, 0.075f, 3.10f, 410.0f, 35.0f, 0.0f, 0.0f, 0.020f,
        58.0f, 0.22f,
        0.015f, 1.38f, { 1.0f, 0.82f, 0.44f, 0.78f }, 1u, SoundEventType::MgShot
    },
    {
        // Anti-Tank / Engineer: G36C Carbine (30-rd mag + 180 reserve, 750 RPM; SMAW/RPG-7 in Slot 3!)
        "G36C CARBINE", 30, 180, 0.080f, 2.05f, 395.0f, 25.0f, 0.0f, 0.0f, 0.011f,
        48.0f, 0.28f,
        0.013f, 1.25f, { 1.0f, 0.86f, 0.52f, 0.72f }, 0u, SoundEventType::RifleShot
    },
    {
        // Sniper: M40A5 / M95 (5-rd mag + 25 reserve, authentic 1.18s bolt cycle & 2.55s reload)
        "M95 .50 BARRETT", 5, 25, 1.18f, 2.55f, 620.0f, 170.0f, 0.0f, 0.0f, 0.001f,
        20.0f, 1.00f,
        0.022f, 1.45f, { 0.96f, 0.93f, 0.82f, 0.88f }, 3u, SoundEventType::SniperShot
    },
    {
        // Medic: M416 / M16A2 (30-rd mag + 180 reserve, authentic TC 1.90s tactical reload)
        "M16A2 + MEDKIT", 30, 180, 0.095f, 1.90f, 440.0f, 38.0f, 0.0f, 0.0f, 0.007f,
        54.0f, 0.26f,
        0.012f, 1.25f, { 1.0f, 0.86f, 0.52f, 0.72f }, 0u, SoundEventType::RifleShot
    }
};

inline void apply_vehicle_recoil(VehicleEntity& v, const TcVehicleWeaponSpec& spec, uint64_t& rng) {
    const float dp = deg_to_rad(spec.recoil_pitch_deg);
    const float dy = pv_rand_signed(rng) * deg_to_rad(spec.recoil_yaw_abs_deg);
    v.recoil_target_pitch = clamp_val(v.recoil_target_pitch + dp, -0.05f, 0.14f);
    v.recoil_target_yaw = clamp_val(v.recoil_target_yaw + dy, -0.06f, 0.06f);
    v.recoil_decrease_factor = std::max(4.0f, spec.recoil_decrease_factor);
}

inline void step_vehicle_recoil(VehicleEntity& v, float dt) {
    v.recoil_cam_pitch = lerp(v.recoil_cam_pitch, v.recoil_target_pitch, saturate(dt * 28.0f));
    v.recoil_cam_yaw   = lerp(v.recoil_cam_yaw,   v.recoil_target_yaw,   saturate(dt * 28.0f));
    const float rec = std::exp(-std::max(4.0f, v.recoil_decrease_factor) * dt);
    v.recoil_target_pitch *= rec;
    v.recoil_target_yaw *= rec;
    if (std::abs(v.recoil_target_pitch) < 1e-5f) v.recoil_target_pitch = 0.0f;
    if (std::abs(v.recoil_target_yaw) < 1e-5f) v.recoil_target_yaw = 0.0f;
    if (std::abs(v.recoil_cam_pitch) < 1e-5f && v.recoil_target_pitch == 0.0f) v.recoil_cam_pitch = 0.0f;
    if (std::abs(v.recoil_cam_yaw) < 1e-5f && v.recoil_target_yaw == 0.0f) v.recoil_cam_yaw = 0.0f;
}

inline float compute_fallback_recoil_mult(
    const KitLoadoutSelection& sel,
    bool crouched,
    bool prone,
    bool barrel_ebx_applied,
    bool ub_ebx_applied)
{
    float mult = 1.0f;
    const bool supported = (crouched || prone);
    if (!barrel_ebx_applied) {
        if (sel.barrel == BarrelAttachment::Suppressor) mult *= 0.92f;
        else if (sel.barrel == BarrelAttachment::HeavyBarrel) mult *= (supported ? 1.08f : 1.12f);
    }
    if (!ub_ebx_applied) {
        if (sel.underbarrel == UnderbarrelAttachment::Foregrip) mult *= (supported ? 0.80f : 0.72f);
        else if (sel.underbarrel == UnderbarrelAttachment::Bipod && supported) mult *= 0.32f;
    }
    return mult;
}

void orthonormalize_basis(Vec3& right, Vec3& up, Vec3& fwd) {
    fwd = normalize(fwd, { 0.0f, 0.0f, 1.0f });
    right = cross(up, fwd);
    if (length_sq(right) < 1e-6f) {
        const Vec3 alt_up = (std::abs(fwd.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
        right = cross(alt_up, fwd);
    }
    right = normalize(right, { 1.0f, 0.0f, 0.0f });
    up = normalize(cross(fwd, right), { 0.0f, 1.0f, 0.0f });
}

void sync_euler_from_basis(VehicleEntity& v) {
    v.pitch = std::asin(clamp_val(v.basis_fwd.y, -1.0f, 1.0f));
    if (v.basis_fwd.x * v.basis_fwd.x + v.basis_fwd.z * v.basis_fwd.z > 1e-4f) {
        v.yaw = std::atan2(v.basis_fwd.x, v.basis_fwd.z);
    }
    if (std::abs(v.basis_right.y) + std::abs(v.basis_up.y) > 1e-4f) {
        v.roll = std::atan2(-v.basis_right.y, v.basis_up.y);
    }
}

inline Vec3 canonical_vehicle_half_extents_sim(VehicleKind kind, const std::string& name_lo) {
    switch (kind) {
        case VehicleKind::StealthHeli:    return { 2.00f, 1.85f, 6.40f };
        case VehicleKind::Interceptor:       return { 1.00f, 0.72f, 2.45f };
        case VehicleKind::ATeamVan:   return { 1.08f, 1.15f, 2.60f };
        case VehicleKind::MobileAA:   return { 1.70f, 1.55f, 3.30f };
        case VehicleKind::Boat:       return { 1.45f, 0.90f, 3.60f };
        case VehicleKind::Heli:       return { 2.10f, 1.95f, 6.20f };
        case VehicleKind::BlackHawk:  return { 2.25f, 2.10f, 7.20f };
        case VehicleKind::A10Warthog: return { 6.80f, 2.10f, 7.50f };
        case VehicleKind::Jet:        return { 5.20f, 1.85f, 7.60f };
        case VehicleKind::Tank:
            if (name_lo.find("bmp") != std::string::npos || name_lo.find("lav") != std::string::npos ||
                name_lo.find("btr") != std::string::npos || name_lo.find("apc") != std::string::npos) {
                return { 1.55f, 1.35f, 3.15f };
            }
            return { 1.85f, 1.50f, 3.60f };
        default:
            if (name_lo.find("dpv") != std::string::npos || name_lo.find("atv") != std::string::npos) {
                return { 1.05f, 0.95f, 2.15f };
            }
            return { 1.15f, 1.05f, 2.35f };
    }
}

inline const VehicleTemplateSpec* match_vehicle_spec_sim(
    const LoadedLevel& level,
    VehicleKind kind,
    int32_t team,
    const std::string& name_lo)
{
    const VehicleTemplateSpec* best = nullptr;
    int best_score = -1;
    for (const auto& sp : level.vehicle_specs) {
        if (sp.kind != kind) continue;
        int score = 1;
        if (sp.team == team || sp.team == 0) score += 2;
        std::string tpl_lo = sp.template_name;
        for (char& ch : tpl_lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        static constexpr const char* kTokens[] = { "f35", "su47", "btr", "bmp", "lav", "apc", "dpv", "atv", "a10", "ka60", "uh60" };
        for (const char* tok : kTokens) {
            if (name_lo.find(tok) != std::string::npos && tpl_lo.find(tok) != std::string::npos) {
                score += 8;
            }
        }
        if (!sp.hardpoints.empty()) score += 1;
        if (score > best_score) {
            best_score = score;
            best = &sp;
        }
    }
    return best;
}

inline void compute_vehicle_obb_frame(
    const VehicleEntity& v,
    Vec3& out_center,
    Vec3& out_ax,
    Vec3& out_ay,
    Vec3& out_az)
{
    if (v.use_basis) {
        out_ax = normalize(v.basis_right, { 1.0f, 0.0f, 0.0f });
        out_ay = normalize(v.basis_up,    { 0.0f, 1.0f, 0.0f });
        out_az = normalize(v.basis_fwd,   { 0.0f, 0.0f, 1.0f });
    } else {
        const Mat4 rot = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
        out_ax = normalize(rot.right_axis(),   { 1.0f, 0.0f, 0.0f });
        out_ay = normalize(rot.up_axis(),      { 0.0f, 1.0f, 0.0f });
        out_az = normalize(rot.forward_axis(), { 0.0f, 0.0f, 1.0f });
    }
    const Vec3 hull_bottom = v.pos - out_ay * v.ground_offset_y;
    out_center = hull_bottom + out_ay * std::max(0.3f, v.obb_half_extents.y);
}

inline bool resolve_player_vs_vehicles_xz(
    PlayerState& player,
    const std::vector<VehicleEntity>& vehicles,
    float radius,
    float entity_height)
{
    bool adjusted = false;
    const float half_h = entity_height * 0.5f;
    for (const auto& v : vehicles) {
        if (v.player_occupied || v.broke_up) continue;
        Vec3 center{}, ax{}, ay{}, az{};
        compute_vehicle_obb_frame(v, center, ax, ay, az);
        const float hx = std::max(0.3f, v.obb_half_extents.x);
        const float hy = std::max(0.3f, v.obb_half_extents.y);
        const float hz = std::max(0.3f, v.obb_half_extents.z);

        const Vec3 p_mid = { player.pos.x, player.pos.y + half_h, player.pos.z };
        const Vec3 rel = p_mid - center;
        const float lx = dot(rel, ax);
        const float ly = dot(rel, ay);
        const float lz = dot(rel, az);

        if (ly + half_h <= -hy + 0.12f) continue; // Completely below hull
        if (ly - half_h + 0.45f >= hy) continue;  // Standing on top of vehicle roof

        const float clx = clamp_val(lx, -hx, hx);
        const float clz = clamp_val(lz, -hz, hz);
        const float dx = lx - clx;
        const float dz = lz - clz;
        const float d2 = dx * dx + dz * dz;
        if (d2 >= radius * radius) continue;

        Vec3 push_local{};
        if (d2 > 1e-8f) {
            const float d = std::sqrt(d2);
            const float pen = radius - d;
            push_local = { (dx / d) * pen, 0.0f, (dz / d) * pen };
        } else {
            const float pen_px = hx - lx;
            const float pen_nx = lx + hx;
            const float pen_pz = hz - lz;
            const float pen_nz = lz + hz;
            float min_pen = pen_px;
            Vec3 dir_l = { 1.0f, 0.0f, 0.0f };
            if (pen_nx < min_pen) { min_pen = pen_nx; dir_l = { -1.0f, 0.0f, 0.0f }; }
            if (pen_pz < min_pen) { min_pen = pen_pz; dir_l = { 0.0f, 0.0f, 1.0f }; }
            if (pen_nz < min_pen) { min_pen = pen_nz; dir_l = { 0.0f, 0.0f, -1.0f }; }
            push_local = dir_l * (min_pen + radius);
        }

        Vec3 world_push = ax * push_local.x + az * push_local.z;
        world_push.y = 0.0f;
        const float wp2 = world_push.x * world_push.x + world_push.z * world_push.z;
        if (wp2 > 1e-8f) {
            player.pos.x += world_push.x;
            player.pos.z += world_push.z;
            adjusted = true;
            const float inv_l = 1.0f / std::sqrt(wp2);
            const float nx = world_push.x * inv_l;
            const float nz = world_push.z * inv_l;
            const float vn = player.vel.x * nx + player.vel.z * nz;
            if (vn < 0.0f) {
                player.vel.x -= nx * vn;
                player.vel.z -= nz * vn;
            }
        }
    }
    return adjusted;
}

inline float sample_vehicle_roof_support_y(
    const std::vector<VehicleEntity>& vehicles,
    float px, float pz,
    float ref_y,
    float step_up = 0.55f)
{
    float best_y = -1e30f;
    for (const auto& v : vehicles) {
        if (v.player_occupied || v.broke_up) continue;
        Vec3 center{}, ax{}, ay{}, az{};
        compute_vehicle_obb_frame(v, center, ax, ay, az);
        const float hx = std::max(0.3f, v.obb_half_extents.x);
        const float hy = std::max(0.3f, v.obb_half_extents.y);
        const float hz = std::max(0.3f, v.obb_half_extents.z);
        const float dx = px - center.x;
        const float dz = pz - center.z;
        const float ax_h2 = ax.x * ax.x + ax.z * ax.z;
        const float az_h2 = az.x * az.x + az.z * az.z;
        if (ax_h2 < 1e-4f || az_h2 < 1e-4f) continue;
        const float lx = (dx * ax.x + dz * ax.z) / ax_h2;
        const float lz = (dx * az.x + dz * az.z) / az_h2;
        if (std::abs(lx) > hx + 0.24f || std::abs(lz) > hz + 0.24f) continue;
        const float clx = clamp_val(lx, -hx, hx);
        const float clz = clamp_val(lz, -hz, hz);
        const float roof_y = center.y + ay.y * hy + ax.y * clx + az.y * clz;
        if (roof_y <= ref_y + step_up && roof_y > best_y) {
            best_y = roof_y;
        }
    }
    return best_y;
}

} // namespace

Vec3 resolve_tc_cockpit_cam_offset(const LoadedLevel& level, int32_t cockpit_mesh_id, const Vec3& raw_offset) {
    if (cockpit_mesh_id < 0 || static_cast<size_t>(cockpit_mesh_id) >= level.meshes.size()) {
        return raw_offset;
    }
    std::string cname = level.meshes[static_cast<size_t>(cockpit_mesh_id)].name;
    for (char& ch : cname) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (cname.find("ah1z-cockpit") != std::string::npos || cname.find("ah1z_cockpit") != std::string::npos) {
        return { 0.00f, 0.20f, 1.80f };
    }
    if (cname.find("mi28_cockpit") != std::string::npos) {
        return { 0.00f, 1.10f, 1.95f };
    }
    if (cname.find("f18_cockpit") != std::string::npos) {
        return { 0.00f, 0.94f, 6.55f };
    }
    if (cname.find("su-35bm-e_cockpit1p") != std::string::npos) {
        return { 0.00f, 1.64f, 7.95f };
    }
    if (cname.find("venominterior") != std::string::npos) {
        return { 0.52f, -0.15f, 2.85f };
    }
    if (cname.find("kasatkainterior") != std::string::npos) {
        return { 0.48f, -0.17f, 2.85f };
    }
    if (cname.find("humveearmored_interior") != std::string::npos) {
        return { -0.42f, 0.66f, 0.10f };
    }
    return raw_offset;
}

SolidBox vehicle_box(const VehicleEntity& v) {
    SolidBox b;
    compute_vehicle_obb_frame(v, b.at, b.x, b.y, b.z);
    b.half = vec_max(v.obb_half_extents, { 0.3f, 0.3f, 0.3f });
    return b;
}

void assign_vehicle_mesh(VehicleEntity& v, const LoadedLevel& level) {
    std::string name_lo = v.template_name;
    if (!v.name.empty()) {
        if (!name_lo.empty()) name_lo.push_back(' ');
        name_lo += v.name;
    }
    for (char& ch : name_lo) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }

    const VehicleMeshSet* ms = nullptr;
    switch (v.kind) {
        case VehicleKind::StealthHeli:
            ms = &level.stealth_heli_meshes;
            v.max_hp = 1200.0f;
            v.collision_radius = 4.5f;
            break;
        case VehicleKind::Heli:
            if ((name_lo.find("littlebird") != std::string::npos || name_lo.find("ah6") != std::string::npos ||
                 name_lo.find("z11") != std::string::npos || name_lo.find("wz11") != std::string::npos) &&
                (level.scout_heli_meshes.body_mesh_id >= 0 || level.opfor_scout_heli_meshes.body_mesh_id >= 0)) {
                ms = (v.team == 2 && level.opfor_scout_heli_meshes.body_mesh_id >= 0)
                    ? &level.opfor_scout_heli_meshes : &level.scout_heli_meshes;
                v.max_hp = 850.0f;
            } else if (v.team == 2 && level.hind_meshes.body_mesh_id >= 0) {
                ms = &level.hind_meshes;
                v.max_hp = 1100.0f;
            } else {
                ms = (level.attack_heli_meshes.body_mesh_id >= 0) ? &level.attack_heli_meshes : &level.stealth_heli_meshes;
                v.max_hp = 1100.0f;
            }
            v.collision_radius = 4.5f;
            break;
        case VehicleKind::BlackHawk:
            if (v.team == 2 && level.opfor_blackhawk_meshes.body_mesh_id >= 0) {
                ms = &level.opfor_blackhawk_meshes;
            } else if (level.blackhawk_meshes.body_mesh_id >= 0) {
                ms = &level.blackhawk_meshes;
            } else if (v.team == 2 && level.hind_meshes.body_mesh_id >= 0) {
                ms = &level.hind_meshes;
            } else {
                ms = (level.attack_heli_meshes.body_mesh_id >= 0) ? &level.attack_heli_meshes : &level.stealth_heli_meshes;
            }
            v.max_hp = 1250.0f;
            v.collision_radius = 4.8f;
            break;
        case VehicleKind::A10Warthog:
            if (v.team == 2 && level.opfor_attack_jet_meshes.body_mesh_id >= 0) {
                ms = &level.opfor_attack_jet_meshes;
            } else {
                ms = (level.a10_meshes.body_mesh_id >= 0) ? &level.a10_meshes : &level.jet_meshes;
            }
            v.max_hp = 1350.0f; // Titanium bathtub armor!
            v.collision_radius = 6.2f;
            break;
        case VehicleKind::Jet:
            if ((name_lo.find("f35") != std::string::npos || name_lo.find("f-35") != std::string::npos) &&
                level.f35b_meshes.body_mesh_id >= 0) {
                ms = &level.f35b_meshes;
                v.max_hp = 900.0f;
            } else if (v.team == 2) {
                const bool want_su25 = (name_lo.find("su25") != std::string::npos) ||
                                       (name_lo.find("su-25") != std::string::npos) ||
                                       (name_lo.find("frogfoot") != std::string::npos);
                const bool want_su47 = (name_lo.find("su-47") != std::string::npos) ||
                                       (name_lo.find("su47") != std::string::npos) ||
                                       (name_lo.find("berkut") != std::string::npos);
                if (want_su25 && level.opfor_attack_jet_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_attack_jet_meshes;
                } else if (want_su47 && level.su47_meshes.body_mesh_id >= 0) {
                    ms = &level.su47_meshes;
                } else if (level.opfor_jet_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_jet_meshes;
                } else if (level.su47_meshes.body_mesh_id >= 0) {
                    ms = &level.su47_meshes;
                } else {
                    ms = &level.jet_meshes;
                }
                v.max_hp = want_su47 ? 1000.0f : (want_su25 ? 1200.0f : 900.0f);
            } else {
                ms = &level.jet_meshes;
                v.max_hp = 900.0f;
            }
            v.collision_radius = 6.0f;
            break;
        case VehicleKind::MobileAA:
            if (v.team == 2 && level.opfor_mobile_aa_meshes.body_mesh_id >= 0) {
                ms = &level.opfor_mobile_aa_meshes;
            } else if (level.mobile_aa_meshes.body_mesh_id >= 0) {
                ms = &level.mobile_aa_meshes;
            } else if (v.team == 2 && level.opfor_ifv_meshes.body_mesh_id >= 0) {
                ms = &level.opfor_ifv_meshes;
            } else if (v.team == 1 && level.lav_meshes.body_mesh_id >= 0) {
                ms = &level.lav_meshes;
            } else {
                ms = &level.tank_meshes;
            }
            v.max_hp = 1100.0f;
            v.collision_radius = 4.0f;
            break;
        case VehicleKind::Interceptor:
            ms = &level.interceptor_meshes;
            v.max_hp = 1000.0f;
            v.collision_radius = 2.8f;
            break;
        case VehicleKind::ATeamVan:
            ms = &level.ateam_van_meshes;
            v.max_hp = 900.0f;
            v.collision_radius = 3.2f;
            break;
        case VehicleKind::Tank:
            if (name_lo.find("btr90") != std::string::npos || name_lo.find("btr-90") != std::string::npos ||
                name_lo.find("btr") != std::string::npos) {
                if (level.btr90_meshes.body_mesh_id >= 0) {
                    ms = &level.btr90_meshes;
                } else if (v.team == 2 && level.opfor_ifv_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_ifv_meshes;
                } else if (level.lav_meshes.body_mesh_id >= 0) {
                    ms = &level.lav_meshes;
                } else {
                    ms = (v.team == 2 && level.opfor_tank_meshes.body_mesh_id >= 0)
                        ? &level.opfor_tank_meshes : &level.tank_meshes;
                }
            } else if (name_lo.find("bmp") != std::string::npos) {
                if (level.opfor_ifv_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_ifv_meshes;
                } else if (v.team == 2 && level.opfor_tank_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_tank_meshes;
                } else {
                    ms = &level.tank_meshes;
                }
            } else if (name_lo.find("aav") != std::string::npos || name_lo.find("amtrac") != std::string::npos) {
                ms = (level.aav_meshes.body_mesh_id >= 0) ? &level.aav_meshes :
                     ((level.lav_meshes.body_mesh_id >= 0) ? &level.lav_meshes : &level.tank_meshes);
            } else if (name_lo.find("lav") != std::string::npos || name_lo.find("bradley") != std::string::npos) {
                ms = (level.lav_meshes.body_mesh_id >= 0) ? &level.lav_meshes : &level.tank_meshes;
            } else if (name_lo.find("apc") != std::string::npos) {
                if (v.team == 2 && level.opfor_ifv_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_ifv_meshes;
                } else if (v.team == 1 && level.lav_meshes.body_mesh_id >= 0) {
                    ms = &level.lav_meshes;
                } else if (level.btr90_meshes.body_mesh_id >= 0) {
                    ms = &level.btr90_meshes;
                } else if (level.lav_meshes.body_mesh_id >= 0) {
                    ms = &level.lav_meshes;
                } else if (level.opfor_ifv_meshes.body_mesh_id >= 0) {
                    ms = &level.opfor_ifv_meshes;
                } else {
                    ms = (v.team == 2 && level.opfor_tank_meshes.body_mesh_id >= 0)
                        ? &level.opfor_tank_meshes : &level.tank_meshes;
                }
            } else {
                ms = (v.team == 2 && level.opfor_tank_meshes.body_mesh_id >= 0)
                    ? &level.opfor_tank_meshes : &level.tank_meshes;
            }
            v.max_hp = 1400.0f;
            v.collision_radius = 4.2f;
            break;
        case VehicleKind::Boat:
            if (v.team == 2 && level.opfor_boat_meshes.body_mesh_id >= 0) {
                ms = &level.opfor_boat_meshes;
            } else if (level.boat_meshes.body_mesh_id >= 0) {
                ms = &level.boat_meshes;
            } else {
                ms = &level.jeep_meshes;
            }
            v.max_hp = 750.0f;
            v.collision_radius = 3.2f;
            break;
        default:
            if (name_lo.find("vehicles/tow2") != std::string::npos) {
                ms = &level.tow_meshes;
            } else if (name_lo.find("vehicles/kornet") != std::string::npos) {
                ms = &level.kornet_meshes;
            } else if (name_lo.find("vdv") != std::string::npos && level.vdv_buggy_meshes.body_mesh_id >= 0) {
                ms = &level.vdv_buggy_meshes;
            } else if ((name_lo.find("growler") != std::string::npos || name_lo.find("itv") != std::string::npos) &&
                       level.growler_meshes.body_mesh_id >= 0) {
                ms = &level.growler_meshes;
            } else if (name_lo.find("dpv") != std::string::npos || name_lo.find("buggy") != std::string::npos) {
                if (v.team == 2 && level.vdv_buggy_meshes.body_mesh_id >= 0) {
                    ms = &level.vdv_buggy_meshes;
                } else if (level.dpv_meshes.body_mesh_id >= 0) {
                    ms = &level.dpv_meshes;
                } else if (level.growler_meshes.body_mesh_id >= 0) {
                    ms = &level.growler_meshes;
                } else {
                    ms = &level.jeep_meshes;
                }
            } else {
                ms = (v.team == 2 && level.opfor_jeep_meshes.body_mesh_id >= 0)
                    ? &level.opfor_jeep_meshes : &level.jeep_meshes;
            }
            v.max_hp = 500.0f;
            v.collision_radius = 2.8f;
            break;
    }

    // Preserve M4 AudioEngine trigger tokens on IFVs (so APC/BTR/MobileAA IFVs play lav_engine / bmp2_engine)
    if (ms == &level.lav_meshes &&
        name_lo.find("lav") == std::string::npos &&
        name_lo.find("bradley") == std::string::npos &&
        name_lo.find("linebacker") == std::string::npos) {
        v.name = v.name.empty() ? "LAV-25 IFV" : (v.name + " [LAV-25]");
    } else if (ms == &level.opfor_ifv_meshes &&
               name_lo.find("bmp") == std::string::npos) {
        v.name = v.name.empty() ? "BMP-2 IFV" : (v.name + " [BMP-2]");
    }

    const VehicleTemplateSpec* spec = match_vehicle_spec_sim(level, v.kind, v.team, name_lo);
    v.obb_half_extents = spec ? spec->half_extents : canonical_vehicle_half_extents_sim(v.kind, name_lo);

    v.hp = v.seen_hp = v.max_hp;
    v.damage_id = ms ? ms->damage_id : -1;
    if (ms) {
        const auto sets = VehicleMeshSets(level);
        v.mesh_set = static_cast<uint8_t>(std::find(sets.begin(), sets.end(), ms) - sets.begin());
        v.body_mesh_id = ms->body_mesh_id;
        v.main_rotor_mesh_id = ms->main_rotor_mesh_id;
        v.tail_rotor_mesh_id = ms->tail_rotor_mesh_id;
        v.main_rotor_offset = ms->main_rotor_offset;
        v.tail_rotor_offset = ms->tail_rotor_offset;
        v.mesh_scale = (ms->scale > 0.01f) ? ms->scale : 1.0f;
        v.cockpit_mesh_id = ms->cockpit_mesh_id;
        v.cockpit_cam_offset = resolve_tc_cockpit_cam_offset(level, ms->cockpit_mesh_id, ms->cockpit_cam_offset);
        v.interior_mesh_id = ms->interior_mesh_id;
        v.turret_mesh_id = ms->turret_mesh_id;
        v.turret_offset = ms->turret_offset;
        v.bone_roles = ms->bone_roles;
        if (v.kind == VehicleKind::Boat) {
            v.ground_offset_y = 0.0f;
        } else if (ms->body_mesh_id >= 0) {
            v.ground_offset_y = clamp_val(ms->ground_offset_y, 0.0f, 2.4f);
        } else {
            // Sensible fallback ONLY when body_mesh_id < 0 (synthetic/unloaded test mesh)
            v.ground_offset_y = (ms->ground_offset_y > 0.0f)
                ? clamp_val(ms->ground_offset_y, 0.0f, 2.4f)
                : (is_aircraft_kind(v.kind) ? 1.2f : 0.05f);
        }
    } else {
        v.interior_mesh_id = -1;
        v.ground_offset_y = (v.kind == VehicleKind::Boat) ? 0.0f : (is_aircraft_kind(v.kind) ? 1.2f : 0.05f);
    }

    // F-R4: Populate aircraft hardpoint count & valid pylon bitmask (safe even when load_vehicle_meshes=false)
    v.hardpoint_count = 0u;
    v.valid_hardpoint_mask = 0u;
    const std::vector<VehicleHardpoint>* hps = nullptr;
    if (ms && !ms->hardpoints.empty()) {
        hps = &ms->hardpoints;
    } else if (spec && !spec->hardpoints.empty()) {
        hps = &spec->hardpoints;
    }
    if (hps) {
        uint32_t valid_mask = 0u;
        uint8_t hp_cnt = 0u;
        for (const auto& hp : *hps) {
            if (hp.pylon_index >= 32u) continue;
            valid_mask |= (1u << hp.pylon_index);
            hp_cnt = std::max<uint8_t>(hp_cnt, static_cast<uint8_t>(hp.pylon_index + 1u));
        }
        v.hardpoint_count = hp_cnt;
        v.valid_hardpoint_mask = valid_mask;
    } else if (v.kind == VehicleKind::Jet || v.kind == VehicleKind::A10Warthog ||
               v.kind == VehicleKind::Heli || v.kind == VehicleKind::StealthHeli) {
        v.hardpoint_count = 6u;
        v.valid_hardpoint_mask = 0x3Fu;
    }

    init_vehicle_ammo(v);
}

void acquire_air_target_lock(
    VehicleEntity& v,
    const Vec3& aim_fwd,
    const std::vector<VehicleEntity>& vehicles)
{
    // Exact TC2 / AIX2 Objects_server.zip missile lock-on envelopes:
    //   - F/A-18 Sidewinder (USAIR_F18.tweak):   target.maxDistance 375, target.lockAngle 15
    //   - A-10 Maverick (AIX_A10.tweak):         target.maxDistance 450, target.lockAngle 15
    //   - Attack Chopper Hellfire/AA (AIX_AH64): target.maxDistance 350, target.lockAngle 15
    const float max_range = (v.kind == VehicleKind::A10Warthog)
        ? 450.0f
        : (is_fixed_wing_kind(v.kind) ? 375.0f : 350.0f);
    const float max_range2 = max_range * max_range;
    const float min_cos = std::cos(deg_to_rad(15.0f)); // TC2 target.lockAngle 15 deg half-angle cone!

    int32_t best_air_id = -1;
    float best_air_d2 = max_range2;
    Vec3 best_air_pos{};
    std::string best_air_name;

    int32_t best_gnd_id = -1;
    float best_gnd_d2 = max_range2;
    Vec3 best_gnd_pos{};
    std::string best_gnd_name;

    for (const auto& ov : vehicles) {
        if (ov.id == v.id || ov.is_wreck || ov.hp <= 0.0f || ov.team == v.team) continue;
        const Vec3 tgt_pos = ov.pos + Vec3{ 0.0f, 1.5f, 0.0f };
        const Vec3 to_t = tgt_pos - v.pos;
        const float d2 = length_sq(to_t);
        if (d2 < 225.0f || d2 > max_range2) continue;
        const float inv_d = 1.0f / std::sqrt(d2);
        const float cos_ang = dot(to_t * inv_d, aim_fwd);
        if (cos_ang < min_cos) continue;

        const bool is_air = is_aircraft_kind(ov.kind);
        if (is_air) {
            if (d2 < best_air_d2) {
                best_air_d2 = d2;
                best_air_id = ov.id;
                best_air_pos = tgt_pos;
                best_air_name = ov.name;
            }
        } else {
            // Prioritize enemy MobileAA SAMs on A-10 ground attack runs
            const float eff_d2 = (v.kind == VehicleKind::A10Warthog && ov.kind == VehicleKind::MobileAA) ? (d2 * 0.55f) : d2;
            if (eff_d2 < best_gnd_d2) {
                best_gnd_d2 = eff_d2;
                best_gnd_id = ov.id;
                best_gnd_pos = tgt_pos;
                best_gnd_name = ov.name;
            }
        }
    }

    const bool prefer_ground = (v.kind == VehicleKind::A10Warthog);
    if (prefer_ground && best_gnd_id >= 0) {
        v.lock_target_veh_id = best_gnd_id;
        v.lock_world_pos = best_gnd_pos;
        v.lock_target_name = best_gnd_name;
    } else if (best_air_id >= 0) {
        v.lock_target_veh_id = best_air_id;
        v.lock_world_pos = best_air_pos;
        v.lock_target_name = best_air_name;
    } else if (best_gnd_id >= 0) {
        v.lock_target_veh_id = best_gnd_id;
        v.lock_world_pos = best_gnd_pos;
        v.lock_target_name = best_gnd_name;
    } else {
        v.lock_target_veh_id = -1;
        v.lock_target_name.clear();
    }
}

namespace {

void deploy_countermeasure_flares(
    VehicleEntity& v,
    const Vec3& fwd,
    const Vec3& rgt,
    const Vec3& up,
    uint64_t& rng,
    std::vector<ParticleSpawnReq>& out_part,
    std::vector<AudioEvent>& out_audio,
    std::vector<FlareSpawnReq>* out_flares = nullptr)
{
    v.flares_cd = 6.0f;
    v.ffb_recoil_kick = std::max(v.ffb_recoil_kick, 0.35f);

    for (int k = 0; k < 8; ++k) {
        const float side = (k & 1) ? 1.0f : -1.0f;
        const float spread = 12.5f + static_cast<float>(k / 2) * 3.6f;
        const Vec3 eject_pos = v.pos - fwd * (3.8f + static_cast<float>(k / 2) * 0.7f) + rgt * (side * 2.2f) - up * 1.1f;
        const Vec3 eject_vel = v.vel * 0.48f - fwd * (16.0f + pv_next_f01(rng) * 8.0f) +
                               rgt * (side * spread + pv_rand_signed(rng) * 2.5f) -
                               up * (8.5f + pv_next_f01(rng) * 4.5f);

        // Sprint 12: Spawn 6 real physical drifting heat-signature decoy flares (4.5s) to spoof enemy SAM/A2A missiles!
        if (out_flares && k < 6) {
            FlareSpawnReq fr;
            fr.pos = eject_pos;
            fr.vel = eject_vel;
            fr.life = 4.5f;
            fr.team = static_cast<uint8_t>(v.team);
            fr.owner_veh_id = v.id;
            out_flares->push_back(fr);
        }

        ParticleSpawnReq fl;
        fl.pos = eject_pos;
        fl.vel = eject_vel;
        fl.color = { 1.0f, 0.96f, 0.72f, 1.0f };
        fl.size = 1.85f + pv_next_f01(rng) * 0.65f;
        fl.growth = 1.2f;
        fl.life = 2.6f + pv_next_f01(rng) * 0.6f;
        fl.type = ParticleType::ExplosionFire;
        fl.emissive = 9.5f;
        fl.drag = 0.85f;
        fl.gravity = 7.2f;
        out_part.push_back(fl);

        ParticleSpawnReq sm;
        sm.pos = eject_pos;
        sm.vel = eject_vel * 0.75f + Vec3{ pv_rand_signed(rng), pv_rand_signed(rng), pv_rand_signed(rng) } * 1.8f;
        sm.color = { 0.96f, 0.94f, 0.88f, 0.74f };
        sm.size = 2.0f;
        sm.growth = 3.6f;
        sm.life = 3.0f + pv_next_f01(rng) * 0.6f;
        sm.type = ParticleType::Smoke;
        sm.emissive = 0.0f;
        sm.drag = 1.2f;
        sm.gravity = 1.4f;
        out_part.push_back(sm);
    }

    AudioEvent fl_ev;
    fl_ev.type = SoundEventType::CustomSound;
    fl_ev.pos = v.pos;
    fl_ev.volume = 0.85f;
    fl_ev.pitch = 1.0f;
    fl_ev.is_player = true;
    fl_ev.sound_name = "flare";
    out_audio.push_back(std::move(fl_ev));

    out_audio.push_back({ SoundEventType::InterceptorTurbo, v.pos, 0.55f, 1.48f, true });
}

inline float sample_support_y(
    const TerrainData& terrain,
    const StaticCollider* collider,
    float wx, float wz,
    float ref_y, float step_up)
{
    if (collider && !collider->WalkableEmpty()) {
        return collider->SampleSupportHeight(terrain, wx, wz, ref_y, step_up);
    }
    return terrain.valid() ? sample_terrain_exact(terrain, wx, wz) : 0.0f;
}

inline float sample_player_foot_support_y(
    const TerrainData& terrain,
    const StaticCollider* collider,
    float wx, float wz,
    float ref_y, float step_up = 1.15f)
{
    const float terr_y = terrain.valid() ? sample_terrain_exact(terrain, wx, wz) : 0.0f;
    if (collider && !collider->WalkableEmpty()) {
        // Sprint 29: When standing inside a carved shell crater void at ground level,
        // only accept a walkable surface directly underfoot (e.g. high 2nd floor / bridge),
        // never a fringe footprint hit (r = 0.24m) on an adjacent building-corner apron!
        if (collider->IsPointInCraterVoid(wx, wz, ref_y)) {
            float exact_walk_y = 0.0f;
            if (collider->SampleWalkableSurface(wx, wz, ref_y, step_up, exact_walk_y)) {
                return terrain.valid() ? std::max(terr_y, exact_walk_y) : exact_walk_y;
            }
            return terr_y;
        }
        return collider->SampleSupportHeightFootprint(terrain, wx, wz, ref_y, step_up, 0.24f);
    }
    return terr_y;
}

Vec3 find_dry_spot_near(const TerrainData& terrain, float cx, float cz, float fallback_y) {
    if (!terrain.valid()) return { cx, fallback_y, cz };
    const float half_x = terrain.world_size_x * 0.46f;
    const float half_z = terrain.world_size_z * 0.46f;
    const float min_dry = terrain.water_height + 0.45f;

    float best_x = clamp_val(cx, -half_x, half_x);
    float best_z = clamp_val(cz, -half_z, half_z);
    float best_h = sample_terrain_exact(terrain, best_x, best_z);
    if (best_h >= min_dry) return { best_x, best_h, best_z };

    for (float r = 6.0f; r <= 80.0f; r += 6.0f) {
        for (int k = 0; k < 12; ++k) {
            const float ang = static_cast<float>(k) * (kTwoPi / 12.0f);
            const float tx = clamp_val(cx + std::cos(ang) * r, -half_x, half_x);
            const float tz = clamp_val(cz + std::sin(ang) * r, -half_z, half_z);
            const float th = sample_terrain_exact(terrain, tx, tz);
            if (th >= min_dry) {
                return { tx, th, tz };
            }
            if (th > best_h) {
                best_h = th;
                best_x = tx;
                best_z = tz;
            }
        }
    }
    return { best_x, std::max(best_h, terrain.water_height + 0.5f), best_z };
}

bool find_water_spot_near(
    const TerrainData& terrain,
    float cx, float cz,
    float max_radius,
    Vec3& out_pos,
    float& out_sea_yaw)
{
    if (!terrain.valid()) return false;
    const float half_x = terrain.world_size_x * 0.46f;
    const float half_z = terrain.world_size_z * 0.46f;
    const float water_y = terrain.water_height;

    bool found = false;
    float best_score = -1e30f;
    Vec3 best_p{};
    float best_yaw = 0.0f;

    for (float r = 8.0f; r <= max_radius; r += 4.0f) {
        for (int k = 0; k < 24; ++k) {
            const float ang = static_cast<float>(k) * (kTwoPi / 24.0f);
            const float tx = clamp_val(cx + std::cos(ang) * r, -half_x, half_x);
            const float tz = clamp_val(cz + std::sin(ang) * r, -half_z, half_z);
            const float th = sample_terrain_exact(terrain, tx, tz);
            if (th > water_y - 0.35f) continue; // Not open water

            // Measure open water room further outward from shore
            const float out_dx = tx - cx;
            const float out_dz = tz - cz;
            const float out_len = std::max(0.1f, std::sqrt(out_dx * out_dx + out_dz * out_dz));
            const float dir_x = out_dx / out_len;
            const float dir_z = out_dz / out_len;
            const float ahead_h = sample_terrain_exact(
                terrain,
                clamp_val(tx + dir_x * 12.0f, -half_x, half_x),
                clamp_val(tz + dir_z * 12.0f, -half_z, half_z));
            const float depth = clamp_val(water_y - th, 0.0f, 8.0f);
            float score = depth * 3.0f - std::abs(r - 24.0f) * 0.6f;
            if (ahead_h <= water_y - 0.5f) score += 18.0f;

            if (score > best_score) {
                best_score = score;
                best_p = { tx, water_y + 0.15f, tz };
                best_yaw = std::atan2(dir_x, dir_z);
                found = true;
            }
        }
    }

    if (found) {
        out_pos = best_p;
        out_sea_yaw = best_yaw;
    }
    return found;
}

// Sprint 43: Progressive Aircraft Water Submersion (> 2% submerged in water -> escalating damage,
// hydrodynamic drag, drowned rotors/engines, splash/bubble spray, and sinking to underwater seabed).
bool apply_aircraft_water_submersion(
    VehicleEntity& v,
    const TerrainData& terrain,
    float dt,
    uint64_t& rng,
    std::vector<ParticleSpawnReq>& out_part)
{
    if (!terrain.valid() || !is_aircraft_kind(v.kind) || v.is_wreck) {
        return false;
    }
    const float veh_h = is_fixed_wing_kind(v.kind) ? 3.8f : 3.6f;
    const float bottom_y = v.pos.y - v.ground_offset_y;
    const float submerge_m = terrain.water_height - bottom_y;
    const float submerge_frac = submerge_m / veh_h;

    if (submerge_frac <= 0.02f) {
        v.water_submerge_sec = std::max(0.0f, v.water_submerge_sec - dt * 0.85f);
        return false;
    }

    const float depth_01 = clamp_val((submerge_frac - 0.02f) / 0.98f, 0.0f, 1.0f);
    const bool fresh_entry = (v.water_submerge_sec <= 0.01f);
    v.water_submerge_sec += dt * (0.45f + 1.55f * depth_01);

    // Progressive escalating water damage (NEVER instant 1-frame destruction):
    // Barely touching >2% deals light splash/ingestion damage so pilot can pull up; staying submerged ramps faster until HP hits 0 and blows up!
    const float base_dps = v.max_hp * (0.045f + 0.165f * depth_01);
    const float ramp_mult = 1.0f + 0.55f * v.water_submerge_sec;
    const float tick_dmg = std::min(v.max_hp * 0.20f, base_dps * ramp_mult * dt);
    v.hp = std::max(0.0f, v.hp - tick_dmg);

    // Hydrodynamic drag, drowned engines/rotors, and negative buoyancy sinking toward the underwater seabed
    const float drag_xz = std::exp(-(2.4f + 4.2f * depth_01) * dt);
    const float drag_y  = std::exp(-(1.4f + 2.2f * depth_01) * dt);
    v.vel.x *= drag_xz;
    v.vel.z *= drag_xz;
    v.vel.y *= drag_y;
    v.turbo_active = false;
    if (depth_01 > 0.12f) {
        v.vel.y -= (3.8f + 5.2f * depth_01) * dt;
        v.vel.y = std::max(v.vel.y, -6.5f);
    }
    if (is_rotorcraft_kind(v.kind)) {
        v.rotor_rpm = lerp(v.rotor_rpm, 3.0f, saturate(dt * (2.0f + 3.0f * depth_01)));
    }
    v.airspeed = length(v.vel);

    if (fresh_entry) {
        v.ffb_jolt_x = pv_rand_signed(rng) * 0.55f;
        v.ffb_jolt_y = -clamp_val(0.35f + length(v.vel) * 0.012f, 0.35f, 0.90f);
        v.ffb_jolt_timer = 0.20f;
    }
    if (fresh_entry || pv_next_f01(rng) < (0.35f + 0.45f * depth_01)) {
        const int burst = fresh_entry ? 7 : 2;
        for (int k = 0; k < burst; ++k) {
            ParticleSpawnReq sp;
            const float ang = pv_next_f01(rng) * kTwoPi;
            const float rad = 0.8f + pv_next_f01(rng) * 2.8f;
            sp.pos = { v.pos.x + std::cos(ang) * rad,
                       std::min(terrain.water_height + 0.15f, v.pos.y + 0.6f),
                       v.pos.z + std::sin(ang) * rad };
            sp.vel = { std::cos(ang) * (2.5f + pv_next_f01(rng) * 5.0f),
                       (fresh_entry ? 4.5f : 1.8f) + pv_next_f01(rng) * 3.5f,
                       std::sin(ang) * (2.5f + pv_next_f01(rng) * 5.0f) };
            sp.color = { 0.86f, 0.94f, 1.0f, 0.68f };
            sp.size = fresh_entry ? 1.8f : 1.0f;
            sp.growth = 2.6f;
            sp.life = 0.55f + pv_next_f01(rng) * 0.45f;
            sp.type = ParticleType::Smoke;
            sp.emissive = 0.0f;
            sp.drag = 2.2f;
            sp.gravity = 5.5f;
            out_part.push_back(sp);
        }
    }
    return true;
}

} // namespace

const PlayerWeaponDef& get_player_weapon_def(int32_t idx) {
    return kPlayerWeapons[clamp_val(idx, 0, 4)];
}

void init_vehicle_ammo(VehicleEntity& v) {
    // Sprint 48: Authentic TC2/AIX2 finite vehicle weapon & explosive loadouts!
    //   - Light armor (K.I.T.T., A-Team Van, Humvee/Vodnik, Patrol Boat) & Transports: ZERO explosives!
    //   - Tanks (M1A2 / T-90): generous 40 main cannon shells + 600 coaxial MG rounds (TC2 USTNK_M1A2.tweak)
    //   - Mobile AA (Linebacker / Tunguska): 12 SAMs + 450 AA rounds (TC2 usaav_m6.tweak)
    //   - Fighter Jets: 600 gun + 6 A2A missiles + 4 Mk-82 bombs (TC2 USAIR_F18.tweak)
    //   - A-10 Warthog: 750 GAU-8 + 6 AGM-65 Mavericks + 6 Mk-82 bombs
    //   - Attack Choppers & StealthHeli: 600 chain gun + 16 Hydra-70 rockets + 8 Hellfire/TV missiles
    switch (v.kind) {
        case VehicleKind::Tank:
            v.primary_ammo_max = 600;
            v.secondary_ammo_max = 40;
            v.alt_ammo_max = 0;
            break;
        case VehicleKind::MobileAA:
            v.primary_ammo_max = 450;
            v.secondary_ammo_max = 12;
            v.alt_ammo_max = 0;
            break;
        case VehicleKind::Jet:
            v.primary_ammo_max = 600;
            v.secondary_ammo_max = 6;
            v.alt_ammo_max = 4;
            break;
        case VehicleKind::A10Warthog:
            v.primary_ammo_max = 750;
            v.secondary_ammo_max = 6;
            v.alt_ammo_max = 6;
            break;
        case VehicleKind::Heli:
        case VehicleKind::StealthHeli:
            v.primary_ammo_max = 600;
            v.secondary_ammo_max = 16;
            v.alt_ammo_max = 8;
            break;
        case VehicleKind::BlackHawk:
            // Transport chopper: unarmed pilot, kinetic door miniguns only (0 explosives)
            v.primary_ammo_max = 800;
            v.secondary_ammo_max = 0;
            v.alt_ammo_max = 0;
            break;
        case VehicleKind::Interceptor:
        case VehicleKind::ATeamVan:
        case VehicleKind::Jeep:
        case VehicleKind::Boat:
        default:
            // Light armor & hero cars/vans/boats: kinetic MG ONLY, ZERO explosives!
            v.primary_ammo_max = 500;
            v.secondary_ammo_max = 0;
            v.alt_ammo_max = 0;
            break;
    }
    v.primary_ammo = v.primary_ammo_max;
    v.secondary_ammo = v.secondary_ammo_max;
    v.alt_ammo = v.alt_ammo_max;
    v.rearm_accum = 0.0f;
    v.mounted_missile_mask = v.valid_hardpoint_mask;
}

void consume_mounted_missile_pylons(VehicleEntity& v, bool alt_ordnance, uint32_t count) {
    v.mounted_missile_mask &= v.valid_hardpoint_mask;
    if (v.valid_hardpoint_mask == 0u || v.hardpoint_count == 0u) {
        v.mounted_missile_mask = 0u;
        return;
    }
    if (v.secondary_ammo <= 0 && v.alt_ammo <= 0) {
        v.mounted_missile_mask = 0u;
        return;
    }
    const int32_t comb_ammo = std::max(0, v.secondary_ammo) + std::max(0, v.alt_ammo);
    const int32_t comb_max  = std::max(1, std::max(0, v.secondary_ammo_max) + std::max(0, v.alt_ammo_max));
    const uint32_t total_valid = static_cast<uint32_t>(std::popcount(v.valid_hardpoint_mask));
    if (alt_ordnance) {
        uint32_t cur_bits = static_cast<uint32_t>(std::popcount(v.mounted_missile_mask));
        uint32_t rem = std::max<uint32_t>(1u, count);
        while (rem > 0u && cur_bits > 1u && v.mounted_missile_mask != 0u) {
            bool cleared = false;
            for (uint32_t b = 0u; b < 32u; ++b) {
                const uint32_t bit = (1u << b);
                if ((v.mounted_missile_mask & bit) != 0u) {
                    v.mounted_missile_mask &= ~bit;
                    --cur_bits;
                    --rem;
                    cleared = true;
                    break;
                }
            }
            if (!cleared) break;
        }
        return;
    }
    const float frac = clamp_val(static_cast<float>(comb_ammo) / static_cast<float>(comb_max), 0.0f, 1.0f);
    uint32_t target_bits = static_cast<uint32_t>(std::ceil(frac * static_cast<float>(total_valid)));
    if (comb_ammo < comb_max && total_valid > 1u) {
        target_bits = std::min(target_bits, total_valid - 1u);
    }
    target_bits = clamp_val(target_bits, 1u, total_valid);
    uint32_t cur_bits = static_cast<uint32_t>(std::popcount(v.mounted_missile_mask));
    while (cur_bits > target_bits && v.mounted_missile_mask != 0u) {
        for (uint32_t b = 0u; b < 32u; ++b) {
            const uint32_t bit = (1u << b);
            if ((v.mounted_missile_mask & bit) != 0u) {
                v.mounted_missile_mask &= ~bit;
                --cur_bits;
                break;
            }
        }
    }
}

void sync_mounted_missile_mask_on_rearm(VehicleEntity& v) {
    if (v.valid_hardpoint_mask == 0u || v.hardpoint_count == 0u) {
        v.mounted_missile_mask = 0u;
        return;
    }
    if (v.secondary_ammo <= 0 && v.alt_ammo <= 0) {
        v.mounted_missile_mask = 0u;
        return;
    }
    if (v.secondary_ammo >= v.secondary_ammo_max && v.alt_ammo >= v.alt_ammo_max) {
        v.mounted_missile_mask = v.valid_hardpoint_mask;
        return;
    }
    const int32_t comb_ammo = std::max(0, v.secondary_ammo) + std::max(0, v.alt_ammo);
    const int32_t comb_max  = std::max(1, std::max(0, v.secondary_ammo_max) + std::max(0, v.alt_ammo_max));
    const uint32_t total_valid = static_cast<uint32_t>(std::popcount(v.valid_hardpoint_mask));
    const float frac = clamp_val(static_cast<float>(comb_ammo) / static_cast<float>(comb_max), 0.0f, 1.0f);
    uint32_t target_bits = std::max(1u, static_cast<uint32_t>(std::lround(frac * static_cast<float>(total_valid))));
    if (comb_ammo < comb_max && total_valid > 1u) {
        target_bits = std::min(target_bits, total_valid - 1u);
    }
    target_bits = std::min(target_bits, total_valid);
    v.mounted_missile_mask &= v.valid_hardpoint_mask;
    uint32_t cur_bits = static_cast<uint32_t>(std::popcount(v.mounted_missile_mask));
    while (cur_bits < target_bits) {
        bool added = false;
        for (uint32_t b = 0u; b < 32u; ++b) {
            const uint32_t bit = (1u << b);
            if ((v.valid_hardpoint_mask & bit) != 0u && (v.mounted_missile_mask & bit) == 0u) {
                v.mounted_missile_mask |= bit;
                ++cur_bits;
                added = true;
                break;
            }
        }
        if (!added) break;
    }
}

void sync_player_kit_gadgets(PlayerState& player, bool refill_ammo) {
    KitLoadoutSelection& sel = player.loadout.for_kit(player.kit);
    sel = SanitizeKitLoadout(player.kit, sel);
    const SidearmWeaponDef m9 = SidearmDefFor(sel, static_cast<uint8_t>(player.team));
    player.sidearm_max_ammo = m9.max_ammo;
    player.gadget1_max_ammo = GadgetAmmoFor(sel, sel.gadget1, player.tc.perks);
    player.gadget2_max_ammo = GadgetAmmoFor(sel, sel.gadget2, player.tc.perks);
    player.gadget3_max_ammo = KitGadgetDefaultAmmo(sel.gadget3);
    if (refill_ammo) {
        player.sidearm_ammo = m9.max_ammo;
        player.sidearm_reserve = m9.max_reserve;
        player.gadget1_ammo = player.gadget1_max_ammo;
        player.gadget2_ammo = player.gadget2_max_ammo;
        player.gadget3_ammo = player.gadget3_max_ammo;
        player.gadget1_cooldown = 0.0f;
        player.gadget2_cooldown = 0.0f;
        player.gadget3_cooldown = 0.0f;
        player.special_tool_ammo = 1;
        player.tactical_gear_ammo = 1;
    } else {
        player.sidearm_ammo = std::min(player.sidearm_ammo, player.sidearm_max_ammo);
        player.gadget1_ammo = std::min(player.gadget1_ammo, player.gadget1_max_ammo);
        player.gadget2_ammo = std::min(player.gadget2_ammo, player.gadget2_max_ammo);
        player.gadget3_ammo = std::min(player.gadget3_ammo, player.gadget3_max_ammo);
    }
}

void refill_player_ammo(PlayerState& player) {
    const int32_t mult = player.zombie_horde_mode ? 2 : 1;
    for (int i = 0; i < 5; ++i) {
        const KitId kid = static_cast<KitId>(i);
        const KitLoadoutSelection sel = SanitizeKitLoadout(kid, player.loadout.for_kit(kid));
        const PrimaryWeaponId pw = ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id));
        if (sel.tc_rules) {
            const auto shot = EvalTcShotBallistics(PrimarySpecFor(sel, kid, static_cast<uint8_t>(player.team)), sel);
            player.ammo[i] = shot.mag_size * mult;
            player.reserve_ammo[i] = shot.MaxReserve() * mult;
        } else if (pw != PrimaryWeaponId::KitDefault) {
            const PrimaryWeaponDef& pwd = GetPrimaryWeaponDef(pw, kid, static_cast<uint8_t>(player.team));
            player.ammo[i] = pwd.mag_size * (pwd.is_rocket_launcher ? 1 : mult);
            player.reserve_ammo[i] = pwd.max_reserve * mult;
        } else {
            player.ammo[i] = kPlayerWeapons[i].max_ammo * mult;
            player.reserve_ammo[i] = kPlayerWeapons[i].max_reserve * mult;
        }
    }
    player.grenades = player.max_grenades;
    sync_player_kit_gadgets(player, true);
}

void push_killfeed(PlayerState& player, const std::string& entry) {
    player.killfeed.push_back(entry);
    if (player.killfeed.size() > kMaxKillfeed) {
        player.killfeed.erase(player.killfeed.begin());
    }
}

void push_tc_score_event(PlayerState& player, const char* label, int32_t points, bool is_bonus) {
    if (!label || !label[0]) return;
    const uint8_t keep = std::min<uint8_t>(player.tc_score_count, 4u);
    for (int i = static_cast<int>(keep); i >= 1; --i) {
        player.tc_score_events[i] = player.tc_score_events[i - 1];
    }
    TcScoreEvent ev{};
    std::snprintf(ev.label, sizeof(ev.label), "%s", label);
    ev.points = points;
    ev.age_sec = 0.0f;
    ev.is_bonus = is_bonus;
    player.tc_score_events[0] = ev;
    player.tc_score_count = static_cast<uint8_t>(keep + 1u);
    // Sprint 53: Authentic TC cumulative streak total (+100 -> +150 -> +300 -> +450)
    if (player.tc_streak_timer <= 0.0f) {
        player.tc_streak_points = 0;
    }
    player.tc_streak_points += std::max(0, points);
    player.tc_streak_timer = 3.8f;
}

void VehicleEntity::init_basis_from_yaw_pitch(float yaw_rad, float pitch_rad, float roll_rad) {
    basis_fwd = forward_xz(yaw_rad);
    basis_right = right_xz(yaw_rad);
    basis_up = { 0.0f, 1.0f, 0.0f };

    if (std::abs(pitch_rad) > 1e-5f) {
        const float cp = std::cos(pitch_rad), sp = std::sin(pitch_rad);
        const Vec3 nf = basis_fwd * cp + basis_up * sp;
        const Vec3 nu = basis_up * cp - basis_fwd * sp;
        basis_fwd = nf;
        basis_up = nu;
    }
    if (std::abs(roll_rad) > 1e-5f) {
        const float cr = std::cos(roll_rad), sr = std::sin(roll_rad);
        const Vec3 nr = basis_right * cr - basis_up * sr;
        const Vec3 nu = basis_up * cr + basis_right * sr;
        basis_right = nr;
        basis_up = nu;
    }
    orthonormalize_basis(basis_right, basis_up, basis_fwd);
    use_basis = true;
    if (!chase_cam_init) {
        chase_cam_fwd = basis_fwd;
        chase_cam_up = basis_up;
        chase_cam_init = true;
    }
    yaw = yaw_rad;
    pitch = pitch_rad;
    roll = roll_rad;
}

Mat4 VehicleEntity::compute_transform() const {
    if (use_basis) {
        Mat4 rot;
        rot.m[0][0] = basis_right.x; rot.m[0][1] = basis_right.y; rot.m[0][2] = basis_right.z; rot.m[0][3] = 0.0f;
        rot.m[1][0] = basis_up.x;    rot.m[1][1] = basis_up.y;    rot.m[1][2] = basis_up.z;    rot.m[1][3] = 0.0f;
        rot.m[2][0] = basis_fwd.x;   rot.m[2][1] = basis_fwd.y;   rot.m[2][2] = basis_fwd.z;   rot.m[2][3] = 0.0f;
        rot.m[3][0] = 0.0f;          rot.m[3][1] = 0.0f;          rot.m[3][2] = 0.0f;          rot.m[3][3] = 1.0f;
        return Mat4::scale(mesh_scale) * rot * Mat4::translation(pos);
    }
    // Notice: rotation_x(-pitch) matches +pitch = nose UP in DirectX LH row-major
    return Mat4::scale(mesh_scale) *
           Mat4::rotation_yaw_pitch_roll(yaw, -pitch, roll) *
           Mat4::translation(pos);
}

Vec3 compute_vehicle_engine_bay_pos(const VehicleEntity& v) {
    Vec3 rgt{ 1.0f, 0.0f, 0.0f };
    Vec3 up{ 0.0f, 1.0f, 0.0f };
    Vec3 fwd{ 0.0f, 0.0f, 1.0f };
    if (v.use_basis) {
        rgt = v.basis_right;
        up  = v.basis_up;
        fwd = v.basis_fwd;
    } else {
        const Mat4 rot = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
        rgt = rot.right_axis();
        up  = rot.up_axis();
        fwd = rot.forward_axis();
    }
    const float sc = clamp_val(v.mesh_scale, 0.5f, 2.5f);
    Vec3 local_off{ 0.0f, 0.80f, 0.0f };
    switch (v.kind) {
        case VehicleKind::Jeep:       local_off = { 0.0f, 0.65f,  1.65f }; break; // Front hood
        case VehicleKind::Interceptor:       local_off = { 0.0f, 0.45f,  1.55f }; break; // Front hood
        case VehicleKind::ATeamVan:   local_off = { 0.0f, 0.60f,  1.85f }; break; // Front hood
        case VehicleKind::Tank:       local_off = { 0.0f, 1.05f, -2.25f }; break; // Rear engine deck
        case VehicleKind::MobileAA:   local_off = { 0.0f, 1.15f, -2.10f }; break; // Rear engine deck
        case VehicleKind::Heli:       local_off = { 0.0f, 1.65f, -0.45f }; break; // Upper turbine housing
        case VehicleKind::BlackHawk:  local_off = { 0.0f, 1.75f, -0.30f }; break; // Upper turbine housing
        case VehicleKind::StealthHeli:    local_off = { 0.0f, 1.55f, -0.55f }; break; // Upper turbine housing
        case VehicleKind::Jet:        local_off = { 0.0f, 0.55f, -4.20f }; break; // Aft fuselage / jet engine
        case VehicleKind::A10Warthog: local_off = { 0.0f, 1.10f, -3.60f }; break; // Aft twin-turbine nacelle
        case VehicleKind::Boat:       local_off = { 0.0f, 0.80f, -2.85f }; break; // Stern outboard/inboard engine
        default:                      local_off = { 0.0f, 0.80f,  0.00f }; break;
    }
    return v.pos + (rgt * local_off.x + up * local_off.y + fwd * local_off.z) * sc;
}

VehicleRenderState VehicleEntity::to_render_state() const {
    VehicleRenderState rs;
    rs.vehicle_id = id;
    rs.kind = kind;
    rs.body_mesh_id = body_mesh_id;
    rs.main_rotor_mesh_id = main_rotor_mesh_id;
    rs.tail_rotor_mesh_id = tail_rotor_mesh_id;
    rs.main_rotor_offset = main_rotor_offset;
    rs.tail_rotor_offset = tail_rotor_offset;
    rs.transform = compute_transform();
    rs.pos = pos;
    rs.yaw = yaw;
    rs.rotor_angle = rotor_angle;
    rs.speed = length(vel);
    rs.hp = hp;
    rs.max_hp = max_hp;
    rs.team = team;
    rs.player_occupied = player_occupied;
    rs.turbo_active = turbo_active;
    rs.is_wreck = is_wreck;
    const float hp_frac = clamp_val(hp / std::max(1.0f, max_hp), 0.0f, 1.0f);
    rs.damage_frac = is_wreck ? 1.0f : clamp_val(1.0f - hp_frac, 0.0f, 1.0f);
    rs.on_fire = is_wreck || disabled || dying_s > 0.0f || (hp_frac < 0.35f);
    rs.broke_up = is_wreck && broke_up;
    rs.turret_mesh_id = turret_mesh_id;
    rs.turret_offset = turret_offset;
    rs.turret_yaw = turret_yaw;
    rs.turret_pitch = turret_pitch;
    rs.interior_mesh_id = interior_mesh_id;
    rs.turret_barrel_skinned_independently =
        bone_roles.has_independent_barrel_bone && bone_roles.turret_bone_count > 1u;
    rs.hardpoint_count = hardpoint_count;
    rs.mounted_missile_mask = mounted_missile_mask & ~lost_pylons;
    rs.name = name;
    rs.mesh_set = mesh_set;
    return rs;
}

namespace {

std::string pv_to_lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool pv_contains(const std::string& hay, const char* needle) {
    return hay.find(needle) != std::string::npos;
}

// Classify a static placement's walkable surface so vehicles ONLY ever snap onto
// true carrier flight decks, road bridges, or ground-level concrete runways/helipads
// — NEVER onto building roofs, hangars, shelters, gas stations, guard towers, or cranes!
void classify_walkable_placement(
    const LoadedLevel& level,
    uint32_t placement_idx,
    bool& out_is_carrier,
    bool& out_is_carrier_bridge,
    bool& out_is_bridge,
    bool& out_is_flat_apron)
{
    out_is_carrier = false;
    out_is_carrier_bridge = false;
    out_is_bridge = false;
    out_is_flat_apron = false;
    if (placement_idx >= level.static_placements.size()) return;

    const auto& sp = level.static_placements[placement_idx];
    const std::string tlo = pv_to_lower(sp.template_name);
    const std::string plo = pv_to_lower(sp.mesh_path);
    std::string mlo;
    if (sp.mesh_id >= 0 && static_cast<size_t>(sp.mesh_id) < level.meshes.size()) {
        mlo = pv_to_lower(level.meshes[static_cast<size_t>(sp.mesh_id)].name);
    }
    auto any_has = [&](const char* kw) -> bool {
        return pv_contains(tlo, kw) || pv_contains(plo, kw) || pv_contains(mlo, kw);
    };

    if (any_has("carrier") || any_has("essex") || any_has("wasp") || any_has("nimitz") || any_has("ship_deck")) {
        out_is_carrier = true;
        out_is_carrier_bridge = any_has("bridge") || any_has("island");
        return;
    }

    const bool non_drivable =
        any_has("crane") || any_has("tower") || any_has("hangar") || any_has("shelter") ||
        any_has("house") || any_has("building") || any_has("bldg") || any_has("warehouse") ||
        any_has("lrgstrg") || any_has("station") || any_has("bunker") || any_has("wall") ||
        any_has("roof") || any_has("farm") || any_has("gatehouse") || any_has("lab_") ||
        any_has("map_tc_") || any_has("map_breach_") || any_has("coolingtower") ||
        any_has("dam_power") || any_has("sandbag") || any_has("crate") || any_has("plinth");
    if (non_drivable) return;

    if (any_has("bridge") || any_has("viaduct") || any_has("overpass")) {
        out_is_bridge = true;
        return;
    }

    if (any_has("airstrip") || any_has("runway") || any_has("helipad") ||
        any_has("concreteblock") || any_has("tarmac") || any_has("apron") ||
        any_has("pier") || any_has("dock") || any_has("ramp") || any_has("road")) {
        out_is_flat_apron = true;
    }
}

// Samples ONLY true vehicle-drivable decks (aircraft carrier flight decks over water,
// road bridges, or ground-level runway/helipad concrete slabs). Strictly ignores ALL building roofs!
bool sample_vehicle_drivable_deck(
    const LoadedLevel& level,
    const TerrainData& terrain,
    const StaticCollider* collider,
    float wx, float wz,
    float hint_y,
    bool allow_carrier_deck,
    bool allow_carrier_bridge,
    float& out_y,
    bool& out_on_carrier,
    bool& out_on_bridge)
{
    out_on_carrier = false;
    out_on_bridge = false;
    if (!collider || collider->WalkableEmpty()) return false;

    // Fast O(1) spatial grid early-out when no walkable triangle sits at (wx, wz)
    float any_y = 0.0f;
    if (!collider->SampleHighestDeck(wx, wz, any_y)) {
        return false;
    }

    const bool has_terr = terrain.valid();
    const float terr_y = has_terr ? sample_terrain_exact(terrain, wx, wz) : 0.0f;
    const float water_y = has_terr ? terrain.water_height : 0.0f;
    const bool over_water = !has_terr || (terr_y < water_y + 0.5f);

    bool found = false;
    float best_score = 1e30f; // lower is better
    float best_y = 0.0f;
    bool best_car = false;
    bool best_br = false;

    constexpr float kBaryEps = -2e-3f;
    constexpr float kAabbPad = 3e-3f;

    for (const auto& wt : collider->WalkableTris()) {
        if (collider->IsPlacementDisabled(wt.placement_idx)) continue;
        if (wx < wt.min_x - kAabbPad || wx > wt.max_x + kAabbPad ||
            wz < wt.min_z - kAabbPad || wz > wt.max_z + kAabbPad) {
            continue;
        }
        const float e0x = wt.v1.x - wt.v0.x, e0z = wt.v1.z - wt.v0.z;
        const float e1x = wt.v2.x - wt.v0.x, e1z = wt.v2.z - wt.v0.z;
        const float denom = e0x * e1z - e0z * e1x;
        if (std::abs(denom) < 1e-7f) continue;
        const float inv = 1.0f / denom;
        const float px = wx - wt.v0.x, pz = wz - wt.v0.z;
        const float u = (px * e1z - pz * e1x) * inv;
        if (u < kBaryEps || u > 1.0f - kBaryEps) continue;
        const float v = (e0x * pz - e0z * px) * inv;
        if (v < kBaryEps || (u + v) > 1.0f - kBaryEps) continue;

        const float hy = wt.v0.y + u * (wt.v1.y - wt.v0.y) + v * (wt.v2.y - wt.v0.y);

        bool is_car = false, is_car_br = false, is_br = false, is_apron = false;
        classify_walkable_placement(level, wt.placement_idx, is_car, is_car_br, is_br, is_apron);

        if (is_car) {
            if (!allow_carrier_deck || !over_water) continue;
            if (hy <= water_y + 2.5f) continue; // Reject underwater hull geometry
            if (is_car_br && !allow_carrier_bridge) continue;
            const float dh = std::abs(hy - hint_y);
            // Prefer exact match to spawn hint_y; never snap up to radar masts (> 6m above hint)
            if (hint_y > water_y + 2.5f && dh > 6.5f) continue;
            const float score = (hint_y > water_y + 2.5f) ? dh : std::abs(hy - (water_y + 19.5f));
            if (!found || score < best_score) {
                found = true;
                best_score = score;
                best_y = hy;
                best_car = true;
                best_br = false;
            }
        } else if (is_br) {
            // Road bridge: accept over water or when hint_y sits near the bridge deck (not underneath!)
            if (!over_water && std::abs(hy - hint_y) > 2.5f) continue;
            const float score = std::abs(hy - hint_y);
            if (!found || score < best_score) {
                found = true;
                best_score = score;
                best_y = hy;
                best_car = false;
                best_br = true;
            }
        } else if (is_apron) {
            // Flat ground runway / helipad / concrete pad ONLY within 1.5m of terrain
            if (has_terr && (hy > terr_y + 1.5f || hy < terr_y - 0.5f)) continue;
            if (has_terr && hy < water_y + 0.1f) continue;
            const float score = 10.0f + std::abs(hy - terr_y);
            if (!found || score < best_score) {
                found = true;
                best_score = score;
                best_y = hy;
                best_car = false;
                best_br = false;
            }
        }
    }

    if (found) {
        out_y = best_y;
        out_on_carrier = best_car;
        out_on_bridge = best_br;
    }
    return found;
}

// Returns true if ANY non-carrier, non-bridge building roof/canopy/shelter sits above (wx, wz)
// within [ground_y + 1.4m .. ground_y + 28m] across the vehicle's XZ footprint.
bool has_building_roof_above(
    const LoadedLevel& level,
    const StaticCollider* collider,
    float wx, float wz,
    float ground_y,
    float radius)
{
    if (!collider || collider->WalkableEmpty()) return false;
    const float pr = clamp_val(radius * 0.65f, 1.2f, 3.6f);
    const float pts[5][2] = {
        { wx, wz },
        { wx + pr, wz },
        { wx - pr, wz },
        { wx, wz + pr },
        { wx, wz - pr }
    };

    bool any_elevated = false;
    for (int k = 0; k < 5; ++k) {
        float hd = -1e30f;
        if (collider->SampleHighestDeck(pts[k][0], pts[k][1], hd) && hd > ground_y + 1.4f) {
            any_elevated = true;
            break;
        }
    }
    if (!any_elevated) return false;

    constexpr float kBaryEps = -2e-3f;
    constexpr float kAabbPad = 3e-3f;
    for (const auto& wt : collider->WalkableTris()) {
        if (collider->IsPlacementDisabled(wt.placement_idx)) continue;
        if (wt.max_y <= ground_y + 1.4f || wt.min_y > ground_y + 28.0f) continue;
        if (wx + pr < wt.min_x - kAabbPad || wx - pr > wt.max_x + kAabbPad ||
            wz + pr < wt.min_z - kAabbPad || wz - pr > wt.max_z + kAabbPad) {
            continue;
        }
        bool is_car = false, is_car_br = false, is_br = false, is_apron = false;
        classify_walkable_placement(level, wt.placement_idx, is_car, is_car_br, is_br, is_apron);
        if (is_car || is_br) continue;

        const float e0x = wt.v1.x - wt.v0.x, e0z = wt.v1.z - wt.v0.z;
        const float e1x = wt.v2.x - wt.v0.x, e1z = wt.v2.z - wt.v0.z;
        const float denom = e0x * e1z - e0z * e1x;
        if (std::abs(denom) < 1e-7f) continue;
        const float inv = 1.0f / denom;

        for (int k = 0; k < 5; ++k) {
            const float px = pts[k][0] - wt.v0.x;
            const float pz = pts[k][1] - wt.v0.z;
            const float u = (px * e1z - pz * e1x) * inv;
            if (u < kBaryEps || u > 1.0f - kBaryEps) continue;
            const float v = (e0x * pz - e0z * px) * inv;
            if (v < kBaryEps || (u + v) > 1.0f - kBaryEps) continue;
            const float hy = wt.v0.y + u * (wt.v1.y - wt.v0.y) + v * (wt.v2.y - wt.v0.y);
            if (hy > ground_y + 1.4f && hy <= ground_y + 28.0f) {
                return true;
            }
        }
    }
    return false;
}

bool overlaps_existing_grounded_vehicle(
    const std::vector<VehicleEntity>& vehicles,
    float wx, float wz,
    float my_radius,
    float ground_y)
{
    for (const auto& ov : vehicles) {
        if (!ov.grounded && ov.pos.y > ground_y + 8.0f) continue;
        const float min_d = std::max(5.5f, my_radius + ov.collision_radius + 1.25f);
        const float dx = wx - ov.pos.x;
        const float dz = wz - ov.pos.z;
        if (dx * dx + dz * dz < min_d * min_d) {
            return true;
        }
    }
    return false;
}

// Spiral-searches outward (r = 0, 4, 8, ..., max_r) for clean, flat, dry, open ground
// with ZERO building OBB overlap, ZERO building roof overhead, and ZERO vehicle stacking!
bool find_clean_ground_spawn(
    const LoadedLevel& level,
    const TerrainData& terrain,
    const StaticCollider* collider,
    const std::vector<VehicleEntity>& existing,
    float cx, float cz,
    float radius,
    float entity_height,
    bool is_aircraft,
    float max_search_r,
    Vec3& out_ground_pos)
{
    const bool has_terr = terrain.valid();
    const float half_x = has_terr ? terrain.world_size_x * 0.45f : 450.0f;
    const float half_z = has_terr ? terrain.world_size_z * 0.45f : 450.0f;
    const float min_dry = has_terr ? (terrain.water_height + 0.45f) : -1e9f;
    const float foot_r = clamp_val(radius, 1.8f, 3.6f);

    auto test_candidate = [&](float tx, float tz, float max_relief, bool check_veh_sep, Vec3& out_p) -> bool {
        if (std::abs(tx) > half_x || std::abs(tz) > half_z) return false;
        const float th = has_terr ? sample_terrain_exact(terrain, tx, tz) : 0.0f;
        if (has_terr && th < min_dry) return false;

        if (has_terr) {
            const float h1 = sample_terrain_exact(terrain, clamp_val(tx + foot_r, -half_x, half_x), tz);
            const float h2 = sample_terrain_exact(terrain, clamp_val(tx - foot_r, -half_x, half_x), tz);
            const float h3 = sample_terrain_exact(terrain, tx, clamp_val(tz + foot_r, -half_z, half_z));
            const float h4 = sample_terrain_exact(terrain, tx, clamp_val(tz - foot_r, -half_z, half_z));
            const float lo = std::min({ th, h1, h2, h3, h4 });
            const float hi = std::max({ th, h1, h2, h3, h4 });
            if (lo < terrain.water_height + 0.10f) return false;
            if ((hi - lo) > max_relief) return false;
        }

        if (collider) {
            Vec3 probe{ tx, th + 0.25f, tz };
            if (collider->ResolveCircleXZ(probe, radius + 0.55f, entity_height)) {
                return false;
            }
            if (has_building_roof_above(level, collider, tx, tz, th, radius)) {
                return false;
            }
        }

        if (check_veh_sep && overlaps_existing_grounded_vehicle(existing, tx, tz, radius, th)) {
            return false;
        }
        // Keep hero/procedural vehicles clear of explicit enemy map vehicle spawns (e.g. test arenas)
        if (check_veh_sep && existing.size() <= 9u) {
            for (const auto& msp : level.vehicle_spawns) {
                if (msp.team != 2) continue;
                const float dx = tx - msp.pos.x;
                const float dz = tz - msp.pos.z;
                const float min_d = std::max(12.0f, radius + 5.0f);
                if (dx * dx + dz * dz < min_d * min_d) {
                    return false;
                }
            }
        }

        float final_y = th;
        float apron_y = 0.0f;
        bool on_car = false, on_br = false;
        if (sample_vehicle_drivable_deck(level, terrain, collider, tx, tz, th, false, false, apron_y, on_car, on_br) &&
            !on_car && !on_br && (!has_terr || apron_y <= th + 1.5f)) {
            final_y = std::max(th, apron_y);
        }
        out_p = { tx, final_y, tz };
        return true;
    };

    const float pass_relief[2] = { is_aircraft ? 1.85f : 2.60f, is_aircraft ? 3.50f : 4.50f };
    const bool pass_sep[2] = { true, false };
    const float pass_max_r[2] = { max_search_r, max_search_r + 24.0f };

    for (int pass = 0; pass < 2; ++pass) {
        if (test_candidate(clamp_val(cx, -half_x, half_x), clamp_val(cz, -half_z, half_z),
                           pass_relief[pass], pass_sep[pass], out_ground_pos)) {
            return true;
        }
        for (float r = 4.0f; r <= pass_max_r[pass]; r += 4.0f) {
            for (int k = 0; k < 16; ++k) {
                const float ang = static_cast<float>(k) * (kTwoPi / 16.0f);
                const float tx = clamp_val(cx + std::cos(ang) * r, -half_x, half_x);
                const float tz = clamp_val(cz + std::sin(ang) * r, -half_z, half_z);
                if (test_candidate(tx, tz, pass_relief[pass], pass_sep[pass], out_ground_pos)) {
                    return true;
                }
            }
        }
    }
    return false;
}

} // namespace

void ground_unpiloted_aircraft(
    VehicleEntity& v,
    const TerrainData& terrain,
    const StaticCollider* collider)
{
    if (!is_aircraft_kind(v.kind)) return;

    v.ai_controlled = false;
    v.ai_air_assault = false;
    v.air_assault_phase = AirAssaultPhase::None;
    v.vel = {};
    v.airspeed = 0.0f;
    v.throttle = 0.0f;
    v.turbo_active = false;
    v.pitch = is_fixed_wing_kind(v.kind) ? 0.03f : 0.0f;
    v.roll = 0.0f;
    v.yaw = v.spawn_yaw;
    v.turret_yaw = v.spawn_yaw;
    v.turret_pitch = 0.0f;

    Vec3 pad = v.spawn_pos;
    if (terrain.valid()) {
        const float ty = sample_terrain_exact(terrain, pad.x, pad.z);
        const float water_y = terrain.water_height;
        const bool over_water = (ty < water_y + 0.5f);
        if (over_water) {
            // Preserve USS Essex carrier flight deck parking; if no deck under spawn_pos, find dry ground!
            float dk_y = 0.0f;
            if (collider && !collider->WalkableEmpty() &&
                collider->SampleWalkableSurface(pad.x, pad.z, pad.y + 1.5f, 2.0f, dk_y) &&
                dk_y > water_y + 2.5f) {
                pad.y = dk_y + v.ground_offset_y + 0.02f;
            } else {
                Vec3 dry = find_dry_spot_near(terrain, pad.x, pad.z, ty);
                pad = { dry.x, std::max(dry.y, water_y + 0.2f) + v.ground_offset_y + 0.02f, dry.z };
            }
        } else {
            // Over dry land: NEVER allow pad to stay airborne (> 2.0m above terrain)!
            const float expected_y = ty + v.ground_offset_y + 0.02f;
            if (pad.y > expected_y + 1.8f || pad.y < expected_y - 0.5f) {
                pad.y = expected_y;
            }
        }
    }

    v.spawn_pos = pad;
    v.pos = pad;
    v.grounded = true;
    if (is_rotorcraft_kind(v.kind)) {
        v.rotor_rpm = 12.0f;
    } else if (is_fixed_wing_kind(v.kind)) {
        v.init_basis_from_yaw_pitch(v.spawn_yaw, 0.03f, 0.0f);
    }
}

void init_vehicles_for_level(
    const LoadedLevel& level,
    const Vec3& player_spawn,
    float player_spawn_yaw,
    const StaticCollider* collider,
    std::vector<VehicleEntity>& out_vehicles,
    const Vec3* battlefront_center,
    const std::vector<int32_t>* balanced_cp_owners,
    bool enable_ai_pilots)
{
    out_vehicles.clear();
    const TerrainData& terrain = level.terrain;
    const Vec3 fwd = forward_xz(player_spawn_yaw);
    const Vec3 rgt = right_xz(player_spawn_yaw);
    const bool is_mp_subway = IsTcMap(level.mod_name, level.map_name); // no aircraft and no vehicles to speak of

    // Pick an exterior anchor for ground hero vehicles (never underground inside a tunnel!)
    auto is_subway_indoor_cp = [&](const ControlPointDef& cp) -> bool {
        const std::string cplo = pv_to_lower(cp.name);
        if (cplo.find("ticket") != std::string::npos || cplo.find("hall") != std::string::npos ||
            cplo.find("lockers") != std::string::npos || cplo.find("platform") != std::string::npos ||
            cplo.find("metro") != std::string::npos) {
            return true;
        }
        if (collider && !collider->Empty()) {
            const Vec3 p0 = cp.pos + Vec3{ 0.0f, 1.8f, 0.0f };
            if (!collider->HasLineOfSight(p0, p0 + Vec3{ 0.0f, 30.0f, 0.0f })) return true;
        }
        return false;
    };
    Vec3 hero_anchor = player_spawn;
    if (terrain.valid()) {
        const float ps_terr = sample_terrain_exact(terrain, player_spawn.x, player_spawn.z);
        const bool ps_roof = (collider && !collider->Empty()) &&
            !collider->HasLineOfSight(player_spawn + Vec3{ 0.0f, 1.8f, 0.0f }, player_spawn + Vec3{ 0.0f, 30.0f, 0.0f });
        if (player_spawn.y < ps_terr - 1.2f || ps_roof) {
            for (const auto& cp : level.control_points) {
                const float ct = sample_terrain_exact(terrain, cp.pos.x, cp.pos.z);
                if (is_mp_subway && is_subway_indoor_cp(cp)) continue;
                if (cp.pos.y >= ct - 1.2f && ct >= terrain.water_height + 0.2f) {
                    hero_anchor = { cp.pos.x, ct, cp.pos.z };
                    break;
                }
            }
        }
    }

    // 1. Always guarantee the iconic hero vehicles + player-ready F/A-18 Hornet & AH-64 Apache
    // right near player spawn (keep STEALTH_HELI at index 0 for camera presets & tests!).
    // On MP_Subway (Operation Metro), omit all aircraft and deploy exterior ground tactical vehicles!
    auto spawn_hero = [&](VehicleKind kind, const char* name, float f_off, float r_off, int32_t team_id = 1) {
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = kind;
        v.name = name;
        v.team = team_id;
        assign_vehicle_mesh(v, level);
        const bool is_air = is_aircraft_kind(kind);
        const Vec3 desired = hero_anchor + fwd * f_off + rgt * r_off;
        Vec3 clean_gnd{};
        if (!find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                     desired.x, desired.z, v.collision_radius,
                                     is_air ? 3.5f : 3.0f, is_air, 64.0f, clean_gnd)) {
            clean_gnd = find_dry_spot_near(terrain, desired.x, desired.z, hero_anchor.y);
            if (collider && collider->ResolveCircleXZ(clean_gnd, v.collision_radius + 0.5f, 3.0f) && terrain.valid()) {
                clean_gnd.y = std::max(sample_terrain_exact(terrain, clean_gnd.x, clean_gnd.z), terrain.water_height + 0.2f);
            }
        }
        clean_gnd.y = (terrain.valid() ? std::max(clean_gnd.y, terrain.water_height + 0.2f) : clean_gnd.y) + v.ground_offset_y + 0.02f;
        v.spawn_pos = clean_gnd;
        v.spawn_yaw = player_spawn_yaw;
        v.pos = clean_gnd;
        v.yaw = player_spawn_yaw;
        v.turret_yaw = player_spawn_yaw;
        v.turret_pitch = 0.0f;
        v.grounded = true;
        v.ai_reserved_for_player = (team_id == 1);
        v.ai_controlled = false;
        if (is_rotorcraft_kind(kind)) {
            v.rotor_rpm = 14.0f; // Idling rotor spin on helipad!
        } else if (is_fixed_wing_kind(kind)) {
            v.init_basis_from_yaw_pitch(player_spawn_yaw, 0.03f, 0.0f);
            v.throttle = 0.0f;
        }
        out_vehicles.push_back(std::move(v));
    };

    if (is_mp_subway) {
        spawn_hero(VehicleKind::Interceptor,     "K.I.T.T.",   12.0f, -6.0f, 1);
        spawn_hero(VehicleKind::ATeamVan, "A-TEAM VAN", 15.0f,  8.0f, 1);
        spawn_hero(VehicleKind::Jeep,     "HUMVEE",     22.0f,  0.0f, 1);
    } else {
        spawn_hero(VehicleKind::StealthHeli,    "STEALTH_HELI",          16.0f,  -8.0f);
        spawn_hero(VehicleKind::Interceptor,       "K.I.T.T.",         13.0f,   4.0f);
        spawn_hero(VehicleKind::ATeamVan,   "A-TEAM VAN",       16.0f,  12.0f);
        spawn_hero(VehicleKind::Jet,        "F/A-18 HORNET",    22.0f, -22.0f);
        spawn_hero(VehicleKind::Heli,       "AH-64 APACHE",     20.0f,  22.0f);
        spawn_hero(VehicleKind::A10Warthog, "A-10 WARTHOG",     32.0f, -12.0f);
        spawn_hero(VehicleKind::BlackHawk,  "UH-60 BLACK HAWK", 32.0f,  14.0f);
    }
    // Sprint 44: Never let the pad UH-60 Black Hawk sit idle when bots are active!
    // In 0-bot sandbox mode it stays cleanly parked & ready for the player.
    if (enable_ai_pilots && !out_vehicles.empty() && out_vehicles.back().kind == VehicleKind::BlackHawk) {
        auto& pad_bh = out_vehicles.back();
        pad_bh.ai_reserved_for_player = false;
        pad_bh.ai_controlled = true;
        pad_bh.ai_air_assault = true;
        pad_bh.max_hp = 2400.0f;
        pad_bh.hp = 2400.0f;
        pad_bh.air_assault_phase = AirAssaultPhase::Loading;
        pad_bh.air_assault_timer = -1.2f; // Brief 2s pad window so player can hop in immediately if desired
        pad_bh.air_assault_base_pos = pad_bh.spawn_pos;
    }

    // Sprint 14 + 18: Bonus player-ready F/A-18 Hornet parked flush on the map's aircraft carrier
    // flight deck (USS Essex / Wasp) — strictly verified as a real carrier deck (NEVER a crane or building roof!).
    if (!is_mp_subway && collider && !collider->WalkableEmpty() && out_vehicles.size() < kMaxVehicles) {
        Vec3 deck_pos{};
        float deck_yaw = player_spawn_yaw;
        if (collider->FindProminentElevatedDeck(terrain, deck_pos, deck_yaw)) {
            float verified_deck_y = 0.0f;
            bool deck_is_carrier = false;
            bool deck_is_bridge = false;
            const bool deck_over_water = !terrain.valid() ||
                (sample_terrain_exact(terrain, deck_pos.x, deck_pos.z) < terrain.water_height + 0.5f);
            const bool deck_valid =
                sample_vehicle_drivable_deck(level, terrain, collider, deck_pos.x, deck_pos.z,
                                             deck_pos.y, true, false,
                                             verified_deck_y, deck_is_carrier, deck_is_bridge) &&
                (deck_is_carrier || (deck_is_bridge && deck_over_water));
            if (deck_valid) {
                deck_pos.y = verified_deck_y;
                VehicleEntity v;
                v.id = static_cast<int32_t>(out_vehicles.size());
                v.kind = VehicleKind::Jet;
                v.name = "F/A-18 HORNET (DECK)";
                v.team = 1;
                assign_vehicle_mesh(v, level);
                const Vec3 parked = deck_pos + Vec3{ 0.0f, v.ground_offset_y + 0.02f, 0.0f };
                v.spawn_pos = parked;
                v.spawn_yaw = deck_yaw;
                v.pos = parked;
                v.yaw = deck_yaw;
                v.grounded = true;
                v.ai_reserved_for_player = true;
                v.ai_controlled = false;
                v.init_basis_from_yaw_pitch(deck_yaw, 0.03f, 0.0f);
                v.throttle = 0.0f;
                v.airspeed = 0.0f;
                v.vel = {};
                out_vehicles.push_back(std::move(v));

                // Sprint 29: Park a player-ready STEALTH_HELI cleanly on the USS Essex fly-bridge helipad
                // (or clear open carrier deck beside the fly-bridge ladder top, zero radar-mast clipping!)
                if (out_vehicles.size() < kMaxVehicles) {
                    Vec3 aw_pos{};
                    float aw_yaw = deck_yaw;
                    bool found_aw_pad = false;

                    auto is_clear_heli_pad = [&](float px, float pz, float ref_y, float& out_y) -> bool {
                        float cy = 0.0f;
                        if (!collider->SampleWalkableSurface(px, pz, ref_y + 1.0f, 1.2f, cy)) return false;
                        if (terrain.valid() && cy < terrain.water_height + 4.0f) return false;
                        static constexpr float kSkidPts[4][2] = { { 3.2f, 0.0f }, { -3.2f, 0.0f }, { 0.0f, 3.2f }, { 0.0f, -3.2f } };
                        for (int k = 0; k < 4; ++k) {
                            float sy = 0.0f;
                            if (!collider->SampleWalkableSurface(px + kSkidPts[k][0], pz + kSkidPts[k][1], cy + 0.8f, 0.8f, sy) ||
                                std::abs(sy - cy) > 0.85f) {
                                return false;
                            }
                        }
                        Vec3 probe{ px, cy + 0.65f, pz };
                        if (collider->ResolveCircleXZ(probe, 4.4f, 3.4f)) return false;
                        out_y = cy;
                        return true;
                    };

                    if (!level.ladders.empty()) {
                        const LadderZone& lz = level.ladders[0];
                        const Vec3 fn = normalize(Vec3{ lz.face_normal.x, 0.0f, lz.face_normal.z }, { 0.0f, 0.0f, 1.0f });
                        const Vec3 lt = { -fn.z, 0.0f, fn.x };
                        static constexpr float kFlyTry[13][2] = {
                            { -13.0f,  3.5f }, { -12.0f,  5.0f }, { -10.5f,  2.5f },
                            { -13.5f,  0.0f }, { -12.0f, -4.0f }, {  -8.5f,  4.5f },
                            {  -5.0f,  0.0f }, {  -6.5f,  3.5f }, {  -6.5f, -3.5f },
                            {  -9.0f,  0.0f }, {   4.5f,  5.5f }, {   4.5f, -5.5f }, { 8.0f, 0.0f }
                        };
                        for (int k = 0; k < 13; ++k) {
                            const float tx = lz.top_pos.x + fn.x * kFlyTry[k][0] + lt.x * kFlyTry[k][1];
                            const float tz = lz.top_pos.z + fn.z * kFlyTry[k][0] + lt.z * kFlyTry[k][1];
                            float py = 0.0f;
                            if (is_clear_heli_pad(tx, tz, lz.top_pos.y, py) && std::abs(py - lz.top_pos.y) <= 1.8f) {
                                aw_pos = { tx, py, tz };
                                aw_yaw = deck_yaw;
                                found_aw_pad = true;
                                break;
                            }
                        }
                    }
                    if (!found_aw_pad) {
                        const Vec3 dfwd = forward_xz(deck_yaw);
                        const Vec3 drgt = right_xz(deck_yaw);
                        static constexpr float kDeckTry[6][2] = {
                            { -18.0f,  5.0f }, { -18.0f, -5.0f }, { -26.0f,  0.0f },
                            {  18.0f,  6.0f }, {  18.0f, -6.0f }, { -12.0f, -8.5f }
                        };
                        for (int k = 0; k < 6; ++k) {
                            const float tx = deck_pos.x + dfwd.x * kDeckTry[k][0] + drgt.x * kDeckTry[k][1];
                            const float tz = deck_pos.z + dfwd.z * kDeckTry[k][0] + drgt.z * kDeckTry[k][1];
                            float py = 0.0f;
                            if (is_clear_heli_pad(tx, tz, deck_pos.y, py) && std::abs(py - deck_pos.y) <= 1.5f) {
                                aw_pos = { tx, py, tz };
                                aw_yaw = deck_yaw;
                                found_aw_pad = true;
                                break;
                            }
                        }
                    }
                    if (found_aw_pad) {
                        VehicleEntity aw;
                        aw.id = static_cast<int32_t>(out_vehicles.size());
                        aw.kind = VehicleKind::StealthHeli;
                        aw.name = "STEALTH_HELI (CARRIER)";
                        aw.team = 1;
                        assign_vehicle_mesh(aw, level);
                        const Vec3 parked_aw = aw_pos + Vec3{ 0.0f, aw.ground_offset_y + 0.02f, 0.0f };
                        aw.spawn_pos = parked_aw;
                        aw.spawn_yaw = aw_yaw;
                        aw.pos = parked_aw;
                        aw.yaw = aw_yaw;
                        aw.turret_yaw = aw_yaw;
                        aw.rotor_rpm = 14.0f;
                        aw.grounded = true;
                        aw.ai_reserved_for_player = true;
                        aw.ai_controlled = false;
                        out_vehicles.push_back(std::move(aw));
                    }
                }
            }
        }
    }

    const size_t hero_count = out_vehicles.size();

    // Pre-compute air_anchor & dry CP anchors per team so BOTH map vehicles and procedural CAP/armor
    // always have clean, dry, open-ground base pads (never floating in mid-air or on roofs!).
    Vec3 air_anchor = battlefront_center ? *battlefront_center : player_spawn;
    if (!battlefront_center && !level.control_points.empty()) {
        Vec3 sum{};
        for (const auto& cp : level.control_points) sum += cp.pos;
        air_anchor = sum / static_cast<float>(level.control_points.size());
    }
    const float base_alt = terrain.valid()
        ? std::max(sample_terrain_exact(terrain, air_anchor.x, air_anchor.z), terrain.water_height)
        : air_anchor.y;
    const float half_x = terrain.valid() ? terrain.world_size_x * 0.44f : 440.0f;
    const float half_z = terrain.valid() ? terrain.world_size_z * 0.44f : 440.0f;

    std::vector<Vec3> t1_dry_cps;
    std::vector<Vec3> t2_dry_cps;
    for (size_t ci = 0; ci < level.control_points.size(); ++ci) {
        const auto& cp = level.control_points[ci];
        const float cp_terr = terrain.valid() ? sample_terrain_exact(terrain, cp.pos.x, cp.pos.z) : cp.pos.y;
        const bool is_dry = !terrain.valid() || cp_terr >= terrain.water_height - 0.25f;
        if (!is_dry) continue;
        if (is_mp_subway && (is_subway_indoor_cp(cp) || (terrain.valid() && cp.pos.y < cp_terr - 1.2f))) continue; // Keep vehicles on exterior plazas!
        const int32_t owner = (balanced_cp_owners && ci < balanced_cp_owners->size())
            ? (*balanced_cp_owners)[ci]
            : cp.initial_team;
        if (owner == 1) t1_dry_cps.push_back(cp.pos);
        else if (owner == 2) t2_dry_cps.push_back(cp.pos);
    }
    if (t1_dry_cps.empty()) t1_dry_cps.push_back(hero_anchor);
    if (t2_dry_cps.empty()) {
        for (const auto& cp : level.control_points) {
            const float cp_terr = terrain.valid() ? sample_terrain_exact(terrain, cp.pos.x, cp.pos.z) : cp.pos.y;
            if (is_mp_subway && (is_subway_indoor_cp(cp) || (terrain.valid() && cp.pos.y < cp_terr - 1.2f))) continue;
            if (cp.initial_team == 0 && (!terrain.valid() || cp_terr >= terrain.water_height - 0.25f)) {
                t2_dry_cps.push_back(cp.pos);
            }
        }
    }

    // 2. Also populate real map vehicle spawns from GamePlayObjects.con
    // Sprint 44+45: Track EVERY combat vehicle category symmetrically per team so neither Wake Island
    // nor Karkand can starve one team of armor/air/AA or leave transport choppers sitting idle!
    int ai_us_jets = 0, ai_opfor_jets = 0;
    int ai_us_a10 = 0, ai_opfor_su47 = 0, ai_opfor_mig29 = 0;
    int ai_us_helis = 0, ai_opfor_helis = 0;
    int ai_us_transports = 1, ai_opfor_transports = 0; // 1 US pad UH-60 already placed above
    int ai_us_mobile_aa = 0, ai_opfor_mobile_aa = 0;
    int ai_us_tanks = 0, ai_opfor_tanks = 0;
    int ai_us_jeeps = 0, ai_opfor_jeeps = 0;
    // Helper: only check level.vehicle_spawns avoidance when placing hero/procedural vehicles,
    // NOT when relocating a map vehicle spawn itself!
    auto is_too_close_to_hero = [&](const VehicleSpawnDef& sp) -> bool {
        if (sp.team == 2) return false; // Never let a friendly hero pad erase an enemy map vehicle spawn!
        for (size_t i = 0; i < hero_count; ++i) {
            if (distance_sq(sp.pos, out_vehicles[i].pos) < 100.0f) {
                return true;
            }
        }
        return false;
    };
    const size_t map_veh_cap = (kMaxVehicles > 20u) ? (kMaxVehicles - 20u) : kMaxVehicles;
    for (const auto& sp : level.vehicle_spawns) {
        if (out_vehicles.size() >= map_veh_cap) break;
        if (is_mp_subway && (is_aircraft_kind(sp.kind) || sp.kind == VehicleKind::Boat)) continue;
        if (is_too_close_to_hero(sp)) continue;

        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = sp.kind;
        v.team = (sp.team == 2) ? 2 : 1;
        // Sprint 47: When Conquest-Assault CP balancing flipped a CP's ownership (e.g. Strike at Karkand),
        // align map-spawned ground vehicles near that FLIPPED CP to the new balanced owner!
        if (balanced_cp_owners && balanced_cp_owners->size() == level.control_points.size() &&
            !is_aircraft_kind(v.kind) && v.kind != VehicleKind::Boat) {
            float best_cp_d2 = 95.0f * 95.0f;
            int32_t near_owner = 0;
            bool near_flipped = false;
            for (size_t ci = 0; ci < level.control_points.size(); ++ci) {
                const float d2 = distance_sq(sp.pos, level.control_points[ci].pos);
                if (d2 < best_cp_d2) {
                    best_cp_d2 = d2;
                    near_owner = (*balanced_cp_owners)[ci];
                    near_flipped = (near_owner != level.control_points[ci].initial_team);
                }
            }
            if (near_flipped && (near_owner == 1 || near_owner == 2)) {
                v.team = near_owner;
            }
        }
        // Skip redundant excess map transport choppers beyond 2 active transports per team so none sit idle!
        if (v.kind == VehicleKind::BlackHawk) {
            if ((v.team == 1 && ai_us_transports >= 2) || (v.team == 2 && ai_opfor_transports >= 2)) {
                continue;
            }
        }
        v.template_name = sp.template_name;
        if (sp.template_name.empty()) v.name = sp.name; // else it is what the map calls the place, nothing to show a player
        const std::string tpl_lo = pv_to_lower(sp.template_name);
        if (tpl_lo.find("f35") != std::string::npos || tpl_lo.find("f-35") != std::string::npos) {
            v.name = "F-35B LIGHTNING II";
        } else if (tpl_lo.find("btr90") != std::string::npos || tpl_lo.find("btr-90") != std::string::npos ||
                   tpl_lo.find("btr") != std::string::npos) {
            v.name = "BTR-90 IFV";
        } else if (tpl_lo.find("dpv") != std::string::npos) {
            v.name = "DPV FAST ATTACK";
        } else if (v.kind == VehicleKind::Jet && v.team == 2) {
            const bool make_su47 = ((ai_opfor_jets & 1) == 1);
            if (v.name.empty() || v.name.find("SU-47") == std::string::npos) {
                v.name = make_su47 ? "SU-47 BERKUT" : "MIG-29 FULCRUM";
            }
        } else if (v.kind == VehicleKind::Heli && v.team == 2) {
            v.name = "MI-24 HIND";
        } else if (v.kind == VehicleKind::BlackHawk) {
            v.name = (v.team == 2) ? "MI-17 HIP TRANSPORT" : "UH-60 BLACK HAWK";
        } else if (v.name.empty()) {
            const auto is = [&](const char* part) { return tpl_lo.find(part) != std::string::npos; };
            switch (v.kind) {
                case VehicleKind::StealthHeli:    v.name = "STEALTH_HELI"; break;
                case VehicleKind::Interceptor:       v.name = "K.I.T.T."; break;
                case VehicleKind::ATeamVan:   v.name = "A-TEAM VAN"; break;
                case VehicleKind::Tank:
                    if (is("aav")) v.name = "AAV-7A1";
                    else if (is("lav") || is("bradley") || (is("apc") && v.team != 2)) v.name = "LAV-25 IFV";
                    else if (is("bmp") || is("apc")) v.name = "BMP-2 IFV";
                    else v.name = (v.team == 2) ? "T-90 MBT" : "M1A2 ABRAMS";
                    break;
                case VehicleKind::Heli:       v.name = (v.team == 2) ? "MI-24 HIND" : "AH-64 APACHE"; break;
                case VehicleKind::BlackHawk:  v.name = (v.team == 2) ? "MI-17 HIP TRANSPORT" : "UH-60 BLACK HAWK"; break;
                case VehicleKind::A10Warthog: v.name = "A-10 WARTHOG"; break;
                case VehicleKind::Jet:        v.name = (v.team == 2) ? "MIG-29 FULCRUM" : "F/A-18 HORNET"; break;
                case VehicleKind::MobileAA:   v.name = (v.team == 2) ? "2K22 TUNGUSKA SAM" : "M6 LINEBACKER AA"; break;
                case VehicleKind::Boat:       v.name = "PATROL BOAT"; break;
                default:                      v.name = (v.team == 2) ? "VODNIK FAV" : "HUMVEE"; break;
            }
        }
        assign_vehicle_mesh(v, level);

        Vec3 p = sp.pos;
        bool on_carrier = false;
        bool on_bridge = false;
        bool skip_spawn = false;
        const bool is_air = is_aircraft_kind(v.kind);
        if (terrain.valid()) {
            const float th = sample_terrain_exact(terrain, p.x, p.z);
            float deck_y = 0.0f;
            const bool allow_car_deck = is_air;
            const bool allow_car_bridge = is_rotorcraft_kind(v.kind);
            if (v.kind != VehicleKind::Boat &&
                sample_vehicle_drivable_deck(level, terrain, collider, p.x, p.z, sp.pos.y,
                                             allow_car_deck, allow_car_bridge,
                                             deck_y, on_carrier, on_bridge)) {
                p.y = deck_y + v.ground_offset_y + 0.02f;
            } else if (v.kind == VehicleKind::Boat) {
                p.y = std::max(th, terrain.water_height);
            } else if (th < terrain.water_height - 0.5f) {
                // Skip ground vehicles placed inside a flooded carrier well-deck over deep ocean!
                Vec3 clean_dry{};
                if (find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                            p.x, p.z, v.collision_radius,
                                            is_air ? 3.5f : 3.0f, is_air, 56.0f, clean_dry)) {
                    p = clean_dry;
                    p.y += v.ground_offset_y + 0.02f;
                } else {
                    skip_spawn = true;
                }
            } else {
                p.y = th + v.ground_offset_y + 0.02f;
            }
        }
        if (skip_spawn) continue;

        // Ensure zero building OBB overlap on dry land (spiral-search outward to clean open tarmac if blocked!)
        if (collider && v.kind != VehicleKind::Boat && !on_carrier && !on_bridge) {
            const float cur_gnd = terrain.valid() ? sample_terrain_exact(terrain, p.x, p.z) : (p.y - v.ground_offset_y);
            Vec3 col_p = { p.x, cur_gnd + 0.25f, p.z };
            const bool blocked_obb = collider->ResolveCircleXZ(col_p, v.collision_radius + 0.45f, is_air ? 3.5f : 3.0f);
            if (blocked_obb) {
                Vec3 clean_gnd{};
                if (find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                            p.x, p.z, v.collision_radius,
                                            is_air ? 3.5f : 3.0f, is_air, 40.0f, clean_gnd)) {
                    p = clean_gnd;
                    p.y += v.ground_offset_y + 0.02f;
                } else if (terrain.valid()) {
                    p.x = col_p.x;
                    p.z = col_p.z;
                    p.y = std::max(sample_terrain_exact(terrain, p.x, p.z), terrain.water_height + 0.2f) + v.ground_offset_y + 0.02f;
                }
            }
        } else if (collider && on_carrier && is_air) {
            // Keep carrier-deck aircraft cleanly clear of the carrier island superstructure walls
            Vec3 col_p = { p.x, (p.y - v.ground_offset_y) + 0.55f, p.z };
            if (collider->ResolveCircleXZ(col_p, v.collision_radius * 0.75f, 3.0f)) {
                float dy = 0.0f;
                if (collider->SampleWalkableSurface(col_p.x, col_p.z, (p.y - v.ground_offset_y) + 1.0f, 1.2f, dy) &&
                    (!terrain.valid() || dy > terrain.water_height + 3.0f)) {
                    p.x = col_p.x;
                    p.z = col_p.z;
                    p.y = dy + v.ground_offset_y + 0.02f;
                }
            }
        }

        v.spawn_pos = p;
        v.spawn_yaw = deg_to_rad(sp.yaw_deg);
        v.pos = p;
        v.yaw = v.spawn_yaw;
        v.turret_yaw = v.spawn_yaw;
        v.turret_pitch = 0.0f;
        v.grounded = (v.kind != VehicleKind::Boat);
        v.ai_orbit_phase = static_cast<float>(v.id) * 1.17f;

        // Assign symmetric per-team AI drivers/pilots to tanks, MobileAA, jeeps, attack helis, transports, and jets!
        // In 0-bot sandbox mode (enable_ai_pilots == false), EVERY aircraft stays cleanly parked & grounded on tarmac/deck!
        const bool is_hero_kind = (v.kind == VehicleKind::StealthHeli || v.kind == VehicleKind::Interceptor || v.kind == VehicleKind::ATeamVan);
        if (!is_hero_kind) {
            if (is_fixed_wing_kind(v.kind)) {
                const bool slot_ok = (v.team == 2) ? (ai_opfor_jets < 3) : (ai_us_jets < 3);
                if (slot_ok) {
                    const int air_idx = ai_us_jets + ai_opfor_jets;
                    if (enable_ai_pilots) {
                        v.ai_controlled = true;
                        v.pos.y += 95.0f + static_cast<float>(air_idx) * 10.0f;
                        v.init_basis_from_yaw_pitch(v.yaw, 0.0f, 0.0f);
                        v.vel = v.basis_fwd * 95.0f;
                        v.airspeed = 95.0f;
                        v.throttle = 0.78f;
                        v.grounded = false;
                    } else {
                        v.ai_controlled = false;
                        v.init_basis_from_yaw_pitch(v.yaw, 0.03f, 0.0f);
                        v.vel = {};
                        v.airspeed = 0.0f;
                        v.throttle = 0.0f;
                        v.grounded = true;
                    }
                    if (v.team == 2) {
                        ++ai_opfor_jets;
                        if (v.name.find("SU-47") != std::string::npos) ++ai_opfor_su47;
                        else ++ai_opfor_mig29;
                    } else {
                        ++ai_us_jets;
                        if (v.kind == VehicleKind::A10Warthog) ++ai_us_a10;
                    }
                }
            } else if (v.kind == VehicleKind::BlackHawk) {
                const int team_ord = (v.team == 2) ? ai_opfor_transports++ : ai_us_transports++;
                v.ai_reserved_for_player = !enable_ai_pilots;
                v.ai_controlled = enable_ai_pilots;
                v.ai_air_assault = enable_ai_pilots;
                v.max_hp = std::max(v.max_hp, 2400.0f);
                v.hp = v.max_hp;
                v.rotor_rpm = enable_ai_pilots ? 24.0f : 12.0f;
                v.grounded = true;
                v.air_assault_phase = enable_ai_pilots ? AirAssaultPhase::Loading : AirAssaultPhase::None;
                v.air_assault_timer = (team_ord > 0) ? -4.0f : 0.0f;
                v.air_assault_base_pos = v.spawn_pos;
            } else if (v.kind == VehicleKind::Heli) {
                const bool slot_ok = (v.team == 2) ? (ai_opfor_helis < 2) : (ai_us_helis < 2);
                if (slot_ok) {
                    const int h_idx = ai_us_helis + ai_opfor_helis;
                    if (enable_ai_pilots) {
                        v.ai_controlled = true;
                        v.rotor_rpm = 28.0f;
                        // Launch cleanly at NOE cruise altitude (+24..32m AGL) with forward airspeed so it never dives!
                        v.pos.y += 24.0f + static_cast<float>(h_idx) * 3.0f;
                        v.vel = forward_xz(v.yaw) * 24.0f;
                        v.grounded = false;
                    } else {
                        v.ai_controlled = false;
                        v.rotor_rpm = 12.0f;
                        v.vel = {};
                        v.grounded = true;
                    }
                    if (v.team == 2) ++ai_opfor_helis;
                    else ++ai_us_helis;
                }
            } else if (v.kind == VehicleKind::MobileAA) {
                const bool slot_ok = (v.team == 2) ? (ai_opfor_mobile_aa < 2) : (ai_us_mobile_aa < 2);
                if (slot_ok) {
                    v.ai_controlled = enable_ai_pilots;
                    if (v.team == 2) ++ai_opfor_mobile_aa;
                    else ++ai_us_mobile_aa;
                }
            } else if (v.kind == VehicleKind::Tank) {
                const bool slot_ok = (v.team == 2) ? (ai_opfor_tanks < 3) : (ai_us_tanks < 3);
                if (slot_ok) {
                    v.ai_controlled = enable_ai_pilots;
                    if (v.team == 2) ++ai_opfor_tanks;
                    else ++ai_us_tanks;
                }
            } else if (v.kind == VehicleKind::Jeep) {
                const bool slot_ok = (v.team == 2) ? (ai_opfor_jeeps < 3) : (ai_us_jeeps < 3);
                if (slot_ok) {
                    v.ai_controlled = enable_ai_pilots;
                    if (v.team == 2) ++ai_opfor_jeeps;
                    else ++ai_us_jeeps;
                }
            }
        }
        if (is_rotorcraft_kind(v.kind)) {
            v.rotor_rpm = std::max(v.rotor_rpm, 12.0f);
        } else if (is_fixed_wing_kind(v.kind) && !v.use_basis) {
            v.init_basis_from_yaw_pitch(v.yaw, 0.03f, 0.0f);
            v.throttle = 0.0f;
        }
        out_vehicles.push_back(std::move(v));
    }

    // Helper: pick a clean flat dry ground pad near a team's base CP for procedural CAP aircraft
    // so v.spawn_pos is ALWAYS solidly grounded (and 0-bot mode parks them cleanly on land!).
    auto pick_air_base_pad = [&](int32_t team_id, int ord, float radius, float ground_off) -> Vec3 {
        const auto& anchors = (team_id == 2 && !t2_dry_cps.empty()) ? t2_dry_cps : t1_dry_cps;
        Vec3 clean_gnd{};
        bool found_pad = false;
        const size_t n_anc = std::max<size_t>(1u, anchors.size());
        for (size_t attempt = 0; attempt < n_anc && !found_pad; ++attempt) {
            const Vec3 base_cp = anchors.empty()
                ? player_spawn
                : anchors[(static_cast<size_t>(ord) + attempt) % anchors.size()];
            const float ang = 0.55f + static_cast<float>(ord + static_cast<int>(attempt)) * 1.85f + ((team_id == 2) ? 1.1f : 0.0f);
            const float r = 24.0f + static_cast<float>(ord) * 10.0f;
            found_pad = find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                                base_cp.x + std::cos(ang) * r, base_cp.z + std::sin(ang) * r,
                                                radius, 3.6f, true, 96.0f, clean_gnd);
        }
        if (!found_pad) {
            const Vec3 base_cp = anchors.empty() ? player_spawn : anchors[static_cast<size_t>(ord) % anchors.size()];
            clean_gnd = find_dry_spot_near(terrain, base_cp.x + 28.0f, base_cp.z + 28.0f, base_alt);
            if (collider && collider->ResolveCircleXZ(clean_gnd, radius + 0.5f, 3.6f) && terrain.valid()) {
                clean_gnd.y = std::max(sample_terrain_exact(terrain, clean_gnd.x, clean_gnd.z), terrain.water_height + 0.2f);
            }
        }
        clean_gnd.y = (terrain.valid() ? std::max(clean_gnd.y, terrain.water_height + 0.2f) : clean_gnd.y) + ground_off + 0.02f;
        return clean_gnd;
    };

    // 3. Sprint 12 AIX2 Air Superiority & Active SAM Guarantee (omitted on MP_Subway indoor/urban battle!)
    for (int j = ai_opfor_jets; !is_mp_subway && j < 3 && out_vehicles.size() < kMaxVehicles; ++j) {
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = VehicleKind::Jet;
        v.team = 2;
        const bool make_su47 = (ai_opfor_su47 == 0) ? true : ((ai_opfor_mig29 == 0) ? false : ((j & 1) == 1));
        v.name = make_su47 ? "SU-47 BERKUT" : "MIG-29 FULCRUM";
        if (make_su47) ++ai_opfor_su47;
        else ++ai_opfor_mig29;
        assign_vehicle_mesh(v, level);
        const float ang = static_cast<float>(j) * (kTwoPi / 3.0f) + 0.65f;
        const float rad = 185.0f + static_cast<float>(j) * 45.0f;
        const Vec3 gnd_pad = pick_air_base_pad(2, j, v.collision_radius, v.ground_offset_y);
        const float yaw0 = wrap_angle(ang + kHalfPi);
        v.spawn_pos = gnd_pad;
        v.spawn_yaw = yaw0;
        v.ai_orbit_phase = ang;
        if (enable_ai_pilots) {
            Vec3 p{
                clamp_val(air_anchor.x + std::cos(ang) * rad, -half_x, half_x),
                base_alt + 118.0f + static_cast<float>(j) * 24.0f,
                clamp_val(air_anchor.z + std::sin(ang) * rad, -half_z, half_z)
            };
            v.pos = p;
            v.ai_controlled = true;
            v.grounded = false;
            v.init_basis_from_yaw_pitch(yaw0, 0.0f, 0.0f);
            v.vel = v.basis_fwd * 102.0f;
            v.airspeed = 102.0f;
            v.throttle = 0.82f;
        } else {
            v.pos = gnd_pad;
            v.ai_controlled = false;
            v.grounded = true;
            v.init_basis_from_yaw_pitch(yaw0, 0.03f, 0.0f);
            v.vel = {};
            v.airspeed = 0.0f;
            v.throttle = 0.0f;
        }
        out_vehicles.push_back(std::move(v));
    }

    // Sprint 21+45: Guarantee exact 3 vs 3 AI Jets (2x F/A-18 Hornet + 1x A-10 Warthog vs 2x MiG-29 + 1x Su-47)!
    for (int j = ai_us_jets; !is_mp_subway && j < 3 && out_vehicles.size() < kMaxVehicles; ++j) {
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        const bool make_a10 = (ai_us_a10 == 0 && j >= 1);
        v.kind = make_a10 ? VehicleKind::A10Warthog : VehicleKind::Jet;
        v.team = 1;
        v.name = make_a10 ? "A-10 WARTHOG" : "F/A-18 HORNET";
        if (make_a10) ++ai_us_a10;
        assign_vehicle_mesh(v, level);
        const float ang = static_cast<float>(j) * (kTwoPi / 3.0f) + 3.65f;
        const float rad = 195.0f + static_cast<float>(j) * 40.0f;
        const Vec3 gnd_pad = pick_air_base_pad(1, j + 2, v.collision_radius, v.ground_offset_y);
        const float yaw0 = wrap_angle(ang + kHalfPi);
        v.spawn_pos = gnd_pad;
        v.spawn_yaw = yaw0;
        v.ai_orbit_phase = ang;
        if (enable_ai_pilots) {
            Vec3 p{
                clamp_val(air_anchor.x + std::cos(ang) * rad, -half_x, half_x),
                base_alt + (make_a10 ? 102.0f : 124.0f) + static_cast<float>(j) * 14.0f,
                clamp_val(air_anchor.z + std::sin(ang) * rad, -half_z, half_z)
            };
            v.pos = p;
            v.ai_controlled = true;
            v.grounded = false;
            v.init_basis_from_yaw_pitch(yaw0, 0.0f, 0.0f);
            v.vel = v.basis_fwd * (make_a10 ? 92.0f : 102.0f);
            v.airspeed = make_a10 ? 92.0f : 102.0f;
            v.throttle = 0.80f;
        } else {
            v.pos = gnd_pad;
            v.ai_controlled = false;
            v.grounded = true;
            v.init_basis_from_yaw_pitch(yaw0, 0.03f, 0.0f);
            v.vel = {};
            v.airspeed = 0.0f;
            v.throttle = 0.0f;
        }
        out_vehicles.push_back(std::move(v));
    }

    // Sprint 45: Guarantee exact 2 vs 2 patrolling Attack Choppers (2x OPFOR Mi-24 Hind vs 2x US AH-64 Apache)!
    for (int h = ai_opfor_helis; !is_mp_subway && h < 2 && out_vehicles.size() < kMaxVehicles; ++h) {
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = VehicleKind::Heli;
        v.team = 2;
        v.name = "MI-24 HIND";
        assign_vehicle_mesh(v, level);
        const float ang = 1.9f + static_cast<float>(h) * kPi;
        const float rad = 140.0f + static_cast<float>(h) * 28.0f;
        const Vec3 gnd_pad = pick_air_base_pad(2, h + 4, v.collision_radius, v.ground_offset_y);
        const float yaw0 = wrap_angle(ang + kHalfPi);
        v.spawn_pos = gnd_pad;
        v.spawn_yaw = yaw0;
        v.yaw = yaw0;
        v.ai_orbit_phase = ang;
        if (enable_ai_pilots) {
            const float px = clamp_val(air_anchor.x + std::cos(ang) * rad, -half_x, half_x);
            const float pz = clamp_val(air_anchor.z + std::sin(ang) * rad, -half_z, half_z);
            const float local_surf = terrain.valid() ? std::max(sample_terrain_exact(terrain, px, pz), terrain.water_height) : base_alt;
            v.pos = { px, local_surf + 26.0f + static_cast<float>(h) * 4.0f, pz };
            v.vel = forward_xz(yaw0) * 24.0f;
            v.rotor_rpm = 30.0f;
            v.ai_controlled = true;
            v.grounded = false;
        } else {
            v.pos = gnd_pad;
            v.vel = {};
            v.rotor_rpm = 12.0f;
            v.ai_controlled = false;
            v.grounded = true;
        }
        out_vehicles.push_back(std::move(v));
    }

    for (int h = ai_us_helis; !is_mp_subway && h < 2 && out_vehicles.size() < kMaxVehicles; ++h) {
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = VehicleKind::Heli;
        v.team = 1;
        v.name = "AH-64 ESCORT";
        assign_vehicle_mesh(v, level);
        const float ang = static_cast<float>(h) * kPi + 3.4f;
        const float rad = 145.0f + static_cast<float>(h) * 28.0f;
        const Vec3 gnd_pad = pick_air_base_pad(1, h + 5, v.collision_radius, v.ground_offset_y);
        const float yaw0 = wrap_angle(ang + kHalfPi);
        v.spawn_pos = gnd_pad;
        v.spawn_yaw = yaw0;
        v.yaw = yaw0;
        v.ai_orbit_phase = ang;
        if (enable_ai_pilots) {
            const float px = clamp_val(air_anchor.x + std::cos(ang) * rad, -half_x, half_x);
            const float pz = clamp_val(air_anchor.z + std::sin(ang) * rad, -half_z, half_z);
            const float local_surf = terrain.valid() ? std::max(sample_terrain_exact(terrain, px, pz), terrain.water_height) : base_alt;
            v.pos = { px, local_surf + 28.0f + static_cast<float>(h) * 4.0f, pz };
            v.vel = forward_xz(yaw0) * 24.0f;
            v.rotor_rpm = 30.0f;
            v.ai_controlled = true;
            v.grounded = false;
        } else {
            v.pos = gnd_pad;
            v.vel = {};
            v.rotor_rpm = 12.0f;
            v.ai_controlled = false;
            v.grounded = true;
        }
        out_vehicles.push_back(std::move(v));
    }

    // Helper to spawn a balanced ground AI vehicle (MobileAA, Tank, or Jeep) at a team's dry CP
    // while NEVER placing an enemy vehicle right on top of player_spawn or overlapping any building!
    auto spawn_balanced_ground = [&](int32_t team_id, VehicleKind kind, const char* vname, int ordinal, const std::vector<Vec3>& anchors) {
        if (out_vehicles.size() >= kMaxVehicles) return;
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = kind;
        v.team = team_id;
        v.name = vname;
        assign_vehicle_mesh(v, level);

        Vec3 base_p = air_anchor;
        if (!anchors.empty()) {
            if (team_id == 2 && anchors.size() > 1u) {
                std::vector<Vec3> safe_a;
                for (const auto& a : anchors) {
                    if (distance_sq(a, player_spawn) >= 85.0f * 85.0f) safe_a.push_back(a);
                }
                if (!safe_a.empty()) base_p = safe_a[static_cast<size_t>(ordinal) % safe_a.size()];
                else base_p = anchors[static_cast<size_t>(ordinal) % anchors.size()];
            } else if (team_id == 1 && anchors.size() > 1u) {
                std::vector<Vec3> clear_a;
                for (const auto& a : anchors) {
                    if (distance_sq(a, player_spawn) >= 30.0f * 30.0f) clear_a.push_back(a);
                }
                if (!clear_a.empty()) base_p = clear_a[static_cast<size_t>(ordinal) % clear_a.size()];
                else base_p = anchors[static_cast<size_t>(ordinal) % anchors.size()];
            } else {
                base_p = anchors[static_cast<size_t>(ordinal) % anchors.size()];
            }
        }
        const float off_ang = 0.85f + static_cast<float>(ordinal) * 2.1f + (team_id == 1 ? 0.5f : 0.0f);
        const bool near_player_anchor = (distance_sq(base_p, player_spawn) < 25.0f * 25.0f);
        const float off_r = anchors.empty()
            ? (55.0f + static_cast<float>(ordinal) * 45.0f)
            : (near_player_anchor ? (28.0f + static_cast<float>(ordinal) * 7.0f) : (16.0f + static_cast<float>(ordinal) * 6.0f));
        const float desired_x = clamp_val(base_p.x + std::cos(off_ang) * off_r, -half_x, half_x);
        const float desired_z = clamp_val(base_p.z + std::sin(off_ang) * off_r, -half_z, half_z);
        Vec3 dry{};
        if (!find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                     desired_x, desired_z, v.collision_radius, 3.0f, false, 48.0f, dry)) {
            dry = find_dry_spot_near(terrain, desired_x, desired_z, base_alt);
            if (collider && collider->ResolveCircleXZ(dry, v.collision_radius + 0.5f, 3.0f) && terrain.valid()) {
                dry.y = std::max(sample_terrain_exact(terrain, dry.x, dry.z), terrain.water_height + 0.2f);
            }
        }
        dry.y += v.ground_offset_y + 0.02f;
        v.spawn_pos = dry;
        v.spawn_yaw = wrap_angle(std::atan2(air_anchor.x - dry.x, air_anchor.z - dry.z));
        v.pos = dry;
        v.yaw = v.spawn_yaw;
        v.turret_yaw = v.spawn_yaw;
        v.turret_pitch = 0.0f;
        v.ai_controlled = enable_ai_pilots;
        v.grounded = true;
        v.sam_launch_cd = 0.0f;
        out_vehicles.push_back(std::move(v));
    };

    // Sprint 45: Exact 2 vs 2 Mobile SAM/AA on real TC2/AIX2 maps (and >=2 OPFOR SAMs everywhere for Sprint 12 SAM guarantee)!
    // On MP_Subway, spawn tactical outdoor ground vehicles (LAV-25 / Jeep / Vodnik) on exterior Park & Street plazas!
    const bool is_real_combined_arms_map = !is_mp_subway && (level.vehicle_spawns.size() >= 4u);
    if (is_mp_subway) {
        if (!t2_dry_cps.empty()) {
            spawn_balanced_ground(2, VehicleKind::Jeep, "VODNIK FAV", 0, t2_dry_cps);
            spawn_balanced_ground(2, VehicleKind::Tank, "LAV-25 IFV", 1, t2_dry_cps);
        } else {
            spawn_balanced_ground(1, VehicleKind::Tank, "LAV-25 IFV", 0, t1_dry_cps);
        }
    } else {
        for (int s = ai_opfor_mobile_aa; s < 2; ++s) {
            spawn_balanced_ground(2, VehicleKind::MobileAA, "2K22 TUNGUSKA SAM", s, t2_dry_cps);
        }
        if (is_real_combined_arms_map) {
            for (int s = ai_us_mobile_aa; s < 2; ++s) {
                spawn_balanced_ground(1, VehicleKind::MobileAA, "M6 LINEBACKER AA", s, t1_dry_cps);
            }

            // Guarantee symmetric Armor & Fast Attack (at least 2 Tanks & 2 Jeeps per team, matching the higher side up to 3)!
            const int target_tanks = clamp_val(std::max(2, std::max(ai_us_tanks, ai_opfor_tanks)), 2, 3);
            const int target_jeeps = clamp_val(std::max(2, std::max(ai_us_jeeps, ai_opfor_jeeps)), 2, 3);
            for (int t = ai_us_tanks; t < target_tanks; ++t) {
                spawn_balanced_ground(1, VehicleKind::Tank, "M1A2 ABRAMS", t + 2, t1_dry_cps);
            }
            for (int t = ai_opfor_tanks; t < target_tanks; ++t) {
                spawn_balanced_ground(2, VehicleKind::Tank, "T-90 MBT", t + 2, t2_dry_cps);
            }
            for (int j = ai_us_jeeps; j < target_jeeps; ++j) {
                spawn_balanced_ground(1, VehicleKind::Jeep, "HUMVEE", j + 5, t1_dry_cps);
            }
            for (int j = ai_opfor_jeeps; j < target_jeeps; ++j) {
                spawn_balanced_ground(2, VehicleKind::Jeep, "VODNIK FAV", j + 5, t2_dry_cps);
            }
        }
    }

    // 4. Sprint 17: Guarantee a player-ready Naval Patrol Boat spawned on open water
    // right near the shoreline (within 65m of player spawn whenever water exists on the map!).
    if (!is_mp_subway && terrain.valid() && out_vehicles.size() < kMaxVehicles) {
        Vec3 boat_pos{};
        float boat_yaw = player_spawn_yaw;
        if (find_water_spot_near(terrain, player_spawn.x, player_spawn.z, 64.0f, boat_pos, boat_yaw)) {
            VehicleEntity v;
            v.id = static_cast<int32_t>(out_vehicles.size());
            v.kind = VehicleKind::Boat;
            v.team = 1;
            v.name = "PATROL BOAT";
            assign_vehicle_mesh(v, level);
            v.spawn_pos = boat_pos;
            v.spawn_yaw = boat_yaw;
            v.pos = boat_pos;
            v.yaw = boat_yaw;
            v.turret_yaw = boat_yaw;
            v.turret_pitch = 0.0f;
            v.grounded = false;
            v.ai_reserved_for_player = true;
            v.ai_controlled = false;
            out_vehicles.push_back(std::move(v));
        }
    }

    // 5. Sprint 20+44: Guarantee 2 vs 2 Active AI-Piloted Transport Choppers on BOTH Teams!
    auto spawn_ai_air_assault = [&](int32_t team_id, VehicleKind kind, const char* vname, const Vec3& base_hint, float stagger_sec) {
        if (out_vehicles.size() >= kMaxVehicles) return;
        VehicleEntity v;
        v.id = static_cast<int32_t>(out_vehicles.size());
        v.kind = kind;
        v.team = team_id;
        v.name = vname;
        assign_vehicle_mesh(v, level);

        Vec3 dry{};
        if (!find_clean_ground_spawn(level, terrain, collider, out_vehicles,
                                     clamp_val(base_hint.x, -half_x, half_x),
                                     clamp_val(base_hint.z, -half_z, half_z),
                                     v.collision_radius + 0.6f, 4.0f, true, 56.0f, dry)) {
            dry = find_dry_spot_near(terrain, clamp_val(base_hint.x, -half_x, half_x),
                                     clamp_val(base_hint.z, -half_z, half_z), base_alt);
            if (collider && collider->ResolveCircleXZ(dry, v.collision_radius + 1.2f, 4.0f) && terrain.valid()) {
                dry.y = std::max(sample_terrain_exact(terrain, dry.x, dry.z), terrain.water_height + 0.2f);
            }
        }
        dry.y = (terrain.valid() ? std::max(dry.y, terrain.water_height + 0.2f) : dry.y) + v.ground_offset_y + 0.02f;

        v.spawn_pos = dry;
        v.spawn_yaw = wrap_angle(std::atan2(air_anchor.x - dry.x, air_anchor.z - dry.z));
        v.pos = dry;
        v.yaw = v.spawn_yaw;
        v.turret_yaw = v.spawn_yaw;
        v.rotor_rpm = enable_ai_pilots ? 24.0f : 12.0f;
        v.grounded = true;
        v.ai_reserved_for_player = !enable_ai_pilots;
        v.ai_controlled = enable_ai_pilots;
        v.ai_air_assault = enable_ai_pilots;
        v.max_hp = std::max(v.max_hp, 2400.0f);
        v.hp = v.max_hp;
        v.air_assault_phase = enable_ai_pilots ? AirAssaultPhase::Loading : AirAssaultPhase::None;
        v.air_assault_timer = -stagger_sec;
        v.air_assault_base_pos = dry;
        v.air_assault_lz_pos = air_anchor;
        out_vehicles.push_back(std::move(v));
    };

    const int target_transports = is_mp_subway ? 0 : (is_real_combined_arms_map ? 2 : 1);
    for (int tr = ai_us_transports; tr < target_transports; ++tr) {
        const Vec3 base = t1_dry_cps[static_cast<size_t>(tr) % t1_dry_cps.size()] + Vec3{ 16.0f + tr * 14.0f, 0.0f, -14.0f };
        spawn_ai_air_assault(1, VehicleKind::BlackHawk, "UH-60 BLACK HAWK", base, static_cast<float>(tr) * 4.5f);
    }
    for (int tr = ai_opfor_transports; tr < target_transports; ++tr) {
        const Vec3 base = !t2_dry_cps.empty()
            ? (t2_dry_cps[static_cast<size_t>(tr) % t2_dry_cps.size()] + Vec3{ -16.0f - tr * 14.0f, 0.0f, 14.0f })
            : (air_anchor + Vec3{ 95.0f + tr * 22.0f, 0.0f, 65.0f });
        spawn_ai_air_assault(2, VehicleKind::BlackHawk, "MI-17 HIP TRANSPORT", base, static_cast<float>(tr) * 4.5f);
    }
}

namespace {

// Carries out one step of the player's velocity: walls, ceilings, steps, water, landing.
void move_and_land(
    float dt,
    const PlayerInputState& input,
    const TerrainData& terrain,
    const StaticCollider* collider,
    PlayerState& player,
    std::vector<VehicleEntity>& vehicles,
    uint64_t& rng,
    std::vector<ParticleSpawnReq>& out_part,
    std::vector<AudioEvent>& out_audio,
    const Vec3& fwd,
    const Vec3& rgt,
    float half_x,
    float half_z,
    float& post_hspd,
    const VehicleWrecks* wrecks,
    const PeopleAround* people)
{
    const auto roof_below = [&](float x, float z, float y) {
        const float roof = sample_vehicle_roof_support_y(vehicles, x, z, y, 0.55f);
        return wrecks ? std::max(roof, wrecks->SupportBelow(x, z, y, 0.55f)) : roof;
    };
    const Vec3 pre_move_pos = player.pos;
    bool pre_headroom_ok = true;
    float pre_room = 1e9f; // over his feet, before this step
    if (collider && !collider->CeilingEmpty()) {
        const float ent_h_pre = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        float pre_ceil_y = 0.0f;
        if (collider->SampleCeilingAbove(pre_move_pos.x, pre_move_pos.z, pre_move_pos.y + 0.25f, ent_h_pre + 2.5f, pre_ceil_y)) {
            pre_headroom_ok = (pre_move_pos.y + ent_h_pre <= pre_ceil_y - 0.04f);
            pre_room = pre_ceil_y - pre_move_pos.y;
        }
    }
    const float pre_step_y = player.pos.y;
    const float step_up = collider && collider->OnTcMap() && terrain.lowest_floor ? 0.55f : 1.15f;
    player.pos += player.vel * dt;

    // The highest floor or ground at or below this height. Too little head room never pushes anybody below what carries him.
    // Uphill the ground of the next step is above his feet; on TC maps nothing lies below it that he could be pushed onto
    const float uphill = collider && collider->OnTcMap() && terrain.lowest_floor ? step_up - 0.05f : 0.0f;
    const auto floor_below = [&](float x, float z, float y, float& out) {
        bool any = collider->SampleWalkableFootprint(x, z, y, 0.0f, 0.24f, out);
        const float ground = terrain.valid() ? sample_terrain_exact(terrain, x, z) : -1e30f;
        if (ground <= y + uphill && (!any || ground > out)) { out = ground; any = true; }
        if (!any) out = -1e30f;
        return any;
    };

    if (collider && !collider->CeilingEmpty()) {
        const float ent_h = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        float ceil_y = 0.0f;
        if (collider->SampleCeilingAbove(player.pos.x, player.pos.z, std::min(pre_step_y, player.pos.y) + 0.25f, ent_h + 2.5f, ceil_y) &&
            pre_step_y <= ceil_y - 0.15f) {
            float carried_y = 0.0f;
            floor_below(player.pos.x, player.pos.z, std::max(pre_step_y, player.pos.y) + 0.05f, carried_y);
            const float ceil_clamp_y = std::max(ceil_y - ent_h - 0.04f, carried_y);
            if (player.pos.y + ent_h > ceil_y - 0.04f) {
                if (player.vel.y <= 0.0f) {
                    player.pos.y = std::min(player.pos.y, ceil_clamp_y);
                } else {
                    player.pos.y = (pre_step_y <= ceil_clamp_y)
                        ? std::max(pre_step_y, ceil_clamp_y)
                        : std::min(player.pos.y, ceil_clamp_y);
                }
                if (player.vel.y > 0.0f) player.vel.y = 0.0f;
            }
        }
    }

    const bool is_metro_map = (collider != nullptr) && collider->OnTcMap();
    // The player gets the whole width of TC's soldier, which its cracks and gaps are made for
    const float soldier_r = is_metro_map && player.tc.move ? player.tc.move->radius : SoldierCapsuleRadius(is_metro_map);
    const float tall = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
    if (people) people->Slide(pre_move_pos, tall, dt, player.pos, player.vel);
    if (collider) {
        const Vec3 pre_col = player.pos;
        const float ent_h = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        if (collider->ResolveCircleXZ(player.pos, soldier_r, ent_h)) {
            const float push_x = player.pos.x - pre_col.x;
            const float push_z = player.pos.z - pre_col.z;
            const float push_len2 = push_x * push_x + push_z * push_z;
            if (push_len2 > 1e-8f) {
                const float inv_len = 1.0f / std::sqrt(push_len2);
                const float nx = push_x * inv_len;
                const float nz = push_z * inv_len;
                const float vn = player.vel.x * nx + player.vel.z * nz;
                if (vn < 0.0f) {
                    player.vel.x -= nx * vn;
                    player.vel.z -= nz * vn;
                }
            }
            // Still held, so from both sides: he does not squeeze through a gap that is narrower than he is
            Vec3 held = player.pos, was = pre_move_pos;
            if (is_metro_map && collider->ResolveCircleXZ(held, soldier_r - 0.03f, ent_h) && !collider->ResolveCircleXZ(was, soldier_r - 0.03f, ent_h)) {
                player.pos.x = pre_move_pos.x;
                player.pos.z = pre_move_pos.z;
                player.vel.x = player.vel.z = 0.0f;
            }
        }
    }
    {
        const float ent_h = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        resolve_player_vs_vehicles_xz(player, vehicles, soldier_r, ent_h);
        const Vec3 free = player.pos;
        if (wrecks && wrecks->ResolveCircle(player.pos, soldier_r, ent_h)) {
            const Vec3 out = normalize(Vec3{ player.pos.x - free.x, 0.0f, player.pos.z - free.z }, { 1.0f, 0.0f, 0.0f });
            const float into = player.vel.x * out.x + player.vel.z * out.z;
            if (into < 0.0f) { player.vel.x -= out.x * into; player.vel.z -= out.z * into; }
        }
    }

    player.pos.x = clamp_val(player.pos.x, -half_x, half_x);
    player.pos.z = clamp_val(player.pos.z, -half_z, half_z);

    if (is_metro_map && terrain.valid() && terrain.lowest_floor) {
        const auto ground_at = [&](float x, float z) { return terrain.is_open_at(x, z) ? -1e30f : sample_terrain_exact(terrain, x, z); };
        const bool above_ground = ground_at(pre_move_pos.x, pre_move_pos.z) <= pre_move_pos.y + step_up;
        const auto shut = [&](float x, float z) {
            for (const float h : { 0.60f, 1.00f, 1.45f }) {
                if (h > (player.prone ? 0.70f : (player.crouched ? 1.10f : 1.60f))) break;
                float t = 0.0f;
                Vec3 n{};
                // From within something solid, which a blast has put there, he gets out
                if (collider->RaycastSegment({ pre_move_pos.x, pre_step_y + h, pre_move_pos.z }, { x, player.pos.y + h, z }, t, n) && t > 0.0f) return true;
            }
            const float ground = ground_at(x, z);
            if (above_ground && ground > std::min(pre_step_y, player.pos.y) + step_up) return true; // TC has no floor below its ground
            float y = 0.0f;
            if (ground > -1e29f || collider->SampleWalkableFootprint(x, z, player.pos.y, step_up, 0.20f, y)) return false;
            // Over a gap narrower than a stride he goes on
            const float dx = x - pre_move_pos.x, dz = z - pre_move_pos.z, len = std::sqrt(dx * dx + dz * dz);
            if (!player.grounded || len < 1e-5f) return true;
            for (const float s : { 0.35f, 0.65f, 0.95f }) {
                if (collider->SampleWalkableFootprint(x + dx / len * s, z + dz / len * s, player.pos.y, 0.5f, 0.20f, y) && y >= player.pos.y - 0.5f) return false;
            }
            return true;
        };
        if (shut(player.pos.x, player.pos.z)) {
            if (!shut(player.pos.x, pre_move_pos.z)) {
                player.pos.z = pre_move_pos.z;
                player.vel.z = 0.0f;
            } else if (!shut(pre_move_pos.x, player.pos.z)) {
                player.pos.x = pre_move_pos.x;
                player.vel.x = 0.0f;
            } else {
                player.pos.x = pre_move_pos.x;
                player.pos.z = pre_move_pos.z;
                player.vel.x = player.vel.z = 0.0f;
            }
        }
    }
    if (people && people->Blocks(pre_move_pos, tall, dt, player.pos)) { // between somebody and a wall
        player.pos.x = pre_move_pos.x;
        player.pos.z = pre_move_pos.z;
        player.vel.x = player.vel.z = 0.0f;
    }

    const float post_veh_sup = roof_below(player.pos.x, player.pos.z, player.pos.y);
    float post_sup = std::max(
        sample_player_foot_support_y(terrain, collider, player.pos.x, player.pos.z, player.pos.y, step_up),
        post_veh_sup);
    if (is_metro_map && post_sup < player.pos.y - 0.3f) {
        // Over a gap narrower than his body its rims carry him: he would be pushed out through a wall further down
        float rim = 0.0f;
        if (collider->SampleWalkableFootprint(player.pos.x, player.pos.z, player.pos.y, 0.05f, soldier_r, rim) && rim > post_sup + 0.3f) {
            Vec3 in{ player.pos.x, rim - 0.5f, player.pos.z };
            const Vec3 over = in;
            if (collider->ResolveCircleXZ(in, soldier_r, tall)) {
                Vec3 again = in;
                const bool shut_in = collider->ResolveCircleXZ(again, soldier_r - 0.02f, tall) && distance_sq(again, in) > 0.02f * 0.02f;
                if (shut_in || distance_sq(in, over) > soldier_r * soldier_r) post_sup = rim;
            }
        }
    }
    if (collider && !collider->CeilingEmpty()) {
        const float ent_h_chk0 = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        float cy0 = 0.0f;
        if (collider->SampleCeilingAbove(player.pos.x, player.pos.z, std::min(pre_step_y, player.pos.y) + 0.25f, ent_h_chk0 + 2.5f, cy0) &&
            pre_step_y <= cy0 - 0.15f &&
            post_sup + ent_h_chk0 > cy0 - 0.04f) {
            float lower_walk = 0.0f, carried_y = 0.0f;
            floor_below(player.pos.x, player.pos.z, std::max(pre_step_y, player.pos.y) + 0.05f, carried_y);
            if (floor_below(player.pos.x, player.pos.z, cy0 - ent_h_chk0 - 0.04f, lower_walk) &&
                lower_walk >= std::max(std::min(pre_step_y, player.pos.y) - 2.0f, carried_y - 0.005f)) {
                post_sup = std::max(lower_walk, post_veh_sup);
            } else if (pre_step_y + ent_h_chk0 <= cy0 - 0.04f &&
                       std::abs(player.pos.x - pre_move_pos.x) <= 1e-4f &&
                       std::abs(player.pos.z - pre_move_pos.z) <= 1e-4f) {
                post_sup = std::min(post_sup, pre_step_y);
            }
        }
    }
    // Head-clearance horizontal barrier: prevent stepping/sliding horizontally onto elevated curbs/ledges
    // under a low ceiling overhang where standing height exceeds ceiling clearance; if already grazing
    // a ceiling (!pre_headroom_ok), still allow flat/downward escape moves (<= +0.05m) while blocking upward steps.
    if (collider && !collider->CeilingEmpty() &&
        (std::abs(player.pos.x - pre_move_pos.x) > 1e-4f || std::abs(player.pos.z - pre_move_pos.z) > 1e-4f)) {
        const float ent_h_chk = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        // Below a slope that comes down on him every step costs little: on TC maps the room must not shrink at all
        const auto worse = [&](float floor_y, float ceiling_y) {
            return is_metro_map ? ceiling_y - floor_y < pre_room - 0.005f : floor_y > pre_move_pos.y + 0.05f;
        };
        auto test_headroom_xz = [&](float tx, float tz, float& out_sup) -> bool {
            const float vsup = roof_below(tx, tz, player.pos.y);
            const float fsup = sample_player_foot_support_y(terrain, collider, tx, tz, player.pos.y, step_up);
            out_sup = std::max(fsup, vsup);
            float cy = 0.0f;
            if (collider->SampleCeilingAbove(tx, tz, std::min(player.pos.y, out_sup) + 0.25f, ent_h_chk + 2.5f, cy) &&
                pre_move_pos.y <= cy - 0.15f) {
                if (out_sup + ent_h_chk > cy - 0.04f) {
                    float lower_walk = 0.0f, carried_y = 0.0f;
                    floor_below(tx, tz, std::max(pre_step_y, player.pos.y) + 0.05f, carried_y);
                    if (floor_below(tx, tz, cy - ent_h_chk - 0.04f, lower_walk) &&
                        lower_walk >= std::max(std::min(pre_step_y, player.pos.y) - 2.0f, carried_y - 0.005f)) {
                        out_sup = std::max(lower_walk, vsup);
                        if (out_sup + ent_h_chk <= cy - 0.04f) return true;
                    }
                    return !(pre_headroom_ok || worse(out_sup, cy));
                }
            }
            return true;
        };
        float dest_ceil_y = 0.0f;
        if (collider->SampleCeilingAbove(player.pos.x, player.pos.z, std::min(player.pos.y, post_sup) + 0.25f, ent_h_chk + 2.5f, dest_ceil_y) &&
            pre_move_pos.y <= dest_ceil_y - 0.15f &&
            (post_sup + ent_h_chk > dest_ceil_y - 0.04f) &&
            (pre_headroom_ok || worse(post_sup, dest_ceil_y))) {
            bool resolved = false;
            const float cand_coords[2][2] = {
                { player.pos.x, pre_move_pos.z },
                { pre_move_pos.x, player.pos.z }
            };
            for (int ci = 0; ci < 2; ++ci) {
                Vec3 cand{ clamp_val(cand_coords[ci][0], -half_x, half_x), player.pos.y, clamp_val(cand_coords[ci][1], -half_z, half_z) };
                collider->ResolveCircleXZ(cand, soldier_r, ent_h_chk);
                cand.x = clamp_val(cand.x, -half_x, half_x);
                cand.z = clamp_val(cand.z, -half_z, half_z);
                float csup = 0.0f;
                if (test_headroom_xz(cand.x, cand.z, csup)) {
                    player.pos.x = cand.x;
                    player.pos.z = cand.z;
                    post_sup = csup;
                    if (ci == 0) player.vel.z = 0.0f;
                    else player.vel.x = 0.0f;
                    resolved = true;
                    break;
                }
            }
            if (!resolved) {
                player.pos.x = pre_move_pos.x;
                player.pos.z = pre_move_pos.z;
                player.vel.x = 0.0f;
                player.vel.z = 0.0f;
                float revert_sup = post_sup;
                (void)test_headroom_xz(player.pos.x, player.pos.z, revert_sup);
                post_sup = revert_sup;
            }
        }
    }
    const float water_y = terrain.WaterAt(player.pos.x, player.pos.z);
    float post_water_depth = (terrain.valid() && post_sup < water_y)
        ? (water_y - post_sup)
        : 0.0f;

    // Sprint 28: Water-to-Carrier Well-Deck / Ramp Boarding Step-Up!
    // When swimming up to a carrier ramp, well-deck, pier or stair within 1.85m above
    // waterline, smoothly step right out of swimming onto the deck!
    bool boarded_from_water = false;
    if (terrain.valid() && collider && !collider->WalkableEmpty() &&
        (player.swimming || post_water_depth >= 1.15f) &&
        player.pos.y <= water_y + 0.55f) {
        float board_y = -1e30f;
        bool has_board = collider->SampleWalkableFootprint(
            player.pos.x, player.pos.z, water_y + 0.15f, 1.85f, 0.35f, board_y);
        bool used_ahead_probe = false;
        if ((!has_board || board_y < water_y - 0.85f) && input.move_forward > 0.05f) {
            float ahead_board_y = -1e30f;
            const float ax = clamp_val(player.pos.x + fwd.x * 0.55f, -half_x, half_x);
            const float az = clamp_val(player.pos.z + fwd.z * 0.55f, -half_z, half_z);
            if (collider->SampleWalkableFootprint(ax, az, water_y + 0.15f, 1.85f, 0.30f, ahead_board_y) &&
                ahead_board_y >= water_y - 0.85f &&
                ahead_board_y <= water_y + 2.00f) {
                board_y = ahead_board_y;
                has_board = true;
                used_ahead_probe = true;
            }
        }
        if (has_board && board_y >= water_y - 0.85f && board_y <= water_y + 2.00f) {
            if (used_ahead_probe) {
                player.pos.x = clamp_val(player.pos.x + fwd.x * 0.32f, -half_x, half_x);
                player.pos.z = clamp_val(player.pos.z + fwd.z * 0.32f, -half_z, half_z);
                if (collider) {
                    const float ent_h = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
                    collider->ResolveCircleXZ(player.pos, soldier_r, ent_h);
                }
            }
            post_sup = std::max(post_sup, board_y);
            post_water_depth = (post_sup < water_y) ? (water_y - post_sup) : 0.0f;
            boarded_from_water = true;
        }
    }

    player.water_depth = post_water_depth;
    player.swim_splash_timer = std::max(0.0f, player.swim_splash_timer - dt);
    post_hspd = std::sqrt(player.vel.x * player.vel.x + player.vel.z * player.vel.z);

    const bool in_deep_water = terrain.valid() && (post_water_depth >= 1.15f) && !boarded_from_water;
    if (in_deep_water && ((player.swimming && player.pos.y <= water_y + 0.35f) || player.pos.y <= water_y - 0.95f)) {
        const bool just_entered = !player.swimming;
        if (just_entered) {
            const float entry_spd = std::max(player.peak_fall_speed, -player.vel.y);
            if (entry_spd > 4.0f) {
                const int splash_n = (entry_spd > 12.0f) ? 10 : 5;
                const float spd_scale = clamp_val(entry_spd / 14.0f, 0.5f, 1.8f);
                for (int k = 0; k < splash_n; ++k) {
                    const float ang = static_cast<float>(k) * (kTwoPi / static_cast<float>(splash_n)) + pv_next_f01(rng) * 0.4f;
                    ParticleSpawnReq ws;
                    ws.pos = { player.pos.x + std::cos(ang) * 0.55f, water_y + 0.08f, player.pos.z + std::sin(ang) * 0.55f };
                    ws.vel = { std::cos(ang) * (2.4f + 2.2f * spd_scale), 2.8f + pv_next_f01(rng) * 3.8f * spd_scale, std::sin(ang) * (2.4f + 2.2f * spd_scale) };
                    ws.color = { 0.92f, 0.97f, 1.0f, 0.88f };
                    ws.size = 0.85f + 0.55f * spd_scale;
                    ws.growth = 2.2f;
                    ws.life = 0.55f + pv_next_f01(rng) * 0.25f;
                    ws.type = ParticleType::WaterSplash;
                    ws.emissive = 0.0f;
                    ws.drag = 2.2f;
                    ws.gravity = 8.5f;
                    out_part.push_back(ws);
                }
            }
            player.vel.y *= 0.25f;
            player.swim_splash_timer = 0.10f;
        }

        player.swimming = true;
        player.grounded = false;
        player.parachuting = false;
        player.can_deploy_parachute = false;
        player.airborne_eject = false;
        player.prone = false;
        player.crouched = false;
        player.ads_active = false;
        player.peak_fall_speed = 0.0f;

        if (player.pos.y < post_sup) {
            player.pos.y = post_sup;
            if (player.vel.y < 0.0f) player.vel.y = 0.0f;
        }

        // Spawn delicate off-axis surface wake foam ripples while swimming or treading deep water
        if (player.swim_splash_timer <= 0.0f) {
            const bool moving = (post_hspd > 0.35f);
            const int cnt = moving ? 2 : 1;
            for (int k = 0; k < cnt; ++k) {
                // Spawn ripples flanking left/right and slightly behind camera so forward sightline stays crystal clear!
                const float side_sign = ((k & 1) == 0) ? -1.0f : 1.0f;
                const float lat_dist = 1.15f + pv_next_f01(rng) * 0.75f;
                const float back_dist = moving ? (0.45f + pv_next_f01(rng) * 0.75f) : (-0.35f + pv_next_f01(rng) * 0.70f);
                const Vec3 wake_off = rgt * (side_sign * lat_dist) - fwd * back_dist;
                ParticleSpawnReq ws;
                ws.pos = { player.pos.x + wake_off.x, water_y + 0.02f, player.pos.z + wake_off.z };
                ws.vel = {
                    rgt.x * (side_sign * (moving ? 0.55f : 0.25f)) - player.vel.x * 0.15f,
                    moving ? (0.18f + pv_next_f01(rng) * 0.18f) : 0.08f,
                    rgt.z * (side_sign * (moving ? 0.55f : 0.25f)) - player.vel.z * 0.15f
                };
                ws.color = { 0.88f, 0.96f, 1.0f, moving ? 0.44f : 0.34f };
                ws.size = moving ? (0.18f + pv_next_f01(rng) * 0.10f) : 0.16f;
                ws.growth = moving ? 0.24f : 0.18f;
                ws.life = moving ? 0.48f : 0.42f;
                ws.type = ParticleType::WaterSplash;
                ws.emissive = 0.0f;
                ws.drag = 2.6f;
                ws.gravity = 1.2f;
                out_part.push_back(ws);
            }
            player.swim_splash_timer = moving ? 0.14f : 0.45f;
        }
    } else {
        player.swimming = false;
        const float ent_h = player.prone ? 0.75f : (player.crouched ? 1.25f : 1.72f);
        float ceil_y = 0.0f;
        const bool has_ceil = (collider && !collider->CeilingEmpty()) &&
            collider->SampleCeilingAbove(player.pos.x, player.pos.z, std::min(pre_step_y, player.pos.y) + 0.25f, ent_h + 2.5f, ceil_y) &&
            (pre_step_y <= ceil_y - 0.15f);
        const float ground_y = has_ceil ? std::min(post_sup, ceil_y - 0.35f) : post_sup;
        const bool stair_step_down = player.grounded && !input.jump && player.vel.y <= 0.5f &&
                                     player.pos.y > ground_y && (player.pos.y - ground_y) <= 0.38f;
        const bool hit_ground = (player.vel.y <= 0.25f && player.pos.y <= ground_y) ||
                                (player.pos.y < ground_y - 0.01f);
        if (hit_ground || boarded_from_water || stair_step_down) {
            const bool was_parachuting = player.parachuting;
            const bool was_airborne = !player.grounded;
            player.pos.y = ground_y;
            if (player.vel.y < 0.0f) player.vel.y = 0.0f;
            player.grounded = true;
            player.parachuting = false;
            player.can_deploy_parachute = false;
            player.airborne_eject = false;

            // Sprint 50+57: Tactile TC Landing Dip & Full 8-Material Boot Thud + Gear Settle on touchdown!
            if (was_airborne && player.peak_fall_speed > 3.2f) {
                const float impact_01 = clamp_val((player.peak_fall_speed - 3.2f) / 14.0f, 0.15f, 1.0f);
                player.landing_dip = std::min(player.landing_dip, -0.06f - 0.11f * impact_01);
                const uint8_t gmat = terrain.detect_ground_material(player.pos.x, player.pos.z, post_sup, post_water_depth);
                AudioEvent lev;
                lev.type = SoundEventType::CustomSound;
                lev.pos = player.pos;
                lev.volume = 0.80f + 0.36f * impact_01;
                lev.pitch = 0.84f + pv_next_f01(rng) * 0.10f;
                lev.is_player = true;
                lev.sound_name = ground_material_step_clip(gmat, true);
                out_audio.push_back(std::move(lev));

                AudioEvent gev;
                gev.type = SoundEventType::CustomSound;
                gev.pos = player.pos;
                gev.volume = 0.78f;
                gev.pitch = 0.94f + pv_next_f01(rng) * 0.08f;
                gev.is_player = true;
                gev.sound_name = "stance_change";
                out_audio.push_back(std::move(gev));
            }

            // Apply realistic fall damage ONLY if landing WITHOUT a parachute from a high fall!
            if (player.tc.move) {
                if (was_airborne) player.tc.fall_hurt = std::max(player.tc.fall_hurt, player.tc.move->FallDamage(player.peak_fall_speed));
            } else if (!was_parachuting && was_airborne && player.peak_fall_speed > 22.0f) {
                const float fall_dmg = clamp_val((player.peak_fall_speed - 20.0f) * 3.5f, 0.0f, player.max_hp * 0.85f);
                if (fall_dmg > 0.5f) {
                    player.hp = std::max(1.0f, player.hp - fall_dmg);
                    player.damage_flash_timer = 0.35f;
                    player.since_damaged_timer = 0.0f;
                }
            }
            player.peak_fall_speed = 0.0f;

            // Shallow wading splash ripples (0.12m < water_depth < 1.15m)
            if (post_water_depth > 0.12f && post_hspd > 0.55f && player.swim_splash_timer <= 0.0f) {
                const float ang = pv_next_f01(rng) * kTwoPi;
                ParticleSpawnReq ws;
                ws.pos = { player.pos.x + std::cos(ang) * 0.25f, terrain.water_height + 0.04f, player.pos.z + std::sin(ang) * 0.25f };
                ws.vel = { std::cos(ang) * 1.1f, 0.9f + pv_next_f01(rng) * 0.7f, std::sin(ang) * 1.1f };
                ws.color = { 0.90f, 0.96f, 1.0f, 0.72f };
                ws.size = 0.55f + 0.25f * saturate(post_water_depth / 1.15f);
                ws.growth = 1.45f;
                ws.life = 0.42f;
                ws.type = ParticleType::WaterSplash;
                ws.emissive = 0.0f;
                ws.drag = 2.6f;
                ws.gravity = 4.2f;
                out_part.push_back(ws);
                player.swim_splash_timer = 0.16f;
            }
        } else {
            player.grounded = false;
            const float post_ref_y = in_deep_water ? terrain.water_height : ground_y;
            const float post_alt_agl = std::max(0.0f, player.pos.y - post_ref_y);
            player.can_deploy_parachute = (!player.parachuting && post_alt_agl > 6.0f);
        }
        if (has_ceil && player.pos.y + ent_h > ceil_y - 0.04f) {
            const float ceil_clamp_y = ceil_y - ent_h - 0.04f;
            player.pos.y = std::max(ground_y, player.grounded ? ceil_clamp_y : std::min(player.pos.y, ceil_clamp_y));
            if (player.vel.y > 0.0f) player.vel.y = 0.0f;
        }
    }
    if (is_metro_map && terrain.valid() && terrain.lowest_floor && !terrain.is_open_at(player.pos.x, player.pos.z)) {
        const float ground = sample_terrain_exact(terrain, player.pos.x, player.pos.z);
        if (player.pos.y < ground && player.pos.y > ground - 0.6f) {
            player.pos.y = ground;
            player.vel.y = std::max(player.vel.y, 0.0f);
            player.grounded = true; // also where a rock over his shins hides it from the search above
        }
    }
}

} // namespace

#include "tc_player.inl"

// TC: a disabled vehicle does not do as it is told any more
PlayerInputState limp(PlayerInputState in, const VehicleEntity& v, float dt) {
    in.sprint = in.turbo_shift = false;
    if (is_fixed_wing_kind(v.kind)) { // the nose wants down and one wing hangs
        in.joy_pitch = clamp_val(in.joy_pitch - 0.65f, -1.0f, 1.0f);
        in.joy_roll = clamp_val(in.joy_roll - 0.5f, -1.0f, 1.0f);
        in.move_right = clamp_val(in.move_right - 0.35f, -1.0f, 1.0f);
        if (!v.grounded) in.mouse_dy += 160.0f * dt;
    } else if (is_rotorcraft_kind(v.kind)) { // the tail rotor pulls and there is hardly any lift
        const float lift = in.collective * 0.65f - 0.2f;
        if (in.jump || in.crouch || std::fabs(in.collective) > 0.02f || !v.grounded) in.collective = clamp_val((in.jump ? 0.65f : in.crouch ? -0.85f : lift), -1.0f, 1.0f);
        in.jump = in.crouch = false;
        in.joy_throttle = clamp_val(in.joy_throttle * 0.65f, 0.0f, 1.0f);
        in.joy_yaw = clamp_val(in.joy_yaw * 1.5f - 0.3f, -1.0f, 1.0f);
        in.joy_roll = clamp_val(in.joy_roll + 0.5f, -1.0f, 1.0f);
        if (!v.grounded) in.move_right = clamp_val(in.move_right - 0.35f, -1.0f, 1.0f);
    } else {
        const bool slow = v.vel.x * v.vel.x + v.vel.z * v.vel.z < 2.0f;
        in.move_forward *= 0.465f;
        in.move_right *= slow ? 0.3f : 0.65f;
    }
    return in;
}

void raise_tc_gun(PlayerState& p, std::vector<AudioEvent>& sounds, KitEquipSlot slot) {
    const uint8_t team = static_cast<uint8_t>(p.team);
    const KitLoadoutSelection sel = SanitizeKitLoadout(p.kit, p.loadout.for_kit(p.kit), team);
    const bool pistol = slot == KitEquipSlot::Sidearm;
    const float seconds = slot == KitEquipSlot::Knife ? 0.35f : slot == KitEquipSlot::Gadget1 ? std::max(0.35f, GetTcGadgetSpec(sel.gadget1, team).deploy_s)
        : EvalTcShotBallistics(pistol ? SidearmSpecFor(sel, team) : PrimarySpecFor(sel, p.kit, team), sel).handling.deploy_s;
    hands_to(p, slot, seconds);
    AudioEvent e = own_sound(p, "weapon_deploy", 0.72f);
    if (slot == KitEquipSlot::Primary) {
        e.primary_weapon_id = static_cast<uint8_t>(sel.primary_weapon_id);
    } else {
        const bool knife = slot == KitEquipSlot::Knife;
        e.sound_name = pistol ? "pistol_deploy" : knife ? "knife_deploy" : "gadget_deploy";
        e.gadget_id = static_cast<uint16_t>(pistol ? KitGadgetId::M9Sidearm : knife ? KitGadgetId::Knife : sel.gadget1);
        if (pistol) e.sidearm_id = sel.sidearm_id;
    }
    sounds.push_back(std::move(e));
}

void update_player_and_vehicles(
    float dt,
    float time_sec,
    const PlayerInputState& given,
    const TerrainData& terrain,
    const StaticCollider* collider,
    const Vec3& battlefront_center,
    const Vec3& player_respawn_pos,
    float player_respawn_yaw,
    uint64_t& rng,
    PlayerState& player,
    std::vector<VehicleEntity>& vehicles,
    std::vector<ProjectileSpawnReq>& out_proj,
    std::vector<GrenadeSpawnReq>& out_grenades,
    std::vector<ParticleSpawnReq>& out_part,
    std::vector<AudioEvent>& out_audio,
    std::vector<FlareSpawnReq>* out_flares,
    const std::vector<LadderZone>* ladders,
    const VehicleWrecks* wrecks,
    const PeopleAround* people,
    bool all_vehicles)
{
    const bool limps = player.in_vehicle_idx >= 0 && static_cast<size_t>(player.in_vehicle_idx) < vehicles.size() &&
                       vehicles[static_cast<size_t>(player.in_vehicle_idx)].disabled;
    const PlayerInputState crippled = limps ? limp(given, vehicles[static_cast<size_t>(player.in_vehicle_idx)], dt) : PlayerInputState{};
    const PlayerInputState& input = limps ? crippled : given;
    if (input.aspect_ratio > 0.2f && input.aspect_ratio < 8.0f) {
        player.aspect_ratio = input.aspect_ratio;
    }
    player.more_view = static_cast<float>(clamp_val(input.field_of_view, kFovLeast, kFovMost)) - static_cast<float>(kFovUsual);

    // Sprint 8: Record live flight stick state for camera mode selection & FlightHudTelemetry
    player.joy_active = input.joy_active;
    player.joy_roll = clamp_val(input.joy_roll, -1.0f, 1.0f);
    player.joy_pitch = clamp_val(input.joy_pitch, -1.0f, 1.0f);
    player.joy_yaw = clamp_val(input.joy_yaw, -1.0f, 1.0f);

    // Decay HUD & weapon timers
    player.hitmarker_timer = std::max(0.0f, player.hitmarker_timer - dt);
    if (player.hitmarker_timer <= 0.0f) {
        player.hitmarker_kill = false;
        player.hitmarker_headshot = false;
    }
    // Sprint 27: Decay TC center-bottom kill score stack (3.8s lifetime) & victim banner
    if (player.tc_score_count > 0u) {
        uint8_t out_cnt = 0u;
        for (uint8_t i = 0; i < player.tc_score_count && i < 5u; ++i) {
            player.tc_score_events[i].age_sec += dt;
            if (player.tc_score_events[i].age_sec < 3.8f) {
                if (out_cnt != i) {
                    player.tc_score_events[out_cnt] = player.tc_score_events[i];
                }
                ++out_cnt;
            }
        }
        player.tc_score_count = out_cnt;
    }
    player.tc_kill_banner_timer = std::max(0.0f, player.tc_kill_banner_timer - dt);
    if (player.tc_streak_timer > 0.0f) {
        player.tc_streak_timer = std::max(0.0f, player.tc_streak_timer - dt);
        if (player.tc_streak_timer <= 0.0f) {
            player.tc_streak_points = 0;
        }
    }
    if (player.hitmarker_timer <= 0.0f) {
        player.hitmarker_vehicle = false;
        player.hitmarker_heavy = false;
    }
    player.damage_flash_timer = std::max(0.0f, player.damage_flash_timer - dt);
    player.damage_punch_intensity *= std::exp(-4.5f * dt);
    if (player.damage_punch_intensity < 0.005f) player.damage_punch_intensity = 0.0f;
    player.near_miss_flash = std::max(0.0f, player.near_miss_flash - dt * 2.4f);
    if (player.hit_stack_guard_timer > 0.0f) {
        player.hit_stack_guard_timer = std::max(0.0f, player.hit_stack_guard_timer - dt);
        if (player.hit_stack_guard_timer <= 0.0f) {
            player.hit_stack_accum = 0.0f;
        }
    }
    player.onfoot_ffb_jolt_timer = std::max(0.0f, player.onfoot_ffb_jolt_timer - dt);

    // Sprint 26: Fast damped spring recovery for visceral directional camera hit-punch (omega=22, zeta=0.72 -> ~0.20s flinch)
    {
        constexpr float kOmega = 22.0f;
        constexpr float kZeta = 0.72f;
        const int steps = (dt > 0.020f) ? 2 : 1;
        const float sub_dt = std::min(dt / static_cast<float>(steps), 0.020f);
        for (int s = 0; s < steps; ++s) {
            const float ap = -kOmega * kOmega * player.hit_punch_pitch - 2.0f * kZeta * kOmega * player.hit_punch_vel_pitch;
            const float ar = -kOmega * kOmega * player.hit_punch_roll  - 2.0f * kZeta * kOmega * player.hit_punch_vel_roll;
            player.hit_punch_vel_pitch += ap * sub_dt;
            player.hit_punch_vel_roll  += ar * sub_dt;
            player.hit_punch_pitch = clamp_val(player.hit_punch_pitch + player.hit_punch_vel_pitch * sub_dt, -0.20f, 0.20f);
            player.hit_punch_roll  = clamp_val(player.hit_punch_roll  + player.hit_punch_vel_roll  * sub_dt, -0.20f, 0.20f);
        }
        if (std::abs(player.hit_punch_pitch) < 1e-4f && std::abs(player.hit_punch_vel_pitch) < 1e-4f) {
            player.hit_punch_pitch = 0.0f;
            player.hit_punch_vel_pitch = 0.0f;
        }
        if (std::abs(player.hit_punch_roll) < 1e-4f && std::abs(player.hit_punch_vel_roll) < 1e-4f) {
            player.hit_punch_roll = 0.0f;
            player.hit_punch_vel_roll = 0.0f;
        }
    }

    // Sprint 34: Crisp spring-damped micro-camera shockwave thump recovery (omega=21, zeta=0.78 -> smooth ~0.28s fade)
    if (std::abs(player.shockwave_thump_pitch) > 0.0f || std::abs(player.shockwave_thump_vel_pitch) > 0.0f ||
        std::abs(player.shockwave_thump_roll) > 0.0f || std::abs(player.shockwave_thump_vel_roll) > 0.0f) {
        constexpr float kSwOmega = 21.0f;
        constexpr float kSwZeta = 0.78f;
        const int steps = (dt > 0.020f) ? 2 : 1;
        const float sub_dt = std::min(dt / static_cast<float>(steps), 0.020f);
        for (int s = 0; s < steps; ++s) {
            const float ap = -kSwOmega * kSwOmega * player.shockwave_thump_pitch - 2.0f * kSwZeta * kSwOmega * player.shockwave_thump_vel_pitch;
            const float ar = -kSwOmega * kSwOmega * player.shockwave_thump_roll  - 2.0f * kSwZeta * kSwOmega * player.shockwave_thump_vel_roll;
            player.shockwave_thump_vel_pitch += ap * sub_dt;
            player.shockwave_thump_vel_roll  += ar * sub_dt;
            player.shockwave_thump_pitch = clamp_val(player.shockwave_thump_pitch + player.shockwave_thump_vel_pitch * sub_dt, -0.028f, 0.028f);
            player.shockwave_thump_roll  = clamp_val(player.shockwave_thump_roll  + player.shockwave_thump_vel_roll  * sub_dt, -0.024f, 0.024f);
        }
        if (std::abs(player.shockwave_thump_pitch) < 1e-5f && std::abs(player.shockwave_thump_vel_pitch) < 1e-5f) {
            player.shockwave_thump_pitch = 0.0f;
            player.shockwave_thump_vel_pitch = 0.0f;
        }
        if (std::abs(player.shockwave_thump_roll) < 1e-5f && std::abs(player.shockwave_thump_vel_roll) < 1e-5f) {
            player.shockwave_thump_roll = 0.0f;
            player.shockwave_thump_vel_roll = 0.0f;
        }
    }

    player.muzzle_flash_timer = std::max(0.0f, player.muzzle_flash_timer - dt);
    player.medic_revived_banner_timer = std::max(0.0f, player.medic_revived_banner_timer - dt);
    player.ladder_dismount_cd = std::max(0.0f, player.ladder_dismount_cd - dt);
    player.since_damaged_timer += dt;
    player.fire_cd = std::max(0.0f, player.fire_cd - dt);
    player.medic_heal_cd = std::max(0.0f, player.medic_heal_cd - dt);
    player.support_ammo_cd = std::max(0.0f, player.support_ammo_cd - dt);
    player.grenade_cd = std::max(0.0f, player.grenade_cd - dt);
    player.gadget1_cooldown = std::max(0.0f, player.gadget1_cooldown - dt);
    player.gadget2_cooldown = std::max(0.0f, player.gadget2_cooldown - dt);
    player.gadget3_cooldown = std::max(0.0f, player.gadget3_cooldown - dt);
    player.knife_swing_cd = std::max(0.0f, player.knife_swing_cd - dt);
    if (player.active_slot != KitEquipSlot::Knife || !player.player_alive || player.in_vehicle_idx >= 0 ||
        player.swimming || player.on_ladder) {
        player.knife_strike_timer = 0.0f; // put away or interrupted before the blade landed
    }
    if (!player.player_alive) player.stab = false;
    player.gadget_status_timer = std::max(0.0f, player.gadget_status_timer - dt);
    player.weapon_recoil *= std::exp(-12.0f * dt);
    player.medic_pulse_triggered = false;
    player.support_ammo_triggered = false;
    player.fired_suppressed_this_tick = false;
    player.fired_loud_this_tick = false;
    player.pending_gadget_trigger = false;
    player.pending_gadget_kind = KitGadgetId::None;
    player.pending_gadget_slot = 0u;
    player.pending_c4_detonate = false;
    player.repair_torch_firing = false;
    player.show_scoreboard = input.scoreboard_held;

    if (input.toggle_minimap_tab && !player.tc.move) { // on a TC map that key shows the score board and nothing else
        player.show_minimap = !player.show_minimap;
    }

    // Toggle Free-Cam (F)
    if (input.toggle_freecam_f && !player.menu_bg_mode && (!player.tc.move || player.free_cam || !player.player_alive)) {
        player.free_cam = !player.free_cam;
        if (player.free_cam) {
            player.camera_preset = 0;
            player.freecam_pos = player.cam_pos + Vec3{ 0.0f, 8.0f, 0.0f };
            player.freecam_yaw = player.yaw;
            player.freecam_pitch = clamp_val(player.pitch, -1.2f, 1.2f);
        }
    }

    // Manual respawn (K / Backspace)
    if (input.respawn_key && !player.menu_bg_mode) {
        if (player.in_vehicle_idx >= 0 && player.in_vehicle_idx < static_cast<int32_t>(vehicles.size())) {
            vehicles[static_cast<size_t>(player.in_vehicle_idx)].player_occupied = false;
        }
        player.in_vehicle_idx = -1;
        player.free_cam = false;
        player.camera_preset = 0;
        player.pos = player_respawn_pos;
        player.vel = { 0.0f, 0.0f, 0.0f };
        player.yaw = player_respawn_yaw;
        player.pitch = 0.0f;
        player.hp = player.max_hp;
        player.player_alive = true;
        player.deployed = true;
        player.death_timer = 0.0f;
        player.respawn_delay = 0.0f;
        refill_player_ammo(player);
        player.reload_timer = 0.0f;
        player.reload_progress = 0.0f;
        player.fp_ant_action = 0u;
        player.fp_ant_action_timer = 0.0f;
        player.fp_ant_action_dur = 0.0f;
        player.fp_ant_reload_empty = false;
        player.fp_ant_sprint_blend = 0.0f;
        player.reload_short_cue_sent = false;
        player.reload_long_cue_sent = false;
        player.bolt_cue_sent = false;
        player.recoil_cam_pitch = 0.0f;
        player.recoil_cam_yaw = 0.0f;
        player.recoil_target_pitch = 0.0f;
        player.recoil_target_yaw = 0.0f;
        player.parachuting = false;
        player.can_deploy_parachute = false;
        player.airborne_eject = false;
        player.peak_fall_speed = 0.0f;
        player.airfield_resupply_active = false;
        player.vehicle_seat = 0u;
        player.flir_mode = 0u;
        player.tv_active = false;
        player.tv_fuel = 0.0f;
        player.prone = false;
        player.crouched = false;
        player.eye_height = 1.68f;
        player.combat_ready_timer = 0.0f;
        player.weapon_ready_blend = 0.0f;
        player.move_speed_norm = 0.0f;
        player.sprinting = false;
        player.hit_punch_pitch = 0.0f;
        player.hit_punch_roll = 0.0f;
        player.hit_punch_vel_pitch = 0.0f;
        player.hit_punch_vel_roll = 0.0f;
        player.damage_punch_intensity = 0.0f;
        player.near_miss_flash = 0.0f;
        player.hit_stack_guard_timer = 0.0f;
        player.hit_stack_accum = 0.0f;
        player.hitmarker_headshot = false;
        player.onfoot_ffb_jolt_timer = 0.0f;
        player.death_fall_timer = 0.0f;
        player.death_thud_played = false;
        player.death_vel = {};
        player.death_body_airborne = false;
        player.death_body_bounced = false;
        player.killer_soldier_id = 0xFFFFFFFFu;
        player.killer_pos_valid = false;
        player.killer_weapon.clear();
        player.killer_kit.clear();
        player.killer_hp_frac = 0.0f;
        player.killer_dist_m = 0.0f;
        player.killer_headshot = false;
        player.waiting_for_medic = false;
        player.medic_nearest_dist_m = 999.0f;
        player.medic_revived_banner_timer = 0.0f;
        player.on_ladder = false;
        player.active_ladder_idx = -1;
        player.ladder_dismount_cd = 0.0f;
        player.shockwave_thump_pitch = 0.0f;
        player.shockwave_thump_roll = 0.0f;
        player.shockwave_thump_vel_pitch = 0.0f;
        player.shockwave_thump_vel_roll = 0.0f;
        player.weapon_bloom_deg = 0.0f;
        player.weapon_bloom_hold_timer = 0.0f;
        player.burst_shot_count = 0u;
    }

    // Sprint 29: 3rd-Person Over-Body Kill/Medic-Revive Camera countdown (7.0s wait for AI Medic, Space skips after 1.0s!)
    if (!player.menu_bg_mode && (!player.player_alive || player.hp <= 0.0f) && !player.free_cam) {
        if (player.player_alive) {
            player.death_pos = player.pos;
            player.death_start_eye_h = player.eye_height;
            player.death_yaw = player.yaw;
            player.death_pitch = player.pitch;
            player.death_fall_timer = 0.0f;
            player.death_thud_played = false;
            player.death_vel = {};
            player.death_body_airborne = false;
            player.death_body_bounced = false;
            player.death_roll_sign = (pv_next_f01(rng) < 0.5f) ? -1.0f : 1.0f;
            player.death_ground_y = sample_support_y(terrain, collider, player.pos.x, player.pos.z, player.pos.y + 0.35f, 1.5f);
            if (terrain.valid()) {
                player.death_ground_y = std::max(player.death_ground_y, terrain.water_height - 0.15f);
            }
            if (player.death_timer <= 0.0f) {
                player.death_timer = 7.0f;
            }
        }
        player.player_alive = false;
        player.on_ladder = false;
        player.active_ladder_idx = -1;
        player.ads_active = false;
        player.ads_blend = 0.0f;
        player.prone = false;
        player.crouched = false;
        player.combat_ready_timer = 0.0f;
        player.weapon_ready_blend = 0.0f;
        player.move_speed_norm = 0.0f;
        player.sprinting = false;
        player.reload_timer = 0.0f;
        player.reload_progress = 0.0f;
        player.parachuting = false;
        player.can_deploy_parachute = false;
        player.airborne_eject = false;
        player.peak_fall_speed = 0.0f;
        player.airfield_resupply_active = false;
        player.vehicle_seat = 0u;
        player.flir_mode = 0u;
        player.tv_active = false;
        player.tv_fuel = 0.0f;
        player.death_fall_timer += dt;
        // Sprint 43: Ballistic physics for dead player body thrown out of an exploding ground vehicle / jet / chopper!
        if (player.death_thrown) {
            // Nothing to do here: the ragdoll carries the body
        } else if (player.death_body_airborne) {
            const float b_half_x = terrain.valid() ? terrain.world_size_x * 0.49f : 500.0f;
            const float b_half_z = terrain.valid() ? terrain.world_size_z * 0.49f : 500.0f;
            player.death_vel.y = std::max(-52.0f, player.death_vel.y - 18.0f * dt);
            const float air_drag = std::exp(-0.22f * dt);
            player.death_vel.x *= air_drag;
            player.death_vel.z *= air_drag;
            player.death_pos += player.death_vel * dt;
            player.death_pos.x = clamp_val(player.death_pos.x, -b_half_x, b_half_x);
            player.death_pos.z = clamp_val(player.death_pos.z, -b_half_z, b_half_z);
            if (collider && !collider->Empty()) {
                const float ragdoll_r = SoldierCapsuleRadius(collider->OnTcMap(), 0.35f);
                if (collider->ResolveCircleXZ(player.death_pos, ragdoll_r, 1.25f)) {
                    player.death_vel.x *= -0.25f;
                    player.death_vel.z *= -0.25f;
                }
            }
            player.death_yaw = wrap_angle(player.death_yaw + player.death_roll_sign * 0.45f * dt);
            const float ang_air_drag = std::exp(-2.2f * dt);
            player.death_ragdoll_spin *= ang_air_drag;
            player.death_ragdoll_roll_spin *= ang_air_drag;
            player.death_ragdoll_angle += player.death_ragdoll_spin * dt;
            player.death_ragdoll_roll += player.death_ragdoll_roll_spin * dt;
            float land_y = sample_support_y(terrain, collider, player.death_pos.x, player.death_pos.z, player.death_pos.y + 0.45f, 2.2f);
            bool over_water = false;
            if (terrain.valid() && land_y < terrain.water_height - 0.15f) {
                land_y = terrain.water_height - 0.15f;
                over_water = true;
            }
            player.death_ground_y = land_y;
            if (player.death_pos.y <= land_y) {
                const float impact_spd = -player.death_vel.y;
                player.death_pos.y = land_y;
                if (!player.death_thud_played) {
                    player.death_thud_played = true;
                    out_audio.push_back({
                        SoundEventType::BodyFallThud,
                        player.death_pos,
                        0.98f,
                        0.90f + pv_next_f01(rng) * 0.12f,
                        true
                    });
                    for (int k = 0; k < 5; ++k) {
                        ParticleSpawnReq dp;
                        dp.pos = player.death_pos + Vec3{ pv_rand_signed(rng) * 0.5f, 0.15f, pv_rand_signed(rng) * 0.5f };
                        dp.vel = { pv_rand_signed(rng) * 2.2f, 1.5f + pv_next_f01(rng) * 2.4f, pv_rand_signed(rng) * 2.2f };
                        dp.color = over_water ? Vec4{ 0.86f, 0.94f, 1.0f, 0.72f } : Vec4{ 0.58f, 0.50f, 0.38f, 0.65f };
                        dp.size = 0.85f;
                        dp.growth = 1.8f;
                        dp.life = 0.50f;
                        dp.type = over_water ? ParticleType::Smoke : ParticleType::DirtPuff;
                        dp.drag = 2.4f;
                        dp.gravity = 4.5f;
                        out_part.push_back(dp);
                    }
                }
                if (!over_water && !player.death_body_bounced && impact_spd > 4.2f) {
                    player.death_body_bounced = true;
                    player.death_vel.y = std::min(3.8f, impact_spd * 0.28f);
                    player.death_vel.x *= 0.48f;
                    player.death_vel.z *= 0.48f;
                    player.death_ragdoll_spin *= 0.45f;
                    player.death_ragdoll_roll_spin *= 0.45f;
                } else {
                    player.death_vel = {};
                    player.death_ragdoll_spin = 0.0f;
                    player.death_ragdoll_roll_spin = 0.0f;
                    player.death_body_airborne = false;
                }
            }
            player.pos = player.death_pos;
        } else {
            // Smoothly settle blast tumble angles toward flat resting pose once grounded
            const float settle = std::exp(-4.5f * dt);
            player.death_ragdoll_spin *= settle;
            player.death_ragdoll_roll_spin *= settle;
            if (player.death_dir_mode == kDeathModeExplosiveRagdoll) {
                const float target_pitch = (player.death_ragdoll_angle >= 0.0f) ? 1.50f : -1.50f;
                const float max_settle_step = 2.6f * dt;
                const float next_pitch = lerp(player.death_ragdoll_angle, target_pitch, clamp_val(dt * 4.0f, 0.0f, 1.0f));
                player.death_ragdoll_angle += clamp_val(next_pitch - player.death_ragdoll_angle, -max_settle_step, max_settle_step);
                const float next_roll = player.death_ragdoll_roll * std::exp(-3.5f * dt);
                player.death_ragdoll_roll += clamp_val(next_roll - player.death_ragdoll_roll, -max_settle_step, max_settle_step);
            }
            if (player.death_fall_timer >= 0.52f && !player.death_thud_played) {
                player.death_thud_played = true;
                out_audio.push_back({
                    SoundEventType::BodyFallThud,
                    player.death_pos,
                    0.96f,
                    0.96f + pv_next_f01(rng) * 0.08f,
                    true
                });
                out_audio.back().tc_surface = player.tc.ground;
            }
        }
        if (player.tc.move) {
            // TC maps: the simulation keeps the clocks (WarSimulation::Impl::tc_player_waits)
        } else if (player.death_fall_timer >= 1.0f && input.jump) {
            player.death_timer = player.respawn_delay = 0.0f;
        } else {
            player.death_timer = std::max(0.0f, player.death_timer - dt);
            player.respawn_delay = player.death_timer;
        }
    } else if (!player.tc.move && !player.menu_bg_mode && player.player_alive && player.hp < player.max_hp) {
        // Medic kit has constant passive self-heal; other kits regenerate out of combat
        if (player.kit == KitId::Medic || player.weapon_idx == 4) {
            player.hp = std::min(player.max_hp, player.hp + 8.0f * dt);
        } else if (player.since_damaged_timer > 4.5f) {
            player.hp = std::min(player.max_hp, player.hp + 12.0f * dt);
        }
    }

    // Mouse look sensitivity (respects OptionsState::mouse_sens)
    const float base_mouse_sens = (input.mouse_sens > 1e-5f && input.mouse_sens < 0.05f)
        ? input.mouse_sens
        : 0.0022f;
    const float half_x = terrain.valid() ? terrain.world_size_x * 0.49f : 500.0f;
    const float half_z = terrain.valid() ? terrain.world_size_z * 0.49f : 500.0f;

    // ------------------------------------------------------------------------
    // Mode A: 6-DOF Free-Cam Spectator Mode
    // ------------------------------------------------------------------------
    if (player.menu_bg_mode) {
        player.ads_active = false;
        player.ads_blend = 0.0f;
        player.weapon_bob = 0.0f;
        player.reload_progress = 0.0f;
        player.sniper_sway_yaw = 0.0f;
        player.sniper_sway_pitch = 0.0f;
    } else if (player.free_cam) {
        player.freecam_yaw = wrap_angle(player.freecam_yaw + input.mouse_dx * base_mouse_sens);
        player.freecam_pitch = clamp_val(player.freecam_pitch - input.mouse_dy * base_mouse_sens, -1.48f, 1.48f);

        const Vec3 fwd = forward_from_yaw_pitch(player.freecam_yaw, player.freecam_pitch);
        const Vec3 rgt = right_xz(player.freecam_yaw);
        const float speed = (input.sprint || input.turbo_shift) ? 160.0f : 48.0f;

        Vec3 move = fwd * input.move_forward + rgt * input.move_right;
        if (input.jump || input.collective > 0.1f) move.y += 1.0f;
        if (input.crouch || input.collective < -0.1f) move.y -= 1.0f;
        if (length_sq(move) > 1e-4f) {
            move = normalize(move);
            player.freecam_pos += move * (speed * dt);
        }

        player.freecam_pos.x = clamp_val(player.freecam_pos.x, -half_x * 1.15f, half_x * 1.15f);
        player.freecam_pos.z = clamp_val(player.freecam_pos.z, -half_z * 1.15f, half_z * 1.15f);
        const float floor_y = terrain.valid()
            ? std::max(sample_terrain_exact(terrain, player.freecam_pos.x, player.freecam_pos.z), terrain.water_height) + 1.5f
            : 1.5f;
        player.freecam_pos.y = clamp_val(player.freecam_pos.y, floor_y, terrain.water_height + 420.0f);
    } else if (player.player_alive && player.hp > 0.0f) {
        // --------------------------------------------------------------------
        // Vehicle Enter / Exit (`E`)
        // --------------------------------------------------------------------
        if (input.interact_e) {
            if (player.in_vehicle_idx >= 0 && player.in_vehicle_idx < static_cast<int32_t>(vehicles.size())) {
                auto& v = vehicles[static_cast<size_t>(player.in_vehicle_idx)];
                v.player_occupied = false;
                v.turbo_active = false;
                const bool is_aircraft = is_aircraft_kind(v.kind);
                const float v_support = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y, 2.2f);
                const float ground_under_v = terrain.valid()
                    ? std::max(v_support, terrain.water_height - 0.5f)
                    : v_support;
                const float alt_agl = v.pos.y - ground_under_v;
                if (is_aircraft && alt_agl > 8.0f) {
                    // Sprint 10: Mid-air cockpit bailout — eject safely upward & clear of fuselage/rotors!
                    player.pos = v.pos + Vec3{ 0.0f, 3.2f, 0.0f } + right_xz(v.yaw) * 3.0f;
                    player.vel = v.vel * 0.25f + Vec3{ 0.0f, 7.5f, 0.0f };
                    player.grounded = false;
                    player.airborne_eject = true;
                    player.parachuting = false;
                    player.can_deploy_parachute = true;
                    player.peak_fall_speed = 0.0f;
                    player.yaw = v.yaw;
                    player.pitch = 0.0f;
                    player.in_vehicle_idx = -1;
                    player.airfield_resupply_active = false;
                    player.vehicle_seat = 0u;
                    player.flir_mode = 0u;
                    player.tv_active = false;
                    player.tv_fuel = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                    push_killfeed(player, "EJECTED FROM " + v.name + " - PRESS [SPACE] FOR PARACHUTE");
                } else {
                    const float exit_side_dist = std::max(v.collision_radius + 1.8f, v.obb_half_extents.x + 1.4f);
                    Vec3 exit_pos = v.pos + right_xz(v.yaw) * exit_side_dist;
                    if (collider) {
                        const float soldier_r = SoldierCapsuleRadius(collider->OnTcMap());
                        collider->ResolveCircleXZ(exit_pos, soldier_r, 1.72f);
                    }
                    const float exit_support = sample_support_y(terrain, collider, exit_pos.x, exit_pos.z, v.pos.y, 1.35f);
                    const float gh = terrain.valid()
                        ? std::max(exit_support, terrain.water_height - 0.5f)
                        : exit_support;
                    const float exit_y = (std::abs(gh - v.pos.y) <= 2.2f) ? gh : std::max(gh, v.pos.y);
                    player.pos = { exit_pos.x, exit_y, exit_pos.z };
                    player.vel = { 0.0f, 0.0f, 0.0f };
                    player.grounded = (player.pos.y <= gh + 0.15f);
                    player.airborne_eject = false;
                    player.parachuting = false;
                    player.can_deploy_parachute = false;
                    player.peak_fall_speed = 0.0f;
                    player.yaw = v.yaw;
                    player.pitch = 0.0f;
                    player.in_vehicle_idx = -1;
                    player.airfield_resupply_active = false;
                    player.vehicle_seat = 0u;
                    player.flir_mode = 0u;
                    player.tv_active = false;
                    player.tv_fuel = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                }
            } else {
                // Find nearest intact (non-wreck) vehicle within 14m
                int32_t best_idx = -1;
                float best_d2 = 14.0f * 14.0f;
                for (size_t i = 0; i < vehicles.size(); ++i) {
                    if (vehicles[i].is_wreck || vehicles[i].hp <= 0.0f) continue;
                    if (player.only_vehicle != -2 && player.only_vehicle != static_cast<int32_t>(i)) continue;
                    const float d2 = distance_sq(player.pos, vehicles[i].pos);
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        best_idx = static_cast<int32_t>(i);
                    }
                }
                if (best_idx >= 0) {
                    player.in_vehicle_idx = best_idx;
                    auto& bv = vehicles[static_cast<size_t>(best_idx)];
                    bv.player_occupied = true;
                    bv.team = player.team;
                    if (is_fixed_wing_kind(bv.kind) && !bv.use_basis) {
                        bv.init_basis_from_yaw_pitch(bv.yaw, 0.04f, 0.0f);
                    }
                    if (bv.use_basis) {
                        bv.chase_cam_fwd = bv.basis_fwd;
                        bv.chase_cam_up = input.joy_active ? bv.basis_up : Vec3{ 0.0f, 1.0f, 0.0f };
                    } else {
                        const Mat4 b_rot = Mat4::rotation_yaw_pitch_roll(bv.yaw, -bv.pitch, bv.roll);
                        bv.chase_cam_fwd = normalize(b_rot.forward_axis(), forward_xz(bv.yaw));
                        bv.chase_cam_up = input.joy_active
                            ? normalize(b_rot.up_axis(), { 0.0f, 1.0f, 0.0f })
                            : Vec3{ 0.0f, 1.0f, 0.0f };
                    }
                    bv.chase_cam_init = true;
                    player.yaw = (bv.kind == VehicleKind::Tank || bv.kind == VehicleKind::MobileAA) ? bv.turret_yaw : bv.yaw;
                    player.pitch = -0.06f;
                    player.prone = false;
                    player.crouched = false;
                    player.eye_height = 1.68f;
                    player.hat_look_yaw = 0.0f;
                    player.hat_look_pitch = 0.0f;
                    player.reload_timer = 0.0f;
                    player.reload_progress = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                    player.parachuting = false;
                    player.can_deploy_parachute = false;
                    player.airborne_eject = false;
                    player.peak_fall_speed = 0.0f;
                    player.aircraft_ordnance_mode = 0u;
                    player.airfield_resupply_active = false;
                    player.vehicle_seat = 0u;
                    player.flir_mode = 0u;
                    player.tv_active = false;
                    player.tv_fuel = 0.0f;
                    // Sprint 35: Aircraft board inside cockpit with 3D dash (mode 0); ground vehicles board in 3P Follow Close (mode 2)
                    if (is_aircraft_kind(bv.kind)) {
                        player.vehicle_cam_mode = 0u;
                    } else {
                        player.vehicle_cam_mode = 2u;
                    }
                    player.vehicle_third_person = (player.vehicle_cam_mode >= 2u);
                }
            }
        }

        // Smoothly update cockpit POV Hat look offsets
        player.hat_look_yaw = lerp(player.hat_look_yaw, clamp_val(input.joy_hat_yaw, -1.0f, 1.0f) * 1.15f, saturate(dt * 12.0f));
        player.hat_look_pitch = lerp(player.hat_look_pitch, clamp_val(input.joy_hat_pitch, -1.0f, 1.0f) * 0.65f, saturate(dt * 12.0f));

        // --------------------------------------------------------------------
        // Mode B: Piloting / Driving a Vehicle
        // --------------------------------------------------------------------
        if (player.in_vehicle_idx >= 0 && player.in_vehicle_idx < static_cast<int32_t>(vehicles.size())) {
            auto& v = vehicles[static_cast<size_t>(player.in_vehicle_idx)];
            if (player.rides_along && !v.is_wreck && v.hp > 0.0f) { // somebody else drives, or nobody
                player.pos = v.pos;
                player.tv_active = false;
                player.yaw = wrap_angle(player.yaw + input.mouse_dx * base_mouse_sens);
                player.pitch = clamp_val(player.pitch - input.mouse_dy * base_mouse_sens, -1.1f, 1.2f);
            } else if (v.dying_s > 0.0f && !v.is_wreck) {
                // Out of control and burning (WarSimulation::fall_burning), only the way out is left
                player.pos = v.pos;
                player.tv_active = false;
                const Vec3 nose = v.use_basis ? v.basis_fwd : forward_xz(v.yaw);
                v.chase_cam_fwd = normalize(lerp(v.chase_cam_fwd, nose, saturate(dt * 2.0f)), nose);
                v.chase_cam_up = { 0.0f, 1.0f, 0.0f };
                player.yaw = wrap_angle(player.yaw + input.mouse_dx * base_mouse_sens);
                player.pitch = clamp_val(player.pitch - input.mouse_dy * base_mouse_sens, -0.75f, 0.65f);
            } else if (player.only_vehicle != -2 && (v.is_wreck || v.hp <= 0.0f)) {
                player.pos = v.pos; // it goes up in this tick (tc_wheel_destroyed), and those inside with it
            } else if (v.is_wreck || v.hp <= 0.0f) {
                v.player_occupied = false;
                player.in_vehicle_idx = -1;
                player.vehicle_seat = 0u;
                player.flir_mode = 0u;
                player.tv_active = false;
                player.tv_fuel = 0.0f;
                // Sprint 43: Standalone safety net — if the player's vehicle hits 0 HP inside update_player_and_vehicles,
                // kill the occupant and launch their body out cleanly!
                if (!player.menu_bg_mode && player.player_alive) {
                    const Vec3 ej = normalize(right_xz(v.yaw) + forward_xz(v.yaw) * 0.25f, { 1.0f, 0.0f, 0.0f });
                    player.hp = 0.0f;
                    player.player_alive = false;
                    player.deaths++;
                    player.death_timer = 7.0f;
                    player.respawn_delay = 7.0f;
                    player.death_fall_timer = 0.0f;
                    player.death_thud_played = false;
                    player.death_roll_sign = (pv_next_f01(rng) < 0.5f) ? -1.0f : 1.0f;
                    player.pos = v.pos + ej * (v.collision_radius * 0.65f + 1.4f) + Vec3{ 0.0f, 1.35f, 0.0f };
                    player.death_pos = player.pos;
                    player.death_vel = v.vel * 0.50f + ej * 9.0f + Vec3{ 0.0f, 6.8f, 0.0f };
                    player.death_body_airborne = true;
                    player.death_body_bounced = false;
                    float gy = sample_support_y(terrain, collider, player.pos.x, player.pos.z, player.pos.y + 0.5f, 2.2f);
                    if (terrain.valid()) gy = std::max(gy, terrain.water_height - 0.15f);
                    player.death_ground_y = gy;
                }
            } else {
                // Sprint 35+37: Direct TC2/AIX2 Joystick Camera Select (Btn 4=Dash, POV Up=Virtual HUD, POV Down=Follow Close/Wide)
                // + 4-Stage Aircraft Camera Cycle ([C] & Stick Btn 6)
                if (input.vehicle_cam_select >= 0) {
                    if (is_aircraft_kind(v.kind)) {
                        if (input.vehicle_cam_select == 0) {
                            player.vehicle_cam_mode = 0u;
                        } else if (input.vehicle_cam_select == 1) {
                            player.vehicle_cam_mode = 1u;
                        } else {
                            player.vehicle_cam_mode = (player.vehicle_cam_mode == 2u) ? 3u : 2u;
                        }
                        static constexpr const char* kAirCamLabels[4] = {
                            "CAM [1]: 1/4 COCKPIT DASH",
                            "CAM [2]: 2/4 VIRTUAL HUD",
                            "CAM [3]: 3/4 FOLLOW CLOSE",
                            "CAM [3]: 4/4 FOLLOW WIDE"
                        };
                        push_killfeed(player, kAirCamLabels[player.vehicle_cam_mode & 3u]);
                    } else {
                        player.vehicle_cam_mode = (input.vehicle_cam_select <= 1)
                            ? 0u
                            : ((player.vehicle_cam_mode == 2u) ? 3u : 2u);
                    }
                    player.vehicle_third_person = (player.vehicle_cam_mode >= 2u);
                } else if (input.toggle_veh_cam_c) {
                    if (is_aircraft_kind(v.kind)) {
                        player.vehicle_cam_mode = static_cast<uint8_t>((player.vehicle_cam_mode + 1u) % 4u);
                        static constexpr const char* kAirCamLabels[4] = {
                            "CAM [C]: 1/4 COCKPIT DASH",
                            "CAM [C]: 2/4 VIRTUAL HUD",
                            "CAM [C]: 3/4 FOLLOW CLOSE",
                            "CAM [C]: 4/4 FOLLOW WIDE"
                        };
                        push_killfeed(player, kAirCamLabels[player.vehicle_cam_mode & 3u]);
                    } else {
                        if (player.vehicle_cam_mode == 0u) {
                            player.vehicle_cam_mode = 2u;
                        } else if (player.vehicle_cam_mode == 2u) {
                            player.vehicle_cam_mode = 3u;
                        } else {
                            player.vehicle_cam_mode = 0u;
                        }
                    }
                    player.vehicle_third_person = (player.vehicle_cam_mode >= 2u);
                }

                // Sprint 13: [N] cycles FLIR Thermal Imaging (0=OFF -> 1=WHITE-HOT -> 2=BLACK-HOT -> 0)
                if (input.toggle_flir_n) {
                    player.flir_mode = static_cast<uint8_t>((player.flir_mode + 1u) % 3u);
                    const char* flir_lbl = (player.flir_mode == 1u) ? "FLIR: WHITE-HOT THERMAL"
                                         : (player.flir_mode == 2u) ? "FLIR: BLACK-HOT THERMAL"
                                                                    : "FLIR: OFF";
                    push_killfeed(player, flir_lbl);
                }

                if (v.primary_ammo_max <= 0) {
                    init_vehicle_ammo(v);
                }
                v.primary_cd = std::max(0.0f, v.primary_cd - dt);
                v.secondary_cd = std::max(0.0f, v.secondary_cd - dt);
                v.jump_cd = std::max(0.0f, v.jump_cd - dt);
                v.flares_cd = std::max(0.0f, v.flares_cd - dt);
                v.veh_gun_bloom_hold = std::max(0.0f, v.veh_gun_bloom_hold - dt);
                if (v.veh_gun_bloom_hold <= 0.0f) {
                    const auto& pspec = assets::GetTcVehicleWeaponSpec(player_veh_primary_role(v, player.vehicle_seat));
                    v.veh_gun_bloom_deg = std::max(pspec.disp_min_deg, v.veh_gun_bloom_deg - pspec.disp_dec_deg * dt);
                }
                v.ffb_recoil_kick *= std::exp(-14.0f * dt);
                v.ffb_jolt_timer = std::max(0.0f, v.ffb_jolt_timer - dt);
                step_vehicle_recoil(v, dt);

                const bool is_a10 = (v.kind == VehicleKind::A10Warthog);
                const bool is_jet = is_fixed_wing_kind(v.kind);
                const bool is_heli = is_rotorcraft_kind(v.kind);
                const bool is_transport_heli = (v.kind == VehicleKind::BlackHawk);

                // Sprint 13+41: Multi-Seat Pilot (F1) / Gunner or Door Minigun (F2) Switching in Choppers!
                if (is_heli) {
                    if (input.seat_select == 2 && player.vehicle_seat != 1u) {
                        player.vehicle_seat = 1u;
                        if (!is_transport_heli && player.flir_mode == 0u) {
                            player.flir_mode = 1u; // Default White-Hot FLIR when entering Attack Gunner optics!
                        }
                        v.ai_orbit_phase = std::atan2(v.pos.z - battlefront_center.z, v.pos.x - battlefront_center.x);
                        const Vec3 turret_p = compute_chopper_turret_pos(v);
                        const Vec3 to_bf = battlefront_center - turret_p;
                        const float horiz = std::sqrt(to_bf.x * to_bf.x + to_bf.z * to_bf.z);
                        if (horiz > 1.0f) {
                            player.gunner_yaw = std::atan2(to_bf.x, to_bf.z);
                            player.gunner_pitch = clamp_val(std::atan2(to_bf.y, horiz), -1.15f, 0.35f);
                        } else {
                            player.gunner_yaw = v.yaw;
                            player.gunner_pitch = -0.35f;
                        }
                        push_killfeed(player, is_transport_heli
                            ? "SEAT [F2]: DOOR M134 MINIGUN // AI PILOT ORBITING"
                            : "SEAT [F2]: GUNNER OPTICS // AI CO-PILOT ORBITING");
                    } else if (input.seat_select == 1 && (player.vehicle_seat != 0u || player.tv_active)) {
                        player.vehicle_seat = 0u;
                        player.tv_active = false;
                        player.tv_fuel = 0.0f;
                        player.yaw = v.yaw;
                        player.pitch = clamp_val(v.pitch, -0.55f, 0.45f);
                        push_killfeed(player, "SEAT [F1]: PILOT CONTROLS");
                    }
                } else {
                    player.vehicle_seat = 0u;
                    player.tv_active = false;
                    player.tv_fuel = 0.0f;
                }

                // Sprint 10+12+41: Aircraft Special Ordnance Toggle (`V` / `2`) — Transport Choppers are unarmed pilots!
                if ((is_jet || (is_heli && !is_transport_heli)) && (input.toggle_ordnance_v || input.weapon_slot == 2)) {
                    player.aircraft_ordnance_mode = (player.aircraft_ordnance_mode == 0u) ? 1u : 0u;
                    if (is_a10) {
                        push_killfeed(player, (player.aircraft_ordnance_mode == 1u)
                            ? "ORDNANCE: MK-82 500LB CCIP BOMBS"
                            : "ORDNANCE: AGM-65 MAVERICK");
                    } else if (is_jet) {
                        push_killfeed(player, (player.aircraft_ordnance_mode == 1u)
                            ? "ORDNANCE: MK-82 500LB CCIP BOMBS"
                            : "ORDNANCE: AIM-9 SIDEWINDER");
                    } else {
                        push_killfeed(player, (player.aircraft_ordnance_mode == 1u)
                            ? "ORDNANCE: AGM-114 HELLFIRE"
                            : "ORDNANCE: HYDRA-70 ROCKET SALVO");
                    }
                }

                if (is_jet) {
                    // ================================================================
                    // Sprint 7+12: True 6-DOF Orthonormal Fixed-Wing Physics (F/A-18 & A-10 Warthog!)
                    // ================================================================
                    if (!v.use_basis) {
                        v.init_basis_from_yaw_pitch(v.yaw, 0.04f, 0.0f);
                    }

                    const bool want_afterburner = (input.turbo_shift || input.sprint) && v.turbo_energy > 0.04f;
                    v.turbo_active = want_afterburner;
                    if (want_afterburner) {
                        v.turbo_energy = std::max(0.0f, v.turbo_energy - 0.18f * dt);
                    } else {
                        v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.16f * dt);
                    }

                    // Throttle tracking: SideWinder FF2 throttle lever (stick mode) OR Keyboard W/S/Space/Ctrl (auto-stable mode)
                    if (input.joy_active && input.joy_throttle_valid) {
                        v.throttle = lerp(v.throttle, clamp_val(input.joy_throttle, 0.0f, 1.0f), saturate(dt * 8.0f));
                    } else {
                        float thr_delta = input.move_forward;
                        if (std::abs(thr_delta) < 0.01f) {
                            if (input.jump || input.collective > 0.1f) thr_delta = 0.7f;
                            else if (input.crouch || input.collective < -0.1f) thr_delta = -0.7f;
                        }
                        const float min_kb_thr = v.grounded ? 0.20f : (is_a10 ? 0.52f : 0.58f); // Auto-stable cruise floor in air
                        if (std::abs(thr_delta) > 0.01f) {
                            v.throttle = clamp_val(v.throttle + thr_delta * 0.55f * dt, min_kb_thr, 1.0f);
                        } else if (want_afterburner) {
                            v.throttle = lerp(v.throttle, 1.0f, saturate(dt * 3.0f));
                        } else if (!v.grounded && v.throttle < min_kb_thr) {
                            v.throttle = lerp(v.throttle, min_kb_thr, saturate(dt * 2.5f));
                        }
                    }

                    const float cur_spd = length(v.vel);
                    v.airspeed = cur_spd;

                    if (input.joy_active) {
                        // ============================================================
                        // JOYSTICK MODE (SideWinder FF2): FULL UNASSISTED 6-DOF DYNAMICS
                        // ============================================================
                        const float roll_cmd = clamp_val(input.joy_roll, -1.0f, 1.0f);
                        const float pitch_cmd = clamp_val(input.joy_pitch, -1.0f, 1.0f);
                        const float yaw_cmd = clamp_val(input.joy_yaw, -1.0f, 1.0f);

                        // Airspeed-scaled aerodynamic control authority (A-10 Warthog has forgiving low-speed agility!)
                        const float air_auth = v.grounded
                            ? clamp_val(cur_spd / 36.0f, 0.25f, 1.0f)
                            : (is_a10
                                ? clamp_val(cur_spd / 38.0f, 0.55f, 1.20f)
                                : clamp_val(cur_spd / 55.0f, 0.35f, 1.15f));

                        const float roll_rate = v.grounded ? 0.0f : (roll_cmd * (is_a10 ? 2.65f : 2.85f) * clamp_val(air_auth, 0.45f, 1.15f));
                        const float pitch_rate = pitch_cmd * (is_a10 ? 2.10f : 1.85f) * air_auth;
                        const float yaw_rate = (v.grounded ? (roll_cmd * 0.95f + yaw_cmd * 1.10f) : (yaw_cmd * (is_a10 ? 0.92f : 0.68f)));

                        // Apply intrinsic basis rotations (Roll around basis_fwd, Pitch around basis_right, Yaw around basis_up)
                        if (std::abs(roll_rate) > 1e-5f) {
                            const float dR = roll_rate * dt;
                            const float cr = std::cos(dR), sr = std::sin(dR);
                            const Vec3 nr = v.basis_right * cr - v.basis_up * sr;
                            const Vec3 nu = v.basis_up * cr + v.basis_right * sr;
                            v.basis_right = nr;
                            v.basis_up = nu;
                        }
                        if (std::abs(pitch_rate) > 1e-5f) {
                            const float dP = pitch_rate * dt;
                            const float cp = std::cos(dP), sp = std::sin(dP);
                            const Vec3 nf = v.basis_fwd * cp + v.basis_up * sp;
                            const Vec3 nu = v.basis_up * cp - v.basis_fwd * sp;
                            v.basis_fwd = nf;
                            v.basis_up = nu;
                        }
                        if (std::abs(yaw_rate) > 1e-5f) {
                            const float dY = yaw_rate * dt;
                            const float cy = std::cos(dY), sy = std::sin(dY);
                            const Vec3 nf = v.basis_fwd * cy + v.basis_right * sy;
                            const Vec3 nr = v.basis_right * cy - v.basis_fwd * sy;
                            v.basis_fwd = nf;
                            v.basis_right = nr;
                        }
                        orthonormalize_basis(v.basis_right, v.basis_up, v.basis_fwd);
                    } else {
                        // ============================================================
                        // MOUSE & KEYBOARD MODE: AUTO-STABILIZED COORDINATED FLIGHT
                        // Smooth coordinated banked turns + automatic wing leveling + steady horizon!
                        // ============================================================
                        sync_euler_from_basis(v);
                        const float mouse_turn = clamp_val(input.mouse_dx * (is_a10 ? 0.0027f : 0.0024f), -0.15f, 0.15f);
                        const float key_turn = input.move_right * (is_a10 ? 1.65f : 1.45f) * dt;
                        const float turn_rate_est = clamp_val(input.mouse_dx * 0.025f + input.move_right * 0.90f, -1.0f, 1.0f);

                        v.yaw = wrap_angle(v.yaw + mouse_turn + key_turn);
                        const float min_pitch = v.grounded ? -0.02f : -0.92f;
                        const float max_pitch = 1.02f;
                        v.pitch = clamp_val(v.pitch - input.mouse_dy * 0.0020f, min_pitch, max_pitch);

                        // Gentle pitch auto-leveling back toward level cruise when mouse is still
                        if (!v.grounded && std::abs(input.mouse_dy) < 0.5f) {
                            v.pitch = lerp(v.pitch, clamp_val(v.pitch, -0.18f, 0.18f), saturate(dt * 0.85f));
                        }

                        // Coordinated bank into turns (up to +/-48 deg), auto-leveling smoothly to 0 deg!
                        const float target_roll = v.grounded ? 0.0f : clamp_val(-turn_rate_est * 0.84f, -0.84f, 0.84f);
                        v.roll = lerp(v.roll, target_roll, saturate(dt * 5.8f));

                        v.init_basis_from_yaw_pitch(v.yaw, v.pitch, v.roll);
                    }

                    // Aerodynamics: Thrust + Afterburner/WEP + Drag + Gravity + Lift + AoA alignment
                    const Vec3 prev_vel = v.vel;
                    const float eff_throttle = want_afterburner ? (is_a10 ? 1.24f : 1.35f) : v.throttle;
                    const float thrust_accel = is_a10
                        ? ((eff_throttle <= 1.0f) ? (eff_throttle * 66.0f) : (66.0f + (eff_throttle - 1.0f) * 85.0f)) // Cruise 95..155 m/s, WEP ~162 m/s
                        : ((eff_throttle <= 1.0f) ? (eff_throttle * 73.0f) : (73.0f + (eff_throttle - 1.0f) * 212.0f));

                    Vec3 acc = v.basis_fwd * thrust_accel;
                    acc.y -= 9.81f; // Gravity (natural climb bleed & dive acceleration)

                    // Aerodynamic wing lift along basis_up (A-10 straight wings generate 1G lift down to ~34 m/s!)
                    const float lift_frac = is_a10
                        ? clamp_val((cur_spd - 16.0f) / 18.0f, 0.0f, 1.0f)
                        : clamp_val((cur_spd - 22.0f) / 24.0f, 0.0f, 1.0f);
                    acc += v.basis_up * (9.81f * lift_frac);

                    // Clean runway takeoff lift assist so jet never gets stuck on uneven terrain!
                    if (v.grounded && eff_throttle > 0.60f && cur_spd > (is_a10 ? 24.0f : 28.0f)) {
                        acc.y += 15.0f;
                        if (v.basis_fwd.y < 0.16f) {
                            const float dP = 0.65f * dt;
                            const float cp = std::cos(dP), sp = std::sin(dP);
                            const Vec3 nf = v.basis_fwd * cp + v.basis_up * sp;
                            const Vec3 nu = v.basis_up * cp - v.basis_fwd * sp;
                            v.basis_fwd = nf;
                            v.basis_up = nu;
                            orthonormalize_basis(v.basis_right, v.basis_up, v.basis_fwd);
                        }
                    }

                    // Quadratic + linear aerodynamic drag
                    constexpr float kDragQuad = 0.0028f;
                    constexpr float kDragLin = 0.080f;
                    if (cur_spd > 0.1f) {
                        const float drag_mag = kDragQuad * cur_spd * cur_spd + kDragLin * cur_spd;
                        acc -= (v.vel / cur_spd) * drag_mag;
                    }

                    v.vel += acc * dt;

                    // Airflow AoA alignment: turns velocity vector crisply toward jet's nose (basis_fwd)
                    const float spd_after = length(v.vel);
                    if (spd_after > 12.0f) {
                        const float align_rate = v.grounded ? 6.0f : clamp_val((is_a10 ? 1.8f : 1.2f) + 3.8f * lift_frac, 1.2f, 5.6f);
                        const float fwd_proj = std::max(0.0f, dot(v.vel, v.basis_fwd));
                        const float blend_spd = lerp(spd_after, fwd_proj, 0.15f);
                        v.vel = lerp(v.vel, v.basis_fwd * blend_spd, saturate(dt * align_rate));
                    }

                    // Clamp max airspeed slightly above Mach/WEP ceiling
                    const float max_air_spd = is_a10 ? 172.0f : 235.0f;
                    const float final_spd = length(v.vel);
                    if (final_spd > max_air_spd) {
                        v.vel *= (max_air_spd / final_spd);
                    }
                    v.airspeed = length(v.vel);

                    // Realistic G-load calculation: normal felt acceleration along basis_up / 9.81
                    const Vec3 dv_dt = (v.vel - prev_vel) / std::max(dt, 1e-4f);
                    const Vec3 felt_acc = dv_dt - Vec3{ 0.0f, -9.81f, 0.0f };
                    const float raw_g = clamp_val(dot(felt_acc, v.basis_up) / 9.81f, -3.0f, 9.0f);
                    v.g_load = lerp(v.g_load, raw_g, saturate(dt * 8.0f));
                    v.stall_warning = (!v.grounded && v.airspeed < (is_a10 ? 34.0f : 42.0f));

                    // Integrate position & world bounds (smooth inward bounce if reaching map edge)
                    v.pos += v.vel * dt;
                    if (v.pos.x < -half_x) { v.pos.x = -half_x; v.vel.x = std::abs(v.vel.x) * 0.6f; }
                    if (v.pos.x >  half_x) { v.pos.x =  half_x; v.vel.x = -std::abs(v.vel.x) * 0.6f; }
                    if (v.pos.z < -half_z) { v.pos.z = -half_z; v.vel.z = std::abs(v.vel.z) * 0.6f; }
                    if (v.pos.z >  half_z) { v.pos.z =  half_z; v.vel.z = -std::abs(v.vel.z) * 0.6f; }
                    v.pos.y = std::min(v.pos.y, terrain.water_height + 520.0f);

                    // Sprint 43: Progressive aircraft water submersion (>2% in water -> escalating damage,
                    // hydrodynamic drag, drowned engines, and sinking all the way to the underwater seabed!).
                    const bool jet_in_water = apply_aircraft_water_submersion(v, terrain, dt, rng, out_part);

                    // Terrain / 3D carrier deck / underwater seabed collision (NO solid water floor!)
                    const float support_h = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
                    const float ground_y = support_h + v.ground_offset_y + 0.02f;
                    if (v.pos.y <= ground_y) {
                        const float sink = -v.vel.y;
                        v.pos.y = ground_y;
                        if (jet_in_water) {
                            // Settled onto the underwater seabed — stop sinking while water damage finishes off the flooded jet
                            if (v.vel.y < 0.0f) v.vel.y = 0.0f;
                            v.vel.x *= std::exp(-5.0f * dt);
                            v.vel.z *= std::exp(-5.0f * dt);
                            v.airspeed = length(v.vel);
                            v.grounded = true;
                        } else if (v.basis_fwd.y < -0.45f && sink > 28.0f) {
                            // Full nose-dive impact -> heavy damage + huge jolt
                            v.hp = std::max(0.0f, v.hp - sink * 11.0f);
                            v.last_hit = 1.0f; // there is nowhere left to fall
                            v.ffb_jolt_x = pv_rand_signed(rng) * 0.8f;
                            v.ffb_jolt_y = -1.0f;
                            v.ffb_jolt_timer = 0.22f;
                            v.vel.y = std::max(6.0f, sink * 0.22f);
                            v.basis_fwd.y = 0.12f;
                            v.basis_up = { 0.0f, 1.0f, 0.0f };
                            orthonormalize_basis(v.basis_right, v.basis_up, v.basis_fwd);
                        } else {
                            // Skim / runway & carrier deck touchdown -> strong FFB jolt & wheel brakes!
                            if (sink > 4.0f) {
                                v.ffb_jolt_x = pv_rand_signed(rng) * 0.35f;
                                v.ffb_jolt_y = -clamp_val(sink / 16.0f, 0.35f, 0.90f);
                                v.ffb_jolt_timer = 0.15f;
                                if (sink > 12.0f) {
                                    v.hp = std::max(10.0f, v.hp - sink * 1.4f);
                                }
                            }
                            if (v.vel.y < 0.0f) {
                                v.vel.y = (v.airspeed > 40.0f && sink > 6.0f) ? (sink * 0.28f) : 0.0f;
                            }
                            if (eff_throttle < 0.12f) {
                                const float brake = std::exp(-3.5f * dt);
                                v.vel.x *= brake;
                                v.vel.z *= brake;
                                v.airspeed = length(v.vel);
                            }
                            if (v.basis_fwd.y < 0.02f) {
                                v.basis_fwd.y = 0.04f;
                                v.basis_up = lerp(v.basis_up, Vec3{ 0.0f, 1.0f, 0.0f }, 0.6f);
                                orthonormalize_basis(v.basis_right, v.basis_up, v.basis_fwd);
                            }
                        }
                        v.grounded = (v.airspeed < 36.0f && v.vel.y <= 0.5f);
                    } else {
                        v.grounded = false;
                    }

                    // Sprint 8: Spring-lagged dynamic 3P Chase Camera in Joystick mode;
                    // tightly aligned & comfortable upright horizon in Auto-Stable Mouse/KB mode!
                    if (!v.chase_cam_init) {
                        v.chase_cam_fwd = v.basis_fwd;
                        v.chase_cam_up = input.joy_active ? v.basis_up : Vec3{ 0.0f, 1.0f, 0.0f };
                        v.chase_cam_init = true;
                    } else if (input.joy_active) {
                        v.chase_cam_fwd = normalize(lerp(v.chase_cam_fwd, v.basis_fwd, saturate(dt * 4.8f)), v.basis_fwd);
                        v.chase_cam_up = normalize(lerp(v.chase_cam_up, v.basis_up, saturate(dt * 4.2f)), v.basis_up);
                    } else {
                        v.chase_cam_fwd = v.basis_fwd;
                        const Vec3 desired_up = normalize(lerp(Vec3{ 0.0f, 1.0f, 0.0f }, v.basis_up, 0.25f), Vec3{ 0.0f, 1.0f, 0.0f });
                        v.chase_cam_up = normalize(lerp(v.chase_cam_up, desired_up, saturate(dt * 7.5f)), desired_up);
                    }

                    sync_euler_from_basis(v);
                    player.yaw = v.yaw;
                    player.pitch = v.pitch;

                    // Twin glowing blue-orange afterburner plumes!
                    if (want_afterburner) {
                        for (int side = -1; side <= 1; side += 2) {
                            ParticleSpawnReq ep;
                            ep.pos = v.pos - v.basis_fwd * 6.8f + v.basis_right * (static_cast<float>(side) * 0.72f);
                            ep.vel = v.vel * 0.30f - v.basis_fwd * 38.0f + Vec3{ pv_rand_signed(rng), pv_rand_signed(rng), pv_rand_signed(rng) } * 1.8f;
                            ep.color = (pv_next_f01(rng) < 0.55f) ? Vec4{ 0.38f, 0.72f, 1.0f, 0.96f } : Vec4{ 1.0f, 0.62f, 0.18f, 0.96f };
                            ep.size = 1.25f;
                            ep.growth = 2.4f;
                            ep.life = 0.20f;
                            ep.type = ParticleType::ExplosionFire;
                            ep.emissive = 5.5f;
                            ep.drag = 2.6f;
                            out_part.push_back(ep);
                        }
                        if (pv_next_f01(rng) < 0.20f) {
                            out_audio.push_back({ SoundEventType::InterceptorTurbo, v.pos, 0.45f, 1.28f, true });
                        }
                    }

                    // High-G wingtip vapor trails!
                    if (!v.grounded && std::abs(v.g_load) > 3.2f && v.airspeed > 80.0f) {
                        for (int side = -1; side <= 1; side += 2) {
                            ParticleSpawnReq vt;
                            vt.pos = v.pos - v.basis_fwd * 1.4f + v.basis_right * (static_cast<float>(side) * 5.6f);
                            vt.vel = v.vel * 0.15f + Vec3{ pv_rand_signed(rng), pv_rand_signed(rng), pv_rand_signed(rng) } * 0.8f;
                            vt.color = { 0.92f, 0.96f, 1.0f, 0.36f };
                            vt.size = 0.65f;
                            vt.growth = 1.8f;
                            vt.life = 0.45f;
                            vt.type = ParticleType::Smoke;
                            vt.emissive = 0.0f;
                            vt.drag = 2.2f;
                            out_part.push_back(vt);
                        }
                    }

                    // Air-to-Air / Air-to-Ground Target Lock-On Acquisition (22 deg cone, 1400m range)
                    acquire_air_target_lock(v, v.basis_fwd, vehicles);

                    // Countermeasure Flares (`X` / Joy Btn 3)
                    if (input.deploy_flares_x && v.flares_cd <= 0.0f) {
                        deploy_countermeasure_flares(v, v.basis_fwd, v.basis_right, v.basis_up, rng, out_part, out_audio, out_flares);
                    }

                    // Primary (LMB / Joy Trigger): A-10 GAU-8/A Avenger 30mm BRRRT (60 rps!) OR F/A-18 Twin 20mm Vulcan!
                    if (input.fire && v.primary_cd <= 0.0f && v.primary_ammo > 0) {
                        if (is_a10) {
                            const auto& gspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::Gau8Cannon);
                            // Sprint 12+48 + M5b: A-10 Warthog GAU-8/A Avenger 30mm Rotary Cannon (TC EBX cadence/ballistics)
                            const int burst_n = std::min<int>(2, v.primary_ammo);
                            v.primary_cd = std::max(0.024f, (60.0f / std::max(1.0f, gspec.rate_of_fire_rpm)) * static_cast<float>(burst_n));
                            v.primary_ammo -= burst_n;
                            const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, gspec.disp_min_deg, gspec.disp_max_deg);
                            const float disp_rad = deg_to_rad(cur_bloom);
                            v.veh_gun_bloom_deg = std::min(gspec.disp_max_deg, cur_bloom + gspec.disp_inc_deg * static_cast<float>(burst_n));
                            v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                            const Vec3 nose_muzzle = v.pos + v.basis_fwd * 6.8f - v.basis_up * 0.55f;
                            for (int b = 0; b < burst_n; ++b) {
                                const float rot_ang = static_cast<float>(v.barrel_toggle++) * 0.90f;
                                const Vec3 muzzle = nose_muzzle +
                                                    v.basis_right * (std::cos(rot_ang) * 0.16f) +
                                                    v.basis_up * (std::sin(rot_ang) * 0.16f) +
                                                    v.basis_fwd * (static_cast<float>(b) * 1.1f);
                                const Vec3 shot_d = normalize(
                                    v.basis_fwd + (v.basis_right * pv_rand_signed(rng) + v.basis_up * pv_rand_signed(rng)) * disp_rad,
                                    v.basis_fwd);
                                ProjectileSpawnReq pr;
                                pr.origin = muzzle;
                                pr.vel = shot_d * gspec.muzzle_speed_mps + v.vel * 0.35f;
                                pr.color = (b == 0) ? Vec4{ 1.0f, 0.92f, 0.56f, 0.96f } : Vec4{ 1.0f, 0.74f, 0.28f, 0.92f };
                                pr.damage = std::max(55.0f, gspec.start_damage);
                                pr.start_damage = std::max(55.0f, gspec.start_damage);
                                pr.end_damage = std::max(28.0f, gspec.end_damage);
                                pr.falloff_start_m = gspec.falloff_start_m;
                                pr.falloff_end_m = gspec.falloff_end_m;
                                pr.drag_coeff = gspec.drag_coeff;
                                pr.splash_radius = 0.0f;   // Sprint 41: Pure kinetic 30mm DU lead/uranium rounds (NO missile fireballs!)
                                pr.splash_impulse = 0.0f;
                                pr.thickness = 0.068f;     // Crisp heavy-caliber tracer
                                pr.intensity = 3.8f;
                                pr.gravity = gspec.gravity_mps2;
                                pr.max_life = 2.8f;
                                pr.team = static_cast<uint8_t>(player.team);
                                pr.weapon_type = 5u;       // A-10 GAU-8 30mm DU armor-piercing (AIX2 Mat 56)
                                pr.owner_is_player = true;
                                out_proj.push_back(pr);
                            }

                            ParticleSpawnReq mf;
                            mf.pos = nose_muzzle + v.basis_fwd * 0.4f;
                            mf.vel = v.vel + v.basis_fwd * 18.0f;
                            mf.color = { 1.0f, 0.88f, 0.42f, 1.0f };
                            mf.size = 1.65f;
                            mf.life = 0.07f;
                            mf.type = ParticleType::MuzzleFlash;
                            mf.emissive = 7.5f;
                            out_part.push_back(mf);

                            // Heavy SideWinder FF2 GAU-8 rotary cannon rumble + TC vehicle recoil!
                            v.ffb_recoil_kick = std::min(1.0f, std::max(v.ffb_recoil_kick + 0.55f, 0.72f));
                            apply_vehicle_recoil(v, gspec, rng);

                            AudioEvent gau_ev;
                            gau_ev.type = SoundEventType::CustomSound;
                            gau_ev.pos = nose_muzzle;
                            gau_ev.volume = 0.95f;
                            gau_ev.pitch = 0.97f + pv_next_f01(rng) * 0.06f;
                            gau_ev.is_player = true;
                            gau_ev.sound_name = "gau8";
                            out_audio.push_back(std::move(gau_ev));
                        } else {
                            const auto& jspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::JetCannon);
                            v.primary_cd = 60.0f / std::max(1.0f, jspec.rate_of_fire_rpm);
                            --v.primary_ammo;
                            const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, jspec.disp_min_deg, jspec.disp_max_deg);
                            const float disp_rad = deg_to_rad(cur_bloom);
                            v.veh_gun_bloom_deg = std::min(jspec.disp_max_deg, cur_bloom + jspec.disp_inc_deg);
                            v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                            const float side = (v.barrel_toggle++ & 1u) ? 1.15f : -1.15f;
                            const Vec3 muzzle = v.pos + v.basis_fwd * 6.2f + v.basis_right * side - v.basis_up * 0.25f;
                            const Vec3 shot_d = normalize(
                                v.basis_fwd + (v.basis_right * pv_rand_signed(rng) + v.basis_up * pv_rand_signed(rng)) * disp_rad,
                                v.basis_fwd);

                            ProjectileSpawnReq pr;
                            pr.origin = muzzle;
                            pr.vel = shot_d * jspec.muzzle_speed_mps + v.vel * 0.35f;
                            pr.color = { 1.0f, 0.90f, 0.52f, 0.94f };
                            pr.damage = std::max(40.0f, jspec.start_damage);
                            pr.start_damage = std::max(40.0f, jspec.start_damage);
                            pr.end_damage = std::max(20.0f, jspec.end_damage);
                            pr.falloff_start_m = jspec.falloff_start_m;
                            pr.falloff_end_m = jspec.falloff_end_m;
                            pr.drag_coeff = jspec.drag_coeff;
                            pr.splash_radius = 0.0f;   // Sprint 41: Pure kinetic 20mm Vulcan lead rounds (NO missile fireballs!)
                            pr.splash_impulse = 0.0f;
                            pr.thickness = 0.052f;     // Crisp thin tracer
                            pr.intensity = 3.2f;
                            pr.gravity = jspec.gravity_mps2;
                            pr.max_life = 2.6f;
                            pr.team = static_cast<uint8_t>(player.team);
                            pr.weapon_type = 4u;       // Anti-personnel / Anti-light-armor / Anti-air (glances off MBT tanks!)
                            pr.owner_is_player = true;
                            out_proj.push_back(pr);

                            ParticleSpawnReq mf;
                            mf.pos = muzzle;
                            mf.vel = v.vel;
                            mf.color = { 1.0f, 0.92f, 0.55f, 1.0f };
                            mf.size = 1.1f;
                            mf.life = 0.06f;
                            mf.type = ParticleType::MuzzleFlash;
                            mf.emissive = 5.5f;
                            out_part.push_back(mf);
                            apply_vehicle_recoil(v, jspec, rng);

                            v.ffb_recoil_kick = std::min(1.0f, v.ffb_recoil_kick + 0.52f);
                            out_audio.push_back({ SoundEventType::StealthHeliCannon, muzzle, 0.85f, 1.36f + pv_next_f01(rng) * 0.10f, true });
                        }
                    }

                    // Secondary (RMB / Joy Btn 2): Authentic TC2 finite ordnance (rearm at friendly Airfield/Carrier!)
                    // Mode 0 = AGM-65 Maverick (A-10, 6) / AIM-9 Sidewinder (F/A-18, 6)
                    // Mode 1 = Mk-82 500lb CCIP Bombs (4 on F/A-18, 6 on A-10)!
                    if (input.alt_fire && v.secondary_cd <= 0.0f) {
                        if (player.aircraft_ordnance_mode == 1u) {
                            if (v.alt_ammo > 0) {
                                // Sprint 10+48: Mk-82 500lb CCIP Dumb Bombs (twin release matching CCIP gravity = 18.0f, finite!)
                                v.secondary_cd = 0.45f;
                                const int drop_n = std::min<int>(2, v.alt_ammo);
                                v.alt_ammo -= drop_n;
                                consume_mounted_missile_pylons(v, true, static_cast<uint32_t>(drop_n));
                                for (int k = 0; k < drop_n; ++k) {
                                    const int side = (k == 0) ? -1 : 1;
                                    const Vec3 pylon = v.pos + v.basis_fwd * 0.6f + v.basis_right * (static_cast<float>(side) * 2.8f) - v.basis_up * 0.75f;
                                    ProjectileSpawnReq pr;
                                    pr.origin = pylon;
                                    pr.vel = v.vel * 0.95f - v.basis_up * 3.0f;
                                    pr.color = { 1.0f, 0.82f, 0.25f, 1.0f };
                                    pr.damage = 550.0f;
                                    pr.splash_radius = 24.0f;
                                    pr.splash_impulse = 34.0f;
                                    pr.thickness = 0.36f;
                                    pr.intensity = 7.5f;
                                    pr.gravity = 18.0f;
                                    pr.max_life = 12.0f;
                                    pr.team = static_cast<uint8_t>(player.team);
                                    pr.weapon_type = 2u;
                                    pr.owner_is_player = true;
                                    pr.homing_target_veh_id = -1;
                                    out_proj.push_back(pr);
                                }
                                v.ffb_recoil_kick = 0.65f;
                                out_audio.push_back({ SoundEventType::RocketLaunch, v.pos, 0.88f, 0.72f, true });
                            }
                        } else if (v.secondary_ammo > 0) {
                            --v.secondary_ammo;
                            consume_mounted_missile_pylons(v, false);
                            v.secondary_cd = 0.72f;
                            const float wing_side = (v.barrel_toggle++ & 1u) ? 3.4f : -3.4f;
                            const Vec3 pylon = v.pos + v.basis_fwd * 1.4f + v.basis_right * wing_side - v.basis_up * 0.55f;

                            ProjectileSpawnReq pr;
                            pr.origin = pylon;
                            pr.vel = v.basis_fwd * std::max(is_a10 ? 245.0f : 250.0f, v.airspeed + 85.0f);
                            pr.color = is_a10 ? Vec4{ 1.0f, 0.84f, 0.32f, 1.0f } : Vec4{ 1.0f, 0.72f, 0.22f, 1.0f };
                            pr.damage = is_a10 ? 380.0f : 300.0f;
                            pr.splash_radius = is_a10 ? 10.0f : 6.0f;
                            pr.splash_impulse = is_a10 ? 22.0f : 18.0f;
                            pr.thickness = is_a10 ? 0.33f : 0.30f;
                            pr.intensity = 10.5f;
                            pr.gravity = 0.5f;
                            pr.max_life = 4.8f;
                            pr.team = static_cast<uint8_t>(player.team);
                            pr.weapon_type = 2u;
                            pr.owner_is_player = true;
                            pr.homing_target_veh_id = v.lock_target_veh_id;
                            out_proj.push_back(pr);

                            v.ffb_recoil_kick = 0.95f;
                            out_audio.push_back({ SoundEventType::RocketLaunch, pylon, 0.98f, is_a10 ? 0.92f : 1.12f, true, "sam_launch" });
                        }
                    }
                } else if (is_heli && player.vehicle_seat == 1u) {
                    // ================================================================
                    // Sprint 13: Attack Chopper [F2] GUNNER SEAT
                    // AI Co-Pilot Orbit + Stabilized Belly Turret + 30mm M230 + TV-Missile!
                    // ================================================================
                    v.turbo_active = false;
                    v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.18f * dt);

                    constexpr float kOrbitRadius = 155.0f;
                    constexpr float kOrbitSpeed = 26.0f;
                    const float omega = kOrbitSpeed / kOrbitRadius;
                    v.ai_orbit_phase = wrap_angle(v.ai_orbit_phase + omega * dt);

                    const float desired_x = clamp_val(
                        battlefront_center.x + std::cos(v.ai_orbit_phase) * kOrbitRadius,
                        -half_x * 0.92f, half_x * 0.92f);
                    const float desired_z = clamp_val(
                        battlefront_center.z + std::sin(v.ai_orbit_phase) * kOrbitRadius,
                        -half_z * 0.92f, half_z * 0.92f);
                    const float bf_ground = terrain.valid()
                        ? std::max(sample_terrain_exact(terrain, battlefront_center.x, battlefront_center.z), terrain.water_height)
                        : battlefront_center.y;
                    const float local_ground = terrain.valid()
                        ? std::max(sample_terrain_exact(terrain, v.pos.x, v.pos.z), terrain.water_height)
                        : 0.0f;
                    const float desired_y = std::max(bf_ground, local_ground) + 75.0f;

                    const Vec3 to_des = Vec3{ desired_x, desired_y, desired_z } - v.pos;
                    const Vec3 horiz_to_des = { to_des.x, 0.0f, to_des.z };
                    const float h_dist = length(horiz_to_des);
                    const Vec3 tangent = normalize(
                        Vec3{ -std::sin(v.ai_orbit_phase), 0.0f, std::cos(v.ai_orbit_phase) },
                        { 1.0f, 0.0f, 0.0f });
                    Vec3 target_vel = tangent * kOrbitSpeed;
                    if (h_dist > 2.0f) {
                        const float pull = clamp_val(h_dist * 0.65f, 0.0f, 22.0f);
                        target_vel += (horiz_to_des / h_dist) * pull;
                        const float h_spd = std::sqrt(target_vel.x * target_vel.x + target_vel.z * target_vel.z);
                        if (h_spd > 32.0f) {
                            target_vel.x *= (32.0f / h_spd);
                            target_vel.z *= (32.0f / h_spd);
                        }
                    }
                    target_vel.y = clamp_val(to_des.y * 0.90f, -12.0f, 14.0f);

                    const Vec3 prev_vel = v.vel;
                    v.vel = lerp(v.vel, target_vel, saturate(dt * 2.5f));
                    v.pos += v.vel * dt;
                    v.pos.x = clamp_val(v.pos.x, -half_x, half_x);
                    v.pos.z = clamp_val(v.pos.z, -half_z, half_z);

                    apply_aircraft_water_submersion(v, terrain, dt, rng, out_part);
                    const float heli_g_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
                    const float ground_y = heli_g_sup + v.ground_offset_y + 0.02f;
                    if (v.pos.y < ground_y) {
                        v.pos.y = ground_y;
                        if (v.vel.y < 0.0f) v.vel.y = 0.0f;
                        v.grounded = true;
                    } else {
                        v.grounded = false;
                    }
                    v.pos.y = std::min(v.pos.y, terrain.water_height + 320.0f);

                    // Keep nose & belly turret cleanly oriented toward the battlefront!
                    const float to_bf_yaw = std::atan2(battlefront_center.x - v.pos.x, battlefront_center.z - v.pos.z);
                    v.yaw = wrap_angle(v.yaw + wrap_angle(to_bf_yaw - v.yaw) * saturate(dt * 2.4f));
                    v.pitch = lerp(v.pitch, -0.05f, saturate(dt * 3.0f));
                    v.roll = lerp(v.roll, 0.08f, saturate(dt * 3.0f));

                    v.airspeed = length(v.vel);
                    const float heli_g = clamp_val(1.0f + ((v.vel.y - prev_vel.y) / std::max(dt, 1e-4f)) / 9.81f, -1.5f, 4.5f);
                    v.g_load = lerp(v.g_load, heli_g, saturate(dt * 6.0f));
                    v.stall_warning = false;
                    v.collective_load = lerp(v.collective_load, 0.35f, saturate(dt * 4.0f));
                    v.rotor_rpm = 30.0f;

                    const Vec3 fwd = forward_xz(v.yaw);
                    const Vec3 rgt = right_xz(v.yaw);
                    if (input.deploy_flares_x && v.flares_cd <= 0.0f) {
                        deploy_countermeasure_flares(v, fwd, rgt, Vec3{ 0.0f, 1.0f, 0.0f }, rng, out_part, out_audio, out_flares);
                    }

                    if (player.tv_active) {
                        // Live Wire-Guided TV-Missile Steering (+/- 1.6 rad/s via Mouse OR SideWinder FF2 Stick!)
                        const float max_step = 1.6f * dt;
                        float stick_dyaw = 0.0f;
                        float stick_dpitch = 0.0f;
                        if (input.joy_active) {
                            stick_dyaw = clamp_val(input.joy_roll, -1.0f, 1.0f) * 1.6f * dt;
                            stick_dpitch = clamp_val(input.joy_pitch, -1.0f, 1.0f) * 1.6f * dt;
                        }
                        const float mouse_dyaw = clamp_val(input.mouse_dx * base_mouse_sens * 1.45f, -max_step, max_step);
                        const float mouse_dpitch = clamp_val(-input.mouse_dy * base_mouse_sens * 1.45f, -max_step, max_step);

                        player.tv_yaw = wrap_angle(player.tv_yaw + clamp_val(stick_dyaw + mouse_dyaw, -max_step, max_step));
                        player.tv_pitch = clamp_val(player.tv_pitch + clamp_val(stick_dpitch + mouse_dpitch, -max_step, max_step), -1.35f, 0.75f);
                        const Vec3 tv_dir = normalize(forward_from_yaw_pitch(player.tv_yaw, player.tv_pitch), { 0.0f, 0.0f, 1.0f });
                        player.tv_vel = tv_dir * 110.0f;
                        player.yaw = player.tv_yaw;
                        player.pitch = player.tv_pitch;
                    } else {
                        // Stabilized Belly Turret Slewing (-1.15 .. +0.35 rad pitch)
                        float slew_yaw = input.mouse_dx * base_mouse_sens * 0.85f;
                        float slew_pitch = -input.mouse_dy * base_mouse_sens * 0.85f;
                        if (input.joy_active) {
                            slew_yaw += clamp_val(input.joy_roll, -1.0f, 1.0f) * 1.45f * dt;
                            slew_pitch += clamp_val(input.joy_pitch, -1.0f, 1.0f) * 1.15f * dt;
                        }
                        player.gunner_yaw = wrap_angle(player.gunner_yaw + slew_yaw);
                        player.gunner_pitch = clamp_val(player.gunner_pitch + slew_pitch, -1.15f, 0.35f);
                        player.yaw = player.gunner_yaw;
                        player.pitch = player.gunner_pitch;

                        const Vec3 gunner_dir = normalize(forward_from_yaw_pitch(player.gunner_yaw, player.gunner_pitch), fwd);
                        const Vec3 turret_pos = compute_chopper_turret_pos(v);
                        acquire_air_target_lock(v, gunner_dir, vehicles);

                        // LMB / Trigger: Kinetic Door M134 Minigun (Black Hawk) OR Kinetic .50-cal / 20mm Belly Gun (Attack Heli)!
                        // Sprint 41+48: Pure kinetic lead rounds (splash_radius = 0.0f, finite ammo!)
                        if (input.fire && v.primary_cd <= 0.0f && v.primary_ammo > 0) {
                            const auto& hg_spec = assets::GetTcVehicleWeaponSpec(
                                is_transport_heli ? TcVehicleWeaponRole::MountedMinigun : TcVehicleWeaponRole::HeliGunnerCannon);
                            --v.primary_ammo;
                            v.primary_cd = std::max(0.025f, 60.0f / std::max(1.0f, hg_spec.rate_of_fire_rpm));
                            const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, hg_spec.disp_min_deg, hg_spec.disp_max_deg);
                            const float disp_rad = deg_to_rad(cur_bloom);
                            v.veh_gun_bloom_deg = std::min(hg_spec.disp_max_deg, cur_bloom + hg_spec.disp_inc_deg);
                            v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                            const Vec3 muzzle = turret_pos + gunner_dir * 1.4f;
                            const Vec3 gun_rgt = normalize(cross({ 0.0f, 1.0f, 0.0f }, gunner_dir), { 1.0f, 0.0f, 0.0f });
                            const Vec3 gun_up = normalize(cross(gunner_dir, gun_rgt), { 0.0f, 1.0f, 0.0f });
                            const Vec3 shot_d = normalize(
                                gunner_dir + (gun_rgt * pv_rand_signed(rng) + gun_up * pv_rand_signed(rng)) * disp_rad,
                                gunner_dir);
                            ProjectileSpawnReq pr;
                            pr.origin = muzzle;
                            pr.vel = shot_d * hg_spec.muzzle_speed_mps;
                            pr.color = { 1.0f, 0.88f, 0.46f, 0.94f };
                            pr.damage = std::max(36.0f, hg_spec.start_damage);
                            pr.start_damage = std::max(36.0f, hg_spec.start_damage);
                            pr.end_damage = std::max(20.0f, hg_spec.end_damage);
                            pr.falloff_start_m = hg_spec.falloff_start_m;
                            pr.falloff_end_m = hg_spec.falloff_end_m;
                            pr.drag_coeff = hg_spec.drag_coeff;
                            pr.splash_radius = 0.0f;   // Kinetic lead rounds — anti-personnel & light armor (NOT explosions!)
                            pr.splash_impulse = 0.0f;
                            pr.thickness = is_transport_heli ? 0.042f : 0.056f;
                            pr.intensity = is_transport_heli ? 2.6f : 3.2f;
                            pr.gravity = hg_spec.gravity_mps2;
                            pr.max_life = 2.8f;
                            pr.team = static_cast<uint8_t>(player.team);
                            pr.weapon_type = 4u;
                            pr.owner_is_player = true;
                            out_proj.push_back(pr);

                            ParticleSpawnReq mf;
                            mf.pos = muzzle;
                            mf.vel = v.vel;
                            mf.color = { 1.0f, 0.88f, 0.46f, 0.95f };
                            mf.size = is_transport_heli ? 0.72f : 0.95f;
                            mf.life = 0.06f;
                            mf.type = ParticleType::MuzzleFlash;
                            mf.emissive = 4.2f;
                            out_part.push_back(mf);

                            v.ffb_recoil_kick = std::min(1.0f, v.ffb_recoil_kick + (is_transport_heli ? 0.25f : 0.38f));
                            apply_vehicle_recoil(v, hg_spec, rng);
                            if (is_transport_heli) {
                                AudioEvent mev;
                                mev.type = SoundEventType::CustomSound;
                                mev.pos = muzzle;
                                mev.volume = 0.92f;
                                mev.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                                mev.is_player = true;
                                mev.sound_name = "mounted_minigun";
                                out_audio.push_back(std::move(mev));
                            } else {
                                out_audio.push_back({ SoundEventType::StealthHeliCannon,
                                                      muzzle, 0.88f, 0.94f + pv_next_f01(rng) * 0.10f, true });
                            }
                        }

                        // RMB / Thumb Btn 2: Attack Choppers ONLY -> Launch Live Wire-Guided TV-Missile (finite 8 per loadout!)
                        // (Transport UH-60 Black Hawk door gunners do NOT carry TV-missiles!)
                        if (!is_transport_heli && input.alt_fire && v.secondary_cd <= 0.0f && v.alt_ammo > 0) {
                            --v.alt_ammo;
                            consume_mounted_missile_pylons(v, true);
                            const Vec3 pylon = turret_pos + gunner_dir * 2.5f + Vec3{ 0.0f, -0.35f, 0.0f };
                            player.tv_active = true;
                            player.tv_pos = pylon;
                            player.tv_launch_origin = pylon;
                            player.tv_yaw = player.gunner_yaw;
                            player.tv_pitch = player.gunner_pitch;
                            player.tv_vel = gunner_dir * 110.0f;
                            player.tv_max_fuel = 6.5f;
                            player.tv_fuel = player.tv_max_fuel;
                            v.secondary_cd = 1.25f;
                            v.ffb_recoil_kick = 0.85f;
                            out_audio.push_back({ SoundEventType::RocketLaunch, pylon, 1.0f, 0.85f, true, "sam_launch" });
                            push_killfeed(player, "TV-MISSILE LAUNCHED // WIRE-GUIDED");
                        }
                    }
                } else if (is_heli) {
                    // ================================================================
                    // Sprint 36: Authentic TC2 / AIX2 NOTAR Little Bird (c_ETHelicopter)
                    // Flight Dynamics (`aix_notar_littlebird.tweak`):
                    //   - Zero uncommanded forward thrust when raising throttle level
                    //   - Rotor-mast horizontal propulsion (`horizontalSpeedMagnifier=2.6`)
                    //   - Crisp `dampHorizontalVel=5` + counter-flare braking
                    //   - `regulateVerticalPos -0.5/2` + `decreaseAngleToZeroVerticalVel=0.5`
                    //   - Nimble `AutomaticReset=1` cyclic + `TailEngine` / `Rudder`
                    //   - On-demand StealthHeli Mach Turbo (`Shift` / SideWinder Btn 3 ONLY)
                    // ================================================================
                    const bool is_stealth_heli = (v.kind == VehicleKind::StealthHeli);
                    const bool want_turbo = (input.turbo_shift || input.sprint) && v.turbo_energy > 0.05f;
                    v.turbo_active = is_stealth_heli && want_turbo;
                    if (is_stealth_heli && want_turbo) {
                        v.turbo_energy = std::max(0.0f, v.turbo_energy - 0.28f * dt);
                    } else {
                        v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.18f * dt);
                    }

                    const Vec3 prev_vel = v.vel;
                    const float heli_sup_pre = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
                    const float heli_ref_y = terrain.valid() ? std::max(heli_sup_pre, terrain.water_height) : heli_sup_pre;
                    const float agl = std::max(0.0f, v.pos.y - heli_ref_y);

                    const float max_climb_mps = is_stealth_heli ? 12.0f : 11.2f;
                    const float max_sink_mps  = 10.0f;
                    const float ceiling_start_agl = 75.0f;
                    const float ceiling_max_agl   = is_stealth_heli ? 145.0f : 120.0f;
                    const float horizontal_speed_magnifier = is_stealth_heli ? 2.6f : 2.15f;

                    float coll = input.collective;
                    float thr  = 0.50f;
                    float cyclic_load_mag = 0.0f;

                    if (input.joy_active) {
                        // ============================================================
                        // Sprint 39: TRUE NEWTONIAN 6-DOF 3D ROTORCRAFT + GROUND EFFECT
                        // (SideWinder FF2 Flight-Stick Mode — ZERO forced auto-recenter,
                        //  full 360 deg roll/pitch incl. 90 deg knife-edge & 180 deg inverted!)
                        // ============================================================
                        if (!v.use_basis) {
                            // Negate Euler v.roll when entering 6-DOF basis (Mat4::rotation_z is CCW while init_basis roll is CW!)
                            v.init_basis_from_yaw_pitch(v.yaw, v.pitch, -v.roll);
                        }

                        const float j_pitch = clamp_val(input.joy_pitch, -1.0f, 1.0f); // -1 nose down, +1 nose up
                        const float j_roll  = clamp_val(input.joy_roll,  -1.0f, 1.0f); // -1 bank left, +1 bank right
                        const float j_yaw   = clamp_val(input.joy_yaw,   -1.0f, 1.0f); // -1 twist left, +1 twist right

                        if (input.joy_throttle_valid) {
                            thr = clamp_val(input.joy_throttle, 0.0f, 1.0f);
                        } else if (std::abs(coll) > 0.01f) {
                            thr = clamp_val(0.50f + coll * 0.50f, 0.0f, 1.0f);
                        }
                        if (input.jump) thr = 1.0f;
                        if (input.crouch) thr = 0.0f;
                        v.throttle = thr;
                        coll = (thr - 0.50f) * 2.0f;

                        // Pure Manual 3D Intrinsic Rates (NO auto-recenter, NO artificial +/-55 deg wall!)
                        const float roll_rate  = (std::abs(j_roll)  >= 0.02f) ? (j_roll  * (is_stealth_heli ? 2.10f : 1.65f)) : 0.0f;
                        const float pitch_rate = (std::abs(j_pitch) >= 0.02f) ? (j_pitch * (is_stealth_heli ? 1.70f : 1.35f)) : 0.0f;
                        const float hspd_cur   = std::sqrt(v.vel.x * v.vel.x + v.vel.z * v.vel.z);
                        const float spd_frac   = clamp_val(hspd_cur / (is_stealth_heli ? 65.0f : 52.0f), 0.0f, 1.0f);
                        const float upright_w  = clamp_val(v.basis_up.y, 0.0f, 1.0f);
                        const float bank_yaw   = -v.basis_right.y * (2.05f * spd_frac * upright_w);
                        const float yaw_rate   = (std::abs(j_yaw) >= 0.02f) ? (j_yaw * (is_stealth_heli ? 2.25f : 1.85f)) : 0.0f;

                        if (std::abs(roll_rate) > 1e-5f) {
                            const float dR = roll_rate * dt;
                            const float cr = std::cos(dR), sr = std::sin(dR);
                            const Vec3 nr = v.basis_right * cr - v.basis_up * sr;
                            const Vec3 nu = v.basis_up * cr + v.basis_right * sr;
                            v.basis_right = nr;
                            v.basis_up = nu;
                        }
                        if (std::abs(pitch_rate) > 1e-5f) {
                            const float dP = pitch_rate * dt;
                            const float cp = std::cos(dP), sp = std::sin(dP);
                            const Vec3 nf = v.basis_fwd * cp + v.basis_up * sp;
                            const Vec3 nu = v.basis_up * cp - v.basis_fwd * sp;
                            v.basis_fwd = nf;
                            v.basis_up = nu;
                        }
                        if (std::abs(yaw_rate) > 1e-5f) {
                            const float dY = yaw_rate * dt;
                            const float cy = std::cos(dY), sy = std::sin(dY);
                            const Vec3 nf = v.basis_fwd * cy + v.basis_right * sy;
                            const Vec3 nr = v.basis_right * cy - v.basis_fwd * sy;
                            v.basis_fwd = nf;
                            v.basis_right = nr;
                        }
                        // Coordinated banked-turn tail-fin carving around World Y (preserves exact bank & pitch!)
                        if (std::abs(bank_yaw) > 1e-5f) {
                            const float dW = bank_yaw * dt;
                            const float cw = std::cos(dW), sw = std::sin(dW);
                            auto rot_world_y = [&](Vec3& vec) {
                                const float nx = vec.x * cw + vec.z * sw;
                                const float nz = -vec.x * sw + vec.z * cw;
                                vec.x = nx;
                                vec.z = nz;
                            };
                            rot_world_y(v.basis_fwd);
                            rot_world_y(v.basis_right);
                            rot_world_y(v.basis_up);
                        }
                        // Only gently settle skids flat when resting grounded on terrain/deck with stick centered
                        if (v.grounded && std::abs(j_roll) < 0.02f && std::abs(j_pitch) < 0.02f) {
                            v.basis_up = normalize(lerp(v.basis_up, Vec3{ 0.0f, 1.0f, 0.0f }, saturate(dt * 6.0f)), { 0.0f, 1.0f, 0.0f });
                        }
                        orthonormalize_basis(v.basis_right, v.basis_up, v.basis_fwd);
                        sync_euler_from_basis(v);
                        player.yaw = v.yaw;
                        player.pitch = v.pitch;
                        cyclic_load_mag = clamp_val(std::abs(j_pitch) * 0.40f + std::abs(j_roll) * 0.40f + (1.0f - upright_w) * 0.45f, 0.0f, 1.0f);

                        // True Newtonian 3D Rotor Thrust + In-Ground-Effect (IGE) Air Cushion + Real Gravity (-9.81 m/s^2)!
                        //   - At 50% mid-throttle level: base_t_oge=8.95 m/s^2 + IGE (+32% near ground) balances 9.81 m/s^2
                        //     at ~19m above whatever ground/hill/mountain is below; flying over a cliff loses IGE and sinks!
                        //   - Tilting forward WITHOUT adding throttle drops basis_up.y = cos(tilt) -> sinks forward until you add throttle!
                        //   - 90 deg knife-edge (basis_up.y = 0) -> pure -9.81 m/s^2 freefall!
                        //   - 180 deg inverted (basis_up.y = -1) -> rotor thrust adds DOWNWARD on top of gravity (-T - 9.81)!
                        const float sub_frac_pre = terrain.valid()
                            ? ((terrain.water_height - (v.pos.y - v.ground_offset_y)) / 3.6f)
                            : 0.0f;
                        const float water_lift_mult = (sub_frac_pre > 0.02f)
                            ? clamp_val(1.0f - ((sub_frac_pre - 0.02f) / 0.35f) * 0.88f, 0.10f, 1.0f)
                            : 1.0f;
                        const float density_mult = clamp_val(1.0f - std::max(0.0f, agl - 85.0f) / 115.0f, 0.36f, 1.0f);
                        const float ige_factor = (sub_frac_pre > 0.02f)
                            ? 0.0f
                            : (std::exp(-agl / 16.0f) * clamp_val((v.basis_up.y - 0.25f) / 0.75f, 0.0f, 1.0f));
                        const float ige_boost  = 1.0f + 0.32f * ige_factor;
                        // Subtle Effective Translational Lift (ETL) only above 15 m/s so tilting forward from hover
                        // always loses altitude cleanly until you add collective!
                        const float etl_boost  = 1.0f + 0.06f * clamp_val((hspd_cur - 15.0f) / 22.0f, 0.0f, 1.0f) * upright_w;
                        const float max_t_oge  = is_stealth_heli ? 22.8f : 22.2f;
                        const float base_t_oge = (thr <= 0.50f)
                            ? lerp(2.20f, 8.95f, thr * 2.0f)
                            : lerp(8.95f, max_t_oge, (thr - 0.50f) * 2.0f);
                        const float rotor_thrust = base_t_oge * density_mult * ige_boost * etl_boost * water_lift_mult;
                        const float h_mag_stick = is_stealth_heli ? 4.4f : 3.4f;

                        Vec3 acc{
                            v.basis_up.x * rotor_thrust * h_mag_stick,
                            v.basis_up.y * rotor_thrust - 9.81f,
                            v.basis_up.z * rotor_thrust * h_mag_stick
                        };

                        // StealthHeli On-Demand Mach Turbo Thruster (`Shift` / Base Btn 7 ONLY): pure fuselage-forward jet push!
                        if (is_stealth_heli && want_turbo) {
                            acc += v.basis_fwd * 58.0f;
                        }

                        // Subtle realistic aerodynamic air drag on vertical axis (smooths IGE hover, allows violent inverted plummet!)
                        acc.y -= (0.38f * v.vel.y + 0.0045f * v.vel.y * std::abs(v.vel.y));
                        v.vel += acc * dt;
                        v.vel.y = clamp_val(v.vel.y, -68.0f, 22.0f);

                        // Crisp TC2 Little Bird Horizontal Damping + Counter-Flare Rotor Braking
                        const Vec3 fwd_h = forward_xz(v.yaw);
                        const float base_h_damp = is_stealth_heli ? 1.55f : 1.35f;
                        const float pre_damp_hspd = std::sqrt(v.vel.x * v.vel.x + v.vel.z * v.vel.z);
                        const float tilt_mag = std::sqrt(v.basis_up.x * v.basis_up.x + v.basis_up.z * v.basis_up.z);
                        float h_drag_rate = base_h_damp;
                        if (is_stealth_heli && want_turbo) {
                            h_drag_rate = 0.42f;
                        } else if (pre_damp_hspd > 0.25f && tilt_mag > 0.02f) {
                            const float align_dot = (v.vel.x * v.basis_up.x + v.vel.z * v.basis_up.z) / (pre_damp_hspd * tilt_mag);
                            const float tilt_01 = clamp_val(tilt_mag / 0.25f, 0.0f, 1.0f);
                            if (align_dot > 0.0f) {
                                const float fwd_dot = clamp_val((v.vel.x * fwd_h.x + v.vel.z * fwd_h.z) / pre_damp_hspd, 0.0f, 1.0f);
                                const float cruise_damp  = is_stealth_heli ? 0.65f : 0.78f;
                                const float lateral_damp = is_stealth_heli ? 1.25f : 1.15f;
                                h_drag_rate = lerp(base_h_damp, lerp(lateral_damp, cruise_damp, fwd_dot), tilt_01 * align_dot);
                            } else {
                                h_drag_rate = base_h_damp + (-align_dot) * tilt_01 * (is_stealth_heli ? 1.15f : 0.85f);
                            }
                        }
                        const float h_damp = std::exp(-h_drag_rate * dt);
                        v.vel.x *= h_damp;
                        v.vel.z *= h_damp;
                    } else {
                        // Auto-Stable Keyboard+Mouse Helicopter Mode (comfortable hover & auto-leveling!)
                        const float max_pitch_kb = is_stealth_heli ? 0.62f : 0.54f;
                        const float max_bank_kb  = is_stealth_heli ? 0.72f : 0.60f;
                        if (v.use_basis) {
                            // Seamless attitude handoff Stick -> Mouse/KB: convert CW basis roll to CCW Euler roll!
                            sync_euler_from_basis(v);
                            v.pitch = clamp_val(v.pitch, -max_pitch_kb, max_pitch_kb);
                            v.roll  = clamp_val(-v.roll, -max_bank_kb,  max_bank_kb);
                            v.use_basis = false;
                        }
                        const float mouse_yaw = input.mouse_dx * 0.0020f;
                        const float key_yaw = input.move_right * (is_stealth_heli ? 2.15f : 1.80f) * dt;
                        v.yaw = wrap_angle(v.yaw + mouse_yaw + key_yaw);
                        player.yaw = v.yaw;
                        player.pitch = clamp_val(player.pitch - input.mouse_dy * 0.0018f, -0.75f, 0.55f);

                        // Collective climb/descend (Space / Ctrl)
                        if (input.jump) coll = 1.0f;
                        if (input.crouch) coll = -1.0f;
                        thr = clamp_val(0.50f + coll * 0.45f, 0.0f, 1.0f);
                        v.throttle = thr;

                        // Cyclic attitude from W/S & A/D (`AutomaticReset = 1` returns cleanly to 0,0 when released)
                        const bool fwd_cmd_active  = (std::abs(input.move_forward) >= 0.02f);
                        const bool bank_cmd_active = (std::abs(input.move_right) >= 0.02f) || (std::abs(mouse_yaw) >= 0.002f);
                        const float target_pitch = fwd_cmd_active
                            ? clamp_val(-input.move_forward * (is_stealth_heli ? 0.56f : 0.48f), -max_pitch_kb, max_pitch_kb)
                            : 0.0f;
                        const float target_roll = bank_cmd_active
                            ? clamp_val(-input.move_right * 0.52f - mouse_yaw * 4.0f, -max_bank_kb, max_bank_kb)
                            : 0.0f;
                        const float p_alpha = 1.0f - std::exp(-(fwd_cmd_active  ? (is_stealth_heli ? 7.2f : 5.2f) : (is_stealth_heli ? 4.4f : 3.4f)) * dt);
                        const float r_alpha = 1.0f - std::exp(-(bank_cmd_active ? (is_stealth_heli ? 7.2f : 5.4f) : (is_stealth_heli ? 4.6f : 3.6f)) * dt);
                        v.pitch = clamp_val(lerp(v.pitch, target_pitch, p_alpha), -max_pitch_kb, max_pitch_kb);
                        v.roll  = clamp_val(lerp(v.roll,  target_roll,  r_alpha), -max_bank_kb,  max_bank_kb);
                        cyclic_load_mag = std::abs(input.move_forward) * 0.35f + std::abs(v.roll) * 0.25f;

                        const Mat4 heli_rot_3d = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
                        const Vec3 heli_up_3d  = normalize(heli_rot_3d.up_axis(), { 0.0f, 1.0f, 0.0f });
                        const Vec3 fwd_h       = forward_xz(v.yaw);

                        const float rotor_lift_mag = (is_stealth_heli ? 22.0f : 19.0f) * (0.82f + 0.36f * clamp_val(thr, 0.0f, 1.0f));
                        Vec3 thrust_acc{
                            heli_up_3d.x * rotor_lift_mag * horizontal_speed_magnifier,
                            0.0f,
                            heli_up_3d.z * rotor_lift_mag * horizontal_speed_magnifier
                        };
                        if (is_stealth_heli && want_turbo) {
                            thrust_acc.x += fwd_h.x * 68.0f;
                            thrust_acc.z += fwd_h.z * 68.0f;
                        }
                        v.vel.x += thrust_acc.x * dt;
                        v.vel.z += thrust_acc.z * dt;

                        float target_vy = 0.0f;
                        if (coll > 0.0f) {
                            const float density_taper = clamp_val(
                                1.0f - (agl - ceiling_start_agl) / std::max(1.0f, ceiling_max_agl - ceiling_start_agl),
                                0.0f, 1.0f);
                            target_vy = coll * max_climb_mps * density_taper;
                        } else if (coll < 0.0f) {
                            const float ground_cushion = (agl < 8.0f)
                                ? lerp(0.32f, 1.0f, clamp_val(agl / 8.0f, 0.0f, 1.0f))
                                : 1.0f;
                            target_vy = coll * max_sink_mps * ground_cushion;
                        }
                        if (agl > ceiling_max_agl) {
                            target_vy = std::min(target_vy, -(agl - ceiling_max_agl) * 0.45f);
                        }
                        if (terrain.valid()) {
                            const float sub_kb = (terrain.water_height - (v.pos.y - v.ground_offset_y)) / 3.6f;
                            if (sub_kb > 0.18f) {
                                // Drowned rotors sink down toward the underwater seabed!
                                target_vy = std::min(target_vy, -3.5f * clamp_val(sub_kb, 0.0f, 1.0f));
                            }
                        }
                        v.vel.y = lerp(v.vel.y, target_vy, saturate(dt * 4.2f));

                        const float base_h_damp = is_stealth_heli ? 1.75f : 1.45f;
                        const float pre_damp_hspd = std::sqrt(v.vel.x * v.vel.x + v.vel.z * v.vel.z);
                        const float tilt_mag = std::sqrt(heli_up_3d.x * heli_up_3d.x + heli_up_3d.z * heli_up_3d.z);
                        float h_drag_rate = base_h_damp;
                        if (is_stealth_heli && want_turbo) {
                            h_drag_rate = 0.42f;
                        } else if (pre_damp_hspd > 0.25f && tilt_mag > 0.02f) {
                            const float align_dot = (v.vel.x * heli_up_3d.x + v.vel.z * heli_up_3d.z) / (pre_damp_hspd * tilt_mag);
                            const float tilt_01 = clamp_val(tilt_mag / 0.25f, 0.0f, 1.0f);
                            if (align_dot > 0.0f) {
                                const float fwd_dot = clamp_val((v.vel.x * fwd_h.x + v.vel.z * fwd_h.z) / pre_damp_hspd, 0.0f, 1.0f);
                                h_drag_rate = lerp(base_h_damp, lerp(is_stealth_heli ? 1.35f : 1.20f, is_stealth_heli ? 0.68f : 0.82f, fwd_dot), tilt_01 * align_dot);
                            } else {
                                h_drag_rate = base_h_damp + (-align_dot) * tilt_01 * (is_stealth_heli ? 1.15f : 0.85f);
                            }
                        }
                        const float h_damp = std::exp(-h_drag_rate * dt);
                        v.vel.x *= h_damp;
                        v.vel.z *= h_damp;
                    }

                    const float max_hspeed = is_stealth_heli
                        ? (want_turbo ? 138.0f : 72.0f)
                        : 56.0f;
                    const float hspd = std::sqrt(v.vel.x * v.vel.x + v.vel.z * v.vel.z);
                    if (hspd > max_hspeed) {
                        const float sc = max_hspeed / hspd;
                        v.vel.x *= sc;
                        v.vel.z *= sc;
                    }

                    const float raw_load = clamp_val(std::abs(coll) * 0.65f + cyclic_load_mag, 0.0f, 1.0f);
                    v.collective_load = lerp(v.collective_load, raw_load, saturate(dt * 6.0f));

                    const Vec3 fwd = forward_xz(v.yaw);
                    const Vec3 rgt = right_xz(v.yaw);

                    v.pos += v.vel * dt;
                    if (collider && collider->ResolveCircleXZ(v.pos, v.collision_radius, 3.4f)) {
                        v.vel.x *= 0.45f;
                        v.vel.z *= 0.45f;
                    }
                    v.pos.x = clamp_val(v.pos.x, -half_x, half_x);
                    v.pos.z = clamp_val(v.pos.z, -half_z, half_z);

                    // Sprint 43: Progressive chopper water submersion (>2% in water -> escalating damage & seabed sinking!)
                    const bool heli_in_water = apply_aircraft_water_submersion(v, terrain, dt, rng, out_part);

                    const float heli_p_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
                    const float ground_y = heli_p_sup + v.ground_offset_y + 0.02f;
                    if (v.pos.y < ground_y) {
                        const float impact_sink = -v.vel.y;
                        const bool inverted_crash = v.use_basis && (v.basis_up.y < 0.25f);
                        if (!heli_in_water && (impact_sink > 4.0f || inverted_crash)) {
                            v.ffb_jolt_x = pv_rand_signed(rng) * 0.35f;
                            v.ffb_jolt_y = -clamp_val(std::max(impact_sink / 14.0f, inverted_crash ? 0.85f : 0.0f), 0.30f, 1.0f);
                            v.ffb_jolt_timer = 0.18f;
                            if (impact_sink > 15.0f || inverted_crash) {
                                const float crash_dmg = (inverted_crash ? 140.0f : 0.0f) + std::max(0.0f, impact_sink - 12.0f) * 14.0f;
                                v.hp = std::max(0.0f, v.hp - crash_dmg);
                                v.last_hit = 1.0f;
                            }
                        }
                        v.pos.y = ground_y;
                        if (v.vel.y < 0.0f) v.vel.y = 0.0f;
                        if (v.use_basis && v.basis_up.y < 0.35f) {
                            v.init_basis_from_yaw_pitch(v.yaw, 0.0f, 0.0f);
                            sync_euler_from_basis(v);
                        }
                        v.grounded = true;
                    } else {
                        v.grounded = false;
                    }
                    v.pos.y = std::min(v.pos.y, terrain.water_height + 320.0f);

                    v.airspeed = length(v.vel);
                    const float heli_g = clamp_val(1.0f + ((v.vel.y - prev_vel.y) / std::max(dt, 1e-4f)) / 9.81f, -2.5f, 4.5f);
                    v.g_load = lerp(v.g_load, heli_g, saturate(dt * 6.0f));
                    v.stall_warning = false;
                    v.rotor_rpm = v.turbo_active ? 42.0f : (28.0f + v.collective_load * 6.0f);

                    // Sprint 8+39: Full 3D Orthonormal Chase Camera & Aim Basis for 6-DOF Flight-Stick Choppers!
                    Vec3 heli_rgt = rgt;
                    Vec3 heli_up{ 0.0f, 1.0f, 0.0f };
                    Vec3 heli_fwd = fwd;
                    if (v.use_basis) {
                        heli_rgt = normalize(v.basis_right, rgt);
                        heli_up  = normalize(v.basis_up, { 0.0f, 1.0f, 0.0f });
                        heli_fwd = normalize(v.basis_fwd, fwd);
                    } else {
                        const Mat4 heli_rot = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
                        heli_rgt = normalize(heli_rot.right_axis(), rgt);
                        heli_up  = normalize(heli_rot.up_axis(), { 0.0f, 1.0f, 0.0f });
                        heli_fwd = normalize(heli_rot.forward_axis(), fwd);
                    }
                    if (!v.chase_cam_init) {
                        v.chase_cam_fwd = input.joy_active
                            ? heli_fwd
                            : normalize(forward_from_yaw_pitch(v.yaw, player.pitch * 0.65f), fwd);
                        v.chase_cam_up = input.joy_active ? heli_up : Vec3{ 0.0f, 1.0f, 0.0f };
                        v.chase_cam_init = true;
                    } else if (input.joy_active) {
                        v.chase_cam_fwd = normalize(lerp(v.chase_cam_fwd, heli_fwd, saturate(dt * 4.8f)), heli_fwd);
                        v.chase_cam_up = normalize(lerp(v.chase_cam_up, heli_up, saturate(dt * 4.2f)), heli_up);
                    } else {
                        v.chase_cam_fwd = normalize(forward_from_yaw_pitch(v.yaw, player.pitch * 0.65f), fwd);
                        v.chase_cam_up = { 0.0f, 1.0f, 0.0f };
                    }

                    // Target Lock-On & Countermeasure Flares (`X` / Joy Btn 8)
                    // Sprint 41: Transport UH-60 Black Hawk pilots are UNARMED (no weapon lock/cannons/missiles — only flares;
                    // bot door-gunners man the Left & Right M134 miniguns, or press [F2] to hop on a door minigun!)
                    const Vec3 heli_aim_dir = input.joy_active
                        ? heli_fwd
                        : normalize(forward_from_yaw_pitch(v.yaw, player.pitch - 0.05f));
                    if (!is_transport_heli) {
                        acquire_air_target_lock(v, heli_aim_dir, vehicles);
                    } else {
                        v.lock_target_veh_id = -1;
                        v.lock_target_name.clear();
                    }
                    if (input.deploy_flares_x && v.flares_cd <= 0.0f) {
                        deploy_countermeasure_flares(
                            v,
                            input.joy_active ? heli_fwd : fwd,
                            input.joy_active ? heli_rgt : rgt,
                            input.joy_active ? heli_up : Vec3{ 0.0f, 1.0f, 0.0f },
                            rng, out_part, out_audio, out_flares);
                    }

                    if (v.turbo_active) {
                        for (int side = -1; side <= 1; side += 2) {
                            ParticleSpawnReq p;
                            p.pos = v.pos - fwd * 4.2f + rgt * (static_cast<float>(side) * 0.9f) + Vec3{ 0.0f, 0.3f, 0.0f };
                            p.vel = v.vel * 0.25f - fwd * 26.0f + Vec3{ pv_rand_signed(rng), pv_rand_signed(rng), pv_rand_signed(rng) } * 2.0f;
                            p.color = { 0.45f, 0.78f, 1.0f, 0.95f };
                            p.size = 1.1f;
                            p.growth = 2.0f;
                            p.life = 0.22f;
                            p.type = ParticleType::ExplosionFire;
                            p.emissive = 4.0f;
                            p.drag = 3.0f;
                            out_part.push_back(p);
                        }
                        if (pv_next_f01(rng) < 0.2f) {
                            out_audio.push_back({ SoundEventType::InterceptorTurbo, v.pos, 0.45f, 1.15f, true });
                        }
                    }

                    // Attack Chopper LMB / Trigger: Kinetic .50-cal / 20mm Heavy Guns (NO missile explosions! Finite ammo!)
                    if (!is_transport_heli && input.fire && v.primary_cd <= 0.0f && v.primary_ammo > 0) {
                        const auto& hspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::HeliAutocannon);
                        --v.primary_ammo;
                        v.primary_cd = std::max(0.055f, 60.0f / std::max(1.0f, hspec.rate_of_fire_rpm));
                        const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, hspec.disp_min_deg, hspec.disp_max_deg);
                        const float disp_rad = deg_to_rad(cur_bloom);
                        v.veh_gun_bloom_deg = std::min(hspec.disp_max_deg, cur_bloom + hspec.disp_inc_deg);
                        v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                        const float side = (v.barrel_toggle++ & 1u) ? 1.55f : -1.55f;
                        const Vec3 muzzle = input.joy_active
                            ? (v.pos + heli_fwd * 3.8f + heli_rgt * side - heli_up * 0.35f)
                            : (v.pos + fwd * 3.8f + rgt * side - Vec3{ 0.0f, 0.35f, 0.0f });
                        const Vec3 aim_rgt_h = normalize(cross({ 0.0f, 1.0f, 0.0f }, heli_aim_dir), { 1.0f, 0.0f, 0.0f });
                        const Vec3 aim_up_h = normalize(cross(heli_aim_dir, aim_rgt_h), { 0.0f, 1.0f, 0.0f });
                        const Vec3 shot_d = normalize(
                            heli_aim_dir + (aim_rgt_h * pv_rand_signed(rng) + aim_up_h * pv_rand_signed(rng)) * disp_rad,
                            heli_aim_dir);

                        ProjectileSpawnReq pr;
                        pr.origin = muzzle;
                        pr.vel = shot_d * hspec.muzzle_speed_mps + v.vel * 0.4f;
                        pr.color = is_stealth_heli ? Vec4{ 0.96f, 0.90f, 0.56f, 0.94f } : Vec4{ 1.0f, 0.86f, 0.44f, 0.92f };
                        pr.damage = std::max(38.0f, hspec.start_damage);
                        pr.start_damage = std::max(38.0f, hspec.start_damage);
                        pr.end_damage = std::max(25.0f, hspec.end_damage);
                        pr.falloff_start_m = hspec.falloff_start_m;
                        pr.falloff_end_m = hspec.falloff_end_m;
                        pr.drag_coeff = hspec.drag_coeff;
                        pr.splash_radius = 0.0f;   // Sprint 41: Pure kinetic lead rounds (dust puffs & sparks, NO explosions!)
                        pr.splash_impulse = 0.0f;
                        pr.thickness = 0.052f;     // Crisp thin tracer
                        pr.intensity = 3.0f;
                        pr.gravity = hspec.gravity_mps2;
                        pr.max_life = 2.4f;
                        pr.team = static_cast<uint8_t>(player.team);
                        pr.weapon_type = 4u;       // Anti-personnel & light armor (glances off MBT tanks!)
                        pr.owner_is_player = true;
                        out_proj.push_back(pr);

                        ParticleSpawnReq mf;
                        mf.pos = muzzle;
                        mf.vel = v.vel;
                        mf.color = { 1.0f, 0.88f, 0.48f, 0.95f };
                        mf.size = 0.88f;
                        mf.life = 0.06f;
                        mf.type = ParticleType::MuzzleFlash;
                        mf.emissive = 4.2f;
                        out_part.push_back(mf);

                        v.ffb_recoil_kick = std::min(1.0f, v.ffb_recoil_kick + 0.42f);
                        apply_vehicle_recoil(v, hspec, rng);
                        out_audio.push_back({ SoundEventType::StealthHeliCannon, muzzle, 0.85f, 0.95f + pv_next_f01(rng) * 0.12f, true });
                    }

                    // Attack Chopper RMB / Thumb: Finite TC2 Ordnance — Mode 0 = Hydra-70 Rockets (16), Mode 1 = AGM-114 Hellfire (8)!
                    if (!is_transport_heli && input.alt_fire && v.secondary_cd <= 0.0f) {
                        const Vec3 aim_dir = input.joy_active
                            ? heli_fwd
                            : normalize(forward_from_yaw_pitch(v.yaw, player.pitch - 0.06f));
                        if (player.aircraft_ordnance_mode == 1u) {
                            if (v.alt_ammo > 0) {
                                // Sprint 10+48: AGM-114 Hellfire Anti-Armor Homing Missile (finite 8!)
                                --v.alt_ammo;
                                consume_mounted_missile_pylons(v, true);
                                v.secondary_cd = 1.05f;
                                const float rail_side = (v.barrel_toggle++ & 1u) ? 2.4f : -2.4f;
                                const Vec3 rail = input.joy_active
                                    ? (v.pos + heli_fwd * 2.6f + heli_rgt * rail_side - heli_up * 0.55f)
                                    : (v.pos + fwd * 2.6f + rgt * rail_side - Vec3{ 0.0f, 0.55f, 0.0f });
                                ProjectileSpawnReq pr;
                                pr.origin = rail;
                                pr.vel = aim_dir * 210.0f + v.vel * 0.35f;
                                pr.color = { 1.0f, 0.84f, 0.30f, 1.0f };
                                pr.damage = 340.0f;
                                pr.splash_radius = 9.0f;
                                pr.splash_impulse = 20.0f;
                                pr.thickness = 0.32f;
                                pr.intensity = 10.5f;
                                pr.gravity = 0.6f;
                                pr.max_life = 4.6f;
                                pr.team = static_cast<uint8_t>(player.team);
                                pr.weapon_type = 2u;
                                pr.owner_is_player = true;
                                pr.homing_target_veh_id = v.lock_target_veh_id;
                                out_proj.push_back(pr);

                                v.ffb_recoil_kick = 0.95f;
                                out_audio.push_back({ SoundEventType::RocketLaunch, rail, 1.0f, 0.88f, true, "sam_launch" });
                            }
                        } else if (v.secondary_ammo > 0) {
                            v.secondary_cd = 0.32f;
                            const int salvo_n = std::min<int>(2, v.secondary_ammo);
                            v.secondary_ammo -= salvo_n;
                            consume_mounted_missile_pylons(v, false, static_cast<uint32_t>(salvo_n));
                            for (int k = 0; k < salvo_n; ++k) {
                                const int side = (k == 0) ? -1 : 1;
                                const Vec3 pod = input.joy_active
                                    ? (v.pos + heli_fwd * 2.5f + heli_rgt * (static_cast<float>(side) * 2.2f) - heli_up * 0.45f)
                                    : (v.pos + fwd * 2.5f + rgt * (static_cast<float>(side) * 2.2f) - Vec3{ 0.0f, 0.45f, 0.0f });
                                ProjectileSpawnReq pr;
                                pr.origin = pod;
                                pr.vel = aim_dir * 195.0f + v.vel * 0.5f + Vec3{ pv_rand_signed(rng), pv_rand_signed(rng), pv_rand_signed(rng) } * 2.5f;
                                pr.color = { 1.0f, 0.60f, 0.12f, 1.0f };
                                pr.damage = 240.0f;
                                pr.splash_radius = 15.0f;
                                pr.splash_impulse = 22.0f;
                                pr.thickness = 0.28f;
                                pr.intensity = 9.0f;
                                pr.gravity = 4.5f;
                                pr.max_life = 4.5f;
                                pr.team = static_cast<uint8_t>(player.team);
                                pr.weapon_type = 2u;
                                pr.owner_is_player = true;
                                pr.homing_target_veh_id = -1;
                                out_proj.push_back(pr);
                            }
                            v.ffb_recoil_kick = 0.85f;
                            {
                                AudioEvent rev;
                                rev.type = SoundEventType::CustomSound;
                                rev.pos = v.pos;
                                rev.volume = 0.96f;
                                rev.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                                rev.is_player = true;
                                rev.sound_name = "heli_rocket";
                                out_audio.push_back(std::move(rev));
                            }
                        }
                    }
                } else if (v.kind == VehicleKind::Boat) {
                    // ================================================================
                    // Sprint 17: Drivable Naval Patrol Boat Water Physics & Weapons
                    // ================================================================
                    const bool in_1p_cockpit = (v.cockpit_mesh_id >= 0 && !player.vehicle_third_person &&
                                                player.vehicle_cam_mode == 0u && player.vehicle_seat == 0u);
                    if (in_1p_cockpit) {
                        const float rel_yaw = wrap_angle(player.yaw - v.yaw) + input.mouse_dx * base_mouse_sens;
                        player.yaw = wrap_angle(v.yaw + clamp_val(rel_yaw, -2.25f, 2.25f));
                    } else {
                        player.yaw = wrap_angle(player.yaw + input.mouse_dx * base_mouse_sens);
                    }
                    player.pitch = clamp_val(player.pitch - input.mouse_dy * base_mouse_sens, -0.45f, 0.65f);

                    const bool want_turbo = (input.turbo_shift || input.sprint) && v.turbo_energy > 0.04f;
                    v.turbo_active = want_turbo;
                    if (v.turbo_active) {
                        v.turbo_energy = std::max(0.0f, v.turbo_energy - 0.28f * dt);
                    } else {
                        v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.22f * dt);
                    }

                    const Vec3 fwd = forward_xz(v.yaw);
                    float fwd_speed = v.vel.x * fwd.x + v.vel.z * fwd.z;

                    constexpr float kBoatBaseMax = 18.5f;
                    constexpr float kBoatTurboMax = 26.5f;
                    const float max_spd = want_turbo ? kBoatTurboMax : kBoatBaseMax;
                    const float accel = 18.0f * (want_turbo ? 1.65f : 1.0f);

                    if (std::abs(input.move_forward) > 0.01f) {
                        fwd_speed += input.move_forward * accel * dt;
                    } else if (want_turbo) {
                        fwd_speed += accel * 0.70f * dt;
                    } else {
                        fwd_speed *= std::exp(-1.9f * dt);
                    }
                    fwd_speed = clamp_val(fwd_speed, -kBoatBaseMax * 0.42f, max_spd);

                    const float steer_dir = (fwd_speed >= -0.5f) ? 1.0f : -1.0f;
                    const float steer_rate = 2.15f * clamp_val(std::abs(fwd_speed) / 8.0f + 0.35f, 0.35f, 1.0f);
                    v.yaw = wrap_angle(v.yaw + input.move_right * steer_dir * steer_rate * dt);
                    if (in_1p_cockpit) {
                        player.yaw = wrap_angle(v.yaw + clamp_val(wrap_angle(player.yaw - v.yaw), -2.25f, 2.25f));
                    }

                    const Vec3 new_fwd = forward_xz(v.yaw);
                    const Vec3 new_rgt = right_xz(v.yaw);
                    v.vel.x = new_fwd.x * fwd_speed;
                    v.vel.z = new_fwd.z * fwd_speed;
                    v.vel.y = 0.0f;

                    Vec3 next_pos = v.pos + Vec3{ v.vel.x * dt, 0.0f, v.vel.z * dt };
                    next_pos.x = clamp_val(next_pos.x, -half_x, half_x);
                    next_pos.z = clamp_val(next_pos.z, -half_z, half_z);

                    // Gently beach-clamp if steering onto high dry land
                    const float next_th = terrain.valid() ? sample_terrain_exact(terrain, next_pos.x, next_pos.z) : (terrain.water_height - 2.0f);
                    if (terrain.valid() && next_th > terrain.water_height + 0.35f) {
                        fwd_speed *= 0.25f;
                        v.vel.x = new_fwd.x * fwd_speed;
                        v.vel.z = new_fwd.z * fwd_speed;
                    } else {
                        v.pos.x = next_pos.x;
                        v.pos.z = next_pos.z;
                    }

                    if (collider && collider->ResolveCircleXZ(v.pos, v.collision_radius, 2.6f)) {
                        v.vel.x *= 0.45f;
                        v.vel.z *= 0.45f;
                    }

                    // Buoyant wave height + dynamic bow pitch & carving bank roll!
                    const float wave_phase = time_sec * 2.6f + static_cast<float>(v.id) * 0.7f;
                    const float wave_y = terrain.water_height + 0.15f + std::sin(wave_phase) * 0.12f;
                    const float cur_th = terrain.valid() ? sample_terrain_exact(terrain, v.pos.x, v.pos.z) : (terrain.water_height - 2.0f);
                    v.pos.y = std::max(wave_y, cur_th + 0.15f);
                    v.grounded = false;

                    const float target_pitch = clamp_val(fwd_speed * 0.0045f + std::cos(wave_phase) * 0.045f, -0.18f, 0.28f);
                    const float target_roll = clamp_val(-input.move_right * clamp_val(std::abs(fwd_speed) / 18.0f, 0.0f, 1.0f) * 0.24f +
                                                        std::sin(time_sec * 1.9f + static_cast<float>(v.id)) * 0.035f, -0.32f, 0.32f);
                    v.pitch = lerp(v.pitch, target_pitch, saturate(dt * 7.0f));
                    v.roll = lerp(v.roll, target_roll, saturate(dt * 7.0f));

                    // Bright white ParticleType::WaterSplash bow & stern wake plumes while moving!
                    const float boat_spd = std::abs(fwd_speed);
                    if (boat_spd > 2.0f) {
                        const float spd_frac = clamp_val(boat_spd / 28.0f, 0.25f, 1.4f);
                        // Bow V-spray plumes (port & starboard)
                        for (int side = -1; side <= 1; side += 2) {
                            ParticleSpawnReq ws;
                            ws.pos = v.pos + new_fwd * 3.1f + new_rgt * (static_cast<float>(side) * 1.35f) + Vec3{ 0.0f, 0.18f, 0.0f };
                            ws.vel = new_rgt * (static_cast<float>(side) * (3.5f + 4.5f * spd_frac)) -
                                     new_fwd * (2.0f + 2.5f * spd_frac) +
                                     Vec3{ pv_rand_signed(rng) * 1.2f, 2.4f + pv_next_f01(rng) * 3.4f * spd_frac, pv_rand_signed(rng) * 1.2f };
                            ws.color = { 0.92f, 0.96f, 1.0f, 0.84f };
                            ws.size = 1.05f + 0.65f * spd_frac;
                            ws.growth = 2.6f;
                            ws.life = 0.55f + pv_next_f01(rng) * 0.28f;
                            ws.type = ParticleType::WaterSplash;
                            ws.emissive = 0.0f;
                            ws.drag = 2.0f;
                            ws.gravity = 7.5f;
                            out_part.push_back(ws);
                        }
                        // Stern propeller rooster-tail wake!
                        ParticleSpawnReq st;
                        st.pos = v.pos - new_fwd * 3.8f + new_rgt * (pv_rand_signed(rng) * 0.7f) + Vec3{ 0.0f, 0.22f, 0.0f };
                        st.vel = -new_fwd * (4.5f + 6.0f * spd_frac) +
                                 Vec3{ pv_rand_signed(rng) * 1.8f, 2.8f + pv_next_f01(rng) * 3.8f * spd_frac, pv_rand_signed(rng) * 1.8f };
                        st.color = { 0.95f, 0.98f, 1.0f, 0.88f };
                        st.size = 1.35f + 0.85f * spd_frac;
                        st.growth = 3.2f;
                        st.life = 0.70f + pv_next_f01(rng) * 0.35f;
                        st.type = ParticleType::WaterSplash;
                        st.emissive = 0.0f;
                        st.drag = 1.8f;
                        st.gravity = 6.8f;
                        out_part.push_back(st);
                    }

                    // Patrol Boat LMB: Bow TC M2 Browning .50 Cal Heavy MG (finite 500 rounds, ZERO explosives on light craft!)
                    {
                        const float ty_diff = wrap_angle(player.yaw - v.turret_yaw);
                        v.turret_yaw = wrap_angle(v.turret_yaw + clamp_val(ty_diff, -5.5f * dt, 5.5f * dt));
                        v.turret_pitch = clamp_val(player.pitch, -0.20f, 0.45f);
                    }
                    if (input.fire && v.primary_cd <= 0.0f && v.primary_ammo > 0) {
                        const auto& bspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::MountedM2hb);
                        --v.primary_ammo;
                        v.primary_cd = std::max(0.055f, 60.0f / std::max(1.0f, bspec.rate_of_fire_rpm));
                        const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, bspec.disp_min_deg, bspec.disp_max_deg);
                        const float disp_rad = deg_to_rad(cur_bloom);
                        v.veh_gun_bloom_deg = std::min(bspec.disp_max_deg, cur_bloom + bspec.disp_inc_deg);
                        v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                        const Vec3 aim_dir = normalize(forward_from_yaw_pitch(player.yaw, player.pitch));
                        const Vec3 aim_rgt_b = normalize(cross({ 0.0f, 1.0f, 0.0f }, aim_dir), { 1.0f, 0.0f, 0.0f });
                        const Vec3 aim_up_b = normalize(cross(aim_dir, aim_rgt_b), { 0.0f, 1.0f, 0.0f });
                        const Vec3 shot_d = normalize(
                            aim_dir + (aim_rgt_b * pv_rand_signed(rng) + aim_up_b * pv_rand_signed(rng)) * disp_rad,
                            aim_dir);
                        const float side = (v.barrel_toggle++ & 1u) ? 0.42f : -0.42f;
                        const Vec3 muzzle = v.pos + new_fwd * 2.6f + new_rgt * side + Vec3{ 0.0f, 1.65f, 0.0f } + aim_dir * 1.2f;

                        ProjectileSpawnReq pr;
                        pr.origin = muzzle;
                        pr.vel = shot_d * bspec.muzzle_speed_mps + v.vel * 0.35f;
                        pr.color = { 1.0f, 0.90f, 0.35f, 1.0f };
                        pr.damage = std::max(40.0f, bspec.start_damage);
                        pr.start_damage = std::max(40.0f, bspec.start_damage);
                        pr.end_damage = std::max(28.0f, bspec.end_damage);
                        pr.falloff_start_m = bspec.falloff_start_m;
                        pr.falloff_end_m = bspec.falloff_end_m;
                        pr.drag_coeff = bspec.drag_coeff;
                        pr.splash_radius = 0.0f;
                        pr.thickness = 0.026f;
                        pr.intensity = 2.2f;
                        pr.gravity = bspec.gravity_mps2;
                        pr.max_life = 2.4f;
                        pr.team = static_cast<uint8_t>(player.team);
                        pr.weapon_type = 1u;
                        pr.owner_is_player = true;
                        out_proj.push_back(pr);

                        ParticleSpawnReq mf;
                        mf.pos = muzzle;
                        mf.vel = v.vel;
                        mf.color = { 1.0f, 0.90f, 0.45f, 1.0f };
                        mf.size = 0.75f;
                        mf.life = 0.06f;
                        mf.type = ParticleType::MuzzleFlash;
                        mf.emissive = 4.5f;
                        out_part.push_back(mf);

                        AudioEvent hev;
                        hev.type = SoundEventType::CustomSound;
                        hev.pos = muzzle;
                        hev.volume = 0.90f;
                        hev.pitch = 0.94f + pv_next_f01(rng) * 0.10f;
                        hev.is_player = true;
                        hev.sound_name = "mounted_hmg";
                        out_audio.push_back(std::move(hev));
                        apply_vehicle_recoil(v, bspec, rng);
                    }
                    // Sprint 48: Patrol Boat is light patrol craft — kinetic twin .50 cal MG ONLY (no rocket pods!).
                } else {
                    // Ground Vehicle Physics: K.I.T.T., A-Team Van, Tank, MobileAA, Jeep
                    const bool is_interceptor = (v.kind == VehicleKind::Interceptor);
                    const bool is_van = (v.kind == VehicleKind::ATeamVan);
                    const bool is_tank = (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA);

                    const bool in_1p_cockpit = (v.cockpit_mesh_id >= 0 && !player.vehicle_third_person &&
                                                player.vehicle_cam_mode == 0u && player.vehicle_seat == 0u);
                    if (in_1p_cockpit) {
                        const float rel_yaw = wrap_angle(player.yaw - v.yaw) + input.mouse_dx * base_mouse_sens;
                        player.yaw = wrap_angle(v.yaw + clamp_val(rel_yaw, -2.25f, 2.25f));
                    } else {
                        player.yaw = wrap_angle(player.yaw + input.mouse_dx * base_mouse_sens);
                    }
                    player.pitch = clamp_val(player.pitch - input.mouse_dy * base_mouse_sens, -0.45f, 0.65f);

                    // Sprint 17+55: Independent Rotating Tank/AA Turret (2.8 rad/s) & Jeep TC M2 Browning Pintle Mount (5.5 rad/s!)
                    if (is_tank) {
                        const float ty_diff = wrap_angle(player.yaw - v.turret_yaw);
                        v.turret_yaw = wrap_angle(v.turret_yaw + clamp_val(ty_diff, -2.8f * dt, 2.8f * dt));
                        const float target_tp = clamp_val(player.pitch, -0.12f, 0.42f);
                        const float tp_diff = target_tp - v.turret_pitch;
                        v.turret_pitch = clamp_val(v.turret_pitch + clamp_val(tp_diff, -1.8f * dt, 1.8f * dt), -0.12f, 0.42f);
                    } else if (v.kind == VehicleKind::Jeep) {
                        const float ty_diff = wrap_angle(player.yaw - v.turret_yaw);
                        v.turret_yaw = wrap_angle(v.turret_yaw + clamp_val(ty_diff, -5.5f * dt, 5.5f * dt));
                        v.turret_pitch = clamp_val(player.pitch, -0.22f, 0.50f);
                    }

                    const bool want_turbo = (input.turbo_shift || input.sprint) && v.turbo_energy > 0.04f;
                    v.turbo_active = want_turbo;
                    if (v.turbo_active) {
                        v.turbo_energy = std::max(0.0f, v.turbo_energy - 0.30f * dt);
                    } else {
                        v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.22f * dt);
                    }

                    const Vec3 fwd = forward_xz(v.yaw);
                    const Vec3 rgt = right_xz(v.yaw);
                    float fwd_speed = v.vel.x * fwd.x + v.vel.z * fwd.z;

                    // Sprint 52: Realistic shallow-water fording for player ground vehicles
                    // (0.0 water damage through safe_ford_depth + realistic hydrodynamic drag & spray;
                    // progressive engine flooding ONLY if driven into truly deep water past safe_ford + 0.40m).
                    const float safe_ford = ground_vehicle_safe_ford_depth(v.kind);
                    const float prev_wheel_y = v.pos.y - v.ground_offset_y;
                    const float pre_wheel_submerge = terrain.valid()
                        ? std::max(0.0f, terrain.water_height - prev_wheel_y)
                        : 0.0f;
                    float wade_speed_mult = 1.0f;
                    if (pre_wheel_submerge > 0.08f && safe_ford > 0.01f) {
                        if (pre_wheel_submerge <= safe_ford) {
                            wade_speed_mult = lerp(1.0f, 0.72f, pre_wheel_submerge / safe_ford);
                        } else {
                            const float over = clamp_val((pre_wheel_submerge - safe_ford) / 1.25f, 0.0f, 1.0f);
                            wade_speed_mult = lerp(0.72f, 0.28f, over);
                        }
                    }

                    const float base_max = (is_interceptor ? 32.0f : (is_van ? 24.0f : (is_tank ? 13.5f : 20.5f))) * wade_speed_mult;
                    const float turbo_max = (is_interceptor ? 56.0f : (is_van ? 38.0f : (is_tank ? 19.0f : 29.0f))) * wade_speed_mult;
                    const float max_spd = want_turbo ? turbo_max : base_max;
                    const float accel = (is_interceptor ? 34.0f : (is_tank ? 16.0f : 21.0f)) * (want_turbo ? 1.80f : 1.0f) * lerp(1.0f, 0.65f, 1.0f - wade_speed_mult);

                    if (std::abs(input.move_forward) > 0.01f) {
                        fwd_speed += input.move_forward * accel * dt;
                    } else if (want_turbo) {
                        fwd_speed += accel * 0.75f * dt;
                    } else {
                        fwd_speed *= std::exp(-2.8f * dt);
                    }
                    fwd_speed = clamp_val(fwd_speed, -base_max * 0.45f, max_spd);

                    const float steer_dir = (fwd_speed >= -0.5f) ? 1.0f : -1.0f;
                    const float steer_rate = (is_interceptor ? 2.3f : 1.9f) * clamp_val(std::abs(fwd_speed) / 6.0f + 0.25f, 0.25f, 1.0f);
                    v.yaw = wrap_angle(v.yaw + input.move_right * steer_dir * steer_rate * dt);
                    if (in_1p_cockpit) {
                        player.yaw = wrap_angle(v.yaw + clamp_val(wrap_angle(player.yaw - v.yaw), -2.25f, 2.25f));
                    }

                    const Vec3 new_fwd = forward_xz(v.yaw);
                    v.vel.x = new_fwd.x * fwd_speed;
                    v.vel.z = new_fwd.z * fwd_speed;

                    // K.I.T.T. Turbo Boost Jump!
                    if (is_interceptor && input.jump && v.grounded && v.jump_cd <= 0.0f) {
                        v.vel.y = 14.8f;
                        v.vel.x += new_fwd.x * 12.0f;
                        v.vel.z += new_fwd.z * 12.0f;
                        v.grounded = false;
                        v.jump_cd = 1.1f;
                        out_audio.push_back({ SoundEventType::InterceptorTurbo, v.pos, 0.95f, 1.35f, true });
                        for (int k = 0; k < 10; ++k) {
                            ParticleSpawnReq sp;
                            sp.pos = v.pos + Vec3{ pv_rand_signed(rng) * 1.5f, 0.2f, pv_rand_signed(rng) * 1.5f };
                            sp.vel = Vec3{ pv_rand_signed(rng) * 6.0f, 2.0f + pv_next_f01(rng) * 6.0f, pv_rand_signed(rng) * 6.0f };
                            sp.color = { 1.0f, 0.55f, 0.15f, 1.0f };
                            sp.size = 0.85f;
                            sp.life = 0.35f;
                            sp.type = ParticleType::ExplosionFire;
                            sp.emissive = 4.0f;
                            out_part.push_back(sp);
                        }
                    }

                    // Sprint 27 Fix 3 + Sprint 52: Gravity, walkable bridge/ramp support BEFORE wall collision,
                    // & true shallow-riverbed tracking (no artificial -0.35m water floating!).
                    v.vel.y -= 24.0f * dt;
                    v.pos += v.vel * dt;
                    v.pos.x = clamp_val(v.pos.x, -half_x, half_x);
                    v.pos.z = clamp_val(v.pos.z, -half_z, half_z);

                    float veh_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, prev_wheel_y, 2.8f);
                    if (collider) {
                        const float wall_r = ground_vehicle_wall_radius(v.kind);
                        Vec3 col_p = { v.pos.x, std::max(prev_wheel_y, veh_sup) + 0.65f, v.pos.z };
                        if (collider->ResolveCircleXZ(col_p, wall_r, 2.2f)) {
                            v.pos.x = clamp_val(col_p.x, -half_x, half_x);
                            v.pos.z = clamp_val(col_p.z, -half_z, half_z);
                            v.vel.x *= 0.55f;
                            v.vel.z *= 0.55f;
                            veh_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, prev_wheel_y, 2.8f);
                        }
                    }

                    const float max_sink_floor = terrain.water_height - (safe_ford + 2.20f);
                    const float ground_y = terrain.valid()
                        ? std::max(veh_sup, max_sink_floor) + v.ground_offset_y + 0.02f
                        : (veh_sup + v.ground_offset_y + 0.02f);
                    if (v.pos.y <= ground_y) {
                        v.pos.y = ground_y;
                        if (v.vel.y < 0.0f) v.vel.y = 0.0f;
                        v.grounded = true;

                        float deck_check_y = 0.0f;
                        const float wheel_y = v.pos.y - v.ground_offset_y;
                        const bool on_static_deck = (collider && !collider->WalkableEmpty() &&
                            collider->SampleWalkableSurface(v.pos.x, v.pos.z, wheel_y, 2.8f, deck_check_y) &&
                            (!terrain.valid() || deck_check_y > sample_terrain_exact(terrain, v.pos.x, v.pos.z) + 0.15f));
                        if (on_static_deck) {
                            const Vec3 new_rgt = right_xz(v.yaw);
                            const float hf = sample_support_y(terrain, collider, v.pos.x + new_fwd.x * 1.5f, v.pos.z + new_fwd.z * 1.5f, wheel_y, 2.8f);
                            const float hb = sample_support_y(terrain, collider, v.pos.x - new_fwd.x * 1.5f, v.pos.z - new_fwd.z * 1.5f, wheel_y, 2.8f);
                            const float hr = sample_support_y(terrain, collider, v.pos.x + new_rgt.x * 1.2f, v.pos.z + new_rgt.z * 1.2f, wheel_y, 2.8f);
                            const float hl = sample_support_y(terrain, collider, v.pos.x - new_rgt.x * 1.2f, v.pos.z - new_rgt.z * 1.2f, wheel_y, 2.8f);
                            const float sp = (std::abs(hf - hb) < 2.2f) ? std::atan2(hf - hb, 3.0f) : 0.0f;
                            const float sr = (std::abs(hr - hl) < 2.2f) ? std::atan2(hl - hr, 2.4f) : 0.0f;
                            v.pitch = lerp(v.pitch, clamp_val(sp, -0.55f, 0.55f), saturate(dt * 10.0f));
                            v.roll = lerp(v.roll, clamp_val(sr, -0.55f, 0.55f), saturate(dt * 10.0f));
                        } else if (terrain.valid()) {
                            const Vec3 n = terrain.sample_normal(v.pos.x, v.pos.z);
                            const float slope_pitch = std::asin(clamp_val(-dot(n, new_fwd), -0.6f, 0.6f));
                            const float slope_roll = std::asin(clamp_val(dot(n, right_xz(v.yaw)), -0.6f, 0.6f));
                            v.pitch = lerp(v.pitch, slope_pitch, saturate(dt * 10.0f));
                            v.roll = lerp(v.roll, slope_roll, saturate(dt * 10.0f));
                        }
                    } else {
                        v.grounded = false;
                        v.pitch = lerp(v.pitch, clamp_val(v.vel.y * 0.025f, -0.35f, 0.35f), saturate(dt * 4.0f));
                    }

                    // Sprint 52: Ground vehicle shallow vs deep water damage guard
                    // - Shallow water (wheel_submerge <= safe_ford + 0.40m): STRICTLY ZERO damage!
                    // - Truly deep water (> safe_ford + 0.40m): gradual engine flooding (never instant 1-frame kill)
                    const float post_wheel_submerge = terrain.valid()
                        ? std::max(0.0f, terrain.water_height - (v.pos.y - v.ground_offset_y))
                        : 0.0f;
                    const float flood_threshold = safe_ford + kGroundWaterFloodMargin;
                    if (post_wheel_submerge <= flood_threshold) {
                        v.water_submerge_sec = std::max(0.0f, v.water_submerge_sec - dt * 1.5f);
                    } else if (!v.is_wreck && v.hp > 0.0f) {
                        const float excess_01 = clamp_val((post_wheel_submerge - flood_threshold) / 1.60f, 0.0f, 1.0f);
                        v.water_submerge_sec += dt * (0.50f + 1.0f * excess_01);
                        const float flood_dps = v.max_hp * (0.06f + 0.14f * excess_01) * (1.0f + 0.25f * v.water_submerge_sec);
                        const float tick_dmg = std::min(v.max_hp * 0.12f, flood_dps * dt);
                        v.hp = std::max(0.0f, v.hp - tick_dmg);
                        v.turbo_active = false;
                        if (pv_next_f01(rng) < 0.55f) {
                            ParticleSpawnReq bs;
                            bs.pos = { v.pos.x + pv_rand_signed(rng) * 1.4f,
                                       terrain.water_height + 0.12f,
                                       v.pos.z + pv_rand_signed(rng) * 1.4f };
                            bs.vel = { pv_rand_signed(rng) * 2.0f, 1.6f + pv_next_f01(rng) * 2.2f, pv_rand_signed(rng) * 2.0f };
                            bs.color = { 0.85f, 0.94f, 1.0f, 0.72f };
                            bs.size = 1.1f;
                            bs.growth = 2.2f;
                            bs.life = 0.55f;
                            bs.type = ParticleType::WaterSplash;
                            bs.emissive = 0.0f;
                            bs.drag = 2.2f;
                            bs.gravity = 6.2f;
                            out_part.push_back(bs);
                        }
                    }

                    if (v.turbo_active) {
                        ParticleSpawnReq ep;
                        ep.pos = v.pos - new_fwd * 2.6f + Vec3{ 0.0f, 0.55f, 0.0f };
                        ep.vel = -new_fwd * 18.0f + Vec3{ pv_rand_signed(rng) * 2.0f, 1.0f, pv_rand_signed(rng) * 2.0f };
                        ep.color = is_interceptor ? Vec4{ 1.0f, 0.35f, 0.10f, 1.0f } : Vec4{ 1.0f, 0.70f, 0.20f, 1.0f };
                        ep.size = 0.9f;
                        ep.growth = 1.5f;
                        ep.life = 0.25f;
                        ep.type = ParticleType::ExplosionFire;
                        ep.emissive = 4.0f;
                        out_part.push_back(ep);
                    }

                    if (v.grounded && post_wheel_submerge > 0.06f && std::abs(fwd_speed) > 2.2f) {
                        if (pv_next_f01(rng) < 0.72f) {
                            const float half_w = ground_vehicle_wall_radius(v.kind) * 0.85f;
                            const float side = (pv_next_f01(rng) < 0.5f) ? -1.0f : 1.0f;
                            ParticleSpawnReq ws;
                            ws.pos = { v.pos.x - new_fwd.x * 1.1f + rgt.x * (side * half_w),
                                       terrain.water_height + 0.10f,
                                       v.pos.z - new_fwd.z * 1.1f + rgt.z * (side * half_w) };
                            ws.vel = rgt * (side * (2.2f + pv_next_f01(rng) * 2.6f))
                                   + Vec3{ 0.0f, 1.9f + clamp_val(std::abs(fwd_speed) * 0.14f, 0.0f, 3.0f), 0.0f }
                                   - new_fwd * (fwd_speed * 0.18f);
                            ws.color = { 0.88f, 0.95f, 1.0f, 0.76f };
                            ws.size = 1.05f;
                            ws.growth = 2.6f;
                            ws.life = 0.55f + pv_next_f01(rng) * 0.25f;
                            ws.type = ParticleType::WaterSplash;
                            ws.emissive = 0.0f;
                            ws.drag = 2.1f;
                            ws.gravity = 7.4f;
                            out_part.push_back(ws);
                        }
                    } else if (v.grounded && std::abs(fwd_speed) > 10.0f && pv_next_f01(rng) < 0.55f) {
                        ParticleSpawnReq dp;
                        dp.pos = v.pos - new_fwd * 2.2f + rgt * (pv_rand_signed(rng) * 1.1f) + Vec3{ 0.0f, 0.25f, 0.0f };
                        dp.vel = Vec3{ pv_rand_signed(rng) * 2.0f, 1.8f + pv_next_f01(rng) * 2.0f, pv_rand_signed(rng) * 2.0f };
                        dp.color = { 0.72f, 0.64f, 0.50f, 0.45f };
                        dp.size = 1.2f;
                        dp.growth = 2.4f;
                        dp.life = 0.75f;
                        dp.type = ParticleType::DirtPuff;
                        dp.emissive = 0.0f;
                        out_part.push_back(dp);
                    }

                    // Vehicle LMB: Pure Kinetic Coaxial / Roof Heavy Machine Gun / Vulcan AA (finite ammo, TC EBX ballistics)
                    if (input.fire && v.primary_cd <= 0.0f && v.primary_ammo > 0) {
                        const TcVehicleWeaponRole gv_role = (v.kind == VehicleKind::MobileAA)
                            ? TcVehicleWeaponRole::VulcanAa
                            : (is_tank ? TcVehicleWeaponRole::CoaxLmg : TcVehicleWeaponRole::CoaxHmg);
                        const auto& gspec = assets::GetTcVehicleWeaponSpec(gv_role);
                        --v.primary_ammo;
                        v.primary_cd = std::max(0.030f, 60.0f / std::max(1.0f, gspec.rate_of_fire_rpm));
                        const float cur_bloom = clamp_val(v.veh_gun_bloom_deg, gspec.disp_min_deg, gspec.disp_max_deg);
                        const float disp_rad = deg_to_rad(cur_bloom);
                        v.veh_gun_bloom_deg = std::min(gspec.disp_max_deg, cur_bloom + gspec.disp_inc_deg);
                        v.veh_gun_bloom_hold = std::max(0.06f, v.primary_cd * 1.25f);
                        const Vec3 aim_dir = is_tank
                            ? normalize(forward_from_yaw_pitch(v.turret_yaw, v.turret_pitch))
                            : normalize(forward_from_yaw_pitch(player.yaw, player.pitch));
                        const Vec3 aim_rgt_g = normalize(cross({ 0.0f, 1.0f, 0.0f }, aim_dir), { 1.0f, 0.0f, 0.0f });
                        const Vec3 aim_up_g = normalize(cross(aim_dir, aim_rgt_g), { 0.0f, 1.0f, 0.0f });
                        const Vec3 shot_d = normalize(
                            aim_dir + (aim_rgt_g * pv_rand_signed(rng) + aim_up_g * pv_rand_signed(rng)) * disp_rad,
                            aim_dir);
                        const Vec3 turret_origin = is_tank
                            ? (v.compute_transform().transform_point(v.turret_offset) + right_xz(v.turret_yaw) * 0.42f)
                            : (v.pos + Vec3{ 0.0f, 1.85f, 0.0f });
                        const Vec3 muzzle = turret_origin + aim_dir * (is_tank ? 3.2f : 2.2f);

                        ProjectileSpawnReq pr;
                        pr.origin = muzzle;
                        pr.vel = shot_d * gspec.muzzle_speed_mps;
                        pr.color = is_interceptor ? Vec4{ 1.0f, 0.22f, 0.15f, 1.0f } : Vec4{ 1.0f, 0.85f, 0.25f, 1.0f };
                        pr.damage = std::max(28.0f, gspec.start_damage);
                        pr.start_damage = std::max(28.0f, gspec.start_damage);
                        pr.end_damage = std::max(14.0f, gspec.end_damage);
                        pr.falloff_start_m = gspec.falloff_start_m;
                        pr.falloff_end_m = gspec.falloff_end_m;
                        pr.drag_coeff = gspec.drag_coeff;
                        pr.splash_radius = (v.kind == VehicleKind::MobileAA) ? 1.5f : 0.0f;
                        pr.thickness = 0.026f;
                        pr.intensity = 2.2f;
                        pr.gravity = gspec.gravity_mps2;
                        pr.max_life = 2.2f;
                        pr.team = static_cast<uint8_t>(player.team);
                        pr.weapon_type = 1u;
                        pr.owner_is_player = true;
                        out_proj.push_back(pr);

                        {
                            AudioEvent hev;
                            hev.type = SoundEventType::CustomSound;
                            hev.pos = muzzle;
                            hev.volume = 0.86f;
                            hev.pitch = 0.94f + pv_next_f01(rng) * 0.10f;
                            hev.is_player = true;
                            hev.sound_name = "mounted_hmg";
                            out_audio.push_back(std::move(hev));
                        }
                        apply_vehicle_recoil(v, gspec, rng);
                    }

                    // Sprint 48 + M5b: Vehicle RMB Explosives ONLY on Heavy Armor (Tank 120mm Cannon: 40 shells,
                    // IFV 25mm/30mm Autocannon: 200 RPM, and Mobile AA SAM: 12 missiles)! Light armor has NO explosives!
                    if (is_tank && input.alt_fire && v.secondary_cd <= 0.0f && v.secondary_ammo > 0) {
                        --v.secondary_ammo;
                        const bool is_aa = (v.kind == VehicleKind::MobileAA);
                        const bool is_ifv = !is_aa && is_ifv_vehicle_entity(v);
                        const auto& mspec = assets::GetTcVehicleWeaponSpec(
                            is_ifv ? TcVehicleWeaponRole::IfvAutocannon : TcVehicleWeaponRole::MbtCannon);
                        v.secondary_cd = is_aa ? 1.20f
                            : (is_ifv ? std::max(0.08f, 60.0f / std::max(1.0f, mspec.rate_of_fire_rpm))
                                      : std::max(1.35f, 60.0f / std::max(1.0f, mspec.rate_of_fire_rpm) * 0.45f));
                        const Vec3 aim_dir = normalize(forward_from_yaw_pitch(v.turret_yaw, v.turret_pitch));
                        const Vec3 turret_origin = v.compute_transform().transform_point(v.turret_offset);
                        const Vec3 muzzle = turret_origin + aim_dir * (is_ifv ? 3.8f : 4.4f);

                        ProjectileSpawnReq pr;
                        pr.origin = muzzle;
                        pr.vel = aim_dir * (is_aa ? 205.0f : mspec.muzzle_speed_mps);
                        pr.color = is_ifv ? Vec4{ 1.0f, 0.72f, 0.22f, 1.0f } : Vec4{ 1.0f, 0.55f, 0.12f, 1.0f };
                        pr.damage = is_aa ? 195.0f : (is_ifv ? mspec.start_damage : std::max(260.0f, mspec.start_damage));
                        pr.start_damage = is_aa ? -1.0f : (is_ifv ? mspec.start_damage : std::max(260.0f, mspec.start_damage));
                        pr.end_damage = is_aa ? -1.0f : mspec.end_damage;
                        pr.falloff_start_m = mspec.falloff_start_m;
                        pr.falloff_end_m = mspec.falloff_end_m;
                        pr.drag_coeff = is_aa ? 0.0f : mspec.drag_coeff;
                        pr.splash_radius = is_aa ? 6.0f : (is_ifv ? std::max(3.0f, mspec.blast_radius_m) : std::max(8.0f, mspec.blast_radius_m));
                        pr.splash_impulse = is_aa ? 16.0f : (is_ifv ? 12.0f : 22.0f);
                        pr.thickness = is_ifv ? 0.10f : 0.26f;
                        pr.intensity = is_ifv ? 4.5f : 8.5f;
                        pr.gravity = is_aa ? 0.5f : mspec.gravity_mps2;
                        pr.max_life = is_aa ? 4.2f : 3.8f;
                        pr.team = static_cast<uint8_t>(player.team);
                        pr.weapon_type = 2u;
                        pr.owner_is_player = true;
                        if (is_aa) {
                            acquire_air_target_lock(v, aim_dir, vehicles);
                            pr.homing_target_veh_id = v.lock_target_veh_id;
                        }
                        out_proj.push_back(pr);

                        ParticleSpawnReq mf;
                        mf.pos = muzzle;
                        mf.vel = aim_dir * 8.0f + v.vel * 0.25f;
                        mf.color = { 1.0f, 0.80f, 0.30f, 1.0f };
                        mf.size = 1.85f;
                        mf.life = 0.10f;
                        mf.type = ParticleType::MuzzleFlash;
                        mf.emissive = 6.5f;
                        out_part.push_back(mf);

                        {
                            AudioEvent cev;
                            cev.type = SoundEventType::CustomSound;
                            cev.pos = muzzle;
                            cev.volume = 1.05f;
                            cev.pitch = is_aa ? 1.0f : (0.94f + pv_next_f01(rng) * 0.08f);
                            cev.is_player = true;
                            cev.sound_name = is_aa ? "sam_launch" : (is_ifv ? "stealth_heli_cannon" : "tank_cannon");
                            out_audio.push_back(std::move(cev));
                        }
                        if (!is_aa) {
                            v.barrel_recoil = 1.0f;
                        }
                        apply_vehicle_recoil(v, mspec, rng);
                    }
                }

                // Keep player anchored to vehicle
                player.pos = v.pos;
                player.vel = v.vel;
                player.on_ladder = false;
                player.active_ladder_idx = -1;
                player.swimming = false;
                player.water_depth = 0.0f;
                player.ads_active = false;
                player.ads_blend = 0.0f;
                player.weapon_bob = 0.0f;
                player.reload_progress = 0.0f;
                player.sniper_sway_yaw = 0.0f;
                player.sniper_sway_pitch = 0.0f;
                player.combat_ready_timer = 0.0f;
                player.weapon_ready_blend = 0.0f;
                player.move_speed_norm = 0.0f;
                player.sprinting = false;
                if (player.zombie_horde_mode) {
                    v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.14f * dt);
                }
            }
        }

        // M5b: Allow remote C4 detonation both on foot AND while seated inside a vehicle!
        if (input.detonate_c4) {
            player.pending_c4_detonate = true;
        }

        if (player.in_vehicle_idx < 0) {
            // Sprint 13: FLIR, multi-seat, and TV-missile reset to OFF on foot!
            player.vehicle_seat = 0u;
            player.flir_mode = 0u;
            player.tv_active = false;
            player.tv_fuel = 0.0f;

            if (player.tc.move && player.tc.soldier) {
                TcStep step{ dt, time_sec, input, terrain, collider, rng, player, vehicles, out_proj, out_grenades, out_part, out_audio, people, base_mouse_sens };
                tc_on_foot(step);
            } else {
            // ----------------------------------------------------------------
            // Mode C: First-Person Soldier On Foot (5 TC2 Kits + TC Attachments & 5-Slot Gadgets)
            // ----------------------------------------------------------------
            if (input.weapon_slot >= 1 && input.weapon_slot <= 5) {
                const int32_t new_w = input.weapon_slot - 1;
                if (new_w != player.weapon_idx) {
                    player.weapon_idx = new_w;
                    player.kit = static_cast<KitId>(new_w);
                    player.active_slot = KitEquipSlot::Primary;
                    sync_player_kit_gadgets(player, true);
                    player.reload_timer = 0.0f;
                    player.reload_progress = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                    player.fire_cd = 0.15f;
                    player.ads_active = false;
                    player.weapon_bloom_deg = 0.0f;
                    player.weapon_bloom_hold_timer = 0.0f;
                    player.burst_shot_count = 0u;
                    player.fp_ant_action = 1u; // Deploy
                    player.fp_ant_action_dur = 0.45f;
                    player.fp_ant_action_timer = 0.45f;
                }
            }

            player.weapon_idx = clamp_val(player.weapon_idx, 0, 4);
            player.kit = static_cast<KitId>(player.weapon_idx);
            const KitLoadoutSelection kit_sel = SanitizeKitLoadout(player.kit, player.loadout.for_kit(player.kit));
            const PrimaryWeaponId kit_pw = ClampPrimaryWeaponId(static_cast<uint32_t>(kit_sel.primary_weapon_id));
            player.primary_weapon_id = static_cast<uint8_t>(kit_pw);
            PlayerWeaponDef wdef = kPlayerWeapons[player.weapon_idx];
            bool is_bolt_action_primary = (player.weapon_idx == 3);
            if (kit_pw != PrimaryWeaponId::KitDefault) {
                const PrimaryWeaponDef& pwd = PrimaryDefFor(kit_sel, player.kit, static_cast<uint8_t>(player.team));
                wdef.name = pwd.name;
                wdef.max_ammo = pwd.mag_size;
                wdef.max_reserve = pwd.max_reserve;
                wdef.fire_interval = pwd.fire_interval;
                wdef.reload_time = pwd.reload_full_sec;
                wdef.muzzle_speed = pwd.muzzle_speed;
                wdef.damage = pwd.damage;
                wdef.spread_rad = pwd.spread_rad;
                wdef.recoil_kick = pwd.recoil_kick;
                wdef.splash_radius = pwd.is_rocket_launcher ? 16.0f : 0.0f;
                wdef.splash_impulse = pwd.is_rocket_launcher ? 22.0f : 0.0f;
                wdef.weapon_type = pwd.is_rocket_launcher ? 2u : (pwd.is_bolt_action ? 3u : 0u);
                wdef.sound = pwd.is_rocket_launcher ? SoundEventType::RocketLaunch
                    : (pwd.is_bolt_action ? SoundEventType::SniperShot : SoundEventType::RifleShot);
                is_bolt_action_primary = pwd.is_bolt_action;
            }
            const auto& tc_primary_spec = PrimarySpecFor(kit_sel, player.kit, static_cast<uint8_t>(player.team));
            const auto& tc_sidearm_spec = SidearmSpecFor(kit_sel, static_cast<uint8_t>(player.team));
            const TcEvaluatedShotBallistics tc_shot = EvalTcShotBallistics(tc_primary_spec, kit_sel);
            if (kit_sel.tc_rules) {
                wdef.max_ammo = tc_shot.mag_size;
                wdef.max_reserve = tc_shot.MaxReserve();
                wdef.reload_time = tc_shot.reload_tactical_s;
            }
            if (wdef.weapon_type != 2u) { // Rockets keep explicit AT velocity/reload while rifles/LMGs/SMGs/snipers/shotguns use authentic TC EBX!
                wdef.fire_interval = tc_shot.fire_interval_s;
                wdef.muzzle_speed = tc_shot.muzzle_speed_mps;
                if (wdef.weapon_type <= 1u && tc_shot.pellets_per_shot <= 1u) {
                    wdef.damage = std::max(wdef.damage, tc_shot.start_damage);
                } else {
                    wdef.damage = tc_shot.start_damage;
                }
            }
            const WeaponStatModifiers attach_mods = ComputeAttachmentModifiers(player.kit, kit_sel);

            // Advance 1P ANT animation timers smoothly each sim tick
            player.fp_ant_anim_time += dt;
            player.fp_ant_fire_timer = std::max(0.0f, player.fp_ant_fire_timer - dt);
            if (player.fp_ant_action_timer > 0.0f) {
                player.fp_ant_action_timer = std::max(0.0f, player.fp_ant_action_timer - dt);
            }
            if (player.fp_ant_action != 0u && player.fp_ant_action_timer <= 0.0f && player.reload_timer <= 0.0f) {
                player.fp_ant_action = 0u; // Return cleanly to Idle (no reload-ADS latch!)
                player.fp_ant_action_timer = 0.0f;
                player.fp_ant_action_dur = 0.0f;
                player.fp_ant_reload_empty = false;
            }
            if (player.fp_ant_action == 10u && !player.bolt_cue_sent &&
                player.fp_ant_action_dur > 0.05f &&
                player.fp_ant_action_timer <= player.fp_ant_action_dur * 0.78f) {
                player.bolt_cue_sent = true;
                AudioEvent bev;
                bev.type = SoundEventType::CustomSound;
                bev.sound_name = "sniper_bolt";
                bev.pos = player.pos;
                bev.volume = 0.68f;
                bev.is_player = true;
                bev.primary_weapon_id = static_cast<uint16_t>(kit_pw);
                out_audio.push_back(std::move(bev));
            }
            const bool want_sprint_pose = (player.sprinting && !player.ads_active && player.reload_timer <= 0.0f);
            player.fp_ant_sprint_blend = want_sprint_pose
                ? lerp(player.fp_ant_sprint_blend, 1.0f, saturate(dt * 10.0f))
                : (player.ads_active ? 0.0f : lerp(player.fp_ant_sprint_blend, 0.0f, saturate(dt * 14.0f)));

            // Wave A R5: TC 9-Slot Kit Bar selection (1=Primary, 2=M9, 3=Gadget1, 4=Gadget2, 5=Grenade, 6=Knife, 7=Gadget3, 8=SpecialTool, 9=TacticalGear) + Mouse Wheel cycling
            bool throw_grenade_req = input.throw_grenade_g;
            auto is_slot_available = [&](KitEquipSlot sl) -> bool {
                switch (sl) {
                case KitEquipSlot::Primary:      return true;
                case KitEquipSlot::Sidearm:      return true;
                case KitEquipSlot::Gadget1:      return kit_sel.gadget1 != KitGadgetId::None;
                case KitEquipSlot::Gadget2:      return kit_sel.gadget2 != KitGadgetId::None;
                case KitEquipSlot::Grenade:      return true;
                case KitEquipSlot::Knife:        return true;
                case KitEquipSlot::Gadget3:      return kit_sel.gadget3 != KitGadgetId::None;
                case KitEquipSlot::SpecialTool:  return true;
                case KitEquipSlot::TacticalGear: return true;
                default:                         return false;
                }
            };
            KitEquipSlot req_slot = player.active_slot;
            bool has_slot_req = false;
            if (input.equip_slot >= 1 && input.equip_slot <= static_cast<int32_t>(KitEquipSlot::Count)) {
                const auto cand = static_cast<KitEquipSlot>(input.equip_slot - 1);
                if (is_slot_available(cand)) {
                    req_slot = cand;
                    has_slot_req = true;
                }
            } else if (input.scroll_slot_delta != 0) {
                // One populated slot per wheel notch, so a quick flick moves several at once
                const int dir = (input.scroll_slot_delta > 0) ? 1 : -1;
                const int n_slots = static_cast<int>(KitEquipSlot::Count);
                int slot_i = static_cast<int>(player.active_slot);
                for (int notches = std::abs(static_cast<int>(input.scroll_slot_delta)); notches > 0;) {
                    slot_i = (slot_i + dir + n_slots) % n_slots;
                    if (is_slot_available(static_cast<KitEquipSlot>(slot_i))) --notches;
                }
                req_slot = static_cast<KitEquipSlot>(slot_i);
                has_slot_req = true;
            }
            // The melee button: one stab, then back to what was in hand
            const bool stabs = input.melee && player.knife_swing_cd <= 0.0f && !player.swimming && !player.on_ladder;
            if (stabs && player.active_slot != KitEquipSlot::Knife) {
                player.stab = true;
                player.before_stab = player.active_slot;
                req_slot = KitEquipSlot::Knife;
                has_slot_req = true;
            } else if (has_slot_req) {
                player.stab = false;
            } else if (player.stab && !stabs && player.knife_swing_cd <= 0.0f) {
                player.stab = false;
                req_slot = player.before_stab;
                has_slot_req = true;
            }
            const KitToolKind tool = KitSpecialTool(kit_sel.gadget1, kit_sel.gadget2, kit_sel.gadget3, kit_sel.underbarrel, kit_sel.barrel);
            if (has_slot_req && req_slot != player.active_slot) {
                player.active_slot = req_slot;
                player.reload_timer = 0.0f;
                player.reload_progress = 0.0f;
                player.reload_short_cue_sent = false;
                player.reload_long_cue_sent = false;
                player.bolt_cue_sent = false;
                player.fire_cd = 0.10f;
                player.ads_active = false;
                player.weapon_bloom_deg = 0.0f;
                player.weapon_bloom_hold_timer = 0.0f;
                player.burst_shot_count = 0u;
                player.recoil_cam_pitch = 0.0f;
                player.recoil_cam_yaw = 0.0f;
                player.recoil_target_pitch = 0.0f;
                player.recoil_target_yaw = 0.0f;
                player.fp_ant_reload_empty = false;
                player.fp_ant_sprint_blend = 0.0f;
                player.knife_strike_timer = 0.0f;
                player.fp_ant_action = 1u; // Deploy
                player.fp_ant_action_dur = (req_slot == KitEquipSlot::Primary || req_slot == KitEquipSlot::Sidearm) ? 0.50f : 0.62f;
                player.fp_ant_action_timer = player.fp_ant_action_dur;
                player.gadget_status_timer = 0.0f; // the hint or status of the item just put away

                AudioEvent dep;
                dep.type = SoundEventType::CustomSound;
                dep.pos = player.pos;
                dep.volume = 0.72f;
                dep.is_player = true;
                dep.team = static_cast<uint8_t>(player.team);
                if (req_slot == KitEquipSlot::Primary ||
                    (req_slot == KitEquipSlot::SpecialTool && tool == KitToolKind::LaserSwitch)) {
                    dep.sound_name = "weapon_deploy";
                    dep.primary_weapon_id = static_cast<uint16_t>(kit_pw);
                } else if (req_slot == KitEquipSlot::Sidearm) {
                    dep.sound_name = "pistol_deploy";
                    dep.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
                } else if (req_slot == KitEquipSlot::Knife) {
                    dep.sound_name = "knife_deploy";
                    dep.gadget_id = static_cast<uint16_t>(KitGadgetId::Knife);
                } else if (req_slot == KitEquipSlot::Gadget1 || req_slot == KitEquipSlot::Gadget2 || req_slot == KitEquipSlot::Gadget3) {
                    dep.sound_name = "gadget_deploy";
                    dep.gadget_id = static_cast<uint16_t>(
                        (req_slot == KitEquipSlot::Gadget1) ? kit_sel.gadget1
                        : ((req_slot == KitEquipSlot::Gadget2) ? kit_sel.gadget2 : kit_sel.gadget3));
                } else {
                    dep.sound_name = "gadget_deploy";
                    if (req_slot == KitEquipSlot::SpecialTool) {
                        dep.gadget_id = static_cast<uint16_t>(KitToolGadget(tool));
                        player.gadget_status_banner = (tool == KitToolKind::C4Detonator)
                            ? "C4 DETONATOR: [LMB] DETONATE" : "SQUAD PDA: [LMB] ATTACK FLAG  [RMB] FOLLOW ME";
                        player.gadget_status_timer = 3.0f;
                    } else if (req_slot == KitEquipSlot::TacticalGear) {
                        dep.gadget_id = static_cast<uint16_t>(KitGadgetId::Binoculars);
                        player.gadget_status_banner = "BINOCULARS: [RMB] LOOK  [LMB] SPOT";
                        player.gadget_status_timer = 3.0f;
                    }
                }
                if (!stabs) out_audio.push_back(std::move(dep));
            }

            const auto push_handling_sound = [&](const char* clip, float volume) {
                AudioEvent hev;
                hev.type = SoundEventType::CustomSound;
                hev.sound_name = clip;
                hev.pos = player.pos;
                hev.volume = volume;
                hev.is_player = true;
                hev.team = static_cast<uint8_t>(player.team);
                out_audio.push_back(std::move(hev));
            };

            // Toggle tactical underbarrel laser sight: [Y], or fire with its switch (slot 8) in hand
            const bool laser_switch_pressed = (player.active_slot == KitEquipSlot::SpecialTool &&
                                               tool == KitToolKind::LaserSwitch && input.fire && !player.fire_prev);
            if ((input.toggle_laser || laser_switch_pressed) && attach_mods.laser_active) {
                push_handling_sound("attach_light_toggle", 0.60f);
                player.laser_sight_enabled = !player.laser_sight_enabled;
                player.gadget_status_banner = player.laser_sight_enabled ? "LASER SIGHT: ON" : "LASER SIGHT: OFF";
                player.gadget_status_timer = 1.6f;
            }

            // Quick-use gadget triggers (remote C4 detonate handled above for both on-foot & vehicle seats)
            if (input.use_gadget_1 && !player.swimming && !player.on_ladder &&
                player.gadget1_cooldown <= 0.0f && player.gadget1_ammo > 0) {
                player.pending_gadget_trigger = true;
                player.pending_gadget_kind = kit_sel.gadget1;
                player.pending_gadget_slot = 1u;
            } else if (input.use_gadget_2 && !player.swimming && !player.on_ladder &&
                       player.gadget2_cooldown <= 0.0f && player.gadget2_ammo > 0) {
                player.pending_gadget_trigger = true;
                player.pending_gadget_kind = kit_sel.gadget2;
                player.pending_gadget_slot = 2u;
            }

            // The slash lands when the blade crosses the view, not on the click
            if (player.knife_strike_timer > 0.0f && !player.pending_gadget_trigger) {
                player.knife_strike_timer = std::max(0.0f, player.knife_strike_timer - dt);
                if (player.knife_strike_timer <= 0.0f) {
                    player.pending_gadget_trigger = true;
                    player.pending_gadget_kind = KitGadgetId::Knife;
                    player.pending_gadget_slot = 6u;
                }
            }

            // Recharge continuous-energy gadgets (Repair Torch / Defibrillator) smoothly when idle
            auto recharge_continuous_gadget = [&](KitGadgetId gid, int32_t& ammo_cur, int32_t ammo_max, bool in_use) {
                if ((gid == KitGadgetId::RepairTorch || gid == KitGadgetId::Defibrillator) && !in_use && ammo_cur < ammo_max) {
                    player.repair_recharge_accum += 22.0f * dt;
                    const int32_t add = static_cast<int32_t>(player.repair_recharge_accum);
                    if (add > 0) {
                        player.repair_recharge_accum -= static_cast<float>(add);
                        ammo_cur = std::min(ammo_max, ammo_cur + add);
                    }
                }
            };
            const bool g1_active_torch = (player.active_slot == KitEquipSlot::Gadget1 && kit_sel.gadget1 == KitGadgetId::RepairTorch && input.fire);
            const bool g2_active_torch = (player.active_slot == KitEquipSlot::Gadget2 && kit_sel.gadget2 == KitGadgetId::RepairTorch && input.fire);
            const bool g3_active_torch = (player.active_slot == KitEquipSlot::Gadget3 && kit_sel.gadget3 == KitGadgetId::RepairTorch && input.fire);
            recharge_continuous_gadget(kit_sel.gadget1, player.gadget1_ammo, player.gadget1_max_ammo, g1_active_torch);
            recharge_continuous_gadget(kit_sel.gadget2, player.gadget2_ammo, player.gadget2_max_ammo, g2_active_torch);
            recharge_continuous_gadget(kit_sel.gadget3, player.gadget3_ammo, player.gadget3_max_ammo, g3_active_torch);

            const bool holding_gadget = (player.active_slot == KitEquipSlot::Gadget1 ||
                                         player.active_slot == KitEquipSlot::Gadget2 ||
                                         player.active_slot == KitEquipSlot::Gadget3);
            const KitGadgetId held_gadget_id = (player.active_slot == KitEquipSlot::Gadget1)
                ? kit_sel.gadget1
                : ((player.active_slot == KitEquipSlot::Gadget2)
                    ? kit_sel.gadget2
                    : ((player.active_slot == KitEquipSlot::Gadget3) ? kit_sel.gadget3 : KitGadgetId::None));
            const bool can_ads_slot = (player.active_slot == KitEquipSlot::Primary ||
                                       player.active_slot == KitEquipSlot::Sidearm ||
                                       player.active_slot == KitEquipSlot::TacticalGear || // binoculars
                                       (kit_sel.tc_rules && holding_gadget && GadgetSightFov(held_gadget_id, static_cast<uint8_t>(player.team)) > 0.0f) ||
                                       (holding_gadget && held_gadget_id == KitGadgetId::Soflam));

            // Holding C4 + RMB triggers remote detonator!
            if (holding_gadget && held_gadget_id == KitGadgetId::C4Explosive && input.alt_fire && !player.alt_fire_prev) {
                player.pending_c4_detonate = true;
            }

            // Iron-sight / Scope ADS (RMB on foot for Primary & Sidearm; strictly disabled during reload/swimming/gadgets)
            const bool was_ads = player.ads_active;
            player.ads_active = !player.swimming && can_ads_slot && input.alt_fire && (player.reload_timer <= 0.0f);
            if (player.ads_active && !was_ads && !holding_gadget) {
                push_handling_sound("weapon_zoom", 0.38f);
            }
            player.ads_blend = lerp(player.ads_blend, player.ads_active ? 1.0f : 0.0f, saturate(dt * ((player.reload_timer > 0.0f) ? 16.0f : 12.0f)));

            // Sprint 17+23+51: Soldier Prone / Crouch Stance + Real TC Prone/Stance Foley!
            const bool prev_prone_st = player.prone;
            const bool prev_crouch_st = player.crouched;
            if (player.swimming) {
                player.prone = false;
                player.crouched = false;
            } else {
                if (input.toggle_prone_z && !player.parachuting) {
                    player.prone = !player.prone;
                    if (player.prone) {
                        player.crouched = false;
                    }
                }
                // Jumping, sprinting (outside sniper ADS breath hold), or parachuting exits prone cleanly!
                const bool sniper_holding_breath = (player.weapon_idx == 3 && player.ads_active);
                if (player.prone && (input.jump || player.parachuting || (input.sprint && !sniper_holding_breath))) {
                    player.prone = false;
                }
                player.crouched = !player.prone && input.crouch;

                // Sprint 57: Material-Matched TC Stance Foley (Prone Drop, Sprint-to-Prone Dive, Kneel/Crouch + Surface Scuff!)
                if (!prev_prone_st && player.prone) {
                    const float cur_hspd = std::sqrt(player.vel.x * player.vel.x + player.vel.z * player.vel.z);
                    const uint8_t gmat = terrain.detect_ground_material(player.pos.x, player.pos.z, player.pos.y, player.water_depth);
                    AudioEvent pev;
                    pev.type = SoundEventType::CustomSound;
                    pev.pos = player.pos;
                    pev.volume = (cur_hspd > 4.5f) ? 1.28f : 1.18f;
                    pev.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                    pev.is_player = true;
                    pev.sound_name = (cur_hspd > 4.5f) ? "sprint_to_prone" : "prone_drop";
                    out_audio.push_back(std::move(pev));

                    // Layer exact ground-material body impact (sand/dirt/grass/gravel/concrete/metal/wood/water!)
                    AudioEvent mev;
                    mev.type = SoundEventType::CustomSound;
                    mev.pos = player.pos;
                    mev.volume = 0.95f;
                    mev.pitch = 0.86f + pv_next_f01(rng) * 0.10f;
                    mev.is_player = true;
                    mev.sound_name = ground_material_step_clip(gmat, true);
                    out_audio.push_back(std::move(mev));
                } else if ((prev_prone_st && !player.prone) || (prev_crouch_st != player.crouched)) {
                    const uint8_t gmat = terrain.detect_ground_material(player.pos.x, player.pos.z, player.pos.y, player.water_depth);
                    AudioEvent sev;
                    sev.type = SoundEventType::CustomSound;
                    sev.pos = player.pos;
                    sev.volume = 1.05f;
                    sev.pitch = 0.95f + pv_next_f01(rng) * 0.10f;
                    sev.is_player = true;
                    sev.sound_name = "stance_change";
                    out_audio.push_back(std::move(sev));

                    // Layer material-matched boot/knee scuff on kneeling/crouching/standing up!
                    AudioEvent kev;
                    kev.type = SoundEventType::CustomSound;
                    kev.pos = player.pos;
                    kev.volume = 0.84f;
                    kev.pitch = 0.92f + pv_next_f01(rng) * 0.12f;
                    kev.is_player = true;
                    kev.sound_name = ground_material_scuff_clip(gmat);
                    out_audio.push_back(std::move(kev));
                }

                // The legs of a bipod unfold as soon as the player crouches or lies down with it
                const bool was_low = prev_prone_st || prev_crouch_st;
                const bool is_low = player.prone || player.crouched;
                if (was_low != is_low && attach_mods.bipod_equipped && player.active_slot == KitEquipSlot::Primary) {
                    push_handling_sound(is_low ? "attach_bipod_deploy" : "attach_bipod_undeploy", 0.70f);
                }
            }

            // Smooth tactical eye height interpolation (1.65m swim / 0.52m prone / 1.05m crouch / 1.68m standing)
            const float target_eye_h = player.swimming ? 1.65f : (player.prone ? 0.52f : (player.crouched ? 1.05f : 1.68f));
            player.eye_height = lerp(player.eye_height, target_eye_h, saturate(dt * 8.5f));

            // Sniper Breath Sway (figure-8 Lissajous sway when ADS with M95 .50; Shift holds breath; Prone/Bipod cuts sway!)
            if (player.active_slot == KitEquipSlot::Primary && player.weapon_idx == 3 && player.ads_blend > 0.05f) {
                const bool holding_breath = input.sprint && player.breath_hold_energy > 0.04f;
                if (holding_breath) {
                    player.breath_hold_energy = std::max(0.0f, player.breath_hold_energy - 0.24f * dt);
                } else {
                    player.breath_hold_energy = std::min(1.0f, player.breath_hold_energy + 0.30f * dt);
                }
                const float bipod_sway_mult = (attach_mods.bipod_equipped && (player.prone || player.crouched)) ? 0.30f : 1.0f;
                const float steady_mult = (holding_breath ? 0.06f : 1.0f) * (player.prone ? 0.40f : 1.0f) * bipod_sway_mult;
                const float tgt_sy = std::sin(time_sec * 1.45f) * 0.0085f * player.ads_blend * steady_mult;
                const float tgt_sp = std::sin(time_sec * 2.90f) * 0.0055f * player.ads_blend * steady_mult;
                player.sniper_sway_yaw = lerp(player.sniper_sway_yaw, tgt_sy, saturate(dt * 8.0f));
                player.sniper_sway_pitch = lerp(player.sniper_sway_pitch, tgt_sp, saturate(dt * 8.0f));
            } else {
                player.breath_hold_energy = std::min(1.0f, player.breath_hold_energy + 0.35f * dt);
                player.sniper_sway_yaw *= std::exp(-10.0f * dt);
                player.sniper_sway_pitch *= std::exp(-10.0f * dt);
            }

            const float zoom_mult = (player.active_slot == KitEquipSlot::TacticalGear) ? kBinocularZoom
                : ((player.active_slot == KitEquipSlot::Primary) ? attach_mods.zoom_mult : 1.0f);
            const float ads_sens_mult = (zoom_mult >= 3.0f)
                ? lerp(1.0f, clamp_val(0.85f / zoom_mult, 0.22f, 0.55f), player.ads_blend)
                : lerp(1.0f, 0.60f, player.ads_blend);
            player.yaw = wrap_angle(player.yaw + input.mouse_dx * base_mouse_sens * ads_sens_mult);
            player.pitch = clamp_val(player.pitch - input.mouse_dy * base_mouse_sens * ads_sens_mult, -1.42f, 1.42f);

            const int32_t eff_max_ammo = (player.zombie_horde_mode && player.weapon_idx != 2) ? (wdef.max_ammo * 2) : wdef.max_ammo;
            const float eff_reload = player.zombie_horde_mode ? (wdef.reload_time * 0.65f) : wdef.reload_time;
            const SidearmWeaponDef& m9_def = GetM9SidearmDef();

            // Gadget Q: Medic Medkit OR Support Ammo Box!
            if (input.heal_q) {
                if ((player.kit == KitId::Medic || player.weapon_idx == 4) && player.medic_heal_cd <= 0.0f) {
                    player.medic_heal_cd = 5.0f;
                    player.hp = std::min(player.max_hp, player.hp + 45.0f);
                    player.since_damaged_timer = 5.0f;
                    player.medic_pulse_triggered = true;
                } else if ((player.kit == KitId::Support || player.weapon_idx == 1) && player.support_ammo_cd <= 0.0f) {
                    player.support_ammo_cd = 5.0f;
                    refill_player_ammo(player);
                    player.reload_timer = 0.0f;
                    player.reload_progress = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                    player.support_ammo_triggered = true;
                }
            }

            // Reload handling for Primary and Sidearm (M9 Pistol) with smooth 0 -> 1 animation progress!
            if (player.reload_timer > 0.0f) {
                player.reload_timer -= dt;
                if (player.reload_timer <= 0.0f) {
                    player.reload_timer = 0.0f;
                    player.reload_progress = 0.0f;
                    player.fp_ant_action = 0u;
                    player.fp_ant_action_timer = 0.0f;
                    player.fp_ant_action_dur = 0.0f;
                    player.fp_ant_reload_empty = false;
                    player.reload_short_cue_sent = false;
                    player.reload_long_cue_sent = false;
                    player.bolt_cue_sent = false;
                    player.fp_ant_sprint_blend = 0.0f;
                    player.recoil_cam_pitch = 0.0f;
                    player.recoil_cam_yaw = 0.0f;
                    player.recoil_target_pitch = 0.0f;
                    player.recoil_target_yaw = 0.0f;
                    player.weapon_bloom_deg = 0.0f;
                    player.weapon_bloom_hold_timer = 0.0f;
                    player.burst_shot_count = 0u;
                    if (player.active_slot == KitEquipSlot::Sidearm) {
                        const int32_t need = std::max(0, player.sidearm_max_ammo - player.sidearm_ammo);
                        const int32_t take = std::min(need, player.sidearm_reserve);
                        player.sidearm_ammo += take;
                        player.sidearm_reserve -= take;
                    } else {
                        const int32_t need = std::max(0, eff_max_ammo - player.ammo[player.weapon_idx]);
                        const int32_t take = std::min(need, player.reserve_ammo[player.weapon_idx]);
                        player.ammo[player.weapon_idx] += take;
                        player.reserve_ammo[player.weapon_idx] -= take;
                    }
                } else {
                    const float dur = std::max(0.05f, player.reload_duration);
                    player.reload_progress = clamp_val(1.0f - (player.reload_timer / dur), 0.01f, 1.0f);
                    if (player.reload_progress >= 0.35f && !player.reload_short_cue_sent) {
                        player.reload_short_cue_sent = true;
                        player.reload_long_cue_sent = true;
                        AudioEvent rc;
                        rc.type = SoundEventType::CustomSound;
                        rc.sound_name = player.fp_ant_reload_empty ? "reload_long" : "reload_short";
                        rc.pos = player.pos;
                        rc.volume = player.fp_ant_reload_empty ? 0.70f : 0.65f;
                        rc.is_player = true;
                        rc.team = static_cast<uint8_t>(player.team);
                        rc.primary_weapon_id = (player.active_slot == KitEquipSlot::Primary) ? static_cast<uint16_t>(kit_pw) : 0u;
                        rc.gadget_id = (player.active_slot == KitEquipSlot::Sidearm) ? static_cast<uint16_t>(KitGadgetId::M9Sidearm) : 0u;
                        rc.is_reload_empty = player.fp_ant_reload_empty;
                        out_audio.push_back(std::move(rc));
                    }
                }
            } else {
                player.reload_progress = 0.0f;
                if (!player.swimming && player.active_slot == KitEquipSlot::Sidearm) {
                    if (player.sidearm_reserve > 0 &&
                        ((input.reload && player.sidearm_ammo < player.sidearm_max_ammo) ||
                         (input.fire && player.sidearm_ammo <= 0))) {
                        player.fp_ant_reload_empty = (player.sidearm_ammo <= 0);
                        player.fp_ant_action = player.fp_ant_reload_empty ? 5u : 4u;
                        player.fp_ant_action_dur = m9_def.reload_time;
                        player.fp_ant_action_timer = m9_def.reload_time;
                        player.ads_active = false;
                        player.reload_duration = m9_def.reload_time;
                        player.reload_timer = m9_def.reload_time;
                        player.reload_progress = 0.01f;
                        player.reload_short_cue_sent = true;
                        player.reload_long_cue_sent = true;
                        AudioEvent rev;
                        rev.type = SoundEventType::CustomSound;
                        rev.pos = player.pos;
                        rev.volume = 0.72f;
                        rev.pitch = 1.0f;
                        rev.is_player = true;
                        rev.team = static_cast<uint8_t>(player.team);
                        rev.sound_name = "reload";
                        rev.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
                        rev.is_reload_empty = player.fp_ant_reload_empty;
                        out_audio.push_back(std::move(rev));
                    }
                } else if (!player.swimming && player.active_slot == KitEquipSlot::Primary &&
                    player.reserve_ammo[player.weapon_idx] > 0 &&
                    ((input.reload && player.ammo[player.weapon_idx] < eff_max_ammo) ||
                     (input.fire && player.ammo[player.weapon_idx] <= 0))) {
                    player.fp_ant_reload_empty = (player.ammo[player.weapon_idx] <= 0);
                    player.fp_ant_action = player.fp_ant_reload_empty ? 5u : 4u;
                    player.fp_ant_action_dur = eff_reload;
                    player.fp_ant_action_timer = eff_reload;
                    player.ads_active = false;
                    player.reload_duration = eff_reload;
                    player.reload_timer = eff_reload;
                    player.reload_progress = 0.01f;
                    player.reload_short_cue_sent = true;
                    player.reload_long_cue_sent = true;
                    AudioEvent rev;
                    rev.type = SoundEventType::CustomSound;
                    rev.pos = player.pos;
                    rev.volume = 0.76f;
                    rev.pitch = 1.0f;
                    rev.is_player = true;
                    rev.team = static_cast<uint8_t>(player.team);
                    rev.primary_weapon_id = static_cast<uint16_t>(kit_pw);
                    rev.is_reload_empty = player.fp_ant_reload_empty;
                    if (player.weapon_idx == 1) rev.sound_name = "reload_mg";
                    else if (wdef.weapon_type == 2u) rev.sound_name = "reload_at";
                    else if (player.weapon_idx == 3) rev.sound_name = "reload_sniper";
                    else rev.sound_name = "reload";
                    out_audio.push_back(std::move(rev));
                }
            }

            if (player.active_slot == KitEquipSlot::Grenade && !player.swimming && !player.on_ladder && input.fire && !player.fire_prev) {
                throw_grenade_req = true;
            }

            // Throwable Fragmentation Grenade (`G` or slot `5`, disabled while swimming)
            if (!player.swimming && throw_grenade_req && player.grenades > 0u && player.grenade_cd <= 0.0f) {
                --player.grenades;
                player.grenade_cd = 0.65f;
                const float eye_h = player.eye_height;
                const Vec3 eye = player.pos + Vec3{ 0.0f, eye_h, 0.0f };
                const Vec3 aim_fwd = forward_from_yaw_pitch(player.yaw, player.pitch);
                const Vec3 aim_rgt = right_xz(player.yaw);

                const Vec3 desired_origin = eye + aim_fwd * 0.85f + aim_rgt * 0.18f;
                bool hit = false;
                float ht = 1.0f;
                Vec3 hn{ 0.0f, 1.0f, 0.0f };
                Vec3 spawn_origin = pv_clamp_spawn_origin_los(collider, eye, desired_origin, &hit, &ht, &hn);
                Vec3 spawn_vel = aim_fwd * 21.5f + Vec3{ 0.0f, 4.8f, 0.0f } + player.vel * 0.35f;
                if (hit) {
                    if (ht <= 0.02f) {
                        spawn_origin = eye + hn * 0.02f;
                    }
                    const float vn = dot(spawn_vel, hn);
                    if (vn < 0.0f) {
                        spawn_vel = (spawn_vel - hn * (1.35f * vn)) * 0.55f;
                    }
                }

                GrenadeSpawnReq gr;
                gr.origin = spawn_origin;
                gr.vel = spawn_vel;
                gr.team = static_cast<uint8_t>(player.team);
                gr.owner_is_player = true;
                if (kit_sel.tc_rules) {
                    const TcGadgetSpec& m67 = GetTcGadgetSpec(KitGadgetId::None);
                    if (!hit) gr.vel = aim_fwd * m67.speed_mps + Vec3{ 0.0f, m67.speed_up_mps, 0.0f } + player.vel * 0.35f;
                }
                out_grenades.push_back(gr);

                player.weapon_recoil = std::min(1.0f, player.weapon_recoil + 0.35f);
                player.fp_ant_action = 9u; // Throw
                player.fp_ant_action_dur = 0.55f;
                player.fp_ant_action_timer = 0.55f;
                player.fp_ant_fire_timer = 0.28f;
                {
                    AudioEvent ge;
                    ge.type = SoundEventType::GrenadeThrow;
                    ge.pos = gr.origin;
                    ge.volume = 0.82f;
                    ge.pitch = 0.94f + pv_next_f01(rng) * 0.12f;
                    ge.is_player = true;
                    ge.team = static_cast<uint8_t>(player.team);
                    out_audio.push_back(std::move(ge));
                }
                AudioEvent frag_radio;
                frag_radio.type = SoundEventType::RadioCallout;
                frag_radio.pos = player.pos;
                frag_radio.volume = 0.72f;
                frag_radio.team = static_cast<uint8_t>(player.team);
                frag_radio.sound_name = "radio_frag_out";
                frag_radio.is_radio = true;
                out_audio.push_back(std::move(frag_radio));
            }

            // Movement + Sprint 10 TC2 Parachute Physics + Sprint 23 True Water Wading/Swimming + Sprint 28 Solid Carrier Stairs & Boarding
            const float pre_veh_sup = std::max(sample_vehicle_roof_support_y(vehicles, player.pos.x, player.pos.z, player.pos.y, 0.55f),
                                               wrecks ? wrecks->SupportBelow(player.pos.x, player.pos.z, player.pos.y, 0.55f) : -1e30f);
            const float pre_sup = std::max(
                sample_player_foot_support_y(terrain, collider, player.pos.x, player.pos.z, player.pos.y, 1.15f),
                pre_veh_sup);
            const float water_y = terrain.WaterAt(player.pos.x, player.pos.z);
            const float pre_water_depth = (terrain.valid() && pre_sup < water_y)
                ? (water_y - pre_sup)
                : 0.0f;
            player.water_depth = pre_water_depth;
            const float pre_ground_y = (terrain.valid() && pre_water_depth >= 1.15f)
                ? water_y
                : pre_sup;
            const float pre_alt_agl = std::max(0.0f, player.pos.y - pre_ground_y);
            if (!player.swimming && pre_alt_agl > 0.25f) {
                player.grounded = false;
            }

            if (!player.grounded && !player.parachuting && !player.swimming) {
                player.can_deploy_parachute = (pre_alt_agl > 6.0f);
                if (input.jump && pre_alt_agl > 5.0f && player.vel.y < 4.5f) {
                    player.parachuting = true;
                    player.can_deploy_parachute = false;
                    player.parachute_yaw = player.yaw;
                    player.peak_fall_speed = 0.0f;

                    AudioEvent chute_ev;
                    chute_ev.type = SoundEventType::CustomSound;
                    chute_ev.pos = player.pos;
                    chute_ev.volume = 0.78f;
                    chute_ev.pitch = 1.0f;
                    chute_ev.is_player = true;
                    chute_ev.sound_name = "parachute";
                    out_audio.push_back(std::move(chute_ev));

                    push_killfeed(player, "PARACHUTE DEPLOYED");
                }
            } else {
                player.can_deploy_parachute = false;
            }

            const Vec3 fwd = forward_xz(player.yaw);
            const Vec3 rgt = right_xz(player.yaw);
            Vec3 move = fwd * input.move_forward + rgt * input.move_right;

            // Sprint 29: Smooth TC2 Ladder Climbing (USS Essex Carrier Fly-Bridge & map ladders!)
            bool handled_ladder_move = false;
            if (ladders && !ladders->empty()) {
                if (player.on_ladder &&
                    (player.active_ladder_idx < 0 ||
                     static_cast<size_t>(player.active_ladder_idx) >= ladders->size())) {
                    player.on_ladder = false;
                    player.active_ladder_idx = -1;
                }

                // Auto-engage when approaching within 0.95m XZ and Y in [bottom-0.5, top+0.45]
                if (!player.on_ladder && player.ladder_dismount_cd <= 0.0f && !player.parachuting) {
                    int32_t best_li = -1;
                    float best_d2 = 0.95f * 0.95f;
                    for (size_t li = 0; li < ladders->size(); ++li) {
                        const LadderZone& lz = (*ladders)[li];
                        if (player.pos.y < lz.bottom_pos.y - 0.50f || player.pos.y > lz.top_pos.y + 0.45f) {
                            continue;
                        }
                        const float span_y = std::max(0.25f, lz.top_pos.y - lz.bottom_pos.y);
                        const float u = clamp_val((player.pos.y - lz.bottom_pos.y) / span_y, 0.0f, 1.0f);
                        const Vec3 rung = lerp(lz.bottom_pos, lz.top_pos, u);
                        const float dx = rung.x - player.pos.x;
                        const float dz = rung.z - player.pos.z;
                        const float d2 = dx * dx + dz * dz;
                        if (d2 > best_d2) continue;

                        const float dist = std::sqrt(d2);
                        const bool pressing_fwd = (input.move_forward > 0.10f);
                        const bool toward_ladder = (dist < 0.35f) ||
                                                   ((fwd.x * dx + fwd.z * dz) > 0.25f * dist);
                        const bool stepping_down_top = (input.move_forward < -0.10f && player.pos.y >= lz.top_pos.y - 0.65f);
                        if ((pressing_fwd && toward_ladder) || stepping_down_top) {
                            best_d2 = d2;
                            best_li = static_cast<int32_t>(li);
                        }
                    }
                    if (best_li >= 0) {
                        player.on_ladder = true;
                        player.active_ladder_idx = best_li;
                        player.swimming = false;
                        player.prone = false;
                        player.crouched = false;
                        player.grounded = true;
                        player.parachuting = false;
                        player.can_deploy_parachute = false;
                        player.ads_active = false;
                        player.vel = {};
                    }
                }

                if (player.on_ladder && player.active_ladder_idx >= 0) {
                    const LadderZone& lz = (*ladders)[static_cast<size_t>(player.active_ladder_idx)];
                    const Vec3 face_n = normalize(Vec3{ lz.face_normal.x, 0.0f, lz.face_normal.z }, { 0.0f, 0.0f, 1.0f });
                    player.swimming = false;
                    player.prone = false;
                    player.crouched = false;
                    player.parachuting = false;
                    player.can_deploy_parachute = false;
                    player.ads_active = false;
                    player.ads_blend = 0.0f;
                    player.grounded = true;
                    player.vel = {};
                    player.peak_fall_speed = 0.0f;
                    handled_ladder_move = true;

                    if (input.jump) {
                        // Clean jump-off dismount away from ladder face
                        player.pos += face_n * 0.45f;
                        player.vel = face_n * 2.4f + Vec3{ 0.0f, 3.2f, 0.0f };
                        player.grounded = false;
                        player.on_ladder = false;
                        player.active_ladder_idx = -1;
                        player.ladder_dismount_cd = 0.35f;
                    } else {
                        const float next_y = player.pos.y + input.move_forward * 2.6f * dt;
                        if (next_y >= lz.top_pos.y && input.move_forward > 0.05f) {
                            // Smoothly step forward onto the upper fly-bridge deck!
                            Vec3 top_deck = lz.top_pos - face_n * 0.95f;
                            float deck_y = lz.top_pos.y;
                            if (collider && collider->SampleWalkableFootprint(top_deck.x, top_deck.z, lz.top_pos.y + 0.55f, 0.95f, 0.24f, deck_y)) {
                                top_deck.y = deck_y;
                            }
                            player.pos = top_deck;
                            player.vel = {};
                            player.grounded = true;
                            player.on_ladder = false;
                            player.active_ladder_idx = -1;
                            player.ladder_dismount_cd = 0.45f;
                        } else if (next_y <= lz.bottom_pos.y + 0.02f && input.move_forward < -0.05f) {
                            // Cleanly step off at ladder base!
                            Vec3 bot_deck = lz.bottom_pos + face_n * 0.72f;
                            float bot_y = lz.bottom_pos.y;
                            if (collider && collider->SampleWalkableFootprint(bot_deck.x, bot_deck.z, lz.bottom_pos.y + 0.45f, 0.95f, 0.24f, bot_y)) {
                                bot_deck.y = bot_y;
                            } else if (terrain.valid()) {
                                bot_deck.y = std::max(sample_terrain_exact(terrain, bot_deck.x, bot_deck.z), lz.bottom_pos.y);
                            }
                            player.pos = bot_deck;
                            player.vel = {};
                            player.grounded = true;
                            player.on_ladder = false;
                            player.active_ladder_idx = -1;
                            player.ladder_dismount_cd = 0.40f;
                        } else {
                            const float clamped_y = clamp_val(next_y, lz.bottom_pos.y, lz.top_pos.y + 0.15f);
                            const float span_y = std::max(0.25f, lz.top_pos.y - lz.bottom_pos.y);
                            const float u = clamp_val((clamped_y - lz.bottom_pos.y) / span_y, 0.0f, 1.0f);
                            const Vec3 rung = lerp(lz.bottom_pos, lz.top_pos, u);
                            player.pos = {
                                rung.x + face_n.x * 0.48f,
                                clamped_y,
                                rung.z + face_n.z * 0.48f
                            };
                        }
                    }
                }
            } else {
                player.on_ladder = false;
                player.active_ladder_idx = -1;
            }

            float post_hspd = 0.0f;
            if (!handled_ladder_move) {
            if (player.swimming && terrain.valid() && pre_water_depth >= 1.15f && player.pos.y <= water_y + 0.35f) {
                // Sprint 23+60: Authentic TC chest-deep swimming physics + buoyancy spring
                const float swim_spd = input.sprint ? 3.25f : 2.35f;
                if (length_sq(move) > 1e-4f) {
                    move = normalize(move);
                    player.vel.x = lerp(player.vel.x, move.x * swim_spd, saturate(dt * 6.5f));
                    player.vel.z = lerp(player.vel.z, move.z * swim_spd, saturate(dt * 6.5f));
                } else {
                    const float water_damp = std::exp(-4.8f * dt);
                    player.vel.x *= water_damp;
                    player.vel.z *= water_damp;
                }
                // Buoyancy spring holds chin/chest-deep IN the water so eyes sit at water_height + ~0.45m!
                const float target_swim_y = water_y - 1.20f + std::sin(time_sec * 2.5f) * 0.040f;
                const float depth_err = target_swim_y - player.pos.y;
                player.vel.y += (depth_err * 32.0f - player.vel.y * 8.5f) * dt;
                player.vel.y = clamp_val(player.vel.y, -8.0f, 8.0f);
                player.peak_fall_speed = 0.0f;
            } else if (player.parachuting) {
                // Sprint 10: Steerable TC2 parachute canopy glide (14.5 m/s horizontal, smooth -5.6 m/s descent!)
                player.parachute_yaw = player.yaw;
                player.peak_fall_speed = 0.0f;
                if (length_sq(move) > 1e-4f) {
                    move = normalize(move);
                    player.vel.x = lerp(player.vel.x, move.x * 14.5f, saturate(dt * 4.5f));
                    player.vel.z = lerp(player.vel.z, move.z * 14.5f, saturate(dt * 4.5f));
                } else {
                    const float glide_damp = std::exp(-2.8f * dt);
                    player.vel.x *= glide_damp;
                    player.vel.z *= glide_damp;
                }
                player.vel.y = lerp(player.vel.y, -5.6f, saturate(dt * 6.0f));
            } else {
                // Authentic Turncoat soldier movement speeds (Walk 4.25 m/s, Sprint 6.65 m/s, Crouch 2.45 m/s, Prone 1.35 m/s)
                float max_spd = player.prone ? 1.35f : (player.crouched ? 2.45f : (input.sprint && !player.ads_active ? 6.65f : 4.25f));
                if (player.ads_active) max_spd *= 0.62f;
                // Sprint 23: Shallow wading drag (0.12m < water_depth < 1.15m)
                if (pre_water_depth > 0.12f) {
                    max_spd *= lerp(1.0f, 0.58f, saturate(pre_water_depth / 1.15f));
                }
                if (length_sq(move) > 1e-4f) {
                    move = normalize(move);
                    player.vel.x = lerp(player.vel.x, move.x * max_spd, saturate(dt * 10.5f));
                    player.vel.z = lerp(player.vel.z, move.z * max_spd, saturate(dt * 10.5f));
                } else {
                    const float damp = std::exp(-10.5f * dt);
                    player.vel.x *= damp;
                    player.vel.z *= damp;
                }

                player.vault_cd = std::max(0.0f, player.vault_cd - dt);
                player.landing_dip = lerp(player.landing_dip, 0.0f, saturate(dt * 14.0f));

                if (input.jump && player.grounded) {
                    // Sprint 50: TC Low-Wall Vaulting / Mantling — if pressing [Space] while facing a low
                    // wall/cover ledge (0.55m..1.65m above feet) with clear landing space on top, smoothly hoist up!
                    bool vaulted = false;
                    if (collider && !collider->WalkableEmpty() && player.vault_cd <= 0.0f && !player.prone) {
                        const float vx = clamp_val(player.pos.x + fwd.x * 0.92f, -half_x, half_x);
                        const float vz = clamp_val(player.pos.z + fwd.z * 0.92f, -half_z, half_z);
                        float ledge_y = -1e30f;
                        if (collider->SampleWalkableFootprint(vx, vz, player.pos.y + 0.35f, 1.45f, 0.28f, ledge_y)) {
                            const float rise = ledge_y - player.pos.y;
                            const float ent_h_vault = player.crouched ? 1.25f : 1.72f;
                            if (rise >= 0.55f && rise <= 1.65f &&
                                !collider->HasOverheadCeiling(vx, vz, ledge_y + 0.15f, ent_h_vault + 0.10f) &&
                                !collider->HasOverheadCeiling(player.pos.x, player.pos.z, player.pos.y + 0.30f, rise + ent_h_vault + 0.10f)) {
                                player.pos.x = vx;
                                player.pos.z = vz;
                                player.pos.y = ledge_y + 0.04f;
                                player.vel.x = fwd.x * 4.2f;
                                player.vel.z = fwd.z * 4.2f;
                                player.vel.y = 1.6f;
                                player.crouched = false;
                                player.grounded = false;
                                player.peak_fall_speed = 0.0f;
                                player.vault_cd = 0.55f;
                                player.landing_dip = -0.09f; // Tactile hoist camera dip/lift
                                AudioEvent vev;
                                vev.type = SoundEventType::CustomSound;
                                vev.pos = player.pos;
                                vev.volume = 0.62f;
                                vev.pitch = 0.95f + pv_next_f01(rng) * 0.10f;
                                vev.is_player = true;
                                vev.sound_name = "vault_mantle";
                                out_audio.push_back(std::move(vev));
                                vaulted = true;
                            }
                        }
                    }
                    if (!vaulted) {
                        player.vel.y = 6.2f;
                        player.grounded = false;
                        player.peak_fall_speed = 0.0f;
                    }
                }
                player.vel.y -= 15.8f * dt;
                if (!player.grounded && player.vel.y < 0.0f) {
                    player.peak_fall_speed = std::max(player.peak_fall_speed, -player.vel.y);
                }
            }
            move_and_land(dt, input, terrain, collider, player, vehicles, rng, out_part, out_audio, fwd, rgt, half_x, half_z, post_hspd, wrecks, people);
            } // !handled_ladder_move

            // 1P Weapon Viewmodel Bob & Sprint 24 Tactical High-Ready <-> Combat Aim Blend
            const float hspd = handled_ladder_move ? std::abs(input.move_forward) * 2.6f : post_hspd;
            player.move_speed_norm = clamp_val(hspd / 6.65f, 0.0f, 1.0f);
            player.sprinting = !player.on_ladder && !player.swimming && !player.parachuting && !player.prone &&
                               !player.crouched && !player.ads_active && input.sprint && (hspd > 4.6f);
            if (!player.on_ladder && !player.swimming && !player.parachuting) {
                if (input.fire || input.alt_fire || player.ads_active) {
                    player.combat_ready_timer = 1.85f;
                } else {
                    player.combat_ready_timer = std::max(0.0f, player.combat_ready_timer - dt);
                }

                if (player.combat_ready_timer > 0.0f || player.ads_active || input.fire || input.alt_fire) {
                    player.weapon_ready_blend = lerp(player.weapon_ready_blend, 1.0f, saturate(dt * 14.0f));
                } else if (hspd > 0.6f) {
                    player.weapon_ready_blend = lerp(player.weapon_ready_blend, 0.0f, saturate(dt * 4.5f));
                } else {
                    player.weapon_ready_blend = lerp(player.weapon_ready_blend, 0.18f, saturate(dt * 4.0f));
                }
            } else {
                player.combat_ready_timer = 0.0f;
                player.weapon_ready_blend = lerp(player.weapon_ready_blend, 0.0f, saturate(dt * 8.0f));
            }

            if (player.grounded && hspd > 0.4f) {
                player.weapon_bob_phase += hspd * dt * 1.35f;
                if (player.weapon_bob_phase > 1000.0f) player.weapon_bob_phase -= 1000.0f;
                const float bob_amp = clamp_val(hspd / 6.65f, 0.0f, 1.0f) * (1.0f - 0.75f * player.ads_blend);
                player.weapon_bob = std::sin(player.weapon_bob_phase) * bob_amp;

                // Sprint 50+51+57+60: Full 8-Material TC Surface-Aware Stride Footsteps at authentic 1x human cadence!
                // Walk ~2.43 steps/s, Sprint ~3.24 steps/s, Crouch ~1.81 steps/s, Prone ~1.42 crawls/s!
                if (player.on_ladder && hspd > 0.4f) {
                    player.footstep_accum += hspd * dt;
                    if (player.footstep_accum >= 0.92f) {
                        player.footstep_accum = std::fmod(player.footstep_accum, 0.92f);
                        AudioEvent lev;
                        lev.type = SoundEventType::CustomSound;
                        lev.pos = player.pos;
                        lev.volume = 0.88f;
                        lev.pitch = 0.94f + pv_next_f01(rng) * 0.12f;
                        lev.is_player = true;
                        lev.sound_name = "step_ladder";
                        out_audio.push_back(std::move(lev));
                    }
                } else if (!player.swimming && !player.parachuting && player.prone && hspd > 0.35f) {
                    player.footstep_accum += hspd * dt;
                    if (player.footstep_accum >= 0.95f) {
                        player.footstep_accum = std::fmod(player.footstep_accum, 0.95f);
                        const uint8_t gmat = terrain.detect_ground_material(player.pos.x, player.pos.z, player.pos.y, player.water_depth);
                        AudioEvent cev;
                        cev.type = SoundEventType::CustomSound;
                        cev.pos = player.pos;
                        cev.volume = 0.94f;
                        cev.pitch = 0.94f + pv_next_f01(rng) * 0.12f;
                        cev.is_player = true;
                        cev.sound_name = "prone_crawl";
                        out_audio.push_back(std::move(cev));

                        AudioEvent ccloth;
                        ccloth.type = SoundEventType::CustomSound;
                        ccloth.pos = player.pos;
                        ccloth.volume = 0.72f;
                        ccloth.pitch = 0.94f + pv_next_f01(rng) * 0.12f;
                        ccloth.is_player = true;
                        ccloth.sound_name = "prone_cloth";
                        out_audio.push_back(std::move(ccloth));

                        AudioEvent mscrape;
                        mscrape.type = SoundEventType::CustomSound;
                        mscrape.pos = player.pos;
                        mscrape.volume = 0.74f;
                        mscrape.pitch = 0.88f + pv_next_f01(rng) * 0.12f;
                        mscrape.is_player = true;
                        mscrape.sound_name = ground_material_scuff_clip(gmat);
                        out_audio.push_back(std::move(mscrape));
                    }
                } else if (!player.swimming && !player.parachuting && !player.prone && hspd > 0.75f) {
                    const float stride_m = player.sprinting ? 2.05f : (player.crouched ? 1.35f : 1.75f);
                    player.footstep_accum += hspd * dt;
                    if (player.footstep_accum >= stride_m) {
                        player.footstep_accum = std::fmod(player.footstep_accum, stride_m);
                        const uint8_t gmat = terrain.detect_ground_material(player.pos.x, player.pos.z, player.pos.y, player.water_depth);
                        AudioEvent sev;
                        sev.type = SoundEventType::CustomSound;
                        sev.pos = player.pos;
                        sev.volume = player.sprinting ? 0.98f : (player.crouched ? 0.64f : 0.84f);
                        sev.pitch = (player.sprinting ? 1.02f : 0.95f) + pv_next_f01(rng) * 0.10f;
                        sev.is_player = true;
                        sev.sound_name = ground_material_step_clip(gmat, player.sprinting);
                        out_audio.push_back(std::move(sev));

                        // Layer Turncoat tactical vest / BDU gear movement rustle on walk & sprint!
                        AudioEvent gev;
                        gev.type = SoundEventType::CustomSound;
                        gev.pos = player.pos;
                        gev.volume = player.sprinting ? 0.58f : (player.crouched ? 0.34f : 0.44f);
                        gev.pitch = 0.94f + pv_next_f01(rng) * 0.12f;
                        gev.is_player = true;
                        gev.sound_name = player.sprinting ? "gear_sprint" : "gear_run";
                        out_audio.push_back(std::move(gev));
                    }
                }
            } else {
                player.weapon_bob *= std::exp(-10.0f * dt);
            }

            // M5b: Decay authentic TC weapon spread bloom & burst recoil counter after post-shot hold window
            {
                const bool p_moving = (player.move_speed_norm > 0.12f);
                const bool p_jumping = (!player.grounded && !player.swimming && !player.on_ladder && !player.parachuting);
                const auto& act_spec = (player.active_slot == KitEquipSlot::Sidearm) ? tc_sidearm_spec : tc_primary_spec;
                const TcEvaluatedSpreadResult cur_spread = EvalTcGunSpreadCone(
                    act_spec, kit_sel,
                    (player.ads_active || player.ads_blend > 0.5f),
                    player.crouched, player.prone, p_moving, p_jumping, player.sprinting,
                    player.laser_sight_enabled);
                player.weapon_bloom_hold_timer = std::max(0.0f, player.weapon_bloom_hold_timer - dt);
                if (player.weapon_bloom_hold_timer <= 0.0f) {
                    player.weapon_bloom_deg = std::max(
                        cur_spread.cone.min_angle_deg,
                        player.weapon_bloom_deg - cur_spread.cone.dec_per_sec_deg * dt);
                }
                player.weapon_bloom_deg = clamp_val(
                    player.weapon_bloom_deg,
                    cur_spread.cone.min_angle_deg,
                    cur_spread.cone.max_angle_deg);
                player.last_shot_spread_deg = player.weapon_bloom_deg;
                if (!input.fire && player.fire_cd <= 0.0f) {
                    player.burst_shot_count = 0u;
                }

                // Wave A R2: Smooth TC GunSwayData camera recoil chase (~28 Hz) & recovery
                player.recoil_cam_pitch = lerp(player.recoil_cam_pitch, player.recoil_target_pitch, saturate(dt * 28.0f));
                player.recoil_cam_yaw   = lerp(player.recoil_cam_yaw,   player.recoil_target_yaw,   saturate(dt * 28.0f));
                const float rec_dec = (player.active_slot == KitEquipSlot::Sidearm)
                    ? 18.0f
                    : cur_spread.recoil_decrease_factor;
                const bool rec_releasing = (!input.fire || player.weapon_bloom_hold_timer <= 0.0f);
                const float rec_rate = rec_releasing ? std::max(1.0f, rec_dec) : (std::max(1.0f, rec_dec) * 0.15f);
                const float rec_decay = std::exp(-rec_rate * dt);
                player.recoil_target_pitch *= rec_decay;
                player.recoil_target_yaw *= rec_decay;
                if (rec_releasing && player.burst_shot_count <= 1u) {
                    player.recoil_cam_pitch *= rec_decay;
                    player.recoil_cam_yaw *= rec_decay;
                }
                if (std::abs(player.recoil_target_pitch) < 1e-5f) player.recoil_target_pitch = 0.0f;
                if (std::abs(player.recoil_target_yaw) < 1e-5f) player.recoil_target_yaw = 0.0f;
                if (std::abs(player.recoil_cam_pitch) < 1e-5f && player.recoil_target_pitch == 0.0f) player.recoil_cam_pitch = 0.0f;
                if (std::abs(player.recoil_cam_yaw) < 1e-5f && player.recoil_target_yaw == 0.0f) player.recoil_cam_yaw = 0.0f;
            }

            // Empty gun and no magazine left: the trigger only clicks
            if (!player.swimming && !player.on_ladder && input.fire && !player.fire_prev && player.reload_timer <= 0.0f &&
                ((player.active_slot == KitEquipSlot::Primary && player.ammo[player.weapon_idx] <= 0) ||
                 (player.active_slot == KitEquipSlot::Sidearm && player.sidearm_ammo <= 0))) {
                push_handling_sound("weapon_dry_fire", 0.55f);
            }

            // Firing / Sidearm / Gadget Activation! (Disabled while swimming or climbing a ladder — hands on rungs!)
            if (!player.swimming && !player.on_ladder && (input.fire || stabs) && player.reload_timer <= 0.0f) {
                if (player.active_slot == KitEquipSlot::Primary && player.fire_cd <= 0.0f && player.ammo[player.weapon_idx] > 0) {
                    const bool p_moving = (player.move_speed_norm > 0.12f);
                    const bool p_jumping = (!player.grounded && !player.swimming && !player.on_ladder && !player.parachuting);
                    const TcEvaluatedSpreadResult sp_res = EvalTcGunSpreadCone(
                        tc_primary_spec, kit_sel,
                        (player.ads_active || player.ads_blend > 0.5f),
                        player.crouched, player.prone, p_moving, p_jumping, player.sprinting,
                        player.laser_sight_enabled);
                    const float eff_spread_deg = clamp_val(
                        std::max(sp_res.cone.min_angle_deg, player.weapon_bloom_deg),
                        sp_res.cone.min_angle_deg,
                        sp_res.cone.max_angle_deg);
                    player.last_shot_spread_deg = eff_spread_deg;

                    const float fsr_mult = (player.burst_shot_count == 0u) ? sp_res.first_shot_recoil_mult : 1.0f;
                    const float fb_recoil_mult = compute_fallback_recoil_mult(
                        kit_sel, player.crouched, player.prone,
                        sp_res.barrel_ebx_applied, sp_res.underbarrel_ebx_applied);
                    const float kick_p_deg = sp_res.recoil_pitch_deg * fsr_mult * fb_recoil_mult;
                    const float kick_y_deg = lerp(sp_res.recoil_yaw_min_deg, sp_res.recoil_yaw_max_deg, pv_next_f01(rng)) * fb_recoil_mult;
                    const float dp_rad = deg_to_rad(kick_p_deg);
                    const float dy_rad = deg_to_rad(kick_y_deg);
                    const float max_p_rad = deg_to_rad(sp_res.recoil_pitch_max_deg);
                    const float max_y_rad = deg_to_rad(sp_res.recoil_yaw_cap_deg);

                    player.fire_cd = wdef.fire_interval;
                    player.ammo[player.weapon_idx]--;
                    player.burst_shot_count++;
                    player.weapon_bloom_deg = std::min(sp_res.cone.max_angle_deg, eff_spread_deg + sp_res.cone.inc_per_shot_deg);
                    player.weapon_bloom_hold_timer = clamp_val(wdef.fire_interval * 1.25f, 0.08f, 0.30f);

                    player.fp_ant_fire_timer = 0.22f;
                    if (is_bolt_action_primary) {
                        player.fp_ant_action = 10u; // BoltAction
                        player.fp_ant_action_dur = 0.65f;
                        player.fp_ant_action_timer = 0.65f;
                        player.bolt_cue_sent = false;
                    }
                    const bool silenced_shot = attach_mods.suppressed || tc_shot.is_silenced;
                    player.muzzle_flash_timer = silenced_shot ? 0.025f : 0.06f;
                    player.recoil_target_pitch = clamp_val(player.recoil_target_pitch + dp_rad, -0.05f, max_p_rad);
                    player.recoil_target_yaw = clamp_val(player.recoil_target_yaw + dy_rad, -max_y_rad, max_y_rad);
                    // Sustained auto climb commits ~25% to base pitch while single taps/bursts recover cleanly
                    if (player.burst_shot_count > 1u) {
                        player.pitch = clamp_val(player.pitch + dp_rad * 0.25f, -1.42f, 1.42f);
                    }
                    player.weapon_recoil = std::min(1.0f, player.weapon_recoil + clamp_val(std::max(wdef.recoil_kick * 0.25f, dp_rad * 12.0f), 0.04f, 0.45f));
                    player.fired_suppressed_this_tick = silenced_shot;
                    player.fired_loud_this_tick = !silenced_shot;

                    const float eye_h = player.eye_height;
                    const Vec3 eye = player.pos + Vec3{ 0.0f, eye_h, 0.0f };
                    const float eff_yaw = wrap_angle(player.yaw + player.sniper_sway_yaw + player.recoil_cam_yaw);
                    const float eff_pitch = clamp_val(player.pitch + player.sniper_sway_pitch + player.recoil_cam_pitch, -1.42f, 1.42f);
                    const Vec3 aim_fwd = forward_from_yaw_pitch(eff_yaw, eff_pitch);
                    const Vec3 aim_rgt = right_xz(eff_yaw);
                    const Vec3 aim_up = normalize(cross(aim_fwd, aim_rgt));

                    const float spread_rad = deg_to_rad(eff_spread_deg);
                    const uint32_t n_pellets = (wdef.weapon_type == 2u) ? 1u : std::max<uint32_t>(1u, tc_shot.pellets_per_shot);
                    Vec3 muzzle = (wdef.weapon_type == 3u)
                        ? (eye - aim_up * 0.055f + aim_fwd * 0.9f)
                        : (eye + aim_fwd * 0.9f + aim_rgt * lerp(0.22f, 0.0f, player.ads_blend) - aim_up * lerp(0.14f, 0.04f, player.ads_blend));
                    {
                        bool mhit = false;
                        float mht = 1.0f;
                        Vec3 mhn{ 0.0f, 1.0f, 0.0f };
                        muzzle = pv_clamp_spawn_origin_los(collider, eye, muzzle, &mhit, &mht, &mhn);
                        if (mhit && mht <= 0.02f) {
                            muzzle = eye + mhn * 0.02f;
                        }
                    }
                    Vec3 first_shot_dir = aim_fwd;

                    for (uint32_t pel = 0u; pel < n_pellets; ++pel) {
                        const float ang = pv_next_f01(rng) * kTwoPi;
                        const float rad = std::sqrt(pv_next_f01(rng)) * spread_rad;
                        const Vec3 shot_dir = normalize(aim_fwd + aim_rgt * (std::cos(ang) * rad) + aim_up * (std::sin(ang) * rad));
                        if (pel == 0u) first_shot_dir = shot_dir;

                        ProjectileSpawnReq pr;
                        pr.origin = muzzle;
                        pr.vel = shot_dir * ((wdef.weapon_type == 2u) ? (wdef.muzzle_speed * attach_mods.muzzle_vel_mult) : tc_shot.muzzle_speed_mps);
                        pr.color = wdef.tracer_color;
                        const float p_start_dmg = (wdef.weapon_type == 2u)
                            ? wdef.damage
                            : ((wdef.weapon_type <= 1u && n_pellets <= 1u) ? wdef.damage : tc_shot.start_damage);
                        const float p_end_dmg = (wdef.weapon_type == 2u)
                            ? -1.0f
                            : (tc_shot.end_damage * (p_start_dmg / std::max(tc_shot.start_damage, 1.0f)));
                        pr.damage = p_start_dmg;
                        pr.start_damage = (wdef.weapon_type == 2u) ? -1.0f : p_start_dmg;
                        pr.end_damage = (wdef.weapon_type == 2u) ? -1.0f : p_end_dmg;
                        pr.falloff_start_m = tc_shot.falloff_start_m;
                        pr.falloff_end_m = tc_shot.falloff_end_m;
                        pr.drag_coeff = (wdef.weapon_type == 2u) ? 0.0f : tc_shot.drag_coeff;
                        pr.splash_radius = wdef.splash_radius;
                        pr.splash_impulse = wdef.splash_impulse;
                        pr.thickness = wdef.tracer_thickness;
                        pr.intensity = silenced_shot ? (wdef.tracer_intensity * 0.55f) : wdef.tracer_intensity;
                        pr.gravity = (wdef.weapon_type == 2u) ? 4.5f : tc_shot.gravity_mps2;
                        pr.max_life = (wdef.weapon_type == 2u) ? 4.5f : std::max(1.5f, tc_shot.time_to_live_s);
                        pr.team = static_cast<uint8_t>(player.team);
                        pr.weapon_type = wdef.weapon_type;
                        pr.owner_is_player = true;
                        if (kit_sel.tc_rules) pr.arm = { TcArmKind::Gun, static_cast<uint8_t>(kit_pw) };
                        out_proj.push_back(pr);
                    }
                    const Vec3 shot_dir = first_shot_dir;

                    const bool in_sniper_scope_fire = (wdef.weapon_type == 3u && player.ads_blend > 0.30f);
                    if (!in_sniper_scope_fire) {
                        const float ads_f = clamp_val(player.ads_blend, 0.0f, 1.0f);
                        const Vec3 flash_pos = (ads_f > 0.15f)
                            ? (eye + shot_dir * lerp(0.95f, 1.38f, ads_f)
                                   + aim_rgt * lerp(0.22f, 0.02f, ads_f)
                                   - aim_up  * lerp(0.14f, 0.18f, ads_f))
                            : muzzle;
                        ParticleSpawnReq mf;
                        mf.pos = flash_pos;
                        mf.vel = shot_dir * 4.5f;
                        mf.color = {
                            1.0f,
                            lerp(wdef.tracer_color.y, 0.54f, ads_f),
                            lerp(wdef.tracer_color.z, 0.14f, ads_f),
                            lerp(0.84f, 0.36f, ads_f) * (silenced_shot ? 0.35f : 1.0f)
                        };
                        const float hip_sz = (wdef.weapon_type == 2u) ? 0.90f : 0.36f;
                        const float ads_sz = (wdef.weapon_type == 2u) ? 0.28f : 0.12f;
                        mf.size = lerp(hip_sz, ads_sz, ads_f) * (silenced_shot ? 0.42f : 1.0f);
                        mf.life = lerp(0.052f, 0.030f, ads_f);
                        mf.type = ParticleType::MuzzleFlash;
                        mf.emissive = lerp(2.6f, 1.15f, ads_f) * attach_mods.muzzle_flash_mult;
                        out_part.push_back(mf);
                    }

                    if (silenced_shot) {
                        AudioEvent sae;
                        sae.type = SoundEventType::CustomSound;
                        sae.sound_name = (wdef.weapon_type == 3u) ? "sniper_suppressed" : "rifle_suppressed";
                        sae.pos = muzzle;
                        sae.volume = 0.62f;
                        sae.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                        sae.is_player = true;
                        sae.team = static_cast<uint8_t>(player.team);
                        sae.max_dist = 350.0f * attach_mods.sound_range_mult;
                        sae.primary_weapon_id = static_cast<uint16_t>(kit_pw);
                        sae.silenced = true;
                        sae.barrel = static_cast<uint8_t>(kit_sel.barrel);
                        out_audio.push_back(std::move(sae));
                    } else {
                        AudioEvent lae;
                        lae.type = wdef.sound;
                        lae.pos = muzzle;
                        lae.volume = 0.90f;
                        lae.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                        lae.is_player = true;
                        lae.team = static_cast<uint8_t>(player.team);
                        lae.primary_weapon_id = static_cast<uint16_t>(kit_pw);
                        lae.silenced = false;
                        lae.barrel = static_cast<uint8_t>(kit_sel.barrel);
                        out_audio.push_back(std::move(lae));
                    }

                    if (player.ammo[player.weapon_idx] <= 0 && player.reserve_ammo[player.weapon_idx] > 0) {
                        player.fp_ant_reload_empty = true;
                        player.fp_ant_action = 5u; // ReloadEmpty
                        player.fp_ant_action_dur = eff_reload;
                        player.fp_ant_action_timer = eff_reload;
                        player.ads_active = false;
                        player.reload_duration = eff_reload;
                        player.reload_timer = eff_reload;
                        player.reload_progress = 0.01f;
                        player.reload_short_cue_sent = false;
                        player.reload_long_cue_sent = false;
                    }
                } else if (player.active_slot == KitEquipSlot::Sidearm && player.fire_cd <= 0.0f && player.sidearm_ammo > 0) {
                    // Sprint 64 + M5b: Working M9 9mm Sidearm with TC EBX ballistics!
                    const bool p_moving = (player.move_speed_norm > 0.12f);
                    const bool p_jumping = (!player.grounded && !player.swimming && !player.on_ladder && !player.parachuting);
                    const KitLoadoutSelection bare_sel{};
                    const TcEvaluatedShotBallistics m9_ball = EvalTcShotBallistics(tc_sidearm_spec, bare_sel);
                    const TcEvaluatedSpreadResult m9_sp = EvalTcGunSpreadCone(
                        tc_sidearm_spec, bare_sel,
                        (player.ads_active || player.ads_blend > 0.5f),
                        player.crouched, player.prone, p_moving, p_jumping, player.sprinting, false);
                    const float eff_spread_deg = clamp_val(
                        std::max(m9_sp.cone.min_angle_deg, player.weapon_bloom_deg),
                        m9_sp.cone.min_angle_deg, m9_sp.cone.max_angle_deg);
                    player.last_shot_spread_deg = eff_spread_deg;

                    player.fire_cd = m9_ball.fire_interval_s;
                    player.sidearm_ammo--;
                    player.burst_shot_count++;
                    player.weapon_bloom_deg = std::min(m9_sp.cone.max_angle_deg, eff_spread_deg + m9_sp.cone.inc_per_shot_deg);
                    player.weapon_bloom_hold_timer = clamp_val(m9_ball.fire_interval_s * 1.25f, 0.08f, 0.30f);
                    player.fp_ant_fire_timer = 0.18f;
                    player.muzzle_flash_timer = 0.045f;
                    const float m9_fsr = (player.burst_shot_count <= 1u) ? m9_sp.first_shot_recoil_mult : 1.0f;
                    const float m9_dp = deg_to_rad(m9_sp.recoil_pitch_deg * m9_fsr);
                    const float m9_dy = deg_to_rad(lerp(m9_sp.recoil_yaw_min_deg, m9_sp.recoil_yaw_max_deg, pv_next_f01(rng)));
                    player.recoil_target_pitch = clamp_val(player.recoil_target_pitch + m9_dp, -0.05f, deg_to_rad(m9_sp.recoil_pitch_max_deg));
                    player.recoil_target_yaw = clamp_val(player.recoil_target_yaw + m9_dy, -deg_to_rad(m9_sp.recoil_yaw_cap_deg), deg_to_rad(m9_sp.recoil_yaw_cap_deg));
                    player.weapon_recoil = std::min(1.0f, player.weapon_recoil + clamp_val(std::max(m9_def.recoil_kick, m9_dp * 10.0f), 0.05f, 0.40f));
                    player.fired_loud_this_tick = true;

                    const Vec3 eye = player.pos + Vec3{ 0.0f, player.eye_height, 0.0f };
                    const float m9_eff_yaw = wrap_angle(player.yaw + player.recoil_cam_yaw);
                    const float m9_eff_pitch = clamp_val(player.pitch + player.recoil_cam_pitch, -1.42f, 1.42f);
                    const Vec3 aim_fwd = forward_from_yaw_pitch(m9_eff_yaw, m9_eff_pitch);
                    const Vec3 aim_rgt = right_xz(m9_eff_yaw);
                    const Vec3 aim_up = normalize(cross(aim_fwd, aim_rgt));
                    const float m9_spread_rad = deg_to_rad(eff_spread_deg);
                    const Vec3 shot_dir = normalize(aim_fwd + aim_rgt * (pv_rand_signed(rng) * m9_spread_rad) + aim_up * (pv_rand_signed(rng) * m9_spread_rad));
                    Vec3 muzzle = eye + shot_dir * 0.75f + aim_rgt * lerp(0.18f, 0.0f, player.ads_blend) - aim_up * lerp(0.12f, 0.04f, player.ads_blend);
                    {
                        bool mhit = false;
                        float mht = 1.0f;
                        Vec3 mhn{ 0.0f, 1.0f, 0.0f };
                        muzzle = pv_clamp_spawn_origin_los(collider, eye, muzzle, &mhit, &mht, &mhn);
                        if (mhit && mht <= 0.02f) {
                            muzzle = eye + mhn * 0.02f;
                        }
                    }

                    ProjectileSpawnReq pr;
                    pr.origin = muzzle;
                    pr.vel = shot_dir * m9_ball.muzzle_speed_mps;
                    pr.color = { 1.0f, 0.90f, 0.58f, 0.72f };
                    pr.damage = m9_ball.start_damage;
                    pr.start_damage = m9_ball.start_damage;
                    pr.end_damage = m9_ball.end_damage;
                    pr.falloff_start_m = m9_ball.falloff_start_m;
                    pr.falloff_end_m = m9_ball.falloff_end_m;
                    pr.drag_coeff = m9_ball.drag_coeff;
                    pr.thickness = 0.009f;
                    pr.intensity = 1.15f;
                    pr.gravity = m9_ball.gravity_mps2;
                    pr.max_life = std::max(1.5f, m9_ball.time_to_live_s);
                    pr.team = static_cast<uint8_t>(player.team);
                    pr.weapon_type = 0u;
                    pr.owner_is_player = true;
                    if (kit_sel.tc_rules) pr.arm = { TcArmKind::Sidearm, kit_sel.sidearm_id };
                    out_proj.push_back(pr);

                    ParticleSpawnReq mf;
                    mf.pos = muzzle;
                    mf.vel = shot_dir * 3.5f;
                    mf.color = { 1.0f, 0.78f, 0.35f, 0.75f };
                    mf.size = lerp(0.24f, 0.10f, player.ads_blend);
                    mf.life = 0.038f;
                    mf.type = ParticleType::MuzzleFlash;
                    mf.emissive = 1.9f;
                    out_part.push_back(mf);

                    AudioEvent pae;
                    pae.type = SoundEventType::CustomSound;
                    pae.sound_name = "pistol_m9";
                    pae.pos = muzzle;
                    pae.volume = 0.86f;
                    pae.pitch = 0.96f + pv_next_f01(rng) * 0.08f;
                    pae.is_player = true;
                    pae.team = static_cast<uint8_t>(player.team);
                    pae.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
                    out_audio.push_back(std::move(pae));

                    if (player.sidearm_ammo <= 0 && player.sidearm_reserve > 0) {
                        player.fp_ant_reload_empty = true;
                        player.fp_ant_action = 5u; // ReloadEmpty
                        player.fp_ant_action_dur = m9_def.reload_time;
                        player.fp_ant_action_timer = m9_def.reload_time;
                        player.ads_active = false;
                        player.reload_duration = m9_def.reload_time;
                        player.reload_timer = m9_def.reload_time;
                        player.reload_progress = 0.01f;
                        player.reload_short_cue_sent = false;
                        player.reload_long_cue_sent = false;
                    }
                } else if (holding_gadget && held_gadget_id != KitGadgetId::None) {
                    const uint8_t gslot_num = (player.active_slot == KitEquipSlot::Gadget1)
                        ? 1u : ((player.active_slot == KitEquipSlot::Gadget2) ? 2u : 3u);
                    int32_t& g_ammo = (gslot_num == 1u) ? player.gadget1_ammo
                        : ((gslot_num == 2u) ? player.gadget2_ammo : player.gadget3_ammo);
                    float& g_cd = (gslot_num == 1u) ? player.gadget1_cooldown
                        : ((gslot_num == 2u) ? player.gadget2_cooldown : player.gadget3_cooldown);
                    if (held_gadget_id == KitGadgetId::RepairTorch) {
                        if (g_ammo > 0) {
                            player.repair_torch_firing = true;
                            player.fp_ant_action = 7u; // FireLoop
                            player.fp_ant_action_dur = 0.25f;
                            player.fp_ant_action_timer = 0.15f;
                            player.fp_ant_fire_timer = 0.15f;
                            player.repair_recharge_accum -= 14.0f * dt;
                            if (player.repair_recharge_accum <= -1.0f) {
                                const int32_t drain = static_cast<int32_t>(-player.repair_recharge_accum);
                                player.repair_recharge_accum += static_cast<float>(drain);
                                g_ammo = std::max(0, g_ammo - drain);
                            }
                        }
                    } else if (g_cd <= 0.0f && player.fire_cd <= 0.0f && g_ammo > 0) {
                        player.pending_gadget_trigger = true;
                        player.pending_gadget_kind = held_gadget_id;
                        player.pending_gadget_slot = gslot_num;
                        player.fire_cd = (held_gadget_id == KitGadgetId::AtLauncher) ? 1.85f : 0.25f;
                        player.fp_ant_fire_timer = 0.28f;
                        if (held_gadget_id == KitGadgetId::Defibrillator) {
                            player.fp_ant_action = 8u; // FireCharge
                            player.fp_ant_action_dur = 0.45f;
                            player.fp_ant_action_timer = 0.45f;
                        } else if (held_gadget_id == KitGadgetId::C4Explosive || held_gadget_id == KitGadgetId::SmokeGrenade) {
                            player.fp_ant_action = 9u; // Throw
                            player.fp_ant_action_dur = 0.55f;
                            player.fp_ant_action_timer = 0.55f;
                        } else {
                            player.fp_ant_action = 6u; // Fire
                            player.fp_ant_action_dur = 0.45f;
                            player.fp_ant_action_timer = 0.45f;
                        }
                    }
                } else if (player.active_slot == KitEquipSlot::Knife && player.knife_swing_cd <= 0.0f && (stabs || !player.fire_prev)) {
                    player.knife_swing_cd = kKnifeSwingSec;
                    player.knife_strike_timer = kKnifeStrikeSec;
                    player.fire_cd = 0.55f;
                    player.fp_ant_action = 6u; // Melee slash
                    player.fp_ant_action_dur = kKnifeSwingSec;
                    player.fp_ant_action_timer = kKnifeSwingSec;

                    AudioEvent kev;
                    kev.type = SoundEventType::CustomSound;
                    kev.sound_name = "knife_slash";
                    kev.pos = player.pos + Vec3{ 0.0f, player.eye_height, 0.0f } + forward_from_yaw_pitch(player.yaw, player.pitch) * 0.65f;
                    kev.volume = 0.85f;
                    kev.is_player = true;
                    kev.team = static_cast<uint8_t>(player.team);
                    kev.gadget_id = static_cast<uint16_t>(KitGadgetId::Knife);
                    out_audio.push_back(std::move(kev));
                } else if (player.active_slot == KitEquipSlot::SpecialTool && player.fire_cd <= 0.0f && !player.fire_prev) {
                    player.fire_cd = 0.40f;
                    if (tool == KitToolKind::C4Detonator) {
                        player.pending_c4_detonate = true;
                        player.fp_ant_action = 6u; // thumb on the detonator
                        player.fp_ant_action_dur = 0.40f;
                        player.fp_ant_action_timer = 0.40f;
                    } else if (tool == KitToolKind::SquadPda) {
                        player.pending_squad_order = SquadOrderType::AttackFlag;
                    }
                }
            }
            if (player.active_slot == KitEquipSlot::SpecialTool && tool == KitToolKind::SquadPda &&
                input.alt_fire && !player.alt_fire_prev) {
                player.pending_squad_order = SquadOrderType::FollowMe;
            }
            player.fire_prev = input.fire;
            player.alt_fire_prev = input.alt_fire;
            } // TC2 soldier
        }
    }

    if (!all_vehicles) return;
    // Update idle / non-occupied vehicles (spinning rotors, wreck settling, nearest-vehicle prompt)
    player.nearest_vehicle_idx = -1;
    float nearest_d2 = 14.0f * 14.0f;
    for (size_t i = 0; i < vehicles.size(); ++i) {
        auto& v = vehicles[i];

        if (v.is_wreck) {
            v.rotor_rpm = 0.0f;
            v.turbo_active = false;
            v.player_occupied = false;
            if (v.broke_up) continue; // it goes where its heaviest piece goes
            const bool is_air_wreck = is_aircraft_kind(v.kind);
            const bool wreck_underwater = terrain.valid() && (v.pos.y < terrain.water_height);
            if (is_air_wreck && wreck_underwater) {
                // Sprint 43: Sunken jet/chopper wrecks drift smoothly down through water to the underwater seabed!
                v.vel.x *= std::exp(-3.0f * dt);
                v.vel.z *= std::exp(-3.0f * dt);
                v.vel.y = std::max(-4.8f, v.vel.y * std::exp(-1.5f * dt) - 5.2f * dt);
            } else {
                v.vel.x *= std::exp(-4.0f * dt);
                v.vel.z *= std::exp(-4.0f * dt);
                v.vel.y -= 20.0f * dt;
            }
            v.pos += v.vel * dt;
            const float wreck_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
            const float gy = is_air_wreck
                ? (wreck_sup + v.ground_offset_y * 0.45f + 0.02f)
                : (terrain.valid()
                    ? std::max(wreck_sup, terrain.water_height - 0.3f) + v.ground_offset_y + 0.02f
                    : (wreck_sup + v.ground_offset_y + 0.02f));
            if (v.pos.y <= gy) {
                v.pos.y = gy;
                v.vel.y = 0.0f;
                v.grounded = true;
            }
            continue;
        }

        if (is_rotorcraft_kind(v.kind)) {
            const float target_rpm = v.player_occupied
                ? (v.turbo_active ? 42.0f : 28.0f)
                : (v.ai_controlled ? 28.0f : 11.0f);
            v.rotor_rpm = lerp(v.rotor_rpm, target_rpm, saturate(dt * 3.0f));
            v.rotor_angle = std::fmod(v.rotor_angle + v.rotor_rpm * dt, kTwoPi);
        }

        if (!v.player_occupied) {
            v.flares_cd = std::max(0.0f, v.flares_cd - dt);
            v.veh_gun_bloom_hold = std::max(0.0f, v.veh_gun_bloom_hold - dt);
            if (v.veh_gun_bloom_hold <= 0.0f && v.veh_gun_bloom_deg > 0.0f) {
                const auto& pspec = assets::GetTcVehicleWeaponSpec(player_veh_primary_role(v, 0u));
                v.veh_gun_bloom_deg = std::max(pspec.disp_min_deg, v.veh_gun_bloom_deg - pspec.disp_dec_deg * dt);
            }
            v.ffb_recoil_kick *= std::exp(-14.0f * dt);
            v.ffb_jolt_timer = std::max(0.0f, v.ffb_jolt_timer - dt);
            step_vehicle_recoil(v, dt);
            v.lock_target_veh_id = -1;
            v.lock_target_name.clear();

            if (!v.ai_controlled) {
                v.turbo_active = false;
                v.turbo_energy = std::min(1.0f, v.turbo_energy + 0.25f * dt);
                if (v.kind == VehicleKind::Boat) {
                    // Sprint 17: Buoyant idle water bobbing for unoccupied Patrol Boats
                    v.vel.x *= std::exp(-2.2f * dt);
                    v.vel.z *= std::exp(-2.2f * dt);
                    v.vel.y = 0.0f;
                    v.pos.x = clamp_val(v.pos.x + v.vel.x * dt, -half_x, half_x);
                    v.pos.z = clamp_val(v.pos.z + v.vel.z * dt, -half_z, half_z);
                    const float wave_phase = time_sec * 2.6f + static_cast<float>(v.id) * 0.7f;
                    const float wave_y = terrain.water_height + 0.15f + std::sin(wave_phase) * 0.12f;
                    const float cur_th = terrain.valid() ? sample_terrain_exact(terrain, v.pos.x, v.pos.z) : (terrain.water_height - 2.0f);
                    v.pos.y = std::max(wave_y, cur_th + 0.15f);
                    v.grounded = false;
                    v.pitch = lerp(v.pitch, std::cos(wave_phase) * 0.045f, saturate(dt * 4.0f));
                    v.roll = lerp(v.roll, std::sin(time_sec * 1.9f + static_cast<float>(v.id)) * 0.035f, saturate(dt * 4.0f));
                } else {
                    const bool is_air_idle = is_aircraft_kind(v.kind);
                    const bool parked_still = v.grounded && !is_air_idle &&
                        (v.vel.x * v.vel.x + v.vel.z * v.vel.z < 1e-6f) && (std::abs(v.vel.y) < 1e-6f);
                    const uint32_t approx_tick = static_cast<uint32_t>(time_sec * 60.0f);
                    if (!parked_still || (((static_cast<uint32_t>(i) + approx_tick) & 15u) == 0u)) {
                        v.vel.x *= std::exp(-3.5f * dt);
                        v.vel.z *= std::exp(-3.5f * dt);
                        v.vel.y -= 18.0f * dt;
                        v.pos += v.vel * dt;
                        if (is_air_idle) {
                            apply_aircraft_water_submersion(v, terrain, dt, rng, out_part);
                        }
                        const float y_off = v.ground_offset_y + 0.02f;
                        const float idle_sup = sample_support_y(terrain, collider, v.pos.x, v.pos.z, v.pos.y - v.ground_offset_y, 2.2f);
                        const float gy = is_air_idle
                            ? (idle_sup + y_off)
                            : (terrain.valid()
                                ? std::max(idle_sup, terrain.water_height) + y_off
                                : (idle_sup + y_off));
                        if (v.pos.y <= gy) {
                            v.pos.y = gy;
                            v.vel.y = 0.0f;
                            v.grounded = true;
                        }
                        v.pitch = lerp(v.pitch, is_fixed_wing_kind(v.kind) ? 0.04f : 0.0f, saturate(dt * 4.0f));
                        v.roll = lerp(v.roll, 0.0f, saturate(dt * 4.0f));
                        if (v.use_basis) {
                            v.init_basis_from_yaw_pitch(v.yaw, v.pitch, v.roll);
                        }
                    }
                }
            }

            if (player.in_vehicle_idx < 0 && !player.free_cam && player.player_alive && !player.menu_bg_mode) {
                const float d2 = distance_sq(player.pos, v.pos);
                if (d2 < nearest_d2) {
                    nearest_d2 = d2;
                    player.nearest_vehicle_idx = static_cast<int32_t>(i);
                }
            }
        }
    }

    // M5a F11/F12: Update mechanical bone articulation parameters across ALL vehicles (wheels, steer, barrel recoil, control surfaces, gear, VTOL & wreck droop)
    for (VehicleEntity& v : vehicles) {
        if (!v.articulation_init) {
            v.prev_yaw_for_steer = v.yaw;
            v.prev_pos_for_wheel = v.pos;
            v.articulation_init = true;
            v.gear_deploy_01 = is_fixed_wing_kind(v.kind) ? (v.grounded ? 1.0f : 0.0f) : 1.0f;
            continue;
        }
        const Vec3 dpos = v.pos - v.prev_pos_for_wheel;
        v.prev_pos_for_wheel = v.pos;
        const Vec3 fwd = v.use_basis ? v.basis_fwd : forward_xz(v.yaw);
        const float fwd_dist = dot(dpos, fwd);
        const float dyaw = wrap_angle(v.yaw - v.prev_yaw_for_steer);
        v.prev_yaw_for_steer = v.yaw;

        if (v.is_wreck) {
            v.barrel_recoil = 0.0f;
            v.turret_pitch = lerp(v.turret_pitch, -0.18f, saturate(dt * 2.0f));
            v.rotor_rpm = lerp(v.rotor_rpm, 0.0f, saturate(dt * 2.2f));
            v.suspension_heave = lerp(v.suspension_heave, -0.12f, saturate(dt * 2.2f));
            v.control_aileron = lerp(v.control_aileron, -0.18f, saturate(dt * 2.0f));
            v.control_elevator = lerp(v.control_elevator, -0.22f, saturate(dt * 2.0f));
            v.control_rudder = lerp(v.control_rudder, 0.0f, saturate(dt * 2.0f));
            continue;
        }

        const float wheel_r = (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA) ? 0.38f : 0.48f;
        v.wheel_roll_angle = wrap_angle(v.wheel_roll_angle + fwd_dist / wheel_r);
        const float target_steer = (std::fabs(fwd_dist) > 0.0005f || std::fabs(dyaw) > 0.0005f)
            ? clamp_val((dyaw / std::max(dt, 1e-4f)) * (fwd_dist >= -0.002f ? 0.34f : -0.34f), -0.45f, 0.45f)
            : 0.0f;
        v.steer_angle = lerp(v.steer_angle, target_steer, saturate(dt * 10.0f));

        v.barrel_recoil = std::max(0.0f, v.barrel_recoil - dt * 2.8f);
        if ((v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA) && v.ffb_recoil_kick > 0.45f) {
            v.barrel_recoil = std::max(v.barrel_recoil, clamp_val(v.ffb_recoil_kick, 0.0f, 1.0f));
        }

        const float hp_frac = clamp_val(v.hp / std::max(1.0f, v.max_hp), 0.0f, 1.0f);
        const float dmg_sag = (hp_frac < 0.45f) ? -0.06f * (1.0f - hp_frac / 0.45f) : 0.0f;
        const float target_heave = clamp_val(-v.vel.y * 0.022f, -0.14f, 0.14f) + dmg_sag;
        v.suspension_heave = lerp(v.suspension_heave, target_heave, saturate(dt * 12.0f));

        if (is_fixed_wing_kind(v.kind)) {
            const float target_ail = clamp_val(v.roll * 0.55f, -0.42f, 0.42f);
            const float target_elv = clamp_val(-v.pitch * 0.65f, -0.38f, 0.38f);
            const float target_rud = clamp_val((dyaw / std::max(dt, 1e-4f)) * 0.28f, -0.35f, 0.35f);
            v.control_aileron  = lerp(v.control_aileron,  target_ail, saturate(dt * 8.0f));
            v.control_elevator = lerp(v.control_elevator, target_elv, saturate(dt * 8.0f));
            v.control_rudder   = lerp(v.control_rudder,   target_rud, saturate(dt * 8.0f));

            const float surf_y = terrain.valid() ? std::max(sample_terrain_exact(terrain, v.pos.x, v.pos.z), terrain.water_height) : 0.0f;
            const float agl = v.pos.y - surf_y;
            const float want_gear = (v.grounded || (agl < 22.0f && v.airspeed < 62.0f)) ? 1.0f : 0.0f;
            v.gear_deploy_01 = lerp(v.gear_deploy_01, want_gear, saturate(dt * 0.9f));

            const float want_hover = (!v.grounded && v.airspeed < 34.0f) ? clamp_val(1.0f - (v.airspeed - 12.0f) / 22.0f, 0.0f, 1.0f) : 0.0f;
            v.hover_nozzle_01 = lerp(v.hover_nozzle_01, want_hover, saturate(dt * 1.4f));
        }
    }
}

namespace {

// TC maps: somebody who is not on the field looks over the shoulder of another soldier, or stands at the level's own camera.
bool watch_camera(const PlayerState& player, const StaticCollider* collider, Vec3& cam_pos, Vec3& cam_target, float& fov_deg) {
    using Watch = TcPlayerState::Watch;
    const TcPlayerState& b = player.tc;
    if (b.watch == Watch::None) return false;
    fov_deg = b.watch == Watch::Remote ? b.watch_fov : 70.0f;
    if (b.watch == Watch::View || b.watch == Watch::Remote) {
        cam_pos = b.watch_at;
        cam_target = cam_pos + b.watch_dir * 10.0f;
        return true;
    }
    // Distance, height and turn of the chase cameras in characters/soldiers/mpsoldier
    const bool killer = b.watch == Watch::Killer;
    const float away = killer ? 2.5f : 3.0f, up = deg_to_rad(killer ? 5.0f : 15.0f), turn = deg_to_rad(killer ? 15.0f : 0.0f);
    cam_target = b.watch_at + Vec3{ 0.0f, b.watch_eye - (killer ? 0.2f : 0.1f), 0.0f };
    const Vec3 back = forward_xz(b.watch_yaw + turn) * -std::cos(up) + Vec3{ 0.0f, std::sin(up), 0.0f };
    cam_pos = cam_target + back * away;
    Vec3 hit_p{}, hit_n{};
    if (collider && collider->RaycastSegment(cam_target, cam_pos + back * 0.2f, hit_p, hit_n)) {
        cam_pos = cam_target + back * std::max(0.3f, dot(hit_p - cam_target, back) - 0.2f);
    }
    return true;
}

} // namespace

void compute_camera_matrices(
    const PlayerState& player,
    const std::vector<VehicleEntity>& vehicles,
    const TerrainData& terrain,
    const Vec3& battlefront_center,
    float time_sec,
    RenderFrameData& out_frame,
    const StaticCollider* collider,
    const Mat4* look)
{
    out_frame.active_cockpit_mesh_id = -1;
    out_frame.active_cockpit_transform = Mat4::identity();
    out_frame.flir_mode = 0u;
    out_frame.sight_glass = {};
    out_frame.has_held_screen = false;
    out_frame.exposure_area = 1.0f;
    out_frame.tv_missile_cam = false;
    out_frame.player_downed_3p = false;
    out_frame.player_downed_pos = {};
    out_frame.player_downed_yaw = 0.0f;
    out_frame.player_downed_fall_prog = 1.0f;
    out_frame.player_downed_team = out_frame.player_uniform != 0u ? out_frame.player_uniform : UniformOf(player.team);
    out_frame.player_downed_kit = static_cast<uint8_t>(player.tc.gear_team != 0u ? player.tc.wears : player.kit);
    out_frame.player_downed_camo = player.soldier_camo;
    out_frame.player_downed_palette_count = 0u;
    out_frame.player_downed_variant = -1;
    out_frame.player_downed_has_weapon = false;
    out_frame.player_ads_muzzle_light = false;
    out_frame.player_ads_muzzle_light_pos = {};
    out_frame.outside = {};

    Vec3 cam_pos = player.pos + Vec3{ 0.0f, 1.68f, 0.0f };
    Vec3 cam_target = cam_pos + forward_from_yaw_pitch(player.yaw, player.pitch) * 10.0f;
    Vec3 cam_up_hint = { 0.0f, 1.0f, 0.0f };
    // The neck bends the head up and down first, then the clip of the hands turns and moves it with the body
    const auto move_head = [&](float yaw, float pitch) {
        const Vec3 ahead = forward_xz(yaw), side = right_xz(yaw);
        const auto to_world = [&](const Vec3& v) { return side * v.x + Vec3{ 0.0f, v.y, 0.0f } + ahead * v.z; };
        const float c = std::cos(pitch), s = std::sin(pitch);
        cam_pos += to_world(look->translation_part());
        cam_target = cam_pos + to_world(look->transform_dir({ 0.0f, s, c })) * 10.0f;
        cam_up_hint = normalize(to_world(look->transform_dir({ 0.0f, c, -s })), { 0.0f, 1.0f, 0.0f });
    };
    float fov_deg = 72.0f;

    if (player.menu_bg_mode) {
        if (watch_camera(player, collider, cam_pos, cam_target, fov_deg)) {
            // The deploy screen lies over it
        } else if (collider && collider->OnTcMap()) {
            const TcPlace& place = collider->Place();
            const float orbit = time_sec * 0.08f;
            const float cx = place.flight.x + std::sin(orbit) * place.flight_x;
            const float cz = place.flight.z + std::cos(orbit) * place.flight_z;
            const float ground_y = !place.flight_over_ground ? 0.0f : terrain.valid()
                ? std::max(sample_terrain_exact(terrain, cx, cz), terrain.water_height)
                : 70.0f;
            cam_pos = { cx, ground_y + place.flight.y, cz };
            if (place.flight_over_ground && !collider->Empty()) {
                Vec3 probe = cam_pos;
                if (collider->ResolveCircleXZ(probe, 1.2f, 2.0f)) {
                    cam_pos.x = probe.x;
                    cam_pos.z = probe.z;
                    if (terrain.valid()) {
                        cam_pos.y = std::max(sample_terrain_exact(terrain, cam_pos.x, cam_pos.z), terrain.water_height) + place.flight.y;
                    }
                }
            }
            cam_target = place.flight_look;
            fov_deg = 62.0f;
        } else {
            const float orbit = time_sec * 0.09f;
            const float dist = 175.0f;
            const float cx = battlefront_center.x + std::cos(orbit) * dist;
            const float cz = battlefront_center.z + std::sin(orbit) * dist;
            const float ground_y = terrain.valid()
                ? std::max(sample_terrain_exact(terrain, cx, cz), terrain.water_height)
                : 0.0f;
            cam_pos = { cx, ground_y + 68.0f, cz };
            cam_target = battlefront_center + Vec3{ 0.0f, 5.0f, 0.0f };
            fov_deg = 64.0f;
        }
    } else if (player.camera_preset == 1) {
        const float orbit = 0.35f + std::sin(time_sec * 0.12f) * 0.18f;
        const float dist = 165.0f;
        const float cx = battlefront_center.x + std::cos(orbit) * dist;
        const float cz = battlefront_center.z + std::sin(orbit) * dist;
        const float ground_y = terrain.valid()
            ? std::max(sample_terrain_exact(terrain, cx, cz), terrain.water_height)
            : 0.0f;
        cam_pos = { cx, ground_y + 72.0f, cz };
        if (collider && !collider->Empty()) {
            Vec3 probe = cam_pos;
            if (collider->ResolveCircleXZ(probe, 1.2f, 2.0f)) {
                cam_pos.y += 28.0f;
            }
        }
        cam_target = battlefront_center + Vec3{ 0.0f, 6.0f, 0.0f };
        fov_deg = 65.0f;
    } else if (player.camera_preset == 2) {
        if (!vehicles.empty()) {
            const auto& aw = vehicles[0];
            const Vec3 aw_focus = aw.pos + Vec3{ 0.0f, 1.8f, 0.0f };
            const Vec3 base_fwd = forward_xz(aw.yaw);
            const Vec3 base_rgt = right_xz(aw.yaw);
            const float gx0 = aw.pos.x - base_fwd.x * 16.0f + base_rgt.x * 5.0f;
            const float gz0 = aw.pos.z - base_fwd.z * 16.0f + base_rgt.z * 5.0f;
            const float gy0 = terrain.valid()
                ? std::max(sample_terrain_exact(terrain, gx0, gz0), terrain.water_height) + 2.5f
                : 4.0f;
            cam_pos = { gx0, std::max(gy0, aw.pos.y + 6.5f), gz0 };
            if (collider && !collider->Empty()) {
                const Vec3 tgt_approx = lerp(aw_focus, battlefront_center, 0.25f);
                auto preset2_ok = [&](const Vec3& cp) -> bool {
                    if (collider && !collider->Empty()) {
                        Vec3 pr = cp;
                        if (collider->ResolveCircleXZ(pr, 1.0f, 1.8f)) return false;
                        if (!collider->HasLineOfSight(cp, aw_focus)) return false;
                        const Vec3 dir = normalize(tgt_approx - cp, { 0.0f, 0.0f, 1.0f });
                        if (!collider->HasLineOfSight(cp, cp + dir * 3.5f)) return false;
                    }
                    return true;
                };
                if (!preset2_ok(cam_pos)) {
                    bool picked = false;
                    for (int ai = 0; ai < 12 && !picked; ++ai) {
                        const float ang = aw.yaw + kPi + static_cast<float>(ai) * (kTwoPi / 12.0f);
                        const float cx = aw.pos.x + std::sin(ang) * 16.0f;
                        const float cz = aw.pos.z + std::cos(ang) * 16.0f;
                        const float gy = terrain.valid()
                            ? std::max(sample_terrain_exact(terrain, cx, cz), terrain.water_height) + 3.0f
                            : 4.0f;
                        const Vec3 cand{ cx, std::max(gy, aw.pos.y + 6.5f), cz };
                        if (preset2_ok(cand)) {
                            cam_pos = cand;
                            picked = true;
                        }
                    }
                    if (!picked && terrain.valid()) {
                        cam_pos.y = std::max(cam_pos.y, sample_terrain_exact(terrain, cam_pos.x, cam_pos.z) + 18.0f);
                    }
                }
            }
            cam_target = lerp(aw_focus, battlefront_center, 0.25f);
            fov_deg = 70.0f;
        } else {
            cam_pos = battlefront_center + Vec3{ -45.0f, 18.0f, -45.0f };
            cam_target = battlefront_center + Vec3{ 0.0f, 3.0f, 0.0f };
        }
    } else if (player.free_cam) {
        cam_pos = player.freecam_pos;
        cam_target = cam_pos + forward_from_yaw_pitch(player.freecam_yaw, player.freecam_pitch) * 10.0f;
        fov_deg = 74.0f;
    } else if (!player.player_alive) {
        // Sprint 29: 3rd-Person Over-Body Kill/Medic-Revive Camera!
        // Smoothly rises above & behind your fallen soldier body looking down across YOUR body
        // in the lower foreground AND pointing directly toward your killer in the mid/background
        // while you grey out waiting for a friendly AI Medic to revive you (or Space to skip)!
        const float t = std::max(0.0f, player.death_fall_timer);
        const Vec3 dpos = (length_sq(player.death_pos) > 1e-4f) ? player.death_pos : player.pos;
        Vec3 body_pos = dpos;
        if (!player.death_body_airborne) {
            float ground_y = player.death_ground_y;
            if (std::abs(ground_y - dpos.y) > 4.0f || ground_y == 0.0f) {
                ground_y = terrain.valid()
                    ? std::max(sample_terrain_exact(terrain, dpos.x, dpos.z), terrain.water_height - 0.15f)
                    : dpos.y;
                if (dpos.y > ground_y + 1.5f) {
                    ground_y = dpos.y; // Elevated deck fallback (e.g. carrier flight deck / bridge)
                }
            }
            body_pos = { dpos.x, ground_y, dpos.z };
        }

        // Emit downed 3rd-person player TC soldier body so you see YOURSELF falling backwards,
        // flipping over from prone, or getting shoved/tumbled by nearby explosions!
        out_frame.player_downed_3p = true;
        out_frame.player_downed_pos = body_pos;
        out_frame.player_downed_yaw = player.death_yaw;
        out_frame.player_downed_fall_prog = player.death_body_airborne
            ? clamp_val(0.45f + t * 0.45f, 0.45f, 1.0f)
            : clamp_val(t / 0.65f, 0.0f, 1.0f);
        out_frame.player_downed_team = out_frame.player_uniform != 0u ? out_frame.player_uniform : UniformOf(player.team);
        out_frame.player_downed_kit = static_cast<uint8_t>(player.tc.gear_team != 0u ? player.tc.wears : player.kit);
        out_frame.player_downed_death_mode = player.death_dir_mode;
        out_frame.player_downed_was_prone = player.death_was_prone;
        out_frame.player_downed_side_neg = player.death_side_neg;
        out_frame.player_downed_ragdoll_pitch = player.death_ragdoll_angle;
        out_frame.player_downed_ragdoll_roll = player.death_ragdoll_roll;

        const Vec3 fallback_fwd = forward_xz(player.death_yaw);
        const Vec3 killer_ref = player.killer_pos_valid
            ? player.killer_pos
            : (body_pos + fallback_fwd * 20.0f);
        const Vec3 to_killer = normalize(
            Vec3{ killer_ref.x - body_pos.x, 0.0f, killer_ref.z - body_pos.z },
            fallback_fwd);
        const Vec3 right_of_killer = normalize(
            Vec3{ to_killer.z, 0.0f, -to_killer.x },
            right_xz(player.death_yaw));

        // Smooth cubic ease-out rise over 0.0..0.55s to 3rd-person vantage above & behind body
        // (pulls back slightly wider while tumbling/falling through air from an exploding aircraft!)
        const float rise_u = saturate(t / 0.55f);
        const float inv_u = 1.0f - rise_u;
        const float rise_ease = 1.0f - inv_u * inv_u * inv_u;
        const Vec3 start_cam = body_pos + Vec3{ 0.0f, clamp_val(player.death_start_eye_h, 0.70f, 1.75f), 0.0f };
        const float cam_back = player.death_body_airborne ? 5.6f : 3.85f;
        const float cam_up   = player.death_body_airborne ? 3.2f : 2.65f;
        const Vec3 full_cam = body_pos - to_killer * cam_back + right_of_killer * 0.55f + Vec3{ 0.0f, cam_up, 0.0f };
        Vec3 desired_cam = lerp(start_cam, full_cam, rise_ease);

        // Raycast-clamp cleanly against static walls & terrain so camera never clips indoors or underground
        const Vec3 body_anchor = body_pos + Vec3{ 0.0f, 0.85f, 0.0f };
        if (collider && (!collider->Empty() || !collider->WalkableEmpty())) {
            Vec3 hit_p{}, hit_n{};
            if (collider->RaycastSegment(body_anchor, desired_cam, hit_p, hit_n)) {
                const Vec3 pull_dir = normalize(body_anchor - desired_cam, to_killer);
                desired_cam = hit_p + pull_dir * 0.35f + hit_n * 0.15f;
            }
        }
        if (terrain.valid()) {
            const float body_terr = sample_terrain_exact(terrain, body_pos.x, body_pos.z);
            if (body_pos.y >= body_terr - 1.2f) {
                const float cam_terr = std::max(sample_terrain_exact(terrain, desired_cam.x, desired_cam.z), terrain.water_height);
                if (desired_cam.y < cam_terr + 0.55f) {
                    desired_cam.y = cam_terr + 0.55f;
                }
            }
        }
        cam_pos = desired_cam;

        // Frame BOTH your fallen soldier in the lower foreground AND your killer in the mid/background!
        const Vec3 body_focus = body_pos + Vec3{ 0.0f, 0.25f, 0.0f };
        const Vec3 killer_focus = killer_ref + Vec3{ 0.0f, 1.15f, 0.0f };
        const Vec3 to_kf = killer_focus - body_focus;
        const float kf_dist = length(to_kf);
        const Vec3 framed_killer = (kf_dist > 28.0f)
            ? (body_focus + (to_kf / kf_dist) * 28.0f)
            : killer_focus;
        cam_target = lerp(body_focus, framed_killer, 0.34f);
        if (player.tc.move) {
            // The body stays in the picture, also when it has slid down the stairs
            constexpr float kMost = 0.38f;
            const Vec3 to_body = normalize(body_focus - cam_pos), to_target = normalize(cam_target - cam_pos);
            const float apart = std::acos(clamp_val(dot(to_body, to_target), -1.0f, 1.0f));
            if (apart > kMost) cam_target = cam_pos + normalize(lerp(to_body, to_target, kMost / apart), to_body) * 10.0f;
        }
        // Sprint 56: Subtle TC directional death-collapse camera roll during 0.0..0.75s (levels cleanly for killer cam!)
        const float death_tilt_env = (t < 0.75f) ? std::sin(clamp_val(t / 0.75f, 0.0f, 1.0f) * 3.14159f) : 0.0f;
        const float tilt_mag = (player.death_was_prone || player.death_dir_mode == kDeathModeExplosiveRagdoll) ? 0.24f : 0.14f;
        const float tilt_sign = player.death_side_neg ? -1.0f : 1.0f;
        cam_up_hint = normalize(Vec3{ 0.0f, 1.0f, 0.0f } + right_of_killer * (tilt_sign * tilt_mag * death_tilt_env),
                                { 0.0f, 1.0f, 0.0f });
        fov_deg = 66.0f;
        if (watch_camera(player, collider, cam_pos, cam_target, fov_deg)) cam_up_hint = { 0.0f, 1.0f, 0.0f };
    } else if (player.in_vehicle_idx >= 0 && player.in_vehicle_idx < static_cast<int32_t>(vehicles.size())) {
        const auto& v = vehicles[static_cast<size_t>(player.in_vehicle_idx)];
        const bool is_jet = (is_fixed_wing_kind(v.kind) && v.use_basis);
        const bool is_heli = is_rotorcraft_kind(v.kind);
        const bool is_tank = (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA);

        out_frame.flir_mode = player.flir_mode;

        if (player.seat_view) {
            cam_pos = player.seat_eye;
            cam_target = cam_pos + forward_from_yaw_pitch(player.yaw, player.pitch) * 60.0f;
            cam_up_hint = { 0.0f, 1.0f, 0.0f };
            fov_deg = kTcFovDeg + player.more_view;
        } else if (player.tv_active) {
            // Sprint 13: Live Wire-Guided TV-Missile Nose Seeker Camera!
            const Vec3 tv_fwd = normalize(forward_from_yaw_pitch(player.tv_yaw, player.tv_pitch), { 0.0f, 0.0f, 1.0f });
            cam_pos = player.tv_pos;
            cam_target = cam_pos + tv_fwd * 40.0f;
            cam_up_hint = { 0.0f, 1.0f, 0.0f };
            fov_deg = 52.0f;
            out_frame.tv_missile_cam = true;
            out_frame.active_cockpit_mesh_id = -1;
        } else if (is_heli && player.vehicle_seat == 1u) {
            // Sprint 13: Stabilized Apache/StealthHeli [F2] Belly Gunner TADS Optics Camera!
            const Vec3 gunner_fwd = normalize(forward_from_yaw_pitch(player.gunner_yaw, player.gunner_pitch), forward_xz(v.yaw));
            cam_pos = compute_chopper_turret_pos(v);
            cam_target = cam_pos + gunner_fwd * 60.0f;
            cam_up_hint = { 0.0f, 1.0f, 0.0f };
            fov_deg = 44.0f;
            out_frame.active_cockpit_mesh_id = -1;
        } else if ((player.vehicle_cam_mode == 0u && !player.vehicle_third_person && player.vehicle_seat == 0u && !player.tv_active && v.cockpit_mesh_id >= 0) ||
                   (player.vehicle_cam_mode == 1u && (is_heli || is_jet) && player.vehicle_seat == 0u && !player.tv_active)) {
            // Sprint 13 + Sprint 35:
            //   Mode 0: Real 3D 1P Interior Cockpit Camera WITH 3D Dash!
            //   Mode 1: Aircraft 1P Virtual HUD Camera WITHOUT Dash (clean windscreen eye + full roll/pitch + POV hat look!)
            const Mat4 v_xform = v.compute_transform();
            const bool is_virtual_hud = (player.vehicle_cam_mode == 1u);
            if (is_virtual_hud) {
                out_frame.active_cockpit_mesh_id = -1;
                cam_pos = v_xform.transform_point(v.cockpit_cam_offset + Vec3{ 0.0f, 0.08f, 0.45f });
            } else {
                out_frame.active_cockpit_mesh_id = v.cockpit_mesh_id;
                out_frame.active_cockpit_transform = v_xform;
                cam_pos = v_xform.transform_point(v.cockpit_cam_offset);
            }

            Vec3 b_rgt{ 1.0f, 0.0f, 0.0f };
            Vec3 b_up{ 0.0f, 1.0f, 0.0f };
            Vec3 b_fwd{ 0.0f, 0.0f, 1.0f };
            if (v.use_basis) {
                b_rgt = normalize(v.basis_right, { 1.0f, 0.0f, 0.0f });
                b_up  = normalize(v.basis_up, { 0.0f, 1.0f, 0.0f });
                b_fwd = normalize(v.basis_fwd, { 0.0f, 0.0f, 1.0f });
            } else {
                const Mat4 rot = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
                b_rgt = normalize(rot.right_axis(), right_xz(v.yaw));
                b_up  = normalize(rot.up_axis(), { 0.0f, 1.0f, 0.0f });
                b_fwd = normalize(rot.forward_axis(), forward_xz(v.yaw));
            }

            const bool is_ground_cockpit = !is_aircraft_kind(v.kind);
            const float hy = is_ground_cockpit
                ? clamp_val(wrap_angle(player.yaw - v.yaw), -2.25f, 2.25f)
                : player.hat_look_yaw;
            const float hp = is_ground_cockpit
                ? clamp_val(player.pitch, -0.45f, 0.65f)
                : player.hat_look_pitch;
            const float cy = std::cos(hy), sy = std::sin(hy);
            const float cp = std::cos(hp), sp = std::sin(hp);
            const Vec3 look_fwd = normalize(
                b_fwd * (cy * cp) + b_rgt * (sy * cp) + b_up * sp,
                b_fwd);
            cam_target = cam_pos + look_fwd * 60.0f;
            cam_up_hint = b_up;
            fov_deg = is_virtual_hud ? (v.turbo_active ? 86.0f : 78.0f) : (v.turbo_active ? 84.0f : 76.0f);
        } else if (is_jet) {
            // Sprint 7+8+35: True 6-DOF Fighter Jet Camera + Close/Wide Follow Cameras!
            const float hy = player.hat_look_yaw;
            const float hp = player.hat_look_pitch;
            const float cy = std::cos(hy), sy = std::sin(hy);
            const float cp = std::cos(hp), sp = std::sin(hp);

            if (player.vehicle_third_person) {
                const bool is_wide = (player.vehicle_cam_mode == 3u);
                const Vec3 cam_fwd_ref = (player.joy_active && v.chase_cam_init)
                    ? normalize(v.chase_cam_fwd, v.basis_fwd)
                    : v.basis_fwd;
                Vec3 up_ref = normalize(v.chase_cam_up, v.basis_up);
                Vec3 cam_rgt_ref = cross(up_ref, cam_fwd_ref);
                if (length_sq(cam_rgt_ref) < 1e-6f) {
                    cam_rgt_ref = v.basis_right;
                }
                cam_rgt_ref = normalize(cam_rgt_ref, v.basis_right);
                up_ref = normalize(cross(cam_fwd_ref, cam_rgt_ref), v.basis_up);

                const Vec3 look_fwd = normalize(
                    cam_fwd_ref * (cy * cp) + cam_rgt_ref * (sy * cp) + up_ref * sp,
                    cam_fwd_ref);
                const float back_dist = is_wide ? (v.turbo_active ? 26.5f : 23.0f) : (v.turbo_active ? 18.0f : 15.5f);
                const float up_dist   = is_wide ? 5.4f : 3.6f;
                cam_pos = v.pos - cam_fwd_ref * back_dist + up_ref * up_dist;
                if (terrain.valid()) {
                    const float cam_floor = (v.pos.y < terrain.water_height)
                        ? sample_terrain_exact(terrain, cam_pos.x, cam_pos.z)
                        : std::max(sample_terrain_exact(terrain, cam_pos.x, cam_pos.z), terrain.water_height);
                    const float min_cam_y = cam_floor + 1.4f;
                    if (cam_pos.y < min_cam_y) cam_pos.y = min_cam_y;
                }
                cam_target = v.pos + look_fwd * 45.0f + up_ref * 1.2f;
                cam_up_hint = up_ref;
                fov_deg = is_wide ? (v.turbo_active ? 86.0f : 78.0f) : (v.turbo_active ? 88.0f : 78.0f);
            } else {
                // 1P Jet Cockpit Camera: true rolling cockpit looking straight down boresight!
                const Vec3 look_fwd = normalize(
                    v.basis_fwd * (cy * cp) + v.basis_right * (sy * cp) + v.basis_up * sp,
                    v.basis_fwd);
                cam_pos = v.pos + v.basis_fwd * 4.0f + v.basis_up * 1.45f;
                cam_target = cam_pos + look_fwd * 60.0f;
                cam_up_hint = v.basis_up;
                fov_deg = v.turbo_active ? 86.0f : 78.0f;
            }
        } else if (is_heli && player.joy_active) {
            // Sprint 8+35+39: True 6-DOF Orthonormal 1P Cockpit & Close/Wide Follow Cameras (gimbal-lock-free 90/180 deg!)
            Vec3 heli_rgt = right_xz(v.yaw);
            Vec3 heli_up{ 0.0f, 1.0f, 0.0f };
            Vec3 heli_fwd = forward_xz(v.yaw);
            if (v.use_basis) {
                heli_rgt = normalize(v.basis_right, heli_rgt);
                heli_up  = normalize(v.basis_up, { 0.0f, 1.0f, 0.0f });
                heli_fwd = normalize(v.basis_fwd, heli_fwd);
            } else {
                const Mat4 heli_rot = Mat4::rotation_yaw_pitch_roll(v.yaw, -v.pitch, v.roll);
                heli_rgt = normalize(heli_rot.right_axis(), heli_rgt);
                heli_up  = normalize(heli_rot.up_axis(), { 0.0f, 1.0f, 0.0f });
                heli_fwd = normalize(heli_rot.forward_axis(), heli_fwd);
            }

            const float hy = player.hat_look_yaw;
            const float hp = player.hat_look_pitch;
            const float cy = std::cos(hy), sy = std::sin(hy);
            const float cp = std::cos(hp), sp = std::sin(hp);

            if (player.vehicle_third_person) {
                const bool is_wide = (player.vehicle_cam_mode == 3u);
                const Vec3 cam_fwd_ref = v.chase_cam_init ? normalize(v.chase_cam_fwd, heli_fwd) : heli_fwd;
                Vec3 up_ref = v.chase_cam_init ? normalize(v.chase_cam_up, heli_up) : heli_up;
                Vec3 cam_rgt_ref = cross(up_ref, cam_fwd_ref);
                if (length_sq(cam_rgt_ref) < 1e-6f) {
                    cam_rgt_ref = heli_rgt;
                }
                cam_rgt_ref = normalize(cam_rgt_ref, heli_rgt);
                up_ref = normalize(cross(cam_fwd_ref, cam_rgt_ref), heli_up);

                const Vec3 look_fwd = normalize(
                    cam_fwd_ref * (cy * cp) + cam_rgt_ref * (sy * cp) + up_ref * sp,
                    cam_fwd_ref);
                const float back_dist = is_wide ? (v.turbo_active ? 24.5f : 21.5f) : (v.turbo_active ? 15.5f : 13.5f);
                const float up_dist   = is_wide ? 6.2f : 3.8f;
                cam_pos = v.pos - cam_fwd_ref * back_dist + up_ref * up_dist;
                if (terrain.valid()) {
                    const float cam_floor = ((is_heli || is_jet) && v.pos.y < terrain.water_height)
                        ? sample_terrain_exact(terrain, cam_pos.x, cam_pos.z)
                        : std::max(sample_terrain_exact(terrain, cam_pos.x, cam_pos.z), terrain.water_height);
                    const float min_cam_y = cam_floor + 1.2f;
                    if (cam_pos.y < min_cam_y) cam_pos.y = min_cam_y;
                }
                cam_target = v.pos + look_fwd * 42.0f + up_ref * 1.4f;
                cam_up_hint = up_ref;
                fov_deg = is_wide ? (v.turbo_active ? 84.0f : 76.0f) : (v.turbo_active ? 86.0f : 76.0f);
            } else {
                // True Rolling 1P Chopper Cockpit: horizon genuinely tilts & pitches across the windscreen!
                const Vec3 look_dir = normalize(
                    heli_fwd * (cy * cp) + heli_rgt * (sy * cp) + heli_up * sp,
                    heli_fwd);
                cam_pos = v.pos + heli_fwd * 2.4f + heli_up * 1.45f;
                cam_target = cam_pos + look_dir * 60.0f;
                cam_up_hint = heli_up;
                fov_deg = v.turbo_active ? 86.0f : 76.0f;
            }
        } else if (player.vehicle_third_person) {
            // Smooth 3P Follow Camera (Close Mode 2 vs Wide Mode 3)
            const bool is_wide = (player.vehicle_cam_mode == 3u);
            const float back_dist = is_heli
                ? (is_wide ? (v.turbo_active ? 24.5f : 21.5f) : (v.turbo_active ? 15.5f : 13.5f))
                : (is_wide ? (v.turbo_active ? 14.5f : 12.0f) : (v.turbo_active ? 10.5f : 8.5f));
            const float up_dist = is_heli
                ? (is_wide ? 6.2f : 3.8f)
                : (is_wide ? 4.8f : 3.4f);
            const float base_yaw = is_heli ? (v.yaw + player.hat_look_yaw) : player.yaw;
            const float base_pitch = is_heli ? clamp_val(player.pitch * 0.65f + player.hat_look_pitch, -0.85f, 0.75f) : (player.pitch * 0.65f);
            const Vec3 look_dir = forward_from_yaw_pitch(base_yaw, base_pitch);
            cam_pos = v.pos - look_dir * back_dist + Vec3{ 0.0f, up_dist, 0.0f };
            if (terrain.valid()) {
                const float cam_floor = ((is_heli || is_jet) && v.pos.y < terrain.water_height)
                    ? sample_terrain_exact(terrain, cam_pos.x, cam_pos.z)
                    : std::max(sample_terrain_exact(terrain, cam_pos.x, cam_pos.z), terrain.water_height);
                const float min_cam_y = cam_floor + 1.2f;
                if (cam_pos.y < min_cam_y) cam_pos.y = min_cam_y;
            }
            cam_target = v.pos + look_dir * 22.0f + Vec3{ 0.0f, 1.5f, 0.0f };
            fov_deg = v.turbo_active ? 86.0f : 76.0f;
        } else {
            // Sprint 3+7: Crisp 1P Cockpit / Hood / Gunner Camera (`C` toggle + POV Hat look!)
            if (is_heli) {
                const Vec3 fwd = forward_xz(v.yaw);
                const Vec3 look_dir = forward_from_yaw_pitch(v.yaw + player.hat_look_yaw, clamp_val(player.pitch - 0.04f + player.hat_look_pitch, -0.95f, 0.85f));
                cam_pos = v.pos + fwd * 2.4f + Vec3{ 0.0f, 1.45f, 0.0f };
                cam_target = cam_pos + look_dir * 40.0f;
                fov_deg = v.turbo_active ? 86.0f : 76.0f;
            } else if (is_tank) {
                // Unobstructed 1P Gunner Sight / Coaxial Scope aligned cleanly with turret yaw & pitch!
                const Vec3 look_dir = forward_from_yaw_pitch(v.turret_yaw, v.turret_pitch);
                const Vec3 turret_world = v.compute_transform().transform_point(v.turret_offset);
                cam_pos = turret_world + Vec3{ 0.0f, 0.92f, 0.0f } + look_dir * 1.45f;
                cam_target = cam_pos + look_dir * 60.0f;
                fov_deg = 54.0f;
            } else {
                const Vec3 vfwd = forward_xz(v.yaw);
                const Vec3 look_dir = forward_from_yaw_pitch(player.yaw, player.pitch);
                cam_pos = v.pos + Vec3{ 0.0f, 1.58f, 0.0f } + vfwd * 0.55f;
                cam_target = cam_pos + look_dir * 35.0f;
                fov_deg = v.turbo_active ? 84.0f : 74.0f;
            }
        }
    } else if (player.tc.move && player.tc.watch == TcPlayerState::Watch::View && watch_camera(player, collider, cam_pos, cam_target, fov_deg)) {
        // After the round
    } else if (player.tc.move && player.tc.watch == TcPlayerState::Watch::Remote && watch_camera(player, collider, cam_pos, cam_target, fov_deg)) {
        // Through a gadget steered from afar: there stands the soldier with the tablet
        out_frame.player_downed_3p = player.tc.watch_self;
        out_frame.player_downed_pos = player.pos;
        out_frame.player_downed_yaw = player.yaw;
        if (look) move_head(std::atan2(player.tc.watch_dir.x, player.tc.watch_dir.z), std::asin(clamp_val(player.tc.watch_dir.y, -1.0f, 1.0f)));
    } else if (player.parachuting && !player.tc.move) { // on TC maps one looks through one's own eyes
        // Sprint 10: 3P Parachute Camera — shows BOTH the open TC2 3D parachute canopy overhead AND the island turncoat beneath!
        const Vec3 fwd_xz = forward_xz(player.yaw);
        cam_pos = player.pos - fwd_xz * 6.5f + Vec3{ 0.0f, 3.2f, 0.0f };
        if (terrain.valid()) {
            const float min_cam_y = std::max(sample_terrain_exact(terrain, cam_pos.x, cam_pos.z), terrain.water_height) + 1.0f;
            if (cam_pos.y < min_cam_y) cam_pos.y = min_cam_y;
        }
        cam_target = player.pos + fwd_xz * 12.0f + Vec3{ 0.0f, 1.5f, 0.0f };
        fov_deg = 78.0f;
    } else {
        const bool tc = player.tc.move != nullptr;
        const float eye_h = std::max(tc ? 0.25f : 0.42f, player.eye_height + player.landing_dip), steepest = tc ? 1.5f : 1.42f;
        const float eff_yaw = wrap_angle(player.yaw + player.sniper_sway_yaw + player.recoil_cam_yaw);
        const float eff_pitch = clamp_val(player.pitch + player.sniper_sway_pitch + player.recoil_cam_pitch + player.hit_punch_pitch, -steepest, steepest);
        cam_pos = player.pos + Vec3{ 0.0f, eye_h, 0.0f };
        const Vec3 look_fwd = forward_from_yaw_pitch(eff_yaw, eff_pitch);
        cam_target = cam_pos + look_fwd * 10.0f;
        if (look) move_head(eff_yaw, eff_pitch);
        if (std::abs(player.hit_punch_roll) > 1e-4f) {
            const Vec3 r_base = right_xz(eff_yaw);
            const Vec3 u_base = normalize(cross(look_fwd, r_base), { 0.0f, 1.0f, 0.0f });
            const float cr = std::cos(player.hit_punch_roll);
            const float sr = std::sin(player.hit_punch_roll);
            cam_up_hint = normalize(u_base * cr + r_base * sr, { 0.0f, 1.0f, 0.0f });
        }
        const PlayerWeaponDef& wdef = get_player_weapon_def(player.weapon_idx);
        float target_ads_fov = wdef.ads_fov_deg;
        if (player.active_slot == KitEquipSlot::Sidearm) {
            target_ads_fov = GetM9SidearmDef().ads_fov_deg;
        } else if (player.active_slot == KitEquipSlot::TacticalGear) {
            target_ads_fov = kBinocularFovDeg;
        } else if (player.active_slot == KitEquipSlot::Primary) {
            const KitLoadoutSelection sel = SanitizeKitLoadout(player.kit, player.loadout.for_kit(player.kit));
            const TcSightView& sight = SightViewFor(sel, player.kit, static_cast<uint8_t>(player.team));
            if (sel.tc_rules && sight.fov_deg > 0.0f) {
                target_ads_fov = sight.fov_deg;
                out_frame.exposure_area = lerp(1.0f, sight.exposure_area, player.ads_blend);
            } else if (sel.optic != OpticAttachment::IronSights) {
                target_ads_fov = ComputeAttachmentModifiers(player.kit, sel).ads_fov_deg;
            }
        }
        if (player.loadout.for_kit(player.kit).tc_rules && player.active_slot != KitEquipSlot::Primary) {
            const KitLoadoutSelection sel = SanitizeKitLoadout(player.kit, player.loadout.for_kit(player.kit));
            const uint8_t team = static_cast<uint8_t>(player.team);
            const TcSightView* const sight = player.active_slot == KitEquipSlot::Sidearm ? &SightViewFor(sel, player.kit, team, true)
                                            : player.active_slot == KitEquipSlot::Gadget1 ? &GadgetSightView(sel.gadget1, team)
                                            : player.active_slot == KitEquipSlot::Gadget2 ? &GadgetSightView(sel.gadget2, team)
                                            : player.active_slot == KitEquipSlot::Gadget3 ? &GadgetSightView(sel.gadget3, team)
                                                                                          : nullptr;
            if (sight && sight->fov_deg > 0.0f && (sight->from_game || player.active_slot == KitEquipSlot::Sidearm)) {
                target_ads_fov = sight->fov_deg;
                out_frame.exposure_area = lerp(1.0f, sight->exposure_area, player.ads_blend);
            }
        }
        fov_deg = lerp((tc ? kTcFovDeg : 74.0f) + (player.outside.on ? 0.0f : player.more_view), target_ads_fov, player.ads_blend);
        if (const float g = player.tc.goggles; g > 0.0f) fov_deg = lerp(fov_deg, 42.0f, g * g * (3.0f - 2.0f * g)); // a little closer
        if (const OutsideView& o = player.outside; o.on) {
            cam_pos = o.cam;
            cam_target = cam_pos + o.look * 10.0f;
            out_frame.player_downed_3p = true;
            out_frame.player_downed_pos = player.pos;
            out_frame.player_downed_yaw = player.yaw;
            out_frame.outside = { true, o.circle01, o.eye, o.dir, o.aim };
        }
    }

    if (player.only_vehicle != -2 && player.in_vehicle_idx >= 0 && player.vehicle_third_person && !player.seat_view && collider && !collider->Empty() &&
        !is_aircraft_kind(vehicles[static_cast<size_t>(player.in_vehicle_idx)].kind)) { // not from behind a wall
        const Vec3 from = vehicles[static_cast<size_t>(player.in_vehicle_idx)].pos + Vec3{ 0.0f, 2.2f, 0.0f }, back = cam_pos - from;
        float k = 1.0f;
        while (k > 0.2f && !collider->HasLineOfSight(from, from + back * std::min(1.0f, k + 0.04f))) k -= 0.05f;
        if (k < 1.0f) cam_pos = from + back * k;
    }
    if (player.only_vehicle != -2 && player.in_vehicle_idx >= 0 && !player.vehicle_third_person && !player.seat_view) cam_pos += player.seat_lift;
    if (player.in_vehicle_idx >= 0 && player.seat_zoom > 1.0f) fov_deg = rad_to_deg(2.0f * std::atan(std::tan(0.5f * deg_to_rad(fov_deg)) / player.seat_zoom));

    // TC maps: a takedown with the knife has the eyes of whoever is in it, until some time after the victim is dead
    const bool in_scene = player.tc.move && player.tc.scene_view > 0.0f && !player.menu_bg_mode && !player.free_cam;
    if (in_scene) {
        const float k = player.tc.scene_view;
        const Vec3 dir = normalize(lerp(normalize(cam_target - cam_pos, player.tc.scene_dir), player.tc.scene_dir, k), player.tc.scene_dir);
        cam_up_hint = normalize(lerp(cam_up_hint, player.tc.scene_up, k), player.tc.scene_up);
        cam_pos = lerp(cam_pos, player.tc.scene_eye, k);
        cam_target = cam_pos + dir * 10.0f;
        fov_deg = lerp(fov_deg, kTcFovDeg + player.more_view, k);
    }

    Vec3 fwd = normalize(cam_target - cam_pos, { 0.0f, 0.0f, 1.0f });
    Vec3 rgt = cross(cam_up_hint, fwd);
    if (length_sq(rgt) < 1e-6f) {
        const Vec3 alt = (std::abs(fwd.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
        rgt = cross(alt, fwd);
    }
    rgt = normalize(rgt, { 1.0f, 0.0f, 0.0f });
    Vec3 up = normalize(cross(fwd, rgt), { 0.0f, 1.0f, 0.0f });

    // Wave A R2: Apply smooth TC vehicle/air weapon camera recoil kick
    if (!player.menu_bg_mode && !player.free_cam && player.player_alive &&
        player.in_vehicle_idx >= 0 && player.in_vehicle_idx < static_cast<int32_t>(vehicles.size())) {
        const auto& rv = vehicles[static_cast<size_t>(player.in_vehicle_idx)];
        const float rec_scale = player.vehicle_third_person ? 0.45f : 1.0f;
        const float r_p = rv.recoil_cam_pitch * rec_scale;
        const float r_y = rv.recoil_cam_yaw * rec_scale;
        if (std::abs(r_p) > 1e-5f || std::abs(r_y) > 1e-5f) {
            fwd = normalize(fwd + up * r_p + rgt * r_y, fwd);
            rgt = normalize(cross(up, fwd), rgt);
            up  = normalize(cross(fwd, rgt), up);
            cam_target = cam_pos + fwd * 30.0f;
        }
    }

    // Sprint 34: Apply subtle spring-damped speed-of-sound blast shockwave micro-camera thump
    if (!player.menu_bg_mode &&
        (std::abs(player.shockwave_thump_pitch) > 1e-5f || std::abs(player.shockwave_thump_roll) > 1e-5f)) {
        if (std::abs(player.shockwave_thump_pitch) > 1e-5f) {
            const float cp = std::cos(player.shockwave_thump_pitch);
            const float sp = std::sin(player.shockwave_thump_pitch);
            const Vec3 new_fwd = normalize(fwd * cp + up * sp, fwd);
            up = normalize(cross(new_fwd, rgt), up);
            fwd = new_fwd;
        }
        if (std::abs(player.shockwave_thump_roll) > 1e-5f) {
            const float cr = std::cos(player.shockwave_thump_roll);
            const float sr = std::sin(player.shockwave_thump_roll);
            const Vec3 new_up = normalize(up * cr + rgt * sr, up);
            rgt = normalize(cross(new_up, fwd), rgt);
            up = normalize(cross(fwd, rgt), new_up);
        }
        cam_target = cam_pos + fwd * 10.0f;
    }

    if (const Vec3& s = player.tc.shake; !player.menu_bg_mode && (s.x != 0.0f || s.y != 0.0f || s.z != 0.0f)) {
        fwd = normalize(fwd + up * std::tan(s.x) + rgt * std::tan(s.y), fwd);
        rgt = normalize(cross(up, fwd), rgt);
        up = normalize(cross(fwd, rgt), up);
        up = normalize(up * std::cos(s.z) + rgt * std::sin(s.z), up);
        rgt = normalize(cross(up, fwd), rgt);
        cam_target = cam_pos + fwd * 10.0f;
    }

    // In a takedown the arms are part of the world, some of it closer than the usual near plane
    const float near_z = in_scene ? 0.05f : out_frame.outside.on ? 0.1f : ((player.in_vehicle_idx < 0 && player.swimming) ? 0.08f : 0.25f);
    const float far_z = 3500.0f;
    const Mat4 view = Mat4::look_at_lh(cam_pos, cam_target, up);
    const Mat4 proj = Mat4::perspective_lh(deg_to_rad(fov_deg), player.aspect_ratio, near_z, far_z);

    out_frame.camera_view = view;
    out_frame.camera_proj = proj;
    out_frame.camera_view_proj = view * proj;
    out_frame.camera_pos = cam_pos;
    out_frame.camera_fwd = fwd;
    out_frame.camera_right = rgt;
    out_frame.camera_up = up;
    out_frame.camera_fov_deg = fov_deg;
    out_frame.near_plane = near_z;
    out_frame.far_plane = far_z;

    // Sprint 29: Forward ADS/on-foot muzzle illumination light (warm illumination on walls & enemies ahead, zero scope whiteout!)
    const bool ads_light_on = player.player_alive && !player.free_cam && !player.menu_bg_mode &&
                              player.in_vehicle_idx < 0 && player.muzzle_flash_timer > 0.001f;
    out_frame.player_ads_muzzle_light = ads_light_on;
    if (ads_light_on) {
        out_frame.player_ads_muzzle_light_pos = out_frame.outside.on ? out_frame.outside.eye + out_frame.outside.dir * 1.6f
            : out_frame.camera_pos + out_frame.camera_fwd * 2.4f - out_frame.camera_up * 0.12f;
    }
}

void trigger_shockwave_camera_thump(PlayerState& player, const Vec3& blast_origin, float strength) {
    if (player.menu_bg_mode) return;
    const float s = clamp_val(strength, 0.0f, 1.0f);
    if (s <= 0.001f) return;

    const float amp = s * 0.022f; // Subtle crisp micro-thump (<= 0.022 rad = 1.26 deg, never nauseating!)
    const Vec3 ref_pos = player.free_cam ? player.freecam_pos : (player.pos + Vec3{ 0.0f, player.eye_height, 0.0f });
    const Vec3 to_blast = blast_origin - ref_pos;
    const Vec3 rgt = (length_sq(player.cam_right) > 0.25f)
        ? normalize(player.cam_right, right_xz(player.yaw))
        : right_xz(player.free_cam ? player.freecam_yaw : player.yaw);
    const float lat = dot(normalize(Vec3{ to_blast.x, 0.0f, to_blast.z }, { 0.0f, 0.0f, 1.0f }), rgt);
    const float roll_sign = (std::abs(lat) > 0.10f) ? (lat >= 0.0f ? -1.0f : 1.0f) : 1.0f;

    player.shockwave_thump_pitch = clamp_val(player.shockwave_thump_pitch + amp * 0.58f, -0.026f, 0.026f);
    player.shockwave_thump_vel_pitch = clamp_val(player.shockwave_thump_vel_pitch + amp * 11.5f, -0.58f, 0.58f);
    player.shockwave_thump_roll = clamp_val(player.shockwave_thump_roll + roll_sign * amp * 0.44f, -0.022f, 0.022f);
    player.shockwave_thump_vel_roll = clamp_val(player.shockwave_thump_vel_roll + roll_sign * amp * 9.0f, -0.48f, 0.48f);
}

} // namespace turncoat::sim
