#pragma once

// The gun before the player's eyes, and the eyes themselves, moved by rules of this game's own instead of by recorded hands: with every step, across the
// chest in a sprint, low and back up while they kneel or lie down, thrown ahead in a dive, from side to side on the belly, down when they land.

#include "../core/math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace turncoat::sim {

class GunMoves {
public:
    struct Body {
        uint8_t stance = 0u;                            // 0 standing, 1 crouched, 2 lying
        float change_left = 0.0f, change_s = 0.3f;      // of getting down to the ground or up from it
        float dive_left = 0.0f, dive_s = 0.9f;
        bool grounded = true, sprints = false, reloads = false;
        float aims = 0.0f;                              // 0..1
        float speed = 0.0f, rises = 0.0f;               // m/s
        float side = 0.0f;                              // -1..1, the keys
        float yaw = 0.0f, pitch = 0.0f;                 // rad
        float step_m = 0.0f;                            // since the last footstep that was heard
        uint32_t item = 0u;                             // what they hold
    };

    void Reset() { *this = GunMoves{}; }

    void Step(const Body& b, float dt) {
        if (dt <= 0.0f) return;
        const bool lies = b.stance == 2u;
        const float hip = 1.0f - b.aims;
        if (fresh_) {
            fresh_ = false;
            yaw_was_ = b.yaw;
            pitch_was_ = b.pitch;
            stance_ = b.stance;
            item_ = b.item;
            grounded_ = b.grounded;
        }

        // How much of every way of going they are in
        Go(run_, !lies && b.grounded ? clamp_val(b.speed / 4.0f, 0.0f, 1.0f) : 0.0f, dt / 0.18f);
        Go(low_, b.stance == 1u ? 1.0f : 0.0f, dt / 0.28f);
        Go(sprint_, b.sprints && !b.reloads && b.aims < 0.05f && !lies ? 1.0f : 0.0f, dt / (b.sprints ? 0.32f : 0.22f));
        Go(crawl_, lies && b.speed > 0.15f && b.change_left <= 0.0f && !b.reloads && b.aims < 0.05f ? 1.0f : 0.0f, dt / 0.3f);

        // One for every step; a footstep that is heard draws the picture after it
        const float stride = lies ? 0.95f : b.sprints ? 1.95f : b.stance == 1u ? 1.2f : 1.55f;
        if (b.grounded && b.speed > 0.4f) {
            if (b.step_m < step_was_ - 0.2f) late_ = std::round(phase_) - phase_;
            const float some = late_ * std::min(1.0f, dt * 7.0f);
            late_ -= some;
            phase_ = std::fmod(phase_ + b.speed * dt / stride + some + 2.0f, 2.0f);
        }
        step_was_ = b.step_m;
        const float foot = std::sin(phase_ * kPi), sinks = std::cos((phase_ - 0.12f) * 2.0f * kPi), rolls = std::sin((phase_ + 0.13f) * kPi);

        // Where the hands want to be
        Pose to;
        const float across = Eased(sprint_) * hip, belly = Eased(crawl_) * hip, low = Eased(low_) * (1.0f - Eased(sprint_)) * hip;
        to.Add({ { -0.030f, -0.050f, -0.015f }, Deg(-17.0f), Deg(-40.0f), Deg(9.0f) }, across);
        to.Add({ { -0.004f, 0.004f, -0.008f }, 0.0f, Deg(-1.5f), Deg(4.0f) }, low);
        to.Add({ { -0.012f, -0.038f, 0.0f }, Deg(1.0f), Deg(-22.0f), Deg(13.0f) }, belly);
        if (b.dive_left > 0.0f) { // both arms go ahead and catch them
            const float u = 1.0f - b.dive_left / std::max(0.05f, b.dive_s);
            to.Add({ { -0.010f, -0.105f, 0.060f }, Deg(-15.0f), Deg(-28.0f), Deg(24.0f) }, Eased(u / 0.16f) * (1.0f - Eased((u - 0.70f) / 0.30f)));
            if (u >= 0.42f && !fell_) {
                fell_ = true;
                gun_y_.going -= 0.75f;
                eyes_y_.going -= 0.95f;
                eyes_roll_.going += 0.55f;
            }
        } else {
            fell_ = false;
            if (b.change_left > 0.0f && (lies || was_low_)) { // a hand on the ground
                const float u = 1.0f - b.change_left / std::max(0.05f, b.change_s);
                to.Add({ { -0.015f, lies ? -0.120f : -0.095f, 0.025f }, Deg(-7.0f), Deg(-22.0f), Deg(19.0f) }, std::sin(clamp_val(u, 0.0f, 1.0f) * kPi));
            }
        }
        if (b.stance != stance_) {
            was_low_ = stance_ == 2u;
            if (b.stance != 2u && stance_ != 2u) {
                gun_y_.going -= b.stance == 1u ? 0.42f : 0.30f;
                gun_roll_.going += b.stance == 1u ? 0.7f : 0.45f;
            }
            stance_ = b.stance;
        }

        // Off the ground and back
        if (!b.grounded) {
            falls_ = std::max(falls_, -b.rises);
            to.Add({ { 0.0f, 0.012f, 0.0f }, Deg(-2.5f), 0.0f, Deg(-2.0f) }, hip);
        }
        if (grounded_ && !b.grounded && b.rises > 1.0f) {
            gun_y_.going -= 0.50f;
            gun_pitch_.going += 0.9f;
        }
        if (!grounded_ && b.grounded) {
            const float hard = clamp_val(falls_, 0.0f, 9.0f);
            if (hard > 1.2f) {
                gun_y_.going -= 0.24f * hard;
                gun_pitch_.going += 0.62f * hard;
                eyes_y_.going -= 0.34f * hard;
            }
            falls_ = 0.0f;
        }
        grounded_ = b.grounded;

        // The gun is a little late for whatever the eyes do
        const float turn = clamp_val(wrap_angle(b.yaw - yaw_was_) / dt, -6.0f, 6.0f), nod = clamp_val((b.pitch - pitch_was_) / dt, -5.0f, 5.0f);
        yaw_was_ = b.yaw;
        pitch_was_ = b.pitch;
        turn_ += (turn - turn_) * std::min(1.0f, dt / 0.05f);
        nod_ += (nod - nod_) * std::min(1.0f, dt / 0.05f);
        const float late = lerp(1.0f, 0.22f, b.aims);
        to.Add({ { -0.0024f * turn_, 0.0016f * nod_, 0.0f }, 0.017f * nod_, -0.021f * turn_, 0.012f * turn_ }, late);
        to.Add({ { 0.005f, 0.0f, 0.0f }, 0.0f, 0.0f, Deg(-2.2f) }, b.side * run_ * hip);

        // Another item comes up from below
        if (b.item != item_) { item_ = b.item; draw_ = 0.0f; }
        if (draw_ < 1.0f) {
            draw_ = std::min(1.0f, draw_ + dt / 0.40f);
            to.Add({ { 0.015f, -0.270f, -0.020f }, Deg(36.0f), Deg(6.0f), Deg(-12.0f) }, 1.0f - Eased(draw_));
        }

        // Softly there
        const float w = lerp(15.0f, 19.0f, b.aims);
        gun_x_.Go(to.move.x, w, dt);
        gun_y_.Go(to.move.y, w, dt);
        gun_z_.Go(to.move.z, w, dt);
        gun_pitch_.Go(to.pitch, w, dt);
        gun_yaw_.Go(to.yaw, w, dt);
        gun_roll_.Go(to.roll, w, dt);
        eyes_y_.Go(0.0f, 13.0f, dt);
        eyes_roll_.Go(0.0f, 11.0f, dt);

        // On top of it the steps
        const float still = lerp(1.0f, 0.11f, b.aims), s = Eased(sprint_), l = Eased(low_), c = Eased(crawl_), walk = run_ * (1.0f - s);
        const auto way = [&](float upright, float crouched, float sprinting, float crawling) {
            return (walk * lerp(upright, crouched, l) + run_ * s * sprinting + c * crawling) * still;
        };
        Pose now;
        now.move = { gun_x_.at + way(0.0090f, 0.0075f, 0.030f, 0.026f) * foot,
                     gun_y_.at - way(0.0050f, 0.0035f, 0.017f, 0.008f) * (1.0f + sinks) * 0.7f,
                     gun_z_.at - way(0.0025f, 0.0020f, 0.009f, 0.016f) * sinks };
        now.pitch = gun_pitch_.at + way(Deg(0.55f), Deg(0.4f), Deg(3.0f), Deg(1.8f)) * sinks;
        now.yaw = gun_yaw_.at + way(Deg(0.9f), Deg(0.8f), Deg(5.0f), Deg(5.0f)) * rolls;
        now.roll = gun_roll_.at - way(Deg(1.3f), Deg(1.5f), Deg(5.0f), Deg(6.5f)) * foot;

        constexpr Vec3 kShoulder{ 0.13f, -0.20f, 0.05f }; // where the butt rests
        gun_ = Mat4::translation(-kShoulder) * Mat4::rotation_z(now.roll) * Mat4::rotation_x(now.pitch) * Mat4::rotation_y(now.yaw) * Mat4::translation(kShoulder + now.move);
        eyes_ = Mat4::rotation_z(eyes_roll_.at - way(Deg(0.10f), Deg(0.10f), Deg(0.40f), Deg(0.9f)) * foot) *
                Mat4::translation({ way(0.004f, 0.004f, 0.011f, 0.018f) * foot, eyes_y_.at - way(0.0045f, 0.0030f, 0.013f, 0.006f) * (1.0f + sinks) * 0.7f, 0.0f });
    }

