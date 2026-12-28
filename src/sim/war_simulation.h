#pragma once

#include "../core/engine_interfaces.h"
#include "../core/math.h"
#include "../core/types.h"
#include "ace_pilot_ai.h"
#include "tc_state.h"
#include "destruction.h"
#include "level_moves.h"
#include "influence_map.h"
#include "kit_loadout.h"
#include "nav_pathfinder.h"
#include "player_and_vehicles.h"
#include "leaf_cover.h"
#include "shot_world.h"
#include "static_collider.h"
#include "tactical_ai.h"
#include "thread_pool.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::sim {

// Structure-of-Arrays (SoA) storage for up to 10,000 physical soldiers.
struct SoldierArmySoA {
    static constexpr uint32_t kMaxWaypoints = 16;

    uint32_t capacity = 0;
    uint32_t active_count = 0;

    // Hot kinematic & combat arrays
    std::vector<float> pos_x, pos_y, pos_z;
    std::vector<float> vel_x, vel_y, vel_z;
    std::vector<float> yaw;
    std::vector<float> pitch;
    std::vector<float> health, max_health;
    std::vector<float> anim_phase;
    std::vector<float> fire_cooldown;
    std::vector<float> muzzle_timer;
    std::vector<float> hit_flash_timer;
    std::vector<float> death_timer;
    std::vector<float> respawn_timer;
    std::vector<float> suppression;

    // Navigation
    std::vector<uint32_t> nav_node;
    std::vector<uint32_t> goal_node;
    std::vector<uint32_t> repath_cooldown;
    std::vector<uint8_t> wp_count;
    std::vector<uint8_t> wp_index;
    std::vector<Vec3> waypoints; // capacity * kMaxWaypoints
    std::vector<uint8_t> wp_edge_flags;    // capacity * kMaxWaypoints
    std::vector<uint32_t> wp_edge_payload; // capacity * kMaxWaypoints

    // Wave B.3 R5: Per-bot vault-arc motion state
    std::vector<uint8_t> vault_active;
    std::vector<float> vault_timer;
    std::vector<float> vault_duration;
    std::vector<Vec3> vault_start;
    std::vector<Vec3> vault_end;
    std::vector<float> vault_peak_y;
    std::vector<float> vault_cover_max_y;
    std::vector<float> vault_cooldown;

    // Metro exact-route following: which route variant, where to stand on the flag, and how badly we are snagged
    std::vector<uint8_t> route_variant;
    std::vector<uint8_t> hold_spot;    // index into NavGoalFields::HoldSpots, 0xFF = none picked
    std::vector<float> hold_timer;     // seconds left standing at hold_spot before moving to another
    std::vector<uint8_t> hold_retry;   // ticks to wait after failing to reach a spot
    std::vector<uint8_t> snag_level;   // 0 = moving freely; each failed attempt to get loose tries something bolder
    std::vector<float> snag_timer;
    std::vector<float> snag_anchor_x;
    std::vector<float> snag_anchor_z;

    // Temporal wall-clearance safe-bubble cache (exact superset-sphere check before ResolveCircleXZ)
    std::vector<float> safe_pos_x;
    std::vector<float> safe_pos_y;
    std::vector<float> safe_pos_z;
    std::vector<float> safe_rad;
    std::vector<uint8_t> safe_probe_cd;
    std::vector<uint64_t> safe_dirty_tick;
    std::vector<float> wall_nx;
    std::vector<float> wall_nz;
    std::vector<float> wall_timer;

    // Identity & state
    std::vector<uint32_t> squad_id;
    std::vector<uint32_t> target_cp;
    std::vector<uint32_t> engaged_enemy;
    std::vector<uint16_t> kills;
    std::vector<uint16_t> deaths;
    std::vector<uint8_t> team;        // 1 or 2
    std::vector<uint8_t> weapon_type; // 0=Rifle, 1=MG, 2=AT Rocket, 3=Sniper
    std::vector<uint8_t> crouched;
    std::vector<uint8_t> alive;       // 1 = alive, 0 = dead/falling/respawning
    std::vector<uint8_t> squad_ordered; // Sprint 6: 1 = obeying player squad order
    std::vector<float> order_angle;     // Sprint 6: deterministic perimeter/escort arc angle

