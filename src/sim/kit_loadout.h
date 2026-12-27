#pragma once

#include "../core/game_state.h"
#include "../core/math.h"
#include "../core/types.h"
#include "static_collider.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::sim {

// ============================================================================
// Sprint 64: Kit Loadout, Attachments & Deployed Gadget World System
// ============================================================================

struct SidearmWeaponDef {
    const char* name = "M9 PISTOL";
    int32_t max_ammo = 15;
    int32_t max_reserve = 60;
    float fire_interval = 0.14f;
    float reload_time = 1.45f;
    float muzzle_speed = 340.0f;
    float damage = 26.0f;
    float spread_rad = 0.014f;
    float ads_fov_deg = 58.0f;
    float recoil_kick = 0.018f;
};

struct M320LauncherDef {
    const char* name = "M320 40MM HE";
    int32_t max_ammo = 4;
    float fire_interval = 1.35f;
    float muzzle_speed = 68.0f;
    float damage = 135.0f;
    float vehicle_damage = 140.0f;
    float splash_radius = 6.2f;
    float splash_impulse = 14.0f;
    float gravity = 14.5f;
};

const SidearmWeaponDef& GetM9SidearmDef();
const M320LauncherDef& GetM320LauncherDef();

// M5b: Evaluated stance x ADS x motion x attachment spread cone & shot ballistics from TC EBX
struct TcEvaluatedShotBallistics {
    float effective_rpm = 650.0f;  // with working the bolt or pump
    float rate_of_fire_rpm = 650.0f;
    float fire_interval_s = 0.092f;
    float muzzle_speed_mps = 600.0f;
    float gravity_mps2 = 9.81f;
    float drag_coeff = 0.0005f;
    float start_damage = 25.0f;
    float end_damage = 18.4f;
    float falloff_start_m = 8.0f;
    float falloff_end_m = 50.0f;
    float time_to_live_s = 1.5f;
    uint32_t pellets_per_shot = 1u;
    bool is_silenced = false;
    TcGunHandling handling{};     // with the attachments applied
    float blast_damage = 0.0f;     // explosive shells
    float blast_radius_m = 0.0f;
    int32_t mag_size = 30;         // with the round in the chamber where there is one (handling.chambered_round)
    int32_t num_mags = 6;          // counting the one in the gun
    float reload_empty_s = 2.5f;
    float reload_tactical_s = 1.9f;
    bool hides_flash = false;      // suppressor or flash suppressor
    int32_t MaxReserve() const { return std::max(0, num_mags - 1) * mag_size; }
};

// What the sight of a guided launcher or a laser designator locks on to (TC's LockingControllerData).
struct TcSeekerSpec {
    enum class By : uint8_t { Nothing, Anything, Radar, Heat, Laser };
    By by = By::Nothing;
    bool needs_sight = true;
    bool takes_empty = false;      // also what nobody steers
    float lock_s = 1.0f;
    float keep_s = 0.5f;           // the lock outlives the target's leaving by this much
    float other_s = 0.5f;          // another target has to look better for so long
    float range_m = 0.0f;
    float cone_deg = 0.0f;         // off the middle of the sight
    float least = 0.0f;            // a target gives off more than this
    float aside_counts = 1.0f, away_counts = 1.0f; // which of several is the best one
};
// What flies with an engine (MissileEntityData); its top speed is TcGadgetSpec::speed_mps.
struct TcEngineSpec {
    float leaves_mps = 0.0f;       // out of the tube, 0 = no engine
    float push_mps2 = 0.0f;
    float starts_s = 0.0f;
    float turn_deg_s = 0.0f;
    float first_ahead_m = 0.0f, first_up_m = 0.0f; // where it makes for ...
    float steers_s = 0.0f;         // ... until it goes after its target
    float short_m = 0.0f, over_m = 0.0f; // by way of a point this far in front of it and above it
    float near_m = 0.0f, near_s = 0.0f;  // once this close it goes off that much later, hit or not
    float direct_damage = 0.0f, blast_damage = 0.0f, blast_impulse = 0.0f;
};

