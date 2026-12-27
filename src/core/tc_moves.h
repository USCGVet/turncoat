#pragma once

// Objects of a TC level that move by themselves: doors that slide open when somebody comes near. TC calls such a movement
// a sequence. It holds curves for the place and the turn of its objects, and an area that starts it when somebody walks in.

#include "math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace turncoat {

// A place of a level where something happens to whoever stands in it
struct LevelArea {
    std::vector<Vec2> outline; // x, z
    float y0 = 0.0f, y1 = 0.0f;

    bool Contains(float x, float z) const {
        bool in = false;
        for (size_t i = 0u, j = outline.size() - 1u; i < outline.size(); j = i++) {
            const Vec2 &a = outline[i], &b = outline[j];
            if ((a.y > z) != (b.y > z) && x < (b.x - a.x) * (z - a.y) / (b.y - a.y) + a.x) in = !in;
        }
        return in;
    }
    // Somebody `height` tall whose feet are at p. TC draws its boxes down to the floor, within a finger's breadth.
    bool Holds(const Vec3& p, float height) const { return p.y < y1 && p.y + height > y0 && Contains(p.x, p.z); }
};

// A fire: hurts whoever stands in it
struct LevelHurt {
    LevelArea area;
    float per_s = 0.0f;    // damage
    uint8_t modes = 0xFFu; // kModeBit... it belongs to
};

// A bank of thick smoke around a big fire. Nobody outside can make out who stands in it, but from inside one sees out well.
struct LevelSmoke {
    static constexpr float kBelow = 1.0f; // the floor is not level

    Vec3 pos{};            // the middle, on the floor
    float radius = 0.0f, height = 0.0f;
    uint8_t modes = 0xFFu; // kModeBit... it belongs to

    bool Holds(const Vec3& p) const {
        const float dx = p.x - pos.x, dz = p.z - pos.z;
        return p.y > pos.y - kBelow && p.y < pos.y + height && dx * dx + dz * dz < radius * radius;
    }
    // How much of the way from a to b leads through it (m)
    float Crossing(const Vec3& a, const Vec3& b) const {
        const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z, ox = a.x - pos.x, oz = a.z - pos.z;
        const float along = dx * dx + dz * dz, half = ox * dx + oz * dz, out = ox * ox + oz * oz - radius * radius;
        const float lo = pos.y - kBelow, hi = pos.y + height;
        float t0 = 0.0f, t1 = 1.0f;
        if (along > 1e-6f) {
            const float root = half * half - along * out;
            if (root <= 0.0f) return 0.0f;
            t0 = std::max(t0, (-half - std::sqrt(root)) / along);
            t1 = std::min(t1, (-half + std::sqrt(root)) / along);
        } else if (out > 0.0f) return 0.0f;
        if (std::fabs(dy) > 1e-4f) {
            const float u = (lo - a.y) / dy, v = (hi - a.y) / dy;
            t0 = std::max(t0, std::min(u, v));
            t1 = std::min(t1, std::max(u, v));
        } else if (a.y < lo || a.y > hi) return 0.0f;
        return t1 > t0 ? (t1 - t0) * std::sqrt(along + dy * dy) : 0.0f;
    }
};

// Keys with a slope on either side, joined by cubic curves; before the first and after the last the value stays
struct MoveCurve {
    struct Key {
        float time = 0.0f;  // s
        float value = 0.0f;
        float in = 0.0f, out = 0.0f; // per second
        bool hold = false;           // keeps its value up to the next key
    };
    std::vector<Key> keys;

    float At(float t) const {
        if (keys.empty()) return 0.0f;
        if (t <= keys.front().time) return first_value();
        size_t k = keys.size() - 1u;
        while (k > 0u && keys[k].time > t) --k;
        const Key& a = keys[k];
        if (k + 1u == keys.size() || a.hold) return a.value;
        const Key& b = keys[k + 1u];
        const float d = b.time - a.time, s = (t - a.time) / d, s2 = s * s, s3 = s2 * s;
        return a.value * (2.0f * s3 - 3.0f * s2 + 1.0f) + a.out * d * (s3 - 2.0f * s2 + s) +
               b.value * (3.0f * s2 - 2.0f * s3) + b.in * d * (s3 - s2);
    }

private:
    float first_value() const { // the last of several keys at the same moment counts
        size_t k = 0u;
        while (k + 1u < keys.size() && keys[k + 1u].time <= keys.front().time) ++k;
        return keys[k].value;
    }
};

