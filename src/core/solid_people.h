#pragma once

// People are solid: nobody walks through anybody. This is the side of a person who is played, in the simulation and in the
// prediction of a joined client. How the bots keep apart, and who appears where, is in sim/solid_people.inl.

#include "types.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace turncoat {

constexpr float kPersonRadius = 0.35f;      // m, TC's PhysicalRadius of a soldier: the same for friend and foe
constexpr float kOverPerson = 0.35f;        // m: whoever lies is no higher than a step, others walk over them
constexpr float kPartSpeed = 2.5f;          // m/s: people who are inside each other all the same come apart like this
constexpr float kTightApart = 0.42f;        // m between two who turn their shoulders to get past each other

// How far two people keep apart when one of them has got no further for `stuck_s` seconds because of the other
inline float PeopleApart(float apart, float stuck_s) {
    if (stuck_s <= 0.6f) return apart;
    const float tight = std::min(kTightApart, apart);
    if (stuck_s <= 1.4f) return apart + (tight - apart) * (stuck_s - 0.6f) / 0.8f;
    return std::max(0.25f, tight - (stuck_s - 1.4f) * 0.065f);
}

struct PeopleAround {
    struct One {
        Vec3 feet{};
        float height = 1.8f;
        bool mate = false;
    };
    std::vector<One> list;
    float apart = 2.0f * kPersonRadius;
    float stuck_s = 0.0f;                   // how long people have been in the way

    static bool Level(const One& o, float y, float height) {
        return y + height > o.feet.y + 0.05f && y + kOverPerson < o.feet.y + o.height;
    }
    // Before a step along `way` (nothing: nowhere), of which `gone` m/s were made last time: somebody who does not get out of the
    // way keeps one waiting only for a moment, then one squeezes past, comrades at least.
    void Press(const Vec3& at, const Vec3& way, float gone, float dt) {
        float closest = 99.0f;
        for (const One& o : list) {
            const float dx = o.feet.x - at.x, dz = o.feet.z - at.z;
            if (o.height > kOverPerson && dx * way.x + dz * way.z > 0.0f) closest = std::min(closest, std::sqrt(dx * dx + dz * dz));
        }
        stuck_s = closest < apart + 0.06f && gone < 0.8f ? std::min(4.0f, stuck_s + dt) : std::max(0.0f, stuck_s - 1.5f * dt);
    }

    // How close to them a step from `was` may end: never closer than it began, and a little further away if that was too close.
    float Least(const One& o, const Vec3& was, float dt) const {
        const float before = std::hypot(was.x - o.feet.x, was.z - o.feet.z);
        return std::min(o.mate ? PeopleApart(apart, stuck_s) : apart, before + kPartSpeed * dt);
    }

    // Takes the step from `was` to `pos` around whoever is in the way. `vel` loses what would lead into them.
    void Slide(const Vec3& was, float height, float dt, Vec3& pos, Vec3& vel) const {
        for (int round = 0; round < 4; ++round) {
            bool clear = true;
            for (const One& o : list) {
                if (!Level(o, pos.y, height)) continue;
                const float least = Least(o, was, dt);
                Vec3 away{ pos.x - o.feet.x, 0.0f, pos.z - o.feet.z };
                float d = std::sqrt(away.x * away.x + away.z * away.z);
                if (d >= least - 1e-4f) continue;
                clear = false;
                if (d < 1e-3f) {
                    away = { was.x - o.feet.x, 0.0f, was.z - o.feet.z };
                    d = std::sqrt(away.x * away.x + away.z * away.z);
                    if (d < 1e-3f) { away = { 1.0f, 0.0f, 0.0f }; d = 1.0f; }
                }
                away.x /= d;
                away.z /= d;
                pos.x = o.feet.x + away.x * least;
                pos.z = o.feet.z + away.z * least;
                const float into = vel.x * away.x + vel.z * away.z;
                if (into < 0.0f) {
                    vel.x -= away.x * into;
                    vel.z -= away.z * into;
                }
            }
            if (clear) return;
        }
    }

    // Whether the step still ends in somebody: between two of them, or between one and a wall
    bool Blocks(const Vec3& was, float height, float dt, const Vec3& pos) const {
        for (const One& o : list) {
            if (Level(o, pos.y, height) && std::hypot(pos.x - o.feet.x, pos.z - o.feet.z) < Least(o, was, dt) - 0.02f) return true;
        }
        return false;
    }
};

} // namespace turncoat