// Launchers, grenades and other gadgets that fire or blow up. Read from TC's own files when a
// TC level loads; the values here are only used when that fails.
struct TcGadgetSpec {
    bool from_game = false;
    float speed_mps = 60.0f;
    float gravity_mps2 = 9.8f;
    float direct_damage = 0.0f;    // on whoever it hits, before the blast
    TcBodyFactors body{};
    float blast_damage = 0.0f;
    float blast_inner_m = 0.0f;    // full damage within this
    float blast_radius_m = 0.0f;
    float blast_impulse = 2000.0f;
    float blast2_damage = 0.0f;    // rockets and 40 mm shells: second, weaker blast that opens cover
    float blast2_inner_m = 0.0f;
    float blast2_radius_m = 0.0f;
    float fuse_s = 0.0f;           // 0 = goes off on impact
    float ttl_s = 10.0f;
    uint32_t pellets = 0u;
    float falloff_start_m = 0.0f;  // of the pellets
    float falloff_end_m = 0.0f;
    float end_damage = 0.0f;
    float reload_s = 2.5f;
    bool reload_waits = false;     // until trigger and sight are let go
    int32_t mag_size = 1;
    int32_t max_reserve = 3;       // beyond the one that is loaded or in hand
    float suppression = 20.0f;
    TcNearMiss near_miss{};
    float knock = 25.0f;           // the push of a hit, see TcGunHandling
    bool blames = false;           // whoever its blast hurts is shown who fired it, not where it went off
    // Mines and charges
    int32_t max_placed = 0;        // one soldier can have out (0 = no limit known)
    float health = 0.0f;           // bullets and blasts can destroy it (0 = they cannot)
    float smoulders_s = 0.0f;      // that has had enough and smokes for so long before it bursts
    float trigger_radius_m = 0.0f; // goes off when a soldier comes this near (0 = soldiers do not set it off)
    float trigger_angle_deg = 360.0f;
    float trigger_min_speed_mps = 0.0f; // sneaking past slower than this is safe
    float arm_s = 0.0f;
    float vehicle_trigger_radius_m = 0.0f;
    float vehicle_arm_s = 0.0f;
    float defuse_radius_m = 0.0f;
    // Shells and rockets
    float arm_flight_s = 0.0f;     // a shell that hits sooner than this after leaving the tube is not armed yet
    float speed_up_mps = 0.0f;     // upward part of the throw or shot, on top of speed_mps
    float tilt = 0.0f;             // it leaves this much above where the launcher points, for every metre ahead
    float LeavesWith() const { return engine[0].leaves_mps > 0.0f ? engine[0].leaves_mps : speed_mps; } // m/s; a rocket gets faster after that
    float FlightTo(float metres) const;                                                               // s
    TcSeekerSpec seeker[2]{};     // the second one looks when the first finds nothing
    TcEngineSpec engine[2]{};     // of what is fired at what the first or the second one has found
    bool only_locked = false;      // cannot be fired at anything else
    float paints_s = 0.0f;         // laser designator: its target stays marked for so long
    float heat = 0.0f, radar = 0.0f; // what a seeker sees of the thing itself
    float slides_s = 0.0f;         // mortar: the shell slides down the tube before it is fired ...
    float sky_m = 500.0f, sky_per_m = 3.0f; // ... and falls from this high, and more for every metre it goes
    // Hand grenades: what is left of their speed when they hit something, and when they stay where they are
    float bounce = 0.3f, rest_mps = 0.5f;
    float unspots_s = 0.0f;        // smoke: whoever stands in it when it bursts loses their mark and cannot get one for so long
    // In the hands
    float deploy_s = 0.6f;         // from the pocket to the first use
    float release_s = 0.0f;        // from pulling the trigger until it leaves the hand or stands
    float pull_s = 0.0f;           // hand grenade: before that the pin comes out, and it is held as long as the trigger is
    float falls = 0.0f;            // whoever is killed with it in hand lets go of it: this part of the throw is left
    float inherits = 0.0f;         // part of the thrower's own speed it leaves with
    float ahead_m = 0.0f;          // put down this far in front of the soldier ...
    bool enters = false;           // ... who is at it as soon as it stands: the mortar
    float per_second = 1.0f;       // how often it does its work while the button is held
    float again_s = 0.35f;         // launcher with rounds left: until the next one, pump and all
    float reach_m = 0.0f;          // repair tool, defibrillator
    bool lowers = false;           // launcher: as TcGunHandling::lowers
    float before_s = 0.0f;         // repair tool: until the flame is hot
    float heat_per_hit = 0.0f;     // it stops at 1 ...
    float cool_per_s = 0.0f;
    float cool_enough = 0.0f;      // ... and works again below this
    float bag_delay = 1.0f;        // seconds next to an ammo bag for a new magazine
    // Lying about
    float after_death_s = 0.0f;    // stays this long after its owner's death, 0 = as if nothing had happened
    float steepest_deg = 90.0f;    // slope it still sticks to
    float supply_radius_m = 0.0f;  // bags: whoever stands within ...
    float heal_per_s = 0.0f;       // ... gets this much health
    float ammo_per_s = 0.0f;       // ... and rounds
    float sweep_radius_m = 0.0f;   // motion sensor
    float sweep_every_s = 0.0f;
    float sweep_min_speed_mps = 0.0f;
    float chute_m = 0.0f;          // radio beacon: how high up whoever uses it begins ...
    float chute_min_m = 0.0f;      // ... and how far to the side
    float chute_max_m = 0.0f;
    float spotted_s = 0.0f;        // marked for so long once an enemy has called it out
    // Bolts of the crossbow
    uint8_t material = 0u, blast_material = 0u; // what TC's table of materials calls the round and its explosion, for vehicles
    float marks_m = 0.0f;          // whoever is an enemy, that near and in the open where it strikes, is marked once
    bool marks_through = false;    // ... behind walls, too
    bool marks_on_map = false;     // ... and shows on the map
};
// KitGadgetId::None holds the M67 hand grenade: no gadget uses that entry, and every soldier has grenades.
// Its max_reserve is what is carried beyond the one in hand.
// The two sides differ in their rocket and missile launchers only.
const TcGadgetSpec& GetTcGadgetSpec(KitGadgetId id, uint8_t team = 1u);
// Shot from the shoulder or from under the barrel, a tube or a magazine to be filled again
inline bool IsTcLauncher(KitGadgetId id) {
    switch (id) {
    case KitGadgetId::AtLauncher: case KitGadgetId::AaMissile: case KitGadgetId::Javelin:
    case KitGadgetId::M320GrenadeLauncher: case KitGadgetId::M320Smoke: case KitGadgetId::M320Buckshot: case KitGadgetId::M320Lvg:
    case KitGadgetId::M26Buckshot: case KitGadgetId::M26Flechette: case KitGadgetId::M26Frag: case KitGadgetId::M26Slug:
    case KitGadgetId::Crossbow: case KitGadgetId::CrossbowScoped: return true;
    default: return false;
    }
}
void SetTcGadgetSpec(KitGadgetId id, const TcGadgetSpec& spec, uint8_t team);
// One of the crossbow's bolts (CrossbowBolt): how it flies and what it does. The rest is the crossbow's.
const TcGadgetSpec& GetTcBoltSpec(uint8_t bolt);
// What a gadget fires: for a crossbow the bolt that is on it
inline const TcGadgetSpec& TcShotSpec(KitGadgetId id, uint8_t bolt, uint8_t team) { return IsCrossbow(id) ? GetTcBoltSpec(bolt) : GetTcGadgetSpec(id, team); }
void SetTcBoltSpec(uint8_t bolt, const TcGadgetSpec& spec);

