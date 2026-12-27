#pragma once
// The look of TC levels, shared by both renderers: blends the level's visual environments at the camera, keeps the lamps
// and the exposure, and holds the constants every look shader reads (see tc_look_hlsl.h).

#include "../core/tc_look_data.h"
#include "../core/types.h"
#include "tc_flares.h"
#include "tc_screen.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::render {

// Textures and buffers of the look: register t64 + slot in DX11, TcLookConstants::srv[slot] in DX12
enum TcLookSlot : uint32_t {
    kLookIrradiance = 0u, // Texture2DArray
    kLookDirection,       // Texture2DArray
    kLookField0,          // Texture3D, four of them
    kLookField1,
    kLookField2,
    kLookField3,
    kLookInstances,       // StructuredBuffer<TcBakedLight::Instance>
    kLookLamps,           // StructuredBuffer<TcLampGpu>
    kLookLampCells,       // StructuredBuffer<uint>
    kLookLampIndices,     // StructuredBuffer<uint>
    kLookSkyPanorama,     // Texture2D
    kLookSkyGradient,     // Texture2D
    kLookCloudShadow,     // Texture2D
    kLookCubeOutsideA,    // TextureCube
    kLookCubeOutsideB,
    kLookCubeInside,
    kLookColorCubeA,      // Texture3D
    kLookColorCubeB,
    kLookBlood,           // Texture2D
    kLookBloodRim,        // Texture2D
    kLookNoise,           // Texture2D
    kLookFlarePictures,   // Texture2DArray
    kLookColorCubeGlass,  // Texture3D
    kLookLampPictures,    // Texture2DArray
    kLookSkyMask,         // Texture2D
    kLookSlotCount
};
constexpr uint32_t kLookFirstRegister = 64u;
// TcLook::walls, StructuredBuffer<float4>
constexpr uint32_t kLookWallsRegister = 52u, kLookWallsSrv = 29u;

struct alignas(16) TcLookConstants {
    Vec4 on;               // x = 1 on TC levels, y = seconds, z = exposure, w = 1 / exposure
    Vec4 cam;              // camera position, w = frame number
    Vec4 sun_dir;          // towards the sun, w = strength of its highlights
    Vec4 sun_color;        // w = 0 where the environment has no sun
    Vec4 sky_light;        // where the sky is seen from above, w = strength of reflections outside
    Vec4 ground_light;     // the same from below, w = strength of reflections inside
    Vec4 fog;              // start, 1 / length; start, 1 / length of the coloured fog
    Vec4 fog_curve;
    Vec4 fog_color;        // w = haze that shows light shafts
    Vec4 fog_color_curve;
    Vec4 sky;              // brightness, turn of its pictures, how tightly the light gathers round the sun, its strength
    Vec4 sky_range;        // what the clouds' picture covers: from round the horizon, 1 / width, from above the horizon, 1 / height
    Vec4 sky_tint;         // what a chosen weather puts in the place of the sky's own colours, w = how much of it
    Vec4 daylight;         // rgb = what a chosen weather makes of the baked daylight, w = its fog
    Vec4 character_top;    // w = share of all other light that people lose
    Vec4 character_bottom; // w = how brightly warm bodies shine
    Vec4 character_up;     // w = how far below the horizon the sky still counts as sky, as a slope
    Vec4 field_min;
    Vec4 field_scale;      // 1 / (step * size)
    Vec4 field_texel;      // half a texel of the volume; w = 1: there are halls under the ground, where no sun gets
    Vec4 ground;           // min x, min z, 1 / tile, tiles across
    Vec4 grid_min;         // w = 1 / cell
    Vec4 grid_dim;         // cells x, y, z; number of lamps
    Vec4 cloud;            // coverage, exponent, 1 / size, tiles of ground down
    Vec4 cloud_move;       // offset x, z, how often the clouds' picture goes round the sky, 1 = the sky is closed by a storm
    Vec4 cube_mean;        // mean of the outside cubes A and B and the inside cube, share of B
    Vec4 tone;             // middle grey, bloom r, g, b
    Vec4 brightness;       // w = share of colour cube B
    Vec4 contrast;         // w = share of the picture that goes through the colour cubes
    Vec4 saturation;       // w = exponent of the finished picture, 0 = none (BRIGHTNESS)
    Vec4 vignette;         // scale x, y, exponent, opacity
    Vec4 vignette_color;   // w = aspect
    Vec4 ao;               // radius, contrast, exponent, 1 = none is wanted
    Vec4 grain;            // noise added to each colour, w = mean of the noise picture
    Vec4 grain_at;         // how often it fits into the screen, where it starts
    Vec4 blood;            // harm from ahead, the right, behind, the left
    Vec4 blood_frame;      // width, density at its outer and inner edge, 1 = there is some
    Vec4 edges;            // blur under fire and its size, share of a frame's movement that is blurred, darkness
    Vec4 reproject[4];     // (x, y, depth, 1) on the screen to x, y, w in the picture before; w of the last two: 1 / distance
    Vec4 flare_count;      // lights, pictures
    Vec4 screen;           // width, height, 1 / width, 1 / height
    // The glass of an infrared sight, which has a picture of its own
    Vec4 glass_right;      // direction from the eye to the place on the glass, 1 = at its edge; w = where its middle is
    Vec4 glass_up;
    Vec4 glass_ahead;      // w = 1 = there is such a glass
    Vec4 glass_on;         // exposure, how far it is switched on, spare, radius in half heights of the screen
    Vec4 glass_sun;        // what the sun, the sky and the ground give in its picture
    Vec4 glass_sky;
    Vec4 glass_ground;
    Vec4 glass_fog;
    Vec4 glass_fog_curve;
    Vec4 glass_fog_color;
    Vec4 glass_fog_color_curve;
    Vec4 glass_top;        // the only light on people there; w = 1 = warm bodies show
    Vec4 glass_bottom;
    Vec4 glass_tone;       // bloom r, g, b
    Vec4 glass_brightness;
    Vec4 glass_contrast;   // w = share of its colour cube
    Vec4 glass_saturation;
    Vec4 glass_vignette;
    Vec4 glass_vignette_color;
    Vec4 glass_grain;
    Vec4 glass_grain_at;
    Vec4 power_on;         // areas without their usual electric light: how many there are
    Vec4 power[3u * kMaxPowerAreas]; // three for each: middle x, z and half its size; low, high, sine and cosine of its turn;
                           // 1 / how softly it ends, what is left of the baked light, of everything that glows, of the light on people
    Vec4 flare_lights[TcFlares::kMaxLights];
    TcFlareGpu flares[TcFlares::kMaxPictures];
    int32_t ground_tiles[64];
    uint32_t srv[32];
};

