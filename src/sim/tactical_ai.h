#pragma once

#include "../core/math.h"
#include "../core/types.h"
#include "influence_map.h"
#include "nav_pathfinder.h"
#include "static_collider.h"

#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

// ============================================================================
// Sprint 18 + Sprint 19: Human-Like 4,000-Bot Tactical Squad AI,
//   Danger-Weighted Flow Fields, 12->16->8 Neural Utility Policy,
//   Theater Commander, Cover/Peek & Risk-Taking
// ============================================================================

enum class SquadMission : uint8_t {
    AssaultFlag = 0,       // ~40%: Coordinated push onto contested/enemy frontline flags
    WideFlank = 1,         // ~25%: Wide +/-70-130m perpendicular flank to hit rear/lightly-defended flags
    DefendFlag = 2,        // ~20%: Garrison friendly flags, fanning into CoverNodes watching enemy lanes
    BoundingOverwatch = 3  // ~15%: Leapfrog fire-and-maneuver (Fireteam A suppresses while Fireteam B bounds)
};

enum class TacticalState : uint8_t {
    Advance = 0,
    SeekCover = 1,
    InCoverCrouched = 2,
    PeekFire = 3,
    RiskDash = 4,
    MedicRescue = 5
};

enum class AiRole : uint8_t {
    Rifleman = 0,
    Support = 1,
    Medic = 2,
    AssaultBreacher = 3
};

// Sprint 19: 8 Continuous Neural Utility Actions
enum class TacticalAction : uint8_t {
    AdvanceObjective = 0,
    SeekCover = 1,
    HoldCoverSuppress = 2,
    PeekAimedBurst = 3,
    WideFlankMove = 4,
    RiskBreachDash = 5,
    ThrowFragAtCover = 6,
    MedicRescue = 7
};

// Sprint 20: Multi-Step GOAP (Goal-Oriented Action Planning) Squad Plan Types
enum class GoapPlanType : uint8_t {
    Standard = 0,
    BreachAndClear = 1,
    AntiArmorAmbush = 2,
    BackcapInfiltration = 3
};

// ============================================================================
// Sprint 22: Online Reinforcement-Learning (UCB1 / EMA Bandit) Theater General
// ============================================================================
enum class RlStrategyArm : uint8_t {
    DirectAssault = 0,
    WideFlank = 1,
    BreachAndClear = 2,
    AirAssaultDrops = 3,
    CounterAirHunterKiller = 4,
    Count = 5
};

enum class RlAdaptationReason : uint8_t {
    None = 0,
    MeatGrinderFlankShift = 1,
    CounterAirSurge = 2,
    AirAssaultPush = 3,
    BreachAndClearPush = 4,
    FlagMomentumPress = 5
};

struct RlTurncoatObs {
    uint32_t team_kills = 0;           // cumulative enemy casualties inflicted by this team
    uint32_t team_deaths = 0;          // cumulative casualties suffered by this team
    uint32_t cps_owned = 0;            // currently owned control points
    uint32_t total_cps = 0;
    float avg_capture_progress = 0.0f; // [-1..+1] from this team's perspective (+1 = all friendly)
    float center_danger = 0.0f;        // [0..1] frontline danger heat for this team
    float enemy_air_threat = 0.0f;     // [0..2] composite enemy aircraft + player air dominance score
    bool major_flag_flip = false;      // true if a CP flipped ownership since last evaluation
    bool player_air_dominance = false; // true if opposing human player is dominating in aircraft
};

struct RlAdaptationResult {
    bool adapted = false;
    RlAdaptationReason reason = RlAdaptationReason::None;
    RlStrategyArm chosen_arm = RlStrategyArm::DirectAssault;
    float reward_signal = 0.0f;
};

struct OnlineRlGeneral {
    static constexpr int kNumArms = 5;

    float ema_reward[kNumArms] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    uint32_t pulls[kNumArms] = { 1u, 1u, 1u, 1u, 1u };
    uint32_t total_pulls = 5u;
    RlStrategyArm active_arm = RlStrategyArm::DirectAssault;

