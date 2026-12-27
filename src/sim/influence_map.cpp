#include "influence_map.h"
#include "player_and_vehicles.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

void TacticalInfluenceMap::ClearAll() {
    ClearDynamic();
    cover_quality_.fill(0.0f);
}

void TacticalInfluenceMap::ClearDynamic() {
    danger_t1_.fill(0.0f);
    danger_t2_.fill(0.0f);
    force_t1_.fill(0.0f);
    force_t2_.fill(0.0f);
    armor_threat_t1_.fill(0.0f);
    armor_threat_t2_.fill(0.0f);
}

void TacticalInfluenceMap::Init(float world_size_x, float world_size_z, const StaticCollider* collider) {
    world_size_x_ = std::max(64.0f, world_size_x);
    world_size_z_ = std::max(64.0f, world_size_z);
    min_x_ = -world_size_x_ * 0.5f;
    min_z_ = -world_size_z_ * 0.5f;
    cell_w_ = world_size_x_ / static_cast<float>(kDim);
    cell_d_ = world_size_z_ / static_cast<float>(kDim);
    inv_cell_w_ = static_cast<float>(kDim) / world_size_x_;
    inv_cell_d_ = static_cast<float>(kDim) / world_size_z_;
    initialized_ = true;

    ClearAll();
    if (collider != nullptr) {
        PrecomputeCoverQuality(*collider);
    }
}

void TacticalInfluenceMap::PrecomputeCoverQuality(const StaticCollider& collider) {
    cover_quality_.fill(0.0f);
    const auto& nodes = collider.CoverNodes();
    if (nodes.empty()) return;

    for (const auto& cn : nodes) {
        const uint32_t idx = CellIndex(cn.pos.x, cn.pos.z);
        // Full wall/corner cover scores slightly richer than waist-high low cover
        const float w = (cn.low_cover == 0u) ? 0.16f : 0.12f;
        cover_quality_[idx] = std::min(1.0f, cover_quality_[idx] + w);
    }

    // Light 3x3 Gaussian smooth so street lanes adjacent to building walls know cover is within reach
    DiffuseAndDecayChannel(cover_quality_, diff_scratch_, 0.35f, 1.0f);
}

void TacticalInfluenceMap::DepositCasualty(uint8_t victim_team, float wx, float wz, float severity) {
    if (!initialized_ || severity <= 0.0f) return;
    auto& dst = (victim_team == 1u) ? danger_t1_ : danger_t2_;
    const int cx = CellX(wx);
    const int cz = CellZ(wz);
    const uint32_t cidx = static_cast<uint32_t>(cz * kDim + cx);
    dst[cidx] = std::min(1.0f, dst[cidx] + severity);

    // Subtle immediate 4-neighbor splash so chokepoint casualties start radiating immediately
    const float side_s = severity * 0.25f;
    if (cx > 0) dst[cidx - 1u] = std::min(1.0f, dst[cidx - 1u] + side_s);
    if (cx + 1 < kDim) dst[cidx + 1u] = std::min(1.0f, dst[cidx + 1u] + side_s);
    if (cz > 0) dst[cidx - static_cast<uint32_t>(kDim)] = std::min(1.0f, dst[cidx - static_cast<uint32_t>(kDim)] + side_s);
    if (cz + 1 < kDim) dst[cidx + static_cast<uint32_t>(kDim)] = std::min(1.0f, dst[cidx + static_cast<uint32_t>(kDim)] + side_s);
}

void TacticalInfluenceMap::DepositExplosion(
    uint8_t attacker_team, float wx, float wz, float radius_m, float intensity)
{
    if (!initialized_ || intensity <= 0.0f) return;
    const float eff_r = std::max(radius_m, std::max(cell_w_, cell_d_) * 0.75f);
    const float inv_r2 = 1.0f / (eff_r * eff_r);

    const int x0 = CellX(wx - eff_r);
    const int x1 = CellX(wx + eff_r);
    const int z0 = CellZ(wz - eff_r);
    const int z1 = CellZ(wz + eff_r);

    const float mult_t1 = (attacker_team == 2u) ? 1.0f : ((attacker_team == 0u) ? 1.0f : 0.30f);
    const float mult_t2 = (attacker_team == 1u) ? 1.0f : ((attacker_team == 0u) ? 1.0f : 0.30f);

    for (int cz = z0; cz <= z1; ++cz) {
        const float cell_cz = min_z_ + (static_cast<float>(cz) + 0.5f) * cell_d_;
        const float dz = cell_cz - wz;
        const uint32_t row = static_cast<uint32_t>(cz * kDim);
        for (int cx = x0; cx <= x1; ++cx) {
            const float cell_cx = min_x_ + (static_cast<float>(cx) + 0.5f) * cell_w_;
            const float dx = cell_cx - wx;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= eff_r * eff_r) continue;
            const float fall = 1.0f - (d2 * inv_r2);
            const float add = intensity * fall;
            const uint32_t idx = row + static_cast<uint32_t>(cx);
            danger_t1_[idx] = std::min(1.0f, danger_t1_[idx] + add * mult_t1);
            danger_t2_[idx] = std::min(1.0f, danger_t2_[idx] + add * mult_t2);
        }
    }
}