struct TcLampGpu {
    float pos[3];
    float inv_radius_term; // 1 / (radius squared + falloff offset)
    float color[3];
    float falloff;
    float axis[3];
    float half_width;      // of a tube; turn of a picture around the axis
    float cone_cos;        // cosine at the edge, -2 = shines all around; tangents of the half angles of a picture
    float cone_scale;
    float glow;            // how bright it is compared to normal (flicker, shot out)
    uint32_t flags;        // 1 = highlights, 2 = behind coloured glass; from bit 8 on: 1 + slice of the picture it throws
};

// One texture of the look, ready to be made by either renderer
struct TcLookTexture {
    enum Kind : uint32_t { Flat, Array, Cube, Volume };
    Kind kind = Flat;
    uint32_t w = 0u, h = 0u, d = 1u, mips = 1u; // d = slices, or the depth of a volume
    uint32_t dxgi_format = 0u;
    struct Part { const uint8_t* data; uint32_t row_bytes; uint32_t rows; };
    std::vector<Part> parts;                    // slice after slice with all mips; a volume is one part of d * rows rows
};

// A tree or bush of a TC level (LoadedMesh::sways) in the wind: leans about its foot, 13 mm for every metre of its height.
// DX12 draws and traces it with this matrix, so its shadow goes along; ApplyFoliageWindSway does the same on DX11.
inline Mat4 LeanInWind(Mat4 world, float time_sec) {
    const float phase = time_sec * 1.05f + world.m[3][0] * 0.07f + world.m[3][2] * 0.09f;
    world.m[1][0] += 0.0132f * std::sin(phase);
    world.m[1][2] += 0.0132f * 0.75f * std::cos(phase * 0.85f);
    return world;
}

class TcLook {
public:
    void SetLevel(const LoadedLevel& level);
    // All textures of the level's look, and which of them (-1 = none) a slot shows in this frame
    std::vector<TcLookTexture> Textures() const;
    int32_t TextureOf(TcLookSlot slot) const;
    // False on other levels: the renderer keeps its own weather looks there
    bool HasData() const { return data_ != nullptr; }
    bool Active(const RenderFrameData& frame) const;
    const TcLookData& Data() const { return *data_; }