struct TcEvaluatedSpreadResult {
    TcDispersionCone cone{};
    float recoil_pitch_deg = 0.30f;
    float recoil_pitch_max_deg = 10.0f;
    float recoil_yaw_min_deg = -0.22f;
    float recoil_yaw_max_deg = 0.22f;
    float recoil_yaw_abs_deg = 0.22f;
    float recoil_yaw_cap_deg = 10.0f;
    float recoil_decrease_factor = 18.0f;
    float first_shot_recoil_mult = 2.0f;
    bool has_ebx_recoil_mod = false;
    bool barrel_ebx_applied = false;
    bool underbarrel_ebx_applied = false;
};

// What the gun's files say about an attachment, nullptr for an empty slot. Both slots of a gun can hold
// the same kind of thing (a laser, a suppressor ...), so ask by the slot's own enum.
const TcAttachmentBallisticOverride* TcAttachmentData(const TcWeaponBallisticSpec& spec, BarrelAttachment third_slot);
const TcAttachmentBallisticOverride* TcAttachmentData(const TcWeaponBallisticSpec& spec, UnderbarrelAttachment second_slot);

TcEvaluatedShotBallistics EvalTcShotBallistics(
    const TcWeaponBallisticSpec& spec,
    const KitLoadoutSelection& sel);

