#pragma once

#include "../core/math.h"
#include "../core/types.h"
#include "nav_pathfinder.h"
#include "static_collider.h"

#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

struct VehicleEntity;

// ============================================================================
// Sprint 19: Multi-Channel Real-Time Tactical Influence Map (64x64 = 4,096 cells)
// ============================================================================
// Cache-friendly, lock-free spatial grid covering world_size_x x world_size_z:
//   - danger_t1 / danger_t2       : Casualty, explosion & heavy gunfire killzone heat ([0..1])
//                                   with exponential decay (half-life ~14s) + 3x3 Gaussian diffusion
//   - force_t1 / force_t2         : Live soldier density per cell (rebuilt at 4 Hz from SoA)
//   - armor_threat_t1 / _t2       : Enemy Tanks, Mobile AA, A-10s & Attack Helis (~48m danger radius)
//   - cover_quality               : Precomputed once from StaticCollider::CoverNodes()
//
// Concurrency contract:
//   - All Sample*() & FindSafestFlankWaypoint() methods are strictly const & lock-free
//     for concurrent reads across all 32 worker threads during Phase 3.
//   - All Deposit*(), StepDecayAndDiffusion(), Rebuild*() methods run deterministically
//     on the main simulation thread between parallel phases.
class TacticalInfluenceMap {
public:
    static constexpr int kDim = 64;
    static constexpr uint32_t kNumCells = static_cast<uint32_t>(kDim * kDim);
    static constexpr float kDangerHalfLifeSec = 14.0f;

    TacticalInfluenceMap() { ClearAll(); }

    void ClearAll();
    void ClearDynamic();

    // Initializes world bounds and precomputes static cover_quality from CoverNodes().
    void Init(float world_size_x, float world_size_z, const StaticCollider* collider = nullptr);

    // Recomputes cover_quality channel from StaticCollider::CoverNodes().
    void PrecomputeCoverQuality(const StaticCollider& collider);

    // Event deposit helpers (clamped to [0..1]):
    // Casualty adds danger to the victim team's danger map (+ light neighbor splash).
    void DepositCasualty(uint8_t victim_team, float wx, float wz, float severity = 0.36f);

    // Explosion adds danger across cells within radius_m (strong on opposing team; both if attacker_team == 0).
    void DepositExplosion(uint8_t attacker_team, float wx, float wz, float radius_m, float intensity = 0.55f);

    // Heavy weapon gunfire adds danger onto the opposing team at (wx, wz).
    void DepositGunfire(uint8_t shooter_team, float wx, float wz, float intensity = 0.10f);

    // Direct armor/air threat splat helper (attacker_team projects threat onto opposing team within radius_m).
    void DepositArmorThreat(uint8_t attacker_team, float wx, float wz, float radius_m = 48.0f, float strength = 0.90f);

    // Exponential decay (half-life ~14s) + 3x3 Gaussian spatial diffusion on danger_t1 & danger_t2.
    void StepDecayAndDiffusion(float dt_sec);

    // Rebuilds live force_t1 & force_t2 soldier density cleanly from SoA arrays (4 Hz).
    void RebuildForceDensity(
        const float* pos_x,
        const float* pos_z,
        const uint8_t* team,
        const uint8_t* alive,
        uint32_t count);

    // Rebuilds armor_threat_t1 & armor_threat_t2 from live non-wreck vehicles (4 Hz).
    void RebuildArmorThreat(const std::vector<VehicleEntity>& vehicles);

    // Fast O(1) coordinate mapping helpers
    inline int CellX(float wx) const {
        const int cx = static_cast<int>((wx - min_x_) * inv_cell_w_);
        return (cx < 0) ? 0 : (cx >= kDim ? kDim - 1 : cx);
    }

    inline int CellZ(float wz) const {
        const int cz = static_cast<int>((wz - min_z_) * inv_cell_d_);
        return (cz < 0) ? 0 : (cz >= kDim ? kDim - 1 : cz);
    }

