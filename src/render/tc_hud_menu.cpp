#include "tc_hud.h"

#include "tc_hud_util.h"

#include "../assets/tc_ui_assets.h"
#include "../core/tc_ui_names.h"
#include "../core/tc_ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace turncoat::render {

using namespace tchud;

// ---------------------------------------------------------------------------
// Gun Master
// ---------------------------------------------------------------------------

// TC's row of cells along the bottom (its movie gunmasterprogress), one for each weapon of the list: bright are those the player has
// done with, the frame is around theirs, dots say how many people are at each, the squad's in green. The line above it is ours.
void TcHud::GunRow(const RenderFrameData& f) {
    const TcGunMasterHud& g = f.hud.tc.gun;
    const int n = static_cast<int>(g.list.size());
    if (n < 2) return;
    constexpr float kCell = 41.0f;
    const auto draw = [&](const char* name, float x, float y, const Vec4& tint) { c_.Icon(c_.SpriteId(name), x, y, s_, tint); };
    const float left = C(633.0f - std::floor(0.5f * kCell * static_cast<float>(n))), y = B(694.0f);
    const int at = std::min<int>(g.level, n - 1);
    for (int i = 0; i < n; ++i) {
        const float x = left + U(kCell * static_cast<float>(i));
        draw(i < at ? "hudtextures/gunmaster/cell_taken" : "hudtextures/gunmaster/cell_nottaken", x, y, {1.0f, 1.0f, 1.0f, 0.36f});
        draw(i + 1 < n ? "hudtextures/gunmaster/arrow" : "hudtextures/gunmaster/win", x + U(39.0f), y, {1.0f, 1.0f, 1.0f, 0.40f});
        const size_t k = static_cast<size_t>(i);
        const int people = (k < g.ours.size() ? g.ours[k] : 0) + (k < g.theirs.size() ? g.theirs[k] : 0), dots = std::min(people, 4);
        if (dots == 0) continue;
        int mates = 0;
        for (const TcScoreRow& r : f.hud.tc.score_rows) mates += r.in_your_squad && r.level == i + 1;
        static constexpr const char* kDots[4] = {"hudtextures/gunmaster/one", "hudtextures/gunmaster/two", "hudtextures/gunmaster/three", "hudtextures/gunmaster/more"};
        static constexpr float kFirst[4] = {19.0f, 15.0f, 11.0f, 8.0f}; // eight apart from there
        draw(kDots[dots - 1], x, y, {1.0f, 1.0f, 1.0f, 1.0f});
        for (int d = 0; d < std::min({mates, dots, 3}); ++d) {
            draw(kDots[0], x + U(kFirst[dots - 1] + 8.0f * static_cast<float>(d) - kFirst[0]), y, TcSquadTint({0.667f, 0.961f, 0.149f, 1.0f}));
        }
    }
    draw("hudtextures/gunmaster/cell_selector", left + U(kCell * static_cast<float>(at)), y, {1.0f, 1.0f, 1.0f, 1.0f});

    const TcGunMasterHud::Weapon& w = g.list[static_cast<size_t>(at)];
    const std::string name = Upper(TcListedUi(w.held, w.id, team_).name), kills = std::to_string(std::min(g.kills, g.needed)) + " / " + std::to_string(g.needed);
    const float lit = g.moved != 0 && g.moved_s < 1.5f ? 0.65f + 0.35f * std::cos(time_ * 12.0f) : 1.0f;
    const TcTextStyle bold = St(g.moved < 0 && g.moved_s < 3.0f ? TcLook::Warning : TcLook::Hud, TcFace::MenuBold, 16.0f, lit);
    c_.Text(C(640.0f), B(687.0f), bold, name + "    " + kills, 1);
}

// ---------------------------------------------------------------------------
// Maps
// ---------------------------------------------------------------------------

void TcHud::UpdateMap(const RenderFrameData& f, float ppm) {
    if (!map_.valid()) return;
    const TcMatchHud& m = f.hud.tc;
    TcMapBorders borders = TcMapBorders::Conquest;
    switch (static_cast<GameMode>(m.mode)) {
    case GameMode::SquadRush:       borders = TcMapBorders::SquadRush; break;
    case GameMode::TeamDeathmatch:
    case GameMode::GunMaster:
    case GameMode::Domination:      borders = TcMapBorders::TeamDeathmatch; break; // the same ground
    case GameMode::SquadDeathmatch: borders = TcMapBorders::SquadDeathmatch; break;
    default:                        borders = f.hud.rush_active ? TcMapBorders::Rush : TcMapBorders::Conquest; break;
    }
    // Until the next base opens the attackers have to stay on the ground they have
    const bool waits = m.base_opens_sec > 0.0f && team_ == m.attackers && f.hud.rush_sector > 0u;
    map_.Update(borders, team_, m.attackers == 2u ? 2u : 1u, f.hud.rush_sector - (waits ? 1u : 0u), ppm,
                f.hud.free_cam || !f.hud.player_alive ? eye_ : f.hud.pos);
}

