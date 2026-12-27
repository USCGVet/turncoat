#pragma once

#include "../core/math.h"
#include "../core/solid_people.h"
#include "../core/types.h"
#include "ace_pilot_ai.h"
#include "tc_state.h"
#include "static_collider.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::sim {

class VehicleWrecks;
struct SolidBox;

// Exact triangle-plane terrain sampling matching DX11 BuildTerrainAndWater's
// (i00, i01, i10) / (i10, i01, i11) quad split on the full heightmap grid.
// Guarantees 0.000m vertical divergence between simulation entities and rendered terrain!
inline float sample_terrain_exact(const TerrainData& terrain, float wx, float wz) {
    if (!terrain.valid()) return 0.0f;
    const float u = clamp_val((wx / terrain.world_size_x) + 0.5f, 0.0f, 1.0f);
    const float v = clamp_val((wz / terrain.world_size_z) + 0.5f, 0.0f, 1.0f);

    const float fx = u * static_cast<float>(terrain.width - 1u);
    const float fz = v * static_cast<float>(terrain.height - 1u);
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, terrain.width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, terrain.height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    const float h00 = terrain.heights[static_cast<size_t>(z0) * terrain.width + x0];
    const float h10 = terrain.heights[static_cast<size_t>(z0) * terrain.width + x1];
    const float h01 = terrain.heights[static_cast<size_t>(z1) * terrain.width + x0];
    const float h11 = terrain.heights[static_cast<size_t>(z1) * terrain.width + x1];
    if (terrain.is_open(h00, h10, h01, h11)) return terrain.open_height;

    if (tx + tz <= 1.0f) {
        return h00 + (h10 - h00) * tx + (h01 - h00) * tz;
    }
    return h11 + (h01 - h11) * (1.0f - tx) + (h10 - h11) * (1.0f - tz);
}

inline bool is_fixed_wing_kind(VehicleKind k) {
    return k == VehicleKind::Jet || k == VehicleKind::A10Warthog;
}

inline bool is_rotorcraft_kind(VehicleKind k) {
    return k == VehicleKind::StealthHeli || k == VehicleKind::Heli || k == VehicleKind::BlackHawk;
}

inline bool is_aircraft_kind(VehicleKind k) {
    return is_fixed_wing_kind(k) || is_rotorcraft_kind(k);
}

// Wave B.3: Unified soldier capsule radius (0.28m on TC maps to clear narrow
// ticket gates & train doors; preserves 0.34f-0.36f defaults on TC2/AIX2 maps).
inline float SoldierCapsuleRadius(bool tc_map, float otherwise = 0.34f) {
    return tc_map ? 0.28f : otherwise;
}

// Sprint 27 Fix 3: Realistic ground-vehicle wall-collision half-width for bridges & narrow streets
inline float ground_vehicle_wall_radius(VehicleKind k) {
    switch (k) {
        case VehicleKind::Interceptor:     return 1.35f;
        case VehicleKind::Jeep:     return 1.45f;
        case VehicleKind::ATeamVan: return 1.50f;
        case VehicleKind::Tank:
        case VehicleKind::MobileAA: return 2.05f;
        default:                    return 1.50f;
    }
}

// Sprint 52: Realistic military shallow-water fording depth (meters of water above riverbed
// through which ground vehicles drive smoothly with ZERO water damage).
//   - Heavy tracked armor (Tank / MobileAA): 1.55m snorkel-free fording depth.
//   - Wheeled light vehicles (Jeep / K.I.T.T. / A-Team Van): 1.05m fording depth.
inline float ground_vehicle_safe_ford_depth(VehicleKind k) {
    switch (k) {
        case VehicleKind::Tank:
        case VehicleKind::MobileAA: return 1.55f;
        case VehicleKind::Jeep:
        case VehicleKind::Interceptor:
        case VehicleKind::ATeamVan: return 1.05f;
        default:                    return 0.0f;
    }
}

// Extra margin beyond safe fording depth before progressive engine flooding damage begins
// (strictly 0.0 damage in all shallow water <= safe_ford + kGroundWaterFloodMargin).
inline constexpr float kGroundWaterFloodMargin = 0.40f;

