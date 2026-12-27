#pragma once
// The effects of a TC level as read from the player's own install at load time: emitters with their curves, effects by
// name, decals, and what a projectile does to each kind of surface. Filled by assets/tc_subway_fx.inl, played by
// render/tc_effects.cpp. Positions and directions are game coordinates.

#include "tc_events.h"
#include "tc_look_data.h"
#include "types.h"

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

namespace turncoat {

// Which clock a curve follows
enum class TcFxClock : uint8_t { Fixed = 0, Particle = 1, Emitter = 2 };

// A number over the life of a particle or its emitter
struct TcFxTrack {
    static constexpr int kSteps = 32;
    TcFxClock clock = TcFxClock::Fixed;
    uint8_t param = 0u;          // 5 = times the strength of the event, 6 = times the distance scale
    float lo = 1.0f, hi = 1.0f;  // random factor a particle keeps for life
    std::array<float, kSteps + 1> v{};

    static TcFxTrack Constant(float x) { TcFxTrack t; t.v[0] = x; return t; }
    float At(float particle_age, float emitter_age) const {
        if (clock == TcFxClock::Fixed) return v[0];
        const float t = clamp_val(clock == TcFxClock::Particle ? particle_age : emitter_age, 0.0f, 1.0f) * static_cast<float>(kSteps);
        const int i = std::min(static_cast<int>(t), kSteps - 1);
        return v[static_cast<size_t>(i)] + (v[static_cast<size_t>(i) + 1u] - v[static_cast<size_t>(i)]) * (t - static_cast<float>(i));
    }
};

struct TcFxColorTrack {
    TcFxClock clock = TcFxClock::Fixed;
    float lo = 1.0f, hi = 1.0f;
    std::array<Vec3, TcFxTrack::kSteps + 1> v{};

    Vec3 At(float particle_age, float emitter_age) const {
        if (clock == TcFxClock::Fixed) return v[0];
        const float t = clamp_val(clock == TcFxClock::Particle ? particle_age : emitter_age, 0.0f, 1.0f) * static_cast<float>(TcFxTrack::kSteps);
        const int i = std::min(static_cast<int>(t), TcFxTrack::kSteps - 1);
        return v[static_cast<size_t>(i)] + (v[static_cast<size_t>(i) + 1u] - v[static_cast<size_t>(i)]) * (t - static_cast<float>(i));
    }
};

// Where particles appear, relative to their emitter
struct TcFxPlace {
    enum Kind : uint8_t { Point, Box, Sphere, Camera };
    Kind kind = Point;
    uint8_t param = 0u;
    Vec3 size{ 1.0f, 1.0f, 1.0f };
    Vec3 pivot{};
    float radius = 0.0f;
    float ahead = 0.0f;   // Camera: metres in front of it; size is half of the box there
    bool holds = false;   // Camera: what leaves the box comes back in on the other side
};

struct TcFxDirection {
    enum Kind : uint8_t { Fixed, Cone, Axes };
    Kind kind = Fixed;
    Vec3 a{ 0.0f, 1.0f, 0.0f }, b{ 0.0f, 1.0f, 0.0f }; // Axes: each axis between a and b
    float angle_deg = 0.0f;   // whole angle of the cone around a
    bool flat = false;        // turned within the plane only
    float outwards = 0.0f;    // share of the direction away from the emitter
    bool inherit = false;     // takes the speed of what the emitter is attached to
};

struct TcFxEmitter {
    enum Draw : uint8_t { Facing, Along, Flat, Mesh, Nothing };
    std::string name;
    Draw draw = Facing;
    bool loop = false;
    bool at_once = false;         // everything in the first moment instead of spread over the lifetime (never with loop)
    bool per_metre = false;       // the rate counts metres of its way, not seconds
    bool follow = false;          // particles move with the emitter
    bool local_space = false;     // particles live in the space of the emitter
    bool ends_with_emitter = false;
    bool emissive = false;
    bool only_outside = false;    // weather
    bool animated = false;
    uint32_t max_count = 0u;
    float lifetime = 0.0f;
    float time_scale = 1.0f;
    float light_multiplier = 1.0f, light_wrap = 0.5f;
    float normal_blend = 1.0f;    // 0 = lit like a ball, 1 = lit by its normal map
    float soft = 0.0f;            // fades out this share of its size in front of surfaces
    float near_scale = 1.0f, far_scale = 1.0f, scale_length = 0.0f;
    float max_spawn_distance = 0.0f;
    float mesh_distance = 0.0f;
    float min_screen_area = 0.0f;
    float bank = 0.0f;            // m around the emitter: LevelSmoke::radius, it thins out for whoever looks out of it

