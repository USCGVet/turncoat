#pragma once
// How a kind of vehicle takes damage and what is left of it: its health, what burns when, which parts come off while it
// still drives, and the pieces it breaks into. With TC installed all of it is read from TC's own files
// (assets/tc_vehicle_wrecks.h), otherwise the pieces are TC2's wreck models and the numbers below stand.
// Everything is in the game's left-handed space. "Body space" is the space of the vehicle's body mesh.

#include "math.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

struct VehicleFire {           // fire or smoke of a vehicle or of a piece of its wreck
    std::string effect;        // TC's name of it, lower case
    uint32_t fx = 0u;          // the number of that name, see tc_events.h
    bool flames = false;       // and not only smoke or the dust of the fall
    Mat4 at = Mat4::identity();
    uint16_t when = 0xFFFFu;   // it burns if bit n is set, n = 0..15 is thrown once for every piece
};

struct VehicleWreckPiece {     // flies off as a body of its own when the vehicle blows up
    int32_t mesh_id = -1;      // index into LoadedLevel::meshes
    Mat4 at = Mat4::identity();      // in body space
    AABB box;                  // of the mesh
    std::vector<Vec3> corners; // the mesh's outermost points, what it rests on
    float mass = 1000.0f;      // kg
    float push[2] = { 0.0f, 0.0f };         // N s, from..to
    float up_deg[2] = { 45.0f, 85.0f };     // direction of the push above the horizon
    float side_deg[2] = { -180.0f, 180.0f };// and around, 0 = forward
    float spin_damping = 0.05f;
    float friction = 0.5f;
    float bounce = 0.4f;
    float life_s = 60.0f;
    Vec3 velocity{};           // debris: how it leaves the piece it belongs to, m/s in body space
    bool debris = false;       // small stuff that never gets in anybody's way
    std::vector<VehicleFire> fires;
};

struct VehicleLosePart {       // a door, a wheel, a side skirt: gone once its own health is used up
    uint16_t bone = 0u;        // of the body mesh and what was split off it
    int16_t piece = -1;        // index into VehicleDamageDef::pieces: what flies off then, -1 for nothing
    float health = 100.0f;     // on the scale of VehicleDamageDef::max_health
    Vec3 at{};                 // middle of the part in body space
    float reach = 0.5f;        // m
    uint32_t pylons = 0u;      // what hangs there goes with it: bits of VehicleHardpoint::pylon_index
    std::array<uint16_t, 8> also{ kNoBone, kNoBone, kNoBone, kNoBone, kNoBone, kNoBone, kNoBone, kNoBone }; // and flaps, slats and rails
    static constexpr uint16_t kNoBone = 0xFFFFu;
    bool has(uint32_t b) const { return b == bone || std::find(also.begin(), also.end(), b) != also.end(); }
};

struct VehicleDamageDef {
    std::string name;
    bool from_tc = false;
    float max_health = 1000.0f;       // every other health number is on this scale
    float disabled_at = 500.0f;       // below it the vehicle limps, burns and loses health by itself
    float low_at = 50.0f;
    float regen_delay_s = 12.0f, regen_per_s = 30.0f;
    float decay_delay_s = 5.0f, decay_per_s = 18.0f;
    float burst_from = 0.0f;          // a last hit of this size blows it up on the spot, on the ground any hit does
    float burn_out_s = 0.0f;          // after a smaller one aircraft fall burning for so long before they blow up
    float blast_damage = 100.0f;      // on the scale of a soldier's 100 health
    float blast_inner = 2.0f, blast_radius = 10.0f, blast_impulse = 200.0f;
    std::string explosion;            // TC's effect
    std::string dying_effect;         // while it burns out
    Vec3 dying_at{};
    std::array<std::vector<VehicleFire>, 3> stage; // below 85 %, when disabled, below 25 %
    std::vector<VehicleWreckPiece> pieces;
    std::vector<VehicleLosePart> parts;            // at most 64

    bool breaks_up() const { return !pieces.empty(); }
};

// What stands for vehicles that TC knows nothing about
enum class VehicleBuild : uint8_t { Tank, Armored, Light, Boat, Heli, Jet };
inline VehicleDamageDef DefaultVehicleDamage(VehicleBuild b) {
    VehicleDamageDef d;
    const auto set = [&](float health, float disabled, float burn, float impulse) {
        d.max_health = health; d.disabled_at = disabled; d.burn_out_s = burn; d.blast_impulse = impulse;
        d.burst_from = burn > 0.0f ? 300.0f : 0.0f;
    };
    if (b == VehicleBuild::Armored) set(1000.0f, 600.0f, 0.0f, 150.0f);
    if (b == VehicleBuild::Light) set(900.0f, 500.0f, 0.0f, 150.0f);
    if (b == VehicleBuild::Boat) set(350.0f, 100.0f, 0.0f, 150.0f);
    if (b == VehicleBuild::Heli) set(500.0f, 170.0f, 2.75f, 200.0f);
    if (b == VehicleBuild::Jet) { set(500.0f, 170.0f, 3.5f, 200.0f); d.blast_radius = 15.0f; }
    if (b == VehicleBuild::Heli || b == VehicleBuild::Jet) { d.regen_per_s = 14.0f; d.decay_delay_s = 7.0f; d.decay_per_s = 7.0f; }
    return d;
}

constexpr float kVehicleHighAt = 0.85f;     // share of the health below which the first smoke shows
constexpr float kVehicleCriticalAt = 0.25f;

} // namespace turncoat