    // Sprint 17: Physical 3D Explosive Ragdoll Launch arrays (zero overhead on alive soldiers!)
    std::vector<float> ragdoll_vel_x;
    std::vector<float> ragdoll_vel_y;
    std::vector<float> ragdoll_vel_z;
    std::vector<float> ragdoll_spin;
    std::vector<float> ragdoll_angle;
    std::vector<uint8_t> ragdoll_bounced;

    // Sprint 18: Human-Like Individual Tactical Brain, Cover/Peek, Risk-Taking, Stuck Recovery & Teamplay
    std::vector<float> courage;            // 0.25 .. 1.0 deterministic per bot
    std::vector<uint8_t> tactical_state;   // TacticalState enum
    std::vector<uint8_t> ai_role;          // AiRole enum (Rifleman, Support, Medic, AssaultBreacher)
    std::vector<Vec3> cover_pos;           // Active CoverNode world position
    std::vector<Vec3> cover_wall_normal;   // Unit horizontal normal pointing INTO cover wall
    std::vector<uint8_t> cover_is_low;     // 1 = waist-high cover, 0 = full wall/corner cover
    std::vector<uint8_t> has_cover;        // 1 = cover_pos is a valid CoverNode
    std::vector<float> cover_timer;        // Seconds remaining crouched in cover (1.2..2.6s)
    std::vector<float> peek_timer;         // Seconds remaining peeking to fire (1.2..2.0s)
    std::vector<float> risk_timer;         // Seconds remaining in RiskDash
    std::vector<float> grenade_cd;         // Cooldown between AI frag grenade throws
    std::vector<uint8_t> grenades_left;    // Sprint 48: Authentic finite frag grenades per life (2-3, NOT infinite!)
    std::vector<uint8_t> rockets_left;     // Sprint 48: Authentic finite AT rockets per life (5 for AT kit, 0 for others!)
    std::vector<float> medic_cd;           // Cooldown between Squad Medic heals
    std::vector<float> ammo_clip;          // Remaining rounds before cover-seeking reload
    std::vector<float> reload_timer;       // Reload duration timer
    std::vector<float> stuck_timer;        // Progress monitor (0.85s window)
    std::vector<float> stuck_anchor_x;
    std::vector<float> stuck_anchor_z;
    std::vector<float> evade_timer;        // Active obstacle-feeler lateral slide timer
    std::vector<float> evade_dir_x;        // Cached feeler evade unit X
    std::vector<float> evade_dir_z;        // Cached feeler evade unit Z
    std::vector<float> evade_sign;         // Preferred lateral evasion side (+1 / -1)
    std::vector<uint8_t> cover_query_cd;   // Tick throttle for FindBestCover queries

    // Sprint 19: 10-Second Per-Soldier Sensory Memory & Continuous Neural Policy State
    std::vector<float> last_known_enemy_x;
    std::vector<float> last_known_enemy_y;
    std::vector<float> last_known_enemy_z;
    std::vector<float> last_seen_age;      // Seconds since LOS broke (valid while < 10.0s)
    std::vector<float> own_sight_age;      // Seconds since this soldier personally saw an enemy (never set by squad callouts)
    std::vector<float> look_yaw;           // Where a soldier holding a position is watching
    std::vector<uint8_t> sprinting;        // Running flat out this tick: weapon down, eyes on the route
    std::vector<float> heard_threat_x;
    std::vector<float> heard_threat_z;
    std::vector<float> heard_threat_age;   // Seconds since nearby fire/blast heard (valid < 6.0s)
    std::vector<uint8_t> neural_action;    // Cached TacticalAction (0..7), staggered at ~7.5 Hz
    std::vector<float> flank_target_x;     // Lateral flank target around last-known enemy cover
    std::vector<float> flank_target_z;
    std::vector<float> flank_timer;

    // Sprint 20: Embarked inside an AI Black Hawk / Hind air-assault cabin or boarded ground vehicle
    std::vector<uint8_t> in_vehicle_cabin; // 1 = hidden inside vehicle cabin during transit

    // Sprint 23: Exact Kit ID (0..4 matching KitId) & True Deep-Water Swimming State
    std::vector<uint8_t> kit_id;   // 0=Assault, 1=Support, 2=AntiTank, 3=Sniper, 4=Medic
    std::vector<BotGear> gear;     // TC maps: gun, attachments, sidearm, gadgets, specialization
    std::vector<uint8_t> swimming; // 1 = chest-deep swimming in deep water

