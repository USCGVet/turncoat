#include "tc_hud.h"

#include "tc_hud_util.h"

#include "../assets/tc_rules_loader.h"
#include "../assets/tc_ui_assets.h"
#include "../core/tc_ui_names.h"
#include "../core/tc_ui_theme.h"
#include "../input/key_bindings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace turncoat::render {

using namespace tchud;

std::unique_ptr<TcHud> TcHud::Create(const LoadedLevel& level) {
    assets::StartLoadingTcUiAssets();
    const assets::TcUiAssets* ui = assets::WaitForTcUiAssets();
    if (!ui || !ui->valid()) return nullptr;
    auto hud = std::make_unique<TcHud>();
    hud->c_.SetAssets(ui);
    hud->map_.Init(*ui, level);
    const int marks = hud->c_.ImageId("ui/static/hud3diconswin32");
    if (marks >= 0 && ui->images[static_cast<size_t>(marks)].w == 256u && ui->images[static_cast<size_t>(marks)].h == 1024u) hud->marks_sheet_ = marks;
    if (level.own_rules) hud->tags_ = level.own_rules->tags;
    else if (IsTcMap(level.mod_name, level.map_name)) hud->tags_ = assets::TcRulesFor(level.map_name).tags;
    return hud;
}

bool TcHud::Handles(const RenderFrameData& frame) const {
    return frame.hud.tc.active || !frame.ui_draw.tc.empty();
}

const char* TcHud::Txt(const char* id, const char* fallback) const { return id[0] ? c_.ui()->TextOr(id, fallback) : fallback; }

int TcHud::PersistencePicture(const char* name) {
    char path[96];
    std::snprintf(path, sizeof(path), "ui/art/persistence/%s", name);
    return c_.ImageId(path);
}

// TC leans its left panels one way and the right ones the other, seen by an eye with a field of
// view of 25 degrees in front of the middle of the stage.
void TcHud::TiltLeft(float x, float y, float xrot, float yrot) {
    c_.SetTilt(x, y, L(640.0f), B(360.0f), 2887.0f * s_, xrot, yrot);
}
void TcHud::TiltRight(float x, float y, float xrot, float yrot) {
    c_.SetTilt(x, y, R(640.0f), B(360.0f), 2887.0f * s_, xrot, yrot);
}

// The dark glass behind the corner panels, with its slowly breathing streaks of light.
void TcHud::Glass(float x, float y, float w, float h, float alpha, bool right) {
    const int box = c_.ImageId("ui/art/hud/bgcontainerbox");
    const int streaks = c_.ImageId("ui/art/hud/bgcontainer");
    if (box < 0) {
        const Vec4 dark{0.02f, 0.07f, 0.11f, 0.55f * alpha};
        c_.GradientH(x, y, w, h, right ? Fade(dark, 0.3f) : dark, right ? dark : Fade(dark, 0.3f));
        return;
    }
    c_.StretchPicture(box, x, y, w, h, {0.0f, 0.035f, 0.080f, 0.45f * alpha}, right);
    const float breath = 0.29f + 0.09f * std::sin(time_ * 0.5f * 6.2832f * 0.25f);
    c_.StretchPicture(streaks, x, y, w, h, {0.0f, 0.45f, 1.0f, breath * alpha}, right);
}

// Prompts name the key as it is to begin with; what the player sees is the key they gave to the same thing
std::string TcHud::OwnKey(std::string_view usual) const {
    const input::KeyName own = input::TheKeys().Prompt(usual);
    return Txt(own.id, own.text.c_str());
}

// A key in TC's lit brackets, x = its left edge, y = its middle. Returns how wide it is.
float TcHud::KeyCap(float x, float y, std::string_view usual, float size, float alpha, TcLook look, float least) {
    const std::string key = OwnKey(usual);
    const TcTextStyle st = St(look, TcFace::MenuMedium, size, alpha);
    const float k = size / 21.0f, w = std::max(U(least * k), c_.TextWidth(st, key) + U(14.0f * k)), hh = U(13.5f * k);
    c_.GradientV(x + U(2.0f), y - hh, w - U(4.0f), hh * 2.0f, {0.45f, 0.76f, 1.0f, 0.42f * alpha}, {0.45f, 0.76f, 1.0f, 0.62f * alpha});
    const Vec4 line{1.0f, 1.0f, 1.0f, 0.95f * alpha};
    const float t = std::max(1.0f, U(2.0f * k)), arm = U(5.0f * k);
    for (int side = 0; side < 2; ++side) {
        const float ex = side == 0 ? x : x + w - t;
        const float ax = side == 0 ? x : x + w - arm;
        c_.Rect(ex - U(1.5f), y - hh - U(1.5f), t + U(3.0f), hh * 2.0f + U(3.0f), {0.45f, 0.76f, 1.0f, 0.25f * alpha});
        c_.Rect(ex, y - hh, t, hh * 2.0f, line);
        c_.Rect(ax, y - hh, arm, t, line);
        c_.Rect(ax, y + hh - t, arm, t, line);
    }
    c_.Text(x + w * 0.5f, y + U(size * 0.36f), st, key, 1);
    return w;
}

// "HOLD [E] ARM" around a middle point.
void TcHud::KeyText(float cx, float y, std::string_view before, std::string_view key, std::string_view after,
                     float size, float alpha, TcLook look) {
    const TcTextStyle st = St(look, TcFace::MenuMedium, size, alpha);
    const float k = size / 21.0f;
    const float gap = U(9.0f * k);
    const float wb = before.empty() ? 0.0f : c_.TextWidth(st, before) + gap;
    const float wa = after.empty() ? 0.0f : c_.TextWidth(st, after) + gap;
    const float wk = key.empty() ? 0.0f : std::max(U(24.0f * k), c_.TextWidth(st, OwnKey(key)) + U(14.0f * k));
    float x = cx - (wb + wk + wa) * 0.5f;
    const float base = y + U(size * 0.36f);
    if (wb > 0.0f) { c_.Text(x, base, st, before); x += wb; }
    if (wk > 0.0f) x += KeyCap(x, y, key, size, alpha, look) + (wa > 0.0f ? gap : 0.0f);
    if (wa > 0.0f) c_.Text(x, base, st, after);
}