    // Normalized live policy weights clamped to [0.25 .. 2.00] (1.0 = neutral baseline)
    float w_direct = 1.0f;
    float w_flank = 1.0f;
    float w_breach = 1.0f;
    float w_air = 1.0f;
    float w_aa = 1.0f;

    uint32_t adaptations_count = 0u;
    uint32_t prev_team_kills = 0u;
    uint32_t prev_team_deaths = 0u;
    uint32_t prev_cps_owned = 0u;
    float prev_avg_capture = 0.0f;
    float enemy_air_threat_score = 0.0f;
    float eval_timer = 0.0f;
    float trigger_cooldown = 0.0f;
    bool initialized = false;
    char active_strategy_label[64] = "BALANCED FRONT";

    void Reset();
    RlAdaptationResult Step(float dt_sec, const RlTurncoatObs& obs, bool force_eval = false);
    void RefreshStrategyLabel();
};

struct TacticalAiState {
    OnlineRlGeneral team_rl[2]{}; // [0] = Team 1 (US), [1] = Team 2 (OPFOR)

    void Reset() {
        team_rl[0].Reset();
        team_rl[1].Reset();
    }

    OnlineRlGeneral& ForTeam(uint8_t team) {
        return team_rl[(team == 2u) ? 1u : 0u];
    }

    const OnlineRlGeneral& ForTeam(uint8_t team) const {
        return team_rl[(team == 2u) ? 1u : 0u];
    }
};

// Lightweight real-time telemetry snapshot updated once per simulation tick
// for HUD debugging & Sprint 18/19/20 automated tactical audits.
struct TacticalAiTelemetry {
    uint32_t crouched_in_cover = 0;
    uint32_t seeking_cover = 0;
    uint32_t peeking_fire = 0;
    uint32_t risk_dashing = 0;
    uint32_t medic_rescuing = 0;
    uint32_t mission_counts[4] = { 0u, 0u, 0u, 0u }; // indexed by SquadMission
    uint32_t active_mission_types = 0;
    uint32_t ai_grenades_thrown = 0;
    uint32_t ai_medic_heals = 0;
    uint32_t stuck_recoveries = 0;
    uint32_t flow_field_cps = 0;
    uint32_t flow_field_nodes = 0;
    uint32_t cover_node_count = 0;

    // Sprint 19 telemetry
    uint32_t neural_evals_tick = 0;
    uint32_t memory_engaged_bots = 0;
    uint32_t memory_squad_shared_bots = 0;
    uint32_t memory_flank_bots = 0;
    uint32_t memory_suppress_shots = 0;
    uint32_t memory_frags_thrown = 0;
    uint32_t flow_field_refreshes = 0;
    float peak_cell_danger = 0.0f;
    float sample_last_seen_age = 999.0f;
    Vec3 sample_last_known_pos{};
    uint32_t action_counts[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }; // indexed by TacticalAction

    // Sprint 20 telemetry: GOAP Squad Plans, ORCA/RVO2, Dynamic Vehicle Boarding & Air-Assault Drops
    uint32_t goap_plan_counts[4] = { 0u, 0u, 0u, 0u };        // Standard, BreachAndClear, AntiArmorAmbush, BackcapInfiltration
    uint32_t goap_breach_phase_counts[3] = { 0u, 0u, 0u };    // Phase 0=Suppress, 1=FragPrep, 2=StormBreach
    uint32_t goap_breach_frags = 0;
    uint32_t goap_antiarmor_flankers = 0;
    uint32_t goap_backcap_stealth_holds = 0;
    uint32_t orca_adjustments_tick = 0;
    uint32_t dynamic_vehicle_boardings = 0;
    uint32_t air_assault_drops_completed = 0;
    uint32_t air_assault_soldiers_deployed = 0;
    uint8_t  air_assault_phase_mask = 0;
};

void PublishTacticalAiTelemetry(const TacticalAiTelemetry& t);
TacticalAiTelemetry GetLastTacticalAiTelemetry();