struct ProjectileSpawnReq {
    Vec3 origin;
    Vec3 vel;
    Vec4 color = {1.0f, 0.85f, 0.35f, 1.0f};
    float damage = 30.0f;
    float splash_radius = 0.0f;
    float splash_impulse = 0.0f;
    float thickness = 0.08f;
    float intensity = 3.5f;
    float gravity = 9.81f;
    float max_life = 3.0f;
    uint8_t team = 1;
    uint8_t weapon_type = 0; // 0=Rifle, 1=MG, 2=Rocket/Missile, 3=Sniper, 4=20/30mm Cannon
    bool owner_is_player = false;
    uint32_t owner_soldier_id = 0xFFFFFFFFu;
    int32_t homing_target_veh_id = -1; // Sprint 7: AIM-9 / AGM-65 active homing vehicle ID (-1 = unguided)
    bool is_enemy_sam = false;         // Sprint 12: Active enemy SAM / R-73 heat-seeking missile chasing player
    // M5b: Ballistic dropoff, aerodynamic drag & Coriolis fields
    float start_damage = -1.0f;        // <0 uses legacy constant `damage`
    float end_damage = -1.0f;
    float falloff_start_m = 0.0f;
    float falloff_end_m = 100.0f;
    float drag_coeff = 0.0f;
    bool coriolis_enabled = true;
    TcArm arm{};                      // TC maps: what it was fired from
    uint8_t report = 0u;               // as in TcRound
    uint32_t thing = 0u;               // guided: the TcThing it goes after ...
    uint8_t seeker = 0u;               // ... and which seeker of the launcher found that
};

struct FlareSpawnReq {
    Vec3 pos;
    Vec3 vel;
    float life = 4.5f;
    uint8_t team = 1;
    int32_t owner_veh_id = -1;
};

struct GrenadeSpawnReq {
    Vec3 origin;
    Vec3 vel;
    uint8_t team = 1;
    bool owner_is_player = true;
    uint32_t owner = 0xFFFFFFFFu;      // soldier who threw it
    KitGadgetId kind = KitGadgetId::None;
    bool dropped = false;              // by somebody who was killed with it in hand: no warning
};

struct ParticleSpawnReq {
    Vec3 pos;
    Vec3 vel;
    Vec4 color = {1.0f, 0.6f, 0.2f, 1.0f};
    float size = 1.0f;
    float growth = 1.0f;
    float life = 0.6f;
    ParticleType type = ParticleType::MuzzleFlash;
    float emissive = 1.0f;
    float drag = 2.0f;
    float gravity = 0.0f;
    int32_t building_idx = -1;
};

struct PlayerWeaponDef {
    const char* name;
    int32_t max_ammo;
    int32_t max_reserve; // Sprint 48: Authentic TC2 finite reserve ammo per kit (refillable via Support Ammo Box / Respawn)
    float fire_interval;
    float reload_time;
    float muzzle_speed;
    float damage;
    float splash_radius;
    float splash_impulse;
    float spread_rad;
    float ads_fov_deg;
    float recoil_kick;
    float tracer_thickness;
    float tracer_intensity;
    Vec4 tracer_color;
    uint8_t weapon_type;
    SoundEventType sound;
};

// Sprint 20: AI Helicopter Air-Assault Troop Drop Mission Phases
enum class AirAssaultPhase : uint8_t {
    None = 0,
    Loading = 1,
    Transit = 2,
    ApproachHover = 3,
    Dropping = 4,
    ReturnToBase = 5
};

struct VehicleEntity {
    int32_t id = 0;
    VehicleKind kind = VehicleKind::Jeep;
    std::string name;
    std::string template_name;
    int32_t team = 1;

    int32_t body_mesh_id = -1;
    int32_t main_rotor_mesh_id = -1;
    int32_t tail_rotor_mesh_id = -1;
    Vec3 main_rotor_offset = {0.0f, 2.2f, 0.2f};
    Vec3 tail_rotor_offset = {0.35f, 1.7f, -6.4f};
    float mesh_scale = 1.0f;
    uint8_t mesh_set = 0xFFu; // of VehicleMeshSets
    float ground_offset_y = 0.0f; // Sprint 18: Exact distance from mesh origin y=0 down to wheels/treads/skids/gear

    // Sprint 13: Real 3D 1P Interior Cockpit Mesh & Camera Offset
    int32_t cockpit_mesh_id = -1;
    Vec3 cockpit_cam_offset = {0.0f, 1.35f, 1.60f};
    int32_t interior_mesh_id = -1;

    // Sprint 17: Independent Rotating Tank & Mobile AA Turret
    int32_t turret_mesh_id = -1;
    Vec3 turret_offset = {0.0f, 1.55f, 0.0f};
    float turret_yaw = 0.0f;
    float turret_pitch = 0.0f;
    Vec3 ai_aim_pos{};
    float ai_aim_timer = 0.0f;

    Vec3 spawn_pos;
    float spawn_yaw = 0.0f;

    Vec3 pos;
    Vec3 vel;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float rotor_angle = 0.0f;
    float rotor_rpm = 0.0f;

    float hp = 500.0f;
    float max_hp = 500.0f;
    float turbo_energy = 1.0f;
    bool turbo_active = false;
    bool grounded = true;
    bool player_occupied = false;