TcEvaluatedSpreadResult EvalTcGunSpreadCone(
    const TcWeaponBallisticSpec& spec,
    const KitLoadoutSelection& sel,
    bool ads,
    bool crouching,
    bool prone,
    bool moving,
    bool jumping,
    bool sprinting,
    bool laser_enabled,          // the laser is switched on
    bool supported = false,      // the gun rests on its bipod; lying down counts as that
    float pace = 1.0f,           // while moving: how fast, 1 = running (not sprinting)
    float shaken = 0.0f,         // 0..1: rounds flying past
    bool vaulting = false);

struct PrimaryWeaponDef {
    PrimaryWeaponId id = PrimaryWeaponId::KitDefault;
    const char* name = "M4A1";
    float damage = 25.0f;
    float fire_interval = 0.080f;
    float muzzle_speed = 390.0f;
    float spread_rad = 0.011f;
    int32_t mag_size = 31;
    int32_t max_reserve = 186;
    float reload_full_sec = 2.15f;
    float reload_empty_sec = 2.65f;
    float recoil_kick = 0.014f;
    bool is_bolt_action = false;
    bool is_rocket_launcher = false;
    const char* cache_prefix = nullptr;
    const char* ant_ebx = "animations/antanimations/m4a1";
};

const PrimaryWeaponDef& GetPrimaryWeaponDef(PrimaryWeaponId id, KitId kit, uint8_t team = 1u);
// The same with nothing but TC's own numbers.
const PrimaryWeaponDef& GetTcPrimaryWeaponDef(PrimaryWeaponId id);

// What a (sanitized) loadout really carries, on TC2 and on TC maps. team: 1 or 2.
const PrimaryWeaponDef& PrimaryDefFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team);
const TcWeaponBallisticSpec& PrimarySpecFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team);
SidearmWeaponDef SidearmDefFor(const KitLoadoutSelection& sel, uint8_t team);
const TcWeaponBallisticSpec& SidearmSpecFor(const KitLoadoutSelection& sel, uint8_t team);
// What a soldier starts with: loaded plus spare rounds, by the rules of the loadout. perks: bit n = bonus n of
// TcSpecialization, for what the squad shares.
int32_t GadgetAmmoFor(const KitLoadoutSelection& sel, KitGadgetId gadget, uint8_t perks = 0u);
int32_t TcGadgetRounds(KitGadgetId gadget, uint8_t perks);
// Looking down the sight of the primary (or of the pistol). from_game is false on TC2 maps and without a
// TC installation: use OpticAdsFovDeg then.
const TcSightView& SightViewFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team, bool sidearm = false);
// Field of view when aiming with a gadget on TC maps, 0 = it cannot be aimed.
float GadgetSightFov(KitGadgetId id, uint8_t team);
const TcSightView& GadgetSightView(KitGadgetId id, uint8_t team);
// Spread and kick of a launcher or a crossbow
const TcWeaponBallisticSpec& GadgetGunSpec(KitGadgetId id, uint8_t team);
using turncoat::IsPrimaryWeaponValidForKit;
std::vector<PrimaryWeaponId> GetValidPrimaryWeaponsForKit(KitId kit);