// ============================================================================
// Sprint 19: Continuous Neural Utility Policy (12 -> 16 ReLU -> 8 Actions)
// ============================================================================
struct NeuralSensoryInput {
    float hp_frac = 1.0f;            // [0..1] health / max_health
    float suppression = 0.0f;        // [0..1] combat suppression level
    float ammo_frac = 1.0f;          // [0..1] clip_ammo / max_clip (0 while reloading)
    float courage = 0.55f;           // [0..1] deterministic individual courage
    float local_force_ratio = 0.5f;  // [0..1] friendly / (friendly + enemy)
    float cell_danger = 0.0f;        // [0..1] influence map danger at bot cell
    float armor_threat = 0.0f;       // [0..1] influence map enemy armor/air threat
    float cover_available = 0.0f;    // [0..1] 1.0 if in/has cover, else local cover quality
    float enemy_dist_norm = 1.0f;    // [0..1] clamp(dist / 120m, 0..1); 1.0 if no contact
    float enemy_in_los = 0.0f;       // [0..1] 1.0 direct LOS, 0.45 sensory memory, 0.0 none
    float has_frag = 0.0f;           // [0..1] 1.0 if frag ready & enemy in throw range
    float wounded_buddy_near = 0.0f; // [0..1] 1.0 if Medic with wounded buddy < 18m
};

struct NeuralEvalResult {
    TacticalAction best_action = TacticalAction::AdvanceObjective;
    float best_utility = 0.0f;
    float utilities[8] = {};
};

class NeuralUtilityNet {
public:
    static constexpr int kNumInputs = 12;
    static constexpr int kNumHidden = 16;
    static constexpr int kNumActions = 8;
    static constexpr float kMomentumBonus = 0.14f;

    NeuralUtilityNet();

    // Deterministic, lock-free 12 -> 16 ReLU -> 8 forward pass (< 150 ns/soldier).
    // Adds smooth +0.14 momentum bonus to current_action + individual role/courage personality bias.
    NeuralEvalResult Evaluate(
        const NeuralSensoryInput& in,
        TacticalAction current_action,
        AiRole role,
        uint32_t soldier_salt = 0u) const;

    static const NeuralUtilityNet& Default();

private:
    // Transposed layouts for clean AVX2 8-wide FMA auto-vectorization:
    // Layer 1: h[0..15] = ReLU(b1[0..15] + sum_i x[i] * w1_t[i][0..15])
    // Layer 2: y[0..7]  = b2[0..7] + sum_j h[j] * w2_t[j][0..7]
    alignas(32) float w1_t_[kNumInputs][kNumHidden]{};
    alignas(32) float b1_[kNumHidden]{};
    alignas(32) float w2_t_[kNumHidden][kNumActions]{};
    alignas(32) float b2_[kNumActions]{};
};

// ============================================================================
// Sprint 19: Team-Specific Danger-Weighted Dynamic Dijkstra Flow Fields
// ============================================================================
class NavFlowField {
public:
    static constexpr uint32_t kInvalidPoly = RuntimeNavGraph::kInvalidNode;

    void Clear();

    // Precomputes reverse CSR adjacency and initial team1/team2 flow fields from each CP.
    void Build(const RuntimeNavGraph& nav, const std::vector<uint32_t>& cp_nav_nodes);

    // Pre-bakes edge midpoint cell indices into the 64x64 TacticalInfluenceMap for <0.12ms incremental refreshes!
    void BindInfluenceGrid(const RuntimeNavGraph& nav, const TacticalInfluenceMap& influence);

    // Recomputes a single (cp_idx, team) danger-weighted reverse Dijkstra flow field:
    //   cost = edge_dist * (1.0 + 5.5 * danger + 2.5 * armor_threat - 0.25 * cover_quality)
    void RefreshCpForTeam(
        const RuntimeNavGraph& nav,
        const TacticalInfluenceMap& influence,
        uint32_t cp_idx,
        uint8_t team);

    // Incrementally refreshes `budget_pairs` (cp_idx, team) pairs round-robin (zero heap allocations).
    void RefreshIncremental(
        const RuntimeNavGraph& nav,
        const TacticalInfluenceMap& influence,
        uint32_t budget_pairs = 1u);

    bool Valid() const {
        const size_t expected = static_cast<size_t>(num_cps_) * static_cast<size_t>(num_nodes_);
        return num_cps_ > 0u && num_nodes_ > 0u &&
               team1_next_poly_.size() == expected &&
               team2_next_poly_.size() == expected;
    }