    // Sprint 24: Humanistic Soldier Postures, Upper/Lower-Body Strafe-Shooting & High-Ready Carry
    std::vector<uint8_t> prone;             // 1 = full prone (sniper/LMG bipod/suppressed hit-the-dirt)
    std::vector<float> stance_hold_timer;   // Prevents jittery crouch/prone bobbing (holds 1.6..6.0s)
    std::vector<float> aim_blend;           // [0..1]: 0.0 = Patrol High-Ready barrel UP, 1.0 = Shouldered Aim
    std::vector<float> strafe_norm;         // [-1..+1]: smooth signed lateral velocity relative to facing yaw
    std::vector<float> combat_ready_timer;  // Stays >0 for 2.2s after firing or spotting direct enemy
    std::vector<float> strafe_timer;        // Lateral combat strafe alternation timer (1.4..2.8s)
    std::vector<float> strafe_sign;         // +1.0 / -1.0 lateral combat strafe side

    // Sprint 56: TC Directional Physics Deaths, Prone Flip-Back & Multi-Axis Blast-Pushed Ragdolls
    std::vector<uint8_t> death_dir_mode;    // 0..7 (kDeathMode* in types.h)
    std::vector<uint8_t> was_prone_death;   // 1 = killed while prone
    std::vector<uint8_t> death_side_neg;    // 1 = negative roll sign
    std::vector<float> ragdoll_roll;        // Live 3D roll tumble angle (radians)
    std::vector<float> ragdoll_roll_spin;   // Live 3D roll tumble angular velocity (rad/s)

    // Sprint 59: Authentic Turncoat 3D + 2D Spotting & Bot Spotter Network
    std::vector<float> spotted_by_t1_timer; // Seconds remaining spotted for Team 1 (>0 => visible 3D Dorito & radar arrow!)
    std::vector<float> spotted_by_t2_timer; // Seconds remaining spotted for Team 2
    std::vector<float> spotted_age_t1;      // Seconds since freshly spotted for T1 (for pop-in pulse)
    std::vector<float> spotted_age_t2;      // Seconds since freshly spotted for T2
    std::vector<float> spotted_by_t3_timer, spotted_by_t4_timer, spotted_age_t3, spotted_age_t4; // the same for the other two sides of Squad Deathmatch
    std::vector<float>& spotted_by(uint32_t side) { return side == 2u ? spotted_by_t2_timer : side == 3u ? spotted_by_t3_timer : side == 4u ? spotted_by_t4_timer : spotted_by_t1_timer; }
    const std::vector<float>& spotted_by(uint32_t side) const { return const_cast<SoldierArmySoA*>(this)->spotted_by(side); }
    std::vector<float>& spotted_age(uint32_t side) { return side == 2u ? spotted_age_t2 : side == 3u ? spotted_age_t3 : side == 4u ? spotted_age_t4 : spotted_age_t1; }
    const std::vector<float>& spotted_age(uint32_t side) const { return const_cast<SoldierArmySoA*>(this)->spotted_age(side); }
    void spot(uint32_t who, uint32_t side, float s) { // that side sees them on its map for so long
        float& timer = spotted_by(side)[who];
        if (timer <= 0.05f) spotted_age(side)[who] = 0.0f;
        timer = std::max(timer, s);
    }
    void unspot(uint32_t who) { spotted_by_t1_timer[who] = spotted_by_t2_timer[who] = spotted_by_t3_timer[who] = spotted_by_t4_timer[who] = 0.0f; }
    std::vector<uint64_t> spotted_by_player; // a bit for each person who has: 1 = Player actively spotted this enemy (awards SPOT BONUS +10/+20 on kill!)
    std::vector<float> spot_action_cd;      // Per-bot cooldown between spot callouts (3.5..8.5s)
    std::vector<float> fire_reveal_timer;   // 2.5s 2D minimap reveal when firing unsuppressed weapon

    // Deterministic per-soldier PRNG state (eliminates MT worker RNG race/non-determinism)
    std::vector<uint64_t> rng_state;

    // M3 F6: Per-soldier TC head/headgear sub-variant (0..2) & authentic camo ID (1..18)
    std::vector<uint8_t> soldier_variant_sub;
    std::vector<uint8_t> soldier_camo_id;