// A piece of the level map. The middle of the box shows (cx, cz), (fx, fz) points up, half_w and
// half_h are meters. Cut into cells so that a leaning panel keeps straight lines.
void TcHud::MapQuad(float x, float y, float w, float h, float cx, float cz, float half_w, float half_h,
                     float fx, float fz, const Vec4& tint, int cells) {
    cells = std::clamp(cells, 1, 12);
    auto at = [&](int i, int j) {
        const float u = static_cast<float>(i) / static_cast<float>(cells), v = static_cast<float>(j) / static_cast<float>(cells);
        const float r = (u * 2.0f - 1.0f) * half_w, up = (1.0f - v * 2.0f) * half_h;
        HudVertex o{};
        o.x = x + w * u;
        o.y = y + h * v;
        o.u = map_.U(cx + r * fz + up * fx);
        o.v = map_.V(cz - r * fx + up * fz);
        o.r = tint.x;
        o.g = tint.y;
        o.b = tint.z;
        o.a = tint.w;
        return o;
    };
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            const HudVertex a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            c_.MapTriangle(a, b, c);
            c_.MapTriangle(a, c, d);
        }
    }
}

void TcHud::LargeMap(const RenderFrameData& f, float x, float y, float w, float h, int selected, bool spawns, float alpha) {
    TcMapView v = FitTcMap(f, x, y, w, h);
    const Vec4 full{1.0f, 1.0f, 1.0f, alpha};
    c_.Rect(x, y, w, h, {0.025f, 0.060f, 0.085f, 0.88f * alpha});
    c_.PushClip(x, y, w, h);
    if (map_.ready()) MapQuad(x, y, w, h, v.ax, v.az, v.hw / v.ppm, v.hh / v.ppm, v.fx, v.fz, {1.0f, 1.0f, 1.0f, 0.95f * alpha}, 1);
    // Faint grid, 100 m wide
    const Vec4 line{0.55f, 0.80f, 0.95f, 0.07f * alpha};
    for (float gx = std::ceil((v.ax - v.hw / v.ppm) / 100.0f) * 100.0f; gx < v.ax + v.hw / v.ppm; gx += 100.0f) {
        c_.Rect(v.cx + (gx - v.ax) * v.ppm, y, std::max(1.0f, U(0.8f)), h, line);
    }
    for (float gz = std::ceil((v.az - v.hh / v.ppm) / 100.0f) * 100.0f; gz < v.az + v.hh / v.ppm; gz += 100.0f) {
        c_.Rect(x, v.cy - (gz - v.az) * v.ppm, w, std::max(1.0f, U(0.8f)), line);
    }
    const std::vector<TcSpawnOption>& to = f.hud.tc.spawns;
    spawn_map_ = spawns && std::any_of(to.begin(), to.end(), [](const TcSpawnOption& o) { return o.kind == TcSpawnKind::Flag; });
    // Drawn by a menu this map is in the menu's units; its marks stay as large as those of the display
    MinimapIcons(f, v, spawns ? TcHudScale(w_, h_) / s_ : 1.0f, false);
    spawn_map_ = false;

    if (spawns) {
        const float pitch = U(34.0f);
        for (const TcSpawnIcon& s : PlaceTcSpawns(f, v, pitch)) {
            const TcSpawnOption& o = f.hud.tc.spawns[static_cast<size_t>(s.option)];
            const bool on = s.option == selected;
            const float hover = std::sqrt((f.ui_draw.cursor_x - s.x) * (f.ui_draw.cursor_x - s.x) + (f.ui_draw.cursor_y - s.y) * (f.ui_draw.cursor_y - s.y));
            const bool hot = hover < U(18.0f);
            const float a = o.available ? alpha : 0.38f * alpha;
            const float beat = 1.0f + 0.05f * std::sin(time_ * 5.0f);
            if (on) {
                const float ring = std::fmod(time_ * 0.8f, 1.0f);
                c_.Ring(s.x, s.y, U(20.0f + 14.0f * ring), U(22.0f + 14.0f * ring), 0.0f, 1.0f, {1.0f, 1.0f, 1.0f, 0.5f * (1.0f - ring) * alpha});
                c_.Ring(s.x, s.y, U(19.0f), U(21.5f), 0.0f, 1.0f, {1.0f, 1.0f, 1.0f, 0.95f * alpha});
            }
            const float zoom = (on ? beat : 1.0f) * (hot && o.available ? 1.12f : 1.0f);
            TcLook look = TcLook::Friend;
            switch (o.kind) {
            case TcSpawnKind::Base:
                c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamebig/friendlybase"), s.x, s.y, 0.80f * zoom, Fade(full, a / std::max(0.01f, alpha)));
                break;
            case TcSpawnKind::Flag: {
                const bool known = o.ref >= 0 && static_cast<size_t>(o.ref) < f.control_points.size();
                const int owner = known ? f.control_points[static_cast<size_t>(o.ref)].owner_team : static_cast<int>(team_);
                const char* icon = owner == 0 ? "iconsingame/mc_iconsingamebig/neutralflag"
                    : (owner == static_cast<int>(team_) ? "iconsingame/mc_iconsingamebig/friendlyflag" : "iconsingame/mc_iconsingamebig/enemyflag");
                c_.Icon(c_.SpriteId(icon), s.x, s.y, 0.62f * zoom, Fade(full, o.available ? 1.0f : 0.75f));
                TcTextStyle st = St(TcLook::Plain, TcFace::MenuBold, 17.0f * zoom, alpha);
                if (known) c_.Text(s.x, s.y + st.size * 0.357f, st, Flag(f, static_cast<size_t>(o.ref)).letter, 1);
                look = owner == 0 ? TcLook::Hud : (owner == static_cast<int>(team_) ? TcLook::Friend : TcLook::Enemy);
                break;
            }
            case TcSpawnKind::SquadMate: {
                uint8_t cls = 0u;
                bool leader = false;
                for (const TcSquadMate& q : f.hud.tc.squad) if (q.soldier == o.ref) { cls = q.cls; leader = q.leader; }
                c_.Icon(c_.SpriteId(ClassIcon(cls)), s.x, s.y, 1.15f * zoom, Fade(full, a / std::max(0.01f, alpha)));
                if (leader) c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamesmall/squadleader"), s.x + U(12.0f), s.y - U(11.0f), 0.6f, full);
                if (f.hud.tc.IsAi(o.ref)) AiMark(s.x + U(24.0f), s.y, 9.0f, a);
                look = TcLook::Squad;
                break;
            }
            case TcSpawnKind::Beacon:
                c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamebig/radiobeacon"), s.x, s.y, 0.62f * zoom, Fade(full, a / std::max(0.01f, alpha)));
                look = TcLook::Squad;
                break;
            case TcSpawnKind::Vehicle: {
                const std::vector<uint8_t>& kinds = f.hud.tc.wheel_kinds;
                c_.Icon(c_.SpriteId(TcWheelIcon(o.ref >= 0 && static_cast<size_t>(o.ref) < kinds.size() ? kinds[static_cast<size_t>(o.ref)] : uint8_t{ 0u })), s.x, s.y, 0.95f * zoom, Fade(full, a / std::max(0.01f, alpha)));
                break;
            }
            case TcSpawnKind::Spy:
                SpyMark(s.x, s.y, 1.25f * zoom, a);
                if (f.hud.tc.IsAi(o.ref)) AiMark(s.x + U(27.0f * zoom), s.y, 9.0f, a);
                look = TcLook::Spy;
                break;
            case TcSpawnKind::SpyBeacon: {
                const float r = U(34.0f + 5.0f * std::sin(time_ * 3.4f));
                c_.Stretch(c_.SpriteId("hudtextures/gradients/gradcircle"), s.x - r, s.y - r, 2.0f * r, 2.0f * r, {0.55f, 0.20f, 1.0f, 0.75f * a});
                c_.Icon(c_.SpriteId("iconsingame/mc_iconsingamebig/radiobeacon"), s.x, s.y, 0.62f * zoom, Fade(full, a / std::max(0.01f, alpha)));
                look = TcLook::Spy;
                break;
            }
            }
            if (on || hot || o.kind == TcSpawnKind::Base || o.kind == TcSpawnKind::Spy) {
                c_.Text(s.x, s.y + U(36.0f), St(look, TcFace::MenuBold, 14.0f, alpha), o.label, 1);
                if (!o.available && o.reason[0]) c_.Text(s.x, s.y + U(50.0f), St(o.wait ? TcLook::Hud : TcLook::Warning, TcFace::MenuMedium, 12.0f, alpha), o.reason, 1);
            }
        }
    }
    if (f.hud.tc.remote == TcRemoteView::Mortar && !spawns) MortarSight(f, v, alpha);
    c_.PopClip();
    c_.Outline(x, y, w, h, std::max(1.0f, U(1.0f)), {0.55f, 0.80f, 0.95f, 0.30f * alpha});
}