TcHud::FlagInfo TcHud::Flag(const RenderFrameData& f, size_t index) const {
    FlagInfo out{{0, 0, 0, 0}, false, false};
    const ControlPointState& cp = f.control_points[index];
    out.base = cp.unable_to_change_team;
    if (out.base) {
        std::snprintf(out.letter, sizeof(out.letter), "%s", cp.owner_team == 2 ? "RU" : "US");
        return out;
    }
    size_t n = 0u;
    for (size_t i = 0u; i < index; ++i) n += f.control_points[i].unable_to_change_team ? 0u : 1u;
    out.letter[0] = static_cast<char>('A' + n % 26u);
    out.attacked = index < 16u && flag_moving_[index] > 0.0f;
    return out;
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void TcHud::DrawFrame(float w, float h, const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    w_ = w;
    h_ = h;
    c_.BeginFrame(w, h);
    const float whole = c_.scale();     // at which the stage would fill the window
    s_ = TcHudScale(w, h, f.hud_size);
    c_.SetScale(s_);
    mx_ = 32.0f * s_;   // screen safe area of 95 %
    my_ = 18.0f * s_;
    time_ = f.time_sec;
    dt_ = std::clamp(f.dt_sec, 0.0f, 0.1f);
    team_ = hud.player_team == 2u ? 2u : 1u;
    side_ = TcOwnSide(hud.tc, team_);
    view_proj_ = f.camera_view_proj;
    eye_ = f.camera_pos;
    fwd_ = f.camera_fwd;
    right_ = f.camera_right;
    up_ = f.camera_up;
    const float tan_y = std::tan(deg_to_rad(std::clamp(f.camera_fov_deg, 1.0f, 150.0f)) * 0.5f);
    fov_y_ = h_ * 0.5f / std::max(0.01f, tan_y);
    fov_x_ = fov_y_;
    edge_count_ = 0;
    name_count_ = 0;
    for (Mark& mark : flag_marks_) mark.alpha = 0.0f;
    for (Mark& mark : mcom_marks_) mark.alpha = 0.0f;

    for (size_t i = 0u; i < f.control_points.size() && i < 16u; ++i) {
        const ControlPointState& cp = f.control_points[i];
        const float moved = cp.capture_progress - flag_progress_[i];
        flag_moving_[i] = std::max(0.0f, flag_moving_[i] - dt_);
        flag_against_[i] = std::max(0.0f, flag_against_[i] - dt_);
        if (std::fabs(moved) > 0.0005f) {       // adds up over the pictures, of which there may be many in a second
            flag_moving_[i] = 0.7f;
            if (cp.owner_team != 0 && (moved > 0.0f) != (cp.owner_team == 1)) flag_against_[i] = 0.7f;
            flag_progress_[i] = cp.capture_progress;
        }
        flag_changed_[i] += dt_;
        if (flag_owner_[i] != static_cast<int8_t>(cp.owner_team)) {
            flag_changed_[i] = flag_owner_[i] < 0 ? 99.0f : 0.0f;
            flag_owner_[i] = static_cast<int8_t>(cp.owner_team);
        }
    }
    if (hud.active_slot != last_slot_) { last_slot_ = hud.active_slot; slot_age_ = 0.0f; }
    slot_age_ += dt_;
    told_age_ = hud.player_alive ? told_age_ + dt_ : 99.0f;
    if (const KitGadgetId held = HudHeldGadget(hud); held != held_) {
        held_ = held;
        if (TcHeldLines(held, team_)[0].id[0] != '\0') { told_ = held; told_age_ = 0.0f; }
    }
    const uint8_t mode = static_cast<uint8_t>(m.fire_mode);
    if (mode != last_mode_) { last_mode_ = mode; mode_age_ = 0.0f; }
    mode_age_ += dt_;
    card_age_ = m.kill_card.active || m.life == TcLifeState::ManDown ? card_age_ + dt_ : 0.0f;
    rose_age_ = hud.commo_rose_open ? rose_age_ + dt_ : 0.0f;

    UpdateMap(f, std::max(170.0f * s_ / 110.0f, 600.0f * whole / 330.0f));
    if (!m.active || !f.ui_draw.draw_ingame_hud) return;
    struct Fading {
        TcCanvas& c;
        float a;
        ~Fading() { if (a < 1.0f) c.FadeAll(a); }
    } const fading{ c_, (m.round_end.active ? m.round_end.display01 : 1.0f) * (1.0f - Sat(4.0f * f.outside.circle01)) };

    const bool alive = hud.player_alive && m.life == TcLifeState::Alive && !hud.free_cam;
    const bool shows = m.server.On(TcRule::Hud), has_map = m.server.On(TcRule::Minimap); // HARDCORE: no cross, no health, no ammo

    if (alive) {
        ScreenEdges(f);
        Scope(f);
        GogglesRim(f);
    }
    if (hud.show_scoreboard) {      // it takes the place of the whole HUD
        Fps(f);
        c_.ClearTilt();
        return;
    }
    if (!hud.commo_rose_open) {
        SquadTags(f);       // their names come before those of the others
        Soldiers(f);
        Equipment(f);
        Flags(f);
        Mcoms(f);
        Orders(f);
    }
    if (alive) {
        Grenades(f);
        if (shows && !hud.commo_rose_open && !m.in_scene) Crosshair(f);
        if (shows) HitMarker(f);
        DamageDirection(f);
        if (!m.in_scene) Prompts(f);
        s_ = std::min(1.3f * s_, whole);        // ours, not a movie of TC: its small letters need the room
        GogglesTarget(f);
        s_ = c_.scale();
        if (shows) Breath(f);
    }
    const Vec2 jolt = Jolt(f);                   // what is fixed to the screen, unlike the marks above and the cross
    const size_t fixed = c_.verts().size();
    const bool map_open = large_map_ > 0.4f;     // it covers the left side
    if (!map_open) GunRow(f);
    if (hud.show_minimap && !map_open) {
        if (has_map && (alive || hud.free_cam)) Minimap(f);
        const float lower = has_map ? 0.0f : U(170.0f); // what stands above it comes down to its place
        my_ -= lower;
        Tickets(f);
        Objectives(f);
        my_ += lower;
    }
    if (alive) {
        if (!map_open) SquadList(f);
        const bool afar = LooksThroughDevice(m.remote); // what the soldier carries does not matter then
        if (shows && !afar) Ammo(f);
        if (shows && !m.wheel.on) Health(f);
        if (shows && !afar) Gadgets(f);
        SpyStrip(f);
        if (shows) VehiclePanel(f);
    }
    list_bottom_ = 0.0f;
    if (!map_open) ObjectiveList(f);
    chat_top_ += ((list_bottom_ > 0.0f ? list_bottom_ + 6.0f : 0.0f) - chat_top_) * std::min(1.0f, dt_ * 12.0f);
    KillFeed(f);
    if (!map_open) Chat(f);
    score_bottom_ = 0.0f;
    if (!map_open) ScoreLines(f);
    Messages(f);
    Rewards(f);
    if (!hud.player_alive || m.life != TcLifeState::Alive) {
        KillCard(f);
        ManDown(f);
    }
    Alerts(f);
    Tooltip(f);
    Connection(f);
    if (hud.commo_rose_open && alive) CommoRose(f);

    large_map_ = std::clamp(large_map_ + (m.large_map && alive ? dt_ : -dt_) / 0.12f, 0.0f, 1.0f);
    if (large_map_ > 0.01f) {
        const float k = EaseOut(large_map_);
        const float side = std::min(U(600.0f), h_ - 2.0f * T(20.0f));
        const float bx = L(-3.0f), by = B(697.0f) - side * lerp(0.283f, 1.0f, k);
        LargeMap(f, bx, by, side * lerp(0.283f, 1.0f, k), side * lerp(0.283f, 1.0f, k), -1, false, k);
        if (map_open) ScoreLines(f);
    }
    if (jolt.x != 0.0f || jolt.y != 0.0f) c_.ShiftSince(fixed, jolt.x, jolt.y);
    Fps(f);
    c_.ClearTilt();
}

// How far the display is out of its place, in whole pixels: it jumps and lands with the one who wears it, a blast nearby or a gun
// that scatters makes it tremble. TC takes the mean of the last pictures, here of the last sixtieths of a second.
Vec2 TcHud::Jolt(const RenderFrameData& f) {
    const TcHudJolt& j = tags_.jolt;
    const TcOwnHands& o = f.own_hands;
    const bool alive = f.hud.tc.shakes && f.hud.player_alive && !f.hud.free_cam && !f.outside.on && !LooksThroughDevice(f.hud.tc.remote);
    const auto dice = [&] {
        jolt_dice_ ^= jolt_dice_ << 13u;
        jolt_dice_ ^= jolt_dice_ >> 17u;
        jolt_dice_ ^= jolt_dice_ << 5u;
        return static_cast<float>(jolt_dice_ >> 8u) * (2.0f / 16777216.0f) - 1.0f;
    };
    constexpr float kStep = 1.0f / 60.0f;
    jolt_t_ = std::min(jolt_t_ + dt_, 0.5f);
    for (; jolt_t_ >= kStep; jolt_t_ -= kStep) {
        Vec2 now{};
        if (alive) {
            if (o.since_jump < j.jump_s) now.y += j.jump * o.since_jump / j.jump_s;
            if (o.since_land < j.land_s) now.y += j.land * o.since_land / j.land_s;
            const Vec3& v = f.view_shake;
            if (const float a = std::max(std::fabs(v.x), std::fabs(v.y)); a > j.shake_from_deg) {
                const float k = j.shake * Sat((a - j.shake_from_deg) / (j.shake_to_deg - j.shake_from_deg)) / a;
                now.x += v.y * k;
                now.y += v.x * k;
            }
            if (o.shot_left > 0.0f) {
                const float k = j.spread * std::clamp(f.hud.tc.crosshair_spread_deg, 0.0f, j.spread_most_deg);
                now.x += dice() * k;
                now.y += dice() * k;
            }
        }
        jolts_[jolt_n_++ % static_cast<uint32_t>(j.mean_of)] = now;
    }
    Vec2 sum{};
    for (int32_t i = 0; i < j.mean_of; ++i) { sum.x += jolts_[i].x; sum.y += jolts_[i].y; }
    const float scale = 0.5f * h_ / static_cast<float>(j.mean_of), len = std::sqrt(sum.x * sum.x + sum.y * sum.y) * scale;
    const float k = len > 0.01f ? scale * std::min(1.0f, 0.5f * h_ * j.most / len) : 0.0f;
    return { std::round(sum.x * k), std::round(sum.y * k) };
}

// ---------------------------------------------------------------------------
// Bottom left: map, compass, tickets, flags, squad
// ---------------------------------------------------------------------------

void TcHud::Minimap(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const float x = L(-3.0f), y = B(527.0f), side = U(170.0f);
    TiltLeft(x, y);
    Glass(x - U(1.0f), B(456.0f), U(172.0f), U(241.0f) + U(22.0f), 1.0f, false);

    static constexpr float kZoom[3] = {48.0f, 85.0f, 150.0f};
    const float want = kZoom[hud.radar_zoom_mode < 3u ? hud.radar_zoom_mode : 0u];
    map_zoom_ += (want - map_zoom_) * Sat(dt_ * 9.0f);

    const bool far_off = LooksThroughDevice(hud.tc.remote);
    const Vec3 at = hud.free_cam ? eye_ : (far_off ? hud.tc.remote_state.at : hud.pos);
    float fx = fwd_.x, fz = fwd_.z;
    const float len = std::sqrt(fx * fx + fz * fz);
    if (len > 0.02f) { fx /= len; fz /= len; } else { fx = std::sin(hud.yaw); fz = std::cos(hud.yaw); }

    const float seen = f.hud.tc.map_opacity;
    if (map_.ready()) MapQuad(x, y, side, side, at.x, at.z, map_zoom_, map_zoom_, fx, fz, {1.0f, 1.0f, 1.0f, 0.86f * seen}, 6);
    else c_.Rect(x, y, side, side, {0.03f, 0.10f, 0.15f, 0.75f * seen});
    c_.GradientV(x, y, side, side * 0.5f, {0.19f, 0.43f, 0.58f, 0.20f * seen}, {0.19f, 0.43f, 0.58f, 0.04f * seen});
    c_.GradientV(x, y + side * 0.5f, side, side * 0.5f, {0.19f, 0.43f, 0.58f, 0.04f * seen}, {0.19f, 0.43f, 0.58f, 0.20f * seen});
    c_.Outline(x, y, side, side, std::max(1.0f, U(0.8f)), {0.55f, 0.80f, 0.95f, 0.22f});

    c_.PushClip(x, y, side, side);
    TcMapView view;
    view.cx = x + side * 0.5f;
    view.cy = y + side * 0.5f;
    view.hw = view.hh = side * 0.5f;
    view.ax = at.x;
    view.az = at.z;
    view.ppm = side * 0.5f / map_zoom_;
    view.fx = fx;
    view.fz = fz;
    MinimapIcons(f, view, 1.0f, true);
    c_.PopClip();
    Compass(f);
    c_.ClearTilt();
}

// Everybody and everything the player may know about, on the small or the large map, with the marks they also wear in the world.
void TcHud::MinimapIcons(const RenderFrameData& f, const TcMapView& v, float zoom, bool minimap) {
    const PlayerHudState& hud = f.hud;
    const float cx = v.cx, cy = v.cy;
    const float heading = std::atan2(v.fx, v.fz);
    auto place = [&](const Vec3& p, float& x, float& y) { return v.Place(p, x, y); };
    const Vec4 full{1.0f, 1.0f, 1.0f, 1.0f};
    float x, y;

    for (const DeployedGadgetRenderInstance& g : f.deployed_gadgets) {
        const TcMark mark = TcGadgetMark(static_cast<KitGadgetId>(g.gadget_id));
        const bool ours = g.team == side_, badge = mark == TcMark::MedicBag || mark == TcMark::AmmoCrate;
        if (mark == TcMark::Count || (!ours && (g.flags & 8u) == 0u) || !place(g.pos, x, y)) continue;
        const bool squad = (g.flags & 4u) != 0u || ((g.flags >> 5u) & 7u) != 0u;
        DrawMark(mark, !ours ? TcMarkOf::Them : (squad ? TcMarkOf::Squad : TcMarkOf::Us), cx + x, cy + y, zoom * (badge ? 0.52f : 0.80f), 1.0f);
    }
    for (const TcDownedMate& d : hud.tc.downed) {
        if (place(d.pos, x, y)) DrawMark(hud.tc.can_revive ? TcMark::Revive : TcMark::Dead, TcMarkOf::Us, cx + x, cy + y, zoom * (hud.tc.can_revive ? 0.52f : 1.0f), 1.0f);
    }

    const bool has_flags = f.soldier_iff_flags.size() == f.soldiers.size();
    const float reach = std::max(v.hw, v.hh) * 1.45f / std::max(0.01f, v.ppm);
    const bool ais = f.soldier_ids.size() == f.soldiers.size() && std::any_of(hud.tc.people.begin(), hud.tc.people.end(), [](const TcPersonName& p) { return p.mind == TcPlayedBy::Ai; });
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0u; i < f.soldiers.size(); ++i) {
            const SoldierInstance& s = f.soldiers[i];
            if ((s.team_and_flags & 64u) != 0u || f.IsOwnSoldier(i)) continue;
            const uint8_t bits = has_flags ? f.soldier_iff_flags[i] : 0u;
            uint8_t team = static_cast<uint8_t>(s.team_and_flags & 3u);
            if ((bits & 16u) != 0u) team = static_cast<uint8_t>(3u - team); // a spy: the uniform is not theirs
            const bool enemy = team != team_, squad = !enemy && (bits & 1u) != 0u;
            if ((pass == 1) != (enemy || squad)) continue;
            // A shot without a suppressor shows on the map even when nobody has spotted the shooter
            if (enemy && (bits & 6u) == 0u) continue;
            if (std::fabs(s.pos.x - v.ax) > reach || std::fabs(s.pos.z - v.az) > reach || !place(s.pos, x, y)) continue;
            if (ais && hud.tc.IsAi(f.soldier_ids[i])) AiMark(cx + x + U(9.5f * zoom), cy + y - U(5.0f * zoom), 4.4f * zoom, 1.0f, zoom > 1.6f);
            if (!enemy && (bits & 32u) != 0u) {
                SpyMark(cx + x, cy + y, 0.79f * zoom, 1.0f);
                continue;
            }
            const TcMarkOf whose = enemy ? TcMarkOf::Them : (squad ? TcMarkOf::Squad : TcMarkOf::Us);
            if (!enemy && (bits & 6u) != 0u) DrawMark((bits & 2u) != 0u ? TcMark::NeedsMedic : TcMark::NeedsAmmo, whose, cx + x, cy + y, zoom, 1.0f);
            else DrawMark(enemy ? TcMark::Man : TcMark::Arrow, whose, cx + x, cy + y, zoom, enemy && (bits & 2u) == 0u ? 0.75f : 1.0f, (s.yaw - heading) / 6.2831853f);
        }
    }
    for (size_t k = 0u; k < f.vehicles.size(); ++k) {
        const VehicleRenderState& r = f.vehicles[k];
        const uint8_t kind = k < hud.tc.wheel_kinds.size() ? hud.tc.wheel_kinds[k] : uint8_t{ 0u };
        if (hud.in_vehicle_idx == static_cast<int32_t>(k) && kind != 0u) continue; // the player's own arrow stands there
        if (r.is_wreck || (r.team != 0 && r.team != static_cast<int32_t>(team_) && !r.spotted_for_player)) continue;
        if (!place(r.pos, x, y)) continue;
        const Vec4 c = r.team == 0 ? OnBlueSign(Rgb(225, 235, 240)) : (r.team == static_cast<int32_t>(team_) ? full : OnBlueSign(TcEnemyTint(Rgb(255, 130, 60))));
        c_.Icon(c_.SpriteId(TcWheelIcon(kind)), cx + x, cy + y, 0.74f * zoom, c, (r.yaw - heading) / 6.2831853f);
    }

    auto edge = [&](float& ex, float& ey, float margin) {
        const float k = std::max(std::fabs(ex) / (v.hw - margin), std::fabs(ey) / (v.hh - margin));
        if (k <= 1.0f) return;
        ex /= k;
        ey /= k;
    };
    auto flag = [&](const Vec3& p, TcMark mark, TcMarkOf whose, const char* text, float alpha) {
        place(p, x, y);
        edge(x, y, U(12.0f * zoom));
        DrawMark(mark, whose, cx + x, cy + y, zoom, alpha);
        const TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 17.6f * zoom, alpha);
        c_.Text(cx + x, cy + y + st.size * 0.357f, st, text, 1);
    };
    if (hud.rush_active && hud.rush_mcom_count > 0u) {
        for (uint32_t i = 0u; i < std::min<uint32_t>(hud.rush_mcom_count, 8u); ++i) {
            const RushMcomState& mc = hud.rush_mcoms[i];
            if (mc.state == 2u || (mc.sector != hud.rush_sector && mc.state != 1u) || hud.tc.base_opens_sec > 0.0f) continue;
            const char text[2] = {mc.label[0] ? mc.label[0] : static_cast<char>('A' + i % 2u), '\0'};
            flag(mc.pos, TcMark::Flag, hud.tc.attackers == team_ ? TcMarkOf::Them : TcMarkOf::Us, text, mc.state == 1u && Blink(4.0f) ? 0.35f : 1.0f);
        }
    } else if (!spawn_map_) {
        for (size_t i = 0u; i < f.control_points.size(); ++i) {
            const ControlPointState& cp = f.control_points[i];
            const FlagInfo fi = Flag(f, i);
            const TcMarkOf whose = cp.owner_team == static_cast<int32_t>(team_) ? TcMarkOf::Us : TcMarkOf::Them;
            if (!fi.base) flag(cp.pos, cp.owner_team == 0 ? TcMark::NobodysFlag : TcMark::Flag, whose, fi.letter, fi.attacked && Blink() ? 0.35f : 1.0f);
            else if (place(cp.pos, x, y)) DrawMark(TcMark::Base, whose, cx + x, cy + y, zoom, 1.0f);
        }
    }
    if (hud.squad_order.type != SquadOrderType::None) {
        place(hud.squad_order.target_pos, x, y);
        edge(x, y, U(12.0f * zoom));
        c_.Icon(c_.SpriteId(hud.squad_order.type == SquadOrderType::DefendFlag ? "iconsingame/mc_iconsingamebig/orderdefend"
                                                                              : "iconsingame/mc_iconsingamebig/orderattack"),
                cx + x, cy + y, zoom, full);
    }
    for (const TcGrenadeWarning& g : hud.tc.grenades) {
        if (place(g.pos, x, y)) c_.Icon(c_.SpriteId("alertmanager/#3"), cx + x, cy + y, zoom * 0.6f, full);
    }
    if (!hud.free_cam && hud.player_alive && place(hud.pos, x, y)) {
        DrawMark(TcMark::BigArrow, hud.tc.squad.size() > 1u ? TcMarkOf::Squad : TcMarkOf::Us, cx + x, cy + y, zoom, 1.0f, minimap ? 0.0f : (hud.yaw - heading) / 6.2831853f);
    }
}

// A strip of 56 degrees under the map; three units to a degree.
void TcHud::Compass(const RenderFrameData&) {
    const float cx = L(82.0f), y = B(700.0f);
    float deg = std::atan2(fwd_.x, fwd_.z) * 57.29578f;
    if (deg < 0.0f) deg += 360.0f;
    c_.PushClip(L(-3.0f), y - U(8.0f), U(170.0f), U(30.0f));
    auto at = [&](float d) {
        float e = d - deg;
        while (e > 180.0f) e -= 360.0f;
        while (e < -180.0f) e += 360.0f;
        return e;
    };
    const Vec4 tick{0.72f, 0.90f, 1.0f, 0.75f};
    const float t = std::max(1.0f, U(0.9f));
    c_.Rect(L(-3.0f), y - U(1.0f), U(170.0f), t, Fade(tick, 0.45f));
    const int first = static_cast<int>(std::floor((deg - 30.0f) / 2.0f));
    for (int i = first; i < first + 32; ++i) {
        const float e = at(static_cast<float>(i) * 2.0f);
        const float edge = Sat((29.0f - std::fabs(e)) / 7.0f);
        c_.Rect(cx + U(e * 3.0f) - t * 0.5f, y + U(1.0f), t, U((i % 5) == 0 ? 6.0f : 3.5f), Fade(tick, edge));
    }
    static constexpr const char* kIds[8] = {"ID_H_NORTH_SHORT", "ID_H_NORTH_EAST_SHORT", "ID_H_EAST_SHORT", "ID_H_ SOUTH_EAST_SHORT",
                                            "ID_H_SOUTH_SHORT", "ID_H_ SOUTH_WEST_SHORT", "ID_H_WEST_SHORT", "ID_H_NORTH_WEST_SHORT"};
    static constexpr const char* kNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    for (int i = 0; i < 8; ++i) {
        const float e = at(static_cast<float>(i) * 45.0f);
        if (std::fabs(e) > 33.0f) continue;
        const float edge = Sat((31.0f - std::fabs(e)) / 6.0f);
        const bool main = (i & 1) == 0;
        const float bw = U(main ? 13.0f : 19.0f), bh = U(main ? 15.0f : 12.0f), bx = cx + U(e * 3.0f) - bw * 0.5f;
        c_.Rect(bx - U(1.5f), y - U(1.5f), bw + U(3.0f), bh + U(3.0f), {0.45f, 0.76f, 1.0f, 0.22f * edge});
        c_.Rect(bx, y, bw, bh, {0.92f, 0.98f, 1.0f, 0.82f * edge});
        TcTextStyle st = St(TcLook::Plain, TcFace::MenuBold, main ? 15.0f : 11.5f, edge);
        st.color = {0.0f, 0.10f, 0.20f, 0.85f * edge};
        c_.Text(cx + U(e * 3.0f), y + bh * 0.5f + st.size * 0.36f, st, Txt(kIds[i], kNames[i]), 1);
    }
    c_.Triangle(cx - U(5.0f), y - U(7.5f), cx + U(5.0f), y - U(7.5f), cx, y - U(1.0f), {0.95f, 1.0f, 1.0f, 0.95f});
    c_.PopClip();
}

