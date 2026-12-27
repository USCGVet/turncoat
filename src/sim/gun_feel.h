#pragma once
// What a gun of TC does in the hands: its cone of fire, its kick and the drift of its sight. The player and every bot go
// through the same functions with the same numbers, which come from the gun's own files.
// The files only hold the numbers. How they work together was measured in footage of the game: what the view does 30 times
// a second when an M249, an SV-98, an M40A5 and a .44 Magnum are fired, and how four scopes drift.

#include "../core/tc_rules.h"
#include "kit_loadout.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

inline constexpr float kKickRestsS = 0.19f;        // so long after a shot the gun hardly comes back down:
inline constexpr float kKickRestsShare = 0.2f;     // this share of its rate
inline constexpr float kKickSlowestDeg = 0.22f;    // the last bit goes at the rate of an angle like this
inline constexpr float kKickSpring = 0.86f;        // times the gun's own spring ...
inline constexpr float kKickDamping = 1.126f;      // ... and damping
inline constexpr float kKickLeast = 0.9f;          // a kick is between this share of its strength and all of it
inline constexpr float kDriftTurnsS = 0.45f;       // holding the breath and letting it go takes effect over this time
inline constexpr float kGaspingEndsS = 0.6f;       // so long before the breath can be held again the drift slows down

struct GunFeel {
    float cone_deg = 0.0f;                         // the shots go anywhere within this angle
    float ready_s = 0.0f;                          // until the gun can fire again: only then the cone gets smaller
    float since_shot = 9.0f;                       // s
    float want_up = 0.0f, want_side = 0.0f;        // rad: where the kicks have sent the view ...
    float up = 0.0f, side = 0.0f;                  // ... where it is on its way there ...
    float up_speed = 0.0f, side_speed = 0.0f;      // ... and how fast, rad/s
    float shaky_deg = 0.0f, shaky_s = 0.0f, shaky_left = 0.0f; // another stance has thrown the aim

    bool Quiet() const { return want_up == 0.0f && want_side == 0.0f && up == 0.0f && side == 0.0f; }
};

// The path of a drifting sight, and the breath that stops it.
struct SightDrift {
    float t = 0.0f;                                // s along the path
    float pace = 1.0f;                             // 0 held, 1 as usual, more when out of breath
    float to = 1.0f, step = 0.0f;                  // where the pace is going, per second
    float breath = 4.0f;                           // s it can still be held
    float gasping = 0.0f;                          // s until it can be held again
    float loose = 1.0f;                            // 0 while the gun rests on its bipod
    bool held = false;
};

// Suppression only spoils the aim above the mark where the picture blurs; from there on more and more. 0..1
inline float ShakenShare(float suppression, const TcSoldierRules& rules) {
    return clamp_val((suppression - rules.suppression_high) / std::max(0.05f, 1.0f - rules.suppression_high), 0.0f, 1.0f);
}

// Evenly over the radius, not over the disc: every second round lands in the inner half. r1, r2: 0..1
inline Vec3 WithinCone(const Vec3& dir, float half_deg, float r1, float r2) {
    const float a = r1 * kTwoPi, r = r2 * std::tan(deg_to_rad(half_deg));
    const Vec3 side = normalize(cross({ 0.0f, 1.0f, 0.0f }, dir), { 1.0f, 0.0f, 0.0f }), up = cross(dir, side);
    return normalize(dir + side * (std::cos(a) * r) + up * (std::sin(a) * r), dir);
}

// A damped spring after any stretch of time, exactly.
inline void FollowSpring(float& x, float& v, float to, float k, float damping, float dt) {
    const float w = std::sqrt(k), a = std::min(damping, 0.95f) * w, wd = std::sqrt(k - a * a);
    const float e = std::exp(-a * dt), c = std::cos(wd * dt), s = std::sin(wd * dt), d = x - to;
    x = to + e * (d * c + (v + a * d) / wd * s);
    v = e * (v * c - (a * v + k * d) / wd * s);
}

inline void ShakeGun(GunFeel& g, const TcStanceShake& by) {
    if (by.deg <= 0.0f || by.seconds <= 0.0f) return;
    g.shaky_deg = by.deg;
    g.shaky_s = g.shaky_left = by.seconds;
}

// The cone as it is right now, on top of what stance and movement ask for.
inline void WidenByShake(const GunFeel& g, TcDispersionCone& cone) {
    if (g.shaky_left <= 0.0f) return;
    cone.min_angle_deg = std::max(cone.min_angle_deg, g.shaky_deg * g.shaky_left / g.shaky_s);
    cone.max_angle_deg = std::max(cone.max_angle_deg, cone.min_angle_deg);
}

