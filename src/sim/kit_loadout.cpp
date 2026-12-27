#include "kit_loadout.h"
#include "../assets/tc_arsenal_loader.h"
#include "../assets/tc_turncoat_loader.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace turncoat::sim {

namespace {

inline float next_unit_rand(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>((state >> 8) & 0x00FFFFFFu) / 16777216.0f;
}

inline Vec3 rotate_y(const Vec3& v, float angle_rad) {
    const float c = std::cos(angle_rad);
    const float s = std::sin(angle_rad);
    return { v.x * c + v.z * s, v.y, -v.x * s + v.z * c };
}

inline float sample_ground_y(const TerrainData* terrain, const StaticCollider* collider, float wx, float wz, float ref_y, float step_up = 0.05f) {
    if (collider && terrain && terrain->valid()) {
        return collider->SampleSupportHeight(*terrain, wx, wz, ref_y, step_up);
    }
    if (terrain && terrain->valid()) {
        return terrain->sample_height(wx, wz);
    }
    return 0.0f;
}

inline bool is_world_deployable_gadget(KitGadgetId kind) {
    switch (kind) {
    case KitGadgetId::SmokeGrenade:
    case KitGadgetId::AmmoBox:
    case KitGadgetId::C4Explosive:
    case KitGadgetId::AtMine:
    case KitGadgetId::Claymore:
    case KitGadgetId::TugsSensor:
    case KitGadgetId::MedkitBag:
        return true;
    default:
        return false;
    }
}

inline bool is_explosive_gadget(KitGadgetId kind) {
    return kind == KitGadgetId::C4Explosive ||
           kind == KitGadgetId::AtMine ||
           kind == KitGadgetId::Claymore;
}

inline GadgetExplosionEvent make_gadget_explosion(const DeployedGadget& g, int32_t direct_veh_id) {
    GadgetExplosionEvent ev;
    ev.pos = g.pos;
    ev.team = g.team;
    ev.owner_is_player = g.owner_is_player;
    ev.owner_id = g.owner_id;
    ev.source_gadget = g.kind;
    ev.direct_vehicle_id = direct_veh_id;

    switch (g.kind) {
    case KitGadgetId::C4Explosive:
        ev.radius = 9.5f;
        ev.damage = 220.0f;
        ev.vehicle_damage = 750.0f;
        ev.impulse = 26.0f;
        break;
    case KitGadgetId::AtMine:
        ev.radius = 7.0f;
        ev.damage = 145.0f;
        ev.vehicle_damage = 650.0f;
        ev.impulse = 22.0f;
        break;
    case KitGadgetId::Claymore:
        ev.radius = 5.5f;
        ev.damage = 165.0f;
        ev.vehicle_damage = 60.0f;
        ev.impulse = 14.0f;
        break;
    default:
        ev.radius = 4.0f;
        ev.damage = 80.0f;
        ev.vehicle_damage = 50.0f;
        ev.impulse = 10.0f;
        break;
    }
    return ev;
}

} // namespace

// ============================================================================
// Weapon Definitions, Attachment Modifiers & Valid Loadout Tables
// ============================================================================

const SidearmWeaponDef& GetM9SidearmDef() {
    static const SidearmWeaponDef kM9{};
    return kM9;
}

const M320LauncherDef& GetM320LauncherDef() {
    static const M320LauncherDef kM320{};
    return kM320;
}

namespace {
struct TcGadgetTable {
    TcGadgetSpec v[static_cast<size_t>(KitGadgetId::Count)]{};
    TcGadgetTable() {
        auto& m67 = v[static_cast<size_t>(KitGadgetId::None)];
        m67.speed_mps = 18.0f; m67.fuse_s = 3.6f; m67.max_reserve = 0;
        m67.pull_s = 0.5f; m67.release_s = 0.17f; m67.falls = 0.34f;
        m67.blast_damage = 112.0f; m67.blast_inner_m = 1.5f; m67.blast_radius_m = 7.0f;
        auto& he = v[static_cast<size_t>(KitGadgetId::M320GrenadeLauncher)];
        he.blames = true; he.speed_mps = 76.0f; he.gravity_mps2 = 7.2f; he.direct_damage = 100.0f;
        he.blast_damage = 112.0f; he.blast_inner_m = 0.35f; he.blast_radius_m = 5.0f; he.reload_s = 2.6f; he.max_reserve = 2;
        v[static_cast<size_t>(KitGadgetId::M320Smoke)] = he;
        auto& smoke = v[static_cast<size_t>(KitGadgetId::M320Smoke)];
        smoke.blast_damage = 0.0f; smoke.direct_damage = 20.0f; smoke.blast_radius_m = 7.0f; smoke.unspots_s = 10.0f;
        v[static_cast<size_t>(KitGadgetId::M320Lvg)] = he;
        auto& lvg = v[static_cast<size_t>(KitGadgetId::M320Lvg)];
        lvg.blames = false; lvg.fuse_s = 2.5f; lvg.blast_inner_m = 1.5f; lvg.bounce = 0.4f;
        v[static_cast<size_t>(KitGadgetId::M320Buckshot)] = he;
        auto& dart = v[static_cast<size_t>(KitGadgetId::M320Buckshot)];
        dart.pellets = 20u; dart.direct_damage = 25.0f; dart.end_damage = 8.4f; dart.falloff_start_m = 8.0f; dart.falloff_end_m = 50.0f;
        dart.blast_damage = 0.0f; dart.blast_radius_m = 0.0f; dart.speed_mps = 400.0f;
        dart.body = { { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f } };
        auto& rocket = v[static_cast<size_t>(KitGadgetId::AtLauncher)];
        rocket.blames = true; rocket.speed_mps = 100.0f; rocket.gravity_mps2 = 1.5f; rocket.direct_damage = 100.0f;
        rocket.blast_damage = 112.0f; rocket.blast_inner_m = 0.35f; rocket.blast_radius_m = 4.0f; rocket.reload_s = 5.0f; rocket.max_reserve = 4;
        rocket.engine[0].leaves_mps = 40.0f; rocket.engine[0].push_mps2 = 10.0f; rocket.tilt = 0.01f; rocket.arm_flight_s = 0.5f;
        using By = TcSeekerSpec::By;
        auto& javelin = v[static_cast<size_t>(KitGadgetId::Javelin)] = rocket;
        javelin.direct_damage = 0.0f; javelin.blast_damage = 350.0f; javelin.blast_inner_m = 4.49f; javelin.blast_radius_m = 4.5f;
        javelin.speed_mps = 250.0f; javelin.gravity_mps2 = 0.0f; javelin.ttl_s = 15.0f; javelin.reload_s = 3.6f; javelin.max_reserve = 1;
        javelin.engine[0] = { 16.0f, 15.0f, 0.5f, 360.0f, 50.0f, 50.0f, 1.75f, 15.0f, 35.0f, 12.5f, 1.0f, 0.0f, 350.0f, 5000.0f };
        javelin.engine[1] = { 16.0f, 15.0f, 0.25f, 360.0f, 20.0f, 4.0f, 0.75f, 2.0f, 1.0f, 12.5f, 1.0f, 60.0f, 200.0f, 4000.0f };
        javelin.seeker[0] = { By::Laser, false, true, 1.5f, 1.0f, 0.5f, 500.0f, 5.0f, 0.0f, 5.0f, 0.1f };
        javelin.seeker[1] = { By::Radar, true, true, 2.25f, 1.0f, 0.5f, 250.0f, 5.0f, 8.0f, 5.0f, 0.1f };
        javelin.only_locked = true;
        auto& stinger = v[static_cast<size_t>(KitGadgetId::AaMissile)] = rocket;
        stinger.direct_damage = 400.0f; stinger.blast_damage = 0.0f; stinger.blast_inner_m = 4.49f; stinger.blast_radius_m = 4.5f;
        stinger.speed_mps = 200.0f; stinger.gravity_mps2 = 0.0f; stinger.reload_s = 3.6f; stinger.max_reserve = 2;
        stinger.engine[0] = { 16.0f, 35.0f, 0.4f, 155.0f, 30.0f, 25.0f, 0.75f, 0.0f, 0.0f, 12.5f, 0.65f, 400.0f, 0.0f, 150.0f };
        stinger.seeker[0] = { By::Heat, true, false, 1.25f, 0.5f, 1.5f, 400.0f, 10.0f, 0.5f, 1.0f, 1.0f };
        stinger.only_locked = true;
        auto& laser = v[static_cast<size_t>(KitGadgetId::Soflam)];
        laser.seeker[0] = { By::Anything, true, true, 2.0f, 1.0f, 1.5f, 500.0f, 15.0f, 0.0f, 50.0f, 1.0f };
        laser.paints_s = 0.5f; laser.heat = -1.0f; laser.radar = 50.0f;
        auto& drone = v[static_cast<size_t>(KitGadgetId::Mav)];
        drone.heat = 6.0f; drone.radar = 50.0f;
        auto& robot = v[static_cast<size_t>(KitGadgetId::EodBot)];
        robot.heat = -1.0f; robot.radar = 50.0f;
        auto& c4 = v[static_cast<size_t>(KitGadgetId::C4Explosive)];
        c4.blast_damage = 500.0f; c4.blast_inner_m = 1.5f; c4.blast_radius_m = 5.0f; c4.max_reserve = 2;
        auto& clay = v[static_cast<size_t>(KitGadgetId::Claymore)];
        clay.blast_damage = 112.0f; clay.blast_inner_m = 1.0f; clay.blast_radius_m = 4.3f; clay.max_reserve = 1;
        clay.trigger_radius_m = 1.5f; clay.trigger_angle_deg = 60.0f; clay.trigger_min_speed_mps = 3.8f; clay.arm_s = 3.0f; clay.max_placed = 2;
        clay.after_death_s = 1.0f;
        auto& mine = v[static_cast<size_t>(KitGadgetId::AtMine)];
        mine.blast_damage = 500.0f; mine.blast_inner_m = 2.0f; mine.blast_radius_m = 5.0f; mine.max_reserve = 2;
        auto& mortar = v[static_cast<size_t>(KitGadgetId::Mortar)];
        mortar.blast_damage = 60.0f; mortar.blast_inner_m = 2.0f; mortar.blast_radius_m = 5.0f; mortar.speed_mps = 250.0f; mortar.max_reserve = 0;
        mortar.engine[0].leaves_mps = 200.0f; mortar.engine[0].push_mps2 = 100.0f; mortar.slides_s = 1.3f; mortar.heat = -1.0f; mortar.radar = 10.0f; mortar.enters = true;
        c4.max_placed = 6; c4.after_death_s = 5.0f; c4.speed_mps = 4.0f; c4.inherits = 0.4f; mine.max_placed = 6;
        auto& medic = v[static_cast<size_t>(KitGadgetId::MedkitBag)];
        medic.speed_mps = 5.0f; medic.inherits = 1.0f; medic.supply_radius_m = 3.5f; medic.heal_per_s = 12.0f; medic.reload_s = 5.0f; medic.max_reserve = 0; medic.steepest_deg = 25.0f;
        auto& rounds = v[static_cast<size_t>(KitGadgetId::AmmoBox)];
        rounds = medic;
        rounds.heal_per_s = 0.0f; rounds.ammo_per_s = 1.0f; rounds.reload_s = 4.0f;
        auto& ear = v[static_cast<size_t>(KitGadgetId::TugsSensor)];
        ear.sweep_radius_m = 30.0f; ear.sweep_every_s = 2.0f; ear.sweep_min_speed_mps = 2.05f; ear.ahead_m = 1.5f; ear.max_reserve = 0;
        auto& beacon = v[static_cast<size_t>(KitGadgetId::RadioBeacon)];
        beacon.chute_m = 100.0f; beacon.chute_min_m = 2.0f; beacon.chute_max_m = 10.0f; beacon.ahead_m = 0.2f; beacon.max_reserve = 0;
        for (const KitGadgetId id : { KitGadgetId::MedkitBag, KitGadgetId::AmmoBox, KitGadgetId::TugsSensor, KitGadgetId::RadioBeacon }) {
            v[static_cast<size_t>(id)].max_placed = 1;
        }
        for (const KitGadgetId id : { KitGadgetId::Claymore, KitGadgetId::AtMine, KitGadgetId::MedkitBag, KitGadgetId::AmmoBox, KitGadgetId::RadioBeacon }) {
            v[static_cast<size_t>(id)].health = 50.0f;
        }
        c4.health = 15.0f; ear.health = 25.0f;
        auto& knife = v[static_cast<size_t>(KitGadgetId::Knife)];
        knife.deploy_s = 0.5f; knife.release_s = 0.3f; knife.per_second = 175.0f / 60.0f;
        auto& paddles = v[static_cast<size_t>(KitGadgetId::Defibrillator)];
        paddles.reach_m = 1.75f; paddles.per_second = 1.0f; paddles.max_reserve = 0;
        auto& torch = v[static_cast<size_t>(KitGadgetId::RepairTorch)];
        torch.reach_m = 1.8f; torch.per_second = 10.0f; torch.direct_damage = torch.end_damage = 6.0f; torch.before_s = 0.5f;
        torch.heat_per_hit = 0.033f; torch.cool_per_s = 0.25f; torch.cool_enough = 0.1f; torch.max_reserve = 0;
    }
};
TcGadgetTable& tc_gadget_table(uint8_t team) { static TcGadgetTable t[2]; return t[UniformOf(team) - 1u]; }

struct TcBoltTable {
    TcGadgetSpec v[kCrossbowBolts]{};
    TcBoltTable() {
        for (TcGadgetSpec& b : v) {
            b.speed_mps = 100.0f; b.gravity_mps2 = 9.81f; b.ttl_s = 5.0f; b.suppression = 35.0f; b.reload_s = 3.7f; b.max_reserve = 9;
            b.direct_damage = 100.0f; b.end_damage = 60.0f; b.falloff_start_m = 20.0f; b.falloff_end_m = 50.0f;
        }
        auto& scan = v[static_cast<size_t>(CrossbowBolt::Scan)];
        scan.direct_damage = scan.end_damage = 10.0f; scan.suppression = 20.0f; scan.marks_m = 10.0f; scan.marks_on_map = true;
        auto& he = v[static_cast<size_t>(CrossbowBolt::Explosive)];
        he.speed_mps = 45.0f; he.gravity_mps2 = 11.0f; he.direct_damage = he.end_damage = 200.0f; he.arm_flight_s = 0.5f;
        he.blast_damage = 112.0f; he.blast_inner_m = 0.2f; he.blast_radius_m = 0.5f;
        he.blast2_damage = 56.0f; he.blast2_inner_m = 0.35f; he.blast2_radius_m = 2.0f;
        auto& flat = v[static_cast<size_t>(CrossbowBolt::Balanced)];
        flat.speed_mps = 150.0f; flat.gravity_mps2 = 2.0f; flat.direct_damage = 80.0f; flat.end_damage = 50.0f; flat.falloff_end_m = 100.0f;
    }
};
TcBoltTable& tc_bolt_table() { static TcBoltTable t; return t; }
} // namespace

