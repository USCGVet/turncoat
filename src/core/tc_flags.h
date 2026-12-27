#pragma once

// The flags of TC's Conquest. The poles are objects of the level; the cloth hangs on them as high as the flag has
// been taken, and waves with TC's own animation, kept as one mesh per picture.

#include "types.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace turncoat {

// Adds the cloth of every flag to what is drawn this frame. One that hangs between a camera at `eye` and what it is there for is
// left out.
inline void HoistTcFlags(const FlagCloths& flags, const std::vector<ControlPointState>& points, float time_sec,
                          std::vector<MeshInstance>& out, const Vec3* eye = nullptr, const Vec3* shows = nullptr) {
    if (flags.pictures == 0u) return;
    const auto between = [&](const Mat4& world) {
        const Mat4 back = world.inverse();
        const Vec3 a = back.transform_point(*eye), way = back.transform_point(*shows) - a;
        float from = 0.0f, to = 1.0f;
        for (int k = 0; k < 3; ++k) {
            const float at = (&a.x)[k], d = (&way.x)[k], low = (&flags.size.min_pt.x)[k] - 0.2f, high = (&flags.size.max_pt.x)[k] + 0.2f;
            if (std::fabs(d) < 1e-5f) {
                if (at < low || at > high) return false;
                continue;
            }
            const float t0 = (low - at) / d, t1 = (high - at) / d;
            from = std::max(from, std::min(t0, t1));
            to = std::min(to, std::max(t0, t1));
        }
        return from <= to;
    };
    for (size_t i = 0u; i < flags.poles.size(); ++i) {
        const FlagPole& pole = flags.poles[i];
        if (pole.point >= points.size()) continue;
        const ControlPointState& cp = points[pole.point];
        // On its way down it is still the flag of the side that loses it
        const float up = std::clamp(std::fabs(cp.capture_progress), 0.0f, 1.0f);
        const int32_t first = flags.first_mesh[up < 0.005f ? 0 : (cp.capture_progress > 0.0f ? 1 : 2)];
        if (first < 0) continue;
        // Not all of them in step
        const float t = std::max(0.0f, time_sec) * flags.per_second + static_cast<float>(i) * 23.0f;
        const int32_t picture = static_cast<int32_t>(static_cast<uint64_t>(t) % flags.pictures);
        MeshInstance m;
        m.mesh_id = first + picture;
        m.id = 0x3F1A0000u + static_cast<uint32_t>(i); // from 0x40000000 on: particles
        m.world = Mat4::translation({ 0.0f, pole.low + (pole.high - pole.low) * up, 0.0f }) * pole.at;
        if (eye && shows && between(m.world)) continue;
        out.push_back(m);
    }
}

} // namespace turncoat