    // Damage works the way Turncoat does it (core/vehicle_damage.h, vehicle_damage.inl)
    int32_t damage_id = -1;         // which one of LoadedLevel::vehicle_damage it is
    uint64_t lost_parts = 0ull;     // doors, wheels, tips of wings that were shot off: bits of VehicleDamageDef::parts
    uint32_t lost_pylons = 0u;      // and the missiles that hung on them
    std::vector<float> part_wear;   // how much of the health of each of them is used up
    float seen_hp = 0.0f;           // health at the end of the last tick
    float unhurt_s = 99.0f;         // since it was hit
    float last_hit = 0.0f;          // the latest hit of this tick, as a share of max_hp
    bool hurt_by_player = false;    // who did that
    bool disabled = false;          // limps and burns down by itself
    float dying_s = 0.0f;           // no health left: falls or burns for so long before it blows up
    bool dying_for_player = false;  // whose kill that is
    bool burnt_out = false;
    Vec3 fall_spin{};               // aircraft that fall: how they turn, about their own axes
    bool broke_up = false;          // the wreck lies around in pieces (VehicleWrecks), here nothing is left

    // Sprint 3: Destructible Wreck & Respawn State
    bool is_wreck = false;
    float wreck_smoke_timer = 0.0f;
    // Sprint 30: Progressive Vehicle Damage VFX Timers (Smoke/Fire + Sparks/Embers)
    float damage_vfx_timer = 0.0f;
    float damage_spark_timer = 0.0f;
    // Sprint 43: Progressive Aircraft Water Submersion Timer (>2% submerged in water -> escalating damage & seabed sinking)
    float water_submerge_sec = 0.0f;
    // Sprint 53: Track whether TC "VEHICLE DISABLED +100" (<35% HP) bonus was already awarded this life
    bool veh_disabled_awarded = false;
    // Sprint 59: Turncoat Vehicle Spotting state (10s duration, player & bot spotting!)
    float spotted_by_t1_timer = 0.0f;
    float spotted_by_t2_timer = 0.0f;
    float spotted_age_t1 = 99.0f;
    float spotted_age_t2 = 99.0f;
    bool spotted_by_player = false;
    float ai_spot_cd = 0.0f;

    // AI Driver / Pilot fields (StealthHeli, INTERCEPTOR, A-Team Van stay reserved for player!)
    bool ai_reserved_for_player = false;
    bool ai_controlled = false;
    float ai_retarget_timer = 0.0f;
    float ai_fire_cd = 0.0f;
    float ai_orbit_phase = 0.0f;
    Vec3 ai_target_pos;
    float respawn_timer = 0.0f;

    float primary_cd = 0.0f;
    float secondary_cd = 0.0f;
    float jump_cd = 0.0f;
    float veh_gun_bloom_deg = 0.0f;
    float veh_gun_bloom_hold = 0.0f;
    uint32_t barrel_toggle = 0;
    float collision_radius = 3.2f;
    Vec3 obb_half_extents = { 1.5f, 1.2f, 2.8f };

    // Sprint 48: Authentic TC2/AIX2 Finite Vehicle Weapons & Ordnance (Zero Infinite Explosives!)
    int32_t primary_ammo = 0;       // Coaxial MG / Roof MG / Aircraft Cannon rounds
    int32_t primary_ammo_max = 0;
    int32_t secondary_ammo = 0;     // Tank shells (40), MobileAA SAMs (12), Jet missiles (6), Heli Hydras (16); 0 on light armor!
    int32_t secondary_ammo_max = 0;
    int32_t alt_ammo = 0;           // Jet Mk-82 bombs (4-6), Attack Heli Hellfire/TV missiles (8); 0 on ground/light armor!
    int32_t alt_ammo_max = 0;
    float rearm_accum = 0.0f;       // Smooth accumulator for Airfield / Carrier / Friendly-CP auto-rearm
    uint8_t hardpoint_count = 0u;
    uint32_t valid_hardpoint_mask = 0u;
    uint32_t mounted_missile_mask = 0u;

    // Sprint 7: 6-DOF Fighter Jet Orthonormal Basis, Aerodynamics, Countermeasures & FFB state
    Vec3 basis_right = {1.0f, 0.0f, 0.0f};
    Vec3 basis_up    = {0.0f, 1.0f, 0.0f};
    Vec3 basis_fwd   = {0.0f, 0.0f, 1.0f};
    bool use_basis = false;
    float throttle = 0.45f;
    float airspeed = 0.0f;
    float g_load = 1.0f;
    float flares_cd = 0.0f;
    float collective_load = 0.0f;
    bool stall_warning = false;
    float ffb_recoil_kick = 0.0f;
    float ffb_jolt_x = 0.0f;
    float ffb_jolt_y = 0.0f;
    float ffb_jolt_timer = 0.0f;
    int32_t lock_target_veh_id = -1;
    Vec3 lock_world_pos = {0.0f, 0.0f, 0.0f};
    std::string lock_target_name;
    Vec3 chase_cam_up = {0.0f, 1.0f, 0.0f};
    Vec3 chase_cam_fwd = {0.0f, 0.0f, 1.0f};
    bool chase_cam_init = false;

