#pragma once
// Contact shade on the ground under and around things: cars, benches, tables. What hangs over the ground is seldom in the
// picture, so DX11 cannot read this shade from it (DX12 traces rays). Each thing gets a small map, seen from above, of how
// much light it takes from a level ground it stands on. Nothing in here needs a graphics device.

#include "core/types.h"

#include <cstdint>
#include <vector>

namespace turncoat::render {

struct GroundShadeMap {
    uint32_t x = 0u, y = 0u, w = 0u, h = 0u;               // texels of the atlas: along x and along z of the mesh
    float min_x = 0.0f, min_z = 0.0f, cell = 0.1f;         // where it lies, metres
    float ground = 0.0f;                                   // height of the ground the thing stands on
    float size = 0.0f;                                     // its longest side
};

struct GroundShade {
    uint32_t width = 0u, height = 0u;
    std::vector<uint8_t> texels;                           // two for each: light taken (255 = all); how high above the ground the
                                                           // thing begins there, 255 = kHighest or nothing: it does not shade itself
    static constexpr float kHighest = 2.0f;
    std::vector<GroundShadeMap> maps;
    std::vector<int32_t> map_of_mesh;                      // for LoadedLevel::meshes, -1 = none
};

// False for what does not stand on the ground, for houses, leaves and low things
bool BakeGroundShade(const LoadedMesh& mesh, GroundShadeMap& map, std::vector<uint8_t>& texels);

// For everything placed in a level
GroundShade BakeGroundShade(const LoadedLevel& level);

} // namespace turncoat::render
