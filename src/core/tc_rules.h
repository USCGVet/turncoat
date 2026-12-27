#pragma once

// The rules TC plays a map by: what soldiers withstand, how flags and M-COM stations work, where everybody
// spawns and what earns points. assets::TcRulesFor() reads them from the player's own TC files; the values
// written here are only used for a field that cannot be read.
// All positions are in our world (left-handed, metres).

#include "tc_awards.h"
#include "math.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

enum class TcBodyZone : uint8_t { Head = 0, Chest = 1, Body = 2, Arms = 3, Legs = 4, Count = 5 };

// Part of a soldier a bullet can hit: a capsule along the X axis of a bone.
struct TcHitCapsule {
    std::string bone;               // "Spine", "RightUpLeg"
    TcBodyZone zone = TcBodyZone::Body;
    Vec3 start{};                   // in the bone's space
    float length = 0.0f;
    float radius = 0.1f;
};

struct TcSoldierRules {
    float health = 100.0f;
    float low_health = 30.0f;       // below this the soldier hears their own heart
    float regen_delay_s = 10.0f;    // without damage or suppression before health comes back
    float regen_per_s = 5.0f;
    float spawn_protection_s = 2.0f;
    float respawn_s = 15.0f;        // from dying to the next deployment
    float man_down_s = 13.0f;       // how long a medic can still help
    float man_down_health = 300.0f; // further damage that puts an end to that
    float revive_health = 20.0f;
    float corpse_s = 15.0f;

    float suppression_radius = 1.5f; // of a passing bullet
    float suppression_hold_s = 2.0f;
    float suppression_decay = 0.5f;  // per second after that
    float suppression_high = 0.4f;
    float suppression_low = 0.3f;
    float suppression_ui = 0.15f;

    float breath_hold_s = 4.0f;
    float breath_release_s = 3.0f;
    float breath_penalty = 3.0f;
    float breath_penalty_s = 3.0f;

    float spot_fov_deg = 4.0f;
    float spot_range = 1200.0f;
    float spot_active_s = 7.0f;
    float spot_passive_s = 1.5f;
    float spot_passive_need_s = 1.0f;
    float spot_firing_factor = 0.45f;
    int32_t spot_allowed = 3;        // spots within spot_window_s before the button rests
    float spot_window_s = 3.0f;
    // [Q] at something else than an enemy
    float order_fov_deg = 15.0f;     // the leader of a squad at an objective: an order
    float ask_heal_below = 0.6f;     // at a medic, with less health than this
    float ask_ammo_below = 0.5f;     // at somebody with ammunition, with fewer rounds than this
    float ask_heal_m = 30.0f, ask_ammo_m = 30.0f;

    // How far one can look around, in degrees: with the gun on its bipod, away from where that points, up and down; lying down
    float rest_side_deg = 45.0f, rest_up_deg = 15.0f, rest_down_deg = 30.0f;
    float prone_deg = 45.0f;

    float interact_radius = 3.0f;
    float interact_angle_deg = 20.0f;

    // The kit somebody leaves behind
    float kit_falls_after_s = 0.2f;
    float kit_lies_s = 30.0f;
    float kit_radius = 2.5f;         // how near one has to be to take it
    float kit_mass = 10.0f, kit_friction = 0.5f, kit_bounce = 0.1f;

    std::vector<TcHitCapsule> capsules; // empty without TC's files
};

// A move that plays out by itself, made for an obstacle of a certain size and stretched to fit others.
struct TcSpecialMove {
    struct Point { float time = 0.0f; Vec3 at{}; };         // right, up, forwards (m)
    float distance = 0.6f, height = 0.6f, length = 0.05f;   // to the obstacle, of its top, through it
    float distance_scale[2] = { 0.9f, 1.6f };               // least and most it may be stretched
    float height_scale[2] = { 0.7f, 2.0f };
    float length_scale[2] = { 1.0f, 1.7f };
    std::vector<Point> path;

    float Duration() const { return path.empty() ? 0.0f : path.back().time; }
    Vec3 At(float t) const {
        if (path.empty()) return {};
        size_t k = 1u;
        while (k < path.size() && path[k].time < t) ++k;
        if (k >= path.size()) return path.back().at;
        const Point& a = path[k - 1u];
        const Point& b = path[k];
        return lerp(a.at, b.at, clamp_val((t - a.time) / std::max(1e-4f, b.time - a.time), 0.0f, 1.0f));
    }
};