// Everything the gun does by itself in dt.
inline void SettleGun(GunFeel& g, const TcEvaluatedSpreadResult& s, const TcGunHandling& h, float dt) {
    g.shaky_left = std::max(0.0f, g.shaky_left - dt);
    const float idle = std::max(0.0f, dt - g.ready_s);
    g.ready_s = std::max(0.0f, g.ready_s - dt);
    g.cone_deg = clamp_val(g.cone_deg - s.cone.dec_per_sec_deg * idle, s.cone.min_angle_deg, std::max(s.cone.min_angle_deg, s.cone.max_angle_deg));

    g.since_shot = std::min(9.0f, g.since_shot + dt);
    if (g.Quiet()) { g.up_speed = g.side_speed = 0.0f; return; }
    const float fall = s.recoil_decrease_factor * dt * (g.since_shot < kKickRestsS ? kKickRestsShare * h.recoil_return_firing : 1.0f);
    const float slowest = deg_to_rad(kKickSlowestDeg), keep = std::exp(-fall);
    const auto less = [&](float v) {
        const float m = std::abs(v), n = m > slowest ? m * keep : m - slowest * fall;
        return n <= 0.0f ? 0.0f : std::copysign(n, v);
    };
    g.want_up = less(g.want_up);
    g.want_side = less(g.want_side);
    FollowSpring(g.up, g.up_speed, g.want_up, h.kick_spring * kKickSpring, h.kick_damping * kKickDamping, dt);
    FollowSpring(g.side, g.side_speed, g.want_side, h.kick_spring * kKickSpring, h.kick_damping * kKickDamping, dt);
    const auto rests = [](float want, float& now, float& speed) {
        if (want == 0.0f && std::abs(now) < 2e-5f && std::abs(speed) < 4e-4f) now = speed = 0.0f;
    };
    rests(g.want_up, g.up, g.up_speed);
    rests(g.want_side, g.side, g.side_speed);
}

// A shot. fresh: the first one since the trigger was pulled; interval: s until the next can follow; r1, r2: 0..1
inline void KickGun(GunFeel& g, const TcEvaluatedSpreadResult& s, bool fresh, float interval, float r1, float r2) {
    const float most = deg_to_rad(s.recoil_pitch_max_deg), wide = deg_to_rad(s.recoil_yaw_cap_deg);
    g.want_up = std::min(most, g.want_up + deg_to_rad(s.recoil_pitch_deg * (fresh ? s.first_shot_recoil_mult : 1.0f)) * lerp(kKickLeast, 1.0f, r1));
    g.want_side = clamp_val(g.want_side + deg_to_rad(lerp(s.recoil_yaw_min_deg, s.recoil_yaw_max_deg, r2)), -wide, wide);
    g.cone_deg = std::min(std::max(g.cone_deg, s.cone.max_angle_deg), std::max(g.cone_deg, s.cone.min_angle_deg) + s.cone.inc_per_shot_deg);
    g.ready_s = interval;
    g.since_shot = 0.0f;
}

// Whoever turns against the kick takes that much of it away for good: afterwards the gun comes back to where it was aimed
// and not below. Returns what is left of the turn.
inline float TurnAgainst(float& want, float& now, float turn) {
    if (want * turn >= 0.0f) return turn;
    const float d = std::copysign(std::min(std::abs(turn), std::abs(want)), turn);
    want += d;
    now += d;
    return turn - d;
}

// The drift goes on, faster after the breath has run out. hold: they try to keep it.
inline void StepDrift(SightDrift& d, const TcSoldierRules& rules, bool hold, float dt) {
    const bool had = d.held;
    d.held = hold && d.gasping <= 0.0f && d.breath > 0.0f && (had || d.breath > 0.25f);
    if (d.held) {
        d.breath -= dt;
        if (d.breath <= 0.0f) {
            d.breath = 0.0f;
            d.held = false;
            d.gasping = rules.breath_penalty_s;
        }
    } else {
        d.gasping = std::max(0.0f, d.gasping - dt);
        if (d.gasping <= 0.0f) d.breath = std::min(rules.breath_hold_s, d.breath + dt * rules.breath_hold_s / std::max(0.1f, rules.breath_release_s));
    }
    const float to = d.held ? 0.0f : (d.gasping > kGaspingEndsS ? rules.breath_penalty : 1.0f);
    if (to != d.to) {
        d.to = to;
        d.step = std::abs(to - d.pace) / kDriftTurnsS;
    }
    d.pace = d.pace < d.to ? std::min(d.to, d.pace + d.step * dt) : std::max(d.to, d.pace - d.step * dt);
    d.t = std::fmod(d.t + dt * d.pace, 40.0f * kPi); // the paths of all sights close within that
}

// How far the sight is off, x to the right and y up (radians).
inline Vec2 DriftOf(const SightDrift& d, const TcSightView& sight) {
    return { sight.sway_yaw * d.loose * std::sin(sight.sway_yaw_rate * d.t), sight.sway_pitch * d.loose * std::cos(sight.sway_pitch_rate * d.t) };
}

} // namespace turncoat::sim
