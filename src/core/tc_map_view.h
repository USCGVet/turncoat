#pragma once

// How TC's large map lies in its box. The renderer draws with it and the deploy screen finds the
// spawn point under the mouse with it, so both always agree.

#include "types.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace turncoat {

struct TcMapView {
    float cx = 0.0f, cy = 0.0f;      // middle of the box, pixels
    float hw = 1.0f, hh = 1.0f;      // half size of the box, pixels
    float ax = 0.0f, az = 0.0f;      // point of the level in the middle
    float ppm = 1.0f;                // pixels per meter
    float fx = 0.0f, fz = 1.0f;      // level direction that points up

    // True when the point lies in the box. The position is given either way, relative to cx,cy.
    bool Place(const Vec3& p, float& x, float& y) const {
        const float dx = p.x - ax, dz = p.z - az;
        x = (dx * fz - dz * fx) * ppm;
        y = -(dx * fx + dz * fz) * ppm;
        return std::fabs(x) < hw && std::fabs(y) < hh;
    }
};

// North up, with all objectives and spawn points of the round in the box.
inline TcMapView FitTcMap(const RenderFrameData& f, float x, float y, float w, float h) {
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    auto add = [&](const Vec3& p) {
        x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
        z0 = std::min(z0, p.z); z1 = std::max(z1, p.z);
    };
    for (const ControlPointState& cp : f.control_points) add(cp.pos);
    for (const TcSpawnOption& s : f.hud.tc.spawns) if (s.kind <= TcSpawnKind::Flag) add(s.pos); // the others move about
    const TcMatchHud& m = f.hud.tc;
    const bool field = m.field_max.x > m.field_min.x;
    for (uint32_t i = 0u; f.hud.rush_active && i < std::min<uint32_t>(f.hud.rush_mcom_count, 8u); ++i) {
        const RushMcomState& c = f.hud.rush_mcoms[i];
        if (!field || (c.sector == f.hud.rush_sector && c.state != 2u)) add(c.pos);
    }
    if (field) {
        add({m.field_min.x, 0.0f, m.field_min.y});
        add({m.field_max.x, 0.0f, m.field_max.y});
    }
    if (m.remote == TcRemoteView::Mortar) { // and what it can reach
        const TcRemoteState& r = m.remote_state;
        add(r.at);
        add({r.at.x + std::sin(r.stands_yaw) * 260.0f, 0.0f, r.at.z + std::cos(r.stands_yaw) * 260.0f});
    }
    if (x0 > x1) { x0 = -200.0f; x1 = 200.0f; z0 = -200.0f; z1 = 200.0f; }
    TcMapView v;
    v.cx = x + w * 0.5f;
    v.cy = y + h * 0.5f;
    v.hw = w * 0.5f;
    v.hh = h * 0.5f;
    v.ax = (x0 + x1) * 0.5f;
    v.az = (z0 + z1) * 0.5f;
    const float margin = 34.0f;
    v.ppm = std::min(w / std::max(60.0f, x1 - x0 + margin * 2.0f), h / std::max(60.0f, z1 - z0 + margin * 2.0f));
    return v;
}

struct TcSpawnIcon { int option = -1; float x = 0.0f, y = 0.0f; };

// Screen places of the spawn points, moved apart where they would cover each other.
inline std::vector<TcSpawnIcon> PlaceTcSpawns(const RenderFrameData& f, const TcMapView& v, float icon_px) {
    std::vector<TcSpawnIcon> out;
    const std::vector<TcSpawnOption>& s = f.hud.tc.spawns;
    out.reserve(s.size());
    for (size_t i = 0u; i < s.size(); ++i) {
        if (s[i].kind == TcSpawnKind::Spy && s[i].ref < 0) continue; // nobody is there
        float x, y;
        v.Place(s[i].pos, x, y);
        const float edge = icon_px * 0.6f;
        out.push_back({static_cast<int>(i), v.cx + std::clamp(x, -v.hw + edge, v.hw - edge), v.cy + std::clamp(y, -v.hh + edge, v.hh - edge)});
    }
    for (int pass = 0; pass < 8; ++pass) {
        bool moved = false;
        for (size_t a = 0u; a < out.size(); ++a) {
            for (size_t b = a + 1u; b < out.size(); ++b) {
                float dx = out[b].x - out[a].x, dy = out[b].y - out[a].y;
                const float d = std::sqrt(dx * dx + dy * dy);
                if (d >= icon_px) continue;
                if (d < 0.5f) { dx = 1.0f; dy = 0.35f * static_cast<float>(b % 3u) - 0.35f; }
                const float len = std::max(0.5f, std::sqrt(dx * dx + dy * dy));
                const float push = (icon_px - d) + 0.5f;
                // Flags and bases stay where they are; people and beacons make room
                const bool a_fixed = s[static_cast<size_t>(out[a].option)].kind <= TcSpawnKind::Flag;
                const bool b_fixed = s[static_cast<size_t>(out[b].option)].kind <= TcSpawnKind::Flag;
                const float wa = b_fixed && !a_fixed ? 1.0f : (a_fixed && !b_fixed ? 0.0f : 0.5f);
                out[a].x -= dx / len * push * wa;
                out[a].y -= dy / len * push * wa;
                out[b].x += dx / len * push * (1.0f - wa);
                out[b].y += dy / len * push * (1.0f - wa);
                moved = true;
            }
        }
        if (!moved) break;
    }
    return out;
}

} // namespace turncoat