// How a soldier moves on foot. Three values: standing, crouched, prone.
struct TcMovementRules {
    float speed[3] = { 4.0f, 2.0f, 0.9f };          // m/s forwards
    float back[3] = { 0.75f, 0.8f, 0.5f };          // share of it backwards and sideways
    float side[3] = { 0.75f, 0.8f, 0.7f };
    float gain[3] = { 0.35f, 0.35f, 0.35f };        // share of the missing speed gained in 1/30 s
    float brake[3] = { 15.0f, 15.0f, 15.0f };       // m/s2 when letting go
    float sprint = 1.625f;                          // times the standing speed
    float sprint_gain = 0.25f;
    float air_speed = 6.0f, air_sprint = 1.5f;      // off the ground, whether they stand, crouch or lie
    float air_back = 0.5f, air_side = 0.5f, air_gain = 0.1f;
    float eye[3] = { 1.6f, 1.0f, 0.3f };
    float body[3] = { 1.8f, 1.15f, 0.3f };
    float radius = 0.35f;                           // m: two soldiers never get closer than twice that
    float stance_s[3][3] = { { 0.0f, 0.3f, 0.7f }, { 0.3f, 0.0f, 0.5f }, { 0.7f, 1.05f, 0.0f } }; // from, to
    float jump_height = 0.6f;
    float jump_penalty_s = 1.0f;                    // jumping again this soon after the last one ...
    float jump_penalty = 0.35f;                     // ... leaves this share of the height
    float sprint_recover_s = 0.12f;                 // until the gun is up again
    float dive_recover_s = 0.9f;
    float canopy_opens_s = 1.0f, canopy_falls = 5.0f;   // under a parachute: s, m/s
    float canopy_turns_deg = 30.0f;                 // a second
    float canopy_side_deg = 45.0f, canopy_up_deg = 70.0f, canopy_down_deg = 85.0f; // so far one looks round, hanging in the straps
    std::vector<Vec2> fall_damage = { { 13.9f, 0.0f }, { 14.0f, 20.0f }, { 22.0f, 40.0f }, { 30.0f, 100.0f } }; // m/s, health
    TcSpecialMove over_low, over_high, up_high;    // running over something low, climbing over, climbing onto
    TcSpecialMove dive;                            // from a sprint to the ground

    float FallDamage(float speed_down) const {
        if (fall_damage.empty() || speed_down <= fall_damage.front().x) return 0.0f;
        for (size_t k = 1u; k < fall_damage.size(); ++k) {
            const Vec2& a = fall_damage[k - 1u];
            const Vec2& b = fall_damage[k];
            if (speed_down < b.x) return a.y + (b.y - a.y) * (speed_down - a.x) / std::max(1e-4f, b.x - a.x);
        }
        return fall_damage.back().y;
    }
};

// A stretch of ground seen from above, with an optional height range.
struct TcArea {
    std::vector<Vec2> outline;      // x, z
    float y0 = 0.0f;
    float height = 0.0f;            // 0 = any height
    std::vector<TcArea> more;      // what else belongs to it: other floors, a yard next to the house

    bool Empty() const { return outline.size() < 3u; }
    bool Contains(float x, float z) const {
        bool in = false;
        for (size_t i = 0u, j = outline.size() - 1u; i < outline.size(); j = i++) {
            const Vec2& a = outline[i];
            const Vec2& b = outline[j];
            if ((a.y > z) != (b.y > z) && x < (b.x - a.x) * (z - a.y) / (b.y - a.y) + a.x) in = !in;
        }
        return in;
    }
    // A little slack below: the outlines lie on the floor they were drawn on
    bool Contains(const Vec3& p) const {
        if (!Empty() && Contains(p.x, p.z) && (height <= 0.0f || (p.y >= y0 - 1.0f && p.y <= y0 + height))) return true;
        for (const TcArea& a : more) if (a.Contains(p)) return true;
        return false;
    }
    Vec2 Center() const {
        Vec2 c{};
        for (const Vec2& p : outline) { c.x += p.x; c.y += p.y; }
        const float n = outline.empty() ? 1.0f : static_cast<float>(outline.size());
        return { c.x / n, c.y / n };
    }
};

struct TcSpawnPoint {
    Vec3 pos{};
    float yaw = 0.0f;
};

// When TC looks for another spot to put somebody: an enemy is this near, so many of theirs have fallen as near in the last
// moments, or an enemy would see them appear
struct TcSafeSpawn {
    float enemy_m = 20.0f;
    int32_t fallen = 3;
    float fallen_s = 30.0f;
    bool out_of_sight = true;
};

struct TcView {
    Vec3 pos{};
    Vec3 dir = { 0.0f, 0.0f, 1.0f };
    int32_t priority = 0;
};