    // Wave A R2/R3/R5: Humanistic bot vision cone, reaction delay, capped turn rate, recoil & 1-9 slots
    std::vector<float> aim_yaw;
    std::vector<float> reaction_timer;
    std::vector<uint32_t> react_target_id;
    std::vector<float> recoil_pitch;
    std::vector<float> recoil_yaw;
    std::vector<float> burst_time;
    std::vector<float> burst_pause_timer;
    std::vector<uint8_t> burst_shots_fired;
    std::vector<uint8_t> active_slot;
    std::vector<float> sidearm_ammo;
    std::vector<float> knife_cd;
    std::vector<float> melee_age; // seconds since the last knife slash began (drives the third-person clip)

    void allocate(uint32_t max_n);
};

// Lock-free 2D spatial hash grid for O(1) boid separation, perception, and projectile hits.
struct SpatialGrid {
    static constexpr uint32_t kInvalidId = 0xFFFFFFFFu;
    static constexpr int kGridDim = 64;
    static constexpr uint32_t kNumCells = kGridDim * kGridDim;

    float min_x = -512.0f;
    float min_z = -512.0f;
    float inv_cell_w = 1.0f / 16.0f;
    float inv_cell_d = 1.0f / 16.0f;

    std::unique_ptr<std::atomic<uint32_t>[]> cell_head;
    std::vector<uint32_t> next_soldier;
    std::array<std::atomic<uint64_t>, kGridDim> team_row_mask[kMaxSides]{};
    // The cells of a row where somebody of another side stands
    inline uint64_t foes_in_row(uint32_t side, int row) const {
        uint64_t cells = 0ULL;
        for (uint32_t s = 0u; s < kMaxSides; ++s) if (s != SideIndex(side)) cells |= team_row_mask[s][static_cast<size_t>(row)].load(std::memory_order_relaxed);
        return cells;
    }

    void init(float min_x_, float max_x_, float min_z_, float max_z_, uint32_t max_soldiers);

    inline int cell_x(float x) const {
        const int cx = static_cast<int>((x - min_x) * inv_cell_w);
        return (cx < 0) ? 0 : (cx >= kGridDim ? kGridDim - 1 : cx);
    }

    inline int cell_z(float z) const {
        const int cz = static_cast<int>((z - min_z) * inv_cell_d);
        return (cz < 0) ? 0 : (cz >= kGridDim ? kGridDim - 1 : cz);
    }

    inline uint32_t cell_index(float x, float z) const {
        return static_cast<uint32_t>(cell_z(z) * kGridDim + cell_x(x));
    }
};

struct RuntimeControlPoint {
    ControlPointDef def;
    uint32_t nav_node = RuntimeNavGraph::kInvalidNode;
    int32_t owner_team = 0;         // 0=neutral, 1=Team 1, 2=Team 2
    float capture_progress = 0.0f;  // -1.0 (Team 2) .. 0.0 .. +1.0 (Team 1)
    int32_t team1_count = 0;
    int32_t team2_count = 0;
    uint32_t few = 0u;              // so many of one side go there at a time and no more, 0 = as many as like
};

struct SquadState {
    uint32_t squad_id = 0;
    uint8_t team = 1;
    uint8_t role = 0; // Legacy compatibility: 0=assault, 1=defend, 2=flank
    SquadMission mission = SquadMission::AssaultFlag;
    uint32_t target_cp_idx = 0;
    int32_t target_mcom_idx = -1;
    uint32_t goal_nav_node = RuntimeNavGraph::kInvalidNode;
    uint32_t repath_timer = 0;

    // The commander's order: how old it is, and how the squad means to get there (a NavGoalFields route variant; from
    // NavGoalFields::kVariants on it goes around and in by another way)
    float order_age = 1e9f;
    uint8_t approach = 0u;
    bool approach_due = false;

    // Sprint 18: Coordinated WideFlank & BoundingOverwatch Squad State
    Vec3 flank_waypoint{};
    bool flank_reached = true;
    float flank_side = 1.0f;
    uint8_t bounding_phase = 0; // 0 = Fireteam A (0..3) suppresses, B (4..7) bounds; 1 = swap
    float bounding_timer = 0.0f;
    uint8_t local_superiority = 0;

