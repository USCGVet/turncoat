#include "tc_hud.h"

#include "tc_hud_util.h"

#include "../assets/tc_ui_assets.h"
#include "../core/tc_crosshair.h"
#include "../core/tc_held_model.h"
#include "../core/tc_hide_marks.h"
#include "../core/tc_ui_names.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace turncoat::render {

using namespace tchud;

// ---------------------------------------------------------------------------
// From the world to the screen
// ---------------------------------------------------------------------------

bool TcHud::Project(const Vec3& p, float& x, float& y) const {
    const Vec4 c = view_proj_.transform_vec4({p.x, p.y, p.z, 1.0f});
    if (c.w <= 0.05f) return false;
    x = (c.x / c.w * 0.5f + 0.5f) * w_;
    y = (0.5f - c.y / c.w * 0.5f) * h_;
    return x > -0.2f * w_ && x < 1.2f * w_ && y > -0.2f * h_ && y < 1.2f * h_;
}

// TC keeps some of its marks in the picture: what lies ahead but outside of it waits at the edge, on the line from the middle. What is
// behind the player goes on along the edge to the middle of the lower one. True when it had to be held; `up` moves it up by so many units.
bool TcHud::Snap(const Vec3& p, float up, float safe, float& x, float& y) const {
    const float cx = w_ * 0.5f, cy = h_ * 0.5f, hw = cx * safe, hh = cy * safe;
    const Vec3 d = p - eye_;
    const float ahead = dot(d, fwd_), beside = dot(d, right_), over = dot(d, up_);
    float dx = beside * fov_x_, dy = -over * fov_y_;
    if (ahead > 0.05f) {
        dx /= ahead;
        dy = dy / ahead - U(up);
        if (std::fabs(dx) <= hw && std::fabs(dy) <= hh) {
            x = cx + dx;
            y = cy + dy;
            return false;
        }
    }
    if (std::fabs(dx) + std::fabs(dy) < 1e-3f) dy = 1.0f;
    const float k = std::min(hw / std::max(1e-3f, std::fabs(dx)), hh / std::max(1e-3f, std::fabs(dy)));
    x = cx + dx * k;
    y = cy + dy * k;
    if (ahead >= 0.0f) return true;
    // How far round the edge it is from there, and how much of that is left
    const float side = dx < 0.0f ? -1.0f : 1.0f, off = std::fabs(x - cx), low = cy + hh - y;
    float way = low < 0.5f ? off : (off > hw - 0.5f ? hw + low : 2.0f * (hw + hh) - off);
    way *= 1.0f - Sat(std::atan2(-ahead, std::sqrt(beside * beside + over * over)) / 1.5707963f);
    if (way <= hw) { x = cx + side * way; y = cy + hh; }
    else if (way <= hw + 2.0f * hh) { x = cx + side * hw; y = cy + hh - (way - hw); }
    else { x = cx + side * (2.0f * (hw + hh) - way); y = cy - hh; }
    return true;
}

// Several of them in one place at the edge cover each other only in part.
void TcHud::KeepApart(float& x, float& y) {
    const bool side = x < w_ * 0.12f || x > w_ * 0.88f;
    const float dir = side ? (y > h_ * 0.42f ? -1.0f : 1.0f) : (x > w_ * 0.5f ? 1.0f : -1.0f), room = U(23.0f);
    for (int moved = 0, i = 0; moved < 12 && i < edge_count_; ++i) {
        const Mark& m = edge_marks_[i];
        if (std::fabs(x - m.x) > room - 1.0f || std::fabs(y - m.y) > room - 1.0f) continue;
        if (side) y = m.y + room * dir;
        else x = m.x + room * dir;
        ++moved;
        i = -1;                                 // look at all of them again
    }
    if (edge_count_ < 12) edge_marks_[edge_count_++] = {x, y};
}

bool TcHud::NameFits(float x, float y, float width) {
    if (name_count_ >= static_cast<int>(std::size(names_))) return false;
    const float half = width * 0.5f;
    for (int i = 0; i < name_count_; ++i) {
        if (std::fabs(x - names_[i].x) < half + names_[i].half + U(5.0f) && std::fabs(y - names_[i].y) < U(17.0f)) return false;
    }
    names_[name_count_++] = {x, y, half};
    return true;
}

// ---------------------------------------------------------------------------
// Objectives
// ---------------------------------------------------------------------------

// One value for each picture of TC's movies, 30 in a second
template <size_t N>
static float Picture(const float (&v)[N], float t) { return v[std::min<size_t>(static_cast<size_t>(std::max(0.0f, t * 30.0f)), N - 1u)]; }

// What TC hangs over its flags and stations: an icon with a letter, how far it is, a ring while somebody works on it, and its name or
// what there is to do when one looks at it. While the player is at the place it waits for them in the upper middle of the screen.
TcHud::Mark TcHud::DrawBanner(const Banner& b, BannerMemory& s) {
    const TcTagRules& r = tags_.flags;
    s.here = std::clamp(s.here + (b.here ? dt_ : -dt_) / std::max(0.01f, r.here_s), 0.0f, 1.0f);
    float x, y;
    const bool edge = Snap(b.at, r.up, r.safe, x, y);
    if (edge) KeepApart(x, y);
    const float dx = x - w_ * 0.5f, dy = y - h_ * 0.5f, k = Smooth(s.here);
    const bool looks = b.here || (!edge && dx * dx + dy * dy < U(r.Look(b.dist)) * U(r.Look(b.dist)));
    x = lerp(x, w_ * 0.5f, k);
    y = lerp(y, h_ * r.here_y, k);
    const float size = lerp(r.Size(b.dist), 1.0f, k), whole = (scoped_ ? 0.45f : 1.0f) * lerp(r.Far(b.dist) * r.Close(b.dist), 1.0f, k);
    const float a = whole * b.blink;

    // With a new owner its name comes unasked and stays until one has looked at it
    if (b.anew) { s.anew = true; s.seen = false; s.word = 0.0f; }
    if (looks) s.seen = true;
    else if (s.seen) s.anew = false;
    s.word = std::clamp(s.word + ((looks || s.anew) && (!edge || b.here) ? dt_ : -dt_) * 3.0f, 0.0f, 1.0f);

    const int icon = c_.SpriteId(b.icon);
    if (b.ring > 0.0f) {
        const bool blue = b.ring_look != TcLook::Enemy;
        c_.Icon(c_.SpriteId(blue ? "hudprogress/#34" : "hudprogress/#36"), x, y, size, {1.0f, 1.0f, 1.0f, whole});
        c_.Ring(x, y, U(26.5f) * size, U(32.5f) * size, 0.0f, Sat(b.ring), blue ? Rgb(174, 234, 248, 0.95f * whole) : TcEnemyTint(Rgb(255, 196, 120, 0.95f * whole)));
    }
    if (b.alarm) {
        const float p = std::fmod(time_ * 30.0f, 18.0f);
        if (p < 15.0f) c_.Pulse(icon, x, y, size * (p < 3.0f ? 1.0f : 1.0f + 0.042f * (p - 2.0f)), {1.0f, 1.0f, 1.0f, whole * (p < 3.0f ? 1.0f : 1.0f - (p - 3.0f) / 12.0f)});
    }
    c_.Icon(icon, x, y, size, {1.0f, 1.0f, 1.0f, a});
    const TcTextStyle letter = St(TcLook::Plain, TcFace::MenuMedium, 20.0f * size, a);
    c_.Text(x, y + letter.size * 0.357f, letter, b.letter, 1);
    if (!edge || s.here > 0.5f) {
        char far[12];
        std::snprintf(far, sizeof(far), "%d", static_cast<int>(b.dist + 0.5f));
        const TcTextStyle number = St(b.look, TcFace::HudMedium, 20.0f * size, a), word = St(b.look, TcFace::MenuMedium, 20.0f * size, a * EaseOut(s.word));
        const float under = b.ring > 0.0f ? 7.0f : 0.0f;
        c_.Text(x, y + U((37.5f + under) * size) + number.size * 0.357f, number, far, 1);
        if (s.word > 0.0f) c_.Text(x, y + U((55.5f + under + 5.0f * (1.0f - EaseOut(s.word))) * size) + word.size * 0.357f, word, Upper(b.word), 1);
    }
    return {x, y, size, whole};
}

void TcHud::Flags(const RenderFrameData& f) {
    // The five blinks of a flag that has changed hands
    static constexpr float kNew[14] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.97f, 0.87f, 0.71f, 0.49f, 0.20f, 0.20f, 0.20f, 0.20f};
    const PlayerHudState& hud = f.hud;
    if (hud.rush_active) return;
    const bool up = hud.player_alive && hud.tc.life == TcLifeState::Alive && !hud.free_cam;
    for (size_t i = 0u; i < f.control_points.size() && i < std::size(flag_marks_); ++i) {
        const ControlPointState& cp = f.control_points[i];
        const FlagInfo fi = Flag(f, i);
        if (fi.base) continue;
        const bool ours = cp.owner_team == static_cast<int32_t>(team_);
        const float progress = std::fabs(cp.capture_progress);
        Banner b;
        b.icon = cp.owner_team == 0 ? "iconsingame/mc_iconsingamebig/neutralflag"
            : (ours ? "iconsingame/mc_iconsingamebig/friendlyflag" : "iconsingame/mc_iconsingamebig/enemyflag");
        b.look = cp.owner_team == 0 ? TcLook::Hud : (ours ? TcLook::Friend : TcLook::Enemy);
        b.letter = fi.letter;
        b.word = cp.name;
        b.dist = length(cp.pos - eye_);
        b.at = {cp.pos.x, cp.pos.y + tags_.flags.Above(b.dist), cp.pos.z};
        b.here = up && hud.tc.capture_cp == static_cast<int8_t>(i);
        b.ring = progress > 0.004f && (progress < 0.996f || b.here) ? progress : 0.0f;
        b.ring_look = (cp.capture_progress >= 0.0f ? 1u : 2u) == team_ ? TcLook::Friend : TcLook::Enemy;
        b.anew = flag_changed_[i] <= 0.0f;
        b.alarm = ours && flag_against_[i] > 0.0f;
        b.blink = flag_changed_[i] < 70.0f / 30.0f ? Picture(kNew, std::fmod(flag_changed_[i], 14.0f / 30.0f)) : 1.0f;
        flag_marks_[i] = DrawBanner(b, flag_memory_[i]);
    }
}

void TcHud::Mcoms(const RenderFrameData& f) {
    static constexpr float kArmed[9] = {1.0f, 0.82f, 0.65f, 0.48f, 0.30f, 0.48f, 0.65f, 0.82f, 1.0f};
    const PlayerHudState& hud = f.hud;
    if (!hud.rush_active || hud.tc.base_opens_sec > 0.0f) return;
    const bool attack = hud.tc.attackers == team_, up = hud.player_alive && hud.tc.life == TcLifeState::Alive && !hud.free_cam;
    for (uint32_t i = 0u; i < std::min<uint32_t>(hud.rush_mcom_count, 8u); ++i) {
        const RushMcomState& mc = hud.rush_mcoms[i];
        if (mc.state == 2u || (mc.sector != hud.rush_sector && mc.state != 1u)) continue;
        const bool armed = mc.state == 1u;
        const char letter[2] = {mc.label[0] ? mc.label[0] : static_cast<char>('A' + i % 2u), '\0'};
        Banner b;
        b.icon = attack ? "iconsingame/mc_iconsingamebig/enemyflag" : "iconsingame/mc_iconsingamebig/friendlyflag";
        b.look = b.ring_look = attack ? TcLook::Enemy : TcLook::Friend;
        b.letter = letter;
        b.word = attack ? (armed ? Txt("ID_H_INT_LEVEL_SETUPS_ARMED", "ARMED") : Txt("ID_H_INT_LEVEL_SETUPS_ATTACK", "ATTACK"))
                        : (armed ? Txt("ID_H_INT_LEVEL_SETUPS_DISARM", "DISARM") : Txt("ID_H_INT_LEVEL_SETUPS_DEFEND", "DEFEND"));
        b.dist = length(mc.pos - eye_);
        b.at = {mc.pos.x, mc.pos.y + 1.3f, mc.pos.z};   // half a metre over the console
        const Vec3 to = mc.pos - hud.pos;
        b.here = up && std::fabs(to.y) < 2.0f && to.x * to.x + to.z * to.z < 1.6f * 1.6f;
        b.ring = Sat(armed ? mc.defuse_progress : mc.arm_progress);
        b.blink = armed ? Picture(kArmed, std::fmod(time_, 9.0f / 30.0f)) : 1.0f;
        mcom_marks_[i] = DrawBanner(b, mcom_memory_[i]);
    }
}