// A vehicle that TC puts at a place of a mode
struct TcVehiclePlace {
    std::string vehicle;            // blueprint: "vehicles/m1a2/m1abrams"
    Vec3 pos{};                     // of its foot
    float yaw = 0.0f;
    int32_t team = 0;               // 1 = US, 2 = Russians
    float first_s = 0.0f, back_s = 60.0f; // until the first one, and until there is another one after it is gone
    float first_most_s = 0.0f, back_most_s = 0.0f; // ... or later than that by chance, but not later than this
    uint32_t most = 0u;             // so many of its kind are out at the same time, 0 = no limit
};

struct TcFlag {
    std::string name_id;            // TC text id: "ID_H_MAP_MP_SUBWAY_CAFE"
    Vec3 pos{};
    TcArea area;
    std::vector<TcSpawnPoint> spawns[2]; // [0] US side of the flag, [1] RU side
    TcSafeSpawn safe;
    std::string pole;                     // blueprint of the pole: a short one where there is a ceiling
    std::vector<std::string> cloths;      // blueprints: nobody's flag, the US one, the Russian one
    Mat4 at = Mat4::identity();           // foot of the pole
    TcView seen[2];                      // how the deploy screen shows it to the US and to the Russians; priority 0 = no such view
    std::vector<TcVehiclePlace> vehicles; // for the side that is named there, while it holds the flag
    int32_t owner = 0;                     // who holds it when the round begins: 1 = US, 2 = Russians
};

struct TcConquestRules {
    bool valid = false;
    int32_t tickets = 350;          // each side, for TC's own 32 players
    float bleed_per_min = 15.0f;
    int32_t bleed_from = 100;       // area value the enemy must hold before tickets run out
    bool even_rests = true;         // nobody loses any while both hold as many flags
    int32_t flag_value = 55;
    float capture_s = 20.0f;        // one soldier alone, from neutral to owned
    float neutralize_s = 20.0f;
    float return_share = 1.0f;      // a flag left alone goes back at this share of one soldier's speed
    int32_t capture_cost = 1;       // tickets the other side loses with every flag that is taken
    float extra_soldier = 0.34f;    // further soldiers speed it up by this ...
    float extra_max = 4.0f;         // ... up to this
    std::vector<TcFlag> flags;
    Vec3 base_pos[2]{};
    std::vector<TcSpawnPoint> base_spawns[2];
    TcSafeSpawn base_safe[2];
    TcView base_seen[2];           // how the deploy screen shows them; priority 0 = no such view
    std::vector<TcVehiclePlace> vehicles; // of the bases
    TcArea combat[2];              // leaving it: get back or die
    // Conquest Assault: one side has no base, begins with the flags and comes back only where it holds one
    bool no_base[2] = {};
    int32_t side_tickets[2] = {};   // where the sides begin with different numbers, else 0
    float bleed_nothing_held = 45.0f; // tickets a minute for a side that holds neither flag nor base

    int32_t Tickets(size_t side) const { return side_tickets[side] > 0 ? side_tickets[side] : tickets; }

    // Tickets a side loses in a minute. TC names what the enemy's flags have to be worth for it to begin, and a loss. That
    // the loss grows with their worth is our reading of its words: the fewer flags a side holds, the quicker they go
    float BleedPerMin(int32_t theirs, int32_t ours) const {
        const int32_t worth = theirs * flag_value;
        if (worth < bleed_from || (even_rests && theirs == ours)) return 0.0f;
        return bleed_per_min * static_cast<float>(worth) / static_cast<float>(std::max(1, bleed_from));
    }
};

struct TcCrate {                   // M-COM station
    Vec3 pos{};
    float yaw = 0.0f;
    Mat4 at = Mat4::identity();
};

struct TcRushStage {
    std::vector<TcCrate> crates;   // A, then B; squad rush has one
    TcArea combat[2];              // [0] attackers, [1] defenders
    TcArea no_squad_spawn;         // nobody can join a defender who is in here: it is where the attackers come from
    std::vector<TcSpawnPoint> spawns[2];
    TcSafeSpawn safe[2];
    TcView seen[2];                // how the deploy screen shows it to each side; priority 0 = no such view
    std::vector<TcVehiclePlace> vehicles; // as long as this stage is fought for
};

// What happens to the map when a base falls: on Metro the pilots are heard, then their bombs bring down the park entrance.
// All times count from the bombs.
struct TcRushEvent {
    struct Effect { uint32_t name = 0u; Vec3 pos{}; Vec3 up = { 0.0f, 1.0f, 0.0f }; float at_s = 0.0f; }; // TcName()
    struct Call { uint32_t sound = 0u, event = 0u; Vec3 pos{}; float at_s = 0.0f; };
    struct Object { std::string blueprint; Vec3 pos{}; };
    std::vector<Effect> effects, sounds;
    std::vector<Call> strike;       // one sound that does two things: the pilots on the radio, and their bombs
    std::vector<Object> wrecks;     // blown up as soon as the base is lost: the missile launchers
    float talk_s = 0.0f;            // so long are the pilots heard before anything falls
    float opens_s = 0.1f;           // the entrance lies in ruins, and the way to the next base is open
    std::vector<std::string> effect_names; // of `effects`, for whoever has to load them
    TcArea area;                   // nobody in there survives it
    float harm_from_s = 1.1f;
    float harm_s = 2.0f;
    float harm_per_s = 999.0f;
};