// Computes gameplay stat multipliers (recoil, spread, ADS FOV, velocity, stealth, laser)
// and normalized [0..1] live UI performance bars (imported into turncoat::sim with zero ADL conflict).
using turncoat::ComputeAttachmentModifiers;
using turncoat::ComputeWeaponUiPerfBars;
using turncoat::FormatAttachmentSummary;
WeaponUiPerfBars ComputeLoadoutPerfBars(KitId kit, const KitLoadoutSelection& sel);

// Default loadouts & valid class option tables for UI and simulation validation.
KitLoadoutSelection GetDefaultKitLoadout(KitId kit);
PlayerLoadoutConfig GetDefaultPlayerLoadoutConfig();
// What a bot carries on a TC map, one per soldier. gun 0 = the kit's own weapon (TC2 maps).
struct BotGear {
    uint8_t gun = 0u;            // PrimaryWeaponId
    uint8_t optic = 0u;          // OpticAttachment
    uint8_t underbarrel = 0u;    // UnderbarrelAttachment
    uint8_t barrel = 0u;         // BarrelAttachment
    uint8_t sidearm = 0u;        // SidearmId
    uint8_t gadget1 = 0u;        // KitGadgetId
    uint8_t gadget2 = 0u;
    uint8_t specialization = 0u; // TcSpecialization
};
static_assert(sizeof(BotGear) == 8u);

KitLoadoutSelection GearSelection(const BotGear& g);
BotGear GearOf(const KitLoadoutSelection& s); // the other way round
// A believable kit for close quarters: mostly the side's own guns, red dots and grips, a few shotguns and
// PDWs. The same seed always gives the same kit.
BotGear PickBotGear(KitId kit, uint8_t team, uint64_t seed);

// Old rules, or TC's when raw.tc_rules is set. With a team, TC's "kit default" becomes that side's gun.
KitLoadoutSelection SanitizeKitLoadout(KitId kit, const KitLoadoutSelection& raw, uint8_t team = 0u);

std::vector<OpticAttachment> GetValidOpticsForKit(KitId kit);
std::vector<BarrelAttachment> GetValidBarrelsForKit(KitId kit);
std::vector<UnderbarrelAttachment> GetValidUnderbarrelsForKit(KitId kit);
std::vector<KitGadgetId> GetValidGadgetsForKit(KitId kit);

// Lightweight entity descriptors passed into DeployedGadgetWorld queries & ticks
// so this module remains decoupled from WarSimulation::Impl internals.
struct GadgetSoldierTarget {
    uint32_t soldier_id = 0xFFFFFFFFu;
    Vec3 pos{};
    uint8_t team = 1u;
    bool alive = true;
    bool downed_revivable = false;
    float hp = 100.0f;
    float max_hp = 100.0f;
    bool is_player = false;
};

struct GadgetVehicleTarget {
    int32_t vehicle_id = -1;
    Vec3 pos{};
    float yaw = 0.0f;
    float radius = 3.2f;
    float speed = 0.0f;
    float hp = 500.0f;
    float max_hp = 500.0f;
    int32_t team = 0;
    bool is_wreck = false;
    bool occupied = false;
};

// Active physical world gadget entity (up to 64 active simultaneously).
struct DeployedGadget {
    uint32_t id = 0u;
    KitGadgetId kind = KitGadgetId::None;
    uint8_t team = 1u;
    bool owner_is_player = false;
    uint32_t owner_id = 0xFFFFFFFFu;

    Vec3 pos{};
    Vec3 vel{};
    Vec3 normal = {0.0f, 1.0f, 0.0f};
    float yaw = 0.0f;
    bool settled = true;
    bool armed = false;

    float age_sec = 0.0f;
    float max_life_sec = 90.0f;
    float arm_delay_sec = 0.5f;
    float pulse_accum = 0.0f;
    uint32_t pulse_count = 0u;

    float hp = 50.0f;
    float max_hp = 50.0f;