    // Sprint 12: Per-emitter SAM / A2A homing missile cooldown
    float sam_launch_cd = 0.0f;

    // Sprint 41: Transport Chopper (UH-60 Black Hawk) Independent Left & Right Bot Door-Gunner Minigun cooldowns
    float door_gun_l_cd = 0.0f;
    float door_gun_r_cd = 0.0f;

    // Sprint 20: Combined-Arms Dynamic Vehicle Boarding & UH-60 Black Hawk Air-Assault Troop Drops
    bool ai_air_assault = false;
    AirAssaultPhase air_assault_phase = AirAssaultPhase::None;
    float air_assault_timer = 0.0f;
    float air_assault_drop_cd = 0.0f;
    float air_assault_wash_timer = 0.0f;
    Vec3 air_assault_base_pos{};
    Vec3 air_assault_lz_pos{};
    uint32_t air_assault_target_cp = 0u;
    uint8_t embarked_count = 0u;
    uint32_t soldier_indices[8] = {
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    uint8_t crew_count = 0u; // Dynamic AI crew count (0..2) for dynamically boarded ground vehicles

    // Sprint 21: 6-DOF Ace Fighter-Pilot BFM & Nap-of-the-Earth Attack Chopper AI State
    AcePilotState ace_ai{};

    // M5a F11: CompositeMesh bone roles & kinematic articulation state (wheels, steer, barrel recoil, control surfaces, gear, VTOL)
    TcVehicleBoneRoles bone_roles{};
    float wheel_roll_angle = 0.0f;
    float steer_angle = 0.0f;
    float barrel_recoil = 0.0f;
    float control_aileron = 0.0f;
    float control_elevator = 0.0f;
    float control_rudder = 0.0f;
    float gear_deploy_01 = 1.0f;
    float hover_nozzle_01 = 0.0f;
    float suspension_heave = 0.0f;
    float prev_yaw_for_steer = 0.0f;
    Vec3  prev_pos_for_wheel{};
    bool  articulation_init = false;

    // Wave A R2: Authentic TC vehicle/air weapon recoil kick & recovery
    float recoil_cam_pitch = 0.0f;
    float recoil_cam_yaw = 0.0f;
    float recoil_target_pitch = 0.0f;
    float recoil_target_yaw = 0.0f;
    float recoil_decrease_factor = 12.0f;

    void init_basis_from_yaw_pitch(float yaw_rad, float pitch_rad = 0.0f, float roll_rad = 0.0f);
    Mat4 compute_transform() const;
    VehicleRenderState to_render_state() const;
};

// The camera outside the player's head (outside_view.inl)
struct OutsideView {
    bool on = false;                // it has left the eyes: their body is in the picture, their arms are not
    bool resting = false;           // nobody has touched anything for a while
    bool fresh = false;             // they have not been on the field
    float behind01 = 0.0f;          // 0 = in the eyes, 1 = over the shoulder
    float circle01 = 0.0f, turn = 0.0f; // 1 = on its round; how far round (radians)
    float idle_s = 0.0f;
    float leave01 = 0.0f, first_turn = 0.0f; // while nobody touches anything: how far out of the head it is, and in which direction it went
    float spin = 0.0f, way = 1.0f, away = 0.0f; // radians/s on its round, which way round, and m off
    float least = 0.0f, least_s = 0.0f; // the least room (m) on the next stretch of it, known for so long
    bool tight = false;             // no room behind them: seen through their eyes as long as it lasts
    bool left = false;              // over the left shoulder, because there is a wall on the right
    float beside01 = 1.0f, room01 = 1.0f; // how far aside (-1 = left) and back it is
    float aim_far = 0.0f;           // 1 / distance to where a shot would end, 0 = not known
    float steps = 0.0f;             // full steps of the legs
    Vec3 eye{}, dir{ 0.0f, 0.0f, 1.0f }, aim{}; // as in RenderFrameData::outside
    Vec3 cam{}, look{ 0.0f, 0.0f, 1.0f };
};

struct PlayerState {
    Vec3 pos;
    Vec3 vel;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    int32_t team = 1;
    bool grounded = true;
    bool crouched = false;
    bool prone = false;          // Sprint 17: Tactical prone stance (`Z` toggle)
    float eye_height = 1.68f;    // Sprint 17: Smoothly interpolated eye height (0.52m prone / 1.05m crouch / 1.68m stand)
    bool free_cam = false;
    bool show_minimap = true;
    bool show_scoreboard = false;

