#pragma once

// The front menu on the days of core/holiday.h: snow over the picture behind the pages, and a greeting.

#include "../core/holiday.h"
#include "tc_menu_pen.h"

#include <cmath>
#include <string>

namespace turncoat::ui {

// To be drawn right after the backdrop: whatever follows lies in front of it
inline void MenuSnow(TcPen& p) {
    if (!HolidayNow().on) return;
    const float w = static_cast<float>(p.ctx.screen_w) / p.s, h = static_cast<float>(p.ctx.screen_h) / p.s, t = p.ctx.time_sec;
    const auto part = [](float f) { return f - std::floor(f); };
    const int flakes = static_cast<int>(0.19f * w);
    for (int i = 0; i < flakes; ++i) {
        const float n = static_cast<float>(i), a = part(n * 0.61803f), b = part(n * 0.75488f), c = part(n * 0.56984f);
        const float r = 0.7f + 2.6f * c * c * c, fall = 13.0f + 34.0f * c;
        const float y = part(b + t * fall / (h + 40.0f)) * (h + 40.0f) - 20.0f;
        const float x = part(a + t * (4.0f + 9.0f * c) / (w + 60.0f)) * (w + 60.0f) - 30.0f + std::sin(t * (0.35f + 0.5f * b) + 6.28f * a) * (5.0f + 12.0f * c);
        for (int k = 0; k < 3; ++k) { // three short thick strokes across each other: together a round, soft spot
            const float turn = 3.14159f * static_cast<float>(k) / 3.0f + 6.28f * b, dx = std::cos(turn) * r, dy = std::sin(turn) * r;
            TcUiCmd& o = p.Add(TcUiCmdType::Line);
            o.x = (x - dx) * p.s; // not in whole pixels, or it would tremble
            o.y = (y - dy) * p.s;
            o.w = (x + dx) * p.s;
            o.h = (y + dy) * p.s;
            o.p0 = 1.1f * r * p.s;
            o.color = { 0.90f, 0.96f, 1.0f, 0.14f + 0.16f * c };
        }
    }
}

inline void MenuGreeting(TcPen& p, float right, float base, const std::string& name) {
    if (!HolidayNow().on) return;
    const std::string wish = HolidayNow().christmas ? "MERRY CHRISTMAS" : "HAPPY HOLIDAYS";
    p.Bold(right, base, name.empty() ? wish : wish + ", " + name, 15.0f, TcLook::Hud, 2, 480.0f);
}

} // namespace turncoat::ui
