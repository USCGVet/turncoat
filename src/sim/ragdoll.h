#pragma once

// What becomes of the body of a soldier.
//
// Turncoat starts one of its death animations and then lets physics take over: 15 rigid
// parts hang on the bones of the skeleton, held together by 14 joints that each bend only as far as a body does. The
// parts, their weights, the joint limits and the animations come from the player's own TC files (assets::RagdollDef and
// the soldier animation bank). This file moves the parts, with position based dynamics in many small steps.
//
// Everything here runs in the right-handed space of the skeleton, which is our left-handed world with x negated.

#include "../core/tc_ant_types.h"
#include "../core/math.h"
#include "../core/types.h"
#include "static_collider.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

namespace rag {

inline Vec3 mirror(const Vec3& v) { return { -v.x, v.y, v.z }; } // world <-> ragdoll space

inline Vec3 rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{ q.x, q.y, q.z };
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

inline Quat inverse(const Quat& q) { return { -q.x, -q.y, -q.z, q.w }; }

// q turned a little further by the rotation vector r (radians, world axes)
inline Quat turned(const Quat& q, const Vec3& r) {
    const Quat d = Quat{ r.x * 0.5f, r.y * 0.5f, r.z * 0.5f, 0.0f } * q;
    return Quat{ q.x + d.x, q.y + d.y, q.z + d.z, q.w + d.w }.normalized();
}

// The rotation vector that takes `from` to `to` the short way round
inline Vec3 turn_between(const Quat& from, const Quat& to) {
    Quat d = to * inverse(from);
    if (d.w < 0.0f) d = { -d.x, -d.y, -d.z, -d.w };
    const Vec3 v{ d.x, d.y, d.z };
    const float s = length(v);
    return (s < 1e-6f) ? v * 2.0f : v * (2.0f * std::atan2(s, d.w) / s);
}

// The rotation part of a matrix whose rows are the turned axes
inline Quat quat_of(const Mat4& m) {
    const Vec3 x = normalize({ m.m[0][0], m.m[0][1], m.m[0][2] }, { 1.0f, 0.0f, 0.0f });
    Vec3 y{ m.m[1][0], m.m[1][1], m.m[1][2] };
    y = normalize(y - x * dot(x, y), { 0.0f, 1.0f, 0.0f });
    const Vec3 z = cross(x, y);
    const float tr = x.x + y.y + z.z;
    Quat q;
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q = { (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s };
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        q = { 0.25f * s, (x.y + y.x) / s, (z.x + x.z) / s, (y.z - z.y) / s };
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        q = { (x.y + y.x) / s, 0.25f * s, (y.z + z.y) / s, (z.x - x.z) / s };
    } else {
        const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
        q = { (z.x + x.z) / s, (y.z + z.y) / s, 0.25f * s, (x.y - y.x) / s };
    }
    return q.normalized();
}

inline Mat4 matrix_of(const Quat& q, const Vec3& at) {
    Mat4 m = q.to_mat4();
    m.m[3][0] = at.x;
    m.m[3][1] = at.y;
    m.m[3][2] = at.z;
    return m;
}

constexpr float kPaceDown = 3.0f; // m/s along the ground: how fast bodies go down stairs ...
constexpr float kSpeedsUp = 1.7f; // m/s2: ... and how soon

// Stairs, escalators and ramps take a limp body along to the next floor. `at`: where it lies, `down`: the way there (level,
// unit length), both in the world; `going`: it is on its way already, so the last step counts as well. Returns how steep it
// goes (m per m), 0 where the body stays.
inline float way_down(const StaticCollider& solid, const TerrainData& terrain, const Vec3& at, Vec3& down, bool going = false) {
    constexpr float kHalf = 0.45f, kUp = 0.45f;
    constexpr float kRamp = 0.42f;   // gentler than that only steps make a body go down
    constexpr float kFlight = 0.55f; // m: what is lower than that all in all is a kerb
    float soil = 0.0f;
    const float y = solid.SampleSupportHeight(terrain, at.x, at.z, at.y, kUp, &soil);
    if (std::fabs(y - soil) < 0.08f) return 0.0f; // grass and earth hold it
    const auto floor_at = [&](const Vec3& way, float s, float from) {
        return solid.SampleSupportHeight(terrain, at.x + way.x * s, at.z + way.z * s, from, kUp);
    };
    const auto compass = [](size_t k) {
        const float a = static_cast<float>(k & 7u) * 0.25f * kPi;
        return Vec3{ std::sin(a), 0.0f, std::cos(a) };
    };
    float drop[8] = {};
    size_t best = 0u;
    for (size_t k = 0u; k < 8u; ++k) {
        const Vec3 way = compass(k);
        const float close_by = floor_at(way, kHalf, y);
        if (y - close_by < 0.03f || y - close_by > 0.7f) continue;
        const float all = y - floor_at(way, 2.0f * kHalf, close_by);
        if (all < 0.18f || all > 1.3f || y - close_by < 0.2f * all || y - close_by > 0.85f * all) continue; // an edge, not a way down
        drop[k] = all;
        if (all > drop[best]) best = k;
    }
    if (drop[best] <= 0.0f) return 0.0f;
    down = compass(best + 7u) * drop[(best + 7u) & 7u] + compass(best) * drop[best] + compass(best + 1u) * drop[(best + 1u) & 7u];
    down = normalize(down, compass(best));
    const float steep = drop[best] / (2.0f * kHalf);
    if (!going) {
        float low = y, high = y;
        for (const float s : { 0.45f, 0.9f, 1.35f, 1.8f }) low = std::min(low, floor_at(down, s, low));
        for (const float s : { 0.45f, 0.9f }) high = std::max(high, floor_at(down, -s, high));
        if (high - low < kFlight) return 0.0f;
    }
    if (steep >= kRamp) return steep;
    uint32_t treads = 0u, risers = 0u, others = 0u;
    float was = y;
    for (uint32_t k = 1u; k <= 8u; ++k) {
        const float now = floor_at(down, 0.12f * static_cast<float>(k), was), d = was - now;
        was = now;
        if (std::fabs(d) < 0.015f) ++treads;
        else if (d > 0.08f && d < 0.30f) ++risers;
        else ++others;
    }
    return (treads >= 2u && risers >= 2u && others <= 1u) ? steep : 0.0f;
}

} // namespace rag