    uint32_t CpCount() const { return num_cps_; }
    uint32_t NodeCount() const { return num_nodes_; }
    uint32_t RefreshCount() const { return total_refreshes_; }

    // Lock-free O(1) waypoint lookahead along the team's danger-weighted flow field.
    bool SampleWaypoint(
        const RuntimeNavGraph& nav,
        uint32_t cp_idx,
        uint32_t cur_poly,
        const Vec3& cur_pos,
        float lookahead_m,
        Vec3& out_wp,
        uint32_t* out_next_poly = nullptr,
        uint8_t team = 1u) const;

    // Hierarchical macro flow-field lookup (up to 48 hops) + local fine 0.45m refinement
    // through doorways, vaults (NAV_EDGE_VAULT), and barricades (NAV_EDGE_BREACH).
    bool SampleWaypointWithFineRefinement(
        const RuntimeNavGraph& fine_nav,
        NavAStarWorkspace& astar_ws,
        uint32_t cp_idx,
        uint32_t cur_fine_node,
        const Vec3& cur_pos,
        float lookahead_m,
        Vec3& out_wp,
        uint8_t& out_edge_flags,
        uint32_t& out_edge_payload,
        uint32_t* out_next_fine = nullptr,
        uint8_t team = 1u,
        const StaticCollider* los_collider = nullptr,
        NavPathResult* out_full_path = nullptr) const;

    // Traces the full polygon path from start_poly to cp_idx for team (used for audits & route verification).
    bool TracePath(
        const RuntimeNavGraph& nav,
        uint32_t cp_idx,
        uint32_t start_poly,
        uint8_t team,
        std::vector<uint32_t>& out_polys,
        uint32_t max_hops = 256u) const;

private:
    struct HeapItem {
        float dist;
        uint32_t node;
    };

    void RunReverseDijkstra(
        const RuntimeNavGraph& nav,
        uint32_t seed,
        const float* cell_cost_mult,
        uint32_t* out_row);

    uint32_t num_cps_ = 0;
    uint32_t num_nodes_ = 0;
    uint32_t refresh_cursor_ = 0;
    uint32_t total_refreshes_ = 0;
    bool influence_bound_ = false;

    std::vector<uint32_t> cp_nav_nodes_;
    std::vector<uint32_t> rev_offsets_;
    std::vector<uint32_t> rev_neighbors_;
    std::vector<float> rev_costs_;
    std::vector<uint8_t> rev_flags_;
    std::vector<uint32_t> rev_payload_;
    std::vector<uint16_t> rev_mid_cell_; // pre-baked 0..4095 TacticalInfluenceMap cell index per edge

    std::vector<uint32_t> team1_next_poly_; // [cp_idx * num_nodes_ + poly_idx]
    std::vector<uint32_t> team2_next_poly_; // [cp_idx * num_nodes_ + poly_idx]

    // Reusable scratchpad (zero heap allocations during RefreshIncremental!)
    std::vector<float> dist_scratch_;
    std::vector<float> wet_dist_scratch_;
    std::vector<HeapItem> heap_scratch_;
    std::vector<uint32_t> row_scratch_;
    std::array<float, TacticalInfluenceMap::kNumCells> cell_mult_scratch_{};
};

// ============================================================================
// 5-Ray Local Obstacle Feeler Steering (0, +/-30, +/-65 deg) + Wall-Sliding
// ============================================================================
struct FeelerSteerResult {
    float dir_x = 0.0f;
    float dir_z = 0.0f;
    bool blocked_front = false;
    float evade_sign = 0.0f; // +1 = steer right, -1 = steer left
};

FeelerSteerResult ComputeFeelerSteering(
    const StaticCollider& collider,
    const Vec3& feet_pos,
    float desired_x,
    float desired_z,
    float probe_dist,
    float prefer_sign,
    bool force_all_rays = false);