void TcHud::Tickets(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    struct Row { const char* name; int value; bool friendly; bool bleeds; int slot; };
    Row rows[4];
    int n = 0;
    const uint8_t foe = team_ == 2u ? 1u : 2u;
    if (m.mode == static_cast<uint8_t>(GameMode::SquadDeathmatch)) {
        for (int k = 0; k < 4; ++k) { // the own squad on top, then the others in their order
            const uint8_t s = static_cast<uint8_t>(k == 0 ? side_ : k < side_ ? k : k + 1);
            rows[n++] = {Txt(TcSideId(s), TcSquadName(s)), TcTicketsOf(m, s), k == 0, false, s};
        }
    } else if (hud.rush_active) {
        const uint8_t att = m.attackers == 2u ? 2u : 1u;
        rows[n++] = {Txt("ID_H_RUSH_ATTACKERS_SHORT", "ATT"), m.tickets[att], att == team_, false, att};
    } else {
        rows[n++] = {team_ == 2u ? "RU" : "US", m.tickets[team_], true, (m.bleeding_teams & (1u << (team_ - 1u))) != 0u, team_};
        rows[n++] = {foe == 2u ? "RU" : "US", m.tickets[foe], false, (m.bleeding_teams & (1u << (foe - 1u))) != 0u, foe};
    }
    TiltLeft(L(-4.0f), B(530.0f));
    const TcTextStyle probe = St(TcLook::Hud, TcFace::HudMedium, 16.0f);
    float name_w = 0.0f, value_w = 0.0f;
    char buf[4][12];
    for (int i = 0; i < n; ++i) {
        std::snprintf(buf[i], sizeof(buf[i]), "%d", rows[i].value);
        name_w = std::max(name_w, c_.TextWidth(St(TcLook::Hud, TcFace::MenuMedium, 16.0f), rows[i].name) / s_);
        value_w = std::max(value_w, c_.TextWidth(probe, buf[i]) / s_);
    }
    const float r = std::clamp(8.0f + name_w + (n > 2 ? 9.0f : 4.0f) + value_w, 80.0f, 112.0f) - 4.0f;
    int most = std::max(1, m.tickets_max);
    if (m.tickets_max <= 0) for (int i = 0; i < n; ++i) most = std::max(most, rows[i].value); // Gun Master has no score to reach
    const float total = static_cast<float>(most);
    for (int i = 0; i < n; ++i) {
        const Row& row = rows[i];
        const float y = B(503.0f - 19.0f * static_cast<float>(n - 1 - i));
        const TcLook look = row.friendly ? TcLook::Friend : TcLook::Enemy;
        const float base = y + U(20.0f);
        // Losing tickets to flags: the row beats
        const float beat = row.bleeds ? 0.62f + 0.38f * std::cos(time_ * 6.5f) : 1.0f;
        c_.Text(L(3.0f), base, St(look, TcFace::MenuMedium, 16.0f), row.name);
        c_.Text(L(r - 3.0f), base, St(look, TcFace::HudMedium, 16.0f, beat), buf[i], 2);

        float& shown = ticket_fill_[row.slot & 3];
        const float want = Sat(static_cast<float>(row.value) / total);
        shown += (want - shown) * Sat(dt_ * 4.0f);
        const float fx = L(r), fw = U(166.0f - r);
        c_.Stretch(c_.SpriteId(row.friendly ? "hudprogress/#22" : "hudprogress/#25"), fx, y + U(2.0f), fw, U(25.0f), {1.0f, 1.0f, 1.0f, 1.0f});
        const float inner = fw * (68.0f / 90.0f) + U(6.0f);
        const float ix = fx + fw * (11.0f / 90.0f) - U(3.0f);
        const float len = inner * shown;
        if (len > 1.0f) {
            const Vec4 lit = row.friendly ? Vec4{0.62f, 0.88f, 0.97f, 0.82f * beat} : TcEnemyTint({1.0f, 0.78f, 0.50f, 0.82f * beat});
            const Vec4 glow = row.friendly ? Vec4{0.10f, 0.50f, 0.85f, 0.35f} : TcEnemyTint({1.0f, 0.38f, 0.05f, 0.35f});
            c_.Rect(ix, y + U(7.0f), len, U(11.0f), Fade(glow, beat));
            c_.GradientV(ix, y + U(8.5f), len, U(8.0f), lit, Fade(lit, 0.92f));
            const float sweep = std::fmod(time_ * 0.35f + 0.3f * static_cast<float>(i), 1.6f);
            if (sweep < 1.0f) {
                const float sw = std::min(U(26.0f), len);
                const float sx = ix + (len - sw) * sweep;
                c_.GradientH(sx, y + U(8.5f), sw * 0.5f, U(8.0f), {1, 1, 1, 0.0f}, {1, 1, 1, 0.22f * beat});
                c_.GradientH(sx + sw * 0.5f, y + U(8.5f), sw * 0.5f, U(8.0f), {1, 1, 1, 0.22f * beat}, {1, 1, 1, 0.0f});
            }
        }
    }
    c_.ClearTilt();
}

void TcHud::Objectives(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    struct Item { const char* icon; char letter[4]; TcLook look; float alpha; float flash; };
    Item items[12];
    int n = 0;
    const bool rush = hud.rush_active && hud.rush_mcom_count > 0u;
    if (rush) {
        for (uint32_t i = 0u; i < std::min<uint32_t>(hud.rush_mcom_count, 8u) && n < 8; ++i) {
            const RushMcomState& mc = hud.rush_mcoms[i];
            if (mc.sector != hud.rush_sector || hud.tc.base_opens_sec > 0.0f) continue;
            const bool attack = hud.tc.attackers == team_;
            Item& it = items[n++];
            it.icon = attack ? "iconsingame/mc_iconsingamesmall/enemyflag" : "iconsingame/mc_iconsingamesmall/friendlyflag";
            it.letter[0] = mc.label[0] ? mc.label[0] : static_cast<char>('A' + i % 2u);
            it.letter[1] = '\0';
            it.look = attack ? TcLook::Enemy : TcLook::Friend;
            it.alpha = mc.state == 1u && Blink(4.0f) ? 0.35f : 1.0f;
            it.flash = 0.0f;
            if (mc.state == 2u) it.icon = nullptr; // of one that is gone only the letter stays
        }
    } else {
        for (size_t i = 0u; i < f.control_points.size() && n < 12; ++i) {
            const FlagInfo fi = Flag(f, i);
            if (fi.base) continue;
            const ControlPointState& cp = f.control_points[i];
            Item& it = items[n++];
            const bool ours = cp.owner_team == static_cast<int32_t>(team_);
            it.icon = cp.owner_team == 0 ? "iconsingame/mc_iconsingamesmall/neutralflag"
                                         : (ours ? "iconsingame/mc_iconsingamesmall/friendlyflag" : "iconsingame/mc_iconsingamesmall/enemyflag");
            std::memcpy(it.letter, fi.letter, sizeof(it.letter));
            it.look = cp.owner_team == 0 ? TcLook::Neutral : (ours ? TcLook::Friend : TcLook::Enemy);
            it.alpha = fi.attacked && Blink() ? 0.35f : 1.0f;
            it.flash = i < 16u ? Sat(1.0f - flag_changed_[i] / 1.2f) : 0.0f;
        }
    }
    if (n == 0) return;
    TiltLeft(L(-4.0f), B(459.0f));
    const float y = B(rush ? 493.0f : 473.0f);
    const float step = std::min(25.0f, 175.0f / static_cast<float>(n)); // TC has seven flags at most
    const float x0 = 82.0f - step * 0.5f * static_cast<float>(n - 1);
    for (int i = 0; i < n; ++i) {
        const float x = L(x0 + step * static_cast<float>(i));
        const Item& it = items[i];
        if (it.icon) c_.Icon(c_.SpriteId(it.icon), x, y, 1.0f + 0.5f * it.flash, {1.0f, 1.0f, 1.0f, it.alpha});
        TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 14.0f, it.alpha);
        c_.Text(x, y + st.size * 0.355f, st, it.letter, 1);
    }
    c_.ClearTilt();
}

// One value (of 256) per picture of TC's movies, which show 30 a second. The last one stays.
template <size_t N>
static float At(const uint16_t (&v)[N], float picture) {
    return static_cast<float>(v[static_cast<size_t>(std::clamp(picture, 0.0f, static_cast<float>(N - 1u)))]) / 256.0f;
}

// TC's list of objectives in the upper left corner, its "ObjectiveMessage": a header flickers on, then comes line by line what
// there is to do. What has been done is struck through.
void TcHud::ObjectiveList(const RenderFrameData& f) {
    static constexpr uint16_t kBarIn[] = {220, 256, 200, 0, 256, 0, 205, 213, 221, 227, 233, 239, 243, 247, 250, 253, 255, 256, 256};
    static constexpr uint16_t kBarInTall[] = {105, 151, 256, 256, 195, 195, 177, 189, 202, 212, 220, 228, 236, 243, 248, 251, 253, 256, 256};
    static constexpr uint16_t kBarOn[] = {256, 256, 256, 256, 256, 256, 232, 159, 38, 38, 38, 38, 38};
    static constexpr uint16_t kBarOut[] = {256, 254, 250, 241, 230, 216, 198, 177, 54, 223, 212, 128, 228, 0};
    static constexpr uint16_t kBarOutTall[] = {256, 256, 251, 246, 236, 225, 212, 195, 195, 195, 172, 151, 72, 0};
    static constexpr uint16_t kHeadIn[] = {0, 64, 32, 0, 128, 85, 43, 0, 225, 206, 157, 113, 90, 84, 106, 128, 108, 87, 67, 46, 26, 46, 67, 87, 108, 128, 108, 87, 67, 46, 26, 46, 67, 87, 108, 128};
    static constexpr float kHeadDrop[] = {7.0f, 7.0f, 1.5f, -4.0f, 5.0f, 2.0f, -1.0f, -4.0f, 2.0f, 1.75f, 1.05f, 0.4f, 0.1f, 0.0f};
    static constexpr uint16_t kHeadOut[] = {192, 188, 176, 157, 129, 94, 51, 0};
    static constexpr uint16_t kRowOut[] = {256, 164, 92, 41, 10, 0};
    static constexpr uint16_t kFlash[] = {0, 36, 57, 64, 55, 46, 37, 27, 18, 9, 0, 36, 57, 64, 55, 46, 37, 27, 18, 9, 0};
    static constexpr uint16_t kStruck[] = {256, 225, 197, 171, 147, 126, 107, 90, 76, 64};
    const PlayerHudState& hud = f.hud;
    const TcObjectiveList& o = hud.tc.objectives;
    const float p = (o.age_sec - 0.1f) * 30.0f, out = (o.age_sec - o.Leaves()) * 30.0f;
    const bool card = hud.tc.kill_card.active && (!hud.player_alive || hud.tc.life != TcLifeState::Alive); // it stands in the same corner
    if (o.lines.empty() || p < 0.0f || o.age_sec >= o.Gone() || card) return;

    const auto style = [&](bool sub, float a) { return St(TcLook::Hud, TcFace::MenuMedium, sub ? 18.0f : 28.0f, a); };
    float wide = U(448.0f);
    std::vector<std::string> words;
    for (const TcObjectiveLine& l : o.lines) {
        words.push_back(Upper(Txt(l.id, l.text)));
        wide = std::max(wide, U(l.sub ? 69.0f : 43.0f) + c_.TextWidth(style(l.sub, 1.0f), words.back()));
    }
    const float x = L(0.0f), y = T(0.0f), tall = 45.0f + 36.0f * static_cast<float>(o.lines.size());
    const float stays = out < 0.0f ? 1.0f : At(kRowOut, out);
    TiltLeft(x, y, 5.0f, -15.0f);
    {   // the dark glass reaches a little over its box on every side
        const float gw = wide + U(20.0f), gh = U(tall);
        Glass(x - U(5.0f) - gw / 40.0f, y - gh / 8.5f, gw * 1.05f, gh * (1.0f + 1.0f / 4.25f), Sat(p / 4.0f) * stays, false);
    }
    {   // the header: a gray bar that blinks slowly
        const float loop = p < 19.0f ? 0.0f : std::fmod(p - 19.0f, 13.0f);
        const float a = out >= 0.0f ? At(kBarOut, out) : (p < 19.0f ? At(kBarIn, p) : At(kBarOn, loop));
        const float h = U(23.4f) * (out >= 0.0f ? At(kBarOutTall, out) : At(kBarInTall, p));
        c_.Stretch(c_.SpriteId("hudtextures/header/vertline"), x + U(4.0f), y + U(23.0f) - h * 0.5f, wide - U(28.0f), h, {1.0f, 1.0f, 1.0f, 0.5f * a});
        const float q = p - 24.0f;
        TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 14.0f);
        st.color = Rgb(0, 50, 100, out >= 0.0f ? At(kHeadOut, out) : (q < 0.0f ? 0.0f : At(kHeadIn, q)));
        st.glow = {{0.0f, 0.0f, 0.0f, 0.5f * st.color.w}, 5.0f, 1.0f};
        const float drop = out >= 0.0f ? std::min(4.0f, out * 4.0f / 7.0f) : kHeadDrop[static_cast<size_t>(std::clamp(q, 0.0f, 13.0f))];
        if (st.color.w > 0.0f) c_.Text(x + U(14.0f), y + U(28.0f + drop), st, Txt("ID_H_INCOMING_PRIORITY_TRANSMISSION", "// INCOMING PRIORITY TRANSMISSION"));
    }
    const bool fresh = o.done_sec > 0.0f || std::none_of(o.lines.begin(), o.lines.end(), [](const TcObjectiveLine& l) { return l.done; });
    for (size_t i = 0u; i < o.lines.size(); ++i) {
        const TcObjectiveLine& l = o.lines[i];
        const float here = (o.age_sec - o.LineAt(i)) * 30.0f, ready = (o.age_sec - o.Complete()) * 30.0f;
        if (here < 0.0f) break;
        const float struck = !l.done ? -1.0f : (l.was_done ? 99.0f : ready - o.done_sec * 30.0f);
        const auto grown = [](float k) { k = 1.0f - Sat(k / 9.0f); return 1.0f - k * k; };
        const float in = grown(std::floor(here)), to = struck < 0.0f ? 0.0f : grown(std::floor(struck));
        const float ry = y + U(35.0f + 36.0f * static_cast<float>(i));
        const int box = c_.SpriteId("hudtextures/gradients/gradmsg");
        const float bw = (wide + U(20.0f)) * 1.05f - U(30.0f), bx = x + U(224.0f) - bw * 0.5f;
        c_.Stretch(box, bx, ry, bw, U(40.0f), {0.0f, 0.196f, 0.196f, 0.30f * in * stays});
        if (l.sub && !l.done && fresh && ready >= 0.0f && ready < 20.0f) c_.Stretch(box, bx, ry, bw, U(40.0f), {1.0f, 1.0f, 1.0f, At(kFlash, ready) * stays});
        const float small = l.sub ? 0.5f : 0.42f, pop = struck < 0.0f ? in : (l.was_done ? in : to);
        const std::string icon = std::string(l.sub ? "iconsingame/mc_iconobjectivemessagesmall/" : "iconsingame/mc_iconobjectivemessagebig/") + (struck < 0.0f ? "active" : "complete");
        c_.Icon(c_.SpriteId(icon.c_str()), x + U(l.sub ? 50.0f : 19.0f), ry + U(l.sub ? 18.0f : 20.0f), lerp(small, 1.0f, pop), {1.0f, 1.0f, 1.0f, pop * stays});
        const float a = in * (struck < 0.0f ? 1.0f : lerp(1.0f, 0.557f, to)) * stays;
        const float tx = x + U((l.sub ? 67.0f : 41.0f) + 5.0f * (1.0f - in));
        const float tw = c_.Text(tx, ry + U(l.sub ? 24.7f : 30.0f), style(l.sub, a), words[i]);
        if (struck >= 0.0f) { // the stroke comes from both ends
            const float whole = tw + U(5.0f), half = whole * 0.5f * to, sx = x + U(l.sub ? 65.0f : 40.0f), sy = ry + U(l.sub ? 17.0f : 18.0f);
            const Vec4 c{1.0f, 1.0f, 1.0f, At(kStruck, struck) * in * stays};
            c_.Rect(sx, sy, half, U(2.0f), c);
            c_.Rect(sx + whole - half, sy, half, U(2.0f), c);
        }
    }
    c_.ClearTilt();
    list_bottom_ = tall; // the chat comes back up when the last of it is gone
}