const TcGadgetSpec& GetTcBoltSpec(uint8_t bolt) { return tc_bolt_table().v[bolt < kCrossbowBolts ? bolt : 0u]; }
void SetTcBoltSpec(uint8_t bolt, const TcGadgetSpec& spec) { if (bolt < kCrossbowBolts) tc_bolt_table().v[bolt] = spec; }

float TcGadgetSpec::FlightTo(float metres) const {
    const TcEngineSpec& e = engine[0];
    const float v = std::max(1.0f, LeavesWith()), coasts = v * e.starts_s;
    if (e.push_mps2 <= 0.0f || speed_mps <= v || metres <= coasts) return metres / v;
    const float left = metres - coasts, gains = (speed_mps - v) / e.push_mps2, over = 0.5f * (v + speed_mps) * gains;
    if (left <= over) return e.starts_s + (std::sqrt(v * v + 2.0f * e.push_mps2 * left) - v) / e.push_mps2;
    return e.starts_s + gains + (left - over) / speed_mps;
}

const TcGadgetSpec& GetTcGadgetSpec(KitGadgetId id, uint8_t team) {
    const size_t i = static_cast<size_t>(id);
    return tc_gadget_table(team).v[i < static_cast<size_t>(KitGadgetId::Count) ? i : 0u];
}

void SetTcGadgetSpec(KitGadgetId id, const TcGadgetSpec& spec, uint8_t team) {
    const size_t i = static_cast<size_t>(id);
    if (i < static_cast<size_t>(KitGadgetId::Count)) tc_gadget_table(team).v[i] = spec;
}

const TcAttachmentBallisticOverride* TcAttachmentData(const TcWeaponBallisticSpec& spec, BarrelAttachment third_slot) {
    switch (third_slot) {
    case BarrelAttachment::Suppressor:      return &spec.mod_silencer;
    case BarrelAttachment::HeavyBarrel:     return &spec.mod_heavy_barrel;
    case BarrelAttachment::FlashSuppressor: return &spec.mod_flash_supp;
    case BarrelAttachment::LaserSight:      return &spec.mod_laser_sight;
    case BarrelAttachment::TacticalLight:   return &spec.mod_tactical_light;
    case BarrelAttachment::ExtendedMag:     return &spec.mod_extended_mag;
    case BarrelAttachment::Buckshot:        return &spec.mod_buckshot;
    case BarrelAttachment::Flechette:       return &spec.mod_flechette;
    case BarrelAttachment::FragShells:      return &spec.mod_frag;
    case BarrelAttachment::Slug:            return &spec.mod_slug;
    default:                                return nullptr;
    }
}

const TcAttachmentBallisticOverride* TcAttachmentData(const TcWeaponBallisticSpec& spec, UnderbarrelAttachment second_slot) {
    switch (second_slot) {
    case UnderbarrelAttachment::Foregrip:        return &spec.mod_foregrip;
    case UnderbarrelAttachment::LaserSight:      return &spec.mod_laser_sight;
    case UnderbarrelAttachment::Bipod:           return &spec.mod_bipod;
    case UnderbarrelAttachment::StraightPull:    return &spec.mod_straight_pull;
    case UnderbarrelAttachment::TacticalLight:   return &spec.mod_tactical_light;
    case UnderbarrelAttachment::ExtendedMag:     return &spec.mod_extended_mag;
    case UnderbarrelAttachment::FlashSuppressor: return &spec.mod_flash_supp;
    case UnderbarrelAttachment::Suppressor:      return &spec.mod_silencer;
    default:                                     return nullptr;
    }
}

TcEvaluatedShotBallistics EvalTcShotBallistics(
    const TcWeaponBallisticSpec& spec,
    const KitLoadoutSelection& sel)
{
    TcEvaluatedShotBallistics out{};
    out.effective_rpm = std::max(1.0f, spec.effective_rpm);
    out.rate_of_fire_rpm = std::max(1.0f, spec.rate_of_fire_rpm);
    out.muzzle_speed_mps = std::max(10.0f, spec.muzzle_speed_mps);
    out.gravity_mps2 = std::max(0.0f, spec.gravity_mps2);
    out.drag_coeff = std::max(0.0f, spec.drag_coeff);
    out.start_damage = spec.start_damage;
    out.end_damage = spec.end_damage;
    out.falloff_start_m = spec.falloff_start_m;
    out.falloff_end_m = std::max(spec.falloff_start_m + 0.1f, spec.falloff_end_m);
    out.time_to_live_s = std::max(0.5f, spec.time_to_live_s);
    out.pellets_per_shot = std::max<uint32_t>(1u, spec.pellets_per_shot);
    out.handling = spec.handling;
    out.blast_damage = spec.blast_damage;
    out.blast_radius_m = spec.blast_radius_m;
    out.mag_size = std::max(1, spec.mag_size);
    out.num_mags = std::max(1, spec.num_mags);
    out.reload_empty_s = spec.reload_empty_s;
    out.reload_tactical_s = spec.reload_tactical_s;
    out.is_silenced = spec.handling.silenced;

    auto& h = out.handling;
    const auto set = [](float& dst, float v) { if (v > 0.0f) dst = v; };
    auto apply_override = [&](const TcAttachmentBallisticOverride* data) {
        if (!data || !data->valid) return;
        const TcAttachmentBallisticOverride& ov = *data;
        if (ov.muzzle_speed_mps > 1.0f) out.muzzle_speed_mps = ov.muzzle_speed_mps;
        if (ov.start_damage > 0.0f) out.start_damage = ov.start_damage;
        if (ov.end_damage > 0.0f) out.end_damage = ov.end_damage;
        if (ov.falloff_start_m > 0.0f) out.falloff_start_m = ov.falloff_start_m;
        if (ov.falloff_end_m > 0.0f) out.falloff_end_m = std::max(out.falloff_start_m + 0.1f, ov.falloff_end_m);
        if (ov.gravity_mps2 > 0.0f) out.gravity_mps2 = ov.gravity_mps2;
        if (ov.is_silenced) out.is_silenced = true;
        set(out.time_to_live_s, ov.time_to_live_s);
        set(out.blast_damage, ov.blast_damage);
        set(out.blast_radius_m, ov.blast_radius_m);
        set(h.blast_inner_m, ov.blast_inner_m);
        set(h.suppression, ov.suppression);
        set(h.knock, ov.knock);
        if (ov.has_near_miss) h.near_miss = ov.near_miss;
        if (ov.has_body) h.body = ov.body;
        if (ov.pellets_per_shot > 0u) out.pellets_per_shot = ov.pellets_per_shot;
        if (ov.has_pellet_cone) {
            h.pellet_cone = ov.pellet_cone;
            h.has_pellet_cone = out.pellets_per_shot > 1u;
        }
        set(out.rate_of_fire_rpm, ov.rate_of_fire_rpm);
        set(out.effective_rpm, ov.effective_rpm);
        set(h.bolt_delay_s, ov.bolt_delay_s);
        set(h.bolt_time_s, ov.bolt_time_s);
        if (ov.straight_pull) h.straight_pull = true;
        if (ov.mag_size > 0) out.mag_size = ov.mag_size;
        if (ov.num_mags > 0) out.num_mags = ov.num_mags;
        set(out.reload_empty_s, ov.reload_empty_s);
        set(out.reload_tactical_s, ov.reload_tactical_s);
    };

    // The kind of shell first, then what is screwed onto the gun.
    apply_override(TcAttachmentData(spec, sel.barrel));
    apply_override(TcAttachmentData(spec, sel.underbarrel));
    if (SelHasSuppressor(sel)) out.is_silenced = true;
    h.silenced = out.is_silenced;
    out.hides_flash = out.is_silenced || SelHasFlashSuppressor(sel);
    if (out.pellets_per_shot <= 1u) h.has_pellet_cone = false;
    out.fire_interval_s = 60.0f / std::max(1.0f, out.effective_rpm);
    return out;
}