// What a ragdoll can bump into
struct RagdollWorld {
    const StaticCollider* collider = nullptr;
    const TerrainData* terrain = nullptr;
    bool slides = false; // bodies go down stairs and escalators
};

// How an explosion sends a body off (ragdoll space)
struct RagdollThrow {
    Vec3 velocity{};      // of the whole body
    Vec3 spin{};          // about its centre, rad/s
    Vec3 blast{};         // where the explosion was
    float uneven = 0.0f;  // m/s: how much harder it hits the limbs next to it than the far side
};

class Ragdoll {
public:
    struct Part {
        Vec3 pos{};  // centre of mass
        Quat rot{};  // the bone's axes
        Vec3 vel{};
        Vec3 spin{};
    };
    struct Scratch {
        NearbySolids solids;
    };

    static constexpr float kStep = 1.0f / 360.0f;

    bool Active() const { return !parts_.empty(); }
    bool Asleep() const { return asleep_; }
    float Age() const { return age_; }
    void Clear() { parts_.clear(); balls_.clear(); contacts_.clear(); }
    // What it lies on takes it along
    Vec3 Middle() const { return parts_.empty() ? Vec3{} : rag::mirror(parts_[0].pos); } // in the world
    void Carry(const Vec3& by) {
        for (Part& p : parts_) p.pos += by;
        for (Part& p : before_) p.pos += by;
        contacts_.clear();
    }

    // Puts every part on its bone. `bones` holds the matrices of def.parts[i].bone in ragdoll space.
    void Place(const assets::RagdollDef& def, const std::vector<Mat4>& bones) {
        const size_t n = def.parts.size();
        parts_.assign(n, Part{});
        before_.resize(n);
        inv_mass_.resize(n);
        inv_inertia_.resize(n);
        center_.resize(n);
        touching_.assign(n, 0u);
        balls_.clear();
        for (size_t i = 0u; i < n; ++i) {
            const assets::RagdollPartDef& p = def.parts[i];
            const Mat4& b = bones[i];
            parts_[i].rot = rag::quat_of(b);
            parts_[i].pos = Vec3{ b.m[3][0], b.m[3][1], b.m[3][2] } + rag::rotate(parts_[i].rot, p.center);
            inv_mass_[i] = p.inv_mass;
            inv_inertia_[i] = p.inv_inertia;
            center_[i] = p.center;
            add_capsule(static_cast<int32_t>(i), p.cap_a - p.center, p.cap_b - p.center, p.radius);
        }
        body_parts_ = n;

        // A live pose bends some joints further than a limp body may. Those limits start open and close within a moment.
        slack_.assign(def.joints.size(), JointSlack{});
        for (size_t k = 0u; k < def.joints.size(); ++k) {
            const assets::RagdollJointDef& j = def.joints[k];
            const JointAngles a = angles_of(j);
            slack_[k].cone = std::max(0.0f, a.cone - j.cone);
            slack_[k].plane_lo = std::max(0.0f, j.plane_min - a.plane);
            slack_[k].plane_hi = std::max(0.0f, a.plane - j.plane_max);
            slack_[k].twist_lo = std::max(0.0f, j.twist_min - a.twist);
            slack_[k].twist_hi = std::max(0.0f, a.twist - j.twist_max);
        }

        // Limbs that would otherwise pass through each other
        pairs_.clear();
        auto part_named = [&](const char* name) -> int32_t {
            for (size_t i = 0u; i < n; ++i) {
                if (def.parts[i].bone_name == name) return static_cast<int32_t>(i);
            }
            return -1;
        };
        static constexpr const char* kPairs[][2] = {
            { "LeftLeg", "RightLeg" }, { "LeftUpLeg", "RightUpLeg" },
            { "LeftForeArm", "Hips" }, { "LeftForeArm", "Spine" }, { "LeftForeArm", "Spine1" }, { "LeftForeArm", "Spine2" },
            { "RightForeArm", "Hips" }, { "RightForeArm", "Spine" }, { "RightForeArm", "Spine1" }, { "RightForeArm", "Spine2" },
            { "LeftForeArm", "LeftUpLeg" }, { "RightForeArm", "RightUpLeg" }, { "LeftForeArm", "RightForeArm" }
        };
        for (const auto& names : kPairs) {
            LimbPair lp;
            lp.a = part_named(names[0]);
            lp.b = part_named(names[1]);
            if (lp.a < 0 || lp.b < 0) continue;
            const assets::RagdollPartDef& pa = def.parts[static_cast<size_t>(lp.a)];
            const assets::RagdollPartDef& pb = def.parts[static_cast<size_t>(lp.b)];
            lp.a0 = pa.cap_a - pa.center;
            lp.a1 = pa.cap_b - pa.center;
            lp.b0 = pb.cap_a - pb.center;
            lp.b1 = pb.cap_b - pb.center;
            lp.apart = (pa.radius + pb.radius) * 0.92f;
            Vec3 pa_at{}, pb_at{};
            closest_points(lp, pa_at, pb_at);
            lp.overlap = std::max(0.0f, lp.apart - distance(pa_at, pb_at));
            pairs_.push_back(lp);
        }
        goal_.clear();
        goal_rate_ = 0.0f;
        contacts_.clear();
        age_ = 0.0f;
        carry_ = 0.0f;
        still_for_ = 0.0f;
        lost_for_ = 0.0f;
        floor_seen_ = false;
        asleep_ = false;
        landed_ = false;
        hit_ground_speed_ = 0.0f;
        hit_ground_ = false;
        steep_ = slid_for_ = 0.0f;
        felt_ = false;
        grounded_ = false;
    }

    // The gun the soldier was holding: a loose stick along its own z axis that falls where it wants
    void AddWeapon(const Mat4& at) {
        if (parts_.empty() || parts_.size() != body_parts_) return;
        const Vec3 center{ 0.0f, 0.0f, 0.12f };
        Part w;
        w.rot = rag::quat_of(at);
        w.pos = Vec3{ at.m[3][0], at.m[3][1], at.m[3][2] } + rag::rotate(w.rot, center);
        parts_.push_back(w);
        before_.push_back(w);
        inv_mass_.push_back(1.0f / 4.0f);
        inv_inertia_.push_back(1.0f / 0.18f);
        center_.push_back(center);
        touching_.push_back(0u);
        const int32_t i = static_cast<int32_t>(parts_.size() - 1u);
        add_capsule(i, Vec3{ 0.0f, 0.0f, -0.24f } - center, Vec3{ 0.0f, 0.02f, 0.46f } - center, 0.035f);
        balls_.push_back({ i, Vec3{ 0.0f, -0.11f, 0.05f } - center, 0.03f }); // magazine and grip
    }
    bool HasWeapon() const { return parts_.size() > body_parts_; }
    // Something else moves the gun from here on
    void RemoveWeapon() {
        if (!HasWeapon()) return;
        const int32_t i = static_cast<int32_t>(parts_.size() - 1u);
        std::erase_if(balls_, [i](const Ball& b) { return b.part == i; });
        contacts_.clear();
        parts_.pop_back();
        before_.pop_back();
        inv_mass_.pop_back();
        inv_inertia_.pop_back();
        center_.pop_back();
        touching_.pop_back();
    }