// The same place or movement with x pointing the other way, as it does in TC
inline Mat4 OtherHanded(Mat4 m) {
    for (int i = 1; i < 4; ++i) { m.m[0][i] = -m.m[0][i]; m.m[i][0] = -m.m[i][0]; }
    return m;
}

// What six curves do to something: shift (m) and turn (degrees) along and about TC's x, y and z
inline Mat4 MovedBy(const std::array<MoveCurve, 6>& parts, float t) {
    const Mat4 turn = Mat4::rotation_x(deg_to_rad(parts[3].At(t))) * Mat4::rotation_y(deg_to_rad(parts[4].At(t))) *
                      Mat4::rotation_z(deg_to_rad(parts[5].At(t)));
    return OtherHanded(turn * Mat4::translation({ parts[0].At(t), parts[1].At(t), parts[2].At(t) }));
}

struct LevelMove {
    uint32_t placement = 0u;        // index into LoadedLevel::static_placements
    Mat4 frame = Mat4::identity();  // of the object the placement belongs to
    std::array<MoveCurve, 6> parts; // see MovedBy, along and about the x, y and z of that object
    Mat4 lift = Mat4::identity();   // takes the object off its place, for curves that tell the whole place and not a shift from it

    // Where every point of the object goes, in the space of the level: StaticPlacement::transform * At(t) is where it stands
    Mat4 At(float t) const { return frame.inverse() * lift * MovedBy(parts, t) * frame; }
};

struct LevelSequence {
    float length = 0.0f;           // s
    bool looping = false;
    bool auto_start = false;       // runs from the beginning of the round
    bool returns = false;          // starts over when somebody comes again; otherwise it moves once and that is it
    bool again = false;            // whoever still stands there when it is over starts it again
    bool scenery = false;          // what it moves is only there to be looked at
    uint8_t modes = 0xFFu;         // kModeBit... it belongs to
    std::vector<LevelMove> moves;
    std::vector<LevelArea> starts; // whoever steps into one of these starts it

    // How far it has got when what it moves is out of the way: doors are open halfway through
    float OpenAt() const { return 0.5f * length; }

    // Calls fn(time) often enough to know everywhere its objects get to
    template <typename Fn>
    void EachMoment(Fn&& fn) const {
        const int n = std::max(1, static_cast<int>(std::ceil(length / 0.05f)));
        for (int k = 0; k <= n; ++k) fn(length * static_cast<float>(k) / static_cast<float>(n));
    }
};

// A lift between two floors. Its sequence is one whole round: the doors below open and shut, it goes up, the doors above open
// and shut, and it goes down again. Whoever runs the match decides at which moment of it the lift is.
struct LevelLift {
    struct Stop { // all in the space of `frame`
        float left = 0.0f, right = 0.0f; // the doorway
        float out = 0.0f;                // where one stands in front of the wall with the doors (z)
        Vec3 buttons{};                  // beside it
    };
    uint32_t sequence = 0u;        // index into LoadedLevel::sequences
    uint32_t cabin = 0u;           // index into LoadedLevel::static_placements
    float open_s = 1.0f;           // the doors take so long to open and as long to shut,
    float ride_s = 4.0f;           // and the cabin from floor to floor
    Mat4 frame = Mat4::identity(); // the middle of the cabin's front edge, on the lower floor: y up, z out through its doors
    float half_width = 1.0f, depth = 2.0f, height = 2.5f, rise = 3.0f;
    Stop stops[2];                 // below, above

    float Round() const { return 4.0f * open_s + 2.0f * ride_s; }
    float ArrivesAt(int stop) const { return stop == 0 ? 0.0f : 2.0f * open_s + ride_s; } // its doors are shut and start to open
    float StandsOpen(int stop) const { return ArrivesAt(stop) + open_s; }
    float LeavesAt(int stop) const { return ArrivesAt(stop) + 2.0f * open_s; }            // its doors are shut again
};

// An escalator: an endless row of steps, which takes along whatever is on it. The steps come out level from under the floor at
// one end, change height one after the other and go level under the floor at the other end.
struct LevelBelt {
    Mat4 frame = Mat4::identity(); // the middle of its lower end: y up, z along it and uphill
    float half_width = 1.0f;
    float step = 0.5f, step_s = 1.0f; // how long a step is (m), and how soon it is where the next one was
    uint32_t count = 1u;           // steps that stand out of the lower floor; the last is level with the upper floor
    float first = 0.5f;            // where the lowest of them begins
    float low = 0.0f, lowest = 0.3f, up = 0.3f, high = 5.0f; // y of the level ones below, of the lowest that stands out, from each to the next, of the level ones above
    float foot = 0.0f, head = 1.0f; // where the slope begins and ends that feet and bullets meet
    bool down = false;             // which way it runs
    uint32_t sequence = 0u;        // index into LoadedLevel::sequences; it lasts step_s

