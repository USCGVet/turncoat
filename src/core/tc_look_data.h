#pragma once
// What gives a TC level its look, as read from the player's own install at load time: visual environments and the areas
// that switch them, baked light, lamps and placed effects. Filled by the level loader, used by both renderers.
// Positions are game coordinates; light values are in TC's own units (sun, lamps and baked light share one scale).

#include "types.h"

namespace turncoat {

// Cubic over a 0..1 distance, as TC stores its fog and flare curves
struct TcCurve {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

// One picture of a lens flare. Its curves run over how much of the light is covered, how far it is from the middle of the
// screen, how squarely one looks into it, and the distance.
struct TcFlareElement {
    std::string shader;
    int32_t look = -1;                   // index into TcLookData::flare_looks
    float ray_distance = 0.0f;           // 0 = on the light, 1 = in the middle of the screen, 2 = opposite
    Vec2 size{};                         // times the height of the screen
    TcCurve size_occluder, size_screen, size_angle{ 0.0f, 0.0f, 0.0f, 1.0f }, size_distance{ 0.0f, 0.0f, 0.0f, 1.0f };
    TcCurve alpha_occluder, alpha_screen, alpha_angle{ 0.0f, 0.0f, 0.0f, 1.0f }, alpha_distance{ 0.0f, 0.0f, 0.0f, 1.0f };
    float size_distance_max = 100.0f, alpha_distance_max = 100.0f;
};

struct TcFlare {
    float occluder_size = 0.1f;          // metres
    std::vector<TcFlareElement> elements;
};

// How a flare element is painted: up to two copies of a picture, turned against each other as the light moves away from
// the middle, and dirt on the lens that stays where it is on the screen
struct TcFlareLook {
    int32_t picture = -1, dirt = -1;     // slices of TcLookData::flare_pictures
    float turn_a = 0.0f, turn_b = 0.0f;  // radians, B only with a tint
    Vec3 tint_a{ 1.0f, 1.0f, 1.0f }, tint_b{};
    float redder = 0.0f;                 // 1 = green and blue fade away sooner than red
    float dirt_share = 0.0f;             // how much the dirt shows
    float limit = 0.0f;                  // the picture is cut off at this height, 0 = never
};

struct TcEnvironment {
    enum Part : uint32_t {
        Camera = 1u << 0, Sun = 1u << 1, Fog = 1u << 2, Sky = 1u << 3, Tone = 1u << 4, Grade = 1u << 5, Vignette = 1u << 6,
        Ao = 1u << 7, Character = 1u << 8, Flare = 1u << 9, Dof = 1u << 10, Motion = 1u << 11, Grain = 1u << 12, Wind = 1u << 13,
        Heat = 1u << 14
    };
    std::string name;
    uint32_t parts = 0u;
    int32_t priority = 0;

    float view_distance = 2000.0f;
    float sun_shadow_distance = 100.0f;

    Vec3 sun_dir{ 0.28f, 0.57f, -0.77f }; // towards the sun
    Vec3 sun_color{ 4.0f, 3.0f, 2.0f };
    Vec3 sky_light{};                     // ambient from above and below, both times the baked sky visibility
    Vec3 ground_light{};
    float sky_light_angle = 0.0f;
    float sun_specular = 1.0f;
    float cloud_shadow_coverage = 0.0f;   // 0 = no cloud shadows
    float cloud_shadow_exponent = 1.0f;
    float cloud_shadow_size = 200.0f;
    Vec2 cloud_shadow_speed{};

    float fog_start = 0.0f, fog_end = 0.0f;             // fades into the sky's own colour
    TcCurve fog_curve;
    Vec3 fog_color{};
    float fog_color_start = 0.0f, fog_color_end = 0.0f; // fades into fog_color
    TcCurve fog_color_curve;
    float transparency_fade_start = 0.0f, transparency_fade_end = 0.0f;

    float sky_brightness = 1.0f;
    float sun_disc_size = 0.007f;
    float sun_disc_scale = 1.0f;
    float sky_rotation = 0.0f;            // turns the pictures of the sky, 1 = once round
    float sky_tiles = 1.0f;
    Vec4 sky_range{ 0.0f, 1.0f, 0.0f, 1.0f }; // what the picture of the clouds covers: from and to round the horizon, from and to between horizon and zenith
    float static_env_scale = 1.0f;
    float custom_env_scale = 0.0f;
    int32_t static_env = -1; // index into TcLookData::cubes
    int32_t custom_env = -1;

    float middle_gray = 0.3f, min_exposure = 0.1f, max_exposure = 5.0f, exposure_time = 0.5f;
    Vec3 bloom_scale{};