struct TcRushRules {
    bool valid = false;
    int32_t tickets = 100;          // attackers' reinforcements per stage
    float arm_s = 2.5f;
    float disarm_s = 5.0f;
    float use_radius = 1.5f;
    float fuse_s = 25.0f;
    float fallback_s = 30.0f;       // after a base has fallen it takes this long until the next one opens: the attackers stay where they are,
                                    // nobody can arm anything, and the defenders get ready
    float text_after_s = 7.0f;      // what there is to do is on the screen this long after a base has opened or fallen,
    float text_s = 5.0f;            // ... for so long
    float fallen_text_s[2] = { 18.0f, 5.0f }; // ... and what the attackers and the defenders read about a base that has fallen
    std::vector<TcRushStage> stages;
    TcRushEvent first_fall;        // of the first base
};

struct TcDeathmatchRules {
    bool valid = false;
    int32_t kills = 100;            // to win
    TcArea combat;
    std::vector<TcArea> zones;     // spawning looks for a zone without enemies
    std::vector<TcSpawnPoint> spawns;
    // Each side comes back in the zone that counts most. So much count its own people there, the others, and its own who fell
    // there in the last moments
    float zone_friend = 1.0f, zone_enemy = -2.0f, zone_fallen = -2.0f, zone_fallen_s = 15.0f;
    float safe_m = 20.0f;           // no enemy may be this near
    std::vector<TcVehiclePlace> vehicles; // nobody's: one at a time, at whichever of these places chance picks
};

// Gun Master: everybody gets on through the same list of weapons. Whoever kills with the last of them wins the round for their side.
struct TcGunMasterRules {
    struct Level {
        std::string weapon;             // TC's name of it, "u_scar-l"
        std::vector<std::string> with;  // what is on it, "u_scar-l_eotech"
        int32_t kills = 2;              // that take one past it
    };
    std::vector<Level> levels;
    TcDeathmatchRules places;          // where everybody comes back, the edge of the map
};

struct TcGeneralRules {
    float return_s = 10.0f;         // outside the combat area
    float preround_s = 30.0f;
    int32_t balance_players = 8;    // auto-balance needs this many players ...
    int32_t balance_difference = 3; // ... and this difference
    float spawn_safe_radius = 20.0f; // no spawning on a squad mate or beacon with trouble this near
};

// Everything that earns points, in the order of kTcScoreInfo.
enum class TcScore : uint8_t {
    Kill = 0, KillAssist, Headshot, Marksman, SuppressionAssist, SpotAssist, MotionSpot, Avenger, Savior,
    DoubleKill, TripleKill, MultiKill, Comeback, NemesisKill, NemesisPayback, StreakStopped, SquadWipe, RoadKill,
    DogTagSavior, Revive, ReviveSquad, Heal, HealSquad, Resupply, ResupplySquad, Repair, RepairSquad,
    SquadSpawn, OrderAttack, OrderDefend, OrderAttackFollowed, OrderDefendFollowed,
    FlagCapture, FlagCaptureAssist, FlagNeutralize, FlagNeutralizeAssist, FlagDefend,
    CrateArm, CrateDisarm, CrateDestroy, CrateDefend, CrateAttack,
    DestroyEquipment, DestroyExplosives, LaserTarget, LaserTargetHit, VehicleDestroyed, VehicleDisabled,
    VehicleDestroyAssist, DriverAssist, DriverAssistSquad, PassengerAssist, PassengerAssistSquad,
    Count
};
constexpr size_t kTcScoreCount = static_cast<size_t>(TcScore::Count);

struct TcScoreValue {
    int32_t points = 0;
    int32_t from = 0;               // only for values from this on (a streak of 5, a shot of 50 m)
    float per_value = 0.0f;         // points per unit of the value (kills of the streak, metres, damage share)
};

struct TcScoreInfo {
    const char* id;                 // TC's text id
    const char* text;               // when the text cannot be read
    bool major;                     // large line in the middle of the screen; the others are small additions
    TcScoreValue value;
};