TcEvaluatedSpreadResult EvalTcGunSpreadCone(
    const TcWeaponBallisticSpec& spec,
    const KitLoadoutSelection& sel,
    bool ads,
    bool crouching,
    bool prone,
    bool moving,
    bool jumping,
    bool sprinting,
    bool laser_enabled,
    bool supported,
    float pace,
    float shaken,
    bool vaulting)
{
    const TcGunSwayStance* stance = nullptr;
    if (prone) {
        stance = ads ? &spec.prone_zoom : &spec.prone_no_zoom;
    } else if (crouching) {
        stance = ads ? &spec.crouch_zoom : &spec.crouch_no_zoom;
    } else {
        stance = ads ? &spec.stand_zoom : &spec.stand_no_zoom;
    }

    // Rounds flying past make a gun wilder before anything screwed to it helps
    TcDispersionCone cone = stance->base_idle, running = stance->moving;
    const TcShakenGun& shake = spec.handling.shaken[ads ? 1 : 0];
    if (shaken > 0.0f) {
        for (TcDispersionCone* c : { &cone, &running }) {
            c->min_angle_deg += shake.min_add_deg * shaken;
            c->max_angle_deg = std::max(c->max_angle_deg, c->min_angle_deg);
            c->inc_per_shot_deg += shake.inc_add_deg * shaken;
            c->dec_per_sec_deg = std::max(0.5f, c->dec_per_sec_deg + shake.dec_add_deg * shaken);
        }
    }
    if (vaulting) {
        cone = ads ? spec.stand_zoom.vaulting : spec.stand_no_zoom.vaulting;
    } else if (jumping) {
        const TcDispersionCone& jump_c = ads ? spec.stand_zoom.jumping : spec.stand_no_zoom.jumping;
        cone.min_angle_deg = std::max(cone.min_angle_deg, jump_c.min_angle_deg);
        cone.max_angle_deg = std::max(cone.max_angle_deg, jump_c.max_angle_deg);
        cone.inc_per_shot_deg = std::max(cone.inc_per_shot_deg, jump_c.inc_per_shot_deg);
        cone.dec_per_sec_deg = std::min(cone.dec_per_sec_deg, jump_c.dec_per_sec_deg);
    } else if (sprinting && !ads) {
        const TcDispersionCone& spr_c = spec.stand_no_zoom.sprinting;
        cone.min_angle_deg = std::max(cone.min_angle_deg, spr_c.min_angle_deg);
        cone.max_angle_deg = std::max(cone.max_angle_deg, spr_c.max_angle_deg);
        cone.inc_per_shot_deg = std::max(cone.inc_per_shot_deg, spr_c.inc_per_shot_deg);
        cone.dec_per_sec_deg = std::min(cone.dec_per_sec_deg, spr_c.dec_per_sec_deg);
    }

    float recoil_p = stance->recoil_pitch_deg * (1.0f + shake.up_add * shaken);
    float recoil_p_max = stance->recoil_pitch_max_deg;
    const float wilder = 1.0f + shake.side_add * shaken;
    float recoil_y_min = stance->recoil_yaw_min_deg * wilder;
    float recoil_y_max = stance->recoil_yaw_max_deg * wilder;
    float recoil_y = stance->recoil_yaw_abs_deg * wilder;
    float recoil_y_cap = stance->recoil_yaw_cap_deg;
    float recoil_dec = stance->recoil_decrease_factor;
    bool barrel_ebx_applied = false;
    bool underbarrel_ebx_applied = false;

    auto pick_mod = [&](const TcAttachmentBallisticOverride& ov) -> const TcDispersionMod& {
        if (prone) return ads ? ov.prone_zoom : ov.prone_no_zoom;
        if (crouching) return ads ? ov.crouch_zoom : ov.crouch_no_zoom;
        return ads ? ov.stand_zoom : ov.stand_no_zoom;
    };
    auto apply_mod = [&](const TcAttachmentBallisticOverride* ov, bool& out_applied_flag) {
        if (!ov || !ov->valid) return;
        const TcDispersionMod& m = pick_mod(*ov);
        if (m.requires_supported && !prone && !supported) return;
        cone.min_angle_deg *= m.min_angle_mult;
        cone.max_angle_deg *= m.max_angle_mult;
        cone.inc_per_shot_deg *= m.inc_per_shot_mult;
        cone.dec_per_sec_deg *= m.dec_per_sec_mult;
        recoil_p *= m.recoil_pitch_mult;
        recoil_y_min *= m.recoil_yaw_mult;
        recoil_y_max *= m.recoil_yaw_mult;
        recoil_y *= m.recoil_yaw_mult;
        out_applied_flag = true;
    };

    // A laser only helps while it is switched on.
    if (sel.barrel != BarrelAttachment::LaserSight || laser_enabled) {
        apply_mod(TcAttachmentData(spec, sel.barrel), barrel_ebx_applied);
    }
    if ((sel.underbarrel != UnderbarrelAttachment::LaserSight || laser_enabled) &&
        (sel.underbarrel != UnderbarrelAttachment::Bipod || prone || supported)) {
        apply_mod(TcAttachmentData(spec, sel.underbarrel), underbarrel_ebx_applied);
    }

    // Whoever moves loses what grip and barrel do for them, the faster the more: at a run only the gun itself counts
    if (moving && !jumping && !vaulting && !(sprinting && !ads)) {
        const float u = clamp_val(pace, 0.0f, 1.0f);
        cone.min_angle_deg = lerp(cone.min_angle_deg, running.min_angle_deg, u);
        cone.max_angle_deg = lerp(cone.max_angle_deg, running.max_angle_deg, u);
        cone.inc_per_shot_deg = lerp(cone.inc_per_shot_deg, running.inc_per_shot_deg, u);
        cone.dec_per_sec_deg = lerp(cone.dec_per_sec_deg, running.dec_per_sec_deg, u);
    }

    cone.min_angle_deg = std::max(0.005f, cone.min_angle_deg);
    cone.max_angle_deg = std::max(cone.min_angle_deg, cone.max_angle_deg);
    cone.dec_per_sec_deg = std::max(0.1f, cone.dec_per_sec_deg);
    recoil_y = std::max(recoil_y, std::max(std::abs(recoil_y_min), std::abs(recoil_y_max)));

    TcEvaluatedSpreadResult res{};
    res.cone = cone;
    res.recoil_pitch_deg = recoil_p;
    res.recoil_pitch_max_deg = std::max(0.5f, recoil_p_max);
    res.recoil_yaw_min_deg = recoil_y_min;
    res.recoil_yaw_max_deg = recoil_y_max;
    res.recoil_yaw_abs_deg = recoil_y;
    res.recoil_yaw_cap_deg = std::max(0.5f, recoil_y_cap);
    res.recoil_decrease_factor = std::max(1.0f, recoil_dec);
    res.first_shot_recoil_mult = spec.first_shot_recoil_mult;
    res.has_ebx_recoil_mod = (barrel_ebx_applied || underbarrel_ebx_applied);
    res.barrel_ebx_applied = barrel_ebx_applied;
    res.underbarrel_ebx_applied = underbarrel_ebx_applied;
    return res;
}

const PrimaryWeaponDef& GetPrimaryWeaponDef(PrimaryWeaponId id, KitId kit, uint8_t team) {
    static const PrimaryWeaponDef kKitDefaultsUs[5] = {
        { PrimaryWeaponId::KitDefault, "M4A1",     25.0f, 0.075f, 400.0f, 0.010f, 31,  186, 2.10f, 2.55f, 0.013f, false, false, nullptr, "animations/antanimations/m4a1" },
        { PrimaryWeaponId::KitDefault, "M249 SAW", 24.0f, 0.075f, 420.0f, 0.016f, 200, 400, 4.20f, 4.85f, 0.016f, false, false, nullptr, "animations/antanimations/fnminimi" },
        { PrimaryWeaponId::KitDefault, "G36C",     25.0f, 0.080f, 395.0f, 0.011f, 31,  186, 2.05f, 2.55f, 0.013f, false, false, "g36c",  "animations/antanimations/g36c" },
        { PrimaryWeaponId::KitDefault, "M40A5",    95.0f, 1.25f,  520.0f, 0.002f, 11,  55,  2.75f, 3.25f, 0.038f, true,  false, nullptr, "animations/antanimations/m40a5" },
        { PrimaryWeaponId::KitDefault, "M416",     26.0f, 0.080f, 410.0f, 0.009f, 31,  186, 2.05f, 2.50f, 0.012f, false, false, nullptr, "animations/antanimations/m416" }
    };
    static const PrimaryWeaponDef kKitDefaultsRu[5] = {
        { PrimaryWeaponId::KitDefault, "AK-74M",   26.0f, 0.092f, 400.0f, 0.011f, 31,  186, 2.20f, 2.65f, 0.014f, false, false, nullptr, "animations/antanimations/ak74" },
        { PrimaryWeaponId::KitDefault, "PKP",      28.0f, 0.100f, 420.0f, 0.017f, 100, 300, 4.10f, 4.75f, 0.018f, false, false, nullptr, "animations/antanimations/pecheneg" },
        { PrimaryWeaponId::KitDefault, "AKS-74u",  25.0f, 0.092f, 385.0f, 0.012f, 31,  186, 2.15f, 2.65f, 0.014f, false, false, "ak74u", "animations/antanimations/ak74u" },
        { PrimaryWeaponId::KitDefault, "SV-98",    96.0f, 1.22f,  530.0f, 0.002f, 11,  55,  2.70f, 3.20f, 0.038f, true,  false, nullptr, "animations/antanimations/sv98" },
        { PrimaryWeaponId::KitDefault, "AK-74M",   26.0f, 0.092f, 405.0f, 0.010f, 31,  186, 2.20f, 2.65f, 0.013f, false, false, nullptr, "animations/antanimations/ak74" }
    };
    static const PrimaryWeaponDef kExtraDefs[20] = {
        { PrimaryWeaponId::Xp1Famas,      "FAMAS",   25.0f, 0.060f, 415.0f, 0.012f, 26,  156, 2.75f, 3.40f, 0.016f, false, false, "xp1_famas",      "animations/antanimations/xp1_famas" },
        { PrimaryWeaponId::Xp1L85A2,      "L85A2",   26.0f, 0.092f, 425.0f, 0.009f, 31,  186, 2.40f, 3.00f, 0.012f, false, false, "xp1_l85a2",      "animations/antanimations/xp1_l85a2" },
        { PrimaryWeaponId::Xp1Hk53,       "HK53",    25.0f, 0.080f, 385.0f, 0.012f, 31,  186, 2.20f, 2.75f, 0.013f, false, false, "xp1_hk53",       "animations/antanimations/xp1_hk53" },
        { PrimaryWeaponId::Xp1Pp19,       "PP-19",   19.0f, 0.067f, 355.0f, 0.014f, 56,  224, 2.35f, 2.85f, 0.011f, false, false, "xp1_pp-19",      "animations/antanimations/xp1_pp19" },
        { PrimaryWeaponId::Xp1Jackhammer, "MK3A1",   68.0f, 0.270f, 280.0f, 0.028f, 8,   48,  2.80f, 3.25f, 0.032f, false, false, "xp1_jackhammer", "animations/antanimations/xp1_jackhammer" },
        { PrimaryWeaponId::Xp1Qbb95,      "QBB-95",  25.0f, 0.092f, 415.0f, 0.013f, 76,  228, 3.35f, 3.90f, 0.014f, false, false, "xp1_qbb-95",     "animations/antanimations/xp1_qbb95" },
        { PrimaryWeaponId::Xp1Mg36,       "MG36",    25.0f, 0.080f, 420.0f, 0.014f, 100, 300, 3.60f, 4.10f, 0.015f, false, false, "xp1_mg36",       "animations/antanimations/xp1_mg36" },
        { PrimaryWeaponId::Xp1Qbz95b,     "QBZ-95B", 25.0f, 0.092f, 395.0f, 0.011f, 31,  186, 2.30f, 2.80f, 0.012f, false, false, "xp1_qbz-95b",    "animations/antanimations/xp1_qbz95b" },
        { PrimaryWeaponId::Xp1Qbu88,      "QBU-88",  45.0f, 0.230f, 495.0f, 0.005f, 11,  66,  2.45f, 2.95f, 0.024f, false, false, "xp1_qbu-88",     "animations/antanimations/xp1_qbu88" },
        { PrimaryWeaponId::Xp1L96,        "L96",     96.0f, 1.200f, 540.0f, 0.002f, 11,  55,  2.70f, 3.20f, 0.039f, true,  false, "xp1_l96",        "animations/antanimations/xp1_l96" },
        { PrimaryWeaponId::Xp2Acr,        "ACW-R",   23.0f, 0.071f, 405.0f, 0.011f, 26,  156, 2.00f, 2.50f, 0.013f, false, false, "xp2_acr",        "animations/antanimations/xp2_acr" },
        { PrimaryWeaponId::Xp2SteyrAug,   "AUG A3",  25.0f, 0.086f, 430.0f, 0.009f, 31,  186, 2.35f, 2.85f, 0.012f, false, false, "xp2_steyraug",   "animations/antanimations/xp2_steyraug" },
        { PrimaryWeaponId::Xp2ScarL,      "SCAR-L",  26.0f, 0.097f, 420.0f, 0.008f, 31,  186, 2.15f, 2.60f, 0.011f, false, false, "xp2_scar-l",     "animations/antanimations/xp2_scarhcqb" },
        { PrimaryWeaponId::Xp2Mtar,       "MTAR-21", 24.0f, 0.067f, 395.0f, 0.013f, 31,  186, 2.45f, 2.95f, 0.015f, false, false, "xp2_mtar",       "animations/antanimations/xp2_mtar" },
        { PrimaryWeaponId::Xp2L86,        "L86A2",   25.0f, 0.080f, 435.0f, 0.011f, 46,  184, 2.55f, 3.05f, 0.013f, false, false, "xp2_l86",        "animations/antanimations/xp2_l86" },
        { PrimaryWeaponId::Xp2Lsat,       "LSAT",    25.0f, 0.092f, 420.0f, 0.014f, 100, 300, 4.10f, 4.65f, 0.014f, false, false, "xp2_lsat",       "animations/antanimations/xp2_lsat" },
        { PrimaryWeaponId::Xp2Hk417,      "M417",    48.0f, 0.230f, 485.0f, 0.005f, 21,  84,  2.35f, 2.85f, 0.025f, false, false, "xp2_hk417",      "animations/antanimations/xp2_hk417" },
        { PrimaryWeaponId::Xp2Mp5k,       "M5K",     22.0f, 0.067f, 350.0f, 0.014f, 21,  147, 1.95f, 2.40f, 0.012f, false, false, "xp2_mp5k",       "animations/antanimations/xp2_mp5" },
        { PrimaryWeaponId::Xp2Jng90,      "JNG-90",  98.0f, 1.250f, 560.0f, 0.002f, 11,  55,  2.75f, 3.25f, 0.040f, true,  false, "xp2_jng90",      "animations/antanimations/xp2_jng90" },
        { PrimaryWeaponId::Xp2Spas12,     "SPAS-12", 74.0f, 0.550f, 285.0f, 0.025f, 9,   54,  2.60f, 3.10f, 0.036f, false, false, "xp2_spas12",     "animations/antanimations/xp2_spas12" }
    };
    static const PrimaryWeaponDef kCarbineDefs[6] = {
        { PrimaryWeaponId::G36C,   "G36C",    25.0f, 0.080f, 395.0f, 0.011f, 31, 186, 2.05f, 2.55f, 0.013f, false, false, "g36c",   "animations/antanimations/g36c" },
        { PrimaryWeaponId::Aks74u, "AKS-74u", 25.0f, 0.092f, 385.0f, 0.012f, 31, 186, 2.15f, 2.65f, 0.014f, false, false, "ak74u", "animations/antanimations/ak74u" },
        { PrimaryWeaponId::Sg553,  "SG553",   25.0f, 0.086f, 400.0f, 0.011f, 31, 186, 2.15f, 2.65f, 0.013f, false, false, "sg553lb", "animations/antanimations/sg553lb" },
        { PrimaryWeaponId::A91,    "A-91",    25.0f, 0.075f, 390.0f, 0.012f, 31, 186, 2.25f, 2.75f, 0.014f, false, false, "a91",    "animations/antanimations/a91" },
        { PrimaryWeaponId::Mp7,    "MP7",     20.0f, 0.063f, 355.0f, 0.013f, 41, 205, 1.95f, 2.40f, 0.011f, false, false, "mp7",    "animations/antanimations/mp7" },
        { PrimaryWeaponId::P90,    "P90",     20.0f, 0.067f, 360.0f, 0.013f, 51, 204, 2.35f, 2.85f, 0.011f, false, false, "p90",    "animations/antanimations/p90" }
    };
    const uint8_t raw = static_cast<uint8_t>(id);
    if (raw > static_cast<uint8_t>(PrimaryWeaponId::P90) && raw < static_cast<uint8_t>(PrimaryWeaponId::Count)) {
        return GetTcPrimaryWeaponDef(id);
    }
    if (raw >= 1u && raw <= 20u) {
        return kExtraDefs[raw - 1u];
    }
    if (raw >= 21u && raw <= 26u) {
        return kCarbineDefs[raw - 21u];
    }
    const size_t ki = (static_cast<size_t>(kit) < 5u) ? static_cast<size_t>(kit) : 0u;
    return (UniformOf(team) == 2u) ? kKitDefaultsRu[ki] : kKitDefaultsUs[ki];
}