    // TC2 Next v2 Kit, Deploy, ADS, DeathCam & Medic state
    KitId kit = KitId::Assault;
    bool player_alive = true;
    bool deployed = true;
    bool menu_bg_mode = false;
    bool zombie_horde_mode = false;
    bool ads_active = false;
    float ads_blend = 0.0f;
    float more_view = 0.0f; // degrees beyond the usual field of view, see TcHandsLens
    float death_timer = 0.0f;
    float weapon_recoil = 0.0f;
    float weapon_bob = 0.0f;
    float weapon_bob_phase = 0.0f;
    float medic_heal_cd = 0.0f;
    bool medic_pulse_triggered = false;
    float hit_dir_angle = 0.0f;
    std::string killer_name;

    // Sprint 3: Grenades, Reload Animation, Support Ammo Box, Sniper Sway, Vehicle 1P/3P Cam
    uint32_t grenades = 3;
    uint32_t max_grenades = 3;
    float grenade_cd = 0.0f;
    float reload_duration = 1.55f;
    float reload_progress = 0.0f;
    float support_ammo_cd = 0.0f;
    bool support_ammo_triggered = false;
    bool vehicle_third_person = true;
    uint8_t vehicle_cam_mode = 0u; // Sprint 35: 0=Cockpit+Dash, 1=Virtual HUD (No Dash), 2=External Follow Close, 3=External Follow Wide
    float breath_hold_energy = 1.0f;
    float sniper_sway_yaw = 0.0f;
    float sniper_sway_pitch = 0.0f;

    int32_t weapon_idx = 0; // 0..4 matches KitId (Assault, Support, AntiTank, Sniper, Medic)
    int32_t ammo[5] = {30, 150, 30, 5, 30};
    int32_t reserve_ammo[5] = {180, 450, 180, 25, 180}; // Wave A R5: AntiTank primary is now Carbine (30+180); SMAW moved to Gadget1!
    float fire_cd = 0.0f;
    float reload_timer = 0.0f;

    int32_t in_vehicle_idx = -1;
    int32_t nearest_vehicle_idx = -1;
    // With TC's rules (tc_wheels_player.inl)
    int32_t only_vehicle = -2;        // the one [E] opens, -1: none, -2: whichever is closest
    bool rides_along = false;         // not at the wheel
    bool seat_view = false;           // the camera is at seat_eye and looks where the player looks
    Vec3 seat_eye{};
    float seat_zoom = 1.0f;
    Vec3 seat_lift{};               // the eye of a pilot sits this much higher than the cockpit's own, to see over the panel

    float hitmarker_timer = 0.0f;
    bool hitmarker_kill = false;
    float damage_flash_timer = 0.0f;
    float muzzle_flash_timer = 0.0f;
    float since_damaged_timer = 5.0f;
    float respawn_delay = 0.0f;

    int32_t score = 0;
    int32_t kills = 0;
    int32_t deaths = 0;
    std::vector<std::string> killfeed;

    // Free-cam / preset camera state
    Vec3 freecam_pos;
    float freecam_yaw = 0.0f;
    float freecam_pitch = -0.35f;
    int32_t camera_preset = 0;
    float aspect_ratio = 16.0f / 9.0f;

    // Last computed camera basis for RenderFrameData
    Vec3 cam_pos;
    Vec3 cam_fwd = {0.0f, 0.0f, 1.0f};
    Vec3 cam_right = {1.0f, 0.0f, 0.0f};
    Vec3 cam_up = {0.0f, 1.0f, 0.0f};
    float cam_fov_deg = 72.0f;

    // Sprint 7: Cockpit POV Hat look offsets (radians)
    float hat_look_yaw = 0.0f;
    float hat_look_pitch = 0.0f;

    // Sprint 8: Last-tick joystick state for rolling/lag cameras & flight HUD telemetry
    bool joy_active = false;
    float joy_roll = 0.0f;
    float joy_pitch = 0.0f;
    float joy_yaw = 0.0f;

    // Sprint 10: Parachute Eject/Glide, Aircraft Special Ordnance Mode & Airfield Resupply
    bool parachuting = false;
    bool can_deploy_parachute = false;
    bool airborne_eject = false;
    float parachute_yaw = 0.0f;
    float peak_fall_speed = 0.0f;
    uint8_t aircraft_ordnance_mode = 0; // Jet: 0=AIM-9, 1=Mk-82 CCIP; A-10: 0=AGM-65, 1=Mk-82 CCIP; Heli: 0=Hydra-70, 1=AGM-114 Hellfire
    bool airfield_resupply_active = false;

    // Sprint 12: RWR (Radar Warning Receiver) & Physical Decoy Flare Spoofing state
    float rwr_lock_progress = 0.0f;
    bool rwr_lock_warning = false;
    bool rwr_missile_inbound = false;
    float rwr_threat_bearing_rad = 0.0f;
    float rwr_missile_dist_m = 0.0f;
    uint32_t rwr_threat_count = 0;
    float flare_spoof_banner_timer = 0.0f;