// What the squad has been told to do: arrows around the mark of the place.
void TcHud::Orders(const RenderFrameData& f) {
    const SquadOrderState& o = f.hud.squad_order;
    if (o.type == SquadOrderType::None || o.type == SquadOrderType::FollowMe) return;
    const char* icon = o.type == SquadOrderType::DefendFlag ? "iconsingame/mc_iconsingamebig/orderdefend" : "iconsingame/mc_iconsingamebig/orderattack";
    const Mark* on = nullptr;
    if (!f.hud.rush_active) {
        if (o.target_cp_idx >= 0 && static_cast<size_t>(o.target_cp_idx) < std::min(f.control_points.size(), std::size(flag_marks_))) on = &flag_marks_[o.target_cp_idx];
    } else {
        for (uint32_t i = 0u; i < std::min<uint32_t>(f.hud.rush_mcom_count, 8u) && f.hud.tc.base_opens_sec <= 0.0f; ++i) {
            if (f.hud.rush_mcoms[i].state != 2u && length(f.hud.rush_mcoms[i].pos - o.target_pos) < 4.0f) on = &mcom_marks_[i];
        }
    }
    if (on && on->alpha > 0.0f) {
        c_.Icon(c_.SpriteId(icon), on->x, on->y, on->size, {1.0f, 1.0f, 1.0f, on->alpha});
        return;
    }
    const TcTagRules& r = tags_.marks;
    const float dist = length(o.target_pos - eye_), size = r.Size(dist), a = (scoped_ ? 0.45f : 1.0f) * r.Close(dist);
    float x, y;
    const bool edge = Snap({o.target_pos.x, o.target_pos.y + r.Above(dist), o.target_pos.z}, r.up, r.safe, x, y);
    if (edge) KeepApart(x, y);
    c_.Icon(c_.SpriteId(icon), x, y, size, {1.0f, 1.0f, 1.0f, a});
    if (edge) return;
    char far[12];
    std::snprintf(far, sizeof(far), "%d", static_cast<int>(dist + 0.5f));
    c_.Text(x, y + U(38.0f) * size, St(TcLook::Squad, TcFace::HudMedium, 20.0f * size, a), far, 1);
}

// ---------------------------------------------------------------------------
// People
// ---------------------------------------------------------------------------

// One of TC's marks, its middle at x,y.
void TcHud::DrawMark(TcMark mark, TcMarkOf whose, float x, float y, float zoom, float alpha, float angle) {
    const TcMarkIcon& m = kTcMarks[static_cast<size_t>(mark)];
    const size_t k = static_cast<size_t>(whose);
    if (marks_sheet_ >= 0) {
        c_.Cut(marks_sheet_, m.cut[k], x, y, zoom, {1.0f, 1.0f, 1.0f, alpha}, angle);
        return;
    }
    char name[96];
    std::snprintf(name, sizeof(name), "iconsingame/%s", m.like[k]);
    c_.Icon(c_.SpriteId(name), x, y, zoom * m.zoom, {1.0f, 1.0f, 1.0f, alpha}, angle);
}

// The spy of the own side carries a glow nobody else has.
void TcHud::SpyMark(float x, float y, float size, float alpha) {
    const float beat = 0.5f + 0.5f * std::sin(time_ * 3.4f);
    const int soft = c_.SpriteId("hudtextures/gradients/gradcircle");
    const float wide = U(30.0f + 8.0f * beat) * size, r = U(8.0f) * size;
    c_.Stretch(soft, x - wide, y - wide, 2.0f * wide, 2.0f * wide, {0.55f, 0.20f, 1.0f, (0.50f + 0.30f * beat) * alpha});
    const auto wedge = [&](float k, const Vec4& c) { c_.Triangle(x - 1.12f * r * k, y - 0.72f * r * k, x + 1.12f * r * k, y - 0.72f * r * k, x, y + 1.10f * r * k, c); };
    wedge(1.42f, {1.0f, 1.0f, 1.0f, 0.95f * alpha});
    wedge(1.0f, Rgb(168, 92, 255, alpha));
}

// An AI player: a turquoise hexagon beside the mark, on the map, in the list of kills and on the score board. `r`: from its middle
// to a corner, in units
void TcHud::AiMark(float x, float y, float r, float alpha, bool letters) {
    const std::array<Vec2, 7> middle{Vec2{x, y}, Vec2{x, y}, Vec2{x, y}, Vec2{x, y}, Vec2{x, y}, Vec2{x, y}, Vec2{x, y}};
    const auto ring = [&](float k) {
        std::array<Vec2, 7> p;
        for (size_t i = 0u; i < p.size(); ++i) {
            const float t = kPi / 3.0f * static_cast<float>(i);
            p[i] = {x + std::cos(t) * U(r) * k, y + std::sin(t) * U(r) * k};
        }
        return p;
    };
    const std::array<Vec2, 7> in = ring(1.0f), rim = ring(1.26f), out = ring(1.26f + 1.0f / std::max(1.0f, U(r)));
    const Vec4 dark{0.0f, 0.10f, 0.12f, 0.92f * alpha};
    c_.Band(rim.data(), out.data(), 6, dark, {dark.x, dark.y, dark.z, 0.0f});
    c_.Band(middle.data(), rim.data(), 6, dark, dark);
    c_.Band(middle.data(), in.data(), 6, Rgb(96, 255, 236, alpha), Rgb(22, 214, 196, alpha));
    TcTextStyle st = St(TcLook::Plain, TcFace::MenuBold, r * 1.25f, alpha);
    if (!letters || st.size < 7.0f) return; // nobody could read them
    st.color = {0.0f, 0.10f, 0.12f, alpha};
    c_.Text(x, y + st.size * 0.357f, st, "AI", 1);
}

// The spy's goggles: two round windows that run into each other. What lies outside of them stays dimly visible.
void TcHud::GogglesRim(const RenderFrameData& f) {
    goggles01_ += ((f.hud.tc.goggles.on ? 1.0f : 0.0f) - goggles01_) * std::min(1.0f, dt_ * 16.0f);
    if (goggles01_ < 0.01f) {
        goggles01_ = 0.0f;
        return;
    }
    c_.ClearTilt();
    const float a = goggles01_, r = lerp(0.80f, 0.55f, a) * h_, aside = std::clamp(0.5f * w_ - 0.53f * h_, 0.0f, 0.36f * h_);
    c_.Rect(0.0f, 0.0f, w_, h_, {0.17f, 0.05f, 0.32f, 0.10f * a});
    // Seen from the middle of the picture the edge of both together is as far as the circle on that side
    constexpr int n = 128;
    std::array<Vec2, n + 1> soft, line, rim, edge, away;
    for (int i = 0; i <= n; ++i) {
        const float t = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(n), s = std::sin(t), k = -std::cos(t);
        const float far_off = std::fabs(s) * aside + std::sqrt(std::max(0.0f, r * r - aside * aside * k * k));
        const auto at = [&](float d) { return Vec2{0.5f * w_ + s * d, 0.5f * h_ + k * d}; };
        const size_t p = static_cast<size_t>(i);
        soft[p] = at(far_off - 0.075f * h_);
        line[p] = at(far_off - U(2.6f));
        rim[p] = at(far_off - U(1.4f));
        edge[p] = at(far_off);
        away[p] = at(far_off + w_);
    }
    const Vec4 dark{0.01f, 0.0f, 0.03f, 0.80f * a};
    c_.Band(soft.data(), edge.data(), n, {dark.x, dark.y, dark.z, 0.0f}, dark);
    c_.Band(edge.data(), away.data(), n, dark, {dark.x, dark.y, dark.z, 0.96f * a});
    c_.Band(line.data(), rim.data(), n, {0.74f, 0.56f, 1.0f, 0.42f * a}, {0.74f, 0.56f, 1.0f, 0.42f * a});
}