// TC's short lines at the right edge, its "TooltipMessage": what has just happened, a key and what it would do, or what the gadget
// is for that has just been taken into the hands. The latest one takes the place of what stood there.
void TcHud::Tooltip(const RenderFrameData& f) {
    constexpr float kHeldFor = 2.0f; // DisplayTime of uiweapontooltiplogic's messages
    static constexpr float kSlide[] = {50.0f, 7.7f, 3.6f, 1.8f, 0.9f, 0.45f, 0.2f, 0.0f};
    static constexpr uint16_t kOut[] = {256, 90, 256, 128, 256, 151, 46, 0};
    const TcTooltip& t = f.hud.tc.tooltip;
    const bool hints = f.hud.tc.key_hints;
    const char* keys[3] = {};
    std::string words[3];
    size_t rows = 0u;
    const auto row = [&](const char* key_name, const char* id, const char* text) {
        keys[rows] = key_name;
        words[rows++] = Upper(Txt(id, text));
    };
    float age = t.age_sec, life = t.life_sec;
    if (life <= 0.0f || age >= life + TcTooltip::kLeaves || (t.key[0][0] && !hints)) age = 99.0f;
    if (hints && told_age_ < std::min(age, kHeldFor + TcTooltip::kLeaves)) {
        age = told_age_;
        life = kHeldFor;
        const TcUiName name = TcGadgetUi(told_, team_);
        row("", name.name_id, name.name);
        for (const TcHeldLine& l : TcHeldLines(told_, team_, f.hud.tc.c4_as_in_tc)) if (l.id[0]) row(l.key, l.id, l.words);
    } else if (age < 99.0f) {
        row(t.key[0], t.id[0], t.text[0]);
        if (t.id[1][0] || t.text[1][0]) row(t.key[1], t.id[1], t.text[1]);
    } else {
        return;
    }
    const float p = age * 30.0f, out = (age - life) * 30.0f;
    const float a = out < 0.0f ? 1.0f : At(kOut, out);
    const TcTextStyle st = St(TcLook::Hud, TcFace::MenuMedium, 22.0f, a);
    float key = 0.0f, longest = 0.0f;
    for (size_t k = 0u; k < rows; ++k) {
        longest = std::max(longest, c_.TextWidth(st, words[k]));
        if (keys[k][0]) key = std::max(key, std::max(U(25.0f), c_.TextWidth(st, OwnKey(keys[k])) + U(14.7f)));
    }
    const float from = key > 0.0f ? U(17.0f) + key + U(17.0f) : U(51.0f), wide = std::max(U(240.0f), from + longest);
    const float height = 12.0f + 35.0f * static_cast<float>(rows), x = R(1280.0f) - wide - U(55.0f), y = B(503.0f - height);
    TiltRight(R(1280.0f), B(360.0f), -5.0f, 15.0f);
    {
        const float gw = wide + U(85.0f), gh = U(height);
        Glass(x - U(5.0f) - gw / 40.0f, y - U(10.0f) - gh / 8.5f, gw * 1.05f, gh * (1.0f + 1.0f / 4.25f), std::min(a, Sat((p + 1.0f) / 4.0f)), true);
    }
    for (size_t k = 0u; k < rows; ++k) {
        const float q = p - 5.0f * static_cast<float>(k);
        if (q < 0.0f) break;
        const float slide = U(kSlide[static_cast<size_t>(std::min(q, 7.0f))]), cy = y + U(13.0f + 35.0f * static_cast<float>(k));
        if (keys[k][0]) KeyCap(x + U(17.0f) + slide, cy, keys[k], 22.0f, a, TcLook::Hud, 23.9f);
        c_.Text(x + from + slide, cy + U(22.0f * 0.36f), st, words[k]);
    }
    c_.ClearTilt();
}

void TcHud::SquadList(const RenderFrameData& f) {
    const TcMatchHud& m = f.hud.tc;
    if (m.squad.size() < 2u) return;
    static constexpr float kRows[4] = {0.0f, 20.0f, 41.0f, 62.0f};
    int row = 0;
    const int count = static_cast<int>(std::min<size_t>(m.squad.size(), 4u));
    for (const TcSquadMate& mate : m.squad) {
        if (row >= count) break;
        const float dy = kRows[row + (4 - count)];
        ++row;
        const bool dead = mate.life == TcLifeState::Dead;
        const bool down = mate.life == TcLifeState::ManDown || mate.life == TcLifeState::ReviveOffered;
        const float a = dead ? 0.5f : 1.0f;
        const float y = B((m.gun.list.empty() ? 634.0f : 620.0f) + dy), x = L(191.5f); // the row of weapons needs the bottom line
        const char* icon = dead || (down && Blink(2.0f)) ? "iconsingame/mc_iconsingamesmall/dead" : ClassIcon(mate.cls);
        if (mate.spy && !dead && !down) SpyMark(x, y, 0.75f, a);
        else c_.Icon(c_.SpriteId(icon), x, y, 1.0f, {1.0f, 1.0f, 1.0f, a});
        static constexpr const char* kGoodAt[8] = {nullptr, "speedboost", "ammoboost", "explosiveresistboost", "explosiveboost", "spressboost", "supressresistboost", "grenadeboost"};
        if (const char* const boost = kGoodAt[mate.spec & 7u]) {
            char sprite[64];
            std::snprintf(sprite, sizeof(sprite), "iconsingame/mc_iconsingamesmall/%s", boost);
            c_.Icon(c_.SpriteId(sprite), L(212.5f), y, 1.0f, TcSquadTint({0.84f, 1.0f, 0.38f, a})); // white ones, which TC paints in the squad's green
        }
        float tx = L(225.0f);
        if (mate.leader) {
            c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamesmall/squadleader"), L(235.3f), y, 0.85f, {1.0f, 1.0f, 1.0f, a});
            tx = L(247.0f);
        }
        const float w = c_.Text(tx, y + U(5.4f), St(TcLook::Squad, TcFace::MenuMedium, 15.0f, a), mate.name);
        if (dead && mate.respawn_sec > 0.5f) {
            char t[8];
            std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(mate.respawn_sec)));
            c_.Text(tx + w + U(8.0f), y + U(6.0f), St(TcLook::Squad, TcFace::HudMedium, 14.0f, a), t);
        }
        const bool ai = mate.soldier >= 0 && m.IsAi(mate.soldier);
        if (ai) AiMark(tx + w + U(12.0f) + (dead && mate.respawn_sec > 0.5f ? U(18.0f) : 0.0f), y, 6.4f, a);
        if (mate.in_combat && !dead && !down) {
            c_.Disc(tx + w + U(ai ? 26.0f : 9.0f), y, U(2.6f), Rgb(255, 150, 60, 0.95f));
        }
    }
}

// ---------------------------------------------------------------------------
// Bottom right: health, ammo, fire mode, gadgets
// ---------------------------------------------------------------------------

void TcHud::Ammo(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    if (hud.in_vehicle_idx >= 0) return;
    TiltRight(R(1194.0f), B(669.0f));
    const float x0 = R(1105.0f), y0 = B(627.0f);
    Glass(x0 - U(12.0f), y0, U(187.0f), U(80.0f), 1.0f, true);

    const KitEquipSlot slot = static_cast<KitEquipSlot>(hud.active_slot);
    int clip = hud.ammo, reserve = hud.reserve_ammo;
    bool counts = true, single = false;
    switch (slot) {
    case KitEquipSlot::Primary: break;
    case KitEquipSlot::Sidearm: clip = hud.sidearm_ammo; reserve = hud.sidearm_reserve; break;
    case KitEquipSlot::Gadget1: clip = hud.gadget1_ammo; reserve = std::max(0, hud.gadget1_max_ammo); single = true; break;
    case KitEquipSlot::Gadget2: clip = hud.gadget2_ammo; reserve = std::max(0, hud.gadget2_max_ammo); single = true; break;
    case KitEquipSlot::Gadget3: clip = hud.gadget3_ammo; reserve = std::max(0, hud.gadget3_max_ammo); single = true; break;
    case KitEquipSlot::Grenade: clip = static_cast<int>(hud.grenades); reserve = static_cast<int>(hud.max_grenades); single = true; break;
    default: counts = false; break;
    }
    if (single && reserve <= 0) counts = false;   // tools without rounds: repair tool, defibrillator
    if (single && counts && slot != KitEquipSlot::Grenade) { // what is in the tube or in the hand, and what is left besides
        const int all = clip;
        clip = m.tube >= 0 ? m.tube : std::min(1, all);
        reserve = all - clip;
    }
    char a[12], b[12];
    if (counts) {
        std::snprintf(a, sizeof(a), "%d", clip);
        std::snprintf(b, sizeof(b), "%d", reserve);
    } else {
        std::snprintf(a, sizeof(a), "---");
        b[0] = '\0';
    }
    const bool gun = slot == KitEquipSlot::Primary || slot == KitEquipSlot::Sidearm;
    const int full = std::max(1, slot == KitEquipSlot::Sidearm ? hud.sidearm_max_ammo : hud.max_ammo);
    const bool dry = gun && static_cast<float>(clip) <= m.low_ammo01 * static_cast<float>(full);
    TcTextStyle big = St(dry ? TcLook::Warning : TcLook::Hud, TcFace::HudMedium, 43.0f);
    big.glow.blur = 10.0f;
    big.glow.strength = 1.5f;
    c_.Text(R(1190.0f), B(671.7f), big, a, 2);
    if (b[0]) {
        c_.Text(R(1196.0f), B(669.0f), St(TcLook::Hud, TcFace::HudMedium, 18.0f), "/");
        const bool out = gun && reserve == 0;
        c_.Text(R(1246.0f), B(670.8f), St(out ? TcLook::Warning : TcLook::Hud, TcFace::HudMedium, 21.0f), b, 2);
    }

    // Hand grenades
    char g[8];
    std::snprintf(g, sizeof(g), "%u", hud.grenades);
    c_.Text(R(1117.0f), B(695.0f), St(hud.grenades ? TcLook::Hud : TcLook::Dim, TcFace::MenuMedium, 20.0f, hud.grenades ? 1.0f : 0.6f), "Gx");
    c_.Text(R(1155.0f), B(695.0f), St(hud.grenades ? TcLook::Hud : TcLook::Dim, TcFace::HudMedium, 21.0f, hud.grenades ? 1.0f : 0.6f), g, 2);

    // Fire modes, the chosen one lit. [V] steps through them.
    if (gun) {
        const bool sidearm = slot == KitEquipSlot::Sidearm;
        const int lit = sidearm ? 0 : (m.fire_mode == TcFireMode::Auto ? 2 : (m.fire_mode == TcFireMode::Burst ? 1 : 0));
        static constexpr const char* kIcons[3] = {"hudtextures/misc/single", "hudtextures/misc/burst", "hudtextures/misc/auto"};
        static constexpr float kY[3] = {656.0f, 644.0f, 632.0f};
        for (int i = 0; i < 3; ++i) {
            const float pop = i == lit ? 1.0f + 0.35f * Sat(1.0f - mode_age_ / 0.25f) : 1.0f;
            c_.Icon(c_.SpriteId(kIcons[i]), R(1277.0f), B(kY[i] + 6.0f), pop, {1.0f, 1.0f, 1.0f, i == lit ? 1.0f : 0.15f});
        }
    }

    // The bolts of a crossbow in place of the fire modes: the one on it lit, the others half
    if (single && counts && m.bolts != 0u) {
        for (int i = 0, n = 0; i < kCrossbowBolts; ++i) {
            if (((m.bolts >> i) & 1u) == 0u) continue;
            const float side = U(32.0f), y = B(644.0f + 17.0f * static_cast<float>(n++));
            c_.Picture(c_.ImageId(kTcBoltMarks[i]), R(1265.0f) - side * 0.5f, y - side * 0.5f, side, side, {1.0f, 1.0f, 1.0f, i == m.bolt ? 1.0f : 0.5f});
        }
    }

    // Reload hint, or the name of what was just taken in hand
    const bool reloading = hud.reload_progress > 0.001f;
    if (dry && !reloading && reserve > 0) {
        if (f.hud.tc.reload_hint && Blink(1.6f)) {
            KeyText(R(1217.0f), B(689.0f), {}, "R", Txt("ID_H_RELOAD_HINT", "RELOAD"), 15.0f, 0.95f);
        }
    } else if (reloading) {
        const float w = U(88.0f), x = R(1172.0f), y = B(688.0f);
        c_.Rect(x, y, w, U(4.0f), {0.18f, 0.40f, 0.47f, 0.45f});
        c_.Rect(x - U(1.0f), y - U(1.0f), w * Sat(hud.reload_progress) + U(2.0f), U(6.0f), {0.20f, 0.60f, 0.95f, 0.30f});
        c_.Rect(x, y, w * Sat(hud.reload_progress), U(4.0f), {0.90f, 0.98f, 1.0f, 0.95f});
    }
    c_.ClearTilt();
}

