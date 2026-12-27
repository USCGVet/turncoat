#pragma once
// What the soldiers of TC maps are painted with: the numbers and textures the game's shaders are given for each material of a
// piece of clothing, in every uniform. Read by assets/tc_people_paint.cpp, drawn by render/tc_people_hlsl.h.

#include "game_state.h"

#include <array>
#include <cstdint>

namespace turncoat {

constexpr size_t kUniformCount = static_cast<size_t>(SoldierCamoId::Count);

struct PeoplePaint {
    enum Kind : uint32_t {
        None = 0,
        Cloth,      // characterroot: uniforms, helmets and gear
        Far,        // characterroot_lod: the same from a distance
        Skin,       // characterroot_skin
        Glove,      // characterroot_1p: the player's own gloves
        Cutout,     // characterroot_alphatest: cords, ammunition
        Glass,      // characterroot_alphablend: goggles
        Eye,        // characterroot_eye_simple
        Iris,       // characterroot_eye
        KindCount
    };
    // Cloth: colour, bumps, specular, shade, threads. Skin: the same with the look of the rim instead of threads.
    // Glove: colour, bumps, specular, smoothness, threads by red, green and blue of the corners. Eye: colour, bumps, -, -, iris.
    enum Picture : uint8_t { Color = 0, Bumps, Specular, Shade, Threads, Threads2, Threads3, PictureCount };
    // Where the numbers of a uniform lie; other kinds use the places for what is said behind the bar
    enum Number : uint8_t {
        Tiles = 0,      // of the pattern | skin: strength of the dirt | glass: added to its alpha | eyes: white (3)
        Weave,          // tiles of the threads | far: strength of the scratches | skin: smoothness facing the camera
        DirtMin,        // | skin: smoothness at the rim
        DirtMax,
        Dirt,           // colour of the dirt (3) | gloves: tiles of the three threads | skin: reflectance facing the camera, at the rim
                        // | glass: its colour | eyes: iris
        Shine = 7,      // reflectance
        Smooth,
        Rim,
        Heat,           // for infrared sights
        Bright,         // of the colour picture
        NumberCount
    };
    struct Uniform {
        std::array<float, NumberCount> n{};
        int32_t pattern = -1;   // textures
        int32_t mask = -1;      // where the pattern shows, and the colour elsewhere
        bool pattern_numbers = false, mask_numbers = false;     // these hold numbers, not colours
    };

    Kind kind = None;
    uint32_t numbers = 0u;                              // bit by Picture: it holds numbers, not colours
    std::array<int32_t, PictureCount> pictures{ -1, -1, -1, -1, -1, -1, -1 };
    std::array<Uniform, kUniformCount> uniforms{};      // by SoldierCamoId
};

// Those shaders want a second uv set and a colour at every corner. Both travel in the tangent, which our bumps do without:
// the uv in x and y, the colour in z as one number. w is taken, it tells the parts of the body apart.
inline float PackCornerColor(const uint8_t c[4]) {
    return static_cast<float>(static_cast<uint32_t>(c[0]) | (static_cast<uint32_t>(c[1]) << 8) | (static_cast<uint32_t>(c[2]) << 16));
}

// Which of the outfits in LoadedLevel::soldier_variant_map somebody wears on TC maps: the US support man has other trousers
// in the plain uniform than in all the others
inline uint8_t TcOutfitOf(uint8_t camo) { return camo <= static_cast<uint8_t>(SoldierCamoId::Desert) ? 1u : 0u; }

} // namespace turncoat