// ... and over whoever they rest on, what a stab would come to. An eye over each of those who would see it.
void TcHud::GogglesTarget(const RenderFrameData& f) {
    const TcGogglesHud& g = f.hud.tc.goggles;
    const float a = goggles01_;
    if (!g.on || a < 0.05f) return;
    c_.ClearTilt();
    const auto find = [&](int32_t id) -> const SoldierInstance* {
        for (size_t i = 0u; id >= 0 && i < f.soldiers.size() && i < f.soldier_ids.size(); ++i) if (f.soldier_ids[i] == static_cast<uint32_t>(id)) return &f.soldiers[i];
        return nullptr;
    };
    const SoldierInstance* const who = find(g.who);
    float x = 0.5f * w_, y = 0.5f * h_;
    if (!who) {
        goggles_who_ = -1;
        c_.Ring(x, y, U(19.0f), U(20.4f), 0.0f, 1.0f, {0.86f, 0.78f, 1.0f, 0.50f * a});
        for (int i = 0; i < 4; ++i) {
            const float s = i == 0 || i == 3 ? -1.0f : 1.0f; // left, right, below, above
            if (i < 2) c_.Rect(x + s * U(26.0f) - U(4.0f), y - U(0.7f), U(8.0f), U(1.4f), {0.86f, 0.78f, 1.0f, 0.60f * a});
            else c_.Rect(x - U(0.7f), y + s * U(26.0f) - U(4.0f), U(1.4f), U(8.0f), {0.86f, 0.78f, 1.0f, 0.60f * a});
        }
        return;
    }
    if (goggles_who_ != g.who) goggles_odds_ = 0.0f;
    goggles_who_ = g.who;
    goggles_odds_ += (g.odds01 - goggles_odds_) * std::min(1.0f, dt_ * 9.0f);
    const bool lies = (who->team_and_flags & (1u << 16)) != 0u, low = (who->team_and_flags & (1u << 7)) != 0u;
    const float half = lies ? 0.35f : (low ? 0.60f : 0.87f);
    if (!Project(who->pos + Vec3{0.0f, half, 0.0f}, x, y)) return;
    const float per_m = fov_y_ / std::max(0.7f, length(who->pos + Vec3{0.0f, half, 0.0f} - eye_));
    const float hw = std::clamp((lies ? 0.9f : 0.46f) * per_m, U(13.0f), U(190.0f)), hh = std::clamp((half + 0.07f) * per_m, U(15.0f), U(260.0f));

    static constexpr Vec4 kBad{1.0f, 0.30f, 0.20f, 1.0f}, kSoSo{1.0f, 0.80f, 0.22f, 1.0f};
    const Vec4 kGood = TcColorblindOn() ? Vec4{0.36f, 0.76f, 1.0f, 1.0f} : Vec4{0.42f, 0.95f, 0.46f, 1.0f};
    const auto shade = [&](const Vec4& c, float alpha) { return Vec4{c.x, c.y, c.z, alpha * a}; };
    const float odds = goggles_odds_;
    const bool known = !f.hud.tc.spy.covered, too_far = g.dist_m > 40.0f && !known;
    const char* verdict = "CLEAN KILL";
    Vec4 c = kGood;
    if (known) { verdict = "THEY KNOW YOU"; c = kBad; }
    else if (too_far) { verdict = "TOO FAR TO TELL"; c = {0.80f, 0.80f, 0.86f, 1.0f}; }
    else if (odds < 0.40f) { verdict = "SUICIDE"; c = lerp(kBad, kSoSo, 0.5f * Sat((odds - 0.20f) / 0.20f)); }
    else if (odds < 0.68f) { verdict = "A GAMBLE"; c = kSoSo; }
    else if (g.runs) { verdict = "CATCH THEM"; c = lerp(kSoSo, kGood, 0.4f); } // nobody would notice, if only one got there
    else if (!g.back) { verdict = "GET BEHIND THEM"; c = lerp(kSoSo, kGood, 0.4f); }

    // Corners around them
    const float leg = std::min(U(14.0f), 0.55f * hw), t = std::max(1.5f, U(1.8f));
    for (int k = 0; k < 4; ++k) {
        const float sx = k % 2 == 0 ? -1.0f : 1.0f, sy = k < 2 ? -1.0f : 1.0f, ex = x + sx * hw, ey = y + sy * hh;
        c_.Rect(sx < 0.0f ? ex : ex - leg, sy < 0.0f ? ey : ey - t, leg, t, shade(c, 0.95f));
        c_.Rect(sx < 0.0f ? ex : ex - t, sy < 0.0f ? ey : ey - leg, t, leg, shade(c, 0.95f));
    }

    // The odds, what they come from, and on which side there is room for that
    const bool left = x + hw + U(230.0f) > w_ - mx_;
    const int align = left ? 2 : 0;
    const float dir = left ? -1.0f : 1.0f, x0 = x + dir * (hw + U(12.0f)), y0 = std::clamp(y - 0.5f * hh - U(16.0f), U(60.0f), h_ - U(200.0f));
    struct Line { char text[64]; bool good; } lines[4];
    size_t n = 0u;
    const auto say = [&](bool good, const char* one, const char* many, int count) {
        if (n >= std::size(lines)) return;
        if (count == 1) std::snprintf(lines[n].text, sizeof(lines[n].text), "%s", one);
        else std::snprintf(lines[n].text, sizeof(lines[n].text), many, count);
        lines[n++].good = good;
    };
    if (!too_far) {
        if (g.eyes > 0u) say(false, "SOMEBODY MIGHT SEE IT", "%d MIGHT SEE IT", g.eyes);
        else say(true, "NOBODY IS LOOKING", "", 1);
        if (g.ears > 0u) say(false, "SOMEBODY MIGHT HEAR IT", "%d MIGHT HEAR IT", g.ears);
        if (g.coming > 0u) say(false, "SOMEBODY IS ON THE WAY THERE", "%d ARE ON THEIR WAY THERE", g.coming);
    }
    if (g.runs) say(false, "ON THE RUN", "", 1);
    else if (g.back) say(true, "BACK TURNED", "", 1);
    else say(false, "LOOKS YOUR WAY", "", 1);
    const float wide = U(210.0f), high = U(42.0f + 14.0f * static_cast<float>(n));
    const Vec4 dark{0.05f, 0.01f, 0.10f, 0.62f * a}, clear{0.05f, 0.01f, 0.10f, 0.0f};
    c_.GradientH(left ? x0 - wide : x0 - U(4.0f), y0 - U(4.0f), wide + U(4.0f), high, left ? clear : dark, left ? dark : clear);
    const float rx = x0 + dir * U(18.0f), ry = y0 + U(15.0f);
    c_.Ring(rx, ry, U(12.4f), U(15.6f), 0.0f, 1.0f, {1.0f, 1.0f, 1.0f, 0.20f * a});
    if (!too_far) c_.Ring(rx, ry, U(12.0f), U(16.0f), 0.0f, std::clamp(odds, 0.0f, 1.0f), shade(c, 0.95f));
    char s[48];
    std::snprintf(s, sizeof(s), "%d", static_cast<int>(std::lround(odds * 20.0f)) * 5); // it is an estimate: nothing finer than that
    if (too_far) std::snprintf(s, sizeof(s), "?");
    c_.Text(rx, ry + 0.357f * U(14.0f), St(TcLook::Plain, TcFace::MenuBold, 14.0f, a), s, 1);
    TcTextStyle big = St(TcLook::Plain, TcFace::MenuBold, 18.0f, a);
    big.color = shade(c, 1.0f);
    const float tx = x0 + dir * U(40.0f);
    c_.Text(tx, y0 + U(13.0f), big, verdict, align);
    std::snprintf(s, sizeof(s), "%s  %d M", g.name, std::max(1, static_cast<int>(std::lround(g.dist_m))));
    c_.Text(tx, y0 + U(27.0f), St(TcLook::Plain, TcFace::MenuMedium, 12.5f, 0.85f * a), Upper(s), align);
    for (size_t k = 0u; k < n; ++k) {
        const float by = y0 + U(45.0f + 14.0f * static_cast<float>(k));
        c_.Rect(x0 + dir * U(5.0f) - (left ? U(4.0f) : 0.0f), by - U(6.4f), U(4.0f), U(4.0f), shade(lines[k].good ? kGood : Vec4{1.0f, 0.58f, 0.22f, 1.0f}, 0.95f));
        c_.Text(x0 + dir * U(15.0f), by, St(TcLook::Plain, TcFace::MenuMedium, 12.5f, 0.95f * a), lines[k].text, align);
    }

    // An eye over each of those who would see it; round the middle of the picture for those one cannot see from here
    const auto eye = [&](float ex, float ey, float size, float alpha) {
        const float r = U(11.0f) * size, up = U(7.0f) * size, thick = std::max(0.6f, U(0.9f) * size), corner = std::acos(std::clamp(up / r, 0.0f, 1.0f)) / (2.0f * kPi);
        const auto lids = [&](float dy, float fat, const Vec4& o) { // two arcs that meet at the corners, and the pupil between them
            c_.Ring(ex, ey + dy + up, r - fat, r + fat, 0.0f, corner, o);
            c_.Ring(ex, ey + dy + up, r - fat, r + fat, 1.0f - corner, 1.0f, o);
            c_.Ring(ex, ey + dy - up, r - fat, r + fat, 0.5f - corner, 0.5f + corner, o);
            c_.Disc(ex, ey + dy, U(2.3f) * size + fat - thick, o);
        };
        lids(0.0f, 2.6f * thick, {0.0f, 0.0f, 0.0f, 0.45f * alpha * a});
        lids(0.0f, thick, {1.0f, 0.62f, 0.24f, alpha * a});
    };
    for (const int32_t id : g.watchers) {
        const SoldierInstance* const w = find(id);
        if (!w) continue;
        const float top = (w->team_and_flags & (1u << 16)) != 0u ? 0.75f : ((w->team_and_flags & (1u << 7)) != 0u ? 1.5f : 2.1f);
        float ex, ey;
        if (Project(w->pos + Vec3{0.0f, top, 0.0f}, ex, ey) && ex > 0.06f * w_ && ex < 0.94f * w_ && ey > 0.05f * h_ && ey < 0.95f * h_) {
            eye(ex, ey, 1.0f, 0.95f);
            continue;
        }
        const Vec3 d = w->pos - eye_;
        const float turn = std::atan2(d.x * right_.x + d.z * right_.z, d.x * fwd_.x + d.z * fwd_.z), ring = 0.43f * h_;
        const float ox = 0.5f * w_ + std::sin(turn) * ring, oy = 0.5f * h_ - std::cos(turn) * ring;
        eye(ox, oy, 0.85f, 0.80f);
        const float dx = std::sin(turn), dy = -std::cos(turn), far_off = U(15.0f), wide_off = U(4.5f); // and where to look for them
        c_.Triangle(ox + dx * (far_off + U(6.0f)), oy + dy * (far_off + U(6.0f)), ox + dx * far_off - dy * wide_off, oy + dy * far_off + dx * wide_off,
                    ox + dx * far_off + dy * wide_off, oy + dy * far_off - dx * wide_off, {1.0f, 0.62f, 0.24f, 0.80f * a});
    }
}

// How the player gets on as a spy, or as one of those who have joined them, above the health.
void TcHud::SpyStrip(const RenderFrameData& f) {
    const TcSpyHud& s = f.hud.tc.spy;
    spy_age_ = s.on ? spy_age_ + dt_ : 0.0f;
    if ((!s.on && !s.company) || f.hud.tc.in_scene) return;
    TiltRight(R(1194.0f), B(669.0f));
    const float right = R(1258.0f), wide = U(212.0f);
    char head[64], note[80] = "";
    TcLook look = TcLook::Spy;
    if (!s.covered) {
        look = TcLook::Warning;
        std::snprintf(head, sizeof(head), s.company ? "THEY KNOW YOU NOW" : "COVER BLOWN");
        std::snprintf(note, sizeof(note), s.back_sec > 0.0f ? "OUT OF SIGHT FOR %d MORE SECONDS" : "STAY OUT OF SIGHT", static_cast<int>(std::ceil(s.back_sec)));
    } else if (s.company) {
        const PlayerHudState& hud = f.hud;
        const bool mines = hud.gadget2_id == KitGadgetId::Claymore && hud.gadget2_ammo > 0;
        if (s.wonder01 > 0.0f) look = TcLook::Orange;
        std::snprintf(head, sizeof(head), "%s", s.wonder01 > 0.0f ? "THEY MAY NOTICE YOU" : "DISGUISED");
        std::snprintf(note, sizeof(note), "%s", mines ? "CLAYMORES [4] FIRST, THEN THE KNIFE" : "KNIFE THEM FROM THE SIDE OR BEHIND");
    } else {
        if (s.wonder01 > 0.0f) {
            look = TcLook::Orange;
            std::snprintf(head, sizeof(head), "THEY MAY NOTICE YOU");
        } else {
            std::snprintf(head, sizeof(head), "YOU ARE %s", s.as[0] ? s.as : "ONE OF THEM");
        }
        if (spy_age_ < 12.0f) std::snprintf(note, sizeof(note), "%s: GOGGLES WITH YOUR ODDS", OwnKey("RMB").c_str());
        else if (s.guests > 0u) std::snprintf(note, sizeof(note), "%d COMRADE%s WITH YOU", s.guests, s.guests == 1u ? "" : "S");
        else std::snprintf(note, sizeof(note), s.beacon_left ? "COMRADES CAN JOIN YOU, OR YOUR BEACON [4]" : "COMRADES CAN JOIN YOU");
    }
    if (s.covered && s.doubter_m >= 0.0f) { // the test shot comes from there, in a moment
        const float a = std::fabs(s.doubter_deg);
        look = TcLook::Orange;
        std::snprintf(head, sizeof(head), "SOMEBODY DOUBTS YOU");
        std::snprintf(note, sizeof(note), "%d M %s. GET OUT OF SIGHT", std::max(1, static_cast<int>(std::lround(s.doubter_m))),
            a < 45.0f ? "AHEAD OF YOU" : (a > 135.0f ? "BEHIND YOU" : (s.doubter_deg > 0.0f ? "TO YOUR RIGHT" : "TO YOUR LEFT")));
    }
    const float y = B(541.0f);
    c_.GradientH(right - wide - U(60.0f), y - U(24.0f), wide + U(70.0f), U(48.0f), {0.10f, 0.02f, 0.20f, 0.0f}, {0.10f, 0.02f, 0.20f, 0.55f});
    c_.Text(right, y - U(5.0f), St(look, TcFace::MenuBold, 20.0f), Upper(head), 2);
    if (note[0]) c_.Text(right, y + U(12.0f), St(TcLook::Plain, TcFace::MenuMedium, 15.0f, 0.9f), note, 2);
    if (s.covered && s.wonder01 > 0.0f) { // for how much longer
        const float x = right - wide, by = y + U(17.0f), bh = std::max(2.0f, U(3.0f));
        c_.Rect(x, by, wide, bh, {0.62f, 0.52f, 0.78f, 0.30f});
        c_.Rect(x, by, wide * Sat(s.wonder01), bh, Rgb(255, 160, 60, 0.95f));
    }
    c_.ClearTilt();
}

