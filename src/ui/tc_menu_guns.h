#pragma once

// Gun Master on the deploy screen: the list of weapons everybody has to get through stands where the other modes have the kits.
// Nothing can be chosen. Under the mouse, as in TC's movie gunmasterdeploy: the weapon, and who is at it.

#include "../core/tc_ui_names.h"
#include "tc_menu_lines.h"
#include "tc_menu_pen.h"

#include <algorithm>
#include <string>

namespace turncoat::ui {

inline void GunPanel(TcPen& p, size_t i, float middle, float bottom) {
    const TcMatchHud& m = p.ctx.frame->hud.tc;
    const TcGunMasterHud& g = m.gun;
    const uint8_t own = OwnTeam(*p.ctx.frame);
    constexpr float kWide = 285.0f, kHigh = 262.0f;
    const float x = std::clamp(middle - 0.5f * kWide, 96.0f, 1184.0f - kWide), y = bottom - kHigh;
    const TcUiName ui = TcListedUi(g.list[i].held, g.list[i].id, own);
    p.Down(x, y, kWide, kHigh, Rgb(10, 15, 19, 0.97f), Rgb(22, 30, 36, 0.97f));
    p.Bar(x, y, kWide, 28.0f, TcBar::Orange);
    p.Bold(x + 9.0f, y + 20.0f, std::to_string(i + 1u) + "   " + NameOfItem(ui), 17.0f, TcLook::Dark, 0, kWide - 90.0f);
    const bool done = i < g.level, here = i == g.level;
    if (done) p.Icon("hudtextures/gunmaster/check", x + kWide - 25.0f, y + 5.5f);
    else if (here) p.Bold(x + kWide - 9.0f, y + 20.0f, std::to_string(g.kills) + " / " + std::to_string(g.needed), 17.0f, TcLook::Dark, 2);
    p.Persistence(ui.picture, x + 42.0f, y + 34.0f, 200.0f, 92.0f, {1.0f, 1.0f, 1.0f, done ? 0.5f : 1.0f});
    for (int side = 0; side < 2; ++side) { // eight names of each, as many as TC's teams have
        const float cx = x + 8.0f + 138.0f * static_cast<float>(side);
        const std::vector<uint8_t>& all = side == 0 ? g.ours : g.theirs;
        const int there = i < all.size() ? all[i] : 0;
        const uint8_t team = side == 0 ? own : static_cast<uint8_t>(3u - own);
        p.Bold(cx, y + 145.0f, std::string(TeamName(team)) + "   " + std::to_string(there), 14.0f, side == 0 ? TcLook::Friend : TcLook::Enemy);
        int line = 0;
        for (const TcScoreRow& r : m.score_rows) {
            if (r.team != team || r.level != i + 1u) continue;
            if (line == 7 && there > 8) { p.Text(cx, y + 160.0f + 13.2f * 7.0f, "...", 13.0f, TcLook::Dim); break; }
            if (line == 8) break;
            p.Text(cx, y + 160.0f + 13.2f * static_cast<float>(line++), r.name, 13.0f, r.is_you ? TcLook::Orange : r.in_your_squad ? TcLook::Squad : TcLook::Hud, 0, 130.0f);
        }
    }
    p.Frame(x, y, kWide, kHigh, Rgb(255, 170, 90, 0.55f));
}

inline void GunList(TcPen& p) {
    const RenderFrameData& f = *p.ctx.frame;
    const TcGunMasterHud& g = f.hud.tc.gun;
    const size_t n = g.list.size(), at = std::min<size_t>(g.level, n - 1u);
    const uint8_t own = OwnTeam(f);
    p.Bar(96.0f, 526.0f, 1088.0f, 30.0f, TcBar::Orange);
    const std::string level = std::string(Txt("ID_H_LEVEL", "LEVEL")) + " " + std::to_string(at + 1u) + " / " + std::to_string(n);
    p.Bold(102.0f, 547.0f, level, 17.0f, TcLook::Dark);
    p.Bold(102.0f + p.Width(level, 17.0f, TcFace::MenuBold) + 14.0f, 547.0f, NameOfItem(TcListedUi(g.list[at].held, g.list[at].id, own)), 17.0f, TcLook::Hud);
    p.Bold(1176.0f, 547.0f, std::to_string(g.kills) + " / " + std::to_string(g.needed), 17.0f, TcLook::Hud, 2);

    const float step = 1090.0f / static_cast<float>(n), w = step - 2.0f, picture = std::min(w - 4.0f, 60.0f);
    size_t under = n;
    for (size_t i = 0u; i < n; ++i) {
        const float x = 96.0f + step * static_cast<float>(i);
        const bool here = i == at, done = i < at, hot = p.Hot(x, 557.0f, w, 64.0f);
        if (hot) under = i;
        if (here) p.Down(x, 557.0f, w, 64.0f, Rgb(248, 250, 252, 0.98f), Rgb(190, 200, 207, 0.98f));
        else if (hot) p.Down(x, 557.0f, w, 64.0f, Rgb(92, 128, 152, 0.96f), Rgb(82, 110, 130, 0.96f));
        else p.Down(x, 557.0f, w, 64.0f, Rgb(38, 53, 62, 0.94f), Rgb(48, 67, 78, 0.94f));
        const TcUiName ui = TcListedUi(g.list[i].held, g.list[i].id, own);
        p.Persistence(ui.picture, x + 0.5f * (w - picture), 567.0f, picture, 28.0f, here ? Rgb(16, 24, 32) : Rgb(255, 255, 255, done ? 0.40f : 0.92f));
        p.Ink(x + 0.5f * w, 604.0f, NameOfItem(ui), 9.5f, here ? Rgb(16, 24, 32) : Rgb(222, 238, 247, done ? 0.55f : 0.95f), 1, w - 4.0f, TcFace::MenuBold);
        if (done) p.Icon("hudtextures/gunmaster/check", x + w - 13.0f, 558.5f, 0.68f);
        const int ours = i < g.ours.size() ? g.ours[i] : 0, theirs = i < g.theirs.size() ? g.theirs[i] : 0;
        const Vec4 friends = here ? Rgb(20, 84, 150) : Rgb(130, 206, 255), enemies = here ? Rgb(170, 60, 10) : TcEnemyTint(Rgb(255, 150, 70));
        if (ours > 0) p.Ink(x + 4.0f, 617.0f, std::to_string(ours), 11.0f, friends, 0, 0.0f, TcFace::MenuBold);
        if (theirs > 0) p.Ink(x + w - 4.0f, 617.0f, std::to_string(theirs), 11.0f, enemies, 2, 0.0f, TcFace::MenuBold);
    }
    if (under < n) GunPanel(p, under, 96.0f + step * (static_cast<float>(under) + 0.5f), 522.0f);
}

} // namespace turncoat::ui