const PrimaryWeaponDef& GetTcPrimaryWeaponDef(PrimaryWeaponId id) {
    using Table = std::array<PrimaryWeaponDef, kTcPrimaryCount>;
    static std::mutex mtx;
    static std::map<const assets::TcArsenalData*, std::unique_ptr<Table>> tables; // one per TC folder ever used
    const assets::TcArsenalData& a = assets::TcArsenal();
    std::lock_guard<std::mutex> lock(mtx);
    auto& t = tables[&a];
    if (!t) {
        t = std::make_unique<Table>();
        for (size_t i = 0; i < kTcPrimaryCount; ++i) {
            const auto& gun = a.guns[i];
            const auto& s = gun.spec;
            const auto shot = EvalTcShotBallistics(s, KitLoadoutSelection{});
            PrimaryWeaponDef& d = (*t)[i];
            d.id = static_cast<PrimaryWeaponId>(i);
            d.name = kTcPrimaries[i].name;
            d.damage = s.start_damage;
            d.fire_interval = shot.fire_interval_s;
            d.muzzle_speed = shot.muzzle_speed_mps;
            d.spread_rad = deg_to_rad(s.stand_no_zoom.base_idle.min_angle_deg);
            d.mag_size = shot.mag_size;
            d.max_reserve = shot.MaxReserve();
            d.reload_full_sec = shot.reload_tactical_s;
            d.reload_empty_sec = shot.reload_empty_s;
            d.recoil_kick = deg_to_rad(s.stand_no_zoom.recoil_pitch_deg) * 2.0f;
            d.is_bolt_action = s.handling.default_mode == 3u;
            d.is_rocket_launcher = false;
            d.cache_prefix = PrimaryWeaponIdCachePrefix(d.id);
            d.ant_ebx = gun.parts.ant_package.empty() ? "animations/antanimations/m4a1" : gun.parts.ant_package.c_str();
        }
    }
    const size_t i = static_cast<size_t>(id);
    return (*t)[i < kTcPrimaryCount ? i : 0u];
}

const PrimaryWeaponDef& PrimaryDefFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team) {
    PrimaryWeaponId id = ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id));
    if (!sel.tc_rules) return GetPrimaryWeaponDef(id, kit, team);
    if (id == PrimaryWeaponId::KitDefault) id = TcDefaultPrimary(kit, team);
    return GetTcPrimaryWeaponDef(id);
}

const TcWeaponBallisticSpec& PrimarySpecFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team) {
    PrimaryWeaponId id = ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id));
    if (id == PrimaryWeaponId::KitDefault) {
        if (!sel.tc_rules) return assets::GetTcKitDefaultBallisticSpec(kit, team);
        id = TcDefaultPrimary(kit, team);
    }
    return assets::TcGun(id).spec;
}

const TcWeaponBallisticSpec& SidearmSpecFor(const KitLoadoutSelection& sel, uint8_t team) {
    if (!sel.tc_rules) return assets::GetTcSidearmBallisticSpec();
    return assets::GetTcSidearmBallisticSpec(static_cast<SidearmId>(sel.sidearm_id), team);
}

SidearmWeaponDef SidearmDefFor(const KitLoadoutSelection& sel, uint8_t team) {
    SidearmWeaponDef d = GetM9SidearmDef();
    if (!sel.tc_rules) return d;
    const TcWeaponBallisticSpec& s = SidearmSpecFor(sel, team);
    d.name = TcSidearm(sel.sidearm_id, team).name;
    d.max_ammo = std::max(1, s.mag_size);
    d.max_reserve = std::max(0, s.num_mags - 1) * d.max_ammo;
    d.fire_interval = 60.0f / std::max(1.0f, s.effective_rpm);
    d.reload_time = s.reload_tactical_s;
    d.muzzle_speed = s.muzzle_speed_mps;
    d.damage = s.start_damage;
    d.spread_rad = deg_to_rad(s.stand_no_zoom.base_idle.min_angle_deg);
    d.ads_fov_deg = s.sights[0].fov_deg;
    d.recoil_kick = deg_to_rad(s.stand_no_zoom.recoil_pitch_deg) * 2.0f;
    return d;
}

int32_t TcGadgetRounds(KitGadgetId gadget, uint8_t perks) {
    if (gadget == KitGadgetId::None || gadget == KitGadgetId::RepairTorch || gadget == KitGadgetId::Defibrillator) return 0; // they need none
    const TcGadgetSpec& g = GetTcGadgetSpec(gadget);
    const int32_t n = g.from_game ? std::max(1, g.mag_size + g.max_reserve) : KitGadgetDefaultAmmo(gadget);
    const auto has = [&](TcSpecialization s) { return ((perks >> static_cast<uint32_t>(s)) & 1u) != 0u; };
    switch (gadget) {
    case KitGadgetId::C4Explosive: case KitGadgetId::Claymore: case KitGadgetId::AtMine:
    case KitGadgetId::AtLauncher: case KitGadgetId::AaMissile: case KitGadgetId::Javelin:
        return has(TcSpecialization::Explosives) ? n * 2 : n;
    case KitGadgetId::M320GrenadeLauncher: case KitGadgetId::M320Smoke: case KitGadgetId::M320Buckshot: case KitGadgetId::M320Lvg:
        return has(TcSpecialization::Grenades) ? n + 3 : n;
    default: return n;
    }
}

int32_t GadgetAmmoFor(const KitLoadoutSelection& sel, KitGadgetId gadget, uint8_t perks) {
    if (!sel.tc_rules || gadget == KitGadgetId::None) return KitGadgetDefaultAmmo(gadget);
    return TcGadgetRounds(gadget, static_cast<uint8_t>(perks | (1u << (sel.specialization & 7u))));
}

const TcSightView& GadgetSightView(KitGadgetId id, uint8_t team) {
    static const TcSightView kNone{};
    const assets::TcCarriedItem& item = assets::TcGadgetItem(id, team);
    return item.from_game ? item.spec.sights[0] : kNone;
}

const TcWeaponBallisticSpec& GadgetGunSpec(KitGadgetId id, uint8_t team) { return assets::TcGadgetItem(id, team).spec; }

float GadgetSightFov(KitGadgetId id, uint8_t team) {
    const TcSightView& v = GadgetSightView(id, team);
    return v.from_game ? v.fov_deg : 0.0f;
}

const TcSightView& SightViewFor(const KitLoadoutSelection& sel, KitId kit, uint8_t team, bool sidearm) {
    static const TcSightView kNone{};
    if (!sel.tc_rules) return kNone;
    if (sidearm) return SidearmSpecFor(sel, team).sights[0];
    const size_t o = static_cast<size_t>(sel.optic);
    return PrimarySpecFor(sel, kit, team).sights[o < kOpticSlots ? o : 0u];
}

