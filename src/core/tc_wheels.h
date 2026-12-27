#pragma once
// Vehicles by TC's rules: the armour of each, its seats and guns, and what every weapon of the game does to it. Read from
// the player's own TC files (assets/tc_wheels_loader.h). Without them the plain numbers written here stand.
// Everything is in the game's left-handed space, places are in body space (x to the right, z ahead).

#include "../sim/kit_loadout.h"
#include "game_state.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

// TC gives every kind of vehicle a material of its own; these are its numbers
enum class TcArmour : uint8_t {
    None = 0, Jeep = 36, Buggy = 37, Tank = 39, Ifv = 40, AntiAir = 41, Transport = 42, AttackHeli = 43, ScoutHeli = 44, AttackJet = 46, Jet = 47,
    Stand = 48, // not a vehicle at all: a launcher on its tripod, with one place behind it
};
constexpr uint32_t kTcFirstArmour = 36u, kTcArmourCount = 14u;

inline bool IsAircraft(TcArmour a) { return a >= TcArmour::Transport && a <= TcArmour::Jet; }
inline bool IsArmoured(TcArmour a) { return a == TcArmour::Tank || a == TcArmour::Ifv || a == TcArmour::AntiAir; }

// One weapon of a vehicle
struct TcWheelGun {
    enum class Kind : uint8_t { Bullets, Shell, Rockets, Missile, Flares, Smoke, Painter };
    std::string name;                  // last part of the document's name
    Kind kind = Kind::Bullets;
    uint8_t seat = 0u;
    bool unlocked = true;              // on it from the start; the others a player has to earn in TC
    Vec3 at{};                         // muzzle
    bool twin = false;                 // and another one on the other side
    float speed = 600.0f, top_speed = 0.0f, push = 0.0f, gravity = 0.0f, life = 2.0f;
    float damage = 0.0f, end_damage = 0.0f, falloff_start = 0.0f, falloff_end = 0.0f;
    uint8_t material = 0u;             // of the projectile, see TcWheelData::factor
    float blast = 0.0f, blast_inner = 0.0f, blast_radius = 0.0f, blast_impulse = 2000.0f;
    uint8_t blast_material = 0u;
    float suppression = 0.07f;
    TcBodyFactors body{};             // what it does to people
    float rpm = 600.0f;
    int32_t magazine = 0;              // 0: never runs dry
    float reload_s = 0.0f;
    float heat = 0.0f, cool = 0.5f, cool_enough = 0.0f, jam_s = 0.0f; // 1 = too hot
    float spread_min = 0.0f, spread_max = 0.0f, spread_more = 0.0f, spread_less = 5.0f; // degrees
    sim::TcSeekerSpec seeker{};
    float turn_deg_s = 0.0f;
    std::string sound, flash, trail;   // TC's names
    std::string passes, bang;          // heard where its bullet flies by, and the effect it goes off with
    float passes_m = 0.0f;             // no further from the ear than this
};

struct TcWheelSeat {
    enum class Role : uint8_t { Driver, Gunner, Passenger };
    Role role = Role::Passenger;
    bool shielded = true;              // bullets do not reach whoever sits there
    bool seen = false;                 // and others can see them
    Vec3 at{};
    std::array<std::string, 3> takes{}; // heard inside when the first, second or third weapon of this seat is taken
    std::string enters;                // and when somebody sits down here
};

// What moves on a vehicle, as its document says it. A part is a bone of its model, a place is one of the model itself.
struct TcWheelRig {
    // A wheel, or a sprocket or idler of a track
    struct Roller {
        enum class Rides : uint8_t { Ground, Between, Fixed }; // feels the ground, goes along with its neighbours, only turns
        Rides rides = Rides::Ground;
        int16_t part = -1;
        int8_t track = -1;             // 0 the left one, 1 the right one
        bool steered = false;
        float radius = 0.45f;
        float up = 0.15f, down = 0.15f; // m its spring lets it go
        Vec3 at{};                     // the axle
    };
    // Something a hand or an engine turns: a turret, its gun, a door gun. Whatever hangs on it goes along.
    struct Joint {
        enum class By : uint8_t { Nothing, Yaw, Pitch, Recoil, Gear }; // Gear: a leg with a wheel on it, folds away in the air
        By by = By::Nothing;
        int16_t part = -1, on = -1;    // which part, and the joint it hangs on itself
        uint8_t seat = 0u;             // whoever sits here turns it
        Mat4 at = Mat4::identity();    // at rest
    };
    struct Rotor {
        int16_t slow = -1, fast = -1;  // two models of it: blades, and what one sees of them above `fast_above`
        bool lies = true;              // turns around the axis up, otherwise around the one to the side
        float times = 0.008f, fast_above = 10000.0f; // turns for a turn of the engine, and the engine's turns a minute
        Mat4 at = Mat4::identity();
    };
    struct Flap {
        enum class By : uint8_t { Pitch, Yaw, Roll };
        By by = By::Pitch;
        int16_t part = -1;
        float times = 1.0f;
        Mat4 at = Mat4::identity();
    };
    std::vector<Roller> rollers;
    std::vector<Joint> joints;
    std::vector<Rotor> rotors;
    std::vector<Flap> flaps;
    std::vector<int16_t> hangs_on;     // for every part the joint that takes it along, -1 = none
    float engine_top = 9500.0f, engine_up = 2.55f, engine_down = 0.35f; // turns a minute, and how fast it gets there and back
};