// Marks stand this far above the point over a head they belong to.
static constexpr float kTagUp = 10.0f;

static TcMarkOf ColourOf(TcLook look) { return look == TcLook::Enemy ? TcMarkOf::Them : (look == TcLook::Squad ? TcMarkOf::Squad : TcMarkOf::Us); }

// The middle of a name over its mark: further up over a tall one, and over the bar of somebody's health.
float TcHud::NameOver(const HeadTag& t) const {
    const float tall = t.spy ? 22.0f : kTcMarks[static_cast<size_t>(t.mark)].h * t.zoom;
    return U((t.hp01 >= 0.0f ? 18.8f : 10.0f) + std::max(0.0f, tall * 0.5f - 5.0f));
}

// The tag of somebody or something: the mark, beside it a star for whoever leads a squad, above it the name and in plain view how they are.
void TcHud::DrawTag(const HeadTag& t) {
    const TcMarkIcon& m = kTcMarks[static_cast<size_t>(t.mark)];
    float x = t.x;
    if (t.leader) {
        const float w = m.w * t.zoom, star = kTcMarks[static_cast<size_t>(TcMark::Star)].w, all = star + 10.4f + w;
        DrawMark(TcMark::Star, ColourOf(t.look), t.x + U((star - all) * 0.5f), t.y, 1.0f, t.alpha);
        x += U((all - w) * 0.5f);
    }
    if (t.spy) SpyMark(x, t.y, t.zoom, t.alpha);
    else DrawMark(t.mark, ColourOf(t.look), x, t.y, t.zoom, t.alpha);
    if (t.ai) AiMark(x + U((t.spy ? 13.0f : m.w * 0.5f) * t.zoom + 10.0f), t.y, 7.4f, t.alpha);
    if (!t.name || t.name[0] == '\0') return;
    const TcTextStyle st = St(t.look, TcFace::MenuMedium, tags_.name_size, t.alpha);
    const float name_y = t.y - NameOver(t);
    c_.Text(t.x, name_y + st.size * 0.357f, st, t.name, 1);
    if (t.hp01 < 0.0f) return;

    // The colours of the bars in TC's picture of its marks: what is left, what is gone, the glow, the ends
    struct Bar { Vec4 left, gone, glow, ends; };
    static const Bar kBars[4] = {
        {Rgb(171, 248, 248, 0.97f), Rgb(89, 234, 234, 0.23f), Rgb(0, 212, 220, 0.22f), Rgb(0, 220, 220, 0.69f)},
        {Rgb(214, 255, 171, 0.97f), Rgb(150, 235, 110, 0.25f), Rgb(110, 220, 60, 0.22f), Rgb(116, 220, 80, 0.70f)},
        {Rgb(255, 217, 162, 0.98f), Rgb(255, 148, 91, 0.42f), Rgb(255, 96, 0, 0.24f), Rgb(255, 99, 7, 0.72f)},
        {Rgb(222, 196, 255, 0.97f), Rgb(190, 130, 255, 0.28f), Rgb(168, 92, 255, 0.26f), Rgb(176, 104, 255, 0.72f)}};
    Bar c = kBars[t.look == TcLook::Spy ? 3u : static_cast<size_t>(ColourOf(t.look))];
    for (Vec4* v : {&c.left, &c.gone, &c.glow, &c.ends}) *v = t.look == TcLook::Enemy ? TcEnemyTint(*v) : (t.look == TcLook::Squad ? TcSquadTint(*v) : *v);
    const float w = std::round(U(tags_.health_bar)), h = std::max(2.0f, std::round(U(3.0f))), end = std::max(1.0f, std::round(U(1.0f)));
    const float bx = std::round(t.x - w * 0.5f), by = std::round(name_y + U(10.2f) - h * 0.5f), hp = std::round(w * Sat(t.hp01));
    c_.Rect(bx - U(2.0f), by - U(2.0f), w + U(4.0f), h + U(4.0f), Fade(c.glow, t.alpha));
    c_.Rect(bx + hp, by, w - hp, h, Fade(c.gone, t.alpha));
    c_.Rect(bx, by, hp, h, Fade(c.left, t.alpha));
    for (const float ex : {bx - end, bx + w}) c_.Rect(ex, by - end, end, h + 2.0f * end, Fade(c.ends, t.alpha));
}

// Friends are a small blue mark, wherever they are, or a sign of what they need badly; of the others one sees only who has been spotted.
// Names come up for those close by or near the middle of the screen, and their health where nothing is in between.
void TcHud::Soldiers(const RenderFrameData& f) {
    const TcTagRules& r = tags_.people;
    const bool squad_known = f.hud.tc.squad.size() > 1u;
    struct Named { HeadTag tag; float away; };
    std::array<Named, 24> named;                // whoever gets a name, the nearest to the crosshair first
    size_t count = 0u;
    for (const WorldIffMarker& m : f.world_markers) {
        if (m.is_lab_banner || (m.is_squadmate && squad_known)) continue;
        if (m.is_vehicle && !f.hud.tc.wheel_kinds.empty()) {
            WheelMark(f, m);
            continue;
        }
        HeadTag t;
        if (!Project(m.world_pos, t.x, t.y)) continue;
        t.y -= U(kTagUp);
        const float dx = t.x - w_ * 0.5f, dy = t.y - h_ * 0.5f, away = std::sqrt(dx * dx + dy * dy);
        t.look = m.is_enemy ? TcLook::Enemy : (m.is_spy ? TcLook::Spy : (m.is_squadmate ? TcLook::Squad : TcLook::Friend));
        t.leader = m.is_leader;
        t.alpha = m.is_enemy ? Sat(m.spot_timer / 0.6f) : (scoped_ ? 0.5f : 0.95f);
        if (m.is_enemy) t.zoom = 1.0f + 0.7f * Sat(1.0f - m.spot_age / 0.22f);
        if (m.is_spy) { t.spy = true; t.zoom = lerp(1.2f, 0.9f, Sat(m.dist_m / 150.0f)); }
        else if (m.needs != 0u) t.mark = m.needs == 1u ? TcMark::NeedsMedic : TcMark::NeedsAmmo;
        t.ai = !m.is_vehicle && m.soldier >= 0 && f.hud.tc.IsAi(m.soldier);
        if (m.dist_m < r.label_m || away < U(r.Look(m.dist_m))) {
            t.name = m.name[0] ? m.name : m.tag;
            if (m.los_visible) t.hp01 = m.hp_frac;
            size_t at = count;
            while (at > 0u && named[at - 1u].away > away) --at;
            if (at < named.size()) {
                if (count == named.size()) {    // the last one has to do without
                    HeadTag last = named[--count].tag;
                    last.name = nullptr;
                    DrawTag(last);
                }
                for (size_t k = count++; k > at; --k) named[k] = named[k - 1u];
                named[at] = {t, away};
                continue;
            }
            t.name = nullptr;
        }
        DrawTag(t);
    }
    for (size_t i = 0u; i < count; ++i) {       // the nearest has the first choice of the room
        HeadTag& t = named[i].tag;
        if (!NameFits(t.x, t.y - NameOver(t), c_.TextWidth(St(t.look, TcFace::MenuMedium, tags_.name_size), t.name))) t.name = nullptr;
    }
    for (size_t i = count; i-- > 0u;) DrawTag(named[i].tag);
}

// The player's squad stays in the picture: whoever is not in it waits at its edge. And everybody who has fallen: a skull, or for
// whoever carries a defibrillator that they can be brought back.
void TcHud::SquadTags(const RenderFrameData& f) {
    const TcMatchHud& m = f.hud.tc;
    const TcTagRules& r = tags_.people;
    const TcMark fallen = m.can_revive ? TcMark::Revive : TcMark::Dead;
    for (const TcDownedMate& d : m.downed) {
        HeadTag t;
        if (d.squad || !Project({d.pos.x, d.pos.y + 0.45f, d.pos.z}, t.x, t.y)) continue;
        t.y -= U(kTagUp);
        t.mark = fallen;
        t.leader = d.leader;
        t.alpha = (scoped_ ? 0.5f : 0.95f) * Sat((60.0f - length(d.pos - eye_)) / 10.0f);
        DrawTag(t);
    }
    for (const TcSquadMate& mate : m.squad) {
        if (mate.is_you || mate.life == TcLifeState::Dead || mate.rides == 2u) continue; // who sits beside the player stands in the list of the seats
        const float dist = length(mate.pos - eye_);
        if (dist < 0.8f) continue;
        const bool down = mate.life != TcLifeState::Alive;
        if (!down && !m.server.On(TcRule::NameTags) && !TcLooksAt(f, mate.pos + Vec3{ 0.0f, 1.25f, 0.0f })) continue;
        const WorldIffMarker* seen = nullptr;
        for (const WorldIffMarker& w : f.world_markers) if (mate.soldier >= 0 && w.soldier == mate.soldier) { seen = &w; break; }
        HeadTag t;
        const Vec3 at = seen && !down ? seen->world_pos : Vec3{mate.pos.x, mate.pos.y + (down ? 0.45f : mate.rides != 0u ? 2.7f : kTcTagAt[0]), mate.pos.z};
        const bool edge = Snap(at, kTagUp, r.safe, t.x, t.y);
        if (mate.rides != 0u) { // several in one vehicle: one above the other
            for (const TcSquadMate& other : m.squad) {
                if (&other == &mate) break;
                if (other.rides == 1u && length(other.pos - mate.pos) < 0.5f) t.y -= U(30.0f);
            }
        }
        t.look = mate.spy ? TcLook::Spy : TcLook::Squad;
        t.leader = mate.leader;
        t.alpha = scoped_ ? 0.5f : 0.95f;
        t.name = mate.name;
        t.mark = down ? fallen : TcClassMark(mate.cls);
        t.ai = mate.soldier >= 0 && m.IsAi(mate.soldier);
        if (mate.spy && !down) { t.spy = true; t.zoom = lerp(1.2f, 0.9f, Sat(dist / 150.0f)); }
        else if (seen && !down && seen->needs != 0u) t.mark = seen->needs == 1u ? TcMark::NeedsMedic : TcMark::NeedsAmmo;
        if (seen && seen->los_visible && !down && !edge) t.hp01 = mate.hp01;
        const float wide = c_.TextWidth(St(t.look, TcFace::MenuMedium, tags_.name_size), t.name);
        if (edge) {
            const bool low = t.y > B(590.0f); // between the panels in the corners
            const float room = std::max(0.5f * w_ * (1.0f - r.safe), wide * 0.5f + U(6.0f));
            t.x = std::clamp(t.x, low ? L(405.0f) + wide * 0.5f : room, low ? R(1010.0f) - wide * 0.5f : w_ - room);
            t.y = std::max(t.y, NameOver(t) + U(8.0f));
        }
        // The squad is always named. Several who are behind the player would cover each other: they stand one over the other
        const float step = U(t.y < h_ * 0.3f ? 30.0f : -30.0f);
        for (int tries = 0; !NameFits(t.x, t.y - NameOver(t), wide) && edge && tries < 3; ++tries) t.y += step;
        DrawTag(t);
    }
}