    // Sticky vehicle attachment state (used by C4Explosive)
    int32_t attached_vehicle_id = -1;
    Vec3 local_attach_offset{};
    Vec3 local_attach_normal = {0.0f, 1.0f, 0.0f};
    float attach_base_yaw = 0.0f;
};

// Output events produced by DeployedGadgetWorld::Tick() for WarSimulation to apply.
struct GadgetHealPulseEvent {
    uint32_t soldier_id = 0xFFFFFFFFu;
    bool is_player = false;
    float heal_amount = 12.0f;
    Vec3 source_pos{};
    bool owner_is_player = false;
    uint8_t team = 1u;
};

struct GadgetResupplyPulseEvent {
    uint32_t soldier_id = 0xFFFFFFFFu;
    bool is_player = false;
    int32_t ammo_mags = 1;
    bool refill_grenade = false;
    Vec3 source_pos{};
    bool owner_is_player = false;
    uint8_t team = 1u;
};

struct GadgetExplosionEvent {
    Vec3 pos{};
    float radius = 7.0f;
    float damage = 180.0f;
    float vehicle_damage = 650.0f;
    float impulse = 22.0f;
    uint8_t team = 1u;
    bool owner_is_player = false;
    uint32_t owner_id = 0u;           // soldier, unless it is the player's
    KitGadgetId source_gadget = KitGadgetId::C4Explosive;
    int32_t direct_vehicle_id = -1;
};

struct GadgetRadarSpotEvent {
    uint32_t soldier_id = 0xFFFFFFFFu;
    bool is_player = false;
    Vec3 pos{};
    uint8_t spotting_team = 1u;
    float spot_duration = 3.5f;
    bool owner_is_player = false;
};

struct GadgetSmokePuffEvent {
    Vec3 pos{};
    Vec3 vel{};
    float size = 3.2f;
    float life = 3.8f;
    float opacity = 0.85f;
};

struct GadgetAudioHint {
    SoundEventType sound = SoundEventType::CustomSound;
    std::string custom_name;
    Vec3 pos{};
    float volume = 0.8f;
    bool is_player = false;
};

struct GadgetTickEvents {
    std::vector<GadgetHealPulseEvent> heal_pulses;
    std::vector<GadgetResupplyPulseEvent> resupply_pulses;
    std::vector<GadgetExplosionEvent> explosions;
    std::vector<GadgetRadarSpotEvent> radar_spots;
    std::vector<GadgetSmokePuffEvent> smoke_puffs;
    std::vector<GadgetAudioHint> audio_hints;

    void Clear() {
        heal_pulses.clear();
        resupply_pulses.clear();
        explosions.clear();
        radar_spots.clear();
        smoke_puffs.clear();
        audio_hints.clear();
    }
};

struct DefibReviveResult {
    bool found = false;
    uint32_t soldier_id = 0xFFFFFFFFu;
    Vec3 pos{};
    float dist_m = 0.0f;
    float revive_hp_frac = 0.65f;
};

struct RepairTorchResult {
    bool hit = false;
    int32_t vehicle_id = -1;
    bool is_friendly = false;
    bool is_enemy = false;
    float hp_delta = 0.0f;     // +HP when repairing friendly, -HP when cutting enemy
    float new_hp_frac = 1.0f;
    Vec3 hit_pos{};
    float dist_m = 0.0f;
};

// Computes world-space tactical laser sight endpoint against static geometry, vehicles & terrain.
void ComputeLaserSightBeam(
    const Vec3& muzzle_pos,
    const Vec3& aim_fwd,
    float max_range,
    const TerrainData* terrain,
    const StaticCollider* collider,
    const std::vector<GadgetVehicleTarget>& vehicles,
    TacticalBeamRenderState& out_beam);

class DeployedGadgetWorld {
public:
    static constexpr uint32_t kMaxGadgets = 64u;
    static constexpr float kMedkitRadius = 5.0f;
    static constexpr float kAmmoBoxRadius = 5.5f;
    static constexpr float kTugsRadius = 32.0f;
    static constexpr float kClaymoreRange = 4.5f;
    static constexpr float kClaymoreHalfAngleCos = 0.8433914f; // cos(32.5 deg) -> 65-degree lethal cone