    // Sprint 13: Multi-Seat Pilot/Gunner (F1/F2), FLIR Thermal & Live Wire-Guided TV-Missile
    uint8_t vehicle_seat = 0;         // 0 = Pilot (F1), 1 = Gunner (F2)
    uint8_t flir_mode = 0;            // 0 = OFF, 1 = WHITE-HOT, 2 = BLACK-HOT
    float gunner_yaw = 0.0f;
    float gunner_pitch = -0.35f;
    bool tv_active = false;
    Vec3 tv_pos{};
    Vec3 tv_vel{};
    float tv_yaw = 0.0f;
    float tv_pitch = -0.35f;
    float tv_fuel = 0.0f;
    float tv_max_fuel = 6.5f;
    Vec3 tv_launch_origin{};

    // Sprint 23: True Water Wading & Swimming Physics
    bool swimming = false;
    float water_depth = 0.0f;
    float swim_splash_timer = 0.0f;

    // Sprint 24: 1P Tactical High-Ready Walk/Sprint <-> Level Combat Aim
    float combat_ready_timer = 0.0f;
    float weapon_ready_blend = 0.0f; // 0.0 = High-Ready barrel UP, 1.0 = Combat Aim leveled down-range
    float move_speed_norm = 0.0f;    // 0..1 horizontal speed normalized to sprint
    bool sprinting = false;

    // Sprint 50: TC Ground Feel (Surface-Aware Stride Foley, Tactile Landing Dip & Low-Wall Vaulting)
    float footstep_accum = 0.0f;
    float landing_dip = 0.0f;
    float vault_cd = 0.0f;

    // Sprint 26: Visceral Player Hit-Punch, Rapid-Stack Guard, Near-Miss Whiz & Gold Headshot Hitmarker
    float hit_punch_pitch = 0.0f;
    float hit_punch_roll = 0.0f;
    float hit_punch_vel_pitch = 0.0f;
    float hit_punch_vel_roll = 0.0f;
    float damage_punch_intensity = 0.0f;
    float near_miss_flash = 0.0f;
    float hit_stack_guard_timer = 0.0f;
    float hit_stack_accum = 0.0f;
    bool hitmarker_headshot = false;
    bool hitmarker_vehicle = false; // Sprint 53: Distinct TC orange-amber vehicle/armor hitmarker
    bool hitmarker_heavy = false;
    float veh_hit_score_accum = 0.0f; // Sprint 53: Accumulates vehicle damage for periodic "VEHICLE HIT +20" ticks
    float onfoot_ffb_jolt_x = 0.0f;
    float onfoot_ffb_jolt_y = 0.0f;
    float onfoot_ffb_jolt_timer = 0.0f;

    // Sprint 27: TC Falling-Body DeathCam -> Killcam Tracking & TC Kill Score Stack
    Vec3 death_pos{};
    float death_ground_y = 0.0f;
    float death_start_eye_h = 1.68f;
    float death_yaw = 0.0f;
    float death_pitch = 0.0f;
    float death_fall_timer = 0.0f;
    bool death_thud_played = false;
    float death_roll_sign = 1.0f;
    // Sprint 43 + Sprint 56: Ballistic thrown/falling/blast-pushed dead player TC ragdoll body!
    Vec3 death_vel{};
    bool death_body_airborne = false;
    bool death_body_bounced = false;
    uint8_t death_dir_mode = 0;        // 0..7 TC directional death / prone flip / explosive ragdoll mode
    bool death_was_prone = false;      // 1 if killed while prone (triggers TC prone flip-back/side-roll!)
    bool death_side_neg = false;       // Directional roll sign away from incoming bullet/blast
    float death_ragdoll_angle = 0.0f;  // Live 3D pitch tumble angle (rad)
    float death_ragdoll_roll = 0.0f;   // Live 3D roll tumble angle (rad)
    float death_ragdoll_spin = 0.0f;   // Live pitch tumble velocity (rad/s)
    float death_ragdoll_roll_spin = 0.0f; // Live roll tumble velocity (rad/s)
    bool death_thrown = false;            // The body is a real ragdoll now (ragdoll.h); WarSimulation moves it
    uint32_t killer_soldier_id = 0xFFFFFFFFu;
    Vec3 killer_pos{};
    bool killer_pos_valid = false;
    std::string killer_weapon;
    std::string killer_kit;
    float killer_hp_frac = 0.0f;
    float killer_dist_m = 0.0f;
    bool killer_headshot = false;

