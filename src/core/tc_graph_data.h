#pragma once
// Materials of a TC level as the game's own shader graphs describe them. The loader reads the graphs from the installed
// game and hands their arithmetic over as shader text (render/tc_graph_hlsl.h explains the names that text uses).

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "tc_ground_data.h"
#include "tc_scatter_data.h"
#include "types.h"

namespace turncoat {

struct TcGraphCode {
    std::string text;     // functions B3GraphSurface and B3GraphGlow, or B3GraphGlass
    bool glass = false;   // drawn over what is behind it
    bool film = false;    // glass as well: a stain or picture on a wall, lit like the wall and covering it by its own opacity
    bool shade = false;   // glass as well, but nothing solid: soot on a floor, which only makes darker what it lies on, light and mist
    bool glows = false;   // gives off light
    bool cuts = false;    // has holes
    bool extra = false;   // uses LoadedMesh::graph_vertices
    bool walls = false;   // shows the bricks round the holes of a breakable wall
    bool ground = false;  // for the ground mesh and what lies on it (vertices of TcGroundVertex)
    bool scatter = false; // for what is strewn over it (the same vertices, and render::TcScatterInstance for each copy)
};

struct TcGraphMaterial {
    static constexpr size_t kMaxTextures = 12u;
    static constexpr int32_t kWhite = -1, kFlat = -2, kBlack = -3; // instead of a texture; kFlat = bumps without height
    uint32_t code = 0u;   // index into TcGraphData::codes
    bool two_sided = false;
    uint32_t texture_count = 0u;
    std::array<int32_t, kMaxTextures> textures{}; // indices into LoadedLevel::textures
    uint32_t colors = 0u; // bit k: texture k holds colours (sRGB)
    std::vector<Vec4> numbers;
    // For everything that knows one picture per part (shadows, mirrored rays): the main colour, its bumps, its holes
    int32_t color_texture = -1, normal_texture = -1, hole_texture = -1;
};

struct TcGraphData {
    std::vector<TcGraphCode> codes;
    std::vector<TcGraphMaterial> materials;
    float middle_x = -110.0f, middle_z = -220.0f; // where our origin lies in TC's world, in which its materials reckon
    TcGroundData ground;
    TcScatterData scatter;
};

} // namespace turncoat