std::vector<PrimaryWeaponId> GetValidPrimaryWeaponsForKit(KitId kit) {
    std::vector<PrimaryWeaponId> out;
    out.reserve(static_cast<size_t>(PrimaryWeaponId::Count));
    for (uint8_t i = 0u; i < static_cast<uint8_t>(PrimaryWeaponId::Count); ++i) {
        const auto pw = static_cast<PrimaryWeaponId>(i);
        if (IsPrimaryWeaponValidForKit(kit, pw)) {
            out.push_back(pw);
        }
    }
    return out;
}

WeaponUiPerfBars ComputeLoadoutPerfBars(KitId kit, const KitLoadoutSelection& sel) {
    return turncoat::ComputeWeaponUiPerfBars(kit, sel);
}

KitLoadoutSelection GetDefaultKitLoadout(KitId kit) {
    return turncoat::DefaultKitLoadout(kit);
}

PlayerLoadoutConfig GetDefaultPlayerLoadoutConfig() {
    return PlayerLoadoutConfig{};
}

std::vector<OpticAttachment> GetValidOpticsForKit(KitId kit) {
    std::vector<OpticAttachment> out;
    out.reserve(static_cast<size_t>(OpticAttachment::Count));
    for (uint8_t i = 0u; i < static_cast<uint8_t>(OpticAttachment::Count); ++i) {
        const auto opt = static_cast<OpticAttachment>(i);
        if (IsOpticValidForKit(kit, opt)) {
            out.push_back(opt);
        }
    }
    return out;
}

std::vector<BarrelAttachment> GetValidBarrelsForKit(KitId kit) {
    std::vector<BarrelAttachment> out;
    out.reserve(static_cast<size_t>(BarrelAttachment::Count));
    for (uint8_t i = 0u; i < static_cast<uint8_t>(BarrelAttachment::Count); ++i) {
        const auto b = static_cast<BarrelAttachment>(i);
        if (IsBarrelValidForKit(kit, b)) {
            out.push_back(b);
        }
    }
    return out;
}

std::vector<UnderbarrelAttachment> GetValidUnderbarrelsForKit(KitId kit) {
    std::vector<UnderbarrelAttachment> out;
    out.reserve(static_cast<size_t>(UnderbarrelAttachment::Count));
    for (uint8_t i = 0u; i < static_cast<uint8_t>(UnderbarrelAttachment::Count); ++i) {
        const auto ub = static_cast<UnderbarrelAttachment>(i);
        if (IsUnderbarrelValidForKit(kit, ub)) {
            out.push_back(ub);
        }
    }
    return out;
}

std::vector<KitGadgetId> GetValidGadgetsForKit(KitId kit) {
    std::vector<KitGadgetId> out;
    for (uint8_t i = 1u; i < static_cast<uint8_t>(KitGadgetId::Count); ++i) {
        const auto g = static_cast<KitGadgetId>(i);
        if (IsGadgetValidForKit(kit, g)) {
            out.push_back(g);
        }
    }
    return out;
}

KitLoadoutSelection GearSelection(const BotGear& g) {
    KitLoadoutSelection s;
    s.tc_rules = g.gun != 0u;
    s.primary_weapon_id = g.gun;
    s.optic = static_cast<OpticAttachment>(g.optic);
    s.underbarrel = static_cast<UnderbarrelAttachment>(g.underbarrel);
    s.barrel = static_cast<BarrelAttachment>(g.barrel);
    s.sidearm_id = g.sidearm;
    s.gadget1 = static_cast<KitGadgetId>(g.gadget1);
    s.gadget2 = static_cast<KitGadgetId>(g.gadget2);
    s.gadget3 = KitGadgetId::None;
    s.specialization = g.specialization;
    return s;
}

BotGear GearOf(const KitLoadoutSelection& s) {
    BotGear g;
    g.gun = static_cast<uint8_t>(s.primary_weapon_id);
    g.optic = static_cast<uint8_t>(s.optic);
    g.underbarrel = static_cast<uint8_t>(s.underbarrel);
    g.barrel = static_cast<uint8_t>(s.barrel);
    g.sidearm = static_cast<uint8_t>(s.sidearm_id);
    g.gadget1 = static_cast<uint8_t>(s.gadget1);
    g.gadget2 = static_cast<uint8_t>(s.gadget2);
    g.specialization = static_cast<uint8_t>(s.specialization);
    return g;
}

namespace {

// Which side a gun comes from; both sides carry the rest.
uint8_t home_side(PrimaryWeaponId id) {
    using P = PrimaryWeaponId;
    switch (id) {
    case P::Aek971: case P::An94: case P::Kh2002: case P::Ak74m: case P::A91: case P::Aks74u: case P::Xp1Qbz95b:
    case P::Pecheneg: case P::Type88: case P::Rpk74m: case P::Xp1Qbb95: case P::Sv98: case P::Sks: case P::Svd:
    case P::Xp1Qbu88: case P::Saiga12k: case P::Pp2000: case P::Xp1Pp19: case P::AsVal:
        return kSideRu;
    case P::G3A3: case P::Sg553: case P::Dao12: case P::F2000: case P::Xp1Famas:
        return kSideBoth;
    default:
        return kSideUs;
    }
}

struct GearDice {
    uint64_t state;
    uint32_t next() { // SplitMix64
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<uint32_t>((z ^ (z >> 31)) >> 32);
    }
    // Index of a weighted choice; 0 when every weight is 0.
    template <size_t N> size_t pick(const std::array<uint16_t, N>& w) {
        uint32_t sum = 0u;
        for (uint16_t x : w) sum += x;
        const uint32_t r = next(); // always draws, so one choice never shifts the next
        if (sum == 0u) return 0u;
        uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(r) * sum) >> 32);
        for (size_t i = 0; i < N; ++i) {
            if (at < w[i]) return i;
            at -= w[i];
        }
        return 0u;
    }
};

} // namespace

BotGear PickBotGear(KitId kit, uint8_t team, uint64_t seed) {
    using O = OpticAttachment;
    using U = UnderbarrelAttachment;
    using B = BarrelAttachment;
    using K = KitGadgetId;
    using C = TcWeaponCategory;
    GearDice dice{ seed };
    BotGear g;
    const bool ru = UniformOf(team) == 2u;
    const uint8_t side = ru ? kSideRu : kSideUs;
    const PrimaryWeaponId issue = TcDefaultPrimary(kit, team);

    std::array<uint16_t, kTcPrimaryCount> guns{};
    for (size_t i = 1u; i < kTcPrimaryCount; ++i) {
        const auto& info = kTcPrimaries[i];
        if ((info.classes & KitClassBit(kit)) == 0u) continue;
        const uint8_t home = home_side(static_cast<PrimaryWeaponId>(i));
        guns[i] = info.classes == kClsAll ? 3u : 12u;
        if ((home & side) == 0u) guns[i] = static_cast<uint16_t>(guns[i] / 3u);
        if (static_cast<PrimaryWeaponId>(i) == issue) guns[i] = 40u;
    }
    const PrimaryWeaponId gun = static_cast<PrimaryWeaponId>(dice.pick(guns));
    const TcWeaponCategory cat = TcPrimary(gun).cat;
    const TcGunOptions& fits = TcGunOptionsFor(gun);

    std::array<uint16_t, kOpticSlots> optics{};
    const auto optic = [&](O us, O rus, uint16_t w) { optics[static_cast<size_t>(TcClosestOptic(fits, ru ? rus : us))] += w; };
    switch (cat) {
    case C::BoltSniper:
        optic(O::RifleScope8x, O::Pks07, 52); optic(O::Ballistic12x, O::Ballistic12x, 20); optic(O::Acog4x, O::Pso1, 16);
        optic(O::M145_34x, O::PkA, 8); optic(O::IronSights, O::IronSights, 4);
        break;
    case C::SemiAutoSniper:
        optic(O::Acog4x, O::Pso1, 30); optic(O::M145_34x, O::PkA, 20); optic(O::EOTech552, O::PkAs, 16);
        optic(O::Rx01Reflex, O::Kobra, 12); optic(O::RifleScope8x, O::Pks07, 18); optic(O::IronSights, O::IronSights, 4);
        break;
    case C::LightMachineGun:
        optic(O::M145_34x, O::PkA, 28); optic(O::Acog4x, O::Pso1, 18); optic(O::EOTech552, O::PkAs, 20);
        optic(O::Rx01Reflex, O::Kobra, 16); optic(O::Irnv, O::Irnv, 7); optic(O::IronSights, O::IronSights, 11);
        break;
    case C::Pdw: case C::Shotgun:
        optic(O::Rx01Reflex, O::Kobra, 36); optic(O::EOTech552, O::PkAs, 28); optic(O::Irnv, O::Irnv, 5);
        optic(O::IronSights, O::IronSights, 31);
        break;
    default:
        optic(O::Rx01Reflex, O::Kobra, 28); optic(O::EOTech552, O::PkAs, 27); optic(O::Acog4x, O::Pso1, 15);
        optic(O::M145_34x, O::PkA, 11); optic(O::Irnv, O::Irnv, 6); optic(O::IronSights, O::IronSights, 13);
        break;
    }
    g.optic = static_cast<uint8_t>(dice.pick(optics));

    std::array<uint16_t, kBarrelSlots> slot3{};
    const auto s3 = [&](B b, uint16_t w) { if (fits.fits(b)) slot3[static_cast<size_t>(b)] = w; };
    s3(B::Standard, 14); s3(B::HeavyBarrel, 34); s3(B::Suppressor, 16); s3(B::FlashSuppressor, 14); s3(B::LaserSight, 12);
    s3(B::TacticalLight, 6); s3(B::ExtendedMag, 40);
    s3(B::Buckshot, 46); s3(B::Flechette, 28); s3(B::FragShells, 8); s3(B::Slug, 12);
    if (fits.fits(B::Buckshot)) slot3[0] = 0u; // "none" is buckshot on a shotgun
    g.barrel = static_cast<uint8_t>(dice.pick(slot3));

    const B barrel = static_cast<B>(g.barrel);
    const bool lit = barrel == B::LaserSight || barrel == B::TacticalLight;
    std::array<uint16_t, kUnderbarrelSlots> slot2{};
    const auto s2 = [&](U u, uint16_t w) { if (fits.fits(u)) slot2[static_cast<size_t>(u)] = w; };
    s2(U::None, 14); s2(U::Foregrip, 48); s2(U::Bipod, cat == C::LightMachineGun ? 80 : (cat == C::BoltSniper ? 40 : 14));
    s2(U::StraightPull, 55); s2(U::ExtendedMag, 40); s2(U::Suppressor, 14); s2(U::FlashSuppressor, 12);
    s2(U::LaserSight, lit ? 0u : 14u); s2(U::TacticalLight, lit ? 0u : 7u);
    g.underbarrel = static_cast<uint8_t>(dice.pick(slot2));

    std::array<uint16_t, kTcSidearmCount> pistols{};
    pistols[0] = 60u;
    for (size_t i = 1u; i < kTcSidearmCount; ++i) pistols[i] = kTcSidearms[i].suppressed || kTcSidearms[i].scoped ? 1u : 3u;
    g.sidearm = static_cast<uint8_t>(dice.pick(pistols));

    constexpr size_t kGadgets = static_cast<size_t>(K::Count);
    std::array<uint16_t, kGadgets> one{}, two{};
    const auto g1 = [&](K k, uint16_t w) { one[static_cast<size_t>(k)] = w; };
    const auto g2 = [&](K k, uint16_t w) { two[static_cast<size_t>(k)] = w; };
    switch (KitToTcSoldierClass(kit)) {
    case TcSoldierClass::Engineer:
        g1(K::AtLauncher, 1); // nothing to lock on to underground
        g2(K::RepairTorch, 5); g2(K::AtMine, 3); g2(K::EodBot, 1);
        break;
    case TcSoldierClass::Support:
        g1(K::AmmoBox, 1);
        g2(K::C4Explosive, 45); g2(K::Claymore, 45); g2(K::Mortar, 8); g2(K::Crossbow, 2);
        break;
    case TcSoldierClass::Recon:
        g1(K::TugsSensor, 70); g1(K::Soflam, 5); g1(K::Mav, 15); g1(K::Crossbow, 5); g1(K::CrossbowScoped, 5);
        g2(K::RadioBeacon, 1);
        break;
    default:
        // Squads need their medics; the others bring grenades and shells.
        if (kit == KitId::Medic) {
            g1(K::MedkitBag, 1);
        } else {
            g1(K::MedkitBag, 30); g1(K::M320GrenadeLauncher, 28); g1(K::M320Smoke, 10); g1(K::M320Buckshot, 4); g1(K::M320Lvg, 4);
            g1(K::M26Buckshot, 10); g1(K::M26Flechette, 6); g1(K::M26Frag, 3); g1(K::M26Slug, 2); g1(K::Crossbow, 3);
        }
        g2(K::Defibrillator, 1);
        break;
    }
    g.gadget1 = static_cast<uint8_t>(dice.pick(one));
    g.gadget2 = static_cast<uint8_t>(dice.pick(two));

    constexpr std::array<uint16_t, 8> kSpecs{ 0, 22, 12, 14, 8, 14, 14, 16 };
    const uint8_t squad = (dice.next() % 10u) < 3u ? 8u : 0u;
    g.specialization = static_cast<uint8_t>(dice.pick(kSpecs) | squad);
    g.gun = static_cast<uint8_t>(gun);
    return g;
}