void TacticalInfluenceMap::DepositGunfire(uint8_t shooter_team, float wx, float wz, float intensity) {
    if (!initialized_ || intensity <= 0.0f) return;
    // Gunfire projects danger onto the OPPOSING team
    auto& dst = (shooter_team == 1u) ? danger_t2_ : danger_t1_;
    const uint32_t idx = CellIndex(wx, wz);
    dst[idx] = std::min(1.0f, dst[idx] + intensity);
}

void TacticalInfluenceMap::DepositArmorThreat(
    uint8_t attacker_team, float wx, float wz, float radius_m, float strength)
{
    if (!initialized_ || strength <= 0.0f) return;
    if (attacker_team != 1u && attacker_team != 2u) return;

    auto& dst = (attacker_team == 1u) ? armor_threat_t2_ : armor_threat_t1_;
    const float eff_r = std::max(radius_m, 16.0f);
    const float inv_r = 1.0f / eff_r;
    const float r2 = eff_r * eff_r;

    const int x0 = CellX(wx - eff_r);
    const int x1 = CellX(wx + eff_r);
    const int z0 = CellZ(wz - eff_r);
    const int z1 = CellZ(wz + eff_r);

    for (int cz = z0; cz <= z1; ++cz) {
        const float cell_cz = min_z_ + (static_cast<float>(cz) + 0.5f) * cell_d_;
        const float dz = cell_cz - wz;
        const uint32_t row = static_cast<uint32_t>(cz * kDim);
        for (int cx = x0; cx <= x1; ++cx) {
            const float cell_cx = min_x_ + (static_cast<float>(cx) + 0.5f) * cell_w_;
            const float dx = cell_cx - wx;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= r2) continue;
            const float fall = 1.0f - std::sqrt(d2) * inv_r;
            const uint32_t idx = row + static_cast<uint32_t>(cx);
            dst[idx] = std::min(1.0f, std::max(dst[idx], strength * (0.25f + 0.75f * fall)));
        }
    }
}

void TacticalInfluenceMap::DiffuseAndDecayChannel(
    std::array<float, kNumCells>& channel,
    std::array<float, kNumCells>& scratch,
    float alpha,
    float decay)
{
    // 3x3 Gaussian kernel [1 2 1; 2 4 2; 1 2 1] / 16 blended by alpha, then multiplied by decay.
    const float keep = 1.0f - alpha;
    for (int z = 0; z < kDim; ++z) {
        const int zm = (z > 0) ? (z - 1) : 0;
        const int zp = (z + 1 < kDim) ? (z + 1) : (kDim - 1);
        const uint32_t r0 = static_cast<uint32_t>(zm * kDim);
        const uint32_t r1 = static_cast<uint32_t>(z * kDim);
        const uint32_t r2 = static_cast<uint32_t>(zp * kDim);

        for (int x = 0; x < kDim; ++x) {
            const uint32_t xm = static_cast<uint32_t>((x > 0) ? (x - 1) : 0);
            const uint32_t xc = static_cast<uint32_t>(x);
            const uint32_t xp = static_cast<uint32_t>((x + 1 < kDim) ? (x + 1) : (kDim - 1));

            const float center = channel[r1 + xc];
            const float gauss = (
                channel[r0 + xm] + 2.0f * channel[r0 + xc] + channel[r0 + xp] +
                2.0f * channel[r1 + xm] + 4.0f * center + 2.0f * channel[r1 + xp] +
                channel[r2 + xm] + 2.0f * channel[r2 + xc] + channel[r2 + xp]
            ) * (1.0f / 16.0f);

            float v = (keep * center + alpha * gauss) * decay;
            if (v < 0.001f) v = 0.0f;
            scratch[r1 + xc] = std::min(1.0f, v);
        }
    }
    channel = scratch;
}