    // Everything the shaders need for this frame except TcLookConstants::srv
    void Update(const RenderFrameData& frame, uint32_t width, uint32_t height);
    // The exposure is measured on this share of the picture around its middle
    float MeterArea() const { return meter_area_; }
    // Mean brightness of an earlier picture as the renderer reads it back (0 = none yet)
    // ... and of what the glass of an infrared sight shows
    void SetMeasuredLuminance(float mean, float glass) { measured_ = mean; glass_measured_ = glass; }
    float MeasuredLuminance() const { return measured_; }

    TcLookConstants constants{};
    std::vector<TcLampGpu> lamps;                 // current colours, uploaded every frame
    std::vector<uint32_t> lamp_cells;              // first index | count << 24
    std::vector<uint32_t> lamp_indices;
    std::vector<TcBakedLight::Instance> instances;
    // Holes in breakable walls, for B3GraphWall. First a line for each wall: where its own lines start, how many holes it has,
    // how fast the stored distance to them grows.
    // Those of a wall with holes: which way its x, y and z axis point in TC's world, then a sphere for each hole
    std::vector<Vec4> walls;
    uint32_t walls_version = 0u;                   // changes whenever they do
    // For StaticPlacement i: 1 + index into instances, 0 = lit by the light field only
    uint32_t InstanceOf(size_t placement) const { return placement < instance_of_.size() ? instance_of_[placement] : 0u; }
    int32_t outside_cubes[2] = { -1, -1 };         // TcLookData::cubes in use, change with the environment
    int32_t inside_cube = -1;
    int32_t color_cubes[2] = { -1, -1 };
    const TcEnvironment& Current() const { return env_; }
    const TcScreen& Screen() const { return screen_; }
    // False while the view stands still, or nearly
    bool ViewMoves() const { return moved_ > 0.6f; }
    // MOTION BLUR AMOUNT, BRIGHTNESS and AMBIENT OCCLUSION of the options
    void SetPicture(const PictureOptions& options) { options_ = options; }
    // Baked light at a point, all directions together: light / pi, and how much of the sky is seen from there
    Vec3 FieldLight(const Vec3& p) const;
    float OpenSky(const Vec3& p) const;

private:
    struct Mix;
    void BuildLampGrid();
    void OpenWalls(const std::vector<PieceMaskState>& masks);
    void Blend(const Vec3& cam);
    static void Lay(TcEnvironment& d, Mix& mix, const TcEnvironment& s, float t, bool over);
    void Reproject(const RenderFrameData& frame, float dt);
    size_t FieldCell(const Vec3& p) const;
    void Power(const RenderFrameData& frame, float dt);

    std::shared_ptr<const TcLookData> data_;
    PictureOptions options_;
    std::vector<uint32_t> instance_of_;
    // Lamps go out when the object they belong to breaks, or is not there in this game mode
    struct LampOwner { uint32_t placement, lamp; uint64_t whole; float share; };
    std::vector<LampOwner> lamp_owners_;           // by placement
    std::vector<float> lamp_left_; // share of its light, 0 = out
    std::vector<const TcLamp*> lamp_now_; // itself, or what shines in its place since it was damaged
    struct Wall {
        uint32_t placement = 0u;
        float per_metre = 0.0f;                       // how fast the stored distance to the holes grows
        Vec4 axes[3];
        std::vector<std::pair<uint32_t, Vec4>> holes; // piece that leaves it, sphere
    };
    std::vector<Wall> walls_;                      // by placement
    uint32_t masks_seen_ = UINT32_MAX;             // the piece masks it was worked out from
    std::vector<float> cube_mean_;
    TcEnvironment env_{};
    TcEnvironment glass_env_{};                   // the same through an infrared sight
    int32_t glass_cube_ = -1;
    float below_horizon_ = 0.0f;
    float glass_cube_total_ = 0.0f, glass_exposure_ = 1.0f, glass_measured_ = 0.0f;
    uint32_t glass_frames_ = 0u;                   // since it went on
    TcScreen screen_;
    TcFlares flares_;
    float cube_share_ = 0.0f, color_share_ = 0.0f, color_total_ = 1.0f;
    std::vector<PowerSection> sections_;           // of the electricity, and what is left of the baked light in each of them
    std::vector<float> section_left_;
    float gone_ = 0.0f, night_ = 0.0f;             // how much of it is missing at the camera; how far the eyes have got used to that
    float exposure_ = 1.0f;
    float meter_area_ = 1.0f;
    float measured_ = 0.0f;
    Vec3 last_cam_{};
    Mat4 last_view_{}, last_proj_{};
    float moved_ = 0.0f; // pixels of blur at the edge of the picture, about
    bool fresh_ = true;
    uint32_t settle_ = 0u;
    uint32_t frame_ = 0u;
    std::chrono::steady_clock::time_point last_time_{};
};

} // namespace turncoat::render