// Where the shell comes down, and what the tube can reach without being moved.
void TcHud::MortarSight(const RenderFrameData& f, const TcMapView& v, float alpha) {
    const TcMatchHud& m = f.hud.tc;
    const TcRemoteState& r = m.remote_state;
    const bool ready = r.load01 >= 1.0f;
    const Vec4 ink = r.smoke ? Rgb(225, 240, 245, 0.95f * alpha) : Rgb(255, 150, 70, 0.95f * alpha);
    const float t = std::max(1.0f, U(1.2f));
    float ax, ay, bx, by;
    v.Place(r.at, ax, ay);
    v.Place(r.aim, bx, by);
    ax += v.cx; bx += v.cx;
    ay += v.cy; by += v.cy;
    for (const float side : {-1.0f, 1.0f}) {
        const float yaw = r.stands_yaw + side * deg_to_rad(r.aside_deg);
        float ex, ey;
        v.Place({r.at.x + std::sin(yaw) * m.remote_limit_m, 0.0f, r.at.z + std::cos(yaw) * m.remote_limit_m}, ex, ey);
        c_.Line(ax, ay, v.cx + ex, v.cy + ey, t, {0.55f, 0.80f, 0.95f, 0.35f * alpha});
    }
    for (const TcMortarStrike& s : r.strikes) { // the shells that have just come down
        float sx, sy;
        v.Place(s.at, sx, sy);
        sx += v.cx;
        sy += v.cy;
        const float left = 1.0f - Sat(s.age / kStrikeShows), flash = Sat(1.0f - s.age / 0.25f), wide = U(6.0f) + U(7.0f) * EaseOut(Sat(s.age / 0.35f));
        c_.Disc(sx, sy, wide, {1.0f, 0.62f + 0.38f * flash, 0.22f + 0.78f * flash, (0.30f + 0.65f * flash) * left * alpha});
        c_.Ring(sx, sy, wide - t, wide + t * 0.5f, 0.0f, 1.0f, {1.0f, 0.75f, 0.45f, 0.9f * left * alpha});
    }
    c_.Line(ax, ay, bx, by, t, Fade(ink, 0.45f));
    c_.Disc(ax, ay, U(4.0f), Rgb(150, 235, 120, alpha));

    const float reach = std::max(U(9.0f), r.radius_m * v.ppm);
    c_.Disc(bx, by, reach, Fade(ink, 0.18f));
    c_.Ring(bx, by, reach - t, reach + t * 0.5f, 0.0f, 1.0f, ink);
    if (!ready) c_.Ring(bx, by, reach + U(3.0f), reach + U(6.0f), 0.0f, Sat(r.load01), Fade(ink, 0.9f));
    const float arm = U(7.0f), gap = reach + (ready ? U(1.0f) : U(7.0f));
    c_.Rect(bx - gap - arm, by - t * 0.5f, arm, t, ink);
    c_.Rect(bx + gap, by - t * 0.5f, arm, t, ink);
    c_.Rect(bx - t * 0.5f, by - gap - arm, t, arm, ink);
    c_.Rect(bx - t * 0.5f, by + gap, t, arm, ink);
    char text[48];
    std::snprintf(text, sizeof(text), "%dm", static_cast<int>(m.remote_range_m + 0.5f));
    c_.Text(bx + gap + arm + U(4.0f), by + U(5.0f), St(TcLook::Hud, TcFace::HudMedium, 15.0f, alpha), text, 0);

    // What is in the tube
    const float x = v.cx - v.hw + U(14.0f), y = v.cy - v.hh + U(12.0f);
    c_.Rect(x - U(6.0f), y - U(4.0f), U(236.0f), U(50.0f), {0.0f, 0.06f, 0.10f, 0.72f * alpha});
    c_.Text(x, y + U(14.0f), St(TcLook::Hud, TcFace::MenuBold, 17.0f, alpha), "M224 MORTAR", 0);
    TcTextStyle load = St(TcLook::Hud, TcFace::MenuMedium, 15.0f, alpha);
    load.color = ink;
    c_.Text(x + U(222.0f), y + U(14.0f), load, r.smoke ? "SMOKE" : "HE", 2);
    c_.Rect(x, y + U(22.0f), U(222.0f), U(5.0f), {0.10f, 0.20f, 0.26f, 0.8f * alpha});
    c_.Rect(x, y + U(22.0f), U(222.0f) * Sat(r.load01), U(5.0f), ready ? Rgb(190, 235, 255, 0.95f * alpha) : Fade(ink, 0.9f));
    c_.Text(x, y + U(41.0f), St(TcLook::Hud, TcFace::MenuMedium, 12.0f, 0.8f * alpha), ready ? "READY   V SHELL   E LEAVE" : "RELOADING", 0);
}