void TacticalInfluenceMap::StepDecayAndDiffusion(float dt_sec) {
    if (!initialized_ || dt_sec <= 0.0f) return;
    // Exponential decay with half-life ~14 seconds (ln(2) / 14 = 0.04951)
    const float decay = std::exp(-dt_sec * (0.69314718f / kDangerHalfLifeSec));
    const float alpha = clamp_val(dt_sec * 1.15f, 0.05f, 0.45f);
    DiffuseAndDecayChannel(danger_t1_, diff_scratch_, alpha, decay);
    DiffuseAndDecayChannel(danger_t2_, diff_scratch_, alpha, decay);
}

void TacticalInfluenceMap::RebuildForceDensity(
    const float* pos_x,
    const float* pos_z,
    const uint8_t* team,
    const uint8_t* alive,
    uint32_t count)
{
    if (!initialized_) return;
    force_t1_.fill(0.0f);
    force_t2_.fill(0.0f);
    if (!pos_x || !pos_z || !team || !alive || count == 0u) return;

    for (uint32_t i = 0; i < count; ++i) {
        if (alive[i] == 0u) continue;
        const uint32_t idx = CellIndex(pos_x[i], pos_z[i]);
        if (team[i] == 1u) {
            force_t1_[idx] += 1.0f;
        } else if (team[i] == 2u) {
            force_t2_[idx] += 1.0f;
        }
    }

    // Smooth with 3x3 Gaussian (no clamp to 1.0 so counts stay proportional for force ratio!)
    auto smooth_force = [&](std::array<float, kNumCells>& f) {
        for (int z = 0; z < kDim; ++z) {
            const int zm = (z > 0) ? (z - 1) : 0;
            const int zp = (z + 1 < kDim) ? (z + 1) : (kDim - 1);
            const uint32_t r0 = static_cast<uint32_t>(zm * kDim);
            const uint32_t r1 = static_cast<uint32_t>(z * kDim);
            const uint32_t r2 = static_cast<uint32_t>(zp * kDim);
            for (int x = 0; x < kDim; ++x) {
                const uint32_t xm = static_cast<uint32_t>((x > 0) ? (x - 1) : 0);
                const uint32_t xc = static_cast<uint32_t>(x);
                const uint32_t xp = static_cast<uint32_t>((x + 1 < kDim) ? (x + 1) : (kDim - 1));
                const float c = f[r1 + xc];
                const float g = (
                    f[r0 + xm] + 2.0f * f[r0 + xc] + f[r0 + xp] +
                    2.0f * f[r1 + xm] + 4.0f * c + 2.0f * f[r1 + xp] +
                    f[r2 + xm] + 2.0f * f[r2 + xc] + f[r2 + xp]
                ) * (1.0f / 16.0f);
                diff_scratch_[r1 + xc] = 0.55f * c + 0.45f * g;
            }
        }
        f = diff_scratch_;
    };
    smooth_force(force_t1_);
    smooth_force(force_t2_);
}

void TacticalInfluenceMap::RebuildArmorThreat(const std::vector<VehicleEntity>& vehicles) {
    if (!initialized_) return;
    armor_threat_t1_.fill(0.0f);
    armor_threat_t2_.fill(0.0f);

    for (const auto& v : vehicles) {
        if (v.is_wreck || v.hp <= 0.0f) continue;
        if (v.team != 1 && v.team != 2) continue;

        float strength = 0.0f;
        float radius_m = 48.0f;
        switch (v.kind) {
            case VehicleKind::Tank:
                strength = 1.00f;
                radius_m = 52.0f;
                break;
            case VehicleKind::MobileAA:
                strength = 0.92f;
                radius_m = 50.0f;
                break;
            case VehicleKind::A10Warthog:
                strength = 0.90f;
                radius_m = 56.0f;
                break;
            case VehicleKind::Heli:
            case VehicleKind::StealthHeli:
                strength = 0.85f;
                radius_m = 50.0f;
                break;
            case VehicleKind::Jet:
                strength = 0.68f;
                radius_m = 48.0f;
                break;
            case VehicleKind::BlackHawk:
                strength = 0.58f;
                radius_m = 42.0f;
                break;
            case VehicleKind::Jeep:
            case VehicleKind::Interceptor:
            case VehicleKind::ATeamVan:
            case VehicleKind::Boat:
                strength = 0.35f;
                radius_m = 30.0f;
                break;
            default:
                strength = 0.30f;
                radius_m = 30.0f;
                break;
        }

        // For fast fixed-wing/rotorcraft, project slightly ahead along velocity vector for strafing runs!
        float tx = v.pos.x;
        float tz = v.pos.z;
        if (is_aircraft_kind(v.kind)) {
            tx += v.vel.x * 0.45f;
            tz += v.vel.z * 0.45f;
        }
        DepositArmorThreat(static_cast<uint8_t>(v.team), tx, tz, radius_m, strength);
    }
}