// What the own side has set up, in the colour of its owner and with the star of a leader, and what has been spotted of the other's.
// How far TC shows it is not known: up to 60 m here.
void TcHud::Equipment(const RenderFrameData& f) {
    struct Near { float dist; const DeployedGadgetRenderInstance* g; };
    std::array<Near, 16> near_by;
    size_t count = 0u;
    for (const DeployedGadgetRenderInstance& g : f.deployed_gadgets) {
        const KitGadgetId id = static_cast<KitGadgetId>(g.gadget_id);
        const TcMark mark = TcGadgetMark(id);
        const bool ours = g.team == side_, supply = mark == TcMark::MedicBag || mark == TcMark::AmmoCrate;
        const float dist = length(g.pos - eye_);
        if (mark == TcMark::Count || (!ours && (g.flags & 8u) == 0u) || dist > (supply ? tags_.supplies.draw_m : (ours ? 60.0f : 150.0f))) continue;
        size_t at = count;
        while (at > 0u && near_by[at - 1u].dist > dist) --at;
        if (at >= near_by.size()) continue;
        count = std::min(count + 1u, near_by.size());
        for (size_t k = count - 1u; k > at; --k) near_by[k] = near_by[k - 1u];
        near_by[at] = {dist, &g};
    }
    for (size_t i = count; i-- > 0u;) {
        const DeployedGadgetRenderInstance& g = *near_by[i].g;
        const float dist = near_by[i].dist;
        const bool ours = g.team == side_;
        HeadTag t;
        t.mark = TcGadgetMark(static_cast<KitGadgetId>(g.gadget_id));
        const bool supply = t.mark == TcMark::MedicBag || t.mark == TcMark::AmmoCrate;
        const TcTagRules& r = supply ? tags_.supplies : tags_.marks;
        if (!Project({g.pos.x, g.pos.y + r.Above(dist), g.pos.z}, t.x, t.y)) continue;
        t.y -= U(r.up);
        t.zoom = r.Size(dist);
        t.alpha = (scoped_ ? 0.5f : 1.0f) * (supply ? r.Far(dist) : r.Close(dist) * (ours ? Sat((60.0f - dist) / 15.0f) : 1.0f));
        const size_t place = (g.flags >> 5u) & 7u;  // of its owner in the player's squad
        t.look = !ours ? TcLook::Enemy : (place != 0u || (g.flags & 4u) != 0u ? TcLook::Squad : TcLook::Friend);
        if (!supply) {
            t.leader = ours && (g.flags & 16u) != 0u;
            const std::vector<TcSquadMate>& squad = f.hud.tc.squad;
            if (place != 0u && place <= squad.size() && !squad[place - 1u].is_you) t.name = squad[place - 1u].name;
            if (t.name && !NameFits(t.x, t.y - NameOver(t), c_.TextWidth(St(t.look, TcFace::MenuMedium, tags_.name_size), t.name))) t.name = nullptr;
        }
        DrawTag(t);
    }
}

// A live grenade: a pulsing orange light, at the edge of the screen with a ring.
void TcHud::Grenades(const RenderFrameData& f) {
    const TcTagRules& r = tags_.alerts;
    for (const TcGrenadeWarning& g : f.hud.tc.grenades) {
        if (g.dist_m > r.draw_m) continue;
        float x, y;
        const bool edge = Snap({g.pos.x, g.pos.y + r.Above(g.dist_m) + 0.1f, g.pos.z}, r.up, r.safe, x, y);
        const float a = r.Far(g.dist_m), size = r.Size(g.dist_m);
        const float t = std::fmod(time_ * 30.0f, 12.0f);
        const float beat = t < 3.0f ? lerp(1.0f, 1.5f, t / 3.0f) : (t < 7.0f ? 1.5f : lerp(1.5f, 1.0f, (t - 7.0f) / 5.0f));
        c_.Pulse(c_.SpriteId("alertmanager/#3"), x, y, beat * size, {1.0f, 1.0f, 1.0f, a});
        const float p = std::fmod(time_ * 30.0f, 24.0f) / 24.0f;
        const float ra = p < 0.125f ? p / 0.125f * 0.5f : 0.5f * (1.0f - (p - 0.125f) / 0.875f);
        if (edge) c_.Pulse(c_.SpriteId("alertmanager/#6"), x, y, (1.0f + p) * size, {1.0f, 1.0f, 1.0f, ra * a});
        const int nade = c_.ImageId("ui/art/persistence/weapons/grenade");
        if (nade >= 0) c_.Picture(nade, x - U(36.0f) * size, y - U(9.0f) * size, U(72.0f) * size, U(18.0f) * size, {1.0f, 1.0f, 1.0f, a});
    }
}

// ---------------------------------------------------------------------------
// Around the crosshair
// ---------------------------------------------------------------------------

void TcHud::Crosshair(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    if (m.wheel.on) return WheelSight(f);
    if (hud.in_vehicle_idx >= 0 || hud.parachuting || hud.swimming || hud.on_ladder || scoped_ || HudUsesBinoculars(hud)) return;
    if (m.remote != TcRemoteView::None || goggles01_ > 0.2f) return;
    const KitEquipSlot slot = static_cast<KitEquipSlot>(hud.active_slot);
    float cx = w_ * 0.5f, cy = h_ * 0.5f;
    if (f.outside.on && !Project(f.outside.aim, cx, cy)) return; // from over the shoulder shots do not go to the middle of the picture

    // How far the shots can stray, as a distance on the screen
    float want;
    if (m.crosshair_spread_deg >= 0.0f) {
        want = std::tan(deg_to_rad(std::min(m.crosshair_spread_deg, 30.0f))) * fov_y_;
    } else {
        want = U(hud.prone ? 4.0f : (hud.crouched ? 7.0f : 10.0f)) + U(20.0f) * Sat(hud.move_speed_norm) + U(14.0f) * Sat(hud.weapon_recoil);
    }
    spread_px_ += (want - spread_px_) * Sat(dt_ * (want > spread_px_ ? 28.0f : 11.0f));
    const TcCrosshair kind = TcCrosshairOf(slot, static_cast<PrimaryWeaponId>(hud.primary_weapon_id), slot == KitEquipSlot::Gadget1 ? hud.gadget1_id : hud.gadget2_id);
    if (kind == TcCrosshair::None) return;
    // It goes when somebody aims, except over a launcher that hangs under a rifle
    const bool hides = hud.ads_active && !(kind == TcCrosshair::Ladder && m.launcher_under_gun);
    crosshair01_ = Sat(crosshair01_ + (hides ? -dt_ / 0.2f : dt_ / 0.1f));
    float a = 0.92f * crosshair01_;
    if (hud.sprinting) a *= 0.0f;
    if (hud.reload_progress > 0.001f) a *= 0.45f;
    if (hud.knife_swing01 > 0.0f || m.on_friend) a = 0.0f;
    if (a <= 0.01f) return;
    const Vec4 c{1.0f, 1.0f, 1.0f, a};

    // TC's movie Crosshair: the arms stand as far out as the shots stray, as a share of the 5 degrees of the weapon's CrosshairScaleMax,
    // and the whole picture grows with it
    const float share = std::min(rad_to_deg(std::atan(spread_px_ / std::max(1.0f, fov_y_))) / 5.0f, 1.5f), zoom = 0.64f + share / 3.0f;
    if (kind != TcCrosshair::Arms) {
        c_.Icon(c_.SpriteId(kind == TcCrosshair::Circle ? "crosshair/#8" : kind == TcCrosshair::Ladder ? "crosshair/#3" : "crosshair/#5"), cx, cy,
                kind == TcCrosshair::Dot ? 0.64f : zoom, c);
        return;
    }
    const int arm = c_.SpriteId("crosshair/#11"); // 13 by 6 units with its origin in the outer corner
    const float reach = U(100.0f * share * zoom), half = U(3.0f * zoom);
    c_.Icon(arm, cx - reach, cy - half, zoom, c);
    c_.Icon(arm, cx + reach, cy - half, zoom, c, 0.0f, true);
    c_.Icon(arm, cx + half, cy - reach, zoom, c, 0.25f);
    c_.Icon(arm, cx - half, cy + reach, zoom, c, 0.75f);
}

// Four strokes around the crosshair, picture by picture as in TC's movie "HitIndicator". A hard hit begins with a flash and stays longer.
void TcHud::HitMarker(const RenderFrameData& f) {
    static constexpr float kLight[] = {1.0f, 0.5f, 0.45f, 0.39f, 0.33f, 0.28f, 0.22f, 0.17f, 0.11f, 0.05f, 0.0f};
    static constexpr float kHeavy[] = {1.0f, 1.0f, 0.85f, 0.80f, 0.76f, 0.71f, 0.66f, 0.61f, 0.57f, 0.52f, 0.47f, 0.43f, 0.38f, 0.33f, 0.29f, 0.24f, 0.19f, 0.14f, 0.09f, 0.05f, 0.0f};
    static constexpr float kTurn[4] = {0.0f, 0.25f, 0.75f, 0.5f};
    const PlayerHudState& hud = f.hud;
    if (hud.hitmarker_timer > last_hit_timer_ + 0.001f) {
        hit_age_ = 0.0f;
        hit_heavy_ = hud.hitmarker_heavy;
    }
    last_hit_timer_ = hud.hitmarker_timer;
    const float t = hit_age_ * 30.0f, a = hit_heavy_ ? Picture(kHeavy, hit_age_) : Picture(kLight, hit_age_);
    hit_age_ += dt_;
    float cx = w_ * 0.5f, cy = h_ * 0.5f;
    if (a <= 0.0f || (f.outside.on && !Project(f.outside.aim, cx, cy))) return;
    const float out = lerp(18.0f, 20.0f, Sat(t / (hit_heavy_ ? 20.0f : 10.0f)));
    const int tick = c_.SpriteId("hitindicator/#3");
    for (int i = 0; i < 4; ++i) {
        const float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f;
        c_.Icon(tick, cx + sx * U(out), cy + sy * U(out), 1.0f, {1.0f, 1.0f, 1.0f, a}, kTurn[i]);
        if (hit_heavy_ && t < 1.0f) c_.Icon(tick, cx + sx * U(19.0f), cy + sy * U(19.0f), 1.13f, {1.0f, 1.0f, 1.0f, 1.0f}, kTurn[i]);
    }
}

// Red arc on the side the hit came from.
void TcHud::DamageDirection(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    if (hud.damage_flash_timer > last_flash_ + 0.02f) {
        dir_age_ = hud.tc.hurt_by_nobody ? 99.0f : 0.0f;
        dir_angle_ = hud.hit_dir_angle;
        dir_heavy_ = hud.hp < 50.0f || hud.damage_punch_intensity > 0.6f;
    }
    last_flash_ = hud.damage_flash_timer;
    dir_age_ += dt_;
    const float life = dir_heavy_ ? 0.97f : 0.55f;
    if (dir_age_ >= life) return;
    const float hold = dir_heavy_ ? 0.30f : 0.05f;
    const float t = Sat((dir_age_ - hold) / (life - hold));
    const float a = (dir_heavy_ ? 1.0f : 0.75f) * (1.0f - t);
    const float jitter = dir_age_ < hold ? U(1.5f) * std::sin(time_ * 90.0f) : 0.0f;
    const float grow = 1.0f + 0.1f * t;
    const float ang = dir_angle_;
    const float r = U(100.0f) * grow + jitter;
    const int arc = c_.SpriteId(dir_heavy_ ? "damageindicator/#5/fullhit" : "damageindicator/#5/minorhit");
    const float x = w_ * 0.5f + std::sin(ang) * r, y = h_ * 0.5f - std::cos(ang) * r;
    if (arc >= 0) {
        c_.Pulse(arc, x, y, grow, {1.0f, 1.0f, 1.0f, a}, ang / 6.2831853f);
    } else {
        const float turn = ang / 6.2831853f;
        c_.Ring(w_ * 0.5f, h_ * 0.5f, r, r + U(18.0f), turn - 0.09f, turn + 0.09f, {0.9f, 0.08f, 0.05f, 0.7f * a});
    }
}