KitLoadoutSelection SanitizeKitLoadout(KitId kit, const KitLoadoutSelection& raw, uint8_t team) {
    if (raw.tc_rules) return SanitizeTcLoadout(kit, raw, team);
    const KitLoadoutSelection def = DefaultKitLoadout(kit);
    KitLoadoutSelection out = raw;

    if (!IsOpticValidForKit(kit, out.optic)) {
        out.optic = def.optic;
    }
    if (!IsBarrelValidForKit(kit, out.barrel)) {
        out.barrel = def.barrel;
    }
    if (!IsUnderbarrelValidForKit(kit, out.underbarrel)) {
        out.underbarrel = def.underbarrel;
    }
    auto is_valid_kit_gadget = [&](KitGadgetId g) -> bool {
        return g != KitGadgetId::None && g != KitGadgetId::M9Sidearm &&
               g != KitGadgetId::Knife && IsGadgetValidForKit(kit, g);
    };
    auto pick_unused_gadget = [&](KitGadgetId excl1, KitGadgetId excl2) -> KitGadgetId {
        const KitGadgetId cands[] = { def.gadget1, def.gadget2, def.gadget3 };
        for (KitGadgetId c : cands) {
            if (is_valid_kit_gadget(c) && c != excl1 && c != excl2) return c;
        }
        for (uint8_t gi = 1u; gi < static_cast<uint8_t>(KitGadgetId::Count); ++gi) {
            const auto g = static_cast<KitGadgetId>(gi);
            if (is_valid_kit_gadget(g) && g != excl1 && g != excl2) return g;
        }
        return KitGadgetId::None;
    };

    if (!is_valid_kit_gadget(out.gadget1)) {
        out.gadget1 = def.gadget1;
    }
    if (!is_valid_kit_gadget(out.gadget2)) {
        out.gadget2 = def.gadget2;
    }
    if (out.gadget2 == out.gadget1) {
        out.gadget2 = pick_unused_gadget(out.gadget1, KitGadgetId::None);
    }
    if (!is_valid_kit_gadget(out.gadget3)) {
        out.gadget3 = def.gadget3;
    }
    if (out.gadget3 == out.gadget1 || out.gadget3 == out.gadget2) {
        out.gadget3 = pick_unused_gadget(out.gadget1, out.gadget2);
    }
    out.sidearm = KitGadgetId::M9Sidearm;
    out.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(out.soldier_camo));
    PrimaryWeaponId clamped_pw = ClampPrimaryWeaponId(static_cast<uint32_t>(out.primary_weapon_id));
    if (clamped_pw > PrimaryWeaponId::P90 || (clamped_pw >= PrimaryWeaponId::G36C && !IsPrimaryWeaponValidForKit(kit, clamped_pw))) {
        clamped_pw = PrimaryWeaponId::KitDefault; // the guns after the P90 are only for TC maps
    }
    out.primary_weapon_id = static_cast<uint16_t>(clamped_pw);
    return out;
}

// ============================================================================
// Tactical Laser Sight World Raycast
// ============================================================================

void ComputeLaserSightBeam(
    const Vec3& muzzle_pos,
    const Vec3& aim_fwd,
    float max_range,
    const TerrainData* terrain,
    const StaticCollider* collider,
    const std::vector<GadgetVehicleTarget>& vehicles,
    TacticalBeamRenderState& out_beam)
{
    const Vec3 dir = normalize(aim_fwd);
    const float clamped_range = clamp_val(max_range, 1.0f, 120.0f);
    float best_dist = clamped_range;
    Vec3 end_pos = muzzle_pos + dir * clamped_range;

    // 1. Check static geometry raycast
    if (collider && !collider->Empty()) {
        Vec3 hit_pos{};
        Vec3 hit_normal{};
        if (collider->RaycastSegment(muzzle_pos, end_pos, hit_pos, hit_normal)) {
            const float d = length(hit_pos - muzzle_pos);
            if (d < best_dist) {
                best_dist = d;
                end_pos = hit_pos;
            }
        }
    }

    // 2. Check vehicles (ray-sphere)
    for (const auto& v : vehicles) {
        if (v.is_wreck) continue;
        const Vec3 center = v.pos + Vec3{0.0f, v.radius * 0.45f, 0.0f};
        const Vec3 oc = muzzle_pos - center;
        const float b = dot(oc, dir);
        const float r = std::max(1.0f, v.radius * 0.85f);
        const float c = dot(oc, oc) - r * r;
        const float disc = b * b - c;
        if (disc >= 0.0f) {
            const float t = -b - std::sqrt(disc);
            if (t > 0.25f && t < best_dist) {
                best_dist = t;
                end_pos = muzzle_pos + dir * t;
            }
        }
    }

    // 3. Coarse terrain ray-march if terrain is present
    if (terrain && terrain->valid()) {
        const float step = 1.5f;
        // In a tunnel the street lies above the eye; only a beam that goes into the ground from above ends there.
        bool above = muzzle_pos.y > terrain->sample_height(muzzle_pos.x, muzzle_pos.z) - 0.35f;
        for (float d = step; d < best_dist; d += step) {
            const Vec3 p = muzzle_pos + dir * d;
            const float gy = terrain->sample_height(p.x, p.z);
            const bool was_above = above;
            above = p.y > gy + 0.05f;
            if (!above && was_above && !terrain->is_open_at(p.x, p.z)) {
                best_dist = d;
                end_pos = { p.x, gy + 0.05f, p.z };
                break;
            }
        }
    }

    out_beam.laser_active = true;
    out_beam.laser_start = muzzle_pos;
    out_beam.laser_end = end_pos;
}

// ============================================================================
// DeployedGadgetWorld Implementation (up to 64 active physical world gadgets)
// ============================================================================

void DeployedGadgetWorld::Clear() {
    gadgets_.clear();
    next_id_ = 1u;
}

uint32_t DeployedGadgetWorld::CountByOwnerAndKind(bool owner_is_player, uint32_t owner_id, KitGadgetId kind) const {
    uint32_t count = 0u;
    for (const auto& g : gadgets_) {
        if (g.kind == kind && g.owner_is_player == owner_is_player &&
            (owner_is_player || g.owner_id == owner_id))
        {
            ++count;
        }
    }
    return count;
}

uint32_t DeployedGadgetWorld::MaxActivePerOwner(KitGadgetId kind) {
    switch (kind) {
    case KitGadgetId::MedkitBag:    return 1u;
    case KitGadgetId::AmmoBox:      return 1u;
    case KitGadgetId::TugsSensor:   return 1u;
    case KitGadgetId::C4Explosive:  return 3u;
    case KitGadgetId::AtMine:       return 3u;
    case KitGadgetId::Claymore:     return 2u;
    case KitGadgetId::SmokeGrenade: return 2u;
    default:                        return 1u;
    }
}

void DeployedGadgetWorld::ConfigureGadgetDefaults(DeployedGadget& g) {
    switch (g.kind) {
    case KitGadgetId::MedkitBag:
        g.max_life_sec = 90.0f;
        g.arm_delay_sec = 0.25f;
        g.hp = 60.0f;
        g.max_hp = 60.0f;
        break;
    case KitGadgetId::AmmoBox:
        g.max_life_sec = 90.0f;
        g.arm_delay_sec = 0.25f;
        g.hp = 80.0f;
        g.max_hp = 80.0f;
        break;
    case KitGadgetId::C4Explosive:
        g.max_life_sec = 180.0f;
        g.arm_delay_sec = 0.35f;
        g.hp = 25.0f;
        g.max_hp = 25.0f;
        break;
    case KitGadgetId::AtMine:
        g.max_life_sec = 240.0f;
        g.arm_delay_sec = 0.80f;
        g.hp = 40.0f;
        g.max_hp = 40.0f;
        break;
    case KitGadgetId::Claymore:
        g.max_life_sec = 180.0f;
        g.arm_delay_sec = 0.70f;
        g.hp = 25.0f;
        g.max_hp = 25.0f;
        break;
    case KitGadgetId::TugsSensor:
        g.max_life_sec = 120.0f;
        g.arm_delay_sec = 0.50f;
        g.hp = 45.0f;
        g.max_hp = 45.0f;
        break;
    case KitGadgetId::SmokeGrenade:
        g.max_life_sec = 15.0f; // 0.9s fuse + ~14.1s billowing smoke screen
        g.arm_delay_sec = 0.90f;
        g.hp = 999.0f;
        g.max_hp = 999.0f;
        break;
    default:
        g.max_life_sec = 60.0f;
        g.arm_delay_sec = 0.5f;
        g.hp = 50.0f;
        g.max_hp = 50.0f;
        break;
    }
}

void DeployedGadgetWorld::EnforceLimitsForNewGadget(bool owner_is_player, uint32_t owner_id, KitGadgetId kind) {
    const uint32_t owner_cap = MaxActivePerOwner(kind);
    while (CountByOwnerAndKind(owner_is_player, owner_id, kind) >= owner_cap) {
        // Evict the oldest gadget of this kind belonging to this owner
        size_t oldest_idx = gadgets_.size();
        float max_age = -1.0f;
        for (size_t i = 0; i < gadgets_.size(); ++i) {
            const auto& g = gadgets_[i];
            if (g.kind == kind && g.owner_is_player == owner_is_player &&
                (owner_is_player || g.owner_id == owner_id))
            {
                if (g.age_sec > max_age) {
                    max_age = g.age_sec;
                    oldest_idx = i;
                }
            }
        }
        if (oldest_idx < gadgets_.size()) {
            gadgets_.erase(gadgets_.begin() + static_cast<std::ptrdiff_t>(oldest_idx));
        } else {
            break;
        }
    }

    // Enforce global 64-gadget capacity (evict oldest overall)
    while (gadgets_.size() >= kMaxGadgets) {
        size_t oldest_idx = 0u;
        float max_age = gadgets_[0].age_sec;
        for (size_t i = 1; i < gadgets_.size(); ++i) {
            if (gadgets_[i].age_sec > max_age) {
                max_age = gadgets_[i].age_sec;
                oldest_idx = i;
            }
        }
        gadgets_.erase(gadgets_.begin() + static_cast<std::ptrdiff_t>(oldest_idx));
    }
}