float TacticalInfluenceMap::PeakDanger() const {
    float peak = 0.0f;
    for (uint32_t i = 0; i < kNumCells; ++i) {
        if (danger_t1_[i] > peak) peak = danger_t1_[i];
        if (danger_t2_[i] > peak) peak = danger_t2_[i];
    }
    return peak;
}

Vec3 TacticalInfluenceMap::FindSafestFlankWaypoint(
    uint8_t team,
    const Vec3& from,
    const Vec3& goal,
    const TerrainData* terrain,
    const RuntimeNavGraph* nav,
    float* out_chosen_side) const
{
    const float dx = goal.x - from.x;
    const float dz = goal.z - from.z;
    const float dist = std::sqrt(dx * dx + dz * dz);
    float fwd_x = 0.0f;
    float fwd_z = 1.0f;
    if (dist > 1.0f) {
        fwd_x = dx / dist;
        fwd_z = dz / dist;
    }

    const float perp_x = -fwd_z;
    const float perp_z = fwd_x;

    const bool has_terrain = (terrain != nullptr && terrain->valid());
    const float half_x = has_terrain ? (terrain->world_size_x * 0.45f) : (world_size_x_ * 0.45f);
    const float half_z = has_terrain ? (terrain->world_size_z * 0.45f) : (world_size_z_ * 0.45f);

    struct ArcSpec {
        float along;
        float offset_m;
        float side;
    };
    const float scale_d = clamp_val(dist * 0.45f, 38.0f, 125.0f);
    const ArcSpec arcs[6] = {
        { 0.50f, scale_d * 0.70f,  1.0f }, // Left mid flank
        { 0.50f, scale_d * 0.70f, -1.0f }, // Right mid flank
        { 0.55f, scale_d * 1.10f,  1.0f }, // Left deep flank
        { 0.55f, scale_d * 1.10f, -1.0f }, // Right deep flank
        { 0.65f, scale_d * 0.85f,  1.0f }, // Left forward hook
        { 0.65f, scale_d * 0.85f, -1.0f }  // Right forward hook
    };

    float best_score = -1e9f;
    Vec3 best_wp = goal;
    float best_side = 1.0f;

    for (const auto& a : arcs) {
        const float wx = clamp_val(from.x + dx * a.along + perp_x * a.side * a.offset_m, -half_x, half_x);
        const float wz = clamp_val(from.z + dz * a.along + perp_z * a.side * a.offset_m, -half_z, half_z);

        float wy = goal.y;
        bool is_wet = false;
        if (has_terrain) {
            wy = terrain->sample_height(wx, wz);
            is_wet = (wy < terrain->water_height - 0.15f);
            if (is_wet) wy = terrain->water_height;
        }

        // Sample 3 waypoints along the flanking corridor: leg1 midpoint, apex W, leg2 midpoint
        const float m1x = 0.5f * (from.x + wx);
        const float m1z = 0.5f * (from.z + wz);
        const float m2x = 0.5f * (wx + goal.x);
        const float m2z = 0.5f * (wz + goal.z);

        const float avg_danger = (
            SampleDanger(team, m1x, m1z) +
            SampleDanger(team, wx, wz) +
            SampleDanger(team, m2x, m2z)) * (1.0f / 3.0f);
        const float avg_armor = (
            SampleArmorThreat(team, m1x, m1z) +
            SampleArmorThreat(team, wx, wz) +
            SampleArmorThreat(team, m2x, m2z)) * (1.0f / 3.0f);
        const float avg_cover = (
            SampleCoverQuality(m1x, m1z) +
            SampleCoverQuality(wx, wz) +
            SampleCoverQuality(m2x, m2z)) * (1.0f / 3.0f);

        // Favor lower danger, lower armor threat, richer cover, and dry land!
        float score = -3.8f * avg_danger - 2.1f * avg_armor + 1.1f * avg_cover - 0.0015f * a.offset_m;
        if (is_wet) score -= 6.5f;

        if (score > best_score) {
            best_score = score;
            best_wp = { wx, wy, wz };
            best_side = a.side;
        }
    }

    if (nav != nullptr && nav->valid()) {
        const uint32_t nn = nav->find_nearest_node(best_wp.x, best_wp.z, true);
        if (nn != RuntimeNavGraph::kInvalidNode) {
            best_wp = { nav->node_x[nn], nav->node_y[nn], nav->node_z[nn] };
        }
    }

    if (out_chosen_side != nullptr) {
        *out_chosen_side = best_side;
    }
    return best_wp;
}

} // namespace turncoat::sim