    Vec3 brightness{ 1.0f, 1.0f, 1.0f }, contrast{ 1.0f, 1.0f, 1.0f }, saturation{ 1.0f, 1.0f, 1.0f };
    int32_t color_cube = -1; // index into TcLookData::color_cubes

    Vec2 vignette_scale{ 1.0f, 1.0f };
    float vignette_exponent = 1.0f, vignette_opacity = 0.0f;
    Vec3 vignette_color{};

    float ao_radius = 1.0f, ao_contrast = 1.0f, ao_exponent = 1.0f;

    Vec3 character_top{}, character_bottom{}; // light added to people so that they stand out
    float character_tilt_deg = 0.0f;
    float character_alone = 0.0f;             // 1 = people get this light instead of all other light

    std::vector<TcFlareElement> flares; // of the sun
    float sun_occluder = 500.0f;         // size of the disc that has to be seen for them

    float dof_blur = 0.0f, dof_focus = 0.0f, dof_near = 0.0f, dof_far = 0.0f;
    float motion_blur = 0.0f;
    Vec3 grain{};                             // noise added to each colour
    Vec2 grain_scale{ 1.0f, 1.0f };           // how often the noise picture fits into the screen
    float heat = 0.0f;                        // how brightly warm bodies shine by themselves
    float wind_dir_deg = 0.0f, wind_strength = 0.0f;
};

// Where an environment takes over: an upright prism (polygon or turned box). Full strength inside, fading over `proximity`.
struct TcEnvironmentArea {
    int32_t environment = -1;
    std::vector<Vec2> outline; // x,z
    float y_min = 0.0f, y_max = 0.0f;
    float proximity = 1.0f;
};

struct TcLamp {
    Vec3 pos{};
    Vec3 color{};           // colour times intensity
    float radius = 3.0f;
    float falloff_offset = 1.0f; // light = color / (distance squared + offset), faded out at the radius
    Vec3 axis{ 1.0f, 0.0f, 0.0f }; // tube direction (point lights) or where a spot light points
    float width = 0.0f;     // length of the tube, 0 = a point
    float cone_inner_deg = 0.0f, cone_outer_deg = 0.0f; // whole angles; outer 0 = shines all around
    bool specular = true;
    bool shadows = false;
    int32_t flicker = -1;   // index into TcLookData::flickers: replaces the intensity while the level runs
    float base_intensity = 1.0f;
    float flicker_phase = 0.0f;
    int32_t owner = -1;     // LoadedLevel::static_placements of the lamp it belongs to, -1 = none
    // Where the level says itself whose end darkens it: those lamps, and how much of the light each of them takes along
    struct Fed { int32_t placement = -1; float share = 1.0f; };
    std::vector<Fed> fed;
    // A lamp that is a part with health shines while its owner looks like this: pieces out of sight and pieces in sight
    uint64_t gone = 0ull, seen = 0ull;
    std::vector<TcLamp> after; // what shines in its place once it is damaged: a tube that flickers, a weak remainder
    int32_t picture = -1;   // a spot light that throws this picture (TcLookData::lamp_pictures) instead of a round cone
    Vec3 right{ 1.0f, 0.0f, 0.0f };                     // where the right side of the picture is
    float half_x = 0.0f, half_y = 0.0f;                 // tangents of its half angles
    // The electricity of our own (core/tc_power.h): which section it hangs on, below 0 = none; what it does when that is cut
    int32_t section = -1;
    enum class Duty : uint8_t { None = 0, Emergency, Beacon } duty = Duty::None; // burns red then; shows on a cabinet whether there is current
};

struct TcFlicker {
    std::vector<Vec2> keys; // seconds, value
    float length = 1.0f;
};

struct TcPlacedEffect {
    std::string name;
    Mat4 transform = Mat4::identity();
    int32_t logic = -1;     // node of LoadedLevel::tc_logic that starts and stops it, -1 = always there
};

// What a match lays over the look of the place: a hit, little health, a night sight, the picture of a drone, blood on the
// lens, blur under fire. Names and numbers come from the soldier's and the gadgets' own documents.
struct TcScreenLook {
    enum Id : uint32_t { Hit = 0u, HitAtNight, Critical, Night, Remote, RemoteHurt, RemoteLost, Outside, RoundOver, Count };
    TcEnvironment environments[Count];                 // no parts = the install has no such thing
    std::vector<Vec2> hit_keys, hit_at_night_keys;      // seconds, strength
    float critical_health = 0.0f;                       // share of full health at which the picture starts to fade
    float remote_hurt = 0.0f, remote_lost = 0.0f;       // strength of the picture of a drone that is hit or gone
    float remote_hurt_seconds = 0.0f;