    // Sends the body off, on top of whatever it is doing
    void Throw(const RagdollThrow& t) {
        if (parts_.empty()) return;
        Vec3 com{}, mean{};
        float mass = 0.0f;
        for (size_t i = 0u; i < body_parts_; ++i) {
            const float m = 1.0f / inv_mass_[i];
            com += parts_[i].pos * m;
            mass += m;
        }
        com /= mass;
        auto push_at = [&](const Vec3& at) {
            const Vec3 d = at - t.blast;
            const float dist = length(d);
            return normalize(d) * (1.0f / (0.6f + dist));
        };
        float strongest = 1e-3f;
        for (size_t i = 0u; i < body_parts_; ++i) {
            const Vec3 p = push_at(parts_[i].pos);
            mean += p / static_cast<float>(body_parts_);
            strongest = std::max(strongest, length(p));
        }
        for (size_t i = 0u; i < parts_.size(); ++i) {
            const Vec3 extra = (push_at(parts_[i].pos) - mean) * (t.uneven / strongest);
            parts_[i].vel += t.velocity + cross(t.spin, parts_[i].pos - com) + extra;
            parts_[i].spin += t.spin;
        }
        if (HasWeapon()) parts_.back().vel += Vec3{ 0.0f, 0.6f, 0.0f }; // knocked out of the hands
        asleep_ = false;
        landed_ = false;
        still_for_ = 0.0f;
    }

    // Gives every part the speed it needed to get here from the pose `earlier`, `dt` seconds ago (a matrix for each part,
    // then the gun's, like in Place)
    void SetMotion(const std::vector<Mat4>& earlier, float dt) {
        if (earlier.size() < parts_.size() || !(dt > 1e-4f)) return;
        for (size_t i = 0u; i < parts_.size(); ++i) {
            const Quat q = rag::quat_of(earlier[i]);
            const Vec3 at = Vec3{ earlier[i].m[3][0], earlier[i].m[3][1], earlier[i].m[3][2] } + rag::rotate(q, center_[i]);
            Vec3 v = (parts_[i].pos - at) / dt, w = rag::turn_between(q, parts_[i].rot) / dt;
            const float fast = length(v), turn = length(w);
            if (fast > 7.0f) v *= 7.0f / fast;
            if (turn > 14.0f) w *= 14.0f / turn;
            parts_[i].vel = v;
            parts_[i].spin = w;
        }
    }
    void Push(const Vec3& speed) {
        for (Part& p : parts_) p.vel += speed;
    }
    // How fast this body goes down stairs (m/s along the ground)
    void SetPace(float speed) { pace_ = speed; }

    // Bends the joints towards an animation: goal[k] is the child's rotation as seen from the parent of joint k, `rate`
    // how eagerly they follow (per second, 0 = limp).
    void SetGoalPose(const std::vector<Quat>& goal, float rate) {
        goal_ = goal;
        goal_rate_ = rate;
    }
    void GoLimp() { goal_rate_ = 0.0f; }

    void Advance(const assets::RagdollDef& def, float dt, const RagdollWorld& world, Scratch& scratch) {
        if (parts_.empty() || asleep_ || !(dt > 0.0f)) return;
        carry_ = std::min(carry_ + dt, 0.1f);
        const int steps = static_cast<int>(carry_ / kStep);
        if (steps <= 0) return;
        carry_ -= static_cast<float>(steps) * kStep;
        const float span = static_cast<float>(steps) * kStep;
        find_contacts(world, span, scratch);
        if (world.slides && world.collider && world.terrain && world.terrain->valid()) feel_slope(world);
        water_y_ = (world.terrain && world.terrain->valid()) ? world.terrain->WaterAt(parts_[0].pos.x, parts_[0].pos.z) : -1e9f;
        for (int s = 0; s < steps; ++s) {
            age_ += kStep;
            substep(def, static_cast<float>(s + 1) * kStep);
        }

        float fastest = 0.0f;
        for (const Part& p : parts_) fastest = std::max(fastest, length_sq(p.vel) + 0.02f * length_sq(p.spin));
        still_for_ = (fastest < ((age_ < 5.0f) ? 0.012f : 0.06f)) ? still_for_ + span : 0.0f;
        if ((still_for_ > 0.4f && age_ > 0.6f) || age_ > (steep_ > 0.0f ? 20.0f : 12.0f)) {
            asleep_ = true;
            carry_ = 0.0f;
            for (Part& p : parts_) p.vel = p.spin = Vec3{ 0.0f, 0.0f, 0.0f };
        }
        for (const Part& p : parts_) {
            if (!std::isfinite(p.pos.x + p.pos.y + p.pos.z + p.rot.x + p.rot.w)) {
                Clear(); // never let a broken body reach the renderer
                return;
            }
        }
    }

    // Moves the whole body without disturbing how it falls
    void Shift(const Vec3& by) {
        for (Part& p : parts_) p.pos += by;
    }

    size_t PartCount() const { return parts_.size(); }
    size_t BodyParts() const { return body_parts_; }
    const Part& At(size_t i) const { return parts_[i]; }

    // The bone of part i (or the weapon, i == BodyParts()) in ragdoll space, at the exact time of the last Advance
    Mat4 BoneMatrix(size_t i) const {
        const Part& p = parts_[i];
        const Quat q = asleep_ ? p.rot : rag::turned(p.rot, p.spin * carry_);
        const Vec3 at = p.pos + p.vel * carry_;
        return rag::matrix_of(q, at - rag::rotate(q, center_[i]));
    }

