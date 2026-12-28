#include "carried_draws.h"
#include "dx11_renderer.h"
#include "dx11_tc_hlsl.h"
#include "tc_gun_hlsl.h"
#include "tc_people_hlsl.h"
#include "../core/refilled.h"
#include "../core/tc_graph_data.h"
#include "../core/load_clock.h"
#include "../core/stage_clock.h"
#include "dx11_tc_graphs.h"
#include "dx11_tc_ground.h"
#include "dx11_tc_look.h"
#include "dx11_tc_fx.h"
#include "dx11_tc_mirror.h"
#include "dx11_shaders.h"
#include "../core/load_progress.h"
#include "../core/user_paths.h"
#include "hud_renderer.h"
#include "last_places.h"
#include "palette_slices.h"
#include "picture_quality.h"
#include "soldier_mesh_gen.h"
#include "../core/tc_held_model.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace turncoat::render {

namespace {


constexpr uint32_t kShadowCascadeCount = 3;
constexpr uint32_t kMaxUndergrowthInstances = 100000;
constexpr uint32_t kMaxScorchDecals = 512;
constexpr uint32_t kMaxBulletDecals = 512;
constexpr uint32_t kMaxDebrisChunks = 1024;
constexpr uint32_t kMaxDynamicLights = 32;

enum class MeshPassMode {
    Shadow = 0,
    Opaque = 1,
    Translucent = 2,
    DecalOverlay = 3,
    Road = 4
};

struct alignas(16) FrameCBData {
    Mat4 view;
    Mat4 proj;
    Mat4 view_proj;
    Mat4 inv_view_proj;
    Mat4 inv_proj;
    Mat4 light_view_proj[kShadowCascadeCount];

    Vec4 cascade_splits;    // x=45, y=200, z=850, w=1/ShadowLevel::map_size
    Vec4 cam_pos_time;
    Vec4 cam_fwd_water;
    Vec4 sun_dir_intensity;
    Vec4 sun_color;
    Vec4 sky_top;           // w = shadows_enabled (1.0 / 0.0)
    Vec4 sky_horizon;       // w = terrain_world_x
    Vec4 fog_color_start;
    Vec4 fog_params;
    Vec4 screen_size;
    Vec4 ambient_weather;   // rgb = explicit weather ambient (linear), w = blend weight [0..1]
    Vec4 thermal_params;    // x = flir_mode (0/1/2), y = tv_missile_cam (0/1), z = weatherId, w = unused
    Vec4 cloud_params;      // x = cloudBottom (water_height+185), y = cloudTop (water_height+385), z = coverage, w = densityScale
    Vec4 cloud_style;       // rgb = cloudTint (linear), w = frameIndex
};

struct alignas(16) ObjectCBData {
    Mat4 world;
    Vec4 color_tint;
    Vec4 mat_params;    // x=roughness/atlasCols, y=metallic/atlasRows, z=alphaCutoff, w=flags
    Vec4 mat_pbr_extra; // x=materialClass (0..8), y=roughnessScale, z=metallicScale, w=normalMode (0=none, 1=3ch_gloss, 2=BC5, 3=BC1_noAlpha)
    Vec4 mat_tex_flags; // x=hasSpecTex (0/1), y=specIsBC4 (0/1), z=hasNormalTex (0/1), w=normalUsesUv1 (0/1)
    Vec4 mat_extra2;    // x=hasDetailTex (0/1), y=cutoutUsesDetailAlpha (0/1), z=skinMode (0/1/2), w=soldierMetaBase
    uint32_t skin_palette_offset = UINT32_MAX;
    uint32_t skin_bone_count = 0u;
    uint32_t skin_pad0 = 0u;
    uint32_t skin_pad1 = 0u;
};
static_assert(sizeof(ObjectCBData) == 160, "ObjectCBData must be 160 bytes");

struct alignas(16) ShadowCBData {
    Mat4 shadow_view_proj;
    Vec4 cascade_info;
};

struct alignas(16) DynamicLightsCBData {
    Vec4 pos_inv_rad[kMaxDynamicLights];   // xyz = world pos, w = invRadius
    Vec4 col_intensity[kMaxDynamicLights]; // rgb = linear color, w = intensity
    uint32_t light_count = 0;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
    float pad2 = 0.0f;
};
static_assert(sizeof(DynamicLightsCBData) == 1040, "DynamicLightsCBData must be 1040 bytes");

struct alignas(16) SsaoCBData {
    Mat4 proj;
    Mat4 inv_proj;
    Vec4 params0;      // xy = texelSize, z = radius, w = bias
    Vec4 params1;      // x = intensity, y = maxDist, zw = blurDir
    Vec4 sun_view_dir; // xyz = normalized view-space sun dir (toward sun), w = sscsStrength [0..1]
    Vec4 sscs_params;  // x = maxRayDist, y = thickness, z = maxCamDist, w = frameIndex
};
static_assert(sizeof(SsaoCBData) == 192, "SsaoCBData must be 192 bytes");

struct alignas(16) PostCBData {
    Vec4 params0;          // x=texelX, y=texelY, z=bloomThreshold, w=bloomIntensity
    Vec4 params1;          // x=exposure, y=vignette, z=dirX, w=dirY
    Vec4 sun_screen_pos;   // xy=sun UV [0..1], z=sun_visible_dot, w=shaft_strength
    Vec4 sun_shaft_col;    // rgb=linear sun shaft color, w=time_sec
    Vec4 sensor_params;    // x=flir_mode (0/1/2), y=tv_missile_cam (0/1), z=screen_h, w=heat_haze_strength [0..1]
    Vec4 injury_params;    // x=injury_pink_amount [0..1], y=injury_grey_desat [0..1], z=player_alive (0/1), w=ads_active (0/1)
    Vec4 shockwave_params; // xy=shockwave_screen_uv [0..1], z=shockwave_radius, w=shockwave_intensity [0..1]
    Vec4 cinema_params;    // x=sun_anamorphic_strength [0..1], y=golden_hour_warmth [0..1], z=aspect, w=unused
    std::array<Vec4, 8> sensor_colors;
    Vec4 screen_params;    // x = exponent of the finished picture, 0 = none (BRIGHTNESS of the options)
};
static_assert(sizeof(PostCBData) == 272, "PostCBData must be 272 bytes");

struct alignas(16) TaaCBData {
    Mat4 inv_view_proj_unjittered;
    Mat4 prev_view_proj;
    Vec4 params0; // xy = texelSize (1/W, 1/H), z = resetFlag, w = maxHistWeight
    Vec4 params1; // xy = screenSize (W, H), z = minHistWeight, w = unused
};
static_assert(sizeof(TaaCBData) == 160, "TaaCBData must be 160 bytes");

// 8-sample Halton(2, 3) sub-pixel jitter sequence in [0, 1)
static constexpr float kHalton23[8][2] = {
    {0.500000f, 0.333333f},
    {0.250000f, 0.666667f},
    {0.750000f, 0.111111f},
    {0.125000f, 0.444444f},
    {0.625000f, 0.777778f},
    {0.375000f, 0.222222f},
    {0.875000f, 0.555556f},
    {0.062500f, 0.888889f},
};

struct alignas(16) StaticInstanceGPU {
    Vec4 m0;
    Vec4 m1;
    Vec4 m2;
    Vec4 m3;
    Vec4 tint; // rgb = tint, w = metallic override (<0 = use objectCB)
};
static_assert(sizeof(StaticInstanceGPU) == 80, "StaticInstanceGPU must be 80 bytes");

struct TerrainVertex {
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
};

struct WaterVertex {
    Vec3 pos;
    Vec2 uv;
};

struct UndergrowthVertex {
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
};

std::string ToLowerStr(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool has_token_ci(const std::string& hay, const char* needle) {
    if (!needle || !*needle) return false;
    const size_t nlen = std::strlen(needle);
    if (hay.size() < nlen) return false;
    auto is_alpha = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        if (i > 0 && is_alpha(hay[i - 1])) continue;
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { ok = false; break; }
        }
        if (!ok) continue;
        const size_t end = i + nlen;
        if (end < hay.size() && is_alpha(hay[end])) {
            const char next_c = hay[end];
            const bool plural_s = (next_c == 's' || next_c == 'S') &&
                                  (end + 1 == hay.size() || !is_alpha(hay[end + 1]));
            if (!plural_s) continue;
        }
        return true;
    }
    return false;
}

bool ProbeTextureHasAlpha(const TextureData& td) {
    if (!td.valid()) return false;
    const size_t mip0_off = !td.mips.empty() ? static_cast<size_t>(td.mips[0].data_offset) : 0u;
    const size_t mip0_avail = (mip0_off < td.data.size()) ? (td.data.size() - mip0_off) : 0u;
    const uint8_t* mip0 = mip0_avail > 0u ? (td.data.data() + mip0_off) : nullptr;
    if (!mip0) return false;

    if (td.format == TextureFormat::RGBA8 || td.format == TextureFormat::RGBA8_SRGB || td.format == TextureFormat::BGRA8) {
        const size_t px_cnt = std::min<size_t>(static_cast<size_t>(td.width) * td.height, mip0_avail / 4u);
        const size_t step = std::max<size_t>(1u, px_cnt / 4096u);
        for (size_t i = 0; i < px_cnt; i += step) {
            if (mip0[i * 4u + 3u] < 250u) return true;
        }
    } else if (td.format == TextureFormat::BC1) {
        const size_t bx = std::max<size_t>(1u, (td.width + 3u) / 4u);
        const size_t by = std::max<size_t>(1u, (td.height + 3u) / 4u);
        const size_t blk_cnt = std::min<size_t>(bx * by, mip0_avail / 8u);
        const size_t step = std::max<size_t>(1u, blk_cnt / 2048u);
        for (size_t i = 0; i < blk_cnt; i += step) {
            const uint8_t* blk = mip0 + i * 8u;
            const uint16_t c0 = static_cast<uint16_t>(blk[0] | (blk[1] << 8));
            const uint16_t c1 = static_cast<uint16_t>(blk[2] | (blk[3] << 8));
            if (c0 <= c1) {
                const uint32_t bits = static_cast<uint32_t>(blk[4]) |
                                      (static_cast<uint32_t>(blk[5]) << 8) |
                                      (static_cast<uint32_t>(blk[6]) << 16) |
                                      (static_cast<uint32_t>(blk[7]) << 24);
                for (uint32_t k = 0; k < 16u; ++k) {
                    if (((bits >> (k * 2u)) & 3u) == 3u) return true;
                }
            }
        }
    } else if (td.format == TextureFormat::BC2) {
        const size_t bx = std::max<size_t>(1u, (td.width + 3u) / 4u);
        const size_t by = std::max<size_t>(1u, (td.height + 3u) / 4u);
        const size_t blk_cnt = std::min<size_t>(bx * by, mip0_avail / 16u);
        const size_t step = std::max<size_t>(1u, blk_cnt / 2048u);
        for (size_t i = 0; i < blk_cnt; i += step) {
            const uint8_t* blk = mip0 + i * 16u;
            for (uint32_t b = 0; b < 8u; ++b) {
                if ((blk[b] & 0x0Fu) < 0x0Fu || ((blk[b] >> 4) & 0x0Fu) < 0x0Fu) return true;
            }
        }
    } else if (td.format == TextureFormat::BC3) {
        const size_t bx = std::max<size_t>(1u, (td.width + 3u) / 4u);
        const size_t by = std::max<size_t>(1u, (td.height + 3u) / 4u);
        const size_t blk_cnt = std::min<size_t>(bx * by, mip0_avail / 16u);
        const size_t step = std::max<size_t>(1u, blk_cnt / 2048u);
        for (size_t i = 0; i < blk_cnt; i += step) {
            const uint8_t* blk = mip0 + i * 16u;
            if (blk[0] < 250u || blk[1] < 250u) return true;
        }
    }
    return false;
}

// M3 F6: Software BC1/BC3/RGBA8 mip0 decoder -> 256x256 RGBA8 slice for DX11 Soldier Camo Texture2DArray
void DecodeTextureToRgba8_256(const TextureData* td, const float fallback_rgb[3], std::vector<uint8_t>& out_rgba256) {
    constexpr uint32_t kDst = 256u;
    out_rgba256.resize(static_cast<size_t>(kDst) * kDst * 4u);
    auto fill_solid = [&]() {
        const uint8_t r = static_cast<uint8_t>(clamp_val(fallback_rgb[0] * 255.0f, 0.0f, 255.0f));
        const uint8_t g = static_cast<uint8_t>(clamp_val(fallback_rgb[1] * 255.0f, 0.0f, 255.0f));
        const uint8_t b = static_cast<uint8_t>(clamp_val(fallback_rgb[2] * 255.0f, 0.0f, 255.0f));
        for (size_t i = 0u; i < static_cast<size_t>(kDst) * kDst; ++i) {
            out_rgba256[i * 4u + 0u] = r;
            out_rgba256[i * 4u + 1u] = g;
            out_rgba256[i * 4u + 2u] = b;
            out_rgba256[i * 4u + 3u] = 255u;
        }
    };
    if (!td || !td->valid() || td->width == 0u || td->height == 0u) {
        fill_solid();
        return;
    }
    const size_t m0_off = (!td->mips.empty()) ? td->mips[0].data_offset : 0u;
    if (m0_off >= td->data.size()) { fill_solid(); return; }
    const uint8_t* src = td->data.data() + m0_off;
    const size_t avail = td->data.size() - m0_off;
    const uint32_t W = td->width;
    const uint32_t H = td->height;
    std::vector<uint8_t> full;

    if (td->format == TextureFormat::RGBA8 || td->format == TextureFormat::RGBA8_SRGB || td->format == TextureFormat::BGRA8) {
        const size_t need = static_cast<size_t>(W) * H * 4u;
        if (avail < need) { fill_solid(); return; }
        full.resize(need);
        const bool is_bgra = (td->format == TextureFormat::BGRA8);
        for (size_t i = 0u; i < static_cast<size_t>(W) * H; ++i) {
            full[i * 4u + 0u] = src[i * 4u + (is_bgra ? 2u : 0u)];
            full[i * 4u + 1u] = src[i * 4u + 1u];
            full[i * 4u + 2u] = src[i * 4u + (is_bgra ? 0u : 2u)];
            full[i * 4u + 3u] = src[i * 4u + 3u];
        }
    } else if (td->format == TextureFormat::BC1 || td->format == TextureFormat::BC3) {
        const size_t blk_bytes = (td->format == TextureFormat::BC1) ? 8u : 16u;
        const size_t col_off = (td->format == TextureFormat::BC1) ? 0u : 8u;
        const uint32_t bx = std::max(1u, (W + 3u) / 4u);
        const uint32_t by = std::max(1u, (H + 3u) / 4u);
        if (avail < static_cast<size_t>(bx) * by * blk_bytes) { fill_solid(); return; }
        full.resize(static_cast<size_t>(W) * H * 4u, 255u);
        auto rgb565 = [](uint16_t c, uint8_t out[3]) {
            const uint8_t r5 = static_cast<uint8_t>((c >> 11) & 31u);
            const uint8_t g6 = static_cast<uint8_t>((c >> 5) & 63u);
            const uint8_t b5 = static_cast<uint8_t>(c & 31u);
            out[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
            out[1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
            out[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
        };
        for (uint32_t y_blk = 0u; y_blk < by; ++y_blk) {
            for (uint32_t x_blk = 0u; x_blk < bx; ++x_blk) {
                const uint8_t* blk = src + (static_cast<size_t>(y_blk) * bx + x_blk) * blk_bytes + col_off;
                const uint16_t c0 = static_cast<uint16_t>(blk[0] | (blk[1] << 8));
                const uint16_t c1 = static_cast<uint16_t>(blk[2] | (blk[3] << 8));
                uint8_t pal[4][4]{};
                rgb565(c0, pal[0]); pal[0][3] = 255u;
                rgb565(c1, pal[1]); pal[1][3] = 255u;
                if (c0 > c1 || td->format == TextureFormat::BC3) {
                    for (int k = 0; k < 3; ++k) {
                        pal[2][k] = static_cast<uint8_t>((2 * pal[0][k] + pal[1][k] + 1) / 3);
                        pal[3][k] = static_cast<uint8_t>((pal[0][k] + 2 * pal[1][k] + 1) / 3);
                    }
                    pal[2][3] = 255u; pal[3][3] = 255u;
                } else {
                    for (int k = 0; k < 3; ++k) {
                        pal[2][k] = static_cast<uint8_t>((pal[0][k] + pal[1][k]) / 2);
                        pal[3][k] = 0u;
                    }
                    pal[2][3] = 255u; pal[3][3] = 0u;
                }
                const uint32_t bits = static_cast<uint32_t>(blk[4]) | (static_cast<uint32_t>(blk[5]) << 8) |
                                      (static_cast<uint32_t>(blk[6]) << 16) | (static_cast<uint32_t>(blk[7]) << 24);
                for (uint32_t py = 0u; py < 4u; ++py) {
                    const uint32_t dy = y_blk * 4u + py;
                    if (dy >= H) continue;
                    for (uint32_t px = 0u; px < 4u; ++px) {
                        const uint32_t dx = x_blk * 4u + px;
                        if (dx >= W) continue;
                        const uint32_t idx = (bits >> ((py * 4u + px) * 2u)) & 3u;
                        const size_t dst_p = (static_cast<size_t>(dy) * W + dx) * 4u;
                        full[dst_p + 0u] = pal[idx][0];
                        full[dst_p + 1u] = pal[idx][1];
                        full[dst_p + 2u] = pal[idx][2];
                        full[dst_p + 3u] = pal[idx][3];
                    }
                }
            }
        }
    } else {
        fill_solid();
        return;
    }

    for (uint32_t y = 0u; y < kDst; ++y) {
        const uint32_t sy = std::min(H - 1u, (y * H) / kDst);
        for (uint32_t x = 0u; x < kDst; ++x) {
            const uint32_t sx = std::min(W - 1u, (x * W) / kDst);
            const size_t sp = (static_cast<size_t>(sy) * W + sx) * 4u;
            const size_t dp = (static_cast<size_t>(y) * kDst + x) * 4u;
            out_rgba256[dp + 0u] = full[sp + 0u];
            out_rgba256[dp + 1u] = full[sp + 1u];
            out_rgba256[dp + 2u] = full[sp + 2u];
            out_rgba256[dp + 3u] = full[sp + 3u];
        }
    }
}

float TileableHash(int x, int y, int period) {
    int wx = ((x % period) + period) % period;
    int wy = ((y % period) + period) % period;
    uint32_t h = static_cast<uint32_t>(wx) * 374761393u + static_cast<uint32_t>(wy) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

float TileableValueNoise(float u, float v, int period) {
    float fx = u * static_cast<float>(period);
    float fy = v * static_cast<float>(period);
    int ix = static_cast<int>(std::floor(fx));
    int iy = static_cast<int>(std::floor(fy));
    float tx = fx - static_cast<float>(ix);
    float ty = fy - static_cast<float>(iy);
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    float a = TileableHash(ix, iy, period);
    float b = TileableHash(ix + 1, iy, period);
    float c = TileableHash(ix, iy + 1, period);
    float d = TileableHash(ix + 1, iy + 1, period);
    return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
}

// Crisp seamless 256x256 procedural multi-frequency terrain detail texture fallback
std::vector<uint8_t> BuildProceduralTerrainDetailRGBA8(uint32_t size) {
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 255);
    const float inv = 1.0f / static_cast<float>(size);
    for (uint32_t y = 0; y < size; ++y) {
        float v = static_cast<float>(y) * inv;
        for (uint32_t x = 0; x < size; ++x) {
            float u = static_cast<float>(x) * inv;
            float n1 = TileableValueNoise(u, v, 8);
            float n2 = TileableValueNoise(u, v, 16);
            float n3 = TileableValueNoise(u, v, 32);
            float n4 = TileableValueNoise(u, v, 64);
            float fbm = n1 * 0.40f + n2 * 0.30f + n3 * 0.18f + n4 * 0.12f;

            // Directional grit & micro-pebble contrast
            float gx = (TileableValueNoise(u + inv * 2.0f, v, 32) - TileableValueNoise(u - inv * 2.0f, v, 32)) * 0.5f + 0.5f;
            float gy = (TileableValueNoise(u, v + inv * 2.0f, 32) - TileableValueNoise(u, v - inv * 2.0f, 32)) * 0.5f + 0.5f;
            float luma = clamp_val(0.28f + fbm * 0.52f + (n4 - 0.5f) * 0.25f, 0.08f, 0.96f);

            size_t idx = (static_cast<size_t>(y) * size + x) * 4;
            rgba[idx + 0] = static_cast<uint8_t>(clamp_val(lerp(luma, gx, 0.35f), 0.0f, 1.0f) * 255.0f);
            rgba[idx + 1] = static_cast<uint8_t>(clamp_val(lerp(luma, gy, 0.35f), 0.0f, 1.0f) * 255.0f);
            rgba[idx + 2] = static_cast<uint8_t>(luma * 255.0f);
            rgba[idx + 3] = 255;
        }
    }
    return rgba;
}

// Rich 512x512 2x2 (4-tile) procedural tropical grass, fern & coastal scrub atlas fallback
std::vector<uint8_t> BuildProceduralUndergrowthAtlasRGBA8(uint32_t size) {
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 0);
    const uint32_t half = size / 2;

    auto paint_blade = [&](uint32_t tx, uint32_t ty, float x0, float y0, float x1, float y1,
                           float bend, float w_base, float w_tip, Vec3 col_base, Vec3 col_tip) {
        const int steps = 48;
        for (int s = 0; s <= steps; ++s) {
            float t = static_cast<float>(s) / static_cast<float>(steps);
            float cx = lerp(x0, x1, t) + bend * t * t;
            float cy = lerp(y0, y1, t);
            float hw = lerp(w_base, w_tip, t);
            Vec3 col = lerp(col_base, col_tip, t);

            int min_px = std::max(0, static_cast<int>((cx - hw) * half));
            int max_px = std::min(static_cast<int>(half) - 1, static_cast<int>((cx + hw) * half));
            int min_py = std::max(0, static_cast<int>((cy - 0.015f) * half));
            int max_py = std::min(static_cast<int>(half) - 1, static_cast<int>((cy + 0.015f) * half));
            for (int py = min_py; py <= max_py; ++py) {
                for (int px = min_px; px <= max_px; ++px) {
                    float dx = (static_cast<float>(px) + 0.5f) / static_cast<float>(half) - cx;
                    float edge = 1.0f - clamp_val(std::abs(dx) / std::max(0.002f, hw), 0.0f, 1.0f);
                    float a = clamp_val(edge * 2.4f, 0.0f, 1.0f);
                    if (a < 0.1f) continue;
                    // Subtle center vein highlight
                    float vein = 0.88f + 0.24f * (1.0f - std::abs(dx) / std::max(0.002f, hw));
                    uint32_t gx = tx * half + static_cast<uint32_t>(px);
                    uint32_t gy = ty * half + static_cast<uint32_t>(py);
                    size_t idx = (static_cast<size_t>(gy) * size + gx) * 4;
                    uint8_t ua = static_cast<uint8_t>(a * 255.0f);
                    if (ua >= rgba[idx + 3]) {
                        rgba[idx + 0] = static_cast<uint8_t>(clamp_val(col.x * vein, 0.0f, 1.0f) * 255.0f);
                        rgba[idx + 1] = static_cast<uint8_t>(clamp_val(col.y * vein, 0.0f, 1.0f) * 255.0f);
                        rgba[idx + 2] = static_cast<uint8_t>(clamp_val(col.z * vein, 0.0f, 1.0f) * 255.0f);
                        rgba[idx + 3] = ua;
                    }
                }
            }
        }
    };

    // Tile (0,0): Lush green tropical island grass cluster (18 varied curving blades)
    for (int i = 0; i < 18; ++i) {
        float f = static_cast<float>(i) / 17.0f;
        float bx = 0.12f + f * 0.76f;
        float h = 0.58f + 0.34f * std::sin(static_cast<float>(i) * 2.3f);
        float bend = (f - 0.5f) * 0.32f + 0.06f * std::cos(static_cast<float>(i) * 3.1f);
        paint_blade(0, 0, bx, 0.99f, bx + bend * 0.4f, 1.0f - h, bend, 0.030f, 0.004f,
                    {0.14f, 0.28f, 0.09f}, {0.38f, 0.58f, 0.18f});
    }

    // Tile (1,0): Broad tropical palm fern (central stem + left/right serrated fronds!)
    for (int stem = 0; stem < 5; ++stem) {
        float sf = (static_cast<float>(stem) - 2.0f) * 0.16f;
        float sx0 = 0.50f + sf * 0.35f;
        float sx1 = 0.50f + sf * 1.65f;
        float sy1 = 0.12f + std::abs(sf) * 0.45f;
        paint_blade(1, 0, sx0, 0.99f, sx1, sy1, sf * 0.55f, 0.018f, 0.006f,
                    {0.12f, 0.26f, 0.08f}, {0.26f, 0.48f, 0.14f});
        // Leaflets along each fern stem
        for (int lf = 2; lf <= 9; ++lf) {
            float lt = static_cast<float>(lf) / 10.0f;
            float lx = lerp(sx0, sx1, lt) + sf * 0.55f * lt * lt;
            float ly = lerp(0.99f, sy1, lt);
            float reach = (1.0f - lt * 0.55f) * 0.16f;
            paint_blade(1, 0, lx, ly, lx - reach, ly - reach * 0.45f, -0.02f, 0.016f, 0.003f,
                        {0.16f, 0.34f, 0.10f}, {0.36f, 0.56f, 0.17f});
            paint_blade(1, 0, lx, ly, lx + reach, ly - reach * 0.45f, 0.02f, 0.016f, 0.003f,
                        {0.16f, 0.34f, 0.10f}, {0.36f, 0.56f, 0.17f});
        }
    }

    // Tile (0,1): Golden-olive coastal beach dune grass
    for (int i = 0; i < 16; ++i) {
        float f = static_cast<float>(i) / 15.0f;
        float bx = 0.14f + f * 0.72f;
        float h = 0.52f + 0.36f * std::abs(std::cos(static_cast<float>(i) * 1.9f));
        float bend = (f - 0.5f) * 0.38f;
        paint_blade(0, 1, bx, 0.99f, bx + bend * 0.35f, 1.0f - h, bend, 0.025f, 0.003f,
                    {0.26f, 0.28f, 0.12f}, {0.62f, 0.58f, 0.26f});
    }

    // Tile (1,1): Dense low scrub / tropical bush leaves
    for (int i = 0; i < 22; ++i) {
        float f = static_cast<float>(i) / 21.0f;
        float bx = 0.16f + f * 0.68f;
        float h = 0.38f + 0.38f * std::sin(f * kPi);
        float bend = (f - 0.5f) * 0.42f;
        paint_blade(1, 1, bx, 0.99f, bx + bend * 0.5f, 1.0f - h, bend * 0.4f, 0.042f, 0.012f,
                    {0.12f, 0.22f, 0.08f}, {0.30f, 0.44f, 0.15f});
    }

    return rgba;
}

// Exact 4x4 matrix inversion for sky dome ray reconstruction (row-major)
Mat4 InvertMat4(const Mat4& mat) {
    const float* m = &mat.m[0][0];
    float inv[16];

    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];

    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];

    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];

    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];

    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::abs(det) < 1e-12f) return Mat4::identity();
    float inv_det = 1.0f / det;
    Mat4 out;
    float* dst = &out.m[0][0];
    for (int i = 0; i < 16; ++i) dst[i] = inv[i] * inv_det;
    return out;
}

// Puts an object somewhere else; what its fourth column holds stays (see SetPieceMask)
void SetPlace(StaticInstanceGPU& g, const Mat4& m) {
    g.m0 = {m.m[0][0], m.m[0][1], m.m[0][2], g.m0.w};
    g.m1 = {m.m[1][0], m.m[1][1], m.m[1][2], g.m1.w};
    g.m2 = {m.m[2][0], m.m[2][1], m.m[2][2], g.m2.w};
    g.m3 = {m.m[3][0], m.m[3][1], m.m[3][2], g.m3.w};
}

StaticInstanceGPU MakeStaticInstance(const Mat4& m, const Vec4& tint) {
    StaticInstanceGPU g;
    g.m0 = {m.m[0][0], m.m[0][1], m.m[0][2], m.m[0][3]};
    g.m1 = {m.m[1][0], m.m[1][1], m.m[1][2], m.m[1][3]};
    g.m2 = {m.m[2][0], m.m[2][1], m.m[2][2], m.m[2][3]};
    g.m3 = {m.m[3][0], m.m[3][1], m.m[3][2], m.m[3][3]};
    g.tint = tint;
    return g;
}

// The pieces an object has lost travel in the unused fourth column of its matrix (StaticPieceGone in the shader)
void SetPieceMask(StaticInstanceGPU& g, uint64_t hidden) {
    g.m0.w = static_cast<float>(hidden & 0x3FFFFFull);
    g.m1.w = static_cast<float>((hidden >> 22u) & 0x3FFFFFull);
    g.m2.w = static_cast<float>(hidden >> 44u);
}

StaticInstanceGPU HiddenInstance(const StaticInstanceGPU& base) {
    StaticInstanceGPU g = base;
    g.m0 = g.m1 = g.m2 = {0.0f, 0.0f, 0.0f, 0.0f};
    g.m3.y = -500.0f;
    return g;
}

// After an update the cache knows none of the shaders, and one after the other they take half a minute. So the renderer first
// goes through its list without compiling anything. If a shader is missing it goes through it again with stand-ins, just to
// note down what it needs, and then compiles all of that on every core (CompileAllShaders).
struct ShaderWants {
    struct Job { std::string source, entry, profile; };
    bool note = false;
    bool missed = false;
    std::vector<Job> jobs;
};
thread_local ShaderWants* t_shader_wants = nullptr;

// Something small that the device takes for a shader of this kind
bool StandInShader(const char* profile, ComPtr<ID3DBlob>& out) {
    const char* src = profile[0] == 'v' ? "float4 main() : SV_Position { return 0; }"
                    : profile[0] == 'p' ? "float4 main() : SV_Target { return 0; }"
                                        : "[numthreads(1, 1, 1)] void main() {}";
    return SUCCEEDED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, "main", profile, 0, 0, &out, nullptr));
}

bool CompileShader(
    const std::string& source,
    const char* entry,
    const char* profile,
    ComPtr<ID3DBlob>& out_blob,
    std::string* out_err)
{
    ComPtr<ID3DBlob> err_blob;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

    // The big shaders take seconds to compile, so the results are kept in the user's cache, named after everything that
    // goes into them. A DXBC file knows its own length, which gives away files that were not written completely
    uint64_t key[2] = { 14695981039346656037ull, 1099511628211ull ^ (static_cast<uint64_t>(D3D_COMPILER_VERSION) << 32 | flags) };
    const auto add = [&key](const char* p, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            key[0] = (key[0] ^ static_cast<uint8_t>(p[i])) * 1099511628211ull;
            key[1] = (key[1] + static_cast<uint8_t>(p[i])) * 0x9E3779B97F4A7C15ull ^ (key[1] >> 29);
        }
    };
    add(source.data(), source.size() + 1u);
    add(entry, std::strlen(entry) + 1u);
    add(profile, std::strlen(profile));
    char name[96];
    std::snprintf(name, sizeof(name), "%.40s_%016llx%016llx.cso", entry, static_cast<unsigned long long>(key[0]), static_cast<unsigned long long>(key[1]));
    const std::filesystem::path folder = UserCacheRoot() / "shaders_dx11";
    const std::filesystem::path file = folder / name;
    out_blob.Reset();
    if (SUCCEEDED(D3DReadFileToBlob(file.c_str(), &out_blob)) && out_blob->GetBufferSize() > 32u) {
        const uint8_t* b = static_cast<const uint8_t*>(out_blob->GetBufferPointer());
        uint32_t length = 0u;
        std::memcpy(&length, b + 24, 4);
        if (std::memcmp(b, "DXBC", 4) == 0 && length == out_blob->GetBufferSize()) return true;
    }
    out_blob.Reset();
    if (t_shader_wants) {
        if (!t_shader_wants->note) { t_shader_wants->missed = true; return false; }
        const bool known = std::any_of(t_shader_wants->jobs.begin(), t_shader_wants->jobs.end(), [&](const ShaderWants::Job& j) {
            return j.entry == entry && j.profile == profile && j.source == source;
        });
        if (!known) t_shader_wants->jobs.push_back({ source, entry, profile });
        return StandInShader(profile, out_blob);
    }

    HRESULT hr = D3DCompile(
        source.data(), source.size(),
        entry, nullptr, nullptr,
        entry, profile, flags, 0,
        &out_blob, &err_blob);
    if (FAILED(hr)) {
        if (out_err) {
            *out_err = std::string("HLSL compile failed (") + entry + "/" + profile + "): ";
            if (err_blob && err_blob->GetBufferPointer()) {
                *out_err += static_cast<const char*>(err_blob->GetBufferPointer());
            }
        }
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path part = folder / (std::string(name) + "." + std::to_string(GetCurrentProcessId()));
    if (SUCCEEDED(D3DWriteBlobToFile(out_blob.Get(), part.c_str(), TRUE))) {
        std::filesystem::rename(part, file, ec);
        if (ec) std::filesystem::remove(part, ec);
    }
    return true;
}

// Pure zero-dependency CRC32 & Adler32 for RFC-compliant uncompressed PNG writing
uint32_t Crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

void AppendBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendPngChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, uint32_t len) {
    AppendBE32(out, len);
    const size_t type_start = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0 && data) {
        out.insert(out.end(), data, data + len);
    }
    uint32_t crc = Crc32(out.data() + type_start, 4 + len);
    AppendBE32(out, crc);
}

bool WriteRgbPngFile(const std::string& path, uint32_t w, uint32_t h, const uint8_t* rgba, uint32_t row_pitch) {
    const size_t scanline = 1 + static_cast<size_t>(w) * 3;
    std::vector<uint8_t> raw(scanline * h);

    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = rgba + static_cast<size_t>(y) * row_pitch;
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * scanline;
        dst[0] = 0; // filter type 0 (None)
        dst += 1;
        for (uint32_t x = 0; x < w; ++x) {
            dst[x * 3 + 0] = row[x * 4 + 0];
            dst[x * 3 + 1] = row[x * 4 + 1];
            dst[x * 3 + 2] = row[x * 4 + 2];
        }
    }

    // Batch Adler-32 modulo every zlib NMAX (5552) bytes rather than 3x per pixel
    uint32_t s1 = 1, s2 = 0;
    for (size_t off = 0; off < raw.size(); ) {
        const size_t blk = std::min<size_t>(5552u, raw.size() - off);
        for (size_t i = 0; i < blk; ++i) {
            s1 += raw[off + i];
            s2 += s1;
        }
        s1 %= 65521u;
        s2 %= 65521u;
        off += blk;
    }

    // Wrap raw image data in zlib stored (uncompressed) DEFLATE blocks
    std::vector<uint8_t> zstream;
    zstream.reserve(raw.size() + (raw.size() / 65535 + 2) * 5 + 6);
    zstream.push_back(0x78); // CMF: deflate, 32K window
    zstream.push_back(0x01); // FLG: no dict, check bits

    size_t offset = 0;
    while (offset < raw.size()) {
        size_t chunk = std::min<size_t>(65535, raw.size() - offset);
        bool final_blk = (offset + chunk >= raw.size());
        zstream.push_back(final_blk ? 0x01 : 0x00);
        uint16_t len16 = static_cast<uint16_t>(chunk);
        uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zstream.push_back(static_cast<uint8_t>(len16 & 0xFF));
        zstream.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFF));
        zstream.push_back(static_cast<uint8_t>(nlen16 & 0xFF));
        zstream.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFF));
        zstream.insert(zstream.end(), raw.data() + offset, raw.data() + offset + chunk);
        offset += chunk;
    }
    AppendBE32(zstream, (s2 << 16) | s1);

    std::vector<uint8_t> png;
    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    png.insert(png.end(), kSig, kSig + 8);

    uint8_t ihdr[13];
    ihdr[0] = static_cast<uint8_t>((w >> 24) & 0xFF);
    ihdr[1] = static_cast<uint8_t>((w >> 16) & 0xFF);
    ihdr[2] = static_cast<uint8_t>((w >> 8) & 0xFF);
    ihdr[3] = static_cast<uint8_t>(w & 0xFF);
    ihdr[4] = static_cast<uint8_t>((h >> 24) & 0xFF);
    ihdr[5] = static_cast<uint8_t>((h >> 16) & 0xFF);
    ihdr[6] = static_cast<uint8_t>((h >> 8) & 0xFF);
    ihdr[7] = static_cast<uint8_t>(h & 0xFF);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 2; // color type: Truecolor RGB
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    AppendPngChunk(png, "IHDR", ihdr, 13);
    AppendPngChunk(png, "IDAT", zstream.data(), static_cast<uint32_t>(zstream.size()));
    AppendPngChunk(png, "IEND", nullptr, 0);

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return ofs.good();
}

LoadedMesh BuildFallbackFpWeaponMesh(KitId kit) {
    LoadedMesh m;
    m.name = std::string("fallback_fp_") + KitName(kit);
    m.is_procedural_fallback = true;

    auto add_part = [&](Vec3 center, Vec3 half_ext, Vec4 col_hint) {
        uint32_t idx_start = static_cast<uint32_t>(m.indices.size());
        detail::AppendBox(m.vertices, m.indices, center, half_ext, 0.0f);
        SubMesh sm;
        sm.index_offset = idx_start;
        sm.index_count = static_cast<uint32_t>(m.indices.size()) - idx_start;
        sm.diffuse_tex_id = -1;
        sm.base_color = col_hint;
        m.submeshes.push_back(sm);
    };

    auto add_optic_lens = [&](Vec3 center, float radius) {
        const uint32_t base_v = static_cast<uint32_t>(m.vertices.size());
        const uint32_t idx_start = static_cast<uint32_t>(m.indices.size());
        constexpr int kSegs = 16;
        m.vertices.push_back({center, {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}, {1.0f, 0.0f, 0.0f, 1.0f}});
        for (int i = 0; i <= kSegs; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(kSegs)) * kTwoPi;
            const float ca = std::cos(ang);
            const float sa = std::sin(ang);
            m.vertices.push_back({
                {center.x + ca * radius, center.y + sa * radius, center.z},
                {0.0f, 0.0f, -1.0f},
                {0.5f + ca * 0.5f, 0.5f - sa * 0.5f},
                {1.0f, 0.0f, 0.0f, 1.0f}
            });
        }
        for (int i = 0; i < kSegs; ++i) {
            m.indices.push_back(base_v);
            m.indices.push_back(base_v + 1u + static_cast<uint32_t>(i));
            m.indices.push_back(base_v + 2u + static_cast<uint32_t>(i));
        }
        SubMesh sm;
        sm.index_offset = idx_start;
        sm.index_count = static_cast<uint32_t>(m.indices.size()) - idx_start;
        sm.diffuse_tex_id = -1;
        sm.alpha_blend = true;
        sm.is_optic_glass = true;
        sm.double_sided = true;
        sm.base_color = {0.55f, 0.85f, 0.92f, 0.28f};
        sm.material_name = "fallback_optic_glass";
        m.submeshes.push_back(sm);
    };

    auto add_hollow_optic = [&](Vec3 center, Vec3 outer_half, float inner_hx, float inner_hy, Vec4 col_hint) {
        const float wx = std::max(0.002f, (outer_half.x - inner_hx) * 0.5f);
        const float wy = std::max(0.002f, (outer_half.y - inner_hy) * 0.5f);
        add_part({center.x, center.y + inner_hy + wy, center.z}, {outer_half.x, wy, outer_half.z}, col_hint);
        add_part({center.x, center.y - inner_hy - wy, center.z}, {outer_half.x, wy, outer_half.z}, col_hint);
        add_part({center.x - inner_hx - wx, center.y, center.z}, {wx, inner_hy, outer_half.z}, col_hint);
        add_part({center.x + inner_hx + wx, center.y, center.z}, {wx, inner_hy, outer_half.z}, col_hint);
    };

    const Vec4 dark_metal = {0.16f, 0.17f, 0.19f, 1.0f};
    const Vec4 gun_body   = {0.22f, 0.23f, 0.25f, 1.0f};
    const Vec4 polymer    = {0.13f, 0.14f, 0.15f, 1.0f};
    const Vec4 olive      = {0.24f, 0.30f, 0.20f, 1.0f};
    const Vec4 tan_col    = {0.48f, 0.41f, 0.30f, 1.0f};

    if (kit == KitId::AntiTank) {
        // Eryx / SMAW shoulder-fired AT launcher tube (+Z forward)
        add_part({0.0f, 0.0f, 0.05f}, {0.068f, 0.068f, 0.48f}, olive);
        add_part({0.0f, 0.0f, 0.54f}, {0.078f, 0.078f, 0.04f}, dark_metal); // front flare
        add_part({0.0f, 0.0f, -0.44f}, {0.076f, 0.076f, 0.04f}, dark_metal); // rear venturi
        add_hollow_optic({-0.06f, 0.058f, 0.12f}, {0.030f, 0.038f, 0.12f}, 0.018f, 0.018f, polymer); // hollow optic sight housing
        add_optic_lens({-0.06f, 0.058f, 0.00f}, 0.022f);                     // rear AR optic glass lens
        add_part({0.0f, -0.10f, 0.08f}, {0.025f, 0.07f, 0.03f}, polymer);    // pistol grip
    } else if (kit == KitId::Sniper) {
        // M95 .50 cal long-barrel bolt rifle + hollow scope housing
        add_part({0.0f, 0.0f, 0.02f}, {0.032f, 0.048f, 0.28f}, gun_body);    // receiver
        add_part({0.0f, 0.02f, 0.46f}, {0.016f, 0.016f, 0.28f}, dark_metal); // long barrel
        add_part({0.0f, 0.02f, 0.75f}, {0.028f, 0.022f, 0.04f}, dark_metal); // muzzle brake
        add_hollow_optic({0.0f, 0.09f, 0.05f}, {0.024f, 0.024f, 0.16f}, 0.015f, 0.015f, dark_metal); // hollow scope housing
        add_optic_lens({0.0f, 0.09f, -0.112f}, 0.020f);                      // scope ocular AR glass lens
        add_part({0.0f, -0.02f, -0.26f}, {0.028f, 0.055f, 0.12f}, tan_col);  // stock
        add_part({0.0f, -0.09f, 0.08f}, {0.022f, 0.06f, 0.055f}, dark_metal);// .50 mag
    } else if (kit == KitId::Support) {
        // M249 SAW LMG with box magazine & hollow optic rail
        add_part({0.0f, 0.0f, 0.04f}, {0.045f, 0.055f, 0.24f}, gun_body);    // wide receiver
        add_part({0.0f, 0.02f, 0.40f}, {0.020f, 0.020f, 0.20f}, dark_metal); // heavy barrel
        add_part({0.0f, -0.03f, 0.30f}, {0.038f, 0.030f, 0.14f}, polymer);   // handguard
        add_part({-0.02f, -0.10f, 0.08f}, {0.058f, 0.075f, 0.065f}, olive);  // 150-rd box mag
        add_hollow_optic({0.0f, 0.080f, 0.02f}, {0.022f, 0.022f, 0.12f}, 0.014f, 0.014f, dark_metal); // hollow top optic housing
        add_optic_lens({0.0f, 0.080f, -0.102f}, 0.016f);                     // optic glass lens
        add_part({0.0f, -0.02f, -0.24f}, {0.030f, 0.055f, 0.12f}, polymer);  // stock
    } else {
        // Assault & Medic: M4A1 / M16A2 carbine
        add_part({0.0f, 0.0f, 0.02f}, {0.028f, 0.044f, 0.20f}, gun_body);    // receiver
        add_part({0.0f, 0.015f, 0.24f}, {0.026f, 0.030f, 0.13f}, polymer);   // RIS handguard
        add_part({0.0f, 0.018f, 0.44f}, {0.013f, 0.013f, 0.14f}, dark_metal);// barrel
        if (kit == KitId::Medic) {
            // M16A2 open carry-handle iron sights (left/right rear sight ears + thin top arch + split/lowered front sight)
            add_part({-0.014f, 0.076f, 0.02f}, {0.004f, 0.018f, 0.10f}, dark_metal);
            add_part({ 0.014f, 0.076f, 0.02f}, {0.004f, 0.018f, 0.10f}, dark_metal);
            add_part({ 0.000f, 0.094f, 0.02f}, {0.018f, 0.0025f, 0.10f}, dark_metal);
            add_part({-0.010f, 0.068f, 0.36f}, {0.002f, 0.016f, 0.009f}, dark_metal); // left front sight ear
            add_part({ 0.010f, 0.068f, 0.36f}, {0.002f, 0.016f, 0.009f}, dark_metal); // right front sight ear
            add_part({ 0.000f, 0.050f, 0.36f}, {0.002f, 0.012f, 0.006f}, dark_metal); // low front post
        } else {
            add_hollow_optic({0.0f, 0.072f, 0.02f}, {0.021f, 0.022f, 0.11f}, 0.014f, 0.014f, dark_metal); // hollow Aimpoint optic housing
            add_optic_lens({0.0f, 0.072f, -0.092f}, 0.015f);                     // Aimpoint AR glass lens
            add_part({0.0f, 0.044f, 0.36f}, {0.008f, 0.012f, 0.012f}, dark_metal); // low gas-block front sight below optical bore
        }
        add_part({0.0f, -0.095f, 0.10f}, {0.016f, 0.075f, 0.036f}, dark_metal);// STANAG mag
        add_part({0.0f, -0.02f, -0.22f}, {0.024f, 0.048f, 0.11f}, (kit == KitId::Medic) ? olive : polymer);
    }

    for (const auto& v : m.vertices) m.bounds.expand(v.pos);
    return m;
}

LoadedMesh BuildMuzzleFlashStarMesh() {
    LoadedMesh m;
    m.name = "fp_muzzle_flash_star";
    auto add_quad = [&](const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3,
                        const Vec3& n, const Vec2& uv0, const Vec2& uv1, const Vec2& uv2, const Vec2& uv3) {
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        m.vertices.push_back({p0, n, uv0, {1, 0, 0, 1}});
        m.vertices.push_back({p1, n, uv1, {1, 0, 0, 1}});
        m.vertices.push_back({p2, n, uv2, {1, 0, 0, 1}});
        m.vertices.push_back({p3, n, uv3, {1, 0, 0, 1}});
        m.indices.push_back(base + 0); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
        m.indices.push_back(base + 0); m.indices.push_back(base + 2); m.indices.push_back(base + 3);
    };

    // 4 intersecting axial tapered flame-jet fins around +Z (uv.x in [0,1] across, uv.y in [0,1] bore->tip)
    const float z0 = -0.008f;
    const float z1 =  0.165f;
    const float w0 =  0.048f;
    const float w1 =  0.020f;
    for (int f = 0; f < 4; ++f) {
        const float ang = static_cast<float>(f) * (kPi * 0.25f);
        const float cx = std::cos(ang);
        const float sy = std::sin(ang);
        const Vec3 n{-sy, cx, 0.0f};
        add_quad(
            {-cx * w0, -sy * w0, z0},
            { cx * w0,  sy * w0, z0},
            { cx * w1,  sy * w1, z1},
            {-cx * w1, -sy * w1, z1},
            n, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f});
    }

    // Radial 6-lobe flash-hider star plane perpendicular to barrel (uv.x in [2,3] flags radial star!)
    const float r = 0.088f;
    const float z_star = 0.016f;
    add_quad(
        {-r, -r, z_star},
        { r, -r, z_star},
        { r,  r, z_star},
        {-r,  r, z_star},
        {0.0f, 0.0f, 1.0f}, {2.0f, 0.0f}, {3.0f, 0.0f}, {3.0f, 1.0f}, {2.0f, 1.0f});

    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(m.indices.size());
    sm.diffuse_tex_id = -1;
    sm.double_sided = true;
    sm.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    m.submeshes.push_back(sm);
    return m;
}

// Sprint 10: Procedural military olive-drab parachute canopy + 8 suspension lines fallback
// (used only if LoadedLevel::parachute_mesh_id is unavailable; sits +2.35m..+4.20m above feet)
LoadedMesh BuildFallbackParachuteMesh() {
    LoadedMesh m;
    m.name = "fallback_parachute_canopy";

    // Submesh 0: Curved 16-gore olive-drab military dome canopy (+2.45m skirt .. +4.20m apex)
    constexpr int kSegs = 16;
    constexpr int kRings = 5;
    constexpr float kRadius = 3.05f;
    constexpr float kSkirtY = 2.45f;
    constexpr float kDomeH = 1.75f;

    const uint32_t canopy_idx_start = 0;
    for (int r = 0; r <= kRings; ++r) {
        const float v_frac = static_cast<float>(r) / static_cast<float>(kRings); // 0=apex, 1=skirt
        const float theta = v_frac * (kHalfPi * 0.96f);
        const float ring_r = std::sin(theta) * kRadius;
        const float ring_y = kSkirtY + std::cos(theta) * kDomeH;
        for (int s = 0; s <= kSegs; ++s) {
            const float u_frac = static_cast<float>(s) / static_cast<float>(kSegs);
            const float phi = u_frac * kTwoPi;
            // Subtle ribbed gore puffing between suspension seams
            const float gore_puff = 1.0f + 0.032f * std::abs(std::sin(phi * 8.0f)) * std::sin(v_frac * kPi);
            const float px = std::cos(phi) * ring_r * gore_puff;
            const float pz = std::sin(phi) * ring_r * gore_puff;
            Vec3 n = normalize({std::cos(phi) * std::sin(theta), std::cos(theta), std::sin(phi) * std::sin(theta)});
            MeshVertex mv;
            mv.pos = {px, ring_y, pz};
            mv.normal = n;
            mv.uv = {u_frac * 2.0f, v_frac};
            mv.tangent = {-std::sin(phi), 0.0f, std::cos(phi), 1.0f};
            m.vertices.push_back(mv);
        }
    }
    const uint32_t stride = static_cast<uint32_t>(kSegs + 1);
    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSegs; ++s) {
            const uint32_t i0 = static_cast<uint32_t>(r) * stride + static_cast<uint32_t>(s);
            const uint32_t i1 = i0 + 1;
            const uint32_t i2 = i0 + stride;
            const uint32_t i3 = i2 + 1;
            m.indices.push_back(i0);
            m.indices.push_back(i2);
            m.indices.push_back(i1);
            m.indices.push_back(i1);
            m.indices.push_back(i2);
            m.indices.push_back(i3);
        }
    }

    SubMesh canopy_sm;
    canopy_sm.index_offset = canopy_idx_start;
    canopy_sm.index_count = static_cast<uint32_t>(m.indices.size()) - canopy_idx_start;
    canopy_sm.diffuse_tex_id = -1;
    canopy_sm.double_sided = true;
    canopy_sm.base_color = {0.31f, 0.36f, 0.23f, 1.0f}; // Olive-drab US military canopy
    m.submeshes.push_back(canopy_sm);

    // Submesh 1: 8 taut dark-khaki suspension shroud lines from skirt down to shoulder risers (+1.45m)
    const uint32_t line_idx_start = static_cast<uint32_t>(m.indices.size());
    constexpr int kLines = 8;
    for (int i = 0; i < kLines; ++i) {
        const float phi = (static_cast<float>(i) / static_cast<float>(kLines)) * kTwoPi;
        const Vec3 top = {std::cos(phi) * (kRadius * 0.96f), kSkirtY + 0.08f, std::sin(phi) * (kRadius * 0.96f)};
        const Vec3 bot = {(std::cos(phi) >= 0.0f ? 0.22f : -0.22f), 1.45f, (std::sin(phi) >= 0.0f ? 0.10f : -0.10f)};
        const Vec3 dir = normalize(top - bot);
        const Vec3 side = normalize(cross(dir, Vec3{0.0f, 0.0f, 1.0f}), Vec3{1.0f, 0.0f, 0.0f}) * 0.018f;
        const Vec3 perp = normalize(cross(dir, side)) * 0.018f;

        auto add_ribbon = [&](const Vec3& off) {
            const uint32_t b = static_cast<uint32_t>(m.vertices.size());
            const Vec3 rn = normalize(cross(dir, off));
            MeshVertex v0{bot - off, rn, {0, 0}, {1, 0, 0, 1}};
            MeshVertex v1{bot + off, rn, {1, 0}, {1, 0, 0, 1}};
            MeshVertex v2{top + off, rn, {1, 1}, {1, 0, 0, 1}};
            MeshVertex v3{top - off, rn, {0, 1}, {1, 0, 0, 1}};
            m.vertices.push_back(v0);
            m.vertices.push_back(v1);
            m.vertices.push_back(v2);
            m.vertices.push_back(v3);
            m.indices.push_back(b + 0); m.indices.push_back(b + 1); m.indices.push_back(b + 2);
            m.indices.push_back(b + 0); m.indices.push_back(b + 2); m.indices.push_back(b + 3);
        };
        add_ribbon(side);
        add_ribbon(perp);
    }

    SubMesh lines_sm;
    lines_sm.index_offset = line_idx_start;
    lines_sm.index_count = static_cast<uint32_t>(m.indices.size()) - line_idx_start;
    lines_sm.diffuse_tex_id = -1;
    lines_sm.double_sided = true;
    lines_sm.base_color = {0.20f, 0.21f, 0.17f, 1.0f};
    m.submeshes.push_back(lines_sm);

    for (const auto& v : m.vertices) m.bounds.expand(v.pos);
    return m;
}

// Sprint 31: Jagged, multi-faceted 3D irregular concrete/rock rubble chunk mesh (36 faceted vertices, 12 beveled faces)
// Asymmetric broken-slab geometry with beveled cleave planes & per-face flat normals so tumbling rubble looks
// like shattered concrete slabs, half-bricks & bent shrapnel shards (NOT smooth spheres or plain cubes!).
LoadedMesh BuildRubbleChunkMesh() {
    LoadedMesh m;
    m.name = "sprint31_rubble_chunk";
    m.vertices.reserve(36);
    m.indices.reserve(36);

    // 8 asymmetric jagged fracture corners (top 4 uneven cleaved slab corners, bottom 4 flared/beveled corners)
    const Vec3 p[8] = {
        {-0.48f,  0.34f, -0.30f}, // 0: top-front-left (raised fracture crest)
        { 0.42f,  0.24f, -0.38f}, // 1: top-front-right (chipped bevel)
        { 0.54f,  0.38f,  0.22f}, // 2: top-back-right (jagged peak)
        {-0.26f,  0.20f,  0.44f}, // 3: top-back-left (sloped cleave)
        {-0.56f, -0.28f, -0.18f}, // 4: bot-front-left (flared jagged edge)
        { 0.34f, -0.38f, -0.46f}, // 5: bot-front-right (deep wedge)
        { 0.46f, -0.22f,  0.38f}, // 6: bot-back-right (sheared lip)
        {-0.40f, -0.34f,  0.32f}, // 7: bot-back-left (uneven base)
    };

    auto add_tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
        Vec3 a = p[ia];
        Vec3 b = p[ib];
        Vec3 c = p[ic];
        Vec3 n = cross(b - a, c - a);
        const Vec3 centroid = (a + b + c) * (1.0f / 3.0f);
        if (dot(n, centroid) < 0.0f) {
            std::swap(b, c);
            n = -n;
        }
        n = normalize(n, {0.0f, 1.0f, 0.0f});

        // Compute planar UVs from dominant face axes so procedural micro-detail has clean gradients
        const Vec3 an = {std::abs(n.x), std::abs(n.y), std::abs(n.z)};
        auto proj_uv = [&](const Vec3& v) -> Vec2 {
            if (an.y >= an.x && an.y >= an.z) return {v.x + 0.5f, v.z + 0.5f};
            if (an.x >= an.z) return {v.z + 0.5f, v.y + 0.5f};
            return {v.x + 0.5f, v.y + 0.5f};
        };
        const Vec3 tang = normalize(b - a, {1.0f, 0.0f, 0.0f});
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        m.vertices.push_back({a, n, proj_uv(a), {tang.x, tang.y, tang.z, 1.0f}});
        m.vertices.push_back({b, n, proj_uv(b), {tang.x, tang.y, tang.z, 1.0f}});
        m.vertices.push_back({c, n, proj_uv(c), {tang.x, tang.y, tang.z, 1.0f}});
        m.indices.push_back(base + 0u);
        m.indices.push_back(base + 1u);
        m.indices.push_back(base + 2u);
    };

    // 12 watertight jagged faceted triangles (top cap, bottom cap, 4 sheared sides split diagonally)
    add_tri(0, 3, 2); add_tri(0, 2, 1); // Top cleaved concrete faces
    add_tri(4, 5, 6); add_tri(4, 6, 7); // Bottom chipped faces
    add_tri(4, 0, 1); add_tri(4, 1, 5); // Front beveled fracture faces
    add_tri(5, 1, 2); add_tri(5, 2, 6); // Right beveled fracture faces
    add_tri(6, 2, 3); add_tri(6, 3, 7); // Back beveled fracture faces
    add_tri(7, 3, 0); add_tri(7, 0, 4); // Left beveled fracture faces

    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(m.indices.size());
    sm.diffuse_tex_id = -1;
    sm.normal_tex_id = -1;
    sm.double_sided = false;
    sm.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    m.submeshes.push_back(sm);

    for (const auto& v : m.vertices) m.bounds.expand(v.pos);
    return m;
}

// 3D Rush M-COM Station Chassis (~0.55m W x 1.35m H x 0.45m D tactical comms terminal, grounded at y=0)
LoadedMesh BuildRushMcomChassisMesh() {
    LoadedMesh m;
    m.name = "rush_mcom_chassis";
    m.is_procedural_fallback = true;

    // Submesh 0: Dark gunmetal steel baseplate, protective roll-bars, cooling vents & dual whip antennas
    const uint32_t sm0_start = static_cast<uint32_t>(m.indices.size());
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.03f, 0.0f }, { 0.275f, 0.03f, 0.225f }, 0.0f);   // Heavy baseplate (0.55 x 0.06 x 0.45)
    detail::AppendBox(m.vertices, m.indices, { -0.250f, 0.675f, 0.0f }, { 0.022f, 0.615f, 0.045f }, 0.0f); // Left roll bar
    detail::AppendBox(m.vertices, m.indices, {  0.250f, 0.675f, 0.0f }, { 0.022f, 0.615f, 0.045f }, 0.0f); // Right roll bar
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.29f, 0.0f }, { 0.265f, 0.030f, 0.195f }, 0.0f);     // Top protective cap
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.32f, 0.0f }, { 0.065f, 0.015f, 0.065f }, 0.0f);     // Strobe collar base
    detail::AppendOctaPrism(m.vertices, m.indices, { -0.17f, 1.31f, -0.13f }, 0.40f, 0.014f, 0.006f, 8, 0.0f); // Left whip antenna
    detail::AppendOctaPrism(m.vertices, m.indices, {  0.17f, 1.31f, -0.13f }, 0.34f, 0.012f, 0.006f, 8, 0.0f); // Right whip antenna
    SubMesh sm0;
    sm0.index_offset = sm0_start;
    sm0.index_count = static_cast<uint32_t>(m.indices.size()) - sm0_start;
    sm0.diffuse_tex_id = -1;
    sm0.material_class = MaterialClass::BareMetal;
    sm0.roughness_scale = 1.15f;
    sm0.metallic_scale = 0.62f;
    sm0.base_color = { 0.18f, 0.20f, 0.22f, 1.0f };
    m.submeshes.push_back(sm0);

    // Submesh 1: Tactical olive-slate armored server rack & upper transceiver console housing
    const uint32_t sm1_start = static_cast<uint32_t>(m.indices.size());
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.39f, 0.0f }, { 0.235f, 0.33f, 0.185f }, 0.0f);  // Lower battery/server rack
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.99f, 0.0f }, { 0.225f, 0.27f, 0.175f }, 0.0f);  // Upper terminal housing
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.72f, 0.0f }, { 0.245f, 0.035f, 0.200f }, 0.0f); // Mid armored bumper band
    SubMesh sm1;
    sm1.index_offset = sm1_start;
    sm1.index_count = static_cast<uint32_t>(m.indices.size()) - sm1_start;
    sm1.diffuse_tex_id = -1;
    sm1.material_class = MaterialClass::CarcMatte;
    sm1.roughness_scale = 0.95f;
    sm1.metallic_scale = 0.18f;
    sm1.base_color = { 0.28f, 0.32f, 0.24f, 1.0f };
    m.submeshes.push_back(sm1);

    // Submesh 2: High-visibility yellow-amber tactical hazard trim bar
    const uint32_t sm2_start = static_cast<uint32_t>(m.indices.size());
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.72f,  0.202f }, { 0.20f, 0.020f, 0.006f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.72f, -0.202f }, { 0.20f, 0.020f, 0.006f }, 0.0f);
    SubMesh sm2;
    sm2.index_offset = sm2_start;
    sm2.index_count = static_cast<uint32_t>(m.indices.size()) - sm2_start;
    sm2.diffuse_tex_id = -1;
    sm2.material_class = MaterialClass::CarcMatte;
    sm2.base_color = { 0.85f, 0.58f, 0.08f, 1.0f };
    m.submeshes.push_back(sm2);

    for (const auto& v : m.vertices) m.bounds.expand(v.pos);
    return m;
}

// 3D Rush M-COM Emissive Terminal Screens (front & back) + Top Strobe Beacon Dome
LoadedMesh BuildRushMcomBeaconMesh() {
    LoadedMesh m;
    m.name = "rush_mcom_beacon";
    m.is_procedural_fallback = true;
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.02f,  0.180f }, { 0.165f, 0.115f, 0.008f }, 0.0f); // Front LCD screen
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.02f, -0.180f }, { 0.165f, 0.115f, 0.008f }, 0.0f); // Rear LCD screen
    detail::AppendOctaPrism(m.vertices, m.indices, { 0.0f, 1.335f, 0.0f }, 0.085f, 0.052f, 0.042f, 8, 0.0f); // Top strobe dome
    SubMesh sm;
    sm.index_offset = 0;
    sm.index_count = static_cast<uint32_t>(m.indices.size());
    sm.diffuse_tex_id = -1;
    sm.double_sided = true;
    sm.base_color = { 1.0f, 1.0f, 1.0f, 1.0f };
    m.submeshes.push_back(sm);
    for (const auto& v : m.vertices) m.bounds.expand(v.pos);
    return m;
}

} // namespace

// ============================================================================
// Dx11Renderer::Impl
// ============================================================================
struct Dx11Renderer::Impl {
    struct GpuSubMesh {
        uint32_t index_offset = 0;
        uint32_t index_count = 0;
        int32_t diffuse_tex_id = -1;
        int32_t detail_tex_id = -1; // Sprint 46: TC2 StaticMesh BaseDetail (*_de.dds on UV1)
        int32_t normal_tex_id = -1;
        int32_t specular_tex_id = -1;
        int32_t mask_tex_id = -1;
        float camo_tile_factor = 0.0f;
        float roughness_scale = 1.0f;
        float metallic_scale = 0.0f;
        MaterialClass material_class = MaterialClass::Default;
        bool normal_uses_uv1 = false;
        bool alpha_test = false;
        bool is_rigid_cutout = false; // Sprint 33: fences/wires/ladders/railings stay rigid (never wind-swayed like palms!)
        bool double_sided = false;
        bool alpha_blend = false;
        bool is_rotor_blur = false;
        bool is_optic_glass = false;
        bool is_decal_overlay = false;
        bool cutout_uses_detail_alpha = false;
        bool normal_is_object_space = false;
        float glow = 0.0f; // lamps and signs of TC levels
        int32_t graph = -1; // material of a TC level (TcGraphData)
        int32_t paint = -1; // HeldGpu::paints
        int32_t wear = -1; // worn
        Vec4 base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    };

    struct GpuMeshLod {
        ComPtr<ID3D11Buffer> vb;
        ComPtr<ID3D11Buffer> skin_vb;
        ComPtr<ID3D11Buffer> graph_vb; // GraphVertexData
        ComPtr<ID3D11Buffer> ib;
        uint32_t index_count = 0;
        uint32_t vertex_count = 0;
        std::vector<GpuSubMesh> submeshes;
        bool has_skinning = false;
        bool has_translucent = false;
        bool valid() const { return vb && ib && index_count > 0 && !submeshes.empty(); }
    };

    struct GpuMesh {
        ComPtr<ID3D11Buffer> vb;
        ComPtr<ID3D11Buffer> skin_vb;
        ComPtr<ID3D11Buffer> graph_vb; // GraphVertexData
        ComPtr<ID3D11Buffer> ib;
        uint32_t index_count = 0;
        uint32_t vertex_count = 0;
        uint32_t nonzero_skin_vertex_count = 0;
        std::vector<GpuSubMesh> submeshes;
        std::array<GpuMeshLod, 3> extra_lods{}; // LOD1, LOD2, LOD3
        uint32_t lod_count = 1u;
        AABB bounds;
        bool sways = false; // LoadedMesh::sways
        bool clamp_lod0 = false;
        bool has_translucent = false;
        bool has_skinning = false;
        bool needs_palette_mirror_x = false;
        bool has_skin_post_xform = false;
        Mat4 skin_post_xform = Mat4::identity();
        Mat4 skin_inv_post_xform = Mat4::identity();
        bool valid() const { return vb && ib && index_count > 0 && !submeshes.empty(); }

        uint32_t MaxLodIndex() const {
            uint32_t m = 0u;
            for (uint32_t i = 0u; i < 3u; ++i) {
                if (extra_lods[i].valid()) m = i + 1u;
            }
            return m;
        }

        void GetLodViews(
            uint32_t lod_idx,
            ID3D11Buffer*& out_vb,
            ID3D11Buffer*& out_skin_vb,
            ID3D11Buffer*& out_ib,
            uint32_t& out_index_count,
            const std::vector<GpuSubMesh>*& out_submeshes,
            bool& out_has_skinning,
            bool& out_has_translucent) const
        {
            if (lod_idx > 0u && lod_idx <= 3u && extra_lods[lod_idx - 1u].valid()) {
                const auto& l = extra_lods[lod_idx - 1u];
                out_vb = l.vb.Get();
                out_skin_vb = l.skin_vb ? l.skin_vb.Get() : skin_vb.Get();
                out_ib = l.ib.Get();
                out_index_count = l.index_count;
                out_submeshes = &l.submeshes;
                out_has_skinning = l.has_skinning;
                out_has_translucent = l.has_translucent;
                return;
            }
            out_vb = vb.Get();
            out_skin_vb = skin_vb.Get();
            out_ib = ib.Get();
            out_index_count = index_count;
            out_submeshes = &submeshes;
            out_has_skinning = has_skinning;
            out_has_translucent = has_translucent;
        }
    };

    struct StaticCulledBatchDraw {
        int32_t mesh_id = -1;
        uint32_t lod_idx = 0u;
        uint32_t base_inst = 0u;
        uint32_t count = 0u;
        bool moving = false; // debris in flight: not part of the standing world (see Dx11TcFx::DrawMarks)
    };

    struct StaticBatch {
        int32_t mesh_id = -1;
        ComPtr<ID3D11Buffer> inst_vb;
        uint32_t instance_count = 0;
        // Sprint 16: CPU-side base & live instance arrays for O(1) dynamic building collapse/scorching
        std::vector<StaticInstanceGPU> base_instances;
        std::vector<StaticInstanceGPU> live_instances;
        std::vector<uint32_t> placement_indices;
    };

    struct PlacementBatchRef {
        uint32_t batch_idx = UINT32_MAX;
        uint32_t slot_idx = 0;
    };

    struct DynamicDrawItem {
        const GpuMesh* mesh = nullptr;
        uint32_t inst_index = 0;
        float rough = 0.5f;
        float metal = 0.2f;
        bool force_rotor_blur = false;
        bool force_double_sided = false;
        float opaque_flags = 0.0f; // 0=cold/standard, 4=hot active vehicle, 5=burning wreck/afterburner
        float damage_frac = 0.0f;  // Sprint 30: [0..1] progressive vehicle hull charring & molten embers
        bool suppress_rotor_blur = false;
        uint32_t palette_offset = UINT32_MAX;
        uint32_t bone_count = 0u;
        bool has_skinning = false;
        uint32_t lod_idx = 0u;
        bool frustum_visible = true;
    };

    HWND hwnd = nullptr;
    uint32_t width = 1280;
    uint32_t height = 720;
    bool allow_tearing = false;
    bool has_presented_frame = false;

    // Core D3D11 objects
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swapchain;
    ComPtr<ID3D11RenderTargetView> backbuffer_rtv;
    ComPtr<ID3D11Texture2D> last_frame_tex; // GPU copy before Flip-Discard Present for reliable screenshots

    // HDR Scene + Depth (R32_TYPELESS for SSAO readback!) + SSAO + Bloom Chain
    ComPtr<ID3D11Texture2D> hdr_tex;
    ComPtr<ID3D11RenderTargetView> hdr_rtv;
    ComPtr<ID3D11ShaderResourceView> hdr_srv;

    ComPtr<ID3D11Texture2D> depth_tex;
    ComPtr<ID3D11DepthStencilView> depth_dsv;
    ComPtr<ID3D11ShaderResourceView> depth_srv;

    // Sprint 15: Opaque Scene & Depth snapshots (for SSR + TAA), Half-Res 3D Volumetric Clouds, TAA Ping-Pong
    ComPtr<ID3D11Texture2D> opaque_scene_tex;
    ComPtr<ID3D11ShaderResourceView> opaque_scene_srv;
    ComPtr<ID3D11Texture2D> opaque_depth_tex;
    ComPtr<ID3D11ShaderResourceView> opaque_depth_srv;

    uint32_t cloud_w = 640;
    uint32_t cloud_h = 360;
    ComPtr<ID3D11Texture2D> cloud_tex;
    ComPtr<ID3D11RenderTargetView> cloud_rtv;
    ComPtr<ID3D11ShaderResourceView> cloud_srv;

    ComPtr<ID3D11Texture2D> taa_tex[2];
    ComPtr<ID3D11RenderTargetView> taa_rtv[2];
    ComPtr<ID3D11ShaderResourceView> taa_srv[2];

    uint64_t frame_index = 0;
    uint32_t taa_hist_idx = 0;
    bool taa_history_valid = false;
    Mat4 prev_view_proj = Mat4::identity();
    Vec3 prev_camera_pos = {0.0f, 0.0f, 0.0f};
    Vec3 prev_camera_fwd = {0.0f, 0.0f, 1.0f};
    WeatherPreset prev_weather = WeatherPreset::TropicalNoon;
    bool prev_horde_mood = false;

    uint32_t ssao_w = 640;
    uint32_t ssao_h = 360;
    ComPtr<ID3D11Texture2D> ssao_tex[2];
    ComPtr<ID3D11RenderTargetView> ssao_rtv[2];
    ComPtr<ID3D11ShaderResourceView> ssao_srv[2];

    uint32_t bloom_w = 640;
    uint32_t bloom_h = 360;
    ComPtr<ID3D11Texture2D> bloom_tex[2];
    ComPtr<ID3D11RenderTargetView> bloom_rtv[2];
    ComPtr<ID3D11ShaderResourceView> bloom_srv[2];

    // 3-Cascade 2048x2048x3 Directional Shadow Map Array (45m / 200m / 850m)
    ComPtr<ID3D11Texture2D> shadow_tex;
    ComPtr<ID3D11DepthStencilView> shadow_dsv[kShadowCascadeCount];
    ComPtr<ID3D11ShaderResourceView> shadow_srv;

    // Constant Buffers
    ComPtr<ID3D11Buffer> frame_cb;
    ComPtr<ID3D11Buffer> object_cb;
    ComPtr<ID3D11Buffer> shadow_cb;
    ComPtr<ID3D11Buffer> dynamic_lights_cb;
    ComPtr<ID3D11Buffer> ssao_cb;
    ComPtr<ID3D11Buffer> post_cb;
    ComPtr<ID3D11Buffer> taa_cb;

    // Shaders & Input Layouts
    ComPtr<ID3D11VertexShader> sky_vs;
    ComPtr<ID3D11PixelShader> sky_ps;

    ComPtr<ID3D11VertexShader> terrain_vs;
    ComPtr<ID3D11VertexShader> terrain_shadow_vs;
    ComPtr<ID3D11PixelShader> terrain_ps;
    ComPtr<ID3D11InputLayout> terrain_layout;

    ComPtr<ID3D11VertexShader> water_vs;
    ComPtr<ID3D11PixelShader> water_ps;
    ComPtr<ID3D11InputLayout> water_layout;

    ComPtr<ID3D11VertexShader> static_vs;
    ComPtr<ID3D11VertexShader> static_shadow_vs;
    ComPtr<ID3D11PixelShader> static_ps;
    ComPtr<ID3D11PixelShader> usual_static_ps, tc_thing_ps, usual_soldier_ps, tc_soldier_ps; // static_ps and soldier_ps are two of them
    ComPtr<ID3D11PixelShader> tc_static_ps;
    ComPtr<ID3D11PixelShader> tc_gun_ps;
    Dx11TcGraphs tc_graphs;
    Dx11TcGround tc_ground;
    bool has_tc_ground = false;
    std::string tc_static_source;
    bool tc_statics = false; // the pieces of a TC level are being drawn
    Dx11TcLook tc; // the look of TC levels
    Dx11TcFx tc_fx; // their effects, marks and what else RenderFrameData::fx holds
    Dx11TcMirror tc_mirror; // their contact shade and mirror images
    ComPtr<ID3D11PixelShader> mesh_decal_ps;
    ComPtr<ID3D11PixelShader> static_shadow_ps;
    ComPtr<ID3D11InputLayout> static_layout;

    ComPtr<ID3D11VertexShader> soldier_vs;
    ComPtr<ID3D11VertexShader> soldier_shadow_vs;
    ComPtr<ID3D11PixelShader> soldier_ps;
    ComPtr<ID3D11InputLayout> soldier_layout;

    ComPtr<ID3D11VertexShader> undergrowth_vs;
    ComPtr<ID3D11VertexShader> undergrowth_shadow_vs;
    ComPtr<ID3D11PixelShader> undergrowth_ps;
    ComPtr<ID3D11PixelShader> undergrowth_shadow_ps;
    ComPtr<ID3D11InputLayout> undergrowth_layout;

    ComPtr<ID3D11VertexShader> scorch_vs;
    ComPtr<ID3D11PixelShader> scorch_ps;
    ComPtr<ID3D11InputLayout> scorch_layout;

    ComPtr<ID3D11VertexShader> bullet_decal_vs;
    ComPtr<ID3D11PixelShader> bullet_decal_ps;
    ComPtr<ID3D11InputLayout> bullet_decal_layout;

    ComPtr<ID3D11VertexShader> tracer_vs;
    ComPtr<ID3D11PixelShader> tracer_ps;
    ComPtr<ID3D11InputLayout> tracer_layout;

    ComPtr<ID3D11VertexShader> particle_vs;
    ComPtr<ID3D11PixelShader> particle_ps;
    ComPtr<ID3D11InputLayout> particle_layout;

    ComPtr<ID3D11VertexShader> fullscreen_vs;
    ComPtr<ID3D11PixelShader> ssao_ps;
    ComPtr<ID3D11PixelShader> ssao_blur_ps;
    ComPtr<ID3D11PixelShader> ssao_apply_ps;
    ComPtr<ID3D11PixelShader> bloom_extract_ps;
    ComPtr<ID3D11PixelShader> bloom_blur_ps;
    ComPtr<ID3D11PixelShader> composite_ps;
    ComPtr<ID3D11PixelShader> volumetric_clouds_ps;
    ComPtr<ID3D11PixelShader> volumetric_clouds_composite_ps;
    ComPtr<ID3D11PixelShader> wet_storm_ssr_ps;
    ComPtr<ID3D11PixelShader> taa_resolve_ps;

    ComPtr<ID3D11VertexShader> hud_vs;
    ComPtr<ID3D11PixelShader> hud_ps;
    ComPtr<ID3D11InputLayout> hud_layout;

    // Pipeline States
    ComPtr<ID3D11SamplerState> samp_aniso_wrap;
    ComPtr<ID3D11SamplerState> samp_aniso_clamp;
    ComPtr<ID3D11SamplerState> samp_linear_wrap;
    ComPtr<ID3D11SamplerState> samp_linear_clamp;
    ComPtr<ID3D11SamplerState> samp_point_clamp;
    ComPtr<ID3D11SamplerState> samp_shadow_pcf;

    ComPtr<ID3D11RasterizerState> rs_cull_back;
    ComPtr<ID3D11RasterizerState> rs_no_cull;
    ComPtr<ID3D11RasterizerState> rs_shadow, rs_shadow_exact;
    ComPtr<ID3D11RasterizerState> rs_decal;
    ComPtr<ID3D11RasterizerState> rs_road;
    ComPtr<ID3D11RasterizerState> rs_mesh_decal_cull;
    ComPtr<ID3D11RasterizerState> rs_mesh_decal_nocull;

    ComPtr<ID3D11DepthStencilState> dss_default;
    ComPtr<ID3D11DepthStencilState> dss_read_only;
    ComPtr<ID3D11DepthStencilState> dss_road;
    ComPtr<ID3D11DepthStencilState> dss_sky;
    ComPtr<ID3D11DepthStencilState> dss_disabled;

    ComPtr<ID3D11BlendState> bs_opaque;
    ComPtr<ID3D11BlendState> bs_alpha;
    ComPtr<ID3D11BlendState> bs_additive;
    ComPtr<ID3D11BlendState> bs_premul;
    ComPtr<ID3D11BlendState> bs_multiply;
    ComPtr<ID3D11BlendState> bs_cloud_composite;

    // Default Fallback & Level Textures
    ComPtr<ID3D11ShaderResourceView> white_srv;
    ComPtr<ID3D11ShaderResourceView> flat_normal_srv;
    ComPtr<ID3D11ShaderResourceView> black_srv;
    ComPtr<ID3D11ShaderResourceView> neutral_detail_srv;
    ComPtr<ID3D11ShaderResourceView> neutral_spec_srv;
    std::vector<ComPtr<ID3D11ShaderResourceView>> level_textures;
    const std::vector<ComPtr<ID3D11ShaderResourceView>>* draw_textures = &level_textures; // see UseTexturesOf
    const std::vector<TextureFormat>* draw_formats = &level_tex_formats;
    static inline thread_local const std::vector<uint8_t>* mesh_upload_alpha = nullptr;   // instead of level_tex_has_alpha
    std::vector<TextureFormat> level_tex_formats;
    std::vector<uint8_t> level_tex_has_alpha;

    // Terrain, Water, Undergrowth & Scorch Decal GPU Resources
    ComPtr<ID3D11Buffer> terrain_vb;
    ComPtr<ID3D11Buffer> terrain_ib;
    uint32_t terrain_index_count = 0;
    ComPtr<ID3D11Texture2D> terrain_color_tex;
    ComPtr<ID3D11ShaderResourceView> terrain_color_srv;
    ComPtr<ID3D11ShaderResourceView> terrain_detail_srv;
    ComPtr<ID3D11Texture2D> terrain_height_tex;
    ComPtr<ID3D11ShaderResourceView> terrain_height_srv;

    // Sprint 16: Retained CPU-side terrain mesh, base heights & colormap for live 3D crater deformation
    std::vector<TerrainVertex> terrain_verts;
    std::vector<float> terrain_base_heights;
    uint32_t terrain_gw = 0;
    uint32_t terrain_gh = 0;
    float terrain_wx = 1024.0f;
    float terrain_wz = 1024.0f;
    std::vector<uint8_t> terrain_colormap_rgba;
    uint32_t terrain_cmap_w = 0;
    uint32_t terrain_cmap_h = 0;
    bool terrain_cmap_is_bgra = false;

    ComPtr<ID3D11Buffer> undergrowth_vb;
    ComPtr<ID3D11Buffer> undergrowth_ib;
    uint32_t undergrowth_index_count = 0;
    ComPtr<ID3D11Buffer> undergrowth_inst_vb;
    uint32_t undergrowth_instance_count = 0;
    uint32_t UndergrowthToDraw() const { return static_cast<uint32_t>(static_cast<float>(undergrowth_instance_count) * DecorationAt(picture.decoration)); }
    ComPtr<ID3D11ShaderResourceView> undergrowth_atlas_srv;
    float undergrowth_atlas_cols = 2.0f;
    float undergrowth_atlas_rows = 2.0f;

    ComPtr<ID3D11Buffer> scorch_vb;
    ComPtr<ID3D11Buffer> scorch_ib;
    uint32_t scorch_index_count = 0;
    ComPtr<ID3D11Buffer> scorch_inst_vb;
    ComPtr<ID3D11Buffer> bullet_decal_inst_vb;
    GpuMesh rubble_chunk_mesh;
    ComPtr<ID3D11Buffer> debris_inst_vb;
    std::vector<StaticInstanceGPU> debris_gpu_instances;

    ComPtr<ID3D11Buffer> water_vb;
    ComPtr<ID3D11Buffer> water_ib;
    uint32_t water_index_count = 0;

    // Cached Sky/Terrain Environment Parameters from LoadedLevel
    float water_height = 0.0f;
    float terrain_world_x = 1024.0f;
    float terrain_world_z = 1024.0f;
    float terrain_height_scale = 1.0f;
    Vec3 sun_dir = {0.45f, 0.72f, -0.53f};
    Vec3 sun_color = {1.0f, 0.94f, 0.84f};
    Vec3 ambient_color = {0.26f, 0.34f, 0.44f};
    Vec3 sky_top = {0.12f, 0.36f, 0.78f};
    Vec3 sky_horizon = {0.66f, 0.82f, 0.96f};
    Vec3 fog_color = {0.60f, 0.75f, 0.88f};
    float fog_start = 180.0f;
    float fog_end = 1350.0f;

    // Static Meshes, Roads, Vehicles, Soldiers, 1P Weapons, Flags, VFX Buffers
    std::vector<GpuMesh> level_meshes;
    std::vector<GpuMesh> road_meshes;
    std::vector<RoadSurfaceKind> road_surfaces;
    ComPtr<ID3D11Buffer> road_inst_vb;
    std::vector<StaticBatch> static_batches;
    std::vector<PlacementBatchRef> placement_to_batch;
    PieceMaskTable piece_masks; // TC maps: pieces every placement has lost
    LevelMovers movers;         // and doors that open
    std::vector<uint8_t> dirty_batch_flags;
    std::vector<uint8_t> default_hidden_placements;
    std::vector<uint32_t> default_hidden_indices;
    std::vector<uint8_t> placement_damage_state;
    std::vector<uint32_t> active_damaged_placements;
    std::unordered_map<int32_t, int32_t> veh_body_interiors;
    std::unordered_map<int32_t, std::vector<VehicleHardpoint>> veh_body_hardpoints;

    GpuMesh soldier_mesh_procedural;
    GpuMesh soldier_mesh_t1;
    GpuMesh soldier_mesh_t2;
    bool soldier_t1_is_real = false;
    bool soldier_t2_is_real = false;
    std::vector<GpuMesh> soldier_variant_meshes;
    int32_t soldier_variant_map[2][4][3] = {
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } },
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } }
    };
    int32_t soldier_camo_tex_ids[2][19] = {
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 },
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }
    };
    ComPtr<ID3D11ShaderResourceView> soldier_camo_array_srv;
    struct SoldierBucketDraw {
        const GpuMesh* mesh = nullptr;
        bool is_real = false;
        uint32_t base_inst = 0u;
        uint32_t count = 0u;
        uint32_t lod_idx = 0u;
    };
    std::vector<SoldierBucketDraw> soldier_bucket_draws;
    std::vector<SoldierBucketDraw> soldier_shadow_off_frustum_draws;
    std::vector<uint32_t> dst_to_orig_si;
    ComPtr<ID3D11Buffer> soldier_inst_vb;
    std::vector<SoldierInstance> sorted_soldiers;
    ComPtr<ID3D11Buffer> static_culled_inst_vb;
    uint32_t static_culled_inst_cap = 0u;
    std::vector<StaticInstanceGPU> static_culled_insts;
    // Debris and pushed furniture near the camera, for its shadows (it is drawn along with static_culled_draws)
    std::vector<StaticInstanceGPU> loose_insts;
    std::vector<StaticCulledBatchDraw> loose_draws;
    LastPlaces loose_places;
    std::vector<uint64_t> loose; // see SortByMesh
    // The level in portions for the helpers: some of a batch, the first of them being the `at`th of all
    struct LevelPiece { uint32_t batch, first, count, at; };
    std::vector<LevelPiece> level_pieces;
    // What one picture makes of an object of the level: its LOD or one of these
    struct LevelObject {
        static constexpr uint8_t kUnseen = 4u, kHidden = 5u;
        uint8_t lod;
        bool shades_ground;
        float dist;
        uint32_t to;            // its place among the instances drawn
    };
    Refilled<LevelObject> level_objects;
    ComPtr<ID3D11Buffer> loose_inst_vb;
    uint32_t loose_inst_cap = 0u;
    std::vector<StaticCulledBatchDraw> static_culled_draws;

    static constexpr size_t kKitCount = static_cast<size_t>(KitId::Count);
    GpuMesh fp_weapon_meshes[kKitCount];
    bool fp_weapon_is_real[kKitCount] = {};
    // Sprint 25 + F-R3b: Exact per-kit 3D sight anchor, rear Z & unified WeaponMountAnchors
    Vec3 fp_sight_anchor[kKitCount] = {};
    float fp_sight_rear_z[kKitCount] = {};
    bool fp_has_optic_lens[kKitCount] = {};
    WeaponMountAnchors fp_mount_anchors[kKitCount] = {};
    // Sprint 64: Dynamic 1P Attachments, M9 Sidearm & Class Gadgets (1P + World Deployed)
    GpuMesh fp_sidearm_mesh;
    Vec3 fp_sidearm_sight_anchor = {0.0f, 0.055f, 0.02f};
    float fp_sidearm_sight_rear_z = -0.09f;
    GpuMesh fp_base_weapon_meshes[kKitCount];
    Vec3 fp_base_sight_anchor[kKitCount] = {};
    float fp_base_sight_rear_z[kKitCount] = {};
    WeaponMountAnchors fp_base_mount_anchors[kKitCount] = {};
    GpuMesh fp_optic_meshes[kOpticSlots];
    Vec3 fp_optic_sight_anchor[kOpticSlots] = {};
    float fp_optic_sight_rear_z[kOpticSlots] = {};
    bool fp_optic_has_lens[kOpticSlots] = {};
    GpuMesh fp_barrel_meshes[kBarrelSlots];
    GpuMesh fp_underbarrel_meshes[kUnderbarrelSlots];
    GpuMesh gadget_meshes[static_cast<size_t>(KitGadgetId::Count)];
    IndexTable<static_cast<size_t>(KitGadgetId::Count)> gadget_mesh_ids;
    // M4: 1P Gloved Arms, ANT Weapon/Gadget Meshes & 40 B2K+CQ Weapon Meshes (1P+3P)
    GpuMesh fp_arms_mesh_t1;
    GpuMesh fp_arms_mesh_t2;
    GpuMesh fp_weapon_ant_meshes[kKitCount];
    GpuMesh fp_sidearm_ant_mesh;
    GpuMesh tp_sidearm_mesh;
    GpuMesh fp_gadget_ant_meshes[static_cast<size_t>(KitGadgetId::Count)];
    GpuMesh fp_grenade_ant_mesh;
    std::vector<GpuMesh> extra_weapon_meshes;
    std::vector<GpuMesh> extra_weapon_ant_meshes;
    WeaponMountAnchors extra_weapon_ant_anchors[static_cast<size_t>(PrimaryWeaponId::Count)]{};
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_1p_idx;
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_3p_idx;
    bool has_skinned_1p_viewmodel = false;
    GpuMesh fp_muzzle_flash_mesh;
    ComPtr<ID3D11Buffer> fp_inst_vb;
    float ads_blend = 0.0f;
    float swim_stow_blend = 0.0f;
    float fp_ready_blend = 0.0f;
    float own_flash_left = 0.0f; // of the last shot
    uint32_t own_flash = 0u;     // the number of its shape

    struct FirstPersonPoseCache {
        bool active = false;
        bool has_fp_weapon_world = false;
        bool hide_for_8x_scope_active = false; // Also while looking through the binoculars
        bool show_muzzle = false;
        uint32_t fp_part_count = 0;
        Mat4 fp_weapon_world = Mat4::identity();
        Mat4 vm_proj = Mat4::identity();
        Mat4 vm_vp = Mat4::identity();
        WeaponMountAnchors fp_active_anchors{};
        const GpuMesh* fp_parts[4] = {};
        Mat4 part_worlds[4] = {};
        Mat4 mf_world = Mat4::identity();
        Vec4 mf_tint{};
    } fp_pose;

    // Sprint 23: GPU-Instanced Kit-Accurate 3P Bot Weapons (2 Teams x 5 Kits = 10 draw calls for 4,000+ bots!)
    GpuMesh tp_weapon_meshes_t1[kKitCount];
    GpuMesh tp_weapon_meshes_t2[kKitCount];
    bool tp_weapon_is_real_t1[kKitCount] = {};
    bool tp_weapon_is_real_t2[kKitCount] = {};
    struct TpWeaponBatchDraw {
        const GpuMesh* mesh = nullptr;
        uint32_t offset = 0u;
        uint32_t count = 0u;
        float rough = 0.30f;
        float metal = 0.68f;
    };
    ComPtr<ID3D11Buffer> tp_weapon_inst_vb;
    std::vector<StaticInstanceGPU> tp_weapon_instances;
    std::vector<TpWeaponBatchDraw> tp_weapon_main_batches;
    std::vector<TpWeaponBatchDraw> tp_weapon_shadow_only_batches;
    uint32_t tp_weapon_total_count = 0;
    uint32_t tp_weapon_shadow_total_count = 0;

    bool shadows_enabled = true;
    PictureOptions picture;
    ShadowLevel shadow_level = ShadowsAt(Quality::Ultra);
    float view_distance_override = 2200.0f;

    GpuMesh flag_pole_mesh;
    GpuMesh flag_banner_mesh;
    GpuMesh rush_mcom_chassis_mesh;
    GpuMesh rush_mcom_beacon_mesh;
    GpuMesh fallback_stealth_heli_body;
    GpuMesh fallback_main_rotor;
    GpuMesh fallback_tail_rotor;
    GpuMesh fallback_car_mesh;
    GpuMesh grenade_mesh;
    GpuMesh grenade_glint_mesh;
    int32_t parachute_mesh_id = -1; // Sprint 10: real TC2 parachute canopy mesh index in level_meshes
    GpuMesh fallback_parachute_mesh;
    ComPtr<ID3D11Buffer> dynamic_static_inst_vb; // For vehicles, flags, parachute & flying grenades
    ComPtr<ID3D11Buffer> grenade_glint_inst_vb;  // For pulsing HDR danger glint on active grenades

    // M2 GPU Skeletal Skinning (DX11 SM 5.0)
    struct SoldierSkinMetaGpu {
        uint32_t palette_offset = UINT32_MAX;
        uint32_t prev_palette_offset = UINT32_MAX;
        uint32_t bone_count = 0u;
        uint32_t has_skinning = 0u;
    };
    struct HeldGpu;
    struct SkinnedDrawBatchItem {
        const GpuMesh* mesh = nullptr;
        uint32_t inst_index = 0u;
        uint32_t palette_offset = UINT32_MAX;
        uint32_t bone_count = 0u;
        float rough = 0.72f;
        float metal = 0.08f;
        bool force_double_sided = false;
        bool is_1p_overlay = false;
        float opaque_flags = 0.0f;
        const HeldGpu* held = nullptr;  // whose textures it uses, null = the level's
        int32_t first_wear = -1;        // people on TC maps: where SubMesh::wear counts from
        uint32_t uniform = 0u;          // SoldierCamoId
    };
    ComPtr<ID3D11Buffer> dummy_skin_vb;
    ComPtr<ID3D11Buffer> skinned_draw_inst_vb;
    uint32_t skinned_draw_inst_cap = 0u;
    ComPtr<ID3D11Buffer> bone_palette_buf;
    ComPtr<ID3D11ShaderResourceView> bone_palette_srv;
    uint32_t bone_palette_cap = 0u;
    ComPtr<ID3D11Buffer> soldier_skin_meta_buf;
    ComPtr<ID3D11ShaderResourceView> soldier_skin_meta_srv;
    uint32_t soldier_skin_meta_cap = 0u;
    std::vector<SoldierSkinMetaGpu> sorted_soldier_skin_meta;
    PaletteFacts palette_facts;
    PaletteSlices palettes;
    const std::vector<Mat4>* raw_pal_ptr = nullptr;
    uint64_t raw_pal_cnt = 0ull;
    std::vector<StaticInstanceGPU> skinned_draw_insts;
    std::vector<SkinnedDrawBatchItem> skinned_draw_items;
    SkinningRuntimeStats skin_stats;
    RenderPerfStats perf_stats{};
    struct GpuTimer { ComPtr<ID3D11Query> disjoint, begin, end; bool pending = false; };
    // Measuring (StageClock): the times at the end of the parts of a picture, `begin` of the same timer is where the first one starts
    struct Stages { std::array<ComPtr<ID3D11Query>, 40> at; std::array<const char*, 40> name{}; uint32_t count = 0u; };
    Stages gpu_stages[4];
    GpuTimer gpu_timers[4];
    uint32_t gpu_timer_at = 0u;
    float gpu_ms = 0.0f;

    void BeginGpuTimer() {
        GpuTimer& t = gpu_timers[gpu_timer_at];
        if (!t.disjoint) {
            D3D11_QUERY_DESC qd{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0u };
            device->CreateQuery(&qd, &t.disjoint);
            qd.Query = D3D11_QUERY_TIMESTAMP;
            device->CreateQuery(&qd, &t.begin);
            device->CreateQuery(&qd, &t.end);
        }
        if (!t.disjoint || !t.begin || !t.end) return;
        if (t.pending) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
            UINT64 a = 0u, b = 0u;
            if (ctx->GetData(t.disjoint.Get(), &dj, sizeof(dj), 0) == S_OK && ctx->GetData(t.begin.Get(), &a, sizeof(a), 0) == S_OK &&
                ctx->GetData(t.end.Get(), &b, sizeof(b), 0) == S_OK && !dj.Disjoint && b > a) {
                gpu_ms = static_cast<float>(double(b - a) * 1000.0 / double(dj.Frequency));
                Stages& st = gpu_stages[gpu_timer_at];
                for (uint32_t i = 0u; i < st.count; ++i) {
                    if (ctx->GetData(st.at[i].Get(), &b, sizeof(b), 0) != S_OK) break;
                    StageClock::AddCard(st.name[i], b > a ? double(b - a) * 1000.0 / double(dj.Frequency) : 0.0);
                    a = std::max(a, b);
                }
            }
        }
        gpu_stages[gpu_timer_at].count = 0u;
        ctx->Begin(t.disjoint.Get());
        ctx->End(t.begin.Get());
    }
    // What was drawn since the last call is the part `name` of the picture
    void Stage(const char* name) {
        if (!StageClock::On()) return;
        StageClock::Mark(name);
        Stages& st = gpu_stages[gpu_timer_at];
        if (st.count >= st.at.size()) return;
        if (!st.at[st.count]) {
            const D3D11_QUERY_DESC qd{ D3D11_QUERY_TIMESTAMP, 0u };
            if (FAILED(device->CreateQuery(&qd, &st.at[st.count]))) return;
        }
        ctx->End(st.at[st.count].Get());
        st.name[st.count++] = name;
    }
    void EndGpuTimer() {
        GpuTimer& t = gpu_timers[gpu_timer_at];
        if (!t.disjoint || !t.begin || !t.end) return;
        ctx->End(t.end.Get());
        ctx->End(t.disjoint.Get());
        t.pending = true;
        gpu_timer_at = (gpu_timer_at + 1u) % 4u;
    }

    uint32_t ResolvePaletteSlice(const GpuMesh* gm, uint32_t ofs, uint32_t bone_count, bool palette_in_mesh_space) {
        if (!raw_pal_ptr || ofs == UINT32_MAX || bone_count == 0u ||
            static_cast<uint64_t>(ofs) + bone_count > raw_pal_cnt) {
            return UINT32_MAX;
        }
        return palettes.Find(gm, ofs, bone_count, palette_in_mesh_space);
    }

    bool EnsureStructuredBufferSRV(
        uint32_t element_count,
        uint32_t element_stride,
        ComPtr<ID3D11Buffer>& buf,
        ComPtr<ID3D11ShaderResourceView>& srv,
        uint32_t& cap,
        const void* init_data,
        uint32_t copy_count)
    {
        const uint32_t needed = std::max(1u, element_count);
        if (!buf || !srv || needed > cap) {
            uint32_t new_cap = std::max(64u, cap ? cap : 64u);
            while (new_cap < needed) new_cap *= 2u;
            buf.Reset();
            srv.Reset();
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = static_cast<UINT>(static_cast<size_t>(new_cap) * element_stride);
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = element_stride;
            if (FAILED(device->CreateBuffer(&bd, nullptr, &buf))) {
                cap = 0u;
                return false;
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_UNKNOWN;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sd.Buffer.FirstElement = 0;
            sd.Buffer.NumElements = new_cap;
            if (FAILED(device->CreateShaderResourceView(buf.Get(), &sd, &srv))) {
                buf.Reset();
                cap = 0u;
                return false;
            }
            cap = new_cap;
        }
        if (init_data && copy_count > 0u) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, init_data, static_cast<size_t>(copy_count) * element_stride);
                ctx->Unmap(buf.Get(), 0);
            }
        }
        return true;
    }

    bool EnsureDynamicVertexBuffer(
        size_t element_count,
        uint32_t element_stride,
        ComPtr<ID3D11Buffer>& buf,
        uint32_t& cap)
    {
        if (element_count == 0u) return true;
        if (element_count > static_cast<size_t>(UINT32_MAX / std::max(1u, element_stride))) return false;
        const uint32_t needed = static_cast<uint32_t>(element_count);
        if (buf && needed <= cap) return true;
        uint32_t new_cap = std::max(1024u, cap ? cap : 1024u);
        while (new_cap < needed && new_cap <= 0x40000000u) new_cap *= 2u;
        if (new_cap < needed) new_cap = needed;
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(static_cast<size_t>(new_cap) * element_stride);
        vbd.Usage = D3D11_USAGE_DYNAMIC;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ComPtr<ID3D11Buffer> next_buf;
        if (FAILED(device->CreateBuffer(&vbd, nullptr, &next_buf))) {
            return false;
        }
        buf = std::move(next_buf);
        cap = new_cap;
        return true;
    }

    ComPtr<ID3D11Buffer> quad_vb;
    ComPtr<ID3D11Buffer> quad_ib;
    ComPtr<ID3D11Buffer> tracer_quad_vb;
    ComPtr<ID3D11Buffer> tracer_inst_vb;
    ComPtr<ID3D11Buffer> particle_inst_vb;

    // Sprint 6: Cached terrain heights + scratch tracer buffer for 3D World Tactical Beacons
    std::vector<float> cached_terrain_heights;
    uint32_t cached_terrain_gw = 0;
    uint32_t cached_terrain_gh = 0;
    std::vector<TracerInstance> combined_tracers;

    HudRenderer hud_renderer;

    float SampleCachedTerrainHeight(float wx, float wz, float fallback_y) const {
        if (cached_terrain_gw < 2 || cached_terrain_gh < 2 ||
            cached_terrain_heights.size() != static_cast<size_t>(cached_terrain_gw) * cached_terrain_gh) {
            return fallback_y;
        }
        const float u = clamp_val((wx / terrain_world_x) + 0.5f, 0.0f, 1.0f);
        const float v = clamp_val((wz / terrain_world_z) + 0.5f, 0.0f, 1.0f);
        const float fx = u * static_cast<float>(cached_terrain_gw - 1);
        const float fz = v * static_cast<float>(cached_terrain_gh - 1);
        const uint32_t x0 = static_cast<uint32_t>(fx);
        const uint32_t z0 = static_cast<uint32_t>(fz);
        const uint32_t x1 = std::min(x0 + 1, cached_terrain_gw - 1);
        const uint32_t z1 = std::min(z0 + 1, cached_terrain_gh - 1);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = cached_terrain_heights[static_cast<size_t>(z0) * cached_terrain_gw + x0];
        const float h10 = cached_terrain_heights[static_cast<size_t>(z0) * cached_terrain_gw + x1];
        const float h01 = cached_terrain_heights[static_cast<size_t>(z1) * cached_terrain_gw + x0];
        const float h11 = cached_terrain_heights[static_cast<size_t>(z1) * cached_terrain_gw + x1];
        return lerp(lerp(h00, h10, tx), lerp(h01, h11, tx), tz);
    }

    void AppendTacticalBeaconTracers(const RenderFrameData& frame, std::vector<TracerInstance>& out) const {
        auto push_seg = [&](const Vec3& a, const Vec3& b, float thick, float intensity, const Vec4& col) {
            if (out.size() >= kMaxTracers) return;
            TracerInstance t;
            t.start = a;
            t.end = b;
            t.thickness = thick;
            t.intensity = intensity;
            t.color = col;
            out.push_back(t);
        };

        const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 10.0f);

        // 1. Artillery Barrage Target Beacon (pulsing crimson laser/flare column + 3D terrain danger ring!)
        if (frame.hud.commander.arty_active) {
            const float tx = frame.hud.commander.arty_target.x;
            const float tz = frame.hud.commander.arty_target.z;
            const float gy = std::max(water_height, SampleCachedTerrainHeight(tx, tz, frame.hud.commander.arty_target.y));

            // Vivid crimson laser beam + wide glowing red flare column (avoids ACES white-out!)
            push_seg({tx, gy - 1.5f, tz}, {tx, gy + 240.0f, tz}, 0.65f + 0.25f * pulse, 3.4f, {1.0f, 0.06f, 0.03f, 1.0f});
            push_seg({tx, gy - 1.5f, tz}, {tx, gy + 180.0f, tz}, 2.40f + 0.85f * pulse, 2.4f, {1.0f, 0.08f, 0.04f, 0.78f});

            // Pulsing 3D danger ring on terrain (outer 30m ring + inner 13m target ring)
            constexpr int kOuterSegs = 24;
            const float outer_r = 28.0f + 3.0f * pulse;
            for (int i = 0; i < kOuterSegs; ++i) {
                const float a0 = static_cast<float>(i) * (kTwoPi / static_cast<float>(kOuterSegs));
                const float a1 = static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kOuterSegs));
                const float x0 = tx + std::cos(a0) * outer_r;
                const float z0 = tz + std::sin(a0) * outer_r;
                const float x1 = tx + std::cos(a1) * outer_r;
                const float z1 = tz + std::sin(a1) * outer_r;
                const float y0 = std::max(water_height, SampleCachedTerrainHeight(x0, z0, gy)) + 1.35f;
                const float y1 = std::max(water_height, SampleCachedTerrainHeight(x1, z1, gy)) + 1.35f;
                push_seg({x0, y0, z0}, {x1, y1, z1}, 0.85f, 3.0f, {1.0f, 0.07f, 0.03f, 0.96f});
            }

            constexpr int kInnerSegs = 12;
            const float inner_r = 12.5f;
            for (int i = 0; i < kInnerSegs; ++i) {
                const float a0 = static_cast<float>(i) * (kTwoPi / static_cast<float>(kInnerSegs)) + frame.time_sec * 1.2f;
                const float a1 = static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kInnerSegs)) + frame.time_sec * 1.2f;
                const float x0 = tx + std::cos(a0) * inner_r;
                const float z0 = tz + std::sin(a0) * inner_r;
                const float x1 = tx + std::cos(a1) * inner_r;
                const float z1 = tz + std::sin(a1) * inner_r;
                const float y0 = std::max(water_height, SampleCachedTerrainHeight(x0, z0, gy)) + 1.15f;
                const float y1 = std::max(water_height, SampleCachedTerrainHeight(x1, z1, gy)) + 1.15f;
                push_seg({x0, y0, z0}, {x1, y1, z1}, 0.55f, 2.8f, {1.0f, 0.32f, 0.06f, 0.92f});
            }
        }

        // 2. Squad Order Tactical Waypoint Beacon (brief gold/cyan/emerald vertical beam + ground ring!)
        if (frame.hud.squad_order.type != SquadOrderType::None && frame.hud.squad_order.banner_timer > 0.0f) {
            const float fade = clamp_val(frame.hud.squad_order.banner_timer, 0.0f, 1.0f);
            const float ox = frame.hud.squad_order.target_pos.x;
            const float oz = frame.hud.squad_order.target_pos.z;
            const float gy = std::max(water_height, SampleCachedTerrainHeight(ox, oz, frame.hud.squad_order.target_pos.y));

            Vec4 col = {1.0f, 0.64f, 0.05f, fade}; // AttackFlag = Rich Amber-Gold
            if (frame.hud.squad_order.type == SquadOrderType::DefendFlag) {
                col = {0.10f, 0.78f, 1.0f, fade};  // DefendFlag = Cyan
            } else if (frame.hud.squad_order.type == SquadOrderType::FollowMe) {
                col = {0.12f, 0.98f, 0.36f, fade}; // FollowMe = Emerald
            }

            push_seg({ox, gy - 1.0f, oz}, {ox, gy + 150.0f, oz}, 0.52f + 0.16f * pulse, 2.8f, col);
            push_seg({ox, gy - 1.0f, oz}, {ox, gy + 105.0f, oz}, 1.55f + 0.40f * pulse, 2.0f, {col.x, col.y, col.z, fade * 0.65f});

            constexpr int kRingSegs = 16;
            const float ring_r = 13.0f + 1.8f * pulse;
            for (int i = 0; i < kRingSegs; ++i) {
                const float a0 = static_cast<float>(i) * (kTwoPi / static_cast<float>(kRingSegs));
                const float a1 = static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kRingSegs));
                const float x0 = ox + std::cos(a0) * ring_r;
                const float z0 = oz + std::sin(a0) * ring_r;
                const float x1 = ox + std::cos(a1) * ring_r;
                const float z1 = oz + std::sin(a1) * ring_r;
                const float y0 = std::max(water_height, SampleCachedTerrainHeight(x0, z0, gy)) + 1.05f;
                const float y1 = std::max(water_height, SampleCachedTerrainHeight(x1, z1, gy)) + 1.05f;
                push_seg({x0, y0, z0}, {x1, y1, z1}, 0.55f, 2.6f, col);
            }
        }
    }

    // ------------------------------------------------------------------------
    // Helpers
    // ------------------------------------------------------------------------
    ComPtr<ID3D11ShaderResourceView> CreateSolidTexture(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        uint8_t px[4] = {r, g, b, a};
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 1;
        td.Height = 1;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{px, 4, 4};
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(device->CreateTexture2D(&td, &init, &tex))) {
            device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
        }
        return srv;
    }

    static DXGI_FORMAT ToDxgiFormatDx11(TextureFormat format) {
        switch (format) {
            case TextureFormat::RGBA8:      return DXGI_FORMAT_R8G8B8A8_UNORM;
            case TextureFormat::RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            case TextureFormat::BGRA8:      return DXGI_FORMAT_B8G8R8A8_UNORM;
            case TextureFormat::BC1:        return DXGI_FORMAT_BC1_UNORM;
            case TextureFormat::BC2:        return DXGI_FORMAT_BC2_UNORM;
            case TextureFormat::BC3:        return DXGI_FORMAT_BC3_UNORM;
            case TextureFormat::BC4:        return DXGI_FORMAT_BC4_UNORM;
            case TextureFormat::BC5:        return DXGI_FORMAT_BC5_UNORM;
            case TextureFormat::BC7:        return DXGI_FORMAT_BC7_UNORM;
            default:                        return DXGI_FORMAT_UNKNOWN;
        }
    }

    ComPtr<ID3D11ShaderResourceView> UploadTextureData(const TextureData& td) {
        ShowIfDue();
        if (!td.valid()) return nullptr;
        const DXGI_FORMAT fmt = ToDxgiFormatDx11(td.format);
        if (fmt == DXGI_FORMAT_UNKNOWN) return nullptr;
        const bool is_bc = (td.format == TextureFormat::BC1 ||
                            td.format == TextureFormat::BC2 ||
                            td.format == TextureFormat::BC3 ||
                            td.format == TextureFormat::BC4 ||
                            td.format == TextureFormat::BC5 ||
                            td.format == TextureFormat::BC7);
        const uint32_t block_bytes =
            (td.format == TextureFormat::BC1 || td.format == TextureFormat::BC4) ? 8u : 16u;

        // D3D11 requires BC textures to have width/height multiples of 4
        if (is_bc && ((td.width % 4u) != 0u || (td.height % 4u) != 0u)) {
            return nullptr;
        }

        uint32_t mip_count = static_cast<uint32_t>(td.mips.size());
        std::vector<D3D11_SUBRESOURCE_DATA> subres;

        if (mip_count == 0) {
            mip_count = 1;
            uint32_t pitch = is_bc
                ? std::max(1u, (td.width + 3u) / 4u) * block_bytes
                : td.width * 4u;
            uint32_t rows = is_bc ? std::max(1u, (td.height + 3u) / 4u) : td.height;
            if (static_cast<size_t>(pitch) * rows > td.data.size()) return nullptr;
            D3D11_SUBRESOURCE_DATA sr{};
            sr.pSysMem = td.data.data();
            sr.SysMemPitch = pitch;
            sr.SysMemSlicePitch = pitch * rows;
            subres.push_back(sr);
        } else {
            uint32_t mw = td.width;
            uint32_t mh = td.height;
            for (uint32_t m = 0; m < mip_count; ++m) {
                const auto& mip = td.mips[m];
                uint32_t pitch = mip.row_pitch;
                const uint32_t min_row_bytes = is_bc ? (((mw + 3u) / 4u) * block_bytes) : (mw * 4u);
                if (pitch == 0) {
                    pitch = min_row_bytes;
                }
                if (pitch < min_row_bytes) return nullptr;
                const uint32_t rows = is_bc ? std::max(1u, (mh + 3u) / 4u) : mh;
                const size_t min_slice = static_cast<size_t>(pitch) * (rows - 1u) + min_row_bytes;
                if (mip.data_offset >= td.data.size()) return nullptr;
                const size_t avail = td.data.size() - mip.data_offset;
                if (min_slice > avail) return nullptr;
                if (mip.data_size > 0 && (mip.data_size < min_slice || static_cast<size_t>(mip.data_size) > avail)) {
                    return nullptr;
                }
                const size_t needed = (mip.data_size > 0) ? static_cast<size_t>(mip.data_size) : min_slice;
                D3D11_SUBRESOURCE_DATA sr{};
                sr.pSysMem = td.data.data() + mip.data_offset;
                sr.SysMemPitch = pitch;
                sr.SysMemSlicePitch = (mip.slice_pitch > 0) ? mip.slice_pitch : static_cast<UINT>(needed);
                subres.push_back(sr);
                if (mw == 1u && mh == 1u) {
                    mip_count = m + 1u;
                    break;
                }
                mw = std::max(1u, mw >> 1);
                mh = std::max(1u, mh >> 1);
            }
            if (mip_count == 0 || subres.empty()) return nullptr;
        }

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = td.width;
        desc.Height = td.height;
        desc.MipLevels = mip_count;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&desc, subres.data(), &tex))) return nullptr;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return nullptr;
        return srv;
    }

    GpuMesh UploadLoadedMesh(const LoadedMesh& lm) {
        const std::vector<uint8_t>& tex_has_alpha = mesh_upload_alpha ? *mesh_upload_alpha : level_tex_has_alpha;
        GpuMesh gm;
        if (!lm.valid()) return gm;
        ShowIfDue();

        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(lm.vertices.size() * sizeof(MeshVertex));
        vbd.Usage = D3D11_USAGE_IMMUTABLE;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vinit{lm.vertices.data(), 0, 0};
        if (FAILED(device->CreateBuffer(&vbd, &vinit, &gm.vb))) return gm;

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(lm.indices.size() * sizeof(uint32_t));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{lm.indices.data(), 0, 0};
        if (FAILED(device->CreateBuffer(&ibd, &iinit, &gm.ib))) {
            gm.vb.Reset();
            return gm;
        }

        gm.vertex_count = static_cast<uint32_t>(lm.vertices.size());
        const auto upload_graph_vertices = [&](const std::vector<GraphVertexData>& v, ComPtr<ID3D11Buffer>& out) {
            if (v.empty()) return;
            const D3D11_BUFFER_DESC gbd{ static_cast<UINT>(v.size() * sizeof(GraphVertexData)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0u, 0u, 0u };
            const D3D11_SUBRESOURCE_DATA ginit{ v.data(), 0, 0 };
            device->CreateBuffer(&gbd, &ginit, &out);
        };
        if (lm.graph_vertices.size() == lm.vertices.size()) upload_graph_vertices(lm.graph_vertices, gm.graph_vb);
        if (lm.has_skinning && lm.skin_vertices.size() == lm.vertices.size()) {
            D3D11_BUFFER_DESC sbd{};
            sbd.ByteWidth = static_cast<UINT>(lm.skin_vertices.size() * sizeof(SkinVertexData));
            sbd.Usage = D3D11_USAGE_IMMUTABLE;
            sbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA sinit{lm.skin_vertices.data(), 0, 0};
            if (SUCCEEDED(device->CreateBuffer(&sbd, &sinit, &gm.skin_vb))) {
                gm.has_skinning = true;
                uint32_t nz = 0u;
                for (const auto& sv : lm.skin_vertices) {
                    const uint32_t wsum = static_cast<uint32_t>(sv.bone_weights[0]) +
                                          static_cast<uint32_t>(sv.bone_weights[1]) +
                                          static_cast<uint32_t>(sv.bone_weights[2]) +
                                          static_cast<uint32_t>(sv.bone_weights[3]);
                    if (wsum > 0u &&
                        (sv.bone_indices[0] != 0u || sv.bone_indices[1] != 0u ||
                         sv.bone_indices[2] != 0u || sv.bone_indices[3] != 0u ||
                         sv.bone_weights[0] > 0u)) {
                        ++nz;
                    }
                }
                gm.nonzero_skin_vertex_count = nz;
            }
        }
        gm.needs_palette_mirror_x = lm.needs_palette_mirror_x();
        gm.has_skin_post_xform = lm.has_skin_post_transform;
        if (lm.has_skin_post_transform) {
            gm.skin_post_xform = lm.skin_post_transform;
            const Mat4 inv = lm.skin_post_transform.inverse();
            bool ok = true;
            for (int r = 0; r < 4 && ok; ++r) {
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(inv.m[r][c])) {
                        ok = false;
                        break;
                    }
                }
            }
            gm.skin_inv_post_xform = ok ? inv : Mat4::identity();
        }

        gm.index_count = static_cast<uint32_t>(lm.indices.size());
        gm.bounds = lm.bounds;
        gm.sways = lm.sways;
        if (!gm.bounds.valid()) {
            for (const auto& v : lm.vertices) gm.bounds.expand(v.pos);
        }
        const std::string mesh_lo = ToLowerStr(lm.name);
        auto has_mesh_ci = [&](const char* needle) -> bool {
            return mesh_lo.find(needle) != std::string::npos;
        };
        gm.clamp_lod0 = has_mesh_ci("sub_") || has_mesh_ci("tunnel") || has_mesh_ci("tickethall") ||
                        has_mesh_ci("ticketbooth") || has_mesh_ci("servicetunnel") || has_mesh_ci("parkentrance") ||
                        has_mesh_ci("parisstairwell") || has_mesh_ci("parisstorefront") || has_mesh_ci("escalator") ||
                        has_mesh_ci("stair") || has_mesh_ci("railstop") || has_mesh_ci("subwaytrain") ||
                        has_mesh_ci("subwaygate") || has_mesh_ci("buildingblock");
        const bool mesh_is_rotor = (mesh_lo.find("rotor") != std::string::npos);
        const bool mesh_is_cockpit = (mesh_lo.find("cockpit") != std::string::npos) ||
                                     (mesh_lo.find("1p") != std::string::npos);
        auto populate_submeshes = [&](const std::vector<SubMesh>& src_sms,
                                      std::vector<GpuSubMesh>& dst_sms,
                                      bool& dst_has_translucent) {
            for (const auto& sm : src_sms) {
                if (sm.index_count == 0 || sm.is_collision_proxy) continue;
                GpuSubMesh gsm;
                gsm.index_offset = sm.index_offset;
                gsm.index_count = sm.index_count;
                gsm.diffuse_tex_id = sm.diffuse_tex_id;
                gsm.detail_tex_id = sm.detail_tex_id;
                gsm.normal_tex_id = sm.normal_tex_id;
                gsm.specular_tex_id = sm.specular_tex_id;
                gsm.mask_tex_id = sm.mask_tex_id;
                gsm.camo_tile_factor = sm.camo_tile_factor;
                gsm.roughness_scale = (sm.roughness_scale > 0.01f) ? sm.roughness_scale : 1.0f;
                gsm.metallic_scale = clamp_val(sm.metallic_scale, 0.0f, 1.0f);
                gsm.material_class = sm.material_class;
                gsm.normal_uses_uv1 = sm.normal_uses_uv1;
                gsm.alpha_test = sm.alpha_test;
                gsm.double_sided = sm.double_sided;
                gsm.alpha_blend = sm.alpha_blend;
                gsm.is_rotor_blur = sm.is_rotor_blur;
                gsm.is_optic_glass = sm.is_optic_glass;
                gsm.is_decal_overlay = sm.is_decal_overlay;
                gsm.glow = sm.glow;
                gsm.graph = sm.graph;
                gsm.paint = sm.paint;
                gsm.wear = sm.wear;
                const bool diff_has_a = (sm.diffuse_tex_id >= 0 && static_cast<size_t>(sm.diffuse_tex_id) < tex_has_alpha.size())
                    ? (tex_has_alpha[static_cast<size_t>(sm.diffuse_tex_id)] != 0) : false;
                const bool det_has_a = (sm.detail_tex_id >= 0 && static_cast<size_t>(sm.detail_tex_id) < tex_has_alpha.size())
                    ? (tex_has_alpha[static_cast<size_t>(sm.detail_tex_id)] != 0) : false;
                gsm.cutout_uses_detail_alpha = (sm.alpha_test || sm.is_decal_overlay) && (sm.detail_tex_id >= 0) && !diff_has_a && det_has_a;
                const std::string norm_lo = ToLowerStr(sm.normal_tex_path);
                gsm.normal_is_object_space = (norm_lo.find("_b_os") != std::string::npos) ||
                                             (norm_lo.find("_os.") != std::string::npos);
                const std::string mat_lo = ToLowerStr(sm.material_name);
                const std::string tex_lo = ToLowerStr(sm.diffuse_tex_path);
                if (!gsm.is_rotor_blur) {
                    const bool mentions_blur = (mat_lo.find("blur") != std::string::npos) ||
                                               (tex_lo.find("blur") != std::string::npos);
                    const bool mentions_rotor = mesh_is_rotor ||
                                                (mat_lo.find("rotor") != std::string::npos) ||
                                                (tex_lo.find("rotor") != std::string::npos);
                    if (mentions_rotor && (mentions_blur || sm.alpha_blend)) {
                        gsm.is_rotor_blur = true;
                    }
                }
                if (mesh_is_cockpit && !gsm.is_rotor_blur && !gsm.alpha_blend && !gsm.is_optic_glass && !gsm.is_decal_overlay) {
                    const bool mentions_glass = (mat_lo.find("glass") != std::string::npos) ||
                                                (mat_lo.find("canopy") != std::string::npos) ||
                                                (mat_lo.find("windshield") != std::string::npos) ||
                                                (tex_lo.find("glass") != std::string::npos) ||
                                                (tex_lo.find("canopy") != std::string::npos);
                    if (mentions_glass) {
                        gsm.alpha_blend = true;
                        gsm.double_sided = true;
                    }
                }
                if (gsm.is_decal_overlay) {
                    gsm.alpha_blend = true;
                    gsm.alpha_test = false;
                    gsm.is_rigid_cutout = false;
                    dst_has_translucent = true;
                }
                if (gsm.is_optic_glass) {
                    gsm.alpha_blend = true;
                    gsm.alpha_test = false;
                    gsm.double_sided = true;
                }
                if (gsm.is_rotor_blur) {
                    gsm.alpha_blend = true;
                    gsm.double_sided = true;
                }
                if (gsm.alpha_blend || gsm.is_rotor_blur || gsm.is_optic_glass || gsm.is_decal_overlay) {
                    dst_has_translucent = true;
                }
                if (gsm.alpha_test && !gsm.is_decal_overlay) {
                    auto has_any_substr = [](const std::string& s, std::initializer_list<const char*> keys) -> bool {
                        for (const char* k : keys) {
                            if (s.find(k) != std::string::npos) return true;
                        }
                        return false;
                    };
                    auto has_any_tok = [](const std::string& s, std::initializer_list<const char*> keys) -> bool {
                        for (const char* k : keys) {
                            if (has_token_ci(s, k)) return true;
                        }
                        return false;
                    };
                    const bool mentions_foliage =
                        (sm.material_class == MaterialClass::Foliage) ||
                        has_any_substr(mesh_lo, {"palm", "foliage", "vegetation", "bamboo", "cypress", "jungle", "leaves", "vine", "treeparis", "treepark", "treebush", "pottedplant", "aspen", "linden", "beech", "poplar", "eucalyptus"}) ||
                        has_any_substr(tex_lo,  {"palm", "foliage", "vegetation", "bamboo", "cypress", "jungle", "leaves", "vine"}) ||
                        has_any_substr(mat_lo,  {"palm", "foliage", "leaves"}) ||
                        has_any_tok(mesh_lo, {"tree", "veg", "pine", "oak", "bush", "leaf", "fern", "plant", "grass", "branch", "frond", "shrub", "hedge", "ivy", "olive"}) ||
                        has_any_tok(tex_lo,  {"tree", "veg", "pine", "oak", "bush", "leaf", "fern", "plant", "grass", "branch", "frond", "shrub", "hedge", "ivy"}) ||
                        has_any_tok(mat_lo,  {"tree", "leaf", "bush", "vine"});
                    const bool mentions_rigid =
                        has_any_tok(mesh_lo, {"fence", "wire", "grate", "ladder", "rail", "chain", "barbed", "cage", "gate", "antenna", "radar", "crane", "scaffold", "sign", "shutter", "door", "ticket", "window", "catwalk", "booth", "escalator", "cloth", "barricade", "board", "glass", "bridge", "hangar", "bunker", "tower", "carrier", "ship", "boat", "house", "wall", "building"}) ||
                        has_any_tok(tex_lo,  {"fence", "wire", "grate", "ladder", "rail", "chain", "barbed", "cage", "gate", "antenna", "radar", "crane", "scaffold", "sign", "shutter", "door", "ticket", "window", "catwalk", "glass", "cloth"}) ||
                        has_any_tok(mat_lo,  {"fence", "wire", "grate", "ladder", "rail", "scaffold", "sign", "shutter", "door", "ticket", "window", "catwalk", "glass", "decal"}) ||
                        has_any_substr(mesh_lo, {"wirefence", "chainlink", "subwaytrain", "subwaygate", "subwaydisplay", "metrosign", "parisfacade", "storefront", "windowprotector", "metalshutter", "metaldoor", "woodenboard", "osbboard", "crowdcontrol", "fenceparc"}) ||
                        has_any_substr(tex_lo,  {"subway", "metrosign", "parisfacade", "storefront"});
                    gsm.is_rigid_cutout = (mentions_rigid || gsm.cutout_uses_detail_alpha || gsm.alpha_test) && !mentions_foliage;
                    gsm.double_sided = sm.double_sided || mentions_foliage;
                }
                gsm.base_color = sm.base_color;
                dst_sms.push_back(gsm);
            }
        };
        populate_submeshes(lm.submeshes, gm.submeshes, gm.has_translucent);

        gm.lod_count = 1u;
        const size_t max_extra = std::min<size_t>(lm.extra_lods.size(), 3u);
        for (size_t li = 0u; li < max_extra; ++li) {
            const MeshLodLevel& slod = lm.extra_lods[li];
            if (!slod.valid()) continue;
            GpuMeshLod dlod{};
            D3D11_BUFFER_DESC lvbd{};
            lvbd.ByteWidth = static_cast<UINT>(slod.vertices.size() * sizeof(MeshVertex));
            lvbd.Usage = D3D11_USAGE_IMMUTABLE;
            lvbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA lvinit{slod.vertices.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&lvbd, &lvinit, &dlod.vb))) continue;

            D3D11_BUFFER_DESC libd{};
            libd.ByteWidth = static_cast<UINT>(slod.indices.size() * sizeof(uint32_t));
            libd.Usage = D3D11_USAGE_IMMUTABLE;
            libd.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA liinit{slod.indices.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&libd, &liinit, &dlod.ib))) continue;

            dlod.vertex_count = static_cast<uint32_t>(slod.vertices.size());
            dlod.index_count = static_cast<uint32_t>(slod.indices.size());
            if (slod.graph_vertices.size() == slod.vertices.size()) upload_graph_vertices(slod.graph_vertices, dlod.graph_vb);
            if (slod.skinning_valid()) {
                D3D11_BUFFER_DESC lsbd{};
                lsbd.ByteWidth = static_cast<UINT>(slod.skin_vertices.size() * sizeof(SkinVertexData));
                lsbd.Usage = D3D11_USAGE_IMMUTABLE;
                lsbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                D3D11_SUBRESOURCE_DATA lsinit{slod.skin_vertices.data(), 0, 0};
                if (SUCCEEDED(device->CreateBuffer(&lsbd, &lsinit, &dlod.skin_vb))) {
                    dlod.has_skinning = true;
                }
            }
            populate_submeshes(slod.submeshes, dlod.submeshes, dlod.has_translucent);
            if (slod.submeshes.empty() && dlod.submeshes.empty() && dlod.index_count > 0u) {
                GpuSubMesh fallback_sm{};
                fallback_sm.index_offset = 0u;
                fallback_sm.index_count = dlod.index_count;
                dlod.submeshes.push_back(fallback_sm);
            }
            if (dlod.valid()) {
                gm.extra_lods[li] = std::move(dlod);
                ++gm.lod_count;
            }
        }
        return gm;
    }

    ID3D11ShaderResourceView* GetTexOrWhite(int32_t tex_id) const {
        const auto& textures = *draw_textures;
        if (tex_id >= 0 && static_cast<size_t>(tex_id) < textures.size() && textures[tex_id]) {
            return textures[tex_id].Get();
        }
        return white_srv.Get();
    }

    ID3D11ShaderResourceView* GetTexOrNull(int32_t tex_id) const {
        const auto& textures = *draw_textures;
        if (tex_id >= 0 && static_cast<size_t>(tex_id) < textures.size() && textures[tex_id]) {
            return textures[tex_id].Get();
        }
        return nullptr;
    }

    ID3D11ShaderResourceView* GetTexOrNeutralSpec(int32_t tex_id) const {
        if (auto* p = GetTexOrNull(tex_id)) return p;
        return neutral_spec_srv.Get();
    }

    TextureFormat GetTexFormat(int32_t tex_id) const {
        const auto& formats = *draw_formats;
        if (tex_id >= 0 && static_cast<size_t>(tex_id) < formats.size()) {
            return formats[static_cast<size_t>(tex_id)];
        }
        return TextureFormat::Unknown;
    }

    void BuildSubMeshPbrParams(const GpuSubMesh& sm, Vec4& out_extra, Vec4& out_flags, Vec4* out_extra2 = nullptr) const {
        const bool has_norm = (GetTexOrNull(sm.normal_tex_id) != nullptr);
        const TextureFormat nfmt = GetTexFormat(sm.normal_tex_id);
        float norm_mode = 0.0f;
        if (has_norm) {
            if (nfmt == TextureFormat::BC5) norm_mode = 2.0f;
            else if (nfmt == TextureFormat::BC1) norm_mode = 3.0f;
            else norm_mode = 1.0f;
        }
        const bool has_spec = (GetTexOrNull(sm.specular_tex_id) != nullptr);
        const bool spec_bc4 = has_spec && (GetTexFormat(sm.specular_tex_id) == TextureFormat::BC4);
        const bool has_det  = (GetTexOrNull(sm.detail_tex_id) != nullptr);
        out_extra = {
            static_cast<float>(static_cast<uint8_t>(sm.material_class)),
            sm.roughness_scale,
            sm.metallic_scale,
            norm_mode
        };
        out_flags = {
            has_spec ? 1.0f : 0.0f,
            spec_bc4 ? 1.0f : 0.0f,
            has_norm ? 1.0f : 0.0f,
            sm.normal_uses_uv1 ? 1.0f : 0.0f
        };
        if (out_extra2) {
            *out_extra2 = {
                has_det ? 1.0f : 0.0f,
                sm.cutout_uses_detail_alpha ? 1.0f : 0.0f,
                0.0f,
                0.0f
            };
        }
    }

    bool CreateSizeDependentTargets(uint32_t w, uint32_t h, std::string* out_err) {
        width = std::max(64u, w);
        height = std::max(64u, h);

        backbuffer_rtv.Reset();
        last_frame_tex.Reset();
        hdr_tex.Reset();
        hdr_rtv.Reset();
        hdr_srv.Reset();
        depth_tex.Reset();
        depth_dsv.Reset();
        depth_srv.Reset();
        opaque_scene_tex.Reset();
        opaque_scene_srv.Reset();
        opaque_depth_tex.Reset();
        opaque_depth_srv.Reset();
        cloud_tex.Reset();
        cloud_rtv.Reset();
        cloud_srv.Reset();
        for (int i = 0; i < 2; ++i) {
            ssao_tex[i].Reset();
            ssao_rtv[i].Reset();
            ssao_srv[i].Reset();
            bloom_tex[i].Reset();
            bloom_rtv[i].Reset();
            bloom_srv[i].Reset();
            taa_tex[i].Reset();
            taa_rtv[i].Reset();
            taa_srv[i].Reset();
        }
        taa_history_valid = false;

        ComPtr<ID3D11Texture2D> bb;
        if (FAILED(swapchain->GetBuffer(0, IID_PPV_ARGS(&bb)))) {
            if (out_err) *out_err = "Failed to acquire swapchain backbuffer.";
            return false;
        }
        if (FAILED(device->CreateRenderTargetView(bb.Get(), nullptr, &backbuffer_rtv))) {
            if (out_err) *out_err = "Failed to create backbuffer RTV.";
            return false;
        }

        // GPU copy target for reliable Flip-Model screenshots
        D3D11_TEXTURE2D_DESC bb_desc{};
        bb->GetDesc(&bb_desc);
        bb_desc.BindFlags = 0;
        bb_desc.Usage = D3D11_USAGE_DEFAULT;
        bb_desc.CPUAccessFlags = 0;
        bb_desc.MiscFlags = 0;
        device->CreateTexture2D(&bb_desc, nullptr, &last_frame_tex);

        // 16-bit float HDR Scene Target
        D3D11_TEXTURE2D_DESC hd{};
        hd.Width = width;
        hd.Height = height;
        hd.MipLevels = 1;
        hd.ArraySize = 1;
        hd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        hd.SampleDesc.Count = 1;
        hd.Usage = D3D11_USAGE_DEFAULT;
        hd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&hd, nullptr, &hdr_tex)) ||
            FAILED(device->CreateRenderTargetView(hdr_tex.Get(), nullptr, &hdr_rtv)) ||
            FAILED(device->CreateShaderResourceView(hdr_tex.Get(), nullptr, &hdr_srv))) {
            if (out_err) *out_err = "Failed to create HDR R16G16B16A16_FLOAT render target.";
            return false;
        }

        // Depth Buffer (R32_TYPELESS -> D32_FLOAT DSV + R32_FLOAT SRV for Half-Res SSAO!)
        D3D11_TEXTURE2D_DESC dd{};
        dd.Width = width;
        dd.Height = height;
        dd.MipLevels = 1;
        dd.ArraySize = 1;
        dd.Format = DXGI_FORMAT_R32_TYPELESS;
        dd.SampleDesc.Count = 1;
        dd.Usage = D3D11_USAGE_DEFAULT;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&dd, nullptr, &depth_tex))) {
            if (out_err) *out_err = "Failed to create R32_TYPELESS depth buffer.";
            return false;
        }
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
        dsvd.Format = DXGI_FORMAT_D32_FLOAT;
        dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC dsrvd{};
        dsrvd.Format = DXGI_FORMAT_R32_FLOAT;
        dsrvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        dsrvd.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateDepthStencilView(depth_tex.Get(), &dsvd, &depth_dsv)) ||
            FAILED(device->CreateShaderResourceView(depth_tex.Get(), &dsrvd, &depth_srv))) {
            if (out_err) *out_err = "Failed to create depth DSV/SRV.";
            return false;
        }

        // Half-Res SSAO + Bilateral Blur Ping-Pong Targets (R8_UNORM)
        ssao_w = std::max(32u, width / 2);
        ssao_h = std::max(32u, height / 2);
        D3D11_TEXTURE2D_DESC aod{};
        aod.Width = ssao_w;
        aod.Height = ssao_h;
        aod.MipLevels = 1;
        aod.ArraySize = 1;
        aod.Format = DXGI_FORMAT_R8_UNORM;
        aod.SampleDesc.Count = 1;
        aod.Usage = D3D11_USAGE_DEFAULT;
        aod.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (int i = 0; i < 2; ++i) {
            if (FAILED(device->CreateTexture2D(&aod, nullptr, &ssao_tex[i])) ||
                FAILED(device->CreateRenderTargetView(ssao_tex[i].Get(), nullptr, &ssao_rtv[i])) ||
                FAILED(device->CreateShaderResourceView(ssao_tex[i].Get(), nullptr, &ssao_srv[i]))) {
                if (out_err) *out_err = "Failed to create Half-Res SSAO targets.";
                return false;
            }
        }

        // Half-res Bloom Ping-Pong Targets
        bloom_w = std::max(32u, width / 2);
        bloom_h = std::max(32u, height / 2);
        D3D11_TEXTURE2D_DESC bd = hd;
        bd.Width = bloom_w;
        bd.Height = bloom_h;
        for (int i = 0; i < 2; ++i) {
            if (FAILED(device->CreateTexture2D(&bd, nullptr, &bloom_tex[i])) ||
                FAILED(device->CreateRenderTargetView(bloom_tex[i].Get(), nullptr, &bloom_rtv[i])) ||
                FAILED(device->CreateShaderResourceView(bloom_tex[i].Get(), nullptr, &bloom_srv[i]))) {
                if (out_err) *out_err = "Failed to create HDR bloom targets.";
                return false;
            }
        }

        // Sprint 15: Opaque Scene & Depth snapshots (for SSR + WetStormSSR + TAA)
        {
            D3D11_TEXTURE2D_DESC osd = hd;
            osd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&osd, nullptr, &opaque_scene_tex)) ||
                FAILED(device->CreateShaderResourceView(opaque_scene_tex.Get(), nullptr, &opaque_scene_srv))) {
                if (out_err) *out_err = "Failed to create opaque scene SSR texture.";
                return false;
            }

            D3D11_TEXTURE2D_DESC odd = dd;
            odd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&odd, nullptr, &opaque_depth_tex)) ||
                FAILED(device->CreateShaderResourceView(opaque_depth_tex.Get(), &dsrvd, &opaque_depth_srv))) {
                if (out_err) *out_err = "Failed to create opaque depth SSR/TAA texture.";
                return false;
            }
        }

        // Sprint 15: Half-Res 3D Volumetric Clouds Target (RGBA16F: rgb = radiance, a = transmittance)
        cloud_w = std::max(32u, width / 2);
        cloud_h = std::max(32u, height / 2);
        {
            D3D11_TEXTURE2D_DESC cd = hd;
            cd.Width = cloud_w;
            cd.Height = cloud_h;
            if (FAILED(device->CreateTexture2D(&cd, nullptr, &cloud_tex)) ||
                FAILED(device->CreateRenderTargetView(cloud_tex.Get(), nullptr, &cloud_rtv)) ||
                FAILED(device->CreateShaderResourceView(cloud_tex.Get(), nullptr, &cloud_srv))) {
                if (out_err) *out_err = "Failed to create half-res volumetric clouds target.";
                return false;
            }
        }

        // Sprint 15: Full-Res TAA Ping-Pong History Targets (RGBA16F)
        for (int i = 0; i < 2; ++i) {
            if (FAILED(device->CreateTexture2D(&hd, nullptr, &taa_tex[i])) ||
                FAILED(device->CreateRenderTargetView(taa_tex[i].Get(), nullptr, &taa_rtv[i])) ||
                FAILED(device->CreateShaderResourceView(taa_tex[i].Get(), nullptr, &taa_srv[i]))) {
                if (out_err) *out_err = "Failed to create full-res TAA history targets.";
                return false;
            }
        }

        return true;
    }

    void Present() {
        if (picture.vertical_sync) swapchain->Present(1, 0u);
        else swapchain->Present(0, allow_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0u);
    }

    void SetAnisotropy(uint32_t most) {
        for (ComPtr<ID3D11SamplerState>* s : { std::addressof(samp_aniso_wrap), std::addressof(samp_aniso_clamp) }) {
            if (!*s) continue;
            D3D11_SAMPLER_DESC d{};
            (*s)->GetDesc(&d);
            if (d.MaxAnisotropy == most) continue;
            d.MaxAnisotropy = most;
            ComPtr<ID3D11SamplerState> changed;
            if (SUCCEEDED(device->CreateSamplerState(&d, &changed))) *s = changed;
        }
        tc_fx.SetAnisotropy(device.Get(), most);
    }

    void SetPicture(const PictureOptions& options) {
        picture = options;
        shadow_level = ShadowsAt(options.shadows);
        D3D11_TEXTURE2D_DESC d{};
        if (shadow_tex) shadow_tex->GetDesc(&d);
        if (shadow_tex && d.Width != shadow_level.map_size) {
            shadow_srv.Reset();
            for (auto& v : shadow_dsv) v.Reset();
            shadow_tex.Reset();
            CreateShadowMap(nullptr);
        }
        kept_cascades = {};
        SetAnisotropy(options.anisotropic);
        MeshDetail() = MeshSizeAt(options.meshes);
        tc.look.SetPicture(options);
        tc_ground.SetShareOfScatter(DecorationAt(options.decoration));
    }

    bool CreateShadowMap(std::string* out_err) {
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = shadow_level.map_size;
        sd.Height = shadow_level.map_size;
        sd.MipLevels = 1;
        sd.ArraySize = kShadowCascadeCount;
        sd.Format = DXGI_FORMAT_R32_TYPELESS;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_DEFAULT;
        sd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&sd, nullptr, &shadow_tex))) {
            if (out_err) *out_err = "Failed to create 3-Cascade 2048x2048x3 CSM shadow map array.";
            return false;
        }

        for (uint32_t c = 0; c < kShadowCascadeCount; ++c) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
            dsvd.Format = DXGI_FORMAT_D32_FLOAT;
            dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
            dsvd.Texture2DArray.MipSlice = 0;
            dsvd.Texture2DArray.FirstArraySlice = c;
            dsvd.Texture2DArray.ArraySize = 1;
            if (FAILED(device->CreateDepthStencilView(shadow_tex.Get(), &dsvd, &shadow_dsv[c]))) {
                if (out_err) *out_err = "Failed to create CSM shadow cascade DSV.";
                return false;
            }
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_R32_FLOAT;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        srvd.Texture2DArray.MostDetailedMip = 0;
        srvd.Texture2DArray.MipLevels = 1;
        srvd.Texture2DArray.FirstArraySlice = 0;
        srvd.Texture2DArray.ArraySize = kShadowCascadeCount;
        if (FAILED(device->CreateShaderResourceView(shadow_tex.Get(), &srvd, &shadow_srv))) {
            if (out_err) *out_err = "Failed to create CSM shadow map SRV.";
            return false;
        }
        return true;
    }

    bool CreateStatesAndBuffers(std::string* out_err) {
        // Samplers (16x Anisotropic + Shadow PCF Comparison)
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_ANISOTROPIC;
        sd.MaxAnisotropy = 16;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sd, &samp_aniso_wrap))) return false;

        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(device->CreateSamplerState(&sd, &samp_aniso_clamp))) return false;

        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.MaxAnisotropy = 1;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        if (FAILED(device->CreateSamplerState(&sd, &samp_linear_wrap))) return false;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(device->CreateSamplerState(&sd, &samp_linear_clamp))) return false;

        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (FAILED(device->CreateSamplerState(&sd, &samp_point_clamp))) return false;

        D3D11_SAMPLER_DESC pcs{};
        pcs.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        pcs.AddressU = pcs.AddressV = pcs.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        pcs.BorderColor[0] = pcs.BorderColor[1] = pcs.BorderColor[2] = pcs.BorderColor[3] = 1.0f;
        pcs.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        pcs.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&pcs, &samp_shadow_pcf))) return false;

        // Rasterizer states
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_BACK;
        rd.FrontCounterClockwise = FALSE;
        rd.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_cull_back))) return false;

        rd.CullMode = D3D11_CULL_NONE;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_no_cull))) return false;

        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthBias = 60;
        rd.SlopeScaledDepthBias = 1.8f;
        rd.DepthBiasClamp = 0.01f;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_shadow))) return false;
        // TC levels: a bias that grows with the slope would push the sides of a car away from the sun by metres
        rd.DepthBias = 0;
        rd.SlopeScaledDepthBias = 0.0f;
        rd.DepthBiasClamp = 0.0f;
        // What stands further towards the sun than a map reaches (a tower three streets away) still throws its shadow into it
        rd.DepthClipEnable = FALSE;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_shadow_exact))) return false;
        rd.DepthClipEnable = TRUE;

        // Negative depth bias for terrain-hugging scorch craters (zero z-fighting!)
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthBias = -120;
        rd.SlopeScaledDepthBias = -1.5f;
        rd.DepthBiasClamp = -0.02f;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_decal))) return false;

        // R1.2: Terrain-draped PBR road ribbons
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthBias = -48;
        rd.SlopeScaledDepthBias = -1.2f;
        rd.DepthBiasClamp = -0.002f;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_road))) return false;

        // R2.3: Depth-biased StaticMesh decal overlays (dirt, cracks, graffiti)
        rd.CullMode = D3D11_CULL_BACK;
        rd.DepthBias = -64;
        rd.SlopeScaledDepthBias = -1.5f;
        rd.DepthBiasClamp = -0.002f;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_mesh_decal_cull))) return false;

        rd.CullMode = D3D11_CULL_NONE;
        if (FAILED(device->CreateRasterizerState(&rd, &rs_mesh_decal_nocull))) return false;

        // Depth-stencil states (R2.6: strict LESS on default opaque pass; LESS_EQUAL for road/read-only/sky)
        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable = TRUE;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dsd.DepthFunc = D3D11_COMPARISON_LESS;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dss_default))) return false;

        dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dss_road))) return false;

        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dss_read_only))) return false;

        dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dss_sky))) return false;

        dsd.DepthEnable = FALSE;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dss_disabled))) return false;

        // Blend states
        D3D11_BLEND_DESC bsd{};
        bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&bsd, &bs_opaque))) return false;

        bsd.RenderTarget[0].BlendEnable = TRUE;
        bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bsd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bsd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bsd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        if (FAILED(device->CreateBlendState(&bsd, &bs_alpha))) return false;

        bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bsd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        if (FAILED(device->CreateBlendState(&bsd, &bs_additive))) return false;

        bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        if (FAILED(device->CreateBlendState(&bsd, &bs_premul))) return false;

        // Multiplicative blend for Half-Res SSAO application onto HDR scene target
        bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
        bsd.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
        bsd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        if (FAILED(device->CreateBlendState(&bsd, &bs_multiply))) return false;

        // Volumetric Cloud Composite blend: out = cloud.rgb * 1 + scene.rgb * cloud.a (transmittance!)
        bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA;
        bsd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        bsd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        if (FAILED(device->CreateBlendState(&bsd, &bs_cloud_composite))) return false;

        // Constant buffers
        auto make_cb = [&](UINT bytes, ComPtr<ID3D11Buffer>& out) {
            D3D11_BUFFER_DESC cbd{};
            cbd.ByteWidth = (bytes + 15u) & ~15u;
            cbd.Usage = D3D11_USAGE_DYNAMIC;
            cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            return SUCCEEDED(device->CreateBuffer(&cbd, nullptr, &out));
        };
        if (!make_cb(sizeof(FrameCBData), frame_cb) ||
            !make_cb(sizeof(ObjectCBData), object_cb) ||
            !make_cb(sizeof(ShadowCBData), shadow_cb) ||
            !make_cb(sizeof(DynamicLightsCBData), dynamic_lights_cb) ||
            !make_cb(sizeof(SsaoCBData), ssao_cb) ||
            !make_cb(sizeof(PostCBData), post_cb) ||
            !make_cb(sizeof(TaaCBData), taa_cb)) {
            if (out_err) *out_err = "Failed to create constant buffers.";
            return false;
        }

        // Dynamic GPU Instance Buffers (Zero-copy for Soldiers, Tracers, Particles, Scorch Decals!)
        auto make_dyn_vb = [&](UINT bytes, ComPtr<ID3D11Buffer>& out) {
            D3D11_BUFFER_DESC vbd{};
            vbd.ByteWidth = bytes;
            vbd.Usage = D3D11_USAGE_DYNAMIC;
            vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            return SUCCEEDED(device->CreateBuffer(&vbd, nullptr, &out));
        };
        if (!make_dyn_vb(kMaxSoldiers * sizeof(SoldierInstance), soldier_inst_vb) ||
            !make_dyn_vb(kMaxSoldiers * sizeof(StaticInstanceGPU), tp_weapon_inst_vb) ||
            !make_dyn_vb(kMaxTracers * sizeof(TracerInstance), tracer_inst_vb) ||
            !make_dyn_vb(kMaxParticles * sizeof(ParticleInstance), particle_inst_vb) ||
            !make_dyn_vb(kMaxScorchDecals * sizeof(ScorchDecal), scorch_inst_vb) ||
            !make_dyn_vb(kMaxBulletDecals * sizeof(BulletDecalInstance), bullet_decal_inst_vb) ||
            !make_dyn_vb(kMaxDebrisChunks * sizeof(StaticInstanceGPU), debris_inst_vb) ||
            !make_dyn_vb(2048 * sizeof(StaticInstanceGPU), dynamic_static_inst_vb) ||
            !make_dyn_vb(1024 * sizeof(StaticInstanceGPU), skinned_draw_inst_vb) ||
            !make_dyn_vb(64 * sizeof(StaticInstanceGPU), grenade_glint_inst_vb) ||
            !make_dyn_vb(8 * sizeof(StaticInstanceGPU), fp_inst_vb)) {
            if (out_err) *out_err = "Failed to create dynamic GPU instance buffers.";
            return false;
        }
        skinned_draw_inst_cap = 1024u;
        {
            SkinVertexData dummy_sv{};
            dummy_sv.bone_weights[0] = 255;
            D3D11_BUFFER_DESC dsbd{};
            dsbd.ByteWidth = sizeof(SkinVertexData);
            dsbd.Usage = D3D11_USAGE_IMMUTABLE;
            dsbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA dsinit{&dummy_sv, 0, 0};
            if (FAILED(device->CreateBuffer(&dsbd, &dsinit, &dummy_skin_vb))) return false;
        }
        {
            Mat4 id_mat = Mat4::identity();
            SoldierSkinMetaGpu def_meta{};
            if (!EnsureStructuredBufferSRV(64u, sizeof(Mat4), bone_palette_buf, bone_palette_srv, bone_palette_cap, &id_mat, 1u) ||
                !EnsureStructuredBufferSRV(64u, sizeof(SoldierSkinMetaGpu), soldier_skin_meta_buf, soldier_skin_meta_srv, soldier_skin_meta_cap, &def_meta, 1u)) {
                if (out_err) *out_err = "Failed to create DX11 skinning palette SRVs.";
                return false;
            }
        }
        {
            StaticInstanceGPU road_inst = MakeStaticInstance(Mat4::identity(), {1.0f, 1.0f, 1.0f, -1.0f});
            D3D11_BUFFER_DESC rbd{};
            rbd.ByteWidth = sizeof(StaticInstanceGPU);
            rbd.Usage = D3D11_USAGE_IMMUTABLE;
            rbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA rinit{&road_inst, 0, 0};
            if (FAILED(device->CreateBuffer(&rbd, &rinit, &road_inst_vb))) return false;
        }

        // Build 3-plane crossed tuft geometry for GPU-instanced swaying grass & ferns!
        {
            std::vector<UndergrowthVertex> uverts;
            std::vector<uint16_t> uidx;
            const float half_w = 0.52f;
            const float height_h = 0.92f;
            for (int p = 0; p < 3; ++p) {
                float a = static_cast<float>(p) * (kPi / 3.0f);
                float cx = std::cos(a);
                float sz = std::sin(a);
                float nx = -sz;
                float nz = cx;
                uint16_t base = static_cast<uint16_t>(uverts.size());
                // Bottom-left, bottom-right, top-right (slightly flared), top-left (slightly flared)
                uverts.push_back({{-cx * half_w, 0.0f, -sz * half_w}, {nx, 0.45f, nz}, {0.0f, 1.0f}});
                uverts.push_back({{ cx * half_w, 0.0f,  sz * half_w}, {nx, 0.45f, nz}, {1.0f, 1.0f}});
                uverts.push_back({{ cx * half_w * 1.12f, height_h, sz * half_w * 1.12f}, {nx, 0.85f, nz}, {1.0f, 0.0f}});
                uverts.push_back({{-cx * half_w * 1.12f, height_h, -sz * half_w * 1.12f}, {nx, 0.85f, nz}, {0.0f, 0.0f}});
                uidx.push_back(base + 0); uidx.push_back(base + 1); uidx.push_back(base + 2);
                uidx.push_back(base + 0); uidx.push_back(base + 2); uidx.push_back(base + 3);
            }
            D3D11_BUFFER_DESC uvb{};
            uvb.ByteWidth = static_cast<UINT>(uverts.size() * sizeof(UndergrowthVertex));
            uvb.Usage = D3D11_USAGE_IMMUTABLE;
            uvb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA uvd{uverts.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&uvb, &uvd, &undergrowth_vb))) return false;

            D3D11_BUFFER_DESC uib{};
            uib.ByteWidth = static_cast<UINT>(uidx.size() * sizeof(uint16_t));
            uib.Usage = D3D11_USAGE_IMMUTABLE;
            uib.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA uid{uidx.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&uib, &uid, &undergrowth_ib))) return false;
            undergrowth_index_count = static_cast<uint32_t>(uidx.size());
        }

        // Build 7x7 subdivided unit grid ([-1,1]^2) for terrain-hugging explosion scorch craters!
        {
            constexpr uint32_t kGrid = 7;
            std::vector<Vec2> sverts;
            sverts.reserve(kGrid * kGrid);
            for (uint32_t z = 0; z < kGrid; ++z) {
                float fz = (static_cast<float>(z) / static_cast<float>(kGrid - 1)) * 2.0f - 1.0f;
                for (uint32_t x = 0; x < kGrid; ++x) {
                    float fx = (static_cast<float>(x) / static_cast<float>(kGrid - 1)) * 2.0f - 1.0f;
                    sverts.push_back({fx, fz});
                }
            }
            std::vector<uint16_t> sidx;
            sidx.reserve((kGrid - 1) * (kGrid - 1) * 6);
            for (uint32_t z = 0; z < kGrid - 1; ++z) {
                for (uint32_t x = 0; x < kGrid - 1; ++x) {
                    uint16_t i00 = static_cast<uint16_t>(z * kGrid + x);
                    uint16_t i10 = static_cast<uint16_t>(i00 + 1);
                    uint16_t i01 = static_cast<uint16_t>(i00 + kGrid);
                    uint16_t i11 = static_cast<uint16_t>(i01 + 1);
                    sidx.push_back(i00); sidx.push_back(i01); sidx.push_back(i10);
                    sidx.push_back(i10); sidx.push_back(i01); sidx.push_back(i11);
                }
            }
            D3D11_BUFFER_DESC svb{};
            svb.ByteWidth = static_cast<UINT>(sverts.size() * sizeof(Vec2));
            svb.Usage = D3D11_USAGE_IMMUTABLE;
            svb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA svd{sverts.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&svb, &svd, &scorch_vb))) return false;

            D3D11_BUFFER_DESC sib{};
            sib.ByteWidth = static_cast<UINT>(sidx.size() * sizeof(uint16_t));
            sib.Usage = D3D11_USAGE_IMMUTABLE;
            sib.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA sid{sidx.data(), 0, 0};
            if (FAILED(device->CreateBuffer(&sib, &sid, &scorch_ib))) return false;
            scorch_index_count = static_cast<uint32_t>(sidx.size());
        }

        // Shared Billboard Quads for Particles ([-1,1]^2) & Tracers ([0,1]x[-1,1])
        const Vec2 particle_corners[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const Vec2 tracer_corners[4]   = {{ 0, -1}, {1, -1}, {1, 1}, { 0, 1}};
        const uint16_t quad_idx[6]     = {0, 1, 2, 0, 2, 3};

        D3D11_BUFFER_DESC qbd{};
        qbd.ByteWidth = sizeof(particle_corners);
        qbd.Usage = D3D11_USAGE_IMMUTABLE;
        qbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA qd1{particle_corners, 0, 0};
        D3D11_SUBRESOURCE_DATA qd2{tracer_corners, 0, 0};
        if (FAILED(device->CreateBuffer(&qbd, &qd1, &quad_vb)) ||
            FAILED(device->CreateBuffer(&qbd, &qd2, &tracer_quad_vb))) return false;

        D3D11_BUFFER_DESC qib{};
        qib.ByteWidth = sizeof(quad_idx);
        qib.Usage = D3D11_USAGE_IMMUTABLE;
        qib.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA qi{quad_idx, 0, 0};
        if (FAILED(device->CreateBuffer(&qib, &qi, &quad_ib))) return false;

        white_srv = CreateSolidTexture(255, 255, 255, 255);
        flat_normal_srv = CreateSolidTexture(128, 128, 255, 255);
        black_srv = CreateSolidTexture(0, 0, 0, 255);
        neutral_detail_srv = CreateSolidTexture(204, 204, 204, 255); // 0.80 * 1.25 = 1.00 identity fallback
        neutral_spec_srv = CreateSolidTexture(107, 190, 97, 255);    // R=0.42, G=0.75, B=0.38 neutral PBR fallback
        return white_srv && flat_normal_srv && neutral_detail_srv && neutral_spec_srv;
    }

    bool CompileAllShaders(std::string* out_err) {
        ShaderWants wants;
        t_shader_wants = &wants;
        if (MakeShaders(out_err)) { t_shader_wants = nullptr; return true; }
        if (wants.missed) {
            wants.note = true;
            MakeShaders(out_err);
        }
        t_shader_wants = nullptr;
        if (!wants.jobs.empty()) {
            std::atomic<size_t> next{ 0u }, done{ 0u };
            std::vector<std::thread> crew;
            const size_t hands = std::min<size_t>(std::clamp(std::thread::hardware_concurrency(), 2u, 32u), wants.jobs.size());
            for (size_t i = 0u; i < hands; ++i) crew.emplace_back([&] {
                for (size_t k = next++; k < wants.jobs.size(); k = next++) {
                    ComPtr<ID3DBlob> code; // it stays in the cache; what is wrong with a shader is told below
                    CompileShader(wants.jobs[k].source, wants.jobs[k].entry.c_str(), wants.jobs[k].profile.c_str(), code, nullptr);
                    ++done;
                }
            });
            while (done < wants.jobs.size()) {
                if (ShowPreparing()) ShowPreparing()(static_cast<float>(done) / static_cast<float>(wants.jobs.size()));
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
            for (std::thread& t : crew) t.join();
            std::printf("[DX11] %zu shaders made anew\n", wants.jobs.size());
        }
        return MakeShaders(out_err);
    }

    bool MakeShaders(std::string* out_err) {
        const std::string common = shaders::CommonWithLook();
        ComPtr<ID3DBlob> vs_blob, ps_blob;

        // 1. Sky
        {
            std::string src = common + shaders::kSkyBody;
            if (!CompileShader(src, "SkyVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "SkyPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &sky_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &sky_ps))) return false;
        }

        // 2. Terrain
        {
            std::string src = common + shaders::kTerrainBody;
            ComPtr<ID3DBlob> sh_blob;
            if (!CompileShader(src, "TerrainVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "TerrainShadowVS", "vs_5_0", sh_blob, out_err) ||
                !CompileShader(src, "TerrainPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &terrain_vs)) ||
                FAILED(device->CreateVertexShader(sh_blob->GetBufferPointer(), sh_blob->GetBufferSize(), nullptr, &terrain_shadow_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &terrain_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &terrain_layout))) return false;
        }

        // 3. Water
        {
            std::string src = common + shaders::kWaterBody;
            if (!CompileShader(src, "WaterVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "WaterPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &water_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &water_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &water_layout))) return false;
        }

        // 4. Instanced Static Meshes & Vehicles
        {
            std::string src = common + shaders::kStaticBody;
            ComPtr<ID3DBlob> sh_vs, sh_ps, decal_ps;
            if (!CompileShader(src, "StaticVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "StaticShadowVS", "vs_5_0", sh_vs, out_err) ||
                !CompileShader(src, "StaticPS", "ps_5_0", ps_blob, out_err) ||
                !CompileShader(src, "MeshDecalPS", "ps_5_0", decal_ps, out_err) ||
                !CompileShader(src, "StaticShadowPS", "ps_5_0", sh_ps, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &static_vs)) ||
                FAILED(device->CreateVertexShader(sh_vs->GetBufferPointer(), sh_vs->GetBufferSize(), nullptr, &static_shadow_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &usual_static_ps)) ||
                FAILED(device->CreatePixelShader(decal_ps->GetBufferPointer(), decal_ps->GetBufferSize(), nullptr, &mesh_decal_ps)) ||
                FAILED(device->CreatePixelShader(sh_ps->GetBufferPointer(), sh_ps->GetBufferSize(), nullptr, &static_shadow_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",      0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"NORMAL",        0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"TEXCOORD",      0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"TANGENT",       0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INSTANCE_M",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INSTANCE_M",    1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INSTANCE_M",    2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INSTANCE_M",    3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INSTANCE_TINT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"BONEINDICES",   0, DXGI_FORMAT_R8G8B8A8_UINT,      2, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"BONEWEIGHTS",   0, DXGI_FORMAT_R8G8B8A8_UNORM,     2, 4,  D3D11_INPUT_PER_VERTEX_DATA,   0},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &static_layout))) return false;

            // Pieces of TC levels
            tc_static_source = src;
            const std::string people = std::string(render::kTcPaintHLSL) + render::kTcPeopleHLSL + shaders::kTcPeopleForwardHLSL;
            if (!CompileShader(src + shaders::kTcStaticHLSL, "TcStaticPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &tc_static_ps)) ||
                !CompileShader(src + shaders::kTcStaticHLSL, "TcThingPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &tc_thing_ps)) ||
                !CompileShader(src + render::kTcPaintHLSL + render::kTcGunHLSL + shaders::kTcGunForwardHLSL, "TcGunPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &tc_gun_ps)) ||
                !CompileShader(src + people + shaders::kTcDressedHLSL, "TcDressedPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &dressed_ps)) ||
                !CompileShader(src + people + shaders::kTcDressedHLSL, "TcDressedVS", "vs_5_0", ps_blob, out_err) ||
                FAILED(device->CreateVertexShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &dressed_vs)) ||
                !tc.CreatePipelines(device.Get(), [&](const std::string& s, const char* entry, const char* profile, ComPtr<ID3DBlob>& out) {
                    return CompileShader(s, entry, profile, out, out_err);
                }) ||
                !tc_fx.CreatePipelines(device.Get(), [&](const std::string& s, const char* entry, const char* profile, ComPtr<ID3DBlob>& out) {
                    return CompileShader(s, entry, profile, out, out_err);
                }) ||
                !tc_mirror.CreatePipelines(device.Get(), [&](const std::string& s, const char* entry, const char* profile, ComPtr<ID3DBlob>& out) {
                    return CompileShader(s, entry, profile, out, out_err);
                })) return false;
        }

        // 5. GPU-Instanced 4,000-10,000 Soldiers (Zero-Copy SoldierInstance)
        {
            std::string src = common + shaders::kSoldierBody;
            ComPtr<ID3DBlob> sh_vs;
            if (!CompileShader(src, "SoldierVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "SoldierShadowVS", "vs_5_0", sh_vs, out_err) ||
                !CompileShader(src, "SoldierPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &soldier_vs)) ||
                FAILED(device->CreateVertexShader(sh_vs->GetBufferPointer(), sh_vs->GetBufferSize(), nullptr, &soldier_shadow_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &usual_soldier_ps)) ||
                !CompileShader(src + render::kTcPaintHLSL + render::kTcPeopleHLSL + shaders::kTcPeopleForwardHLSL + shaders::kTcPersonHLSL, "TcPersonPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &person_ps)) ||
                !CompileShader(src + render::kTcPaintHLSL + render::kTcPeopleHLSL + shaders::kTcPeopleForwardHLSL + shaders::kTcPersonHLSL, "TcPlainPersonPS", "ps_5_0", ps_blob, out_err) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &tc_soldier_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_POS_YAW", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_FLAGS",   0, DXGI_FORMAT_R32_UINT,           1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_PHASE",   0, DXGI_FORMAT_R32_FLOAT,          1, 20, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_PITCH",   0, DXGI_FORMAT_R32_FLOAT,          1, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_HP",      0, DXGI_FORMAT_R32_FLOAT,          1, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"BONEINDICES",  0, DXGI_FORMAT_R8G8B8A8_UINT,      2, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"BONEWEIGHTS",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     2, 4,  D3D11_INPUT_PER_VERTEX_DATA,   0},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &soldier_layout))) return false;
        }

        // 6. GPU-Instanced Swaying Grass & Tropical Undergrowth (Zero-Copy 32B UndergrowthInstance)
        {
            std::string src = common + shaders::kUndergrowthBody;
            ComPtr<ID3DBlob> sh_vs, sh_ps;
            if (!CompileShader(src, "UndergrowthVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "UndergrowthShadowVS", "vs_5_0", sh_vs, out_err) ||
                !CompileShader(src, "UndergrowthPS", "ps_5_0", ps_blob, out_err) ||
                !CompileShader(src, "UndergrowthShadowPS", "ps_5_0", sh_ps, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &undergrowth_vs)) ||
                FAILED(device->CreateVertexShader(sh_vs->GetBufferPointer(), sh_vs->GetBufferSize(), nullptr, &undergrowth_shadow_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &undergrowth_ps)) ||
                FAILED(device->CreatePixelShader(sh_ps->GetBufferPointer(), sh_ps->GetBufferSize(), nullptr, &undergrowth_shadow_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"NORMAL",         0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"TEXCOORD",       0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_POS_SCALE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_YAW",       0, DXGI_FORMAT_R32_FLOAT,          1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_TINT",      0, DXGI_FORMAT_R32_FLOAT,          1, 20, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_TILE",      0, DXGI_FORMAT_R32_UINT,           1, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_PAD",       0, DXGI_FORMAT_R32_FLOAT,          1, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &undergrowth_layout))) return false;
        }

        // 7. Terrain-Hugging Ground Explosion Scorch Decals (Zero-Copy 32B ScorchDecal)
        {
            std::string src = common + shaders::kScorchBody;
            if (!CompileShader(src, "ScorchVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "ScorchPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &scorch_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &scorch_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_POS_RAD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_AGE",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &scorch_layout))) return false;
        }

        // 7b. Sprint 29: GPU-Instanced 3D Oriented Bullet-Hole Decals (Zero-Copy 48B BulletDecalInstance)
        {
            std::string src = common + shaders::kBulletDecalBody;
            if (!CompileShader(src, "BulletDecalVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "BulletDecalPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &bullet_decal_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &bullet_decal_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",      0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_POS_SIZE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_NORM_AGE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_KIND",     0, DXGI_FORMAT_R32_UINT,           1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_SEED",     0, DXGI_FORMAT_R32_FLOAT,          1, 36, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &bullet_decal_layout))) return false;
        }

        // 8. Tracers (Zero-Copy TracerInstance)
        {
            std::string src = common + shaders::kTracerBody;
            if (!CompileShader(src, "TracerVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "TracerPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &tracer_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &tracer_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",         0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_START_THICK", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_END_INT",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_COLOR",       0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &tracer_layout))) return false;
        }

        // 9. Particles (Zero-Copy ParticleInstance)
        {
            std::string src = common + shaders::kParticleBody;
            if (!CompileShader(src, "ParticleVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "ParticlePS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &particle_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &particle_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION",      0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0},
                {"INST_POS_SIZE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_AGE",      0, DXGI_FORMAT_R32_FLOAT,          1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_TYPE",     0, DXGI_FORMAT_R32_UINT,           1, 36, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_ROT",      0, DXGI_FORMAT_R32_FLOAT,          1, 40, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                {"INST_EMISSIVE", 0, DXGI_FORMAT_R32_FLOAT,          1, 44, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &particle_layout))) return false;
        }

        // 10. Half-Res SSAO + Bilateral Blur + Apply
        {
            std::string src = shaders::kSsaoShader;
            ComPtr<ID3DBlob> b_ssao, b_blur, b_apply;
            if (!CompileShader(src, "SsaoPS", "ps_5_0", b_ssao, out_err) ||
                !CompileShader(src, "SsaoBlurPS", "ps_5_0", b_blur, out_err) ||
                !CompileShader(src, "SsaoApplyPS", "ps_5_0", b_apply, out_err)) return false;
            if (FAILED(device->CreatePixelShader(b_ssao->GetBufferPointer(), b_ssao->GetBufferSize(), nullptr, &ssao_ps)) ||
                FAILED(device->CreatePixelShader(b_blur->GetBufferPointer(), b_blur->GetBufferSize(), nullptr, &ssao_blur_ps)) ||
                FAILED(device->CreatePixelShader(b_apply->GetBufferPointer(), b_apply->GetBufferSize(), nullptr, &ssao_apply_ps))) return false;
        }

        // 11. HDR Post-Processing
        {
            std::string src = shaders::kPostProcessShader;
            ComPtr<ID3DBlob> b_ext, b_blur, b_comp;
            if (!CompileShader(src, "FullscreenVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "BloomExtractPS", "ps_5_0", b_ext, out_err) ||
                !CompileShader(src, "BloomBlurPS", "ps_5_0", b_blur, out_err) ||
                !CompileShader(src, "CompositePS", "ps_5_0", b_comp, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &fullscreen_vs)) ||
                FAILED(device->CreatePixelShader(b_ext->GetBufferPointer(), b_ext->GetBufferSize(), nullptr, &bloom_extract_ps)) ||
                FAILED(device->CreatePixelShader(b_blur->GetBufferPointer(), b_blur->GetBufferSize(), nullptr, &bloom_blur_ps)) ||
                FAILED(device->CreatePixelShader(b_comp->GetBufferPointer(), b_comp->GetBufferSize(), nullptr, &composite_ps))) return false;
        }

        // 11b. Sprint 15: Half-Res 3D Volumetric Clouds + Composite, Wet Storm SSR & TAA Resolve
        {
            std::string cloud_src = common + shaders::kVolumetricCloudsBody;
            ComPtr<ID3DBlob> b_cloud, b_cloud_comp;
            if (!CompileShader(cloud_src, "VolumetricCloudsPS", "ps_5_0", b_cloud, out_err) ||
                !CompileShader(cloud_src, "VolumetricCloudsCompositePS", "ps_5_0", b_cloud_comp, out_err)) return false;
            if (FAILED(device->CreatePixelShader(b_cloud->GetBufferPointer(), b_cloud->GetBufferSize(), nullptr, &volumetric_clouds_ps)) ||
                FAILED(device->CreatePixelShader(b_cloud_comp->GetBufferPointer(), b_cloud_comp->GetBufferSize(), nullptr, &volumetric_clouds_composite_ps))) return false;

            std::string wet_src = common + shaders::kWetStormSsrBody;
            ComPtr<ID3DBlob> b_wet;
            if (!CompileShader(wet_src, "WetStormSsrPS", "ps_5_0", b_wet, out_err)) return false;
            if (FAILED(device->CreatePixelShader(b_wet->GetBufferPointer(), b_wet->GetBufferSize(), nullptr, &wet_storm_ssr_ps))) return false;

            std::string taa_src = shaders::kTaaShader;
            ComPtr<ID3DBlob> b_taa;
            if (!CompileShader(taa_src, "TaaResolvePS", "ps_5_0", b_taa, out_err)) return false;
            if (FAILED(device->CreatePixelShader(b_taa->GetBufferPointer(), b_taa->GetBufferSize(), nullptr, &taa_resolve_ps))) return false;
        }

        // 9. 2D HUD & Minimap
        {
            std::string src = shaders::kHudShader;
            if (!CompileShader(src, "HudVS", "vs_5_0", vs_blob, out_err) ||
                !CompileShader(src, "HudPS", "ps_5_0", ps_blob, out_err)) return false;
            if (FAILED(device->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &hud_vs)) ||
                FAILED(device->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &hud_ps))) return false;

            D3D11_INPUT_ELEMENT_DESC il[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            };
            if (FAILED(device->CreateInputLayout(il, _countof(il), vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &hud_layout))) return false;
        }

        return true;
    }

    float SampleTerrainHeightCpu(float wx, float wz) const {
        if (terrain_gw < 2u || terrain_gh < 2u || terrain_base_heights.size() < static_cast<size_t>(terrain_gw) * terrain_gh) {
            return 0.0f;
        }
        const float u = clamp_val((wx / std::max(1.0f, terrain_wx)) + 0.5f, 0.0f, 1.0f);
        const float v = clamp_val((wz / std::max(1.0f, terrain_wz)) + 0.5f, 0.0f, 1.0f);
        const float fx = u * static_cast<float>(terrain_gw - 1u);
        const float fz = v * static_cast<float>(terrain_gh - 1u);
        const uint32_t x0 = static_cast<uint32_t>(fx);
        const uint32_t z0 = static_cast<uint32_t>(fz);
        const uint32_t x1 = std::min(x0 + 1u, terrain_gw - 1u);
        const uint32_t z1 = std::min(z0 + 1u, terrain_gh - 1u);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = terrain_base_heights[static_cast<size_t>(z0) * terrain_gw + x0];
        const float h10 = terrain_base_heights[static_cast<size_t>(z0) * terrain_gw + x1];
        const float h01 = terrain_base_heights[static_cast<size_t>(z1) * terrain_gw + x0];
        const float h11 = terrain_base_heights[static_cast<size_t>(z1) * terrain_gw + x1];
        return lerp(lerp(h00, h10, tx), lerp(h01, h11, tx), tz);
    }

    void LoadTcGround(const LoadedLevel& level) {
        static_assert(sizeof(TerrainVertex) == sizeof(TcGroundVertex), "same vertices");
        has_tc_ground = level.tc_graphs && level.tc_graphs->ground.material >= 0 && terrain_gw == terrain_gh;
        tc_ground.LoadLevel(device.Get(), level, reinterpret_cast<const TcGroundVertex*>(terrain_verts.data()), has_tc_ground ? terrain_gw : 0u);
    }

    void BuildTerrainAndWater(const TerrainData& terrain) {
        water_height = terrain.water_height;
        terrain_world_x = std::max(64.0f, terrain.world_size_x);
        terrain_world_z = std::max(64.0f, terrain.world_size_z);
        terrain_height_scale = terrain.height_scale;
        sun_dir = normalize(terrain.sun_dir, {0.45f, 0.72f, -0.53f});
        sun_color = terrain.sun_color;
        ambient_color = terrain.ambient_color;
        sky_top = terrain.sky_top;
        sky_horizon = terrain.sky_horizon;
        fog_color = terrain.fog_color;
        fog_start = terrain.fog_start;
        fog_end = terrain.fog_end;

        // Build full 1:1 heightmap resolution terrain grid (up to 1025x1025 = 2.09M tris, ~0.25ms on RTX 4090!)
        // Matches TerrainData::sample_height 1:1 on both 513x513 (Karkand) and 1025x1025 (Wake/Archipelago) so
        // soldiers on berms/slopes never float or sink due to coarse triangle downsampling!
        const uint32_t gw = (terrain.valid() && terrain.width > 0u) ? std::clamp<uint32_t>(terrain.width, 513u, 1025u) : 513u;
        const uint32_t gh = (terrain.valid() && terrain.height > 0u) ? std::clamp<uint32_t>(terrain.height, 513u, 1025u) : 513u;
        const bool exact_grid = terrain.valid() && (gw == terrain.width) && (gh == terrain.height);

        terrain_verts.resize(static_cast<size_t>(gw) * gh);
        terrain_base_heights.resize(static_cast<size_t>(gw) * gh);
        terrain_gw = gw;
        terrain_gh = gh;
        terrain_wx = terrain_world_x;
        terrain_wz = terrain_world_z;

        for (uint32_t z = 0; z < gh; ++z) {
            const float v = static_cast<float>(z) / static_cast<float>(gh - 1);
            const float wz = (v - 0.5f) * terrain_world_z;
            for (uint32_t x = 0; x < gw; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(gw - 1);
                const float wx = (u - 0.5f) * terrain_world_x;
                const size_t idx = static_cast<size_t>(z) * gw + x;
                const float wy = exact_grid
                    ? terrain.heights[idx]
                    : (terrain.valid() ? terrain.sample_height(wx, wz) : 0.0f);
                const Vec3 wn = terrain.valid() ? terrain.sample_normal(wx, wz) : Vec3{0, 1, 0};

                terrain_verts[idx] = {{wx, wy, wz}, wn, {u, v}};
                terrain_base_heights[idx] = wy;
            }
        }
        cached_terrain_heights = terrain_base_heights;
        cached_terrain_gw = gw;
        cached_terrain_gh = gh;

        std::vector<uint32_t> tindices;
        tindices.reserve(static_cast<size_t>(gw - 1) * (gh - 1) * 6);
        for (uint32_t z = 0; z < gh - 1; ++z) {
            for (uint32_t x = 0; x < gw - 1; ++x) {
                uint32_t i00 = z * gw + x;
                uint32_t i10 = i00 + 1;
                uint32_t i01 = i00 + gw;
                uint32_t i11 = i01 + 1;
                // CW when viewed from +Y above in D3D LH (+X right, +Z away/up)
                if (terrain.is_open(terrain_verts[i00].pos.y, terrain_verts[i10].pos.y, terrain_verts[i01].pos.y, terrain_verts[i11].pos.y)) continue;
                for (const uint32_t i : { i00, i01, i10, i10, i01, i11 }) tindices.push_back(i);
            }
        }
        if (tindices.empty()) {
            tindices.push_back(0u);
            tindices.push_back(0u);
            tindices.push_back(0u);
        }

        // Sprint 16: DYNAMIC vertex buffer for real-time 3D shell crater deformation (< 0.3 ms on crater frames)
        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(terrain_verts.size() * sizeof(TerrainVertex));
        vbd.Usage = D3D11_USAGE_DYNAMIC;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SUBRESOURCE_DATA vinit{terrain_verts.data(), 0, 0};
        device->CreateBuffer(&vbd, &vinit, &terrain_vb);

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(tindices.size() * sizeof(uint32_t));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{tindices.data(), 0, 0};
        device->CreateBuffer(&ibd, &iinit, &terrain_ib);
        terrain_index_count = static_cast<uint32_t>(tindices.size());

        // Upload R32_FLOAT terrain heightmap (DEFAULT usage so crater sub-rects sync live for ScorchVS + WaterPS!)
        terrain_height_tex.Reset();
        terrain_height_srv.Reset();
        {
            D3D11_TEXTURE2D_DESC hd{};
            hd.Width = gw;
            hd.Height = gh;
            hd.MipLevels = 1;
            hd.ArraySize = 1;
            hd.Format = DXGI_FORMAT_R32_FLOAT;
            hd.SampleDesc.Count = 1;
            hd.Usage = D3D11_USAGE_DEFAULT;
            hd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA hs{terrain_base_heights.data(), gw * sizeof(float), 0};
            if (SUCCEEDED(device->CreateTexture2D(&hd, &hs, &terrain_height_tex))) {
                device->CreateShaderResourceView(terrain_height_tex.Get(), nullptr, &terrain_height_srv);
            }
        }

        // Upload real TC2 stitched terrain colormap (keep CPU copy for live 3D crater bowl scorching when uncompressed 1-mip)
        terrain_color_tex.Reset();
        terrain_color_srv.Reset();
        terrain_colormap_rgba.clear();
        terrain_cmap_w = 0;
        terrain_cmap_h = 0;
        terrain_cmap_is_bgra = false;

        const bool cmap_is_uncompressed_single_mip =
            terrain.colormap.valid() &&
            terrain.colormap.mips.size() <= 1 &&
            (terrain.colormap.format == TextureFormat::RGBA8 ||
             terrain.colormap.format == TextureFormat::RGBA8_SRGB ||
             terrain.colormap.format == TextureFormat::BGRA8) &&
            terrain.colormap.data.size() >= static_cast<size_t>(terrain.colormap.width) * terrain.colormap.height * 4u;

        if (cmap_is_uncompressed_single_mip) {
            const uint32_t cw = terrain.colormap.width;
            const uint32_t ch = terrain.colormap.height;
            const size_t total_bytes = static_cast<size_t>(cw) * ch * 4u;
            const size_t src_ofs = (!terrain.colormap.mips.empty()) ? terrain.colormap.mips[0].data_offset : 0u;
            if (src_ofs + total_bytes <= terrain.colormap.data.size()) {
                terrain_colormap_rgba.assign(
                    terrain.colormap.data.data() + src_ofs,
                    terrain.colormap.data.data() + src_ofs + total_bytes);
                terrain_cmap_w = cw;
                terrain_cmap_h = ch;
                terrain_cmap_is_bgra = (terrain.colormap.format == TextureFormat::BGRA8);

                D3D11_TEXTURE2D_DESC cd{};
                cd.Width = cw;
                cd.Height = ch;
                cd.MipLevels = 1;
                cd.ArraySize = 1;
                cd.Format = static_cast<DXGI_FORMAT>(terrain.colormap.format);
                cd.SampleDesc.Count = 1;
                cd.Usage = D3D11_USAGE_DEFAULT;
                cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA cs{terrain_colormap_rgba.data(), cw * 4u, 0};
                if (SUCCEEDED(device->CreateTexture2D(&cd, &cs, &terrain_color_tex))) {
                    device->CreateShaderResourceView(terrain_color_tex.Get(), nullptr, &terrain_color_srv);
                }
            }
        }
        if (!terrain_color_srv) {
            terrain_color_srv = UploadTextureData(terrain.colormap);
        }
        if (!terrain_color_srv) {
            terrain_colormap_rgba.assign(static_cast<size_t>(gw) * gh * 4u, 255);
            terrain_cmap_w = gw;
            terrain_cmap_h = gh;
            terrain_cmap_is_bgra = false;
            for (uint32_t z = 0; z < gh; ++z) {
                for (uint32_t x = 0; x < gw; ++x) {
                    const size_t idx = static_cast<size_t>(z) * gw + x;
                    float h = terrain_base_heights[idx] - water_height;
                    float slope = 1.0f - saturate(terrain_verts[idx].normal.y);
                    Vec3 c;
                    if (h < 2.2f) {
                        c = {0.76f, 0.69f, 0.52f}; // warm Pacific coral sand
                    } else if (slope > 0.25f) {
                        c = {0.38f, 0.35f, 0.31f}; // rocky bluff
                    } else {
                        float t = saturate((h - 2.2f) / 14.0f);
                        c = lerp(Vec3{0.34f, 0.48f, 0.24f}, Vec3{0.24f, 0.36f, 0.19f}, t); // lush island foliage
                    }
                    terrain_colormap_rgba[idx * 4 + 0] = static_cast<uint8_t>(saturate(c.x) * 255.0f);
                    terrain_colormap_rgba[idx * 4 + 1] = static_cast<uint8_t>(saturate(c.y) * 255.0f);
                    terrain_colormap_rgba[idx * 4 + 2] = static_cast<uint8_t>(saturate(c.z) * 255.0f);
                    terrain_colormap_rgba[idx * 4 + 3] = 255;
                }
            }
            D3D11_TEXTURE2D_DESC cd{};
            cd.Width = gw;
            cd.Height = gh;
            cd.MipLevels = 1;
            cd.ArraySize = 1;
            cd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            cd.SampleDesc.Count = 1;
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA cs{terrain_colormap_rgba.data(), gw * 4u, 0};
            if (SUCCEEDED(device->CreateTexture2D(&cd, &cs, &terrain_color_tex))) {
                device->CreateShaderResourceView(terrain_color_tex.Get(), nullptr, &terrain_color_srv);
            }
        }

        // Upload real TC2 terrain detail texture (terrain.detail_tex / detailmap, or crisp seamless procedural fallback)
        terrain_detail_srv = UploadTextureData(terrain.detail_tex);
        if (!terrain_detail_srv) {
            terrain_detail_srv = UploadTextureData(terrain.detailmap);
        }
        if (!terrain_detail_srv) {
            constexpr uint32_t kDetSize = 256;
            auto det_rgba = BuildProceduralTerrainDetailRGBA8(kDetSize);
            D3D11_TEXTURE2D_DESC dd{};
            dd.Width = kDetSize;
            dd.Height = kDetSize;
            dd.MipLevels = 1;
            dd.ArraySize = 1;
            dd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dd.SampleDesc.Count = 1;
            dd.Usage = D3D11_USAGE_IMMUTABLE;
            dd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA ds{det_rgba.data(), kDetSize * 4, 0};
            ComPtr<ID3D11Texture2D> dtex;
            if (SUCCEEDED(device->CreateTexture2D(&dd, &ds, &dtex))) {
                device->CreateShaderResourceView(dtex.Get(), nullptr, &terrain_detail_srv);
            }
        }

        // Upload real TC2 UndergrowthAtlas0.dds (4x1 strip from s4-assets) or rich 2x2 procedural tropical atlas
        undergrowth_atlas_srv = UploadTextureData(terrain.undergrowth_atlas);
        if (undergrowth_atlas_srv) {
            if (terrain.undergrowth_atlas.width >= terrain.undergrowth_atlas.height * 2u) {
                undergrowth_atlas_cols = 4.0f;
                undergrowth_atlas_rows = 1.0f;
            } else {
                undergrowth_atlas_cols = 2.0f;
                undergrowth_atlas_rows = 2.0f;
            }
        } else {
            constexpr uint32_t kAtlasSize = 512;
            auto u_rgba = BuildProceduralUndergrowthAtlasRGBA8(kAtlasSize);
            D3D11_TEXTURE2D_DESC ad{};
            ad.Width = kAtlasSize;
            ad.Height = kAtlasSize;
            ad.MipLevels = 1;
            ad.ArraySize = 1;
            ad.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            ad.SampleDesc.Count = 1;
            ad.Usage = D3D11_USAGE_IMMUTABLE;
            ad.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA as{u_rgba.data(), kAtlasSize * 4, 0};
            ComPtr<ID3D11Texture2D> atex;
            if (SUCCEEDED(device->CreateTexture2D(&ad, &as, &atex))) {
                device->CreateShaderResourceView(atex.Get(), nullptr, &undergrowth_atlas_srv);
            }
            undergrowth_atlas_cols = 2.0f;
            undergrowth_atlas_rows = 2.0f;
        }

        // Upload static GPU-instanced swaying grass & tropical undergrowth buffer (ONE DrawIndexedInstanced call!)
        undergrowth_inst_vb.Reset();
        undergrowth_instance_count = 0;
        if (!terrain.undergrowth_instances.empty()) {
            const uint32_t count = static_cast<uint32_t>(
                std::min<size_t>(terrain.undergrowth_instances.size(), kMaxUndergrowthInstances));
            D3D11_BUFFER_DESC uibd{};
            uibd.ByteWidth = count * static_cast<UINT>(sizeof(UndergrowthInstance));
            uibd.Usage = D3D11_USAGE_IMMUTABLE;
            uibd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            const auto by_level = SortedByDecoration(terrain.undergrowth_instances, count);
            D3D11_SUBRESOURCE_DATA uidata{by_level.data(), 0, 0};
            if (SUCCEEDED(device->CreateBuffer(&uibd, &uidata, &undergrowth_inst_vb))) {
                undergrowth_instance_count = count;
            }
        }

        // Build Animated Ocean Water Grid spanning 3.4x terrain bounds to reach horizon cleanly!
        water_vb.Reset();
        water_ib.Reset();
        water_index_count = 0;
        if (terrain.valid() && terrain.water_height >= terrain.min_height - 50.0f) {
            constexpr uint32_t kWaterGrid = 160;
            const float ocean_w = terrain_world_x * 3.4f;
            const float ocean_z = terrain_world_z * 3.4f;
            std::vector<WaterVertex> wverts(static_cast<size_t>(kWaterGrid) * kWaterGrid);
            for (uint32_t z = 0; z < kWaterGrid; ++z) {
                float tz = static_cast<float>(z) / static_cast<float>(kWaterGrid - 1);
                float wz = (tz - 0.5f) * ocean_z;
                float tv = (wz / terrain_world_z) + 0.5f;
                for (uint32_t x = 0; x < kWaterGrid; ++x) {
                    float tx = static_cast<float>(x) / static_cast<float>(kWaterGrid - 1);
                    float wx = (tx - 0.5f) * ocean_w;
                    float tu = (wx / terrain_world_x) + 0.5f;
                    wverts[static_cast<size_t>(z) * kWaterGrid + x] = {{wx, water_height, wz}, {tu, tv}};
                }
            }

            std::vector<uint32_t> windices;
            windices.reserve(static_cast<size_t>(kWaterGrid - 1) * (kWaterGrid - 1) * 6);
            for (uint32_t z = 0; z < kWaterGrid - 1; ++z) {
                for (uint32_t x = 0; x < kWaterGrid - 1; ++x) {
                    uint32_t i00 = z * kWaterGrid + x;
                    uint32_t i10 = i00 + 1;
                    uint32_t i01 = i00 + kWaterGrid;
                    uint32_t i11 = i01 + 1;
                    windices.push_back(i00);
                    windices.push_back(i01);
                    windices.push_back(i10);
                    windices.push_back(i10);
                    windices.push_back(i01);
                    windices.push_back(i11);
                }
            }

            D3D11_BUFFER_DESC wvb{};
            wvb.ByteWidth = static_cast<UINT>(wverts.size() * sizeof(WaterVertex));
            wvb.Usage = D3D11_USAGE_IMMUTABLE;
            wvb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA wvd{wverts.data(), 0, 0};
            device->CreateBuffer(&wvb, &wvd, &water_vb);

            D3D11_BUFFER_DESC wib{};
            wib.ByteWidth = static_cast<UINT>(windices.size() * sizeof(uint32_t));
            wib.Usage = D3D11_USAGE_IMMUTABLE;
            wib.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA wid{windices.data(), 0, 0};
            device->CreateBuffer(&wib, &wid, &water_ib);
            water_index_count = static_cast<uint32_t>(windices.size());
        }
    }

    static void ComputeFpSightAnchor(const LoadedMesh& lm, KitId /*kit*/,
                                     Vec3& out_anchor, float& out_rear_z, bool& out_has_optic) {
        out_anchor = {0.0f, 0.08f, 0.02f};
        out_rear_z = 0.0f;
        out_has_optic = false;
        if (!lm.valid()) return;

        AABB mesh_bb = lm.bounds;
        if (!mesh_bb.valid()) {
            for (const auto& v : lm.vertices) mesh_bb.expand(v.pos);
        }
        if (!mesh_bb.valid()) return;

        // 1. Optical-lens weapons (M4A1 Aimpoint, M249 SAW reflex, Predator SRAW CLU, M95 Barrett):
        //    Exact 3D center & rear eyepiece Z computed from all is_optic_glass vertices!
        AABB glass_bb;
        for (const auto& sm : lm.submeshes) {
            if (!sm.is_optic_glass || sm.index_count < 3) continue;
            const size_t iend = std::min(static_cast<size_t>(sm.index_offset + sm.index_count), lm.indices.size());
            for (size_t idx = sm.index_offset; idx < iend; ++idx) {
                const uint32_t vi = lm.indices[idx];
                if (vi < lm.vertices.size()) {
                    glass_bb.expand(lm.vertices[vi].pos);
                }
            }
        }
        if (glass_bb.valid()) {
            out_anchor = (glass_bb.min_pt + glass_bb.max_pt) * 0.5f;
            out_rear_z = glass_bb.min_pt.z;
            out_has_optic = true;
            return;
        }

        // 2. Iron-sight weapons without is_optic_glass (e.g. Medic M16A2 carry handle):
        //    Scan top-ridge vertices in rear-to-middle receiver band [24%..58%] for carry-handle rear peep aperture!
        const Vec3 bmin = mesh_bb.min_pt;
        const Vec3 bmax = mesh_bb.max_pt;
        const float len_z = std::max(0.10f, bmax.z - bmin.z);
        const float z_lo = bmin.z + 0.24f * len_z;
        const float z_hi = bmin.z + 0.58f * len_z;

        float top_y = -1e9f;
        for (const auto& v : lm.vertices) {
            if (v.pos.z >= z_lo && v.pos.z <= z_hi) {
                if (v.pos.y > top_y) top_y = v.pos.y;
            }
        }
        if (top_y < -1e8f) {
            top_y = bmax.y;
        }

        double sum_x = 0.0;
        uint32_t ridge_cnt = 0;
        float ridge_min_z = 1e9f;
        for (const auto& v : lm.vertices) {
            if (v.pos.z >= z_lo && v.pos.z <= z_hi && v.pos.y >= top_y - 0.018f) {
                sum_x += static_cast<double>(v.pos.x);
                ++ridge_cnt;
                if (v.pos.z < ridge_min_z) ridge_min_z = v.pos.z;
            }
        }

        const float center_x = (ridge_cnt > 0)
            ? static_cast<float>(sum_x / static_cast<double>(ridge_cnt))
            : (0.5f * (bmin.x + bmax.x));
        const float rear_z = (ridge_cnt > 0) ? ridge_min_z : (bmin.z + 0.34f * len_z);
        // M16A2 circular rear peep aperture sits right between the two carry-handle ears (~5.5mm below top_y)
        out_anchor = {center_x, top_y - 0.0055f, rear_z};
        out_rear_z = rear_z;
        out_has_optic = false;
    }

    void UploadLevelAssets(const LoadedLevel& level) {
        tc.LoadLevel(device.Get(), level); // first: the static batches ask it for their baked light
        tc_fx.LoadLevel(device.Get(), level);
        if (tc.look.HasData()) tc_mirror.LoadLevel(level);
        // 1. Textures (native BC1/BC2/BC3/BC4/BC5/BC7/RGBA8 with mipmaps)
        level_textures.clear();
        level_tex_formats.clear();
        level_tex_has_alpha.clear();
        level_textures.reserve(level.textures.size());
        level_tex_formats.reserve(level.textures.size());
        level_tex_has_alpha.reserve(level.textures.size());
        for (const auto& t : level.textures) {
            level_tex_formats.push_back(t.format);
            level_tex_has_alpha.push_back(ProbeTextureHasAlpha(t) ? 1u : 0u);
            level_textures.push_back(UploadTextureData(t));
        }
        tc_graphs.LoadLevel(device.Get(), level, tc_static_source,
            [](const std::string& s, const char* entry, const char* profile, ComPtr<ID3DBlob>& out) {
                std::string err;
                if (CompileShader(s, entry, profile, out, &err)) return true;
                std::printf("[DX11] %.300s\n", err.c_str());
                return false;
            },
            [&](int32_t t) -> ID3D11ShaderResourceView* {
                if (t == TcGraphMaterial::kBlack) return black_srv.Get();
                if (t < 0 || static_cast<size_t>(t) >= level_textures.size() || !level_textures[static_cast<size_t>(t)])
                    return t == TcGraphMaterial::kFlat ? flat_normal_srv.Get() : white_srv.Get();
                return level_textures[static_cast<size_t>(t)].Get();
            });

        // 2. Meshes (Static buildings/palms, Vehicles, Soldier)
        level_meshes.clear();
        level_meshes.reserve(level.meshes.size());
        for (const auto& m : level.meshes) {
            level_meshes.push_back(UploadLoadedMesh(m));
        }

        // 2b. R1.2: Terrain-Draped PBR Roads sorted by priority ascending
        road_meshes.clear();
        road_surfaces.clear();
        if (!level.road_meshes.empty()) {
            std::vector<size_t> road_order(level.road_meshes.size());
            for (size_t ri = 0; ri < road_order.size(); ++ri) road_order[ri] = ri;
            std::stable_sort(road_order.begin(), road_order.end(), [&](size_t a, size_t b) {
                return level.road_meshes[a].priority < level.road_meshes[b].priority;
            });
            road_meshes.reserve(road_order.size());
            road_surfaces.reserve(road_order.size());
            for (size_t ridx : road_order) {
                const auto& rm = level.road_meshes[ridx];
                if (!rm.mesh.valid()) continue;
                GpuMesh gm = UploadLoadedMesh(rm.mesh);
                if (gm.valid()) {
                    road_meshes.push_back(std::move(gm));
                    road_surfaces.push_back(rm.surface);
                }
            }
        }

        // 2c. F-R3d & F-R4: Cache body_mesh_id -> interior_mesh_id & hardpoints across all 23 VehicleMeshSets
        veh_body_interiors.clear();
        veh_body_hardpoints.clear();
        auto reg_veh_set = [&](const VehicleMeshSet& vms) {
            if (vms.body_mesh_id >= 0) {
                if (vms.interior_mesh_id >= 0) {
                    veh_body_interiors[vms.body_mesh_id] = vms.interior_mesh_id;
                }
                if (!vms.hardpoints.empty()) {
                    veh_body_hardpoints[vms.body_mesh_id] = vms.hardpoints;
                }
            }
        };
        reg_veh_set(level.stealth_heli_meshes);
        reg_veh_set(level.interceptor_meshes);
        reg_veh_set(level.ateam_van_meshes);
        reg_veh_set(level.tank_meshes);
        reg_veh_set(level.jeep_meshes);
        reg_veh_set(level.jet_meshes);
        reg_veh_set(level.opfor_jet_meshes);
        reg_veh_set(level.attack_heli_meshes);
        reg_veh_set(level.a10_meshes);
        reg_veh_set(level.su47_meshes);
        reg_veh_set(level.hind_meshes);
        reg_veh_set(level.blackhawk_meshes);
        reg_veh_set(level.mobile_aa_meshes);
        reg_veh_set(level.boat_meshes);
        reg_veh_set(level.opfor_tank_meshes);
        reg_veh_set(level.opfor_jeep_meshes);
        reg_veh_set(level.lav_meshes);
        reg_veh_set(level.opfor_ifv_meshes);
        reg_veh_set(level.opfor_blackhawk_meshes);
        reg_veh_set(level.opfor_boat_meshes);
        reg_veh_set(level.f35b_meshes);
        reg_veh_set(level.btr90_meshes);
        reg_veh_set(level.dpv_meshes);
        reg_veh_set(level.opfor_attack_jet_meshes);
        reg_veh_set(level.opfor_mobile_aa_meshes);
        reg_veh_set(level.scout_heli_meshes);
        reg_veh_set(level.opfor_scout_heli_meshes);
        reg_veh_set(level.vdv_buggy_meshes);
        reg_veh_set(level.aav_meshes);
        reg_veh_set(level.growler_meshes);

        // 3. Group all StaticPlacements by mesh_id + R2.1 default-hide ruins until damaged_statics reveals them
        default_hidden_placements.assign(level.static_placements.size(), 0u);
        default_hidden_indices.clear();
        auto mark_ruin_hidden = [&](uint32_t pl_idx) {
            if (pl_idx < default_hidden_placements.size() && default_hidden_placements[pl_idx] == 0u) {
                default_hidden_placements[pl_idx] = 1u;
                default_hidden_indices.push_back(pl_idx);
            }
        };
        if (level.destruction_lab.bay1_ruin_placement < level.static_placements.size()) {
            mark_ruin_hidden(level.destruction_lab.bay1_ruin_placement);
        }
        for (const auto& pair : level.map_ruin_swaps) {
            if (pair.ruin_placement < level.static_placements.size()) {
                mark_ruin_hidden(pair.ruin_placement);
            }
        }

        struct GroupedStatic {
            std::vector<StaticInstanceGPU> instances;
            std::vector<uint32_t> placement_indices;
        };
        std::unordered_map<int32_t, GroupedStatic> grouped;
        piece_masks.Reset(InitialPieceMasks(level));
        movers = InitialMovers(level, true);
        for (uint32_t p_idx = 0; p_idx < static_cast<uint32_t>(level.static_placements.size()); ++p_idx) {
            const auto& sp = level.static_placements[p_idx];
            if (sp.collider_only) continue;
            const int32_t shown = sp.ShownMesh();
            if (shown < 0 || static_cast<size_t>(shown) >= level_meshes.size()) continue;
            if (!level_meshes[shown].valid()) continue;
            auto& g = grouped[shown];
            g.instances.push_back(MakeStaticInstance(sp.transform, {1.0f, 1.0f, 1.0f, -1.0f}));
            SetPieceMask(g.instances.back(), piece_masks.base[p_idx]);
            g.instances.back().m3.w += static_cast<float>(tc.look.InstanceOf(p_idx)); // 1 + baked light
            g.placement_indices.push_back(p_idx);
        }

        static_batches.clear();
        placement_to_batch.assign(level.static_placements.size(), PlacementBatchRef{});
        placement_damage_state.assign(level.static_placements.size(), 0u);
        active_damaged_placements.clear();
        for (auto& kv : grouped) {
            if (kv.second.instances.empty()) continue;
            StaticBatch b;
            b.mesh_id = kv.first;
            b.instance_count = static_cast<uint32_t>(kv.second.instances.size());
            b.base_instances = kv.second.instances;
            b.live_instances = std::move(kv.second.instances);
            b.placement_indices = std::move(kv.second.placement_indices);
            for (size_t slot = 0; slot < b.placement_indices.size(); ++slot) {
                const uint32_t p_idx = b.placement_indices[slot];
                if (p_idx < default_hidden_placements.size() && default_hidden_placements[p_idx] != 0u) {
                    const StaticInstanceGPU& base = b.base_instances[slot];
                    auto& h = b.live_instances[slot];
                    h.m0 = {0.0f, 0.0f, 0.0f, 0.0f};
                    h.m1 = {0.0f, 0.0f, 0.0f, 0.0f};
                    h.m2 = {0.0f, 0.0f, 0.0f, 0.0f};
                    h.m3 = {base.m3.x, -500.0f, base.m3.z, base.m3.w};
                }
                if (piece_masks.base[p_idx] == kAllPiecesHidden) b.live_instances[slot] = HiddenInstance(b.base_instances[slot]);
            }
            D3D11_BUFFER_DESC ibd{};
            ibd.ByteWidth = static_cast<UINT>(b.live_instances.size() * sizeof(StaticInstanceGPU));
            ibd.Usage = D3D11_USAGE_DYNAMIC;
            ibd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            ibd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            D3D11_SUBRESOURCE_DATA idata{b.live_instances.data(), 0, 0};
            if (SUCCEEDED(device->CreateBuffer(&ibd, &idata, &b.inst_vb))) {
                const uint32_t batch_idx = static_cast<uint32_t>(static_batches.size());
                for (uint32_t slot = 0; slot < static_cast<uint32_t>(b.placement_indices.size()); ++slot) {
                    const uint32_t p_idx = b.placement_indices[slot];
                    if (p_idx < placement_to_batch.size()) {
                        placement_to_batch[p_idx] = {batch_idx, slot};
                    }
                }
                static_batches.push_back(std::move(b));
            }
        }
        dirty_batch_flags.assign(static_batches.size(), 0);

        // 4. Soldier Meshes: Upload REAL textured TC2 Team 1 (US) & Team 2 (MEC/OPFOR) .skinnedmesh!
        //    Keep articulated procedural soldier as automatic fallback if a real mesh isn't loaded.
        soldier_mesh_procedural = UploadLoadedMesh(BuildArticulatedSoldierMesh());

        soldier_mesh_t1 = GpuMesh{};
        soldier_t1_is_real = false;
        if (level.soldier_mesh_t1.valid() && !level.soldier_mesh_t1.is_procedural_fallback) {
            soldier_mesh_t1 = UploadLoadedMesh(level.soldier_mesh_t1);
            soldier_t1_is_real = soldier_mesh_t1.valid();
        }

        soldier_mesh_t2 = GpuMesh{};
        soldier_t2_is_real = false;
        if (level.soldier_mesh_t2.valid() && !level.soldier_mesh_t2.is_procedural_fallback) {
            soldier_mesh_t2 = UploadLoadedMesh(level.soldier_mesh_t2);
            soldier_t2_is_real = soldier_mesh_t2.valid();
        }

        // M3 F6: Upload all US & RU 4-class soldier variants + 38-slice 256x256 RGBA8 Camo Texture2DArray
        soldier_variant_meshes.resize(level.soldier_variant_meshes.size());
        for (size_t vi = 0u; vi < level.soldier_variant_meshes.size(); ++vi) {
            if (level.soldier_variant_meshes[vi].valid()) {
                soldier_variant_meshes[vi] = UploadLoadedMesh(level.soldier_variant_meshes[vi]);
            }
        }
        std::memcpy(soldier_variant_map, level.soldier_variant_map, sizeof(soldier_variant_map));
        std::memcpy(soldier_camo_tex_ids, level.soldier_camo_tex_ids, sizeof(soldier_camo_tex_ids));
        LoadPeople(level);
        {
            constexpr uint32_t kCamoSize = 256u;
            constexpr uint32_t kSlices = 38u; // 2 teams x 19 SoldierCamoId
            std::vector<std::vector<uint8_t>> slices(kSlices);
            std::vector<D3D11_SUBRESOURCE_DATA> sr(kSlices);
            for (uint32_t t = 0u; t < 2u; ++t) {
                for (uint32_t c = 0u; c < 19u; ++c) {
                    const uint32_t sl = t * 19u + c;
                    const int32_t tid = soldier_camo_tex_ids[t][c];
                    const TextureData* td = (tid >= 0 && static_cast<size_t>(tid) < level.textures.size())
                        ? &level.textures[static_cast<size_t>(tid)] : nullptr;
                    float rgb[3] = {};
                    SoldierCamoTintRgb(static_cast<SoldierCamoId>(c), static_cast<uint8_t>(t + 1u), rgb);
                    DecodeTextureToRgba8_256(td, rgb, slices[sl]);
                    sr[sl].pSysMem = slices[sl].data();
                    sr[sl].SysMemPitch = kCamoSize * 4u;
                    sr[sl].SysMemSlicePitch = kCamoSize * kCamoSize * 4u;
                }
            }
            D3D11_TEXTURE2D_DESC ad{};
            ad.Width = kCamoSize;
            ad.Height = kCamoSize;
            ad.MipLevels = 1;
            ad.ArraySize = kSlices;
            ad.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            ad.SampleDesc.Count = 1;
            ad.Usage = D3D11_USAGE_IMMUTABLE;
            ad.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> camo_arr_tex;
            soldier_camo_array_srv.Reset();
            if (SUCCEEDED(device->CreateTexture2D(&ad, sr.data(), &camo_arr_tex))) {
                device->CreateShaderResourceView(camo_arr_tex.Get(), nullptr, &soldier_camo_array_srv);
            }
        }

        // 5. First-Person 3D Weapon Viewmodels (5 TC2 kits with procedural fallback per kit) + F-R3b WeaponMountAnchors
        uint32_t real_fp_count = 0;
        for (size_t k = 0; k < kKitCount; ++k) {
            fp_weapon_meshes[k] = GpuMesh{};
            fp_weapon_is_real[k] = false;
            fp_sight_anchor[k] = {0.0f, 0.08f, 0.02f};
            fp_sight_rear_z[k] = 0.0f;
            fp_has_optic_lens[k] = false;
            fp_mount_anchors[k] = DefaultWeaponMountAnchors(static_cast<KitId>(k));
            if (level.fp_weapon_meshes[k].valid() && !level.fp_weapon_meshes[k].is_procedural_fallback) {
                fp_weapon_meshes[k] = UploadLoadedMesh(level.fp_weapon_meshes[k]);
                fp_weapon_is_real[k] = fp_weapon_meshes[k].valid();
                if (fp_weapon_is_real[k]) {
                    if (level.fp_weapon_meshes[k].has_explicit_sight) {
                        fp_sight_anchor[k] = level.fp_weapon_meshes[k].fp_sight_anchor;
                        fp_sight_rear_z[k] = level.fp_weapon_meshes[k].fp_sight_rear_z;
                        fp_has_optic_lens[k] = level.fp_weapon_meshes[k].fp_has_optic_lens;
                    } else {
                        ComputeFpSightAnchor(level.fp_weapon_meshes[k], static_cast<KitId>(k),
                                             fp_sight_anchor[k], fp_sight_rear_z[k], fp_has_optic_lens[k]);
                    }
                    if (level.fp_mount_anchors[k].valid) {
                        fp_mount_anchors[k] = level.fp_mount_anchors[k];
                    } else if (level.fp_weapon_meshes[k].mount_anchors.valid) {
                        fp_mount_anchors[k] = level.fp_weapon_meshes[k].mount_anchors;
                    } else {
                        fp_mount_anchors[k] = ComputeWeaponMountAnchors(level.fp_weapon_meshes[k], fp_sight_anchor[k]);
                    }
                }
            } else if (level.fp_mount_anchors[k].valid) {
                fp_mount_anchors[k] = level.fp_mount_anchors[k];
            }
            if (!fp_weapon_meshes[k].valid()) {
                LoadedMesh fb_mesh = BuildFallbackFpWeaponMesh(static_cast<KitId>(k));
                fp_weapon_meshes[k] = UploadLoadedMesh(fb_mesh);
                ComputeFpSightAnchor(fb_mesh, static_cast<KitId>(k),
                                     fp_sight_anchor[k], fp_sight_rear_z[k], fp_has_optic_lens[k]);
                if (!fp_mount_anchors[k].valid) {
                    fp_mount_anchors[k] = ComputeWeaponMountAnchors(fb_mesh, fp_sight_anchor[k]);
                }
            } else {
                ++real_fp_count;
            }
            const AABB& wb = fp_weapon_meshes[k].bounds;
            std::printf("[Dx11Renderer] 1P Kit %zu (%s, %s): bounds=(%.3f..%.3f, %.3f..%.3f, %.3f..%.3f) | sight=(%.3f, %.3f, %.3f) rearZ=%.3f optic=%d\n",
                        k, KitName(static_cast<KitId>(k)), fp_weapon_is_real[k] ? "REAL" : "FALLBACK",
                        wb.min_pt.x, wb.max_pt.x, wb.min_pt.y, wb.max_pt.y, wb.min_pt.z, wb.max_pt.z,
                        fp_sight_anchor[k].x, fp_sight_anchor[k].y, fp_sight_anchor[k].z,
                        fp_sight_rear_z[k], fp_has_optic_lens[k] ? 1 : 0);

            // Sprint 64: Clean base 1P rifles for mounting custom TC optics & attachments
            fp_base_weapon_meshes[k] = GpuMesh{};
            fp_base_sight_anchor[k] = fp_sight_anchor[k];
            fp_base_sight_rear_z[k] = fp_sight_rear_z[k];
            fp_base_mount_anchors[k] = fp_mount_anchors[k];
            if (level.fp_base_weapon_meshes[k].valid()) {
                fp_base_weapon_meshes[k] = UploadLoadedMesh(level.fp_base_weapon_meshes[k]);
                if (level.fp_base_weapon_meshes[k].has_explicit_sight) {
                    fp_base_sight_anchor[k] = level.fp_base_weapon_meshes[k].fp_sight_anchor;
                    fp_base_sight_rear_z[k] = level.fp_base_weapon_meshes[k].fp_sight_rear_z;
                } else if (fp_base_weapon_meshes[k].bounds.valid()) {
                    const AABB& bb = fp_base_weapon_meshes[k].bounds;
                    fp_base_sight_anchor[k] = {0.0f, bb.max_pt.y - 0.010f, (bb.min_pt.z + bb.max_pt.z) * 0.25f};
                    fp_base_sight_rear_z[k] = fp_base_sight_anchor[k].z - 0.06f;
                }
                if (level.fp_base_weapon_meshes[k].mount_anchors.valid) {
                    fp_base_mount_anchors[k] = level.fp_base_weapon_meshes[k].mount_anchors;
                } else {
                    fp_base_mount_anchors[k] = ComputeWeaponMountAnchors(level.fp_base_weapon_meshes[k], fp_base_sight_anchor[k]);
                }
            }
        }

        // Sprint 64: Upload TC M9 Sidearm, Standalone Optics[7], Barrels[3], Underbarrels[4] & Class Gadgets[12]
        fp_sidearm_mesh = GpuMesh{};
        if (level.fp_sidearm_mesh.valid()) {
            fp_sidearm_mesh = UploadLoadedMesh(level.fp_sidearm_mesh);
            if (level.fp_sidearm_mesh.has_explicit_sight) {
                fp_sidearm_sight_anchor = level.fp_sidearm_mesh.fp_sight_anchor;
                fp_sidearm_sight_rear_z = level.fp_sidearm_mesh.fp_sight_rear_z;
            } else if (fp_sidearm_mesh.bounds.valid()) {
                const AABB& sb = fp_sidearm_mesh.bounds;
                fp_sidearm_sight_anchor = {0.0f, sb.max_pt.y - 0.008f, (sb.min_pt.z + sb.max_pt.z) * 0.35f};
                fp_sidearm_sight_rear_z = sb.min_pt.z;
            }
        }
        for (size_t oi = 0; oi < kOpticSlots; ++oi) {
            fp_optic_meshes[oi] = GpuMesh{};
            fp_optic_sight_anchor[oi] = {0.0f, 0.036f, 0.0f};
            fp_optic_sight_rear_z[oi] = -0.05f;
            fp_optic_has_lens[oi] = false;
            if (level.fp_optic_meshes[oi].valid()) {
                fp_optic_meshes[oi] = UploadLoadedMesh(level.fp_optic_meshes[oi]);
                if (level.fp_optic_meshes[oi].has_explicit_sight) {
                    fp_optic_sight_anchor[oi] = level.fp_optic_meshes[oi].fp_sight_anchor;
                    fp_optic_sight_rear_z[oi] = level.fp_optic_meshes[oi].fp_sight_rear_z;
                    fp_optic_has_lens[oi] = level.fp_optic_meshes[oi].fp_has_optic_lens;
                } else if (fp_optic_meshes[oi].bounds.valid()) {
                    const AABB& ob = fp_optic_meshes[oi].bounds;
                    fp_optic_sight_anchor[oi] = {0.0f, ob.min_pt.y + (ob.max_pt.y - ob.min_pt.y) * 0.58f, 0.0f};
                    fp_optic_sight_rear_z[oi] = ob.min_pt.z;
                }
            }
        }
        for (size_t bi = 0; bi < kBarrelSlots; ++bi) {
            fp_barrel_meshes[bi] = level.fp_barrel_meshes[bi].valid() ? UploadLoadedMesh(level.fp_barrel_meshes[bi]) : GpuMesh{};
        }
        for (size_t ui = 0; ui < kUnderbarrelSlots; ++ui) {
            fp_underbarrel_meshes[ui] = level.fp_underbarrel_meshes[ui].valid() ? UploadLoadedMesh(level.fp_underbarrel_meshes[ui]) : GpuMesh{};
        }
        for (size_t gi = 0; gi < static_cast<size_t>(KitGadgetId::Count); ++gi) {
            gadget_mesh_ids[gi] = level.gadget_mesh_ids[gi];
            gadget_meshes[gi] = level.gadget_meshes[gi].valid() ? UploadLoadedMesh(level.gadget_meshes[gi]) : GpuMesh{};
            fp_gadget_ant_meshes[gi] = level.fp_gadget_ant_meshes[gi].valid() ? UploadLoadedMesh(level.fp_gadget_ant_meshes[gi]) : GpuMesh{};
        }
        tp_sidearm_mesh = level.tp_sidearm_mesh.valid() ? UploadLoadedMesh(level.tp_sidearm_mesh) : GpuMesh{};
        fp_arms_mesh_t1 = level.fp_arms_mesh_t1.valid() ? UploadLoadedMesh(level.fp_arms_mesh_t1) : GpuMesh{};
        fp_arms_mesh_t2 = level.fp_arms_mesh_t2.valid() ? UploadLoadedMesh(level.fp_arms_mesh_t2) : GpuMesh{};
        for (size_t ki = 0; ki < kKitCount; ++ki) {
            fp_weapon_ant_meshes[ki] = level.fp_weapon_ant_meshes[ki].valid() ? UploadLoadedMesh(level.fp_weapon_ant_meshes[ki]) : GpuMesh{};
        }
        fp_sidearm_ant_mesh = level.fp_sidearm_ant_mesh.valid() ? UploadLoadedMesh(level.fp_sidearm_ant_mesh) : GpuMesh{};
        fp_grenade_ant_mesh = level.fp_grenade_ant_mesh.valid() ? UploadLoadedMesh(level.fp_grenade_ant_mesh) : GpuMesh{};

        extra_weapon_meshes.clear();
        extra_weapon_meshes.reserve(level.extra_weapon_meshes.size());
        for (const auto& em : level.extra_weapon_meshes) {
            extra_weapon_meshes.push_back(em.valid() ? UploadLoadedMesh(em) : GpuMesh{});
        }
        extra_weapon_ant_meshes.clear();
        extra_weapon_ant_meshes.reserve(level.extra_weapon_ant_meshes.size());
        for (const auto& em : level.extra_weapon_ant_meshes) {
            extra_weapon_ant_meshes.push_back(em.valid() ? UploadLoadedMesh(em) : GpuMesh{});
        }
        for (size_t pi = 0; pi < static_cast<size_t>(PrimaryWeaponId::Count); ++pi) {
            extra_weapon_1p_idx[pi] = level.extra_weapon_1p_idx[pi];
            extra_weapon_3p_idx[pi] = level.extra_weapon_3p_idx[pi];
            extra_weapon_ant_anchors[pi] = level.extra_weapon_ant_anchors[pi];
        }
        fp_muzzle_flash_mesh = UploadLoadedMesh(BuildMuzzleFlashStarMesh());

        // 5b. Sprint 23: Kit-Accurate 3P Bot Weapon Meshes (Team 1 US & Team 2 OPFOR, 5 kits each!)
        uint32_t real_tp_t1_count = 0;
        uint32_t real_tp_t2_count = 0;
        for (size_t k = 0; k < kKitCount; ++k) {
            tp_weapon_meshes_t1[k] = GpuMesh{};
            tp_weapon_is_real_t1[k] = false;
            if (level.tp_weapon_meshes_t1[k].valid() && !level.tp_weapon_meshes_t1[k].is_procedural_fallback) {
                tp_weapon_meshes_t1[k] = UploadLoadedMesh(level.tp_weapon_meshes_t1[k]);
                tp_weapon_is_real_t1[k] = tp_weapon_meshes_t1[k].valid();
            }
            if (!tp_weapon_meshes_t1[k].valid() && level.fp_weapon_meshes[k].valid() && !level.fp_weapon_meshes[k].is_procedural_fallback) {
                tp_weapon_meshes_t1[k] = UploadLoadedMesh(level.fp_weapon_meshes[k]);
                tp_weapon_is_real_t1[k] = tp_weapon_meshes_t1[k].valid();
            }
            if (!tp_weapon_meshes_t1[k].valid()) {
                tp_weapon_meshes_t1[k] = UploadLoadedMesh(BuildFallbackFpWeaponMesh(static_cast<KitId>(k)));
            } else {
                ++real_tp_t1_count;
            }

            tp_weapon_meshes_t2[k] = GpuMesh{};
            tp_weapon_is_real_t2[k] = false;
            if (level.tp_weapon_meshes_t2[k].valid() && !level.tp_weapon_meshes_t2[k].is_procedural_fallback) {
                tp_weapon_meshes_t2[k] = UploadLoadedMesh(level.tp_weapon_meshes_t2[k]);
                tp_weapon_is_real_t2[k] = tp_weapon_meshes_t2[k].valid();
            }
            if (!tp_weapon_meshes_t2[k].valid() && level.tp_weapon_meshes_t1[k].valid() && !level.tp_weapon_meshes_t1[k].is_procedural_fallback) {
                tp_weapon_meshes_t2[k] = UploadLoadedMesh(level.tp_weapon_meshes_t1[k]);
                tp_weapon_is_real_t2[k] = tp_weapon_meshes_t2[k].valid();
            }
            if (!tp_weapon_meshes_t2[k].valid()) {
                tp_weapon_meshes_t2[k] = UploadLoadedMesh(BuildFallbackFpWeaponMesh(static_cast<KitId>(k)));
            } else {
                ++real_tp_t2_count;
            }
        }

        std::printf("[Dx11Renderer] Assets uploaded: %zu textures, %zu meshes, %zu static batches, %u undergrowth tufts | Soldiers: T1=%s T2=%s | Real 1P Weapons: %u/5 | Real 3P Weapons: T1=%u/5 T2=%u/5\n",
                    level_textures.size(), level_meshes.size(), static_batches.size(), undergrowth_instance_count,
                    soldier_t1_is_real ? "REAL_TC2" : "PROCEDURAL",
                    soldier_t2_is_real ? "REAL_TC2" : "PROCEDURAL",
                    real_fp_count, real_tp_t1_count, real_tp_t2_count);

        // 6. Control Point Flags, Vehicle Fallbacks, 3D Frag Grenade & Sprint 10 Parachute Meshes
        flag_pole_mesh = UploadLoadedMesh(BuildFlagPoleMesh());
        flag_banner_mesh = UploadLoadedMesh(BuildFlagBannerMesh());
        rush_mcom_chassis_mesh = UploadLoadedMesh(BuildRushMcomChassisMesh());
        rush_mcom_beacon_mesh = UploadLoadedMesh(BuildRushMcomBeaconMesh());
        fallback_stealth_heli_body = UploadLoadedMesh(BuildFallbackStealthHeliBody());
        fallback_main_rotor = UploadLoadedMesh(BuildFallbackRotorMesh(5.6f, false));
        fallback_tail_rotor = UploadLoadedMesh(BuildFallbackRotorMesh(1.1f, true));
        fallback_car_mesh = UploadLoadedMesh(BuildFallbackCarMesh({1.15f, 0.85f, 2.55f}));
        for (auto& sm : fallback_car_mesh.submeshes) sm.double_sided = true;
        grenade_mesh = UploadLoadedMesh(BuildFragGrenadeMesh());
        grenade_glint_mesh = UploadLoadedMesh(BuildGrenadeGlintMesh());
        rubble_chunk_mesh = UploadLoadedMesh(BuildRubbleChunkMesh());

        parachute_mesh_id = level.parachute_mesh_id;
        if (parachute_mesh_id >= 0 &&
            static_cast<size_t>(parachute_mesh_id) < level_meshes.size() &&
            level_meshes[static_cast<size_t>(parachute_mesh_id)].valid())
        {
            auto& pm = level_meshes[static_cast<size_t>(parachute_mesh_id)];
            for (auto& sm : pm.submeshes) {
                sm.double_sided = true;
            }
            std::printf("[Dx11Renderer] Parachute mesh id=%d boundsY=[%.2f..%.2f] spanXZ=[%.2f, %.2f]\n",
                        parachute_mesh_id, pm.bounds.min_pt.y, pm.bounds.max_pt.y,
                        pm.bounds.max_pt.x - pm.bounds.min_pt.x,
                        pm.bounds.max_pt.z - pm.bounds.min_pt.z);
        } else {
            parachute_mesh_id = -1;
        }
        fallback_parachute_mesh = UploadLoadedMesh(BuildFallbackParachuteMesh());
    }

    // Sprint 16 + R2.1 + Wave B.3 M2: Dynamic Per-Instance Building/Barricade Collapse, Scorching, Default-Hidden Ruins & Round-Reset Restore
    void ApplyStaticDamageUpdates(const std::vector<StaticDamageState>& damaged_statics) {
        if (static_batches.empty() || placement_to_batch.empty()) return;
        if (damaged_statics.empty() && active_damaged_placements.empty() && default_hidden_indices.empty()) return;

        if (dirty_batch_flags.size() != static_batches.size()) {
            dirty_batch_flags.assign(static_batches.size(), 0);
        } else {
            std::fill(dirty_batch_flags.begin(), dirty_batch_flags.end(), static_cast<uint8_t>(0));
        }
        if (placement_damage_state.size() != placement_to_batch.size()) {
            placement_damage_state.assign(placement_to_batch.size(), 0u);
        }

        bool any_dirty = false;
        for (const auto& ds : damaged_statics) {
            if (ds.placement_idx >= placement_to_batch.size()) continue;
            placement_damage_state[ds.placement_idx] = 2u;
            if (ds.placement_idx < default_hidden_placements.size() && default_hidden_placements[ds.placement_idx] != 0u) {
                default_hidden_placements[ds.placement_idx] = 2u;
            }
            const PlacementBatchRef ref = placement_to_batch[ds.placement_idx];
            if (ref.batch_idx >= static_batches.size()) continue;

            auto& batch = static_batches[ref.batch_idx];
            if (ref.slot_idx >= batch.base_instances.size() || ref.slot_idx >= batch.live_instances.size()) continue;

            const StaticInstanceGPU& base = batch.base_instances[ref.slot_idx];
            const float dmg = clamp_val(ds.damage_01, 0.0f, 1.0f);
            const float collapse = clamp_val(ds.collapse_01, 0.0f, 1.0f);

            StaticInstanceGPU updated = base;
            if (ds.hide_mesh || collapse >= 0.96f) {
                // Sprint 63: Cleanly hide unrevealed ruin or surgically breached wall panel / barricade
                // Parity with Dx12Renderer: hide/cull fully collapsed buildings/roofs (collapse >= 0.96f)
                updated.m0 = { 0.0f, 0.0f, 0.0f, 0.0f };
                updated.m1 = { 0.0f, 0.0f, 0.0f, 0.0f };
                updated.m2 = { 0.0f, 0.0f, 0.0f, 0.0f };
                updated.m3 = { base.m3.x, -500.0f, base.m3.z, base.m3.w };
            } else {
                // Damage Scorching: smoothly darken tint.rgb from {1,1,1} toward charred concrete {0.26, 0.22, 0.19}
                updated.tint.x = base.tint.x * lerp(1.0f, 0.26f, dmg);
                updated.tint.y = base.tint.y * lerp(1.0f, 0.22f, dmg);
                updated.tint.z = base.tint.z * lerp(1.0f, 0.19f, dmg);
                // Sprint 31: Encode progressive damage_01 into tint.w as [-1.0 - dmg] (stays < 0 so metallic uses gMatParams.y!)
                updated.tint.w = -1.0f - dmg;

                // Physical Collapse: sink m3.y downward by collapse_01 * height_m * 0.88f + crumbling tilt around base!
                if (collapse > 0.0005f) {
                    const float height_m = (ds.height_m > 0.1f) ? ds.height_m : 6.0f;
                    const float sink_y = collapse * height_m * 0.88f;
                    const float roll = std::sin(ds.tilt_seed) * collapse * 0.24f;
                    const float pitch = std::cos(ds.tilt_seed) * collapse * 0.22f;

                    Mat4 base_linear = Mat4::identity();
                    base_linear.m[0][0] = base.m0.x; base_linear.m[0][1] = base.m0.y; base_linear.m[0][2] = base.m0.z; base_linear.m[0][3] = 0.0f;
                    base_linear.m[1][0] = base.m1.x; base_linear.m[1][1] = base.m1.y; base_linear.m[1][2] = base.m1.z; base_linear.m[1][3] = 0.0f;
                    base_linear.m[2][0] = base.m2.x; base_linear.m[2][1] = base.m2.y; base_linear.m[2][2] = base.m2.z; base_linear.m[2][3] = 0.0f;

                    const Mat4 tilt = Mat4::rotation_z(roll) * Mat4::rotation_x(pitch);
                    const Mat4 collapsed_linear = base_linear * tilt;

                    updated.m0 = {collapsed_linear.m[0][0], collapsed_linear.m[0][1], collapsed_linear.m[0][2], base.m0.w};
                    updated.m1 = {collapsed_linear.m[1][0], collapsed_linear.m[1][1], collapsed_linear.m[1][2], base.m1.w};
                    updated.m2 = {collapsed_linear.m[2][0], collapsed_linear.m[2][1], collapsed_linear.m[2][2], base.m2.w};
                    updated.m3 = {base.m3.x, base.m3.y - sink_y, base.m3.z, base.m3.w};
                }
            }

            if (std::memcmp(&updated, &batch.live_instances[ref.slot_idx], sizeof(StaticInstanceGPU)) != 0) {
                batch.live_instances[ref.slot_idx] = updated;
                dirty_batch_flags[ref.batch_idx] = 1;
                any_dirty = true;
            }
        }

        // Restore any previously damaged/hidden placement omitted from damaged_statics (e.g. round reset or barricade restoration)
        for (uint32_t p_idx : active_damaged_placements) {
            if (p_idx >= placement_damage_state.size() || placement_damage_state[p_idx] != 1u) continue;
            placement_damage_state[p_idx] = 0u;
            if (p_idx >= placement_to_batch.size()) continue;
            const PlacementBatchRef ref = placement_to_batch[p_idx];
            if (ref.batch_idx >= static_batches.size()) continue;
            auto& batch = static_batches[ref.batch_idx];
            if (ref.slot_idx >= batch.base_instances.size() || ref.slot_idx >= batch.live_instances.size()) continue;
            const StaticInstanceGPU& base = batch.base_instances[ref.slot_idx];
            StaticInstanceGPU restored = base;
            if (p_idx < default_hidden_placements.size() && default_hidden_placements[p_idx] != 0u) {
                restored.m0 = { 0.0f, 0.0f, 0.0f, 0.0f };
                restored.m1 = { 0.0f, 0.0f, 0.0f, 0.0f };
                restored.m2 = { 0.0f, 0.0f, 0.0f, 0.0f };
                restored.m3 = { base.m3.x, -500.0f, base.m3.z, base.m3.w };
            }
            if (std::memcmp(&restored, &batch.live_instances[ref.slot_idx], sizeof(StaticInstanceGPU)) != 0) {
                batch.live_instances[ref.slot_idx] = restored;
                dirty_batch_flags[ref.batch_idx] = 1;
                any_dirty = true;
            }
        }

        active_damaged_placements.clear();
        for (const auto& ds : damaged_statics) {
            if (ds.placement_idx < placement_damage_state.size() && placement_damage_state[ds.placement_idx] == 2u) {
                placement_damage_state[ds.placement_idx] = 1u;
                active_damaged_placements.push_back(ds.placement_idx);
            }
        }

        // Ensure default-hidden ruins omitted from damaged_statics remain hidden
        for (uint32_t p_idx : default_hidden_indices) {
            if (p_idx >= default_hidden_placements.size()) continue;
            if (default_hidden_placements[p_idx] == 2u) {
                default_hidden_placements[p_idx] = 1u;
                continue;
            }
            if (p_idx >= placement_to_batch.size()) continue;
            const PlacementBatchRef ref = placement_to_batch[p_idx];
            if (ref.batch_idx >= static_batches.size()) continue;
            auto& batch = static_batches[ref.batch_idx];
            if (ref.slot_idx >= batch.base_instances.size() || ref.slot_idx >= batch.live_instances.size()) continue;
            const StaticInstanceGPU& base = batch.base_instances[ref.slot_idx];
            StaticInstanceGPU hidden = base;
            hidden.m0 = { 0.0f, 0.0f, 0.0f, 0.0f };
            hidden.m1 = { 0.0f, 0.0f, 0.0f, 0.0f };
            hidden.m2 = { 0.0f, 0.0f, 0.0f, 0.0f };
            hidden.m3 = { base.m3.x, -500.0f, base.m3.z, base.m3.w };
            if (std::memcmp(&hidden, &batch.live_instances[ref.slot_idx], sizeof(StaticInstanceGPU)) != 0) {
                batch.live_instances[ref.slot_idx] = hidden;
                dirty_batch_flags[ref.batch_idx] = 1;
                any_dirty = true;
            }
        }

        if (!any_dirty) return;

        for (size_t bi = 0; bi < static_batches.size(); ++bi) {
            if (!dirty_batch_flags[bi]) continue;
            auto& batch = static_batches[bi];
            if (!batch.inst_vb || batch.live_instances.empty()) continue;

            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(batch.inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, batch.live_instances.data(),
                            batch.live_instances.size() * sizeof(StaticInstanceGPU));
                ctx->Unmap(batch.inst_vb.Get(), 0);
            }
        }
    }

    // TC maps: pieces that broke off since the last frame disappear from their objects, and doors slide open
    void ApplyPieceMasks(const RenderFrameData& frame) {
        if (piece_masks.now.size() != placement_to_batch.size()) return;
        std::vector<uint32_t> dirty;
        const auto change = [&](uint32_t p, auto&& how) {
            const PlacementBatchRef ref = placement_to_batch[p];
            if (ref.batch_idx >= static_batches.size()) return;
            StaticBatch& b = static_batches[ref.batch_idx];
            StaticInstanceGPU& base = b.base_instances[ref.slot_idx];
            how(base);
            b.live_instances[ref.slot_idx] = (piece_masks.now[p] == kAllPiecesHidden) ? HiddenInstance(base) : base;
            dirty.push_back(ref.batch_idx);
        };
        piece_masks.Apply(frame.piece_masks, frame.piece_mask_version, [&](uint32_t p) {
            change(p, [&](StaticInstanceGPU& g) { SetPieceMask(g, piece_masks.now[p]); });
        });
        movers.Apply(frame.sequence_times, [&](const LevelMovers::Object& o) {
            change(o.how.placement, [&](StaticInstanceGPU& g) { SetPlace(g, o.now); });
        }, frame.sunken);
        std::sort(dirty.begin(), dirty.end());
        dirty.erase(std::unique(dirty.begin(), dirty.end()), dirty.end());
        for (uint32_t bi : dirty) {
            const StaticBatch& b = static_batches[bi];
            D3D11_MAPPED_SUBRESOURCE m{};
            if (b.inst_vb && SUCCEEDED(ctx->Map(b.inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, b.live_instances.data(), b.live_instances.size() * sizeof(StaticInstanceGPU));
                ctx->Unmap(b.inst_vb.Get(), 0);
            }
        }
    }

    // Sprint 16: Real-Time 3D Terrain GPU Crater Deformation (< 0.3 ms only on crater frames, zero cost otherwise!)
    void ApplyTerrainCraters(const std::vector<TerrainCraterEvent>& craters) {
        if (craters.empty() || !terrain_vb || terrain_gw < 2 || terrain_gh < 2) return;
        const size_t total_verts = static_cast<size_t>(terrain_gw) * terrain_gh;
        if (terrain_verts.size() != total_verts || terrain_base_heights.size() != total_verts) return;

        const float step_x = terrain_wx / static_cast<float>(terrain_gw - 1);
        const float step_z = terrain_wz / static_cast<float>(terrain_gh - 1);
        constexpr float kMaxTotalDepth = 3.5f;

        uint32_t d_x0 = terrain_gw;
        uint32_t d_x1 = 0;
        uint32_t d_z0 = terrain_gh;
        uint32_t d_z1 = 0;
        bool any_carved = false;

        const bool can_scorch_cmap =
            terrain_color_tex &&
            terrain_cmap_w >= 2 &&
            terrain_cmap_h >= 2 &&
            terrain_colormap_rgba.size() == static_cast<size_t>(terrain_cmap_w) * terrain_cmap_h * 4u;
        uint32_t c_x0 = terrain_cmap_w;
        uint32_t c_x1 = 0;
        uint32_t c_z0 = terrain_cmap_h;
        uint32_t c_z1 = 0;
        bool any_cmap = false;

        for (const auto& ev : craters) {
            const float r = clamp_val(ev.radius, 0.5f, 40.0f);
            const float depth = clamp_val(ev.depth, 0.05f, kMaxTotalDepth);

            // 1. Carve smooth cosine-bowl depression into terrain vertices (clamped to kMaxTotalDepth below base!)
            const float cx_grid = ((ev.pos.x / terrain_wx) + 0.5f) * static_cast<float>(terrain_gw - 1);
            const float cz_grid = ((ev.pos.z / terrain_wz) + 0.5f) * static_cast<float>(terrain_gh - 1);
            const int rx = static_cast<int>(std::ceil(r / std::max(0.01f, step_x))) + 1;
            const int rz = static_cast<int>(std::ceil(r / std::max(0.01f, step_z))) + 1;

            const int x_min = std::max(0, static_cast<int>(std::floor(cx_grid)) - rx);
            const int x_max = std::min(static_cast<int>(terrain_gw) - 1, static_cast<int>(std::ceil(cx_grid)) + rx);
            const int z_min = std::max(0, static_cast<int>(std::floor(cz_grid)) - rz);
            const int z_max = std::min(static_cast<int>(terrain_gh) - 1, static_cast<int>(std::ceil(cz_grid)) + rz);

            for (int z = z_min; z <= z_max; ++z) {
                for (int x = x_min; x <= x_max; ++x) {
                    const size_t idx = static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x);
                    const float dx = terrain_verts[idx].pos.x - ev.pos.x;
                    const float dz = terrain_verts[idx].pos.z - ev.pos.z;
                    const float d = std::sqrt(dx * dx + dz * dz);
                    if (d >= r) continue;

                    const float bowl = 0.5f * (1.0f + std::cos(kPi * (d / r))) * depth;
                    const float floor_h = terrain_base_heights[idx] - kMaxTotalDepth;
                    const float new_h = std::max(floor_h, terrain_verts[idx].pos.y - bowl);
                    if (new_h < terrain_verts[idx].pos.y - 1e-5f) {
                        terrain_verts[idx].pos.y = new_h;
                        if (idx < cached_terrain_heights.size()) {
                            cached_terrain_heights[idx] = new_h;
                        }
                        d_x0 = std::min(d_x0, static_cast<uint32_t>(x));
                        d_x1 = std::max(d_x1, static_cast<uint32_t>(x));
                        d_z0 = std::min(d_z0, static_cast<uint32_t>(z));
                        d_z1 = std::max(d_z1, static_cast<uint32_t>(z));
                        any_carved = true;
                    }
                }
            }

            // 2. Darken crater bowl & dusty blast rim directly in terrain colormap so craters stay visibly scorched!
            if (can_scorch_cmap) {
                const float outer_r = r * 1.18f;
                const float cstep_x = terrain_wx / static_cast<float>(terrain_cmap_w);
                const float cstep_z = terrain_wz / static_cast<float>(terrain_cmap_h);
                const float ccx = ((ev.pos.x / terrain_wx) + 0.5f) * static_cast<float>(terrain_cmap_w);
                const float ccz = ((ev.pos.z / terrain_wz) + 0.5f) * static_cast<float>(terrain_cmap_h);
                const int crx = static_cast<int>(std::ceil(outer_r / std::max(0.01f, cstep_x))) + 1;
                const int crz = static_cast<int>(std::ceil(outer_r / std::max(0.01f, cstep_z))) + 1;

                const int cx_min = std::max(0, static_cast<int>(std::floor(ccx)) - crx);
                const int cx_max = std::min(static_cast<int>(terrain_cmap_w) - 1, static_cast<int>(std::ceil(ccx)) + crx);
                const int cz_min = std::max(0, static_cast<int>(std::floor(ccz)) - crz);
                const int cz_max = std::min(static_cast<int>(terrain_cmap_h) - 1, static_cast<int>(std::ceil(ccz)) + crz);

                const float depth_scale = clamp_val(depth / 1.25f, 0.40f, 1.0f);
                const size_t ch_r = terrain_cmap_is_bgra ? 2u : 0u;
                const size_t ch_g = 1u;
                const size_t ch_b = terrain_cmap_is_bgra ? 0u : 2u;

                for (int tz = cz_min; tz <= cz_max; ++tz) {
                    const float wz = ((static_cast<float>(tz) + 0.5f) / static_cast<float>(terrain_cmap_h) - 0.5f) * terrain_wz;
                    const float dz = wz - ev.pos.z;
                    for (int tx = cx_min; tx <= cx_max; ++tx) {
                        const float wx = ((static_cast<float>(tx) + 0.5f) / static_cast<float>(terrain_cmap_w) - 0.5f) * terrain_wx;
                        const float dx = wx - ev.pos.x;
                        const float d = std::sqrt(dx * dx + dz * dz);
                        if (d >= outer_r) continue;

                        const size_t p_ofs = (static_cast<size_t>(tz) * terrain_cmap_w + static_cast<size_t>(tx)) * 4u;
                        float pr = static_cast<float>(terrain_colormap_rgba[p_ofs + ch_r]);
                        float pg = static_cast<float>(terrain_colormap_rgba[p_ofs + ch_g]);
                        float pb = static_cast<float>(terrain_colormap_rgba[p_ofs + ch_b]);

                        if (d < r) {
                            const float bowl_w = 0.5f * (1.0f + std::cos(kPi * (d / r)));
                            const float char_w = clamp_val(bowl_w * 0.82f * depth_scale, 0.0f, 0.86f);
                            pr = lerp(pr, 38.0f, char_w);
                            pg = lerp(pg, 32.0f, char_w);
                            pb = lerp(pb, 26.0f, char_w);
                        } else {
                            const float rim_t = (d - r) / std::max(0.01f, outer_r - r);
                            const float rim_w = (1.0f - rim_t) * 0.30f * depth_scale;
                            pr = lerp(pr, 74.0f, rim_w);
                            pg = lerp(pg, 63.0f, rim_w);
                            pb = lerp(pb, 49.0f, rim_w);
                        }

                        terrain_colormap_rgba[p_ofs + ch_r] = static_cast<uint8_t>(clamp_val(pr, 0.0f, 255.0f));
                        terrain_colormap_rgba[p_ofs + ch_g] = static_cast<uint8_t>(clamp_val(pg, 0.0f, 255.0f));
                        terrain_colormap_rgba[p_ofs + ch_b] = static_cast<uint8_t>(clamp_val(pb, 0.0f, 255.0f));

                        c_x0 = std::min(c_x0, static_cast<uint32_t>(tx));
                        c_x1 = std::max(c_x1, static_cast<uint32_t>(tx));
                        c_z0 = std::min(c_z0, static_cast<uint32_t>(tz));
                        c_z1 = std::max(c_z1, static_cast<uint32_t>(tz));
                        any_cmap = true;
                    }
                }
            }
        }

        if (any_carved) {
            // Recompute exact local central-difference normals (hL - hR, 2*step, hD - hU) around all affected cells!
            const uint32_t nx0 = (d_x0 > 0) ? (d_x0 - 1) : 0;
            const uint32_t nx1 = std::min(terrain_gw - 1, d_x1 + 1);
            const uint32_t nz0 = (d_z0 > 0) ? (d_z0 - 1) : 0;
            const uint32_t nz1 = std::min(terrain_gh - 1, d_z1 + 1);

            for (uint32_t z = nz0; z <= nz1; ++z) {
                const uint32_t zD = (z > 0) ? (z - 1) : z;
                const uint32_t zU = (z + 1 < terrain_gh) ? (z + 1) : z;
                const float dz_span = std::max(0.25f, static_cast<float>(zU - zD) * step_z);
                for (uint32_t x = nx0; x <= nx1; ++x) {
                    const uint32_t xL = (x > 0) ? (x - 1) : x;
                    const uint32_t xR = (x + 1 < terrain_gw) ? (x + 1) : x;
                    const float dx_span = std::max(0.25f, static_cast<float>(xR - xL) * step_x);
                    const float hL = terrain_verts[static_cast<size_t>(z) * terrain_gw + xL].pos.y;
                    const float hR = terrain_verts[static_cast<size_t>(z) * terrain_gw + xR].pos.y;
                    const float hD = terrain_verts[static_cast<size_t>(zD) * terrain_gw + x].pos.y;
                    const float hU = terrain_verts[static_cast<size_t>(zU) * terrain_gw + x].pos.y;
                    const size_t idx = static_cast<size_t>(z) * terrain_gw + x;
                    terrain_verts[idx].normal = normalize({(hL - hR) / dx_span, 1.0f, (hD - hU) / dz_span});
                    if (has_tc_ground) terrain_verts[idx].normal = terrain_verts[idx].normal * (1.0f + TcGroundBurnt(terrain_base_heights[idx] - terrain_verts[idx].pos.y));
                }
            }

            // Re-upload dynamic terrain vertex buffer via Map(D3D11_MAP_WRITE_DISCARD)
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(terrain_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, terrain_verts.data(), terrain_verts.size() * sizeof(TerrainVertex));
                ctx->Unmap(terrain_vb.Get(), 0);
            }
            if (has_tc_ground) {
                tc_ground.Settle(ctx.Get(), reinterpret_cast<const TcGroundVertex*>(terrain_verts.data()));
                for (const TerrainCraterEvent& c : craters) tc_ground.Dug(c.pos, c.radius);
            }

            // Sync dirty sub-rect of R32_FLOAT heightmap texture so ScorchDecals hug the 3D crater bowl & coastal craters flood!
            if (terrain_height_tex && cached_terrain_heights.size() == total_verts) {
                D3D11_BOX hbox{};
                hbox.left = d_x0;
                hbox.right = d_x1 + 1;
                hbox.top = d_z0;
                hbox.bottom = d_z1 + 1;
                hbox.front = 0;
                hbox.back = 1;
                const float* hsrc = cached_terrain_heights.data() + static_cast<size_t>(d_z0) * terrain_gw + d_x0;
                ctx->UpdateSubresource(terrain_height_tex.Get(), 0, &hbox, hsrc, terrain_gw * static_cast<UINT>(sizeof(float)), 0);
            }
        }

        if (any_cmap && terrain_color_tex) {
            D3D11_BOX cbox{};
            cbox.left = c_x0;
            cbox.right = c_x1 + 1;
            cbox.top = c_z0;
            cbox.bottom = c_z1 + 1;
            cbox.front = 0;
            cbox.back = 1;
            const uint8_t* csrc = terrain_colormap_rgba.data() + (static_cast<size_t>(c_z0) * terrain_cmap_w + c_x0) * 4u;
            ctx->UpdateSubresource(terrain_color_tex.Get(), 0, &cbox, csrc, terrain_cmap_w * 4u, 0);
        }
    }

    void DrawSoldierBatch(
        const GpuMesh& mesh,
        bool is_real_mesh,
        uint32_t inst_start,
        uint32_t inst_count,
        bool shadow_pass,
        bool soldier_skin_active = false,
        uint32_t lod_idx = 0u)
    {
        if (!mesh.valid() || inst_count == 0) return;

        ID3D11Buffer* lvb = nullptr;
        ID3D11Buffer* lsvb = nullptr;
        ID3D11Buffer* lib = nullptr;
        uint32_t lidx_cnt = 0u;
        const std::vector<GpuSubMesh>* lsms = nullptr;
        bool lskin = false, ltrans = false;
        mesh.GetLodViews(lod_idx, lvb, lsvb, lib, lidx_cnt, lsms, lskin, ltrans);
        if (!lvb || !lib || lidx_cnt == 0u) return;

        const bool use_skin = soldier_skin_active && lskin && lsvb;
        ID3D11Buffer* vbs[3] = {
            lvb,
            soldier_inst_vb.Get(),
            use_skin ? lsvb : dummy_skin_vb.Get()
        };
        UINT strides[3] = {sizeof(MeshVertex), sizeof(SoldierInstance), use_skin ? static_cast<UINT>(sizeof(SkinVertexData)) : 0u};
        UINT offsets[3] = {0, 0, 0};
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(lib, DXGI_FORMAT_R32_UINT, 0);

        Vec4 skin_extra2{0.0f, 0.0f, use_skin ? 2.0f : 0.0f, 0.0f};
        std::memcpy(&skin_extra2.w, &inst_start, sizeof(inst_start));
        const uint32_t has_meta_srv = soldier_skin_meta_srv ? 1u : 0u;
        if (use_skin && !shadow_pass) {
            ++skin_stats.skinned_draw_calls;
            skin_stats.nonzero_skinned_vertices += mesh.nonzero_skin_vertex_count;
        }

        if (is_real_mesh && lsms && !shadow_pass && PeopleDressed()) {
            ctx->PSSetShader(person_ps.Get(), nullptr, 0);
            UpdateObjectCB(Mat4::identity(), { 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 0.0f, 0.0f, 1.0f, {}, {}, skin_extra2, UINT32_MAX, 0u, has_meta_srv, 0u);
            DrawWorn(*lsms, 0, [&](const GpuSubMesh& sm) { ctx->DrawIndexedInstanced(sm.index_count, inst_count, sm.index_offset, 0, inst_start); });
            ctx->PSSetShader(soldier_ps.Get(), nullptr, 0);
        } else if (is_real_mesh && lsms && !lsms->empty()) {
            for (const auto& sm : *lsms) {
                if (sm.index_count == 0) continue;
                const float cutoff = sm.alpha_test ? 0.35f : 0.0f;
                const float obj_space_flag = sm.normal_is_object_space ? 1.0f : 0.0f;
                Vec4 extra{}, tflags{}, extra2{};
                BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
                extra2.x = sm.camo_tile_factor;
                extra2.y = (sm.mask_tex_id >= 0) ? 1.0f : 0.0f;
                extra2.z = skin_extra2.z;
                extra2.w = skin_extra2.w;
                UpdateObjectCB(Mat4::identity(), sm.base_color, 0.62f, obj_space_flag, cutoff, 1.0f,
                               extra, tflags, extra2, UINT32_MAX, 0u, has_meta_srv, 0u);
                if (!shadow_pass) {
                    ID3D11ShaderResourceView* srvs[2] = {
                        GetTexOrWhite(sm.diffuse_tex_id),
                        (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get()
                    };
                    ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
                    ID3D11ShaderResourceView* m_camo_srvs[2] = {
                        (sm.mask_tex_id >= 0) ? GetTexOrWhite(sm.mask_tex_id) : white_srv.Get(),
                        soldier_camo_array_srv.Get()
                    };
                    ctx->PSSetShaderResources(0, 2, srvs);
                    ctx->PSSetShaderResources(3, 1, &spec_srv);
                    ctx->PSSetShaderResources(8, 2, m_camo_srvs);
                    ctx->RSSetState(sm.double_sided ? rs_no_cull.Get() : rs_cull_back.Get());
                }
                ctx->DrawIndexedInstanced(sm.index_count, inst_count, sm.index_offset, 0, inst_start);
            }
        } else {
            UpdateObjectCB(Mat4::identity(), {1, 1, 1, 1}, 0.55f, 0.0f, 0.0f, 0.0f,
                           {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}, skin_extra2,
                           UINT32_MAX, 0u, has_meta_srv, 0u);
            if (!shadow_pass) {
                ID3D11ShaderResourceView* srvs[2] = {white_srv.Get(), flat_normal_srv.Get()};
                ID3D11ShaderResourceView* spec_srv = neutral_spec_srv.Get();
                ctx->PSSetShaderResources(0, 2, srvs);
                ctx->PSSetShaderResources(3, 1, &spec_srv);
                ctx->RSSetState(rs_cull_back.Get());
            }
            ctx->DrawIndexedInstanced(lidx_cnt, inst_count, 0, 0, inst_start);
        }
    }

    // Sprint 23 + R5: Route 3P bot weapon by active weapon_type + kit (AT launcher / M9 sidearm / carbine / LMG / rifle)
    void BuildAndUploadTpWeaponInstances(
        const std::vector<SoldierInstance>& soldiers,
        uint32_t main_soldier_count,
        uint32_t total_soldier_count,
        const std::vector<Mat4>* weapon_xforms = nullptr,
        const std::vector<uint32_t>* orig_indices = nullptr,
        uint32_t own_gun_si = UINT32_MAX,
        int32_t own_gun_mesh_idx = -1,
        uint32_t downed_si = UINT32_MAX,
        const Mat4* downed_weapon = nullptr) {
        tp_weapon_main_batches.clear();
        tp_weapon_shadow_only_batches.clear();
        tp_weapon_total_count = 0u;
        tp_weapon_shadow_total_count = 0u;
        if (total_soldier_count == 0u || !tp_weapon_inst_vb) return;

        const uint32_t cap_soldiers = std::min<uint32_t>(total_soldier_count, std::min<uint32_t>(static_cast<uint32_t>(soldiers.size()), kMaxSoldiers));
        const uint32_t main_count = std::min<uint32_t>(main_soldier_count, cap_soldiers);
        const bool has_at_gadget = gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)].valid();
        const bool has_knife_gadget = gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)].valid();
        const bool has_sidearm = tp_sidearm_mesh.valid();
        auto has_carbine = [&](uint32_t tidx) -> bool {
            const uint8_t cid = static_cast<uint8_t>(tidx == 0u ? PrimaryWeaponId::G36C : PrimaryWeaponId::Aks74u);
            const int32_t idx = extra_weapon_3p_idx[cid];
            return idx >= 0 && static_cast<size_t>(idx) < extra_weapon_meshes.size() &&
                   extra_weapon_meshes[static_cast<size_t>(idx)].valid();
        };
        const bool has_carb[2] = { has_carbine(0u), has_carbine(1u) };
        // Where the pose puts a soldier's weapon. The dead have let go of theirs, but a ragdoll leaves it lying about.
        auto placed_weapon = [&](uint32_t i) -> const Mat4* {
            const Mat4* m = nullptr;
            if (i == downed_si) {
                m = downed_weapon;
            } else if (weapon_xforms && orig_indices && i < orig_indices->size() && (*orig_indices)[i] < weapon_xforms->size()) {
                m = &(*weapon_xforms)[(*orig_indices)[i]];
            }
            return (m && m->m[3][3] > 0.5f) ? m : nullptr;
        };

        uint32_t running = 0u;
        auto pack_range = [&](uint32_t range_begin, uint32_t range_end, std::vector<TpWeaponBatchDraw>& out_batches) {
            if (range_begin >= range_end) return;
            uint32_t bucket_cnt[2][kKitCount] = {};
            uint32_t at_cnt = 0u, knife_cnt = 0u, side_cnt = 0u, carb_cnt[2] = {};
            bool want_own_gun = false;

            for (uint32_t i = range_begin; i < range_end; ++i) {
                const uint32_t fl = soldiers[i].team_and_flags;
                if ((fl & 64u) != 0u && !placed_weapon(i)) continue;
                if (unpack_soldier_swimming(fl)) continue;
                if (i == own_gun_si) {
                    if (own_gun_mesh_idx >= 0 &&
                        static_cast<size_t>(own_gun_mesh_idx) < extra_weapon_meshes.size() &&
                        extra_weapon_meshes[static_cast<size_t>(own_gun_mesh_idx)].valid()) {
                        want_own_gun = true;
                    }
                    continue;
                }
                const uint32_t team_idx = ((fl & 3u) == 2u) ? 1u : 0u;
                const uint32_t wtype = (fl >> 2) & 3u;
                uint32_t kit_idx = unpack_soldier_kit(fl);
                if (kit_idx >= kKitCount) kit_idx = 0u;
                if (wtype == 2u && has_at_gadget) {
                    ++at_cnt;
                } else if (wtype == 3u) {
                    if (has_knife_gadget) ++knife_cnt;
                } else if (wtype == 1u && has_sidearm) {
                    ++side_cnt;
                } else if (wtype == 0u && kit_idx == static_cast<uint32_t>(KitId::AntiTank) && has_carb[team_idx]) {
                    ++carb_cnt[team_idx];
                } else {
                    ++bucket_cnt[team_idx][kit_idx];
                }
            }

            uint32_t write_cursor[2][kKitCount] = {};
            for (uint32_t t = 0; t < 2u; ++t) {
                for (size_t k = 0; k < kKitCount; ++k) {
                    if (bucket_cnt[t][k] > 0u) {
                        const GpuMesh* m = (t == 0u) ? &tp_weapon_meshes_t1[k] : &tp_weapon_meshes_t2[k];
                        if (m->valid()) out_batches.push_back({ m, running, bucket_cnt[t][k], 0.30f, 0.68f });
                    }
                    write_cursor[t][k] = running;
                    running += bucket_cnt[t][k];
                }
            }
            uint32_t at_cursor = running;
            if (at_cnt > 0u) {
                out_batches.push_back({ &gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)], running, at_cnt, 0.36f, 0.45f });
                running += at_cnt;
            }
            uint32_t knife_cursor = running;
            if (knife_cnt > 0u) {
                out_batches.push_back({ &gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)], running, knife_cnt, 0.30f, 0.68f });
                running += knife_cnt;
            }
            uint32_t side_cursor = running;
            if (side_cnt > 0u && has_sidearm) {
                out_batches.push_back({ &tp_sidearm_mesh, running, side_cnt, 0.30f, 0.68f });
                running += side_cnt;
            }
            uint32_t carb_cursor[2] = {};
            for (uint32_t t = 0; t < 2u; ++t) {
                carb_cursor[t] = running;
                if (carb_cnt[t] > 0u) {
                    const uint8_t cid = static_cast<uint8_t>(t == 0u ? PrimaryWeaponId::G36C : PrimaryWeaponId::Aks74u);
                    const GpuMesh& cm = extra_weapon_meshes[static_cast<size_t>(extra_weapon_3p_idx[cid])];
                    out_batches.push_back({ &cm, running, carb_cnt[t], 0.30f, 0.68f });
                    running += carb_cnt[t];
                }
            }
            uint32_t own_gun_slot = 0u;
            if (want_own_gun) {
                own_gun_slot = running++;
                out_batches.push_back({ &extra_weapon_meshes[static_cast<size_t>(own_gun_mesh_idx)], own_gun_slot, 1u, 0.30f, 0.68f });
            }

            if (tp_weapon_instances.size() < running) {
                tp_weapon_instances.resize(running);
            }

            for (uint32_t i = range_begin; i < range_end; ++i) {
                const auto& s = soldiers[i];
                const uint32_t fl = s.team_and_flags;
                if ((fl & 64u) != 0u && !placed_weapon(i)) continue;
                if (unpack_soldier_swimming(fl)) continue;
                const bool is_own_gun = (i == own_gun_si);
                if (is_own_gun && !want_own_gun) continue;

                const uint32_t team_idx = ((fl & 3u) == 2u) ? 1u : 0u;
                const uint32_t wtype = (fl >> 2) & 3u;
                uint32_t kit_idx = unpack_soldier_kit(fl);
                if (kit_idx >= kKitCount) kit_idx = 0u;
                if (wtype == 3u && !has_knife_gadget && !has_sidearm) continue;

                const bool is_prone = unpack_soldier_prone(fl);
                const bool crouched = !is_prone && ((fl & 128u) != 0u);
                const bool firing   = (fl & 16u) != 0u;
                const float move_amp = static_cast<float>((fl >> 24) & 255u) / 255.0f;
                const float raw_aim  = unpack_soldier_aim_blend(fl);
                const float aim_blend = firing ? std::max(raw_aim, 0.85f) : raw_aim;
                const float carry = 1.0f - aim_blend;

                const bool is_at = (wtype == 2u);
                const bool is_heavy = (kit_idx == static_cast<uint32_t>(KitId::Support) ||
                                       kit_idx == static_cast<uint32_t>(KitId::Sniper));

                float right_ofs = 0.0f, up_ofs = 0.0f, fwd_ofs = 0.0f;
                float w_pitch = 0.0f, w_yaw_local = 0.0f, w_roll = 0.0f;
                if (is_prone) {
                    right_ofs = is_at ? 0.14f : 0.09f;
                    up_ofs    = is_at ? 0.30f : 0.26f;
                    fwd_ofs   = is_at ? 0.34f : 0.44f;
                    w_pitch   = firing ? -0.040f : 0.0f;
                    if (firing) fwd_ofs -= 0.032f;
                } else {
                    const float carry_right = is_at ? 0.21f : 0.15f;
                    const float aim_right   = is_at ? 0.19f : 0.13f;
                    const float carry_up = crouched ? (is_at ? 1.04f : 0.92f) : (is_at ? 1.40f : 1.24f);
                    const float aim_up   = crouched ? (is_at ? 1.06f : 0.94f) : (is_at ? 1.42f : 1.30f);
                    const float carry_fwd = crouched ? (is_at ? 0.24f : 0.34f) : (is_at ? 0.18f : 0.29f);
                    const float aim_fwd   = crouched ? (is_at ? 0.28f : (is_heavy ? 0.44f : 0.40f))
                                                     : (is_at ? 0.22f : (is_heavy ? 0.38f : 0.34f));
                    right_ofs = lerp(carry_right, aim_right, aim_blend);
                    up_ofs    = lerp(carry_up, aim_up, aim_blend);
                    fwd_ofs   = lerp(carry_fwd, aim_fwd, aim_blend);

                    const float high_ready_pitch = is_at ? -deg_to_rad(30.0f) : -deg_to_rad(48.0f);
                    const float high_ready_yaw   = is_at ? -deg_to_rad(14.0f) : -deg_to_rad(20.0f);
                    const float high_ready_roll  = is_at ?  deg_to_rad(6.0f)  :  deg_to_rad(12.0f);
                    const float bob_y = std::abs(std::cos(s.anim_phase)) * 0.020f * move_amp * (crouched ? 0.55f : 1.0f);
                    const float sway_yaw = std::sin(s.anim_phase) * 0.055f * move_amp * (0.25f + 0.75f * carry);

                    w_pitch     = high_ready_pitch * carry + (firing ? -0.045f : 0.0f);
                    w_yaw_local = high_ready_yaw * carry + sway_yaw;
                    w_roll      = high_ready_roll * carry;
                    up_ofs  += bob_y - 0.04f;
                    fwd_ofs += (0.06f * move_amp * (crouched ? 0.4f : 1.0f)) - (firing ? 0.040f : 0.0f);
                }

                const Mat4 local_xform = Mat4::rotation_z(w_roll) *
                                         Mat4::rotation_x(w_pitch) *
                                         Mat4::rotation_y(w_yaw_local) *
                                         Mat4::translation({right_ofs, up_ofs, fwd_ofs});
                uint32_t dst_slot = 0u;
                const GpuMesh* held = nullptr;
                if (is_own_gun) {
                    dst_slot = own_gun_slot;
                    held = &extra_weapon_meshes[static_cast<size_t>(own_gun_mesh_idx)];
                } else if (wtype == 2u && has_at_gadget) {
                    dst_slot = at_cursor++;
                    held = &gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)];
                } else if (wtype == 3u) {
                    if (!has_knife_gadget) continue; // better nothing than a pistol which slashes
                    dst_slot = knife_cursor++;
                    held = &gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)];
                } else if (wtype == 1u && has_sidearm) {
                    dst_slot = side_cursor++;
                    held = &tp_sidearm_mesh;
                } else if (wtype == 0u && kit_idx == static_cast<uint32_t>(KitId::AntiTank) && has_carb[team_idx]) {
                    const uint8_t cid = static_cast<uint8_t>(team_idx == 0u ? PrimaryWeaponId::G36C : PrimaryWeaponId::Aks74u);
                    dst_slot = carb_cursor[team_idx]++;
                    held = &extra_weapon_meshes[static_cast<size_t>(extra_weapon_3p_idx[cid])];
                } else {
                    dst_slot = write_cursor[team_idx][kit_idx]++;
                    held = (team_idx == 0u) ? &tp_weapon_meshes_t1[kit_idx] : &tp_weapon_meshes_t2[kit_idx];
                }

                Mat4 world_xform = local_xform * Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos);
                if (const Mat4* at = placed_weapon(i)) {
                    world_xform = WeaponMeshOnBone(held->needs_palette_mirror_x && held->has_skin_post_xform,
                                                   held->skin_inv_post_xform, held->bounds) * *at;
                }
                tp_weapon_instances[dst_slot] = MakeStaticInstance(world_xform, {1.0f, 1.0f, 1.0f, -1.0f});
            }
        };

        pack_range(0u, main_count, tp_weapon_main_batches);
        tp_weapon_total_count = running;
        pack_range(main_count, cap_soldiers, tp_weapon_shadow_only_batches);
        tp_weapon_shadow_total_count = running;
        if (tp_weapon_shadow_total_count == 0u) return;

        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(tp_weapon_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, tp_weapon_instances.data(), tp_weapon_shadow_total_count * sizeof(StaticInstanceGPU));
            ctx->Unmap(tp_weapon_inst_vb.Get(), 0);
        }
    }

    void DrawTpWeaponBatches(MeshPassMode mode) {
        if (!tp_weapon_inst_vb) return;
        auto emit_batches = [&](const std::vector<TpWeaponBatchDraw>& batches) {
            for (const auto& b : batches) {
                if (!b.mesh || !b.mesh->valid() || b.count == 0u) continue;
                if (mode == MeshPassMode::Translucent && !b.mesh->has_translucent) continue;
                DrawGpuMeshInstanced(*b.mesh, tp_weapon_inst_vb.Get(), b.count, b.offset,
                                     mode, b.rough, b.metal, false, false, 7.0f);
            }
        };
        if (tp_weapon_total_count > 0u) {
            emit_batches(tp_weapon_main_batches);
        }
        if (mode == MeshPassMode::Shadow && !tp_weapon_shadow_only_batches.empty()) {
            emit_batches(tp_weapon_shadow_only_batches);
        }
    }

#include "dx11_held.inl"
#include "dx11_carried.inl"
#include "dx11_people.inl"

    void ComputeFirstPersonWeaponPose(const RenderFrameData& frame) {
        fp_pose = FirstPersonPoseCache{};
        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
        if (frame.hud.muzzle_flash_timer > own_flash_left + 1.0e-4f) own_flash = (own_flash * 37u + 11u) & 255u; // comes by all 256
        own_flash_left = frame.hud.muzzle_flash_timer;

        if (frame.screen != AppScreen::Playing || !frame.hud.player_alive ||
            frame.hud.in_vehicle_idx >= 0 || frame.hud.free_cam || frame.outside.on ||
            frame.player_parachuting || frame.hud.parachuting || LooksThroughDevice(frame.hud.tc.remote)) {
            return;
        }

        // Sprint 23: Smoothly lower & stow 1P weapon when swimming (just like real Turncoat!)
        const float target_swim = frame.hud.swimming ? 1.0f : 0.0f;
        const float swim_rate = clamp_val(frame.dt_sec * 10.0f, 0.0f, 1.0f);
        swim_stow_blend = (frame.dt_sec > 0.0f) ? lerp(swim_stow_blend, target_swim, swim_rate) : target_swim;
        if (frame.hud.swimming && swim_stow_blend > 0.94f) {
            ads_blend = 0.0f;
            return;
        }
        if (frame.held_model) {
            ComputeHeldItemPose(frame, aspect);
            return;
        }
        size_t kit_idx = static_cast<size_t>(frame.hud.kit);
        if (kit_idx >= kKitCount) kit_idx = 0;
        if (frame.hud.tc.active && !ShowsOwnArms(frame) && !fp_weapon_is_real[kit_idx]) return; // nothing hangs in the air there without hands or open 1P weapon
        const uint8_t slot = HudHoldsPrimary(frame.hud) ? 0u : frame.hud.active_slot;
        const KitGadgetId held_gadget = HudHeldGadget(frame.hud);
        const KitLoadoutSelection def_sel = DefaultKitLoadout(frame.hud.kit);
        const bool optic_valid = IsOpticValidForKit(frame.hud.kit, frame.hud.active_optic);
        const OpticAttachment eff_optic = optic_valid ? frame.hud.active_optic : def_sel.optic;

        if (HudUsesBinoculars(frame.hud)) {
            fp_pose.hide_for_8x_scope_active = true;
            return;
        }

        // Sprint 9 + 64: Hide 3D 1P rifle mesh during 8x Sniper Scope ADS so it never clips across the 2D scope lens
        if (frame.own_gun_moves ? frame.through_scope : slot == 0u && frame.hud.ads_active && !frame.hud.swimming &&
            (eff_optic == OpticAttachment::RifleScope8x ||
             frame.hud.weapon_idx == 3 ||
             (frame.hud.kit == KitId::Sniper && !optic_valid))) {
            ads_blend = 1.0f;
            fp_pose.hide_for_8x_scope_active = true;
            return;
        }

        if (distance_sq(frame.camera_pos, frame.hud.pos) > 12.0f) {
            return;
        }

        const GpuMesh* main_mesh = nullptr;
        const GpuMesh* optic_mesh = nullptr;
        const GpuMesh* barrel_mesh = nullptr;
        const GpuMesh* under_mesh = nullptr;
        Mat4 optic_local_xf  = Mat4::identity();
        Mat4 barrel_local_xf = Mat4::identity();
        Mat4 under_local_xf  = Mat4::identity();
        Vec3 sight = fp_sight_anchor[kit_idx];
        float sight_rear_z = fp_sight_rear_z[kit_idx];
        float hip_x = 0.168f;
        float hip_sight_y = -0.092f;
        float hip_sight_z = 0.315f;
        float eye_relief_z = 0.255f;
        float barrel_tip_z = 0.56f;

        if (slot == 0u) {
            bool use_base_anchors = false;
            const uint8_t pwid = static_cast<uint8_t>(ClampPrimaryWeaponId(static_cast<uint8_t>(frame.hud.primary_weapon_id)));
            if (pwid > 0u && pwid < static_cast<uint8_t>(PrimaryWeaponId::Count) && extra_weapon_1p_idx[pwid] >= 0 &&
                static_cast<size_t>(extra_weapon_1p_idx[pwid]) < extra_weapon_meshes.size() &&
                extra_weapon_meshes[static_cast<size_t>(extra_weapon_1p_idx[pwid])].valid()) {
                main_mesh = &extra_weapon_meshes[static_cast<size_t>(extra_weapon_1p_idx[pwid])];
                if (main_mesh->bounds.valid()) {
                    const AABB& eb = main_mesh->bounds;
                    sight = {0.0f, eb.max_pt.y - 0.012f, (eb.min_pt.z + eb.max_pt.z) * 0.25f};
                    sight_rear_z = sight.z - 0.055f;
                }
                use_base_anchors = (extra_weapon_ant_anchors[pwid].valid);
            } else if (fp_base_weapon_meshes[kit_idx].valid()) {
                main_mesh = &fp_base_weapon_meshes[kit_idx];
                sight = fp_base_sight_anchor[kit_idx];
                sight_rear_z = fp_base_sight_rear_z[kit_idx];
                use_base_anchors = true;
            } else if (fp_weapon_meshes[kit_idx].valid()) {
                main_mesh = &fp_weapon_meshes[kit_idx];
            }

            fp_pose.fp_active_anchors = (pwid > 0u && pwid < static_cast<uint8_t>(PrimaryWeaponId::Count) &&
                                          extra_weapon_1p_idx[pwid] >= 0 && extra_weapon_ant_anchors[pwid].valid)
                ? extra_weapon_ant_anchors[pwid]
                : (use_base_anchors ? fp_base_mount_anchors[kit_idx] : fp_mount_anchors[kit_idx]);

            if (use_base_anchors) {
                const size_t oi = static_cast<size_t>(eff_optic);
                if (oi < kOpticSlots && fp_optic_meshes[oi].valid()) {
                    optic_mesh = &fp_optic_meshes[oi];
                    const Vec3 optic_local_ofs = fp_pose.fp_active_anchors.effective_optic_mount();
                    const float oscale = (fp_pose.fp_active_anchors.optic_scale > 0.01f) ? fp_pose.fp_active_anchors.optic_scale : 1.0f;
                    optic_local_xf = Mat4::scale(oscale) * Mat4::translation(optic_local_ofs);
                    sight = optic_local_ofs + fp_optic_sight_anchor[oi] * oscale;
                    sight_rear_z = optic_local_ofs.z + fp_optic_sight_rear_z[oi] * oscale;
                }
            }

            if (frame.hud.kit == KitId::Sniper) {
                hip_x = 0.180f;
                hip_sight_y = -0.094f;
                hip_sight_z = 0.325f;
                barrel_tip_z = 0.74f;
            } else if (frame.hud.kit == KitId::Support) {
                hip_x = 0.186f;
                hip_sight_y = -0.090f;
                hip_sight_z = 0.320f;
                barrel_tip_z = 0.62f;
            } else if (frame.hud.kit == KitId::Medic) {
                hip_x = 0.166f;
                hip_sight_y = -0.090f;
                hip_sight_z = 0.310f;
                barrel_tip_z = 0.60f;
            }
            switch (eff_optic) {
            case OpticAttachment::IronSights:
                eye_relief_z = 0.145f;
                break;
            case OpticAttachment::EOTech552:
                eye_relief_z = 0.225f;
                break;
            case OpticAttachment::Rx01Reflex:
                eye_relief_z = 0.245f;
                break;
            case OpticAttachment::Kobra:
                eye_relief_z = 0.265f;
                break;
            case OpticAttachment::M145_34x:
                eye_relief_z = 0.165f;
                break;
            case OpticAttachment::Acog4x:
                eye_relief_z = 0.148f;
                break;
            case OpticAttachment::RifleScope8x:
            default:
                eye_relief_z = 0.190f;
                break;
            }
            const size_t bi = static_cast<size_t>(frame.hud.active_barrel);
            if (main_mesh && bi > 0u && bi < kBarrelSlots && fp_barrel_meshes[bi].valid()) {
                barrel_mesh = &fp_barrel_meshes[bi];
                const Vec3& ba = fp_pose.fp_active_anchors.barrel_muzzle_offset;
                if (bi == 1u) {
                    const Vec3 supp_pos{ba.x, ba.y, ba.z - 0.025f};
                    barrel_local_xf = Mat4::scale({0.72f, 0.72f, 1.06f}) * Mat4::translation(supp_pos);
                } else {
                    const Vec3 hb_pos{ba.x, ba.y, ba.z - 0.012f};
                    barrel_local_xf = Mat4::scale({0.74f, 0.74f, 1.05f}) * Mat4::translation(hb_pos);
                }
            }
            const size_t ui = static_cast<size_t>(frame.hud.active_underbarrel);
            if (main_mesh && ui > 0u && ui < kUnderbarrelSlots && fp_underbarrel_meshes[ui].valid()) {
                under_mesh = &fp_underbarrel_meshes[ui];
                if (ui == 1u) {
                    under_local_xf = Mat4::translation(fp_pose.fp_active_anchors.handguard_bottom_offset);
                } else if (ui == 2u) {
                    const float lms = (fp_pose.fp_active_anchors.laser_mount_scale > 0.01f) ? fp_pose.fp_active_anchors.laser_mount_scale : 0.76f;
                    under_local_xf = Mat4::scale(lms) * Mat4::translation(fp_pose.fp_active_anchors.handguard_right_offset);
                } else {
                    const Vec3 uext = under_mesh->bounds.max_pt - under_mesh->bounds.min_pt;
                    const Mat4 bipod_rot = (uext.x > uext.z * 1.5f) ? Mat4::rotation_y(-kHalfPi) : Mat4::identity();
                    const Vec3& hb = fp_pose.fp_active_anchors.handguard_bottom_offset;
                    under_local_xf = bipod_rot * Mat4::translation({hb.x, hb.y, hb.z + 0.08f});
                }
            }
        } else if (slot == 1u) {
            if (fp_sidearm_mesh.valid()) {
                main_mesh = &fp_sidearm_mesh;
                sight = fp_sidearm_sight_anchor;
                sight_rear_z = fp_sidearm_sight_rear_z;
                hip_x = 0.130f; hip_sight_y = -0.095f; hip_sight_z = 0.300f; eye_relief_z = 0.275f;
                barrel_tip_z = 0.24f;
            }
        } else if (held_gadget != KitGadgetId::None) {
            const KitGadgetId gid = held_gadget;
            const size_t gi = static_cast<size_t>(gid);
            if (gi > 0u && gi < static_cast<size_t>(KitGadgetId::Count) && gadget_meshes[gi].valid()) {
                main_mesh = &gadget_meshes[gi];
                const AABB& gb = main_mesh->bounds;
                const Vec3 gc = (gb.min_pt + gb.max_pt) * 0.5f;
                sight = {gc.x, gb.max_pt.y - 0.015f, gc.z};
                sight_rear_z = gb.min_pt.z;
                if (gid == KitGadgetId::M320GrenadeLauncher) {
                    hip_x = 0.165f; hip_sight_y = -0.095f; hip_sight_z = 0.335f; eye_relief_z = 0.260f;
                } else if (gid == KitGadgetId::AtLauncher) {
                    hip_x = 0.200f; hip_sight_y = -0.072f; hip_sight_z = 0.325f; eye_relief_z = 0.205f;
                    barrel_tip_z = 0.64f;
                } else if (gid == KitGadgetId::Knife) {
                    hip_x = 0.145f; hip_sight_y = -0.105f; hip_sight_z = 0.340f; eye_relief_z = 0.310f;
                } else {
                    hip_x = 0.150f; hip_sight_y = -0.115f; hip_sight_z = 0.390f; eye_relief_z = 0.350f;
                }
            }
        } else if (slot == 4u && grenade_mesh.valid()) {
            main_mesh = &grenade_mesh;
            sight = {0.0f, 0.03f, 0.0f};
            sight_rear_z = -0.06f;
            hip_x = 0.145f; hip_sight_y = -0.110f; hip_sight_z = 0.340f; eye_relief_z = 0.340f;
        }
        if (!main_mesh || !main_mesh->valid()) return;
        const GpuMesh& gun_mesh = *main_mesh;

        // Smooth ADS interpolation (relax ADS smoothly while reloading or swimming)
        const float rel_prog = clamp_val(frame.hud.reload_progress, 0.0f, 1.0f);
        const bool is_reloading = (rel_prog > 0.001f);
        const bool slot_allows_ads = (slot <= 1u) ||
            ((slot == 2u && frame.hud.gadget1_id == KitGadgetId::M320GrenadeLauncher) ||
             (slot == 3u && frame.hud.gadget2_id == KitGadgetId::M320GrenadeLauncher));
        const float target_ads = (frame.hud.ads_active && slot_allows_ads && !is_reloading && !frame.hud.swimming) ? 1.0f : 0.0f;
        const float ads_rate = clamp_val(frame.dt_sec * 14.0f, 0.0f, 1.0f);
        ads_blend = (frame.dt_sec > 0.0f) ? lerp(ads_blend, target_ads, ads_rate) : target_ads;
        if (std::abs(ads_blend - target_ads) < 0.008f) ads_blend = target_ads;

        // Sprint 24: Smooth 1P High-Ready Patrol/Walk/Sprint <-> Level Down-Range Combat Aim!
        const float eff_target_ready = (frame.hud.ads_active || frame.hud.muzzle_flash_timer > 0.001f || is_reloading || slot != 0u)
            ? 1.0f
            : clamp_val(frame.hud.weapon_ready_blend, 0.0f, 1.0f);
        const float ready_rate = clamp_val(frame.dt_sec * 12.0f, 0.0f, 1.0f);
        fp_ready_blend = (frame.dt_sec > 0.0f) ? lerp(fp_ready_blend, eff_target_ready, ready_rate) : eff_target_ready;

        // Unified M3.1 DX12 parity viewmodel projection (near_z = 0.015f, FOV 58->48 deg in ADS)
        const float base_fov = lerp(58.0f, 48.0f, ads_blend);
        fp_pose.vm_proj = Mat4::perspective_lh(deg_to_rad(base_fov), aspect, 0.015f, 20.0f);
        fp_pose.vm_vp = frame.camera_view * fp_pose.vm_proj;

        const Vec3 hip_ofs = {
            hip_x,
            clamp_val(hip_sight_y - sight.y, -0.30f, -0.095f),
            hip_sight_z - sight.z
        };
        const Vec3 ads_ofs = {
            -sight.x,
            -sight.y,
            eye_relief_z - sight.z
        };

        if (gun_mesh.bounds.valid()) {
            barrel_tip_z = clamp_val(gun_mesh.bounds.max_pt.z + 0.04f, 0.30f, 0.92f);
            if (barrel_mesh && barrel_mesh->bounds.valid()) {
                barrel_tip_z += std::max(0.0f, barrel_mesh->bounds.max_pt.z);
            }
        }

        Vec3 ofs = lerp(hip_ofs, ads_ofs, ads_blend);
        const float sway_damp = 1.0f - ads_blend * 0.88f;
        const float move_bob = frame.own_gun_moves ? 0.0f : clamp_val(frame.hud.move_speed_norm, 0.0f, 1.0f);
        const float bob = frame.own_gun_moves ? 0.0f : frame.hud.weapon_bob;
        const float breath_damp = sway_damp * (1.0f - ads_blend * 0.75f);
        ofs.x += std::sin(bob) * 0.014f * move_bob * sway_damp + std::sin(frame.time_sec * 1.4f) * 0.0020f * breath_damp;
        ofs.y += (std::abs(std::cos(bob)) - 1.0f) * 0.011f * move_bob * sway_damp + std::cos(frame.time_sec * 1.9f) * 0.0016f * breath_damp;

        const float recoil = clamp_val(frame.hud.weapon_recoil, 0.0f, 1.5f);
        ofs.z -= recoil * lerp(0.055f, 0.022f, ads_blend);
        ofs.y += recoil * lerp(0.012f, 0.005f, ads_blend);

        float pitch_kick = -recoil * lerp(0.13f, 0.055f, ads_blend);
        float roll_sway = std::sin(bob) * 0.025f * sway_damp;
        float yaw_reload = 0.0f;

        // F-R3b: Unified High-Ready Patrol/Walk/Sprint Carry pose via shared ComputeViewmodelCarryAngles
        const float spd_norm = clamp_val(frame.hud.move_speed_norm, 0.0f, 1.0f);
        const float spr_fac = frame.hud.sprinting
            ? 1.0f
            : clamp_val((spd_norm - 0.65f) / 0.35f, 0.0f, 1.0f);
        const float carry_raw = clamp_val(frame.tactical_beam.viewmodel_carry_blend, 0.0f, 1.0f);
        const float fallback_carry = (1.0f - ads_blend) * (1.0f - fp_ready_blend);
        const float carry = (slot == 0u)
            ? ((carry_raw > 0.001f ? carry_raw : fallback_carry) * (is_reloading ? 0.0f : 1.0f))
            : 0.0f;
        const ViewmodelCarryAngles ca = ComputeViewmodelCarryAngles(carry, spr_fac, ads_blend, false);
        pitch_kick += ca.pitch_rad;
        yaw_reload += ca.yaw_rad;
        roll_sway  += ca.roll_rad;
        if (carry > 0.001f) {
            ofs.x += lerp(-0.025f, -0.045f, spr_fac) * carry;
            ofs.y += lerp(-0.045f, -0.065f, spr_fac) * carry;
            ofs.z += lerp(-0.030f, -0.045f, spr_fac) * carry;
        }

        if (slot == 5u && frame.hud.knife_swing01 > 0.0f) {
            const ViewmodelSlashPose sl = ComputeViewmodelSlashPose(frame.hud.knife_swing01);
            ofs += sl.ofs;
            pitch_kick += sl.pitch_rad;
            yaw_reload += sl.yaw_rad;
            roll_sway += sl.roll_rad;
        }

        // Smooth 3-stage tactical 1P reload animation
        if (is_reloading) {
            auto smooth01 = [](float t) {
                t = clamp_val(t, 0.0f, 1.0f);
                return t * t * (3.0f - 2.0f * t);
            };
            float tilt_env = 0.0f;
            float dip_env = 0.0f;
            float mag_tap = 0.0f;
            if (rel_prog < 0.22f) {
                tilt_env = smooth01(rel_prog / 0.22f);
                dip_env = smooth01((rel_prog - 0.08f) / 0.14f) * 0.45f;
            } else if (rel_prog < 0.78f) {
                tilt_env = 1.0f;
                const float mid = (rel_prog - 0.22f) / 0.56f;
                dip_env = 0.45f + 0.55f * std::sin(mid * kPi);
                if (rel_prog > 0.54f && rel_prog < 0.70f) {
                    const float mt = (rel_prog - 0.54f) / 0.16f;
                    mag_tap = std::sin(mt * kPi);
                }
            } else {
                const float out_t = (rel_prog - 0.78f) / 0.22f;
                tilt_env = 1.0f - smooth01(out_t);
                dip_env = (1.0f - smooth01(out_t)) * 0.45f;
            }
            roll_sway += deg_to_rad(35.0f) * tilt_env;
            pitch_kick += deg_to_rad(14.0f) * dip_env - deg_to_rad(4.0f) * mag_tap;
            yaw_reload = -deg_to_rad(8.0f) * tilt_env;
            ofs.y += -0.145f * dip_env + 0.026f * mag_tap;
            ofs.x += -0.045f * tilt_env;
            ofs.z += -0.035f * dip_env;
        }

        // Smooth swimming weapon-lower transition + eyepiece guard
        if (swim_stow_blend > 0.001f) {
            ofs.y -= 0.44f * swim_stow_blend;
            ofs.z -= 0.12f * swim_stow_blend;
            pitch_kick += deg_to_rad(42.0f) * swim_stow_blend;
            roll_sway += deg_to_rad(18.0f) * swim_stow_blend;
        } else if (!is_reloading) {
            const Mat4 rot_only = Mat4::rotation_z(roll_sway) * Mat4::rotation_x(pitch_kick) * Mat4::rotation_y(yaw_reload);
            const Vec3 eyepiece_local{sight.x, sight.y, sight_rear_z};
            const float eyepiece_cam_z = rot_only.transform_dir(eyepiece_local).z + ofs.z;
            if (eyepiece_cam_z < 0.035f) {
                ofs.z += (0.035f - eyepiece_cam_z);
            }
        }

        Mat4 cam_to_world = Mat4::identity();
        cam_to_world.m[0][0] = frame.camera_right.x; cam_to_world.m[0][1] = frame.camera_right.y; cam_to_world.m[0][2] = frame.camera_right.z;
        cam_to_world.m[1][0] = frame.camera_up.x;    cam_to_world.m[1][1] = frame.camera_up.y;    cam_to_world.m[1][2] = frame.camera_up.z;
        cam_to_world.m[2][0] = frame.camera_fwd.x;   cam_to_world.m[2][1] = frame.camera_fwd.y;   cam_to_world.m[2][2] = frame.camera_fwd.z;
        cam_to_world.m[3][0] = frame.camera_pos.x;   cam_to_world.m[3][1] = frame.camera_pos.y;   cam_to_world.m[3][2] = frame.camera_pos.z;

        Mat4 gun_local = Mat4::rotation_z(roll_sway) * Mat4::rotation_x(pitch_kick) * Mat4::rotation_y(yaw_reload) * Mat4::translation(ofs);
        if (frame.own_gun_moves) gun_local = gun_local * frame.gun_moves;
        Mat4 gun_world = gun_local * cam_to_world;

        fp_pose.fp_weapon_world = gun_world;
        fp_pose.has_fp_weapon_world = (slot == 0u);
        fp_pose.fp_parts[0] = &gun_mesh;
        fp_pose.part_worlds[0] = gun_world;
        fp_pose.fp_part_count = 1u;
        if (slot == 0u && fp_pose.fp_part_count < 4u) {
            const uint8_t u = frame.player_uniform != 0u ? frame.player_uniform : frame.hud.player_team;
            const GpuMesh* arms_m = (u == 2u && fp_arms_mesh_t2.valid()) ? &fp_arms_mesh_t2
                                  : (fp_arms_mesh_t1.valid() ? &fp_arms_mesh_t1 : nullptr);
            if (arms_m) {
                fp_pose.part_worlds[fp_pose.fp_part_count] = gun_world;
                fp_pose.fp_parts[fp_pose.fp_part_count++] = arms_m;
            }
        }
        if (optic_mesh) {
            fp_pose.part_worlds[fp_pose.fp_part_count] = optic_local_xf * gun_world;
            fp_pose.fp_parts[fp_pose.fp_part_count++] = optic_mesh;
        }
        if (barrel_mesh) {
            fp_pose.part_worlds[fp_pose.fp_part_count] = barrel_local_xf * gun_world;
            fp_pose.fp_parts[fp_pose.fp_part_count++] = barrel_mesh;
        }
        if (under_mesh) {
            fp_pose.part_worlds[fp_pose.fp_part_count] = under_local_xf * gun_world;
            fp_pose.fp_parts[fp_pose.fp_part_count++] = under_mesh;
        }

        fp_pose.show_muzzle = (!frame.own_gun_moves && slot <= 1u && !is_reloading && !frame.hud.swimming && swim_stow_blend < 0.25f && frame.hud.muzzle_flash_timer > 0.001f);
        if (fp_pose.show_muzzle) {
            const float spin = static_cast<float>(own_flash) * 2.399963f;
            float base_mf_scale = 0.72f + saturate(frame.hud.muzzle_flash_timer * 14.0f) * 0.45f;
            if (slot == 0u && frame.hud.weapon_suppressed) base_mf_scale *= 0.28f;
            const bool in_ads = (ads_blend > 0.25f);
            const float ads_scale_mult = in_ads ? lerp(1.0f, 0.16f, ads_blend) : 1.0f;
            const float mf_scale = base_mf_scale * ads_scale_mult;
            const float mf_y = in_ads ? lerp(0.010f, -0.064f, ads_blend) : 0.010f;
            const Vec4 hip_col{1.00f, 0.88f, 0.72f, 0.0f};
            const Vec4 ads_col{0.58f, 0.36f, 0.14f, 0.0f};
            const Vec4 mf_col = in_ads ? Vec4{
                lerp(hip_col.x, ads_col.x, ads_blend),
                lerp(hip_col.y, ads_col.y, ads_blend),
                lerp(hip_col.z, ads_col.z, ads_blend),
                0.0f
            } : hip_col;
            Mat4 mf_local = Mat4::scale(mf_scale) * Mat4::rotation_z(spin) * Mat4::translation({0.0f, mf_y, barrel_tip_z}) * gun_local;
            fp_pose.mf_world = mf_local * cam_to_world;
            fp_pose.mf_tint = mf_col;
            fp_pose.mf_tint.w = 1.0f + static_cast<float>(own_flash);
        }
        fp_pose.active = true;
    }

    void RenderFirstPersonWeapon(const FrameCBData& base_frame_cb) {
        if (has_skinned_1p_viewmodel) return;
        if (!fp_pose.active || fp_pose.fp_part_count == 0u) return;

        // Clear depth only so 1P weapon never clips into walls or terrain
        ctx->ClearDepthStencilView(depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                FrameCBData cb = base_frame_cb;
                cb.proj = fp_pose.vm_proj;
                cb.view_proj = fp_pose.vm_vp;
                cb.inv_view_proj = InvertMat4(fp_pose.vm_vp);
                cb.inv_proj = InvertMat4(fp_pose.vm_proj);
                std::memcpy(m.pData, &cb, sizeof(cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }

        {
            StaticInstanceGPU insts[6] = {};
            for (uint32_t pi = 0u; pi < fp_pose.fp_part_count && pi < 4u; ++pi) {
                insts[pi] = MakeStaticInstance(fp_pose.part_worlds[pi], {1.0f, 1.0f, 1.0f, -1.0f});
            }
            if (fp_pose.show_muzzle) {
                insts[5u] = MakeStaticInstance(fp_pose.mf_world, fp_pose.mf_tint);
            }
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(fp_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, insts, sizeof(insts));
                ctx->Unmap(fp_inst_vb.Get(), 0);
            }
        }

        ctx->IASetInputLayout(static_layout.Get());
        ctx->VSSetShader(static_vs.Get(), nullptr, 0);
        ctx->PSSetShader(static_ps.Get(), nullptr, 0);

        // Two-Pass 1P Weapon + Attachments Draw (Opaque Gunmetal first across all parts, then AR Optic Glass!)
        {
            ctx->OMSetDepthStencilState(dss_default.Get(), 0);
            ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            bool any_optic_glass = false;
            for (uint32_t pi = 0u; pi < fp_pose.fp_part_count; ++pi) {
                const GpuMesh& pm = *fp_pose.fp_parts[pi];
                ID3D11Buffer* vbs[3] = {pm.vb.Get(), fp_inst_vb.Get(), dummy_skin_vb.Get()};
                UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u};
                UINT offsets[3] = {0, pi * static_cast<UINT>(sizeof(StaticInstanceGPU)), 0};
                ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
                ctx->IASetIndexBuffer(pm.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                for (const auto& sm : pm.submeshes) {
                    if (sm.index_count == 0) continue;
                    if (sm.is_optic_glass || sm.alpha_blend || sm.is_rotor_blur) {
                        any_optic_glass = true;
                        continue;
                    }
                    ctx->RSSetState(sm.double_sided ? rs_no_cull.Get() : rs_cull_back.Get());
                    Vec4 extra{}, tflags{}, extra2{};
                    BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
                    extra2.x = 0.0f;
                    extra2.y = 0.0f;
                    UpdateObjectCB(Mat4::identity(), sm.base_color, 0.30f, 0.68f, 0.0f, 7.0f, extra, tflags, extra2);
                    ID3D11ShaderResourceView* diff_srv = GetTexOrWhite(sm.diffuse_tex_id);
                    ID3D11ShaderResourceView* norm_srv = (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get();
                    ID3D11ShaderResourceView* det_srv = neutral_detail_srv.Get();
                    ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
                    ctx->PSSetShaderResources(0, 1, &diff_srv);
                    ctx->PSSetShaderResources(1, 1, &norm_srv);
                    ctx->PSSetShaderResources(3, 1, &det_srv);
                    ctx->PSSetShaderResources(4, 1, &spec_srv);
                    ctx->DrawIndexedInstanced(sm.index_count, 1, sm.index_offset, 0, 0);
                }
            }

            // Pass 2: See-through AR-coated optical scope glass lenses (integrated or mounted custom optic!)
            if (any_optic_glass) {
                ctx->OMSetDepthStencilState(dss_read_only.Get(), 0);
                const float bf[4] = {0, 0, 0, 0};
                ctx->OMSetBlendState(bs_alpha.Get(), bf, 0xFFFFFFFF);
                ctx->RSSetState(rs_no_cull.Get());
                for (uint32_t pi = 0u; pi < fp_pose.fp_part_count; ++pi) {
                    const GpuMesh& pm = *fp_pose.fp_parts[pi];
                    ID3D11Buffer* vbs[3] = {pm.vb.Get(), fp_inst_vb.Get(), dummy_skin_vb.Get()};
                    UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u};
                    UINT offsets[3] = {0, pi * static_cast<UINT>(sizeof(StaticInstanceGPU)), 0};
                    ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
                    ctx->IASetIndexBuffer(pm.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                    for (const auto& sm : pm.submeshes) {
                        if (sm.index_count == 0) continue;
                        if (!sm.is_optic_glass && !sm.alpha_blend) continue;
                        Vec4 extra{}, tflags{}, extra2{};
                        BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
                        extra2.x = 0.0f;
                        extra2.y = 0.0f;
                        UpdateObjectCB(Mat4::identity(), sm.base_color, 0.08f, 0.15f, 0.0f, 8.0f, extra, tflags, extra2);
                        ID3D11ShaderResourceView* diff_srv = GetTexOrWhite(sm.diffuse_tex_id);
                        ID3D11ShaderResourceView* norm_srv = (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get();
                        ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
                        ctx->PSSetShaderResources(0, 1, &diff_srv);
                        ctx->PSSetShaderResources(1, 1, &norm_srv);
                        ctx->PSSetShaderResources(4, 1, &spec_srv);
                        ctx->DrawIndexedInstanced(sm.index_count, 1, sm.index_offset, 0, 0);
                    }
                }
            }
        }

        DrawOwnMuzzleFlash();

        // Restore base world FrameCB
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, &base_frame_cb, sizeof(base_frame_cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }
    }

    // Tapered Fiery Amber-Orange 1P Muzzle Flash at barrel tip (flags=9: soft radial+axial flame burst!): the sixth in fp_inst_vb
    void DrawOwnMuzzleFlash() {
        if (!fp_pose.show_muzzle || !fp_muzzle_flash_mesh.valid()) return;
        const float bf[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(bs_additive.Get(), bf, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(dss_read_only.Get(), 0);
        ctx->RSSetState(rs_no_cull.Get());
        UpdateObjectCB(Mat4::identity(), {1.0f, 1.0f, 1.0f, 1.0f}, 0.1f, 0.0f, 0.0f, 9.0f);
        ID3D11ShaderResourceView* w_srv = white_srv.Get();
        ctx->PSSetShaderResources(0, 1, &w_srv);

        ID3D11Buffer* vbs[3] = {fp_muzzle_flash_mesh.vb.Get(), fp_inst_vb.Get(), dummy_skin_vb.Get()};
        UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u};
        UINT offsets[3] = {0, 5u * static_cast<UINT>(sizeof(StaticInstanceGPU)), 0};
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(fp_muzzle_flash_mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexedInstanced(fp_muzzle_flash_mesh.index_count, 1, 0, 0, 0);
    }

    // Sprint 13: Real 1P 3D Interior Cockpit Render Pass (tight close-range projection near=0.04..far=40m)
    // Clears depth before cockpit so dashboard, instruments, stick & canopy pillars render razor-sharp
    // with ZERO near-plane clipping while translucent canopy glass lets you see cleanly out to the world!
    void RenderFirstPersonCockpit(const RenderFrameData& frame, const FrameCBData& base_frame_cb) {
        if (frame.tv_missile_cam) return;
        if (frame.active_cockpit_mesh_id < 0) return;
        const size_t mesh_idx = static_cast<size_t>(frame.active_cockpit_mesh_id);
        if (mesh_idx >= level_meshes.size()) return;
        const GpuMesh& cp_mesh = level_meshes[mesh_idx];
        if (!cp_mesh.valid()) return;

        // Clear depth so 1P cockpit interior never clips into world terrain/clouds/tracers
        ctx->ClearDepthStencilView(depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
        const float fov_deg = clamp_val(frame.camera_fov_deg, 45.0f, 110.0f);
        const Mat4 cp_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect, 0.04f, 40.0f);
        const Mat4 cp_vp = frame.camera_view * cp_proj;

        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                FrameCBData cb = base_frame_cb;
                cb.proj = cp_proj;
                cb.view_proj = cp_vp;
                cb.inv_view_proj = InvertMat4(cp_vp);
                cb.inv_proj = InvertMat4(cp_proj);
                std::memcpy(m.pData, &cb, sizeof(cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }

        StaticInstanceGPU inst = MakeStaticInstance(frame.active_cockpit_transform, {1.0f, 1.0f, 1.0f, -1.0f});
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(fp_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, &inst, sizeof(inst));
                ctx->Unmap(fp_inst_vb.Get(), 0);
            }
        }

        ctx->IASetInputLayout(static_layout.Get());
        ctx->VSSetShader(static_vs.Get(), nullptr, 0);
        ctx->PSSetShader(static_ps.Get(), nullptr, 0);
        ctx->RSSetState(rs_no_cull.Get());

        ID3D11Buffer* vbs[3] = {cp_mesh.vb.Get(), fp_inst_vb.Get(), dummy_skin_vb.Get()};
        UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u};
        UINT offsets[3] = {0, 0, 0};
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(cp_mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

        // Pass 1: Opaque cockpit interior (dashboard, instruments, stick, glare shield, canopy struts)
        ctx->OMSetDepthStencilState(dss_default.Get(), 0);
        ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        bool has_glass = false;
        for (const auto& sm : cp_mesh.submeshes) {
            if (sm.index_count == 0) continue;
            if (sm.alpha_blend || sm.is_rotor_blur) {
                has_glass = true;
                continue;
            }
            ctx->RSSetState(sm.double_sided ? rs_no_cull.Get() : rs_cull_back.Get());
            const float cutoff = sm.alpha_test ? 0.35f : 0.0f;
            Vec4 extra{}, tflags{}, extra2{};
            BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
            extra2.x = 0.0f;
            extra2.y = 0.0f;
            UpdateObjectCB(Mat4::identity(), sm.base_color, 0.38f, 0.42f, cutoff, 0.0f, extra, tflags, extra2);
            ID3D11ShaderResourceView* diff_srv = GetTexOrWhite(sm.diffuse_tex_id);
            ID3D11ShaderResourceView* norm_srv = (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get();
            ID3D11ShaderResourceView* det_srv = neutral_detail_srv.Get();
            ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
            ctx->PSSetShaderResources(0, 1, &diff_srv);
            ctx->PSSetShaderResources(1, 1, &norm_srv);
            ctx->PSSetShaderResources(3, 1, &det_srv);
            ctx->PSSetShaderResources(4, 1, &spec_srv);
            ctx->DrawIndexedInstanced(sm.index_count, 1, sm.index_offset, 0, 0);
        }

        // Pass 2: Translucent cockpit canopy glass (crystal-clear view out to live 3D turncoat!)
        if (has_glass) {
            ctx->RSSetState(rs_no_cull.Get());
            ctx->OMSetDepthStencilState(dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(bs_alpha.Get(), bf, 0xFFFFFFFF);
            for (const auto& sm : cp_mesh.submeshes) {
                if (sm.index_count == 0) continue;
                if (!sm.alpha_blend && !sm.is_rotor_blur) continue;
                const float flags = sm.is_rotor_blur ? 2.0f : 6.0f; // 6 = crystal-clear 1P cockpit glass
                Vec4 extra{}, tflags{}, extra2{};
                BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
                extra2.x = 0.0f;
                extra2.y = 0.0f;
                UpdateObjectCB(Mat4::identity(), sm.base_color, 0.12f, 0.25f, 0.0f, flags, extra, tflags, extra2);
                ID3D11ShaderResourceView* diff_srv = GetTexOrWhite(sm.diffuse_tex_id);
                ID3D11ShaderResourceView* norm_srv = (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get();
                ID3D11ShaderResourceView* det_srv = neutral_detail_srv.Get();
                ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
                ctx->PSSetShaderResources(0, 1, &diff_srv);
                ctx->PSSetShaderResources(1, 1, &norm_srv);
                ctx->PSSetShaderResources(3, 1, &det_srv);
                ctx->PSSetShaderResources(4, 1, &spec_srv);
                ctx->DrawIndexedInstanced(sm.index_count, 1, sm.index_offset, 0, 0);
            }
        }

        // Restore base world FrameCB
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, &base_frame_cb, sizeof(base_frame_cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }
    }

    void RenderSkinned1pOverlays(const FrameCBData& base_frame_cb) {
        if (fp_pose.hide_for_8x_scope_active) return;
        bool any_overlay = false;
        for (const auto& sd : skinned_draw_items) {
            if (sd.is_1p_overlay) { any_overlay = true; break; }
        }
        if (!any_overlay) return;

        // Clear depth when RenderFirstPersonWeapon did not already clear it (e.g. skipped due to skinned 1P viewmodel).
        const bool static_vm_drew = !has_skinned_1p_viewmodel && fp_pose.active && fp_pose.fp_part_count > 0u;
        if (!static_vm_drew) {
            ctx->ClearDepthStencilView(depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        }
        Mat4 vm_proj = fp_pose.vm_proj;
        Mat4 vm_vp = fp_pose.vm_vp;
        if (!fp_pose.active) {
            const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
            vm_proj = Mat4::perspective_lh(deg_to_rad(58.0f), aspect, 0.04f, 20.0f);
            vm_vp = base_frame_cb.view * vm_proj;
        }
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                FrameCBData cb = base_frame_cb;
                cb.proj = vm_proj;
                cb.view_proj = vm_vp;
                cb.inv_view_proj = InvertMat4(vm_vp);
                cb.inv_proj = InvertMat4(vm_proj);
                std::memcpy(m.pData, &cb, sizeof(cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }

        ctx->IASetInputLayout(static_layout.Get());
        ctx->VSSetShader(static_vs.Get(), nullptr, 0);
        ctx->PSSetShader(static_ps.Get(), nullptr, 0);
        ID3D11ShaderResourceView* skin_vs_srvs[2] = { bone_palette_srv.Get(), soldier_skin_meta_srv.Get() };
        ctx->VSSetShaderResources(5, 2, skin_vs_srvs);

        ctx->OMSetDepthStencilState(dss_default.Get(), 0);
        ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        for (const auto& sd : skinned_draw_items) {
            if (!sd.is_1p_overlay) continue;
            if (sd.first_wear >= 0) {
                DrawDressed(sd);
                continue;
            }
            UseTexturesOf(sd.held);
            DrawGpuMeshInstanced(*sd.mesh, skinned_draw_inst_vb.Get(), 1, sd.inst_index, MeshPassMode::Opaque,
                                 sd.rough, sd.metal, false, sd.force_double_sided, sd.opaque_flags, 0.0f, false,
                                 sd.palette_offset, sd.bone_count, true);
        }

        ctx->OMSetDepthStencilState(dss_read_only.Get(), 0);
        const float bf[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(bs_alpha.Get(), bf, 0xFFFFFFFF);
        for (const auto& sd : skinned_draw_items) {
            if (!sd.is_1p_overlay) continue;
            UseTexturesOf(sd.held);
            DrawGpuMeshInstanced(*sd.mesh, skinned_draw_inst_vb.Get(), 1, sd.inst_index, MeshPassMode::Translucent,
                                 sd.rough, sd.metal, false, sd.force_double_sided, 0.0f, 0.0f, false,
                                 sd.palette_offset, sd.bone_count, false);
        }
        UseTexturesOf(nullptr);
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, &base_frame_cb, sizeof(base_frame_cb));
                ctx->Unmap(frame_cb.Get(), 0);
            }
        }
    }

    void ComputeShadowCascades(const RenderFrameData& frame, const Vec3& active_sun_dir, Mat4 out_vp[kShadowCascadeCount]) const {
        // 3-Cascade texel-snapped directional CSM:
        //   Cascade 0 (45m split):  96m ortho / 2048 -> ~4.7 cm/texel (razor-sharp boots, rifles, grass!)
        //   Cascade 1 (200m split): 420m ortho / 2048 -> ~20 cm/texel (crisp buildings, vehicles, StealthHeli!)
        //   Cascade 2 (850m split): 1740m ortho / 2048 -> ~85 cm/texel (full Wake Island & Karkand skyline!)
        static constexpr float kForwardOffsets[kShadowCascadeCount] = { 16.0f,  75.0f,  180.0f };
        static constexpr float kExtents[kShadowCascadeCount]        = { 96.0f, 420.0f, 1740.0f };
        static constexpr float kLightDists[kShadowCascadeCount]     = {180.0f, 380.0f,  720.0f };
        // Streets and squares of TC levels are seen from close by: finer maps, B3SunShadow takes the best that has a place
        static constexpr float kTcForwardOffsets[kShadowCascadeCount] = {  9.0f,  45.0f,  170.0f };
        static constexpr float kTcExtents[kShadowCascadeCount]        = { 48.0f, 200.0f, 1000.0f };

        Vec3 fwd_xz = normalize({frame.camera_fwd.x, 0.0f, frame.camera_fwd.z}, {0.0f, 0.0f, 1.0f});
        Vec3 sdir = normalize(active_sun_dir, {0.45f, 0.72f, -0.53f});
        if (sdir.y < 0.14f && !tc.Active()) sdir = normalize({sdir.x, 0.18f, sdir.z}); // over Ziba Tower the sun stands at 6 degrees
        Vec3 up = (std::abs(sdir.y) > 0.98f) ? Vec3{0, 0, 1} : Vec3{0, 1, 0};

        for (uint32_t c = 0; c < kShadowCascadeCount; ++c) {
            Vec3 center = frame.camera_pos + fwd_xz * (tc.Active() ? kTcForwardOffsets : kForwardOffsets)[c];
            // Levels made of rooms and tunnels need the ground at the camera in the middle of the map
            center.y = tc.Active() ? frame.camera_pos.y : std::max(water_height, center.y * 0.35f);

            const float extent = (tc.Active() ? kTcExtents : kExtents)[c];
            const float light_dist = kLightDists[c];
            // The map moves by whole texels, counted from a point that stands still: otherwise every edge crawls while the camera
            // moves, and jumps when a map that was kept is drawn again
            const Mat4 fixed = Mat4::look_at_lh(sdir * light_dist, {0.0f, 0.0f, 0.0f}, up);
            const float texel_world = extent / static_cast<float>(shadow_level.map_size);
            const Vec3 c_ls = fixed.transform_point(center);
            center = center + Vec3{fixed.m[0][0], fixed.m[1][0], fixed.m[2][0]} * (std::floor(c_ls.x / texel_world) * texel_world - c_ls.x) +
                     Vec3{fixed.m[0][1], fixed.m[1][1], fixed.m[2][1]} * (std::floor(c_ls.y / texel_world) * texel_world - c_ls.y);
            Mat4 lview = Mat4::look_at_lh(center + sdir * light_dist, center, up);

            const float half_e = extent * 0.5f;
            Mat4 lproj = Mat4::ortho_off_center_lh(-half_e, half_e, -half_e, half_e, 5.0f, light_dist * 2.6f);
            out_vp[c] = lview * lproj;
        }
    }

    // The two far shadow maps of a TC level change little from frame to frame, so they are drawn in turns and stay in
    // use until then. Fills `draw` with the maps of this frame and puts back the matrices of the others
    struct KeptCascade {
        bool valid = false;
        Mat4 vp{};
        Vec3 cam{}, sun{};
    };
    std::array<KeptCascade, kShadowCascadeCount> kept_cascades{};
    void KeepFarCascades(bool keep, const Vec3& cam, const Vec3& sun, Mat4 (&vps)[kShadowCascadeCount], std::array<bool, kShadowCascadeCount>& draw) {
        const uint32_t (&every)[kShadowCascadeCount] = shadow_level.every;
        static constexpr float kReach[kShadowCascadeCount] = { 1.5f, 6.0f, 30.0f };
        draw.fill(true);
        for (uint32_t c = 0u; c < kShadowCascadeCount; ++c) {
            KeptCascade& k = kept_cascades[c];
            if (keep && k.valid && frame_index % every[c] != shadow_level.turn[c] && length(cam - k.cam) < kReach[c] && length(sun - k.sun) < 0.002f) {
                draw[c] = false;
                vps[c] = k.vp;
            } else {
                k = { keep, vps[c], cam, sun };
            }
        }
    }

    void UpdateShadowCB(const Mat4& vp, uint32_t cascade_idx) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(shadow_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            ShadowCBData cb;
            cb.shadow_view_proj = vp;
            cb.cascade_info = {static_cast<float>(cascade_idx), 1.0f / static_cast<float>(shadow_level.map_size), 1.0f, 0.0f};
            std::memcpy(m.pData, &cb, sizeof(cb));
            ctx->Unmap(shadow_cb.Get(), 0);
        }
    }

    void UpdateObjectCB(const Mat4& world, const Vec4& tint, float roughness, float metallic, float alpha_cut, float flags,
                        const Vec4& mat_pbr_extra = {0.0f, 1.0f, 0.0f, 0.0f},
                        const Vec4& mat_tex_flags = {0.0f, 0.0f, 0.0f, 0.0f},
                        const Vec4& mat_extra2 = {0.0f, 0.0f, 0.0f, 0.0f},
                        uint32_t skin_palette_offset = UINT32_MAX,
                        uint32_t skin_bone_count = 0u,
                        uint32_t skin_pad0 = 0u,
                        uint32_t skin_pad1 = 0u) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(object_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            ObjectCBData cb;
            cb.world = world;
            cb.color_tint = tint;
            cb.mat_params = {roughness, metallic, alpha_cut, flags};
            cb.mat_pbr_extra = mat_pbr_extra;
            cb.mat_tex_flags = mat_tex_flags;
            cb.mat_extra2 = mat_extra2;
            cb.skin_palette_offset = skin_palette_offset;
            cb.skin_bone_count = skin_bone_count;
            cb.skin_pad0 = skin_pad0;
            cb.skin_pad1 = skin_pad1;
            std::memcpy(m.pData, &cb, sizeof(cb));
            ctx->Unmap(object_cb.Get(), 0);
        }
    }

    void ShadeGround(int32_t mesh_id, const StaticInstanceGPU& g, float dist) {
        const auto xyz = [](const Vec4& v) { return Vec3{ v.x, v.y, v.z }; };
        tc_mirror.AddThing(mesh_id, xyz(g.m0), xyz(g.m1), xyz(g.m2), xyz(g.m3), dist);
    }

    void DrawGpuMeshInstanced(
        const GpuMesh& mesh,
        ID3D11Buffer* inst_vb,
        uint32_t inst_count,
        uint32_t inst_start,
        MeshPassMode mode,
        float default_roughness,
        float default_metallic,
        bool force_rotor_blur = false,
        bool force_double_sided = false,
        float opaque_flags = 0.0f,
        float vehicle_damage_frac = 0.0f,
        bool suppress_rotor_blur = false,
        uint32_t palette_offset = UINT32_MAX,
        uint32_t bone_count = 0u,
        bool track_skin_stats = false,
        uint32_t lod_idx = 0u)
    {
        if (!mesh.valid() || !inst_vb || inst_count == 0) return;

        ID3D11Buffer* lvb = nullptr;
        ID3D11Buffer* lsvb = nullptr;
        ID3D11Buffer* lib = nullptr;
        uint32_t lidx_cnt = 0u;
        const std::vector<GpuSubMesh>* lsms = nullptr;
        bool lskin = false, ltrans = false;
        mesh.GetLodViews(lod_idx, lvb, lsvb, lib, lidx_cnt, lsms, lskin, ltrans);
        if (!lvb || !lib || !lsms || lsms->empty()) return;
        if ((mode == MeshPassMode::Translucent || mode == MeshPassMode::DecalOverlay) && !ltrans && !force_rotor_blur) return;

        const bool use_skin = lskin && lsvb && palette_offset != UINT32_MAX && bone_count > 0u;
        ID3D11Buffer* vbs[3] = {
            lvb,
            inst_vb,
            use_skin ? lsvb : dummy_skin_vb.Get()
        };
        UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), use_skin ? static_cast<UINT>(sizeof(SkinVertexData)) : 0u};
        UINT offsets[3] = {0, inst_start * static_cast<UINT>(sizeof(StaticInstanceGPU)), 0};
        const bool tc_glass = mode == MeshPassMode::Translucent;
        const bool tc_piece = tc_statics && (tc_glass || mode == MeshPassMode::Opaque) && !use_skin;
        ID3D11Buffer* graph_vb = nullptr;
        if (tc_piece) {
            const bool far_copy = lod_idx > 0u && lod_idx <= 3u && mesh.extra_lods[lod_idx - 1u].valid();
            graph_vb = far_copy ? mesh.extra_lods[lod_idx - 1u].graph_vb.Get() : mesh.graph_vb.Get();
            if (graph_vb) { vbs[2] = graph_vb; strides[2] = static_cast<UINT>(sizeof(GraphVertexData)); }
        }
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(lib, DXGI_FORMAT_R32_UINT, 0);

        bool drew_skinned = false, gun_ps = false;
        ComPtr<ID3D11PixelShader> usual_ps;
        for (const auto& sm : *lsms) {
            if (sm.index_count == 0) continue;
            if (suppress_rotor_blur && sm.is_rotor_blur) continue;
            const bool is_decal = sm.is_decal_overlay;
            const bool is_rotor = !suppress_rotor_blur && !is_decal && (sm.is_rotor_blur || force_rotor_blur);
            const bool is_translucent = is_rotor || (!is_decal && (sm.alpha_blend || sm.is_optic_glass));

            if (mode == MeshPassMode::Shadow && (is_translucent || is_decal)) continue;
            if (mode == MeshPassMode::Opaque && (is_translucent || is_decal)) continue;
            if (mode == MeshPassMode::Road && (sm.is_optic_glass || sm.is_rotor_blur || is_decal)) continue;
            if (mode == MeshPassMode::Translucent && !is_translucent) continue;
            if (mode == MeshPassMode::DecalOverlay && !is_decal) continue;

            const bool own_reticle = draw_textures != &level_textures; // TC's sights have a real one, the glass needs no dot
            const bool held_cutout = own_reticle && sm.alpha_test;
            const bool is_gunmetal_pass = (opaque_flags > 6.5f && opaque_flags < 7.5f) && !held_cutout;
            const bool is_tc_arms_pass = (opaque_flags > 10.5f && opaque_flags < 11.5f);
            const bool suppress_detail_tex = is_gunmetal_pass || is_tc_arms_pass;
            const float cutoff = ((mode == MeshPassMode::Road || (!is_translucent && !is_decal)) && !is_gunmetal_pass && sm.alpha_test) ? 0.35f : 0.0f;
            const float eff_opaque_flags = held_cutout || (opaque_flags < 0.1f && cutoff > 0.05f && sm.is_rigid_cutout) ? 0.25f
                : opaque_flags < 0.1f && cutoff > 0.05f && tc.Active() ? 0.12f : opaque_flags;
            const float flags = (mode == MeshPassMode::Road) ? 0.0f : (is_rotor ? 2.0f : (sm.is_optic_glass ? (own_reticle || sm.material_class == MaterialClass::OpticGlass ? 13.0f : 8.0f)
                : (sm.material_class == MaterialClass::SightMark ? 12.0f : (sm.alpha_blend ? 3.0f : eff_opaque_flags))));
            Vec4 obj_tint = sm.base_color;
            if (flags > 3.5f && flags < 5.5f) {
                obj_tint.w = clamp_val(vehicle_damage_frac, 0.0f, 1.0f);
            }
            Vec4 extra{}, tflags{}, extra2{};
            BuildSubMeshPbrParams(sm, extra, tflags, &extra2);
            if (!use_skin) extra2.w = sm.glow;
            if (suppress_detail_tex) {
                extra2.x = 0.0f;
                extra2.y = 0.0f;
            }
            uint32_t cb_pal_ofs = UINT32_MAX;
            uint32_t cb_bone_cnt = 0u;
            if (use_skin) {
                extra2.z = 1.0f;
                cb_pal_ofs = palette_offset;
                cb_bone_cnt = bone_count;
            }
            if (mode == MeshPassMode::Opaque && PaintOf(sm)) {
                if (!usual_ps) ctx->PSGetShader(&usual_ps, nullptr, nullptr);
                gun_ps = true;
                BindPaint(*PaintOf(sm));
                UpdateObjectCB(Mat4::identity(), sm.base_color, default_roughness, default_metallic, cutoff, opaque_flags, extra, tflags, extra2, cb_pal_ofs, cb_bone_cnt, 0u, mesh.sways ? 1u : 0u);
                ctx->RSSetState((force_double_sided || sm.double_sided) ? rs_no_cull.Get() : rs_cull_back.Get());
                ctx->DrawIndexedInstanced(sm.index_count, inst_count, sm.index_offset, 0, 0);
                drew_skinned = drew_skinned || use_skin;
                continue;
            }
            if (gun_ps) ctx->PSSetShader(usual_ps.Get(), nullptr, 0);
            gun_ps = false;
            if (tc_piece) {
                const float no_factor[4] = {};
                if (tc_graphs.Bind(ctx.Get(), sm.graph)) {
                    if (tc_glass) ctx->OMSetBlendState(bs_premul.Get(), no_factor, 0xFFFFFFFF);
                    extra2.z = graph_vb ? -2.0f : -1.0f;
                    UpdateObjectCB(Mat4::identity(), obj_tint, default_roughness, default_metallic, cutoff, flags, extra, tflags, extra2, cb_pal_ofs, cb_bone_cnt, 0u, mesh.sways ? 1u : 0u);
                    ctx->RSSetState((force_double_sided || sm.double_sided) ? rs_no_cull.Get() : rs_cull_back.Get());
                    ctx->DrawIndexedInstanced(sm.index_count, inst_count, sm.index_offset, 0, 0);
                    continue;
                }
                ctx->PSSetShader(tc_glass ? static_ps.Get() : tc_static_ps.Get(), nullptr, 0);
                if (tc_glass) ctx->OMSetBlendState(bs_alpha.Get(), no_factor, 0xFFFFFFFF);
                tc_graphs.Unbind();
            }
            UpdateObjectCB(Mat4::identity(), obj_tint, default_roughness, default_metallic, cutoff, flags, extra, tflags, extra2, cb_pal_ofs, cb_bone_cnt, 0u, mesh.sways ? 1u : 0u);

            ID3D11ShaderResourceView* diff_srv = GetTexOrWhite(sm.diffuse_tex_id);
            ctx->PSSetShaderResources(0, 1, &diff_srv);
            if (mode == MeshPassMode::Shadow) {
                if (!suppress_detail_tex && sm.cutout_uses_detail_alpha) {
                    ID3D11ShaderResourceView* det_srv = (sm.detail_tex_id >= 0) ? GetTexOrWhite(sm.detail_tex_id) : neutral_detail_srv.Get();
                    ctx->PSSetShaderResources(3, 1, &det_srv);
                }
            } else {
                ID3D11ShaderResourceView* norm_srv = (sm.normal_tex_id >= 0) ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get();
                ID3D11ShaderResourceView* det_srv = (!suppress_detail_tex && sm.detail_tex_id >= 0) ? GetTexOrWhite(sm.detail_tex_id) : neutral_detail_srv.Get();
                ID3D11ShaderResourceView* spec_srv = GetTexOrNeutralSpec(sm.specular_tex_id);
                ctx->PSSetShaderResources(1, 1, &norm_srv);
                ctx->PSSetShaderResources(3, 1, &det_srv);
                ctx->PSSetShaderResources(4, 1, &spec_srv);
                if (mode == MeshPassMode::DecalOverlay) {
                    ctx->RSSetState((force_double_sided || sm.double_sided) ? rs_mesh_decal_nocull.Get() : rs_mesh_decal_cull.Get());
                } else if (mode == MeshPassMode::Road) {
                    ctx->RSSetState(rs_road.Get());
                } else {
                    ctx->RSSetState((force_double_sided || sm.double_sided || is_translucent) ? rs_no_cull.Get() : rs_cull_back.Get());
                }
            }

            ctx->DrawIndexedInstanced(sm.index_count, inst_count, sm.index_offset, 0, 0);
            drew_skinned = drew_skinned || use_skin;
        }
        if (gun_ps) ctx->PSSetShader(usual_ps.Get(), nullptr, 0);
        if (drew_skinned && track_skin_stats) {
            ++skin_stats.skinned_draw_calls;
            skin_stats.nonzero_skinned_vertices += mesh.nonzero_skin_vertex_count;
        }
    }

    void RenderSsaoPass(const Mat4& proj, const Mat4& inv_proj, const Vec3& sun_view_dir, float sscs_strength) {
        if (!depth_srv || !ssao_rtv[0] || !ssao_rtv[1] || !ssao_ps || !ssao_blur_ps || !ssao_apply_ps) return;
        if (!picture.ambient_occlusion && sscs_strength <= 0.0f) return;

        auto update_ssao_cb = [&](float tx, float ty, float dx, float dy) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(ssao_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                SsaoCBData cb;
                cb.proj = proj;
                cb.inv_proj = inv_proj;
                cb.params0 = {tx, ty, 1.45f, 0.045f};
                cb.params1 = {1.35f, 165.0f, dx, dy};
                cb.sun_view_dir = {sun_view_dir.x, sun_view_dir.y, sun_view_dir.z, sscs_strength};
                cb.sscs_params = {0.72f, 0.13f, 52.0f, static_cast<float>(frame_index & 255ull)};
                std::memcpy(m.pData, &cb, sizeof(cb));
                ctx->Unmap(ssao_cb.Get(), 0);
            }
        };

        ID3D11ShaderResourceView* null2[2] = {nullptr, nullptr};
        ctx->OMSetRenderTargets(0, nullptr, nullptr); // Unbind depth_dsv so depth_srv can be sampled cleanly!
        ctx->RSSetState(rs_no_cull.Get());
        ctx->OMSetDepthStencilState(dss_disabled.Get(), 0);
        ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(fullscreen_vs.Get(), nullptr, 0);

        ID3D11Buffer* cb_ptr = ssao_cb.Get();
        ctx->PSSetConstantBuffers(0, 1, &cb_ptr);
        ID3D11SamplerState* samps[2] = {samp_point_clamp.Get(), samp_linear_clamp.Get()};
        ctx->PSSetSamplers(0, 2, samps);

        const float stx = 1.0f / static_cast<float>(ssao_w);
        const float sty = 1.0f / static_cast<float>(ssao_h);
        D3D11_VIEWPORT svp{0.0f, 0.0f, static_cast<float>(ssao_w), static_cast<float>(ssao_h), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &svp);

        // Pass 1: Half-Res 8-Tap Hemisphere SSAO -> ssao[0]
        if (!picture.ambient_occlusion) {
            const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            ctx->ClearRenderTargetView(ssao_rtv[0].Get(), white);
        } else {
            ID3D11RenderTargetView* rtv0 = ssao_rtv[0].Get();
            ctx->OMSetRenderTargets(1, &rtv0, nullptr);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), nullptr};
            ctx->PSSetShaderResources(0, 2, srvs);
            ctx->PSSetShader(ssao_ps.Get(), nullptr, 0);
            update_ssao_cb(stx, sty, 0.0f, 0.0f);
            ctx->Draw(3, 0);
        }

        // Pass 2: Horizontal Bilateral Blur (ssao[0] -> ssao[1])
        if (picture.ambient_occlusion) {
            ctx->PSSetShaderResources(0, 2, null2);
            ID3D11RenderTargetView* rtv1 = ssao_rtv[1].Get();
            ctx->OMSetRenderTargets(1, &rtv1, nullptr);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), ssao_srv[0].Get()};
            ctx->PSSetShaderResources(0, 2, srvs);
            ctx->PSSetShader(ssao_blur_ps.Get(), nullptr, 0);
            update_ssao_cb(stx, sty, 1.0f, 0.0f);
            ctx->Draw(3, 0);
        }

        // Pass 3: Vertical Bilateral Blur (ssao[1] -> ssao[0])
        if (picture.ambient_occlusion) {
            ctx->PSSetShaderResources(0, 2, null2);
            ID3D11RenderTargetView* rtv0 = ssao_rtv[0].Get();
            ctx->OMSetRenderTargets(1, &rtv0, nullptr);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), ssao_srv[1].Get()};
            ctx->PSSetShaderResources(0, 2, srvs);
            update_ssao_cb(stx, sty, 0.0f, 1.0f);
            ctx->Draw(3, 0);
        }

        // Pass 4: Multiply blurred SSAO + Full-Res 6-Step Screen-Space Sun Contact Shadows (SSCS) onto opaque HDR scene!
        {
            ctx->PSSetShaderResources(0, 2, null2);
            D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
            ctx->RSSetViewports(1, &fvp);
            ID3D11RenderTargetView* hrtv = hdr_rtv.Get();
            ctx->OMSetRenderTargets(1, &hrtv, nullptr);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(bs_multiply.Get(), bf, 0xFFFFFFFF);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), ssao_srv[0].Get()};
            ctx->PSSetShaderResources(0, 2, srvs);
            ctx->PSSetShader(ssao_apply_ps.Get(), nullptr, 0);
            update_ssao_cb(1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), 0.0f, 0.0f);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 2, null2);
        }
    }

    // Sprint 15: Half-Res Raymarched Fly-Through 3D Volumetric Clouds + Seamless HDR Composite
    void RenderVolumetricCloudsPass() {
        if (!depth_srv || !cloud_rtv || !cloud_srv || !volumetric_clouds_ps || !volumetric_clouds_composite_ps) return;

        ID3D11ShaderResourceView* null2[2] = {nullptr, nullptr};
        ctx->OMSetRenderTargets(0, nullptr, nullptr); // Unbind depth_dsv before reading depth_srv!
        ctx->RSSetState(rs_no_cull.Get());
        ctx->OMSetDepthStencilState(dss_disabled.Get(), 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(fullscreen_vs.Get(), nullptr, 0);

        ID3D11Buffer* fcb = frame_cb.Get();
        ctx->PSSetConstantBuffers(0, 1, &fcb);
        ID3D11SamplerState* csamps[2] = {samp_point_clamp.Get(), samp_linear_clamp.Get()};
        ctx->PSSetSamplers(0, 2, csamps);

        // Pass 1: Half-res (W/2 x H/2) 22-step jittered 3D cumulus raymarch -> cloud_tex (RGBA16F)
        {
            D3D11_VIEWPORT cvp{0.0f, 0.0f, static_cast<float>(cloud_w), static_cast<float>(cloud_h), 0.0f, 1.0f};
            ctx->RSSetViewports(1, &cvp);
            ID3D11RenderTargetView* crtv = cloud_rtv.Get();
            ctx->OMSetRenderTargets(1, &crtv, nullptr);
            ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), nullptr};
            ctx->PSSetShaderResources(0, 2, srvs);
            ctx->PSSetShader(volumetric_clouds_ps.Get(), nullptr, 0);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 2, null2);
        }

        // Pass 2: Full-res composite onto HDR scene: L_final = cloud.rgb + L_scene * cloud.a
        {
            D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
            ctx->RSSetViewports(1, &fvp);
            ID3D11RenderTargetView* hrtv = hdr_rtv.Get();
            ctx->OMSetRenderTargets(1, &hrtv, nullptr);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(bs_cloud_composite.Get(), bf, 0xFFFFFFFF);
            ID3D11ShaderResourceView* srvs[2] = {depth_srv.Get(), cloud_srv.Get()};
            ctx->PSSetShaderResources(0, 2, srvs);
            ctx->PSSetShader(volumetric_clouds_composite_ps.Get(), nullptr, 0);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 2, null2);
        }
    }

    // Sprint 15: Glossy Wet Storm Puddle SSR (OvercastStorm only)
    void RenderWetStormSsrPass() {
        if (!opaque_scene_srv || !opaque_depth_srv || !wet_storm_ssr_ps) return;

        ID3D11ShaderResourceView* null2[2] = {nullptr, nullptr};
        D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &fvp);
        ID3D11RenderTargetView* hrtv = hdr_rtv.Get();
        ctx->OMSetRenderTargets(1, &hrtv, nullptr);
        ctx->RSSetState(rs_no_cull.Get());
        ctx->OMSetDepthStencilState(dss_disabled.Get(), 0);
        const float bf[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(bs_alpha.Get(), bf, 0xFFFFFFFF);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(fullscreen_vs.Get(), nullptr, 0);
        ctx->PSSetShader(wet_storm_ssr_ps.Get(), nullptr, 0);

        ID3D11Buffer* fcb = frame_cb.Get();
        ctx->PSSetConstantBuffers(0, 1, &fcb);
        ID3D11SamplerState* samps[2] = {samp_linear_clamp.Get(), samp_point_clamp.Get()};
        ctx->PSSetSamplers(0, 2, samps);
        ID3D11ShaderResourceView* srvs[2] = {opaque_scene_srv.Get(), opaque_depth_srv.Get()};
        ctx->PSSetShaderResources(0, 2, srvs);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 2, null2);
    }

    // Sprint 15: Karis-Weighted HDR Temporal Anti-Aliasing (TAA) Resolve Pass (3x3 YCoCg Clamp!)
    void RenderTaaResolvePass(const Mat4& inv_vp_unjittered, bool reset_history, ID3D11ShaderResourceView* moved = nullptr, bool new_in_alpha = false) {
        if (!taa_resolve_ps || !taa_rtv[0] || !taa_rtv[1] || !opaque_depth_srv || !hdr_srv) return;

        const uint32_t curr_idx = taa_hist_idx;
        const uint32_t prev_idx = 1u - taa_hist_idx;

        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(taa_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                TaaCBData cb;
                cb.inv_view_proj_unjittered = inv_vp_unjittered;
                cb.prev_view_proj = prev_view_proj;
                cb.params0 = {
                    1.0f / static_cast<float>(width),
                    1.0f / static_cast<float>(height),
                    (reset_history || !taa_history_valid) ? 1.0f : 0.0f,
                    0.86f
                };
                cb.params1 = {
                    static_cast<float>(width),
                    static_cast<float>(height),
                    0.25f,
                    moved ? 1.0f : new_in_alpha ? 2.0f : 0.0f
                };
                std::memcpy(m.pData, &cb, sizeof(cb));
                ctx->Unmap(taa_cb.Get(), 0);
            }
        }

        ID3D11ShaderResourceView* null3[4] = {nullptr, nullptr, nullptr, nullptr};
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &fvp);
        ID3D11RenderTargetView* trtv = taa_rtv[curr_idx].Get();
        ctx->OMSetRenderTargets(1, &trtv, nullptr);
        ctx->RSSetState(rs_no_cull.Get());
        ctx->OMSetDepthStencilState(dss_disabled.Get(), 0);
        ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(fullscreen_vs.Get(), nullptr, 0);
        ctx->PSSetShader(taa_resolve_ps.Get(), nullptr, 0);

        ID3D11Buffer* cb_ptr = taa_cb.Get();
        ctx->PSSetConstantBuffers(0, 1, &cb_ptr);
        ID3D11SamplerState* samps[2] = {samp_linear_clamp.Get(), samp_point_clamp.Get()};
        ctx->PSSetSamplers(0, 2, samps);
        ID3D11ShaderResourceView* srvs[4] = {hdr_srv.Get(), taa_srv[prev_idx].Get(), opaque_depth_srv.Get(), moved};
        ctx->PSSetShaderResources(0, 4, srvs);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 4, null3);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);

        // Copy TAA-resolved pure world radiance into hdr_tex (before 1P cockpit/weapon + Bloom + CAS!)
        ctx->CopyResource(hdr_tex.Get(), taa_tex[curr_idx].Get());
        taa_hist_idx = prev_idx;
        taa_history_valid = true;
    }

    void BuildDynamicVehicleAndFlagInstances(
        const RenderFrameData& frame,
        const Frustum6Planes& frustum,
        float fov_y_rad,
        float viewport_h,
        RenderPerfStats& cur_perf,
        std::vector<StaticInstanceGPU>& out_insts,
        std::vector<DynamicDrawItem>& out_draws)
    {
        out_insts.clear();
        out_draws.clear();

        auto push_draw = [&](const GpuMesh* m, const Mat4& xform, const Vec4& tint, float rough, float metal,
                             bool force_rotor = false, bool force_double_sided = false, float opaque_flags = 0.0f,
                             float damage_frac = 0.0f, bool suppress_rotor_blur = false,
                             uint32_t palette_offset = UINT32_MAX, uint32_t bone_count = 0u, bool has_skinning = false,
                             bool force_visible = false) {
            if (!m || !m->valid() || out_insts.size() >= 2048) return;
            Vec3 center{ xform.m[3][0], xform.m[3][1], xform.m[3][2] };
            float rad = 2.5f;
            bool in_frustum = true;
            if (m->bounds.valid()) {
                const Vec3 lc = (m->bounds.min_pt + m->bounds.max_pt) * 0.5f;
                const Vec3 le = (m->bounds.max_pt - m->bounds.min_pt) * 0.5f;
                const Vec3 wc = xform.transform_point(lc);
                const Vec3 we = {
                    std::fabs(xform.m[0][0]) * le.x + std::fabs(xform.m[1][0]) * le.y + std::fabs(xform.m[2][0]) * le.z + 2.0f,
                    std::fabs(xform.m[0][1]) * le.x + std::fabs(xform.m[1][1]) * le.y + std::fabs(xform.m[2][1]) * le.z + 2.0f,
                    std::fabs(xform.m[0][2]) * le.x + std::fabs(xform.m[1][2]) * le.y + std::fabs(xform.m[2][2]) * le.z + 2.0f
                };
                center = wc;
                rad = std::max(0.5f, length(we));
                in_frustum = force_visible || TestAabbInFrustum(frustum, wc - we, wc + we);
            } else {
                in_frustum = force_visible || TestSphereInFrustum(frustum, center, rad);
            }
            const float dist = length(center - frame.camera_pos);
            const float proj_px = ComputeProjectedScreenPx(rad, dist, fov_y_rad, viewport_h);
            const uint32_t lod_idx = SelectMeshLodIndex(proj_px, m->MaxLodIndex());
            const bool vis = in_frustum && (force_visible || proj_px >= 2.0f);
            if (vis) {
                cur_perf.lod_draws[lod_idx] += 1u;
            }
            uint32_t idx = static_cast<uint32_t>(out_insts.size());
            out_insts.push_back(MakeStaticInstance(xform, tint));
            out_draws.push_back({m, idx, rough, metal, force_rotor, force_double_sided, opaque_flags, damage_frac, suppress_rotor_blur, palette_offset, bone_count, has_skinning, lod_idx, vis});
        };

        // Sprint 13 + Sprint 35: When inside 1P 3D cockpit (Mode 0) OR inside 1P Virtual HUD No-Dash (Mode 1)
        // (and not in TV-missile cam), skip drawing the exterior hull & rotors of the player's own vehicle
        // so exterior nose cones / gun pods never z-fight or obstruct the pilot windscreen!
        const bool hide_player_veh_for_cockpit =
            (frame.active_cockpit_mesh_id >= 0 &&
             !frame.tv_missile_cam &&
             static_cast<size_t>(frame.active_cockpit_mesh_id) < level_meshes.size() &&
             level_meshes[static_cast<size_t>(frame.active_cockpit_mesh_id)].valid());
        const bool hide_player_veh_for_virtual_hud =
            (frame.hud.in_vehicle_idx >= 0 &&
             !frame.hud.vehicle_third_person &&
             frame.hud.vehicle_cam_mode == 1u &&
             !frame.tv_missile_cam);
        const bool hide_player_veh_exterior = hide_player_veh_for_cockpit || hide_player_veh_for_virtual_hud;

        // 1. Vehicles (StealthHeli + spinning rotors, K.I.T.T., A-Team Van, Tanks, Jeeps + Charred Wrecks!)
        for (const auto& v : frame.vehicles) {
            const bool is_1p_tank_gunner = v.player_occupied && !frame.hud.vehicle_third_person &&
                                           !frame.tv_missile_cam &&
                                           (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA);
            if ((hide_player_veh_exterior && v.player_occupied) || is_1p_tank_gunner || v.broke_up) continue;

            const GpuMesh* body = nullptr;
            if (v.body_mesh_id >= 0 && static_cast<size_t>(v.body_mesh_id) < level_meshes.size() && level_meshes[v.body_mesh_id].valid()) {
                body = &level_meshes[v.body_mesh_id];
            } else {
                body = (v.kind == VehicleKind::StealthHeli || v.kind == VehicleKind::Heli || v.kind == VehicleKind::BlackHawk)
                    ? &fallback_stealth_heli_body
                    : &fallback_car_mesh;
            }

            Mat4 veh_xf = v.transform;
            // Sprint 32: Material-class aware vehicle PBR (CARC matte armor = +0.0, INTERCEPTOR Clearcoat = +0.2, Aviation = +0.4)
            Vec4 tint = {1.0f, 1.0f, 1.0f, -1.0f};
            float rough = 0.68f, metal = 0.18f;
            float veh_mat_sub = 0.0f;
            // Sprint 30: Progressive vehicle hull damage charring & molten fire embers (healthy = 0.0, 100% unchanged!)
            float eff_damage = clamp_val(v.damage_frac, 0.0f, 1.0f);
            if (v.is_wreck) {
                eff_damage = 1.0f;
                // Charred dark metallic hull, tilted & settled heavily into battleground dirt (procedural soot + glowing embers!)
                tint = {0.22f, 0.19f, 0.17f, 0.25f};
                rough = 0.88f;
                metal = 0.25f;
                const float wreck_roll = ((v.vehicle_id & 1) != 0) ? 0.15f : -0.15f;
                const float wreck_pitch = 0.085f;
                veh_xf = Mat4::rotation_z(wreck_roll) * Mat4::rotation_x(wreck_pitch) *
                         Mat4::translation({0.0f, -0.18f, 0.0f}) * v.transform;
            } else {
                if (v.on_fire) {
                    eff_damage = std::max(eff_damage, 0.78f);
                }
                if (v.kind == VehicleKind::StealthHeli) {
                    rough = 0.22f; metal = 0.72f; veh_mat_sub = 0.40f;
                    if (body == &fallback_stealth_heli_body) tint = {0.14f, 0.16f, 0.20f, 0.80f};
                } else if (v.kind == VehicleKind::Jet || v.kind == VehicleKind::A10Warthog) {
                    rough = 0.26f; metal = 0.68f; veh_mat_sub = 0.40f;
                } else if (v.kind == VehicleKind::Heli || v.kind == VehicleKind::BlackHawk) {
                    rough = 0.32f; metal = 0.56f; veh_mat_sub = 0.40f;
                } else if (v.kind == VehicleKind::Interceptor) {
                    rough = 0.14f; metal = 0.84f; veh_mat_sub = 0.20f;
                    if (body == &fallback_car_mesh) tint = {0.06f, 0.065f, 0.08f, 0.86f};
                } else if (v.kind == VehicleKind::ATeamVan) {
                    rough = 0.46f; metal = 0.34f; veh_mat_sub = 0.0f;
                    if (body == &fallback_car_mesh) tint = {0.16f, 0.16f, 0.18f, 0.45f};
                } else if (body == &fallback_car_mesh) {
                    tint = (v.team == 1) ? Vec4{0.58f, 0.50f, 0.36f, 0.18f} : Vec4{0.28f, 0.36f, 0.28f, 0.18f};
                }
                if (eff_damage > 0.35f) {
                    const float dmg_t = clamp_val((eff_damage - 0.35f) / 0.55f, 0.0f, 1.0f);
                    rough = lerp(rough, 0.86f, dmg_t * 0.60f);
                    metal = lerp(metal, 0.18f, dmg_t * 0.50f);
                }
            }

            // Sprint 13+30+32: Tag dynamic vehicles with thermal FLIR flags + material class sub-code
            //   4.0/5.0 = CARC Armor, 4.2/5.2 = Automotive Clearcoat (INTERCEPTOR), 4.4/5.4 = Aerospace Aviation
            const float veh_thermal_flag = ((v.is_wreck || v.on_fire || v.turbo_active) ? 5.0f : 4.0f) + veh_mat_sub;
            const bool veh_skinned = v.has_skinning && v.palette_offset != UINT32_MAX && v.bone_count > 0u &&
                                     body && body->has_skinning && body->skin_vb &&
                                     (static_cast<uint64_t>(v.palette_offset) + v.bone_count <= raw_pal_cnt);
            const uint32_t veh_pal_ofs = veh_skinned
                ? ResolvePaletteSlice(body, v.palette_offset, v.bone_count, false)
                : UINT32_MAX;
            push_draw(body, veh_xf, tint, rough, metal, false, false, veh_thermal_flag, eff_damage, false,
                      veh_pal_ofs, veh_skinned ? v.bone_count : 0u, veh_skinned);

            // F-R3d: Aircraft / Vehicle 3P Walk-Around Interior (cockpit frame/dash/seats visible from door & canopy views)
            {
                int32_t int_mid = v.interior_mesh_id;
                if (int_mid < 0 && v.body_mesh_id >= 0) {
                    auto iit = veh_body_interiors.find(v.body_mesh_id);
                    if (iit != veh_body_interiors.end()) int_mid = iit->second;
                }
                if (int_mid >= 0 && static_cast<size_t>(int_mid) < level_meshes.size() && level_meshes[int_mid].valid()) {
                    const GpuMesh* im = &level_meshes[int_mid];
                    const bool int_skinned = v.interior_has_skinning && v.interior_palette_offset != UINT32_MAX &&
                                             v.interior_bone_count > 0u && im->has_skinning && im->skin_vb &&
                                             (static_cast<uint64_t>(v.interior_palette_offset) + v.interior_bone_count <= raw_pal_cnt);
                    const uint32_t int_pal_ofs = int_skinned
                        ? ResolvePaletteSlice(im, v.interior_palette_offset, v.interior_bone_count, false)
                        : UINT32_MAX;
                    push_draw(im, veh_xf, tint, 0.44f, 0.36f, false, false, veh_thermal_flag, eff_damage, false,
                              int_pal_ofs, int_skinned ? v.interior_bone_count : 0u, int_skinned);
                }
            }

            // F-R4: Aircraft Wing / Stub-Wing Pylon Missiles masked by VehicleRenderState::mounted_missile_mask
            if (!v.is_wreck && v.body_mesh_id >= 0 && v.mounted_missile_mask != 0u) {
                auto hpit = veh_body_hardpoints.find(v.body_mesh_id);
                if (hpit != veh_body_hardpoints.end()) {
                    for (const auto& hp : hpit->second) {
                        if (hp.pylon_index >= 32u) continue;
                        if ((v.mounted_missile_mask & (1u << hp.pylon_index)) == 0u) continue;
                        if (hp.missile_mesh_id >= 0 &&
                            static_cast<size_t>(hp.missile_mesh_id) < level_meshes.size() &&
                            level_meshes[hp.missile_mesh_id].valid()) {
                            const Mat4 mw = Mat4::rotation_yaw_pitch_roll(
                                                deg_to_rad(hp.local_rot_deg.x),
                                                deg_to_rad(hp.local_rot_deg.y),
                                                deg_to_rad(hp.local_rot_deg.z)) *
                                            Mat4::translation(hp.local_pos) * veh_xf;
                            push_draw(&level_meshes[hp.missile_mesh_id], mw, {1.0f, 1.0f, 1.0f, -1.0f},
                                      0.36f, 0.42f, false, false, 4.4f, 0.0f);
                        }
                    }
                }
            }

            // Sprint 17+30+55: Independent Rotating Tank/AA Turret & Mounted TC M2 Browning HMG / Black Hawk Door Guns
            if (v.turret_mesh_id >= 0 &&
                static_cast<size_t>(v.turret_mesh_id) < level_meshes.size() &&
                level_meshes[static_cast<size_t>(v.turret_mesh_id)].valid()) {
                const GpuMesh* turret = &level_meshes[static_cast<size_t>(v.turret_mesh_id)];
                const bool tur_skinned = v.turret_has_skinning && v.turret_palette_offset != UINT32_MAX &&
                                         v.turret_bone_count > 0u && turret->has_skinning && turret->skin_vb &&
                                         (static_cast<uint64_t>(v.turret_palette_offset) + v.turret_bone_count <= raw_pal_cnt);
                const uint32_t tur_pal_ofs = tur_skinned
                    ? ResolvePaletteSlice(turret, v.turret_palette_offset, v.turret_bone_count, false)
                    : UINT32_MAX;
                Mat4 turret_xf;
                if (v.kind == VehicleKind::BlackHawk) {
                    turret_xf = veh_xf;
                } else {
                    const Vec3 turret_world_pos = veh_xf.transform_point(v.turret_offset);
                    const float eff_tpitch = (v.turret_barrel_skinned_independently && tur_skinned) ? 0.0f : v.turret_pitch;
                    if (v.is_wreck) {
                        const float wreck_roll = ((v.vehicle_id & 1) != 0) ? 0.15f : -0.15f;
                        const float wreck_pitch = 0.085f;
                        turret_xf = Mat4::scale(1.0f) *
                                    Mat4::rotation_yaw_pitch_roll(v.turret_yaw, -eff_tpitch + wreck_pitch, wreck_roll) *
                                    Mat4::translation(turret_world_pos);
                    } else {
                        turret_xf = Mat4::scale(1.0f) *
                                    Mat4::rotation_yaw_pitch_roll(v.turret_yaw, -eff_tpitch, 0.0f) *
                                    Mat4::translation(turret_world_pos);
                    }
                }
                push_draw(turret, turret_xf, tint, rough, metal, false, false, veh_thermal_flag, eff_damage, false,
                          tur_pal_ofs, tur_skinned ? v.turret_bone_count : 0u, tur_skinned);
            }

            // Spinning Main & Tail Rotors for StealthHeli & Helicopters (ZERO spin + charred dark on wrecks!)
            if (v.kind == VehicleKind::StealthHeli || v.kind == VehicleKind::Heli || v.kind == VehicleKind::BlackHawk) {
                const GpuMesh* main_r = (v.main_rotor_mesh_id >= 0 &&
                                         static_cast<size_t>(v.main_rotor_mesh_id) < level_meshes.size() &&
                                         level_meshes[v.main_rotor_mesh_id].valid())
                    ? &level_meshes[v.main_rotor_mesh_id]
                    : &fallback_main_rotor;
                const float mr_ang = v.is_wreck ? 0.42f : v.rotor_angle;
                const Vec4 r_tint = v.is_wreck ? Vec4{0.08f, 0.07f, 0.07f, 0.25f} : Vec4{0.18f, 0.19f, 0.21f, 0.55f};
                const float r_rough = v.is_wreck ? 0.88f : 0.35f;
                const float r_metal = v.is_wreck ? 0.25f : 0.55f;
                const bool mr_skinned = v.main_rotor_has_skinning && v.main_rotor_palette_offset != UINT32_MAX &&
                                        v.main_rotor_bone_count > 0u && main_r->has_skinning && main_r->skin_vb &&
                                        (static_cast<uint64_t>(v.main_rotor_palette_offset) + v.main_rotor_bone_count <= raw_pal_cnt);
                const uint32_t mr_pal_ofs = mr_skinned
                    ? ResolvePaletteSlice(main_r, v.main_rotor_palette_offset, v.main_rotor_bone_count, false)
                    : UINT32_MAX;
                Mat4 mr_xf = Mat4::rotation_y(mr_ang) * Mat4::translation(v.main_rotor_offset) * veh_xf;
                push_draw(main_r, mr_xf, r_tint, r_rough, r_metal, false, false, 0.0f, 0.0f, v.is_wreck,
                          mr_pal_ofs, mr_skinned ? v.main_rotor_bone_count : 0u, mr_skinned);

                const GpuMesh* tail_r = (v.tail_rotor_mesh_id >= 0 &&
                                         static_cast<size_t>(v.tail_rotor_mesh_id) < level_meshes.size() &&
                                         level_meshes[v.tail_rotor_mesh_id].valid())
                    ? &level_meshes[v.tail_rotor_mesh_id]
                    : &fallback_tail_rotor;
                const float tr_ang = v.is_wreck ? 0.0f : (v.rotor_angle * 2.4f);
                const bool tr_skinned = v.tail_rotor_has_skinning && v.tail_rotor_palette_offset != UINT32_MAX &&
                                        v.tail_rotor_bone_count > 0u && tail_r->has_skinning && tail_r->skin_vb &&
                                        (static_cast<uint64_t>(v.tail_rotor_palette_offset) + v.tail_rotor_bone_count <= raw_pal_cnt);
                const uint32_t tr_pal_ofs = tr_skinned
                    ? ResolvePaletteSlice(tail_r, v.tail_rotor_palette_offset, v.tail_rotor_bone_count, false)
                    : UINT32_MAX;
                Mat4 tr_xf = Mat4::rotation_x(tr_ang) * Mat4::translation(v.tail_rotor_offset) * veh_xf;
                push_draw(tail_r, tr_xf, r_tint, r_rough, r_metal, false, false, 0.0f, 0.0f, v.is_wreck,
                          tr_pal_ofs, tr_skinned ? v.tail_rotor_bone_count : 0u, tr_skinned);
            }
        }

        // 2. Control Point Flagpoles & Animated Team Banners
        // (on TC maps poles and flags belong to the level, see core/tc_flags.h)
        if (!tc.Active()) for (const auto& cp : frame.control_points) {
            Mat4 pole_xf = Mat4::translation(cp.pos);
            if (frame.fx.active) push_draw(&flag_pole_mesh, pole_xf, {0.17f, 0.18f, 0.19f, 0.65f}, 0.55f, 0.1f); // painted steel
            else push_draw(&flag_pole_mesh, pole_xf, {0.72f, 0.75f, 0.78f, 0.65f}, 0.35f, 0.65f);

            float cap_h = 3.0f + 9.8f * std::abs(cp.capture_progress);
            float flutter = std::sin(frame.time_sec * 3.8f + cp.pos.x * 0.1f) * 0.16f;
            Mat4 ban_xf = Mat4::rotation_y(flutter) * Mat4::translation(cp.pos + Vec3{0.0f, cap_h, 0.0f});
            // Sprint 42: Match HUD TeamColor (Team 1 US/AIX = Blue, Team 2 OPFOR = Red) and color live
            // by capture_progress so lowering turns neutral white at 0.0 and raising shows the capturing team.
            Vec4 fcol = {0.88f, 0.90f, 0.94f, 0.05f};
            if (cp.capture_progress > 0.05f) {
                fcol = {0.16f, 0.65f, 0.98f, 0.05f};      // Team 1 US/AIX Allied Blue
            } else if (cp.capture_progress < -0.05f) {
                fcol = {0.95f, 0.22f, 0.18f, 0.05f};      // Team 2 MEC/OPFOR Crimson Red
            } else if (cp.owner_team == 1) {
                fcol = {0.16f, 0.65f, 0.98f, 0.05f};
            } else if (cp.owner_team == 2) {
                fcol = {0.95f, 0.22f, 0.18f, 0.05f};
            }
            push_draw(&flag_banner_mesh, ban_xf, fcol, 0.78f, 0.05f);
        }

        // 2b. 3D Rush M-COM Stations + Pulsing Status Beacons (active sector M-COMs)
        // (on TC maps the stations belong to the level)
        if (!tc.Active() && frame.hud.rush_active && frame.hud.rush_mcom_count > 0u &&
            rush_mcom_chassis_mesh.valid() && rush_mcom_beacon_mesh.valid()) {
            const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
            for (uint8_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = frame.hud.rush_mcoms[mi];
                if (mcom.sector != frame.hud.rush_sector) continue;
                const float yaw = (mcom.index & 1u) ? -0.22f : 0.22f;
                Mat4 mcom_xf = Mat4::rotation_y(yaw) * Mat4::translation(mcom.pos);
                Vec4 chassis_tint{ 1.0f, 1.0f, 1.0f, -1.0f };
                Vec4 beacon_tint{ 1.25f, 0.78f, 0.16f, 0.0f };
                if (mcom.state == 2u) {
                    mcom_xf = Mat4::rotation_z(0.14f) * Mat4::rotation_x(-0.10f) * Mat4::rotation_y(yaw) *
                              Mat4::translation(mcom.pos + Vec3{ 0.0f, -0.06f, 0.0f });
                    chassis_tint = { 0.20f, 0.18f, 0.17f, -1.0f };
                    beacon_tint = { 0.04f, 0.02f, 0.02f, 0.0f };
                } else if (mcom.state == 1u) {
                    const float freq = (mcom.fuse_timer > 0.0f && mcom.fuse_timer < 8.0f) ? 20.0f : 12.0f;
                    const float pulse = 0.28f + 0.72f * (0.5f + 0.5f * std::sin(frame.time_sec * freq + static_cast<float>(mi) * 1.4f));
                    beacon_tint = { 3.60f * pulse, 0.45f * pulse, 0.08f * pulse, 0.0f };
                } else {
                    const float pulse = 0.85f + 0.15f * std::sin(frame.time_sec * 2.8f + static_cast<float>(mi) * 1.1f);
                    const float arm_w = clamp_val(mcom.arm_progress, 0.0f, 1.0f);
                    beacon_tint = {
                        lerp(1.25f, 2.80f, arm_w) * pulse,
                        lerp(0.78f, 0.36f, arm_w) * pulse,
                        lerp(0.16f, 0.08f, arm_w) * pulse,
                        0.0f
                    };
                }
                push_draw(&rush_mcom_chassis_mesh, mcom_xf, chassis_tint, (mcom.state == 2u) ? 0.88f : 0.46f, (mcom.state == 2u) ? 0.18f : 0.45f);
                push_draw(&rush_mcom_beacon_mesh, mcom_xf, beacon_tint, 0.15f, 0.05f, false, false, 1.0f);
            }
        }

        // 3. Flying 3D Frag Grenades (dark olive metallic sphere/cylinder tumbling in flight!)
        if (grenade_mesh.valid() && !CarriedDraws::Has(carried_set.get(), 0u, 1u)) {
            for (size_t gi = 0; gi < frame.active_grenades.size(); ++gi) {
                const Vec3& gpos = frame.active_grenades[gi];
                const float spin = frame.time_sec * 8.5f + static_cast<float>(gi) * 1.7f;
                Mat4 gxf = Mat4::rotation_x(spin) * Mat4::rotation_y(spin * 0.7f) * Mat4::translation(gpos);
                push_draw(&grenade_mesh, gxf, {0.20f, 0.29f, 0.16f, 0.38f}, 0.44f, 0.38f);
            }
        }

        // 4. Sprint 10: 3D Real TC2 Parachute Canopy (with gentle wind sway, real shadows & PBR lighting!)
        if (frame.player_parachuting) {
            const GpuMesh* chute = nullptr;
            bool is_real_chute = false;
            if (parachute_mesh_id >= 0 &&
                static_cast<size_t>(parachute_mesh_id) < level_meshes.size() &&
                level_meshes[static_cast<size_t>(parachute_mesh_id)].valid())
            {
                chute = &level_meshes[static_cast<size_t>(parachute_mesh_id)];
                is_real_chute = true;
            } else if (fallback_parachute_mesh.valid()) {
                chute = &fallback_parachute_mesh;
            }

            if (chute) {
                const float sway_roll = std::sin(frame.time_sec * 1.9f) * 0.08f;
                const float sway_pitch = std::cos(frame.time_sec * 1.4f) * 0.05f;
                constexpr float kHarnessPivotY = 1.45f; // Soldier shoulder harness height above feet

                Mat4 local_align = Mat4::identity();
                if (is_real_chute && frame.hud.tc.active) {
                    local_align = Mat4::translation({ 0.0f, -chute->bounds.min_pt.y, 0.0f }); // the lines end at the shoulders
                } else if (is_real_chute && chute->bounds.valid()) {
                    const Vec3 bmin = chute->bounds.min_pt;
                    const Vec3 bmax = chute->bounds.max_pt;
                    const float cx = (bmin.x + bmax.x) * 0.5f;
                    const float cz = (bmin.z + bmax.z) * 0.5f;
                    const float span_x = std::max(0.01f, bmax.x - bmin.x);
                    const float span_y = std::max(0.01f, bmax.y - bmin.y);
                    const float span_z = std::max(0.01f, bmax.z - bmin.z);
                    const float horiz = std::max(span_x, span_z);

                    // Normalize scale if TC2 parachute asset isn't already ~4..9m diameter
                    float sc = 1.0f;
                    if (horiz < 3.2f || horiz > 9.5f) {
                        sc = clamp_val(6.0f / horiz, 0.25f, 4.0f);
                    }
                    const float scaled_h = span_y * sc;

                    // Place canopy dome cleanly above player shoulders (~+2.2m..+4.2m above feet):
                    // - Dome-only mesh (scaled_h < 2.35m): seat skirt at +2.35m above feet (apex ~+3.8..+4.2m)
                    // - Full canopy+risers mesh (scaled_h >= 2.35m): place apex cleanly at +4.45m above feet
                    //   so the open olive-drab dome sits centered above the Marine in the 3P parachute camera!
                    float desired_min_y_world = (scaled_h < 2.35f)
                        ? 2.35f
                        : clamp_val(4.45f - scaled_h, 1.10f, 2.35f);
                    const float y_above_pivot = desired_min_y_world - kHarnessPivotY;

                    local_align =
                        Mat4::translation({-cx, -bmin.y, -cz}) *
                        Mat4::scale(sc) *
                        Mat4::translation({0.0f, y_above_pivot, 0.0f});
                } else {
                    // Fallback mesh already built in feet-space (+1.45m risers, +2.45m..+4.20m dome)
                    local_align = Mat4::translation({0.0f, -kHarnessPivotY, 0.0f});
                }

                const Mat4 chute_xf =
                    local_align *
                    Mat4::rotation_z(sway_roll) *
                    Mat4::rotation_x(sway_pitch) *
                    Mat4::rotation_y(frame.player_parachute_yaw) *
                    Mat4::translation(frame.player_parachute_pos + Vec3{0.0f, kHarnessPivotY, 0.0f});

                push_draw(chute, chute_xf, {1.0f, 1.0f, 1.0f, -1.0f}, 0.78f, 0.02f, false, true);
            }
        }

        // Sprint 64: Physical 3D Deployed World Gadgets (AmmoBox, MedkitBag, C4, AT Mine, Claymore, T-UGS, Smoke!)
        for (const auto& dg : frame.deployed_gadgets) {
            if (dg.gadget_id == 0u || dg.gadget_id >= static_cast<uint32_t>(KitGadgetId::Count)) continue;
            if (CarriedDraws::Has(carried_set.get(), dg.gadget_id, static_cast<uint8_t>(dg.team))) continue;
            const GpuMesh* gm = nullptr;
            if (gadget_meshes[dg.gadget_id].valid()) {
                gm = &gadget_meshes[dg.gadget_id];
            } else if (gadget_mesh_ids[dg.gadget_id] >= 0 &&
                       static_cast<size_t>(gadget_mesh_ids[dg.gadget_id]) < level_meshes.size() &&
                       level_meshes[static_cast<size_t>(gadget_mesh_ids[dg.gadget_id])].valid()) {
                gm = &level_meshes[static_cast<size_t>(gadget_mesh_ids[dg.gadget_id])];
            }
            if (!gm) continue;
            Mat4 rot = Mat4::rotation_y(dg.yaw);
            const Vec3 nrm = normalize(dg.normal, {0.0f, 1.0f, 0.0f});
            if (nrm.y < 0.92f) {
                const Vec3 fwd_ref{std::sin(dg.yaw), 0.0f, std::cos(dg.yaw)};
                Vec3 rgt_ax = normalize(cross(nrm, fwd_ref), {1.0f, 0.0f, 0.0f});
                if (length_sq(rgt_ax) < 0.01f) rgt_ax = normalize(cross(nrm, Vec3{0.0f, 1.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
                const Vec3 fwd_ax = normalize(cross(rgt_ax, nrm), {0.0f, 0.0f, 1.0f});
                rot = Mat4::identity();
                rot.m[0][0] = rgt_ax.x; rot.m[0][1] = rgt_ax.y; rot.m[0][2] = rgt_ax.z;
                rot.m[1][0] = nrm.x;    rot.m[1][1] = nrm.y;    rot.m[1][2] = nrm.z;
                rot.m[2][0] = fwd_ax.x; rot.m[2][1] = fwd_ax.y; rot.m[2][2] = fwd_ax.z;
            }
            Mat4 local_fix = Mat4::identity();
            if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::AtMine) && gm->bounds.valid()) {
                const Vec3 gext = gm->bounds.max_pt - gm->bounds.min_pt;
                if (gext.y > gext.z * 1.6f) {
                    const float cy = (gm->bounds.min_pt.y + gm->bounds.max_pt.y) * 0.5f;
                    const float lift_y = std::max(0.01f, -gm->bounds.min_pt.z);
                    local_fix = Mat4::translation({0.0f, -cy, 0.0f}) * Mat4::rotation_x(-kHalfPi) * Mat4::translation({0.0f, lift_y, 0.0f});
                }
            }
            push_draw(gm, local_fix * rot * Mat4::translation(dg.pos), {1.0f, 1.0f, 1.0f, -1.0f}, 0.42f, 0.35f, false, true, 7.0f);
        }

        if (!out_insts.empty()) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(dynamic_static_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, out_insts.data(), out_insts.size() * sizeof(StaticInstanceGPU));
                ctx->Unmap(dynamic_static_inst_vb.Get(), 0);
            }
        }
    }

    void RenderGrenadeGlints(const RenderFrameData& frame) {
        if (frame.active_grenades.empty() || !grenade_glint_mesh.valid() || !grenade_glint_inst_vb || frame.fx.active) return;
        const size_t count = std::min<size_t>(frame.active_grenades.size(), 64);
        std::vector<StaticInstanceGPU> glints;
        glints.reserve(count);

        for (size_t i = 0; i < count; ++i) {
            const Vec3& gpos = frame.active_grenades[i];
            const float pulse = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(frame.time_sec * 16.0f + static_cast<float>(i) * 2.1f));
            const float sc = 0.65f + 0.60f * pulse;
            const float spin = frame.time_sec * 5.0f + static_cast<float>(i);
            Mat4 xf = Mat4::scale(sc) * Mat4::rotation_z(spin) * Mat4::rotation_y(spin * 0.6f) *
                      Mat4::translation(gpos + Vec3{0.0f, 0.08f, 0.0f});
            // Subtle pulsing HDR crimson danger glint so thrown frags are easy to track!
            glints.push_back(MakeStaticInstance(xf, {3.8f * pulse, 0.32f * pulse, 0.16f * pulse, 0.0f}));
        }

        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(grenade_glint_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, glints.data(), glints.size() * sizeof(StaticInstanceGPU));
            ctx->Unmap(grenade_glint_inst_vb.Get(), 0);
        }

        ctx->IASetInputLayout(static_layout.Get());
        ctx->VSSetShader(static_vs.Get(), nullptr, 0);
        ctx->PSSetShader(static_ps.Get(), nullptr, 0);
        ctx->RSSetState(rs_no_cull.Get());
        ctx->OMSetDepthStencilState(dss_read_only.Get(), 0);
        const float bf[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(bs_additive.Get(), bf, 0xFFFFFFFF);
        UpdateObjectCB(Mat4::identity(), {1.0f, 1.0f, 1.0f, 1.0f}, 0.1f, 0.0f, 0.0f, 1.0f); // flags=1 -> HDR emissive
        ID3D11ShaderResourceView* w_srv = white_srv.Get();
        ctx->PSSetShaderResources(0, 1, &w_srv);

        ID3D11Buffer* vbs[3] = {grenade_glint_mesh.vb.Get(), grenade_glint_inst_vb.Get(), dummy_skin_vb.Get()};
        UINT strides[3] = {sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u};
        UINT offsets[3] = {0, 0, 0};
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(grenade_glint_mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexedInstanced(grenade_glint_mesh.index_count, static_cast<UINT>(count), 0, 0, 0);
    }

    void BuildAndUploadDynamicLights(const RenderFrameData& frame, float intensity_boost) {
        struct CandidateLight {
            Vec3 pos;
            float radius;
            Vec3 color;
            float intensity;
            float score;
        };

        std::vector<CandidateLight> static_candidates;
        static_candidates.reserve(frame.static_point_lights.size());

        std::vector<CandidateLight> candidates;
        candidates.reserve(128);

        const Vec3 cam_pos = frame.camera_pos;
        auto push_candidate = [&](const Vec3& pos, float radius, const Vec3& col, float intensity, float priority) {
            if (radius <= 0.25f || intensity <= 0.005f) return;
            const float dist = std::sqrt(distance_sq(pos, cam_pos));
            if (dist > 520.0f + radius) return;
            const float score = priority * (intensity * radius) / (dist + 14.0f);
            candidates.push_back({pos, radius, col, intensity, score});
        };

        // 0. Static level lights (e.g. MP_Subway tunnel fixtures) into split budget pool
        // (TC levels light their lamps in tc_look.cpp)
        for (const auto& sl : frame.static_point_lights) {
            if (tc.Active() || sl.radius <= 0.25f || sl.intensity <= 0.005f) continue;
            const float dist = std::sqrt(distance_sq(sl.pos, cam_pos));
            if (dist > 520.0f + sl.radius) continue;
            const float score = (sl.intensity * sl.radius) / (dist + 8.0f);
            static_candidates.push_back({sl.pos, sl.radius, sl.color, sl.intensity, score});
        }

        // Flashes and fires of TC's effects carry their own light; the guesses below are for everything else
        const bool own_flashes = frame.fx.active;

        // 1. Explicit gameplay dynamic point lights (frame.point_lights: artillery, fireballs, scripted showcase lights)
        for (const auto& pl : frame.point_lights) {
            if (own_flashes) break;
            push_candidate(pl.pos, pl.radius, pl.color, pl.intensity, 3.4f);
        }

        // 1b. Active Rush M-COM Station Status Beacon Lights
        if (!tc.Active() && frame.hud.rush_active && frame.hud.rush_mcom_count > 0u) {
            const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
            for (uint8_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = frame.hud.rush_mcoms[mi];
                if (mcom.sector != frame.hud.rush_sector || mcom.state == 2u) continue;
                const Vec3 lpos = mcom.pos + Vec3{0.0f, 1.38f, 0.0f};
                if (mcom.state == 1u) {
                    const float freq = (mcom.fuse_timer > 0.0f && mcom.fuse_timer < 8.0f) ? 20.0f : 12.0f;
                    const float pulse = 0.25f + 0.75f * (0.5f + 0.5f * std::sin(frame.time_sec * freq + static_cast<float>(mi) * 1.4f));
                    push_candidate(lpos, 11.0f, {1.0f, 0.28f, 0.06f}, 2.25f * pulse, 4.5f);
                } else {
                    push_candidate(lpos, 4.8f, {1.0f, 0.72f, 0.22f}, 0.65f, 1.8f);
                }
            }
        }

        // 2. Priority #1: Player 1P weapon ADS forward muzzle light / hip-fire muzzle flash!
        // Sprint 29: When ADS muzzle flash light is active, inject high-priority warm amber-orange
        // forward point light at player_ads_muzzle_light_pos (radius=18m, {3.8, 2.2, 0.85}) so firing
        // through the scope visibly illuminates walls, terrain & enemies IN FRONT of the scope!
        if (own_flashes) {
            // nothing
        } else if (frame.player_ads_muzzle_light) {
            const float mf_env = (frame.hud.muzzle_flash_timer > 0.001f)
                ? clamp_val(frame.hud.muzzle_flash_timer * 18.0f, 0.65f, 1.0f)
                : 1.0f;
            push_candidate(frame.player_ads_muzzle_light_pos, 18.0f, {1.0f, 0.5789f, 0.2237f}, 1.15f * mf_env, 120.0f);
        } else if (frame.hud.muzzle_flash_timer > 0.01f && frame.hud.player_alive) {
            const float mf_env = clamp_val(frame.hud.muzzle_flash_timer * 15.0f, 0.35f, 1.0f);
            const Vec3 mf_pos = frame.camera_pos + frame.camera_fwd * 1.20f + frame.camera_right * 0.16f - frame.camera_up * 0.10f;
            push_candidate(mf_pos, 15.0f, {1.0f, 0.74f, 0.30f}, 3.4f * mf_env, 100.0f);
        }

        // 3. Priority #2: Active Explosions, Artillery Fireballs & Tank/Cannon/Gunfire Muzzle Flashes
        // Deduplicate close clusters so one fireball doesn't consume multiple slots across our 32-light budget!
        const size_t particle_start = candidates.size();
        for (const auto& p : frame.particles) {
            const auto ptype = static_cast<ParticleType>(p.type);
            float rad = 0.0f;
            Vec3 col = {1.0f, 0.55f, 0.18f};
            float inten = 0.0f;
            float prio = 1.0f;
            float merge_dist_sq = 6.0f * 6.0f;

            if (ptype == ParticleType::ExplosionFire) {
                const float age_env = 1.0f - clamp_val(p.age_frac, 0.0f, 1.0f) * 0.65f;
                const FireLight fire = FireLightOf(p.size, frame.weather);
                rad = fire.radius;
                col = {
                    clamp_val(lerp(1.0f, p.color.x, 0.35f), 0.35f, 1.25f),
                    clamp_val(lerp(0.46f, p.color.y, 0.35f), 0.18f, 0.85f),
                    clamp_val(lerp(0.10f, p.color.z, 0.35f), 0.03f, 0.45f)
                };
                inten = age_env * clamp_val(p.emissive, 1.0f, 3.2f) * fire.strength;
                prio = 6.2f;
                merge_dist_sq = 6.0f * 6.0f;
            } else if (ptype == ParticleType::MuzzleFlash) {
                const float age_env = 1.0f - clamp_val(p.age_frac, 0.0f, 1.0f);
                const bool heavy_cannon = (p.size >= 1.15f);
                rad = heavy_cannon ? clamp_val(18.0f + p.size * 3.0f, 18.0f, 28.0f) : 13.0f;
                col = heavy_cannon ? Vec3{1.0f, 0.66f, 0.24f} : Vec3{1.0f, 0.74f, 0.30f};
                inten = age_env * (heavy_cannon ? 3.4f : 2.15f) * FlashGlowOf(FlashShapeOf(p));
                prio = heavy_cannon ? 2.6f : 1.45f;
                merge_dist_sq = 4.5f * 4.5f;
            } else {
                continue;
            }

            if (inten <= 0.05f) continue;
            const float dist = std::sqrt(distance_sq(p.pos, cam_pos));
            if (dist > 480.0f + rad) continue;

            bool merged = false;
            for (size_t k = particle_start; k < candidates.size(); ++k) {
                if (distance_sq(candidates[k].pos, p.pos) < merge_dist_sq) {
                    if (inten > candidates[k].intensity) {
                        candidates[k].pos = p.pos;
                        candidates[k].intensity = std::min(inten * 1.12f, 9.5f);
                        candidates[k].radius = std::max(candidates[k].radius, rad);
                        candidates[k].score = std::max(candidates[k].score, prio * (candidates[k].intensity * candidates[k].radius) / (dist + 14.0f));
                    }
                    merged = true;
                    break;
                }
            }
            if (!merged && candidates.size() < 160) {
                push_candidate(p.pos, rad, col, inten, prio);
            }
        }

        // 4. Priority #3: Burning/Critical Vehicles (warm flickering orange firelight) & Jet Afterburners
        for (const auto& v : frame.vehicles) {
            const Vec3 fwd = normalize({v.transform.m[2][0], v.transform.m[2][1], v.transform.m[2][2]}, {0.0f, 0.0f, 1.0f});
            const Vec3 up = normalize({v.transform.m[1][0], v.transform.m[1][1], v.transform.m[1][2]}, {0.0f, 1.0f, 0.0f});
            if (v.turbo_active && !v.is_wreck) {
                const Vec3 burner_pos = v.pos - fwd * 3.8f + up * 0.5f;
                const float flicker = 0.88f + 0.12f * std::sin(frame.time_sec * 31.0f + static_cast<float>(v.vehicle_id) * 1.7f);
                const Vec3 col = (v.kind == VehicleKind::Jet) ? Vec3{0.58f, 0.72f, 1.0f} : Vec3{1.0f, 0.56f, 0.22f};
                push_candidate(burner_pos, 24.0f, col, 3.1f * flicker, 2.4f);
            }
            const float burning_intensity = v.is_wreck
                ? 0.85f
                : (v.on_fire ? clamp_val(0.65f + (v.damage_frac - 0.65f) * 1.0f, 0.65f, 1.0f)
                             : clamp_val((v.damage_frac - 0.62f) / 0.35f, 0.0f, 1.0f));
            if (!frame.fx.guest && (v.on_fire || v.is_wreck || burning_intensity > 0.10f)) { // TC's fires bring their own light
                // Sprint 30 + Sprint 34: Blazing multi-harmonic flickering warm orange-amber 3D engine firelight
                // casting real-time orange illumination on ground, walls, soldiers & neighboring armor!
                Vec3 engine_pos = v.pos + up * 1.55f;
                float fire_radius = 22.0f;
                if (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA) {
                    engine_pos = v.pos - fwd * 1.85f + up * 1.75f;
                    fire_radius = 27.0f;
                } else if (v.kind == VehicleKind::Jeep || v.kind == VehicleKind::Interceptor || v.kind == VehicleKind::ATeamVan) {
                    engine_pos = v.pos + fwd * 1.50f + up * 1.50f;
                    fire_radius = 23.0f;
                } else if (v.kind == VehicleKind::Jet || v.kind == VehicleKind::A10Warthog ||
                           v.kind == VehicleKind::Heli || v.kind == VehicleKind::StealthHeli || v.kind == VehicleKind::BlackHawk) {
                    engine_pos = v.pos - fwd * 1.60f + up * 1.45f;
                    fire_radius = 25.0f;
                } else if (v.kind == VehicleKind::Boat) {
                    engine_pos = v.pos - fwd * 1.80f + up * 1.35f;
                    fire_radius = 21.0f;
                }
                if (v.broke_up) { // its heaviest piece
                    engine_pos = v.pos + Vec3{ 0.0f, 1.3f, 0.0f };
                    fire_radius = 16.0f;
                }
                const float phase = static_cast<float>(v.vehicle_id) * 1.93f;
                const float flicker = 0.82f
                    + 0.12f * std::sin(frame.time_sec * 17.0f + phase)
                    + 0.06f * std::sin(frame.time_sec * 37.3f + phase * 2.1f);
                fire_radius *= 0.6f;
                // Effective linear HDR warm firelight color
                constexpr Vec3 kFireNormCol = {1.0f, 1.85f / 4.2f, 0.35f / 4.2f};
                const float base_inten = v.on_fire ? 4.35f : (v.is_wreck ? 3.55f : 3.20f);
                const float fire_intensity = base_inten * lerp(0.45f, 1.0f, burning_intensity) * flicker * FireLightOf(1.0f, frame.weather).strength * 1.4f;
                const float fire_priority = v.on_fire ? 5.4f : (v.is_wreck ? 3.8f : 3.1f);
                push_candidate(engine_pos, fire_radius, kFireNormCol, fire_intensity, fire_priority);
            }
        }

        if (frame.fx.guest) {
            for (const TcFxLight& l : frame.fx.lights) {
                const float much = std::max(l.color.x, std::max(l.color.y, l.color.z));
                if (much > 0.0f) push_candidate(l.pos, l.radius, l.color / much, much, 4.5f);
            }
        }

        // 5. Priority #4: Glowing Heavy Tracers (RPGs, tank rounds, autocannons, AA flak)
        // Deduplicated within 7m and capped so tracers enrich sunset/night battles across our 32 slots!
        const size_t tracer_start = candidates.size();
        uint32_t tracer_lights_added = 0u;
        for (const auto& tr : frame.tracers) {
            if (tracer_lights_added >= 12u || candidates.size() >= 192u) break;
            if (tr.thickness < 0.085f && tr.intensity < 3.6f) continue;

            const Vec3 head_pos = lerp(tr.start, tr.end, 0.78f);
            const float dist = std::sqrt(distance_sq(head_pos, cam_pos));
            if (dist > 220.0f) continue;

            bool merged = false;
            constexpr float kTracerMergeSq = 7.0f * 7.0f;
            for (size_t k = tracer_start; k < candidates.size(); ++k) {
                if (distance_sq(candidates[k].pos, head_pos) < kTracerMergeSq) {
                    merged = true;
                    break;
                }
            }
            if (merged) continue;

            const float tr_rad = clamp_val(9.0f + tr.thickness * 36.0f, 9.0f, 18.0f);
            const float tr_int = clamp_val(tr.intensity * 0.34f, 0.85f, 2.25f);
            const Vec3 tr_col = {
                clamp_val(tr.color.x, 0.2f, 1.2f),
                clamp_val(tr.color.y, 0.15f, 1.1f),
                clamp_val(tr.color.z, 0.05f, 1.1f)
            };
            push_candidate(head_pos, tr_rad, tr_col, tr_int, 1.25f);
            ++tracer_lights_added;
        }

        // Split 32-light budget: reserve up to 18 static tunnel lights + 14 dynamic gameplay lights,
        // reallocating any unused slots up to kMaxDynamicLights (32) total so tunnel lights are never
        // starved by muzzle flashes and TC2 outdoor maps still use all 32 slots for dynamic lights!
        auto cmp_cand = [](const CandidateLight& a, const CandidateLight& b) { return a.score > b.score; };
        std::sort(static_candidates.begin(), static_candidates.end(), cmp_cand);
        std::sort(candidates.begin(), candidates.end(), cmp_cand);

        const size_t base_stat = std::min<size_t>(static_candidates.size(), 18u);
        const size_t base_dyn  = std::min<size_t>(candidates.size(), 14u);
        size_t take_stat = base_stat;
        size_t take_dyn  = base_dyn;
        if (take_stat + take_dyn < kMaxDynamicLights) {
            const size_t spare = kMaxDynamicLights - (take_stat + take_dyn);
            const size_t add_stat = std::min(spare, static_candidates.size() - take_stat);
            take_stat += add_stat;
            const size_t spare2 = kMaxDynamicLights - (take_stat + take_dyn);
            take_dyn += std::min(spare2, candidates.size() - take_dyn);
        }

        DynamicLightsCBData cb{};
        cb.light_count = 0u;
        for (const TcFxLight& l : frame.fx.lights) {
            if (cb.light_count >= kMaxDynamicLights || frame.fx.guest) break;
            cb.pos_inv_rad[cb.light_count] = {l.pos.x, l.pos.y, l.pos.z, 1.0f / std::max(0.05f, std::max(l.radius, l.reach))};
            cb.col_intensity[cb.light_count] = {l.color.x, l.color.y, l.color.z, l.lamp ? -2.0f : l.reach > 0.0f ? -1.0f - std::min(l.radius, 90.0f) / 200.0f : -1.0f}; // negative: see B3FlashFall
            ++cb.light_count;
            if (l.lamp && cb.light_count < kMaxDynamicLights) {
                cb.pos_inv_rad[cb.light_count] = {l.axis.x, l.axis.y, l.axis.z, l.cos_outer};
                cb.col_intensity[cb.light_count] = {l.cos_inner, l.half_m2, 0.0f, 0.0f};
                ++cb.light_count;
            }
        }
        for (size_t i = 0; i < take_stat && cb.light_count < kMaxDynamicLights; ++i) {
            const auto& c = static_candidates[i];
            const uint32_t out_i = cb.light_count++;
            cb.pos_inv_rad[out_i] = {c.pos.x, c.pos.y, c.pos.z, 1.0f / std::max(0.25f, c.radius)};
            const float eff_int = std::min(c.intensity * intensity_boost, 2.20f);
            cb.col_intensity[out_i] = {c.color.x, c.color.y, c.color.z, eff_int};
        }
        for (size_t i = 0; i < take_dyn && cb.light_count < kMaxDynamicLights; ++i) {
            const auto& c = candidates[i];
            const uint32_t out_i = cb.light_count++;
            cb.pos_inv_rad[out_i] = {c.pos.x, c.pos.y, c.pos.z, 1.0f / std::max(0.25f, c.radius)};
            cb.col_intensity[out_i] = {c.color.x, c.color.y, c.color.z, c.intensity * intensity_boost};
        }

        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(dynamic_lights_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, &cb, sizeof(cb));
            ctx->Unmap(dynamic_lights_cb.Get(), 0);
        }
    }

    bool ReadbackLastFrame(std::vector<uint8_t>& out_rgba, uint32_t& out_w, uint32_t& out_h, uint32_t& out_pitch) {
        if (!device || !ctx || !last_frame_tex || !has_presented_frame) return false;

        D3D11_TEXTURE2D_DESC desc{};
        last_frame_tex->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;

        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) return false;
        ctx->CopyResource(staging.Get(), last_frame_tex.Get());

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

        out_w = desc.Width;
        out_h = desc.Height;
        out_pitch = desc.Width * 4;
        out_rgba.resize(static_cast<size_t>(out_pitch) * out_h);

        const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
        for (uint32_t y = 0; y < out_h; ++y) {
            std::memcpy(out_rgba.data() + static_cast<size_t>(y) * out_pitch,
                        src + static_cast<size_t>(y) * mapped.RowPitch,
                        out_pitch);
        }
        ctx->Unmap(staging.Get(), 0);
        return true;
    }
};

// ============================================================================
// Dx11Renderer Public Methods
// ============================================================================
Dx11Renderer::Dx11Renderer() : impl_(std::make_unique<Impl>()) {}
Dx11Renderer::~Dx11Renderer() { Shutdown(); }

bool Dx11Renderer::Init(void* hwnd_ptr, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error) {
    impl_->hwnd = static_cast<HWND>(hwnd_ptr);
    impl_->width = std::max(64u, width);
    impl_->height = std::max(64u, height);
    LoadClock::Steps steps;
    steps.Next("device");

    const D3D_FEATURE_LEVEL fl_req[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL fl_out = D3D_FEATURE_LEVEL_11_0;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        fl_req, _countof(fl_req), D3D11_SDK_VERSION,
        &impl_->device, &fl_out, &impl_->ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            fl_req, _countof(fl_req), D3D11_SDK_VERSION,
            &impl_->device, &fl_out, &impl_->ctx);
    }
    if (FAILED(hr)) {
        if (out_error) *out_error = "D3D11CreateDevice failed.";
        return false;
    }

    steps.Next("window");
    // Create Flip-Model Swapchain with tearing support for uncapped RTX 4090 FPS
    ComPtr<IDXGIDevice> dxgi_dev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory2;
    if (FAILED(impl_->device.As(&dxgi_dev)) ||
        FAILED(dxgi_dev->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory2)))) {
        if (out_error) *out_error = "Failed to query DXGI factory.";
        return false;
    }

    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(factory2.As(&factory5))) {
        BOOL tearing_ok = FALSE;
        if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing_ok, sizeof(tearing_ok)))) {
            impl_->allow_tearing = (tearing_ok == TRUE);
        }
    }

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = impl_->width;
    scd.Height = impl_->height;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.Flags = impl_->allow_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;

    hr = factory2->CreateSwapChainForHwnd(impl_->device.Get(), impl_->hwnd, &scd, nullptr, nullptr, &impl_->swapchain);
    if (FAILED(hr)) {
        // Fallback without tearing flag
        impl_->allow_tearing = false;
        scd.Flags = 0;
        hr = factory2->CreateSwapChainForHwnd(impl_->device.Get(), impl_->hwnd, &scd, nullptr, nullptr, &impl_->swapchain);
    }
    if (FAILED(hr)) {
        if (out_error) *out_error = "CreateSwapChainForHwnd failed.";
        return false;
    }
    factory2->MakeWindowAssociation(impl_->hwnd, DXGI_MWA_NO_ALT_ENTER);

    steps.Next("pictures to draw into");
    if (!impl_->CreateSizeDependentTargets(impl_->width, impl_->height, out_error)) return false;
    if (!impl_->CreateShadowMap(out_error)) return false;
    if (!impl_->CreateStatesAndBuffers(out_error)) return false;
    steps.Next("shaders");
    if (!impl_->CompileAllShaders(out_error)) return false;

    steps.Next("level on the graphics card");
    impl_->BuildTerrainAndWater(level.terrain);
    impl_->LoadTcGround(level);
    impl_->UploadLevelAssets(level);
    impl_->LoadCarried(level);

    steps.Next("what is drawn over the picture");
    if (!impl_->hud_renderer.Init(
            impl_->device.Get(),
            level,
            impl_->hud_vs.Get(),
            impl_->hud_ps.Get(),
            impl_->hud_layout.Get(),
            impl_->samp_point_clamp.Get(),
            impl_->samp_linear_clamp.Get(),
            impl_->bs_alpha.Get(),
            impl_->dss_disabled.Get(),
            impl_->rs_no_cull.Get())) {
        if (out_error) *out_error = "HudRenderer::Init failed.";
        return false;
    }

    impl_->taa_history_valid = false;
    impl_->frame_index = 0;
    HeldModelUploads::Get().Set(impl_.get(), [impl = impl_.get()](const std::shared_ptr<const HeldModel>& m) { impl->HeldOnGpu(m); });

    return true;
}

bool Dx11Renderer::ReloadLevel(const LoadedLevel& level, std::string* out_error) {
    if (!impl_ || !impl_->device || !impl_->ctx) {
        if (out_error) *out_error = "Dx11Renderer::ReloadLevel called before Init.";
        return false;
    }

    impl_->ctx->ClearState();
    impl_->ctx->Flush();

    impl_->terrain_vb.Reset();
    impl_->terrain_ib.Reset();
    impl_->terrain_index_count = 0;
    impl_->terrain_color_tex.Reset();
    impl_->terrain_color_srv.Reset();
    impl_->terrain_detail_srv.Reset();
    impl_->terrain_height_tex.Reset();
    impl_->terrain_height_srv.Reset();
    impl_->terrain_verts.clear();
    impl_->terrain_base_heights.clear();
    impl_->terrain_colormap_rgba.clear();
    impl_->terrain_gw = 0;
    impl_->terrain_gh = 0;
    impl_->terrain_cmap_w = 0;
    impl_->terrain_cmap_h = 0;
    impl_->static_batches.clear();
    impl_->placement_to_batch.clear();
    impl_->dirty_batch_flags.clear();
    impl_->level_tex_has_alpha.clear();
    impl_->road_meshes.clear();
    impl_->road_surfaces.clear();
    impl_->default_hidden_placements.clear();
    impl_->default_hidden_indices.clear();
    impl_->placement_damage_state.clear();
    impl_->active_damaged_placements.clear();
    impl_->veh_body_interiors.clear();
    impl_->veh_body_hardpoints.clear();
    impl_->fp_pose = Impl::FirstPersonPoseCache{};
    impl_->undergrowth_inst_vb.Reset();
    impl_->undergrowth_instance_count = 0;
    impl_->undergrowth_atlas_srv.Reset();
    impl_->water_vb.Reset();
    impl_->water_ib.Reset();
    impl_->water_index_count = 0;

    impl_->BuildTerrainAndWater(level.terrain);
    impl_->LoadTcGround(level);
    impl_->UploadLevelAssets(level);
    impl_->LoadCarried(level);

    impl_->hud_renderer.Shutdown();
    if (!impl_->hud_renderer.Init(
            impl_->device.Get(),
            level,
            impl_->hud_vs.Get(),
            impl_->hud_ps.Get(),
            impl_->hud_layout.Get(),
            impl_->samp_point_clamp.Get(),
            impl_->samp_linear_clamp.Get(),
            impl_->bs_alpha.Get(),
            impl_->dss_disabled.Get(),
            impl_->rs_no_cull.Get())) {
        if (out_error) *out_error = "HudRenderer::Init failed during ReloadLevel.";
        return false;
    }

    impl_->taa_history_valid = false;
    impl_->frame_index = 0;

    return true;
}

void Dx11Renderer::ApplyOptions(const OptionsState& opts) {
    if (!impl_) return;
    impl_->shadows_enabled = opts.shadows_enabled;
    impl_->view_distance_override = clamp_val(opts.view_distance, 400.0f, 5000.0f);
    impl_->SetPicture(opts.picture);
}

void Dx11Renderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->swapchain || width == 0 || height == 0) return;
    if (width == impl_->width && height == impl_->height) return;

    impl_->ctx->OMSetRenderTargets(0, nullptr, nullptr);
    impl_->backbuffer_rtv.Reset();
    impl_->last_frame_tex.Reset();

    UINT flags = impl_->allow_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
    if (SUCCEEDED(impl_->swapchain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, flags))) {
        std::string err;
        impl_->CreateSizeDependentTargets(width, height, &err);
    }
}

void Dx11Renderer::Render(const RenderFrameData& frame) {
    if (!impl_->ctx || !impl_->hdr_rtv || !impl_->backbuffer_rtv) return;
    const auto cpu_render_start = std::chrono::steady_clock::now();
    RenderPerfStats cur_perf{};
    auto* ctx = impl_->ctx.Get();

    if (!frame.render_3d_world) {
        D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &fvp);
        ID3D11RenderTargetView* bb_rtv = impl_->backbuffer_rtv.Get();
        ctx->OMSetRenderTargets(1, &bb_rtv, nullptr);
        const float bg[4] = {0.035f, 0.055f, 0.085f, 1.0f};
        ctx->ClearRenderTargetView(bb_rtv, bg);
        impl_->hud_renderer.Render(ctx, impl_->width, impl_->height, frame);
        if (impl_->last_frame_tex) {
            ComPtr<ID3D11Texture2D> bb;
            if (SUCCEEDED(impl_->swapchain->GetBuffer(0, IID_PPV_ARGS(&bb)))) {
                ctx->CopyResource(impl_->last_frame_tex.Get(), bb.Get());
                impl_->has_presented_frame = true;
            }
        }
        impl_->Present();
        return;
    }

    impl_->BeginGpuTimer();
    StageClock::Mark("waiting for the card");
    impl_->tc.BeginFrame(ctx, frame, impl_->width, impl_->height);
    impl_->tc_fx.BeginFrame(ctx, frame);
    StageClock::Mark("look, effects: getting ready");
    const bool tc_look = impl_->tc.Active();
    impl_->static_ps = tc_look ? impl_->tc_thing_ps : impl_->usual_static_ps;
    impl_->soldier_ps = tc_look ? impl_->tc_soldier_ps : impl_->usual_soldier_ps;

    // ------------------------------------------------------------------------
    // 1. Upload Per-Frame Constants & Dynamic Instance Buffers (Zero-Copy!)
    // ------------------------------------------------------------------------
    const bool horde_mood = frame.hud.horde.active;

    Vec3 eff_sun_dir = impl_->sun_dir;
    float eff_sun_intensity = 2.35f;
    Vec3 eff_sun_color = impl_->sun_color;
    Vec3 eff_ambient_color = impl_->ambient_color;
    float eff_ambient_weight = 0.0f; // 0 = classic TC2 sky hemisphere ambient
    Vec3 eff_sky_top = impl_->sky_top;
    Vec3 eff_sky_horizon = impl_->sky_horizon;
    Vec3 eff_fog_color = impl_->fog_color;
    float eff_fog_start = impl_->fog_start;
    float eff_fog_end = std::max(impl_->fog_start + 250.0f,
                                 std::min(impl_->fog_end, impl_->view_distance_override));
    float eff_shaft_strength = 0.28f;
    float eff_light_boost = 1.0f;
    float bloom_thresh = 1.05f;
    float bloom_int = 0.36f;
    float exposure_val = 1.08f;
    float vignette_val = 0.16f;
    float cloud_coverage = 0.48f;
    float cloud_density = 1.08f;
    Vec3 cloud_tint = {1.00f, 1.00f, 1.00f};

    if (horde_mood) {
        // Sprint 6: Unmistakable Zombie Horde Crimson-Dusk / Eerie Mist atmosphere
        eff_sun_dir = normalize({impl_->sun_dir.x, 0.24f, impl_->sun_dir.z}, {0.65f, 0.24f, -0.72f});
        eff_sun_intensity = 1.45f;
        eff_sun_color = {0.82f, 0.36f, 0.24f};
        eff_sky_top = {0.03f, 0.04f, 0.07f};
        eff_sky_horizon = {0.22f, 0.11f, 0.10f};
        eff_fog_color = {0.14f, 0.13f, 0.15f};
        eff_fog_start = 45.0f;
        eff_fog_end = 360.0f;
        eff_shaft_strength = 0.34f;
        eff_light_boost = 1.35f;
        bloom_thresh = 0.92f;
        bloom_int = 0.48f;
        exposure_val = 1.04f;
        vignette_val = 0.25f;
        cloud_coverage = 0.65f;
        cloud_density = 1.26f;
        cloud_tint = {0.86f, 0.34f, 0.28f};
    } else {
        // Sprint 9: 4 Dynamic Weather / Time-of-Day Atmospheres
        switch (frame.weather) {
        case WeatherPreset::TropicalNoon:
            eff_ambient_color = {0.22f, 0.30f, 0.44f};
            eff_ambient_weight = 0.22f;
            eff_shaft_strength = 0.30f;
            eff_light_boost = 1.0f;
            cloud_coverage = 0.48f;
            cloud_density = 1.08f;
            cloud_tint = {1.00f, 1.00f, 1.00f};
            break;
        case WeatherPreset::GoldenSunset:
            // Remediated warm golden sunset matched to DX12 linear radiance (compensating DX11 SrgbToLinear pow(2.2))
            eff_sun_dir = normalize({0.82f, 0.21f, -0.53f});
            eff_sun_intensity = 1.85f;
            eff_sun_color = {0.98f, 0.68f, 0.36f};
            eff_ambient_color = {0.28f, 0.20f, 0.16f};
            eff_ambient_weight = 0.45f;
            eff_sky_top = {0.18f, 0.25f, 0.44f};
            eff_sky_horizon = {0.88f, 0.58f, 0.36f};
            eff_fog_color = {0.72f, 0.50f, 0.34f};
            eff_fog_start = 185.0f;
            eff_fog_end = std::max(380.0f, std::min(1050.0f, impl_->view_distance_override));
            eff_shaft_strength = 0.20f;
            eff_light_boost = 1.15f;
            bloom_thresh = 1.28f;
            bloom_int = 0.22f;
            exposure_val = 1.04f;
            vignette_val = 0.20f;
            cloud_coverage = 0.55f;
            cloud_density = 1.14f;
            cloud_tint = {0.96f, 0.72f, 0.48f};
            break;
        case WeatherPreset::OvercastStorm:
            // Sprint 46 + DX12 sky parity: cool diffused slate-blue skylight aligned with DX12 OvercastStorm
            eff_sun_dir = normalize({0.35f, 0.58f, -0.73f});
            eff_sun_intensity = 1.45f;
            eff_sun_color = {0.72f, 0.80f, 0.90f};
            eff_ambient_color = {0.24f, 0.29f, 0.36f};
            eff_ambient_weight = 0.62f;
            eff_sky_top = {0.16f, 0.21f, 0.27f};
            eff_sky_horizon = {0.36f, 0.42f, 0.48f};
            eff_fog_color = {0.32f, 0.38f, 0.44f};
            eff_fog_start = 90.0f;
            eff_fog_end = std::max(350.0f, std::min(760.0f, impl_->view_distance_override));
            eff_shaft_strength = 0.10f;
            eff_light_boost = 1.25f;
            bloom_thresh = 1.02f;
            bloom_int = 0.28f;
            exposure_val = 1.04f;
            vignette_val = 0.22f;
            cloud_coverage = 0.82f;
            cloud_density = 1.30f;
            cloud_tint = {0.68f, 0.74f, 0.82f};
            break;
        case WeatherPreset::NightNvgOps:
            eff_sun_dir = normalize({-0.42f, 0.56f, 0.71f});
            eff_sun_intensity = 1.45f;
            eff_sun_color = {0.16f, 0.22f, 0.36f};
            eff_ambient_color = {0.04f, 0.06f, 0.11f};
            eff_ambient_weight = 0.96f;
            eff_sky_top = {0.01f, 0.02f, 0.05f};
            eff_sky_horizon = {0.05f, 0.08f, 0.15f};
            eff_fog_color = {0.03f, 0.05f, 0.09f};
            eff_fog_start = 110.0f;
            eff_fog_end = std::max(350.0f, std::min(880.0f, impl_->view_distance_override));
            eff_shaft_strength = 0.18f;
            eff_light_boost = 1.65f;
            bloom_thresh = 0.70f;
            bloom_int = 0.64f;
            exposure_val = 1.18f;
            vignette_val = 0.28f;
            cloud_coverage = 0.42f;
            cloud_density = 0.96f;
            cloud_tint = {0.28f, 0.38f, 0.62f};
            break;
        default:
            break;
        }
    }

    // Wave B R3: Underground sun/sky attenuation with >= 0.06f readability ambient floor
    const bool may_be_underground = !frame.static_point_lights.empty() || frame.audio_env_zone == AudioEnvZone::Interior;
    if (may_be_underground && impl_->terrain_gw >= 2u && impl_->terrain_gh >= 2u && !impl_->terrain_base_heights.empty()) {
        const float cam_terr_y = impl_->SampleTerrainHeightCpu(frame.camera_pos.x, frame.camera_pos.z);
        if (frame.camera_pos.y < cam_terr_y - 1.0f) {
            const float ug_blend = clamp_val((cam_terr_y - 1.0f - frame.camera_pos.y) / 1.8f, 0.0f, 1.0f);
            eff_sun_intensity = lerp(eff_sun_intensity, eff_sun_intensity * 0.06f, ug_blend);
            eff_sky_top = lerp(eff_sky_top, Vec3{ 0.030f, 0.045f, 0.070f }, ug_blend * 0.90f);
            eff_sky_horizon = lerp(eff_sky_horizon, Vec3{ 0.048f, 0.068f, 0.098f }, ug_blend * 0.90f);
            eff_fog_color = lerp(eff_fog_color, Vec3{ 0.035f, 0.050f, 0.075f }, ug_blend * 0.88f);
            eff_fog_start = lerp(eff_fog_start, 50.0f, ug_blend);
            eff_fog_end = lerp(eff_fog_end, 360.0f, ug_blend);
            eff_ambient_color = lerp(eff_ambient_color, Vec3{ 0.14f, 0.16f, 0.20f }, ug_blend);
            eff_ambient_weight = lerp(eff_ambient_weight, 0.96f, ug_blend);
            eff_light_boost = std::max(eff_light_boost, 1.0f + 0.08f * ug_blend);
        }
    }

    if (tc_look) {
        // The older effect shaders think in the brightness of the finished picture and what they draw is scaled back by
        // the exposure (see B3EmitScale), so they get the level's colours the way the screen shows them, gamma included
        const TcLookConstants& bc = impl_->tc.look.constants;
        const float k = bc.on.z;
        const float open = clamp_val(impl_->tc.look.OpenSky(frame.camera_pos) * 4.0f, 0.0f, 1.0f) * bc.sun_color.w;
        const Vec3 amb = impl_->tc.look.FieldLight(frame.camera_pos) * k;
        const auto shown = [](const Vec3& c, float s) {
            return Vec3{ std::pow(std::max(0.0f, c.x * s), 1.0f / 2.2f), std::pow(std::max(0.0f, c.y * s), 1.0f / 2.2f), std::pow(std::max(0.0f, c.z * s), 1.0f / 2.2f) };
        };
        eff_sun_dir = { bc.sun_dir.x, bc.sun_dir.y, bc.sun_dir.z };
        eff_sun_intensity = 1.0f;
        eff_sun_color = shown({ bc.sun_color.x, bc.sun_color.y, bc.sun_color.z }, k * open);
        eff_sky_top = shown(amb, 2.0f);
        eff_sky_horizon = shown(amb, 3.0f);
        eff_fog_color = shown(amb, 1.0f);
        eff_fog_start = 4000.0f;
        eff_fog_end = 9000.0f;
        eff_ambient_color = amb;
        eff_ambient_weight = 1.0f;
        eff_light_boost = 1.0f;
        exposure_val = k;
    }

    // Sprint 15: 8-sample Halton(2,3) TAA sub-pixel jitter (zeroed on FLIR, TV-Missile, frame 0, or camera cut > 15m)
    // (the infrared sight of a gun has a picture of its own in the look of TC levels)
    const uint8_t flir_mode = tc_look ? static_cast<uint8_t>(0u) : frame.flir_mode;
    const bool enable_taa = (flir_mode == 0) && !frame.tv_missile_cam;
    const Vec3 cur_fwd = normalize(frame.camera_fwd, {0.0f, 0.0f, 1.0f});
    const Vec3 prev_fwd = normalize(impl_->prev_camera_fwd, {0.0f, 0.0f, 1.0f});
    const bool camera_cut =
        !impl_->taa_history_valid ||
        (impl_->frame_index == 0) ||
        (distance_sq(frame.camera_pos, impl_->prev_camera_pos) > (tc_look ? 16.0f : 225.0f)) || // nobody on foot covers 4 m from one picture to the next
        (dot(cur_fwd, prev_fwd) < 0.70f) ||
        (frame.weather != impl_->prev_weather) ||
        (horde_mood != impl_->prev_horde_mood);
    const bool reset_taa = !enable_taa || camera_cut;

    float jitter_x = 0.0f;
    float jitter_y = 0.0f;
    if (enable_taa && !reset_taa) {
        const uint32_t hi = static_cast<uint32_t>(impl_->frame_index & 7ull);
        jitter_x = (kHalton23[hi][0] - 0.5f) * 2.0f / static_cast<float>(impl_->width);
        jitter_y = (kHalton23[hi][1] - 0.5f) * 2.0f / static_cast<float>(impl_->height);
    }

    const Mat4 view = frame.camera_view;
    Mat4 proj_unjittered = frame.camera_proj;
    // Sprint 23: Tighten main camera near plane to 0.08m while swimming so the ocean surface
    // extends seamlessly to the bottom edge of the screen with zero horizontal clip seam!
    if (frame.hud.swimming && frame.hud.in_vehicle_idx < 0 && frame.near_plane > 0.10f) {
        const float aspect_sw = static_cast<float>(impl_->width) / static_cast<float>(std::max(1u, impl_->height));
        const float fov_sw = clamp_val(frame.camera_fov_deg, 40.0f, 110.0f);
        const float far_sw = std::max(500.0f, frame.far_plane);
        proj_unjittered = Mat4::perspective_lh(deg_to_rad(fov_sw), aspect_sw, 0.08f, far_sw);
    }
    const Mat4 vp_unjittered = view * proj_unjittered;
    const Mat4 inv_vp_unjittered = InvertMat4(vp_unjittered);
    const Frustum6Planes frustum = ExtractFrustum6Planes(vp_unjittered);
    const float fov_y_rad = (proj_unjittered.m[1][1] > 0.05f)
        ? (2.0f * std::atan(1.0f / proj_unjittered.m[1][1]))
        : deg_to_rad(clamp_val(frame.camera_fov_deg > 1.0f ? frame.camera_fov_deg : 68.0f, 1.0f, 170.0f));
    const float viewport_h = static_cast<float>(std::max<uint32_t>(1u, impl_->height));

    Mat4 proj = proj_unjittered;
    proj.m[2][0] += jitter_x;
    proj.m[2][1] += jitter_y;
    const Mat4 vp = view * proj;
    const Mat4 inv_vp = InvertMat4(vp);
    const Mat4 inv_proj = InvertMat4(proj);

    Mat4 light_vps[kShadowCascadeCount];
    impl_->ComputeShadowCascades(frame, eff_sun_dir, light_vps);
    std::array<bool, kShadowCascadeCount> draw_cascade{};
    impl_->KeepFarCascades(tc_look && impl_->shadows_enabled && impl_->tc.look.constants.sun_color.w > 0.5f, frame.camera_pos, eff_sun_dir, light_vps, draw_cascade);

    const float cloud_bottom = impl_->water_height + 185.0f;
    const float cloud_top    = impl_->water_height + 385.0f;

    FrameCBData frame_cb_data{};
    frame_cb_data.view = view;
    frame_cb_data.proj = proj;
    frame_cb_data.view_proj = vp;
    frame_cb_data.inv_view_proj = inv_vp;
    frame_cb_data.inv_proj = inv_proj;
    for (uint32_t c = 0; c < kShadowCascadeCount; ++c) {
        frame_cb_data.light_view_proj[c] = light_vps[c];
    }
    frame_cb_data.cascade_splits = {45.0f, 200.0f, 850.0f, 1.0f / static_cast<float>(impl_->shadow_level.map_size)};
    frame_cb_data.cam_pos_time = {frame.camera_pos.x, frame.camera_pos.y, frame.camera_pos.z, frame.time_sec};
    frame_cb_data.cam_fwd_water = {frame.camera_fwd.x, frame.camera_fwd.y, frame.camera_fwd.z, impl_->water_height};
    frame_cb_data.sun_dir_intensity = {eff_sun_dir.x, eff_sun_dir.y, eff_sun_dir.z, eff_sun_intensity};
    frame_cb_data.sun_color = {eff_sun_color.x, eff_sun_color.y, eff_sun_color.z, exposure_val};
    frame_cb_data.sky_top = {eff_sky_top.x, eff_sky_top.y, eff_sky_top.z, impl_->shadows_enabled ? 1.0f : 0.0f};
    frame_cb_data.sky_horizon = {eff_sky_horizon.x, eff_sky_horizon.y, eff_sky_horizon.z, impl_->terrain_world_x};
    frame_cb_data.fog_color_start = {eff_fog_color.x, eff_fog_color.y, eff_fog_color.z, eff_fog_start};
    frame_cb_data.fog_params = {eff_fog_end, impl_->terrain_world_z, impl_->terrain_height_scale,
                                static_cast<float>(impl_->width) / static_cast<float>(impl_->height)};
    frame_cb_data.screen_size = {static_cast<float>(impl_->width), static_cast<float>(impl_->height),
                                 1.0f / static_cast<float>(impl_->width), 1.0f / static_cast<float>(impl_->height)};
    frame_cb_data.ambient_weather = {eff_ambient_color.x, eff_ambient_color.y, eff_ambient_color.z, eff_ambient_weight};
    frame_cb_data.thermal_params = {static_cast<float>(flir_mode), frame.tv_missile_cam ? 1.0f : 0.0f,
                                    static_cast<float>(frame.weather), 0.0f};
    frame_cb_data.cloud_params = {cloud_bottom, cloud_top, cloud_coverage, cloud_density};
    frame_cb_data.cloud_style = {cloud_tint.x, cloud_tint.y, cloud_tint.z, static_cast<float>(impl_->frame_index & 255ull)};

    if (flir_mode > 0 || frame.tv_missile_cam) {
        eff_shaft_strength = 0.0f;
        if (flir_mode > 0) {
            bloom_thresh = 1.55f;
            bloom_int = 0.25f;
        }
    }

    {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(impl_->frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, &frame_cb_data, sizeof(frame_cb_data));
            ctx->Unmap(impl_->frame_cb.Get(), 0);
        }
    }

    StageClock::Mark("constants, lights");
    // Harvest top 32 closest & brightest dynamic GPU point lights and upload to DynamicLightsCB (b4)!
    impl_->BuildAndUploadDynamicLights(frame, eff_light_boost);

    StageClock::Mark("constants, lights");
    // M2 GPU Skeletal Skinning: Prepare working palette + compute raw-anchored telemetry (GPU upload follows draw collection)
    SkinningRuntimeStats cur_skin_stats{};
    impl_->palettes.Begin(frame.skin_palettes);
    impl_->raw_pal_ptr = &frame.skin_palettes;
    impl_->raw_pal_cnt = frame.skin_palettes.size();
    {
        const uint32_t up_cnt = static_cast<uint32_t>(frame.skin_palettes.size());
        cur_skin_stats.total_palette_matrices_uploaded = up_cnt;
        impl_->palette_facts.Take(frame.skin_palettes);
        auto push_clip = [&](const std::string& cn) {
            if (cn.empty()) return;
            for (const auto& ex : cur_skin_stats.active_clip_names) {
                if (ex == cn) return;
            }
            cur_skin_stats.active_clip_names.push_back(cn);
        };
        for (const auto& cn : frame.active_skin_clip_names) push_clip(cn);
        for (const auto& sd : frame.skinned_draws) push_clip(sd.clip_name);
    }

    StageClock::Mark("poses: copies, facts for tests");
    // Build SkinnedMeshDraw dynamic instance batch (resolving all SkinnedMeshSlot variants)
    impl_->skinned_draw_insts.clear();
    impl_->skinned_draw_items.clear();
    impl_->has_skinned_1p_viewmodel = false;
    impl_->held_now = impl_->HeldOnGpu(frame.held_model);
    bool has_skinned_fp_weapon_world = false;
    Mat4 skinned_fp_weapon_world = Mat4::identity();
    Mat4 cam_to_world = Mat4::identity();
    cam_to_world.m[0][0] = frame.camera_right.x; cam_to_world.m[0][1] = frame.camera_right.y; cam_to_world.m[0][2] = frame.camera_right.z;
    cam_to_world.m[1][0] = frame.camera_up.x;    cam_to_world.m[1][1] = frame.camera_up.y;    cam_to_world.m[1][2] = frame.camera_up.z;
    cam_to_world.m[2][0] = frame.camera_fwd.x;   cam_to_world.m[2][1] = frame.camera_fwd.y;   cam_to_world.m[2][2] = frame.camera_fwd.z;
    cam_to_world.m[3][0] = frame.camera_pos.x;   cam_to_world.m[3][1] = frame.camera_pos.y;   cam_to_world.m[3][2] = frame.camera_pos.z;
    if (!frame.skinned_draws.empty()) {
        for (const auto& sd : frame.skinned_draws) {
            if (impl_->skinned_draw_insts.size() >= 16384u) break;
            const Impl::GpuMesh* gm = nullptr;
            float opaque_flags = 0.0f;
            switch (sd.slot) {
                case SkinnedMeshSlot::LevelMesh:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->level_meshes.size()) {
                        gm = &impl_->level_meshes[static_cast<size_t>(sd.mesh_id)];
                    }
                    break;
                case SkinnedMeshSlot::Vehicle:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->level_meshes.size()) {
                        gm = &impl_->level_meshes[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 4.0f;
                    }
                    break;
                case SkinnedMeshSlot::SoldierT1:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->soldier_variant_meshes.size() &&
                        impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                        gm = &impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)];
                    } else {
                        gm = (impl_->soldier_t1_is_real && impl_->soldier_mesh_t1.valid())
                            ? &impl_->soldier_mesh_t1 : &impl_->soldier_mesh_procedural;
                    }
                    break;
                case SkinnedMeshSlot::SoldierT2:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->soldier_variant_meshes.size() &&
                        impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                        gm = &impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)];
                    } else {
                        gm = (impl_->soldier_t2_is_real && impl_->soldier_mesh_t2.valid())
                            ? &impl_->soldier_mesh_t2 : &impl_->soldier_mesh_procedural;
                    }
                    break;
                case SkinnedMeshSlot::FpWeapon:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < Impl::kKitCount) {
                        const size_t ki = static_cast<size_t>(sd.mesh_id);
                        gm = (sd.is_1p_overlay && impl_->fp_weapon_ant_meshes[ki].valid())
                            ? &impl_->fp_weapon_ant_meshes[ki] : &impl_->fp_weapon_meshes[ki];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::TpWeaponT1:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < Impl::kKitCount) {
                        gm = &impl_->tp_weapon_meshes_t1[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::TpWeaponT2:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < Impl::kKitCount) {
                        gm = &impl_->tp_weapon_meshes_t2[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::ExtraWeapon:
                    if (sd.mesh_id >= 0) {
                        const size_t ei = static_cast<size_t>(sd.mesh_id);
                        if (sd.is_1p_overlay && ei < impl_->extra_weapon_ant_meshes.size() && impl_->extra_weapon_ant_meshes[ei].valid()) {
                            gm = &impl_->extra_weapon_ant_meshes[ei];
                        } else if (ei < impl_->extra_weapon_meshes.size() && impl_->extra_weapon_meshes[ei].valid()) {
                            gm = &impl_->extra_weapon_meshes[ei];
                        }
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpArmsT1:
                    if (impl_->fp_arms_mesh_t1.valid()) {
                        gm = &impl_->fp_arms_mesh_t1;
                        opaque_flags = 11.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpArmsT2:
                    if (impl_->fp_arms_mesh_t2.valid()) {
                        gm = &impl_->fp_arms_mesh_t2;
                        opaque_flags = 11.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpSidearm:
                    gm = impl_->fp_sidearm_ant_mesh.valid() ? &impl_->fp_sidearm_ant_mesh : &impl_->fp_sidearm_mesh;
                    opaque_flags = 7.0f;
                    break;
                case SkinnedMeshSlot::FpGadget:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < static_cast<size_t>(KitGadgetId::Count)) {
                        const size_t gi = static_cast<size_t>(sd.mesh_id);
                        gm = (sd.is_1p_overlay && impl_->fp_gadget_ant_meshes[gi].valid())
                            ? &impl_->fp_gadget_ant_meshes[gi]
                            : (impl_->gadget_meshes[gi].valid() ? &impl_->gadget_meshes[gi] : nullptr);
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpOptic:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < kOpticSlots) {
                        gm = &impl_->fp_optic_meshes[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpBarrel:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < kBarrelSlots) {
                        gm = &impl_->fp_barrel_meshes[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpUnderbarrel:
                    if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < kUnderbarrelSlots) {
                        gm = &impl_->fp_underbarrel_meshes[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                case SkinnedMeshSlot::FpGrenade:
                    gm = impl_->fp_grenade_ant_mesh.valid() ? &impl_->fp_grenade_ant_mesh : &impl_->grenade_mesh;
                    opaque_flags = 7.0f;
                    break;
                case SkinnedMeshSlot::HeldItem:
                    if (impl_->held_now && sd.mesh_id >= 0 && sd.mesh_id < HeldModel::PartCount) {
                        gm = &impl_->held_now->parts[static_cast<size_t>(sd.mesh_id)];
                        opaque_flags = 7.0f;
                    }
                    break;
                default:
                    break;
            }
            if (!gm || !gm->valid()) continue;
            uint32_t po = UINT32_MAX;
            uint32_t bc = 0u;
            if (sd.has_skinning && gm->has_skinning && gm->skin_vb &&
                sd.palette_offset != UINT32_MAX && sd.bone_count > 0u &&
                static_cast<uint64_t>(sd.palette_offset) + sd.bone_count <= impl_->raw_pal_cnt) {
                po = impl_->ResolvePaletteSlice(gm, sd.palette_offset, sd.bone_count, sd.palette_in_mesh_space);
                bc = sd.bone_count;
            }
            if (sd.is_1p_overlay) {
                impl_->has_skinned_1p_viewmodel = true;
            }
            const Mat4 inst_world = (sd.is_1p_overlay && sd.slot != SkinnedMeshSlot::LevelMesh)
                ? (sd.world * cam_to_world) : sd.world;
            if (sd.is_1p_overlay && !has_skinned_fp_weapon_world &&
                (sd.slot == SkinnedMeshSlot::FpWeapon || sd.slot == SkinnedMeshSlot::ExtraWeapon || sd.slot == SkinnedMeshSlot::HeldItem ||
                 (frame.own_gun_moves && (sd.slot == SkinnedMeshSlot::FpSidearm || sd.slot == SkinnedMeshSlot::FpGadget)))) {
                skinned_fp_weapon_world = sd.has_weapon_root_cam
                    ? (sd.weapon_root_cam * cam_to_world)
                    : inst_world;
                has_skinned_fp_weapon_world = true;
            }
            const uint32_t inst_idx = static_cast<uint32_t>(impl_->skinned_draw_insts.size());
            Vec4 inst_tint = sd.color_tint;
            if (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2) {
                // Keep 1P gloved arms fingers/skin untinted & non-metallic consistently with DX12
                inst_tint = { 1.0f, 1.0f, 1.0f, -1.0f };
            } else if (sd.slot == SkinnedMeshSlot::ExtraWeapon && !sd.is_1p_overlay && inst_tint.w == 0.0f) {
                inst_tint.w = -1.0f;
            }
            impl_->skinned_draw_insts.push_back(MakeStaticInstance(inst_world, inst_tint));
            impl_->skinned_draw_items.push_back({gm, inst_idx, po, bc, sd.roughness, sd.metallic, false, sd.is_1p_overlay, opaque_flags,
                                                  sd.slot == SkinnedMeshSlot::HeldItem ? impl_->held_now.get() : nullptr});
            if (impl_->PeopleDressed() && gm->has_skinning && po != UINT32_MAX && bc > 0u) {
                Impl::SkinnedDrawBatchItem& item = impl_->skinned_draw_items.back();
                if (sd.slot == SkinnedMeshSlot::SoldierT1 || sd.slot == SkinnedMeshSlot::SoldierT2) {
                    item.first_wear = 0;
                    item.uniform = sd.camo;
                } else if (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2) {
                    item.first_wear = impl_->worn_arms[sd.slot == SkinnedMeshSlot::FpArmsT2 ? 1 : 0][static_cast<size_t>(KitToTcSoldierClass(frame.hud.kit)) & 3u];
                    item.uniform = static_cast<uint32_t>(ClampSoldierCamo(frame.hud.soldier_camo));
                }
            }
        }
        if (!impl_->skinned_draw_insts.empty()) {
            if (!impl_->EnsureDynamicVertexBuffer(impl_->skinned_draw_insts.size(),
                                                  sizeof(StaticInstanceGPU),
                                                  impl_->skinned_draw_inst_vb,
                                                  impl_->skinned_draw_inst_cap)) {
                impl_->skinned_draw_insts.clear();
                impl_->skinned_draw_items.clear();
            } else {
                const size_t copy_cnt = std::min<size_t>(impl_->skinned_draw_insts.size(), impl_->skinned_draw_inst_cap);
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(ctx->Map(impl_->skinned_draw_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    std::memcpy(m.pData, impl_->skinned_draw_insts.data(),
                                copy_cnt * sizeof(StaticInstanceGPU));
                    ctx->Unmap(impl_->skinned_draw_inst_vb.Get(), 0);
                }
            }
        }
    }

    StageClock::Mark("things with bones: what is seen");
    // Partition soldiers cleanly into Team 1 (US) and Team 2 (MEC/OPFOR) for 2-batch real textured rendering!
    // Sprint 10: When player is parachuting in 3P, inject the player's own real TC2 soldier body hanging
    // underneath the canopy at player_parachute_pos so you see BOTH the Marine AND the swaying chute!
    // Sprint 29: When player is downed in 3P killcam, inject your own fallen Marine/soldier body on the ground!
    const bool inject_chute_soldier = (frame.player_parachuting || frame.hud.parachuting) && frame.hud.player_alive && !frame.hud.tc.active;
    const bool inject_downed_soldier = frame.player_downed_3p && !inject_chute_soldier;
    const uint32_t extra_player_soldiers = (inject_chute_soldier ? 1u : 0u) + (inject_downed_soldier ? 1u : 0u);
    const uint32_t base_soldier_count = static_cast<uint32_t>(std::min<size_t>(
        frame.soldiers.size(),
        (kMaxSoldiers > extra_player_soldiers) ? (kMaxSoldiers - extra_player_soldiers) : 0u));
    const uint32_t soldier_count = base_soldier_count + extra_player_soldiers;
    uint32_t soldier_drawn_count = 0u;
    uint32_t soldier_shadow_total_count = 0u;
    bool soldier_skin_active = false;
    impl_->soldier_bucket_draws.clear();
    impl_->soldier_shadow_off_frustum_draws.clear();
    impl_->dst_to_orig_si.clear();
    if (soldier_count > 0) {
        impl_->sorted_soldiers.resize(soldier_count);
        impl_->sorted_soldier_skin_meta.assign(soldier_count, Impl::SoldierSkinMetaGpu{});
        impl_->dst_to_orig_si.assign(soldier_count, UINT32_MAX);

        const size_t var_cnt = impl_->soldier_variant_meshes.size();
        const size_t fb_t1 = var_cnt;
        const size_t fb_t2 = var_cnt + 1u;
        const size_t fb_cap = var_cnt + 2u;
        const size_t total_buckets = var_cnt + 3u;

        auto resolve_bucket_mesh = [&](size_t b, bool& out_is_real) -> const Impl::GpuMesh* {
            if (b < var_cnt && impl_->soldier_variant_meshes[b].valid()) {
                out_is_real = true;
                return &impl_->soldier_variant_meshes[b];
            }
            if (b == fb_t1 && impl_->soldier_t1_is_real && impl_->soldier_mesh_t1.valid()) {
                out_is_real = true;
                return &impl_->soldier_mesh_t1;
            }
            if (b == fb_t2 && impl_->soldier_t2_is_real && impl_->soldier_mesh_t2.valid()) {
                out_is_real = true;
                return &impl_->soldier_mesh_t2;
            }
            out_is_real = false;
            return &impl_->soldier_mesh_procedural;
        };

        auto resolve_bucket = [&](uint32_t team_u, KitId kit, int32_t explicit_var) -> size_t {
            if (explicit_var >= 0 && static_cast<size_t>(explicit_var) < var_cnt &&
                impl_->soldier_variant_meshes[static_cast<size_t>(explicit_var)].valid()) {
                return static_cast<size_t>(explicit_var);
            }
            const size_t ti = (team_u == 2u) ? 1u : 0u;
            const size_t ci = std::min<size_t>(static_cast<size_t>(KitToTcSoldierClass(kit)), 3u);
            const int32_t mv = impl_->soldier_variant_map[ti][ci][0];
            if (mv >= 0 && static_cast<size_t>(mv) < var_cnt &&
                impl_->soldier_variant_meshes[static_cast<size_t>(mv)].valid()) {
                return static_cast<size_t>(mv);
            }
            if (team_u == 2u) return (impl_->soldier_t2_is_real && impl_->soldier_mesh_t2.valid()) ? fb_t2 : fb_cap;
            return (impl_->soldier_t1_is_real && impl_->soldier_mesh_t1.valid()) ? fb_t1 : fb_cap;
        };

        SoldierInstance extra_insts[2]{};
        uint8_t extra_camos[2]{};
        uint8_t extra_kits[2]{};
        uint32_t extra_written = 0u;
        if (inject_chute_soldier) {
            SoldierInstance ps;
            ps.pos = frame.player_parachute_pos;
            ps.yaw = frame.player_parachute_yaw;
            const uint32_t pteam = (frame.player_uniform != 0u ? frame.player_uniform : frame.hud.player_team) == 2 ? 2u : 1u;
            const uint32_t pweap = soldier_held_item(frame.hud.kit, static_cast<KitEquipSlot>(frame.hud.active_slot));
            ps.team_and_flags = pack_soldier_flags(pteam, pweap, false, false, false, false, 0u, 0.0f, 0.20f, static_cast<uint32_t>(frame.hud.kit), false);
            ps.anim_phase = frame.time_sec * 1.9f;
            ps.pitch_or_muzzle = 0.0f;
            ps.hp_frac = clamp_val(frame.hud.hp / std::max(1.0f, frame.hud.max_hp), 0.0f, 1.0f);
            extra_camos[extra_written] = frame.hud.soldier_camo;
            extra_kits[extra_written] = static_cast<uint8_t>(frame.hud.kit);
            extra_insts[extra_written++] = ps;
        }
        if (inject_downed_soldier) {
            SoldierInstance ps;
            ps.pos = frame.player_downed_pos;
            ps.yaw = frame.player_downed_yaw;
            const uint32_t pteam = (frame.player_downed_team == 2u) ? 2u : 1u;
            const uint32_t pkit  = static_cast<uint32_t>(frame.player_downed_kit);
            const uint32_t pweap = soldier_held_item(frame.hud.kit, static_cast<KitEquipSlot>(frame.hud.active_slot));
            const float fall_prog = clamp_val(frame.player_downed_fall_prog, 0.0f, 1.0f);
            ps.team_and_flags = pack_soldier_flags(
                pteam, pweap, false, false, true, false, 0u, fall_prog, 0.0f, pkit, false,
                frame.player_downed_was_prone, false, 0.0f, 0.0f,
                static_cast<uint32_t>(frame.player_downed_death_mode),
                frame.player_downed_side_neg);
            ps.anim_phase = frame.player_downed_ragdoll_roll;
            ps.pitch_or_muzzle = frame.player_downed_ragdoll_pitch;
            ps.hp_frac = 0.0f;
            if (frame.outside.on) { // they live
                ps.team_and_flags = pack_soldier_flags(pteam, pweap, false, false, false, false, 0u, 0.0f, 0.0f, pkit, false);
                ps.anim_phase = ps.pitch_or_muzzle = 0.0f;
                ps.hp_frac = clamp_val(frame.hud.hp / std::max(1.0f, frame.hud.max_hp), 0.0f, 1.0f);
            }
            extra_camos[extra_written] = frame.player_downed_camo;
            extra_kits[extra_written] = frame.player_downed_kit;
            extra_insts[extra_written++] = ps;
        }

        cur_perf.soldier_total = base_soldier_count + extra_written;
        struct BucketEntry { uint32_t src_si; int32_t extra_idx; uint32_t lod_idx; };
        std::vector<std::vector<BucketEntry>> bucket_lists(total_buckets * 4u);
        std::vector<std::vector<BucketEntry>> shadow_off_frustum_lists(total_buckets);
        auto classify_dx11_soldier = [&](const SoldierInstance& s, uint32_t src_si, int32_t ex_idx, uint32_t tm, KitId kit, int32_t ev) {
            const size_t b = resolve_bucket(tm, kit, ev);
            bool dummy_real = false;
            const Impl::GpuMesh* s_gm = resolve_bucket_mesh(b, dummy_real);
            const Vec3 s_center = s.pos + Vec3{ 0.0f, 0.90f, 0.0f };
            const float s_rad = 1.35f;
            const bool in_frustum = TestSphereInFrustum(frustum, s_center, s_rad);
            const float dist = length(s_center - frame.camera_pos);
            const float proj_px = ComputeProjectedScreenPx(s_rad, dist, fov_y_rad, viewport_h);
            const uint32_t lod_idx = SelectMeshLodIndex(proj_px, s_gm ? s_gm->MaxLodIndex() : 0u);
            if (!in_frustum || proj_px < 1.5f) {
                ++cur_perf.soldier_culled;
                if (dist <= 200.0f) {
                    shadow_off_frustum_lists[b].push_back({ src_si, ex_idx, lod_idx });
                }
                return;
            }
            bucket_lists[b * 4u + lod_idx].push_back({ src_si, ex_idx, lod_idx });
        };

        for (uint32_t i = 0; i < base_soldier_count; ++i) {
            const uint32_t fl = frame.soldiers[i].team_and_flags;
            const uint32_t tm = ((fl & 3u) == 2u) ? 2u : 1u;
            const KitId kit = static_cast<KitId>(std::min<uint32_t>(unpack_soldier_kit(fl), static_cast<uint32_t>(KitId::Count) - 1u));
            const int32_t ev = (i < frame.soldier_variant_indices.size())
                ? static_cast<int32_t>(frame.soldier_variant_indices[i]) : -1;
            classify_dx11_soldier(frame.soldiers[i], i, -1, tm, kit, ev);
        }
        for (uint32_t ei = 0; ei < extra_written; ++ei) {
            const uint32_t fl = extra_insts[ei].team_and_flags;
            const uint32_t tm = ((fl & 3u) == 2u) ? 2u : 1u;
            const KitId kit = static_cast<KitId>(std::min<uint8_t>(extra_kits[ei], static_cast<uint8_t>(KitId::Count) - 1u));
            classify_dx11_soldier(extra_insts[ei], UINT32_MAX, static_cast<int32_t>(ei), tm, kit,
                                  inject_downed_soldier ? frame.player_downed_variant : -1);
        }

        uint32_t write_idx = 0u;
        uint32_t own_dst_si = UINT32_MAX; // the player: under the canopy, or lying on the ground
        auto write_bucket_entries = [&](const std::vector<BucketEntry>& bl, size_t b, bool is_real_mesh, const Impl::GpuMesh* s_gm, uint32_t lod_val, bool main_pass) {
            if (bl.empty()) return;
            const uint32_t b_base = write_idx;
            for (const BucketEntry& be : bl) {
                const bool is_extra = (be.extra_idx >= 0);
                if (is_extra) own_dst_si = write_idx;
                const SoldierInstance& s = is_extra
                    ? extra_insts[static_cast<size_t>(be.extra_idx)]
                    : frame.soldiers[be.src_si];
                const uint32_t tm = ((s.team_and_flags & 3u) == 2u) ? 2u : 1u;
                const uint8_t raw_camo = is_extra
                    ? extra_camos[static_cast<size_t>(be.extra_idx)]
                    : ((be.src_si < frame.soldier_camo_ids.size()) ? frame.soldier_camo_ids[be.src_si] : 1u);
                uint8_t cid = static_cast<uint8_t>(ClampSoldierCamo(raw_camo));
                if (cid == 0u) cid = 1u;
                const uint32_t camo_slice_plus1 = impl_->PeopleDressed() ? static_cast<uint32_t>(ClampSoldierCamo(raw_camo))
                                                : is_real_mesh ? (1u + ((tm == 2u ? 1u : 0u) * 19u + cid)) : 0u;

                Impl::SoldierSkinMetaGpu meta{};
                bool has_skel = false;
                uint32_t po = UINT32_MAX, bc = 0u;
                if (is_extra) {
                    if (inject_downed_soldier) {
                        po = frame.player_downed_palette_offset;
                        bc = frame.player_downed_palette_count;
                    }
                } else if (be.src_si < frame.soldier_palette_offsets.size() &&
                           be.src_si < frame.soldier_palette_counts.size()) {
                    po = frame.soldier_palette_offsets[be.src_si];
                    bc = frame.soldier_palette_counts[be.src_si];
                }
                if (po != UINT32_MAX && bc > 0u &&
                    static_cast<uint64_t>(po) + bc <= impl_->raw_pal_cnt) {
                    meta.palette_offset = impl_->ResolvePaletteSlice(s_gm, po, bc, false);
                    meta.prev_palette_offset = UINT32_MAX;
                    meta.bone_count = bc;
                    has_skel = true;
                    soldier_skin_active = true;
                }
                meta.has_skinning = (has_skel ? 1u : 0u) | (camo_slice_plus1 << 8);
                impl_->sorted_soldier_skin_meta[write_idx] = meta;
                impl_->dst_to_orig_si[write_idx] = is_extra ? UINT32_MAX : be.src_si;
                impl_->sorted_soldiers[write_idx++] = s;
            }
            const uint32_t b_cnt = write_idx - b_base;
            if (b_cnt > 0u) {
                if (main_pass) {
                    impl_->soldier_bucket_draws.push_back({ s_gm, is_real_mesh, b_base, b_cnt, lod_val });
                    cur_perf.soldier_drawn += b_cnt;
                    cur_perf.lod_draws[lod_val] += b_cnt;
                } else {
                    impl_->soldier_shadow_off_frustum_draws.push_back({ s_gm, is_real_mesh, b_base, b_cnt, lod_val });
                }
            }
            (void)b;
        };

        for (size_t b = 0u; b < total_buckets; ++b) {
            bool b_is_real = false;
            const Impl::GpuMesh* s_gm = resolve_bucket_mesh(b, b_is_real);
            for (uint32_t l = 0u; l < 4u; ++l) {
                write_bucket_entries(bucket_lists[b * 4u + l], b, b_is_real, s_gm, l, true);
            }
        }
        soldier_drawn_count = write_idx;

        for (size_t b = 0u; b < total_buckets; ++b) {
            bool b_is_real = false;
            const Impl::GpuMesh* s_gm = resolve_bucket_mesh(b, b_is_real);
            const uint32_t shadow_lod = (!shadow_off_frustum_lists[b].empty()) ? shadow_off_frustum_lists[b][0].lod_idx : 0u;
            write_bucket_entries(shadow_off_frustum_lists[b], b, b_is_real, s_gm, shadow_lod, false);
        }
        soldier_shadow_total_count = write_idx;

        if (soldier_shadow_total_count > 0u) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(impl_->soldier_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, impl_->sorted_soldiers.data(), soldier_shadow_total_count * sizeof(SoldierInstance));
                ctx->Unmap(impl_->soldier_inst_vb.Get(), 0);
            }
            impl_->EnsureStructuredBufferSRV(
                soldier_shadow_total_count,
                sizeof(Impl::SoldierSkinMetaGpu),
                impl_->soldier_skin_meta_buf,
                impl_->soldier_skin_meta_srv,
                impl_->soldier_skin_meta_cap,
                impl_->sorted_soldier_skin_meta.data(),
                soldier_shadow_total_count);
            bool frame_has_3p_extra_wep = false;
            for (const auto& sd : frame.skinned_draws) {
                if (!sd.is_1p_overlay && sd.slot == SkinnedMeshSlot::ExtraWeapon) {
                    frame_has_3p_extra_wep = true;
                    break;
                }
            }
            const uint8_t p_pwid = static_cast<uint8_t>(ClampPrimaryWeaponId(frame.hud.primary_weapon_id));
            const bool own_gun_shows = inject_chute_soldier || (inject_downed_soldier && frame.player_downed_has_weapon);
            const int32_t own_extra_idx = (!frame_has_3p_extra_wep && own_gun_shows &&
                                           frame.hud.active_slot == 0u && p_pwid > 0u &&
                                           p_pwid < static_cast<uint8_t>(PrimaryWeaponId::Count))
                ? impl_->extra_weapon_3p_idx[p_pwid] : -1;
            impl_->tp_weapon_total_count = impl_->tp_weapon_shadow_total_count = 0u;
            if (!impl_->BuildCarried(frame, frustum, own_dst_si < impl_->sorted_soldiers.size() ? &impl_->sorted_soldiers[own_dst_si] : nullptr, fov_y_rad, viewport_h)) impl_->BuildAndUploadTpWeaponInstances(
                impl_->sorted_soldiers, soldier_drawn_count, soldier_shadow_total_count,
                &frame.soldier_weapon_transforms, &impl_->dst_to_orig_si,
                (frame_has_3p_extra_wep || own_extra_idx >= 0) ? own_dst_si : UINT32_MAX, own_extra_idx,
                inject_downed_soldier ? own_dst_si : UINT32_MAX,
                frame.player_downed_has_weapon ? &frame.player_downed_weapon : nullptr);
        } else {
            impl_->tp_weapon_total_count = 0u;
            impl_->tp_weapon_shadow_total_count = 0u;
            impl_->BuildCarried(frame, frustum, nullptr, fov_y_rad, viewport_h);
        }
    } else {
        impl_->tp_weapon_total_count = 0u;
        impl_->tp_weapon_shadow_total_count = 0u;
        impl_->BuildCarried(frame, frustum, nullptr, fov_y_rad, viewport_h);
    }
    impl_->skin_stats = std::move(cur_skin_stats);
    StageClock::Mark("people, guns: what is seen");

    // F-R5: Precompute 1P viewmodel world matrix, vm_vp & 8x scope visibility BEFORE laser/particle uploads!
    impl_->ComputeFirstPersonWeaponPose(frame);
    if (impl_->has_skinned_1p_viewmodel && has_skinned_fp_weapon_world && !impl_->fp_pose.hide_for_8x_scope_active) {
        impl_->fp_pose.fp_weapon_world = skinned_fp_weapon_world;
        impl_->fp_pose.has_fp_weapon_world = true;
        if (!impl_->fp_pose.active) {
            const float aspect = static_cast<float>(impl_->width) / static_cast<float>(std::max(1u, impl_->height));
            const float base_fov = lerp(58.0f, 48.0f, impl_->ads_blend);
            impl_->fp_pose.vm_proj = Mat4::perspective_lh(deg_to_rad(base_fov), aspect, 0.015f, 20.0f);
            impl_->fp_pose.vm_vp = frame.camera_view * impl_->fp_pose.vm_proj;
        }
    }
    impl_->skin_stats.fp_weapon_world_resolved = impl_->fp_pose.fp_weapon_world;
    impl_->skin_stats.has_fp_weapon_world_resolved = impl_->fp_pose.has_fp_weapon_world;

    Vec3 eff_laser_start = frame.tactical_beam.laser_start;
    Vec3 eff_laser_target = frame.tactical_beam.has_converged_target
        ? frame.tactical_beam.converged_target
        : frame.tactical_beam.laser_end;
    bool laser_is_carry_or_sprint = false;
    if (frame.tactical_beam.laser_active && impl_->fp_pose.has_fp_weapon_world) {
        auto mul_row_mat4 = [](const Vec4& v, const Mat4& m) -> Vec4 {
            return {
                v.x * m.m[0][0] + v.y * m.m[1][0] + v.z * m.m[2][0] + v.w * m.m[3][0],
                v.x * m.m[0][1] + v.y * m.m[1][1] + v.z * m.m[2][1] + v.w * m.m[3][1],
                v.x * m.m[0][2] + v.y * m.m[1][2] + v.z * m.m[2][2] + v.w * m.m[3][2],
                v.x * m.m[0][3] + v.y * m.m[1][3] + v.z * m.m[2][3] + v.w * m.m[3][3]
            };
        };
        const Vec3& leo = frame.tactical_beam.laser_emitter_offset;
        const bool has_explicit_leo = (leo.x * leo.x + leo.y * leo.y + leo.z * leo.z) > 1e-8f;
        const Vec3 emitter_weapon_local = has_explicit_leo ? leo : impl_->fp_pose.fp_active_anchors.laser_emitter_weapon_pos();
        const Vec3 vm_emitter_world = impl_->fp_pose.fp_weapon_world.transform_point(emitter_weapon_local);
        const Vec3 wep_fwd_world = normalize(impl_->fp_pose.fp_weapon_world.transform_dir({0.0f, 0.0f, 1.0f}), frame.camera_fwd);
        const float align_dot = dot(wep_fwd_world, normalize(frame.camera_fwd, {0.0f, 0.0f, 1.0f}));
        laser_is_carry_or_sprint = (align_dot < 0.94f);
        const Vec4 clip = mul_row_mat4({vm_emitter_world.x, vm_emitter_world.y, vm_emitter_world.z, 1.0f}, impl_->fp_pose.vm_vp);
        if (clip.w > 1e-4f) {
            const float ndc_x = clamp_val(clip.x / clip.w, -2.5f, 2.5f);
            const float ndc_y = clamp_val(clip.y / clip.w, -2.5f, 2.5f);
            const Vec4 wp_near4 = mul_row_mat4({ndc_x, ndc_y, 0.0f, 1.0f}, inv_vp_unjittered);
            const Vec4 wp_far4  = mul_row_mat4({ndc_x, ndc_y, 1.0f, 1.0f}, inv_vp_unjittered);
            if (std::fabs(wp_near4.w) > 1e-6f && std::fabs(wp_far4.w) > 1e-6f) {
                const Vec3 p_near{wp_near4.x / wp_near4.w, wp_near4.y / wp_near4.w, wp_near4.z / wp_near4.w};
                const Vec3 p_far {wp_far4.x  / wp_far4.w,  wp_far4.y  / wp_far4.w,  wp_far4.z  / wp_far4.w};
                const Vec3 ray_d = normalize(p_far - p_near, frame.camera_fwd);
                const float target_dist = length(eff_laser_target - p_near);
                const float advance = clamp_val(0.14f, 0.02f, std::max(0.02f, target_dist * 0.45f));
                eff_laser_start = p_near + ray_d * advance;
            }
            if (laser_is_carry_or_sprint) {
                const float t_carry = clamp_val((0.96f - align_dot) / 0.12f, 0.0f, 1.0f);
                const Vec3 conv_dir = normalize(eff_laser_target - eff_laser_start, wep_fwd_world);
                const Vec3 beam_dir = normalize(lerp(conv_dir, wep_fwd_world, t_carry), wep_fwd_world);
                const float span = std::max(8.0f, length(eff_laser_target - eff_laser_start));
                eff_laser_target = eff_laser_start + beam_dir * span;
            }
        } else if (laser_is_carry_or_sprint) {
            eff_laser_start = vm_emitter_world;
            eff_laser_target = eff_laser_start + wep_fwd_world * 45.0f;
        }
    }

    const bool has_tactical_beacons =
        frame.hud.commander.arty_active ||
        (frame.hud.squad_order.type != SquadOrderType::None && frame.hud.squad_order.banner_timer > 0.0f);
    const bool show_laser_beam = frame.tactical_beam.laser_active && !impl_->fp_pose.hide_for_8x_scope_active;
    const bool has_pre_taa_tactical_tracers = has_tactical_beacons || frame.tactical_beam.repair_torch_active;

    TracerInstance laser_beam_inst{};
    bool has_laser_beam_inst = false;
    if (show_laser_beam) {
        Vec3 beam_end = eff_laser_target;
        const Vec3 beam_seg = beam_end - eff_laser_start;
        const float beam_len = length(beam_seg);
        if (beam_len > 0.25f) {
            beam_end = beam_end - (beam_seg / beam_len) * 0.025f;
        }
        if (beam_len > 1e-3f) {
            const float fov_scale = (std::fabs(frame.camera_proj.m[1][1]) > 0.1f)
                ? clamp_val(1.48f / std::fabs(frame.camera_proj.m[1][1]), 0.15f, 1.0f)
                : 1.0f;
            laser_beam_inst.start = eff_laser_start;
            laser_beam_inst.end = beam_end;
            laser_beam_inst.thickness = 0.010f * fov_scale;
            laser_beam_inst.intensity = -5.2f;
            laser_beam_inst.color = frame.tactical_beam.laser_color;
            has_laser_beam_inst = true;
        }
    }

    uint32_t tracer_count = 0;
    if (has_pre_taa_tactical_tracers) {
        impl_->combined_tracers.clear();
        const size_t max_base = (kMaxTracers > 104u) ? (kMaxTracers - 104u) : 0u;
        const size_t base_cnt = std::min(frame.tracers.size(), max_base);
        impl_->combined_tracers.reserve(base_cnt + 72u);
        impl_->combined_tracers.insert(impl_->combined_tracers.end(),
                                       frame.tracers.begin(),
                                       frame.tracers.begin() + static_cast<std::ptrdiff_t>(base_cnt));
        if (has_tactical_beacons) {
            impl_->AppendTacticalBeaconTracers(frame, impl_->combined_tracers);
        }
        if (frame.tactical_beam.repair_torch_active && impl_->combined_tracers.size() + 2u <= kMaxTracers) {
            const Vec4 arc_col = frame.tactical_beam.repair_torch_damaging_enemy
                ? Vec4{1.0f, 0.56f, 0.14f, 0.96f}
                : Vec4{0.36f, 0.88f, 1.0f, 0.96f};
            const float arc_int = 5.5f * std::max(0.4f, frame.tactical_beam.repair_intensity);
            const Vec3 mid_arc = (frame.tactical_beam.repair_origin + frame.tactical_beam.repair_hit_pos) * 0.5f +
                Vec3{std::sin(frame.time_sec * 41.0f) * 0.03f, std::cos(frame.time_sec * 37.0f) * 0.03f, 0.0f};
            impl_->combined_tracers.push_back({frame.tactical_beam.repair_origin, 0.020f, mid_arc, arc_int, arc_col});
            impl_->combined_tracers.push_back({mid_arc, 0.024f, frame.tactical_beam.repair_hit_pos, arc_int * 1.15f, arc_col});
        }
        tracer_count = static_cast<uint32_t>(std::min<size_t>(impl_->combined_tracers.size(), kMaxTracers));
        if (tracer_count > 0) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(impl_->tracer_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, impl_->combined_tracers.data(), tracer_count * sizeof(TracerInstance));
                ctx->Unmap(impl_->tracer_inst_vb.Get(), 0);
            }
        }
    } else {
        tracer_count = static_cast<uint32_t>(std::min<size_t>(frame.tracers.size(), kMaxTracers));
        if (tracer_count > 0) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(impl_->tracer_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                std::memcpy(m.pData, frame.tracers.data(), tracer_count * sizeof(TracerInstance));
                ctx->Unmap(impl_->tracer_inst_vb.Get(), 0);
            }
        }
    }

    uint32_t particle_count = static_cast<uint32_t>(std::min<size_t>(frame.particles.size(), kMaxParticles));
    const bool has_gadget_lights = !frame.deployed_gadgets.empty() && !impl_->carried_set;
    const bool has_extra_gadget_fx = frame.tactical_beam.laser_active || frame.tactical_beam.repair_torch_active || has_gadget_lights;
    if (particle_count > 0 || has_extra_gadget_fx) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(impl_->particle_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            const bool in_inf_ads = (frame.hud.in_vehicle_idx < 0 && !frame.hud.free_cam && frame.hud.ads_active);
            const bool in_sniper_scope = (in_inf_ads && frame.hud.active_slot == 0u &&
                                          (frame.hud.active_optic == OpticAttachment::RifleScope8x || frame.hud.weapon_idx == 3));
            const bool in_vehicle_cam = (frame.hud.in_vehicle_idx >= 0 && !frame.hud.free_cam);
            auto* dst = reinterpret_cast<ParticleInstance*>(m.pData);
            uint32_t out_n = 0u;
            if (in_inf_ads || in_vehicle_cam) {
                for (uint32_t pi = 0u; pi < particle_count; ++pi) {
                    ParticleInstance p = frame.particles[pi];
                    if (p.type == static_cast<uint32_t>(ParticleType::MuzzleFlash)) {
                        const float dist = length(p.pos - frame.camera_pos);
                        if (in_sniper_scope && dist < 4.0f) continue;
                        if (in_inf_ads && dist < 2.6f) {
                            DimFlash(p);
                        } else if (in_vehicle_cam && dist < 5.0f) {
                            p.color.w *= clamp_val((dist - 0.7f) / 4.3f, 0.14f, 0.65f);
                            p.emissive = std::min(p.emissive, 1.65f);
                        }
                    }
                    dst[out_n++] = p;
                }
            } else if (particle_count > 0) {
                std::memcpy(dst, frame.particles.data(), particle_count * sizeof(ParticleInstance));
                out_n = particle_count;
            }
            if (frame.tactical_beam.laser_active && !laser_is_carry_or_sprint && out_n < kMaxParticles) {
                const Vec3 ldir = normalize(eff_laser_target - eff_laser_start, frame.camera_fwd);
                ParticleInstance dot{};
                dot.pos = eff_laser_target - ldir * 0.04f;
                dot.size = 0.065f;
                dot.color = {1.0f, 0.16f, 0.08f, 0.96f};
                dot.age_frac = 0.0f;
                dot.type = static_cast<uint32_t>(ParticleType::MuzzleFlash);
                dot.emissive = 2.6f;
                dst[out_n++] = dot;
            }
            if (frame.tactical_beam.repair_torch_active && out_n < kMaxParticles) {
                ParticleInstance wf{};
                wf.pos = frame.tactical_beam.repair_hit_pos;
                wf.size = 0.22f;
                wf.color = frame.tactical_beam.repair_torch_damaging_enemy
                    ? Vec4{1.0f, 0.62f, 0.18f, 0.96f}
                    : Vec4{0.48f, 0.92f, 1.0f, 0.96f};
                wf.age_frac = 0.05f;
                wf.type = static_cast<uint32_t>(ParticleType::ExplosionFire);
                wf.emissive = 4.5f;
                dst[out_n++] = wf;
            }
            for (const auto& dg : frame.deployed_gadgets) {
                if (out_n >= kMaxParticles || !has_gadget_lights || (dg.flags & 0x01u) == 0u) continue;
                const float blink = 0.5f + 0.5f * std::sin(dg.pulse_phase * 5.0f + frame.time_sec * 6.0f);
                if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::C4Explosive) && blink > 0.55f) {
                    ParticleInstance led{};
                    led.pos = dg.pos + normalize(dg.normal) * 0.14f;
                    led.size = 0.07f;
                    led.color = {1.0f, 0.14f, 0.08f, 0.92f};
                    led.type = static_cast<uint32_t>(ParticleType::MuzzleFlash);
                    led.emissive = 2.2f;
                    dst[out_n++] = led;
                } else if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::TugsSensor) && blink > 0.45f) {
                    ParticleInstance led{};
                    led.pos = dg.pos + Vec3{0.0f, 0.68f, 0.0f};
                    led.size = 0.09f;
                    led.color = {0.25f, 0.88f, 1.0f, 0.88f};
                    led.type = static_cast<uint32_t>(ParticleType::ExplosionFire);
                    led.emissive = 2.5f;
                    dst[out_n++] = led;
                }
            }
            particle_count = out_n;
            ctx->Unmap(impl_->particle_inst_vb.Get(), 0);
        }
    }

    const uint32_t scorch_count = static_cast<uint32_t>(std::min<size_t>(frame.scorch_decals.size(), kMaxScorchDecals));
    if (scorch_count > 0 && impl_->scorch_inst_vb) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(impl_->scorch_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, frame.scorch_decals.data(), scorch_count * sizeof(ScorchDecal));
            ctx->Unmap(impl_->scorch_inst_vb.Get(), 0);
        }
    }

    const uint32_t bullet_decal_count = static_cast<uint32_t>(std::min<size_t>(frame.bullet_decals.size(), kMaxBulletDecals));
    if (bullet_decal_count > 0 && impl_->bullet_decal_inst_vb) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(impl_->bullet_decal_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, frame.bullet_decals.data(), bullet_decal_count * sizeof(BulletDecalInstance));
            ctx->Unmap(impl_->bullet_decal_inst_vb.Get(), 0);
        }
    }

    // Sprint 31: GPU-Instanced 3D Rigid Tumbling Rubble & Flaming Shrapnel (up to 1,024 chunks, 1 draw call!)
    const uint32_t debris_count = static_cast<uint32_t>(std::min<size_t>(frame.debris_chunks.size(), kMaxDebrisChunks));
    if (debris_count > 0 && impl_->debris_inst_vb && impl_->rubble_chunk_mesh.valid()) {
        impl_->debris_gpu_instances.resize(debris_count);
        for (uint32_t i = 0; i < debris_count; ++i) {
            const auto& d = frame.debris_chunks[i];
            const float s = clamp_val(d.scale, 0.04f, 4.0f);

            // Deterministic non-uniform aspect variation from pos/rot hash + material kind so every chunk
            // reads as a unique broken concrete slab, half-brick, bent metal shard, or jagged wood splinter!
            const float h1 = std::sin(d.pos.x * 12.9898f + d.pos.z * 78.233f + d.rot_euler.y * 37.719f) * 43758.5453f;
            const float u1 = h1 - std::floor(h1);
            const float h2 = std::sin(d.pos.y * 45.164f + d.rot_euler.x * 93.989f + static_cast<float>(i) * 1.618f) * 28461.123f;
            const float u2 = h2 - std::floor(h2);
            const float h3 = std::sin(d.rot_euler.z * 61.73f + d.pos.x * 19.31f + static_cast<float>(i) * 3.17f) * 19283.47f;
            const float u3 = h3 - std::floor(h3);

            const int kind = static_cast<int>(std::round(d.color_kind.w));
            Vec3 aspect{
                lerp(0.82f, 1.38f, u1),
                lerp(0.55f, 1.05f, u2),
                lerp(0.78f, 1.32f, u3)
            };
            if (kind == 1) { // Broken Brick
                aspect = {lerp(1.15f, 1.48f, u1), lerp(0.56f, 0.78f, u2), lerp(0.68f, 0.92f, u3)};
            } else if (kind == 2) { // Bent Scorched Metal Shrapnel
                aspect = {lerp(1.25f, 1.72f, u1), lerp(0.22f, 0.38f, u2), lerp(0.72f, 1.16f, u3)};
            } else if (kind == 3) { // Wood Splinter / Beam Chunk
                aspect = {lerp(1.45f, 1.98f, u1), lerp(0.26f, 0.44f, u2), lerp(0.34f, 0.52f, u3)};
            }

            const Mat4 xf =
                Mat4::scale(aspect * s) *
                Mat4::rotation_z(d.rot_euler.z) *
                Mat4::rotation_x(d.rot_euler.x) *
                Mat4::rotation_y(d.rot_euler.y) *
                Mat4::translation(d.pos);

            const float ember = clamp_val(d.ember_glow, 0.0f, 4.0f);
            const float packed_w = ember + ((kind == 2) ? 10.0f : 0.0f);
            impl_->debris_gpu_instances[i] = MakeStaticInstance(
                xf, {d.color_kind.x, d.color_kind.y, d.color_kind.z, packed_w});
        }
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(impl_->debris_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, impl_->debris_gpu_instances.data(), debris_count * sizeof(StaticInstanceGPU));
            ctx->Unmap(impl_->debris_inst_vb.Get(), 0);
        }
    }

    StageClock::Mark("beams, old particles");
    std::vector<StaticInstanceGPU> dyn_insts;
    std::vector<Impl::DynamicDrawItem> dyn_draws;
    impl_->BuildDynamicVehicleAndFlagInstances(frame, frustum, fov_y_rad, viewport_h, cur_perf, dyn_insts, dyn_draws);
    impl_->raw_pal_ptr = nullptr;
    impl_->raw_pal_cnt = 0ull;

    // Sprint 16: Apply Dynamic Building Collapse/Scorching BEFORE static frustum culling & static_culled_inst_vb upload
    // so main pass (static_culled_draws) and 3-CSM shadow pass (b.inst_vb) match with zero 1-frame lag!
    impl_->ApplyStaticDamageUpdates(frame.damaged_statics);
    impl_->ApplyPieceMasks(frame);

    StageClock::Mark("vehicles, gadgets, own weapon");
    // R6: Primary-frustum cull + LOD0..3 bucket static_batches into static_culled_inst_vb while keeping full b.inst_vb for CSM shadows!
    impl_->static_culled_insts.clear();
    impl_->static_culled_draws.clear();
    {
        // What is seen, and how finely: by all helpers. Then everybody gets their places in the order of the level.
        using LevelObject = Impl::LevelObject;
        impl_->level_pieces.clear();
        uint32_t in_level = 0u;
        for (uint32_t bi = 0u; bi < impl_->static_batches.size(); ++bi) {
            const auto& b = impl_->static_batches[bi];
            if (b.mesh_id < 0 || static_cast<size_t>(b.mesh_id) >= impl_->level_meshes.size() || !impl_->level_meshes[static_cast<size_t>(b.mesh_id)].valid()) continue;
            const uint32_t n = static_cast<uint32_t>(b.live_instances.size());
            for (uint32_t first = 0u; first < n; first += 64u) impl_->level_pieces.push_back({ bi, first, std::min(64u, n - first), in_level + first });
            in_level += n;
        }
        impl_->level_objects.clear();
        LevelObject* const things = impl_->level_objects.Add(in_level);
        const auto see = [&](const Impl::LevelPiece& piece) {
            const auto& b = impl_->static_batches[piece.batch];
            const Impl::GpuMesh& gm = impl_->level_meshes[static_cast<size_t>(b.mesh_id)];
            const uint32_t max_lod = gm.MaxLodIndex();
            const bool shades_ground = tc_look && impl_->tc_mirror.StandsOnGround(b.mesh_id);
            for (uint32_t k = 0u; k < piece.count; ++k) {
                const StaticInstanceGPU& inst = b.live_instances[piece.first + k];
                LevelObject& o = things[piece.at + k];
                o = {};
                o.lod = LevelObject::kHidden;
                if (inst.m0.x == 0.0f && inst.m0.y == 0.0f && inst.m0.z == 0.0f &&
                    inst.m1.x == 0.0f && inst.m1.y == 0.0f && inst.m1.z == 0.0f &&
                    inst.m2.x == 0.0f && inst.m2.y == 0.0f && inst.m2.z == 0.0f) {
                    continue;
                }
                Vec3 center{ inst.m3.x, inst.m3.y, inst.m3.z };
                float rad = 1.5f;
                bool in_frustum = true;
                if (gm.bounds.valid()) {
                    const Vec3 lc = (gm.bounds.min_pt + gm.bounds.max_pt) * 0.5f;
                    const Vec3 le = (gm.bounds.max_pt - gm.bounds.min_pt) * 0.5f;
                    const Vec3 wc{
                        lc.x * inst.m0.x + lc.y * inst.m1.x + lc.z * inst.m2.x + inst.m3.x,
                        lc.x * inst.m0.y + lc.y * inst.m1.y + lc.z * inst.m2.y + inst.m3.y,
                        lc.x * inst.m0.z + lc.y * inst.m1.z + lc.z * inst.m2.z + inst.m3.z
                    };
                    Vec3 we{
                        std::fabs(inst.m0.x) * le.x + std::fabs(inst.m1.x) * le.y + std::fabs(inst.m2.x) * le.z,
                        std::fabs(inst.m0.y) * le.x + std::fabs(inst.m1.y) * le.y + std::fabs(inst.m2.y) * le.z,
                        std::fabs(inst.m0.z) * le.x + std::fabs(inst.m1.z) * le.y + std::fabs(inst.m2.z) * le.z
                    };
                    if (gm.clamp_lod0) {
                        we = we + Vec3{ 0.5f, 0.5f, 0.5f };
                    }
                    center = wc;
                    rad = std::max(0.25f, length(we));
                    in_frustum = TestAabbInFrustum(frustum, wc - we, wc + we);
                } else {
                    in_frustum = TestSphereInFrustum(frustum, center, rad);
                }
                o.dist = length(center - frame.camera_pos);
                o.shades_ground = shades_ground && TestSphereInFrustum(frustum, center, rad + 1.0f);
                const float proj_px = ComputeProjectedScreenPx(rad, o.dist, fov_y_rad, viewport_h);
                if (!in_frustum || (!gm.clamp_lod0 && proj_px < 2.0f)) o.lod = LevelObject::kUnseen;
                else o.lod = static_cast<uint8_t>(gm.clamp_lod0 ? 0u : SelectMeshLodIndex(proj_px, max_lod));
            }
        };
        const auto by_all = [&](const auto& work) {
            Helpers().parallel_for(static_cast<uint32_t>(impl_->level_pieces.size()), 16u, [&](uint32_t, uint32_t from, uint32_t to) {
                for (uint32_t p = from; p < to; ++p) work(impl_->level_pieces[p]);
            });
        };
        by_all(see);
        uint32_t level_drawn = 0u;
        for (size_t p = 0u, last = 0u; p < impl_->level_pieces.size(); p = last) {
            const uint32_t batch = impl_->level_pieces[p].batch;
            const auto& b = impl_->static_batches[batch];
            LevelObject* const mine = things + impl_->level_pieces[p].at;
            const uint32_t n = static_cast<uint32_t>(b.live_instances.size());
            while (last < impl_->level_pieces.size() && impl_->level_pieces[last].batch == batch) ++last;
            std::array<uint32_t, 6> many{}; // by LOD, unseen, hidden
            for (uint32_t k = 0u; k < n; ++k) {
                ++many[mine[k].lod];
                if (mine[k].shades_ground) impl_->ShadeGround(b.mesh_id, b.live_instances[k], mine[k].dist);
            }
            cur_perf.static_total += n - many[LevelObject::kHidden];
            cur_perf.static_culled += many[LevelObject::kUnseen];
            std::array<uint32_t, 4> next{};
            for (uint32_t l = 0u; l < 4u; ++l) {
                next[l] = level_drawn;
                if (many[l] == 0u) continue;
                impl_->static_culled_draws.push_back({ b.mesh_id, l, level_drawn, many[l] });
                level_drawn += many[l];
                cur_perf.static_drawn += many[l];
                cur_perf.lod_draws[l] += many[l];
            }
            for (uint32_t k = 0u; k < n; ++k) {
                if (mine[k].lod < 4u) mine[k].to = next[mine[k].lod]++;
            }
        }

        StageClock::Mark("level: what is seen");
        // Debris and pushed furniture, one group per mesh
        impl_->loose_insts.clear();
        impl_->loose_draws.clear();
        SortByMesh(frame.loose_meshes, impl_->level_meshes, impl_->loose);
        const std::vector<uint64_t>& loose = impl_->loose;
        impl_->loose_places.Next();
        std::array<std::vector<StaticInstanceGPU>, 4> lod_insts, lod_moving;
        for (size_t first = 0u, last = 0u; first < loose.size(); first = last) {
            const int32_t mesh_id = static_cast<int32_t>(loose[first] >> 32u);
            const Impl::GpuMesh& gm = impl_->level_meshes[static_cast<size_t>(mesh_id)];
            const Vec3 lc = gm.bounds.center();
            const float rad = std::max(0.05f, length(gm.bounds.extents()));
            for (auto& v : lod_insts) v.clear();
            for (auto& v : lod_moving) v.clear();
            const uint32_t shadow_base = static_cast<uint32_t>(impl_->loose_insts.size());
            for (last = first; last < loose.size() && static_cast<int32_t>(loose[last] >> 32u) == mesh_id; ++last) {
                const MeshInstance& mi = frame.loose_meshes[static_cast<uint32_t>(loose[last])];
                const Vec3 wc = mi.world.transform_point(lc);
                const float dist = length(wc - frame.camera_pos);
                const StaticInstanceGPU inst = MakeStaticInstance(mi.world, {1.0f, 1.0f, 1.0f, -1.0f});
                const Mat4* const was = impl_->loose_places.Before(mi.id);
                const bool moving = was && std::memcmp(was, &mi.world, sizeof(Mat4)) != 0;
                impl_->loose_places.Now(mi.id, mi.world);
                if (tc_look && TestSphereInFrustum(frustum, wc, rad + 1.0f)) impl_->ShadeGround(mesh_id, inst, dist);
                const float shadow_to = rad > 20.0f ? 1000.0f : rad > 1.2f ? 220.0f : 60.0f; // houses on the skyline shade whole streets
                if (dist < shadow_to && static_cast<uint32_t>(mi.id) < 0x40000000u) impl_->loose_insts.push_back(inst); // no shadows for splinters
                const float size = rad * LargestScale(mi.world);
                const float proj_px = ComputeProjectedScreenPx(size, dist, fov_y_rad, viewport_h);
                if (proj_px >= 2.0f && TestSphereInFrustum(frustum, wc, size)) {
                    (moving ? lod_moving : lod_insts)[SelectMeshLodIndex(proj_px, gm.MaxLodIndex())].push_back(inst);
                }
            }
            if (impl_->loose_insts.size() > shadow_base) {
                impl_->loose_draws.push_back({ mesh_id, 0u, shadow_base, static_cast<uint32_t>(impl_->loose_insts.size()) - shadow_base });
            }
            for (uint32_t l = 0u; l < 8u; ++l) {
                const std::vector<StaticInstanceGPU>& some = l < 4u ? lod_insts[l] : lod_moving[l - 4u];
                if (some.empty()) continue;
                impl_->static_culled_draws.push_back({ mesh_id, l & 3u, level_drawn + static_cast<uint32_t>(impl_->static_culled_insts.size()),
                                                       static_cast<uint32_t>(some.size()), l >= 4u });
                impl_->static_culled_insts.insert(impl_->static_culled_insts.end(), some.begin(), some.end());
            }
        }
        if (!impl_->loose_insts.empty()) {
            D3D11_MAPPED_SUBRESOURCE lm{};
            if (impl_->EnsureDynamicVertexBuffer(impl_->loose_insts.size(), sizeof(StaticInstanceGPU), impl_->loose_inst_vb, impl_->loose_inst_cap) &&
                SUCCEEDED(ctx->Map(impl_->loose_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &lm))) {
                std::memcpy(lm.pData, impl_->loose_insts.data(), impl_->loose_insts.size() * sizeof(StaticInstanceGPU));
                ctx->Unmap(impl_->loose_inst_vb.Get(), 0);
            } else {
                impl_->loose_draws.clear();
            }
        }

        if (level_drawn + impl_->static_culled_insts.size() > 0u &&
            impl_->EnsureDynamicVertexBuffer(level_drawn + impl_->static_culled_insts.size(),
                                             sizeof(StaticInstanceGPU),
                                             impl_->static_culled_inst_vb,
                                             impl_->static_culled_inst_cap)) {
            D3D11_MAPPED_SUBRESOURCE sm{};
            if (SUCCEEDED(ctx->Map(impl_->static_culled_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &sm))) {
                StaticInstanceGPU* const to = static_cast<StaticInstanceGPU*>(sm.pData);
                by_all([&](const Impl::LevelPiece& piece) {
                    const StaticInstanceGPU* const from = impl_->static_batches[piece.batch].live_instances.data() + piece.first;
                    for (uint32_t k = 0u; k < piece.count; ++k) {
                        if (const LevelObject& o = things[piece.at + k]; o.lod < 4u) to[o.to] = from[k];
                    }
                });
                if (!impl_->static_culled_insts.empty()) {
                    std::memcpy(to + level_drawn, impl_->static_culled_insts.data(), impl_->static_culled_insts.size() * sizeof(StaticInstanceGPU));
                }
                ctx->Unmap(impl_->static_culled_inst_vb.Get(), 0);
            }
        }
    }

    StageClock::Mark("loose things: what is seen");
    // Upload transformed bone palettes AFTER all draw collections (which may append tail slices) and BEFORE shadow/main passes!
    {
        const uint32_t effective_up_cnt = impl_->palettes.Count();
        if (effective_up_cnt == 0u) {
            Mat4 id_mat = Mat4::identity();
            impl_->EnsureStructuredBufferSRV(1u, sizeof(Mat4), impl_->bone_palette_buf, impl_->bone_palette_srv, impl_->bone_palette_cap, &id_mat, 1u);
            impl_->skin_stats.total_palette_matrices_uploaded = 0u;
        } else {
            D3D11_MAPPED_SUBRESOURCE to{};
            if (impl_->EnsureStructuredBufferSRV(effective_up_cnt, sizeof(Mat4), impl_->bone_palette_buf, impl_->bone_palette_srv, impl_->bone_palette_cap, nullptr, 0u) &&
                SUCCEEDED(impl_->ctx->Map(impl_->bone_palette_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &to))) {
                impl_->palettes.Write(static_cast<Mat4*>(to.pData), impl_->bone_palette_cap);
                impl_->ctx->Unmap(impl_->bone_palette_buf.Get(), 0);
            }
            impl_->skin_stats.total_palette_matrices_uploaded = effective_up_cnt;
        }
    }

    StageClock::Mark("poses: upload");
    // Live 3D Terrain Crater Deformation BEFORE the 3-CSM shadow pass
    impl_->ApplyTerrainCraters(frame.new_terrain_craters);

    ID3D11Buffer* cbs[3] = {impl_->frame_cb.Get(), impl_->object_cb.Get(), impl_->shadow_cb.Get()};
    ID3D11Buffer* dl_cb = impl_->dynamic_lights_cb.Get();
    ctx->VSSetConstantBuffers(0, 3, cbs);
    ctx->PSSetConstantBuffers(0, 3, cbs);
    ctx->PSSetConstantBuffers(4, 1, &dl_cb);

    ID3D11SamplerState* samps[4] = {
        impl_->samp_aniso_wrap.Get(),
        impl_->samp_aniso_clamp.Get(),
        impl_->samp_shadow_pcf.Get(),
        impl_->samp_linear_wrap.Get()
    };
    ctx->PSSetSamplers(0, 4, samps);

    // M2 GPU Skinning: Bind bone palette & soldier skin metadata SRVs to VS t5..t6
    ID3D11ShaderResourceView* skin_vs_srvs[2] = {
        impl_->bone_palette_srv.Get(),
        impl_->soldier_skin_meta_srv.Get()
    };
    ctx->VSSetShaderResources(5, 2, skin_vs_srvs);

    // Unbind shadow, detail & specular SRVs before rendering to shadow cascade DSVs
    ID3D11ShaderResourceView* null_srvs[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0, 5, null_srvs);

    // ------------------------------------------------------------------------
    // 2. 3-Cascade Directional Shadow Map Pass (2048x2048x3: 45m / 200m / 850m)
    // ------------------------------------------------------------------------
    {
        const float map_size = static_cast<float>(impl_->shadow_level.map_size);
        D3D11_VIEWPORT svp{0.0f, 0.0f, map_size, map_size, 0.0f, 1.0f};
        ctx->RSSetViewports(1, &svp);
        ctx->RSSetState(tc_look ? impl_->rs_shadow_exact.Get() : impl_->rs_shadow.Get());
        ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
        ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const bool sun_shines = !tc_look || impl_->tc.look.constants.sun_color.w > 0.5f;
        for (uint32_t c = 0; c < kShadowCascadeCount; ++c) {
            if (!draw_cascade[c]) continue;
            ctx->OMSetRenderTargets(0, nullptr, impl_->shadow_dsv[c].Get());
            ctx->ClearDepthStencilView(impl_->shadow_dsv[c].Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
            if (!impl_->shadows_enabled || !sun_shines) continue;

            impl_->UpdateShadowCB(light_vps[c], c);

            // 2a. Terrain shadow caster (cast mountain & ridge shadows in mid/far cascades)
            if ((c >= 1 || tc_look) && impl_->terrain_vb && impl_->terrain_ib && impl_->terrain_index_count > 0) {
                ctx->IASetInputLayout(impl_->terrain_layout.Get());
                ctx->VSSetShader(impl_->terrain_shadow_vs.Get(), nullptr, 0);
                ctx->PSSetShader(nullptr, nullptr, 0);
                UINT stride = sizeof(TerrainVertex), ofs = 0;
                ID3D11Buffer* vb = impl_->terrain_vb.Get();
                ctx->IASetVertexBuffers(0, 1, &vb, &stride, &ofs);
                ctx->IASetIndexBuffer(impl_->terrain_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                ctx->DrawIndexed(impl_->terrain_index_count, 0, 0);
            }

            // 2b. Static meshes & Vehicles shadow casters (palm alpha-test ON, translucent rotor blur OFF!)
            ctx->IASetInputLayout(impl_->static_layout.Get());
            ctx->VSSetShader(impl_->static_shadow_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->static_shadow_ps.Get(), nullptr, 0);
            for (const auto& b : impl_->static_batches) {
                impl_->DrawGpuMeshInstanced(impl_->level_meshes[b.mesh_id], b.inst_vb.Get(), b.instance_count, 0, MeshPassMode::Shadow, 0.5f, 0.0f);
            }
            for (const auto& ld : impl_->loose_draws) {
                const Impl::GpuMesh& thing = impl_->level_meshes[static_cast<size_t>(ld.mesh_id)];
                if (c < 2 || length(thing.bounds.extents()) > 20.0f) {
                    impl_->DrawGpuMeshInstanced(thing, impl_->loose_inst_vb.Get(), ld.count, ld.base_inst, MeshPassMode::Shadow, 0.5f, 0.0f);
                }
            }
            for (const auto& d : dyn_draws) {
                impl_->DrawGpuMeshInstanced(*d.mesh, impl_->dynamic_static_inst_vb.Get(), 1, d.inst_index, MeshPassMode::Shadow, 0.5f, 0.0f, d.force_rotor_blur, d.force_double_sided,
                                            0.0f, 0.0f, false, d.has_skinning ? d.palette_offset : UINT32_MAX, d.has_skinning ? d.bone_count : 0u, false);
            }
            for (const auto& sd : impl_->skinned_draw_items) {
                if (sd.is_1p_overlay) continue;
                impl_->UseTexturesOf(sd.held);
                impl_->DrawGpuMeshInstanced(*sd.mesh, impl_->skinned_draw_inst_vb.Get(), 1, sd.inst_index, MeshPassMode::Shadow,
                                            sd.rough, sd.metal, false, sd.force_double_sided, sd.opaque_flags, 0.0f, false,
                                            sd.palette_offset, sd.bone_count, false);
            }
            impl_->UseTexturesOf(nullptr);
            // Sprint 31: GPU-Instanced 3D tumbling rubble & shrapnel cast crisp shadows in Cascade 0 & Cascade 1!
            if (c < 2 && debris_count > 0 && impl_->rubble_chunk_mesh.valid() && impl_->debris_inst_vb) {
                impl_->DrawGpuMeshInstanced(impl_->rubble_chunk_mesh, impl_->debris_inst_vb.Get(), debris_count, 0, MeshPassMode::Shadow, 0.88f, 0.04f);
            }

            // 2c. Soldiers & Kit-Accurate 3P Weapons cast crisp boot & weapon shadows in Cascade 0 (45m) & Cascade 1 (200m)!
            // Include nearby off-frustum soldiers (dist <= 200m) so 10x scopes & side/behind soldiers keep live CSM shadows!
            const bool with_people = c < impl_->shadow_level.people_maps;
            if (with_people && soldier_shadow_total_count > 0u) {
                ctx->IASetInputLayout(impl_->soldier_layout.Get());
                ctx->VSSetShader(impl_->soldier_shadow_vs.Get(), nullptr, 0);
                ctx->PSSetShader(nullptr, nullptr, 0);
                for (const auto& sbd : impl_->soldier_bucket_draws) {
                    if (sbd.mesh && sbd.count > 0u) {
                        impl_->DrawSoldierBatch(*sbd.mesh, sbd.is_real, sbd.base_inst, sbd.count, true, soldier_skin_active, sbd.lod_idx);
                    }
                }
                for (const auto& sbd : impl_->soldier_shadow_off_frustum_draws) {
                    if (sbd.mesh && sbd.count > 0u) {
                        impl_->DrawSoldierBatch(*sbd.mesh, sbd.is_real, sbd.base_inst, sbd.count, true, soldier_skin_active, sbd.lod_idx);
                    }
                }
                if (impl_->tp_weapon_shadow_total_count > 0u) {
                    ctx->IASetInputLayout(impl_->static_layout.Get());
                    ctx->VSSetShader(impl_->static_shadow_vs.Get(), nullptr, 0);
                    ctx->PSSetShader(impl_->static_shadow_ps.Get(), nullptr, 0);
                    impl_->DrawTpWeaponBatches(MeshPassMode::Shadow);
                }
            }
            if (with_people) impl_->DrawCarried(true);

            // 2d. Swaying Grass & Tropical Undergrowth casts crisp near shadows in Cascade 0 (< 45m)!
            if (c == 0 && impl_->undergrowth_instance_count > 0 && impl_->undergrowth_inst_vb && impl_->undergrowth_vb) {
                ctx->IASetInputLayout(impl_->undergrowth_layout.Get());
                ctx->VSSetShader(impl_->undergrowth_shadow_vs.Get(), nullptr, 0);
                ctx->PSSetShader(impl_->undergrowth_shadow_ps.Get(), nullptr, 0);
                impl_->UpdateObjectCB(Mat4::identity(), {1, 1, 1, 1}, impl_->undergrowth_atlas_cols, impl_->undergrowth_atlas_rows, 0.42f, 0.0f);
                ID3D11ShaderResourceView* u_srv = impl_->undergrowth_atlas_srv ? impl_->undergrowth_atlas_srv.Get() : impl_->white_srv.Get();
                ctx->PSSetShaderResources(0, 1, &u_srv);
                ID3D11Buffer* vbs[2] = {impl_->undergrowth_vb.Get(), impl_->undergrowth_inst_vb.Get()};
                UINT strides[2] = {sizeof(UndergrowthVertex), sizeof(UndergrowthInstance)};
                UINT offsets[2] = {0, 0};
                ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
                ctx->IASetIndexBuffer(impl_->undergrowth_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
                ctx->DrawIndexedInstanced(impl_->undergrowth_index_count, impl_->UndergrowthToDraw(), 0, 0, 0);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 3. Main HDR Scene Pass (R16G16B16A16_FLOAT + R32_TYPELESS Depth + 3-CSM)
    // ------------------------------------------------------------------------
    impl_->Stage("shadow maps");
    {
        D3D11_VIEWPORT vp_main{0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &vp_main);
        ID3D11RenderTargetView* rtv = impl_->hdr_rtv.Get();
        ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());

        const float clear_col[4] = {eff_sky_horizon.x, eff_sky_horizon.y, eff_sky_horizon.z, 1.0f};
        ctx->ClearRenderTargetView(rtv, clear_col);
        ctx->ClearDepthStencilView(impl_->depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

        // Bind 3-Cascade CSM Shadow Map Array to t2 for all world shaders
        ID3D11ShaderResourceView* sh_srv = impl_->shadow_srv.Get();
        ctx->PSSetShaderResources(2, 1, &sh_srv);
        const Dx11TcFx::Scene fx_scene{ rtv, impl_->depth_dsv.Get(), impl_->depth_srv.Get(), impl_->depth_tex.Get(), sh_srv, samps[2], cbs[0], dl_cb,
            [&](int32_t t) -> ID3D11ShaderResourceView* {
                return t >= 0 && static_cast<size_t>(t) < impl_->level_textures.size() ? impl_->level_textures[static_cast<size_t>(t)].Get() : nullptr;
            } };
        const Dx11TcMirror::Scene mirror_scene{ rtv, impl_->depth_dsv.Get(), impl_->depth_srv.Get(), cbs[0], impl_->width, impl_->height };
        if (tc_look) impl_->tc_mirror.Begin(ctx, mirror_scene);

        // 3a. Photorealistic Multi-Layer Terrain Pass (Colormap + DetailTex + Micro-Normals)
        if (impl_->terrain_vb && impl_->terrain_ib && impl_->terrain_index_count > 0) {
            ctx->RSSetState(impl_->rs_cull_back.Get());
            ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->terrain_layout.Get());
            ctx->VSSetShader(impl_->terrain_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->terrain_ps.Get(), nullptr, 0);

            ID3D11ShaderResourceView* t_srvs[2] = {
                impl_->terrain_color_srv ? impl_->terrain_color_srv.Get() : impl_->white_srv.Get(),
                impl_->terrain_detail_srv ? impl_->terrain_detail_srv.Get() : impl_->white_srv.Get()
            };
            ctx->PSSetShaderResources(0, 2, t_srvs);

            UINT stride = sizeof(TerrainVertex), ofs = 0;
            ID3D11Buffer* vb = impl_->terrain_vb.Get();
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &ofs);
            ctx->IASetIndexBuffer(impl_->terrain_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            if (tc_look) impl_->tc_mirror.BindAll(ctx, mirror_scene);
            const bool tc_ground_drawn = tc_look && impl_->has_tc_ground && impl_->tc_ground.Draw(ctx, impl_->tc_graphs, impl_->terrain_index_count);
            if (tc_ground_drawn) {
                impl_->tc_ground.DrawScatter(ctx, impl_->tc_graphs, frame.camera_pos, vp, reinterpret_cast<const TcGroundVertex*>(impl_->terrain_verts.data()));
                ctx->RSSetState(impl_->rs_cull_back.Get());
                ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
            }
            if (tc_look) ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());
            if (!tc_ground_drawn) {
                ctx->VSSetShader(impl_->terrain_vs.Get(), nullptr, 0);
                ctx->PSSetShader(impl_->terrain_ps.Get(), nullptr, 0);
                ctx->DrawIndexed(impl_->terrain_index_count, 0, 0);
            }
        }

        impl_->Stage("draw ground");
        // 3a1. R1.2: Priority-Sorted Terrain-Draped PBR Road Ribbons
        if (!impl_->road_meshes.empty() && impl_->road_inst_vb) {
            ctx->OMSetDepthStencilState(impl_->dss_road.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->static_layout.Get());
            ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
            for (size_t ri = 0; ri < impl_->road_meshes.size(); ++ri) {
                const auto& rm = impl_->road_meshes[ri];
                if (!rm.valid()) continue;
                float r_rough = 0.78f;
                float r_metal = 0.02f;
                if (ri < impl_->road_surfaces.size()) {
                    switch (impl_->road_surfaces[ri]) {
                    case RoadSurfaceKind::Dirt:     r_rough = 0.92f; r_metal = 0.01f; break;
                    case RoadSurfaceKind::Cobble:   r_rough = 0.84f; r_metal = 0.02f; break;
                    case RoadSurfaceKind::Concrete: r_rough = 0.82f; r_metal = 0.02f; break;
                    case RoadSurfaceKind::Runway:   r_rough = 0.72f; r_metal = 0.03f; break;
                    case RoadSurfaceKind::Asphalt:
                    default:                        r_rough = 0.78f; r_metal = 0.02f; break;
                    }
                }
                impl_->DrawGpuMeshInstanced(rm, impl_->road_inst_vb.Get(), 1u, 0u, MeshPassMode::Road, r_rough, r_metal);
            }
            ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
        }

        // 3a2. Terrain-Hugging Ground Explosion Scorch Decals (Depth-Biased, Zero Z-Fighting!)
        if (scorch_count > 0 && impl_->scorch_vb && impl_->scorch_ib && impl_->scorch_inst_vb) {
            ctx->RSSetState(impl_->rs_decal.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->scorch_layout.Get());
            ctx->VSSetShader(impl_->scorch_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->scorch_ps.Get(), nullptr, 0);

            ID3D11ShaderResourceView* h_srv = impl_->terrain_height_srv ? impl_->terrain_height_srv.Get() : impl_->white_srv.Get();
            ID3D11SamplerState* lin_clamp = impl_->samp_linear_clamp.Get();
            ctx->VSSetShaderResources(0, 1, &h_srv);
            ctx->VSSetSamplers(1, 1, &lin_clamp);

            ID3D11Buffer* vbs[2] = {impl_->scorch_vb.Get(), impl_->scorch_inst_vb.Get()};
            UINT strides[2] = {sizeof(Vec2), sizeof(ScorchDecal)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->scorch_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(impl_->scorch_index_count, scorch_count, 0, 0, 0);

            ID3D11ShaderResourceView* null_vs = nullptr;
            ctx->VSSetShaderResources(0, 1, &null_vs);
        }

        // 3a3. GPU-Instanced Swaying Grass & Tropical Undergrowth (ONE DrawIndexedInstanced Call!)
        if (impl_->undergrowth_instance_count > 0 && impl_->undergrowth_vb && impl_->undergrowth_ib && impl_->undergrowth_inst_vb) {
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->undergrowth_layout.Get());
            ctx->VSSetShader(impl_->undergrowth_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->undergrowth_ps.Get(), nullptr, 0);

            impl_->UpdateObjectCB(Mat4::identity(), {1, 1, 1, 1}, impl_->undergrowth_atlas_cols, impl_->undergrowth_atlas_rows, 0.36f, 0.0f);
            ID3D11ShaderResourceView* u_srvs[2] = {
                impl_->undergrowth_atlas_srv ? impl_->undergrowth_atlas_srv.Get() : impl_->white_srv.Get(),
                impl_->terrain_color_srv ? impl_->terrain_color_srv.Get() : impl_->white_srv.Get()
            };
            ctx->PSSetShaderResources(0, 2, u_srvs);

            ID3D11Buffer* vbs[2] = {impl_->undergrowth_vb.Get(), impl_->undergrowth_inst_vb.Get()};
            UINT strides[2] = {sizeof(UndergrowthVertex), sizeof(UndergrowthInstance)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->undergrowth_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(impl_->undergrowth_index_count, impl_->UndergrowthToDraw(), 0, 0, 0);
        }

        // 3b. GPU-Instanced Real TC2 Static Meshes + Vehicles + Control Point Flags (Opaque Normal-Mapped!)
        {
            ctx->IASetInputLayout(impl_->static_layout.Get());
            ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
            ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);

            const auto draw_statics = [&](bool moving) {
                if (!impl_->static_culled_inst_vb) return;
                if (tc_look) {
                    ctx->PSSetShader(impl_->tc_static_ps.Get(), nullptr, 0);
                    impl_->tc_mirror.BindAll(ctx, mirror_scene);
                }
                impl_->tc_statics = tc_look;
                impl_->tc_graphs.Unbind();
                for (const auto& sd : impl_->static_culled_draws) {
                    if (sd.moving != moving) continue;
                    impl_->DrawGpuMeshInstanced(impl_->level_meshes[sd.mesh_id], impl_->static_culled_inst_vb.Get(), sd.count, sd.base_inst,
                                                MeshPassMode::Opaque, tc_look ? 0.78f : 0.72f, tc_look ? 0.04f : 0.08f,
                                                false, false, 0.0f, 0.0f, false, UINT32_MAX, 0u, false, sd.lod_idx);
                }
                impl_->tc_statics = false;
                if (tc_look) ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
            };
            draw_statics(false);
            impl_->Stage("draw level");
            if (impl_->tc_fx.Active()) {
                // Marks belong to the level: nothing that moves is in the depth buffer yet
                impl_->tc_fx.DrawMarks(ctx, fx_scene);
                ctx->IASetInputLayout(impl_->static_layout.Get());
                ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
                ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
                ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
                ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            }
            impl_->Stage("draw marks");
            if (std::any_of(impl_->static_culled_draws.begin(), impl_->static_culled_draws.end(), [](const auto& sd) { return sd.moving; })) draw_statics(true);
            if (tc_look) impl_->tc_mirror.BindAll(ctx, mirror_scene);
            for (const auto& d : dyn_draws) {
                if (!d.frustum_visible) continue;
                impl_->DrawGpuMeshInstanced(
                    *d.mesh,
                    impl_->dynamic_static_inst_vb.Get(),
                    1,
                    d.inst_index,
                    MeshPassMode::Opaque,
                    d.rough,
                    d.metal,
                    d.force_rotor_blur,
                    d.force_double_sided,
                    d.opaque_flags,
                    d.damage_frac,
                    d.suppress_rotor_blur,
                    d.has_skinning ? d.palette_offset : UINT32_MAX,
                    d.has_skinning ? d.bone_count : 0u,
                    d.has_skinning,
                    d.lod_idx);
            }
            for (const auto& sd : impl_->skinned_draw_items) {
                if (sd.is_1p_overlay) continue;
                if (sd.first_wear >= 0) {
                    impl_->DrawDressed(sd);
                    continue;
                }
                impl_->UseTexturesOf(sd.held);
                impl_->DrawGpuMeshInstanced(
                    *sd.mesh,
                    impl_->skinned_draw_inst_vb.Get(),
                    1,
                    sd.inst_index,
                    MeshPassMode::Opaque,
                    sd.rough,
                    sd.metal,
                    false,
                    sd.force_double_sided,
                    sd.opaque_flags,
                    0.0f,
                    false,
                    sd.palette_offset,
                    sd.bone_count,
                    true);
            }
            impl_->UseTexturesOf(nullptr);
            // Sprint 31: GPU-Instanced 3D Rigid Tumbling Rubble & Flaming Shrapnel (Mode 10, 1 draw call!)
            if (debris_count > 0 && impl_->rubble_chunk_mesh.valid() && impl_->debris_inst_vb) {
                impl_->DrawGpuMeshInstanced(
                    impl_->rubble_chunk_mesh,
                    impl_->debris_inst_vb.Get(),
                    debris_count,
                    0,
                    MeshPassMode::Opaque,
                    0.88f,
                    0.04f,
                    false,
                    false,
                    10.0f);
            }
        }

        impl_->Stage("draw what moves");
        // 3c. GPU-Instanced 4,000-10,000 Real Textured & Normal-Mapped TC2 Soldiers + Kit-Accurate 3P Weapons!
        if (soldier_drawn_count > 0) {
            ctx->OMSetDepthStencilState(impl_->dss_default.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->soldier_layout.Get());
            ctx->VSSetShader(impl_->soldier_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->soldier_ps.Get(), nullptr, 0);

            for (const auto& sbd : impl_->soldier_bucket_draws) {
                if (sbd.mesh && sbd.count > 0u) {
                    impl_->DrawSoldierBatch(*sbd.mesh, sbd.is_real, sbd.base_inst, sbd.count, false, soldier_skin_active, sbd.lod_idx);
                }
            }

            // Sprint 23: GPU-Instanced Kit-Accurate 3P Weapons (2 teams x 5 kits = 10 draw calls, PBR Gunmetal!)
            if (impl_->tp_weapon_total_count > 0u) {
                ctx->IASetInputLayout(impl_->static_layout.Get());
                ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
                ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
                impl_->DrawTpWeaponBatches(MeshPassMode::Opaque);
            }
        }
        impl_->Stage("draw people");
        impl_->DrawCarried(false);
        impl_->Stage("draw guns");
        if (tc_look) ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());

        // 3c1. Sprint 29: GPU-Instanced 3D Oriented Bullet-Hole Decals on Walls, Vehicles & Ground (Zero Z-Fighting!)
        if (bullet_decal_count > 0 && impl_->quad_vb && impl_->quad_ib && impl_->bullet_decal_inst_vb &&
            impl_->bullet_decal_vs && impl_->bullet_decal_ps && impl_->bullet_decal_layout) {
            ctx->RSSetState(impl_->rs_decal.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->bullet_decal_layout.Get());
            ctx->VSSetShader(impl_->bullet_decal_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->bullet_decal_ps.Get(), nullptr, 0);

            ID3D11Buffer* vbs[2] = {impl_->quad_vb.Get(), impl_->bullet_decal_inst_vb.Get()};
            UINT strides[2] = {sizeof(Vec2), sizeof(BulletDecalInstance)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->quad_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(6, bullet_decal_count, 0, 0, 0);
        }

        // 3c2. Fast Half-Res SSAO + Bilateral Blur + Sprint 32 Full-Res 6-Step Screen-Space Sun Contact Shadows (SSCS)!
        if (tc_look) {
            impl_->tc_mirror.DrawShade(ctx, mirror_scene, impl_->picture.ambient_occlusion);
        } else {
            const bool allow_sscs = impl_->shadows_enabled && (frame.flir_mode == 0) && !frame.tv_missile_cam &&
                                    (eff_sun_intensity >= 0.45f) && (eff_sun_dir.y >= 0.10f);
            const float sscs_strength = allow_sscs ? clamp_val((eff_sun_intensity - 0.35f) / 0.85f, 0.0f, 1.0f) : 0.0f;
            const Vec3 sun_view_dir = normalize(view.transform_dir(eff_sun_dir), {0.0f, 0.7f, 0.7f});
            impl_->RenderSsaoPass(proj, inv_proj, sun_view_dir, sscs_strength);
        }

        impl_->Stage("shade in corners");
        // Restore main HDR RTV + Depth DSV + World CBs/Samplers/CSM Shadow Map after SSAO pass
        ctx->RSSetViewports(1, &vp_main);
        ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());
        ctx->VSSetConstantBuffers(0, 3, cbs);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->PSSetConstantBuffers(4, 1, &dl_cb);
        ctx->PSSetSamplers(0, 4, samps);
        ctx->PSSetShaderResources(2, 1, &sh_srv);

        impl_->tc_fx.DrawShade(ctx, fx_scene);

        // 3d. Atmospheric Sky Dome (drawn at far depth z=0.999999 where depth untouched!)
        {
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_sky.Get(), 0);
            ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            ctx->IASetInputLayout(nullptr);
            ctx->VSSetShader(impl_->sky_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->sky_ps.Get(), nullptr, 0);
            ctx->Draw(3, 0);
        }

        // 3d2. Sprint 15: Half-Res Raymarched Fly-Through 3D Volumetric Clouds + Seamless Composite!
        if (frame.flir_mode == 0 && !tc_look) {
            impl_->RenderVolumetricCloudsPass();
        }

        impl_->Stage("shade of effects, sky");
        // 3d3. Sprint 15: Snapshot Opaque+Sky+Clouds HDR & World Depth for Water SSR, WetStorm SSR & TAA!
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        if (impl_->opaque_scene_tex && impl_->hdr_tex) {
            ctx->CopyResource(impl_->opaque_scene_tex.Get(), impl_->hdr_tex.Get());
        }
        if (impl_->opaque_depth_tex && impl_->depth_tex) {
            ctx->CopyResource(impl_->opaque_depth_tex.Get(), impl_->depth_tex.Get());
        }

        // 3d4. Sprint 15: Glossy Wet Storm Puddle SSR (OvercastStorm island/ocean maps only — skip dry Metro/portal maps!)
        if (!horde_mood && frame.weather == WeatherPreset::OvercastStorm && frame.flir_mode == 0 &&
            impl_->water_height > -100.0f) {
            impl_->RenderWetStormSsrPass();
        }
        if (tc_look) impl_->tc_mirror.DrawMirrors(ctx, mirror_scene, impl_->opaque_scene_srv.Get());

        impl_->Stage("mirrors");
        // Restore main HDR RTV + Depth DSV + World CBs/Samplers/CSM Shadow Map for Water & Translucent passes
        ctx->RSSetViewports(1, &vp_main);
        ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());
        ctx->VSSetConstantBuffers(0, 3, cbs);
        ctx->PSSetConstantBuffers(0, 3, cbs);
        ctx->PSSetConstantBuffers(4, 1, &dl_cb);
        ctx->PSSetSamplers(0, 4, samps);
        ctx->PSSetShaderResources(2, 1, &sh_srv);

        // 3e. Animated Fresnel Ocean Water Pass + 14-Step Screen-Space Reflections (SSR) + Cloud Shadows!
        if (impl_->water_vb && impl_->water_ib && impl_->water_index_count > 0) {
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->water_layout.Get());
            ctx->VSSetShader(impl_->water_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->water_ps.Get(), nullptr, 0);

            ID3D11ShaderResourceView* w_srvs[4] = {
                impl_->terrain_height_srv ? impl_->terrain_height_srv.Get() : impl_->white_srv.Get(),
                impl_->opaque_scene_srv ? impl_->opaque_scene_srv.Get() : impl_->white_srv.Get(),
                impl_->shadow_srv.Get(),
                impl_->opaque_depth_srv ? impl_->opaque_depth_srv.Get() : impl_->white_srv.Get()
            };
            ctx->PSSetShaderResources(0, 4, w_srvs);
            ID3D11SamplerState* pt_clamp = impl_->samp_point_clamp.Get();
            ctx->PSSetSamplers(3, 1, &pt_clamp);

            UINT stride = sizeof(WaterVertex), ofs = 0;
            ID3D11Buffer* vb = impl_->water_vb.Get();
            ctx->IASetVertexBuffers(0, 1, &vb, &stride, &ofs);
            ctx->IASetIndexBuffer(impl_->water_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexed(impl_->water_index_count, 0, 0);

            ID3D11ShaderResourceView* null_w_srvs[4] = {nullptr, nullptr, impl_->shadow_srv.Get(), nullptr};
            ctx->PSSetShaderResources(0, 4, null_w_srvs);
        }

        // 3e1. R2.3: Depth-Biased StaticMesh Decal Overlays (MeshDecalPS, Depth-Write OFF, LESS_EQUAL)
        {
            ID3D11SamplerState* lin_wrap = impl_->samp_linear_wrap.Get();
            ctx->PSSetSamplers(3, 1, &lin_wrap);
            ctx->IASetInputLayout(impl_->static_layout.Get());
            ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->mesh_decal_ps.Get(), nullptr, 0);
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);

            if (impl_->static_culled_inst_vb) {
                for (const auto& sd : impl_->static_culled_draws) {
                    impl_->DrawGpuMeshInstanced(impl_->level_meshes[sd.mesh_id], impl_->static_culled_inst_vb.Get(), sd.count, sd.base_inst,
                                                MeshPassMode::DecalOverlay, 0.75f, 0.0f,
                                                false, false, 0.0f, 0.0f, false, UINT32_MAX, 0u, false, sd.lod_idx);
                }
            }
            for (const auto& d : dyn_draws) {
                if (!d.frustum_visible) continue;
                impl_->DrawGpuMeshInstanced(
                    *d.mesh,
                    impl_->dynamic_static_inst_vb.Get(),
                    1,
                    d.inst_index,
                    MeshPassMode::DecalOverlay,
                    d.rough,
                    d.metal,
                    false,
                    d.force_double_sided,
                    0.0f,
                    0.0f,
                    d.suppress_rotor_blur,
                    UINT32_MAX,
                    0u,
                    false,
                    d.lod_idx);
            }
        }

        // 3e2. Translucent StealthHeli Rotor Blur Discs & Vehicle Glass/Canopy Pass (Alpha Blend, Depth Write OFF!)
        {
            ctx->IASetInputLayout(impl_->static_layout.Get());
            ctx->VSSetShader(impl_->static_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);
            ctx->RSSetState(impl_->rs_no_cull.Get());

            if (impl_->static_culled_inst_vb) {
                impl_->tc_statics = tc_look;
                impl_->tc_graphs.Unbind();
                for (const auto& sd : impl_->static_culled_draws) {
                    impl_->DrawGpuMeshInstanced(impl_->level_meshes[sd.mesh_id], impl_->static_culled_inst_vb.Get(), sd.count, sd.base_inst,
                                                MeshPassMode::Translucent, 0.25f, 0.45f,
                                                false, false, 0.0f, 0.0f, false, UINT32_MAX, 0u, false, sd.lod_idx);
                }
                impl_->tc_statics = false;
                if (tc_look) {
                    ctx->PSSetShader(impl_->static_ps.Get(), nullptr, 0);
                    ctx->OMSetBlendState(impl_->bs_alpha.Get(), bf, 0xFFFFFFFF);
                    ctx->RSSetState(impl_->rs_no_cull.Get());
                }
            }
            for (const auto& d : dyn_draws) {
                if (!d.frustum_visible) continue;
                impl_->DrawGpuMeshInstanced(
                    *d.mesh,
                    impl_->dynamic_static_inst_vb.Get(),
                    1,
                    d.inst_index,
                    MeshPassMode::Translucent,
                    d.rough,
                    d.metal,
                    d.force_rotor_blur,
                    d.force_double_sided,
                    d.opaque_flags,
                    d.damage_frac,
                    d.suppress_rotor_blur,
                    d.has_skinning ? d.palette_offset : UINT32_MAX,
                    d.has_skinning ? d.bone_count : 0u,
                    false,
                    d.lod_idx);
            }
            for (const auto& sd : impl_->skinned_draw_items) {
                if (sd.is_1p_overlay) continue;
                impl_->UseTexturesOf(sd.held);
                impl_->DrawGpuMeshInstanced(
                    *sd.mesh,
                    impl_->skinned_draw_inst_vb.Get(),
                    1,
                    sd.inst_index,
                    MeshPassMode::Translucent,
                    sd.rough,
                    sd.metal,
                    false,
                    sd.force_double_sided,
                    0.0f,
                    0.0f,
                    false,
                    sd.palette_offset,
                    sd.bone_count,
                    false);
            }
            impl_->UseTexturesOf(nullptr);
            if (impl_->tp_weapon_total_count > 0u) {
                impl_->DrawTpWeaponBatches(MeshPassMode::Translucent);
            }
        }

        impl_->Stage("glass, signs");
        // 3f. GPU-Instanced Thin Ballistic Tracers & Rockets (Premultiplied Hybrid: Daylight-Readable + HDR Glow!)
        if (tracer_count > 0) {
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_premul.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->tracer_layout.Get());
            ctx->VSSetShader(impl_->tracer_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->tracer_ps.Get(), nullptr, 0);

            ID3D11Buffer* vbs[2] = {impl_->tracer_quad_vb.Get(), impl_->tracer_inst_vb.Get()};
            UINT strides[2] = {sizeof(Vec2), sizeof(TracerInstance)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->quad_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(6, tracer_count, 0, 0, 0);
        }

        // 3g. GPU-Instanced Explosions, Fireballs & Smoke Plumes (Premultiplied Hybrid!)
        if (particle_count > 0) {
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_premul.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->particle_layout.Get());
            ctx->VSSetShader(impl_->particle_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->particle_ps.Get(), nullptr, 0);

            ID3D11Buffer* vbs[2] = {impl_->quad_vb.Get(), impl_->particle_inst_vb.Get()};
            UINT strides[2] = {sizeof(Vec2), sizeof(ParticleInstance)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->quad_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(6, particle_count, 0, 0, 0);
        }

        impl_->tc_fx.DrawParticles(ctx, fx_scene, impl_->opaque_depth_srv.Get());
        impl_->Stage("effects");

        // 3g2. Pulsing HDR Danger Glints on Active Flying 3D Grenades
        impl_->RenderGrenadeGlints(frame);

        // 3g3. Sprint 15: Temporal Anti-Aliasing (TAA) Resolve on World HDR (3x3 YCoCg Clamp, Zero Ghosting!)
        // Runs BEFORE 1P Cockpit/Weapon so temporal history stays pure world radiance with exact world depth!
        if (enable_taa) {
            ID3D11ShaderResourceView* moved = impl_->tc_fx.DrawMotion(ctx, fx_scene, impl_->opaque_depth_srv.Get(), impl_->prev_view_proj);
            impl_->RenderTaaResolvePass(inv_vp_unjittered, reset_taa, moved, impl_->tc_fx.Guest());
            // Restore HDR RTV + Depth DSV + World CBs/Samplers/CSM for 1P Cockpit & Weapon passes
            ctx->RSSetViewports(1, &vp_main);
            ctx->OMSetRenderTargets(1, &rtv, impl_->depth_dsv.Get());
            ctx->VSSetConstantBuffers(0, 3, cbs);
            ctx->PSSetConstantBuffers(0, 3, cbs);
            ctx->PSSetConstantBuffers(4, 1, &dl_cb);
            ctx->PSSetSamplers(0, 4, samps);
            ctx->PSSetShaderResources(2, 1, &sh_srv);
        } else {
            impl_->taa_history_valid = false;
        }

        impl_->Stage("smoothing edges");
        // 3g4. Post-TAA / Pre-1P-Weapon Tactical Laser Beam:
        // depth_dsv still holds world depth (exact wall/soldier occlusion), TAA history is already resolved (zero Halton jitter/YCoCg smearing),
        // and 3h immediately draws opaque 1P weapon/PEQ-15 over the emitter origin while translucent ACOG glass preserves visibility inside the optic.
        if (has_laser_beam_inst) {
            const bool upload_unjittered = (enable_taa && !reset_taa);
            if (upload_unjittered) {
                FrameCBData cb_unjit = frame_cb_data;
                cb_unjit.proj = proj_unjittered;
                cb_unjit.view_proj = vp_unjittered;
                cb_unjit.inv_view_proj = inv_vp_unjittered;
                cb_unjit.inv_proj = InvertMat4(proj_unjittered);
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(ctx->Map(impl_->frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    std::memcpy(m.pData, &cb_unjit, sizeof(cb_unjit));
                    ctx->Unmap(impl_->frame_cb.Get(), 0);
                }
            }
            {
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(ctx->Map(impl_->tracer_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    std::memcpy(m.pData, &laser_beam_inst, sizeof(TracerInstance));
                    ctx->Unmap(impl_->tracer_inst_vb.Get(), 0);
                }
            }
            ctx->RSSetState(impl_->rs_no_cull.Get());
            ctx->OMSetDepthStencilState(impl_->dss_read_only.Get(), 0);
            const float bf[4] = {0, 0, 0, 0};
            ctx->OMSetBlendState(impl_->bs_premul.Get(), bf, 0xFFFFFFFF);
            ctx->IASetInputLayout(impl_->tracer_layout.Get());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(impl_->tracer_vs.Get(), nullptr, 0);
            ctx->PSSetShader(impl_->tracer_ps.Get(), nullptr, 0);
            ctx->VSSetConstantBuffers(0, 3, cbs);
            ctx->PSSetConstantBuffers(0, 3, cbs);

            ID3D11Buffer* vbs[2] = {impl_->tracer_quad_vb.Get(), impl_->tracer_inst_vb.Get()};
            UINT strides[2] = {sizeof(Vec2), sizeof(TracerInstance)};
            UINT offsets[2] = {0, 0};
            ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            ctx->IASetIndexBuffer(impl_->quad_ib.Get(), DXGI_FORMAT_R16_UINT, 0);
            ctx->DrawIndexedInstanced(6, 1, 0, 0, 0);

            if (upload_unjittered) {
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(ctx->Map(impl_->frame_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                    std::memcpy(m.pData, &frame_cb_data, sizeof(frame_cb_data));
                    ctx->Unmap(impl_->frame_cb.Get(), 0);
                }
            }
        }

        // 3h. First-Person 3D Interior Cockpit & 1P Weapon Viewmodel (cleared depth, zero clipping, full HDR lighting!)
        impl_->RenderFirstPersonCockpit(frame, frame_cb_data);
        if (tc_look) ctx->ClearDepthStencilView(impl_->depth_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0); // its post passes find the held weapon by this
        impl_->RenderFirstPersonWeapon(frame_cb_data);
        impl_->RenderSkinned1pOverlays(frame_cb_data);
    }

    impl_->Stage("draw own hands");
    // Store unjittered temporal state for next frame's TAA reprojection & cut detection
    impl_->prev_view_proj = vp_unjittered;
    impl_->prev_camera_pos = frame.camera_pos;
    impl_->prev_camera_fwd = frame.camera_fwd;
    impl_->prev_weather = frame.weather;
    impl_->prev_horde_mood = horde_mood;
    ++impl_->frame_index;

    // ------------------------------------------------------------------------
    // 4. HDR Bloom Downsample + 2-Pass Separable Blur + Volumetric Sun God-Rays + FLIR/TV/ACES + CAS Composite
    // ------------------------------------------------------------------------
    if (tc_look) {
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ComPtr<ID3D11Resource> bb;
        impl_->backbuffer_rtv->GetResource(&bb);
        impl_->tc.RunPost(ctx, { impl_->hdr_srv.Get(), impl_->opaque_depth_srv.Get(), impl_->depth_srv.Get(), bb.Get() }, impl_->width, impl_->height);
        // What the 2D pass expects
        ID3D11RenderTargetView* bb_rtv = impl_->backbuffer_rtv.Get();
        ctx->OMSetRenderTargets(1, &bb_rtv, nullptr);
        const D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &fvp);
    } else {
        // Project sun direction onto screen UV space using unjittered VP for rock-steady God-Rays!
        const Vec3 sun_world = frame.camera_pos + eff_sun_dir * 2000.0f;
        const float sx = sun_world.x * vp_unjittered.m[0][0] + sun_world.y * vp_unjittered.m[1][0] + sun_world.z * vp_unjittered.m[2][0] + vp_unjittered.m[3][0];
        const float sy = sun_world.x * vp_unjittered.m[0][1] + sun_world.y * vp_unjittered.m[1][1] + sun_world.z * vp_unjittered.m[2][1] + vp_unjittered.m[3][1];
        const float sw = sun_world.x * vp_unjittered.m[0][3] + sun_world.y * vp_unjittered.m[1][3] + sun_world.z * vp_unjittered.m[2][3] + vp_unjittered.m[3][3];
        const float sun_dot = dot(normalize(frame.camera_fwd, {0.0f, 0.0f, 1.0f}), eff_sun_dir);
        float sun_uv_x = 0.5f;
        float sun_uv_y = 0.5f;
        float sun_vis = 0.0f;
        if (sw > 1e-4f && sun_dot > 0.05f) {
            sun_uv_x = (sx / sw) * 0.5f + 0.5f;
            sun_uv_y = -(sy / sw) * 0.5f + 0.5f;
            const float edge_dist = std::max(std::abs(sun_uv_x - 0.5f), std::abs(sun_uv_y - 0.5f));
            const float edge_fade = 1.0f - clamp_val((edge_dist - 0.45f) / 0.90f, 0.0f, 1.0f);
            sun_vis = clamp_val((sun_dot - 0.05f) / 0.45f, 0.0f, 1.0f) * edge_fade;
        }
        const Vec4 sun_screen_pos = {sun_uv_x, sun_uv_y, sun_vis, eff_shaft_strength};
        const Vec4 sun_shaft_col = {
            std::pow(std::max(0.0f, eff_sun_color.x), 2.2f),
            std::pow(std::max(0.0f, eff_sun_color.y), 2.2f),
            std::pow(std::max(0.0f, eff_sun_color.z), 2.2f),
            frame.time_sec
        };
        const bool sensor_mode = (frame.flir_mode > 0) || frame.tv_missile_cam;
        const bool ads_active = frame.hud.ads_active && !frame.hud.free_cam && (frame.hud.in_vehicle_idx < 0);
        const float heat_haze = sensor_mode ? 0.0f : clamp_val(frame.heat_haze_strength, 0.0f, 1.0f);
        const Vec4 sensor_params = {
            static_cast<float>(frame.flir_mode),
            frame.tv_missile_cam ? 1.0f : 0.0f,
            static_cast<float>(impl_->height),
            heat_haze
        };
        const bool injury_active =
            (frame.screen == AppScreen::Playing || frame.screen == AppScreen::DeathCam) &&
            !frame.hud.free_cam;
        const Vec4 injury_params = {
            injury_active ? clamp_val(frame.hud.injury_pink_amount, 0.0f, 1.0f) : 0.0f,
            injury_active ? clamp_val(frame.hud.injury_grey_desat, 0.0f, 1.0f) : 0.0f,
            frame.hud.player_alive ? 1.0f : 0.0f,
            ads_active ? 1.0f : 0.0f
        };
        const Vec4 shockwave_params = {
            clamp_val(frame.shockwave_screen_uv.x, 0.0f, 1.0f),
            clamp_val(frame.shockwave_screen_uv.y, 0.0f, 1.0f),
            clamp_val(frame.shockwave_radius, 0.0f, 1.8f),
            sensor_mode ? 0.0f : clamp_val(frame.shockwave_intensity, 0.0f, 1.0f)
        };
        const bool allow_anamorphic =
            !sensor_mode && !ads_active && !horde_mood &&
            (frame.weather == WeatherPreset::TropicalNoon || frame.weather == WeatherPreset::GoldenSunset) &&
            (sw > 1e-4f) && (sun_dot > 0.85f);
        float anamorphic_strength = 0.0f;
        if (allow_anamorphic) {
            const float edge_dist = std::max(std::abs(sun_uv_x - 0.5f), std::abs(sun_uv_y - 0.5f));
            const float edge_fade = 1.0f - clamp_val((edge_dist - 0.35f) / 0.45f, 0.0f, 1.0f);
            const float align = clamp_val((sun_dot - 0.85f) / 0.135f, 0.0f, 1.0f);
            const float sun_preset = (frame.weather == WeatherPreset::GoldenSunset) ? 0.35f : 0.72f;
            anamorphic_strength = align * align * edge_fade * sun_preset;
        }
        float golden_warmth = 0.0f;
        if (!horde_mood) {
            if (frame.weather == WeatherPreset::GoldenSunset) {
                golden_warmth = 0.38f;
            } else if (frame.weather == WeatherPreset::TropicalNoon) {
                golden_warmth = 0.06f; // Crisp TC daylight steel-cyan shadow split-tone!
            }
        }
        const float aspect_ratio = static_cast<float>(impl_->width) / static_cast<float>(std::max(1u, impl_->height));
        const float supp_amt = injury_active ? clamp_val(frame.hud.suppression, 0.0f, 1.0f) : 0.0f;
        const Vec4 cinema_params = {anamorphic_strength, golden_warmth, aspect_ratio, supp_amt};

        auto set_post_cb = [&](float tx, float ty, float thresh, float b_int, float exp, float vig, float dx, float dy) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(impl_->post_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                PostCBData pcb{
                    {tx, ty, thresh, b_int},
                    {exp, vig, dx, dy},
                    sun_screen_pos,
                    sun_shaft_col,
                    sensor_params,
                    injury_params,
                    shockwave_params,
                    cinema_params,
                    frame.sensor_colors,
                    {BrightnessExponent(impl_->picture.brightness), 0.0f, 0.0f, 0.0f}
                };
                std::memcpy(m.pData, &pcb, sizeof(pcb));
                ctx->Unmap(impl_->post_cb.Get(), 0);
            }
        };

        ctx->RSSetState(impl_->rs_no_cull.Get());
        ctx->OMSetDepthStencilState(impl_->dss_disabled.Get(), 0);
        ctx->OMSetBlendState(impl_->bs_opaque.Get(), nullptr, 0xFFFFFFFF);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(impl_->fullscreen_vs.Get(), nullptr, 0);
        ID3D11Buffer* pcb_ptr = impl_->post_cb.Get();
        ctx->PSSetConstantBuffers(0, 1, &pcb_ptr);
        ID3D11SamplerState* lin = impl_->samp_linear_clamp.Get();
        ctx->PSSetSamplers(0, 1, &lin);

        // 4a. Bright-pass extract into bloom[0]
        D3D11_VIEWPORT bvp{0.0f, 0.0f, static_cast<float>(impl_->bloom_w), static_cast<float>(impl_->bloom_h), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &bvp);
        ID3D11RenderTargetView* b0_rtv = impl_->bloom_rtv[0].Get();
        ctx->OMSetRenderTargets(1, &b0_rtv, nullptr);
        ID3D11ShaderResourceView* h_srv = impl_->hdr_srv.Get();
        ctx->PSSetShaderResources(0, 1, &h_srv);
        ctx->PSSetShader(impl_->bloom_extract_ps.Get(), nullptr, 0);
        set_post_cb(1.0f / impl_->width, 1.0f / impl_->height, bloom_thresh, bloom_int, exposure_val, vignette_val, 0, 0);
        ctx->Draw(3, 0);

        // 4b. Two ping-pong separable Gaussian blur iterations (wide cinematic glow)
        const float btx = 1.0f / static_cast<float>(impl_->bloom_w);
        const float bty = 1.0f / static_cast<float>(impl_->bloom_h);
        ctx->PSSetShader(impl_->bloom_blur_ps.Get(), nullptr, 0);

        for (int pass = 0; pass < 2; ++pass) {
            const float spread = (pass == 0) ? 1.0f : 2.2f;
            // Horizontal: bloom[0] -> bloom[1]
            ctx->PSSetShaderResources(0, 1, null_srvs);
            ID3D11RenderTargetView* b1_rtv = impl_->bloom_rtv[1].Get();
            ctx->OMSetRenderTargets(1, &b1_rtv, nullptr);
            ID3D11ShaderResourceView* b0_srv = impl_->bloom_srv[0].Get();
            ctx->PSSetShaderResources(0, 1, &b0_srv);
            set_post_cb(btx * spread, bty * spread, bloom_thresh, bloom_int, exposure_val, vignette_val, 1.0f, 0.0f);
            ctx->Draw(3, 0);

            // Vertical: bloom[1] -> bloom[0]
            ctx->PSSetShaderResources(0, 1, null_srvs);
            ctx->OMSetRenderTargets(1, &b0_rtv, nullptr);
            ID3D11ShaderResourceView* b1_srv = impl_->bloom_srv[1].Get();
            ctx->PSSetShaderResources(0, 1, &b1_srv);
            set_post_cb(btx * spread, bty * spread, bloom_thresh, bloom_int, exposure_val, vignette_val, 0.0f, 1.0f);
            ctx->Draw(3, 0);
        }

        // 4c. Final ACES Filmic Tonemap + Vignette -> Backbuffer
        ctx->PSSetShaderResources(0, 2, null_srvs);
        D3D11_VIEWPORT fvp{0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &fvp);
        ID3D11RenderTargetView* bb_rtv = impl_->backbuffer_rtv.Get();
        ctx->OMSetRenderTargets(1, &bb_rtv, nullptr);
        ID3D11ShaderResourceView* comp_srvs[2] = {impl_->hdr_srv.Get(), impl_->bloom_srv[0].Get()};
        ctx->PSSetShaderResources(0, 2, comp_srvs);
        ctx->PSSetShader(impl_->composite_ps.Get(), nullptr, 0);
        set_post_cb(1.0f / impl_->width, 1.0f / impl_->height, bloom_thresh, bloom_int, exposure_val, vignette_val, 0, 0);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 2, null_srvs);
    }

    // ------------------------------------------------------------------------
    // 5. Crisp 2D Tactical HUD & Live 4,000-Dot Minimap Pass
    // ------------------------------------------------------------------------
    impl_->Stage("post");
    impl_->hud_renderer.Render(ctx, impl_->width, impl_->height, frame);

    // ------------------------------------------------------------------------
    // 6. Snapshot Backbuffer to GPU Copy (for reliable Flip-Discard Screenshots) + Present
    // ------------------------------------------------------------------------
    if (impl_->last_frame_tex) {
        ComPtr<ID3D11Texture2D> bb;
        if (SUCCEEDED(impl_->swapchain->GetBuffer(0, IID_PPV_ARGS(&bb)))) {
            ctx->CopyResource(impl_->last_frame_tex.Get(), bb.Get());
            impl_->has_presented_frame = true;
        }
    }

    impl_->Stage("display, copy");
    impl_->EndGpuTimer();
    const auto before_present = std::chrono::steady_clock::now();
    impl_->Present();
    cur_perf.waited_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - before_present).count();
    StageClock::Mark("present");
    cur_perf.gpu_ms = impl_->gpu_ms;
    if (tc_look) {
        cur_perf.exposure = impl_->tc.look.constants.on.z;
        cur_perf.mean_light = impl_->tc.look.MeasuredLuminance();
    }
    cur_perf.cpu_render_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - cpu_render_start).count();
    impl_->perf_stats = cur_perf;
}

bool Dx11Renderer::CaptureScreenshotBmp(const std::string& path) {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0, pitch = 0;
    if (!impl_->ReadbackLastFrame(rgba, w, h, pitch)) return false;

    const uint32_t row_stride = (w * 3 + 3u) & ~3u;
    const uint32_t img_size = row_stride * h;

    BITMAPFILEHEADER bfh{};
    bfh.bfType = 0x4D42; // 'BM'
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + img_size;

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = static_cast<LONG>(w);
    bih.biHeight = static_cast<LONG>(h); // Bottom-up standard 24-bit BMP
    bih.biPlanes = 1;
    bih.biBitCount = 24;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = img_size;

    std::vector<uint8_t> bgr_row(row_stride, 0);
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
    ofs.write(reinterpret_cast<const char*>(&bih), sizeof(bih));

    for (int y = static_cast<int>(h) - 1; y >= 0; --y) {
        const uint8_t* src = rgba.data() + static_cast<size_t>(y) * pitch;
        for (uint32_t x = 0; x < w; ++x) {
            bgr_row[x * 3 + 0] = src[x * 4 + 2]; // B
            bgr_row[x * 3 + 1] = src[x * 4 + 1]; // G
            bgr_row[x * 3 + 2] = src[x * 4 + 0]; // R
        }
        ofs.write(reinterpret_cast<const char*>(bgr_row.data()), static_cast<std::streamsize>(row_stride));
    }
    return ofs.good();
}

bool Dx11Renderer::CaptureScreenshotPng(const std::string& path) {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0, pitch = 0;
    if (!impl_->ReadbackLastFrame(rgba, w, h, pitch)) return false;
    return WriteRgbPngFile(path, w, h, rgba.data(), pitch);
}

SkinningRuntimeStats Dx11Renderer::GetSkinningRuntimeStats() const {
    if (!impl_) return {};
    SkinningRuntimeStats s = impl_->skin_stats;
    impl_->palette_facts.AddTo(s);
    return s;
}

RenderPerfStats Dx11Renderer::GetRenderPerfStats() const {
    return impl_ ? impl_->perf_stats : RenderPerfStats{};
}

float Dx11Renderer::MaterialsReady() const { return impl_ ? impl_->tc_graphs.Ready() : 1.0f; }

void Dx11Renderer::Shutdown() {
    if (!impl_) return;
    HeldModelUploads::Get().Clear(impl_.get());
    impl_->hud_renderer.Shutdown();
    if (impl_->ctx) {
        impl_->ctx->ClearState();
        impl_->ctx->Flush();
    }
    impl_ = std::make_unique<Impl>();
}

} // namespace turncoat::render