// Blood at the rim of the view when hurt. The renderer already greys and blurs the picture; on TC levels it draws
// TC's own blood as well.
void TcHud::ScreenEdges(const RenderFrameData& f) {
    if (f.fx.active) return;
    const PlayerHudState& hud = f.hud;
    const float flash = Sat(hud.damage_flash_timer / 0.4f);
    const float low = Sat((38.0f - hud.hp) / 38.0f) * (0.75f + 0.25f * std::sin(time_ * 4.4f));
    const float a = std::max(flash * 0.34f, low * 0.42f);
    if (a < 0.01f) return;
    const Vec4 in{0.45f, 0.01f, 0.0f, 0.0f}, out{0.42f, 0.01f, 0.0f, a};
    const float dx = w_ * 0.17f, dy = h_ * 0.20f;
    c_.GradientH(0.0f, 0.0f, dx, h_, out, in);
    c_.GradientH(w_ - dx, 0.0f, dx, h_, in, out);
    c_.GradientV(0.0f, 0.0f, w_, dy, out, in);
    c_.GradientV(0.0f, h_ - dy, w_, dy, in, out);
}

// ---------------------------------------------------------------------------
// Sights that fill the screen
// ---------------------------------------------------------------------------

void TcHud::Scope(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    scoped_ = false;
    const float cx = w_ * 0.5f, cy = h_ * 0.5f;
    const Vec4 black{0.0f, 0.0f, 0.0f, 1.0f};

    if (m.remote == TcRemoteView::Mortar) return; // aimed on the map
    if (m.remote == TcRemoteView::Launcher) {
        scoped_ = true;
        LauncherSight(f);
        return;
    }
    if (m.remote != TcRemoteView::None) {
        // Pictures sent by a drone, a robot or a camera
        scoped_ = true;
        const Vec4 line = Rgb(190, 235, 255, 0.80f);
        const float t = std::max(1.0f, U(1.4f));
        const bool own_picture = f.fx.active;              // TC's own grain and dark rim lie on it already
        for (int i = 0; i < 90 && !own_picture; ++i) {     // faint scan lines
            const float y = h_ * static_cast<float>(i) / 90.0f + std::fmod(time_ * U(20.0f), h_ / 90.0f);
            c_.Rect(0.0f, y, w_, std::max(1.0f, U(0.6f)), {0.0f, 0.02f, 0.03f, 0.10f});
        }
        if (!own_picture) {
            c_.GradientH(0.0f, 0.0f, w_ * 0.22f, h_, {0, 0, 0, 0.55f}, {0, 0, 0, 0.0f});
            c_.GradientH(w_ * 0.78f, 0.0f, w_ * 0.22f, h_, {0, 0, 0, 0.0f}, {0, 0, 0, 0.55f});
        }
        DeviceSight(f);
        {
            // How it is, how hot its torch is, and for a moment how to steer it
            const TcRemoteState& r = m.remote_state;
            const float bar = U(120.0f), bx = cx - bar * 0.5f, by = cy + U(150.0f);
            const bool weak = r.health01 < 0.4f;
            c_.Rect(bx, by, bar, U(4.0f), {0.0f, 0.06f, 0.10f, 0.6f});
            c_.Rect(bx, by, bar * Sat(r.health01), U(4.0f), weak ? Rgb(255, 120, 80, 0.95f) : line);
            if (r.heat01 > 0.01f) {
                c_.Rect(bx, by + U(8.0f), bar, U(4.0f), {0.0f, 0.06f, 0.10f, 0.6f});
                c_.Rect(bx, by + U(8.0f), bar * Sat(r.heat01), U(4.0f), r.heat01 >= 1.0f ? Rgb(255, 90, 60, Blink(6.0f) ? 0.95f : 0.4f) : Rgb(255, 170, 90, 0.9f));
            }
            const float a = Sat((9.0f - r.age) / 0.6f);
            const char* keys = m.remote == TcRemoteView::Mav ? "SPACE UP   CTRL DOWN   RIGHT MOUSE ZOOM   Q SPOT   E LEAVE"
                : (m.remote == TcRemoteView::EodBot ? "FIRE TORCH, ARM AND DISARM   Q SPOT   E LEAVE" : "RIGHT MOUSE ZOOM   Q SPOT   E LEAVE");
            if (a > 0.0f) c_.Text(cx, by + U(34.0f), St(TcLook::Hud, TcFace::MenuMedium, 16.0f, 0.85f * a), keys, 1);
        }
        if (m.lock01 > 0.0f) {
            const bool locked = m.lock01 >= 1.0f;
            const Vec4 c = locked ? Rgb(255, 90, 70, Blink(6.0f) ? 0.95f : 0.4f) : line;
            const float r = lerp(U(120.0f), U(46.0f), Sat(m.lock01));
            c_.Outline(cx - r, cy - r, r * 2.0f, r * 2.0f, t * 1.5f, c);
            TcTextStyle lt = St(locked ? TcLook::Warning : TcLook::Hud, TcFace::MenuBold, 20.0f);
            c_.Text(cx, cy + r + U(24.0f), lt, locked ? "LOCKED" : "LOCKING", 1);
        }
        return;
    }

    const bool aiming = hud.ads_active && hud.in_vehicle_idx < 0 && !HudUsesBinoculars(hud) &&
                        static_cast<KitEquipSlot>(hud.active_slot) == KitEquipSlot::Primary;
    const float zoom = OpticZoomMultiplier(hud.active_optic);
    const bool glass = HudUsesBinoculars(hud);
    if (!glass && (f.own_gun_moves ? !f.through_scope : !(aiming && zoom >= 5.9f))) return;
    scoped_ = true;
    if (!glass && f.held_model && f.held_model->magnified) return; // TC's scopes bring their own tube and lines

    // The tube: everything outside the lens is black, with a soft rim
    const float r = std::min(w_, h_) * (glass ? 0.46f : 0.47f);
    const float far_r = std::sqrt(w_ * w_ + h_ * h_) * 0.55f;
    c_.Ring(cx, cy, r, far_r, 0.0f, 1.0f, black);
    for (int i = 0; i < 6; ++i) {
        const float k = static_cast<float>(i) / 6.0f;
        c_.Ring(cx, cy, r * (0.86f + 0.14f * k), r * 1.002f, 0.0f, 1.0f, {0.0f, 0.0f, 0.0f, 0.17f});
    }
    if (glass) return;
    // Mil-dot cross with thick outer posts; the marks widen with the magnification
    const Vec4 ink{0.0f, 0.0f, 0.0f, 0.95f};
    const float thin = std::max(1.0f, U(1.0f)), thick = U(4.0f);
    const float mil = std::clamp(0.001f * fov_y_, U(9.0f), r * 0.16f);
    const float inner = std::min(r * 0.72f, mil * 5.5f);
    c_.Rect(cx - r, cy - thin * 0.5f, r * 2.0f, thin, ink);
    c_.Rect(cx - thin * 0.5f, cy - r, thin, r * 2.0f, ink);
    c_.Rect(cx - r, cy - thick * 0.5f, r - inner, thick, ink);
    c_.Rect(cx + inner, cy - thick * 0.5f, r - inner, thick, ink);
    c_.Rect(cx - thick * 0.5f, cy + inner, thick, r - inner, ink);
    for (int i = 1; i <= 5; ++i) {
        const float d = mil * static_cast<float>(i), dot = std::max(1.6f, U(1.7f));
        if (d > inner) break;
        c_.Disc(cx - d, cy, dot, ink);
        c_.Disc(cx + d, cy, dot, ink);
        c_.Disc(cx, cy - d, dot, ink);
        const float half = U(5.0f - 0.5f * static_cast<float>(i));
        c_.Rect(cx - half, cy + d - thin * 0.5f, half * 2.0f, thin, ink);
    }
    c_.Disc(cx, cy, std::max(1.4f, U(1.5f)), Rgb(255, 40, 20, 0.95f));
}

// What the MAV and the robot send (TC's movie EODScreen) and what the SOFLAM sends (SOFLAMScreen). The movies are 512 units square and hang
// on a pane before the camera, which is `reach` halves of the picture's height from its middle to its edge.
void TcHud::DeviceSight(const RenderFrameData& f) {
    const TcMatchHud& m = f.hud.tc;
    const bool laser = m.remote == TcRemoteView::Soflam, flies = m.remote == TcRemoteView::Mav;
    const float reach = flies ? 1.612f : laser ? 1.260f : 1.317f;
    const float k = h_ * 0.5f * reach / 256.0f;
    const auto X = [&](float u) { return w_ * 0.5f + (u - 256.0f) * k; };
    const auto Y = [&](float v) { return h_ * 0.5f + (v - 256.0f) * k; };
    const Vec4 green = Rgb(156, 253, 80), cross = team_ == 2u ? Rgb(255, 102, 0) : green;

    // The cross: a point with four strokes, which stand further out in the near view; the SOFLAM has a scale instead
    const float t = std::max(1.0f, 1.2f * k);
    const auto stroke = [&](float x0, float y0, float x1, float y1) {
        const bool lies = y0 == y1;
        const float px = X(256.0f + std::min(x0, x1)), py = Y(256.0f + std::min(y0, y1)), way = (lies ? std::abs(x1 - x0) : std::abs(y1 - y0)) * k;
        if (lies) c_.Rect(px, py - t * 0.5f, way, t, cross);
        else c_.Rect(px - t * 0.5f, py, t, way, cross);
    };
    const auto point = [&](float x, float y) { c_.Disc(X(256.0f + x), Y(256.0f + y), 1.3f * k, cross); };
    point(0.0f, 0.0f);
    if (laser) {
        for (int i = 1; i <= 8; ++i) {
            const float at = 23.0f * static_cast<float>(i);
            point(-at, 0.0f);
            point(at, 0.0f);
            point(0.0f, -at);
        }
        for (int i = 0; i <= 8; ++i) {
            const float at = 11.5f + 23.0f * static_cast<float>(i);
            stroke(-at, -5.0f, -at, 5.0f);
            stroke(at, -5.0f, at, 5.0f);
            stroke(-5.0f, -at, 5.0f, -at);
        }
    } else {
        const bool near_view = m.remote_state.near01 > 0.5f;
        const float from = near_view ? 26.0f : 10.5f, to = near_view ? 52.0f : 20.0f;
        stroke(-to, 0.0f, -from, 0.0f);
        stroke(from, 0.0f, to, 0.0f);
        stroke(0.0f, -to, 0.0f, -from);
        stroke(0.0f, from, 0.0f, to);
        if (flies && !near_view) c_.Ring(X(256.5f), Y(256.5f), 11.0f * k, 12.2f * k, 0.0f, 1.0f, cross);
    }

    TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 14.0f);
    st.size = 14.0f * k;
    const float ascent = c_.ui() ? c_.ui()->fonts[static_cast<size_t>(assets::TcUiFontId::MenuMedium)].ascent : 0.8f;
    const auto write = [&](float x, float y, const Vec4& c, const char* text, int align = 0) {
        st.color = c;
        c_.Text(X(x + 2.0f), Y(y + 2.0f) + ascent * st.size, st, text, align);
    };
    char heading[16], pitch[16], range[16], line[40];
    const float round = std::fmod(rad_to_deg(std::atan2(fwd_.x, fwd_.z)) + 720.0f, 360.0f);
    std::snprintf(heading, sizeof(heading), "%03d", static_cast<int>(round + 0.5f) % 360);
    std::snprintf(pitch, sizeof(pitch), "%+03d", static_cast<int>(std::lround(rad_to_deg(std::asin(clamp_val(fwd_.y, -1.0f, 1.0f))))));
    std::snprintf(range, sizeof(range), "%d", static_cast<int>(m.remote_range_m + 0.5f));
    if (laser) {
        write(10.0f, 366.0f, green, Txt("ID_H_VEHICLE_AZIMUTH_SHORT", "AZ"));
        write(205.0f, 366.0f, green, Txt("ID_H_VEHICLE_RANGE_SHORT", "RNG"));
        write(401.0f, 366.0f, green, Txt("ID_H_VEHICLE_ELEVEVATION_SHORT", "EL"));
        write(10.0f, 383.0f, green, heading);
        write(205.0f, 383.0f, green, range);
        write(401.0f, 383.0f, green, pitch);
        return;
    }
    write(2.0f, 108.0f, green, heading);
    std::snprintf(line, sizeof(line), "%c %05.0f", eye_.z < 0.0f ? 'S' : 'N', std::abs(eye_.z) * 10.0f);
    write(2.0f, 125.0f, green, line);
    std::snprintf(line, sizeof(line), "%c %05.0f", eye_.x < 0.0f ? 'W' : 'E', std::abs(eye_.x) * 10.0f);
    write(102.0f, 125.0f, green, line);
    write(2.0f, 142.0f, green, pitch);
    write(253.0f, 383.0f, green, range, 1);
    for (const float side : {-1.0f, 1.0f}) { // an angle to each side of the distance
        const float x = 255.0f + side * 61.0f, y = 394.0f, in = side * 5.0f;
        c_.Line(X(x), Y(y - 5.0f), X(x - in), Y(y), 1.8f * k, green);
        c_.Line(X(x - in), Y(y), X(x), Y(y + 5.0f), 1.8f * k, green);
    }
    const int s = static_cast<int>(m.remote_state.age);
    std::snprintf(line, sizeof(line), "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    // Under the other lines: where TC has it (y 383) the small map and the squad lie over it
    write(1.0f, 159.0f, Rgb(255, 0, 0), Txt("ID_H_VEHICLE_FEED_REC", "REC"));
    write(71.0f, 159.0f, green, line);
}

