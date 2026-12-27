#pragma once

#include "../core/math.h"
#include "../core/types.h"
#include "influence_map.h"
#include "static_collider.h"

#include <cstdint>
#include <vector>

namespace turncoat::sim {

struct VehicleEntity;
struct ActiveProjectile;
struct ProjectileSpawnReq;
struct ParticleSpawnReq;
struct FlareSpawnReq;

// ============================================================================
// Sprint 21: 6-DOF Ace Fighter-Pilot BFM & Nap-of-the-Earth Attack Chopper AI
// ============================================================================

enum class BfmManeuver : uint8_t {
    Patrol = 0,
    LeadPursuit = 1,
    HighYoYo = 2,
    Immelmann = 3,
    DefensiveBreak = 4,
    RollingScissors = 5,
    CasStrafe = 6,
    WingmanBracket = 7,
    NoeTransit = 8,
    NoePopupAmbush = 9,
    NoeEgress = 10
};

struct AcePilotState {
    BfmManeuver maneuver = BfmManeuver::Patrol;
    int32_t target_vehicle_id = -1;
    int32_t wingman_lead_id = -1;
    float wingman_side = 1.0f;          // +1.0f right / -1.0f left pincer bracket side
    float flare_cooldown = 0.0f;        // seconds until next decoy flare salvo
    float burst_timer = 0.0f;           // active cannon burst window
    float missile_cooldown = 0.0f;      // seconds until next A2A/CAS homing missile
    float maneuver_timer = 0.0f;        // remaining duration of active maneuver phase
    float energy_mps = 105.0f;          // specific airspeed/energy estimate (m/s)
    float break_dir_sign = 1.0f;        // +/-1 perpendicular turn sign for DefensiveBreak
    float scissors_phase = 0.0f;        // rolling scissors oscillation phase
    Vec3 noe_waypoint{};                // active NOE transit / ambush / egress waypoint
    Vec3 cas_target_pos{};              // active CAS / NOE enemy ground cluster target
    float cas_pullout_timer = 0.0f;     // post-strafe climb-out safety timer
    float flare_burst_gap = 0.0f;       // staggered flare cascade interval
    uint8_t flare_burst_remaining = 0u; // remaining staggered flares in current cascade
    bool initialized = false;
};

struct AcePilotTelemetry {
    uint32_t bfm_lead_pursuits = 0;
    uint32_t bfm_high_yoyos = 0;
    uint32_t bfm_immelmanns = 0;
    uint32_t bfm_defensive_breaks = 0;
    uint32_t bfm_rolling_scissors = 0;
    uint32_t bfm_cas_strafes = 0;
    uint32_t wingman_brackets = 0;
    uint32_t noe_transits = 0;
    uint32_t noe_popup_ambushes = 0;
    uint32_t noe_egresses = 0;
    uint32_t ai_flares_popped = 0;
    uint32_t ai_missiles_spoofed = 0;
    uint32_t ai_a2a_missiles_fired = 0;
    uint32_t ai_cas_salvos_fired = 0;
    uint32_t noe_salvos_fired = 0;
    uint32_t active_maneuver_counts[11] = {};
    float min_ai_aircraft_agl = 999.0f;
};

struct AcePilotContext {
    float dt = 1.0f / 60.0f;
    float time_sec = 0.0f;
    const TerrainData* terrain = nullptr;
    const StaticCollider* collider = nullptr;
    const TacticalInfluenceMap* influence = nullptr;
    Vec3 battlefront_center{};
    bool player_targetable = false;
    int32_t player_team = 1;
    int32_t player_vehicle_id = -1;
    int32_t player_lock_target_veh_id = -1;
    Vec3 player_pos{};
    Vec3 player_vel{};
    // Sprint 22: Online RL Theater General Counter-Air Hunter-Killer priority weights ([0.25..2.0])
    float counter_air_weight_t1 = 1.0f;
    float counter_air_weight_t2 = 1.0f;
    std::vector<VehicleEntity>* vehicles = nullptr;
    const std::vector<ActiveProjectile>* projectiles = nullptr;
    uint64_t* rng = nullptr;
    std::vector<ProjectileSpawnReq>* out_proj = nullptr;
    std::vector<ParticleSpawnReq>* out_part = nullptr;
    std::vector<FlareSpawnReq>* out_flares = nullptr;
    std::vector<AudioEvent>* out_audio = nullptr;
    AcePilotTelemetry* telemetry = nullptr;
};

const char* BfmManeuverName(BfmManeuver m);

void PublishAcePilotTelemetry(const AcePilotTelemetry& t);
AcePilotTelemetry GetLastAcePilotTelemetry();
void ResetAcePilotTelemetry();

// Pairs same-team AI jets into coordinated 2-ship Lead + Wingman flights.
void AssignAceWingmanPairs(std::vector<VehicleEntity>& vehicles);

// Queries TacticalInfluenceMap (enemy force density + enemy armor threat) for the hottest ground cluster.
bool QueryHotEnemyGroundCluster(
    const TacticalInfluenceMap& inf,
    uint8_t my_team,
    const TerrainData* terrain,
    const Vec3& ref_pos,
    Vec3& out_pos,
    float* out_heat = nullptr);

// Ejects real physical ActiveFlare decoys + bright glowing flare cores & white smoke trails.
void SpawnAiDecoyFlareBurst(
    VehicleEntity& v,
    int flare_count,
    uint64_t& rng,
    std::vector<FlareSpawnReq>& out_flares,
    std::vector<ParticleSpawnReq>& out_part,
    std::vector<AudioEvent>& out_audio,
    AcePilotTelemetry* telemetry = nullptr);

// True 6-DOF orthonormal energy-maneuverability Fighter Pilot AI (F/A-18, A-10, MiG-29, Su-47).
void UpdateAceFighterJet(VehicleEntity& v, AcePilotContext& ctx);

// Nap-of-the-Earth (NOE) Terrain-Following & Pop-Up Ambush Attack Chopper AI (AH-64, Mi-24 Hind).
void UpdateNoeAttackChopper(VehicleEntity& v, AcePilotContext& ctx);

} // namespace turncoat::sim
