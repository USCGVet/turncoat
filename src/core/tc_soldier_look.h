#pragma once

// Matches by TC's rules in which several people play. RenderFrameData::soldiers says where everybody is and how they move; here
// is what else others see of them: what exactly they hold, and since when they do what with it. A server tells it to everybody,
// and their own computers work out the pictures from it just as at home (sim/tc_followed.inl).

#include "tc_held_item.h"
#include "math.h"

#include <cmath>
#include <cstdint>

namespace turncoat {

// The way over something, and what stands there as seen from where it begins (m). The animation is fitted to these numbers on
// every computer (sim/tc_climbs.inl), so they are rounded as they travel before anybody uses them.
struct ClimbLook {
    enum class Way : uint8_t { None = 0, Low, High, Up }; // jumped over; the hand on the edge, the legs swung over; climbed onto
    static constexpr float kPlace = 1.0f / 64.0f, kStep = 0.01f, kTurn = 6.28318531f / 1024.0f;
    Way way = Way::None;
    Vec3 from{};                                // the feet
    float yaw = 0.0f;                           // which way it goes
    float whole = 0.0f;                         // s
    float edge = 0.0f, far_edge = 0.0f, top = 0.0f; // where it begins and ends, how high it is
    float along = 0.0f, end = 0.0f;             // where the feet come down: how far, how high
    uint8_t aside = 0u;                         // where the left hand finds something to lie on: 0 nowhere, 3 as far out as it likes to be,
    float hand = 0.0f;                          // and how high that is

    void Round() {
        const auto to = [](float& v, float step, float least, float most) { v = std::round(clamp_val(v / step, least, most)) * step; };
        to(from.x, kPlace, -131071.0f, 131071.0f);
        to(from.y, kPlace, -32767.0f, 32767.0f);
        to(from.z, kPlace, -131071.0f, 131071.0f);
        to(yaw, kTurn, -512.0f, 511.0f);
        to(whole, kStep, 1.0f, 127.0f);
        to(edge, kStep, 0.0f, 511.0f);
        to(far_edge, kStep, 0.0f, 511.0f);
        to(top, kStep, -255.0f, 255.0f);
        to(along, kStep, 0.0f, 511.0f);
        to(end, kStep, -255.0f, 255.0f);
        to(hand, kStep, -255.0f, 255.0f);
    }
    bool operator==(const ClimbLook& o) const {
        return way == o.way && from.x == o.from.x && from.y == o.from.y && from.z == o.from.z && yaw == o.yaw && whole == o.whole && edge == o.edge &&
               far_edge == o.far_edge && top == o.top && along == o.along && end == o.end && aside == o.aside && hand == o.hand;
    }
};

struct SoldierLook {
    enum class Does : uint8_t {
        Nothing = 0,
        Reloads,        // `lasts`: until the gun is loaded
        Throws,         // a grenade
        PutsDown,       // or throws what is in their hands
        Helps,          // with the paddles of a defibrillator
        Stabs,
        Scene,          // of a takedown. `which`: whose part it is (TcSoldier::act), `lasts`: since they were let out of it, 0 = they are not
        Rises,          // has been helped up. `which`: 1 from their back, 2 from their stomach
        Mortar,         // fires one; `since`: the last shell
        Falls,          // and lies there. `which`: 1 + the number of TC's death, 0 = none of them, `lasts`: when physics takes over
        Climbs,         // over something: `climb`
        Count
    };
    HeldItemKey item{};         // in their hands,
    bool gone = false;          // or it has just left them. The gun of a fallen one lies by itself
    bool flies = false;         // off the ground: jumps
    Does does = Does::Nothing;
    uint8_t which = 0u;
    float since = 0.0f;         // s
    float lasts = 0.0f;         // s
    ClimbLook climb{};
    float hit = -1.0f;          // s since a hit they still react to, below 0: none
    uint8_t hit_side = 0u;      // it came from the front, back, left, right
    uint8_t hit_row = 0u;       // 0..3: they still reacted to that many before it
    bool bipod = false;         // the gun stands on its legs
    // These go with their place (NetSoldier16)
    float pitch = 0.0f;         // where they look, also while they shoot or stab
    float way = 0.0f;           // rad: which way they move, seen from where they look; to the right is above 0
    float pace = 0.0f;          // m/s
};

// A gun that has fallen out of somebody's hands
struct LyingGun {
    uint32_t id = 0u;           // the same in every picture
    HeldItemKey item{};
    Vec3 pos{};
    Quat rot{};
    float left = 0.0f;          // s until it is taken away
};

} // namespace turncoat