// Through the sight of a launcher that looks for its target itself. The sight is the launcher's own; TC adds a mark on the target,
// blinking while it locks on (its movie TrackingAndLockingManager), and what stands on the display of the Javelin.
void TcHud::LauncherSight(const RenderFrameData& f) {
    const TcMatchHud& m = f.hud.tc;
    if (f.has_held_screen) LaunchUnit(f);
    float x = 0.0f, y = 0.0f;
    if (m.lock01 <= 0.0f || !Project(m.lock_at, x, y)) return;
    const bool locked = m.lock01 >= 1.0f;
    const float frame = std::fmod(time_ * 30.0f, 12.0f);
    const float a = locked || frame < 5.0f ? 0.65f : frame < 6.0f ? 0.38f : 0.10f;
    c_.Icon(locked ? "trackingandlockingmanager/#9" : "trackingandlockingmanager/#6", x, y, 1.0f, {1.0f, 1.0f, 1.0f, a});
}

// The display of the Javelin's launch unit, as TC's movie JavelinHud lays it out: a picture 512 units square with a clear window in the
// middle and lamps around it. The launcher's housing covers its upper and lower edge.
void TcHud::LaunchUnit(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcMatchHud& m = hud.tc;
    const auto pixel = [&](const Vec2& p) { return Vec2{w_ * 0.5f + p.x * h_ * 0.5f, h_ * 0.5f - p.y * h_ * 0.5f}; };
    const Vec2 a = pixel(f.held_screen[0]), b = pixel(f.held_screen[1]), d = pixel(f.held_screen[2]);
    const float mx = (b.x + d.x) * 0.5f, my = (b.y + d.y) * 0.5f;
    const float kx = std::hypot(b.x - a.x, b.y - a.y) / 512.0f, ky = std::hypot(d.x - a.x, d.y - a.y) / 512.0f;
    const float k = std::round(std::min(kx, ky) * 32.0f) / 32.0f; // letters and lamps are kept by their size
    if (k < 0.2f) return;
    const auto X = [&](float u) { return mx + (u - 256.0f) * kx; };
    const auto Y = [&](float v) { return my + (v - 256.0f) * ky; };
    c_.SetTurn(mx, my, rad_to_deg(std::atan2(b.y - a.y, b.x - a.x)));

    constexpr float x0 = 72.0f, y0 = 138.0f, x1 = 440.0f, y1 = 374.0f; // the window
    const Vec4 cross = Rgb(157, 255, 80), black{0.0f, 0.0f, 0.0f, 1.0f}, white{1.0f, 1.0f, 1.0f, 1.0f};
    const float t = std::max(1.0f, k);
    c_.Rect(X(x0), Y(256.0f) - t * 0.5f, X(x1) - X(x0), t, cross);
    c_.Rect(X(256.0f) - t * 0.5f, Y(y0), t, Y(y1) - Y(y0), cross);

    // Black around it, a little further than the glass reaches: the housing before its edge is as dark. The corners of the glass are cut
    constexpr float over = 5.0f, left = -over, right = 512.0f + over;
    for (int side = 0; side < 2; ++side) {
        const float in = side ? y1 : y0, out = side ? 1.0f : -1.0f;
        const float edge = (side ? 443.0f : 72.0f) + out * over, bend = (side ? 433.0f : 83.0f) + out * over, corner = side ? 411.0f : 104.0f;
        const float rim[8][2] = {{left, in}, {left, corner}, {9.0f - over, bend}, {32.0f, edge}, {480.0f, edge}, {503.0f + over, bend}, {right, corner}, {right, in}};
        for (int i = 1; i < 7; ++i) c_.Triangle(X(rim[0][0]), Y(rim[0][1]), X(rim[i][0]), Y(rim[i][1]), X(rim[i + 1][0]), Y(rim[i + 1][1]), black);
    }
    c_.Rect(X(left), Y(y0), X(x0) - X(left), Y(y1) - Y(y0), black);
    c_.Rect(X(x1), Y(y0), X(right) - X(x1), Y(y1) - Y(y0), black);
    const float to_icon = k / c_.scale();
    const int round = c_.SpriteId("javelinhud/#2");
    c_.Icon(round, X(x0), Y(y0), to_icon, white);
    c_.Icon(round, X(x1), Y(y0), to_icon, white, 0.0f, true);
    c_.Icon(round, X(x0), Y(y1), to_icon, white, 0.5f, true);
    c_.Icon(round, X(x1), Y(y1), to_icon, white, 0.5f);
    c_.Icon("javelinhud/#7", X(256.0f), Y(y1), to_icon, white); // the front sight

    struct Lamp { float x, y; const char *id, *text, *id2, *text2, *picture; bool crossed; float text_x = 0.0f, text_y = 0.0f; };
    static constexpr Lamp kLamps[] = {
        {98.0f, 74.0f, "ID_H_VEHICLE_DAY", "DAY", nullptr, nullptr, nullptr, false},
        {184.0f, 74.0f, "ID_H_VEHICLE_WFOV", "WFOV", nullptr, nullptr, nullptr, false},
        {270.0f, 74.0f, "ID_H_VEHICLE_NFOW", "NFOV", nullptr, nullptr, nullptr, false},
        {356.0f, 74.0f, "ID_H_VEHICLE_SEEK", "SEEK", nullptr, nullptr, nullptr, false},
        {448.0f, 141.0f, "ID_H_VEHICLE_TOP", "TOP", nullptr, nullptr, nullptr, false},
        {448.0f, 227.0f, "ID_H_VEHICLE_DIR", "DIR", nullptr, nullptr, nullptr, false},
        {448.0f, 313.0f, "ID_H_VEHICLE_FLTR", "FLTR", nullptr, nullptr, nullptr, false},
        {98.0f, 382.0f, nullptr, "BCU", nullptr, nullptr, "javelinhud/#24/bcu", false, -6.5f, -8.0f},
        {184.0f, 382.0f, "ID_H_VEHICLE_HANG", "HANG", "ID_H_VEHICLE_FIRE", "FIRE", nullptr, false},
        {270.0f, 382.0f, nullptr, nullptr, nullptr, nullptr, "javelinhud/#24/msl", false},
        {356.0f, 382.0f, nullptr, nullptr, nullptr, nullptr, "javelinhud/#24/msl", true},
        {8.0f, 141.0f, "ID_H_VEHICLE_NIGHT", "NIGHT", nullptr, nullptr, nullptr, true},
        {8.0f, 227.0f, nullptr, "CLU", nullptr, nullptr, "javelinhud/#24/clu", false, -1.0f, -6.0f},
        {8.0f, 313.0f, nullptr, "CLU", nullptr, nullptr, "javelinhud/#24/clu2", false, -6.5f, -8.0f},
    };
    enum { Day = 0, Seek = 3, Top = 4, Direct = 5, Missile = 9, NoMissile = 10 };
    const bool reloading = hud.reload_progress > 0.0f, locked = m.lock01 >= 1.0f;
    TcTextStyle st = St(TcLook::Plain, TcFace::MenuMedium, 12.0f);
    const float ascent = c_.ui()->fonts[static_cast<size_t>(assets::TcUiFontId::MenuMedium)].ascent;
    const auto write = [&](float x, float y, float size, const char* text) {
        st.size = size * k;
        c_.Text(x, y + ascent * size * ky, st, text, 1);
    };
    for (int i = 0; i < static_cast<int>(std::size(kLamps)); ++i) {
        const Lamp& l = kLamps[i];
        const bool lit = i == Day || (i == Seek && m.lock01 > 0.0f) || (i == Top && locked && m.lock_by_laser) || (i == Direct && locked && !m.lock_by_laser) ||
                         (i == Missile && !reloading) || (i == NoMissile && reloading);
        const Vec4 c = i == NoMissile ? (lit ? Rgb(252, 36, 0) : Rgb(43, 6, 0)) : lit ? Rgb(51, 255, 0) : Rgb(9, 43, 0);
        st.color = c;
        const float x = X(l.x), y = Y(l.y), cx = X(l.x + 29.0f), cy = Y(l.y + 29.0f);
        c_.Icon("javelinhud/#10", x, y, to_icon, c);
        if (l.picture) c_.Icon(l.picture, cx, cy, to_icon, c);
        if (l.picture && l.text) {
            write(cx + l.text_x * kx, cy + l.text_y * ky, 10.0f, l.text);
        } else if (l.text2) {
            write(cx, Y(l.y + 14.0f), 12.0f, Txt(l.id, l.text));
            write(cx, Y(l.y + 26.0f), 12.0f, Txt(l.id2, l.text2));
        } else if (l.text) {
            write(cx, Y(l.y + 20.0f), 12.0f, Txt(l.id, l.text));
        }
        if (l.crossed) c_.Line(X(l.x + 10.0f), Y(l.y + 10.0f), X(l.x + 47.5f), Y(l.y + 47.5f), 3.0f * k, c);
    }
    c_.ClearTilt();
}