inline constexpr TcScoreInfo kTcScoreInfo[kTcScoreCount] = {
    { "ID_SCORE_KILL", "ENEMY KILLED", true, { 100 } },
    { "ID_SCORE_KILL_ASSIST", "KILL ASSIST", true, { 0, 0, 100.0f } },
    { "ID_SCORE_HEADSHOT", "HEADSHOT", false, { 10 } },
    { "ID_SCORE_MARKSMAN", "MARKSMAN", false, { 0, 50, 1.0f } },
    { "ID_SCORE_SUPPRESSION_ASSIST", "SUPPRESSION KILL ASSIST", true, { 20 } },
    { "ID_SCORE_SPOT", "SPOT BONUS", false, { 10 } },
    { "ID_SCORE_MOTION_SPOT", "MOTION SENSOR ASSIST", false, { 20 } },
    { "ID_SCORE_AVENGER", "AVENGER", false, { 10 } },
    { "ID_SCORE_SAVIOUR", "SAVIOR", false, { 20 } },
    { "ID_SCORE_DOUBLE_KILL", "DOUBLE KILL", false, { 40 } },
    { "ID_SCORE_TRIPLE_KILL", "TRIPLE KILL", false, { 60 } },
    { "ID_SCORE_MULTI_KILL", "MULTI KILL", false, { 100 } },
    { "ID_SCORE_COMEBACK", "COMEBACK", false, { 0, 4, 10.0f } },
    { "ID_SCORE_NEMESIS_KILL", "NEMESIS VICTIM", false, { 0, 5, 10.0f } },
    { "ID_SCORE_NEMESIS_PAYBACK", "NEMESIS PAYBACK", false, { 0, 5, 10.0f } },
    { "ID_SCORE_KILLSTREAK_CANCEL", "KILLING SPREE STOPPED", false, { 0, 5, 10.0f } },
    { "ID_SCORE_SQUAD_WIPE", "ENEMY SQUAD ELIMINATED", false, { 10 } },
    { "ID_SCORE_ROADKILL", "ROADKILL", false, { 10 } },
    { "ID_SCORE_DOGTAG_SAVIOR", "DOG TAG SAVIOR", false, { 50 } },
    { "ID_SCORE_REVIVE", "REVIVE", true, { 100 } },
    { "ID_SCORE_REVIVE_SQUAD", "SQUAD REVIVE", true, { 110 } },
    { "ID_SCORE_HEAL", "HEAL", false, { 20 } },
    { "ID_SCORE_HEAL_SQUAD", "SQUAD HEAL", false, { 30 } },
    { "ID_SCORE_RESUPPLY", "RESUPPLY", false, { 10 } },
    { "ID_SCORE_RESUPPLY_SQUAD", "SQUAD RESUPPLY", false, { 20 } },
    { "ID_SCORE_REPAIR", "REPAIR", false, { 10 } },
    { "ID_SCORE_REPAIR_SQUAD", "SQUAD REPAIR", false, { 20 } },
    { "ID_SCORE_SPAWN_SQUAD", "SQUAD SPAWN ON YOU", false, { 10 } },
    { "ID_SCORE_ORDER_ATTACK", "ATTACK ORDER", false, { 20 } },
    { "ID_SCORE_ORDER_DEFEND", "DEFEND ORDER", false, { 20 } },
    { "ID_SCORE_ORDER_ATTACK_FOLLOWED", "ATTACK ORDER FOLLOWED", false, { 20 } },
    { "ID_SCORE_ORDER_DEFEND_FOLLOWED", "DEFEND ORDER FOLLOWED", false, { 20 } },
    { "ID_SCORE_CAPTURE_FLAG", "FLAG CAPTURED", true, { 250 } },
    { "ID_SCORE_FLAG_ASSIST", "FLAG CAPTURE ASSIST", true, { 200 } },
    { "ID_SCORE_NEUTRALIZE_FLAG", "FLAG NEUTRALIZED", true, { 200 } },
    { "ID_SCORE_FLAG_NEUTRALIZE_ASSIST", "FLAG NEUTRALIZE ASSIST", true, { 150 } },
    { "ID_SCORE_FLAG_DEFEND", "FLAG DEFENDED", false, { 25 } },
    { "ID_SCORE_CRATE_ARM", "M-COM ARMED", true, { 100 } },
    { "ID_SCORE_CRATE_DISARM", "M-COM DISARMED", true, { 200 } },
    { "ID_SCORE_CRATE_DESTROY", "M-COM DESTROYED", true, { 500 } },
    { "ID_SCORE_CRATE_DEFEND", "M-COM DEFENSE", false, { 25 } },
    { "ID_SCORE_CRATE_ATTACK", "M-COM ATTACK", false, { 25 } },
    { "ID_SCORE_DESTROY_EQUIPMENT", "ENEMY EQUIPMENT DESTROYED", false, { 20 } },
    { "ID_SCORE_DESTROY_EXPLOSIVES", "DESTROYED EXPLOSIVE", false, { 20 } },
    { "ID_SCORE_LASER_TARGET", "TARGET DESIGNATED", false, { 10 } },
    { "ID_SCORE_LASER_TARGET_HIT", "DESIGNATED TARGET HIT", false, { 0, 0, 100.0f } },
    { "ID_SCORE_VEHICLE_DESTROY", "VEHICLE DESTROYED", true, { 50 } },
    { "ID_SCORE_VEHICLE_DISABLED", "VEHICLE DISABLED", true, { 100 } },
    { "ID_SCORE_VEHICLE_DESTROY_ASSIST", "VEHICLE DESTROY ASSIST", true, { 0, 0, 100.0f } },
    { "ID_SCORE_DRIVER_KILL_ASSIST", "DRIVER KILL ASSIST", false, { 50 } },
    { "ID_SCORE_DRIVER_KILL_ASSIST_SQUAD", "SQUAD DRIVER KILL ASSIST", false, { 70 } },
    { "ID_SCORE_PASSENGER_KILL_ASSIST", "PASSENGER KILL ASSIST", false, { 20 } },
    { "ID_SCORE_PASSENGER_KILL_ASSIST_SQUAD", "SQUAD PASSENGER KILL ASSIST", false, { 40 } }
};