// ============================================================================
// Strategic Theater Commander AI & Wide-Flank Waypoint Planner
// ============================================================================
struct CommanderCpInfo {
    Vec3 pos{};
    int32_t owner_team = 0;
    int32_t team1_count = 0;
    int32_t team2_count = 0;
    float capture_progress = 0.0f;
    uint32_t nav_node = RuntimeNavGraph::kInvalidNode;
    bool is_dry_main = true;
    bool unable_to_change_team = false; // Sprint 42: permanent uncapturable base (enemies must never target!)
    // Fighting strength in and around the flag, the closer the more it counts. Negative: only the capture counts are known.
    float team1_near = -1.0f;
    float team2_near = -1.0f;
    float urgency = 1.0f; // > 1: worth dropping other things for (an armed M-COM)
    std::array<float, 16> route_from = {}; // walking distance from every other flag; 0 = unknown, take the straight line
};

struct SquadCommanderSlot {
    static constexpr uint32_t kMaxRoutes = 16u;
    uint32_t squad_id = 0;
    uint8_t team = 1;
    uint8_t alive_count = 0;
    float order_age = 1e9f;                 // seconds since the squad got its order; the commander sets 0 with a new one
    std::array<float, kMaxRoutes> route_m = {}; // walking distance to each flag; 0 = unknown, take the straight line
    Vec3 centroid{};
    uint32_t target_cp_idx = 0;
    uint32_t goal_nav_node = RuntimeNavGraph::kInvalidNode;
    SquadMission mission = SquadMission::AssaultFlag;
    Vec3 flank_waypoint{};
    bool flank_reached = false;
    float flank_side = 1.0f;
    uint8_t local_superiority = 0;
};

Vec3 ComputeWideFlankWaypoint(
    const Vec3& squad_pos,
    const Vec3& target_cp_pos,
    float flank_side,
    float flank_offset_m,
    const TerrainData& terrain,
    const RuntimeNavGraph& nav,
    float* out_chosen_side = nullptr);

// One side's commander. Looks at every flag (what it is worth, who is there, who is on the way) and moves the squads that
// would help more somewhere else; the others keep the order they have. A squad with a new order to attack then rolls for
// itself: straight at it, by bounds, or around the side.
void EvaluateTheaterCommander(
    uint8_t team,
    int32_t friendly_tickets,
    int32_t enemy_tickets,
    bool is_zombie_horde,
    const Vec3& player_pos,
    bool player_alive,
    const std::vector<CommanderCpInfo>& cps,
    const TerrainData& terrain,
    const RuntimeNavGraph& nav,
    uint64_t& rng,
    std::vector<SquadCommanderSlot>& io_squads,
    const TacticalInfluenceMap* influence = nullptr,
    const OnlineRlGeneral* rl_general = nullptr);

// ============================================================================
// Sprint 20: Fast 2D ORCA / RVO2 Reciprocal Velocity-Obstacle Crowd Avoidance
// ============================================================================
// Queries up to 6 nearest neighbors within 3.2m, constructs reciprocal
// collision-avoidance half-planes (tau = 1.1s), and projects pref_vel cleanly
// via exact incremental 2D linear programming for deadlock-free doorway zipper-merges!
Vec3 ComputeOrcaVelocity(
    const Vec3& pos,
    const Vec3& pref_vel,
    float max_spd,
    const Vec3* neighbor_positions,
    const Vec3* neighbor_vels,
    int count,
    float agent_radius = 0.34f,
    float time_horizon = 1.1f,
    const Vec3* current_vel = nullptr);

// ============================================================================
// Deterministic Individual Bot Traits & Ballistic AI Frag Helper
// ============================================================================
AiRole AssignBotRole(uint32_t soldier_id, uint8_t weapon_type);
float ComputeBotCourage(uint32_t soldier_id, uint32_t seed, AiRole role);
Vec3 ComputeGrenadeThrowVelocity(const Vec3& thrower_pos, const Vec3& target_pos, float gravity = 18.0f);

// Wave A R3: Humanistic bot vision cone (~115 deg FOV) & capped angular turn rate
float MoveTowardAngle(float current_rad, float target_rad, float max_step_rad);
bool IsTargetInBotVisionCone(float bot_yaw_rad, float bot_x, float bot_z, float tgt_x, float tgt_z, float min_dot = 0.5373f);

} // namespace turncoat::sim
