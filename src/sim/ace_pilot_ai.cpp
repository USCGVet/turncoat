#include "ace_pilot_ai.h"

#include "../assets/tc_turncoat_loader.h"
#include "player_and_vehicles.h"
#include "war_simulation.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace turncoat::sim {

namespace {

std::mutex g_ace_telemetry_mtx;
AcePilotTelemetry g_last_ace_telemetry{};

inline uint64_t ace_next_u64(uint64_t& state) {
    uint64_t x = state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 2685821657736338717ULL;
}

inline float ace_next_f01(uint64_t& state) {
    return static_cast<float>((ace_next_u64(state) >> 40) & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

inline float ace_rand_signed(uint64_t& state) {
    return ace_next_f01(state) * 2.0f - 1.0f;
}

inline void ace_orthonormalize(Vec3& right, Vec3& up, Vec3& fwd) {
    fwd = normalize(fwd, { 0.0f, 0.0f, 1.0f });
    right = cross(up, fwd);
    if (length_sq(right) < 1e-6f) {
        const Vec3 alt_up = (std::abs(fwd.y) < 0.9f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
        right = cross(alt_up, fwd);
    }
    right = normalize(right, { 1.0f, 0.0f, 0.0f });
    up = normalize(cross(fwd, right), { 0.0f, 1.0f, 0.0f });
}

inline void ace_sync_euler(VehicleEntity& v) {
    v.pitch = std::asin(clamp_val(v.basis_fwd.y, -1.0f, 1.0f));
    if (v.basis_fwd.x * v.basis_fwd.x + v.basis_fwd.z * v.basis_fwd.z > 1e-4f) {
        v.yaw = std::atan2(v.basis_fwd.x, v.basis_fwd.z);
    }
    if (std::abs(v.basis_right.y) + std::abs(v.basis_up.y) > 1e-4f) {
        v.roll = std::atan2(-v.basis_right.y, v.basis_up.y);
    }
}

inline float sample_surface_y(const TerrainData* terrain, float wx, float wz) {
    if (terrain && terrain->valid()) {
        return std::max(sample_terrain_exact(*terrain, wx, wz), terrain->water_height);
    }
    return 0.0f;
}

inline const VehicleEntity* find_vehicle_by_id(const std::vector<VehicleEntity>& vehicles, int32_t id) {
    if (id < 0) return nullptr;
    const size_t idx = static_cast<size_t>(id);
    if (idx < vehicles.size() && vehicles[idx].id == id) {
        return &vehicles[idx];
    }
    for (const auto& cv : vehicles) {
        if (cv.id == id) return &cv;
    }
    return nullptr;
}

inline void record_maneuver_transition(AcePilotState& st, BfmManeuver next_m, AcePilotTelemetry* tel) {
    const bool changed = (!st.initialized || st.maneuver != next_m);
    st.maneuver = next_m;
    st.initialized = true;
    if (!changed || !tel) return;
    switch (next_m) {
        case BfmManeuver::LeadPursuit:    ++tel->bfm_lead_pursuits; break;
        case BfmManeuver::HighYoYo:       ++tel->bfm_high_yoyos; break;
        case BfmManeuver::Immelmann:      ++tel->bfm_immelmanns; break;
        case BfmManeuver::DefensiveBreak: ++tel->bfm_defensive_breaks; break;
        case BfmManeuver::RollingScissors:++tel->bfm_rolling_scissors; break;
        case BfmManeuver::CasStrafe:      ++tel->bfm_cas_strafes; break;
        case BfmManeuver::WingmanBracket: ++tel->wingman_brackets; break;
        case BfmManeuver::NoeTransit:     ++tel->noe_transits; break;
        case BfmManeuver::NoePopupAmbush: ++tel->noe_popup_ambushes; break;
        case BfmManeuver::NoeEgress:      ++tel->noe_egresses; break;
        case BfmManeuver::Patrol:
        default: break;
    }
}

struct MissileThreatInfo {
    bool inbound = false;
    bool radar_lock = false;
    Vec3 missile_pos{};
    Vec3 missile_vel{};
    float dist_m = 1e9f;
};

MissileThreatInfo detect_missile_threat(const VehicleEntity& v, const AcePilotContext& ctx, float max_range_m) {
    MissileThreatInfo info{};
    const float max_r2 = max_range_m * max_range_m;

    if (ctx.projectiles) {
        float best_d2 = max_r2;
        for (const auto& p : *ctx.projectiles) {
            if (!p.alive || p.spoofed_to_flare) continue;
            if (p.homing_target_veh_id != v.id) continue;
            const float d2 = distance_sq(p.pos, v.pos);
            if (d2 < best_d2) {
                best_d2 = d2;
                info.inbound = true;
                info.missile_pos = p.pos;
                info.missile_vel = p.vel;
                info.dist_m = std::sqrt(d2);
            }
        }
    }

    if (ctx.player_targetable && ctx.player_team != v.team && ctx.player_lock_target_veh_id == v.id) {
        info.radar_lock = true;
        if (!info.inbound) {
            info.missile_pos = ctx.player_pos;
            info.missile_vel = ctx.player_vel;
            info.dist_m = std::sqrt(distance_sq(ctx.player_pos, v.pos));
        }
    }
    return info;
}

// Finds best enemy aircraft (or enemy ground vehicle when air_only == false).
const VehicleEntity* select_enemy_vehicle(
    const VehicleEntity& v,
    const AcePilotContext& ctx,
    float max_range_m,
    bool air_only,
    bool ground_only)
{
    if (!ctx.vehicles) return nullptr;
    const float r2 = max_range_m * max_range_m;
    const VehicleEntity* best = nullptr;
    float best_score = 1e30f;

    for (const auto& ov : *ctx.vehicles) {
        if (ov.id == v.id || ov.is_wreck || ov.hp <= 0.0f || ov.team == v.team) continue;
        const bool ov_air = is_aircraft_kind(ov.kind);
        if (air_only && !ov_air) continue;
        if (ground_only && ov_air) continue;
        if (!ov.player_occupied && !ov.ai_controlled && !ov_air) continue;

        const float d2 = distance_sq(v.pos, ov.pos);
        if (d2 < 225.0f || d2 > r2) continue;

        float mult = 1.0f;
        if (air_only) {
            const float ca_w = (v.team == 1) ? ctx.counter_air_weight_t1 : ctx.counter_air_weight_t2;
            const bool hunter_killer = (ca_w > 1.15f);
            if (is_fixed_wing_kind(ov.kind)) mult = hunter_killer ? 0.42f : 0.55f;
            else if (ov.ai_air_assault) mult = hunter_killer ? 1.45f : 2.6f; // Under Counter-Air surge, intercept drops too!
            else mult = hunter_killer ? 0.65f : 0.85f;
            if (ov.player_occupied) mult *= (hunter_killer ? 0.48f : 0.80f); // Actively hunt dominant human air threats!
        } else if (ground_only) {
            if (ov.kind == VehicleKind::MobileAA) mult = 0.55f;
            else if (ov.kind == VehicleKind::Tank) mult = 0.65f;
            else mult = 1.0f;
        }
        const float score = d2 * mult;
        if (score < best_score) {
            best_score = score;
            best = &ov;
        }
    }
    return best;
}

// 6-DOF orthonormal roll-lift-vector-into-turn fighter steering + energy-maneuverability physics.
void steer_jet_6dof(
    VehicleEntity& v,
    const Vec3& want_dir_in,
    float desired_speed,
    float max_g,
    float max_roll_rate,
    bool afterburner,
    float min_agl_soft,
    float min_agl_hard,
    const AcePilotContext& ctx,
    float& out_agl)
{
    const float dt = clamp_val(ctx.dt, 0.001f, 0.05f);
    if (!v.use_basis) {
        v.init_basis_from_yaw_pitch(v.yaw, clamp_val(v.pitch, -0.7f, 0.7f), v.roll);
    }

    if (v.primary_ammo_max <= 0) {
        init_vehicle_ammo(v);
    }
    const bool has_terrain = (ctx.terrain && ctx.terrain->valid());
    const float water_h = has_terrain ? ctx.terrain->water_height : 0.0f;
    const float half_x = has_terrain ? ctx.terrain->world_size_x * 0.45f : 460.0f;
    const float half_z = has_terrain ? ctx.terrain->world_size_z * 0.45f : 460.0f;

    Vec3 want_dir = normalize(want_dir_in, v.basis_fwd);

    // 1. Soft map-edge inward turn bias so jets never hit invisible map walls
    const float edge_x = std::abs(v.pos.x) / std::max(half_x, 64.0f);
    const float edge_z = std::abs(v.pos.z) / std::max(half_z, 64.0f);
    if (edge_x > 0.84f || edge_z > 0.84f) {
        const Vec3 to_center = normalize(
            Vec3{ ctx.battlefront_center.x - v.pos.x, 0.10f, ctx.battlefront_center.z - v.pos.z },
            { 0.0f, 0.1f, 1.0f });
        const float urgency = clamp_val((std::max(edge_x, edge_z) - 0.84f) / 0.14f, 0.0f, 1.0f);
        want_dir = normalize(lerp(want_dir, to_center, urgency * 0.85f), to_center);
    }

    // 2. Predictive Auto-GCAS (Ground Collision Avoidance System) using exact terrain/water lookahead!
    const float cur_spd = std::max(length(v.vel), 55.0f);
    const float cur_ground = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
    const Vec3 p_ahead1 = v.pos + v.vel * 0.75f;
    const Vec3 p_ahead2 = v.pos + v.vel * 1.50f;
    const float g_ahead1 = sample_surface_y(ctx.terrain, clamp_val(p_ahead1.x, -half_x, half_x), clamp_val(p_ahead1.z, -half_z, half_z));
    const float g_ahead2 = sample_surface_y(ctx.terrain, clamp_val(p_ahead2.x, -half_x, half_x), clamp_val(p_ahead2.z, -half_z, half_z));
    const float peak_ground = std::max(cur_ground, std::max(g_ahead1, g_ahead2));
    const float cur_agl = v.pos.y - cur_ground;
    const float pred_agl1 = p_ahead1.y - g_ahead1;
    const float pred_agl2 = p_ahead2.y - g_ahead2;
    const float min_pred_agl = std::min(cur_agl, std::min(pred_agl1, pred_agl2));

    bool gcas_pullup = false;
    if (min_pred_agl < min_agl_soft || v.pos.y < peak_ground + min_agl_hard) {
        gcas_pullup = true;
        const float pull_urgency = clamp_val((min_agl_soft - min_pred_agl) / std::max(min_agl_soft - min_agl_hard + 8.0f, 8.0f), 0.25f, 1.0f);
        const Vec3 horiz_fwd = normalize(Vec3{ v.basis_fwd.x, 0.0f, v.basis_fwd.z }, { 0.0f, 0.0f, 1.0f });
        const Vec3 safe_climb = normalize(horiz_fwd * 0.75f + Vec3{ 0.0f, 0.66f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        want_dir = normalize(lerp(want_dir, safe_climb, clamp_val(0.55f + 0.45f * pull_urgency, 0.0f, 1.0f)), safe_climb);
    }

    // Ceiling clamp (stay below 360m above water so dogfights stay visible in the sky dome!)
    const float max_ceil = water_h + 330.0f;
    if (v.pos.y > max_ceil - 35.0f && want_dir.y > -0.05f) {
        want_dir.y = std::min(want_dir.y, -0.22f);
        want_dir = normalize(want_dir, v.basis_fwd);
    }

    // 3. Roll lift-vector (basis_up) cleanly into the desired 3D turn plane!
    const float fwd_dot = clamp_val(dot(want_dir, v.basis_fwd), -1.0f, 1.0f);
    const Vec3 turn_perp = want_dir - v.basis_fwd * fwd_dot;
    const float turn_mag = length(turn_perp);

    Vec3 desired_up = { 0.0f, 1.0f, 0.0f };
    if (gcas_pullup) {
        // Upright wings-level pull-up during GCAS recovery!
        desired_up = { 0.0f, 1.0f, 0.0f };
    } else if (turn_mag > 0.045f) {
        const Vec3 turn_n = turn_perp / turn_mag;
        // Blend turn plane with gravity lift component so jet banks naturally into turns (up to ~84 deg in hard breaks!)
        const float bank_weight = clamp_val(turn_mag * 2.4f, 0.20f, 0.94f);
        desired_up = normalize(turn_n * bank_weight + Vec3{ 0.0f, 1.0f - bank_weight * 0.78f, 0.0f }, { 0.0f, 1.0f, 0.0f });
    }

    // Roll error around basis_fwd: +dR rotates basis_up toward +basis_right
    const float roll_err = std::atan2(dot(desired_up, v.basis_right), dot(desired_up, v.basis_up));
    const float roll_rate = clamp_val(roll_err * 4.2f, -max_roll_rate, max_roll_rate);

    // Pitch pull around basis_right (+dP pitches basis_fwd toward +basis_up)
    const float pitch_err = std::atan2(dot(want_dir, v.basis_up), std::max(0.05f, dot(want_dir, v.basis_fwd) + 0.15f));
    const float yaw_err = std::atan2(dot(want_dir, v.basis_right), std::max(0.05f, dot(want_dir, v.basis_fwd) + 0.15f));

    // Aerodynamic turn rate limited by max G-load: omega = (G * g) / V
    const float max_pitch_rate = clamp_val((max_g * 9.81f) / std::max(cur_spd, 60.0f), 0.95f, 2.35f);
    const float pitch_rate = clamp_val(pitch_err * 3.1f, -max_pitch_rate * 0.55f, max_pitch_rate);
    const float yaw_rate = clamp_val(yaw_err * 1.45f, -0.78f, 0.78f);

    // Apply intrinsic 6-DOF basis rotations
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
    ace_orthonormalize(v.basis_right, v.basis_up, v.basis_fwd);

    // 4. Energy-Maneuverability Airspeed & Velocity Vector Alignment
    const Vec3 prev_vel = v.vel;
    const bool is_a10 = (v.kind == VehicleKind::A10Warthog);
    const float min_spd = is_a10 ? 56.0f : 66.0f;
    const float max_spd = is_a10 ? 128.0f : (afterburner ? 158.0f : 126.0f);

    float spd = clamp_val(cur_spd, min_spd, max_spd);
    // Gravity energy exchange: climbing bleeds speed, diving accelerates!
    const float grav_acc = -9.81f * v.basis_fwd.y * 1.35f;
    // Induced drag from hard G turns
    const float induced_drag = std::max(0.0f, std::abs(v.g_load) - 2.2f) * 2.4f;
    // Engine thrust toward desired_speed
    const float thr_accel = clamp_val((desired_speed - spd) * 1.15f, -22.0f, afterburner ? 34.0f : 22.0f);
    spd = clamp_val(spd + (thr_accel + grav_acc - induced_drag) * dt, min_spd, max_spd);

    const Vec3 target_vel = v.basis_fwd * spd;
    v.vel = lerp(v.vel, target_vel, saturate(dt * 4.8f));
    const float final_spd = length(v.vel);
    if (final_spd > 1e-3f) {
        const float clamped_spd = clamp_val(final_spd, min_spd, max_spd);
        v.vel *= (clamped_spd / final_spd);
    } else {
        v.vel = v.basis_fwd * min_spd;
    }

    // Compute realistic felt G-load along basis_up!
    const Vec3 dv_dt = (v.vel - prev_vel) / std::max(dt, 1e-4f);
    const Vec3 felt_acc = dv_dt - Vec3{ 0.0f, -9.81f, 0.0f };
    const float raw_g = clamp_val(dot(felt_acc, v.basis_up) / 9.81f, -2.5f, 9.2f);
    v.g_load = lerp(v.g_load, raw_g, saturate(dt * 8.0f));
    v.airspeed = length(v.vel);
    v.ace_ai.energy_mps = v.airspeed;
    v.throttle = afterburner ? 1.0f : clamp_val((desired_speed - 50.0f) / 80.0f, 0.55f, 0.92f);
    v.turbo_active = afterburner;
    v.stall_warning = false;

    // 5. Integrate position & enforce hard terrain/water clearance + world bounds
    v.pos += v.vel * dt;
    v.pos.x = clamp_val(v.pos.x, -half_x, half_x);
    v.pos.z = clamp_val(v.pos.z, -half_z, half_z);

    const float post_ground = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
    const float hard_floor = post_ground + std::max(min_agl_hard, 14.0f);
    if (v.pos.y < hard_floor) {
        v.pos.y = hard_floor;
        if (v.vel.y < 4.0f) v.vel.y = 6.0f;
        if (v.basis_fwd.y < 0.10f) {
            v.basis_fwd.y = 0.14f;
            ace_orthonormalize(v.basis_right, v.basis_up, v.basis_fwd);
        }
    }
    v.pos.y = std::min(v.pos.y, water_h + 360.0f);
    v.grounded = false;
    ace_sync_euler(v);

    out_agl = v.pos.y - post_ground;

    // 6. High-G wingtip vapor trails & jet afterburner exhaust!
    if (ctx.out_part && ctx.rng) {
        uint64_t& rng = *ctx.rng;
        if (afterburner || ace_next_f01(rng) < 0.45f) {
            ParticleSpawnReq jp;
            jp.pos = v.pos - v.basis_fwd * 6.5f;
            jp.vel = v.vel * 0.22f - v.basis_fwd * (afterburner ? 34.0f : 22.0f);
            jp.color = afterburner
                ? ((ace_next_f01(rng) < 0.45f) ? Vec4{ 0.42f, 0.76f, 1.0f, 0.95f } : Vec4{ 1.0f, 0.64f, 0.20f, 0.95f })
                : Vec4{ 1.0f, 0.65f, 0.22f, 0.82f };
            jp.size = afterburner ? 1.25f : 0.95f;
            jp.growth = 2.1f;
            jp.life = 0.18f;
            jp.type = ParticleType::ExplosionFire;
            jp.emissive = afterburner ? 6.0f : 4.2f;
            jp.drag = 2.5f;
            ctx.out_part->push_back(jp);
        }

        if (std::abs(v.g_load) > 3.2f && v.airspeed > 72.0f) {
            for (int side = -1; side <= 1; side += 2) {
                ParticleSpawnReq vt;
                vt.pos = v.pos - v.basis_fwd * 1.4f + v.basis_right * (static_cast<float>(side) * 5.4f);
                vt.vel = v.vel * 0.14f + Vec3{ ace_rand_signed(rng), ace_rand_signed(rng), ace_rand_signed(rng) } * 0.8f;
                vt.color = { 0.94f, 0.97f, 1.0f, 0.42f };
                vt.size = 0.70f;
                vt.growth = 1.9f;
                vt.life = 0.48f;
                vt.type = ParticleType::Smoke;
                vt.emissive = 0.0f;
                vt.drag = 2.2f;
                ctx.out_part->push_back(vt);
            }
        }
    }
}

void emit_single_ai_flare(
    VehicleEntity& v,
    int flare_idx,
    uint64_t& rng,
    std::vector<FlareSpawnReq>& out_flares,
    std::vector<ParticleSpawnReq>& out_part,
    AcePilotTelemetry* telemetry)
{
    const Vec3 fwd = v.use_basis
        ? normalize(v.basis_fwd, { std::sin(v.yaw), 0.0f, std::cos(v.yaw) })
        : Vec3{ std::sin(v.yaw), 0.0f, std::cos(v.yaw) };
    const Vec3 rgt = v.use_basis
        ? normalize(v.basis_right, { std::cos(v.yaw), 0.0f, -std::sin(v.yaw) })
        : Vec3{ std::cos(v.yaw), 0.0f, -std::sin(v.yaw) };
    const Vec3 up = v.use_basis
        ? normalize(v.basis_up, { 0.0f, 1.0f, 0.0f })
        : Vec3{ 0.0f, 1.0f, 0.0f };

    const float side = (flare_idx & 1) ? 1.0f : -1.0f;
    const float spread = 11.0f + static_cast<float>(flare_idx / 2) * 3.8f;
    const Vec3 eject_pos = v.pos - fwd * (3.6f + static_cast<float>(flare_idx) * 0.55f)
                         + rgt * (side * 2.0f) - up * 1.1f;
    const Vec3 eject_vel = v.vel * 0.46f
                         - fwd * (14.0f + ace_next_f01(rng) * 7.0f)
                         + rgt * (side * spread + ace_rand_signed(rng) * 2.4f)
                         - up * (8.5f + ace_next_f01(rng) * 4.5f);

    FlareSpawnReq fr;
    fr.pos = eject_pos;
    fr.vel = eject_vel;
    fr.life = 4.5f;
    fr.team = static_cast<uint8_t>(v.team);
    fr.owner_veh_id = v.id;
    out_flares.push_back(fr);

    if (telemetry) {
        ++telemetry->ai_flares_popped;
    }

    // Intense burning flare core particle!
    ParticleSpawnReq fl;
    fl.pos = eject_pos;
    fl.vel = eject_vel;
    fl.color = { 1.0f, 0.96f, 0.72f, 1.0f };
    fl.size = 2.05f + ace_next_f01(rng) * 0.65f;
    fl.growth = 1.3f;
    fl.life = 2.6f + ace_next_f01(rng) * 0.6f;
    fl.type = ParticleType::ExplosionFire;
    fl.emissive = 10.5f;
    fl.drag = 0.85f;
    fl.gravity = 7.2f;
    out_part.push_back(fl);

    // Billowing white decoy flare smoke plume!
    ParticleSpawnReq sm;
    sm.pos = eject_pos;
    sm.vel = eject_vel * 0.72f + Vec3{ ace_rand_signed(rng), ace_rand_signed(rng), ace_rand_signed(rng) } * 1.8f;
    sm.color = { 0.96f, 0.94f, 0.88f, 0.78f };
    sm.size = 2.1f;
    sm.growth = 3.6f;
    sm.life = 2.8f + ace_next_f01(rng) * 0.6f;
    sm.type = ParticleType::Smoke;
    sm.emissive = 0.0f;
    sm.drag = 1.2f;
    sm.gravity = 1.4f;
    out_part.push_back(sm);
}

} // namespace

const char* BfmManeuverName(BfmManeuver m) {
    switch (m) {
        case BfmManeuver::Patrol:          return "Patrol";
        case BfmManeuver::LeadPursuit:     return "LeadPursuit";
        case BfmManeuver::HighYoYo:        return "HighYoYo";
        case BfmManeuver::Immelmann:       return "Immelmann";
        case BfmManeuver::DefensiveBreak:  return "DefensiveBreak";
        case BfmManeuver::RollingScissors: return "RollingScissors";
        case BfmManeuver::CasStrafe:       return "CasStrafe";
        case BfmManeuver::WingmanBracket:  return "WingmanBracket";
        case BfmManeuver::NoeTransit:      return "NoeTransit";
        case BfmManeuver::NoePopupAmbush:  return "NoePopupAmbush";
        case BfmManeuver::NoeEgress:       return "NoeEgress";
        default:                           return "Unknown";
    }
}

void PublishAcePilotTelemetry(const AcePilotTelemetry& t) {
    std::lock_guard<std::mutex> lock(g_ace_telemetry_mtx);
    g_last_ace_telemetry = t;
}

AcePilotTelemetry GetLastAcePilotTelemetry() {
    std::lock_guard<std::mutex> lock(g_ace_telemetry_mtx);
    return g_last_ace_telemetry;
}

void ResetAcePilotTelemetry() {
    std::lock_guard<std::mutex> lock(g_ace_telemetry_mtx);
    g_last_ace_telemetry = AcePilotTelemetry{};
}

void SpawnAiDecoyFlareBurst(
    VehicleEntity& v,
    int flare_count,
    uint64_t& rng,
    std::vector<FlareSpawnReq>& out_flares,
    std::vector<ParticleSpawnReq>& out_part,
    std::vector<AudioEvent>& out_audio,
    AcePilotTelemetry* telemetry)
{
    const int n = clamp_val(flare_count, 1, 8);
    for (int k = 0; k < n; ++k) {
        emit_single_ai_flare(v, k, rng, out_flares, out_part, telemetry);
    }

    if (out_audio.size() < 48u) {
        AudioEvent fl_ev;
        fl_ev.type = SoundEventType::CustomSound;
        fl_ev.pos = v.pos;
        fl_ev.velocity = v.vel;
        fl_ev.volume = 0.85f;
        fl_ev.pitch = 1.0f + ace_rand_signed(rng) * 0.06f;
        fl_ev.max_dist = 420.0f;
        fl_ev.is_player = false;
        fl_ev.sound_name = "flare";
        out_audio.push_back(std::move(fl_ev));
    }
}

void AssignAceWingmanPairs(std::vector<VehicleEntity>& vehicles) {
    // Pair active AI-controlled fixed-wing jets of each team into 2-ship Lead + Wingman flights.
    int32_t open_lead_id[3] = { -1, -1, -1 };
    uint32_t pair_counter[3] = { 0u, 0u, 0u };

    for (auto& v : vehicles) {
        if (!is_fixed_wing_kind(v.kind)) continue;
        if (v.is_wreck || v.hp <= 0.0f || v.player_occupied || v.ai_reserved_for_player || !v.ai_controlled) {
            v.ace_ai.wingman_lead_id = -1;
            continue;
        }
        const int tm = clamp_val(v.team, 1, 2);

        // Keep existing valid Lead pairing if Lead is still alive & AI-controlled
        if (v.ace_ai.wingman_lead_id >= 0) {
            const VehicleEntity* lead = find_vehicle_by_id(vehicles, v.ace_ai.wingman_lead_id);
            if (!lead || lead->is_wreck || lead->hp <= 0.0f || lead->player_occupied ||
                !lead->ai_controlled || lead->team != v.team || lead->id == v.id ||
                lead->ace_ai.wingman_lead_id >= 0) {
                v.ace_ai.wingman_lead_id = -1;
            } else {
                continue;
            }
        }

        // Dedicated A-10 Warthogs prefer to operate as CAS leaders unless paired with another A-10/escort
        if (open_lead_id[tm] < 0) {
            open_lead_id[tm] = v.id;
            v.ace_ai.wingman_lead_id = -1;
        } else {
            v.ace_ai.wingman_lead_id = open_lead_id[tm];
            v.ace_ai.wingman_side = ((pair_counter[tm]++ & 1u) == 0u) ? 1.0f : -1.0f;
            open_lead_id[tm] = -1;
        }
    }
}

bool QueryHotEnemyGroundCluster(
    const TacticalInfluenceMap& inf,
    uint8_t my_team,
    const TerrainData* terrain,
    const Vec3& ref_pos,
    Vec3& out_pos,
    float* out_heat)
{
    if (!inf.Valid()) return false;
    const uint8_t enemy_team = (my_team == 1u) ? 2u : 1u;
    const float* enemy_armor = inf.ArmorThreatData(my_team); // Enemy armor projects threat onto my_team!

    const float world_x = inf.WorldSizeX();
    const float world_z = inf.WorldSizeZ();
    const float min_x = -world_x * 0.5f;
    const float min_z = -world_z * 0.5f;
    const float cw = inf.CellWidth();
    const float cd = inf.CellDepth();

    float best_score = 0.08f;
    Vec3 best_pos = ref_pos;
    bool found = false;

    // Fast strided 32x32 scan (1,024 cells) over the 64x64 influence map (< 2 microseconds)
    for (int cz = 1; cz < TacticalInfluenceMap::kDim - 1; cz += 2) {
        const float wz = min_z + (static_cast<float>(cz) + 0.5f) * cd;
        const uint32_t row = static_cast<uint32_t>(cz * TacticalInfluenceMap::kDim);
        for (int cx = 1; cx < TacticalInfluenceMap::kDim - 1; cx += 2) {
            const float wx = min_x + (static_cast<float>(cx) + 0.5f) * cw;
            const uint32_t idx = row + static_cast<uint32_t>(cx);

            const float armor = enemy_armor ? enemy_armor[idx] : 0.0f;
            const float force = inf.SampleForceDensity(enemy_team, wx, wz);
            if (armor < 0.05f && force < 0.25f) continue;

            // Weighted cluster heat: armor clusters + dense infantry concentrations
            const float heat = armor * 2.8f + std::min(force, 20.0f) * 0.22f;
            const float dx = wx - ref_pos.x;
            const float dz = wz - ref_pos.z;
            const float dist = std::sqrt(dx * dx + dz * dz);
            const float dist_penalty = dist * 0.0008f;
            const float score = heat - dist_penalty;

            if (score > best_score) {
                best_score = score;
                const float wy = sample_surface_y(terrain, wx, wz);
                best_pos = { wx, wy, wz };
                found = true;
            }
        }
    }

    if (found) {
        out_pos = best_pos;
        if (out_heat) *out_heat = best_score;
    }
    return found;
}

// ============================================================================
// 6-DOF Ace Fighter-Pilot BFM AI (F/A-18, A-10 Warthog, MiG-29, Su-47 Berkut)
// ============================================================================
void UpdateAceFighterJet(VehicleEntity& v, AcePilotContext& ctx) {
    const float dt = clamp_val(ctx.dt, 0.001f, 0.05f);
    AcePilotState& st = v.ace_ai;
    uint64_t local_rng = 0x51A1C0DE12345678ULL ^ static_cast<uint64_t>(v.id * 977);
    uint64_t& rng = ctx.rng ? *ctx.rng : local_rng;

    if (!v.use_basis) {
        v.init_basis_from_yaw_pitch(v.yaw, clamp_val(v.pitch, -0.5f, 0.5f), v.roll);
    }
    if (v.primary_ammo_max <= 0) {
        init_vehicle_ammo(v);
    }

    st.flare_cooldown = std::max(0.0f, st.flare_cooldown - dt);
    st.missile_cooldown = std::max(0.0f, st.missile_cooldown - dt);
    st.maneuver_timer = std::max(0.0f, st.maneuver_timer - dt);
    st.burst_timer = std::max(0.0f, st.burst_timer - dt);
    st.cas_pullout_timer = std::max(0.0f, st.cas_pullout_timer - dt);
    v.ai_fire_cd = std::max(0.0f, v.ai_fire_cd - dt);

    // Emit any remaining staggered flares in an active flare cascade!
    if (st.flare_burst_remaining > 0u) {
        st.flare_burst_gap -= dt;
        if (st.flare_burst_gap <= 0.0f) {
            if (ctx.out_flares && ctx.out_part) {
                emit_single_ai_flare(v, static_cast<int>(st.flare_burst_remaining), rng, *ctx.out_flares, *ctx.out_part, ctx.telemetry);
            }
            --st.flare_burst_remaining;
            st.flare_burst_gap = 0.16f;
        }
    }

    const bool is_a10 = (v.kind == VehicleKind::A10Warthog);
    const float cur_ground = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
    const float cur_agl = v.pos.y - cur_ground;
    st.energy_mps = std::max(length(v.vel), 55.0f);

    // ------------------------------------------------------------------------
    // Priority 1: Incoming Homing Missile or Active Radar Lock -> DefensiveBreak + Decoy Flares!
    // ------------------------------------------------------------------------
    const MissileThreatInfo threat = detect_missile_threat(v, ctx, 560.0f);
    if (threat.inbound || threat.radar_lock) {
        if (st.maneuver != BfmManeuver::DefensiveBreak) {
            // Choose perpendicular break direction away from map boundary / terrain
            const Vec3 to_msl = normalize(threat.missile_pos - v.pos, -v.basis_fwd);
            const float right_dot = dot(to_msl, v.basis_right);
            st.break_dir_sign = (right_dot >= 0.0f) ? -1.0f : 1.0f;
            st.maneuver_timer = 1.9f;
            record_maneuver_transition(st, BfmManeuver::DefensiveBreak, ctx.telemetry);
        } else {
            st.maneuver_timer = std::max(st.maneuver_timer, 0.85f);
        }

        // IMMEDIATELY deploy real ActiveFlare decoys (burst of 4 + 2 staggered cascade)!
        // Sprint 41: Realistic 7.8s flare recharge so BOTH US and OPFOR jets can score genuine A2A kills in dogfights!
        if (st.flare_cooldown <= 0.0f && v.flares_cd <= 0.0f && ctx.out_flares && ctx.out_part && ctx.out_audio) {
            SpawnAiDecoyFlareBurst(v, 4, rng, *ctx.out_flares, *ctx.out_part, *ctx.out_audio, ctx.telemetry);
            st.flare_burst_remaining = 2u;
            st.flare_burst_gap = 0.18f;
            st.flare_cooldown = 7.8f;
            v.flares_cd = 7.8f;
        }

        // Compute hard 6-9G perpendicular break direction (beaming the missile!)
        const Vec3 msl_vec = threat.missile_pos - v.pos;
        const Vec3 msl_horiz = normalize(Vec3{ msl_vec.x, 0.0f, msl_vec.z }, v.basis_fwd);
        const Vec3 perp{ -msl_horiz.z * st.break_dir_sign, 0.0f, msl_horiz.x * st.break_dir_sign };
        // Slight climb if low AGL, slight unloading dive if high AGL to maintain high-G corner energy!
        const float vert_bias = (cur_agl < 78.0f) ? 0.24f : ((cur_agl > 150.0f) ? -0.14f : 0.06f);
        const Vec3 break_dir = normalize(perp * 0.90f - msl_horiz * 0.22f + Vec3{ 0.0f, vert_bias, 0.0f }, perp);

        float post_agl = cur_agl;
        steer_jet_6dof(v, break_dir, is_a10 ? 118.0f : 142.0f, is_a10 ? 6.5f : 8.8f, 3.8f, true, 46.0f, 24.0f, ctx, post_agl);
        if (ctx.telemetry) {
            ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
            ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
        }
        return;
    }

    // Post-break transition into RollingScissors to check six & reverse threat!
    if (st.maneuver == BfmManeuver::DefensiveBreak) {
        if (st.maneuver_timer > 0.0f) {
            const Vec3 perp = normalize(v.basis_right * st.break_dir_sign + v.basis_fwd * 0.35f + Vec3{ 0.0f, 0.10f, 0.0f }, v.basis_fwd);
            float post_agl = cur_agl;
            steer_jet_6dof(v, perp, is_a10 ? 112.0f : 135.0f, is_a10 ? 6.0f : 8.2f, 3.5f, true, 46.0f, 24.0f, ctx, post_agl);
            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }
        st.maneuver_timer = 2.0f;
        st.scissors_phase = 0.0f;
        record_maneuver_transition(st, BfmManeuver::RollingScissors, ctx.telemetry);
    }

    if (st.maneuver == BfmManeuver::RollingScissors && st.maneuver_timer > 0.0f) {
        st.scissors_phase += dt * 3.6f;
        const float swing = std::sin(st.scissors_phase);
        const Vec3 horiz_fwd = normalize(Vec3{ v.basis_fwd.x, 0.0f, v.basis_fwd.z }, { 0.0f, 0.0f, 1.0f });
        const Vec3 horiz_rgt{ horiz_fwd.z, 0.0f, -horiz_fwd.x };
        const Vec3 scis_dir = normalize(
            horiz_fwd * 0.55f + horiz_rgt * (swing * 0.80f) + Vec3{ 0.0f, 0.22f * std::cos(st.scissors_phase), 0.0f },
            horiz_fwd);
        float post_agl = cur_agl;
        steer_jet_6dof(v, scis_dir, is_a10 ? 100.0f : 118.0f, 7.2f, 3.6f, true, 48.0f, 24.0f, ctx, post_agl);
        if (ctx.telemetry) {
            ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
            ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
        }
        return;
    }

    // ------------------------------------------------------------------------
    // Priority 2: Target Selection & 2-Ship Wingman Coordination
    // ------------------------------------------------------------------------
    const float team_ca_weight = (v.team == 1) ? ctx.counter_air_weight_t1 : ctx.counter_air_weight_t2;
    const bool counter_air_surge = (team_ca_weight > 1.15f);
    const float air_detect_range = is_a10
        ? (counter_air_surge ? 520.0f : 380.0f)
        : (counter_air_surge ? 1450.0f : 1150.0f);
    const VehicleEntity* air_bandit = select_enemy_vehicle(v, ctx, air_detect_range, true, false);
    const VehicleEntity* lead = (st.wingman_lead_id >= 0 && ctx.vehicles)
        ? find_vehicle_by_id(*ctx.vehicles, st.wingman_lead_id)
        : nullptr;
    if (lead && (lead->is_wreck || lead->hp <= 0.0f || lead->player_occupied || !lead->ai_controlled)) {
        lead = nullptr;
        st.wingman_lead_id = -1;
    }

    // Check if our Flight Lead is actively engaging an air target -> WingmanBracket!
    if (!is_a10 && lead && (lead->ace_ai.maneuver == BfmManeuver::LeadPursuit ||
                            lead->ace_ai.maneuver == BfmManeuver::HighYoYo ||
                            lead->ace_ai.maneuver == BfmManeuver::Immelmann ||
                            lead->ace_ai.maneuver == BfmManeuver::DefensiveBreak ||
                            lead->ace_ai.maneuver == BfmManeuver::Patrol)) {
        const VehicleEntity* lead_tgt = (lead->ace_ai.target_vehicle_id >= 0 && ctx.vehicles)
            ? find_vehicle_by_id(*ctx.vehicles, lead->ace_ai.target_vehicle_id)
            : air_bandit;

        if (lead_tgt && !lead_tgt->is_wreck && lead_tgt->hp > 0.0f && lead_tgt->team != v.team) {
            st.target_vehicle_id = lead_tgt->id;
            record_maneuver_transition(st, BfmManeuver::WingmanBracket, ctx.telemetry);

            // Coordinated 2-ship pincer bracket: offset +/-110m laterally and +45m above Lead's engage vector!
            const Vec3 lead_to_tgt = normalize(lead_tgt->pos - lead->pos, lead->basis_fwd);
            const Vec3 horiz_ltt = normalize(Vec3{ lead_to_tgt.x, 0.0f, lead_to_tgt.z }, { 0.0f, 0.0f, 1.0f });
            const Vec3 bracket_side{ -horiz_ltt.z * st.wingman_side, 0.0f, horiz_ltt.x * st.wingman_side };

            Vec3 bracket_pt;
            if (lead->ace_ai.maneuver == BfmManeuver::DefensiveBreak) {
                // Lead is defensive -> wingman cuts inside behind Lead to clear Lead's six!
                bracket_pt = lead->pos - lead->basis_fwd * 75.0f + bracket_side * 55.0f + Vec3{ 0.0f, 38.0f, 0.0f };
            } else {
                // High lateral pincer converging onto bandit's flank!
                const float d_to_tgt = std::sqrt(distance_sq(v.pos, lead_tgt->pos));
                const float pinch = clamp_val((d_to_tgt - 180.0f) / 260.0f, 0.15f, 1.0f);
                bracket_pt = lead_tgt->pos + lead_tgt->vel * 0.45f
                           + bracket_side * (110.0f * pinch)
                           + Vec3{ 0.0f, 45.0f * pinch, 0.0f };
            }

            const float bracket_ground = sample_surface_y(ctx.terrain, bracket_pt.x, bracket_pt.z);
            bracket_pt.y = std::max(bracket_pt.y, bracket_ground + 68.0f);
            const Vec3 want_dir = normalize(bracket_pt - v.pos, v.basis_fwd);

            float post_agl = cur_agl;
            steer_jet_6dof(v, want_dir, 122.0f, 6.8f, 3.0f, true, 52.0f, 24.0f, ctx, post_agl);

            // Opportunistic wingman guns when crossing inside firing cone!
            const Vec3 to_tgt = lead_tgt->pos + lead_tgt->vel * 0.35f - v.pos;
            const float tgt_dist = length(to_tgt);
            if (tgt_dist > 45.0f && tgt_dist < 400.0f && v.ai_fire_cd <= 0.0f && v.primary_ammo > 0 && ctx.out_proj) {
                const Vec3 aim_n = to_tgt / tgt_dist;
                if (dot(v.basis_fwd, aim_n) > std::cos(deg_to_rad(14.0f))) {
                    const auto& jspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::JetCannon);
                    --v.primary_ammo;
                    v.ai_fire_cd = std::max(0.055f, 60.0f / std::max(1.0f, jspec.rate_of_fire_rpm) * 2.0f);
                    const Vec3 muzzle = v.pos + v.basis_fwd * 6.0f;
                    const float disp_rad = deg_to_rad(jspec.disp_min_deg);
                    const Vec3 shot_d = normalize(aim_n + (v.basis_right * ace_rand_signed(rng) + v.basis_up * ace_rand_signed(rng)) * disp_rad, aim_n);
                    ProjectileSpawnReq pr;
                    pr.origin = muzzle;
                    pr.vel = shot_d * jspec.muzzle_speed_mps + v.vel * 0.25f;
                    pr.color = (v.team == 1) ? Vec4{ 1.0f, 0.90f, 0.48f, 0.92f } : Vec4{ 1.0f, 0.52f, 0.24f, 0.92f };
                    pr.damage = std::max(40.0f, jspec.start_damage);
                    pr.start_damage = std::max(40.0f, jspec.start_damage);
                    pr.end_damage = std::max(20.0f, jspec.end_damage);
                    pr.falloff_start_m = jspec.falloff_start_m;
                    pr.falloff_end_m = jspec.falloff_end_m;
                    pr.drag_coeff = jspec.drag_coeff;
                    pr.splash_radius = 0.0f;   // Sprint 41: Pure kinetic 20mm lead rounds (NO missile explosions!)
                    pr.splash_impulse = 0.0f;
                    pr.thickness = 0.050f;
                    pr.intensity = 2.8f;
                    pr.gravity = jspec.gravity_mps2;
                    pr.max_life = 2.2f;
                    pr.team = static_cast<uint8_t>(v.team);
                    pr.weapon_type = 4u;
                    pr.owner_is_player = false;
                    ctx.out_proj->push_back(pr);
                }
            }

            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }
    }

    // ------------------------------------------------------------------------
    // Priority 3: Dedicated Influence-Map CAS Strafe (A-10 Warthog, OR Multi-Role Jets when skies are clear!)
    //   Sprint 22: Under high RL Counter-Air Hunter-Killer posture, prioritize air bandits over CAS!
    // ------------------------------------------------------------------------
    const bool want_cas = (is_a10 && !(counter_air_surge && air_bandit != nullptr && air_bandit->player_occupied)) ||
                          (air_bandit == nullptr);
    if (want_cas) {
        Vec3 cas_tgt{};
        bool has_cas_tgt = false;

        // Fuse live enemy armor vehicles with TacticalInfluenceMap hot enemy cluster!
        const VehicleEntity* enemy_armor = select_enemy_vehicle(v, ctx, 950.0f, false, true);
        if (ctx.influence && ctx.influence->Valid()) {
            float heat = 0.0f;
            if (QueryHotEnemyGroundCluster(*ctx.influence, static_cast<uint8_t>(v.team), ctx.terrain, v.pos, cas_tgt, &heat)) {
                has_cas_tgt = true;
            }
        }
        if (enemy_armor) {
            if (!has_cas_tgt || enemy_armor->kind == VehicleKind::Tank || enemy_armor->kind == VehicleKind::MobileAA) {
                cas_tgt = enemy_armor->pos;
                has_cas_tgt = true;
            }
        }

        if (has_cas_tgt) {
            st.cas_target_pos = cas_tgt;
            st.target_vehicle_id = enemy_armor ? enemy_armor->id : -1;
            record_maneuver_transition(st, BfmManeuver::CasStrafe, ctx.telemetry);

            const float tgt_ground = sample_surface_y(ctx.terrain, cas_tgt.x, cas_tgt.z);
            const Vec3 aim_ground{ cas_tgt.x, tgt_ground + 2.2f, cas_tgt.z };
            const Vec3 to_tgt = aim_ground - v.pos;
            const float h_dist = std::sqrt(to_tgt.x * to_tgt.x + to_tgt.z * to_tgt.z);
            const float d3 = length(to_tgt);

            // Trigger pull-out climb safety when closing within 125m or diving below 42m AGL!
            if (st.cas_pullout_timer <= 0.0f && (h_dist < 125.0f || cur_agl < 42.0f)) {
                st.cas_pullout_timer = 3.2f;
            }

            Vec3 want_dir;
            float want_spd = is_a10 ? 96.0f : 112.0f;
            bool ab = false;

            if (st.cas_pullout_timer > 0.0f) {
                // High-G climb-out away from target up to ~130m AGL before setting up next pass!
                const Vec3 away_h = normalize(Vec3{ v.basis_fwd.x, 0.0f, v.basis_fwd.z }, { 0.0f, 0.0f, 1.0f });
                const Vec3 side_h{ -away_h.z * st.break_dir_sign, 0.0f, away_h.x * st.break_dir_sign };
                const float climb_y = (cur_agl < 118.0f) ? 0.56f : 0.14f;
                want_dir = normalize(away_h * 0.72f + side_h * 0.36f + Vec3{ 0.0f, climb_y, 0.0f }, away_h);
                want_spd = is_a10 ? 108.0f : 128.0f;
                ab = true;
            } else if (h_dist > 470.0f) {
                // Ingress at ~130m AGL toward the enemy cluster IP!
                const Vec3 ip_pt{ cas_tgt.x, tgt_ground + 130.0f, cas_tgt.z };
                want_dir = normalize(ip_pt - v.pos, v.basis_fwd);
            } else {
                // Dive-strafe from ~130m AGL down toward ~38m AGL aiming straight into enemy armor/infantry!
                const float dive_alt = lerp(38.0f, 110.0f, clamp_val((h_dist - 140.0f) / 330.0f, 0.0f, 1.0f));
                const Vec3 strafe_pt{ cas_tgt.x, tgt_ground + std::min(dive_alt * 0.35f, 18.0f), cas_tgt.z };
                want_dir = normalize(strafe_pt - v.pos, v.basis_fwd);
                want_spd = is_a10 ? 94.0f : 110.0f;
            }

            float post_agl = cur_agl;
            steer_jet_6dof(v, want_dir, want_spd, is_a10 ? 5.8f : 6.8f, 2.8f, ab, 36.0f, 20.0f, ctx, post_agl);

            // Unleash GAU-8 30mm BRRRT + finite rocket bursts during dive-strafe!
            if (st.cas_pullout_timer <= 0.0f && d3 > 110.0f && d3 < 480.0f && v.ai_fire_cd <= 0.0f &&
                (v.primary_ammo > 0 || v.secondary_ammo > 0) && ctx.out_proj) {
                const Vec3 aim_n = normalize(aim_ground - v.pos, v.basis_fwd);
                if (dot(v.basis_fwd, aim_n) > std::cos(deg_to_rad(17.0f))) {
                    const bool want_rocket = ((v.barrel_toggle++ % 5u) == 0u);
                    const bool fire_rocket = (want_rocket && v.secondary_ammo > 0) || (v.primary_ammo <= 0 && v.secondary_ammo > 0);
                    const auto& cspec = assets::GetTcVehicleWeaponSpec(
                        is_a10 ? TcVehicleWeaponRole::Gau8Cannon : TcVehicleWeaponRole::JetCannon);
                    if (fire_rocket) --v.secondary_ammo;
                    else --v.primary_ammo;
                    v.ai_fire_cd = fire_rocket ? 0.55f : std::max(0.04f, 60.0f / std::max(1.0f, cspec.rate_of_fire_rpm) * 2.0f);
                    const Vec3 muzzle = v.pos + v.basis_fwd * 6.4f - v.basis_up * 0.55f;
                    const float disp_rad = fire_rocket ? 0.012f : deg_to_rad(cspec.disp_min_deg);
                    const Vec3 shot_dir = normalize(aim_n + (v.basis_right * ace_rand_signed(rng) + v.basis_up * ace_rand_signed(rng)) * disp_rad, aim_n);

                    ProjectileSpawnReq pr;
                    pr.origin = muzzle;
                    pr.vel = shot_dir * (fire_rocket ? 215.0f : cspec.muzzle_speed_mps) + v.vel * 0.25f;
                    pr.color = fire_rocket
                        ? Vec4{ 1.0f, 0.62f, 0.16f, 1.0f }
                        : (is_a10 ? Vec4{ 1.0f, 0.92f, 0.54f, 0.94f } : Vec4{ 1.0f, 0.86f, 0.42f, 0.90f });
                    pr.damage = fire_rocket ? 240.0f : std::max(38.0f, cspec.start_damage);
                    pr.start_damage = fire_rocket ? -1.0f : std::max(38.0f, cspec.start_damage);
                    pr.end_damage = fire_rocket ? -1.0f : std::max(20.0f, cspec.end_damage);
                    pr.falloff_start_m = cspec.falloff_start_m;
                    pr.falloff_end_m = cspec.falloff_end_m;
                    pr.drag_coeff = fire_rocket ? 0.0001f : cspec.drag_coeff;
                    pr.splash_radius = fire_rocket ? 14.0f : 0.0f;  // Sprint 41: Rockets explode; cannons are kinetic lead/DU!
                    pr.splash_impulse = fire_rocket ? 22.0f : 0.0f;
                    pr.thickness = fire_rocket ? 0.26f : (is_a10 ? 0.064f : 0.052f);
                    pr.intensity = fire_rocket ? 9.5f : (is_a10 ? 3.5f : 2.9f);
                    pr.gravity = fire_rocket ? 3.5f : cspec.gravity_mps2;
                    pr.max_life = 3.2f;
                    pr.team = static_cast<uint8_t>(v.team);
                    pr.weapon_type = fire_rocket ? 2u : (is_a10 ? 5u : 4u);
                    pr.owner_is_player = false;
                    ctx.out_proj->push_back(pr);

                    if (ctx.telemetry) ++ctx.telemetry->ai_cas_salvos_fired;

                    if (ctx.out_audio && ctx.out_audio->size() < 40u && (v.barrel_toggle & 3u) == 0u) {
                        AudioEvent ae;
                        ae.type = fire_rocket ? SoundEventType::RocketLaunch : (is_a10 ? SoundEventType::CustomSound : SoundEventType::StealthHeliCannon);
                        if (fire_rocket) ae.sound_name = "heli_rocket";
                        else if (is_a10) ae.sound_name = "gau8";
                        ae.pos = muzzle;
                        ae.velocity = v.vel;
                        ae.volume = 0.85f;
                        ae.pitch = 0.96f + ace_next_f01(rng) * 0.08f;
                        ae.max_dist = 420.0f;
                        ctx.out_audio->push_back(std::move(ae));
                    }
                }
            }

            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }
    }

    // ------------------------------------------------------------------------
    // Priority 4: Air-to-Air BFM — HighYoYo / Immelmann / LeadPursuit!
    // ------------------------------------------------------------------------
    if (air_bandit) {
        st.target_vehicle_id = air_bandit->id;
        const Vec3 to_b = air_bandit->pos - v.pos;
        const float dist = std::max(length(to_b), 1.0f);
        const Vec3 dir_to_b = to_b / dist;
        const Vec3 rel_vel = v.vel - air_bandit->vel;
        const float closing_mps = dot(rel_vel, dir_to_b);
        const Vec3 bandit_fwd = air_bandit->use_basis
            ? normalize(air_bandit->basis_fwd, { std::sin(air_bandit->yaw), 0.0f, std::cos(air_bandit->yaw) })
            : Vec3{ std::sin(air_bandit->yaw), 0.0f, std::cos(air_bandit->yaw) };
        const float nose_dot = dot(v.basis_fwd, dir_to_b);
        const float aspect_cos = dot(bandit_fwd, dir_to_b); // +1 = we are dead on bandit's 6, -1 = head-on

        // Check active HighYoYo / Immelmann continuation or trigger!
        if (st.maneuver == BfmManeuver::HighYoYo && st.maneuver_timer > 0.0f) {
            // Climbing barrel roll over bandit's flight path to drop onto bandit's 6!
            const Vec3 horiz_b = normalize(Vec3{ dir_to_b.x, 0.0f, dir_to_b.z }, v.basis_fwd);
            const Vec3 high_pt = air_bandit->pos - bandit_fwd * 95.0f + Vec3{ 0.0f, 75.0f, 0.0f };
            const Vec3 yoyo_dir = normalize(
                lerp(normalize(high_pt - v.pos, horiz_b), normalize(horiz_b * 0.68f + Vec3{ 0.0f, 0.73f, 0.0f }, horiz_b), 0.45f),
                v.basis_fwd);
            float post_agl = cur_agl;
            steer_jet_6dof(v, yoyo_dir, 118.0f, 7.0f, 3.2f, true, 55.0f, 26.0f, ctx, post_agl);
            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }

        if (st.maneuver == BfmManeuver::Immelmann && st.maneuver_timer > 0.0f) {
            // Steep climbing half-loop reversal to regain altitude & turn back onto bandit!
            const Vec3 rev_dir = (st.maneuver_timer > 1.1f)
                ? normalize(v.basis_fwd * 0.42f + Vec3{ 0.0f, 0.90f, 0.0f }, { 0.0f, 1.0f, 0.0f })
                : normalize(dir_to_b * 0.82f + Vec3{ 0.0f, 0.35f, 0.0f }, dir_to_b);
            float post_agl = cur_agl;
            steer_jet_6dof(v, rev_dir, 132.0f, 7.4f, 3.4f, true, 58.0f, 28.0f, ctx, post_agl);
            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }

        // Trigger HighYoYo on overshoot / tight merge (< 175m with high closure or high aspect)!
        if (dist < 175.0f && (closing_mps > 20.0f || aspect_cos < 0.35f)) {
            st.maneuver_timer = 2.1f;
            record_maneuver_transition(st, BfmManeuver::HighYoYo, ctx.telemetry);
            const Vec3 yoyo_dir = normalize(dir_to_b * 0.55f + Vec3{ 0.0f, 0.83f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            float post_agl = cur_agl;
            steer_jet_6dof(v, yoyo_dir, 122.0f, 7.0f, 3.2f, true, 55.0f, 26.0f, ctx, post_agl);
            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }

        // Trigger Immelmann reversal when bandit is behind us (< 260m, nose_dot < -0.35) and we have speed!
        if (dist < 260.0f && nose_dot < -0.35f && st.energy_mps > 92.0f && cur_agl > 62.0f) {
            st.maneuver_timer = 2.2f;
            record_maneuver_transition(st, BfmManeuver::Immelmann, ctx.telemetry);
            const Vec3 imm_dir = normalize(v.basis_fwd * 0.45f + Vec3{ 0.0f, 0.89f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            float post_agl = cur_agl;
            steer_jet_6dof(v, imm_dir, 134.0f, 7.5f, 3.4f, true, 58.0f, 28.0f, ctx, post_agl);
            if (ctx.telemetry) {
                ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
                ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
            }
            return;
        }

        // Pure 3D Lead-Angle Pursuit!
        record_maneuver_transition(st, BfmManeuver::LeadPursuit, ctx.telemetry);

        const float tof = clamp_val(dist / 540.0f, 0.06f, 1.15f);
        Vec3 intercept = air_bandit->pos + air_bandit->vel * tof;
        const float int_ground = sample_surface_y(ctx.terrain, intercept.x, intercept.z);
        intercept.y = std::max(intercept.y, int_ground + 52.0f);

        const Vec3 want_dir = normalize(intercept - v.pos, v.basis_fwd);
        const float desired_spd = (dist > 340.0f) ? (is_a10 ? 116.0f : 138.0f) : (is_a10 ? 96.0f : 114.0f);
        const bool use_ab = (dist > 280.0f || nose_dot < 0.72f);

        float post_agl = cur_agl;
        steer_jet_6dof(v, want_dir, desired_spd, is_a10 ? 5.8f : 7.4f, 3.2f, use_ab, 48.0f, 24.0f, ctx, post_agl);

        // 20mm/30mm Lead-Computed Cannon Bursts (< 420m, < 14 deg off-nose!)
        const Vec3 to_int = intercept - v.pos;
        const float int_dist = std::max(length(to_int), 1.0f);
        const Vec3 int_n = to_int / int_dist;
        const float off_nose_cos = dot(v.basis_fwd, int_n);

        if (dist < 420.0f && off_nose_cos > std::cos(deg_to_rad(14.0f)) &&
            v.ai_fire_cd <= 0.0f && v.primary_ammo > 0 && ctx.out_proj) {
            const auto& cspec = assets::GetTcVehicleWeaponSpec(
                is_a10 ? TcVehicleWeaponRole::Gau8Cannon : TcVehicleWeaponRole::JetCannon);
            --v.primary_ammo;
            v.ai_fire_cd = std::max(0.045f, 60.0f / std::max(1.0f, cspec.rate_of_fire_rpm) * 2.0f);
            const float side = (v.barrel_toggle++ & 1u) ? 1.15f : -1.15f;
            const Vec3 muzzle = v.pos + v.basis_fwd * 6.0f + v.basis_right * side - v.basis_up * 0.25f;
            const float disp_rad = deg_to_rad(cspec.disp_min_deg);
            const Vec3 shot_dir = normalize(int_n + (v.basis_right * ace_rand_signed(rng) + v.basis_up * ace_rand_signed(rng)) * disp_rad, int_n);

            ProjectileSpawnReq pr;
            pr.origin = muzzle;
            pr.vel = shot_dir * cspec.muzzle_speed_mps + v.vel * 0.28f;
            pr.color = (v.team == 1) ? Vec4{ 1.0f, 0.90f, 0.50f, 0.94f } : Vec4{ 1.0f, 0.52f, 0.22f, 0.94f };
            pr.damage = std::max(40.0f, cspec.start_damage);
            pr.start_damage = std::max(40.0f, cspec.start_damage);
            pr.end_damage = std::max(20.0f, cspec.end_damage);
            pr.falloff_start_m = cspec.falloff_start_m;
            pr.falloff_end_m = cspec.falloff_end_m;
            pr.drag_coeff = cspec.drag_coeff;
            pr.splash_radius = 0.0f;   // Sprint 41: Pure kinetic lead cannon rounds (NO missile fireballs!)
            pr.splash_impulse = 0.0f;
            pr.thickness = is_a10 ? 0.064f : 0.052f;
            pr.intensity = 3.1f;
            pr.gravity = cspec.gravity_mps2;
            pr.max_life = 2.4f;
            pr.team = static_cast<uint8_t>(v.team);
            pr.weapon_type = is_a10 ? 5u : 4u;
            pr.owner_is_player = false;
            ctx.out_proj->push_back(pr);

            if (ctx.out_part) {
                ParticleSpawnReq mf;
                mf.pos = muzzle;
                mf.vel = v.vel;
                mf.color = pr.color;
                mf.size = 0.85f;
                mf.life = 0.06f;
                mf.type = ParticleType::MuzzleFlash;
                mf.emissive = 4.2f;
                ctx.out_part->push_back(mf);
            }

            if (ctx.out_audio && ctx.out_audio->size() < 36u && (v.barrel_toggle & 3u) == 0u) {
                AudioEvent ae;
                ae.type = SoundEventType::StealthHeliCannon;
                ae.pos = muzzle;
                ae.velocity = v.vel;
                ae.volume = 0.78f;
                ae.pitch = 1.24f + ace_next_f01(rng) * 0.12f;
                ae.max_dist = 380.0f;
                ctx.out_audio->push_back(std::move(ae));
            }
        }

        // Launch real A2A HomingMissile (AIM-9 / R-73) strictly in TC2 envelope (140m..375m, <= 15 deg cone, finite 6 missiles!)
        if (!is_a10 && dist >= 140.0f && dist <= 375.0f &&
            off_nose_cos > std::cos(deg_to_rad(15.0f)) &&
            st.missile_cooldown <= 0.0f && v.secondary_ammo > 0 && ctx.out_proj) {
            --v.secondary_ammo;
            st.missile_cooldown = 7.0f; // Balanced symmetric missile tempo so both US & OPFOR jets score kills!
            const float wing_side = (v.barrel_toggle++ & 1u) ? 3.2f : -3.2f;
            const Vec3 pylon = v.pos + v.basis_fwd * 1.4f + v.basis_right * wing_side - v.basis_up * 0.55f;

            ProjectileSpawnReq msl;
            msl.origin = pylon;
            msl.vel = v.basis_fwd * std::max(235.0f, v.airspeed + 95.0f);
            msl.color = (v.team == 1) ? Vec4{ 1.0f, 0.78f, 0.25f, 1.0f } : Vec4{ 1.0f, 0.42f, 0.14f, 1.0f };
            msl.damage = 265.0f;
            msl.splash_radius = 6.0f;
            msl.splash_impulse = 16.0f;
            msl.thickness = 0.32f;
            msl.intensity = 11.0f;
            msl.gravity = 0.4f;
            msl.max_life = 4.8f;
            msl.team = static_cast<uint8_t>(v.team);
            msl.weapon_type = 2u;
            msl.owner_is_player = false;
            msl.homing_target_veh_id = air_bandit->id;
            msl.is_enemy_sam = (air_bandit->id == ctx.player_vehicle_id);
            ctx.out_proj->push_back(msl);

            if (ctx.telemetry) ++ctx.telemetry->ai_a2a_missiles_fired;

            if (ctx.out_audio && ctx.out_audio->size() < 40u) {
                AudioEvent ae;
                ae.type = SoundEventType::RocketLaunch;
                ae.sound_name = "sam_launch";
                ae.pos = pylon;
                ae.velocity = v.vel;
                ae.volume = 0.95f;
                ae.pitch = 1.12f;
                ae.max_dist = 650.0f;
                ctx.out_audio->push_back(std::move(ae));
            }
        }

        if (ctx.telemetry) {
            ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
            ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
        }
        return;
    }

    // ------------------------------------------------------------------------
    // Priority 5: Combat Air Patrol (CAP Figure-8 Sweep — Zero Circular Orbits!)
    // ------------------------------------------------------------------------
    record_maneuver_transition(st, BfmManeuver::Patrol, ctx.telemetry);
    st.target_vehicle_id = -1;
    v.ai_orbit_phase += dt * 0.28f;

    // Lissajous figure-8 CAP sweep across the battlefront at varied altitude!
    const float span_x = 240.0f + static_cast<float>((v.id * 41) % 80);
    const float span_z = 175.0f + static_cast<float>((v.id * 29) % 70);
    const float cap_x = ctx.battlefront_center.x + std::sin(v.ai_orbit_phase) * span_x;
    const float cap_z = ctx.battlefront_center.z + std::sin(v.ai_orbit_phase * 2.0f) * span_z;
    const float cap_g = sample_surface_y(ctx.terrain, cap_x, cap_z);
    const float cap_y = cap_g + (is_a10 ? 95.0f : 118.0f) + std::cos(v.ai_orbit_phase * 1.5f) * 22.0f;

    const Vec3 want_dir = normalize(Vec3{ cap_x, cap_y, cap_z } - v.pos, v.basis_fwd);
    float post_agl = cur_agl;
    steer_jet_6dof(v, want_dir, is_a10 ? 94.0f : 108.0f, 4.5f, 2.2f, false, 52.0f, 24.0f, ctx, post_agl);
    if (ctx.telemetry) {
        ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
        ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, post_agl);
    }
}

// ============================================================================
// Nap-of-the-Earth (NOE) Attack Chopper AI (AH-64 Apache, Mi-24 Hind)
// ============================================================================
void UpdateNoeAttackChopper(VehicleEntity& v, AcePilotContext& ctx) {
    const float dt = clamp_val(ctx.dt, 0.001f, 0.05f);
    AcePilotState& st = v.ace_ai;
    uint64_t local_rng = 0x40E4C0DE87654321ULL ^ static_cast<uint64_t>(v.id * 613);
    uint64_t& rng = ctx.rng ? *ctx.rng : local_rng;

    if (v.primary_ammo_max <= 0) {
        init_vehicle_ammo(v);
    }
    const bool has_terrain = (ctx.terrain && ctx.terrain->valid());
    const float half_x = has_terrain ? ctx.terrain->world_size_x * 0.45f : 460.0f;
    const float half_z = has_terrain ? ctx.terrain->world_size_z * 0.45f : 460.0f;

    st.flare_cooldown = std::max(0.0f, st.flare_cooldown - dt);
    st.maneuver_timer = std::max(0.0f, st.maneuver_timer - dt);
    v.ai_fire_cd = std::max(0.0f, v.ai_fire_cd - dt);

    if (st.flare_burst_remaining > 0u) {
        st.flare_burst_gap -= dt;
        if (st.flare_burst_gap <= 0.0f) {
            if (ctx.out_flares && ctx.out_part) {
                emit_single_ai_flare(v, static_cast<int>(st.flare_burst_remaining), rng, *ctx.out_flares, *ctx.out_part, ctx.telemetry);
            }
            --st.flare_burst_remaining;
            st.flare_burst_gap = 0.20f;
        }
    }

    // 1. Acquire / Refresh Enemy Armor or Hot Influence-Map Cluster Target
    const VehicleEntity* armor_tgt = select_enemy_vehicle(v, ctx, 620.0f, false, true);
    Vec3 tgt_pos = ctx.battlefront_center;
    bool has_target = false;
    if (armor_tgt) {
        tgt_pos = armor_tgt->pos;
        st.target_vehicle_id = armor_tgt->id;
        has_target = true;
    } else if (ctx.influence && ctx.influence->Valid()) {
        if (QueryHotEnemyGroundCluster(*ctx.influence, static_cast<uint8_t>(v.team), ctx.terrain, v.pos, tgt_pos)) {
            st.target_vehicle_id = -1;
            has_target = true;
        }
    }
    if (!has_target) {
        tgt_pos = ctx.battlefront_center;
        tgt_pos.y = sample_surface_y(ctx.terrain, tgt_pos.x, tgt_pos.z);
    }
    st.cas_target_pos = tgt_pos;

    // 2. SAM / Missile Threat Reaction -> Pop Decoy Flares & Drop to NOE Egress!
    const MissileThreatInfo threat = detect_missile_threat(v, ctx, 480.0f);
    if (threat.inbound || threat.radar_lock) {
        if (st.flare_cooldown <= 0.0f && v.flares_cd <= 0.0f && ctx.out_flares && ctx.out_part && ctx.out_audio) {
            SpawnAiDecoyFlareBurst(v, 4, rng, *ctx.out_flares, *ctx.out_part, *ctx.out_audio, ctx.telemetry);
            st.flare_burst_remaining = 1u;
            st.flare_burst_gap = 0.22f;
            st.flare_cooldown = 5.0f;
            v.flares_cd = 5.0f;
        }
        if (st.maneuver != BfmManeuver::NoeEgress) {
            record_maneuver_transition(st, BfmManeuver::NoeEgress, ctx.telemetry);
            st.maneuver_timer = 4.0f;
            const Vec3 away = normalize(Vec3{ v.pos.x - threat.missile_pos.x, 0.0f, v.pos.z - threat.missile_pos.z }, { 1.0f, 0.0f, 0.0f });
            const Vec3 lat{ -away.z * st.break_dir_sign, 0.0f, away.x * st.break_dir_sign };
            st.noe_waypoint = {
                clamp_val(v.pos.x + (away.x * 0.65f + lat.x * 0.75f) * 165.0f, -half_x, half_x),
                0.0f,
                clamp_val(v.pos.z + (away.z * 0.65f + lat.z * 0.75f) * 165.0f, -half_z, half_z)
            };
        }
    }

    // 3. NOE State Machine Transitions: NoeTransit -> NoePopupAmbush -> NoeEgress -> NoeTransit
    const float dx_t = tgt_pos.x - v.pos.x;
    const float dz_t = tgt_pos.z - v.pos.z;
    const float dist_to_tgt = std::sqrt(dx_t * dx_t + dz_t * dz_t);

    if (!st.initialized || (st.maneuver != BfmManeuver::NoeTransit &&
                            st.maneuver != BfmManeuver::NoePopupAmbush &&
                            st.maneuver != BfmManeuver::NoeEgress)) {
        record_maneuver_transition(st, BfmManeuver::NoeTransit, ctx.telemetry);
        st.maneuver_timer = 1.2f;
        st.noe_waypoint = tgt_pos;
    }

    float desired_agl = 20.0f;
    float desired_hspd = 30.0f;
    Vec3 move_goal = st.noe_waypoint;
    bool aim_at_target = false;

    if (st.maneuver == BfmManeuver::NoeTransit) {
        // Low terrain-following sneak (16..24m AGL) using TacticalInfluenceMap low-danger flank corridor!
        desired_agl = 20.0f;
        desired_hspd = 32.0f;

        if (ctx.influence && ctx.influence->Valid() && (st.maneuver_timer <= 0.0f || length_sq(st.noe_waypoint) < 1.0f)) {
            float chosen_side = st.break_dir_sign;
            Vec3 flank_wp = ctx.influence->FindSafestFlankWaypoint(
                static_cast<uint8_t>(v.team), v.pos, tgt_pos, ctx.terrain, nullptr, &chosen_side);
            st.break_dir_sign = chosen_side;
            // Stand-off ~210m from target along the safe flank corridor for ambush setup
            const Vec3 from_t = normalize(Vec3{ flank_wp.x - tgt_pos.x, 0.0f, flank_wp.z - tgt_pos.z }, { 1.0f, 0.0f, 0.0f });
            st.noe_waypoint = {
                clamp_val(tgt_pos.x + from_t.x * 210.0f, -half_x, half_x),
                sample_surface_y(ctx.terrain, tgt_pos.x + from_t.x * 210.0f, tgt_pos.z + from_t.z * 210.0f),
                clamp_val(tgt_pos.z + from_t.z * 210.0f, -half_z, half_z)
            };
            st.maneuver_timer = 3.5f;
        }
        move_goal = st.noe_waypoint;

        // Enter Pop-Up Ambush once within 140..340m ambush envelope of enemy armor/infantry!
        if (has_target && dist_to_tgt >= 110.0f && dist_to_tgt <= 340.0f) {
            record_maneuver_transition(st, BfmManeuver::NoePopupAmbush, ctx.telemetry);
            st.maneuver_timer = 3.8f;
            st.noe_waypoint = v.pos;
        }
    } else if (st.maneuver == BfmManeuver::NoePopupAmbush) {
        // Pop up smoothly to 32..42m AGL, pitch nose toward target, fire Hydra rockets & 30mm autocannon!
        desired_agl = 36.0f;
        desired_hspd = 9.0f;
        aim_at_target = true;

        // Lateral hover-strafe slightly so we aren't a sitting duck while firing
        const Vec3 to_t_h = normalize(Vec3{ dx_t, 0.0f, dz_t }, { 0.0f, 0.0f, 1.0f });
        const Vec3 strafe_r{ -to_t_h.z * st.break_dir_sign, 0.0f, to_t_h.x * st.break_dir_sign };
        move_goal = v.pos + strafe_r * 35.0f;
        if (dist_to_tgt < 130.0f) move_goal -= to_t_h * 45.0f;

        // Fire finite Hydra-70 rockets (16) & 30mm autocannon bursts once popped up (> 26m AGL)!
        const float cur_g = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
        const float cur_agl = v.pos.y - cur_g;
        if (cur_agl >= 25.0f && dist_to_tgt <= 420.0f && v.ai_fire_cd <= 0.0f &&
            (v.primary_ammo > 0 || v.secondary_ammo > 0) && ctx.out_proj) {
            const auto& hspec = assets::GetTcVehicleWeaponSpec(TcVehicleWeaponRole::HeliAutocannon);
            const bool want_hydra = ((v.barrel_toggle++ % 4u) == 0u);
            const bool fire_hydra = (want_hydra && v.secondary_ammo > 0) || (v.primary_ammo <= 0 && v.secondary_ammo > 0);
            if (fire_hydra) --v.secondary_ammo;
            else --v.primary_ammo;
            v.ai_fire_cd = fire_hydra ? 0.65f : std::max(0.08f, 60.0f / std::max(1.0f, hspec.rate_of_fire_rpm) * 1.4f);
            const Vec3 fwd_xz{ std::sin(v.yaw), 0.0f, std::cos(v.yaw) };
            const Vec3 rgt_xz{ std::cos(v.yaw), 0.0f, -std::sin(v.yaw) };
            const float pod_side = (v.barrel_toggle & 1u) ? 2.1f : -2.1f;
            const Vec3 muzzle = v.pos + fwd_xz * 3.0f + rgt_xz * pod_side - Vec3{ 0.0f, 0.65f, 0.0f };
            const Vec3 aim_pt = tgt_pos + Vec3{ ace_rand_signed(rng) * 3.2f, 1.4f, ace_rand_signed(rng) * 3.2f };
            const Vec3 aim_dir = normalize(aim_pt - muzzle, fwd_xz);

            ProjectileSpawnReq pr;
            pr.origin = muzzle;
            pr.vel = aim_dir * (fire_hydra ? 195.0f : hspec.muzzle_speed_mps);
            pr.color = fire_hydra ? Vec4{ 1.0f, 0.58f, 0.14f, 1.0f } : Vec4{ 1.0f, 0.88f, 0.46f, 0.92f };
            pr.damage = fire_hydra ? 225.0f : std::max(38.0f, hspec.start_damage);
            pr.start_damage = fire_hydra ? -1.0f : std::max(38.0f, hspec.start_damage);
            pr.end_damage = fire_hydra ? -1.0f : std::max(25.0f, hspec.end_damage);
            pr.falloff_start_m = hspec.falloff_start_m;
            pr.falloff_end_m = hspec.falloff_end_m;
            pr.drag_coeff = fire_hydra ? 0.0001f : hspec.drag_coeff;
            pr.splash_radius = fire_hydra ? 14.0f : 0.0f;  // Sprint 41: Hydra rockets explode; chopper guns are kinetic lead!
            pr.splash_impulse = fire_hydra ? 20.0f : 0.0f;
            pr.thickness = fire_hydra ? 0.26f : 0.052f;
            pr.intensity = fire_hydra ? 9.0f : 3.0f;
            pr.gravity = fire_hydra ? 4.2f : hspec.gravity_mps2;
            pr.max_life = 3.4f;
            pr.team = static_cast<uint8_t>(v.team);
            pr.weapon_type = fire_hydra ? 2u : 4u;
            pr.owner_is_player = false;
            ctx.out_proj->push_back(pr);

            if (ctx.telemetry) ++ctx.telemetry->noe_salvos_fired;

            if (ctx.out_audio && ctx.out_audio->size() < 36u) {
                AudioEvent ae;
                ae.type = fire_hydra ? SoundEventType::RocketLaunch : SoundEventType::StealthHeliCannon;
                if (fire_hydra) ae.sound_name = "heli_rocket";
                ae.pos = muzzle;
                ae.velocity = v.vel;
                ae.volume = 0.85f;
                ae.pitch = 0.95f + ace_next_f01(rng) * 0.10f;
                ae.max_dist = 360.0f;
                ctx.out_audio->push_back(std::move(ae));
            }
        }

        if (st.maneuver_timer <= 0.0f || dist_to_tgt > 400.0f) {
            record_maneuver_transition(st, BfmManeuver::NoeEgress, ctx.telemetry);
            st.maneuver_timer = 4.2f;
            st.break_dir_sign = -st.break_dir_sign;
            const Vec3 away_h = normalize(Vec3{ v.pos.x - tgt_pos.x, 0.0f, v.pos.z - tgt_pos.z }, { 1.0f, 0.0f, 0.0f });
            const Vec3 side_h{ -away_h.z * st.break_dir_sign, 0.0f, away_h.x * st.break_dir_sign };
            st.noe_waypoint = {
                clamp_val(v.pos.x + (away_h.x * 0.55f + side_h.x * 0.83f) * 165.0f, -half_x, half_x),
                0.0f,
                clamp_val(v.pos.z + (away_h.z * 0.55f + side_h.z * 0.83f) * 165.0f, -half_z, half_z)
            };
        }
    } else {
        // NoeEgress: drop smoothly back behind terrain cover at 16..22m AGL!
        desired_agl = 18.0f;
        desired_hspd = 34.0f;
        move_goal = st.noe_waypoint;

        const float eg_dx = st.noe_waypoint.x - v.pos.x;
        const float eg_dz = st.noe_waypoint.z - v.pos.z;
        if (st.maneuver_timer <= 0.0f || (eg_dx * eg_dx + eg_dz * eg_dz) < 35.0f * 35.0f) {
            record_maneuver_transition(st, BfmManeuver::NoeTransit, ctx.telemetry);
            st.maneuver_timer = 0.0f; // Force fresh safest-flank query!
        }
    }

    // 4. Smooth Helicopter Flight Physics with Strict Terrain-Following Clearance!
    const float mdx = move_goal.x - v.pos.x;
    const float mdz = move_goal.z - v.pos.z;
    const float mdist = std::sqrt(mdx * mdx + mdz * mdz);

    Vec3 want_vel{};
    if (mdist > 2.0f) {
        const float spd = std::min(desired_hspd, mdist * 0.85f + 4.0f);
        want_vel.x = (mdx / mdist) * spd;
        want_vel.z = (mdz / mdist) * spd;
    }

    // Predictive terrain-following lookahead so NOE choppers glide smoothly over ridges/palms without ever clipping!
    const float g0 = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
    const float g1 = sample_surface_y(ctx.terrain,
        clamp_val(v.pos.x + want_vel.x * 0.85f, -half_x, half_x),
        clamp_val(v.pos.z + want_vel.z * 0.85f, -half_z, half_z));
    const float g2 = sample_surface_y(ctx.terrain,
        clamp_val(v.pos.x + want_vel.x * 1.60f, -half_x, half_x),
        clamp_val(v.pos.z + want_vel.z * 1.60f, -half_z, half_z));
    const float target_y = std::max(g0, std::max(g1, g2)) + desired_agl;
    want_vel.y = clamp_val((target_y - v.pos.y) * 1.65f, -12.0f, 16.0f);

    v.vel = lerp(v.vel, want_vel, saturate(dt * 3.0f));
    v.pos += v.vel * dt;
    v.pos.x = clamp_val(v.pos.x, -half_x, half_x);
    v.pos.z = clamp_val(v.pos.z, -half_z, half_z);

    // Strict terrain/water clearance clamp (min 13m AGL in flight)
    const float post_ground = sample_surface_y(ctx.terrain, v.pos.x, v.pos.z);
    if (v.pos.y < post_ground + 13.0f) {
        v.pos.y = post_ground + 13.0f;
        if (v.vel.y < 0.0f) v.vel.y = 0.0f;
    }

    // Yaw toward combat target during Pop-Up Ambush, or along flight vector during Transit/Egress
    const float desired_yaw = aim_at_target
        ? std::atan2(dx_t, dz_t)
        : ((mdist > 4.0f) ? std::atan2(mdx, mdz) : v.yaw);
    const float yaw_diff = wrap_angle(desired_yaw - v.yaw);
    v.yaw = wrap_angle(v.yaw + clamp_val(yaw_diff, -2.2f * dt, 2.2f * dt));

    const float hspd = std::sqrt(v.vel.x * v.vel.x + v.vel.z * v.vel.z);
    const float desired_pitch = aim_at_target
        ? -0.14f // Nose pitched down onto enemy armor during popup ambush!
        : clamp_val(-hspd * 0.0068f, -0.26f, 0.12f);
    const float desired_roll = clamp_val(-yaw_diff * 0.50f, -0.46f, 0.46f);
    v.pitch = lerp(v.pitch, desired_pitch, saturate(dt * 4.0f));
    v.roll = lerp(v.roll, desired_roll, saturate(dt * 4.0f));
    v.airspeed = length(v.vel);
    v.rotor_rpm = 32.0f;
    v.grounded = false;

    if (ctx.telemetry) {
        ++ctx.telemetry->active_maneuver_counts[static_cast<size_t>(st.maneuver)];
        ctx.telemetry->min_ai_aircraft_agl = std::min(ctx.telemetry->min_ai_aircraft_agl, v.pos.y - post_ground);
    }
}

} // namespace turncoat::sim