    // Sprint 19: Shared 10-Second Squad Sensory Memory (lock-free read during Phase 3)
    Vec3 squad_last_threat_pos{};
    float squad_threat_age = 999.0f;

    // Sprint 20: Live Multi-Step GOAP (Goal-Oriented Action Planning) Squad Blackboard
    GoapPlanType goap_plan = GoapPlanType::Standard;
    uint8_t plan_phase = 0u;       // BreachAndClear: 0=Suppress(2.4s), 1=FragPrep(1.4s), 2=StormBreach(3.5s)
    float phase_timer = 0.0f;      // Countdown timer for current GOAP phase
    Vec3 plan_focus_pos{};         // Doorway/cover focus, enemy armor pos, or backcap flag pos
    uint8_t plan_frag_thrown = 0u; // 1 once breacher lobbed frag during FragPrep
};

struct ActiveProjectile {
    Vec3 pos;
    Vec3 prev_pos;
    Vec3 vel;
    Vec4 color;
    float damage = 25.0f;
    float splash_radius = 0.0f;
    float splash_impulse = 0.0f;
    float thickness = 0.08f;
    float intensity = 3.5f;
    float gravity = 9.81f;
    float age = 0.0f;
    float max_life = 2.5f;
    uint8_t team = 1;
    uint8_t weapon_type = 0;
    uint8_t owner_is_player = 0;
    uint8_t alive = 1;
    uint32_t owner_soldier_id = SpatialGrid::kInvalidId;
    int32_t homing_target_veh_id = -1; // Sprint 7: AIM-9 / AGM-65 active homing vehicle ID (-1 = unguided)
    uint8_t is_enemy_sam = 0;          // Sprint 12: 1 = active enemy SAM / R-73 heat-seeking missile
    uint8_t spoofed_to_flare = 0;      // Sprint 12: 1 = decoyed onto an ActiveFlare cloud!
    uint32_t spoof_flare_id = 0;       // Sprint 12: ActiveFlare::id being chased
    Vec3 spoof_target_pos{};           // Sprint 12: Last known decoy flare position
    uint8_t whiz_played = 0u;          // Sprint 26: 1 = close-head bullet whiz already triggered
    uint8_t draw_tracer = 1u;          // Sprint 28: 1 = emit visible thin tracer (100% player, 1-in-3 AI rifles/MGs)
    // M5b: Ballistic origin, piecewise damage falloff, aerodynamic drag & Coriolis toggle
    Vec3 launch_origin{};
    float start_damage = -1.0f;        // <0 uses legacy constant `damage`
    float end_damage = -1.0f;
    float falloff_start_m = 0.0f;
    float falloff_end_m = 100.0f;
    float drag_coeff = 0.0f;
    uint8_t coriolis_enabled = 1u;
    TcRound tc{}; // TC maps
};

struct ActiveFlare {
    uint32_t id = 0;
    Vec3 pos;
    Vec3 vel;
    float life = 4.5f;
    uint8_t team = 1;
    int32_t owner_veh_id = -1;
};

struct ActiveGrenade {
    Vec3 pos;
    Vec3 prev_pos;
    Vec3 vel;
    float fuse_timer = 2.2f;
    uint8_t team = 1;
    uint8_t owner_is_player = 1;
    uint8_t alive = 1;
    uint32_t owner = SpatialGrid::kInvalidId; // TC maps: who threw it, and which kind (None = hand grenade)
    KitGadgetId kind = KitGadgetId::None;
    bool resting = false;
    bool called = false;                      // an enemy next to it has shouted
    uint32_t serial = 0u;                     // names its trail for the picture, nothing else
};

struct ActiveParticle {
    Vec3 pos;
    Vec3 vel;
    Vec4 color;
    float size = 1.0f;
    float growth = 1.0f;
    float age = 0.0f;
    float max_life = 0.5f;
    float rotation = 0.0f;
    float emissive = 1.0f;
    float drag = 2.0f;
    float gravity = 0.0f;
    uint32_t type = 0;
    uint8_t alive = 1;
    int32_t building_idx = -1;
};
// The flash of a gun, and not an ember or the glow of a medkit
inline bool IsGunFlash(const ActiveParticle& p) {
    return p.type == static_cast<uint32_t>(ParticleType::MuzzleFlash) && p.max_life < 0.1f && p.gravity == 0.0f;
}

