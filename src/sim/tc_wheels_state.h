#pragma once
// What the simulation keeps of every vehicle when TC's rules are played on a map of TC2 (tc_wheels.inl).

#include "../core/tc_wheels.h"
#include "tc_state.h"
#include "player_and_vehicles.h"
#include "vehicle_wrecks.h"

#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

// "Vehicle n" where otherwise a soldier or a TcThing is named
inline constexpr uint32_t kWheelMark = 0x80000000u;
inline constexpr uint32_t WheelNo(uint32_t v) { return kWheelMark | v; }
inline constexpr bool IsWheelNo(uint32_t id) { return (id & 0xFFFF0000u) == kWheelMark; }
inline constexpr uint32_t kNoWheel = 0xFFFFFFFFu;
inline constexpr uint8_t kRanOver = 0x80u;     // TcArm::id of a vehicle: not by its guns

struct TcWheelGunState {
    int32_t rounds = 0;
    float reload = 0.0f;       // s left
    float heat = 0.0f;         // 1: too hot
    float wait = 0.0f;         // s until the next round
    float spread = 0.0f;       // degrees
    bool jammed = false;
    bool other = false;        // which of the two barrels is next
};

struct TcWheelSeatState {
    uint32_t who = kTcNobody;
    float since = 0.0f;        // s aboard
    uint8_t gun = 0xFFu;       // of TcWheelSpec::guns, which one is in use
    float yaw = 0.0f, pitch = 0.0f; // where it points
    // A bot
    uint32_t target = kTcNobody; // a soldier, or WheelNo
    float look = 0.0f;         // s until it looks around again
    float seen = 0.0f;         // s it has had the target in view,
    float unseen = 0.0f;       // or has not
    float off_x = 0.0f, off_y = 0.0f; // how far off the aim is (radians)
    float burst = 0.0f, pause = 0.0f;
    float bails = -1.0f;       // s until it gets out
};

enum class TcWheelPlan : uint8_t { Waits, Goes, Holds, Fights, BacksOff, Unhooks, Flies };

struct TcWheel {
    const TcWheelSpec* spec = nullptr;
    uint8_t no = 0u;           // of TcWheelData::specs, for TcArm::id
    int32_t home_team = 0;
    std::array<TcWheelSeatState, 8> seat{};
    uint8_t seats = 0u;        // how many it has
    std::vector<TcWheelGunState> gun;
    SolidBox box{};            // around the hull, as of this tick
    float reach = 0.0f;        // no part of it is further from the middle of the box
    Mat4 move{};               // from the places of TC's model to those of the mesh as it is drawn
    bool moved = false;        // whether there is such a difference

    // Who hurt it
    struct Wound { uint32_t by = kTcNobody; float harm = 0.0f, age = 99.0f; };
    std::array<Wound, 4> wounds{};
    uint32_t by = kTcNobody;
    uint8_t by_team = 0u;
    TcArm by_arm{};
    Vec3 by_from{};
    float since_hurt = 99.0f;
    bool was_disabled = false;
    float mended = 0.0f;       // health a repair tool has given it back since points were given for that

    // Where the driver goes
    TcWheelPlan plan = TcWheelPlan::Waits;
    int32_t goal = -1;         // of VehicleRoads
    int32_t flag = -1;
    float plan_s = 0.0f;       // for so long already
    float patrol = 0.0f;       // it drives back for so long, as no other flag needs it
    float think = 0.0f;
    float speed = 0.0f;        // forwards, m/s
    float throttle = 0.0f;
    float tries = 0.0f;        // s it has wanted to move and has not
    uint8_t stuck = 0u;        // how often in a row
    float turn_to = 0.0f;
    float bias = 0.0f;         // to one side of the street
    Vec3 ahead{};
    bool has_way = false;
    Vec3 anchor{};             // where it was when it last got anywhere
    float still = 0.0f, longest = 0.0f; // s it has stood in one place with a driver, and the most of it
    float alone = 0.0f;        // s without anybody, away from its place
    float called = 0.0f;       // s until somebody else is called to it
    std::array<uint32_t, 3> coming{ kTcNobody, kTcNobody, kTcNobody }; // bots on their way to it
    float decoy = 0.0f;        // s in which no missile finds it
    float locked = 0.0f;       // s since something has locked on to it, counts down
    float painted = 0.0f;      // s a laser is still on it
    uint32_t painted_by = kTcNobody;
    float since_mended = 99.0f;
    float wet = 0.0f;          // s under water
    float airborne = 0.0f;     // s since taking off
    int32_t at_flag = -1;      // it is there for whoever holds that one
    int32_t stage = -1;        // of Rush: only while that one is fought for
    int32_t home = -1;         // of VehicleRoads: its place, -1 = the one of its side
    uint32_t most = 0u;        // so many of its kind are out at the same time, 0 = as many as there are places
    float first = 0.0f;        // s until the first one stands there
    float back_min = 0.0f, back_max = 0.0f; // s until there is a new one
    bool absent = false;       // nobody holds the flag, or that side has none here
};

// One vehicle as it leaves the factory: what one side gets at a place
struct TcWheelMake {
    VehicleEntity entity;
    const TcWheelSpec* spec = nullptr;
    uint8_t no = 0u;
    Mat4 move{};
    bool moved = false;
    bool there = false;
};

// The hands of a person in a vehicle: what is held down, and what a missile has in its sight
struct TcWheelHands {
    bool fire = false, second = false, counter = false;
    uint8_t other = 0xFFu;     // the weapon the second button fires
    float since = 0.0f;        // s since the weapon was changed
    float zoom01 = 0.0f;
    uint32_t lock = 0u;        // WheelNo, 0 = nothing
    float on_it = 0.0f, lost = 0.0f; // s
};

// Where a soldier sits
struct TcAboard { uint32_t wheel = kNoWheel; uint8_t seat = 0u; };

} // namespace turncoat::sim
