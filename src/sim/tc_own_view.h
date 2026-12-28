#pragma once

// The gun in the player's own hands: where it is before their eyes at the hip, at the eye, when it kicks and while it is loaded, and how
// both arms hold on to it. What the body does to all that comes from GunMoves.

#include "../assets/tc_own_hands.h"
#include "../assets/tc_turns.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace turncoat::sim {

class OwnView {
public:
    struct Body {
        size_t gun = 0u;                                // which one (tc_own_hands.h)
        Vec3 sight{};                                   // of the gun, and the end of it that is next to the eye
        float sight_rear_z = 0.0f;
        float aims = 0.0f;                              // 0..1
        float kick = 0.0f;                              // 0..1.5
        float loads = -1.0f;                            // 0..1 while it is loaded, below 0 otherwise
        bool was_empty = false;                         // then the bolt is let go at the end
        float trigger = 0.0f;                           // 0..1
        float bolt = 0.0f;                              // 0..1: how far it is back
        bool empty = false;                             // the last shot is out: the bolt stays back, a tube shows nothing in front
        int32_t left = 99;                              // rounds in the magazine; while it is loaded: in the one that comes out
        float time = 0.0f;
        Mat4 moves = Mat4::identity();
    };

    void Pose(const Body& b) {
        using namespace assets::turns;
        const assets::OwnGun& g = assets::OwnGunOf(b.gun);
        const size_t k = std::min(b.gun, assets::kOwnGuns - 1u);
        const bool tube = k == assets::kOwnLauncher, pistol = k == assets::kOwnPistol, loading = b.loads >= 0.0f;
        const float hip = 1.0f - b.aims, p = b.loads;

        // The gun
        const Place& rest = kHip[k];
        Vec3 at = lerp(rest.at, Vec3{ -b.sight.x, -b.sight.y, kEyeAway[k] - b.sight.z }, b.aims);
        float pitch = rest.pitch * kDeg * hip, yaw = rest.yaw * kDeg * hip, roll = rest.roll * kDeg * hip;
        const float still = 1.0f - b.aims * 0.88f;
        at += Vec3{ std::sin(b.time * 1.4f) * 0.0020f, std::cos(b.time * 1.9f) * 0.0016f, 0.0f } * still;
        at += Vec3{ 0.0f, lerp(0.012f, 0.005f, b.aims), -lerp(0.055f, 0.022f, b.aims) } * b.kick;
        pitch -= b.kick * lerp(0.13f, 0.055f, b.aims);
        if (loading) {
            const Place& load = tube ? kLoadTube : pistol ? kLoadPistol : kLoad;
            const float t = eased(p / 0.13f) * (1.0f - eased((p - 0.82f) / 0.17f));
            const float pull = tube ? 0.0f : bump(p, 0.24f, 0.05f), push = tube ? bump(p, 0.70f, 0.035f) : bump(p, kIn + 0.012f, 0.045f) + (b.was_empty && !pistol ? 0.6f * bump(p, kSlap + 0.01f, 0.03f) : 0.0f);
            at += load.at * t + (tube ? Vec3{ 0.018f, 0.004f, -0.030f } * push : Vec3{ 0.0f, 0.014f * push - 0.008f * pull, 0.0f });
            pitch += (load.pitch * t - 2.6f * push + 1.2f * pull) * kDeg;
            yaw += load.yaw * kDeg * t;
            roll += (load.roll * t + 1.5f * push) * kDeg;
        }
        const Mat4 turned_only = Mat4::rotation_z(roll) * Mat4::rotation_x(pitch) * Mat4::rotation_y(yaw);
        at.z += std::max(0.0f, 0.045f - (turned_only.transform_dir({ b.sight.x, b.sight.y, b.sight_rear_z }).z + at.z)); // not into the eye
        gun_ = turned_only * Mat4::translation(at) * b.moves;
        const Quat q = of_axes(row(gun_, 0), row(gun_, 1), row(gun_, 2));
        const Vec3 o = row(gun_, 3);
        const auto on_gun = [&](const Vec3& before_the_eyes) { return turned(back_of(q), before_the_eyes - o); };

        // The right hand keeps the grip
        assets::OwnHold right = g.grip;
        for (size_t j = 0u; j < 3u; ++j) right.fingers[3u + j] = mixed(right.fingers[3u + j], g.pressed[j], b.trigger);
        assets::ReachForGun(true, q, o, right, kShoulder[1], kElbow[1], bones_.data() + assets::kOwnArmBones);

        // The left one loads
        assets::OwnHold left = g.front;
        magazine_ = Mat4::identity();
        const bool old_one = !loading || p < 0.48f; // the magazine that has been used; what comes after it is full
        round_ = (loading ? b.was_empty && old_one : b.empty) ? Mat4::scale(0.0f) : Mat4::identity(); // the round on top of the magazine, or the rocket
        rest_ = old_one && b.left < kFewLeft ? Mat4::scale(0.0f) : Mat4::identity();
        const float back = loading && b.was_empty ? 1.0f - eased((p - kSlap - 0.004f) / 0.016f) : b.empty ? 1.0f : b.bolt;
        bolt_ = Mat4::translation({ 0.0f, 0.0f, -g.bolt * clamp_val(back, 0.0f, 1.0f) });
        if (loading && tube) {
            // It lets go, comes back with the next rocket and pushes that into the mouth
            const Vec3 middle = lerp(g.low, g.high, 0.5f), before = middle + Vec3{ 0.0f, 0.0f, kRocket }, away = on_gun(kRockets);
            const float comes = eased((p - 0.32f) / 0.27f), in = eased((p - 0.60f) / 0.11f);
            const Quat turn_away = share_of(turn(0.30f, -0.70f, 0.25f), squared(1.0f - comes));
            const Vec3 now = away * squared(1.0f - comes) + (before + Vec3{ -0.02f, -0.12f, 0.05f }) * (2.0f * comes * (1.0f - comes)) + lerp(before, middle, in) * squared(comes);
            const Vec3 moved = now - turned(turn_away, middle);
            round_ = p < 0.30f ? Mat4::scale(0.0f) : matrix_of(turn_away, moved);
            assets::OwnHold on_it = g.magazine;
            on_it.palm = turn_away * on_it.palm;
            on_it.wrist = turned(turn_away, on_it.wrist) + moved;
            left = p < 0.5f ? go_over(g.front, on_it, (p - 0.06f) / 0.22f) : go_over(on_it, g.front, (p - 0.745f) / 0.17f);
        } else if (loading && g.loose) {
            // The magazine leaves the way it points, goes down out of sight, and a full one comes back the same way
            const Vec3 middle = lerp(g.low, g.high, 0.5f), way = normalize(g.low - g.high), away = on_gun(kOutOfSight);
            const float away_by = p < 0.47f ? eased((p - kOut) / (0.45f - kOut))
                             : p < kNear ? 1.0f - (1.0f - kWaits) * eased((p - 0.49f) / (kNear - 0.49f))
                             : p < kIn ? kWaits * (1.0f - squared((p - kNear) / (kIn - kNear))) : 0.0f;
            const Quat turn_away = share_of(turn(0.25f, -0.45f, -0.70f), eased((away_by - 0.18f) / 0.82f));
            const Vec3 now = middle * squared(1.0f - away_by) + (middle + way * 0.24f) * (2.0f * away_by * (1.0f - away_by)) + away * squared(away_by);
            const Vec3 moved = now - turned(turn_away, middle);
            magazine_ = matrix_of(turn_away, moved);
            assets::OwnHold on_it = g.magazine;
            on_it.palm = turn_away * on_it.palm;
            on_it.wrist = turned(turn_away, on_it.wrist) + moved;
            const bool slaps = b.was_empty && !pistol; // the slide of a pistol goes home by the thumb of the right hand
            const float off = slaps ? kSlap + 0.02f : kIn + 0.035f;
            left = p < 0.5f ? go_over(g.front, on_it, (p - 0.04f) / (kOut - 0.05f)) : go_over(on_it, g.front, (p - off) / (0.93f - off));
            if (slaps) left.wrist += Vec3{ -0.012f, 0.105f, -0.030f } * (eased((p - kIn - 0.015f) / (kSlap - kIn - 0.025f)) * (1.0f - eased((p - off) / 0.06f)));
        }
        assets::ReachForGun(false, q, o, left, kShoulder[0], kElbow[0], bones_.data());
    }