uint32_t DeployedGadgetWorld::DeployGadget(
    KitGadgetId kind,
    const Vec3& pos,
    float yaw,
    uint8_t team,
    bool owner_is_player,
    uint32_t owner_id,
    const Vec3& surface_normal)
{
    if (!is_world_deployable_gadget(kind)) return 0u;

    EnforceLimitsForNewGadget(owner_is_player, owner_id, kind);

    DeployedGadget g;
    g.id = next_id_++;
    g.kind = kind;
    g.team = team;
    g.owner_is_player = owner_is_player;
    g.owner_id = owner_id;
    g.pos = pos;
    g.vel = {0.0f, 0.0f, 0.0f};
    g.normal = (length_sq(surface_normal) > 1e-4f) ? normalize(surface_normal) : Vec3{0.0f, 1.0f, 0.0f};
    g.yaw = yaw;
    g.settled = true;
    g.armed = false;
    ConfigureGadgetDefaults(g);

    gadgets_.push_back(g);
    return g.id;
}

uint32_t DeployedGadgetWorld::ThrowStickyC4(
    const Vec3& origin,
    const Vec3& throw_vel,
    float yaw,
    uint8_t team,
    bool owner_is_player,
    uint32_t owner_id)
{
    EnforceLimitsForNewGadget(owner_is_player, owner_id, KitGadgetId::C4Explosive);

    DeployedGadget g;
    g.id = next_id_++;
    g.kind = KitGadgetId::C4Explosive;
    g.team = team;
    g.owner_is_player = owner_is_player;
    g.owner_id = owner_id;
    g.pos = origin;
    g.vel = throw_vel;
    g.normal = {0.0f, 1.0f, 0.0f};
    g.yaw = yaw;
    g.settled = false;
    g.armed = false;
    ConfigureGadgetDefaults(g);

    gadgets_.push_back(g);
    return g.id;
}

uint32_t DeployedGadgetWorld::ThrowSmokeGrenade(
    const Vec3& origin,
    const Vec3& throw_vel,
    float yaw,
    uint8_t team,
    bool owner_is_player,
    uint32_t owner_id)
{
    EnforceLimitsForNewGadget(owner_is_player, owner_id, KitGadgetId::SmokeGrenade);

    DeployedGadget g;
    g.id = next_id_++;
    g.kind = KitGadgetId::SmokeGrenade;
    g.team = team;
    g.owner_is_player = owner_is_player;
    g.owner_id = owner_id;
    g.pos = origin;
    g.vel = throw_vel;
    g.normal = {0.0f, 1.0f, 0.0f};
    g.yaw = yaw;
    g.settled = false;
    g.armed = false;
    ConfigureGadgetDefaults(g);

    gadgets_.push_back(g);
    return g.id;
}

uint32_t DeployedGadgetWorld::DetonateC4ForOwner(
    bool owner_is_player,
    uint32_t owner_id,
    std::vector<GadgetExplosionEvent>& out_explosions,
    std::vector<GadgetAudioHint>* out_audio)
{
    uint32_t detonated = 0u;
    size_t write_idx = 0u;
    for (size_t i = 0; i < gadgets_.size(); ++i) {
        const auto& g = gadgets_[i];
        const bool owner_match = (g.owner_is_player == owner_is_player) &&
                                 (owner_is_player || g.owner_id == owner_id);
        if (g.kind == KitGadgetId::C4Explosive && owner_match) {
            out_explosions.push_back(make_gadget_explosion(g, g.attached_vehicle_id));
            if (out_audio) {
                GadgetAudioHint ah;
                ah.sound = SoundEventType::Explosion;
                ah.custom_name = "explosion";
                ah.pos = g.pos;
                ah.volume = 1.0f;
                ah.is_player = owner_is_player;
                out_audio->push_back(std::move(ah));
            }
            ++detonated;
        } else {
            if (write_idx != i) {
                gadgets_[write_idx] = gadgets_[i];
            }
            ++write_idx;
        }
    }
    gadgets_.resize(write_idx);
    return detonated;
}

uint32_t DeployedGadgetWorld::DamageGadgetsInRadius(
    const Vec3& center,
    float radius,
    float damage,
    std::vector<GadgetExplosionEvent>& out_chain_explosions)
{
    if (radius <= 0.0f || damage <= 0.0f) return 0u;
    const float r_sq = radius * radius;
    uint32_t destroyed = 0u;

    size_t write_idx = 0u;
    for (size_t i = 0; i < gadgets_.size(); ++i) {
        auto& g = gadgets_[i];
        const float d_sq = length_sq(g.pos - center);
        if (d_sq <= r_sq && g.kind != KitGadgetId::SmokeGrenade) {
            const float falloff = 1.0f - clamp_val(std::sqrt(d_sq) / std::max(0.01f, radius), 0.0f, 1.0f) * 0.5f;
            g.hp -= damage * falloff;
        }
        if (g.hp <= 0.0f) {
            if (is_explosive_gadget(g.kind)) {
                out_chain_explosions.push_back(make_gadget_explosion(g, g.attached_vehicle_id));
            }
            ++destroyed;
        } else {
            if (write_idx != i) {
                gadgets_[write_idx] = gadgets_[i];
            }
            ++write_idx;
        }
    }
    gadgets_.resize(write_idx);
    return destroyed;
}