    bool light = false;
    Vec3 light_color{};
    float light_radius = 0.0f;
    Vec3 light_pivot{};
    float light_lo = 1.0f, light_hi = 1.0f;
    TcFxTrack light_power = TcFxTrack::Constant(1.0f);

    int32_t mesh_id = -1;         // LoadedLevel::meshes
    int32_t picture = -1;         // TcFxData::pictures
    int32_t normals = -1;
    uint32_t frames = 1u, columns = 1u;
    std::vector<int32_t> children; // emitters every particle carries with it

    TcFxPlace place;
    TcFxDirection direction;
    Vec3 force_dir{};
    Vec2 pivot{}; // the point of the picture that lies where the particle is, -1..1 from edge to edge; x along its way
    // When a particle appears
    TcFxTrack rate, life, start_size, speed, start_turn, turn_speed, start_frame, frame_speed;
    // While it lives
    TcFxTrack size, size_x, size_y, turn, transparency, alpha_min, alpha_max, alpha_power, gravity, drag, force, turbulence, play_speed;
    TcFxColorTrack color;
    bool tumbles = false;         // meshes start in any orientation
    bool upright = false;         // meshes stand as the emitter does and do not turn
};

struct TcFxEffect {
    struct Part {
        int32_t emitter = -1;
        Mat4 local = Mat4::identity();
        float delay = 0.0f;
        float probability = 1.0f;
        uint8_t computers = kAnyPc; // those it is made for: TC has simpler parts for slow ones
    };
    static constexpr uint8_t kLowEndPc = 1u, kMediumPc = 2u, kHighEndPc = 4u, kAnyPc = 7u;
    // What it does to the picture of somebody near it. The curves run over the time (share of its life), over the angle
    // between the view and the effect (1 = straight behind) and over the distance (share of the reach)
    struct Screen {
        int32_t environment = -1; // index into TcFxData::environments
        float delay = 0.0f;
        float lifetime = 0.0f;    // seconds, below 0 = as long as the effect
        float reach = 0.0f;       // metres
        bool once = false;        // measured when it starts
        TcCurve over_life{ 0.0f, 0.0f, 0.0f, 1.0f }, over_angle{ 0.0f, 0.0f, 0.0f, 1.0f }, over_distance{ 0.0f, 0.0f, 0.0f, 1.0f };
    };
    uint32_t id = 0u;             // TcName of its name
    std::string name;
    float cull_distance = 0.0f;
    bool loops = false;
    std::vector<Part> parts;
    std::vector<Screen> screens;
};

struct TcFxPicture {
    float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
};

struct TcDecalLook {
    // Deep: `extra` holds heights; Blood and Pool shine, a pool grows; Line: runs on along the level's x; Worn: `extra` rubs it off;
    // Hole: red darkens the surface, green shows what is under it, which has the colour `tint`
    enum Kind : uint8_t { Plain = 0, Deep = 1, Blood = 2, Pool = 3, Line = 4, Worn = 5, Hole = 6 };
    Kind kind = Plain;
    uint8_t channel = 3u;         // of the texture that holds the shape: 3 = alpha
    bool black = false;           // paint without a colour of its own
    float strength = 1.0f;
    float repeat_v = 1.0f;
    int32_t texture = -1;         // LoadedLevel::textures
    int32_t normals = -1;
    int32_t extra = -1;
    float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    float clip_angle_deg = 70.0f; // surfaces turned further away stay clean
    int32_t sort = 0;
    uint32_t tint = 0u;           // 0xRRGGBB
};

struct TcFxDecal {
    std::string name;
    TcDecalLook look;
    float size = 0.2f, random_size = 0.0f;
    float turn_deg = 0.0f, random_turn_deg = 180.0f;
};

// A decal that is part of the level
struct TcPlacedDecal {
    TcDecalLook look;
    Mat4 transform = Mat4::identity(); // unit cube around the origin: x to the right, y up the picture, z into the surface
};

struct TcFxImpact {
    int32_t effect = -1;
    int32_t decal = -1;
    float spread_deg = 45.0f;     // the effect leans from the surface's normal towards the way back, at most this far
    uint32_t sound = 0u;          // TcName; blasts only: what they have thrown up comes down again
};

// What a gun plays when it fires, from its own description
struct TcFxGun {
    struct Part {
        int32_t effect = -1;
        Vec3 from_muzzle{};       // x to the right, y up, z along the barrel
        bool flash = false;       // a silencer has its own instead
        bool follows = false;     // stays at the muzzle while it plays
        bool placed = false;      // at `local` in the weapon's own space instead
        Mat4 local = Mat4::identity();
    };
    std::vector<Part> first, third; // in the player's hands, in somebody else's
};

struct TcFxData {
    TextureData sheet, normal_sheet;
    std::vector<TcFxPicture> pictures;
    std::vector<TcFxEmitter> emitters;
    std::vector<TcFxEffect> effects;
    std::unordered_map<uint32_t, int32_t> by_id;
    std::vector<TcFxDecal> decals;
    std::vector<TcEnvironment> environments; // that effects lay over the picture, each with its own priority
    enum Projectile : uint32_t { Bullet = 0, Fragment = 1, Blade = 2, Blast = 3, BigBlast = 4, SmallBlast = 5, ProjectileCount = 6 };
    TcFxImpact impacts[ProjectileCount][static_cast<size_t>(TcSurface::Count)];
    std::array<int32_t, static_cast<size_t>(TcSurface::Count)> steps{}; // what a running boot stirs up there, an effect or -1