void TcHud::Health(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    TiltRight(R(1193.0f), B(605.0f));
    const float hp = std::max(0.0f, hud.hp);
    const bool low = hp < 35.0f;
    Glass(R(1093.0f), B(583.0f), U(175.0f), U(40.0f), 1.0f, true);

    // Heartbeat: a bright point runs over the strip and leaves its trace, faster when hurt.
    const float ex = R(1099.0f), ew = U(98.0f), ey = B(603.0f);
    const Vec4 tint = low ? Vec4{1.0f, 0.35f, 0.22f, 1.0f} : Vec4{0.45f, 0.76f, 1.0f, 1.0f};
    c_.GradientH(ex - U(4.0f), B(588.0f), ew + U(8.0f), U(30.0f), Fade(tint, 0.05f), Fade(tint, 0.20f));
    const float hurry = 1.0f - Sat(hp / 100.0f);
    heart_phase_ += dt_ * (0.62f + 0.75f * hurry + (hud.sprinting ? 0.25f : 0.0f));
    if (heart_phase_ > 1000.0f) heart_phase_ -= 1000.0f;
    auto wave = [&](float t) {      // one beat over 0..1
        auto bump = [&](float c, float w, float h) { const float d = (t - c) / w; return h * std::exp(-d * d); };
        return bump(0.18f, 0.035f, 0.14f) - bump(0.285f, 0.012f, 0.16f) + bump(0.31f, 0.014f, 1.0f)
             - bump(0.34f, 0.014f, 0.34f) + bump(0.52f, 0.05f, 0.24f);
    };
    const float head = std::fmod(heart_phase_ * 0.5f, 1.0f);   // two beats across the strip
    constexpr int kSteps = 56;
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= kSteps; ++i) {
        const float u = static_cast<float>(i) / kSteps;
        const float x = ex + ew * u;
        const float y = ey - U(13.0f) * wave(std::fmod(u * 2.0f, 1.0f));
        if (i > 0) {
            float age = head - u;
            if (age < 0.0f) age += 1.0f;
            const float a = std::pow(1.0f - age, 1.6f);
            if (a > 0.02f) {
                c_.Line(px, py, x, y, U(5.0f), Fade(tint, 0.22f * a));
                c_.Line(px, py, x, y, std::max(1.2f, U(1.7f)), {0.88f, 0.97f, 1.0f, 0.95f * a});
            }
        }
        px = x;
        py = y;
    }

    const TcLook look = low ? TcLook::Warning : TcLook::Hud;
    const float a = low ? 0.70f + 0.30f * std::cos(heart_phase_ * 6.2832f) : 1.0f;
    char t[8];
    std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(hp)));
    c_.Text(R(1247.0f), B(611.0f), St(look, TcFace::HudMedium, 21.0f, a), t, 2);
    c_.Text(R(1250.0f), B(611.0f), St(look, TcFace::HudMedium, 16.0f, a), "%");
    c_.ClearTilt();
}

// The two gadgets with what is left of them, and lamp, laser, bipod and spawn protection.
void TcHud::Gadgets(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    if (hud.in_vehicle_idx >= 0) return;
    TiltRight(R(1194.0f), B(669.0f));
    struct Slot { KitEquipSlot slot; KitGadgetId id; int left, most; float wait; const char* key; };
    const Slot slots[2] = {
        {KitEquipSlot::Gadget1, hud.gadget1_id, hud.gadget1_ammo, hud.gadget1_max_ammo, hud.gadget1_cooldown, "3"},
        {KitEquipSlot::Gadget2, hud.gadget2_id, hud.gadget2_ammo, hud.gadget2_max_ammo, hud.gadget2_cooldown, "4"}};
    // Key, picture and number of each gadget, left of the ammunition
    const float x = R(1099.0f);
    for (const Slot& g : slots) {
        const TcUiName ui = TcGadgetUi(g.id, team_);
        if (g.id == KitGadgetId::None || !ui.picture[0]) continue;
        if (!m.gun.list.empty() && (g.slot != KitEquipSlot::Gadget1 || m.gun.list[std::min<size_t>(m.gun.level, m.gun.list.size() - 1u)].held != 2u)) continue;
        if ((m.spy.company && g.id != KitGadgetId::Claymore) || (m.spy.on && g.id != KitGadgetId::RadioBeacon)) continue; // has left the rest at home
        const bool held = hud.active_slot == static_cast<uint8_t>(g.slot);
        const bool empty = g.most > 0 && g.left <= 0;
        const float a = held ? 1.0f : (empty ? 0.40f : 0.85f);
        const int image = PersistencePicture(ui.picture);
        if (image < 0) continue;
        const float w = U(92.0f), h = U(23.0f), y = B(g.slot == KitEquipSlot::Gadget1 ? 661.0f : 688.0f);
        if (g.most > 0) {
            char t[8];
            std::snprintf(t, sizeof(t), "%d", std::max(0, g.left));
            c_.Text(x, y + U(5.5f), St(empty ? TcLook::Warning : TcLook::Hud, TcFace::HudMedium, 16.0f, a), t, 2);
        }
        c_.Picture(image, x - U(18.0f) - w, y - h * 0.5f, w, h, held ? Vec4{2.0f, 2.3f, 2.5f, a} : Vec4{1.4f, 1.7f, 1.9f, a}); // TC's pictures are dark ones
        c_.Text(x - U(25.0f) - w, y + U(5.0f), St(TcLook::Dim, TcFace::HudMedium, 14.0f, a), OwnKey(g.key), 2);
    }

    // Small lamps above the health panel
    float lx = R(1258.0f);
    const float ly = B(572.0f);
    auto lamp = [&](const char* text, const Vec4& c) {
        const TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 14.0f);
        const float w = c_.TextWidth(st, text) + U(12.0f);
        lx -= w;
        c_.Rect(lx, ly - U(9.0f), w, U(18.0f), Fade(c, 0.22f));
        c_.Rect(lx, ly + U(7.5f), w, U(1.5f), Fade(c, 0.95f));
        TcTextStyle t = st;
        t.color = {0.92f, 0.98f, 1.0f, 0.95f};
        c_.Text(lx + U(6.0f), ly + U(4.8f), t, text);
        lx -= U(5.0f);
    };
    if (hud.laser_sight_on) lamp("LASER", Rgb(110, 230, 90));
    if (m.light_on) lamp("LIGHT", Rgb(235, 235, 190));
    if (hud.bipod_deployed) lamp("BIPOD", Rgb(115, 195, 255));
    else if (m.bipod_ready) lamp("BIPOD READY", Fade(Rgb(115, 195, 255), 0.6f));
    if (m.spawn_protect_sec > 0.0f) lamp("PROTECTED", Rgb(240, 220, 90));
    c_.ClearTilt();
}

void TcHud::VehiclePanel(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    if (hud.in_vehicle_idx < 0) return;
    if (hud.tc.wheel.on) return WheelPanel(f);
    TiltRight(R(1194.0f), B(669.0f));
    Glass(R(1093.0f), B(627.0f), U(187.0f), U(80.0f), 1.0f, true);
    char t[16];
    const TcLook look = hud.vehicle_hp_frac < 0.35f ? TcLook::Warning : TcLook::Hud;
    std::snprintf(t, sizeof(t), "%d%%", static_cast<int>(std::ceil(Sat(hud.vehicle_hp_frac) * 100.0f)));
    c_.Text(R(1259.0f), B(695.0f), St(look, TcFace::HudMedium, 24.0f), t, 2);
    c_.Text(R(1104.0f), B(695.0f), St(TcLook::Hud, TcFace::MenuMedium, 15.0f), Upper(hud.vehicle_name));
    std::snprintf(t, sizeof(t), "%d", hud.veh_primary_ammo);
    c_.Text(R(1190.0f), B(671.7f), St(TcLook::Hud, TcFace::HudMedium, 40.0f), t, 2);
    if (hud.veh_secondary_ammo_max > 0) {
        std::snprintf(t, sizeof(t), "%d", hud.veh_secondary_ammo);
        c_.Text(R(1246.0f), B(670.8f), St(TcLook::Hud, TcFace::HudMedium, 21.0f), t, 2);
    }
    c_.ClearTilt();
}

// ---------------------------------------------------------------------------
// Feeds and messages
// ---------------------------------------------------------------------------

// align: 2 = right edge at x, 1 = centred on x
void TcHud::KillRow(const TcKillRow& r, float x, float y, int align, float alpha) {
    const float size = align == 1 ? 20.0f : 14.0f;
    const TcLook killer = r.by_you || r.by_squad ? TcLook::Squad : TeamLook(r.killer_team); // the player's own name is green too
    const TcLook victim = r.you_died || r.of_squad ? TcLook::Squad : TeamLook(r.victim_team);
    const TcTextStyle ks = St(killer, TcFace::MenuMedium, size, alpha), vs = St(victim, TcFace::MenuMedium, size, alpha), ws = St(align == 1 ? TcLook::Score : TcLook::Neutral, TcFace::MenuMedium, size, alpha);
    const float gap = U(5.0f), hex = size * 0.48f, room = U(2.5f * hex) + gap; // of an AI player's mark, in front of their name
    const auto mark = [&](bool ai, float at) { if (ai) AiMark(at + U(1.25f * hex), y - U(size * 0.357f), hex, alpha); return ai ? room : 0.0f; };
    if (r.killer[0] == '\0' || std::strcmp(r.killer, r.victim) == 0) {
        const char* const gone = Txt("ID_H_MSG_KILLS_ISNO", "IS NO MORE");
        const float ai = r.victim_ai ? room : 0.0f, wv = c_.TextWidth(vs, r.victim) + gap, at = x - (ai + wv + c_.TextWidth(ws, gone)) * (align == 2 ? 1.0f : 0.5f);
        mark(r.victim_ai, at);
        c_.Text(at + ai, y, vs, r.victim);
        c_.Text(at + ai + wv, y, ws, gone);
        return;
    }
    char weapon[32];
    std::snprintf(weapon, sizeof(weapon), "[%s]", r.weapon);
    const float head = r.headshot ? U(size * 0.975f) : 0.0f; // measured in a recording: 12 units on both sides of the mark's middle
    const float wk = c_.TextWidth(ks, r.killer) + gap, ww = c_.TextWidth(ws, weapon) + gap, wv = c_.TextWidth(vs, r.victim);
    float at = x - (wk + ww + head + wv + (r.killer_ai ? room : 0.0f) + (r.victim_ai ? room : 0.0f)) * (align == 2 ? 1.0f : 0.5f);
    at += mark(r.killer_ai, at);
    c_.Text(at, y, ks, r.killer);
    at += wk;
    c_.Text(at, y, ws, weapon);
    at += ww;
    if (r.headshot) c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamesmall/kitrecon"), at + U(size * 0.35f), y - U(size * 0.36f), size / 20.0f, {1.0f, 1.0f, 1.0f, alpha});
    at += head;
    at += mark(r.victim_ai, at);
    c_.Text(at, y, vs, r.victim);
}

// The newest comes in below. Each stays for five seconds, but only until four newer ones are there; then the others move up.
void TcHud::KillFeed(const RenderFrameData& f) {
    const std::vector<TcKillRow>& rows = f.hud.tc.kill_rows;
    if (f.hud.tc.kill_card.active && (!f.hud.player_alive || f.hud.tc.life != TcLifeState::Alive)) return; // covered by the card
    float y = T(95.0f);
    for (size_t i = 0u; i < rows.size(); ++i) {
        if (rows[i].passed) continue;
        const float age = rows[i].age_sec, gone = std::max(age - 5.0f, i + 4u < rows.size() ? rows[i + 4u].age_sec : -1.0f);
        if (gone >= 0.4f) continue;
        const float room = gone <= 0.0f ? 1.0f : 1.0f - EaseOut(gone / 0.4f);
        KillRow(rows[i], R(1206.0f), y + U(14.0f * 0.357f), 2, Sat(age / 0.17f) * (gone > 0.0f ? Sat(1.0f - gone / 0.17f) : 1.0f));
        y += U(18.2f) * room;
    }
}