    Vec3 CenterOfMass() const {
        Vec3 c{};
        float mass = 0.0f;
        for (size_t i = 0u; i < body_parts_; ++i) {
            c += parts_[i].pos / inv_mass_[i];
            mass += 1.0f / inv_mass_[i];
        }
        return (mass > 0.0f) ? c / mass : c;
    }
    float LowestPoint() const {
        float y = 1e30f;
        for (const Ball& b : balls_) {
            if (static_cast<size_t>(b.part) >= body_parts_) continue;
            const Part& p = parts_[static_cast<size_t>(b.part)];
            y = std::min(y, (p.pos + rag::rotate(p.rot, b.at)).y - b.radius);
        }
        return y;
    }

    // True once, when the torso lands; `speed` is how fast it came down
    bool TookGroundHit(float& speed) {
        if (!hit_ground_) return false;
        hit_ground_ = false;
        speed = hit_ground_speed_;
        return true;
    }

    // How far the worst joint is pulled apart (m) and how far the worst one bends past its limit (radians)
    void Strain(const assets::RagdollDef& def, float& gap, float& bend) const {
        gap = bend = 0.0f;
        for (const assets::RagdollJointDef& j : def.joints) {
            const Part& c = parts_[static_cast<size_t>(j.child)];
            const Part& p = parts_[static_cast<size_t>(j.parent)];
            const Vec3 at_c = c.pos - rag::rotate(c.rot, center_[static_cast<size_t>(j.child)]);
            const Vec3 at_p = p.pos + rag::rotate(p.rot, j.pivot - center_[static_cast<size_t>(j.parent)]);
            gap = std::max(gap, distance(at_c, at_p));
            const JointAngles a = angles_of(j);
            bend = std::max({ bend, a.cone - j.cone, a.plane - j.plane_max, j.plane_min - a.plane, a.twist - j.twist_max, j.twist_min - a.twist });
        }
    }

private:
    static constexpr float kGravity = 9.81f;
    static constexpr float kFriction = 0.75f;    // TC: 0.5 on the body, met by rougher ground
    static constexpr float kSlideFriction = 0.12f; // on the way down stairs, where a body does not come to rest
    static constexpr float kAirDrag = 0.06f;
    static constexpr float kSpinDrag = 0.35f;
    static constexpr float kJointDrag = 3.5f;    // muscles and clothes: limbs swing out instead of rattling
    static constexpr float kPushOut = 0.7f;      // m/s at which a part that started inside something is let out
    static constexpr float kMaxSpin = 22.0f;
    static constexpr float kLimitsClose = 0.35f; // s until every joint obeys its limits

    struct Ball {
        int32_t part;
        Vec3 at;      // from the centre of mass, in the part's axes
        float radius;
        bool through = true; // may have started on the far side of a wall
    };
    struct Contact {
        int32_t part;
        Vec3 at;
        float radius;
        Vec3 n;       // out of the surface
        float d;      // dot(n, surface)
        float depth;  // <= 0: how deep the ball already was
        float gap;
    };
    struct JointSlack { float cone = 0.0f, plane_lo = 0.0f, plane_hi = 0.0f, twist_lo = 0.0f, twist_hi = 0.0f; };
    struct JointAngles { float cone = 0.0f, plane = 0.0f, twist = 0.0f; };
    struct LimbPair {
        int32_t a = -1, b = -1;
        Vec3 a0{}, a1{}, b0{}, b1{};
        float apart = 0.0f;
        float overlap = 0.0f; // at the start, let out slowly
    };

    std::vector<Part> parts_;
    std::vector<Part> before_;
    std::vector<float> inv_mass_, inv_inertia_;
    std::vector<Vec3> center_; // centre of mass in the bone's frame
    std::vector<uint8_t> touching_;
    std::vector<Ball> balls_;
    std::vector<Contact> contacts_;
    std::vector<Vec3> edges_;    // scratch
    size_t first_of_ball_ = 0u;  // where the contacts of the current ball begin
    std::vector<JointSlack> slack_;
    std::vector<LimbPair> pairs_;
    std::vector<Quat> goal_;
    size_t body_parts_ = 0u;
    float goal_rate_ = 0.0f;
    float age_ = 0.0f;
    float carry_ = 0.0f;
    float still_for_ = 0.0f;
    float water_y_ = -1e9f;
    Vec3 last_floor_{};
    float lost_for_ = 0.0f;
    bool floor_seen_ = false;
    float hit_ground_speed_ = 0.0f;
    bool hit_ground_ = false;
    bool landed_ = false;
    bool asleep_ = false;
    // On the way down stairs or a ramp
    float pace_ = rag::kPaceDown;
    float steep_ = 0.0f;         // 0: no slope that takes it along
    float slid_for_ = 0.0f;      // s
    Vec3 down_{};                // the way down (level, ragdoll space)
    Vec3 felt_at_{};             // where that was looked at last, and when
    float felt_age_ = 0.0f;
    bool felt_ = false;
    bool grounded_ = false;      // something of the body touched the ground in the last step

    void add_capsule(int32_t part, const Vec3& a, const Vec3& b, float radius) {
        const float len = distance(a, b);
        balls_.push_back({ part, a, radius });
        if (len > 0.04f) balls_.push_back({ part, b, radius });
        if (len > 0.20f) balls_.push_back({ part, (a + b) * 0.5f, radius });
    }

    void turn_pair(int32_t child, int32_t parent, const Vec3& r) {
        const float wc = inv_inertia_[static_cast<size_t>(child)], wp = inv_inertia_[static_cast<size_t>(parent)];
        const float w = 1.0f / (wc + wp);
        Part& c = parts_[static_cast<size_t>(child)];
        Part& p = parts_[static_cast<size_t>(parent)];
        c.rot = rag::turned(c.rot, r * (wc * w));
        p.rot = rag::turned(p.rot, r * (-wp * w));
    }

    JointAngles angles_of(const assets::RagdollJointDef& j) const {
        const Quat& qc = parts_[static_cast<size_t>(j.child)].rot;
        const Quat& qp = parts_[static_cast<size_t>(j.parent)].rot;
        const Vec3 tc = rag::rotate(qc, j.child_twist), tp = rag::rotate(qp, j.parent_twist);
        const Vec3 pp = rag::rotate(qp, j.parent_plane);
        JointAngles a;
        a.cone = std::atan2(length(cross(tp, tc)), dot(tp, tc));
        a.plane = std::asin(clamp_val(dot(tc, pp), -1.0f, 1.0f));
        a.twist = twist_of(tp, tc, pp, rag::rotate(qc, j.child_plane), nullptr);
        return a;
    }

