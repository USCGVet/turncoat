#pragma once
// Grass, flowers, leaves and litter that TC strews over its painted ground around the camera. The loader
// (assets/tc_subway_scatter.inl) reads from the installed game what grows where; render/tc_scatter.h strews it.

#include <array>
#include <cstdint>
#include <vector>

#include "tc_ground_data.h"
#include "types.h"

namespace turncoat {

struct TcScatterKind {
    uint32_t layer = 0u;       // of the painted ground
    float density = 0.0f;      // per square metre
    float upright = 0.0f;      // 0 = leans with the ground, 1 = never leans
    Vec2 smallest, largest;    // width and height
    uint32_t patches = 0u;     // 0 = grows evenly, 1 = in large patches, 2 = in small ones
    int32_t material = -1;     // index into TcGraphData::materials
    uint32_t first_index = 0u, index_count = 0u;
};

struct TcScatterData {
    static constexpr uint32_t kLayers = 9u, kSide = 2048u;
    static constexpr float kMostBurnt = 0.85f; // see TcGroundBurnt

    // How much of each layer was painted, from -half to half in the coordinates of TC
    std::array<std::vector<uint8_t>, kLayers> layer;
    float half = 512.0f, fine = 2.0f; // values per metre
    bool in_order = false; // each layer covers all those with smaller numbers
    // Two values for each place of a picture that is repeated over the map: where nothing grows is where both are high
    std::vector<uint8_t> bare;
    uint32_t bare_side = 0u;
    std::vector<TcGroundVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<TcScatterKind> kinds;
    float fade = 27.0f, reach = 30.0f; // things shrink from here on and are gone there
};

} // namespace turncoat