void DeployedGadgetWorld::Tick(
    float dt,
    const TerrainData* terrain,
    const StaticCollider* collider,
    const std::vector<GadgetSoldierTarget>& soldiers,
    const std::vector<GadgetVehicleTarget>& vehicles,
    GadgetTickEvents& out_events)
{
    if (dt <= 0.0f) return;
    const float clamped_dt = clamp_val(dt, 0.0f, 0.1f);

    size_t write_idx = 0u;
    for (size_t i = 0; i < gadgets_.size(); ++i) {
        DeployedGadget g = gadgets_[i];
        bool remove_gadget = false;

        g.age_sec += clamped_dt;
        if (g.age_sec >= g.max_life_sec || g.hp <= 0.0f) {
            continue; // Expired or destroyed
        }

        // 1. Sticky vehicle attachment tracking (C4 riding moving/turning vehicles!)
        if (g.attached_vehicle_id >= 0) {
            const GadgetVehicleTarget* host = nullptr;
            for (const auto& v : vehicles) {
                if (v.vehicle_id == g.attached_vehicle_id) {
                    host = &v;
                    break;
                }
            }
            if (host && !host->is_wreck) {
                const float dyaw = host->yaw - g.attach_base_yaw;
                g.pos = host->pos + rotate_y(g.local_attach_offset, dyaw);
                g.normal = normalize(rotate_y(g.local_attach_normal, dyaw));
                g.yaw = host->yaw;
                g.settled = true;
            } else {
                // Host vehicle destroyed/gone -> detach and fall to ground
                g.attached_vehicle_id = -1;
                g.settled = false;
                g.vel = {0.0f, -1.0f, 0.0f};
            }
        }

        // 2. Ballistic flight & collision/sticking for unsettled thrown gadgets (C4, Smoke)
        if (!g.settled) {
            const Vec3 prev_pos = g.pos;
            g.vel.y -= 14.5f * clamped_dt;
            Vec3 next_pos = g.pos + g.vel * clamped_dt;

            // 2a. Check sticky C4 collision with vehicles first!
            if (g.kind == KitGadgetId::C4Explosive) {
                for (const auto& v : vehicles) {
                    if (v.is_wreck) continue;
                    const Vec3 v_center = v.pos + Vec3{0.0f, v.radius * 0.45f, 0.0f};
                    const float hit_r = v.radius + 0.35f;
                    if (length_sq(next_pos - v_center) <= hit_r * hit_r) {
                        Vec3 n = next_pos - v_center;
                        n = (length_sq(n) > 1e-4f) ? normalize(n) : Vec3{0.0f, 1.0f, 0.0f};
                        g.pos = v_center + n * v.radius;
                        g.normal = n;
                        g.vel = {0.0f, 0.0f, 0.0f};
                        g.settled = true;
                        g.attached_vehicle_id = v.vehicle_id;
                        g.local_attach_offset = g.pos - v.pos;
                        g.local_attach_normal = n;
                        g.attach_base_yaw = v.yaw;
                        break;
                    }
                }
            }

            // 2b. Check StaticCollider wall/deck hit
            if (!g.settled && collider && !collider->Empty()) {
                Vec3 hit_pos{};
                Vec3 hit_normal{};
                if (collider->RaycastSegment(prev_pos, next_pos, hit_pos, hit_normal)) {
                    if (g.kind == KitGadgetId::C4Explosive) {
                        g.pos = hit_pos + hit_normal * 0.04f;
                        g.normal = hit_normal;
                        g.vel = {0.0f, 0.0f, 0.0f};
                        g.settled = true;
                    } else {
                        // Smoke grenade bounces cleanly off walls/floors
                        g.pos = hit_pos + hit_normal * 0.08f;
                        const float vn = dot(g.vel, hit_normal);
                        if (vn < 0.0f) {
                            g.vel = g.vel - hit_normal * (1.42f * vn);
                            g.vel = g.vel * 0.62f;
                        }
                        if (length_sq(g.vel) < 0.35f && hit_normal.y > 0.6f) {
                            g.vel = {0.0f, 0.0f, 0.0f};
                            g.settled = true;
                        }
                        next_pos = g.pos;
                    }
                }
            }

            // 2c. Ground/terrain settle or bounce (never snap upward onto overhead decks while rising!)
            if (!g.settled) {
                if (g.vel.y > 0.0f) {
                    g.pos = next_pos;
                } else {
                    const float ground_y = sample_ground_y(terrain, collider, next_pos.x, next_pos.z, prev_pos.y, 0.05f);
                    if (next_pos.y <= ground_y + 0.06f) {
                        next_pos.y = ground_y + 0.06f;
                        if (g.kind == KitGadgetId::C4Explosive) {
                            g.pos = next_pos;
                            g.normal = (terrain && terrain->valid())
                                ? terrain->sample_normal(next_pos.x, next_pos.z)
                                : Vec3{0.0f, 1.0f, 0.0f};
                            g.vel = {0.0f, 0.0f, 0.0f};
                            g.settled = true;
                        } else {
                            g.pos = next_pos;
                            if (std::abs(g.vel.y) > 1.2f) {
                                g.vel.y = -g.vel.y * 0.36f;
                                g.vel.x *= 0.60f;
                                g.vel.z *= 0.60f;
                            } else {
                                g.vel = {0.0f, 0.0f, 0.0f};
                                g.settled = true;
                            }
                        }
                    } else {
                        g.pos = next_pos;
                    }
                }
            }
        }

        // 3. Arming timer (for SmokeGrenade, fuse ticks immediately even while airborne!)
        if (!g.armed) {
            const bool can_arm = (g.kind == KitGadgetId::SmokeGrenade) || g.settled;
            if (can_arm && g.age_sec >= g.arm_delay_sec) {
                g.armed = true;
            }
        }

        // 4. Per-gadget active tactical behavior
        if (g.armed) {
            g.pulse_accum += clamped_dt;

            switch (g.kind) {
            case KitGadgetId::MedkitBag: {
                constexpr float kHealInterval = 0.50f;
                if (g.pulse_accum >= kHealInterval) {
                    g.pulse_accum -= kHealInterval;
                    ++g.pulse_count;
                    const float r_sq = kMedkitRadius * kMedkitRadius;
                    for (const auto& s : soldiers) {
                        if (!s.alive || s.team != g.team || s.hp >= s.max_hp - 0.1f) continue;
                        if (length_sq(s.pos - g.pos) <= r_sq) {
                            GadgetHealPulseEvent ev;
                            ev.soldier_id = s.soldier_id;
                            ev.is_player = s.is_player;
                            ev.heal_amount = 12.0f;
                            ev.source_pos = g.pos;
                            ev.owner_is_player = g.owner_is_player;
                            ev.team = g.team;
                            out_events.heal_pulses.push_back(ev);
                        }
                    }
                }
                break;
            }

            case KitGadgetId::AmmoBox: {
                constexpr float kAmmoInterval = 1.20f;
                if (g.pulse_accum >= kAmmoInterval) {
                    g.pulse_accum -= kAmmoInterval;
                    ++g.pulse_count;
                    const bool grant_grenade = (g.pulse_count % 2u) == 0u;
                    const float r_sq = kAmmoBoxRadius * kAmmoBoxRadius;
                    for (const auto& s : soldiers) {
                        if (!s.alive || s.team != g.team) continue;
                        if (length_sq(s.pos - g.pos) <= r_sq) {
                            GadgetResupplyPulseEvent ev;
                            ev.soldier_id = s.soldier_id;
                            ev.is_player = s.is_player;
                            ev.ammo_mags = 1;
                            ev.refill_grenade = grant_grenade;
                            ev.source_pos = g.pos;
                            ev.owner_is_player = g.owner_is_player;
                            ev.team = g.team;
                            out_events.resupply_pulses.push_back(ev);
                        }
                    }
                }
                break;
            }

            case KitGadgetId::AtMine: {
                // Proximity pressure trigger against enemy vehicles
                for (const auto& v : vehicles) {
                    if (v.is_wreck) continue;
                    // Trigger on enemy vehicles (or neutral vehicles driven fast)
                    const bool is_enemy_veh = (v.team != 0 && static_cast<uint8_t>(v.team) != g.team);
                    if (!is_enemy_veh) continue;
                    const float trigger_r = v.radius + 1.8f;
                    const Vec3 diff = v.pos - g.pos;
                    const float horiz_sq = diff.x * diff.x + diff.z * diff.z;
                    if (horiz_sq <= trigger_r * trigger_r && std::abs(diff.y) <= 3.5f) {
                        out_events.explosions.push_back(make_gadget_explosion(g, v.vehicle_id));
                        GadgetAudioHint ah;
                        ah.sound = SoundEventType::Explosion;
                        ah.custom_name = "explosion";
                        ah.pos = g.pos;
                        ah.volume = 1.0f;
                        ah.is_player = g.owner_is_player;
                        out_events.audio_hints.push_back(std::move(ah));
                        remove_gadget = true;
                        break;
                    }
                }
                break;
            }

            case KitGadgetId::Claymore: {
                // Directional forward cone anti-infantry tripwire trigger
                const Vec3 fwd = { std::sin(g.yaw), 0.0f, std::cos(g.yaw) };
                const float r_sq = kClaymoreRange * kClaymoreRange;
                for (const auto& s : soldiers) {
                    if (!s.alive || s.team == g.team) continue;
                    const Vec3 diff = { s.pos.x - g.pos.x, 0.0f, s.pos.z - g.pos.z };
                    const float d_sq = diff.x * diff.x + diff.z * diff.z;
                    if (d_sq > r_sq || d_sq < 1e-4f) continue;
                    if (std::abs(s.pos.y - g.pos.y) > 2.2f) continue;

                    const float inv_d = 1.0f / std::sqrt(d_sq);
                    const float fwd_dot = (diff.x * fwd.x + diff.z * fwd.z) * inv_d;
                    if (fwd_dot < kClaymoreHalfAngleCos) continue;

                    if (collider && !collider->Empty()) {
                        const Vec3 a = g.pos + Vec3{0.0f, 0.35f, 0.0f};
                        const Vec3 b = s.pos + Vec3{0.0f, 0.85f, 0.0f};
                        if (!collider->HasLineOfSight(a, b)) continue;
                    }

                    out_events.explosions.push_back(make_gadget_explosion(g, -1));
                    GadgetAudioHint ah;
                    ah.sound = SoundEventType::Explosion;
                    ah.custom_name = "explosion";
                    ah.pos = g.pos;
                    ah.volume = 0.95f;
                    ah.is_player = g.owner_is_player;
                    out_events.audio_hints.push_back(std::move(ah));
                    remove_gadget = true;
                    break;
                }
                break;
            }

            case KitGadgetId::TugsSensor: {
                // Periodic 32m motion radar sweep spotting enemy infantry on minimap
                constexpr float kRadarInterval = 1.0f;
                if (g.pulse_accum >= kRadarInterval) {
                    g.pulse_accum -= kRadarInterval;
                    ++g.pulse_count;
                    const float r_sq = kTugsRadius * kTugsRadius;
                    bool spotted_any = false;
                    for (const auto& s : soldiers) {
                        if (!s.alive || s.team == g.team) continue;
                        if (length_sq(s.pos - g.pos) <= r_sq) {
                            GadgetRadarSpotEvent ev;
                            ev.soldier_id = s.soldier_id;
                            ev.is_player = s.is_player;
                            ev.pos = s.pos;
                            ev.spotting_team = g.team;
                            ev.spot_duration = 3.5f;
                            ev.owner_is_player = g.owner_is_player;
                            out_events.radar_spots.push_back(ev);
                            spotted_any = true;
                        }
                    }
                    if (spotted_any) {
                        GadgetAudioHint ah;
                        ah.sound = SoundEventType::CustomSound;
                        ah.custom_name = "tugs_ping";
                        ah.pos = g.pos;
                        ah.volume = 0.45f;
                        ah.is_player = g.owner_is_player;
                        out_events.audio_hints.push_back(std::move(ah));
                    }
                }
                break;
            }

            case KitGadgetId::SmokeGrenade: {
                // Billowing opaque tactical smoke screen emitter
                constexpr float kSmokeInterval = 0.16f;
                if (g.pulse_accum >= kSmokeInterval) {
                    g.pulse_accum -= kSmokeInterval;
                    ++g.pulse_count;
                    const float life_frac = clamp_val(g.age_sec / std::max(0.1f, g.max_life_sec), 0.0f, 1.0f);
                    const float fade = (life_frac > 0.82f)
                        ? clamp_val((1.0f - life_frac) / 0.18f, 0.0f, 1.0f)
                        : 1.0f;
                    for (int p = 0; p < 2; ++p) {
                        const float ang = next_unit_rand(smoke_rng_) * 6.2831853f;
                        const float rad = 0.35f + next_unit_rand(smoke_rng_) * 1.45f;
                        const float up  = 0.75f + next_unit_rand(smoke_rng_) * 1.15f;
                        GadgetSmokePuffEvent sp;
                        sp.pos = g.pos + Vec3{ std::cos(ang) * rad * 0.45f, 0.25f, std::sin(ang) * rad * 0.45f };
                        sp.vel = { std::cos(ang) * rad, up, std::sin(ang) * rad };
                        sp.size = 2.8f + next_unit_rand(smoke_rng_) * 2.2f;
                        sp.life = 3.4f + next_unit_rand(smoke_rng_) * 1.4f;
                        sp.opacity = 0.86f * fade;
                        out_events.smoke_puffs.push_back(sp);
                    }
                }
                break;
            }

            case KitGadgetId::C4Explosive:
            default:
                break;
            }
        }

        if (!remove_gadget) {
            gadgets_[write_idx++] = g;
        }
    }
    gadgets_.resize(write_idx);
}

DefibReviveResult DeployedGadgetWorld::QueryDefibrillatorRevive(
    const Vec3& eye_pos,
    const Vec3& eye_fwd,
    uint8_t medic_team,
    const std::vector<GadgetSoldierTarget>& soldiers,
    float max_range) const
{
    DefibReviveResult best;
    const Vec3 fwd = normalize(eye_fwd);
    float best_score = 1e9f;

    for (const auto& s : soldiers) {
        if (s.alive || !s.downed_revivable || s.team != medic_team || s.is_player) continue;
        const Vec3 body_pos = s.pos + Vec3{0.0f, 0.35f, 0.0f};
        const Vec3 to_body = body_pos - eye_pos;
        const float dist = length(to_body);
        if (dist > max_range || dist < 1e-4f) continue;

        const float align = dot(to_body / dist, fwd);
        // Allow direct look-at OR very close proximity (<1.6m) so reviving feels crisp
        if (align < 0.32f && dist > 1.6f) continue;

        const float score = dist - align * 0.85f;
        if (score < best_score) {
            best_score = score;
            best.found = true;
            best.soldier_id = s.soldier_id;
            best.pos = s.pos;
            best.dist_m = dist;
            best.revive_hp_frac = 0.65f;
        }
    }
    return best;
}

RepairTorchResult DeployedGadgetWorld::QueryRepairTorch(
    const Vec3& eye_pos,
    const Vec3& eye_fwd,
    uint8_t eng_team,
    const std::vector<GadgetVehicleTarget>& vehicles,
    float dt,
    float max_range) const
{
    RepairTorchResult best;
    const Vec3 dir = normalize(eye_fwd);
    const float clamped_dt = clamp_val(dt, 0.0f, 0.1f);
    float best_dist = max_range;

    for (const auto& v : vehicles) {
        if (v.is_wreck) continue;
        const Vec3 center = v.pos + Vec3{0.0f, v.radius * 0.45f, 0.0f};
        const float hit_r = std::max(1.5f, v.radius + 0.65f);

        const Vec3 oc = eye_pos - center;
        const float b = dot(oc, dir);
        const float c = dot(oc, oc) - hit_r * hit_r;
        const float disc = b * b - c;
        if (disc < 0.0f) continue;

        float t = -b - std::sqrt(disc);
        if (t < 0.0f) {
            // Eye is right up against / inside outer repair shell -> check exit intersection
            const float t_far = -b + std::sqrt(disc);
            if (t_far > 0.0f) {
                t = 0.4f;
            } else {
                continue;
            }
        }
        if (t > best_dist) continue;

        const bool is_enemy = (v.team != 0 && static_cast<uint8_t>(v.team) != eng_team);
        const bool is_friendly = !is_enemy;
        // Skip already-100%-healthy friendly vehicles unless no other target is closer
        const float max_hp = std::max(1.0f, v.max_hp);
        float delta = 0.0f;
        if (is_friendly) {
            delta = (v.hp < max_hp) ? std::min(55.0f * clamped_dt, max_hp - v.hp) : 0.0f;
        } else {
            delta = -45.0f * clamped_dt;
        }

        best_dist = t;
        best.hit = true;
        best.vehicle_id = v.vehicle_id;
        best.is_friendly = is_friendly;
        best.is_enemy = is_enemy;
        best.hp_delta = delta;
        best.new_hp_frac = clamp_val((v.hp + delta) / max_hp, 0.0f, 1.0f);
        best.hit_pos = eye_pos + dir * t;
        best.dist_m = t;
    }

    return best;
}

void DeployedGadgetWorld::BuildRenderInstances(
    uint8_t viewer_team,
    std::vector<DeployedGadgetRenderInstance>& out_instances) const
{
    out_instances.clear();
    out_instances.reserve(gadgets_.size());
    for (const auto& g : gadgets_) {
        DeployedGadgetRenderInstance inst;
        inst.pos = g.pos;
        inst.yaw = g.yaw;
        inst.normal = g.normal;
        inst.pulse_phase = g.age_sec;
        inst.gadget_id = static_cast<uint32_t>(g.kind);
        inst.team = static_cast<uint32_t>(g.team);
        inst.health_frac = clamp_val(g.hp / std::max(1.0f, g.max_hp), 0.0f, 1.0f);
        uint32_t flags = 0u;
        if (g.armed) flags |= 0x01u;
        if (g.attached_vehicle_id >= 0) flags |= 0x02u;
        if (g.owner_is_player) flags |= 0x04u;
        if (g.team == viewer_team) flags |= 0x08u;
        inst.flags = flags;
        out_instances.push_back(inst);
    }
}

} // namespace turncoat::sim
