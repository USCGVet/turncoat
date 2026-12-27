#pragma once

// What the game puts on for Christmas, worked out from nothing but a few numbers: a hat fitted to every head of the level,
// ribbons fitted to everything that lies about, a tree. The meshes and their small pictures join those of the level, so that
// both renderers draw them like any other loose thing.

#include "../core/types.h"

#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::render {

// The hat of a soldier model. The cap sits on the head and never moves there, the tail swings from the fold at its top.
struct HatShape {
    int32_t cap = -1, tail = -1;   // LoadedLevel::meshes, -1 = none
    uint32_t bone = 0u;            // of the soldier's mesh
    Vec3 fold{};                   // where the tail hangs, in the space of the soldier's mesh
    Vec3 middle{};                 // of the head
    float round = 0.0f;            // how far from there the middle of the bobble stays
    bool mirror = false, moved = false;
    Mat4 post = Mat4::identity(), inv_post = Mat4::identity();
};
inline constexpr float kTailLength = 0.185f; // from the fold to the middle of the bobble

struct HolidayShapes {
    std::vector<HatShape> hats;                   // by RenderFrameData::soldier_variant_indices
    std::array<std::vector<int32_t>, 2> ribbons;  // for LooseThing, by side and KitGadgetId, -1 = none
};

HolidayShapes AddHolidayShapes(LoadedLevel& level);

} // namespace turncoat::render