    OutsideView outside;
    TcScoreEvent tc_score_events[5] = {};
    uint8_t tc_score_count = 0;
    int32_t tc_streak_points = 0; // Sprint 53: Running TC cumulative combo score total
    float tc_streak_timer = 0.0f;
    std::string tc_last_victim;
    std::string tc_last_weapon;
    float tc_kill_banner_timer = 0.0f;
    bool tc_kill_was_headshot = false;

    // Sprint 29: Live AI Medic Rescue & Climbable Carrier Fly-Bridge Ladder State
    bool waiting_for_medic = false;
    float medic_nearest_dist_m = 999.0f;
    float medic_revived_banner_timer = 0.0f;
    bool on_ladder = false;
    int32_t active_ladder_idx = -1;
    float ladder_dismount_cd = 0.0f;

    // Sprint 34: Speed-of-Sound Blast Shockwave Micro-Camera Thump (spring-damped, fades over ~0.28s)
    float shockwave_thump_pitch = 0.0f;
    float shockwave_thump_roll = 0.0f;
    float shockwave_thump_vel_pitch = 0.0f;
    float shockwave_thump_vel_roll = 0.0f;

    // Sprint 47: TC Peripheral Suppression Blur & Vignette Intensity [0..1]
    float suppression = 0.0f;

    // Sprint 64: TC Kit Loadout, Attachments, M9 Sidearm & Active 5-Slot Gadget State
    PlayerLoadoutConfig loadout{};
    KitEquipSlot active_slot = KitEquipSlot::Primary;
    bool laser_sight_enabled = true;
    int32_t sidearm_ammo = 15;
    int32_t sidearm_max_ammo = 15;
    int32_t sidearm_reserve = 60;
    int32_t gadget1_ammo = 4;
    int32_t gadget1_max_ammo = 4;
    float gadget1_cooldown = 0.0f;
    int32_t gadget2_ammo = 3;
    int32_t gadget2_max_ammo = 3;
    float gadget2_cooldown = 0.0f;
    int32_t gadget3_ammo = 3;
    int32_t gadget3_max_ammo = 3;
    float gadget3_cooldown = 0.0f;
    int32_t special_tool_ammo = 1;
    int32_t tactical_gear_ammo = 1;
    float knife_swing_cd = 0.0f;
    float knife_strike_timer = 0.0f; // > 0: slash under way, the blade lands when this runs out
    bool stab = false;               // the knife is only out for one stab ...
    KitEquipSlot before_stab = KitEquipSlot::Primary; // ... and this comes back afterwards
    float repair_recharge_accum = 0.0f;
    bool fire_prev = false;
    bool alt_fire_prev = false;
    bool fired_suppressed_this_tick = false;
    bool fired_loud_this_tick = false;
    bool pending_gadget_trigger = false;
    KitGadgetId pending_gadget_kind = KitGadgetId::None;
    uint8_t pending_gadget_slot = 0u; // 1=Gadget1, 2=Gadget2, 3=Gadget3, 6=Knife
    bool pending_c4_detonate = false;
    SquadOrderType pending_squad_order = SquadOrderType::None; // given with the squad PDA, carried out next tick
    bool repair_torch_firing = false;
    bool defib_target_in_range = false;
    bool repair_target_in_range = false;
    bool repair_target_is_enemy = false;
    float repair_target_hp_frac = 1.0f;
    uint8_t c4_planted_count = 0u;
    std::string gadget_status_banner;
    float gadget_status_timer = 0.0f;
    uint8_t soldier_camo = 0u; // M3 F6: SoldierCamoId selected on deploy
    uint8_t primary_weapon_id = 0u; // M4 F9: PrimaryWeaponId (0 = KitDefault, 1..20 = B2K+CQ)

    // M4 F8/F10: 1P ANT Animation State Machine telemetry (drives gloved arms + weapons + gadgets)
    uint8_t fp_ant_action = 1u;      // 0=Idle,1=Deploy,2=Undeploy,3=Sprint,4=ReloadFull,5=ReloadEmpty,6=Fire,7=FireLoop,8=FireCharge,9=Throw,10=BoltAction
    float fp_ant_action_timer = 0.45f;
    float fp_ant_action_dur = 0.45f;
    float fp_ant_fire_timer = 0.0f;
    float fp_ant_sprint_blend = 0.0f;
    float fp_ant_anim_time = 0.0f;
    bool fp_ant_reload_empty = false;

    // M5b: Authentic TC dynamic spread bloom, first-shot burst counter & effective spread telemetry
    float weapon_bloom_deg = 0.0f;
    float weapon_bloom_hold_timer = 0.0f;
    uint32_t burst_shot_count = 0u;
    float last_shot_spread_deg = 0.0f;

    // Wave A R2: Smooth TC GunSwayData camera recoil chase & recovery
    float recoil_cam_pitch = 0.0f;
    float recoil_cam_yaw = 0.0f;
    float recoil_target_pitch = 0.0f;
    float recoil_target_yaw = 0.0f;

