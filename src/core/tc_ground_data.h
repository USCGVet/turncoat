#pragma once
// The painted ground of a TC level: which material it has and what lies on it. assets/tc_subway_ground.inl reads all of
// it from the installed game.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "types.h"

namespace turncoat {

// Like a vertex of the ground mesh in both renderers. A normal longer than one marks burnt earth: 1 + how much
struct TcGroundVertex {
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
};
static_assert(sizeof(TcGroundVertex) == 32, "the ground's vertices have 32 bytes");

// Edges of paths and tracks of vehicles. They are cut along the squares of the ground mesh and lie exactly on it
struct TcGroundPiece {
    int32_t material = -1; // index into TcGraphData::materials; it draws the ground below along with the piece
    uint32_t first_index = 0u, index_count = 0u;
};

struct TcGroundData {
    int32_t material = -1; // of the ground itself
    std::vector<TcGroundVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<TcGroundPiece> pieces;
    std::vector<TcGroundVertex> far_vertices; // hills beyond the ground people walk on, in the ground's own material
    std::vector<uint32_t> far_indices;
};

// How burnt the earth looks where it was dug away
inline float TcGroundBurnt(float dug) {
    const float t = clamp_val((dug - 0.02f) / 0.5f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t) * 0.85f;
}

// Puts vertices on the ground mesh of a renderer, whose squares are one metre wide. `at(x, z)` = its vertex number x to the
// east and z to the north, `half` = where its first vertex lies; `rising`: the squares are cut from their first corner to
// the one opposite, else from the second to the third
template <class At>
void TcLayOnGround(TcGroundVertex* v, size_t count, float half, uint32_t side, bool rising, At&& at) {
    for (size_t i = 0u; i < count; ++i) {
        const float x = clamp_val(v[i].pos.x + half, 0.0f, static_cast<float>(side - 1u)), z = clamp_val(v[i].pos.z + half, 0.0f, static_cast<float>(side - 1u));
        const uint32_t ix = std::min(static_cast<uint32_t>(x), side - 2u), iz = std::min(static_cast<uint32_t>(z), side - 2u);
        const float a = x - static_cast<float>(ix), b = z - static_cast<float>(iz);
        float w[4] = {};
        if (rising && a >= b) { w[0] = 1.0f - a; w[1] = a - b; w[3] = b; }
        else if (rising) { w[0] = 1.0f - b; w[2] = b - a; w[3] = a; }
        else if (a + b <= 1.0f) { w[0] = 1.0f - a - b; w[1] = a; w[2] = b; }
        else { w[1] = 1.0f - b; w[2] = 1.0f - a; w[3] = a + b - 1.0f; }
        float y = 0.0f;
        Vec3 n{};
        for (uint32_t k = 0u; k < 4u; ++k) {
            const auto& c = at(ix + (k & 1u), iz + (k >> 1u));
            y += c.pos.y * w[k];
            n = n + c.normal * w[k];
        }
        v[i].pos.y = y;
        v[i].normal = n;
    }
}

} // namespace turncoat