    inline uint32_t CellIndex(float wx, float wz) const {
        return static_cast<uint32_t>(CellZ(wz) * kDim + CellX(wx));
    }

    // Lock-free O(1) thread-safe queries
    inline float SampleDanger(uint8_t team, float wx, float wz) const {
        const uint32_t idx = CellIndex(wx, wz);
        return (team == 1u) ? danger_t1_[idx] : danger_t2_[idx];
    }

    inline float SampleArmorThreat(uint8_t team, float wx, float wz) const {
        const uint32_t idx = CellIndex(wx, wz);
        return (team == 1u) ? armor_threat_t1_[idx] : armor_threat_t2_[idx];
    }

    inline float SampleCoverQuality(float wx, float wz) const {
        return cover_quality_[CellIndex(wx, wz)];
    }

    inline float SampleForceDensity(uint8_t team, float wx, float wz) const {
        const uint32_t idx = CellIndex(wx, wz);
        return (team == 1u) ? force_t1_[idx] : force_t2_[idx];
    }

    // Returns local friendly force ratio in [0..1] (0.5 = balanced/empty, >0.5 = friendly superiority).
    inline float SampleForceRatio(uint8_t team, float wx, float wz) const {
        const uint32_t idx = CellIndex(wx, wz);
        const float f = (team == 1u) ? force_t1_[idx] : force_t2_[idx];
        const float e = (team == 1u) ? force_t2_[idx] : force_t1_[idx];
        const float sum = f + e;
        if (sum < 1e-4f) return 0.5f;
        return clamp_val(f / sum, 0.0f, 1.0f);
    }

    // Direct cell-indexed read accessors for zero-overhead NavFlowField cost-table baking
    inline const float* DangerData(uint8_t team) const {
        return (team == 1u) ? danger_t1_.data() : danger_t2_.data();
    }
    inline const float* ArmorThreatData(uint8_t team) const {
        return (team == 1u) ? armor_threat_t1_.data() : armor_threat_t2_.data();
    }
    inline const float* CoverQualityData() const {
        return cover_quality_.data();
    }

    float PeakDanger() const;

    // Evaluates left/right mid & deep flanking arcs between `from` and `goal`,
    // returning the lowest-danger, highest-cover flanking corridor waypoint!
    Vec3 FindSafestFlankWaypoint(
        uint8_t team,
        const Vec3& from,
        const Vec3& goal,
        const TerrainData* terrain = nullptr,
        const RuntimeNavGraph* nav = nullptr,
        float* out_chosen_side = nullptr) const;

    float WorldSizeX() const { return world_size_x_; }
    float WorldSizeZ() const { return world_size_z_; }
    float CellWidth() const { return cell_w_; }
    float CellDepth() const { return cell_d_; }
    bool Valid() const { return initialized_; }

private:
    static void DiffuseAndDecayChannel(
        std::array<float, kNumCells>& channel,
        std::array<float, kNumCells>& scratch,
        float alpha,
        float decay);

    float min_x_ = -512.0f;
    float min_z_ = -512.0f;
    float world_size_x_ = 1024.0f;
    float world_size_z_ = 1024.0f;
    float cell_w_ = 16.0f;
    float cell_d_ = 16.0f;
    float inv_cell_w_ = 1.0f / 16.0f;
    float inv_cell_d_ = 1.0f / 16.0f;
    bool initialized_ = false;

    std::array<float, kNumCells> danger_t1_{};
    std::array<float, kNumCells> danger_t2_{};
    std::array<float, kNumCells> force_t1_{};
    std::array<float, kNumCells> force_t2_{};
    std::array<float, kNumCells> armor_threat_t1_{};
    std::array<float, kNumCells> armor_threat_t2_{};
    std::array<float, kNumCells> cover_quality_{};
    std::array<float, kNumCells> diff_scratch_{};
};

} // namespace turncoat::sim