    void Clear();

    uint32_t ActiveCount() const { return static_cast<uint32_t>(gadgets_.size()); }
    const std::vector<DeployedGadget>& Gadgets() const { return gadgets_; }

    uint32_t CountByOwnerAndKind(bool owner_is_player, uint32_t owner_id, KitGadgetId kind) const;

    // Places a physical ground/surface gadget (MedkitBag, AmmoBox, AtMine, Claymore, TugsSensor, C4Explosive).
    // Enforces per-owner limits (replacing oldest of same kind) and global kMaxGadgets cap.
    // Returns monotonic gadget ID (>0) on success, or 0 if kind is not a world-deployable gadget.
    uint32_t DeployGadget(
        KitGadgetId kind,
        const Vec3& pos,
        float yaw,
        uint8_t team,
        bool owner_is_player,
        uint32_t owner_id,
        const Vec3& surface_normal = {0.0f, 1.0f, 0.0f});

    // Throws a ballistic sticky C4 charge that sticks to vehicles, walls, or terrain on impact.
    uint32_t ThrowStickyC4(
        const Vec3& origin,
        const Vec3& throw_vel,
        float yaw,
        uint8_t team,
        bool owner_is_player,
        uint32_t owner_id);

    // Throws a ballistic smoke grenade that settles and emits a billowing smoke screen.
    uint32_t ThrowSmokeGrenade(
        const Vec3& origin,
        const Vec3& throw_vel,
        float yaw,
        uint8_t team,
        bool owner_is_player,
        uint32_t owner_id);

    // Remotely detonates all C4 packs belonging to the specified owner.
    // Returns number of C4 charges detonated.
    uint32_t DetonateC4ForOwner(
        bool owner_is_player,
        uint32_t owner_id,
        std::vector<GadgetExplosionEvent>& out_explosions,
        std::vector<GadgetAudioHint>* out_audio = nullptr);

    // Damages deployed gadgets within radius; destroyed explosive gadgets chain-detonate.
    // Returns number of gadgets destroyed.
    uint32_t DamageGadgetsInRadius(
        const Vec3& center,
        float radius,
        float damage,
        std::vector<GadgetExplosionEvent>& out_chain_explosions);

    // Advances physics, sticky vehicle tracking, arming, periodic pulses, proximity/cone triggers & lifetimes.
    void Tick(
        float dt,
        const TerrainData* terrain,
        const StaticCollider* collider,
        const std::vector<GadgetSoldierTarget>& soldiers,
        const std::vector<GadgetVehicleTarget>& vehicles,
        GadgetTickEvents& out_events);

    // Queries the closest downed revivable friendly soldier in front of the medic for Defibrillator use.
    DefibReviveResult QueryDefibrillatorRevive(
        const Vec3& eye_pos,
        const Vec3& eye_fwd,
        uint8_t medic_team,
        const std::vector<GadgetSoldierTarget>& soldiers,
        float max_range = 3.2f) const;

    // Ray-tests vehicles in front of the engineer for Repair Torch repair (friendly) or cutting (enemy).
    RepairTorchResult QueryRepairTorch(
        const Vec3& eye_pos,
        const Vec3& eye_fwd,
        uint8_t eng_team,
        const std::vector<GadgetVehicleTarget>& vehicles,
        float dt,
        float max_range = 4.2f) const;

    // Packs active gadgets into RenderFrameData::deployed_gadgets for DX12 & DX11 rendering.
    void BuildRenderInstances(
        uint8_t viewer_team,
        std::vector<DeployedGadgetRenderInstance>& out_instances) const;

private:
    static uint32_t MaxActivePerOwner(KitGadgetId kind);
    static void ConfigureGadgetDefaults(DeployedGadget& g);
    void EnforceLimitsForNewGadget(bool owner_is_player, uint32_t owner_id, KitGadgetId kind);

    std::vector<DeployedGadget> gadgets_;
    uint32_t next_id_ = 1u;
    uint32_t smoke_rng_ = 0x51A7BEEFu;
};

} // namespace turncoat::sim