// ui/assets/chatlog and chatscreen: 400 x 133, all letters 14 high, a message keeps to its own column beside the name, and
// the line for typing always lies at 136.
void TcHud::Chat(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    if (hud.chat_log.empty() && !hud.chat_open) return;
    const float x = L(0.0f);
    const bool card = hud.tc.kill_card.active && (!hud.player_alive || hud.tc.life != TcLifeState::Alive);
    const float top = T(card ? 246.0f : chat_top_); // the card of whoever got the player reaches over it
    const float width = U(400.0f), full = U(132.9f), size = 14.0f;
    const assets::TcUiFont* const font = c_.ui() ? &c_.ui()->fonts[static_cast<size_t>(assets::TcUiFontId::MenuMedium)] : nullptr;
    const float ascent = U(size) * (font ? font->ascent : 0.95f), line = ascent + U(size) * (font ? font->descent : 0.25f);
    struct Row { std::string_view tag, who, text; TcLook look = TcLook::Hud; float alpha = 0.0f, indent = 0.0f, high = 0.0f; };
    std::vector<Row> rows;
    const size_t first = hud.chat_log.size() > 8u ? hud.chat_log.size() - 8u : 0u;
    for (size_t i = first; i < hud.chat_log.size(); ++i) {
        const float age = i < hud.chat_log_times.size() ? std::max(0.0f, time_ - hud.chat_log_times[i]) : 0.0f;
        Row r;
        r.alpha = hud.chat_open ? 1.0f : Sat((11.0f - age) / 2.0f);
        if (r.alpha <= 0.01f) continue;
        std::string_view s = hud.chat_log[i];
        for (const auto& [mark, l] : {std::pair<const char*, TcLook>{"[ALL] ", TcLook::Hud}, {"[TEAM] ", TcLook::Friend}, {"[SQUAD] ", TcLook::Squad}, {"[SERVER] ", TcLook::Enemy}, {"[AI] ", TcLook::Ai}}) {
            if (s.substr(0u, std::strlen(mark)) == mark) { r.tag = s.substr(0u, std::strlen(mark) - 1u); s.remove_prefix(std::strlen(mark)); r.look = l; break; }
        }
        const size_t colon = r.look == TcLook::Enemy ? std::string_view::npos : s.find(": ");
        if (colon != std::string_view::npos && colon < kTcNameRoom + 4u) { r.who = s.substr(0u, colon + 1u); s.remove_prefix(colon + 2u); }
        // What does not fit goes on below
        const TcTextStyle plain = St(TcLook::Plain, TcFace::MenuMedium, size);
        r.indent = U(4.0f) + (r.tag.empty() ? 0.0f : c_.TextWidth(St(r.look, TcFace::MenuMedium, size), r.tag) + U(2.0f)) +
                   (r.who.empty() ? 0.0f : c_.TextWidth(St(r.look, TcFace::MenuBold, size), r.who) + U(4.0f));
        r.high = line;
        for (;;) {
            const float room = width - r.indent;
            size_t cut = s.size();
            if (c_.TextWidth(plain, s) > room) {
                cut = 0u;
                for (size_t p = s.find(' '); p != std::string_view::npos && c_.TextWidth(plain, s.substr(0u, p)) <= room; p = s.find(' ', p + 1u)) cut = p;
                if (cut == 0u) cut = s.size();
            }
            r.text = s.substr(0u, cut);
            rows.push_back(r);
            if (cut >= s.size()) break;
            s.remove_prefix(cut + 1u);
            r.tag = r.who = {};
        }
        rows.back().high += U(4.0f);
    }
    float tall = 0.0f;
    for (const Row& r : rows) tall += r.high;
    size_t gone = 0u;
    for (; gone + 1u < rows.size() && tall > full; ++gone) tall -= rows[gone].high;
    rows.erase(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(gone));
    if (!rows.empty() || hud.chat_open) {
        const float strongest = hud.chat_open ? 1.0f : rows.back().alpha;
        c_.GradientH(x, top, width, hud.chat_open ? U(161.0f) : tall + U(4.0f), {0.0f, 0.10f, 0.17f, 0.48f * strongest}, {0.0f, 0.10f, 0.17f, 0.0f});
    }
    c_.PushClip(x, 0.0f, width, h_);
    float y = top + U(4.0f) + ascent;
    for (const Row& r : rows) {
        float tx = x + U(4.0f);
        if (!r.tag.empty()) tx += c_.Text(tx, y, St(r.look, TcFace::MenuMedium, size, 0.8f * r.alpha), r.tag) + U(2.0f);
        if (!r.who.empty()) c_.Text(tx, y, St(r.look, TcFace::MenuBold, size, r.alpha), r.who);
        TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, size, 0.95f * r.alpha);
        st.glow = {{0.0f, 0.08f, 0.14f, 0.9f * r.alpha}, 3.0f, 1.5f};
        c_.Text(x + r.indent, y, st, r.text);
        y += r.high;
    }
    if (hud.chat_open) {
        static constexpr const char* kTo[3] = {"ALL", "TEAM", "SQUAD"};
        const uint8_t to = hud.chat_channel < 3u ? hud.chat_channel : 0u;
        const TcLook look = to == 2u ? TcLook::Squad : (to == 1u ? TcLook::Friend : TcLook::Hud);
        const float base = top + U(138.0f) + ascent;
        c_.Rect(x + U(2.0f), top + U(136.0f), U(396.0f), U(25.0f), {0.0f, 0.2f, 0.39f, 0.3f});
        TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, size);
        st.glow = {{0.0f, 0.196f, 0.392f, 1.0f}, 4.0f, 1.0f};
        c_.Text(x + U(4.0f), base, St(look, TcFace::MenuMedium, size), kTo[to]);
        std::string typed(hud.chat_input_buf, strnlen(hud.chat_input_buf, sizeof(hud.chat_input_buf)));
        const float over = std::max(0.0f, c_.TextWidth(st, typed) - U(292.0f)); // a long line runs out to the left
        if (Blink(1.2f)) typed += '_';
        c_.PushClip(x + U(92.0f), 0.0f, U(304.0f), h_);
        c_.Text(x + U(94.0f) - over, base, st, typed);
        c_.PopClip();
    }
    c_.PopClip();
}

// "ENEMY KILLED 100" with the running total beside it, and the killer line at the bottom.
void TcHud::ScoreLines(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const bool alive = hud.player_alive && hud.tc.life == TcLifeState::Alive;
    float y = alive ? B(514.0f) : M(514.0f);
    int shown = 0;
    const uint32_t n = std::min<uint32_t>(hud.tc_score_count, 5u);
    const int most = std::any_of(hud.tc.messages.begin(), hud.tc.messages.end(), [](const TcMessage& q) { return q.age_sec < q.life_sec; }) ? 3 : 4;
    for (uint32_t i = 0u; i < n && shown < most; ++i) {
        const TcScoreEvent& e = hud.tc_score_events[i];
        const float a = LifeAlpha(e.age_sec, 3.8f, 0.08f, 0.5f);
        if (a <= 0.0f || e.label[0] == '\0') continue;
        const bool minor = e.is_bonus || e.points < 50;
        const float size = minor ? 18.0f : 24.0f;
        const float in = EaseOut(e.age_sec / 0.25f);
        char pts[16];
        std::snprintf(pts, sizeof(pts), "%d", e.points);
        const std::string label = Upper(std::string_view(e.label, strnlen(e.label, sizeof(e.label))));
        const TcTextStyle st = St(TcLook::Score, minor ? TcFace::MenuMedium : TcFace::MenuBold, size, a);
        const float wp = c_.TextWidth(st, pts), wl = c_.TextWidth(st, label);
        const float right = C(763.0f) + U(24.0f) * (1.0f - in);
        const float flash = Sat(1.0f - e.age_sec / 0.35f);
        c_.Stretch(c_.SpriteId("hudtextures/gradients/gradinter"), right - wp - wl - U(60.0f), y - U(size * 0.36f) - U(22.0f),
                   wp + wl + U(120.0f), U(44.0f), {0.0f, 0.20f + 0.35f * flash, 0.45f + 0.45f * flash, (0.34f + 0.3f * flash) * a});
        c_.Text(right, y, st, pts, 2);
        c_.Text(right - wp - U(8.0f), y, st, label, 2);
        score_bottom_ = y + U(9.0f);
        y += U(minor ? 24.0f : 31.0f);
        ++shown;
    }
    if (hud.tc_streak_points > 0 && hud.tc_streak_timer > 0.0f && shown > 0) {
        const float a = Sat(hud.tc_streak_timer / 0.5f);
        score_total_shown_ += (static_cast<float>(hud.tc_streak_points) - score_total_shown_) * Sat(dt_ * 14.0f);
        if (std::fabs(score_total_shown_ - static_cast<float>(hud.tc_streak_points)) < 1.0f) score_total_shown_ = static_cast<float>(hud.tc_streak_points);
        char t[16];
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(score_total_shown_ + 0.5f));
        const float cx = C(823.0f), cy = alive ? B(505.0f) : M(505.0f);
        const float grow = 1.0f + 0.35f * Sat(1.0f - hud.tc_score_events[0].age_sec / 0.2f);
        c_.Icon(c_.SpriteId("scoreaggregator/#6"), cx, cy, 1.0f, {1.0f, 1.0f, 1.0f, 0.75f * a});
        const TcTextStyle st = St(TcLook::Score, TcFace::MenuBold, 24.0f * grow, a);
        c_.Text(cx, cy + st.size * 0.36f, st, t, 1);
    } else if (hud.tc_streak_points <= 0 || hud.tc_streak_timer <= 0.0f) {
        score_total_shown_ = 0.0f;
    }

    if (!alive) return; // the prompts of a wounded player stand here
    float ky = B(hud.tc.gun.list.empty() ? 695.5f : 668.0f); // above the row of weapons
    int lines = 0;
    const std::vector<TcKillRow>& rows = hud.tc.kill_rows;
    for (size_t i = rows.size(); i-- > 0u && lines < 2;) {
        const TcKillRow& r = rows[i];
        if (!r.by_you && !r.you_died) continue;
        const float a = LifeAlpha(r.age_sec, 5.0f, 0.1f, 0.5f);
        if (a <= 0.0f) continue;
        KillRow(r, C(640.0f), ky - U(20.0f) * EaseOut(r.age_sec / 0.3f) + U(20.0f), 1, a);
        ky -= U(26.0f);
        ++lines;
    }
}

// What the server says to everybody stands in the lower middle, on TC's dark blue ribbon and as it was written. Whatever else there is to
// say is ours and stands above it.
void TcHud::Messages(const RenderFrameData& f) {
    const std::vector<TcMessage>& all = f.hud.tc.messages;
    const bool down = !f.hud.player_alive || f.hud.tc.life != TcLifeState::Alive; // then the ring of the time left stands there
    const float beside = !down && !f.hud.tc.squad.empty() ? w_ - 2.0f * (L(191.5f) + U(200.0f)) : w_; // the list of the squad stands to the left of it
    const float room = std::min({w_ * 0.62f, U(1000.0f), std::max(beside, U(420.0f))});
    float y = down ? M(508.0f) : B(f.hud.tc.gun.list.empty() ? 633.0f : 602.0f); // the squad's list stands higher in Gun Master
    const float above = down ? 0.0f : score_bottom_;
    for (const bool yells : {true, false}) {
        const TcMessage* e = nullptr;
        for (size_t i = all.size(); i-- > 0u && !e;) if (all[i].yell == yells && all[i].age_sec >= 0.0f && all[i].age_sec < all[i].life_sec) e = &all[i];
        if (!e) continue;
        const float a = LifeAlpha(e->age_sec, e->life_sec, 0.2f, 0.5f);
        std::string text[2] = {yells ? std::string(Txt(e->id, e->text)) : Upper(Txt(e->id, e->text)), {}};
        const TcLook look = yells ? TcLook::Plain : (e->tone == TcMessageTone::Bad ? TcLook::Warning : (e->tone == TcMessageTone::Good ? TcLook::Friend : (e->tone == TcMessageTone::Objective ? TcLook::Enemy : TcLook::Hud)));
        TcTextStyle st = St(look, yells ? TcFace::MenuMedium : TcFace::MenuBold, 24.0f, a);
        if (yells) st.glow = {{0.0f, 0.04f, 0.08f, 0.95f * a}, 4.0f, 2.0f};
        float wide = c_.TextWidth(st, text[0]);
        if (wide > room) { // on two lines, as even as the words allow
            const auto off = [&](size_t p) { return std::abs(static_cast<int>(2u * p) - static_cast<int>(text[0].size())); };
            size_t cut = std::string::npos;
            for (size_t p = text[0].find(' '); p != std::string::npos; p = text[0].find(' ', p + 1u)) if (cut == std::string::npos || off(p) < off(cut)) cut = p;
            if (cut != std::string::npos) {
                text[1] = text[0].substr(cut + 1u);
                text[0].resize(cut);
                wide = std::max(c_.TextWidth(st, text[0]), c_.TextWidth(st, text[1]));
            }
            const float most = beside < w_ ? room : room * 1.15f;
            if (wide > most) { st.size *= most / wide; wide = most; }
        }
        const bool two = !text[1].empty();
        const float high = U(two ? 68.0f : 40.0f), top = y + U(12.0f) - high;
        if (above > 0.0f && top < above && !yells) continue;
        const Vec4 back = yells ? Vec4{0.0f, 0.07f, 0.15f, 0.62f * a} : (e->tone == TcMessageTone::Bad ? Vec4{0.22f, 0.02f, 0.0f, 0.42f * a} : Vec4{0.0f, 0.10f, 0.18f, 0.42f * a});
        const float reach = yells ? std::max(wide * 0.5f + U(90.0f), U(420.0f)) : wide * 0.5f + U(60.0f), solid = reach * 0.45f;
        c_.GradientH(w_ * 0.5f - reach, top, reach - solid, high, Fade(back, 0.0f), back);
        c_.Rect(w_ * 0.5f - solid, top, 2.0f * solid, high, back);
        c_.GradientH(w_ * 0.5f + solid, top, reach - solid, high, back, Fade(back, 0.0f));
        c_.Text(w_ * 0.5f, two ? y - U(31.0f) : y, st, text[0], 1);
        if (two) c_.Text(w_ * 0.5f, y, st, text[1], 1);
        y = top - U(16.0f);
    }
}