// Whoever does the same thing with the same person again and again gets nothing for it after so many times within so many seconds
enum class TcAgain : uint8_t { Kill = 0, Heal, Revive, Resupply, Count };
struct TcAgainRule { int32_t most = 0; float within_s = 0.0f; }; // most 0 = no limit
struct TcScoringRules {
    TcScoreValue values[kTcScoreCount]{};
    TcAgainRule again[static_cast<size_t>(TcAgain::Count)]{ { 7, 90.0f }, { 8, 90.0f }, { 5, 90.0f }, { 7, 90.0f } };
    float multi_kill_s = 0.8f;      // between two kills of a double, triple or multi kill
    float assist_min = 0.1f;        // share of the health taken
    float vehicle_assist_min = 0.1f; // the same for a vehicle
    float repair_step = 0.1f;       // points for every such share of a vehicle's health
    float heal_step = 0.2f;         // points for every such share of a soldier's health
    float assist_s = 10.0f;
    float savior_s = 3.0f;
    float savior_min = 0.5f;
    float avenger_s = 3.0f;
    float suppression_min = 0.5f;
    float suppression_s = 2.0f;
    int32_t streak_from = 6;

    TcScoringRules() { for (size_t i = 0u; i < kTcScoreCount; ++i) values[i] = kTcScoreInfo[i].value; }
    const TcScoreValue& operator[](TcScore s) const { return values[static_cast<size_t>(s)]; }
};

struct TcRank {
    std::string name_id;            // "ID_P_RANK01_NAME"
    std::string image;              // "UI/Art/Persistence/Ranks/Rank001"
    int32_t points = 0;
    std::vector<std::string> unlocks; // "U_870", "SprintBoostL1"
};

struct TcClassUnlock {
    int32_t points = 0;
    std::string id;                 // "U_M416"
};

// The kinds of vehicles that TC counts points for, in the order of its page about them. What they would unlock is on the
// vehicles here from the start: the page only names the first thing, `item` and its picture.
struct TcVehicleClass { const char* bucket; const char* name; const char* icon; const char* item; const char* item_picture; const char* item_category; };
constexpr size_t kTcVehicleClasses = 8u;
inline constexpr TcVehicleClass kTcVehicleClass[kTcVehicleClasses] = {
    { "sc_vehiclembt", "ID_EOR_SCORINGBUCKET_VEHICLEMBT", "menuvehiclembtxl", "ID_P_VUNAME_MBTSMOKE", "vehicleaccessory/smoke", "ID_P_CAT_ACTIVE" },
    { "sc_vehicleifv", "ID_EOR_SCORINGBUCKET_VEHICLEIFV", "menuvehicleifvxl", "ID_P_VUNAME_IFVSMOKE", "vehicleaccessory/smoke", "ID_P_CAT_ACTIVE" },
    { "sc_vehicleaa", "ID_EOR_SCORINGBUCKET_VEHICLEAA", "menuvehiclemobileaaxl", "ID_P_VUNAME_AASMOKE", "vehicleaccessory/smoke", "ID_P_CAT_ACTIVE" },
    { "sc_vehicleah", "ID_EOR_SCORINGBUCKET_VEHICLEATTACKHELI", "menuvehicleattackhelixl", "ID_P_VUNAME_AHAA", "vehicleaccessory/sidewinder", "ID_P_CAT_STANCE" },
    { "sc_vehiclesh", "ID_EOR_SCORINGBUCKET_VEHICLESCOUTHELI", "menuvehiclescouthelixl", "ID_P_VUNAME_SHAA", "vehicleaccessory/sidewinder", "ID_P_CAT_STANCE" },
    { "sc_vehiclejet", "ID_EOR_SCORINGBUCKET_VEHICLEJET", "menuvehiclejetsxl", "ID_P_VUNAME_JETAA", "vehicleaccessory/sidewinder", "ID_P_CAT_STANCE" },
    { "sc_vehiclelbt", "ID_EOR_SCORINGBUCKET_VEHICLELBT", "menuvehicletankdestroyerxl", "ID_P_VUNAME_MBTSMOKE", "vehicleaccessory/smoke", "ID_P_CAT_ACTIVE" },
    { "sc_vehicleart", "ID_EOR_SCORINGBUCKET_VEHICLEART", "menuvehiclemobileartilleryxl", "ID_P_VUNAME_ARTSMOKE", "vehicleaccessory/smoke", "ID_P_CAT_ACTIVE" },
};