    static float twist_of(const Vec3& tp, const Vec3& tc, Vec3 pp, Vec3 pc, Vec3* out_axis) {
        const Vec3 sum = tp + tc;
        const float len = length(sum);
        if (len < 0.2f) return 0.0f; // folded right over: the roll is undefined
        const Vec3 n = sum / len;
        pp -= n * dot(n, pp);
        pc -= n * dot(n, pc);
        if (length_sq(pp) < 1e-4f || length_sq(pc) < 1e-4f) return 0.0f;
        if (out_axis) *out_axis = n;
        return std::atan2(dot(cross(pp, pc), n), dot(pp, pc));
    }

    void hold_joint(const assets::RagdollJointDef& j) {
        const size_t ci = static_cast<size_t>(j.child), pi = static_cast<size_t>(j.parent);
        Part& c = parts_[ci];
        Part& p = parts_[pi];
        const Vec3 rc = rag::rotate(c.rot, -center_[ci]);
        const Vec3 rp = rag::rotate(p.rot, j.pivot - center_[pi]);
        const Vec3 e = (c.pos + rc) - (p.pos + rp);
        const float len = length(e);
        if (len < 1e-6f) return;
        const Vec3 n = e / len;
        const Vec3 cn = cross(rc, n), pn = cross(rp, n);
        const float w = inv_mass_[ci] + inv_mass_[pi] + inv_inertia_[ci] * length_sq(cn) + inv_inertia_[pi] * length_sq(pn);
        const float l = len / w;
        c.pos -= n * (l * inv_mass_[ci]);
        p.pos += n * (l * inv_mass_[pi]);
        c.rot = rag::turned(c.rot, cn * (-l * inv_inertia_[ci]));
        p.rot = rag::turned(p.rot, pn * (l * inv_inertia_[pi]));
    }

    void limit_joint(const assets::RagdollJointDef& j, const JointSlack& s, float open) {
        constexpr float kShare = 0.6f; // of the excess per step; Havok uses 0.8 per (longer) step
        const Quat& qc = parts_[static_cast<size_t>(j.child)].rot;
        const Quat& qp = parts_[static_cast<size_t>(j.parent)].rot;
        Vec3 tc = rag::rotate(qc, j.child_twist);
        Vec3 tp = rag::rotate(qp, j.parent_twist);
        {
            const Vec3 x = cross(tp, tc);
            const float sn = length(x);
            const float over = std::atan2(sn, dot(tp, tc)) - (j.cone + s.cone * open);
            if (over > 0.0f) {
                const Vec3 axis = (sn > 1e-5f) ? x / sn : normalize(cross(tp, Vec3{ 0.31f, 0.87f, 0.38f }));
                turn_pair(j.child, j.parent, axis * (-over * kShare));
                tc = rag::rotate(qc, j.child_twist);
            }
        }
        if (j.plane_max - j.plane_min < 3.1f) {
            const Vec3 pp = rag::rotate(qp, j.parent_plane);
            const float a = std::asin(clamp_val(dot(tc, pp), -1.0f, 1.0f));
            const float hi = j.plane_max + s.plane_hi * open, lo = j.plane_min - s.plane_lo * open;
            if (a > hi || a < lo) {
                const Vec3 x = cross(pp, tc);
                const float len = length(x);
                if (len > 1e-3f) turn_pair(j.child, j.parent, x * ((a > hi ? a - hi : a - lo) * kShare / len));
                tc = rag::rotate(qc, j.child_twist);
            }
        }
        tp = rag::rotate(qp, j.parent_twist);
        Vec3 n{ 0.0f, 0.0f, 0.0f };
        const float t = twist_of(tp, tc, rag::rotate(qp, j.parent_plane), rag::rotate(qc, j.child_plane), &n);
        const float hi = j.twist_max + s.twist_hi * open, lo = j.twist_min - s.twist_lo * open;
        if (t > hi) turn_pair(j.child, j.parent, n * ((hi - t) * kShare));
        else if (t < lo) turn_pair(j.child, j.parent, n * ((lo - t) * kShare));
    }