    // Wave A R4: Timed reload-stage & sniper bolt audio cue latches
    bool reload_short_cue_sent = false;
    bool reload_long_cue_sent = false;
    bool bolt_cue_sent = false;

    TcPlayerState tc;
};

// One knife slash: TC's clip fills the whole swing and the blade crosses the view a third of the way in.
inline constexpr float kKnifeSwingSec = 0.65f;
inline constexpr float kKnifeStrikeSec = 0.25f;

// By TC's rules the next slash can follow before the last one has played to its end.
TcLookRange LookRangeOf(const PlayerState& p); // on a TC map, see tc_player.inl
inline bool KnifeIsFree(const PlayerState& p) {
    const float every = 1.0f / std::max(1.0f, GetTcGadgetSpec(KitGadgetId::Knife).per_second);
    return p.knife_strike_timer <= 0.0f && p.knife_swing_cd <= std::max(0.0f, kKnifeSwingSec - every);
}

// Sprint 64: Synchronizes gadget slots & ammo caps with player.kit and player.loadout
void sync_player_kit_gadgets(PlayerState& player, bool refill_ammo = true);

// Sprint 34: Triggers a crisp, spring-damped micro-camera shockwave thump (scaled by strength * 0.022 rad)
void trigger_shockwave_camera_thump(PlayerState& player, const Vec3& blast_origin, float strength);

inline Vec3 compute_chopper_turret_pos(const VehicleEntity& v) {
    const Vec3 fwd = { std::sin(v.yaw), 0.0f, std::cos(v.yaw) };
    return v.pos + fwd * 2.6f + Vec3{ 0.0f, -1.65f, 0.0f };
}

// Sprint 30: Computes world-space engine bay / turbine / stern position for progressive damage smoke, flames & sparks
Vec3 compute_vehicle_engine_bay_pos(const VehicleEntity& v);

// F12 + F14b: Resolve verified unobstructed 1P cockpit eye-offset for TC cockpits
Vec3 resolve_tc_cockpit_cam_offset(const LoadedLevel& level, int32_t cockpit_mesh_id, const Vec3& raw_offset);

// F12: Assign team-split vehicle meshes with 44-map TC2/AIX2 fallback
void assign_vehicle_mesh(VehicleEntity& v, const LoadedLevel& level);
SolidBox vehicle_box(const VehicleEntity& v); // around its hull

const PlayerWeaponDef& get_player_weapon_def(int32_t idx);
void init_vehicle_ammo(VehicleEntity& v);
void consume_mounted_missile_pylons(VehicleEntity& v, bool alt_ordnance = false, uint32_t count = 1u);
void sync_mounted_missile_mask_on_rearm(VehicleEntity& v);
void refill_player_ammo(PlayerState& player);
void raise_tc_gun(PlayerState& player, std::vector<AudioEvent>& sounds, KitEquipSlot slot = KitEquipSlot::Primary); // of a kit they have just picked up

void push_killfeed(PlayerState& player, const std::string& entry);
void push_tc_score_event(PlayerState& player, const char* label, int32_t points, bool is_bonus);

void init_vehicles_for_level(
    const LoadedLevel& level,
    const Vec3& player_spawn,
    float player_spawn_yaw,
    const StaticCollider* collider,
    std::vector<VehicleEntity>& out_vehicles,
    const Vec3* battlefront_center = nullptr,
    const std::vector<int32_t>* balanced_cp_owners = nullptr,
    bool enable_ai_pilots = true);

// Cleanly parks an unpiloted aircraft on its grounded spawn pad (zero mid-air drops in 0-bot mode!)
void ground_unpiloted_aircraft(
    VehicleEntity& v,
    const TerrainData& terrain,
    const StaticCollider* collider);

void update_player_and_vehicles(
    float dt,
    float time_sec,
    const PlayerInputState& input,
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
    std::vector<FlareSpawnReq>* out_flares = nullptr,
    const std::vector<LadderZone>* ladders = nullptr,
    const VehicleWrecks* wrecks = nullptr,
    const PeopleAround* people = nullptr,
    bool all_vehicles = true); // and what every vehicle does by itself: once per tick, however many people play

void compute_camera_matrices(
    const PlayerState& player,
    const std::vector<VehicleEntity>& vehicles,
    const TerrainData& terrain,
    const Vec3& battlefront_center,
    float time_sec,
    RenderFrameData& out_frame,
    const StaticCollider* collider = nullptr,
    const Mat4* look = nullptr); // TC maps: where the arms' clip takes the eyes (HeldPose::look)

void acquire_air_target_lock(
    VehicleEntity& v,
    const Vec3& aim_fwd,
    const std::vector<VehicleEntity>& vehicles);

} // namespace turncoat::sim