struct TcWheelSpec {
    std::string doc;                   // "vehicles/m1a2/m1abrams"
    TcWheelRig rig;
    std::string name_id;               // TC's text id of its name
    TcArmour armour = TcArmour::Jeep;
    float health = 1000.0f, disabled_at = 500.0f;
    struct Side { float from_deg = 0.0f, times = 1.0f; bool angled = false; };
    std::array<Side, 4> side{};        // front, rear, left, right
    float mine_speed = 0.1f, road_kill_speed = 5.0f;
    bool lockable = true;
    float heat = 0.0f, radar = 0.0f;   // what seekers see of it
    int32_t icon = 0;                  // on TC's map
    std::vector<TcWheelSeat> seats;
    std::vector<TcWheelGun> guns;
    // Its sounds by TC's names (audio/tc_wheel_sounds.inl)
    std::string engine, struck, turret, view; // motor, tracks and hull; a hit from inside; an open turret that turns; another camera
    std::string locks_on, locked_on, missile; // the warnings
    Vec3 engine_at{};
    std::vector<float> gears;          // km/h each of them ends at
    float tilts = 20.0f;               // a Stand: degrees up and down
    float wet_damage = 30.0f, wet_over = 0.0f, wet_after = 2.0f; // health a second under water, that far under, after so many seconds
};

struct TcWheelData {
    bool from_game = false;
    std::vector<TcWheelSpec> specs;
    // Damage of a projectile (its material) to a kind of armour, and how much a hit has to do to count at all
    std::array<std::array<float, kTcArmourCount>, 256> factor{};
    std::array<std::array<float, kTcArmourCount>, 256> least{};
    // Materials of what soldiers carry: the projectile and its blast
    std::array<uint8_t, kTcPrimaryCount> gun{};
    std::array<uint8_t, kTcSidearmCount> sidearm{};
    std::array<std::array<uint8_t, static_cast<size_t>(KitGadgetId::Count)>, 2> gadget{}, gadget_blast{}; // [None] = the hand grenade
    float torch_mends = 15.0f;         // the repair tool, once per hit

    const TcWheelSpec* Find(const std::string& doc) const {
        for (const TcWheelSpec& s : specs) if (s.doc == doc) return &s;
        return nullptr;
    }
    float Factor(uint32_t material, TcArmour a) const {
        const uint32_t k = static_cast<uint32_t>(a) - kTcFirstArmour;
        return material < factor.size() && k < kTcArmourCount ? factor[material][k] : 0.0f;
    }
    float Least(uint32_t material, TcArmour a) const {
        const uint32_t k = static_cast<uint32_t>(a) - kTcFirstArmour;
        return material < least.size() && k < kTcArmourCount ? least[material][k] : 0.0f;
    }
};

// What has happened to vehicles in a match, for tests and measurements
struct TcWheelBook {
    float damage = 0.0f, mended = 0.0f;
    uint32_t shots = 0u, rockets = 0u, mines = 0u;
    uint32_t disabled = 0u, wrecks = 0u, destroyed = 0u, back = 0u; // destroyed: by the other side
    uint32_t crew_lost = 0u, bailed = 0u, given_up = 0u, ran_over = 0u, kills = 0u, lost = 0u;
    uint32_t crewed = 0u;       // those with somebody inside at this moment
    float stood_longest = 0.0f; // s one with a driver has stayed in one place
};

} // namespace turncoat