// A pair of dog tags as TC's "DogTagPair" lays them, x/y = its corner. The left one carries the name. Those of a spy are
// violet, what one spy takes from another glows, and a human spy's have a golden rim; none of that is TC's.
void TcHud::DogTags(float x, float y, float size, const TcDogTags& tags, std::string_view name, const Vec4& tint, TagLook look) {
    struct Place { float x, y, degrees; };
    static constexpr Place kPlace[2] = {{19.0f, -65.0f, 8.0f}, {190.0f, -45.0f, -5.0f}};
    const float k = U(size), side = 256.0f * k;
    const bool violet = tags.kind != TcTagKind::Plain && look != TagLook::Filled, glows = tags.kind == TcTagKind::SpyBySpy && look != TagLook::Filled;
    const Vec4 metal = !violet ? tint : glows ? Vec4{0.80f * tint.x, 0.52f * tint.y, tint.z, tint.w} : Vec4{0.80f * tint.x, 0.71f * tint.y, 0.96f * tint.z, tint.w};
    const float pulse = 0.5f + 0.5f * std::sin(2.4f * time_);
    if (glows) {
        const float w = 760.0f * k, h = 520.0f * k;
        c_.Stretch(c_.SpriteId("hudtextures/gradients_glow"), x + 232.0f * k - 0.5f * w, y + 90.0f * k - 0.5f * h, w, h, Rgb(150, 60, 255, (0.60f + 0.40f * pulse) * tint.w));
    }
    for (int i = 1; i >= 0; --i) {              // the left one lies on top
        const uint16_t number = i == 0 ? tags.left : tags.right;
        char path[64];
        if (number != 0u) std::snprintf(path, sizeof(path), "ui/art/persistence/dogtag/dt%c%03u", i == 0 ? 'b' : 'a', static_cast<unsigned>(number));
        else std::snprintf(path, sizeof(path), "ui/art/persistence/dogtag/defaulttag_%s", i == 0 ? "left" : "right");
        const float ox = x + kPlace[i].x * k, oy = y + kPlace[i].y * k;
        c_.SetTurn(ox, oy, kPlace[i].degrees);
        for (int n = 0; glows && n < 36; ++n) { // round its edge, fainter from ring to ring
            static constexpr struct { float out, alpha; } kRings[3] = {{14.0f, 0.05f}, {8.0f, 0.09f}, {3.0f, 0.20f}};
            const float a = kTwoPi * static_cast<float>(n % 12) / 12.0f, out = kRings[n / 12].out * k;
            c_.StretchPicture(c_.ImageId(path), ox + out * std::cos(a), oy + out * std::sin(a), side, side,
                              Rgb(n < 24 ? 160 : 205, n < 24 ? 72 : 140, 255, kRings[n / 12].alpha * (0.65f + 0.55f * pulse) * tint.w), false, true);
        }
        for (int n = 0; tags.human && look != TagLook::Filled && n < 32; ++n) { // gold: a full round, then light from the upper left and shade below
            const bool base = n < 16;
            const float a = kTwoPi * static_cast<float>(n % 16) / 16.0f, lit = std::cos(a + 0.7f * kPi), out = (base ? 6.0f : 4.5f) * k;
            c_.StretchPicture(c_.ImageId(path), ox + out * std::cos(a), oy + out * std::sin(a), side, side,
                              base ? Rgb(214, 158, 46, tint.w) : lit > 0.0f ? Rgb(255, 236, 160, 0.55f * lit * tint.w) : Rgb(112, 66, 8, -0.55f * lit * tint.w), false, true);
        }
        if (look == TagLook::Still) c_.Picture(c_.ImageId(path), ox, oy, side, side, metal);
        else c_.StretchPicture(c_.ImageId(path), ox, oy, side, side, metal, false, look == TagLook::Filled);
        if (glows) c_.StretchPicture(c_.ImageId(path), ox, oy, side, side, Rgb(190, 110, 255, (0.10f + 0.16f * pulse) * tint.w), false, true);
        if (i != 0 || name.empty()) continue;
        // Punched into the metal: dark letters with a light edge below
        TcTextStyle s = St(TcLook::Plain, TcFace::MenuMedium, 18.0f * size);
        s.color = {1.0f, 1.0f, 1.0f, 0.75f * tint.w};
        if (const float wide = c_.TextWidth(s, name); wide > 158.0f * k) s.size *= std::max(0.6f, 158.0f * k / wide); // those of AI players are long
        const float tx = ox + 51.0f * k, ty = oy + 136.0f * k;
        c_.Text(tx + 1.4f * k, ty + 1.4f * k, s, name);
        s.color = {0.03f, 0.03f, 0.04f, 0.88f * tint.w};
        c_.Text(tx, ty, s, name);
    }
    c_.ClearTilt();
}

// TC's HudMessage in the upper middle: something won, a promotion or somebody's dog tags. The curves come close to those of its
// movie, which runs at 30 pictures per second.
void TcHud::Rewards(const RenderFrameData& f) {
    const TcRewardMessage& r = f.hud.tc.reward;
    if (r.number == 0u || !f.hud.player_alive || f.hud.tc.life != TcLifeState::Alive) return;
    const auto sq = [](float v) { return v * v; };
    const bool rank = r.look == TcRewardLook::RankUp, tags = r.look == TcRewardLook::DogTags;
    const float words = 59.0f;                                        // a promotion is said before it is shown
    const float at = r.age_sec * 30.0f - (rank ? words : 0.0f), gone = std::max(0.0f, (r.age_sec - r.Stays()) * 30.0f);
    const float cx = C(lerp(640.0f, tags ? 797.0f : 780.0f, large_map_)), cy = T(rank ? 157.0f : 120.0f); // beside the large map
    const bool spys = tags && r.tags.kind != TcTagKind::Plain;
    const Vec4 blue = spys ? Rgb(160, 80, 255) : Rgb(115, 195, 255);
    const auto glow = [&](float wide, float high, float y, float a) {
        c_.Stretch(c_.SpriteId("hudtextures/gradients_glow"), cx - U(36.0f * wide), y - U(36.0f * high), U(72.0f * wide), U(72.0f * high), Fade(blue, Sat(a)));
    };
    const auto say = [&](std::string_view text, float y, float size, float a) {
        c_.Text(cx, y + U(0.36f * size), St(spys ? TcLook::Spy : TcLook::Hud, TcFace::MenuBold, size, a), text, 1);
    };
    if (rank && at < 5.0f) {
        const float in = sq(Sat((at + words) / 4.0f)), apart = Sat(at / 4.0f), a = in * (1.0f - apart), y = T(120.0f);
        const float size = lerp(0.1f, 1.0f, in) * lerp(1.0f, 1.084f, Sat((at + words) / words)) * lerp(1.0f, 0.2f, apart);
        glow(7.0f, 2.2f, y, 0.8f * a);
        say(Txt("ID_H_AWARD_YOU_HAVE_BEEN", "YOU HAVE BEEN"), y - U(17.7f + 82.0f * apart), 28.0f * size, a);
        say(Txt("ID_H_AWARD_PROMOTED", "PROMOTED"), y + U(17.6f + 82.0f * apart), 48.0f * size, a);
    }
    if (at <= 0.0f) return;

    const float burst = Sat(1.0f - (at - 4.0f) / 35.0f), left = std::exp(-0.52f * gone);
    if (at < 4.0f) glow(1.0f + 3.0f * sq(at / 4.0f), 1.0f + 3.0f * sq(at / 4.0f), cy, sq(at / 4.0f));
    else glow(1.0f + 3.0f * sq(burst), 1.0f + 3.0f * sq(burst), cy, sq(burst));
    const float still = at < 48.0f ? 1.0f - sq(1.0f - Sat((at - 4.0f) / 44.0f)) : 1.0f - sq(Sat((at - 48.0f) / 45.0f));
    glow(3.0f + still, 3.0f + still, cy, gone > 0.0f ? 0.5f * std::min(sq(gone / 2.0f), std::exp(-0.6f * (gone - 2.0f))) : still);

    const float in = sq(Sat(at / 3.0f)), a = gone > 0.0f ? 0.7f * left : in, size = gone > 0.0f ? 0.75f + 0.25f * left : 0.1f + 0.9f * in;
    const float flash = at < 4.0f ? 0.0f : sq(Sat(1.0f - (at - 4.0f) / 25.0f)), ghost = at < 4.0f || rank ? 0.0f : sq(Sat(1.0f - (at - 4.0f) / 16.0f));
    if (tags) {
        const float k = size * lerp(1.0f, 0.7f, large_map_);          // between the map and the kill lines there is no room for all of it
        const float x = cx - U(229.0f * k), y = cy + U(8.0f - 90.0f * k);
        DogTags(x, y, k, r.tags, r.name, {1.0f, 1.0f, 1.0f, a});
        DogTags(x, y, k, r.tags, {}, Fade(blue, 0.8f * flash), TagLook::Filled);
    } else if (const int image = PersistencePicture(r.picture); image >= 0) {
        const assets::TcUiImage& im = c_.ui()->images[static_cast<size_t>(image)];
        const float w = U(static_cast<float>(im.w)) * size, h = U(static_cast<float>(im.h)) * size;
        const auto show = [&](float dx, float grow, const Vec4& tint, bool filled) {
            c_.StretchPicture(image, cx + U(dx) - 0.5f * w * grow, cy - 0.5f * h * grow, w * grow, h * grow, tint, false, filled);
        };
        if (at >= 4.0f && at < 13.0f) show(0.0f, lerp(1.2f, 1.05f, (at - 4.0f) / 9.0f), {1.0f, 1.0f, 1.0f, 0.35f * a}, false);
        show(-10.0f * ghost, 1.0f, {1.0f, 0.1f, 0.1f, 0.5f * ghost * a}, false);
        show(10.0f * ghost, 1.0f, {0.1f, 1.0f, 0.1f, 0.5f * ghost * a}, false);
        show(0.0f, 1.0f, {1.0f, 1.0f, 1.0f, a}, false);
        show(0.0f, 1.0f, Fade(blue, 0.8f * flash), true);
    }
    const float told = Sat((at - 4.0f) / 9.0f) * sq(Sat(1.0f - gone / 9.0f));
    char line[80];
    if (tags) { // the counts are not TC's
        const bool super = r.tags.kind == TcTagKind::SpyBySpy;
        if (spys) say(super ? "SPY VERSUS SPY" : r.tags.human ? "YOU CAUGHT A HUMAN SPY" : "YOU CAUGHT A SPY", T(25.0f), super ? 32.0f : 26.0f, told);
        if (spys) std::snprintf(line, sizeof(line), super ? "SUPER TROPHY NO. %d" : "SPIES' DOG TAGS: %d", r.tags_of_kind);
        else std::snprintf(line, sizeof(line), "%s: %d", Txt("ID_M_DOGTAGS_TAKEN", "DOG TAGS TAKEN"), r.tags_in_all);
        if (r.tags_in_all > 0) say(line, T(234.0f), 22.0f, told);
        std::snprintf(line, sizeof(line), "%s: %d", Txt("ID_M_DOGTAG_TIMES_TAKEN", "TIMES TAKEN"), r.tags_of_theirs);
        if (super) say(r.tags.human ? "A HUMAN SPY, AND NOBODY SUSPECTED EITHER OF YOU" : "NOBODY SUSPECTED EITHER OF YOU", T(255.0f), 16.0f, told);
        else if (r.tags_of_theirs > 1) say(line, T(255.0f), 16.0f, told);
        return;
    }
    say(Upper(Txt(r.name, r.name)), T(25.0f), 26.0f, told);
    std::snprintf(line, sizeof(line), "%d", r.points);
    if (r.points > 0) say(line, cy + U(120.0f), 26.0f, told);
}

// The countdown before a round, the way back into the combat area, and that one leads the squad now.
void TcHud::Alerts(const RenderFrameData& f) {
    const TcMatchHud& m = f.hud.tc;
    const bool lost = m.out_of_bounds_sec >= 0.0f && f.hud.player_alive;
    const bool wait = !lost && m.preround_sec > 0.0f;
    if (!lost && !wait) {
        alert_age_ = 0.0f;
        const float a = m.leader_sec < 0.0f || !f.hud.player_alive ? 0.0f : LifeAlpha(m.leader_sec, 5.0f, 0.25f, 0.4f);
        if (a <= 0.0f || large_map_ > 0.4f) return; // the large map would lie over half of it
        const char* const text = Txt("ID_H_ALERT_SQUAD_LEADER_PROMOTION", "YOU ARE THE SQUAD LEADER");
        const TcTextStyle st = St(TcLook::Hud, TcFace::MenuMedium, 24.0f, a);
        const float cx = C(640.0f), cy = T(156.0f), half = std::max(U(150.0f), c_.TextWidth(st, text) * 0.5f) + U(25.0f * (2.0f - EaseOut(m.leader_sec / 0.3f)));
        const float t = std::max(1.0f, U(2.0f)), arm = U(8.0f), tall = U(30.0f);
        const Vec4 line = Fade(Rgb(115, 195, 255), 0.9f * a);
        for (int s = 0; s < 2; ++s) {
            const float ex = s == 0 ? cx - half : cx + half - t, ax = s == 0 ? ex : ex + t - arm;
            c_.Rect(ex, cy - tall * 0.5f, t, tall, line);
            c_.Rect(ax, cy - tall * 0.5f, arm, t, line);
            c_.Rect(ax, cy + tall * 0.5f - t, arm, t, line);
        }
        c_.Text(cx, cy + st.size * 0.357f, st, text, 1);
        return;
    }
    alert_age_ += dt_;
    const float a = EaseOut(alert_age_ / 0.3f);
    const float seconds = lost ? m.out_of_bounds_sec : m.preround_sec;
    const char* title = lost ? Txt("ID_H_ALERT_COMBAT_AREA_WARNING", "WARNING") : Txt("ID_H_PREROUND_COUNTDOWN_TITLE", "GET READY");
    const char* text = lost ? Txt("ID_H_ALERT_COMBAT_AREA_WARNING_DESCRIPTION", "RETURN TO THE COMBAT AREA")
                            : Txt("ID_H_PREROUND_COUNTDOWN", "ROUND WILL START IN");
    // The warning hangs over the crosshair, the countdown under the upper edge and a little smaller
    const float k = lost ? 1.0f : 0.8f;
    const auto Y = [&](float v) { return lost ? M(v + 18.0f) : T(45.0f) + U((v - 138.0f) * k); };
    const TcLook look = lost ? TcLook::Warning : TcLook::Hud;
    const TcTextStyle ts = St(look, TcFace::MenuMedium, 36.0f * k, a), ds = St(look, TcFace::MenuMedium, 18.0f * k, a);
    const float half = std::max(c_.TextWidth(ts, title) + (lost ? U(110.0f) : 0.0f), c_.TextWidth(ds, text)) * 0.5f + U(26.0f * k);
    const float cx = C(640.0f), hh = U(133.0f * k);
    const float pulse = lost ? 0.75f + 0.25f * std::sin(time_ * 9.0f) : 1.0f;
    const Vec4 back = lost ? Vec4{0.38f, 0.02f, 0.0f, 0.55f * a * pulse} : Vec4{0.0f, 0.08f, 0.14f, 0.50f * a};
    const float bx = cx - half - U(30.0f), bw = half * 2.0f + U(60.0f);
    c_.GradientH(bx, Y(88.0f), bw * 0.5f, hh, Fade(back, 0.15f), back);
    c_.GradientH(bx + bw * 0.5f, Y(88.0f), bw * 0.5f, hh, back, Fade(back, 0.15f));
    // Brackets left and right of the text
    const Vec4 line = lost ? Vec4{1.0f, 0.45f, 0.40f, 0.8f * a * pulse} : Vec4{0.70f, 0.90f, 1.0f, 0.65f * a};
    const float t = std::max(1.5f, U(2.0f)), arm = U(12.0f), top = Y(97.0f), tall = U(112.0f * k);
    const float wobble = U(3.0f) * std::sin(time_ * 3.0f) * (lost ? 1.0f : 0.4f);
    for (int s = 0; s < 2; ++s) {
        const float ex = s == 0 ? cx - half - wobble : cx + half + wobble - t;
        c_.Rect(ex, top, t, tall, line);
        c_.Rect(s == 0 ? ex : ex + t - arm, top, arm, t, line);
        c_.Rect(s == 0 ? ex : ex + t - arm, top + tall - t, arm, t, line);
    }
    c_.Text(cx, Y(138.0f), ts, title, 1);
    if (lost) {
        const float off = c_.TextWidth(ts, title) * 0.5f + U(34.0f);
        const int tri = c_.SpriteId("hudalertmessage/#31");
        c_.Icon(tri, cx - off, Y(125.0f), 1.0f, {1.0f, 0.45f, 0.40f, a * pulse});
        c_.Icon(tri, cx + off, Y(125.0f), 1.0f, {1.0f, 0.45f, 0.40f, a * pulse});
    }
    c_.Text(cx, Y(161.0f), ds, text, 1);
    char clock[16];
    const int s = static_cast<int>(std::ceil(seconds));
    std::snprintf(clock, sizeof(clock), "%02d:%02d", s / 60, s % 60);
    c_.Text(cx, Y(200.0f), St(look, TcFace::HudMedium, 36.0f * k, a), clock, 1);
}