    struct Placed {
        int32_t effect = -1;
        Mat4 transform = Mat4::identity();
        int32_t logic = -1;           // node of LoadedLevel::tc_logic that starts and stops it, -1 = always there
    };
    std::vector<Placed> placed;
    std::vector<TcPlacedDecal> placed_decals;
    int32_t blood = -1, blood_pool = -1;
    int32_t scorch_small = -1, scorch = -1, scorch_large = -1;
    int32_t tracer = -1;              // picture
    std::vector<TcFxGun> guns, sidearms; // by PrimaryWeaponId and SidearmId
    std::vector<TcFxGun> gadgets[2];     // what is fired from a gadget slot, by KitGadgetId; [1] what the Russians carry
    struct Lamp {                     // under the barrel
        Vec3 color{};
        float radius = 0.0f;
        float half_m2 = 1.0f;
        float cos_outer = 0.0f, cos_inner = 1.0f;
        float half_angle = 0.0f;      // of the beam, radians
    } lamp, lamp_3p, laser;           // in the player's hands; in somebody else's

    int32_t Find(uint32_t id) const {
        const auto it = by_id.find(id);
        return it != by_id.end() ? it->second : -1;
    }
};

// How a blast tears up the ground: ProjectileCount = not at all
inline uint32_t TcBlastOf(uint32_t fx, float scale) {
    switch (fx) {
        case TcName("fx/weapons/grenades/frag/fx_grenade_frag_01"):
        case TcName("fx/weapons/gadgets/c4/fx_c4_01"):
        case TcName("fx/weapons/gadgets/c4/fx_c4_02_new"):
        case TcName("fx/weapons/grenades/frag/fx_hebolt_frag_01"):
        case TcName("sound/explosions/modularmodel/sfx_explosion_40mm_riflegrenade"): return scale > 1.25f ? TcFxData::BigBlast : TcFxData::Blast;
        case TcName("sound/explosions/modularmodel/sfx_explosion_mortar"): return TcFxData::BigBlast;
        case TcName("fx/weapons/weapon_impacts/12g_frag/fx_impact_12g_frag_01"): return TcFxData::SmallBlast;
        default: return TcFxData::ProjectileCount;
    }
}

} // namespace turncoat