    const Mat4& gun() const { return gun_; }            // before the eyes: x to the right, y up, z ahead
    const Mat4& magazine() const { return magazine_; }  // on the gun, against its place there
    const Mat4& round() const { return round_; }        // ... the round in it, or what one sees of a rocket
    const Mat4& rest() const { return rest_; }          // ... and all those below it, also behind the window some magazines have
    const Mat4& bolt() const { return bolt_; }          // the same for the bolt
    const std::array<Mat4, 2u * assets::kOwnArmBones>& arms() const { return bones_; }

private:
    struct Place { Vec3 at; float pitch, yaw, roll; }; // degrees: muzzle down, muzzle to the right, right side up
    static constexpr Place kHip[assets::kOwnGuns] = {
        { { 0.128f, -0.184f, 0.260f }, -1.0f, -2.0f, -3.0f },
        { { 0.132f, -0.178f, 0.255f }, -1.0f, -2.0f, -3.0f },
        { { 0.128f, -0.184f, 0.262f }, -1.0f, -2.0f, -3.0f },
        { { 0.136f, -0.186f, 0.250f }, -1.0f, -2.0f, -3.0f },
        { { 0.130f, -0.180f, 0.258f }, -1.0f, -2.0f, -3.0f },
        { { 0.096f, -0.146f, 0.345f }, -2.0f, -3.0f, -4.0f },
        { { 0.165f, -0.150f, 0.220f }, -2.0f, -3.0f, -2.0f },
    };
    static constexpr float kEyeAway[assets::kOwnGuns] = { 0.225f, 0.112f, 0.195f, 0.080f, 0.112f, 0.390f, 0.100f }; // from the eye to the sight
    static constexpr Place kLoad{ { -0.040f, 0.095f, 0.035f }, -20.0f, -1.0f, -38.0f }, kLoadTube{ { 0.000f, -0.035f, -0.070f }, -7.0f, -35.0f, 2.0f },
                           kLoadPistol{ { -0.045f, 0.112f, -0.015f }, -13.0f, 9.0f, -44.0f };
    static constexpr Vec3 kShoulder[2] = { { -0.15f, -0.22f, 0.06f }, { 0.20f, -0.22f, -0.10f } }, kElbow[2] = { { -0.55f, -1.0f, -0.15f }, { 0.60f, -1.0f, -0.25f } };
    static constexpr Vec3 kOutOfSight{ -0.15f, -0.42f, 0.31f }, kRockets{ -0.28f, -0.50f, 0.34f };
    static constexpr float kRocket = 0.21f; // how far one reaches into the tube
    static constexpr int32_t kFewLeft = 10; // from here on the window of a magazine is dark
    static constexpr float kOut = 0.22f, kNear = 0.64f, kIn = 0.70f, kWaits = 0.13f, kSlap = 0.79f; // shares of the time the magazine is pulled, waits before its place, is in