// Sprint 16: Per-building structural health, collapse animation & collider disabling state
struct DestructibleBuilding {
    uint32_t placement_idx = 0;
    Vec3 center{};
    Vec3 base_pos{};
    float radius = 4.0f;
    float height_m = 6.0f;
    float hp = 600.0f;
    float max_hp = 600.0f;
    float damage_01 = 0.0f;
    float collapse_01 = 0.0f;
    float tilt_seed = 0.0f;
    float dust_timer = 0.0f;
    bool collapsed = false;
    bool debris_erupted = false; // Sprint 31: 1 once 45-chunk collapse rubble burst has erupted
    bool hide_mesh = false;      // Sprint 63+65: hide breached wall panel, shattered prop, or swapped intact TC house
    uint8_t lab_role = 0u;       // 0=normal, 1=Lab Bay1 Intact, 2=Lab Bay2 Wall, 3=Lab Bay3 Wall, 4=Lab Bay2 Roof, 5=Lab Bay3 Roof, 6=Lab Bay3 Prop,
                                 // 7=Map TC Ruin-Swap Intact, 8=Map Breach Wall Panel, 9=Map Breach Roof, 10=Map TC Destructible Prop
    int32_t hybrid_group_idx = -1; // Index into map_ruin_swaps_ (role 7) or map_breach_buildings_ (roles 8, 9)
    // M5a F12: Animated 0x51A3C853 SkinnedMeshAsset collapse mesh & placement world transform
    int32_t collapse_mesh_id = -1;
    int32_t collapse_wires_mesh_id = -1;
    uint8_t collapse_anim_kind = 0u;
    Mat4    placement_transform = Mat4::identity();
};

// Wave B.3 R3: Destructible wooden entry/corridor barricade board state
struct DestructibleBarricade {
    uint32_t placement_idx = 0u;
    Vec3 center{};
    Vec3 aabb_min{};
    Vec3 aabb_max{};
    float height_m = 2.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    bool destroyed = false;
    bool door = false; // of a shop: only broken by who wants to go in there
};

// Sprint 29 + Sprint 31: Persistent 512-slot Bullet-Hole & Parallax Wall-Breach Decal
// (supports static concrete/carrier walls, vehicle-local moving decals, and kind==3 HeavyWallBreach!)
struct StoredBulletDecal {
    Vec3 world_pos{};
    Vec3 world_normal{ 0.0f, 1.0f, 0.0f };
    int32_t veh_id = -1;
    Vec3 local_pos{};
    Vec3 local_normal{ 0.0f, 1.0f, 0.0f };
    float size = 0.16f;
    float age = 0.0f;
    float max_age = 45.0f;
    uint32_t kind = 0u; // 0 = ConcreteWall, 1 = VehicleMetal, 2 = GroundDirt, 3 = HeavyWallBreach
    float seed = 0.0f;
    int32_t building_idx = -1;
    int32_t placement = -1;   // TC maps: what it is on, gone with that piece
    uint8_t piece = 0xFFu;
};

// Sprint 31: Physical 3D Rigid Tumbling Rubble & Shrapnel Chunk (fixed-cap 1024 pool)
struct ActiveDebris {
    Vec3 pos{};
    Vec3 vel{};
    Vec3 rot{};
    Vec3 ang_vel{};
    Vec4 color_kind{ 0.62f, 0.59f, 0.54f, 0.0f }; // rgb = tint, w = 0 Concrete, 1 Brick, 2 ScorchedMetal, 3 Wood
    float scale = 0.22f;
    float ember_glow = 0.0f;
    float age = 0.0f;
    float max_life = 16.0f;
    uint8_t bounces = 0u;
    uint8_t settled = 0u;
};

// Sprint 34: Speed-of-Sound Physical Explosion Shockwave Arrival Queue Entry (343 m/s)
struct PendingShockwave {
    Vec3 origin{};
    float strength = 0.0f;
    float arrive_time = 0.0f;
    float dist = 0.0f;
};

// F13: Populates biome-matched, dry-terrain-grounded TC foliage & tactical prop placements
// into LoadedLevel::static_placements before StaticCollider/Renderer initialization.
void PopulateTcEnvironmentPlacements(LoadedLevel& level);

} // namespace turncoat::sim