// ---------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------

void TcHud::DrawMenu(const RenderFrameData& f) {
    c_.ClearGeometry();
    c_.ClearTilt();
    // The menus fill the window whatever size the player gave the HUD
    s_ = std::min(h_ / 720.0f, w_ / 1280.0f);
    c_.SetScale(s_);
    for (const TcUiCmd& c : f.ui_draw.tc) {
        switch (c.type) {
        case TcUiCmdType::Rect:     c_.Rect(c.x, c.y, c.w, c.h, c.color); break;
        case TcUiCmdType::Gradient:
            if (c.p0 < 0.5f) c_.GradientV(c.x, c.y, c.w, c.h, c.color, c.color2);
            else c_.GradientH(c.x, c.y, c.w, c.h, c.color, c.color2);
            break;
        case TcUiCmdType::Outline:  c_.Outline(c.x, c.y, c.w, c.h, std::max(1.0f, c.p0), c.color); break;
        case TcUiCmdType::Line:     c_.Line(c.x, c.y, c.w, c.h, std::max(1.0f, c.p0), c.color); break;
        case TcUiCmdType::Triangle: c_.Triangle(c.x, c.y, c.w, c.h, c.p0, c.p1, c.color); break;
        case TcUiCmdType::Text: {
            TcTextStyle st = c.style;
            if (c.w > 0.0f) {       // narrower letters rather than cut words
                const float tw = c_.TextWidth(st, c.text);
                if (tw > c.w) st.size *= std::max(0.55f, c.w / tw);
            }
            c_.Text(c.x, c.y, st, c.text, static_cast<int>(c.p0));
            break;
        }
        case TcUiCmdType::Picture: {
            const int image = c_.ImageId(c.text);
            const assets::TcUiImage* im = image >= 0 ? &c_.ui()->images[static_cast<size_t>(image)] : nullptr;
            if (!im || im->w == 0u || im->h == 0u) break;
            const float k = std::min(c.w / static_cast<float>(im->w), c.h / static_cast<float>(im->h));
            const float w = static_cast<float>(im->w) * k, h = static_cast<float>(im->h) * k;
            c_.Picture(image, c.x + (c.w - w) * 0.5f, c.y + (c.h - h) * 0.5f, w, h, c.color);
            break;
        }
        case TcUiCmdType::Icon:     c_.Icon(c_.SpriteId(c.text.c_str()), c.x, c.y, c.p0, c.color, c.p1); break;
        case TcUiCmdType::Stretch: {
            const int sprite = c_.SpriteId(c.text.c_str());
            if (sprite >= 0) c_.Stretch(sprite, c.x, c.y, c.w, c.h, c.color);
            else c_.StretchPicture(c_.ImageId(c.text), c.x, c.y, c.w, c.h, c.color);
            break;
        }
        case TcUiCmdType::DogTags:
            DogTags(c.x, c.y, c.p0 / s_, {static_cast<uint16_t>(c.w), static_cast<uint16_t>(c.h), static_cast<TcTagKind>(static_cast<int>(c.p1) % 4), c.p1 >= 4.0f}, c.text, c.color, TagLook::Still);
            break;
        case TcUiCmdType::Map:      LargeMap(f, c.x, c.y, c.w, c.h, static_cast<int>(c.p0), c.p1 > 0.5f, c.color.w); break;
        case TcUiCmdType::ClipPush: c_.PushClip(c.x, c.y, c.w, c.h); break;
        case TcUiCmdType::ClipPop:  c_.PopClip(); break;
        }
    }
    if (f.ui_draw.show_cursor) {
        const float x = f.ui_draw.cursor_x, y = f.ui_draw.cursor_y, k = U(1.0f);
        auto arrow = [&](float grow, const Vec4& c) {
            c_.Triangle(x - grow, y - grow * 1.6f, x - grow, y + 17.0f * k + grow * 1.4f, x + 12.0f * k + grow * 1.6f, y + 12.0f * k + grow * 0.4f, c);
            c_.Line(x + 4.5f * k, y + 11.0f * k, x + 8.0f * k, y + 18.0f * k, 3.2f * k + grow * 2.0f, c);
        };
        arrow(1.6f * k, {0.0f, 0.06f, 0.10f, 0.85f});
        arrow(0.0f, {0.95f, 0.98f, 1.0f, 1.0f});
    }
}

} // namespace turncoat::render