struct TcCareerRules {
    std::vector<TcRank> ranks;             // by points; the first one is the recruit
    std::vector<TcClassUnlock> classes[4]; // by TcSoldierClass
    std::vector<TcClassUnlock> vehicles[kTcVehicleClasses]; // in the order of kTcVehicleClass
    std::vector<TcClassUnlock> coop;
};

// Where TC looks at the map from while nobody of the player's is on it.
struct TcViews {
    std::vector<TcView> conquest, rush, squad_rush, squad_deathmatch, domination, any; // `any`: for modes without one of their own
};

// What becomes of the picture once a round is over: it turns white, then black, and then the results stand before a
// view of the map.
struct TcRoundEndRules {
    float hud_s = 0.33f;               // until the display has faded
    float white_s = 0.75f;
    float black_s = 0.5f;              // from white to black
    float dark_s = 1.0f;               // black until the results
    // The pages after that (ui/flow/logic/uiendofroundlogic), s after the first one is up
    float board_at = 4.0f;             // who has won, and then the score board
    float progress_at = 9.0f;          // what the round has brought the player
    float page_fade_s = 1.0f;          // to that one through black
    float next_round_s = 60.0f;        // from the end of the round to the next one
    float shown_at() const { return white_s + black_s + dark_s; }
};

// The takedown with the knife.
struct TcMeleeRules {
    float kill_delay_s = 1.0f;         // from the grab to the stab
    float front_deg = 150.0f;          // whoever stands in this wide a zone ahead of the victim cannot grab them
    float reach_m = 2.7f;
    float height_m = 1.2f;             // most their feet may be apart in height
    float damage = 100.0f;
    bool can_be_saved = true;          // whoever stops the attacker before the stab saves the victim
};

// How one kind of TC's marks in the world behaves on the screen, a "tag" component of its UI. Lengths on the screen are units of its
// stage, 1080 to the height of the picture.
struct TcTagRules {
    float look_near = 90.0f, look_far = 15.0f, look_over_m = 100.0f;  // its words come up this near the crosshair, close by and from that distance on
    float label_m = 0.0f;                                             // and always when nearer than this
    float draw_m = 10000.0f;
    float fade_from_m = 0.0f, fade_to_m = 10000.0f, faded = 0.0f;     // fainter with the distance
    float close_m = 0.0f, close_over_m = 0.0f, closest = 0.0f;        // and right before one's eyes
    float shrink_m = 500.0f, shrink = 0.0f;                           // smaller by this much at that distance
    bool snaps = true;                                                // never leaves the picture: this much of it is its own
    float safe = 0.95f;
    float here_y = 0.15f, here_s = 0.5f;                              // where it waits while the player is at it, and how long it takes to get there
    float up_m = 0.0f, up_per_m = 0.0f, up_most_m = 1000.0f;          // above the thing itself
    float up = 0.0f;                                                  // and further up on the screen

