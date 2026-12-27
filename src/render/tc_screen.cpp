#include "tc_screen.h"

#include "../core/tc_fx_data.h"
#include "../core/tc_match_hud.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

float at_time(const std::vector<Vec2>& keys, float t) {
    if (keys.empty() || t < keys.front().x || t >= keys.back().x) return 0.0f;
    for (size_t i = 1u; i < keys.size(); ++i) {
        if (t < keys[i].x) return lerp(keys[i - 1u].y, keys[i].y, (t - keys[i - 1u].x) / std::max(1e-4f, keys[i].x - keys[i - 1u].x));
    }
    return 0.0f;
}

} // namespace

void TcScreen::SetLevel(const LoadedLevel& level) {
    *this = TcScreen{};
    data_ = level.tc_look;
    fx_ = level.tc_fx;
}

bool TcScreen::Knows(const RenderFrameData& f) const {
    if (!data_ || f.tv_missile_cam) return false;
    return f.flir_mode == 0u || (f.flir_mode == 3u && data_->screen.environments[TcScreenLook::Night].parts != 0u);
}

// Blood on the side of the lens the hit came from
void TcScreen::Hurt(const RenderFrameData& f, float health, float dt) {
    const TcScreenLook& s = data_->screen;
    const float lost = health_ - health;
    if (lost > 0.004f && was_alive_) {
        hit_age_ = 0.0f;
        const float harm = saturate((lost - s.blood_from) / (s.blood_full - s.blood_from));
        for (int side = 0; side < 4; ++side) {
            const float toward = std::cos(f.hud.hit_dir_angle - static_cast<float>(side) * 1.5707963f);
            if (toward <= 0.0f) continue;
            const float left = harm_[side] * saturate(1.0f - harm_age_[side] / s.blood_seconds);
            harm_[side] = std::min(1.0f, left + harm * toward * toward);
            harm_age_[side] = 0.0f;
        }
    } else {
        hit_age_ += dt;
    }
    // Close to death it stays until the wounds have healed
    faint_ = health < s.blood_stays_below || (faint_ && health < s.blood_ends_above);
    const float stays = faint_ ? saturate((s.blood_ends_above - health) / std::max(0.01f, s.blood_ends_above)) : 0.0f;
    float out[4];
    for (int side = 0; side < 4; ++side) {
        harm_age_[side] += dt;
        out[side] = std::max(stays, harm_[side] * saturate(1.0f - harm_age_[side] / s.blood_seconds));
    }
    blood = s.blood_width > 0.0f ? Vec4{ out[0], out[1], out[2], out[3] } : Vec4{};
}

void TcScreen::Update(const RenderFrameData& f, float dt) {
    layers.clear();
    if (!data_) return;
    using S = TcScreenLook;
    const S& s = data_->screen;
    const PlayerHudState& hud = f.hud;
    const auto lay = [&](const TcEnvironment& e, float strength, bool on_screen = true, bool on_glass = true) {
        if (e.parts != 0u && strength > 0.004f) layers.push_back({ &e, std::min(1.0f, strength), on_screen, on_glass });
    };

    const bool alive = hud.player_alive && !hud.free_cam && f.screen != AppScreen::MainMenu;
    const bool afar = LooksThroughDevice(hud.tc.remote);
    const float health = saturate(hud.hp / std::max(1.0f, hud.max_hp));
    person = alive && !afar;
    if (alive && !was_alive_ && !was_down_) {
        spawn_age_ = 0.0f;
        std::fill(std::begin(harm_), std::end(harm_), 0.0f);
        hit_age_ = 1e9f;
        faint_ = false;
    }
    if (alive) Hurt(f, health, dt);
    else blood = {};
    black = alive && s.fade_seconds > 0.0f ? saturate(1.0f - spawn_age_ / s.fade_seconds) : 0.0f;
    spawn_age_ += dt;
    health_ = health;
    was_alive_ = alive;
    was_down_ = hud.tc.life == TcLifeState::ManDown || hud.tc.life == TcLifeState::ReviveOffered;

    // TC colours the whole screen for an infrared sight and hides all but its glass behind a black tube. Here the world
    // around the sight stays in view, so its picture must keep to the glass.
    glass = f.flir_mode == 3u && person ? f.sight_glass : Vec4{};
    const bool night = glass.z > 0.0f;
    under_fire = person ? saturate(hud.suppression) * s.blur : 0.0f;
    motion_blur = !hud.free_cam && !hud.swimming ? s.motion_blur : 0.0f;

    if (person) {
        lay(s.environments[S::Hit], at_time(s.hit_keys, hit_age_), true, false);
        lay(s.environments[S::HitAtNight], night ? at_time(s.hit_at_night_keys, hit_age_) : 0.0f, false, true);
        lay(s.environments[S::Critical], s.critical_health > 0.0f ? 1.0f - health / s.critical_health : 0.0f);
        lay(s.environments[S::Night], night ? 1.0f : 0.0f, false, true);
    }
    if (afar && hud.tc.remote != TcRemoteView::Mortar) {
        const float left = hud.tc.remote_state.health01;
        remote_hurt_age_ = left < remote_health_ - 0.004f && hud.tc.remote_state.age > 0.1f ? 0.0f : remote_hurt_age_ + dt;
        remote_health_ = left;
        lay(s.environments[S::Remote], 1.0f);
        lay(s.environments[S::RemoteHurt], remote_hurt_age_ < s.remote_hurt_seconds ? s.remote_hurt : 0.0f);
        lay(s.environments[S::RemoteLost], left <= 0.0f ? s.remote_lost : 0.0f);
    } else {
        remote_hurt_age_ = 1e9f;
        remote_health_ = 1.0f;
    }
    if (alive) lay(s.environments[S::Outside], hud.tc.active && hud.tc.out_of_bounds_sec >= 0.0f ? 1.0f : 0.0f);
    white = 0.0f;
    if (hud.tc.active && hud.tc.round_end.active) {
        lay(s.environments[S::RoundOver], hud.tc.round_end.white01);
        white = hud.tc.round_end.white01;
        black = std::max(black, hud.tc.round_end.black01);
    }
    if (fx_) {
        for (const TcFxScreen& e : f.fx.screens) {
            if (e.environment >= 0 && static_cast<size_t>(e.environment) < fx_->environments.size()) lay(fx_->environments[static_cast<size_t>(e.environment)], e.strength);
        }
    }
    std::stable_sort(layers.begin(), layers.end(), [](const Layer& a, const Layer& b) { return a.environment->priority < b.environment->priority; });
}

} // namespace turncoat::render