// ---------------------------------------------------------------------------
// Killed
// ---------------------------------------------------------------------------

void TcHud::KillCard(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcKillCard& k = hud.tc.kill_card;
    if (!k.active) return;
    const float a = EaseOut(card_age_ / 0.35f);
    const float dy = -U(40.0f) * (1.0f - a);
    auto X = [&](float x) { return C(x); };
    auto Y = [&](float y) { return T(y) + dy; };
    auto body = [&](float x0, float y0, float x1, float y1) {
        c_.GradientV(X(x0), Y(y0), U(x1 - x0), U(y1 - y0), {0.055f, 0.115f, 0.155f, 0.84f * a}, {0.105f, 0.195f, 0.245f, 0.80f * a});
    };
    auto head = [&](float x0, float x1) {
        c_.GradientV(X(x0), Y(0.0f), U(x1 - x0), U(34.0f), Fade(Rgb(255, 150, 40), 0.92f * a), Fade(Rgb(236, 122, 10), 0.92f * a));
    };
    // Tags on their glowing ground
    auto tags = [&](float x0, float y0) {
        c_.Stretch(c_.SpriteId("hudtextures/gradients/gradcircle"), X(x0 + 8.0f), Y(y0 - 30.0f), U(440.0f), U(220.0f), {0.35f, 0.60f, 0.75f, 0.30f * a});
        DogTags(X(x0), Y(y0), 1.0f, k.tags, k.name, {1.0f, 1.0f, 1.0f, a});
    };
    if (k.own_fault != TcOwnFault::No) {
        head(392.0f, 889.0f);
        body(392.0f, 34.0f, 889.0f, 225.0f);
        TcTextStyle own = St(TcLook::Plain, TcFace::MenuBold, 20.0f, a);
        own.color = {0.05f, 0.03f, 0.0f, a};
        c_.Text(X(401.0f), Y(24.0f), own, k.own_fault == TcOwnFault::Suicide ? Txt("ID_H_KILLCAMSUICIDE", "YOU COMMITTED SUICIDE") : Txt("ID_M_BAD_LUCK", "BAD LUCK"));
        tags(412.0f, 50.0f);
        return;
    }
    // Who it was. A long name runs on into the head beside it, which is empty
    TcTextStyle dark = St(TcLook::Plain, TcFace::MenuBold, 20.0f, a);
    dark.color = {0.05f, 0.03f, 0.0f, a};
    TcTextStyle light = St(TcLook::Plain, TcFace::MenuBold, 20.0f, a);
    light.glow = {{0.35f, 0.15f, 0.0f, 0.8f * a}, 4.0f, 1.2f};
    const std::string name = k.name;
    const char* const by = k.nemesis ? Txt("ID_H_KILLEDBYYOUR", "KILLED BY YOUR") : Txt("ID_H_KILLEDBY", "KILLED BY");
    const char* const nemesis = k.nemesis ? Txt("ID_H_NEMESIS", "NEMESIS") : nullptr;
    const float named = X(125.0f) + c_.TextWidth(dark, by) + U(8.0f) + (nemesis ? c_.TextWidth(light, nemesis) + U(8.0f) : 0.0f), wide = c_.TextWidth(light, name);
    const float mark = k.model[0] ? 26.0f : 0.0f;
    const bool runs_on = named + wide > X(513.0f - mark);
    head(113.0f, runs_on ? 669.0f : 519.0f);
    if (!runs_on) head(521.0f, 669.0f);
    head(671.0f, 1168.0f);
    body(113.0f, 34.0f, 519.0f, 148.0f);
    body(113.0f, 150.0f, 247.0f, 225.0f);
    body(249.0f, 150.0f, 383.0f, 225.0f);
    body(385.0f, 150.0f, 519.0f, 225.0f);
    body(521.0f, 34.0f, 669.0f, 148.0f);
    body(521.0f, 150.0f, 669.0f, 225.0f);
    body(671.0f, 34.0f, 1168.0f, 225.0f);

    TcTextStyle white = St(TcLook::Plain, TcFace::MenuBold, 20.0f, a);
    white.glow = {{0.0f, 0.10f, 0.18f, 0.9f * a}, 4.0f, 1.4f};
    TcTextStyle small = white;
    small.size = U(16.0f);

    float x = X(125.0f);
    x += c_.Text(x, Y(24.0f), dark, by) + U(8.0f);
    if (nemesis) x += c_.Text(x, Y(24.0f), light, nemesis) + U(8.0f);
    if (const float room = X(663.0f - mark) - x; wide > room) light.size *= std::max(0.55f, room / wide);
    x += c_.Text(x, Y(24.0f), light, name);
    light.size = dark.size;
    if (k.model[0]) AiMark(x + U(16.0f), Y(17.0f), 9.0f, a); // no bot; which model that was stands below its tags

    // Health of the killer, and how often you two met
    char t[48];
    float hx = X(683.0f);
    hx += c_.Text(hx, Y(24.0f), dark, Txt("ID_H_HEALTH", "HEALTH")) + U(9.0f);
    std::snprintf(t, sizeof(t), "%d%%", static_cast<int>(std::ceil(std::max(0.0f, k.hp))));
    c_.Text(hx, Y(24.0f), light, t);
    float mx = X(1156.0f);
    mx -= c_.Text(mx, Y(24.0f), dark, Txt("ID_H_HISKILLS", "FOE"), 2) + U(9.0f);
    std::snprintf(t, sizeof(t), "%u - %u", static_cast<unsigned>(k.you_killed_them), static_cast<unsigned>(k.they_killed_you));
    mx -= c_.Text(mx, Y(24.0f), light, t, 2) + U(9.0f);
    c_.Text(mx, Y(24.0f), dark, Txt("ID_H_MYKILLS", "ME"), 2);

    // Weapon
    c_.Text(X(125.0f), Y(59.0f), white, Upper(k.weapon));
    if (k.headshot) {
        c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamesmall/kitrecon"), X(498.0f), Y(52.0f), 1.0f, {1.0f, 0.75f, 0.35f, a});
        c_.Text(X(482.0f), Y(58.0f), small, "HEADSHOT", 2);
    }
    const char* gun = TcPictureOfWeapon(k.weapon, k.team);
    if (!gun[0] && k.primary_weapon_id != 0u) gun = TcPrimaryUi(static_cast<PrimaryWeaponId>(k.primary_weapon_id)).picture;
    const int picture = gun[0] ? PersistencePicture(gun) : -1;
    if (picture >= 0) {
        const float pw = U(312.0f);
        c_.Picture(picture, X(316.0f) - pw * 0.5f, Y(66.0f), pw, pw * 0.25f, {1.0f, 1.0f, 1.0f, 0.95f * a});
    }
    // Attachments, three boxes
    std::string rest(k.attachments, strnlen(k.attachments, sizeof(k.attachments)));
    static constexpr float kBox[3] = {113.0f, 249.0f, 385.0f};
    const bool known = k.optic != 0xFFu;
    const TcUiName fitted[3] = {TcOpticUi(static_cast<OpticAttachment>(k.optic)), TcSlot2Ui(static_cast<UnderbarrelAttachment>(k.slot2)),
                                 TcSlot3Ui(static_cast<BarrelAttachment>(k.slot3))};
    const bool empty[3] = {k.optic == 0u, k.slot2 == 0u || k.slot2 == 0xFFu, k.slot3 == 0u || k.slot3 == 0xFFu};
    for (int i = 0; i < 3; ++i) {
        const size_t cut = rest.find('+');
        std::string part = rest.substr(0u, cut);
        rest = cut == std::string::npos ? std::string() : rest.substr(cut + 1u);
        while (!part.empty() && part.front() == ' ') part.erase(part.begin());
        while (!part.empty() && part.back() == ' ') part.pop_back();
        if (known) part = empty[i] && i > 0 ? std::string() : std::string(Txt(fitted[i].name_id, fitted[i].name));
        for (char& ch : part) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        const float cx = X(kBox[i] + 67.0f);
        if (part.empty()) {
            c_.Text(cx, Y(192.0f), St(TcLook::Dim, TcFace::MenuMedium, 15.0f, 0.35f * a), "-", 1);
            continue;
        }
        TcTextStyle fit = small;
        const float w = c_.TextWidth(fit, part);
        if (w > U(124.0f)) fit.size *= U(124.0f) / w;
        c_.Text(cx, Y(170.0f), fit, part, 1);
        const int image = known ? PersistencePicture(fitted[i].picture) : -1;
        if (image >= 0) c_.Picture(image, cx - U(62.0f), Y(180.0f), U(124.0f), U(31.0f), {1.0f, 1.0f, 1.0f, 0.95f * a});
    }
    // Rank and class
    char path[64];
    std::snprintf(path, sizeof(path), "ui/art/persistence/ranks/rank%03u", static_cast<unsigned>(k.rank));
    const int rank = c_.ImageId(path);
    if (rank >= 0) c_.Picture(rank, X(595.0f) - U(52.0f), Y(39.0f), U(104.0f), U(104.0f), {1.0f, 1.0f, 1.0f, a});
    static constexpr const char* kClassIds[4] = {"ID_P_CLASS_ASSAULT", "ID_P_CLASS_ENGINEER", "ID_P_CLASS_SUPPORT", "ID_P_CLASS_RECON"};
    static constexpr const char* kClass[4] = {"ASSAULT", "ENGINEER", "SUPPORT", "RECON"};
    const uint8_t cls = k.cls < 4u ? k.cls : 0u;
    c_.Text(X(595.0f), Y(170.0f), small, Upper(Txt(kClassIds[cls], kClass[cls])), 1);
    c_.Icon(c_.SpriteId(ClassIcon(cls)), X(595.0f), Y(198.0f), 1.35f, {1.0f, 1.0f, 1.0f, a});

    tags(691.0f, 49.0f);
    std::snprintf(t, sizeof(t), "%dm", static_cast<int>(k.dist_m + 0.5f));
    const float left = X(1156.0f) - c_.Text(X(1156.0f), Y(217.0f), small, t, 2);
    if (k.model[0]) c_.Text(left - U(12.0f), Y(217.0f), St(TcLook::Ai, TcFace::MenuBold, 14.0f, a), Upper(k.model), 2);
}

// On the floor: what is left until it is over, and whether help comes.
void TcHud::ManDown(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    const float cx = C(640.0f);
    if (m.life == TcLifeState::ReviveOffered) {
        const float r = U(35.0f), cy = B(608.0f);
        c_.Icon(c_.SpriteId("hudprogress/#34"), cx, cy, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        c_.Ring(cx, cy, r * 0.72f, r * 0.92f, 0.0f, Sat(m.man_down_sec / 13.0f), Rgb(174, 234, 248, 0.95f));
        c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamebig/revive"), cx, cy, 0.85f + 0.06f * std::sin(time_ * 8.0f), {1.0f, 1.0f, 1.0f, 1.0f});
        if (m.reviver[0]) {
            const std::string by = std::string(m.reviver) + " IS REVIVING YOU";
            c_.Text(cx, cy - U(50.0f), St(TcLook::Friend, TcFace::MenuBold, 22.0f), Upper(by), 1);
        }
        return; // the keys for it stand at the right edge
    }
    if (m.life == TcLifeState::ManDown) {
        const float r = U(35.0f), cy = B(608.0f);
        const bool soon = m.man_down_sec < 4.0f;
        c_.Icon(c_.SpriteId(soon ? "hudprogress/#36" : "hudprogress/#34"), cx, cy, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        c_.Ring(cx, cy, r * 0.72f, r * 0.92f, 0.0f, Sat(m.man_down_sec / 13.0f), soon ? Rgb(255, 200, 140, 0.95f) : Rgb(174, 234, 248, 0.95f));
        char t[24];
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(std::max(0.0f, m.man_down_sec))));
        const TcTextStyle n = St(soon ? TcLook::Enemy : TcLook::Friend, TcFace::HudMedium, 26.0f);
        c_.Text(cx, cy + n.size * 0.36f, n, t, 1);
        if (hud.medic_nearest_dist_m < 200.0f) {
            char near_text[48];
            std::snprintf(near_text, sizeof(near_text), "NEAREST MEDIC %dm", static_cast<int>(hud.medic_nearest_dist_m + 0.5f));
            c_.Text(cx, cy - U(48.0f), St(TcLook::Friend, TcFace::MenuMedium, 18.0f), near_text, 1);
        }
        KeyText(cx, cy + U(62.0f), Txt("ID_H_INTERACT_HOLD", "HOLD"), "E", "TO RESPAWN", 21.0f, 1.0f);
        return;
    }
    if (m.life == TcLifeState::Dead && m.respawn_sec > 0.0f && (m.kill_card.active || !m.server.On(TcRule::KillCam))) {
        char t[32];
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(m.respawn_sec)));
        const float w = c_.TextWidth(St(TcLook::Hud, TcFace::MenuMedium, 20.0f), "RESPAWN IN");
        c_.Text(cx - U(14.0f), B(618.0f), St(TcLook::Hud, TcFace::MenuMedium, 20.0f), "RESPAWN IN", 1);
        c_.Text(cx - U(14.0f) + w * 0.5f + U(8.0f), B(618.0f), St(TcLook::Hud, TcFace::HudMedium, 22.0f), t);
    }
}

// The plug pulled out of its socket, in the upper right corner as in TC. It stays for a moment so that it does not flicker.
void TcHud::Connection(const RenderFrameData& f) {
    poor_s_ = f.hud.poor_connection ? 1.5f : std::max(0.0f, poor_s_ - dt_);
    poor_ = std::clamp(poor_ + (poor_s_ > 0.0f ? dt_ : -dt_) / 0.2f, 0.0f, 1.0f);
    if (poor_ > 0.01f) c_.Icon(c_.SpriteId("latencyindicator/latencyindicator"), R(1276.0f), T(4.0f), 1.0f, {1.0f, 1.0f, 1.0f, poor_});
}

void TcHud::Fps(const RenderFrameData& f) {
    if (!f.hud.tc.show_fps) return;
    char t[32];
    std::snprintf(t, sizeof(t), "%d FPS", static_cast<int>(f.stats.fps + 0.5f));
    c_.Text(w_ * 0.5f, U(16.0f), St(TcLook::Hud, TcFace::HudMedium, 14.0f, 0.8f), t, 1);
}

} // namespace turncoat::render