    TextureData blood;                                  // four sorts of drops, one in each channel
    TextureData blood_rim;
    float blood_width = 0.0f;                           // of the frame, 1 = up to the middle of the screen; 0 = no blood
    float blood_outer = 1.0f, blood_inner = 0.0f;       // how dense it is at both edges of the frame
    float blood_seconds = 4.0f;                         // until it has run off
    float blood_from = 0.0f, blood_full = 1.0f;         // share of full health lost at once
    float blood_stays_below = 0.0f, blood_ends_above = 0.0f; // share of full health

    std::vector<uint8_t> noise;                         // for film grain, one byte per texel
    uint32_t noise_size = 0u;
    float noise_mean = 0.5f;

    float blur = 0.0f, blur_size = 0.0f;                // of the edges under fire
    float motion_blur = 0.0f;                           // as set when nobody has touched the options
    float fade_seconds = 0.0f;                          // from black to the picture after a spawn
};

struct TcCubeTexture {
    std::string name;
    uint32_t size = 0u, mips = 0u;
    TextureFormat format = TextureFormat::Unknown;
    std::vector<uint8_t> data; // face after face, each with all its mips
};

// Baked light: an atlas for the parts of the level that have their own light texture, and a light field for the rest
struct TcBakedLight {
    static constexpr uint32_t kSize = 1024u;
    uint32_t width = kSize, height = kSize; // of every slice; the light of a large level is wider
    uint32_t slices = 0u;
    std::vector<uint16_t> irradiance; // half RGBA per texel: light / pi in rgb, how much sky is seen in a
    bool direction_plain = false;     // the next one is RGBA8 instead of BC3
    std::vector<uint8_t> direction;   // BC3 per slice: main direction (TC axes z,y,x, times .5 + .5), in a what a plain surface sees of it

    struct Instance {
        float uv[4] = { 1.0f, 0.0f, 0.0f, 1.0f }; // u' = u*uv0 + v*uv2 + ofs0, v' = u*uv1 + v*uv3 + ofs1
        float ofs[2] = {};
        uint32_t slice = 0u;
        uint32_t pad = 0u; // the renderers' own: 1 + lamp of a lamp object, kWall + number of a breakable wall
    };
    static constexpr uint32_t kWall = 0x80000000u;
    std::vector<Instance> instances;
    std::vector<int32_t> placement; // per LoadedLevel::static_placements: index into instances, -1 = lit by the field

    // The ground in square tiles; their instances take world x,z as u,v
    Vec2 ground_min{};
    float ground_tile = 128.0f;
    uint32_t ground_w = 0u, ground_h = 0u;
    std::vector<int32_t> ground_tiles; // ground_w * ground_h indices into instances, -1 = none

    // Light field over the playable level: gradient x,y,z and mean of red, green, blue and sky as half RGBA volumes.
    // Light / pi on a surface = 0.8660 * mean + 1.1547 * dot(gradient, normal)
    Vec3 field_min{}, field_step{ 1.0f, 1.0f, 1.0f };
    uint32_t field_dim[3] = {};
    std::vector<uint16_t> field[4];

    bool valid() const { return slices > 0u && field_dim[0] > 0u; }
};

struct TcLookData {
    std::vector<TcEnvironment> environments; // ascending priority
    std::vector<TcEnvironmentArea> areas;    // environments without an area are always on
    std::vector<std::vector<uint8_t>> color_cubes; // 32^3 RGBA8, red along x, green along y, blue along z
    std::vector<TcCubeTexture> cubes;
    TextureData sky_panorama; // the clouds round the horizon, left to right a full turn
    TextureData sky_mask;     // where they cover the sky behind them
    TextureData sky_gradient; // whole sky without clouds, what the distance fades into; alpha = how far one sees in that direction
    TextureData cloud_shadow;
    TcBakedLight baked;
    std::vector<TcLamp> lamps;    // same order as LoadedLevel::static_lights
    static constexpr uint32_t kLampPictureW = 64u, kLampPictureH = 128u;
    std::vector<std::string> lamp_picture_names;
    std::vector<uint8_t> lamp_pictures;       // RGBA8, slice after slice; square roots of the light they let through
    std::vector<TcFlicker> flickers;
    std::vector<TcPlacedEffect> effects;
    TcScreenLook screen;
    static constexpr uint32_t kFlareSize = 256u;
    std::vector<uint8_t> flare_pictures;      // RGBA8, kFlareSize squared, slice after slice
    uint32_t flare_picture_count = 0u;
    std::vector<TcFlareLook> flare_looks;
    TcFlare torch, laser, glint;             // of the lights and scopes on the guns of others
};

} // namespace turncoat