    float Length() const { return first + step * static_cast<float>(count); }
    float Speed() const { return (down ? -step : step) / step_s; } // m/s along z
    float SlopeAt(float z) const { return lerp(low, high, saturate((z - foot) / (head - foot))); }

    // Step number n in its place, and how steeply (m per step) they go up there
    float StandsAt(int n) const { return n < 0 ? low : (n + 1 >= static_cast<int>(count) ? high : lowest + up * static_cast<float>(n)); }
    float RisesAt(int n) const { return n < 0 || n + 1 >= static_cast<int>(count) ? 0.0f : up; }
    // The top of the step that lies at z when the sequence has got to t
    float TopAt(float z, float t) const {
        const float gone = down ? 1.0f - t / step_s : t / step_s;
        const float n = std::floor((z - first) / step - gone), s = saturate(gone), s2 = s * s, s3 = s2 * s;
        const int k = static_cast<int>(n);
        return StandsAt(k) * (2.0f * s3 - 3.0f * s2 + 1.0f) + RisesAt(k) * (s3 - 2.0f * s2 + s) + StandsAt(k + 1) * (3.0f * s2 - 2.0f * s3) +
               RisesAt(k + 1) * (s3 - s2);
    }
};

// The objects that the sequences of a level move, and where they stand. The simulation has one of these, and so has whoever
// draws the level or plays along on another machine: all they have to be told is how far each sequence has got.
// An object that no sequence moves but something that happened to it, and where it stands now
struct MovedObject {
    uint32_t placement = 0u;
    Mat4 now = Mat4::identity();
};

struct LevelMovers {
    static constexpr size_t kPut = SIZE_MAX; // Object::sequence of those
    struct Object {
        LevelMove how;
        size_t sequence = 0u;
        bool loops = false;
        float time = -1.0f;
        Mat4 rest = Mat4::identity();   // where the level put it
        Mat4 by = Mat4::identity();     // LevelMove::At where it stands
        Mat4 now = Mat4::identity();    // rest * by
        Mat4 before = Mat4::identity(); // at the last call of Apply
    };
    std::vector<Object> objects;

    // `place(placement)` is where the level put it. Without `scenery`: only what somebody can bump into
    template <typename Fn>
    void Reset(const std::vector<LevelSequence>& sequences, bool scenery, Fn&& place) {
        objects.clear();
        for (size_t s = 0u; s < sequences.size(); ++s) {
            if (sequences[s].scenery && !scenery) continue;
            for (const LevelMove& m : sequences[s].moves) {
                Object o;
                o.how = m;
                o.sequence = s;
                o.loops = sequences[s].looping;
                o.rest = o.now = o.before = place(m.placement);
                objects.push_back(std::move(o));
            }
        }
    }

    void Stand(uint32_t placement, const Mat4& rest) {
        Object o;
        o.how.placement = placement;
        o.sequence = kPut;
        o.rest = o.now = o.before = rest;
        objects.push_back(std::move(o));
    }

    // Once per picture or tick. `times`: how far each sequence has got (s), below 0 = its objects are where the level put them.
    // `put`: those of the objects without a sequence that are somewhere else.
    // `moved(object)` is called for every object that stands somewhere else than the last time.
    template <typename Fn>
    void Apply(const std::vector<float>& times, Fn&& moved, const std::vector<MovedObject>& put = {}) {
        for (Object& o : objects) {
            o.before = o.now;
            if (o.sequence == kPut) {
                const auto at = std::find_if(put.begin(), put.end(), [&](const MovedObject& m) { return m.placement == o.how.placement; });
                o.now = at == put.end() ? o.rest : at->now;
                if (std::memcmp(&o.now, &o.before, sizeof(Mat4)) != 0) moved(o);
                continue;
            }
            const float t = o.sequence < times.size() ? times[o.sequence] : -1.0f;
            if (t == o.time) continue;
            if (o.loops && t < o.time) o.before = o.rest * o.how.At(0.0f); // it has not jumped back, that was the one before
            o.time = t;
            o.by = t < 0.0f ? Mat4::identity() : o.how.At(t);
            o.now = t < 0.0f ? o.rest : o.rest * o.by;
            if (o.loops || std::memcmp(&o.now, &o.before, sizeof(Mat4)) != 0) moved(o);
        }
    }
};

} // namespace turncoat