    const Mat4& gun() const { return gun_; }   // before the eyes, after its place at rest
    const Mat4& eyes() const { return eyes_; } // right, up and ahead of where the player looks

private:
    struct Pose {
        Vec3 move{};
        float pitch = 0.0f, yaw = 0.0f, roll = 0.0f;
        void Add(const Pose& p, float share) {
            move += p.move * share;
            pitch += p.pitch * share;
            yaw += p.yaw * share;
            roll += p.roll * share;
        }
    };
    struct Spring {
        float at = 0.0f, going = 0.0f;
        void Go(float to, float w, float dt) {
            for (float left = std::min(dt, 0.1f); left > 0.0f; left -= 1.0f / 120.0f) {
                const float t = std::min(left, 1.0f / 120.0f);
                going += (w * w * (to - at) - 1.6f * w * going) * t;
                at += going * t;
            }
        }
    };
    static void Go(float& x, float to, float most) { x += clamp_val(to - x, -most, most); }
    static float Eased(float u) {
        u = clamp_val(u, 0.0f, 1.0f);
        return u * u * (3.0f - 2.0f * u);
    }
    static constexpr float Deg(float d) { return d * kPi / 180.0f; }

    bool fresh_ = true, grounded_ = true, fell_ = false, was_low_ = false;
    uint8_t stance_ = 0u;
    uint32_t item_ = 0u;
    float run_ = 0.0f, low_ = 0.0f, sprint_ = 0.0f, crawl_ = 0.0f, draw_ = 1.0f;
    float phase_ = 0.0f, late_ = 0.0f, step_was_ = 0.0f, falls_ = 0.0f;
    float yaw_was_ = 0.0f, pitch_was_ = 0.0f, turn_ = 0.0f, nod_ = 0.0f;
    Spring gun_x_, gun_y_, gun_z_, gun_pitch_, gun_yaw_, gun_roll_, eyes_y_, eyes_roll_;
    Mat4 gun_ = Mat4::identity(), eyes_ = Mat4::identity();
};

} // namespace turncoat::sim