    void closest_points(const LimbPair& lp, Vec3& on_a, Vec3& on_b) const {
        const Part& pa = parts_[static_cast<size_t>(lp.a)];
        const Part& pb = parts_[static_cast<size_t>(lp.b)];
        const Vec3 a0 = pa.pos + rag::rotate(pa.rot, lp.a0), a1 = pa.pos + rag::rotate(pa.rot, lp.a1);
        const Vec3 b0 = pb.pos + rag::rotate(pb.rot, lp.b0), b1 = pb.pos + rag::rotate(pb.rot, lp.b1);
        const Vec3 u = a1 - a0, v = b1 - b0, w = a0 - b0;
        const float a = dot(u, u), b = dot(u, v), c = dot(v, v), d = dot(u, w), e = dot(v, w);
        float s = 0.0f, t = 0.0f;
        if (a < 1e-8f && c < 1e-8f) {
            // two balls
        } else if (a < 1e-8f) {
            t = clamp_val(e / c, 0.0f, 1.0f);
        } else if (c < 1e-8f) {
            s = clamp_val(-d / a, 0.0f, 1.0f);
        } else {
            const float den = a * c - b * b;
            s = (den > 1e-8f) ? clamp_val((b * e - c * d) / den, 0.0f, 1.0f) : 0.0f;
            t = (b * s + e) / c;
            if (t < 0.0f) {
                t = 0.0f;
                s = clamp_val(-d / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = clamp_val((b - d) / a, 0.0f, 1.0f);
            }
        }
        on_a = a0 + u * s;
        on_b = b0 + v * t;
    }

    void keep_limbs_apart(const LimbPair& lp) {
        Vec3 pa_at{}, pb_at{};
        closest_points(lp, pa_at, pb_at);
        const Vec3 d = pa_at - pb_at;
        const float dist = length(d);
        const float want = lp.apart - std::max(0.0f, lp.overlap - kPushOut * age_);
        if (dist >= want || dist < 1e-4f) return;
        const size_t ai = static_cast<size_t>(lp.a), bi = static_cast<size_t>(lp.b);
        Part& a = parts_[ai];
        Part& b = parts_[bi];
        const Vec3 n = d / dist;
        const Vec3 an = cross(pa_at - a.pos, n), bn = cross(pb_at - b.pos, n);
        const float w = inv_mass_[ai] + inv_mass_[bi] + inv_inertia_[ai] * length_sq(an) + inv_inertia_[bi] * length_sq(bn);
        const float l = (want - dist) * 0.5f / w;
        a.pos += n * (l * inv_mass_[ai]);
        b.pos -= n * (l * inv_mass_[bi]);
        a.rot = rag::turned(a.rot, an * (l * inv_inertia_[ai]));
        b.rot = rag::turned(b.rot, bn * (-l * inv_inertia_[bi]));
    }

    void meet_ground(const Contact& c, float since_start) {
        const size_t i = static_cast<size_t>(c.part);
        Part& p = parts_[i];
        const Vec3 r = rag::rotate(p.rot, c.at) - c.n * c.radius; // centre of mass to the point that touches
        const float gap = dot(c.n, p.pos + r) - c.d;
        const float allowed = std::min(0.0f, c.depth + kPushOut * since_start);
        if (gap >= allowed) return;
        const Vec3 rn = cross(r, c.n);
        const float push = (allowed - gap) / (inv_mass_[i] + inv_inertia_[i] * length_sq(rn));
        const Vec3 local = rag::rotate(rag::inverse(p.rot), r);
        p.pos += c.n * (push * inv_mass_[i]);
        p.rot = rag::turned(p.rot, rn * (push * inv_inertia_[i]));
        touching_[i] = 1u;

        // Friction takes back the sideways slip of this step, as far as the push allows
        const Vec3 r1 = rag::rotate(p.rot, local);
        Vec3 slip = (p.pos + r1) - (before_[i].pos + rag::rotate(before_[i].rot, local));
        slip -= c.n * dot(c.n, slip);
        const float len = length(slip);
        if (len < 1e-7f) return;
        const Vec3 t = slip / len;
        const Vec3 rt = cross(r1, t);
        const float grip = steep_ > 0.0f && i < body_parts_ ? kSlideFriction : kFriction;
        const float l = std::min(len / (inv_mass_[i] + inv_inertia_[i] * length_sq(rt)), grip * push);
        p.pos -= t * (l * inv_mass_[i]);
        p.rot = rag::turned(p.rot, rt * (-l * inv_inertia_[i]));
    }

    void substep(const assets::RagdollDef& def, float since_start) {
        constexpr float h = kStep;
        const size_t n = parts_.size();
        if (steep_ > 0.0f && grounded_) go_down(h);
        for (size_t i = 0u; i < n; ++i) {
            Part& p = parts_[i];
            const float wet = clamp_val((water_y_ - 0.05f - p.pos.y) / 0.25f, 0.0f, 1.0f);
            p.vel.y += kGravity * (1.04f * wet - 1.0f) * h;
            p.vel *= 1.0f - (kAirDrag + 2.4f * wet) * h;
            p.spin *= 1.0f - (kSpinDrag + 2.4f * wet) * h;
            const float spin = length(p.spin);
            if (spin > kMaxSpin) p.spin *= kMaxSpin / spin;
            before_[i] = p;
            p.pos += p.vel * h;
            p.rot = rag::turned(p.rot, p.spin * h);
            touching_[i] = 0u;
        }

        if (goal_rate_ > 0.0f && goal_.size() == def.joints.size()) {
            const float share = 1.0f - std::exp(-goal_rate_ * h);
            for (size_t k = 0u; k < def.joints.size(); ++k) {
                const assets::RagdollJointDef& j = def.joints[k];
                const Quat want = parts_[static_cast<size_t>(j.parent)].rot * goal_[k];
                turn_pair(j.child, j.parent, rag::turn_between(parts_[static_cast<size_t>(j.child)].rot, want) * share);
            }
        }
        const float x = clamp_val(1.0f - age_ / kLimitsClose, 0.0f, 1.0f);
        const float open = x * x * (3.0f - 2.0f * x);
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t k = 0u; k < def.joints.size(); ++k) {
                limit_joint(def.joints[k], slack_[k], open);
                hold_joint(def.joints[k]);
            }
        }
        for (const LimbPair& lp : pairs_) keep_limbs_apart(lp);
        for (const Contact& c : contacts_) meet_ground(c, since_start);
        if (goal_rate_ > 0.0f || age_ < kLimitsClose) stay_on_course(h);

