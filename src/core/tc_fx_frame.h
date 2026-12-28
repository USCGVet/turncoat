#pragma once
// What the TC effects (render/tc_effects.h) hand to a renderer for one frame. The rows are uploaded as they are, the
// shaders that read them are in render/tc_fx_hlsl.h.

#include "math.h"

#include <cstdint>
#include <vector>

namespace turncoat {

struct TcFxQuad {
    Vec3 pos{};
    float turn = 0.0f;                                     // radians
    float half_w = 0.5f, half_h = 0.5f, pivot_x = 0.0f, pivot_y = 0.0f;
    Vec3 color{ 1.0f, 1.0f, 1.0f };
    float alpha = 1.0f;
    Vec3 dir{ 0.0f, 1.0f, 0.0f };
    float kind = 0.0f;                                     // 0 faces the camera, 1 runs along dir, 2 lies across dir
    float uv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };              // top left corners of two pictures of an animation
    float uv_w = 1.0f, uv_h = 1.0f, blend = 0.0f, soft = 0.0f; // soft: metres in front of a surface it needs to be fully seen
    float level_min = 0.0f, level_max = 1.0f, level_power = 1.0f, light = 1.0f; // light 0 = glows by itself, below 0 = no light needed
    float normal_uv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };       // place on the normal sheet = uv * xy + zw, x 0 = none
    float normal_blend = 1.0f, in_hand = 0.0f, wrap = 0.5f, glow = 0.0f;        // wrap: how far light reaches around it, glow: of a fire along dir
};
static_assert(sizeof(TcFxQuad) == 144, "TcFxQuad is read by shaders");

struct TcFxDecalBox {
    Vec3 x{ 0.5f, 0.0f, 0.0f };                            // from the middle to the sides: across the picture,
    float kind = 0.0f;                                     // TcDecalLook::Kind
    Vec3 y{ 0.0f, 0.5f, 0.0f };                            // up the picture,
    float clip = 0.34f;                                    // surfaces with a smaller cosine stay clean
    Vec3 z{ 0.0f, 0.0f, 0.5f };                            // and into the surface
    float age = 0.0f;                                      // seconds
    Vec3 pos{};
    float alpha = 1.0f;
    float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    float strength = 1.0f, channel = 3.0f, black = 0.0f, repeat_v = 1.0f;
    int32_t texture = -1, normals = -1, extra = -1; // LoadedLevel::textures
    uint32_t tint = 0u;                                    // 0xRRGGBB
};
static_assert(sizeof(TcFxDecalBox) == 112, "TcFxDecalBox is read by shaders");

struct TcFxLight {
    Vec3 pos{};
    float radius = 1.0f;
    Vec3 color{};
    // A lamp with a beam: its color is the light close to it, which halves after sqrt(half_m2) metres
    bool lamp = false;
    Vec3 axis{};
    float cos_outer = 0.0f, cos_inner = 1.0f;
    float half_m2 = 1.0f;
    float reach = 0.0f;     // a flash in a hall without current: m it lights up there, 0 = no further than anywhere else
};

// A soldier made of balls: darkens the ground and walls next to it and tells how its parts have moved
struct TcFxBall {
    Vec3 pos{};
    float radius = 0.1f;
    Vec3 moved{};                                          // since the last frame
    float spare = 0.0f;
};
struct TcFxPerson {
    Vec3 middle{};
    float radius = 1.0f;                                   // of a ball around everything that is darkened
    float first = 0.0f, count = 0.0f;                      // into TcFxFrame::balls
    float shade = 0.0f;                                    // how dark
    float spare = 0.0f;
};
static_assert(sizeof(TcFxBall) == 32 && sizeof(TcFxPerson) == 32, "read by shaders");

// An effect that changes the picture for somebody near it
struct TcFxScreen {
    int32_t environment = -1;                              // TcFxData::environments
    float strength = 0.0f;
};

// A sound that belongs to the level's own machines, or to an effect they have started (tc_logic_data.h)
struct TcFxSound {
    uint32_t name = 0u;                                    // TcName
    Vec3 pos{};
    uint32_t key = 0u;                                     // not 0: it rides on something and is told for as long as it lasts
    Vec3 velocity{};
};

// A lamp of the level that is told how to shine
struct TcFxLamp {
    int32_t lamp = -1;                                     // TcLookData::lamps
    float intensity = -1.0f, radius = -1.0f;               // below 0 = as usual
};

struct TcFxFrame {
    bool active = false;                                   // a TC level plays its own effects: the old sprites stay away
    bool guest = false;                                    // another level plays some of them besides its own sprites
    bool people_only = false;                              // a level without any: only how its soldiers have moved and what they darken
    std::vector<TcFxQuad> quads;                          // far to near
    std::vector<TcFxDecalBox> decals;                     // in the order they are drawn
    std::vector<TcFxLight> lights;
    std::vector<TcFxBall> balls;
    std::vector<TcFxPerson> people;
    std::vector<TcFxScreen> screens;
    std::vector<TcFxSound> sounds;                        // that begin in this frame, and all that ride on something
    std::vector<TcFxSound> lasting;                       // effects of the match that burn on nearby, by the effect's name
    std::vector<TcFxLamp> lamps;

    void Clear() {
        active = guest = people_only = false;
        quads.clear();
        decals.clear();
        lights.clear();
        balls.clear();
        people.clear();
        screens.clear();
        sounds.clear();
        lasting.clear();
        lamps.clear();
    }
};

} // namespace turncoat