    static float squared(float x) { return x * x; }
    static float bump(float x, float at, float wide) { return std::exp(-squared((x - at) / wide)); }
    static Vec3 row(const Mat4& m, size_t i) { return { m.m[i][0], m.m[i][1], m.m[i][2] }; }

    // A hand lets go of one thing and takes another: out to the side, the fingers open on the way
    static assets::OwnHold go_over(const assets::OwnHold& a, const assets::OwnHold& b, float share) {
        using namespace assets::turns;
        const float t = eased(share), off = std::sin(clamp_val(share, 0.0f, 1.0f) * 3.14159265f);
        assets::OwnHold h;
        h.there = true;
        h.wrist = lerp(a.wrist, b.wrist, t) + Vec3{ -0.045f, -0.040f, -0.010f } * off;
        h.palm = mixed(a.palm, b.palm, t);
        for (size_t f = 0u; f < h.fingers.size(); ++f) h.fingers[f] = share_of(mixed(a.fingers[f], b.fingers[f], t), 1.0f - 0.55f * off);
        return h;
    }

    Mat4 gun_ = Mat4::identity(), magazine_ = Mat4::identity(), round_ = Mat4::identity(), rest_ = Mat4::identity(), bolt_ = Mat4::identity();
    std::array<Mat4, 2u * assets::kOwnArmBones> bones_{};
};

} // namespace turncoat::sim
