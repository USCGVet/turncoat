#pragma once

// What LOW, MEDIUM, HIGH and ULTRA of the VIDEO page mean, for both renderers. ULTRA is everything there is.
// (The levels of the effects are TC's own, see TcEffects::SetQuality.)

#include "../core/player_options.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace turncoat::render {

struct ShadowLevel {
    // DX11 draws maps of what the sun sees, one for each distance
    uint32_t map_size;       // pixels across
    uint32_t every[3];       // each is drawn anew in one picture out of so many ...
    uint32_t turn[3];        // ... and never two of them in the same one
    uint32_t people_maps;    // people stand only in the nearest of them
    // DX12 follows rays towards the sun
    float people_range;      // metres
    size_t people_most;      // of a crowd only the nearest are in the way of a ray
    bool shared_rays;        // two neighbouring pixels of one surface share theirs
};

inline const ShadowLevel& ShadowsAt(Quality q) {
    static constexpr ShadowLevel kLevels[4] = {
        { 1024u, { 2u, 4u, 16u }, { 0u, 1u, 3u }, 1u, 30.0f, 48u, true },
        { 1024u, { 1u, 4u, 16u }, { 0u, 0u, 1u }, 1u, 50.0f, 96u, true },
        { 2048u, { 1u, 3u, 12u }, { 0u, 0u, 1u }, 2u, 70.0f, 160u, false },
        { 2048u, { 1u, 2u, 8u }, { 0u, 0u, 1u }, 2u, 90.0f, 224u, false },
    };
    return kLevels[static_cast<size_t>(q)];
}

// TERRAIN DECORATION: the share of the grass, the leaves and the stones that is there
inline float DecorationAt(Quality q) {
    static constexpr float kShare[4] = { 0.30f, 0.55f, 0.80f, 1.0f };
    return kShare[static_cast<size_t>(q)];
}

// Sorted so that the first DecorationAt(level) of them are a thinner cover of the whole map
template <class T>
std::vector<T> SortedByDecoration(const std::vector<T>& things, size_t most) {
    const size_t n = std::min(things.size(), most);
    std::vector<T> r;
    r.reserve(n);
    float from = 0.0f;
    for (const Quality q : { Quality::Low, Quality::Medium, Quality::High, Quality::Ultra }) {
        const float to = DecorationAt(q);
        for (size_t i = 0u; i < n; ++i) {
            const float at = static_cast<float>((static_cast<uint32_t>(i) * 2654435761u) >> 8u) / 16777216.0f; // spreads neighbours evenly over 0..1
            if (at >= from && at < to) r.push_back(things[i]);
        }
        from = to;
    }
    return r;
}

// MESH QUALITY: how large something counts when one of its simpler meshes is chosen, see SelectMeshLodIndex
inline float MeshSizeAt(Quality q) {
    static constexpr float kSize[4] = { 0.4f, 0.6f, 0.8f, 1.0f };
    return kSize[static_cast<size_t>(q)];
}

// BRIGHTNESS: exponent of the finished picture, 0 = nothing to do. The HUD keeps its colours.
inline float BrightnessExponent(float brightness) {
    return std::fabs(brightness - 0.5f) < 1e-3f ? 0.0f : std::exp2((0.5f - brightness) * 1.2f);
}

} // namespace turncoat::render