    static float Part(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
    float Look(float dist) const { return look_near + (look_far - look_near) * Part(dist / look_over_m); }
    float Size(float dist) const { return 1.0f - shrink * Part(dist / shrink_m); }
    float Above(float dist) const { return up_m + (up_per_m * dist < up_most_m ? up_per_m * dist : up_most_m); }
    float Far(float dist) const { return dist > draw_m ? 0.0f : 1.0f + (faded - 1.0f) * Part((dist - fade_from_m) / (fade_to_m - fade_from_m)); }
    float Close(float dist) const { return close_over_m <= 0.0f ? (dist < close_m ? closest : 1.0f) : closest + (1.0f - closest) * Part((dist - close_m) / close_over_m); }
};

// Over the feet of whoever wears it: standing, crouched, lying. Measured in pictures of TC.
inline constexpr float kTcTagAt[3] = { 1.88f, 1.28f, 0.62f };

// The display hangs a little loose: ui/uicomponents/hudcamerashakecomp. Shares of half the screen's height
struct TcHudJolt {
    float jump = -0.25f, jump_s = 0.1f;             // up with a jump ...
    float land = 0.2f, land_s = 0.1f;               // ... and down with the landing
    float shake_from_deg = 0.6f, shake_to_deg = 1.0f, shake = 1.0f; // with the shaking view
    float spread = 0.1f, spread_most_deg = 1.0f;    // with a gun that scatters
    int32_t mean_of = 10;                           // pictures
    float most = 0.05f;
};

struct TcTags {
    TcTagRules people, flags, marks, alerts, supplies, prompts;
    TcHudJolt jolt;
    float health_bar = 78.0f, name_size = 12.0f;
    float needs_medic = 0.3f, needs_ammo = 0.3f, needs_repair = 0.3f; // below this a badge says what a comrade needs, to their whole side
    float offers_m = 30.0f;
    float hint_rest_s = 5.0f;                                         // between two hints of what [Q] would ask for

    TcTags() {
        people.look_near = 240.0f; people.look_far = 40.0f; people.look_over_m = 50.0f;
        people.label_m = 15.0f;
        people.shrink_m = 60.0f;
        people.snaps = false; people.safe = 0.93f;
        people.up_m = 0.24f; people.up = 4.0f;
        flags.fade_from_m = 200.0f; flags.fade_to_m = 800.0f; flags.faded = 0.5f;
        flags.close_over_m = 3.0f;
        flags.shrink = 0.4f; flags.shrink_m = 200.0f;
        flags.here_y = 0.284f; flags.here_s = 0.2f;
        flags.up_m = 5.5f; flags.up_per_m = 0.001f; flags.up_most_m = 30.0f; flags.up = 28.0f;
        marks.close_m = 2.5f; marks.close_over_m = 0.5f; marks.closest = 0.2f;
        marks.shrink_m = 100.0f; marks.shrink = 0.15f;
        marks.up_m = 0.3f; marks.up_per_m = 0.005f; marks.up_most_m = 5.0f; marks.up = 18.0f;
        alerts.look_near = alerts.look_far = 10000.0f;
        alerts.draw_m = 15.0f; alerts.fade_from_m = 8.0f; alerts.fade_to_m = 15.0f;
        alerts.shrink_m = 15.0f; alerts.shrink = 0.85f;
        supplies.look_near = supplies.look_far = 10000.0f;
        supplies.draw_m = supplies.fade_to_m = supplies.shrink_m = 10.0f;
        supplies.shrink = 0.5f;
        supplies.snaps = false;
        supplies.up_m = 0.4f;
        prompts.look_near = 500.0f; prompts.look_far = 200.0f; prompts.look_over_m = 5.0f;
        prompts.here_y = 0.65f; prompts.here_s = 0.0f; prompts.up = 28.0f;
    }
};

struct TcRules {
    bool from_game = false;
    TcSoldierRules soldier;
    TcMeleeRules melee;
    TcMovementRules movement;
    TcGeneralRules general;
    TcConquestRules conquest;
    TcConquestRules domination;        // three flags, and bases that are only signs on the map (base_pos)
    TcRushRules rush;
    TcRushRules squad_rush;
    TcDeathmatchRules team_deathmatch;
    TcDeathmatchRules squad_deathmatch;
    TcDeathmatchRules domination_places; // where everybody comes back in Domination
    TcGunMasterRules gun_master;
    TcScoringRules scoring;
    TcCareerRules career;
    TcAwards awards;
    TcViews views;
    TcRoundEndRules round_end;
    TcTags tags;

    // The vehicles TC has put on the map, in all of the modes that are played
    std::vector<TcVehiclePlace> AllVehicles() const {
        std::vector<TcVehiclePlace> out = conquest.vehicles;
        for (const TcFlag& f : conquest.flags) out.insert(out.end(), f.vehicles.begin(), f.vehicles.end());
        for (const TcRushRules* r : { &rush, &squad_rush }) for (const TcRushStage& s : r->stages) out.insert(out.end(), s.vehicles.begin(), s.vehicles.end());
        out.insert(out.end(), squad_deathmatch.vehicles.begin(), squad_deathmatch.vehicles.end());
        return out;
    }

    // The flags that stand on the map: no level of TC has both kinds of Conquest
    const TcConquestRules& Flags() const { return conquest.valid ? conquest : domination; }
};

} // namespace turncoat