void TcHud::Breath(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const float b = Sat(hud.tc.breath01);
    if (!scoped_ || hud.tc.remote != TcRemoteView::None || HudUsesBinoculars(hud)) return;
    const float w = U(120.0f), h = U(5.0f), x = w_ * 0.5f - w * 0.5f, y = M(612.0f);
    if (b > 0.995f) {
        KeyText(w_ * 0.5f, y, {}, "SHIFT", "HOLD BREATH", 16.0f, 0.75f);
        return;
    }
    const bool low = b < 0.25f;
    c_.Rect(x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, {0.0f, 0.06f, 0.10f, 0.6f});
    c_.Rect(x, y, w * b, h, low ? Rgb(255, 120, 80, 0.95f) : Rgb(190, 235, 255, 0.95f));
    c_.Text(w_ * 0.5f, y - U(6.0f), St(low ? TcLook::Warning : TcLook::Hud, TcFace::MenuMedium, 15.0f), "BREATH", 1);
}

// ---------------------------------------------------------------------------
// Things to do
// ---------------------------------------------------------------------------

// TC's "InteractionTag": the key, left of it what to do with it, right of it what comes of that, its last words in bold. The texts
// come out from behind the key as `said` goes from 0 to 1.
void TcHud::Prompt(float x, float y, std::string_view verb, std::string_view key, std::string_view what, std::string_view bold, float said) {
    const float a = EaseOut(said), wk = std::max(U(27.0f), c_.TextWidth(St(TcLook::Hud, TcFace::MenuMedium, 22.0f), key) + U(14.7f));
    if (a > 0.0f) {
        const TcTextStyle st = St(TcLook::Hud, TcFace::MenuMedium, 24.0f, a), sb = St(TcLook::Hud, TcFace::MenuBold, 24.0f, a);
        const float gap = wk * 0.5f + U(5.5f) - U(18.0f) * (1.0f - a), base = y + st.size * 0.357f;
        const float left = c_.TextWidth(st, verb), first = what.empty() ? 0.0f : c_.TextWidth(st, what) + (bold.empty() ? 0.0f : U(6.0f));
        const float right = first + (bold.empty() ? 0.0f : c_.TextWidth(sb, bold));
        c_.Stretch(c_.SpriteId("hudtextures/gradients/gradinter"), x - gap - left - U(40.0f), y - U(26.0f), left + right + 2.0f * gap + U(80.0f), U(52.0f), {0.0f, 0.39f, 0.59f, 0.55f * a});
        c_.Text(x - gap, base, st, verb, 2);
        if (first > 0.0f) c_.Text(x + gap, base, st, what);
        if (!bold.empty()) c_.Text(x + gap + first, base, sb, bold);
    }
    KeyCap(x - wk * 0.5f, y, key, 22.0f, 1.0f, TcLook::Hud, 25.8f);
}

// What there is to do here, in the middle below the crosshair; a kit that lies about says it where it lies.
void TcHud::Prompts(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const TcInteraction& it = hud.tc.interact;
    const TcTagRules& r = tags_.prompts;
    const float cx = C(640.0f), cy = h_ * r.here_y;
    const char* const press = Txt("ID_H_INTERACT_PRESS", "PRESS");
    if (it.kind != last_prompt_) { last_prompt_ = it.kind; prompt01_ = 0.0f; }
    if (it.kind != TcInteractKind::None && it.progress01 > 0.001f) {
        const bool blue = it.kind != TcInteractKind::ArmMcom;
        c_.Icon(c_.SpriteId(blue ? "hudprogress/#34" : "hudprogress/#36"), cx, cy, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f});
        c_.Ring(cx, cy, U(26.5f), U(32.5f), 0.0f, Sat(it.progress01), blue ? Rgb(174, 234, 248, 0.95f) : TcEnemyTint(Rgb(255, 196, 120, 0.95f)));
        const char* doing = it.kind == TcInteractKind::ArmMcom ? Txt("ID_H_INT_LEVEL_SETUPS_ARMING", "ARMING")
            : (it.kind == TcInteractKind::DisarmMcom ? Txt("ID_H_INT_LEVEL_SETUPS_DISARMING", "DISARMING")
            : (it.kind == TcInteractKind::Revive ? "REVIVING" : (it.kind == TcInteractKind::Repair ? "REPAIRING" : "")));
        if (doing[0]) c_.Text(cx, cy + U(52.0f), St(blue ? TcLook::Friend : TcLook::Enemy, TcFace::MenuMedium, 20.0f), doing, 1);
        prompt01_ = 0.0f;
    } else if (it.kind != TcInteractKind::None) {
        const std::string text = Upper(std::string_view(it.text, strnlen(it.text, sizeof(it.text))));
        if (it.there) {
            float x, y;
            const float dist = length(it.pos - eye_);
            const bool edge = Snap({it.pos.x, it.pos.y + r.Above(dist), it.pos.z}, r.up, r.safe, x, y);
            const float dx = x - w_ * 0.5f, dy = y - h_ * 0.5f, look = U(r.Look(dist));
            const bool looks = !edge && dx * dx + dy * dy < look * look;
            prompt01_ = Sat(prompt01_ + (looks ? dt_ : -dt_) * 30.0f / 8.0f);
            std::string line = Txt("ID_H_TO_PICKUP_WEAPON", "TO PICKUP {0}");
            const size_t from = line.find('{');
            if (from != std::string::npos) line.resize(from);
            while (!line.empty() && line.back() == ' ') line.pop_back();
            Prompt(x, y, Txt("ID_H_INTERACT_HOLD", "HOLD"), "R", line, text, prompt01_);
            const int gun = prompt01_ > 0.0f ? PersistencePicture(TcPrimaryUi(static_cast<PrimaryWeaponId>(it.weapon)).picture) : -1;
            if (gun >= 0) c_.Picture(gun, x - U(64.0f), y - U(52.0f), U(128.0f), U(32.0f), {1.0f, 1.0f, 1.0f, EaseOut(prompt01_)});
        } else {
            const bool hold = it.kind == TcInteractKind::ArmMcom || it.kind == TcInteractKind::DisarmMcom || it.kind == TcInteractKind::Revive;
            prompt01_ = Sat(prompt01_ + dt_ * 30.0f / 8.0f);
            Prompt(cx, cy, hold ? Txt("ID_H_INTERACT_HOLD", "HOLD") : press, "E", text, {}, prompt01_);
        }
    } else if (hud.can_deploy_parachute && hud.player_alive) {
        Prompt(cx, cy, press, "SPACE", "OPEN PARACHUTE", {}, 1.0f);
    } else if (hud.near_vehicle_prompt && !hud.interact_prompt.empty()) {
        Prompt(cx, cy, press, "E", "ENTER", {}, 1.0f);
    }
    if (hud.gadget_status_timer > 0.0f && hud.gadget_status_banner[0]) {
        const float a = Sat(hud.gadget_status_timer / 0.5f);
        c_.Text(cx, cy + U(58.0f), St(TcLook::Hud, TcFace::MenuMedium, 18.0f, a), Upper(hud.gadget_status_banner), 1);
    }
}

// The wheel of calls and orders. The mouse picks; ui::UpdateCommoRose does the work behind it.
// TC's movie comrose: plates that lean towards the middle, the one that is pointed at lit from its inner end. Whoever leads the
// squad has one more, below in the squad's green.
void TcHud::CommoRose(const RenderFrameData& f) {
    const float cx = w_ * 0.5f, cy = h_ * 0.5f;
    const float mx = f.ui_draw.cursor_x - cx, my = f.ui_draw.cursor_y - cy;
    const bool leads = TcLeadsSquad(f.hud.tc);
    const int hot = TcRosePick(mx / s_, my / s_, leads);
    const int glow = c_.SpriteId("hudtextures/gradients/gradcircle");
    const auto plate = [&](const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d, const Vec4& ab, const Vec4& cd) { // a b above, c d below them
        const Vec2 in[2] = {a, b}, out[2] = {c, d};
        c_.Band(in, out, 1, ab, cd);
    };
    const Vec4 blue{0.0f, 0.25f, 0.39f, 1.0f}, shine{0.0f, 0.39f, 0.78f, 0.7f}, white{1.0f, 1.0f, 1.0f, 1.0f}, green{0.5f, 0.63f, 0.2f, 1.0f};
    for (int i = 0; i < kTcRoseCount; ++i) {
        const TcRoseEntry& e = kTcRose[i];
        const bool on = i == hot, order = i == kTcRoseOrder;
        if (order && !leads) continue;
        const float x = cx + U(e.x), y = cy + U(e.y), w = e.w * 0.5f, h = e.h * 0.5f;
        const auto at = [&](float dx, float dy) { return Vec2{x + U(dx), y + U(dy)}; };
        const auto spot = [&](float dx, float dy, float sw, float sh, const Vec4& c) { c_.Stretch(glow, x + U(dx - sw * 0.5f), y + U(dy - sh * 0.5f), U(sw), U(sh), c); };
        if (i == 0) {
            const Vec4 c = Fade(blue, on ? 0.6f : 0.3f);
            plate(at(-30.0f, -h), at(30.0f, -h), at(-w, 0.0f), at(w, 0.0f), c, c);
            plate(at(-w, 0.0f), at(w, 0.0f), at(-30.0f, h), at(30.0f, h), c, c);
        } else if (order) {
            const Vec4 c = Fade(green, on ? 0.7f : 0.35f);
            plate(at(-w, -h), at(w, -h), at(-w + 14.0f, h), at(w - 14.0f, h), c, c);
        } else {
            const float in = e.x < 0.0f ? 1.0f : -1.0f, top = e.y < 0.0f ? 14.0f : 0.0f, foot = 14.0f - top; // which way the middle is, and how far the two edges reach
            const auto part = [&](float from, float to, float before, float after) {
                plate(at(in * (from + top), -h), at(in * (from + foot), h), at(in * (to + top), -h), at(in * (to + foot), h), Fade(white, before), Fade(white, after));
            };
            plate(at(in * (top - 14.0f - w), -h), at(in * (w + top), -h), at(in * (foot - 14.0f - w), h), at(in * (w + foot), h), Fade(blue, on ? 0.6f : 0.3f), Fade(blue, on ? 1.0f : 0.5f));
            if (on) {
                part(w - 132.0f, w, 0.0f, 0.2f);
                part(w - 36.0f, w, 0.0f, 0.7f);
                spot(in * (w - 12.0f), 0.0f, 106.0f, 61.0f, shine);
            }
        }
        if (on && (i == 0 || order)) {
            const float side = order ? 146.0f : 46.0f, tall = order ? h : 11.0f;
            for (const float to : {-side, side}) plate(at(to, -tall), at(to, tall), at(0.0f, -tall), at(0.0f, tall), Fade(white, 0.0f), Fade(white, 0.3f));
            spot(0.0f, order ? -11.0f : 5.0f, order ? 281.0f : 144.0f, 45.0f, Fade(white, order ? 0.5f : 0.4f));
            spot(0.0f, order ? -1.0f : -10.0f, order ? 236.0f : 144.0f, 90.0f, order ? Vec4{0.39f, 0.59f, 0.0f, 0.7f} : shine);
        }
        const TcTextStyle st = St(order ? TcLook::Squad : TcLook::Hud, TcFace::MenuBold, 18.0f, 1.0f);
        c_.Text(x, y + st.size * 0.36f, st, Txt(e.text_id, e.text), 1);
    }
    c_.Disc(cx + mx, cy + my, U(3.0f), {1.0f, 1.0f, 1.0f, 0.9f});
}

} // namespace turncoat::render