        grounded_ = false;
        for (size_t i = 0u; i < n; ++i) {
            Part& p = parts_[i];
            const Part& b = before_[i];
            grounded_ = grounded_ || (i < body_parts_ && touching_[i] != 0u);
            const float down = -b.vel.y;
            p.vel = (p.pos - b.pos) / h;
            p.spin = rag::turn_between(b.rot, p.rot) / h;
            if (touching_[i] != 0u) {
                p.spin *= 1.0f - 2.0f * h;
                if (!landed_ && i < body_parts_ && age_ > 0.12f && down > 1.2f && p.vel.y > -0.5f * down && center_heavy(def, i)) {
                    landed_ = true;
                    hit_ground_ = true;
                    hit_ground_speed_ = down;
                }
            }
        }
        // Joints rub
        const float rub = kJointDrag * h;
        for (const assets::RagdollJointDef& j : def.joints) {
            Part& c = parts_[static_cast<size_t>(j.child)];
            Part& p = parts_[static_cast<size_t>(j.parent)];
            const float wc = inv_inertia_[static_cast<size_t>(j.child)], wp = inv_inertia_[static_cast<size_t>(j.parent)];
            const Vec3 rel = (c.spin - p.spin) * (rub / (wc + wp));
            c.spin -= rel * wc;
            p.spin += rel * wp;
        }
    }

    // Takes the whole body along down the stairs, at its own pace: steps do not stop it, and a long ramp does not turn it
    // into a sledge.
    void go_down(float h) {
        Vec3 v{};
        float mass = 0.0f;
        for (size_t i = 0u; i < body_parts_; ++i) {
            const float m = 1.0f / inv_mass_[i];
            v += parts_[i].vel * m;
            mass += m;
        }
        slid_for_ += h;
        const float along = dot(v, down_) / mass, pace = std::min(pace_, 0.4f + rag::kSpeedsUp * slid_for_);
        const Vec3 pull = down_ * (clamp_val((pace - along) * 6.0f, -7.0f, 5.0f) * h);
        for (size_t i = 0u; i < body_parts_; ++i) parts_[i].vel += pull;
    }

    // Is the body on a way down? Looked at again whenever it has moved on.
    void feel_slope(const RagdollWorld& world) {
        const Vec3 hips = rag::mirror(parts_[0].pos);
        if (felt_ && distance_sq(hips, felt_at_) < 0.12f * 0.12f) {
            if (age_ - felt_age_ > 1.5f) steep_ = 0.0f; // something holds it
            return;
        }
        felt_ = true;
        felt_at_ = hips;
        felt_age_ = age_;
        Vec3 down{};
        steep_ = rag::way_down(*world.collider, *world.terrain, { hips.x, hips.y - 0.12f, hips.z }, down, steep_ > 0.0f);
        if (steep_ <= 0.0f) slid_for_ = 0.0f;
        down_ = rag::mirror(down);
    }

    // Legs that straighten into the pose of the animation would kick the body off the floor like a jump. As long as
    // anything drives the joints, floors and walls may stop the body but never send it off faster than it came.
    void stay_on_course(float h) {
        Vec3 came{}, goes{};
        float mass = 0.0f;
        bool touching = false;
        for (size_t i = 0u; i < body_parts_; ++i) {
            const float m = 1.0f / inv_mass_[i];
            came += before_[i].vel * m;
            goes += (parts_[i].pos - before_[i].pos) * (m / h);
            mass += m;
            touching = touching || touching_[i] != 0u;
        }
        if (!touching) return;
        came /= mass;
        goes /= mass;
        Vec3 extra{ 0.0f, std::max(0.0f, goes.y - std::max(came.y, kPushOut)), 0.0f };
        const float flat = std::hypot(goes.x, goes.z), most = std::max(std::hypot(came.x, came.z), kPushOut);
        if (flat > most) {
            extra.x = goes.x * (1.0f - most / flat);
            extra.z = goes.z * (1.0f - most / flat);
        }
        for (size_t i = 0u; i < body_parts_; ++i) parts_[i].pos -= extra * h;
    }

    // Hips, spine and head make the thud; a boot scraping along does not
    static bool center_heavy(const assets::RagdollDef& def, size_t i) {
        const std::string& b = def.parts[i].bone_name;
        return b == "Hips" || b == "Spine" || b == "Spine1" || b == "Spine2" || b == "Head";
    }

    void add_contact(const Ball& ball, const Vec3& n, float d, float gap) {
        // The same floor often arrives as many triangles
        size_t mine = 0u, widest = contacts_.size();
        float widest_gap = gap;
        for (size_t k = contacts_.size(); k > first_of_ball_; --k) {
            Contact& c = contacts_[k - 1u];
            if (dot(c.n, n) > 0.985f && std::fabs(c.gap - gap) < 0.012f) return;
            ++mine;
            if (c.gap > widest_gap) {
                widest_gap = c.gap;
                widest = k - 1u;
            }
        }
        const Contact made{ ball.part, ball.at, ball.radius, n, d, std::min(0.0f, gap), gap };
        if (mine < 6u) contacts_.push_back(made);
        else if (widest < contacts_.size()) contacts_[widest] = made;
    }

    static Vec3 closest_on_triangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, bool& inside) {
        inside = false;
        const Vec3 ab = b - a, ac = c - a, ap = p - a;
        const float d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0.0f && d2 <= 0.0f) return a;
        const Vec3 bp = p - b;
        const float d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0.0f && d4 <= d3) return b;
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
        const Vec3 cp = p - c;
        const float d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0.0f && d5 <= d6) return c;
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
        const float den = va + vb + vc;
        if (std::fabs(den) < 1e-14f) return a;
        inside = true;
        return a + ab * (vb / den) + ac * (vc / den);
    }

    static bool in_triangle(const Vec3& p, const NearbySolids::Tri& t) {
        const Vec3 a = cross(t.v1 - t.v0, p - t.v0), b = cross(t.v2 - t.v1, p - t.v1), c = cross(t.v0 - t.v2, p - t.v2);
        return dot(a, b) >= 0.0f && dot(b, c) >= 0.0f && dot(a, c) >= 0.0f;
    }

    // Lists every surface a part could reach during the coming `span` seconds. World space in here, mirrored on the way out.
    void find_contacts(const RagdollWorld& world, float span, Scratch& scratch) {
        contacts_.clear();
        Vec3 lo{ 1e30f, 1e30f, 1e30f }, hi{ -1e30f, -1e30f, -1e30f };
        float reach_max = 0.0f;
        for (const Ball& b : balls_) {
            const Part& p = parts_[static_cast<size_t>(b.part)];
            const Vec3 at = rag::mirror(p.pos + rag::rotate(p.rot, b.at));
            lo = vec_min(lo, at);
            hi = vec_max(hi, at);
            const float speed = length(p.vel) + length(p.spin) * length(b.at);
            reach_max = std::max(reach_max, b.radius + (speed + kGravity * span) * span + 0.03f);
        }
        const Vec3 pad{ reach_max, reach_max, reach_max };
        lo -= pad;
        hi += pad;

        const bool has_terrain = world.terrain && world.terrain->valid();
        float floor_y = parts_[0].pos.y - 1.0f;
        if (world.collider && has_terrain) floor_y = stay_in_world(world, span);
        const Vec3 hips = rag::mirror(parts_[0].pos);
        if (world.collider) world.collider->GatherSolids(lo, hi, floor_y + 0.45f, scratch.solids);
        else scratch.solids.clear();

        for (Ball& b : balls_) {
            const Part& p = parts_[static_cast<size_t>(b.part)];
            const Vec3 at = rag::mirror(p.pos + rag::rotate(p.rot, b.at));
            const float speed = length(p.vel) + length(p.spin) * length(b.at);
            const float reach = b.radius + (speed + kGravity * span) * span + 0.03f;
            first_of_ball_ = contacts_.size();
            auto touch = [&](const Vec3& n, const Vec3& surface) {
                const float d = dot(n, surface); // mirroring both leaves this as it is
                add_contact(b, rag::mirror(n), d, dot(n, at) - d - b.radius);
            };

            // A soldier next to a wall often holds an arm or the gun through it. Such a part is drawn back to the side the
            // body is on, until it is out.
            bool still_through = false;
            const Vec3 body = (static_cast<size_t>(b.part) < body_parts_) ? hips : at;
            const Vec3 arm = at - body;

            edges_.clear();
            for (const NearbySolids::Tri& t : scratch.solids.tris) {
                float s = dot(t.normal, at - t.v0);
                Vec3 n = t.normal;
                if (b.through) {
                    const float from = dot(t.normal, body - t.v0);
                    if ((from > 0.0f) != (s > 0.0f) && (from > 0.0f || !t.one_sided) && std::fabs(from - s) > 1e-5f &&
                        in_triangle(body + arm * (from / (from - s)), t)) {
                        touch(from > 0.0f ? n : -n, t.v0);
                        still_through = true;
                        continue;
                    }
                }
                if (s < 0.0f && !t.one_sided) {
                    s = -s;
                    n = -n;
                }
                if (s > reach || s < -b.radius) continue;
                if (s < 0.0f && dot(t.normal, body - t.v0) < -0.15f) continue; // thrown up against a floor from below
                bool inside = false;
                const Vec3 on = closest_on_triangle(at, t.v0, t.v1, t.v2, inside);
                if (inside) touch(n, t.v0);
                else if (s > 0.0f && distance_sq(at, on) < reach * reach) edges_.push_back(on);
            }
            // Edges only matter where a surface ends: the seams within a floor are not there to be stumbled over
            const size_t faces_end = contacts_.size();
            for (const Vec3& on : edges_) {
                const Vec3 off = at - on;
                const float dist = length(off);
                if (dist < 1e-4f) continue;
                const Vec3 rim = rag::mirror(on);
                bool seam = false;
                for (size_t k = first_of_ball_; k < faces_end && !seam; ++k) {
                    seam = std::fabs(dot(contacts_[k].n, rim) - contacts_[k].d) < 0.012f;
                }
                if (!seam) touch(off / dist, on);
            }

            for (const StaticOBB& box : scratch.solids.boxes) {
                const Vec3 ax[3] = { box.axis_x, box.axis_y, box.axis_z };
                const float e[3] = { box.half_extents.x, box.half_extents.y, box.half_extents.z };
                const Vec3 d = at - box.center, h = body - box.center;
                float l[3], m[3];
                bool body_inside = true;
                for (int k = 0; k < 3; ++k) {
                    l[k] = dot(d, ax[k]);
                    m[k] = dot(h, ax[k]);
                    body_inside = body_inside && std::fabs(m[k]) < e[k];
                }
                if (b.through && !body_inside) {
                    // Where does the line from the hips to this part enter the box?
                    float in = 0.0f, out = 1.0f;
                    int face = -1;
                    bool hit = true;
                    for (int k = 0; k < 3 && hit; ++k) {
                        const float v = l[k] - m[k];
                        if (std::fabs(v) < 1e-6f) {
                            hit = std::fabs(m[k]) < e[k];
                            continue;
                        }
                        float t0 = (-e[k] - m[k]) / v, t1 = (e[k] - m[k]) / v;
                        if (t0 > t1) std::swap(t0, t1);
                        if (t0 > in) {
                            in = t0;
                            face = k;
                        }
                        out = std::min(out, t1);
                        hit = in < out;
                    }
                    if (hit && face >= 0) {
                        const Vec3 n = (m[face] >= 0.0f) ? ax[face] : -ax[face];
                        touch(n, box.center + n * e[face]);
                        still_through = true;
                        continue;
                    }
                }
                Vec3 on = box.center;
                for (int k = 0; k < 3; ++k) on += ax[k] * clamp_val(l[k], -e[k], e[k]);
                const Vec3 off = at - on;
                const float dist = length(off);
                if (dist > reach) continue;
                if (dist > 1e-4f) {
                    touch(off / dist, on);
                    continue;
                }
                // Started inside: leave through the nearest side
                int side = 0;
                float least = 1e30f;
                for (int k = 0; k < 3; ++k) {
                    const float in = e[k] - std::fabs(l[k]);
                    if (in < least) {
                        least = in;
                        side = k;
                    }
                }
                if (least > 0.35f) continue; // buried deep in a coarse box: it is not really solid here
                const Vec3 n = (l[side] >= 0.0f) ? ax[side] : -ax[side];
                touch(n, box.center + n * e[side]);
            }
            b.through = still_through;

            if (has_terrain) {
                const TerrainData& ter = *world.terrain;
                const float ty = ter.sample_height(at.x, at.z);
                if (at.y - b.radius - ty < reach && at.y > ty - 0.6f) {
                    const bool held = !world.collider ||
                        std::fabs(world.collider->SampleSupportHeight(ter, at.x, at.z, std::max(at.y - b.radius, ty - 0.2f), 0.35f) - ty) < 0.08f;
                    if (held) {
                        constexpr float kSpan = 0.3f;
                        const Vec3 n = normalize(Vec3{
                            ter.sample_height(at.x - kSpan, at.z) - ter.sample_height(at.x + kSpan, at.z), 2.0f * kSpan,
                            ter.sample_height(at.x, at.z - kSpan) - ter.sample_height(at.x, at.z + kSpan) });
                        touch(n, Vec3{ at.x, ty, at.z });
                    }
                }
            }
        }
    }

    // The floor under the hips. A body that slipped through a crack is put back where it last had one.
    float stay_in_world(const RagdollWorld& world, float span) {
        const Vec3 hips = rag::mirror(parts_[0].pos);
        const float from = hips.y - 0.12f;
        const float y = world.collider->SampleSupportHeight(*world.terrain, hips.x, hips.z, from, 0.45f);
        const bool nothing = std::fabs(y - from) < 1e-4f;
        if (!nothing && y <= hips.y + 0.02f) {
            floor_seen_ = true;
            last_floor_ = { parts_[0].pos.x, y, parts_[0].pos.z };
            lost_for_ = 0.0f;
            return y;
        }
        lost_for_ += span;
        if (lost_for_ > 0.2f && floor_seen_ && hips.y < last_floor_.y - 0.2f) {
            Shift(last_floor_ + Vec3{ 0.0f, 0.25f, 0.0f } - parts_[0].pos);
            for (Part& p : parts_) {
                p.vel = Vec3{ 0.0f, 0.0f, 0.0f };
                p.spin *= 0.2f;
            }
            for (Ball& b : balls_) b.through = true;
            lost_for_ = 0.0f;
        }
        return floor_seen_ ? last_floor_.y : from - 1.0f;
    }
};

} // namespace turncoat::sim
