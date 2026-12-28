#include "../carried_draws.h"
#include "../person_parts.h"
#include "../../assets/tc_turncoat_loader.h"
#include "../../core/refilled.h"
#include "../../core/stage_clock.h"
#include "../../core/tc_held_model.h"
#include "../../core/load_clock.h"
#include "../../core/load_progress.h"
#include "../../core/user_paths.h"
#include "../../core/engine_interfaces.h"
#include "../hud_font.h"
#include "../hud_renderer.h"
#include "../last_places.h"
#include "../side_job.h"
#include "../palette_slices.h"
#include "../picture_quality.h"
#include "../soldier_mesh_gen.h"
#include "dx12_tc_hlsl.h"
#include "../tc_gun_hlsl.h"
#include "../tc_people_hlsl.h"
#include "dx12_tc_look.h"
#include "dx12_tc_graphs.h"
#include "dx12_tc_ground.h"
#include "../../core/tc_graph_data.h"
#include "dx12_tc_fx.h"
#include "dx12_context.h"
#include "dx12_descriptors.h"
#include "dx12_hlsl_sm66.h"
#include "dx12_hud_texture.h"
#include "dx12_level_upload.h"
#include "dx12_raytracing.h"
#include "dx12_resources.h"
#include "dx12_shaders.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace turncoat::render {

using namespace dx12;

namespace {

constexpr uint32_t kTerrainGridN = 513u; // R1.3/R2.5: minimum 513x513 terrain mesh (up to 1025x1025)
constexpr uint32_t kMinTerrainGridN = kTerrainGridN;
constexpr uint32_t kMaxTerrainGridN = 1025u;
constexpr uint32_t kMaxGpuObjects = 16384u;
constexpr uint32_t kMaxGpuSoldiers = 12000u;
constexpr uint32_t kMaxDustVolumes = 24u;
constexpr uint32_t kMaxVfxVertices = 131072u;
constexpr uint32_t kMaxBonePalettes = 65536u;

constexpr float kHalton23[8][2] = {
    { 0.500000f, 0.333333f },
    { 0.250000f, 0.666667f },
    { 0.750000f, 0.111111f },
    { 0.125000f, 0.444444f },
    { 0.625000f, 0.777778f },
    { 0.375000f, 0.222222f },
    { 0.875000f, 0.555556f },
    { 0.062500f, 0.888889f },
};

struct alignas(16) FrameCBData {
    Mat4 view;
    Mat4 proj;
    Mat4 view_proj;
    Mat4 inv_view_proj;
    Mat4 prev_view_proj;
    Mat4 inv_proj;
    Mat4 view_proj_unjittered;
    Mat4 inv_view_proj_unjittered;
    Mat4 prev_view_proj_unjittered;

    Vec4 cam_pos_time;
    Vec4 cam_fwd_water;
    Vec4 sun_dir_intensity;
    Vec4 sun_color;
    Vec4 sky_top;
    Vec4 sky_horizon;
    Vec4 fog_color_start;
    Vec4 fog_params;
    Vec4 screen_size;
    Vec4 ambient_weather;
    Vec4 thermal_params;
    Vec4 cloud_params;
    Vec4 cloud_style;
    Vec4 injury_params;
    Vec4 cinema_params;
    Vec4 fx_params;
    Vec4 jitter_params; // xy = cur_jitter_uv, zw = prev_jitter_uv

    uint32_t bindless_a[4]; // albedo, normal, emissive, depth
    uint32_t bindless_b[4]; // rt_raw_srv, rt_raw_uav, rt_denoise_srv, rt_denoise_uav
    uint32_t bindless_c[4]; // rt_hist_srv, rt_refl_srv, rt_refl_uav, hdr_srv
    uint32_t bindless_d[4]; // hdr_uav, taa_hist_srv, taa_out_uav, ldr_uav
    uint32_t bindless_e[4]; // terrain_height_srv, terrain_color_srv, soldier_buf_srv, dust_buf_srv
    uint32_t bindless_f[4]; // terrain_detail_srv, rt_mat_lut_srv, gbuf_velocity_srv, prev_soldier_srv
    uint32_t bindless_g[4]; // x = rt_mat_lut_count, yzw = reserved
    std::array<Vec4, 8> sensor_colors;
    Vec4 options;
};

struct alignas(16) DynamicLightsCBData {
    Vec4 pos_rad[32];
    Vec4 col_int[32];
    uint32_t light_count = 0;
    uint32_t dust_count = 0;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
};

struct DrawPushData {
    uint32_t p0 = 0, p1 = 0, p2 = 0, p3 = 0;
    Vec4 f0{};
    Vec4 f1{};
    Vec4 f2{};
};
static_assert(sizeof(DrawPushData) == 64, "DrawPushData must be 16 DWORDs");

struct alignas(16) GpuObjectDraw {
    Mat4 world;
    Mat4 prev_world;
    Vec4 color_tint;
    Vec4 mat_params;
    uint32_t tex_indices[4];
    uint32_t skin_data[4] = { UINT32_MAX, UINT32_MAX, 0u, 0u }; // x=pal_ofs, y=prev_pal_ofs, z=bone_cnt, w=flags
};
static_assert(sizeof(GpuObjectDraw) == 192, "GpuObjectDraw must be 192 bytes");

struct alignas(16) SoldierSkinMetaGpu {
    uint32_t palette_offset = UINT32_MAX;
    uint32_t prev_palette_offset = UINT32_MAX;
    uint32_t bone_count = 0u;
    uint32_t flags = 0u;
};
static_assert(sizeof(SoldierSkinMetaGpu) == 16, "SoldierSkinMetaGpu must be 16 bytes");

struct alignas(16) RtMaterialLutEntry {
    Vec4 albedo_rough;   // rgb = linear average albedo, a = roughness
    Vec4 emissive_flags; // rgb = emissive radiance, a = metallic
};
static_assert(sizeof(RtMaterialLutEntry) == 32, "RtMaterialLutEntry must be 32 bytes");

struct alignas(16) DustVolumeGpu {
    Vec4 pos_radius;
    Vec4 col_alpha;
};

struct TerrainVertex {
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
};

struct WaterVertex {
    Vec3 pos;
    Vec2 uv;
};

struct VfxVertex {
    Vec3 pos;
    Vec2 uv;
    Vec4 color;
    float emis;
};

struct GpuSubMesh {
    uint32_t index_offset = 0;
    uint32_t index_count = 0;
    uint32_t albedo_srv = 0;
    uint32_t detail_srv = 0;
    uint32_t detail_normal_srv = 0;
    uint32_t specular_srv = 0;
    uint32_t mask_srv = 0;
    Vec4 base_color{ 1.0f, 1.0f, 1.0f, 1.0f };
    float roughness = 0.72f;
    float metallic = 0.05f;
    float alpha_cutoff = 0.0f;
    float roughness_scale = 1.0f;
    float metallic_scale = 0.0f;
    float camo_tile_factor = 0.0f;
    MaterialClass material_class = MaterialClass::Default;
    bool double_sided = false;
    bool is_foliage = false;
    bool is_optic_glass = false;
    bool alpha_blend = false;
    bool alpha_test = false;
    bool is_rotor_blur = false;
    bool is_decal_overlay = false;
    bool cutout_uses_detail_alpha = false;
    bool normal_is_bc5 = false;
    bool normal_is_object_space = false;
    bool normal_uses_uv1 = false;
    bool spec_is_bc4 = false;
    float glow = 0.0f;
    int32_t graph = -1; // material of a TC level (TcGraphData)
    int32_t paint = -1; // row in ...
    uint32_t paint_table = 0u; // ... HeldGpu::paints
    int32_t wear = -1;  // PeopleGpu::paints
};

struct GpuMeshLod {
    Dx12Buffer vb;
    Dx12Buffer skin_vb;
    Dx12Buffer graph_vb; // GraphVertexData
    Dx12Buffer ib;
    std::vector<GpuSubMesh> submeshes;
    bool has_skinning = false;
    bool has_translucent = false;

    bool valid() const { return vb.valid() && ib.valid() && !submeshes.empty(); }

    void Release(Dx12DescriptorManager& descs) {
        vb.Release(descs);
        skin_vb.Release(descs);
        graph_vb.Release(descs);
        ib.Release(descs);
        submeshes.clear();
        has_skinning = false;
        has_translucent = false;
    }
};

struct GpuMesh {
    Dx12Buffer vb;
    Dx12Buffer skin_vb;
    Dx12Buffer graph_vb; // GraphVertexData
    Dx12Buffer ib;
    std::vector<GpuSubMesh> submeshes;
    std::array<GpuMeshLod, 3> extra_lods{}; // LOD1, LOD2, LOD3
    uint32_t lod_count = 1u;
    std::vector<RtGeometryRange> rt_geometries;
    AABB bounds{};
    uint32_t blas_index = UINT32_MAX;
    uint32_t rt_lut_base = 0u;
    uint32_t bone_count = 0u;
    uint32_t nonzero_skin_vertex_count = 0u;
    bool has_skinning = false;
    bool needs_palette_mirror_x = false;
    bool has_skin_post_xform = false;
    Mat4 skin_post_xform = Mat4::identity();
    Mat4 skin_inv_post_xform = Mat4::identity();
    bool is_foliage = false;
    bool sways = false; // LoadedMesh::sways
    bool clamp_lod0 = false;
    bool has_translucent = false;
    uint32_t rt_bounce_class = 1u; // 0=sand, 1=sandstone/bldg, 2=metal/vehicle, 3=foliage
    bool valid() const { return vb.valid() && ib.valid() && !submeshes.empty(); }

    uint32_t MaxLodIndex() const {
        uint32_t m = 0u;
        for (uint32_t i = 0u; i < 3u; ++i) {
            if (extra_lods[i].valid()) m = i + 1u;
        }
        return m;
    }

    void GetLodViews(
        uint32_t lod_idx,
        const Dx12Buffer*& out_vb,
        const Dx12Buffer*& out_skin_vb,
        const Dx12Buffer*& out_ib,
        const std::vector<GpuSubMesh>*& out_submeshes,
        bool& out_has_skinning,
        bool& out_has_translucent) const
    {
        if (lod_idx > 0u && lod_idx <= 3u && extra_lods[lod_idx - 1u].valid()) {
            const auto& l = extra_lods[lod_idx - 1u];
            out_vb = &l.vb;
            out_skin_vb = l.skin_vb.valid() ? &l.skin_vb : &skin_vb;
            out_ib = &l.ib;
            out_submeshes = &l.submeshes;
            out_has_skinning = l.has_skinning;
            out_has_translucent = l.has_translucent;
            return;
        }
        out_vb = &vb;
        out_skin_vb = &skin_vb;
        out_ib = &ib;
        out_submeshes = &submeshes;
        out_has_skinning = has_skinning;
        out_has_translucent = has_translucent;
    }

    const Dx12Buffer& GraphVertices(uint32_t lod_idx) const {
        return lod_idx > 0u && lod_idx <= 3u && extra_lods[lod_idx - 1u].valid() ? extra_lods[lod_idx - 1u].graph_vb : graph_vb;
    }

    void Release(Dx12DescriptorManager& descs) {
        vb.Release(descs);
        skin_vb.Release(descs);
        graph_vb.Release(descs);
        ib.Release(descs);
        submeshes.clear();
        for (auto& l : extra_lods) l.Release(descs);
        lod_count = 1u;
        rt_geometries.clear();
        bounds = AABB{};
        blas_index = UINT32_MAX;
        rt_lut_base = 0u;
        bone_count = 0u;
        nonzero_skin_vertex_count = 0u;
        has_skinning = false;
        needs_palette_mirror_x = false;
        has_skin_post_xform = false;
        skin_post_xform = Mat4::identity();
        skin_inv_post_xform = Mat4::identity();
        has_translucent = false;
    }
};

struct StaticPlacementGpu {
    uint32_t mesh_idx = 0;
    Mat4 world = Mat4::identity();
    Vec3 pos{};
    float scale_max = 1.0f;
    bool is_foliage = false;
    bool is_building = false;
    bool default_hidden = false;
    int32_t destructible_idx = -1;
    float sunk = 0.0f; // m, how far a falling building had sunk in the last picture
    AABB box;          // of the mesh, where it stands
    int32_t mover = -1; // index into movers.objects
};

// TC maps: indices of an object's mesh together with the piece each vertex belongs to, for the ray tracing shape of an
// object that has lost some of them
struct PieceMesh {
    std::vector<uint32_t> indices;
    std::vector<uint8_t> piece;
};

struct PartialBlas {
    ComPtr<ID3D12Resource> buffer;
    D3D12_GPU_VIRTUAL_ADDRESS va = 0;
    uint32_t last_used = 0u; // frame
};

struct LingeringDust {
    Vec3 pos{};
    float radius = 12.0f;
    Vec3 color{ 0.52f, 0.46f, 0.38f };
    float age = 0.0f;
    float max_life = 14.0f;
    float peak_density = 0.65f;
};

struct WeatherVisuals {
    Vec3 sun_dir;
    Vec3 sun_color;
    float sun_intensity;
    Vec3 sky_top;
    Vec3 sky_horizon;
    Vec3 fog_color;
    float fog_start;
    float fog_end;
    Vec3 ambient_col;
    float ambient_weight;
    float exposure;
    float cloud_cov;
    float cloud_dens;
    Vec3 cloud_tint;
    float golden_warmth;
    float bloom_int;
};

WeatherVisuals get_weather_visuals(WeatherPreset preset) {
    WeatherVisuals w{};
    switch (preset) {
        case WeatherPreset::GoldenSunset:
            w.sun_dir = normalize(Vec3{ 0.82f, 0.21f, -0.53f });
            w.sun_color = { 1.00f, 0.48f, 0.16f };
            w.sun_intensity = 4.2f;
            w.sky_top = { 0.06f, 0.10f, 0.24f };
            w.sky_horizon = { 0.86f, 0.34f, 0.14f };
            w.fog_color = { 0.64f, 0.30f, 0.15f };
            w.fog_start = 180.0f;
            w.fog_end = 1550.0f;
            w.ambient_col = { 0.28f, 0.16f, 0.12f };
            w.ambient_weight = 0.35f;
            w.exposure = 1.04f;
            w.cloud_cov = 0.52f;
            w.cloud_dens = 0.85f;
            w.cloud_tint = { 1.00f, 0.72f, 0.48f };
            w.golden_warmth = 0.95f;
            w.bloom_int = 0.24f;
            break;
        case WeatherPreset::OvercastStorm:
            w.sun_dir = normalize(Vec3{ 0.35f, 0.58f, -0.73f });
            w.sun_color = { 0.72f, 0.80f, 0.90f };
            w.sun_intensity = 1.85f;
            w.sky_top = { 0.16f, 0.21f, 0.27f };
            w.sky_horizon = { 0.36f, 0.42f, 0.48f };
            w.fog_color = { 0.32f, 0.38f, 0.44f };
            w.fog_start = 75.0f;
            w.fog_end = 780.0f;
            w.ambient_col = { 0.26f, 0.31f, 0.37f };
            w.ambient_weight = 0.50f;
            w.exposure = 1.08f;
            w.cloud_cov = 0.84f;
            w.cloud_dens = 1.25f;
            w.cloud_tint = { 0.68f, 0.74f, 0.82f };
            w.golden_warmth = 0.0f;
            w.bloom_int = 0.16f;
            break;
        case WeatherPreset::NightNvgOps:
            w.sun_dir = normalize(Vec3{ -0.42f, 0.56f, 0.71f });
            w.sun_color = { 0.32f, 0.46f, 0.72f };
            w.sun_intensity = 0.55f;
            w.sky_top = { 0.012f, 0.020f, 0.042f };
            w.sky_horizon = { 0.035f, 0.055f, 0.095f };
            w.fog_color = { 0.028f, 0.044f, 0.075f };
            w.fog_start = 60.0f;
            w.fog_end = 680.0f;
            w.ambient_col = { 0.04f, 0.06f, 0.10f };
            w.ambient_weight = 0.45f;
            w.exposure = 1.32f;
            w.cloud_cov = 0.45f;
            w.cloud_dens = 0.70f;
            w.cloud_tint = { 0.22f, 0.30f, 0.45f };
            w.golden_warmth = 0.0f;
            w.bloom_int = 0.32f;
            break;
        case WeatherPreset::TropicalNoon:
        default:
            w.sun_dir = normalize(Vec3{ 0.56f, 0.68f, 0.47f });
            w.sun_color = { 1.00f, 0.95f, 0.86f };
            w.sun_intensity = 4.5f;
            w.sky_top = { 0.06f, 0.22f, 0.60f };
            w.sky_horizon = { 0.44f, 0.68f, 0.90f };
            w.fog_color = { 0.42f, 0.62f, 0.84f };
            w.fog_start = 240.0f;
            w.fog_end = 1950.0f;
            w.ambient_col = { 0.22f, 0.30f, 0.42f };
            w.ambient_weight = 0.22f;
            w.exposure = 0.96f;
            w.cloud_cov = 0.40f;
            w.cloud_dens = 0.82f;
            w.cloud_tint = { 0.98f, 0.99f, 1.00f };
            w.golden_warmth = 0.0f;
            w.bloom_int = 0.18f;
            break;
    }
    return w;
}

bool name_contains_ci(const std::string& hay, const char* needle) {
    if (!needle || !*needle) return false;
    const size_t nlen = std::strlen(needle);
    if (hay.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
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

void ProbeTextureAlphaAndAvgColor(const TextureData& td, bool& out_has_alpha, Vec3& out_avg_linear, bool& out_avg_valid) {
    out_has_alpha = false;
    out_avg_linear = { 0.5f, 0.5f, 0.5f };
    out_avg_valid = false;
    if (!td.valid()) return;

    const size_t mip0_off = !td.mips.empty() ? static_cast<size_t>(td.mips[0].data_offset) : 0u;
    const size_t mip0_avail = (mip0_off < td.data.size()) ? (td.data.size() - mip0_off) : 0u;
    const uint8_t* mip0 = mip0_avail > 0u ? (td.data.data() + mip0_off) : nullptr;

    auto srgb_to_lin = [](float c) -> float {
        return std::pow(clamp_val(c, 0.001f, 1.0f), 2.2f);
    };
    auto unpack_565 = [](uint16_t c) -> Vec3 {
        return {
            static_cast<float>((c >> 11) & 0x1Fu) / 31.0f,
            static_cast<float>((c >> 5) & 0x3Fu) / 63.0f,
            static_cast<float>(c & 0x1Fu) / 31.0f
        };
    };

    // 1. Probe mip 0 for alpha mask / transparency (R2.3 cutout detection for wirefence_24m etc.)
    if (mip0) {
        if (td.format == TextureFormat::RGBA8 || td.format == TextureFormat::RGBA8_SRGB || td.format == TextureFormat::BGRA8) {
            const size_t px_cnt = std::min<size_t>(static_cast<size_t>(td.width) * td.height, mip0_avail / 4u);
            const size_t step = std::max<size_t>(1u, px_cnt / 4096u);
            for (size_t i = 0; i < px_cnt; i += step) {
                if (mip0[i * 4u + 3u] < 250u) { out_has_alpha = true; break; }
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
                        if (((bits >> (k * 2u)) & 3u) == 3u) { out_has_alpha = true; break; }
                    }
                    if (out_has_alpha) break;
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
                    if ((blk[b] & 0x0Fu) < 0x0Fu || ((blk[b] >> 4) & 0x0Fu) < 0x0Fu) {
                        out_has_alpha = true;
                        break;
                    }
                }
                if (out_has_alpha) break;
            }
        } else if (td.format == TextureFormat::BC3) {
            const size_t bx = std::max<size_t>(1u, (td.width + 3u) / 4u);
            const size_t by = std::max<size_t>(1u, (td.height + 3u) / 4u);
            const size_t blk_cnt = std::min<size_t>(bx * by, mip0_avail / 16u);
            const size_t step = std::max<size_t>(1u, blk_cnt / 2048u);
            for (size_t i = 0; i < blk_cnt; i += step) {
                const uint8_t* blk = mip0 + i * 16u;
                if (blk[0] < 250u || blk[1] < 250u) { out_has_alpha = true; break; }
            }
        }
    }

    // 2. Sample average linear albedo for DXR 1-bounce GI LUT (prefer tail mip if available)
    size_t sample_off = mip0_off;
    uint32_t sw = td.width;
    uint32_t sh = td.height;
    if (!td.mips.empty()) {
        for (size_t mi = td.mips.size(); mi > 0u; --mi) {
            const auto& m = td.mips[mi - 1u];
            if (m.data_offset < td.data.size() && m.width > 0u && m.height > 0u) {
                sample_off = static_cast<size_t>(m.data_offset);
                sw = m.width;
                sh = m.height;
                break;
            }
        }
    }
    const size_t savail = (sample_off < td.data.size()) ? (td.data.size() - sample_off) : 0u;
    const uint8_t* sptr = savail > 0u ? (td.data.data() + sample_off) : nullptr;
    if (!sptr) return;

    if (td.format == TextureFormat::RGBA8 || td.format == TextureFormat::RGBA8_SRGB || td.format == TextureFormat::BGRA8) {
        const bool is_bgra = (td.format == TextureFormat::BGRA8);
        const size_t px_cnt = std::min<size_t>(static_cast<size_t>(sw) * sh, savail / 4u);
        const size_t step = std::max<size_t>(1u, px_cnt / 256u);
        double sr = 0.0, sg = 0.0, sb = 0.0;
        uint32_t n = 0u;
        for (size_t i = 0; i < px_cnt; i += step) {
            const float c0 = static_cast<float>(sptr[i * 4u + 0u]) / 255.0f;
            const float c1 = static_cast<float>(sptr[i * 4u + 1u]) / 255.0f;
            const float c2 = static_cast<float>(sptr[i * 4u + 2u]) / 255.0f;
            sr += srgb_to_lin(is_bgra ? c2 : c0);
            sg += srgb_to_lin(c1);
            sb += srgb_to_lin(is_bgra ? c0 : c2);
            ++n;
        }
        if (n > 0u) {
            out_avg_linear = { static_cast<float>(sr / n), static_cast<float>(sg / n), static_cast<float>(sb / n) };
            out_avg_valid = true;
        }
    } else if (td.format == TextureFormat::BC1 || td.format == TextureFormat::BC2 || td.format == TextureFormat::BC3) {
        const size_t blk_bytes = (td.format == TextureFormat::BC1) ? 8u : 16u;
        const size_t col_off = (td.format == TextureFormat::BC1) ? 0u : 8u;
        const size_t bx = std::max<size_t>(1u, (sw + 3u) / 4u);
        const size_t by = std::max<size_t>(1u, (sh + 3u) / 4u);
        const size_t blk_cnt = std::min<size_t>(bx * by, savail / blk_bytes);
        const size_t step = std::max<size_t>(1u, blk_cnt / 128u);
        double sr = 0.0, sg = 0.0, sb = 0.0;
        uint32_t n = 0u;
        for (size_t i = 0; i < blk_cnt; i += step) {
            const uint8_t* blk = sptr + i * blk_bytes + col_off;
            const uint16_t c0 = static_cast<uint16_t>(blk[0] | (blk[1] << 8));
            const uint16_t c1 = static_cast<uint16_t>(blk[2] | (blk[3] << 8));
            const Vec3 v0 = unpack_565(c0);
            const Vec3 v1 = unpack_565(c1);
            const Vec3 mid = (v0 + v1) * 0.5f;
            sr += srgb_to_lin(mid.x);
            sg += srgb_to_lin(mid.y);
            sb += srgb_to_lin(mid.z);
            ++n;
        }
        if (n > 0u) {
            out_avg_linear = { static_cast<float>(sr / n), static_cast<float>(sg / n), static_cast<float>(sb / n) };
            out_avg_valid = true;
        }
    }
}

uint32_t pack_mat_flags(const GpuSubMesh& sm) {
    uint32_t f = static_cast<uint32_t>(static_cast<uint8_t>(sm.material_class));
    if (sm.normal_is_bc5)            f |= (1u << 8);
    if (sm.normal_uses_uv1)          f |= (1u << 9);
    if (sm.normal_is_object_space)   f |= (1u << 10);
    if (sm.is_rotor_blur)            f |= (1u << 11);
    if (sm.detail_normal_srv != 0u)  f |= (1u << 12);
    if (sm.specular_srv != 0u)       f |= (1u << 13);
    if (sm.spec_is_bc4)              f |= (1u << 14);
    if (sm.alpha_blend)              f |= (1u << 15);
    f |= (1u << 16); // Per-submesh push SRVs active (never inherit submeshes[0] obj.tex_indices)
    if (sm.cutout_uses_detail_alpha) f |= (1u << 17);
    if (sm.alpha_test)               f |= (1u << 18);
    f |= static_cast<uint32_t>(clamp_val(sm.glow, 0.0f, 15.9f) * 16.0f) << 20;
    return f;
}

LoadedMesh BuildRushMcomChassisMeshDx12() {
    LoadedMesh m;
    m.name = "rush_mcom_chassis";
    m.is_procedural_fallback = true;

    const uint32_t sm0_start = static_cast<uint32_t>(m.indices.size());
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.03f, 0.0f }, { 0.275f, 0.03f, 0.225f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { -0.250f, 0.675f, 0.0f }, { 0.022f, 0.615f, 0.045f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, {  0.250f, 0.675f, 0.0f }, { 0.022f, 0.615f, 0.045f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.29f, 0.0f }, { 0.265f, 0.030f, 0.195f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.32f, 0.0f }, { 0.065f, 0.015f, 0.065f }, 0.0f);
    detail::AppendOctaPrism(m.vertices, m.indices, { -0.17f, 1.31f, -0.13f }, 0.40f, 0.014f, 0.006f, 8, 0.0f);
    detail::AppendOctaPrism(m.vertices, m.indices, {  0.17f, 1.31f, -0.13f }, 0.34f, 0.012f, 0.006f, 8, 0.0f);
    SubMesh sm0;
    sm0.index_offset = sm0_start;
    sm0.index_count = static_cast<uint32_t>(m.indices.size()) - sm0_start;
    sm0.diffuse_tex_id = -1;
    sm0.material_class = MaterialClass::BareMetal;
    sm0.roughness_scale = 1.15f;
    sm0.metallic_scale = 0.62f;
    sm0.base_color = { 0.18f, 0.20f, 0.22f, 1.0f };
    m.submeshes.push_back(sm0);

    const uint32_t sm1_start = static_cast<uint32_t>(m.indices.size());
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.39f, 0.0f }, { 0.235f, 0.33f, 0.185f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.99f, 0.0f }, { 0.225f, 0.27f, 0.175f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 0.72f, 0.0f }, { 0.245f, 0.035f, 0.200f }, 0.0f);
    SubMesh sm1;
    sm1.index_offset = sm1_start;
    sm1.index_count = static_cast<uint32_t>(m.indices.size()) - sm1_start;
    sm1.diffuse_tex_id = -1;
    sm1.material_class = MaterialClass::CarcMatte;
    sm1.roughness_scale = 0.95f;
    sm1.metallic_scale = 0.18f;
    sm1.base_color = { 0.28f, 0.32f, 0.24f, 1.0f };
    m.submeshes.push_back(sm1);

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

LoadedMesh BuildRushMcomBeaconMeshDx12() {
    LoadedMesh m;
    m.name = "rush_mcom_beacon";
    m.is_procedural_fallback = true;
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.02f,  0.180f }, { 0.165f, 0.115f, 0.008f }, 0.0f);
    detail::AppendBox(m.vertices, m.indices, { 0.0f, 1.02f, -0.180f }, { 0.165f, 0.115f, 0.008f }, 0.0f);
    detail::AppendOctaPrism(m.vertices, m.indices, { 0.0f, 1.335f, 0.0f }, 0.085f, 0.052f, 0.042f, 8, 0.0f);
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

std::vector<uint8_t> BuildProceduralUndergrowthAtlasRGBA8Dx12(uint32_t size) {
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4u, 0u);
    const uint32_t half = size / 2u;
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
                    float vein = 0.88f + 0.24f * (1.0f - std::abs(dx) / std::max(0.002f, hw));
                    uint32_t gx = tx * half + static_cast<uint32_t>(px);
                    uint32_t gy = ty * half + static_cast<uint32_t>(py);
                    size_t idx = (static_cast<size_t>(gy) * size + gx) * 4u;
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
    for (int i = 0; i < 18; ++i) {
        float f = static_cast<float>(i) / 17.0f;
        float bx = 0.12f + f * 0.76f;
        float h = 0.58f + 0.34f * std::sin(static_cast<float>(i) * 2.3f);
        float bend = (f - 0.5f) * 0.32f + 0.06f * std::cos(static_cast<float>(i) * 3.1f);
        paint_blade(0, 0, bx, 0.99f, bx + bend * 0.4f, 1.0f - h, bend, 0.030f, 0.004f, {0.14f, 0.28f, 0.09f}, {0.38f, 0.58f, 0.18f});
    }
    for (int stem = 0; stem < 5; ++stem) {
        float sf = (static_cast<float>(stem) - 2.0f) * 0.16f;
        float sx0 = 0.50f + sf * 0.35f, sx1 = 0.50f + sf * 1.65f, sy1 = 0.12f + std::abs(sf) * 0.45f;
        paint_blade(1, 0, sx0, 0.99f, sx1, sy1, sf * 0.55f, 0.018f, 0.006f, {0.12f, 0.26f, 0.08f}, {0.26f, 0.48f, 0.14f});
        for (int lf = 2; lf <= 9; ++lf) {
            float lt = static_cast<float>(lf) / 10.0f;
            float lx = lerp(sx0, sx1, lt) + sf * 0.55f * lt * lt;
            float ly = lerp(0.99f, sy1, lt);
            float reach = (1.0f - lt * 0.55f) * 0.16f;
            paint_blade(1, 0, lx, ly, lx - reach, ly - reach * 0.45f, -0.02f, 0.016f, 0.003f, {0.16f, 0.34f, 0.10f}, {0.36f, 0.56f, 0.17f});
            paint_blade(1, 0, lx, ly, lx + reach, ly - reach * 0.45f, 0.02f, 0.016f, 0.003f, {0.16f, 0.34f, 0.10f}, {0.36f, 0.56f, 0.17f});
        }
    }
    for (int i = 0; i < 16; ++i) {
        float f = static_cast<float>(i) / 15.0f;
        float bx = 0.14f + f * 0.72f;
        float h = 0.52f + 0.36f * std::abs(std::cos(static_cast<float>(i) * 1.9f));
        float bend = (f - 0.5f) * 0.38f;
        paint_blade(0, 1, bx, 0.99f, bx + bend * 0.35f, 1.0f - h, bend, 0.025f, 0.003f, {0.26f, 0.28f, 0.12f}, {0.62f, 0.58f, 0.26f});
    }
    for (int i = 0; i < 22; ++i) {
        float f = static_cast<float>(i) / 21.0f;
        float bx = 0.16f + f * 0.68f;
        float h = 0.38f + 0.38f * std::sin(f * kPi);
        float bend = (f - 0.5f) * 0.42f;
        paint_blade(1, 1, bx, 0.99f, bx + bend * 0.5f, 1.0f - h, bend * 0.4f, 0.042f, 0.012f, {0.12f, 0.22f, 0.08f}, {0.30f, 0.44f, 0.15f});
    }
    return rgba;
}

} // namespace

struct Dx12Renderer::Impl {
    Dx12Context ctx;
    Dx12DescriptorManager descs;
    Dx12ShaderCompiler compiler;
    Dx12RaytracingScene rt_scene;
    Dx12TcLook tc; // the look of TC levels; asleep on others
    Dx12TcGraphs tc_graphs; // the materials of their pieces
    Dx12TcGround tc_ground;
    Dx12TcFx tc_fx; // their effects, marks and what else RenderFrameData::fx holds
    HudRenderer hud_cpu;

    bool initialized = false;
    bool enable_debug_layer = false;
    bool vsync = false;
    bool shadows_enabled = true;
    PictureOptions picture;
    float view_distance = 2200.0f; // maps of TC2
    uint32_t width = 1280;
    uint32_t height = 720;
    uint32_t frame_counter = 0;
    bool taa_reset_pending = true;
    Mat4 prev_view_proj = Mat4::identity();
    Mat4 prev_view_proj_unjittered = Mat4::identity();
    Vec2 prev_jitter_uv{};
    Vec3 prev_camera_pos{};
    Vec3 prev_camera_fwd{ 0.0f, 0.0f, 1.0f };
    WeatherPreset prev_weather = WeatherPreset::TropicalNoon;
    uint32_t last_presented_bb = 0;

    // Unified Bindless Root Signature + PSOs
    ComPtr<ID3D12RootSignature> root_sig;
    ComPtr<ID3D12PipelineState> pso_terrain;
    ComPtr<ID3D12PipelineState> pso_road;
    ComPtr<ID3D12PipelineState> pso_static_cull;
    ComPtr<ID3D12PipelineState> pso_static_nocull;
    ComPtr<ID3D12PipelineState> pso_static_skinned_cull;
    ComPtr<ID3D12PipelineState> pso_static_skinned_nocull;
    std::array<ComPtr<ID3D12PipelineState>, 4> pso_gun; // both sides drawn + 2 * skinned
    ComPtr<ID3D12PipelineState> pso_mesh_decal_cull;
    ComPtr<ID3D12PipelineState> pso_mesh_decal_nocull;
    ComPtr<ID3D12PipelineState> pso_optic_glass;
    ComPtr<ID3D12PipelineState> pso_optic_glass_skinned;
    ComPtr<ID3D12PipelineState> pso_translucent_world;
    ComPtr<ID3D12PipelineState> pso_translucent_skinned;
    ComPtr<ID3D12PipelineState> pso_undergrowth;
    ComPtr<ID3D12PipelineState> pso_soldier;
    ComPtr<ID3D12PipelineState> pso_soldier_skinned;
    ComPtr<ID3D12PipelineState> pso_skin_mesh_cs;
    ComPtr<ID3D12PipelineState> pso_water;
    ComPtr<ID3D12PipelineState> pso_decal;
    ComPtr<ID3D12PipelineState> pso_scorch;
    ComPtr<ID3D12PipelineState> pso_particle;
    ComPtr<ID3D12PipelineState> pso_tracer;
    ComPtr<ID3D12PipelineState> pso_hud;
    ComPtr<ID3D12PipelineState> pso_rt_shadows_gi;
    ComPtr<ID3D12PipelineState> pso_rt_shadows_gi_pairs; // ShadowLevel::shared_rays
    ComPtr<ID3D12PipelineState> pso_rt_denoise;
    ComPtr<ID3D12PipelineState> pso_rt_reflections;
    ComPtr<ID3D12PipelineState> pso_deferred_lighting;
    ComPtr<ID3D12PipelineState> pso_taa_post;

    // Screen-size Render Targets & Compute Buffers
    Dx12Texture gbuf_albedo;
    Dx12Texture gbuf_normal;
    Dx12Texture gbuf_emissive;
    Dx12Texture gbuf_velocity;
    Dx12Texture depth_tex;
    uint32_t depth_ro_dsv_index = kInvalidDescriptor; // Read-only DSV for simultaneous depth-test + soft-particle SRV!
    Dx12Texture rt_raw;
    Dx12Texture rt_denoise[2]; // Ping-pong SVGF history
    Dx12Texture rt_reflections;
    Dx12Texture hdr_color;
    Dx12Texture taa_history[2]; // Ping-pong TAA history
    Dx12Texture ldr_output;
    uint32_t ping_idx = 0;

    // Level GPU Resources
    std::vector<Dx12Texture> level_textures;
    std::vector<TextureFormat> level_tex_formats;
    std::vector<bool> level_tex_has_alpha;
    std::vector<Vec3> level_tex_avg_linear;
    std::vector<bool> level_tex_avg_valid;
    Dx12Texture terrain_colormap;
    Dx12Texture terrain_detail;
    Dx12Texture terrain_heightmap;
    Dx12Buffer terrain_vb;
    Dx12Buffer terrain_ib;
    uint32_t terrain_blas = UINT32_MAX;
    bool terrain_blas_old = false; // craters since it was built; rays would still hit the ground of before
    uint64_t terrain_blas_frame = 0u;
    Vec3 map_sun_dir = normalize(Vec3{ 0.45f, 0.72f, -0.53f }); // where the map itself has its sun
    uint32_t terrain_gw = 513u;
    uint32_t terrain_gh = 513u;
    uint32_t terrain_index_count = 0;
    float terrain_world_x = 1024.0f;
    float terrain_world_z = 1024.0f;
    float water_height = 0.0f;
    TerrainData cached_terrain;
    std::vector<TerrainVertex> terrain_verts_cpu;
    std::vector<float> terrain_heights_cpu;

    Dx12Buffer undergrowth_vb;
    Dx12Buffer undergrowth_ib;
    Dx12Buffer undergrowth_inst_buf;
    Dx12Texture undergrowth_atlas_tex;
    uint32_t undergrowth_index_count = 0;
    uint32_t undergrowth_instance_count = 0;
    float undergrowth_atlas_cols = 2.0f;
    float undergrowth_atlas_rows = 2.0f;

    Dx12Buffer water_vb;
    Dx12Buffer water_ib;
    uint32_t water_index_count = 0;

    Dx12Buffer scorch_vb;
    Dx12Buffer scorch_ib;
    uint32_t scorch_index_count = 0;

    std::vector<GpuMesh> level_meshes; // Unified index matching LoadedLevel::meshes (statics, vehicles, rotors, turrets, cockpits!)
    std::vector<GpuMesh> road_meshes;  // R1.2: Terrain-draped PBR road ribbons sorted by priority
    std::vector<RtMaterialLutEntry> rt_mat_lut_cpu;
    Dx12Buffer rt_mat_lut_buf;
    std::vector<StaticPlacementGpu> placements;
    PieceMaskTable piece_masks;                          // TC maps: pieces every placement has lost
    LevelMovers movers;                                  // and doors that open
    std::vector<int32_t> mover_at;                       // where they are in placements, below 0 = not drawn
    std::unordered_map<uint32_t, PieceMesh> piece_meshes; // by mesh
    std::map<std::pair<uint32_t, uint64_t>, PartialBlas> partial_blas; // by mesh and lost pieces
    LastPlaces loose_places;    // debris, pushed furniture
    std::vector<uint64_t> loose; // see SortByMesh
    std::unordered_map<int32_t, std::vector<VehicleHardpoint>> veh_body_hardpoints;
    std::unordered_map<int32_t, int32_t> veh_body_interiors;
    std::array<GpuMesh, static_cast<size_t>(KitId::Count)> fp_weapon_meshes;
    std::array<Vec3, static_cast<size_t>(KitId::Count)> fp_sight_anchor{};
    std::array<float, static_cast<size_t>(KitId::Count)> fp_sight_rear_z{};
    std::array<bool, static_cast<size_t>(KitId::Count)> fp_has_optic_lens{};
    std::array<WeaponMountAnchors, static_cast<size_t>(KitId::Count)> fp_mount_anchors{};
    // Sprint 64: Dynamic 1P Attachments, M9 Sidearm & Class Gadgets (1P + World Deployed)
    GpuMesh fp_sidearm_mesh;
    Vec3 fp_sidearm_sight_anchor{ 0.0f, 0.055f, 0.02f };
    float fp_sidearm_sight_rear_z = -0.09f;
    std::array<GpuMesh, static_cast<size_t>(KitId::Count)> fp_base_weapon_meshes;
    std::array<Vec3, static_cast<size_t>(KitId::Count)> fp_base_sight_anchor{};
    std::array<float, static_cast<size_t>(KitId::Count)> fp_base_sight_rear_z{};
    std::array<WeaponMountAnchors, static_cast<size_t>(KitId::Count)> fp_base_mount_anchors{};
    std::array<GpuMesh, kOpticSlots> fp_optic_meshes;
    std::array<Vec3, kOpticSlots> fp_optic_sight_anchor{};
    std::array<float, kOpticSlots> fp_optic_sight_rear_z{};
    std::array<bool, kOpticSlots> fp_optic_has_lens{};
    std::array<GpuMesh, kBarrelSlots> fp_barrel_meshes;
    std::array<GpuMesh, kUnderbarrelSlots> fp_underbarrel_meshes;
    std::array<GpuMesh, static_cast<size_t>(KitGadgetId::Count)> gadget_meshes;
    IndexTable<static_cast<size_t>(KitGadgetId::Count)> gadget_mesh_ids;
    float fp_ads_blend = 0.0f;
    // M4 F8/F9/F10: 1P gloved arms, ANT-ready 1P weapons/gadgets, and 40 B2K+CQ extra weapons
    GpuMesh fp_arms_mesh_t1;
    GpuMesh fp_arms_mesh_t2;
    std::array<GpuMesh, static_cast<size_t>(KitId::Count)> fp_weapon_ant_meshes;
    GpuMesh fp_sidearm_ant_mesh;
    GpuMesh tp_sidearm_mesh;
    std::array<GpuMesh, static_cast<size_t>(KitGadgetId::Count)> fp_gadget_ant_meshes;
    GpuMesh fp_grenade_ant_mesh;
    std::vector<GpuMesh> extra_weapon_meshes;
    std::vector<GpuMesh> extra_weapon_ant_meshes;
    std::array<WeaponMountAnchors, static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_ant_anchors{};
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_1p_idx;
    IndexTable<static_cast<size_t>(PrimaryWeaponId::Count)> extra_weapon_3p_idx;
    int32_t fp_arms_camo_tex_ids_t2[19] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    Mat4 prev_cam_to_world = Mat4::identity();
    std::array<GpuMesh, static_cast<size_t>(KitId::Count)> tp_weapon_meshes_t1; // Sprint 56: TC 3P US hand weapons
    std::array<GpuMesh, static_cast<size_t>(KitId::Count)> tp_weapon_meshes_t2; // Sprint 56: TC 3P OPFOR hand weapons
    GpuMesh soldier_mesh;    // Procedural fallback capsule
    GpuMesh soldier_mesh_t1; // Sprint 56: Real TC US Marine modular soldier
    GpuMesh soldier_mesh_t2; // Sprint 56: Real TC RU Spetsnaz modular soldier
    std::vector<GpuMesh> soldier_variant_meshes;
    int32_t soldier_variant_map[2][4][3] = {
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } },
        { { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 }, { -1, -1, -1 } }
    };
    int32_t soldier_camo_tex_ids[2][19] = {
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 },
        { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }
    };
    GpuMesh fallback_veh_mesh;
    GpuMesh debris_cube_mesh;
    GpuMesh grenade_mesh;
    GpuMesh parachute_mesh;
    int32_t parachute_mesh_id = -1;                      // TC maps: the game's own
    GpuMesh flag_pole_mesh;
    GpuMesh flag_banner_mesh;
    GpuMesh rush_mcom_chassis_mesh;
    GpuMesh rush_mcom_beacon_mesh;

    // HUD Shared Textures
    Dx12Texture hud_font_tex;
    Dx12Texture hud_minimap_tex;
    Dx12Texture hud_ui_atlas_tex;
    Dx12HudTexture hud_tc_atlas;
    Dx12HudTexture hud_tc_map;
    HudFrameGeometry hud_geom;
    SideJob hud_job; // makes it while the world is drawn

    // Per-Frame Dynamic Structured Buffers (Triple-Buffered Default/Upload Bindless SRVs)
    std::array<ComPtr<ID3D12Resource>, kFrameCount> obj_buf;
    std::array<uint8_t*, kFrameCount> obj_cpu{};
    std::array<uint32_t, kFrameCount> obj_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> soldier_buf;
    std::array<uint8_t*, kFrameCount> soldier_cpu{};
    std::array<uint32_t, kFrameCount> soldier_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> prev_soldier_buf;
    std::array<uint8_t*, kFrameCount> prev_soldier_cpu{};
    std::array<uint32_t, kFrameCount> prev_soldier_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> dust_buf;
    std::array<uint8_t*, kFrameCount> dust_cpu{};
    std::array<uint32_t, kFrameCount> dust_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> bone_palette_buf;
    std::array<uint8_t*, kFrameCount> bone_palette_cpu{};
    std::array<uint32_t, kFrameCount> bone_palette_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };
    std::array<uint32_t, kFrameCount> bone_palette_cap{ kMaxBonePalettes, kMaxBonePalettes, kMaxBonePalettes };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> prev_bone_palette_buf;
    std::array<uint8_t*, kFrameCount> prev_bone_palette_cpu{};
    std::array<uint32_t, kFrameCount> prev_bone_palette_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };
    std::array<uint32_t, kFrameCount> prev_bone_palette_cap{ kMaxBonePalettes, kMaxBonePalettes, kMaxBonePalettes };

    std::array<ComPtr<ID3D12Resource>, kFrameCount> soldier_skin_meta_buf;
    std::array<uint8_t*, kFrameCount> soldier_skin_meta_cpu{};
    std::array<uint32_t, kFrameCount> soldier_skin_meta_srv{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };

    SkinningRuntimeStats skin_stats{};
    RenderPerfStats perf_stats{};
    PaletteFacts palette_facts;
    std::vector<Mat4> palettes_before; // the last picture's, for whoever does not hand them over
    PaletteSlices palettes, prev_palettes;
    std::vector<SoldierInstance> soldiers_now, soldiers_before; // in the order they are drawn in
    std::vector<int32_t> damage_of;                             // by placement: into RenderFrameData::damaged_statics

    void DrainRetiredBindlessDescriptors() {
        for (uint32_t f = 0; f < kFrameCount; ++f) {
            FrameContext& fc = ctx.Frame(f);
            for (uint32_t d : fc.retired_bindless_descriptors) {
                if (d != kInvalidDescriptor) descs.FreeBindless(d);
            }
            fc.retired_bindless_descriptors.clear();
            fc.retired_resources.clear();
        }
    }

    bool EnsurePaletteBufferCapacity(
        uint32_t bb_idx,
        uint32_t needed_count,
        FrameContext& fc,
        std::array<ComPtr<ID3D12Resource>, kFrameCount>& bufs,
        std::array<uint8_t*, kFrameCount>& cpus,
        std::array<uint32_t, kFrameCount>& srvs,
        std::array<uint32_t, kFrameCount>& caps)
    {
        if (needed_count <= caps[bb_idx]) return true;
        constexpr uint32_t kMaxDynamicPalettes = 1048576u;
        if (needed_count > kMaxDynamicPalettes) return false;
        uint32_t new_cap = std::max<uint32_t>(1u, caps[bb_idx]);
        while (new_cap < needed_count && new_cap < kMaxDynamicPalettes) {
            new_cap = std::min<uint32_t>(new_cap * 2u, kMaxDynamicPalettes);
        }
        if (new_cap < needed_count) return false;

        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = static_cast<uint64_t>(new_cap) * sizeof(Mat4);
        rd.Height = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> new_buf;
        if (FAILED(ctx.Device()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                         D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                         IID_PPV_ARGS(&new_buf)))) {
            return false;
        }
        void* new_cpu = nullptr;
        D3D12_RANGE rr{ 0, 0 };
        if (FAILED(new_buf->Map(0, &rr, &new_cpu)) || !new_cpu) {
            return false;
        }
        const uint32_t new_srv = descs.AllocBindless();
        if (new_srv == kInvalidDescriptor) {
            new_buf->Unmap(0, nullptr);
            return false;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.NumElements = new_cap;
        srv.Buffer.StructureByteStride = sizeof(Mat4);
        ctx.Device()->CreateShaderResourceView(new_buf.Get(), &srv, descs.BindlessCpu(new_srv));

        if (bufs[bb_idx]) {
            if (cpus[bb_idx]) {
                bufs[bb_idx]->Unmap(0, nullptr);
                cpus[bb_idx] = nullptr;
            }
            fc.retired_resources.push_back(std::move(bufs[bb_idx]));
        }
        if (srvs[bb_idx] != kInvalidDescriptor) {
            fc.retired_bindless_descriptors.push_back(srvs[bb_idx]);
        }
        bufs[bb_idx] = std::move(new_buf);
        cpus[bb_idx] = reinterpret_cast<uint8_t*>(new_cpu);
        srvs[bb_idx] = new_srv;
        caps[bb_idx] = new_cap;
        return true;
    }

    // Previous-Frame Transform History (R1.3 Motion Vectors)
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> placements_of_mesh;
    // The same in portions for the helpers: some of a mesh's objects, the first of them being the `at`th of all
    struct LevelPiece { uint32_t mesh, first, count, at; };
    std::vector<LevelPiece> level_pieces;
    // What one picture makes of an object of the level
    struct LevelObject {
        static constexpr uint8_t kUnseen = 4u, kHidden = 5u;
        uint8_t lod;                    // or one of these
        bool in_rays, partly;           // partly: a shape of its own for the rays
        float sunk, sunk_before, damage;
        uint32_t object, ray;           // its places among the objects drawn (UINT32_MAX: no room) and among the rays' instances
        uint64_t gone;                  // lost pieces
    };
    Refilled<LevelObject> level_objects;
    std::vector<uint32_t> standing; // which of a picture's draws belong to what stands
    Refilled<RtInstanceDesc> rt_instances;
    bool placements_moved = true; // there is no last picture to compare them with
    float sway_time = 0.0f;       // FrameContext::time_sec of the last picture
    std::unordered_map<int32_t, Mat4> prev_veh_body_xf;
    std::unordered_map<int32_t, Mat4> prev_veh_mrotor_xf;
    std::unordered_map<int32_t, Mat4> prev_veh_trotor_xf;
    std::unordered_map<int32_t, Mat4> prev_veh_turret_xf;
    std::unordered_map<uint64_t, Mat4> prev_veh_hp_xf;
    std::vector<SoldierInstance> prev_frame_soldiers;   // the last picture's, the player's own body behind them
    std::vector<int32_t> prev_soldier_at;               // by RenderFrameData::soldier_ids: index in there or -1
    size_t prev_soldier_count = 0u;                     // without the player's own body

    // Persistent TC Lingering Turncoat Dust / Smoke Volumes
    std::vector<LingeringDust> lingering_dust;
    float last_frame_time = 0.0f;

    bool CreateRootSignature(std::string* out_err) {
        D3D12_ROOT_PARAMETER params[5]{};
        // 0: FrameCB (b0)
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[0].Descriptor.ShaderRegister = 0;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        // 1: DynamicLightsCB (b1)
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[1].Descriptor.ShaderRegister = 1;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        // 2: DrawPushData (b2, 16 DWORDs)
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[2].Constants.ShaderRegister = 2;
        params[2].Constants.Num32BitValues = 16;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        // 3: gSceneTLAS (t0)
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[3].Descriptor.ShaderRegister = 0;
        params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        // 4: look of TC levels (b3)
        params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[4].Descriptor.ShaderRegister = 3;
        params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsd{};
        rsd.NumParameters = 5;
        rsd.pParameters = params;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                    D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                    D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

        ComPtr<ID3DBlob> sig_blob, err_blob;
        if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig_blob, &err_blob))) {
            if (out_err) {
                *out_err = err_blob ? std::string(static_cast<const char*>(err_blob->GetBufferPointer()), err_blob->GetBufferSize())
                                    : "D3D12SerializeRootSignature failed";
            }
            return false;
        }
        if (FAILED(ctx.Device()->CreateRootSignature(0, sig_blob->GetBufferPointer(), sig_blob->GetBufferSize(), IID_PPV_ARGS(&root_sig)))) {
            if (out_err) *out_err = "CreateRootSignature failed";
            return false;
        }
        return true;
    }

    bool CompilePipelines(std::string* out_err) {
        const std::string src_geom = shaders::CommonWithLook() + shaders::kDx12GeometryHLSL;
        const std::string src_rt   = shaders::CommonWithLook() + shaders::kDx12RtPassesHLSL + "\n" + shaders::kDx12DeferredPostHLSL;
        const std::string src_vfx  = shaders::CommonWithLook() + shaders::kDx12ForwardVfxHudHLSL;

        auto compile = [&](const std::string& src, const char* entry, const char* profile, ShaderBytecode& out,
                           const std::vector<std::wstring>& defines = {}) -> bool {
            return compiler.CompileSM66(src.c_str(), src.size(), entry, profile, defines, out, out_err);
        };

        ShaderBytecode terrain_vs, terrain_ps, static_vs, static_vs_skinned, static_ps, gun_ps, dressed_vs, dressed_ps, person_ps, mesh_decal_ps, optic_glass_ps, translucent_ps, ug_vs, ug_ps, soldier_vs, soldier_vs_skinned, soldier_ps, cs_skin_mesh;
        ShaderBytecode water_vs, water_ps, vfx_vs, decal_ps, scorch_vs, scorch_ps, particle_ps, tracer_ps, hud_vs, hud_ps;
        ShaderBytecode cs_rt_sg, cs_rt_sg_pairs, cs_rt_den, cs_rt_ref, cs_def, cs_post;

        if (!compile(src_geom, "TerrainVS",         "vs_6_6", terrain_vs))     return false;
        if (!compile(src_geom, "TerrainPS",         "ps_6_6", terrain_ps))     return false;
        if (!compile(src_geom, "StaticMeshVS",      "vs_6_6", static_vs))      return false;
        if (!compile(src_geom, "StaticMeshVS",      "vs_6_6", static_vs_skinned, { L"SKINNED=1" })) return false;
        if (!compile(src_geom, "StaticMeshPS",      "ps_6_6", static_ps))      return false;
        if (!compile(src_geom + render::kTcPaintHLSL + render::kTcGunHLSL + shaders::kDx12TcGunHLSL, "TcGunPS", "ps_6_6", gun_ps)) return false;
        const std::string src_people = src_geom + render::kTcPaintHLSL + render::kTcPeopleHLSL + shaders::kDx12TcPeopleHLSL;
        if (!compile(src_people, "TcPersonPS",     "ps_6_6", person_ps))      return false;
        if (!compile(src_people, "TcDressedPS",    "ps_6_6", dressed_ps, { L"WEARS=1" })) return false;
        if (!compile(src_geom, "StaticMeshVS",      "vs_6_6", dressed_vs, { L"SKINNED=1", L"WEARS=1" })) return false;
        if (!compile(src_geom, "MeshDecalPS",       "ps_6_6", mesh_decal_ps))  return false;
        if (!compile(src_geom, "OpticGlassPS",      "ps_6_6", optic_glass_ps)) return false;
        if (!compile(src_geom, "TranslucentMeshPS", "ps_6_6", translucent_ps)) return false;
        if (!compile(src_geom, "UndergrowthVS",     "vs_6_6", ug_vs))          return false;
        if (!compile(src_geom, "UndergrowthPS",     "ps_6_6", ug_ps))          return false;
        if (!compile(src_geom, "SoldierVS",         "vs_6_6", soldier_vs))     return false;
        if (!compile(src_geom, "SoldierVS",         "vs_6_6", soldier_vs_skinned, { L"SKINNED=1" })) return false;
        if (!compile(src_geom, "SoldierPS",         "ps_6_6", soldier_ps))     return false;
        if (!compile(src_geom, "SkinMeshCS",        "cs_6_6", cs_skin_mesh))   return false;

        if (!compile(src_vfx, "WaterVS",    "vs_6_6", water_vs))    return false;
        if (!compile(src_vfx, "WaterPS",    "ps_6_6", water_ps))    return false;
        if (!compile(src_vfx, "VfxVS",      "vs_6_6", vfx_vs))      return false;
        if (!compile(src_vfx, "DecalPS",    "ps_6_6", decal_ps))    return false;
        if (!compile(src_vfx, "ScorchVS",   "vs_6_6", scorch_vs))   return false;
        if (!compile(src_vfx, "ScorchPS",   "ps_6_6", scorch_ps))   return false;
        if (!compile(src_vfx, "ParticlePS", "ps_6_6", particle_ps)) return false;
        if (!compile(src_vfx, "TracerPS",   "ps_6_6", tracer_ps))   return false;
        if (!compile(src_vfx, "HudVS",      "vs_6_6", hud_vs))      return false;
        if (!compile(src_vfx, "HudPS",      "ps_6_6", hud_ps))      return false;

        if (!compile(src_rt, "RtShadowsGiCS",      "cs_6_6", cs_rt_sg))  return false;
        if (!compile(src_rt, "RtShadowsGiPairsCS", "cs_6_6", cs_rt_sg_pairs)) return false;
        if (!compile(src_rt, "RtDenoiseCS",        "cs_6_6", cs_rt_den)) return false;
        if (!compile(src_rt, "RtReflectionsCS",    "cs_6_6", cs_rt_ref)) return false;
        if (!compile(src_rt, "DeferredLightingCS", "cs_6_6", cs_def))    return false;
        if (!compile(src_rt, "TaaPostCS",          "cs_6_6", cs_post))   return false;
        const auto compile_plain = [&](const std::string& src, const char* entry, const char* profile, ShaderBytecode& out) {
            return compile(src, entry, profile, out);
        };
        if (!tc.CreatePipelines(ctx.Device(), root_sig.Get(), compile_plain) ||
            !tc_fx.CreatePipelines(ctx.Device(), root_sig.Get(), compile_plain)) return false;

        auto default_blend = []() {
            D3D12_BLEND_DESC b{};
            b.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            b.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            b.RenderTarget[2].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            b.RenderTarget[3].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            return b;
        };
        auto alpha_blend = []() {
            D3D12_BLEND_DESC b{};
            auto& rt = b.RenderTarget[0];
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            return b;
        };
        auto additive_blend = []() {
            D3D12_BLEND_DESC b{};
            auto& rt = b.RenderTarget[0];
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_ONE;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_ONE;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            return b;
        };
        auto rast = [](D3D12_CULL_MODE cull) {
            D3D12_RASTERIZER_DESC r{};
            r.FillMode = D3D12_FILL_MODE_SOLID;
            r.CullMode = cull;
            r.DepthClipEnable = TRUE;
            return r;
        };
        auto depth_st = [](bool enable, bool write, D3D12_COMPARISON_FUNC func = D3D12_COMPARISON_FUNC_LESS_EQUAL) {
            D3D12_DEPTH_STENCIL_DESC d{};
            d.DepthEnable = enable ? TRUE : FALSE;
            d.DepthWriteMask = write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
            d.DepthFunc = func;
            return d;
        };

        bool see_through = false; // the colour that is there already stays by 1 - blend factor
        auto make_gbuf_pso = [&](const ShaderBytecode& vs, const ShaderBytecode& ps,
                                 const D3D12_INPUT_ELEMENT_DESC* il, UINT il_n,
                                 D3D12_CULL_MODE cull,
                                 ComPtr<ID3D12PipelineState>& out_pso,
                                 D3D12_COMPARISON_FUNC depth_func,
                                 int depth_bias, float slope_bias, float bias_clamp) -> bool {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = vs.AsD3D12();
            pd.PS = ps.AsD3D12();
            pd.BlendState = default_blend();
            if (see_through) {
                pd.BlendState.IndependentBlendEnable = TRUE;
                D3D12_RENDER_TARGET_BLEND_DESC& rt = pd.BlendState.RenderTarget[0];
                rt.BlendEnable = TRUE;
                rt.SrcBlend = D3D12_BLEND_BLEND_FACTOR;
                rt.DestBlend = D3D12_BLEND_INV_BLEND_FACTOR;
                rt.BlendOp = rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt.SrcBlendAlpha = D3D12_BLEND_ONE;
                rt.DestBlendAlpha = D3D12_BLEND_ZERO;
            }
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(cull);
            pd.RasterizerState.DepthBias = depth_bias;
            pd.RasterizerState.SlopeScaledDepthBias = slope_bias;
            pd.RasterizerState.DepthBiasClamp = bias_clamp;
            pd.DepthStencilState = depth_st(true, true, depth_func);
            pd.InputLayout = { il, il_n };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 4;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.RTVFormats[1] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.RTVFormats[2] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.RTVFormats[3] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            return SUCCEEDED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&out_pso)));
        };

        const D3D12_INPUT_ELEMENT_DESC il_terrain[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_mesh[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_mesh_skinned[] = {
            { "POSITION",    0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",      0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",    0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TANGENT",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "BONEINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      1, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "BONEWEIGHTS", 0, DXGI_FORMAT_R8G8B8A8_UNORM,     1, 4,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_water[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_vfx[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_scorch[] = {
            { "POSITION",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,   0 },
            { "INST_POS_RAD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "INST_AGE",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 }
        };
        const D3D12_INPUT_ELEMENT_DESC il_hud[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };

        // Opaque/alpha-tested G-Buffer passes use strict LESS (R2.6); Roads use LESS_EQUAL + depth bias (R1.2)
        if (!make_gbuf_pso(terrain_vs, terrain_ps, il_terrain, 3, D3D12_CULL_MODE_BACK, pso_terrain,       D3D12_COMPARISON_FUNC_LESS,       0,   0.0f,  0.0f)) return false;
        if (!make_gbuf_pso(static_vs,  static_ps,  il_mesh,    4, D3D12_CULL_MODE_NONE, pso_road,          D3D12_COMPARISON_FUNC_LESS_EQUAL, -48, -1.2f, -0.002f)) return false;
        if (!make_gbuf_pso(ug_vs,      ug_ps,      il_terrain, 3, D3D12_CULL_MODE_NONE, pso_undergrowth,   D3D12_COMPARISON_FUNC_LESS,       0,   0.0f,  0.0f)) return false;
        if (!make_gbuf_pso(static_vs,          static_ps,  il_mesh,         4, D3D12_CULL_MODE_BACK, pso_static_cull,           D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        if (!make_gbuf_pso(static_vs,          static_ps,  il_mesh,         4, D3D12_CULL_MODE_NONE, pso_static_nocull,         D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        if (!make_gbuf_pso(static_vs_skinned,  static_ps,  il_mesh_skinned, 6, D3D12_CULL_MODE_BACK, pso_static_skinned_cull,   D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        if (!make_gbuf_pso(static_vs_skinned,  static_ps,  il_mesh_skinned, 6, D3D12_CULL_MODE_NONE, pso_static_skinned_nocull, D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        for (size_t i = 0; i < pso_gun.size(); ++i) {
            const bool skinned = i >= 2u;
            if (!make_gbuf_pso(skinned ? static_vs_skinned : static_vs, gun_ps, skinned ? il_mesh_skinned : il_mesh, skinned ? 6 : 4,
                               (i & 1u) ? D3D12_CULL_MODE_NONE : D3D12_CULL_MODE_BACK, pso_gun[i], D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        }
        if (!make_gbuf_pso(soldier_vs,         soldier_ps, il_mesh,         4, D3D12_CULL_MODE_NONE, pso_soldier,               D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        if (!make_gbuf_pso(soldier_vs_skinned, soldier_ps, il_mesh_skinned, 6, D3D12_CULL_MODE_NONE, pso_soldier_skinned,       D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        for (size_t i = 0; i < pso_person.size(); ++i) {
            const bool skinned = i >= 2u;
            see_through = (i & 1u) != 0u;
            if (!make_gbuf_pso(skinned ? soldier_vs_skinned : soldier_vs, person_ps, skinned ? il_mesh_skinned : il_mesh, skinned ? 6 : 4,
                               D3D12_CULL_MODE_NONE, pso_person[i], D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        }
        for (size_t i = 0; i < pso_dressed.size(); ++i) {
            see_through = i != 0u;
            if (!make_gbuf_pso(dressed_vs, dressed_ps, il_mesh_skinned, 6, D3D12_CULL_MODE_NONE, pso_dressed[i], D3D12_COMPARISON_FUNC_LESS, 0, 0.0f, 0.0f)) return false;
        }
        see_through = false;

        // R2.3: Depth-biased StaticMesh Decal Overlays (Forward HDR pass, depth-write OFF, LESS_EQUAL)
        for (int ci = 0; ci < 2; ++ci) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = static_vs.AsD3D12();
            pd.PS = mesh_decal_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(ci == 0 ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE);
            pd.RasterizerState.DepthBias = -64;
            pd.RasterizerState.SlopeScaledDepthBias = -1.5f;
            pd.RasterizerState.DepthBiasClamp = -0.002f;
            pd.DepthStencilState = depth_st(true, false, D3D12_COMPARISON_FUNC_LESS_EQUAL);
            pd.InputLayout = { il_mesh, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            auto& dst_pso = (ci == 0) ? pso_mesh_decal_cull : pso_mesh_decal_nocull;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&dst_pso)))) return false;
        }

        // Sprint 59: Translucent Multi-Coated AR Optic Glass PSO (Forward HDR pass)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = static_vs.AsD3D12();
            pd.PS = optic_glass_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_mesh, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_optic_glass)))) return false;
            pd.VS = static_vs_skinned.AsD3D12();
            pd.InputLayout = { il_mesh_skinned, 6 };
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_optic_glass_skinned)))) return false;
        }
        // Translucent World Glass / Cockpit Canopy / Helicopter Rotor Blur PSO (Forward HDR pass)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = static_vs.AsD3D12();
            pd.PS = translucent_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_mesh, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_translucent_world)))) return false;
            pd.VS = static_vs_skinned.AsD3D12();
            pd.InputLayout = { il_mesh_skinned, 6 };
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_translucent_skinned)))) return false;
        }

        // Forward Water PSO (into HDR R16G16B16A16_FLOAT with depth test, no depth write)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = water_vs.AsD3D12();
            pd.PS = water_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_water, 2 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_water)))) return false;
        }
        // World Decal PSO (bullet holes, blast waves & parallax rebar wall breaches into HDR)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = vfx_vs.AsD3D12();
            pd.PS = decal_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.RasterizerState.DepthBias = -120;
            pd.RasterizerState.SlopeScaledDepthBias = -1.5f;
            pd.RasterizerState.DepthBiasClamp = -0.02f;
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_vfx, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_decal)))) return false;
        }
        // R2.5: Terrain-Conforming 7x7 Subdivided Scorch Crater PSO
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = scorch_vs.AsD3D12();
            pd.PS = scorch_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.RasterizerState.DepthBias = -120;
            pd.RasterizerState.SlopeScaledDepthBias = -1.5f;
            pd.RasterizerState.DepthBiasClamp = -0.02f;
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_scorch, 3 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_scorch)))) return false;
        }
        // Particle PSO (alpha blended into HDR with soft-depth feathering!)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = vfx_vs.AsD3D12();
            pd.PS = particle_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_vfx, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_particle)))) return false;
        }
        // Tracer PSO (additive into HDR)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = vfx_vs.AsD3D12();
            pd.PS = tracer_ps.AsD3D12();
            pd.BlendState = additive_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(true, false);
            pd.InputLayout = { il_vfx, 4 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_tracer)))) return false;
        }
        // Shared 2D HUD PSO (into R8G8B8A8_UNORM backbuffer)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = root_sig.Get();
            pd.VS = hud_vs.AsD3D12();
            pd.PS = hud_ps.AsD3D12();
            pd.BlendState = alpha_blend();
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState = rast(D3D12_CULL_MODE_NONE);
            pd.DepthStencilState = depth_st(false, false);
            pd.InputLayout = { il_hud, 3 };
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pd.SampleDesc.Count = 1;
            if (FAILED(ctx.Device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso_hud)))) return false;
        }

        auto make_cs_pso = [&](const ShaderBytecode& cs, ComPtr<ID3D12PipelineState>& out_pso) -> bool {
            D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
            cd.pRootSignature = root_sig.Get();
            cd.CS = cs.AsD3D12();
            return SUCCEEDED(ctx.Device()->CreateComputePipelineState(&cd, IID_PPV_ARGS(&out_pso)));
        };
        if (!make_cs_pso(cs_rt_sg,  pso_rt_shadows_gi))     return false;
        if (!make_cs_pso(cs_rt_sg_pairs, pso_rt_shadows_gi_pairs)) return false;
        if (!make_cs_pso(cs_rt_den, pso_rt_denoise))        return false;
        if (!make_cs_pso(cs_rt_ref, pso_rt_reflections))    return false;
        if (!make_cs_pso(cs_def,       pso_deferred_lighting)) return false;
        if (!make_cs_pso(cs_post,      pso_taa_post))          return false;
        if (!make_cs_pso(cs_skin_mesh, pso_skin_mesh_cs))      return false;

        return true;
    }

    void ReleaseScreenTargets() {
        gbuf_albedo.Release(descs);
        gbuf_normal.Release(descs);
        gbuf_emissive.Release(descs);
        gbuf_velocity.Release(descs);
        if (depth_ro_dsv_index != kInvalidDescriptor) {
            descs.FreeDsv(depth_ro_dsv_index);
            depth_ro_dsv_index = kInvalidDescriptor;
        }
        depth_tex.Release(descs);
        rt_raw.Release(descs);
        rt_denoise[0].Release(descs);
        rt_denoise[1].Release(descs);
        rt_reflections.Release(descs);
        hdr_color.Release(descs);
        taa_history[0].Release(descs);
        taa_history[1].Release(descs);
        ldr_output.Release(descs);
        tc.ReleaseTargets(descs);
    }

    bool CreateScreenTargets(uint32_t w, uint32_t h) {
        ReleaseScreenTargets();
        const float clr_zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float clr_nrm[4]  = { 0.5f, 1.0f, 0.5f, 1.0f };
        const float clr_vel[4]  = { 0.0f, 0.0f, 0.0f, 1.0f };
        if (!CreateRenderTarget2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, false, clr_zero, gbuf_albedo)) return false;
        if (!CreateRenderTarget2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, false, clr_nrm,  gbuf_normal)) return false;
        if (!CreateRenderTarget2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, false, clr_zero, gbuf_emissive)) return false;
        if (!CreateRenderTarget2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, false, clr_vel,  gbuf_velocity)) return false;
        if (!CreateDepthTarget2D(ctx.Device(), descs, w, h, depth_tex)) return false;
        depth_ro_dsv_index = descs.AllocDsv();
        if (depth_ro_dsv_index == kInvalidDescriptor) return false;
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsv_ro{};
            dsv_ro.Format = DXGI_FORMAT_D32_FLOAT;
            dsv_ro.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dsv_ro.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
            ctx.Device()->CreateDepthStencilView(depth_tex.resource.Get(), &dsv_ro, descs.DsvCpu(depth_ro_dsv_index));
        }

        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt_raw)) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt_denoise[0])) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt_denoise[1])) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, rt_reflections)) return false;
        if (!CreateRenderTarget2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, clr_zero, hdr_color)) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, taa_history[0])) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, taa_history[1])) return false;
        if (!CreateStorageTexture2D(ctx.Device(), descs, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, ldr_output)) return false;

        taa_reset_pending = true;
        return true;
    }

    bool CreateDynamicStructuredBuffers() {
        auto make_upload_sb = [&](uint32_t count, uint32_t stride,
                                  ComPtr<ID3D12Resource>& res, uint8_t*& cpu_ptr, uint32_t& srv_idx) -> bool {
            D3D12_HEAP_PROPERTIES hp{};
            hp.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width = static_cast<uint64_t>(count) * stride;
            rd.Height = 1;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.SampleDesc.Count = 1;
            rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(ctx.Device()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                             IID_PPV_ARGS(&res)))) {
                return false;
            }
            D3D12_RANGE none{ 0, 0 };
            if (FAILED(res->Map(0, &none, reinterpret_cast<void**>(&cpu_ptr)))) return false;

            srv_idx = descs.AllocBindless();
            if (srv_idx == kInvalidDescriptor) return false;
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_UNKNOWN;
            srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Buffer.NumElements = count;
            srv.Buffer.StructureByteStride = stride;
            ctx.Device()->CreateShaderResourceView(res.Get(), &srv, descs.BindlessCpu(srv_idx));
            return true;
        };

        for (uint32_t f = 0; f < kFrameCount; ++f) {
            bone_palette_cap[f] = kMaxBonePalettes;
            prev_bone_palette_cap[f] = kMaxBonePalettes;
            if (!make_upload_sb(kMaxGpuObjects,   sizeof(GpuObjectDraw),      obj_buf[f],               obj_cpu[f],               obj_srv[f])) return false;
            if (!make_upload_sb(kMaxGpuSoldiers,  sizeof(SoldierInstance),    soldier_buf[f],           soldier_cpu[f],           soldier_srv[f])) return false;
            if (!make_upload_sb(kMaxGpuSoldiers,  sizeof(SoldierInstance),    prev_soldier_buf[f],      prev_soldier_cpu[f],      prev_soldier_srv[f])) return false;
            if (!make_upload_sb(kMaxDustVolumes,  sizeof(DustVolumeGpu),      dust_buf[f],              dust_cpu[f],              dust_srv[f])) return false;
            if (!make_upload_sb(kMaxBonePalettes, sizeof(Mat4),               bone_palette_buf[f],      bone_palette_cpu[f],      bone_palette_srv[f])) return false;
            if (!make_upload_sb(kMaxBonePalettes, sizeof(Mat4),               prev_bone_palette_buf[f], prev_bone_palette_cpu[f], prev_bone_palette_srv[f])) return false;
            if (!make_upload_sb(kMaxGpuSoldiers,  sizeof(SoldierSkinMetaGpu), soldier_skin_meta_buf[f], soldier_skin_meta_cpu[f], soldier_skin_meta_srv[f])) return false;

            const Mat4 id = Mat4::identity();
            std::memcpy(bone_palette_cpu[f], &id, sizeof(Mat4));
            std::memcpy(prev_bone_palette_cpu[f], &id, sizeof(Mat4));
            auto* sm = reinterpret_cast<SoldierSkinMetaGpu*>(soldier_skin_meta_cpu[f]);
            for (uint32_t si = 0u; si < kMaxGpuSoldiers; ++si) {
                sm[si] = SoldierSkinMetaGpu{};
            }
        }
        return true;
    }

    // Second uv set and colour for the materials of TC levels; returns whether the mesh has them
    uint32_t BindGraphVertices(ID3D12GraphicsCommandList* cmd, const GpuMesh& gm, uint32_t lod_idx, const std::vector<GpuSubMesh>& parts) const {
        if (!tc.Active() || std::none_of(parts.begin(), parts.end(), [](const GpuSubMesh& s) { return s.graph >= 0; })) return 0u;
        const Dx12Buffer& own = gm.GraphVertices(lod_idx);
        const D3D12_VERTEX_BUFFER_VIEW vbv = own.valid()
            ? D3D12_VERTEX_BUFFER_VIEW{ own.gpu_va, static_cast<UINT>(own.size_bytes), sizeof(GraphVertexData) } : tc_graphs.NoExtra();
        cmd->IASetVertexBuffers(1, 1, &vbv);
        return own.valid() ? 1u : 0u;
    }

    void ReleaseLevelResources() {
        LoadClock::Part part("the last level leaves the graphics card", 20.0);
        ctx.WaitForGpu();
        DrainRetiredBindlessDescriptors();
        rt_scene.ClearLevelBlas();
        tc.ReleaseLevel(descs);
        tc_graphs.ReleaseLevel(descs);
        tc_ground.ReleaseLevel(descs);
        tc_fx.ReleaseLevel(descs);
        for (auto& t : level_textures) { t.Release(descs); ShowIfDue(); } // the page is drawn with nothing of the level
        level_textures.clear();
        level_tex_formats.clear();
        level_tex_has_alpha.clear();
        level_tex_avg_linear.clear();
        level_tex_avg_valid.clear();
        terrain_colormap.Release(descs);
        terrain_detail.Release(descs);
        terrain_heightmap.Release(descs);
        terrain_vb.Release(descs);
        terrain_ib.Release(descs);
        terrain_blas = UINT32_MAX;
        terrain_blas_old = false;
        undergrowth_vb.Release(descs);
        undergrowth_ib.Release(descs);
        undergrowth_inst_buf.Release(descs);
        undergrowth_atlas_tex.Release(descs);
        undergrowth_index_count = 0;
        undergrowth_instance_count = 0;
        water_vb.Release(descs);
        water_ib.Release(descs);
        scorch_vb.Release(descs);
        scorch_ib.Release(descs);
        scorch_index_count = 0;
        for (auto& m : level_meshes) { m.Release(descs); ShowIfDue(); }
        level_meshes.clear();
        for (auto& m : road_meshes) m.Release(descs);
        road_meshes.clear();
        rt_mat_lut_buf.Release(descs);
        rt_mat_lut_cpu.clear();
        placements.clear();
        veh_body_hardpoints.clear();
        veh_body_interiors.clear();
        placements_of_mesh.clear();
        placements_moved = true;
        loose_places.Clear();
        level_pieces.clear();
        partial_blas.clear();
        piece_meshes.clear();
        prev_veh_body_xf.clear();
        prev_veh_mrotor_xf.clear();
        prev_veh_trotor_xf.clear();
        prev_veh_turret_xf.clear();
        prev_veh_hp_xf.clear();
        prev_frame_soldiers.clear();
        for (auto& m : fp_weapon_meshes) m.Release(descs);
        fp_sidearm_mesh.Release(descs);
        for (auto& m : fp_base_weapon_meshes) m.Release(descs);
        for (auto& m : fp_optic_meshes) m.Release(descs);
        for (auto& m : fp_barrel_meshes) m.Release(descs);
        for (auto& m : fp_underbarrel_meshes) m.Release(descs);
        for (auto& m : gadget_meshes) m.Release(descs);
        gadget_mesh_ids.fill(-1);
        fp_arms_mesh_t1.Release(descs);
        fp_arms_mesh_t2.Release(descs);
        for (auto& m : fp_weapon_ant_meshes) m.Release(descs);
        fp_sidearm_ant_mesh.Release(descs);
        tp_sidearm_mesh.Release(descs);
        for (auto& m : fp_gadget_ant_meshes) m.Release(descs);
        fp_grenade_ant_mesh.Release(descs);
        for (auto& m : extra_weapon_meshes) m.Release(descs);
        extra_weapon_meshes.clear();
        for (auto& m : extra_weapon_ant_meshes) m.Release(descs);
        extra_weapon_ant_meshes.clear();
        extra_weapon_ant_anchors.fill(WeaponMountAnchors{});
        std::fill(std::begin(extra_weapon_1p_idx), std::end(extra_weapon_1p_idx), -1);
        std::fill(std::begin(extra_weapon_3p_idx), std::end(extra_weapon_3p_idx), -1);
        std::fill(std::begin(fp_arms_camo_tex_ids_t2), std::end(fp_arms_camo_tex_ids_t2), -1);
        prev_cam_to_world = Mat4::identity();
        for (auto& m : tp_weapon_meshes_t1) m.Release(descs);
        for (auto& m : tp_weapon_meshes_t2) m.Release(descs);
        soldier_mesh.Release(descs);
        soldier_mesh_t1.Release(descs);
        soldier_mesh_t2.Release(descs);
        for (auto& vm : soldier_variant_meshes) vm.Release(descs);
        soldier_variant_meshes.clear();
        DropPeople();
        for (auto& t : soldier_variant_map) for (auto& c : t) for (int32_t& v : c) v = -1;
        for (auto& t : soldier_camo_tex_ids) for (int32_t& c : t) c = -1;
        fallback_veh_mesh.Release(descs);
        debris_cube_mesh.Release(descs);
        grenade_mesh.Release(descs);
        parachute_mesh.Release(descs);
        flag_pole_mesh.Release(descs);
        flag_banner_mesh.Release(descs);
        rush_mcom_chassis_mesh.Release(descs);
        rush_mcom_beacon_mesh.Release(descs);
        terrain_verts_cpu.clear();
        terrain_heights_cpu.clear();
        lingering_dust.clear();
    }

    void ReleaseLevelHud() {
        ctx.WaitForGpu();
        hud_minimap_tex.Release(descs);
        hud_tc_atlas.Release(descs);
        hud_tc_map.Release(descs);
    }

#include "dx12_held.inl"
#include "dx12_people.inl"
#include "dx12_people_rays.inl"
#include "dx12_carried.inl"
#include "dx12_page.inl"

    uint32_t ResolveTexSrv(int32_t tex_idx) const {
        const auto& textures = mesh_upload_set ? *mesh_upload_set->textures : level_textures;
        if (tex_idx < 0 || static_cast<size_t>(tex_idx) >= textures.size()) return 0u;
        const auto& t = textures[static_cast<size_t>(tex_idx)];
        return (t.valid() && t.srv_index != kInvalidDescriptor) ? t.srv_index : 0u;
    }

    TextureFormat GetTexFormat(int32_t tex_idx) const {
        const auto& formats = mesh_upload_set ? mesh_upload_set->formats : level_tex_formats;
        if (tex_idx < 0 || static_cast<size_t>(tex_idx) >= formats.size()) return TextureFormat::Unknown;
        return formats[static_cast<size_t>(tex_idx)];
    }

    bool UploadGpuMesh(
        ID3D12GraphicsCommandList4* cmd,
        std::vector<ComPtr<ID3D12Resource>>& staging,
        const LoadedMesh& src,
        bool build_blas,
        uint32_t bounce_class,
        GpuMesh& out_mesh)
    {
        if (src.vertices.empty() || src.indices.empty()) return false;
        const std::vector<bool>& tex_has_alpha = mesh_upload_set ? mesh_upload_set->has_alpha : level_tex_has_alpha;
        auto has_renderable_submesh = [](const std::vector<SubMesh>& sms, size_t idx_count) -> bool {
            for (const auto& s : sms) {
                if (s.is_collision_proxy || s.index_count == 0u) continue;
                if (static_cast<size_t>(s.index_offset) + s.index_count <= idx_count) return true;
            }
            return false;
        };
        if (!has_renderable_submesh(src.submeshes, src.indices.size())) return false;
        const D3D12_RESOURCE_STATES vb_state = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        const D3D12_RESOURCE_STATES ib_state = D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        if (!CreateDefaultBufferWithData(ctx.Device(), cmd, staging, src.vertices.data(),
                                         src.vertices.size() * sizeof(MeshVertex), vb_state, out_mesh.vb, sizeof(MeshVertex))) return false;
        if (!CreateDefaultBufferWithData(ctx.Device(), cmd, staging, src.indices.data(),
                                         src.indices.size() * sizeof(uint32_t), ib_state, out_mesh.ib, sizeof(uint32_t))) {
            if (out_mesh.vb.resource) staging.push_back(out_mesh.vb.resource);
            out_mesh.vb.Release(descs);
            return false;
        }

        out_mesh.vb.stride_bytes = sizeof(MeshVertex);
        out_mesh.vb.count = static_cast<uint32_t>(src.vertices.size());
        out_mesh.ib.count = static_cast<uint32_t>(src.indices.size());
        const auto upload_graph_vertices = [&](const std::vector<GraphVertexData>& v, size_t vertices, Dx12Buffer& out) {
            if (!v.empty() && v.size() == vertices)
                CreateDefaultBufferWithData(ctx.Device(), cmd, staging, v.data(), v.size() * sizeof(GraphVertexData), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, out, sizeof(GraphVertexData));
        };
        upload_graph_vertices(src.graph_vertices, src.vertices.size(), out_mesh.graph_vb);
        if (src.skinning_valid()) {
            out_mesh.vb.srv_index = descs.AllocBindless();
            if (out_mesh.vb.srv_index != kInvalidDescriptor) {
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.Format = DXGI_FORMAT_UNKNOWN;
                srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Buffer.FirstElement = out_mesh.vb.offset / sizeof(MeshVertex);
                srv.Buffer.NumElements = out_mesh.vb.count;
                srv.Buffer.StructureByteStride = sizeof(MeshVertex);
                ctx.Device()->CreateShaderResourceView(out_mesh.vb.resource.Get(), &srv,
                                                       descs.BindlessCpu(out_mesh.vb.srv_index));
            }
            if (CreateDefaultBufferWithData(ctx.Device(), cmd, staging, src.skin_vertices.data(),
                                            src.skin_vertices.size() * sizeof(SkinVertexData), vb_state, out_mesh.skin_vb, sizeof(SkinVertexData))) {
                out_mesh.skin_vb.stride_bytes = sizeof(SkinVertexData);
                out_mesh.skin_vb.count = static_cast<uint32_t>(src.skin_vertices.size());
                out_mesh.skin_vb.srv_index = descs.AllocBindless();
                if (out_mesh.skin_vb.srv_index != kInvalidDescriptor) {
                    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                    srv.Format = DXGI_FORMAT_UNKNOWN;
                    srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    srv.Buffer.FirstElement = out_mesh.skin_vb.offset / sizeof(SkinVertexData);
                    srv.Buffer.NumElements = out_mesh.skin_vb.count;
                    srv.Buffer.StructureByteStride = sizeof(SkinVertexData);
                    ctx.Device()->CreateShaderResourceView(out_mesh.skin_vb.resource.Get(), &srv,
                                                           descs.BindlessCpu(out_mesh.skin_vb.srv_index));
                }
                out_mesh.has_skinning = true;
                out_mesh.bone_count = std::max<uint32_t>(1u, static_cast<uint32_t>(
                    !src.mesh_bone_to_skeleton.empty() ? src.mesh_bone_to_skeleton.size() : src.inv_bind_poses.size()));
                uint32_t nz = 0u;
                for (const auto& sv : src.skin_vertices) {
                    const uint32_t wsum = uint32_t(sv.bone_weights[0]) + uint32_t(sv.bone_weights[1]) +
                                          uint32_t(sv.bone_weights[2]) + uint32_t(sv.bone_weights[3]);
                    if (wsum > 0u) ++nz;
                }
                out_mesh.nonzero_skin_vertex_count = nz;
            }
        }
        out_mesh.needs_palette_mirror_x = src.needs_palette_mirror_x();
        out_mesh.has_skin_post_xform = src.has_skin_post_transform;
        if (src.has_skin_post_transform) {
            out_mesh.skin_post_xform = src.skin_post_transform;
            const Mat4 inv = src.skin_post_transform.inverse();
            bool ok = true;
            for (int r = 0; r < 4 && ok; ++r) {
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(inv.m[r][c])) {
                        ok = false;
                        break;
                    }
                }
            }
            out_mesh.skin_inv_post_xform = ok ? inv : Mat4::identity();
        }
        out_mesh.bounds = src.bounds;
        out_mesh.sways = src.sways;
        if (!out_mesh.bounds.valid()) {
            for (const auto& v : src.vertices) out_mesh.bounds.expand(v.pos);
        }
        out_mesh.rt_bounce_class = bounce_class;
        const std::string mesh_rel_name = [&]() -> std::string {
            const char* pfx = "levels/mp_subway/";
            if (src.name.size() >= 17u) {
                bool match = true;
                for (size_t i = 0u; i < 17u; ++i) {
                    char a = src.name[i];
                    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                    if (a != pfx[i]) { match = false; break; }
                }
                if (match) return src.name.substr(17u);
            }
            return src.name;
        }();
        auto has_any_substr = [](const std::string& hay, std::initializer_list<const char*> keys) -> bool {
            for (const char* k : keys) {
                if (name_contains_ci(hay, k)) return true;
            }
            return false;
        };
        auto has_any_tok = [](const std::string& hay, std::initializer_list<const char*> keys) -> bool {
            for (const char* k : keys) {
                if (has_token_ci(hay, k)) return true;
            }
            return false;
        };
        const bool mesh_mentions_foliage =
            has_any_substr(src.name, {"palm", "foliage", "vegetation", "bamboo", "cypress", "jungle", "leaves", "vine", "treeparis", "treepark", "treebush", "pottedplant", "aspen", "linden", "beech", "poplar", "eucalyptus"}) ||
            has_any_tok(src.name, {"tree", "veg", "pine", "oak", "bush", "leaf", "fern", "plant", "grass", "branch", "frond", "shrub", "hedge", "ivy", "olive"});
        const bool mesh_mentions_non_foliage =
            has_any_substr(src.name, {"tc_veh_", "vehicles/", "wirefence", "chainlink", "subwaytrain", "subwaygate", "subwaydisplay", "metrosign", "parisfacade", "storefront", "windowprotector", "metalshutter", "metaldoor", "woodenboard", "osbboard", "crowdcontrol", "fenceparc"}) ||
            has_any_tok(mesh_rel_name, {"fence", "wire", "grate", "ladder", "rail", "chain", "barbed", "cage", "gate", "antenna", "radar", "crane", "scaffold", "sign", "shutter", "door", "ticket", "subway", "window", "catwalk", "booth", "escalator", "cloth", "barricade", "board", "glass", "bridge", "hangar", "bunker", "tower", "carrier", "ship", "boat", "house", "wall", "building"});
        out_mesh.is_foliage = mesh_mentions_foliage && !mesh_mentions_non_foliage;
        out_mesh.clamp_lod0 = name_contains_ci(src.name, "sub_") ||
                              name_contains_ci(src.name, "tunnel") ||
                              name_contains_ci(src.name, "tickethall") ||
                              name_contains_ci(src.name, "ticketbooth") ||
                              name_contains_ci(src.name, "servicetunnel") ||
                              name_contains_ci(src.name, "parkentrance") ||
                              name_contains_ci(src.name, "parisstairwell") ||
                              name_contains_ci(src.name, "parisstorefront") ||
                              name_contains_ci(src.name, "escalator") ||
                              name_contains_ci(src.name, "stair") ||
                              name_contains_ci(src.name, "railstop") ||
                              name_contains_ci(src.name, "subwaytrain") ||
                              name_contains_ci(src.name, "subwaygate") ||
                              name_contains_ci(src.name, "buildingblock");
        out_mesh.has_translucent = false;

        const bool mesh_is_rotor = name_contains_ci(src.name, "rotor");
        const bool mesh_is_cockpit = name_contains_ci(src.name, "cockpit") || name_contains_ci(src.name, "1p");

        std::vector<RtGeometryRange> rt_geoms;
        std::vector<RtMaterialLutEntry> rt_entries;

        auto build_submeshes = [&](const std::vector<SubMesh>& src_sms,
                                   size_t total_indices,
                                   std::vector<GpuSubMesh>& dst_sms,
                                   bool& dst_has_translucent,
                                   std::vector<RtGeometryRange>* out_rt_geoms,
                                   std::vector<RtMaterialLutEntry>* out_rt_entries) {
            if (src_sms.empty()) {
                GpuSubMesh sm{};
                sm.index_offset = 0;
                sm.index_count = static_cast<uint32_t>(total_indices);
                dst_sms.push_back(sm);
                if (out_rt_geoms && out_rt_entries && sm.index_count >= 3u) {
                    RtGeometryRange gr{};
                    gr.index_offset = sm.index_offset;
                    gr.index_count = sm.index_count;
                    gr.opaque = !out_mesh.is_foliage;
                    out_rt_geoms->push_back(gr);

                    RtMaterialLutEntry le{};
                    le.albedo_rough = { 0.45f, 0.42f, 0.36f, sm.roughness };
                    le.emissive_flags = { 0.0f, 0.0f, 0.0f, sm.metallic };
                    out_rt_entries->push_back(le);
                }
                return;
            }
            for (const auto& s : src_sms) {
                if (s.index_count == 0u || s.is_collision_proxy) continue;
                GpuSubMesh gm{};
                gm.index_offset = s.index_offset;
                gm.index_count = s.index_count;
                gm.albedo_srv = ResolveTexSrv(s.diffuse_tex_id);
                gm.detail_srv = ResolveTexSrv(s.detail_tex_id);
                gm.detail_normal_srv = ResolveTexSrv(s.normal_tex_id);
                gm.specular_srv = ResolveTexSrv(s.specular_tex_id);
                gm.mask_srv = ResolveTexSrv(s.mask_tex_id);
                gm.camo_tile_factor = s.camo_tile_factor;
                gm.alpha_test = s.alpha_test;
                gm.normal_is_bc5 = (GetTexFormat(s.normal_tex_id) == TextureFormat::BC5);
                gm.spec_is_bc4 = (GetTexFormat(s.specular_tex_id) == TextureFormat::BC4);
                gm.normal_uses_uv1 = s.normal_uses_uv1;
                gm.normal_is_object_space = name_contains_ci(s.normal_tex_path, "_b_os") || name_contains_ci(s.normal_tex_path, "_os.");
                gm.material_class = s.material_class;
                gm.roughness_scale = (s.roughness_scale > 0.01f) ? s.roughness_scale : 1.0f;
                gm.metallic_scale = clamp_val(s.metallic_scale, 0.0f, 1.0f);
                gm.base_color = s.base_color;
                gm.is_decal_overlay = s.is_decal_overlay;
                gm.glow = s.glow;
                gm.graph = s.graph;
                gm.paint = s.paint;
                gm.wear = s.wear;

                const bool diff_has_a = (s.diffuse_tex_id >= 0 && static_cast<size_t>(s.diffuse_tex_id) < tex_has_alpha.size())
                                            ? tex_has_alpha[static_cast<size_t>(s.diffuse_tex_id)] : true;
                const bool det_has_a  = (s.detail_tex_id >= 0 && static_cast<size_t>(s.detail_tex_id) < tex_has_alpha.size())
                                            ? tex_has_alpha[static_cast<size_t>(s.detail_tex_id)] : false;
                gm.cutout_uses_detail_alpha = (s.alpha_test || s.is_decal_overlay) && (s.detail_tex_id >= 0) && !diff_has_a && det_has_a;

                const bool is_metal = (bounce_class == 2u) || name_contains_ci(s.material_name, "metal") ||
                                      name_contains_ci(s.material_name, "steel") || name_contains_ci(s.material_name, "armor");
                const bool is_glass = s.is_optic_glass || name_contains_ci(s.material_name, "glass") ||
                                      name_contains_ci(s.material_name, "canopy");
                switch (s.material_class) {
                    case MaterialClass::Painted:
                        gm.roughness = clamp_val(0.78f * gm.roughness_scale, 0.30f, 0.97f);
                        gm.metallic  = clamp_val(gm.metallic_scale * 0.05f, 0.0f, 1.0f);
                        break;
                    case MaterialClass::CarcMatte:
                        gm.roughness = clamp_val(0.84f * gm.roughness_scale, 0.54f, 0.96f);
                        gm.metallic  = clamp_val(std::max(0.08f, gm.metallic_scale), 0.0f, 0.22f);
                        break;
                    case MaterialClass::BareMetal:
                        gm.roughness = clamp_val(0.36f * gm.roughness_scale, 0.16f, 0.72f);
                        gm.metallic  = clamp_val(gm.metallic_scale > 0.05f ? gm.metallic_scale : 0.76f, 0.35f, 0.92f);
                        break;
                    case MaterialClass::Clearcoat:
                        gm.roughness = clamp_val(0.18f * gm.roughness_scale, 0.08f, 0.42f);
                        gm.metallic  = clamp_val(gm.metallic_scale > 0.05f ? gm.metallic_scale : 0.30f, 0.10f, 0.78f);
                        break;
                    case MaterialClass::Foliage:
                        gm.roughness = clamp_val(0.76f * gm.roughness_scale, 0.55f, 0.92f);
                        gm.metallic  = 0.02f;
                        break;
                    case MaterialClass::SoldierCloth:
                        gm.roughness = clamp_val(0.88f * gm.roughness_scale, 0.65f, 0.96f);
                        gm.metallic  = clamp_val(gm.metallic_scale, 0.0f, 0.10f);
                        break;
                    case MaterialClass::OpticGlass:
                        gm.roughness = 0.12f;
                        gm.metallic  = 0.10f;
                        break;
                    case MaterialClass::Wood:
                        gm.roughness = clamp_val(0.80f * gm.roughness_scale, 0.55f, 0.95f);
                        gm.metallic  = 0.02f;
                        break;
                    case MaterialClass::Concrete:
                        gm.roughness = clamp_val(0.88f * gm.roughness_scale, 0.65f, 0.96f);
                        gm.metallic  = 0.02f;
                        break;
                    case MaterialClass::Default:
                    default:
                        gm.roughness = clamp_val((is_glass ? 0.12f : (is_metal ? 0.36f : 0.76f)) * gm.roughness_scale, 0.08f, 0.96f);
                        gm.metallic  = (gm.metallic_scale > 0.01f) ? gm.metallic_scale : (is_glass ? 0.10f : (is_metal ? 0.52f : 0.04f));
                        break;
                }

                gm.alpha_cutoff = s.alpha_test ? 0.35f : 0.0f;
                const bool sub_mentions_foliage =
                    mesh_mentions_foliage ||
                    (s.material_class == MaterialClass::Foliage) ||
                    has_any_substr(s.diffuse_tex_path, {"palm", "foliage", "vegetation", "bamboo", "cypress", "jungle", "leaves", "vine"}) ||
                    has_any_substr(s.material_name, {"palm", "foliage", "leaves"}) ||
                    has_any_tok(s.diffuse_tex_path, {"tree", "veg", "pine", "oak", "bush", "leaf", "fern", "plant", "grass", "branch", "frond", "shrub", "hedge", "ivy"}) ||
                    has_any_tok(s.material_name, {"tree", "leaf", "bush", "vine"});
                const bool is_non_foliage_cutout =
                    !sub_mentions_foliage &&
                    (gm.cutout_uses_detail_alpha ||
                     mesh_mentions_non_foliage ||
                     has_any_substr(s.diffuse_tex_path, {"subway", "metrosign", "parisfacade", "storefront", "wirefence", "chainlink"}) ||
                     has_any_tok(s.diffuse_tex_path, {"fence", "wire", "grate", "ladder", "rail", "chain", "barbed", "cage", "gate", "antenna", "radar", "crane", "scaffold", "sign", "shutter", "door", "ticket", "window", "catwalk", "glass", "cloth"}) ||
                     has_any_tok(s.material_name, {"decal", "fence", "wire", "grate", "ladder", "rail", "chain", "barbed", "cage", "gate", "scaffold", "sign", "shutter", "door", "ticket", "subway", "window", "catwalk", "glass"}));
                gm.is_foliage = !gm.is_decal_overlay && !mesh_is_rotor && !mesh_is_cockpit &&
                                !is_non_foliage_cutout && sub_mentions_foliage;
                gm.double_sided = s.double_sided || gm.is_foliage;
                if (out_rt_geoms && gm.is_foliage) {
                    out_mesh.is_foliage = true;
                }

                gm.alpha_blend = s.alpha_blend;
                gm.is_rotor_blur = s.is_rotor_blur;
                gm.is_optic_glass = s.is_optic_glass;
                if (gm.is_decal_overlay) {
                    gm.alpha_blend = true;
                    gm.alpha_cutoff = 0.0f;
                    gm.is_foliage = false;
                }
                if (!gm.is_rotor_blur) {
                    const bool mentions_blur = name_contains_ci(s.material_name, "blur") || name_contains_ci(s.diffuse_tex_path, "blur");
                    const bool mentions_rotor = mesh_is_rotor || name_contains_ci(s.material_name, "rotor") || name_contains_ci(s.diffuse_tex_path, "rotor");
                    if (mentions_rotor && (mentions_blur || s.alpha_blend)) gm.is_rotor_blur = true;
                }
                if (mesh_is_cockpit && !gm.is_rotor_blur && !gm.alpha_blend && !gm.is_optic_glass) {
                    if (name_contains_ci(s.material_name, "glass") || name_contains_ci(s.material_name, "canopy") ||
                        name_contains_ci(s.material_name, "windshield") || name_contains_ci(s.diffuse_tex_path, "glass") ||
                        name_contains_ci(s.diffuse_tex_path, "canopy")) {
                        gm.alpha_blend = true;
                        gm.double_sided = true;
                    }
                }
                if (gm.is_optic_glass) {
                    gm.alpha_blend = true;
                    gm.alpha_cutoff = 0.0f;
                    gm.double_sided = true;
                }
                if (gm.is_rotor_blur) {
                    gm.alpha_blend = true;
                    gm.double_sided = true;
                }
                if (gm.alpha_blend || gm.is_rotor_blur || gm.is_optic_glass || gm.is_decal_overlay || s.material_class == MaterialClass::SightMark) {
                    dst_has_translucent = true;
                }

                if (out_rt_geoms && out_rt_entries &&
                    gm.index_count >= 3u && !gm.is_decal_overlay && !gm.alpha_blend && !gm.is_optic_glass && !gm.is_rotor_blur) {
                    RtGeometryRange gr{};
                    gr.index_offset = gm.index_offset;
                    gr.index_count = gm.index_count;
                    gr.opaque = (gm.alpha_cutoff <= 0.0f) && !gm.is_foliage;
                    out_rt_geoms->push_back(gr);

                    Vec3 avg_lin = { 0.45f, 0.42f, 0.36f };
                    if (s.diffuse_tex_id >= 0 && static_cast<size_t>(s.diffuse_tex_id) < level_tex_avg_valid.size() &&
                        level_tex_avg_valid[static_cast<size_t>(s.diffuse_tex_id)]) {
                        avg_lin = level_tex_avg_linear[static_cast<size_t>(s.diffuse_tex_id)];
                    } else if (out_mesh.is_foliage || gm.is_foliage) {
                        avg_lin = { 0.14f, 0.24f, 0.08f };
                    }
                    if (std::max({ gm.base_color.x, gm.base_color.y, gm.base_color.z }) > 0.02f) {
                        avg_lin.x *= clamp_val(gm.base_color.x, 0.0f, 1.0f);
                        avg_lin.y *= clamp_val(gm.base_color.y, 0.0f, 1.0f);
                        avg_lin.z *= clamp_val(gm.base_color.z, 0.0f, 1.0f);
                    }
                    if (s.mean_color.x >= 0.0f) avg_lin = s.mean_color; // a TC level knows better
                    avg_lin = {
                        clamp_val(avg_lin.x, 0.02f, 0.95f),
                        clamp_val(avg_lin.y, 0.02f, 0.95f),
                        clamp_val(avg_lin.z, 0.02f, 0.95f)
                    };
                    Vec3 em{};
                    if (name_contains_ci(s.material_name, "emiss") || name_contains_ci(s.material_name, "glow") ||
                        name_contains_ci(s.material_name, "neon")) {
                        em = avg_lin * 1.4f;
                    }
                    if (s.mean_color.x >= 0.0f) em = s.mean_glow;
                    RtMaterialLutEntry le{};
                    le.albedo_rough = { avg_lin.x, avg_lin.y, avg_lin.z, gm.roughness };
                    le.emissive_flags = { em.x, em.y, em.z, gm.metallic };
                    out_rt_entries->push_back(le);
                    if (!gr.opaque) {
                        tc.AddCutout(src, gm.index_offset, gm.index_count, static_cast<uint32_t>(rt_mat_lut_cpu.size() + out_rt_entries->size() - 1u),
                                      gm.alpha_cutoff > 0.0f && !gm.cutout_uses_detail_alpha ? gm.albedo_srv : kInvalidDescriptor);
                    }
                }

                dst_sms.push_back(gm);
            }
        };

        build_submeshes(src.submeshes, src.indices.size(), out_mesh.submeshes, out_mesh.has_translucent, &rt_geoms, &rt_entries);

        out_mesh.lod_count = 1u;
        const size_t max_extra = std::min<size_t>(src.extra_lods.size(), 3u);
        for (size_t li = 0u; li < max_extra; ++li) {
            const MeshLodLevel& slod = src.extra_lods[li];
            if (!slod.valid() || !has_renderable_submesh(slod.submeshes, slod.indices.size())) continue;
            GpuMeshLod& dlod = out_mesh.extra_lods[li];
            if (!CreateDefaultBufferWithData(ctx.Device(), cmd, staging, slod.vertices.data(),
                                             slod.vertices.size() * sizeof(MeshVertex), vb_state, dlod.vb, sizeof(MeshVertex))) {
                continue;
            }
            if (!CreateDefaultBufferWithData(ctx.Device(), cmd, staging, slod.indices.data(),
                                             slod.indices.size() * sizeof(uint32_t), ib_state, dlod.ib, sizeof(uint32_t))) {
                if (dlod.vb.resource) staging.push_back(dlod.vb.resource);
                dlod.vb.Release(descs);
                continue;
            }
            dlod.vb.stride_bytes = sizeof(MeshVertex);
            dlod.vb.count = static_cast<uint32_t>(slod.vertices.size());
            dlod.ib.count = static_cast<uint32_t>(slod.indices.size());
            upload_graph_vertices(slod.graph_vertices, slod.vertices.size(), dlod.graph_vb);
            if (slod.skinning_valid() &&
                CreateDefaultBufferWithData(ctx.Device(), cmd, staging, slod.skin_vertices.data(),
                                            slod.skin_vertices.size() * sizeof(SkinVertexData), vb_state, dlod.skin_vb, sizeof(SkinVertexData))) {
                dlod.skin_vb.stride_bytes = sizeof(SkinVertexData);
                dlod.skin_vb.count = static_cast<uint32_t>(slod.skin_vertices.size());
                dlod.has_skinning = true;
            }
            build_submeshes(slod.submeshes, slod.indices.size(), dlod.submeshes, dlod.has_translucent, nullptr, nullptr);
            if (dlod.valid()) {
                ++out_mesh.lod_count;
            } else {
                if (dlod.vb.resource) staging.push_back(dlod.vb.resource);
                if (dlod.ib.resource) staging.push_back(dlod.ib.resource);
                if (dlod.skin_vb.resource) staging.push_back(dlod.skin_vb.resource);
                dlod.Release(descs);
            }
        }

        out_mesh.rt_geometries = rt_geoms;
        if (build_blas && ctx.Caps().supports_dxr11 && !rt_geoms.empty()) {
            RtMeshSource rms{};
            rms.vb_va = out_mesh.vb.gpu_va;
            rms.vertex_count = out_mesh.vb.count;
            rms.vertex_stride = sizeof(MeshVertex);
            rms.ib_va = out_mesh.ib.gpu_va;
            rms.index_count = out_mesh.ib.count;
            rms.opaque = !out_mesh.is_foliage;
            rms.geometries = std::move(rt_geoms);
            const size_t lut_start = rt_mat_lut_cpu.size();
            rt_mat_lut_cpu.insert(rt_mat_lut_cpu.end(), rt_entries.begin(), rt_entries.end());
            out_mesh.rt_lut_base = static_cast<uint32_t>(lut_start);
            out_mesh.blas_index = rt_scene.BuildBlas(ctx.Device(), cmd, staging, rms);
            if (out_mesh.blas_index == UINT32_MAX) {
                rt_mat_lut_cpu.resize(lut_start);
                out_mesh.rt_lut_base = 0u;
            }
        } else if (out_mesh.has_skinning && !rt_entries.empty() && !mesh_upload_set) { // held items are not in the ray-traced scene
            const size_t lut_start = rt_mat_lut_cpu.size();
            rt_mat_lut_cpu.insert(rt_mat_lut_cpu.end(), rt_entries.begin(), rt_entries.end());
            out_mesh.rt_lut_base = static_cast<uint32_t>(lut_start);
        }
        return true;
    }

    bool LoadLevelAssets(const LoadedLevel& level) {
        ReleaseLevelResources();
        std::vector<ComPtr<ID3D12Resource>> staging;
        Dx12LevelUpload upload;
        auto* cmd = upload.Begin(ctx);
        if (!cmd) return false;

        LoadClock::Steps steps;
        steps.Next("pictures");
        // 1. Upload ALL real TC2/AIX2/TC DDS/FB2 textures into Bindless Heap + probe alpha & linear avg albedo (R1.3 / R2.3)
        level_textures.resize(level.textures.size());
        level_tex_formats.resize(level.textures.size(), TextureFormat::Unknown);
        level_tex_has_alpha.assign(level.textures.size(), false);
        level_tex_avg_linear.assign(level.textures.size(), Vec3{ 0.45f, 0.42f, 0.36f });
        level_tex_avg_valid.assign(level.textures.size(), false);
        for (size_t i = 0; i < level.textures.size(); ++i) {
            level_tex_formats[i] = level.textures[i].format;
            if (level.textures[i].valid()) {
                bool has_a = false;
                Vec3 avg_lin{ 0.45f, 0.42f, 0.36f };
                bool avg_ok = false;
                ProbeTextureAlphaAndAvgColor(level.textures[i], has_a, avg_lin, avg_ok);
                level_tex_has_alpha[i] = has_a;
                level_tex_avg_linear[i] = avg_lin;
                level_tex_avg_valid[i] = avg_ok;
                CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, level.textures[i], level_textures[i]);
            }
        }

        steps.Next("ground");
        // 2. Terrain heightfield mesh (runtime >=513x513) + heightmap SRV + TC2 colormap/detail SRVs + Terrain BLAS!
        cached_terrain = level.terrain;
        map_sun_dir = normalize(level.terrain.sun_dir, map_sun_dir);
        terrain_world_x = std::max(64.0f, level.terrain.world_size_x);
        terrain_world_z = std::max(64.0f, level.terrain.world_size_z);
        water_height = level.terrain.water_height;
        terrain_gw = std::clamp<uint32_t>(level.terrain.width > 0u ? level.terrain.width : kMinTerrainGridN,
                                          kMinTerrainGridN, kMaxTerrainGridN);
        terrain_gh = std::clamp<uint32_t>(level.terrain.height > 0u ? level.terrain.height : kMinTerrainGridN,
                                          kMinTerrainGridN, kMaxTerrainGridN);

        if (level.terrain.colormap.valid()) {
            CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, level.terrain.colormap, terrain_colormap);
        }
        if (level.terrain.detail_tex.valid()) {
            CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, level.terrain.detail_tex, terrain_detail);
        } else if (level.terrain.detailmap.valid()) {
            CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, level.terrain.detailmap, terrain_detail);
        } else {
            const uint8_t neutral_det[4 * 4 * 4] = {
                128,128,128,255, 132,130,126,255, 124,126,128,255, 128,128,128,255,
                126,128,130,255, 128,128,128,255, 130,128,124,255, 126,126,128,255,
                130,126,124,255, 126,128,130,255, 128,128,128,255, 132,130,126,255,
                128,128,128,255, 124,126,128,255, 130,128,124,255, 128,128,128,255
            };
            CreateTexture2DRGBA8(ctx.Device(), cmd, descs, staging, 4u, 4u, neutral_det, false, terrain_detail);
        }

        terrain_heights_cpu.assign(static_cast<size_t>(terrain_gw) * terrain_gh, water_height);
        terrain_verts_cpu.resize(static_cast<size_t>(terrain_gw) * terrain_gh);
        for (uint32_t z = 0; z < terrain_gh; ++z) {
            const float v = static_cast<float>(z) / static_cast<float>(terrain_gh - 1u);
            const float wz = (0.5f - v) * terrain_world_z;
            for (uint32_t x = 0; x < terrain_gw; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(terrain_gw - 1u);
                const float wx = (u - 0.5f) * terrain_world_x;
                const float h = level.terrain.valid() ? level.terrain.sample_height(wx, wz) : 0.0f;
                const Vec3 n = level.terrain.valid() ? level.terrain.sample_normal(wx, wz) : Vec3{ 0, 1, 0 };
                const size_t idx = static_cast<size_t>(z) * terrain_gw + x;
                terrain_heights_cpu[idx] = h;
                terrain_verts_cpu[idx] = { { wx, h, wz }, n, { u, 1.0f - v } };
            }
        }
        CreateTexture2DFloat32(ctx.Device(), cmd, descs, staging, terrain_gw, terrain_gh, terrain_heights_cpu.data(), terrain_heightmap);

        std::vector<uint32_t> tinds;
        tinds.reserve(static_cast<size_t>(terrain_gw - 1u) * (terrain_gh - 1u) * 6u);
        for (uint32_t z = 0; z < terrain_gh - 1u; ++z) {
            for (uint32_t x = 0; x < terrain_gw - 1u; ++x) {
                const uint32_t i00 = z * terrain_gw + x;
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = i00 + terrain_gw;
                const uint32_t i11 = i01 + 1u;
                if (level.terrain.is_open(terrain_heights_cpu[i00], terrain_heights_cpu[i10], terrain_heights_cpu[i01], terrain_heights_cpu[i11])) continue;
                for (const uint32_t i : { i00, i10, i01, i10, i11, i01 }) tinds.push_back(i);
            }
        }
        if (tinds.empty()) {
            tinds.push_back(0u); tinds.push_back(0u); tinds.push_back(0u);
        }
        terrain_index_count = static_cast<uint32_t>(tinds.size());
        const D3D12_RESOURCE_STATES vb_rt = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        const D3D12_RESOURCE_STATES ib_rt = D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        CreateDefaultBufferWithData(ctx.Device(), cmd, staging, terrain_verts_cpu.data(), terrain_verts_cpu.size() * sizeof(TerrainVertex), vb_rt, terrain_vb);
        CreateDefaultBufferWithData(ctx.Device(), cmd, staging, tinds.data(), tinds.size() * sizeof(uint32_t), ib_rt, terrain_ib);
        terrain_vb.stride_bytes = sizeof(TerrainVertex);
        terrain_vb.count = static_cast<uint32_t>(terrain_verts_cpu.size());
        terrain_ib.count = terrain_index_count;

        if (ctx.Caps().supports_dxr11) {
            RtMeshSource trms{};
            trms.vb_va = terrain_vb.gpu_va;
            trms.vertex_count = terrain_vb.count;
            trms.vertex_stride = sizeof(TerrainVertex);
            trms.ib_va = terrain_ib.gpu_va;
            trms.index_count = terrain_index_count;
            trms.opaque = true;
            trms.moves = level.tc_graphs && level.tc_graphs->ground.material >= 0;
            terrain_blas = rt_scene.BuildBlas(ctx.Device(), cmd, staging, trms);
        }

        // 3. Ocean Water Plane (subdivided 96x96 grid spanning 4096m around the island!)
        water_index_count = 0u;
        if (level.terrain.valid() && level.terrain.water_height >= level.terrain.min_height - 50.0f) {
            constexpr uint32_t kWN = 97u;
            const float wspan = std::max(terrain_world_x, terrain_world_z) * 3.0f;
            std::vector<WaterVertex> wv(kWN * kWN);
            for (uint32_t z = 0; z < kWN; ++z) {
                float vz = static_cast<float>(z) / static_cast<float>(kWN - 1u);
                for (uint32_t x = 0; x < kWN; ++x) {
                    float ux = static_cast<float>(x) / static_cast<float>(kWN - 1u);
                    wv[z * kWN + x] = { { (ux - 0.5f) * wspan, water_height, (0.5f - vz) * wspan }, { ux, vz } };
                }
            }
            std::vector<uint32_t> wi;
            wi.reserve((kWN - 1u) * (kWN - 1u) * 6u);
            for (uint32_t z = 0; z < kWN - 1u; ++z) {
                for (uint32_t x = 0; x < kWN - 1u; ++x) {
                    uint32_t i00 = z * kWN + x, i10 = i00 + 1u, i01 = i00 + kWN, i11 = i01 + 1u;
                    wi.push_back(i00); wi.push_back(i10); wi.push_back(i01);
                    wi.push_back(i10); wi.push_back(i11); wi.push_back(i01);
                }
            }
            water_index_count = static_cast<uint32_t>(wi.size());
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, wv.data(), wv.size() * sizeof(WaterVertex),
                                        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, water_vb);
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, wi.data(), wi.size() * sizeof(uint32_t),
                                        D3D12_RESOURCE_STATE_INDEX_BUFFER, water_ib);
        }

        // 3b. Swaying Grass & Tropical Undergrowth (3-plane tuft + atlas + StructuredBuffer<UndergrowthInstance>)
        {
            std::vector<TerrainVertex> uverts;
            std::vector<uint32_t> uidx;
            const float half_w = 0.52f;
            const float height_h = 0.92f;
            for (int p = 0; p < 3; ++p) {
                const float a = static_cast<float>(p) * (kPi / 3.0f);
                const float cx = std::cos(a);
                const float sz = std::sin(a);
                const float nx = -sz;
                const float nz = cx;
                const uint32_t base = static_cast<uint32_t>(uverts.size());
                uverts.push_back({{-cx * half_w, 0.0f, -sz * half_w}, {nx, 0.45f, nz}, {0.0f, 1.0f}});
                uverts.push_back({{ cx * half_w, 0.0f,  sz * half_w}, {nx, 0.45f, nz}, {1.0f, 1.0f}});
                uverts.push_back({{ cx * half_w * 1.12f, height_h, sz * half_w * 1.12f}, {nx, 0.85f, nz}, {1.0f, 0.0f}});
                uverts.push_back({{-cx * half_w * 1.12f, height_h, -sz * half_w * 1.12f}, {nx, 0.85f, nz}, {0.0f, 0.0f}});
                uidx.push_back(base + 0u); uidx.push_back(base + 1u); uidx.push_back(base + 2u);
                uidx.push_back(base + 0u); uidx.push_back(base + 2u); uidx.push_back(base + 3u);
            }
            undergrowth_index_count = static_cast<uint32_t>(uidx.size());
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, uverts.data(), uverts.size() * sizeof(TerrainVertex),
                                        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, undergrowth_vb);
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, uidx.data(), uidx.size() * sizeof(uint32_t),
                                        D3D12_RESOURCE_STATE_INDEX_BUFFER, undergrowth_ib);

            if (level.terrain.undergrowth_atlas.valid() &&
                CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, level.terrain.undergrowth_atlas, undergrowth_atlas_tex)) {
                if (level.terrain.undergrowth_atlas.width >= level.terrain.undergrowth_atlas.height * 2u) {
                    undergrowth_atlas_cols = 4.0f;
                    undergrowth_atlas_rows = 1.0f;
                } else {
                    undergrowth_atlas_cols = 2.0f;
                    undergrowth_atlas_rows = 2.0f;
                }
            } else {
                constexpr uint32_t kAtlasSize = 512u;
                auto u_rgba = BuildProceduralUndergrowthAtlasRGBA8Dx12(kAtlasSize);
                CreateTexture2DRGBA8(ctx.Device(), cmd, descs, staging, kAtlasSize, kAtlasSize, u_rgba.data(), false, undergrowth_atlas_tex);
                undergrowth_atlas_cols = 2.0f;
                undergrowth_atlas_rows = 2.0f;
            }

            undergrowth_instance_count = 0u;
            if (!level.terrain.undergrowth_instances.empty()) {
                const uint32_t ug_cnt = static_cast<uint32_t>(std::min<size_t>(level.terrain.undergrowth_instances.size(), 100000u));
                if (CreateStructuredBufferWithData(ctx.Device(), cmd, descs, staging,
                                                   SortedByDecoration(level.terrain.undergrowth_instances, ug_cnt).data(),
                                                   ug_cnt, sizeof(UndergrowthInstance), undergrowth_inst_buf)) {
                    undergrowth_instance_count = ug_cnt;
                }
            }
        }

        // 3c. R2.5: 7x7 Subdivided Terrain-Conforming Scorch Crater Grid (49 verts, 216 indices)
        {
            std::vector<Vec2> sverts(49u);
            for (uint32_t r = 0; r < 7u; ++r) {
                const float fy = -1.0f + 2.0f * (static_cast<float>(r) / 6.0f);
                for (uint32_t c = 0; c < 7u; ++c) {
                    const float fx = -1.0f + 2.0f * (static_cast<float>(c) / 6.0f);
                    sverts[r * 7u + c] = { fx, fy };
                }
            }
            std::vector<uint16_t> sinds;
            sinds.reserve(216u);
            for (uint16_t r = 0; r < 6u; ++r) {
                for (uint16_t c = 0; c < 6u; ++c) {
                    const uint16_t i00 = static_cast<uint16_t>(r * 7u + c);
                    const uint16_t i10 = static_cast<uint16_t>(i00 + 1u);
                    const uint16_t i01 = static_cast<uint16_t>(i00 + 7u);
                    const uint16_t i11 = static_cast<uint16_t>(i01 + 1u);
                    sinds.push_back(i00); sinds.push_back(i10); sinds.push_back(i01);
                    sinds.push_back(i10); sinds.push_back(i11); sinds.push_back(i01);
                }
            }
            scorch_index_count = static_cast<uint32_t>(sinds.size());
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, sverts.data(), sverts.size() * sizeof(Vec2),
                                        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, scorch_vb);
            CreateDefaultBufferWithData(ctx.Device(), cmd, staging, sinds.data(), sinds.size() * sizeof(uint16_t),
                                        D3D12_RESOURCE_STATE_INDEX_BUFFER, scorch_ib);
            scorch_vb.stride_bytes = sizeof(Vec2);
            scorch_vb.count = static_cast<uint32_t>(sverts.size());
            scorch_ib.count = scorch_index_count;
        }

        steps.Next("meshes");
        // 4. Upload ALL real TC2/AIX2 LoadedLevel::meshes (statics, vehicles, rotors, turrets, cockpits) + build DXR 1.1 BLAS!
        level_meshes.resize(level.meshes.size());
        for (size_t i = 0; i < level.meshes.size(); ++i) {
            const auto& sm = level.meshes[i];
            if (!sm.valid()) continue;
            const bool is_fol = name_contains_ci(sm.name, "palm") || has_token_ci(sm.name, "tree") || name_contains_ci(sm.name, "bush");
            const bool is_veh = name_contains_ci(sm.name, "tc_veh_") || name_contains_ci(sm.name, "vehicles/") ||
                                name_contains_ci(sm.name, "air") || name_contains_ci(sm.name, "tnk") ||
                                name_contains_ci(sm.name, "jeep") || name_contains_ci(sm.name, "heli") ||
                                name_contains_ci(sm.name, "ahe_") || name_contains_ci(sm.name, "usthe");
            const uint32_t bounce_cls = is_fol ? 3u : (is_veh ? 2u : 1u);
            UploadGpuMesh(cmd, staging, sm, true, bounce_cls, level_meshes[i]);
        }

        // 4b. R1.2: Upload Terrain-Draped PBR Roads sorted by priority ascending (no BLAS)
        if (!level.road_meshes.empty()) {
            std::vector<size_t> road_order(level.road_meshes.size());
            for (size_t ri = 0; ri < road_order.size(); ++ri) road_order[ri] = ri;
            std::stable_sort(road_order.begin(), road_order.end(), [&](size_t a, size_t b) {
                return level.road_meshes[a].priority < level.road_meshes[b].priority;
            });
            road_meshes.reserve(road_order.size());
            for (size_t ridx : road_order) {
                const auto& rm = level.road_meshes[ridx];
                if (!rm.mesh.valid()) continue;
                GpuMesh gm{};
                if (UploadGpuMesh(cmd, staging, rm.mesh, false, 1u, gm)) {
                    road_meshes.push_back(std::move(gm));
                }
            }
        }

        steps.Next("placements");
        // Map StaticPlacements (each references LoadedLevel::meshes[pl.mesh_id]) + R2.1 default_hidden ruins
        placements.reserve(level.static_placements.size());
        piece_masks.Reset(InitialPieceMasks(level));
        movers = InitialMovers(level, true);
        piece_meshes.clear();
        std::vector<int32_t> placement_to_gpu(level.static_placements.size(), -1);
        for (size_t i = 0; i < level.static_placements.size(); ++i) {
            const auto& pl = level.static_placements[i];
            if (pl.collider_only) continue;
            const int32_t shown = pl.ShownMesh();
            if (shown < 0 || static_cast<size_t>(shown) >= level_meshes.size()) continue;
            if (!level_meshes[static_cast<size_t>(shown)].valid()) continue;
            StaticPlacementGpu g{};
            g.mesh_idx = static_cast<uint32_t>(shown);
            g.world = pl.transform;
            g.pos = pl.pos;
            g.scale_max = std::max({ std::fabs(pl.scale.x), std::fabs(pl.scale.y), std::fabs(pl.scale.z), 1.0f });
            g.is_foliage = level_meshes[g.mesh_idx].is_foliage;
            g.is_building = !g.is_foliage;
            g.default_hidden = false;
            g.destructible_idx = static_cast<int32_t>(i);
            if (pl.destruct_type >= 0 && level.destruction.types[static_cast<size_t>(pl.destruct_type)].breakable &&
                piece_meshes.find(g.mesh_idx) == piece_meshes.end()) {
                const LoadedMesh& lm = level.meshes[g.mesh_idx];
                PieceMesh pm;
                pm.indices = lm.indices;
                pm.piece.reserve(lm.vertices.size());
                for (const MeshVertex& v : lm.vertices) pm.piece.push_back(static_cast<uint8_t>(DecodePieceTag(v.tangent.w)));
                piece_meshes.emplace(g.mesh_idx, std::move(pm));
            }
            placement_to_gpu[i] = static_cast<int32_t>(placements.size());
            placements.push_back(g);
        }
        mover_at.clear();
        for (const LevelMovers::Object& o : movers.objects) {
            const int32_t gi = placement_to_gpu[o.how.placement];
            if (gi >= 0) placements[static_cast<size_t>(gi)].mover = static_cast<int32_t>(mover_at.size());
            mover_at.push_back(gi);
        }
        auto mark_ruin_hidden = [&](int32_t pl_idx) {
            if (pl_idx >= 0 && static_cast<size_t>(pl_idx) < placement_to_gpu.size()) {
                const int32_t gi = placement_to_gpu[static_cast<size_t>(pl_idx)];
                if (gi >= 0 && static_cast<size_t>(gi) < placements.size()) {
                    placements[static_cast<size_t>(gi)].default_hidden = true;
                }
            }
        };
        mark_ruin_hidden(level.destruction_lab.bay1_ruin_placement);
        for (const auto& pair : level.map_ruin_swaps) {
            mark_ruin_hidden(pair.ruin_placement);
        }

        // 4c. F-R3d & F-R4: Cache body_mesh_id -> interior_mesh_id & hardpoints from all 23 VehicleMeshSets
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

        steps.Next("people, things in hands");
        // 5. Upload real TC/TC2 1P & 3P Handheld Weapon Meshes (per KitId) + F-R3b WeaponMountAnchors!
        for (size_t k = 0; k < static_cast<size_t>(KitId::Count); ++k) {
            fp_sight_anchor[k] = { 0.0f, 0.075f, 0.02f };
            fp_sight_rear_z[k] = -0.02f;
            fp_has_optic_lens[k] = false;
            fp_mount_anchors[k] = DefaultWeaponMountAnchors(static_cast<KitId>(k));
            if (level.fp_weapon_meshes[k].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_weapon_meshes[k], false, 2u, fp_weapon_meshes[k]);
                // Authentic matte anodized aluminum / parkerized gunmetal (not shiny chrome!)
                for (auto& sm : fp_weapon_meshes[k].submeshes) {
                    if (!sm.is_optic_glass) {
                        sm.roughness = 0.54f;
                        sm.metallic = 0.18f;
                    }
                }
                if (level.fp_weapon_meshes[k].has_explicit_sight) {
                    fp_sight_anchor[k] = level.fp_weapon_meshes[k].fp_sight_anchor;
                    fp_sight_rear_z[k] = level.fp_weapon_meshes[k].fp_sight_rear_z;
                    fp_has_optic_lens[k] = level.fp_weapon_meshes[k].fp_has_optic_lens;
                } else {
                    const AABB& wb = level.fp_weapon_meshes[k].bounds;
                    fp_sight_anchor[k] = { 0.0f, wb.max_pt.y - 0.015f, (wb.min_pt.z + wb.max_pt.z) * 0.25f };
                    fp_sight_rear_z[k] = fp_sight_anchor[k].z - 0.05f;
                }
                if (level.fp_mount_anchors[k].valid) {
                    fp_mount_anchors[k] = level.fp_mount_anchors[k];
                } else if (level.fp_weapon_meshes[k].mount_anchors.valid) {
                    fp_mount_anchors[k] = level.fp_weapon_meshes[k].mount_anchors;
                } else {
                    fp_mount_anchors[k] = ComputeWeaponMountAnchors(level.fp_weapon_meshes[k], fp_sight_anchor[k]);
                }
            } else if (level.fp_mount_anchors[k].valid) {
                fp_mount_anchors[k] = level.fp_mount_anchors[k];
            }
            if (k == 0u) LoadCarried(cmd, staging, level);
            if (k == 0u) parachute_mesh_id = level.parachute_mesh_id;
            if (level.tp_weapon_meshes_t1[k].valid()) {
                UploadGpuMesh(cmd, staging, level.tp_weapon_meshes_t1[k], false, 2u, tp_weapon_meshes_t1[k]);
                for (auto& sm : tp_weapon_meshes_t1[k].submeshes) { sm.roughness = 0.54f; sm.metallic = 0.20f; }
            }
            if (level.tp_weapon_meshes_t2[k].valid()) {
                UploadGpuMesh(cmd, staging, level.tp_weapon_meshes_t2[k], false, 2u, tp_weapon_meshes_t2[k]);
                for (auto& sm : tp_weapon_meshes_t2[k].submeshes) { sm.roughness = 0.54f; sm.metallic = 0.20f; }
            }
            // Sprint 64: Clean base 1P rifles (for mounting custom TC optics & barrel/underbarrel attachments!)
            fp_base_sight_anchor[k] = fp_sight_anchor[k];
            fp_base_sight_rear_z[k] = fp_sight_rear_z[k];
            fp_base_mount_anchors[k] = fp_mount_anchors[k];
            if (level.fp_base_weapon_meshes[k].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_base_weapon_meshes[k], false, 2u, fp_base_weapon_meshes[k]);
                for (auto& sm : fp_base_weapon_meshes[k].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.54f; sm.metallic = 0.20f; }
                }
                if (level.fp_base_weapon_meshes[k].has_explicit_sight) {
                    fp_base_sight_anchor[k] = level.fp_base_weapon_meshes[k].fp_sight_anchor;
                    fp_base_sight_rear_z[k] = level.fp_base_weapon_meshes[k].fp_sight_rear_z;
                } else {
                    const AABB& wb = fp_base_weapon_meshes[k].bounds;
                    fp_base_sight_anchor[k] = { 0.0f, wb.max_pt.y - 0.010f, (wb.min_pt.z + wb.max_pt.z) * 0.25f };
                    fp_base_sight_rear_z[k] = fp_base_sight_anchor[k].z - 0.06f;
                }
                if (level.fp_base_weapon_meshes[k].mount_anchors.valid) {
                    fp_base_mount_anchors[k] = level.fp_base_weapon_meshes[k].mount_anchors;
                } else {
                    fp_base_mount_anchors[k] = ComputeWeaponMountAnchors(level.fp_base_weapon_meshes[k], fp_base_sight_anchor[k]);
                }
            }
        }

        // 5b. Sprint 64: Upload TC M9 Sidearm, Standalone Optics[7], Barrels[3], Underbarrels[4] & Class Gadgets[12]!
        if (level.fp_sidearm_mesh.valid()) {
            UploadGpuMesh(cmd, staging, level.fp_sidearm_mesh, false, 2u, fp_sidearm_mesh);
            for (auto& sm : fp_sidearm_mesh.submeshes) {
                if (!sm.is_optic_glass) { sm.roughness = 0.46f; sm.metallic = 0.28f; }
            }
            if (level.fp_sidearm_mesh.has_explicit_sight) {
                fp_sidearm_sight_anchor = level.fp_sidearm_mesh.fp_sight_anchor;
                fp_sidearm_sight_rear_z = level.fp_sidearm_mesh.fp_sight_rear_z;
            } else {
                const AABB& sb = fp_sidearm_mesh.bounds;
                fp_sidearm_sight_anchor = { 0.0f, sb.max_pt.y - 0.008f, (sb.min_pt.z + sb.max_pt.z) * 0.35f };
                fp_sidearm_sight_rear_z = sb.min_pt.z;
            }
        }
        for (size_t oi = 0; oi < kOpticSlots; ++oi) {
            fp_optic_sight_anchor[oi] = { 0.0f, 0.036f, 0.0f };
            fp_optic_sight_rear_z[oi] = -0.05f;
            fp_optic_has_lens[oi] = false;
            if (level.fp_optic_meshes[oi].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_optic_meshes[oi], false, 2u, fp_optic_meshes[oi]);
                for (auto& sm : fp_optic_meshes[oi].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.48f; sm.metallic = 0.24f; }
                }
                if (level.fp_optic_meshes[oi].has_explicit_sight) {
                    fp_optic_sight_anchor[oi] = level.fp_optic_meshes[oi].fp_sight_anchor;
                    fp_optic_sight_rear_z[oi] = level.fp_optic_meshes[oi].fp_sight_rear_z;
                    fp_optic_has_lens[oi] = level.fp_optic_meshes[oi].fp_has_optic_lens;
                } else {
                    const AABB& ob = fp_optic_meshes[oi].bounds;
                    fp_optic_sight_anchor[oi] = { 0.0f, ob.min_pt.y + (ob.max_pt.y - ob.min_pt.y) * 0.58f, 0.0f };
                    fp_optic_sight_rear_z[oi] = ob.min_pt.z;
                }
            }
        }
        for (size_t bi = 0; bi < kBarrelSlots; ++bi) {
            if (level.fp_barrel_meshes[bi].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_barrel_meshes[bi], false, 2u, fp_barrel_meshes[bi]);
                for (auto& sm : fp_barrel_meshes[bi].submeshes) { sm.roughness = 0.46f; sm.metallic = 0.32f; }
            }
        }
        for (size_t ui = 0; ui < kUnderbarrelSlots; ++ui) {
            if (level.fp_underbarrel_meshes[ui].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_underbarrel_meshes[ui], false, 2u, fp_underbarrel_meshes[ui]);
                for (auto& sm : fp_underbarrel_meshes[ui].submeshes) { sm.roughness = 0.52f; sm.metallic = 0.22f; }
            }
        }
        for (size_t gi = 0; gi < static_cast<size_t>(KitGadgetId::Count); ++gi) {
            gadget_mesh_ids[gi] = level.gadget_mesh_ids[gi];
            if (level.gadget_meshes[gi].valid()) {
                UploadGpuMesh(cmd, staging, level.gadget_meshes[gi], false, 2u, gadget_meshes[gi]);
                for (auto& sm : gadget_meshes[gi].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.56f; sm.metallic = 0.18f; }
                }
            }
        }
        if (level.tp_sidearm_mesh.valid()) {
            UploadGpuMesh(cmd, staging, level.tp_sidearm_mesh, false, 2u, tp_sidearm_mesh);
            for (auto& sm : tp_sidearm_mesh.submeshes) {
                if (!sm.is_optic_glass) { sm.roughness = 0.46f; sm.metallic = 0.28f; }
            }
        }
        // M4 F8/F9/F10: Upload 1P Gloved Arms, ANT 1P Weapons/Gadgets & B2K+CQ+Carbine Weapons
        if (level.fp_arms_mesh_t1.valid()) {
            UploadGpuMesh(cmd, staging, level.fp_arms_mesh_t1, false, 1u, fp_arms_mesh_t1);
        }
        if (level.fp_arms_mesh_t2.valid()) {
            UploadGpuMesh(cmd, staging, level.fp_arms_mesh_t2, false, 1u, fp_arms_mesh_t2);
        }
        std::memcpy(fp_arms_camo_tex_ids_t2, level.fp_arms_camo_tex_ids_t2, sizeof(fp_arms_camo_tex_ids_t2));
        for (size_t ki = 0u; ki < static_cast<size_t>(KitId::Count); ++ki) {
            if (level.fp_weapon_ant_meshes[ki].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_weapon_ant_meshes[ki], false, 2u, fp_weapon_ant_meshes[ki]);
                for (auto& sm : fp_weapon_ant_meshes[ki].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.50f; sm.metallic = 0.24f; }
                }
            }
        }
        if (level.fp_sidearm_ant_mesh.valid()) {
            UploadGpuMesh(cmd, staging, level.fp_sidearm_ant_mesh, false, 2u, fp_sidearm_ant_mesh);
            for (auto& sm : fp_sidearm_ant_mesh.submeshes) {
                if (!sm.is_optic_glass) { sm.roughness = 0.46f; sm.metallic = 0.28f; }
            }
        }
        for (size_t gi = 0u; gi < static_cast<size_t>(KitGadgetId::Count); ++gi) {
            if (level.fp_gadget_ant_meshes[gi].valid()) {
                UploadGpuMesh(cmd, staging, level.fp_gadget_ant_meshes[gi], false, 2u, fp_gadget_ant_meshes[gi]);
                for (auto& sm : fp_gadget_ant_meshes[gi].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.56f; sm.metallic = 0.18f; }
                }
            }
        }
        if (level.fp_grenade_ant_mesh.valid()) {
            UploadGpuMesh(cmd, staging, level.fp_grenade_ant_mesh, false, 2u, fp_grenade_ant_mesh);
        }
        extra_weapon_meshes.resize(level.extra_weapon_meshes.size());
        for (size_t ei = 0u; ei < level.extra_weapon_meshes.size(); ++ei) {
            if (level.extra_weapon_meshes[ei].valid()) {
                UploadGpuMesh(cmd, staging, level.extra_weapon_meshes[ei], false, 2u, extra_weapon_meshes[ei]);
                for (auto& sm : extra_weapon_meshes[ei].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.50f; sm.metallic = 0.24f; }
                }
            }
        }
        extra_weapon_ant_meshes.resize(level.extra_weapon_ant_meshes.size());
        for (size_t ei = 0u; ei < level.extra_weapon_ant_meshes.size(); ++ei) {
            if (level.extra_weapon_ant_meshes[ei].valid()) {
                UploadGpuMesh(cmd, staging, level.extra_weapon_ant_meshes[ei], false, 2u, extra_weapon_ant_meshes[ei]);
                for (auto& sm : extra_weapon_ant_meshes[ei].submeshes) {
                    if (!sm.is_optic_glass) { sm.roughness = 0.50f; sm.metallic = 0.24f; }
                }
            }
        }
        for (size_t pw = 0u; pw < static_cast<size_t>(PrimaryWeaponId::Count); ++pw) {
            extra_weapon_1p_idx[pw] = level.extra_weapon_1p_idx[pw];
            extra_weapon_3p_idx[pw] = level.extra_weapon_3p_idx[pw];
            extra_weapon_ant_anchors[pw] = level.extra_weapon_ant_anchors[pw];
        }

        // 6. Real TC Modular Soldiers (US Marine & RU Spetsnaz) + Fallback + Debris + Grenade + Parachute
        {
            LoadedMesh sm = BuildArticulatedSoldierMesh();
            UploadGpuMesh(cmd, staging, sm, false, 1u, soldier_mesh);
            if (level.soldier_mesh_t1.valid()) {
                UploadGpuMesh(cmd, staging, level.soldier_mesh_t1, false, 1u, soldier_mesh_t1);
            }
            if (level.soldier_mesh_t2.valid()) {
                UploadGpuMesh(cmd, staging, level.soldier_mesh_t2, false, 1u, soldier_mesh_t2);
            }
            soldier_variant_meshes.resize(level.soldier_variant_meshes.size());
            for (size_t vi = 0u; vi < level.soldier_variant_meshes.size(); ++vi) {
                if (level.soldier_variant_meshes[vi].valid()) {
                    UploadGpuMesh(cmd, staging, level.soldier_variant_meshes[vi], false, 1u, soldier_variant_meshes[vi]);
                }
            }
            std::memcpy(soldier_variant_map, level.soldier_variant_map, sizeof(soldier_variant_map));
            std::memcpy(soldier_camo_tex_ids, level.soldier_camo_tex_ids, sizeof(soldier_camo_tex_ids));
            LoadPeople(cmd, staging, level);
            LoadPersonShapes(cmd, staging, level);
            LoadedMesh fv = BuildFallbackCarMesh({ 1.6f, 1.1f, 3.2f });
            TurnTrianglesOutward(fv);
            UploadGpuMesh(cmd, staging, fv, true, 2u, fallback_veh_mesh);
            // Jagged faceted asymmetric fractured concrete/earth rubble chunk (NOT a flat cube!)
            LoadedMesh dc{};
            dc.name = "dx12_rubble_chunk";
            {
                const Vec3 p[8] = {
                    { -0.46f,  0.32f, -0.28f }, {  0.40f,  0.22f, -0.36f },
                    {  0.50f,  0.36f,  0.22f }, { -0.24f,  0.18f,  0.42f },
                    { -0.52f, -0.26f, -0.18f }, {  0.32f, -0.34f, -0.42f },
                    {  0.44f, -0.20f,  0.36f }, { -0.38f, -0.32f,  0.30f }
                };
                auto add_tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
                    Vec3 a = p[ia], b = p[ib], c = p[ic];
                    Vec3 n = cross(b - a, c - a);
                    if (dot(n, (a + b + c) * (1.0f / 3.0f)) < 0.0f) { std::swap(b, c); n = -n; }
                    n = normalize(n, { 0.0f, 1.0f, 0.0f });
                    Vec3 tg = normalize(b - a, { 1.0f, 0.0f, 0.0f });
                    const uint32_t base = static_cast<uint32_t>(dc.vertices.size());
                    dc.vertices.push_back({ a, n, { a.x + 0.5f, a.z + 0.5f }, { tg.x, tg.y, tg.z, 1.0f } });
                    dc.vertices.push_back({ b, n, { b.x + 0.5f, b.z + 0.5f }, { tg.x, tg.y, tg.z, 1.0f } });
                    dc.vertices.push_back({ c, n, { c.x + 0.5f, c.z + 0.5f }, { tg.x, tg.y, tg.z, 1.0f } });
                    dc.indices.push_back(base + 0u);
                    dc.indices.push_back(base + 1u);
                    dc.indices.push_back(base + 2u);
                    dc.bounds.expand(a); dc.bounds.expand(b); dc.bounds.expand(c);
                };
                add_tri(0, 3, 2); add_tri(0, 2, 1);
                add_tri(4, 5, 6); add_tri(4, 6, 7);
                add_tri(4, 0, 1); add_tri(4, 1, 5);
                add_tri(5, 1, 2); add_tri(5, 2, 6);
                add_tri(6, 2, 3); add_tri(6, 3, 7);
                add_tri(7, 3, 0); add_tri(7, 0, 4);
                SubMesh dsm{};
                dsm.index_offset = 0u;
                dsm.index_count = static_cast<uint32_t>(dc.indices.size());
                dsm.base_color = { 0.34f, 0.30f, 0.26f, 1.0f };
                dc.submeshes.push_back(dsm);
            }
            UploadGpuMesh(cmd, staging, dc, false, 1u, debris_cube_mesh);
            for (auto& d_sm : debris_cube_mesh.submeshes) { d_sm.roughness = 0.94f; d_sm.metallic = 0.03f; }
            LoadedMesh fg = BuildFragGrenadeMesh();
            UploadGpuMesh(cmd, staging, fg, false, 2u, grenade_mesh);
            LoadedMesh flp = BuildFlagPoleMesh();
            UploadGpuMesh(cmd, staging, flp, false, 1u, flag_pole_mesh);
            LoadedMesh flb = BuildFlagBannerMesh();
            UploadGpuMesh(cmd, staging, flb, false, 1u, flag_banner_mesh);
            LoadedMesh mcom_c = BuildRushMcomChassisMeshDx12();
            UploadGpuMesh(cmd, staging, mcom_c, true, 2u, rush_mcom_chassis_mesh);
            LoadedMesh mcom_b = BuildRushMcomBeaconMeshDx12();
            UploadGpuMesh(cmd, staging, mcom_b, false, 2u, rush_mcom_beacon_mesh);
            // 3D Parachute Canopy dome mesh (olive-drab ribbed canopy!)
            LoadedMesh pc{};
            pc.name = "parachute_canopy";
            constexpr int kRings = 5;
            constexpr int kSegs = 16;
            for (int r = 0; r <= kRings; ++r) {
                const float phi = (static_cast<float>(r) / kRings) * 1.15f;
                const float rad = std::sin(phi) * 3.6f;
                const float y = std::cos(phi) * 2.2f + 2.8f;
                for (int s = 0; s <= kSegs; ++s) {
                    const float th = (static_cast<float>(s) / kSegs) * 6.2831853f;
                    Vec3 p{ std::cos(th) * rad, y, std::sin(th) * rad };
                    Vec3 n = normalize(Vec3{ std::cos(th) * std::sin(phi), std::cos(phi), std::sin(th) * std::sin(phi) });
                    pc.vertices.push_back({ p, n, { static_cast<float>(s) / kSegs, static_cast<float>(r) / kRings }, { 1, 0, 0, 1 } });
                }
            }
            for (int r = 0; r < kRings; ++r) {
                for (int s = 0; s < kSegs; ++s) {
                    uint32_t a = static_cast<uint32_t>(r * (kSegs + 1) + s);
                    uint32_t b = a + 1u;
                    uint32_t c = a + static_cast<uint32_t>(kSegs + 1);
                    uint32_t d = c + 1u;
                    pc.indices.push_back(a); pc.indices.push_back(c); pc.indices.push_back(b);
                    pc.indices.push_back(b); pc.indices.push_back(c); pc.indices.push_back(d);
                }
            }
            SubMesh psm{};
            psm.index_offset = 0;
            psm.index_count = static_cast<uint32_t>(pc.indices.size());
            psm.base_color = { 0.34f, 0.38f, 0.25f, 1.0f };
            psm.double_sided = true;
            pc.submeshes.push_back(psm);
            UploadGpuMesh(cmd, staging, pc, false, 1u, parachute_mesh);
        }

        steps.Next("look");
        // 6b. R1.3: Upload contiguous per-BLAS-geometry RT Material LUT AFTER all static, vehicle, weapon & soldier meshes
        if (rt_mat_lut_cpu.empty()) {
            RtMaterialLutEntry dummy{};
            dummy.albedo_rough = { 0.45f, 0.42f, 0.36f, 0.75f };
            dummy.emissive_flags = { 0.0f, 0.0f, 0.0f, 0.04f };
            rt_mat_lut_cpu.push_back(dummy);
        }
        CreateStructuredBufferWithData(ctx.Device(), cmd, descs, staging,
                                       rt_mat_lut_cpu.data(),
                                       static_cast<uint32_t>(rt_mat_lut_cpu.size()),
                                       sizeof(RtMaterialLutEntry), rt_mat_lut_buf);

        tc.LoadLevel(ctx.Device(), cmd, descs, staging, level);
        tc_graphs.LoadLevel(ctx.Device(), root_sig.Get(), cmd, descs, staging, level, shaders::CommonWithLook() + shaders::kDx12GeometryHLSL,
                             [&](int32_t t) { return ResolveTexSrv(t); });
        static_assert(sizeof(TerrainVertex) == sizeof(TcGroundVertex), "same vertices");
        tc_ground.LoadLevel(ctx.Device(), cmd, staging, level, reinterpret_cast<const TcGroundVertex*>(terrain_verts_cpu.data()), terrain_gw == terrain_gh ? terrain_gw : 0u);
        steps.Next("effects");
        tc_fx.LoadLevel(ctx.Device(), cmd, descs, staging, level);

        steps.Next("letters, signs");
        // 7. Shared TC2/TC HUD Font Atlas + TC UI Atlas + 512x512 Minimap Texture. Up to here the loading screen was drawn with the last ones.
        ReleaseLevelHud();
        hud_cpu.InitCpuOnly(level);
        {
            assets::TcUiAssetPack ui_pack;
            if (assets::LoadTurncoatUiAssets(ui_pack)) {
                hud_cpu.SetUiAssetPack(ui_pack);
                if (!hud_ui_atlas_tex.valid() && ui_pack.atlas_rgba8.valid()) {
                    CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, ui_pack.atlas_rgba8, hud_ui_atlas_tex);
                }
            }
        }
        if (!hud_font_tex.valid()) {
            uint32_t fw = 0, fh = 0;
            std::vector<std::vector<uint8_t>> mips;
            BuildFontAtlasMipsRGBA8(fw, fh, mips);
            TextureData td{};
            td.width = fw;
            td.height = fh;
            td.mip_count = static_cast<uint32_t>(mips.size());
            td.format = TextureFormat::RGBA8;
            size_t total_bytes = 0u;
            for (const auto& m : mips) total_bytes += m.size();
            td.data.reserve(total_bytes);
            td.mips.reserve(mips.size());
            uint32_t mw = fw;
            uint32_t mh = fh;
            for (const auto& m : mips) {
                TextureMip tm{};
                tm.width = std::max<uint32_t>(1u, mw);
                tm.height = std::max<uint32_t>(1u, mh);
                tm.row_pitch = tm.width * 4u;
                tm.data_offset = static_cast<uint32_t>(td.data.size());
                tm.data_size = static_cast<uint32_t>(m.size());
                td.mips.push_back(tm);
                td.data.insert(td.data.end(), m.begin(), m.end());
                mw = std::max<uint32_t>(1u, mw >> 1u);
                mh = std::max<uint32_t>(1u, mh >> 1u);
            }
            CreateTexture2DFromTextureData(ctx.Device(), cmd, descs, staging, td, hud_font_tex);
        }
        if (level.minimap_override.valid() &&
            level.minimap_override.format == TextureFormat::RGBA8 &&
            level.minimap_override.data.size() >= static_cast<size_t>(level.minimap_override.width) * level.minimap_override.height * 4u) {
            const uint32_t mw = level.minimap_override.width;
            const uint32_t mh = level.minimap_override.height;
            const size_t ofs = (!level.minimap_override.mips.empty()) ? level.minimap_override.mips[0].data_offset : 0u;
            const size_t bytes = static_cast<size_t>(mw) * mh * 4u;
            if (ofs + bytes <= level.minimap_override.data.size()) {
                CreateTexture2DRGBA8(ctx.Device(), cmd, descs, staging, mw, mh,
                                     level.minimap_override.data.data() + ofs, false, hud_minimap_tex);
            }
        }
        if (!hud_minimap_tex.valid()) {
            std::vector<uint8_t> mm_rgba;
            HudRenderer::BuildMinimapRGBA8(level.terrain, terrain_world_x, terrain_world_z, 512u, mm_rgba);
            CreateTexture2DRGBA8(ctx.Device(), cmd, descs, staging, 512u, 512u, mm_rgba.data(), false, hud_minimap_tex);
        }

        steps.Next("the card gets ready");
        upload.End();
        taa_reset_pending = true;
        std::printf("[DX12 Ultimate] Loaded '%s': %zu bindless textures, %zu meshes, %zu placements, %u DXR BLAS built!\n",
                    level.map_name.c_str(), level_textures.size(),
                    level_meshes.size(), placements.size(), rt_scene.BlasCount());
        return true;
    }

    void UpdateLingeringDust(const RenderFrameData& frame) {
        const float dt = clamp_val(frame.dt_sec, 1e-5f, 0.1f);
        // Age and prune expired dust plumes
        size_t w = 0;
        for (size_t i = 0; i < lingering_dust.size(); ++i) {
            lingering_dust[i].age += dt;
            lingering_dust[i].pos.y += 0.42f * dt; // Gentle rising dust drift
            lingering_dust[i].radius += 0.55f * dt;
            if (lingering_dust[i].age < lingering_dust[i].max_life) {
                if (w != i) lingering_dust[w] = lingering_dust[i];
                ++w;
            }
        }
        lingering_dust.resize(w);

        // Spawn lingering TC dust clouds on fresh craters / explosions!
        for (const auto& cr : frame.new_terrain_craters) {
            if (lingering_dust.size() < kMaxDustVolumes) {
                LingeringDust d{};
                d.pos = cr.pos + Vec3{ 0.0f, 3.2f, 0.0f };
                d.radius = std::max(10.0f, cr.radius * 3.2f);
                d.color = { 0.58f, 0.50f, 0.40f };
                d.age = 0.0f;
                d.max_life = 14.0f;
                d.peak_density = 0.72f;
                lingering_dust.push_back(d);
            }
        }
        // Also inject warm smoke/dust haze around actively burning vehicles
        for (const auto& v : frame.vehicles) {
            if ((v.on_fire || v.is_wreck) && lingering_dust.size() < kMaxDustVolumes) {
                bool near_existing = false;
                for (const auto& d : lingering_dust) {
                    if (distance_sq(d.pos, v.pos) < 16.0f * 16.0f) { near_existing = true; break; }
                }
                if (!near_existing) {
                    LingeringDust d{};
                    d.pos = v.pos + Vec3{ 0.0f, 4.5f, 0.0f };
                    d.radius = 14.0f;
                    d.color = { 0.22f, 0.19f, 0.17f };
                    d.age = 0.0f;
                    d.max_life = 6.0f;
                    d.peak_density = 0.55f;
                    lingering_dust.push_back(d);
                }
            }
        }
    }

    // Live 3D Terrain Crater Deformation (excavates physical blast pits into terrain VB + heightmap on GPU!)
    void ApplyTerrainCraters(ID3D12GraphicsCommandList4* cmd, FrameContext& fc, const RenderFrameData& frame) {
        if (frame.new_terrain_craters.empty() || !terrain_vb.valid() ||
            terrain_verts_cpu.size() != static_cast<size_t>(terrain_gw) * terrain_gh) {
            return;
        }
        bool any_changed = false;
        int dirty_z_min = static_cast<int>(terrain_gh);
        int dirty_z_max = -1;
        const float cell_x = terrain_world_x / static_cast<float>(terrain_gw - 1u);
        const float cell_z = terrain_world_z / static_cast<float>(terrain_gh - 1u);
        for (const auto& cr : frame.new_terrain_craters) {
            const float rad = std::max(1.5f, cr.radius);
            const float dep = clamp_val(cr.depth, 0.25f, 4.0f);
            const int x0 = std::max<int>(1, static_cast<int>((cr.pos.x - rad + terrain_world_x * 0.5f) / cell_x) - 1);
            const int x1 = std::min<int>(static_cast<int>(terrain_gw) - 2, static_cast<int>((cr.pos.x + rad + terrain_world_x * 0.5f) / cell_x) + 1);
            const int z0 = std::max<int>(1, static_cast<int>((terrain_world_z * 0.5f - (cr.pos.z + rad)) / cell_z) - 1);
            const int z1 = std::min<int>(static_cast<int>(terrain_gh) - 2, static_cast<int>((terrain_world_z * 0.5f - (cr.pos.z - rad)) / cell_z) + 1);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    const size_t idx = static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x);
                    auto& tv = terrain_verts_cpu[idx];
                    const float dx = tv.pos.x - cr.pos.x;
                    const float dz = tv.pos.z - cr.pos.z;
                    const float d = std::sqrt(dx * dx + dz * dz);
                    if (d < rad * 1.15f) {
                        const float rn = d / rad;
                        float delta_y = 0.0f;
                        if (tc_ground.Active()) {
                            // The same bowl as in the simulation
                            delta_y = rn < 1.0f ? -0.5f * (1.0f + std::cos(kPi * rn)) * cr.depth : 0.0f;
                            delta_y = std::min(0.0f, std::max(delta_y, cached_terrain.sample_height(tv.pos.x, tv.pos.z) - 3.5f - tv.pos.y));
                        } else if (rn < 1.0f) {
                            delta_y = -dep * (1.0f - rn * rn);
                        } else {
                            // Subtle upturned dirt crater rim!
                            const float rim = 1.0f - (rn - 1.0f) / 0.15f;
                            delta_y = dep * 0.14f * rim;
                        }
                        tv.pos.y = std::max(water_height - 6.0f, tv.pos.y + delta_y);
                        terrain_heights_cpu[idx] = tv.pos.y;
                        any_changed = true;
                    }
                }
            }
            const int nz0 = std::max(1, z0 - 1);
            const int nz1 = std::min<int>(static_cast<int>(terrain_gh) - 2, z1 + 1);
            dirty_z_min = std::min(dirty_z_min, nz0);
            dirty_z_max = std::max(dirty_z_max, nz1);
            // Recompute smooth vertex normals across deformed patch
            for (int z = nz0; z <= nz1; ++z) {
                for (int x = std::max(1, x0 - 1); x <= std::min<int>(static_cast<int>(terrain_gw) - 2, x1 + 1); ++x) {
                    const float hL = terrain_heights_cpu[static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x - 1)];
                    const float hR = terrain_heights_cpu[static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x + 1)];
                    const float hU = terrain_heights_cpu[static_cast<size_t>(z - 1) * terrain_gw + static_cast<size_t>(x)];
                    const float hD = terrain_heights_cpu[static_cast<size_t>(z + 1) * terrain_gw + static_cast<size_t>(x)];
                    terrain_verts_cpu[static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x)].normal =
                        normalize(Vec3{ (hL - hR) / (2.0f * cell_x), 1.0f, (hD - hU) / (2.0f * cell_z) });
                    if (tc_ground.Active()) {
                        TcGroundVertex& v = reinterpret_cast<TcGroundVertex&>(terrain_verts_cpu[static_cast<size_t>(z) * terrain_gw + static_cast<size_t>(x)]);
                        v.normal = v.normal * (1.0f + TcGroundBurnt(cached_terrain.sample_height(v.pos.x, v.pos.z) - v.pos.y));
                    }
                }
            }
        }
        if (any_changed && dirty_z_max >= dirty_z_min) {
            const uint64_t row_verts = static_cast<uint64_t>(terrain_gw);
            const uint64_t row_count = static_cast<uint64_t>(dirty_z_max - dirty_z_min + 1);
            const uint64_t start_vert = static_cast<uint64_t>(dirty_z_min) * row_verts;
            const uint64_t byte_off = start_vert * sizeof(TerrainVertex);
            const uint64_t byte_len = row_count * row_verts * sizeof(TerrainVertex);
            UploadAllocation ua = fc.AllocUpload(byte_len, 16u);
            if (ua.cpu_ptr) {
                std::memcpy(ua.cpu_ptr, terrain_verts_cpu.data() + start_vert, static_cast<size_t>(byte_len));
                const D3D12_RESOURCE_STATES prev = terrain_vb.state;
                terrain_vb.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
                cmd->CopyBufferRegion(terrain_vb.resource.Get(), byte_off, fc.upload_heap.Get(), ua.offset, byte_len);
                terrain_vb.Transition(cmd, prev);
                terrain_blas_old = true;
            }
            tc_ground.Settle(cmd, reinterpret_cast<const TcGroundVertex*>(terrain_verts_cpu.data()), [&](ID3D12Resource* to, uint64_t offset, const void* bytes, uint64_t size) {
                UploadAllocation part = fc.AllocUpload(size, 16u);
                if (!part.cpu_ptr) return;
                std::memcpy(part.cpu_ptr, bytes, static_cast<size_t>(size));
                cmd->CopyBufferRegion(to, offset, fc.upload_heap.Get(), part.offset, size);
            });
            for (const TerrainCraterEvent& c : frame.new_terrain_craters) tc_ground.Dug(c.pos, c.radius);
            if (terrain_heightmap.valid()) {
                const uint64_t src_row_bytes = static_cast<uint64_t>(terrain_gw) * sizeof(float);
                const uint64_t row_pitch = (src_row_bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1ull) &
                                           ~(static_cast<uint64_t>(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT) - 1ull);
                const uint64_t tex_bytes = row_pitch * row_count;
                UploadAllocation hua = fc.AllocUpload(tex_bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
                if (hua.cpu_ptr) {
                    for (uint64_t r = 0; r < row_count; ++r) {
                        const size_t src_idx = static_cast<size_t>(dirty_z_min + r) * terrain_gw;
                        std::memcpy(hua.cpu_ptr + r * row_pitch, terrain_heights_cpu.data() + src_idx, static_cast<size_t>(src_row_bytes));
                    }
                    D3D12_TEXTURE_COPY_LOCATION dst_loc{};
                    dst_loc.pResource = terrain_heightmap.resource.Get();
                    dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dst_loc.SubresourceIndex = 0u;
                    D3D12_TEXTURE_COPY_LOCATION src_loc{};
                    src_loc.pResource = fc.upload_heap.Get();
                    src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    src_loc.PlacedFootprint.Offset = hua.offset;
                    src_loc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
                    src_loc.PlacedFootprint.Footprint.Width = terrain_gw;
                    src_loc.PlacedFootprint.Footprint.Height = static_cast<UINT>(row_count);
                    src_loc.PlacedFootprint.Footprint.Depth = 1u;
                    src_loc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(row_pitch);
                    D3D12_BOX box{ 0u, 0u, 0u, terrain_gw, static_cast<UINT>(row_count), 1u };
                    const D3D12_RESOURCE_STATES prev_hm = terrain_heightmap.state;
                    terrain_heightmap.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
                    cmd->CopyTextureRegion(&dst_loc, 0u, static_cast<UINT>(dirty_z_min), 0u, &src_loc, &box);
                    terrain_heightmap.Transition(cmd, prev_hm);
                }
            }
        }
    }
};

Dx12Renderer::Dx12Renderer() : impl_(std::make_unique<Impl>()) {}
Dx12Renderer::~Dx12Renderer() { Shutdown(); }

void Dx12Renderer::SetEnableDebugLayer(bool enable) {
    impl_->enable_debug_layer = enable;
}

uint32_t Dx12Renderer::GetDebugValidationErrorCount() const {
    const uint32_t errs = impl_->ctx.GetValidationErrorCount();
    if (errs > 0u) {
        impl_->ctx.DumpDebugMessages();
    }
    return errs;
}

bool Dx12Renderer::IsRaytracingActive() const {
    return impl_->ctx.Caps().supports_dxr11 && impl_->rt_scene.IsReady();
}

uint32_t Dx12Renderer::GetActiveTlasInstanceCount() const {
    return impl_->rt_scene.ActiveInstanceCount();
}

bool Dx12Renderer::Init(void* hwnd, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error) {
    Shutdown();
    impl_->width = std::max<uint32_t>(1u, width);
    impl_->height = std::max<uint32_t>(1u, height);
    LoadClock::Steps steps;
    steps.Next("device");

    if (!impl_->ctx.Init(static_cast<HWND>(hwnd), impl_->width, impl_->height, impl_->enable_debug_layer, out_error)) {
        return false;
    }
    if (!impl_->descs.Init(impl_->ctx.Device())) {
        if (out_error) *out_error = "Dx12DescriptorManager::Init failed";
        return false;
    }
    if (!impl_->compiler.Init(UserCacheDir("dxil"), out_error)) {
        return false;
    }
    if (impl_->ctx.Caps().supports_dxr11) {
        if (!impl_->rt_scene.Init(impl_->ctx.Device(), impl_->descs, 4096u)) {
            if (out_error) *out_error = "Dx12RaytracingScene::Init failed";
            return false;
        }
    }
    steps.Next("shaders");
    if (!impl_->CreateRootSignature(out_error)) return false;
    if (!impl_->CompilePipelines(out_error)) return false;
    steps.Next("level on the graphics card");
    if (!impl_->CreateScreenTargets(impl_->width, impl_->height)) {
        if (out_error) *out_error = "CreateScreenTargets failed";
        return false;
    }
    if (!impl_->CreateDynamicStructuredBuffers()) {
        if (out_error) *out_error = "CreateDynamicStructuredBuffers failed";
        return false;
    }
    if (!impl_->LoadLevelAssets(level)) {
        if (out_error) *out_error = "LoadLevelAssets failed";
        return false;
    }

    impl_->initialized = true;
    HeldModelUploads::Get().Set(impl_.get(), [impl = impl_.get()](const std::shared_ptr<const HeldModel>& m) { impl->HeldOnGpu(m); });
    return true;
}

bool Dx12Renderer::ReloadLevel(const LoadedLevel& level, std::string* out_error) {
    if (!impl_->initialized) return false;
    if (!impl_->LoadLevelAssets(level)) {
        if (out_error) *out_error = "Dx12Renderer::ReloadLevel failed";
        return false;
    }
    return true;
}

void Dx12Renderer::ApplyOptions(const OptionsState& opts) {
    impl_->shadows_enabled = opts.shadows_enabled;
    impl_->view_distance = clamp_val(opts.view_distance, 400.0f, 5000.0f);
    if (impl_->initialized && opts.picture.anisotropic != impl_->picture.anisotropic) {
        impl_->ctx.WaitForGpu();
        impl_->descs.SetAnisotropy(impl_->ctx.Device(), std::max<uint32_t>(1u, opts.picture.anisotropic));
    }
    impl_->picture = opts.picture;
    impl_->vsync = opts.picture.vertical_sync;
    impl_->shadow_level = ShadowsAt(opts.picture.shadows);
    MeshDetail() = MeshSizeAt(opts.picture.meshes);
    impl_->tc.look.SetPicture(opts.picture);
    impl_->tc_ground.SetShareOfScatter(DecorationAt(opts.picture.decoration));
}

void Dx12Renderer::Resize(uint32_t width, uint32_t height) {
    if (!impl_->initialized || width == 0u || height == 0u) return;
    if (width == impl_->width && height == impl_->height) return;
    impl_->ctx.WaitForGpu();
    impl_->width = width;
    impl_->height = height;
    impl_->ctx.Resize(width, height);
    impl_->CreateScreenTargets(width, height);
}

void Dx12Renderer::Render(const RenderFrameData& frame) {
    if (!impl_->initialized) return;
    if (!frame.render_3d_world) { impl_->DrawPage(frame); return; }
    const auto cpu_render_start = std::chrono::steady_clock::now();
    RenderPerfStats cur_perf{};

    uint32_t bb_idx = 0;
    FrameContext& fc = impl_->ctx.BeginFrame(bb_idx);
    for (uint32_t d : fc.retired_bindless_descriptors) {
        if (d != kInvalidDescriptor) impl_->descs.FreeBindless(d);
    }
    fc.retired_bindless_descriptors.clear();
    auto* cmd = impl_->ctx.FrameCmdList();
    impl_->last_presented_bb = bb_idx;

    impl_->hud_job.Begin([this, &frame] { impl_->BuildHud(frame); });
    impl_->DropUnusedHeldItems();
    impl_->held_now = impl_->HeldOnGpu(frame.held_model);
    impl_->tc.BeginFrame(impl_->ctx, impl_->descs, fc, bb_idx, frame, impl_->width, impl_->height);
    impl_->tc_fx.BeginFrame(impl_->ctx, impl_->descs, fc, bb_idx, frame, [&](int32_t t) { return impl_->ResolveTexSrv(t); });
    const bool tc_look = impl_->tc.Active();

    StageClock::Mark("look, effects: getting ready");
    impl_->UpdateLingeringDust(frame);
    impl_->ApplyTerrainCraters(cmd, fc, frame);

    impl_->ctx.Stage(cmd, "craters");
    const uint32_t cur_ping = impl_->ping_idx;
    const uint32_t prev_ping = 1u - cur_ping;
    impl_->ping_idx = prev_ping;

    const bool camera_cut =
        impl_->taa_reset_pending ||
        (impl_->frame_counter == 0u) ||
        (frame.weather != impl_->prev_weather) ||
        (distance_sq(frame.camera_pos, impl_->prev_camera_pos) > (tc_look ? 16.0f : 625.0f)) || // nobody on foot covers 4 m from one picture to the next
        (dot(normalize(frame.camera_fwd), normalize(impl_->prev_camera_fwd)) < (tc_look ? 0.7f : 0.35f));

    if (camera_cut) {
        impl_->placements_moved = true;
        impl_->prev_veh_body_xf.clear();
        impl_->prev_veh_mrotor_xf.clear();
        impl_->prev_veh_trotor_xf.clear();
        impl_->prev_veh_turret_xf.clear();
        impl_->prev_veh_hp_xf.clear();
        impl_->prev_frame_soldiers.clear();
    }

    const uint32_t j_idx = impl_->frame_counter % 8u;
    const Vec2 cur_jitter_px = { kHalton23[j_idx][0] - 0.5f, kHalton23[j_idx][1] - 0.5f };
    const Vec2 cur_jitter_uv = {
        cur_jitter_px.x / static_cast<float>(std::max<uint32_t>(1u, impl_->width)),
        cur_jitter_px.y / static_cast<float>(std::max<uint32_t>(1u, impl_->height))
    };
    Mat4 jittered_proj = frame.camera_proj;
    jittered_proj.m[2][0] += cur_jitter_px.x * 2.0f / static_cast<float>(std::max<uint32_t>(1u, impl_->width));
    jittered_proj.m[2][1] -= cur_jitter_px.y * 2.0f / static_cast<float>(std::max<uint32_t>(1u, impl_->height));
    const Mat4 jittered_vp = frame.camera_view * jittered_proj;

    // ------------------------------------------------------------------------
    // 1. Collect per-frame Dynamic Objects (StaticMeshes, Vehicles, Turrets, 1P) & DXR 1.1 TLAS Instances!
    // ------------------------------------------------------------------------
    auto* gpu_objs = reinterpret_cast<GpuObjectDraw*>(impl_->obj_cpu[bb_idx]);
    uint32_t obj_cursor = 0;
    auto alloc_gpu_obj = [&]() -> GpuObjectDraw& {
        GpuObjectDraw& r = gpu_objs[obj_cursor++];
        r.skin_data[0] = UINT32_MAX;
        r.skin_data[1] = UINT32_MAX;
        r.skin_data[2] = 0u;
        r.skin_data[3] = 0u;
        return r;
    };

    SkinningRuntimeStats cur_skin_stats{};
    // Prepare CPU working palettes & compute raw-anchored telemetry (GPU upload happens after draw collection)
    impl_->palettes.Begin(frame.skin_palettes);
    const std::vector<Mat4>& raw_prev_palettes =
        !frame.prev_skin_palettes.empty() ? frame.prev_skin_palettes
        : (!impl_->palettes_before.empty() ? impl_->palettes_before : frame.skin_palettes);
    impl_->prev_palettes.Begin(raw_prev_palettes);
    const uint64_t raw_pal_cnt = frame.skin_palettes.size();
    const uint64_t raw_prev_cnt = raw_prev_palettes.size();
    {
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
    uint32_t road_obj_idx = UINT32_MAX;
    if (!impl_->road_meshes.empty() && obj_cursor < kMaxGpuObjects) {
        road_obj_idx = obj_cursor;
        GpuObjectDraw& rd = alloc_gpu_obj();
        rd.world = Mat4::identity();
        rd.prev_world = Mat4::identity();
        rd.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
        rd.mat_params = { 0.84f, 0.03f, 0.0f, 0.0f };
        rd.tex_indices[0] = rd.tex_indices[1] = rd.tex_indices[2] = rd.tex_indices[3] = 0u;
    }

    const Frustum6Planes frustum = ExtractFrustum6Planes(frame.camera_view_proj);
    const float fov_y_rad = (frame.camera_proj.m[1][1] > 0.05f)
        ? (2.0f * std::atan(1.0f / frame.camera_proj.m[1][1]))
        : deg_to_rad(clamp_val(frame.camera_fov_deg > 1.0f ? frame.camera_fov_deg : 68.0f, 1.0f, 170.0f));
    const float viewport_h = static_cast<float>(std::max<uint32_t>(1u, impl_->height));
    auto transform_aabb = [](const AABB& local_box, const Mat4& m) -> AABB {
        if (!local_box.valid()) return AABB{};
        const Vec3 c = (local_box.min_pt + local_box.max_pt) * 0.5f;
        const Vec3 e = (local_box.max_pt - local_box.min_pt) * 0.5f;
        const Vec3 wc = m.transform_point(c);
        const Vec3 we = {
            std::fabs(m.m[0][0]) * e.x + std::fabs(m.m[1][0]) * e.y + std::fabs(m.m[2][0]) * e.z,
            std::fabs(m.m[0][1]) * e.x + std::fabs(m.m[1][1]) * e.y + std::fabs(m.m[2][1]) * e.z,
            std::fabs(m.m[0][2]) * e.x + std::fabs(m.m[1][2]) * e.y + std::fabs(m.m[2][2]) * e.z
        };
        return AABB{ wc - we, wc + we };
    };

    struct DynSkinBlasJob {
        const GpuMesh* mesh = nullptr;
        Mat4 world = Mat4::identity();
        uint32_t palette_offset = UINT32_MAX;
        uint32_t bone_count = 0u;
        float dist_m = 0.0f;
        float proj_px = 0.0f;
    };
    std::vector<DynSkinBlasJob> dyn_skin_jobs;
    dyn_skin_jobs.reserve(32);

    struct DrawBatchCall {
        const GpuMesh* mesh = nullptr;
        uint32_t base_obj = 0;
        uint32_t instance_count = 0;
        bool is_1p_overlay = false;
        bool is_wreck = false;
        uint32_t lod_idx = 0u;
        uint32_t first_sub = 0u;            // only a part of the mesh: what soldiers carry is all one mesh
        uint32_t sub_count = UINT32_MAX;
        int32_t first_wear = -1;            // people on TC maps: where SubMesh::wear counts from
        uint32_t uniform = 0u;              // SoldierCamoId
        bool stands = false;                // part of the level: the marks of bullets, blasts and blood lie on it
        int32_t coat = -1;                  // CarriedDraws::Batch::coat
    };
    std::vector<DrawBatchCall> draw_calls;
    draw_calls.reserve(512);

    Refilled<RtInstanceDesc>& rt_instances = impl_->rt_instances;
    rt_instances.clear();

    // Terrain BLAS instance (identity transform, 0x00FFFFFFu sentinel triggers colormap sampling!)
    if (impl_->terrain_blas != UINT32_MAX) {
        RtInstanceDesc ti{};
        ti.blas_index = impl_->terrain_blas;
        ti.instance_id = 0x00FFFFFFu;
        ti.mask = 0x01;
        ti.world = Mat4::identity();
        rt_instances.push_back(ti);
        // Not after every single one of many explosions
        if (impl_->terrain_blas_old && impl_->tc_ground.Active() && ++impl_->terrain_blas_frame >= 12u) {
            impl_->terrain_blas_old = false;
            impl_->terrain_blas_frame = 0u;
            RtMeshSource ground{};
            ground.vb_va = impl_->terrain_vb.gpu_va;
            ground.vertex_count = impl_->terrain_vb.count;
            ground.vertex_stride = sizeof(TerrainVertex);
            ground.ib_va = impl_->terrain_ib.gpu_va;
            ground.index_count = impl_->terrain_index_count;
            impl_->rt_scene.RefitBlas(cmd, impl_->terrain_blas, ground);
        }
    }

    const auto measure = [&](StaticPlacementGpu& pl) {
        const GpuMesh& gm = impl_->level_meshes[pl.mesh_idx];
        pl.box = transform_aabb(gm.bounds, pl.world);
        if (pl.box.valid() && gm.clamp_lod0) {
            pl.box.min_pt = pl.box.min_pt - Vec3{ 0.5f, 0.5f, 0.5f };
            pl.box.max_pt = pl.box.max_pt + Vec3{ 0.5f, 0.5f, 0.5f };
        }
    };
    impl_->piece_masks.Apply(frame.piece_masks, frame.piece_mask_version, [](uint32_t) {});
    impl_->movers.Apply(frame.sequence_times, [&](const LevelMovers::Object& o) {
        const int32_t at = impl_->mover_at[static_cast<size_t>(&o - impl_->movers.objects.data())];
        if (at < 0) return;
        StaticPlacementGpu& pl = impl_->placements[static_cast<size_t>(at)];
        pl.world = o.now;
        pl.pos = o.now.translation_part();
        measure(pl);
    }, frame.sunken);
    // Shapes of objects that have lost pieces; built below, a few per frame, until then the whole shape stands in
    struct PartialBlasJob { uint32_t mesh_idx; uint64_t gone; size_t rt_instance; };
    std::vector<PartialBlasJob> partial_jobs;

    // Map destructible building state by placement index
    impl_->damage_of.assign(impl_->placements.empty() ? 0u : static_cast<size_t>(impl_->placements.back().destructible_idx) + 1u, -1);
    for (size_t i = 0; i < frame.damaged_statics.size(); ++i) {
        const size_t at = frame.damaged_statics[i].placement_idx;
        if (at < impl_->damage_of.size()) impl_->damage_of[at] = static_cast<int32_t>(i);
    }

    // Group StaticPlacements by (mesh_idx, LOD0..3) with primary frustum culling while preserving DXR TLAS shadow casters!
    if (impl_->placements_of_mesh.empty()) {
        impl_->level_pieces.clear();
        std::unordered_map<uint32_t, size_t> at_of;
        for (size_t pi = 0; pi < impl_->placements.size(); ++pi) {
            StaticPlacementGpu& pl = impl_->placements[pi];
            const auto [it, fresh] = at_of.try_emplace(pl.mesh_idx, impl_->placements_of_mesh.size());
            if (fresh) impl_->placements_of_mesh.push_back({ pl.mesh_idx, {} });
            impl_->placements_of_mesh[it->second].second.push_back(static_cast<uint32_t>(pi));
            measure(pl);
        }
        uint32_t at = 0u;
        for (uint32_t m = 0u; m < impl_->placements_of_mesh.size(); ++m) {
            const uint32_t n = static_cast<uint32_t>(impl_->placements_of_mesh[m].second.size());
            for (uint32_t first = 0u; first < n; first += 64u) impl_->level_pieces.push_back({ m, first, std::min(64u, n - first), at + first });
            at += n;
        }
    }
    const bool placements_moved = std::exchange(impl_->placements_moved, false) || camera_cut;
    const float sway_before = std::exchange(impl_->sway_time, frame.time_sec);
    // What is seen, and how finely: by all helpers. Then everybody gets their places in the order of the level, and the helpers write there.
    using LevelObject = Impl::LevelObject;
    impl_->level_objects.clear();
    LevelObject* const things = impl_->level_objects.Add(impl_->placements.size());
    const auto see = [&](const Impl::LevelPiece& piece) {
        const auto& [mesh, all] = impl_->placements_of_mesh[piece.mesh];
        const GpuMesh& gm = impl_->level_meshes[mesh];
        const uint32_t max_lod = gm.MaxLodIndex();
        for (uint32_t k = 0u; k < piece.count; ++k) {
            LevelObject& o = things[piece.at + k];
            o = {};
            o.lod = LevelObject::kHidden;
            if (!gm.valid()) continue;
            StaticPlacementGpu& pl = impl_->placements[all[piece.first + k]];
            bool is_hidden = pl.default_hidden;
            float collapse = 0.0f;
            float bldg_h = 6.0f;
            if (const int32_t di = impl_->damage_of[static_cast<size_t>(pl.destructible_idx)]; di >= 0) {
                const StaticDamageState& state = frame.damaged_statics[static_cast<size_t>(di)];
                is_hidden = state.hide_mesh; // R2.1: hidden ruin stays hidden unless state sets hide_mesh == false!
                o.damage = clamp_val(state.damage_01, 0.0f, 1.0f);
                collapse = clamp_val(state.collapse_01, 0.0f, 1.0f);
                bldg_h = std::max(3.0f, state.height_m);
            }
            o.gone = impl_->piece_masks.now[static_cast<size_t>(pl.destructible_idx)];
            if (is_hidden || collapse >= 0.96f || o.gone == kAllPiecesHidden) continue;

            o.sunk = collapse > 0.02f ? collapse * bldg_h * 0.85f : 0.0f;
            o.sunk_before = placements_moved ? o.sunk : pl.sunk;
            pl.sunk = o.sunk;

            Vec3 center = pl.pos;
            float radius = std::max(0.5f, pl.scale_max);
            bool in_frustum = false;
            if (pl.box.valid()) {
                AABB wb = pl.box;
                wb.min_pt.y -= o.sunk;
                wb.max_pt.y -= o.sunk;
                center = (wb.min_pt + wb.max_pt) * 0.5f;
                radius = std::max(0.25f, length((wb.max_pt - wb.min_pt) * 0.5f));
                in_frustum = TestAabbInFrustum(frustum, wb);
            } else {
                in_frustum = TestSphereInFrustum(frustum, center, radius);
            }
            const float dist = length(center - frame.camera_pos);

            // Critical Shadow/RT Rule: Keep static shadow-casters/buildings in DXR TLAS within RT range
            // even if outside the primary camera frustum so off-screen casters never pop shadows!
            o.in_rays = gm.blas_index != UINT32_MAX && collapse < 0.70f && (in_frustum || dist <= 950.0f || radius > 20.0f);
            o.partly = o.gone != 0ull && dist <= 150.0f;

            const float proj_px = ComputeProjectedScreenPx(radius, dist, fov_y_rad, viewport_h);
            if (!in_frustum || (!gm.clamp_lod0 && proj_px < 2.0f)) o.lod = LevelObject::kUnseen;
            else o.lod = static_cast<uint8_t>(gm.clamp_lod0 ? 0u : SelectMeshLodIndex(proj_px, max_lod));
        }
    };
    const auto write = [&](const Impl::LevelPiece& piece) {
        const auto& [mesh, all] = impl_->placements_of_mesh[piece.mesh];
        const GpuMesh& gm = impl_->level_meshes[mesh];
        std::array<const GpuSubMesh*, 4> looks{}; // by LOD
        for (uint32_t k = 0u; k < piece.count; ++k) {
            const LevelObject& o = things[piece.at + k];
            const bool drawn = o.lod < 4u && o.object != UINT32_MAX;
            if (o.lod == LevelObject::kHidden || (!drawn && !o.in_rays)) continue;
            const StaticPlacementGpu& pl = impl_->placements[all[piece.first + k]];
            Mat4 wmat = pl.world;
            wmat.m[3][1] -= o.sunk;
            if (gm.sways) wmat = LeanInWind(wmat, frame.time_sec);
            if (o.in_rays) {
                RtInstanceDesc& ri = rt_instances[o.ray];
                ri.blas_index = gm.blas_index;
                ri.instance_id = gm.rt_lut_base;
                ri.mask = pl.is_foliage ? 0x08u : 0x02u;
                ri.world = wmat;
                ri.override_blas_va = 0;
            }
            if (!drawn) continue;
            Mat4 prev_wmat = pl.mover >= 0 && !placements_moved ? impl_->movers.objects[static_cast<size_t>(pl.mover)].before : pl.world;
            prev_wmat.m[3][1] -= o.sunk_before;
            if (gm.sways) prev_wmat = LeanInWind(prev_wmat, placements_moved ? frame.time_sec : sway_before);
            if (!looks[o.lod]) {
                const Dx12Buffer* lvb = nullptr;
                const Dx12Buffer* lsvb = nullptr;
                const Dx12Buffer* lib = nullptr;
                const std::vector<GpuSubMesh>* lsms = nullptr;
                bool lskin = false, ltrans = false;
                gm.GetLodViews(o.lod, lvb, lsvb, lib, lsms, lskin, ltrans);
                looks[o.lod] = (lsms && !lsms->empty()) ? lsms->data() : gm.submeshes.data();
            }
            const GpuSubMesh& look = *looks[o.lod];
            const uint32_t light_instance = tc_look && pl.destructible_idx >= 0 ? impl_->tc.look.InstanceOf(static_cast<size_t>(pl.destructible_idx)) : 0u;
            GpuObjectDraw& d = gpu_objs[o.object];
            d.world = wmat;
            d.prev_world = prev_wmat;
            d.color_tint = { 1.0f, 1.0f, 1.0f, o.damage };
            d.mat_params = { 0.78f, 0.04f, 0.0f, pl.is_foliage ? (tc_look ? 1.25f : 1.0f) : 3.0f };
            d.tex_indices[0] = look.albedo_srv;
            d.tex_indices[1] = look.detail_srv;
            d.tex_indices[2] = look.detail_normal_srv;
            d.tex_indices[3] = look.specular_srv;
            d.skin_data[0] = o.gone != 0ull ? static_cast<uint32_t>(o.gone) : UINT32_MAX;
            d.skin_data[1] = o.gone != 0ull ? static_cast<uint32_t>(o.gone >> 32u) : UINT32_MAX;
            d.skin_data[2] = 0u;
            d.skin_data[3] = light_instance | (o.gone != 0ull ? 0x80000000u : 0u);
        }
    };
    const auto by_all = [&](const auto& work) {
        Helpers().parallel_for(static_cast<uint32_t>(impl_->level_pieces.size()), 16u, [&](uint32_t, uint32_t b, uint32_t e) {
            for (uint32_t p = b; p < e; ++p) work(impl_->level_pieces[p]);
        });
    };
    by_all(see);
    {
        uint32_t rays = static_cast<uint32_t>(rt_instances.size()), at = 0u;
        const uint32_t rays_before = rays;
        for (const auto& [mesh, all] : impl_->placements_of_mesh) {
            const GpuMesh& gm = impl_->level_meshes[mesh];
            LevelObject* const mine = things + at;
            const uint32_t n = static_cast<uint32_t>(all.size());
            at += n;
            std::array<uint32_t, 6> many{}; // by LOD, unseen, hidden
            for (uint32_t k = 0u; k < n; ++k) {
                LevelObject& o = mine[k];
                ++many[o.lod];
                if (!o.in_rays) continue;
                if (o.partly) partial_jobs.push_back({ mesh, o.gone, rays });
                o.ray = rays++;
            }
            cur_perf.static_total += n - many[LevelObject::kHidden];
            cur_perf.static_culled += many[LevelObject::kUnseen];
            std::array<uint32_t, 4> next{}, end{};
            for (uint32_t l = 0u; l < 4u; ++l) {
                const uint32_t drawn_cnt = std::min(many[l], kMaxGpuObjects - std::min(obj_cursor, kMaxGpuObjects));
                next[l] = obj_cursor;
                end[l] = obj_cursor + drawn_cnt;
                if (drawn_cnt == 0u) continue;
                draw_calls.push_back({ &gm, obj_cursor, drawn_cnt, false, false, l });
                draw_calls.back().stands = true;
                obj_cursor += drawn_cnt;
                cur_perf.static_drawn += drawn_cnt;
                cur_perf.lod_draws[l] += drawn_cnt;
            }
            for (uint32_t k = 0u; k < n; ++k) {
                LevelObject& o = mine[k];
                if (o.lod < 4u) o.object = next[o.lod] < end[o.lod] ? next[o.lod]++ : UINT32_MAX;
            }
        }
        rt_instances.Add(rays - rays_before);
    }
    by_all(write);

    StageClock::Mark("level: what is seen");
    // Debris and pushed furniture, one group per mesh
    {
        SortByMesh(frame.loose_meshes, impl_->level_meshes, impl_->loose);
        const std::vector<uint64_t>& loose = impl_->loose;
        impl_->loose_places.Next();
        struct Seen { const Mat4* now; const Mat4* before; bool stands; };
        std::array<std::vector<Seen>, 4> seen_by_lod;
        for (size_t first = 0u, last = 0u; first < loose.size(); first = last) {
            const uint64_t mesh = loose[first] >> 32u;
            const GpuMesh& gm = impl_->level_meshes[static_cast<size_t>(mesh)];
            const Vec3 lc = gm.bounds.center();
            const float rad = std::max(0.05f, length(gm.bounds.extents()));
            for (auto& s : seen_by_lod) s.clear();
            for (last = first; last < loose.size() && loose[last] >> 32u == mesh; ++last) {
                const MeshInstance& mi = frame.loose_meshes[static_cast<uint32_t>(loose[last])];
                const Mat4* const before = camera_cut ? nullptr : impl_->loose_places.Before(mi.id);
                impl_->loose_places.Now(mi.id, mi.world);
                const Vec3 wc = mi.world.transform_point(lc);
                const float dist = length(wc - frame.camera_pos);
                if (gm.blas_index != UINT32_MAX && dist <= (rad > 20.0f ? 1000.0f : rad > 1.2f ? 220.0f : 60.0f) && static_cast<uint32_t>(mi.id) < 0x40000000u) { // not for splinters of effects
                    RtInstanceDesc ri{};
                    ri.blas_index = gm.blas_index;
                    ri.instance_id = gm.rt_lut_base;
                    ri.mask = 0x02u;
                    ri.world = mi.world;
                    rt_instances.push_back(ri);
                }
                const float size = rad * LargestScale(mi.world);
                const float proj_px = ComputeProjectedScreenPx(size, dist, fov_y_rad, viewport_h);
                if (proj_px >= 2.0f && TestSphereInFrustum(frustum, wc, size)) {
                    seen_by_lod[SelectMeshLodIndex(proj_px, gm.MaxLodIndex())].push_back(
                        { &mi.world, before ? before : &mi.world, !before || std::memcmp(&mi.world, before, sizeof(Mat4)) == 0 });
                }
            }
            for (uint32_t k = 0u; k < 8u; ++k) {
                const uint32_t l = k / 2u, base = obj_cursor;
                const bool stands = (k & 1u) == 0u;
                for (const Seen& s : seen_by_lod[l]) {
                    if (obj_cursor >= kMaxGpuObjects) break;
                    if (s.stands != stands) continue;
                    GpuObjectDraw& d = alloc_gpu_obj();
                    d.world = *s.now;
                    d.prev_world = *s.before;
                    d.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
                    d.mat_params = { 0.78f, 0.04f, 0.0f, 3.0f };
                    d.tex_indices[0] = gm.submeshes[0].albedo_srv;
                    d.tex_indices[1] = gm.submeshes[0].detail_srv;
                    d.tex_indices[2] = gm.submeshes[0].detail_normal_srv;
                    d.tex_indices[3] = gm.submeshes[0].specular_srv;
                }
                if (obj_cursor == base) continue;
                draw_calls.push_back({ &gm, base, obj_cursor - base, false, false, l });
                draw_calls.back().stands = stands;
            }
        }
    }

    StageClock::Mark("loose things: what is seen");
    // Live Vehicles, Interiors, Pylon Missiles, Spinning Rotors & Articulated Tank Turrets
    auto resolve_mesh = [&](int32_t mid) -> const GpuMesh* {
        if (mid >= 0 && static_cast<size_t>(mid) < impl_->level_meshes.size() &&
            impl_->level_meshes[static_cast<size_t>(mid)].valid()) {
            return &impl_->level_meshes[static_cast<size_t>(mid)];
        }
        return nullptr;
    };

    for (const auto& v : frame.vehicles) {
        if (obj_cursor >= kMaxGpuObjects) break;
        if (v.broke_up) continue;
        const GpuMesh* vm = resolve_mesh(v.body_mesh_id);
        if (!vm) vm = &impl_->fallback_veh_mesh;
        if (!vm->valid()) continue;

        Mat4 wmat = v.transform;
        Vec4 veh_tint = { 1.0f, 1.0f, 1.0f, clamp_val(v.damage_frac, 0.0f, 1.0f) };
        const float wreck_roll = ((v.vehicle_id & 1) != 0) ? 0.15f : -0.15f;
        const float wreck_pitch = 0.085f;
        if (v.is_wreck) {
            veh_tint = { 0.22f, 0.19f, 0.17f, 1.0f };
            wmat = Mat4::rotation_z(wreck_roll) * Mat4::rotation_x(wreck_pitch) *
                   Mat4::translation({ 0.0f, -0.18f, 0.0f }) * v.transform;
        }
        Mat4 prev_wmat = wmat;
        if (!camera_cut) {
            auto pvit = impl_->prev_veh_body_xf.find(v.vehicle_id);
            if (pvit != impl_->prev_veh_body_xf.end()) prev_wmat = pvit->second;
        }
        impl_->prev_veh_body_xf[v.vehicle_id] = wmat;

        const bool is_1p_tank_gunner = v.player_occupied && !frame.hud.vehicle_third_person &&
                                       !frame.tv_missile_cam &&
                                       (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA);
        const bool skip_1p_own_body = v.player_occupied && !frame.hud.vehicle_third_person &&
                                      !frame.tv_missile_cam &&
                                      (frame.active_cockpit_mesh_id >= 0 ||
                                       frame.hud.vehicle_cam_mode == 1u ||
                                       is_1p_tank_gunner);

        const bool veh_skinned = v.has_skinning && v.bone_count > 0u &&
                                 v.palette_offset != UINT32_MAX &&
                                 (static_cast<uint64_t>(v.palette_offset) + v.bone_count <= raw_pal_cnt) &&
                                 vm->has_skinning && vm->skin_vb.valid();
        uint32_t veh_pal_ofs = UINT32_MAX;
        uint32_t veh_prev_pal_ofs = UINT32_MAX;
        if (!skip_1p_own_body && veh_skinned) {
            veh_pal_ofs = impl_->palettes.Find(vm, v.palette_offset, v.bone_count, false);
            if (v.prev_palette_offset != UINT32_MAX &&
                static_cast<uint64_t>(v.prev_palette_offset) + v.bone_count <= raw_prev_cnt) {
                veh_prev_pal_ofs = impl_->prev_palettes.Find(vm, v.prev_palette_offset, v.bone_count, false);
            }
        }
        if (!skip_1p_own_body) {
            AABB veh_wb = transform_aabb(vm->bounds, wmat);
            Vec3 veh_center = v.pos;
            float veh_radius = 4.0f;
            bool veh_in_frustum = true;
            if (veh_wb.valid()) {
                veh_wb.min_pt = veh_wb.min_pt - Vec3{ 2.5f, 2.5f, 2.5f };
                veh_wb.max_pt = veh_wb.max_pt + Vec3{ 2.5f, 2.5f, 2.5f };
                veh_center = (veh_wb.min_pt + veh_wb.max_pt) * 0.5f;
                veh_radius = std::max(1.0f, length((veh_wb.max_pt - veh_wb.min_pt) * 0.5f));
                veh_in_frustum = v.player_occupied || TestAabbInFrustum(frustum, veh_wb);
            } else {
                veh_in_frustum = v.player_occupied || TestSphereInFrustum(frustum, v.pos, 6.0f);
            }
            const float veh_dist = length(veh_center - frame.camera_pos);
            const float veh_px = ComputeProjectedScreenPx(veh_radius, veh_dist, fov_y_rad, viewport_h);
            const uint32_t veh_lod = SelectMeshLodIndex(veh_px, vm->MaxLodIndex());

            if (veh_in_frustum && (v.player_occupied || veh_px >= 2.0f)) {
                const uint32_t base = obj_cursor;
                GpuObjectDraw& d = alloc_gpu_obj();
                d.world = wmat;
                d.prev_world = prev_wmat;
                d.color_tint = veh_tint;
                d.mat_params = { 0.34f, 0.45f, 0.0f, 2.0f }; // Vehicle GGX metallic + charring/embers
                d.tex_indices[0] = vm->submeshes[0].albedo_srv;
                d.tex_indices[1] = vm->submeshes[0].detail_srv;
                d.tex_indices[2] = vm->submeshes[0].detail_normal_srv;
                d.tex_indices[3] = vm->submeshes[0].specular_srv;
                if (veh_skinned) {
                    d.skin_data[0] = veh_pal_ofs;
                    d.skin_data[1] = veh_prev_pal_ofs;
                    d.skin_data[2] = v.bone_count;
                    d.skin_data[3] = 1u;
                    ++cur_skin_stats.skinned_draw_calls;
                    cur_skin_stats.nonzero_skinned_vertices += vm->nonzero_skin_vertex_count;
                }
                draw_calls.push_back({ vm, base, 1u, false, v.is_wreck, veh_lod });
                cur_perf.lod_draws[veh_lod] += 1u;

                // F-R3d: Aircraft / vehicle open cockpit / cabin interior in walk-around & exterior views
                int32_t int_mid = v.interior_mesh_id;
                if (int_mid < 0 && v.body_mesh_id >= 0) {
                    auto iit = impl_->veh_body_interiors.find(v.body_mesh_id);
                    if (iit != impl_->veh_body_interiors.end()) int_mid = iit->second;
                }
                if (const GpuMesh* im = resolve_mesh(int_mid); im && obj_cursor < kMaxGpuObjects) {
                    const bool int_skinned = v.interior_has_skinning && v.interior_bone_count > 0u &&
                                             v.interior_palette_offset != UINT32_MAX &&
                                             (static_cast<uint64_t>(v.interior_palette_offset) + v.interior_bone_count <= raw_pal_cnt) &&
                                             im->has_skinning && im->skin_vb.valid();
                    uint32_t int_pal_ofs = UINT32_MAX, int_prev_ofs = UINT32_MAX;
                    if (int_skinned) {
                        int_pal_ofs = impl_->palettes.Find(im, v.interior_palette_offset, v.interior_bone_count, false);
                        if (v.interior_prev_palette_offset != UINT32_MAX &&
                            static_cast<uint64_t>(v.interior_prev_palette_offset) + v.interior_bone_count <= raw_prev_cnt) {
                            int_prev_ofs = impl_->prev_palettes.Find(im, v.interior_prev_palette_offset, v.interior_bone_count, false);
                        }
                    }
                    const uint32_t int_lod = SelectMeshLodIndex(veh_px, im->MaxLodIndex());
                    const uint32_t ibase = obj_cursor;
                    GpuObjectDraw& id = alloc_gpu_obj();
                    id.world = wmat;
                    id.prev_world = prev_wmat;
                    id.color_tint = veh_tint;
                    id.mat_params = { 0.44f, 0.36f, 0.0f, 2.0f };
                    id.tex_indices[0] = im->submeshes[0].albedo_srv;
                    id.tex_indices[1] = im->submeshes[0].detail_srv;
                    id.tex_indices[2] = im->submeshes[0].detail_normal_srv;
                    id.tex_indices[3] = im->submeshes[0].specular_srv;
                    if (int_skinned) {
                        id.skin_data[0] = int_pal_ofs;
                        id.skin_data[1] = int_prev_ofs;
                        id.skin_data[2] = v.interior_bone_count;
                        id.skin_data[3] = 1u;
                    }
                    draw_calls.push_back({ im, ibase, 1u, false, v.is_wreck, int_lod });
                    cur_perf.lod_draws[int_lod] += 1u;
                }
            }

            if (veh_skinned && dyn_skin_jobs.size() < 256u &&
                veh_dist <= 350.0f &&
                vm->vb.srv_index != kInvalidDescriptor && vm->skin_vb.srv_index != kInvalidDescriptor &&
                impl_->ctx.Caps().supports_dxr11) {
                dyn_skin_jobs.push_back({ vm, wmat, veh_pal_ofs, v.bone_count, veh_dist, veh_px });
            } else if (vm->blas_index != UINT32_MAX && (veh_in_frustum || veh_dist <= 950.0f)) {
                RtInstanceDesc ri{};
                ri.blas_index = vm->blas_index;
                ri.instance_id = vm->rt_lut_base;
                ri.mask = 0x04u;
                ri.world = wmat;
                rt_instances.push_back(ri);
            }
        }

        // F-R4: Live Under-Wing / Fuselage Pylon Missiles (masked by v.mounted_missile_mask, hidden on wrecks)
        if (!skip_1p_own_body && !v.is_wreck && v.body_mesh_id >= 0 && v.mounted_missile_mask != 0u) {
            auto hpit = impl_->veh_body_hardpoints.find(v.body_mesh_id);
            if (hpit != impl_->veh_body_hardpoints.end()) {
                for (const auto& hp : hpit->second) {
                    if (hp.pylon_index >= 32u) continue;
                    if ((v.mounted_missile_mask & (1u << hp.pylon_index)) == 0u) continue;
                    if (const GpuMesh* mm = resolve_mesh(hp.missile_mesh_id); mm && obj_cursor < kMaxGpuObjects) {
                        const Mat4 mw = Mat4::rotation_yaw_pitch_roll(
                                            deg_to_rad(hp.local_rot_deg.x),
                                            deg_to_rad(hp.local_rot_deg.y),
                                            deg_to_rad(hp.local_rot_deg.z)) *
                                        Mat4::translation(hp.local_pos) * wmat;
                        const uint64_t hp_key = (static_cast<uint64_t>(static_cast<uint32_t>(v.vehicle_id)) << 32) |
                                                static_cast<uint64_t>(hp.pylon_index);
                        Mat4 prev_mw = mw;
                        if (!camera_cut) {
                            auto pm = impl_->prev_veh_hp_xf.find(hp_key);
                            if (pm != impl_->prev_veh_hp_xf.end()) prev_mw = pm->second;
                        }
                        impl_->prev_veh_hp_xf[hp_key] = mw;

                        const uint32_t mbase = obj_cursor;
                        GpuObjectDraw& md = alloc_gpu_obj();
                        md.world = mw;
                        md.prev_world = prev_mw;
                        md.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
                        md.mat_params = { 0.36f, 0.42f, 0.0f, 2.0f };
                        md.tex_indices[0] = mm->submeshes[0].albedo_srv;
                        md.tex_indices[1] = mm->submeshes[0].detail_srv;
                        md.tex_indices[2] = mm->submeshes[0].detail_normal_srv;
                        md.tex_indices[3] = mm->submeshes[0].specular_srv;
                        draw_calls.push_back({ mm, mbase, 1u, false, false });
                    }
                }
            }
        }

        // Spinning Main & Tail Helicopter Rotors (stopped + charred on wrecks, skip player's own rotors in 1P cockpit/virtual HUD)
        if (!skip_1p_own_body) {
            const float mr_ang = v.is_wreck ? 0.42f : v.rotor_angle;
            const float tr_ang = v.is_wreck ? 0.0f : (v.rotor_angle * 2.4f);
            const Vec4 r_tint = v.is_wreck ? Vec4{ 0.08f, 0.07f, 0.07f, 1.0f } : veh_tint;
            if (const GpuMesh* rm = resolve_mesh(v.main_rotor_mesh_id); rm && obj_cursor < kMaxGpuObjects) {
                Mat4 rw = Mat4::rotation_y(mr_ang) * Mat4::translation(v.main_rotor_offset) * wmat;
                Mat4 prev_rw = rw;
                if (!camera_cut) {
                    auto pr = impl_->prev_veh_mrotor_xf.find(v.vehicle_id);
                    if (pr != impl_->prev_veh_mrotor_xf.end()) prev_rw = pr->second;
                }
                impl_->prev_veh_mrotor_xf[v.vehicle_id] = rw;
                const bool mr_skinned = v.main_rotor_has_skinning && v.main_rotor_bone_count > 0u &&
                                        v.main_rotor_palette_offset != UINT32_MAX &&
                                        (static_cast<uint64_t>(v.main_rotor_palette_offset) + v.main_rotor_bone_count <= raw_pal_cnt) &&
                                        rm->has_skinning && rm->skin_vb.valid();
                uint32_t mr_pal_ofs = UINT32_MAX, mr_prev_ofs = UINT32_MAX;
                if (mr_skinned) {
                    mr_pal_ofs = impl_->palettes.Find(rm, v.main_rotor_palette_offset, v.main_rotor_bone_count, false);
                    if (v.main_rotor_prev_palette_offset != UINT32_MAX &&
                        static_cast<uint64_t>(v.main_rotor_prev_palette_offset) + v.main_rotor_bone_count <= raw_prev_cnt) {
                        mr_prev_ofs = impl_->prev_palettes.Find(rm, v.main_rotor_prev_palette_offset, v.main_rotor_bone_count, false);
                    }
                }
                const uint32_t rbase = obj_cursor;
                GpuObjectDraw& rd = alloc_gpu_obj();
                rd.world = rw;
                rd.prev_world = prev_rw;
                rd.color_tint = r_tint;
                rd.mat_params = { v.is_wreck ? 0.88f : 0.32f, v.is_wreck ? 0.25f : 0.55f, 0.0f, 2.0f };
                rd.tex_indices[0] = rm->submeshes[0].albedo_srv;
                rd.tex_indices[1] = rm->submeshes[0].detail_srv;
                rd.tex_indices[2] = rm->submeshes[0].detail_normal_srv;
                rd.tex_indices[3] = rm->submeshes[0].specular_srv;
                if (mr_skinned) {
                    rd.skin_data[0] = mr_pal_ofs;
                    rd.skin_data[1] = mr_prev_ofs;
                    rd.skin_data[2] = v.main_rotor_bone_count;
                    rd.skin_data[3] = 1u;
                }
                draw_calls.push_back({ rm, rbase, 1u, false, v.is_wreck });
            }
            if (const GpuMesh* trm = resolve_mesh(v.tail_rotor_mesh_id); trm && obj_cursor < kMaxGpuObjects) {
                Mat4 trw = Mat4::rotation_x(tr_ang) * Mat4::translation(v.tail_rotor_offset) * wmat;
                Mat4 prev_trw = trw;
                if (!camera_cut) {
                    auto pt = impl_->prev_veh_trotor_xf.find(v.vehicle_id);
                    if (pt != impl_->prev_veh_trotor_xf.end()) prev_trw = pt->second;
                }
                impl_->prev_veh_trotor_xf[v.vehicle_id] = trw;
                const bool tr_skinned = v.tail_rotor_has_skinning && v.tail_rotor_bone_count > 0u &&
                                        v.tail_rotor_palette_offset != UINT32_MAX &&
                                        (static_cast<uint64_t>(v.tail_rotor_palette_offset) + v.tail_rotor_bone_count <= raw_pal_cnt) &&
                                        trm->has_skinning && trm->skin_vb.valid();
                uint32_t tr_pal_ofs = UINT32_MAX, tr_prev_ofs = UINT32_MAX;
                if (tr_skinned) {
                    tr_pal_ofs = impl_->palettes.Find(trm, v.tail_rotor_palette_offset, v.tail_rotor_bone_count, false);
                    if (v.tail_rotor_prev_palette_offset != UINT32_MAX &&
                        static_cast<uint64_t>(v.tail_rotor_prev_palette_offset) + v.tail_rotor_bone_count <= raw_prev_cnt) {
                        tr_prev_ofs = impl_->prev_palettes.Find(trm, v.tail_rotor_prev_palette_offset, v.tail_rotor_bone_count, false);
                    }
                }
                const uint32_t trbase = obj_cursor;
                GpuObjectDraw& trd = alloc_gpu_obj();
                trd.world = trw;
                trd.prev_world = prev_trw;
                trd.color_tint = r_tint;
                trd.mat_params = { v.is_wreck ? 0.88f : 0.32f, v.is_wreck ? 0.25f : 0.55f, 0.0f, 2.0f };
                trd.tex_indices[0] = trm->submeshes[0].albedo_srv;
                trd.tex_indices[1] = trm->submeshes[0].detail_srv;
                trd.tex_indices[2] = trm->submeshes[0].detail_normal_srv;
                trd.tex_indices[3] = trm->submeshes[0].specular_srv;
                if (tr_skinned) {
                    trd.skin_data[0] = tr_pal_ofs;
                    trd.skin_data[1] = tr_prev_ofs;
                    trd.skin_data[2] = v.tail_rotor_bone_count;
                    trd.skin_data[3] = 1u;
                }
                draw_calls.push_back({ trm, trbase, 1u, false, v.is_wreck });
            }
        }

        // Articulated Tank / Mobile AA Turret & Mounted TC M2 Browning HMG / Black Hawk Door Guns
        // (barrel_mesh_id is already merged into turret_mesh_id in tc2_level_loader.cpp — when turret_barrel_skinned_independently
        //  is true, tw rotates yaw-only while the Barrel bone handles pitch & -Z recoil!)
        if (!skip_1p_own_body) {
            if (const GpuMesh* tm = resolve_mesh(v.turret_mesh_id); tm && obj_cursor < kMaxGpuObjects) {
                const bool tur_skinned = v.turret_has_skinning && v.turret_bone_count > 0u &&
                                         v.turret_palette_offset != UINT32_MAX &&
                                         (static_cast<uint64_t>(v.turret_palette_offset) + v.turret_bone_count <= raw_pal_cnt) &&
                                         tm->has_skinning && tm->skin_vb.valid();
                uint32_t tur_pal_ofs = UINT32_MAX, tur_prev_ofs = UINT32_MAX;
                if (tur_skinned) {
                    tur_pal_ofs = impl_->palettes.Find(tm, v.turret_palette_offset, v.turret_bone_count, false);
                    if (v.turret_prev_palette_offset != UINT32_MAX &&
                        static_cast<uint64_t>(v.turret_prev_palette_offset) + v.turret_bone_count <= raw_prev_cnt) {
                        tur_prev_ofs = impl_->prev_palettes.Find(tm, v.turret_prev_palette_offset, v.turret_bone_count, false);
                    }
                }
                Mat4 tw;
                if (v.kind == VehicleKind::BlackHawk) {
                    tw = wmat;
                } else {
                    const Vec3 turret_world_pos = wmat.transform_point(v.turret_offset);
                    const float eff_tpitch = (v.turret_barrel_skinned_independently && tur_skinned) ? 0.0f : v.turret_pitch;
                    if (v.is_wreck) {
                        tw = Mat4::rotation_yaw_pitch_roll(v.turret_yaw, -eff_tpitch + wreck_pitch, wreck_roll) *
                             Mat4::translation(turret_world_pos);
                    } else {
                        tw = Mat4::rotation_yaw_pitch_roll(v.turret_yaw, -eff_tpitch, 0.0f) *
                             Mat4::translation(turret_world_pos);
                    }
                }
                Mat4 prev_tw = tw;
                if (!camera_cut) {
                    auto pt = impl_->prev_veh_turret_xf.find(v.vehicle_id);
                    if (pt != impl_->prev_veh_turret_xf.end()) prev_tw = pt->second;
                }
                impl_->prev_veh_turret_xf[v.vehicle_id] = tw;
                const uint32_t tbase = obj_cursor;
                GpuObjectDraw& td = alloc_gpu_obj();
                td.world = tw;
                td.prev_world = prev_tw;
                td.color_tint = veh_tint;
                td.mat_params = { 0.36f, 0.50f, 0.0f, 2.0f };
                td.tex_indices[0] = tm->submeshes[0].albedo_srv;
                td.tex_indices[1] = tm->submeshes[0].detail_srv;
                td.tex_indices[2] = tm->submeshes[0].detail_normal_srv;
                td.tex_indices[3] = tm->submeshes[0].specular_srv;
                if (tur_skinned) {
                    td.skin_data[0] = tur_pal_ofs;
                    td.skin_data[1] = tur_prev_ofs;
                    td.skin_data[2] = v.turret_bone_count;
                    td.skin_data[3] = 1u;
                    ++cur_skin_stats.skinned_draw_calls;
                    cur_skin_stats.nonzero_skinned_vertices += tm->nonzero_skin_vertex_count;
                }
                draw_calls.push_back({ tm, tbase, 1u, false, v.is_wreck });
                if (tur_skinned && dyn_skin_jobs.size() < 256u &&
                    distance_sq(v.pos, frame.camera_pos) <= 350.0f * 350.0f &&
                    tm->vb.srv_index != kInvalidDescriptor && tm->skin_vb.srv_index != kInvalidDescriptor &&
                    impl_->ctx.Caps().supports_dxr11) {
                    const float tur_dist = length(v.pos - frame.camera_pos);
                    const float tur_px = ComputeProjectedScreenPx(2.0f, tur_dist, fov_y_rad, viewport_h);
                    dyn_skin_jobs.push_back({ tm, tw, tur_pal_ofs, v.turret_bone_count, tur_dist, tur_px });
                }
            }
        }
    }

    // 3D Tumbling Rubble Debris Chunks (instanced matte fractured concrete/earth — zero blinding white cubes!)
    if (!frame.debris_chunks.empty() && impl_->debris_cube_mesh.valid()) {
        const uint32_t dbase = obj_cursor;
        for (const auto& db : frame.debris_chunks) {
            if (obj_cursor >= kMaxGpuObjects) break;
            Mat4 dm = Mat4::scale(db.scale) *
                      Mat4::rotation_z(db.rot_euler.z) * Mat4::rotation_x(db.rot_euler.x) * Mat4::rotation_y(db.rot_euler.y) *
                      Mat4::translation(db.pos);
            GpuObjectDraw& d = alloc_gpu_obj();
            d.world = dm;
            d.prev_world = dm;
            d.color_tint = { db.color_kind.x * 0.62f, db.color_kind.y * 0.58f, db.color_kind.z * 0.54f, 0.0f };
            d.mat_params = { 0.94f, 0.04f, 0.0f, 3.0f };
            d.tex_indices[0] = d.tex_indices[1] = d.tex_indices[2] = d.tex_indices[3] = 0u;
        }
        if (obj_cursor > dbase) {
            draw_calls.push_back({ &impl_->debris_cube_mesh, dbase, obj_cursor - dbase, false });
        }
    }

    // Flying 3D Frag Grenades
    if (!frame.active_grenades.empty() && impl_->grenade_mesh.valid() && !CarriedDraws::Has(impl_->carried_set.get(), 0u, 1u)) {
        const uint32_t gbase = obj_cursor;
        for (const auto& gp : frame.active_grenades) {
            if (obj_cursor >= kMaxGpuObjects) break;
            GpuObjectDraw& d = alloc_gpu_obj();
            d.world = Mat4::rotation_y(frame.time_sec * 6.0f) * Mat4::translation(gp);
            d.prev_world = d.world;
            d.color_tint = { 0.25f, 0.30f, 0.18f, 0.0f };
            d.mat_params = { 0.55f, 0.35f, 0.0f, 0.0f };
            d.tex_indices[0] = d.tex_indices[1] = d.tex_indices[2] = d.tex_indices[3] = 0u;
        }
        if (obj_cursor > gbase) {
            draw_calls.push_back({ &impl_->grenade_mesh, gbase, obj_cursor - gbase, false });
        }
    }

    // 3D Parachute Canopy (when player is parachuting!)
    if ((frame.player_parachuting || frame.hud.parachuting) && impl_->parachute_mesh.valid() && obj_cursor < kMaxGpuObjects) {
        const uint32_t pbase = obj_cursor;
        const GpuMesh* own = frame.hud.tc.active ? resolve_mesh(impl_->parachute_mesh_id) : nullptr; // TC's, its lines end at the shoulders
        if (own && !own->valid()) own = nullptr;
        GpuObjectDraw& pd = alloc_gpu_obj();
        pd.world = (own ? Mat4::translation({ 0.0f, 1.45f - own->bounds.min_pt.y, 0.0f }) * Mat4::rotation_z(std::sin(frame.time_sec * 1.9f) * 0.05f) : Mat4::identity()) *
                   Mat4::rotation_y(frame.player_parachute_yaw) * Mat4::translation(frame.player_parachute_pos);
        pd.prev_world = pd.world;
        pd.color_tint = own ? Vec4{ 1.0f, 1.0f, 1.0f, 0.0f } : Vec4{ 0.34f, 0.38f, 0.25f, 0.0f };
        pd.mat_params = { 0.85f, 0.02f, 0.0f, 0.0f };
        pd.tex_indices[0] = own && !own->submeshes.empty() ? own->submeshes[0].albedo_srv : 0u;
        pd.tex_indices[1] = pd.tex_indices[2] = pd.tex_indices[3] = 0u;
        draw_calls.push_back({ own ? own : &impl_->parachute_mesh, pbase, 1u, false });
    }

    // Control Point Flagpoles & Animated Team Banners (parity with DX11!)
    // (on TC maps poles and flags belong to the level, see core/tc_flags.h)
    if (!impl_->tc.Active() && !frame.control_points.empty() && impl_->flag_pole_mesh.valid() && impl_->flag_banner_mesh.valid()) {
        const uint32_t pole_base = obj_cursor;
        for (const auto& cp : frame.control_points) {
            if (obj_cursor >= kMaxGpuObjects) break;
            GpuObjectDraw& pd = alloc_gpu_obj();
            pd.world = Mat4::translation(cp.pos);
            pd.prev_world = pd.world;
            pd.color_tint = { 0.72f, 0.75f, 0.78f, 0.0f };
            pd.mat_params = { 0.35f, 0.65f, 0.0f, 0.0f };
            if (frame.fx.active) { pd.color_tint = { 0.17f, 0.18f, 0.19f, 0.0f }; pd.mat_params = { 0.55f, 0.1f, 0.0f, 0.0f }; } // painted steel
            pd.tex_indices[0] = pd.tex_indices[1] = pd.tex_indices[2] = pd.tex_indices[3] = 0u;
        }
        if (obj_cursor > pole_base) {
            draw_calls.push_back({ &impl_->flag_pole_mesh, pole_base, obj_cursor - pole_base, false });
        }

        const uint32_t ban_base = obj_cursor;
        for (const auto& cp : frame.control_points) {
            if (obj_cursor >= kMaxGpuObjects) break;
            const float cap_h = 3.0f + 9.8f * std::abs(cp.capture_progress);
            const float flutter = std::sin(frame.time_sec * 3.8f + cp.pos.x * 0.1f) * 0.16f;
            Vec3 fcol = { 0.88f, 0.90f, 0.94f };
            if (cp.capture_progress > 0.05f) {
                fcol = { 0.16f, 0.65f, 0.98f };
            } else if (cp.capture_progress < -0.05f) {
                fcol = { 0.95f, 0.22f, 0.18f };
            } else if (cp.owner_team == 1) {
                fcol = { 0.16f, 0.65f, 0.98f };
            } else if (cp.owner_team == 2) {
                fcol = { 0.95f, 0.22f, 0.18f };
            }
            GpuObjectDraw& bd = alloc_gpu_obj();
            bd.world = Mat4::rotation_y(flutter) * Mat4::translation(cp.pos + Vec3{ 0.0f, cap_h, 0.0f });
            bd.prev_world = bd.world;
            bd.color_tint = { fcol.x, fcol.y, fcol.z, 0.0f };
            bd.mat_params = { 0.78f, 0.05f, 0.0f, 0.0f };
            bd.tex_indices[0] = bd.tex_indices[1] = bd.tex_indices[2] = bd.tex_indices[3] = 0u;
        }
        if (obj_cursor > ban_base) {
            draw_calls.push_back({ &impl_->flag_banner_mesh, ban_base, obj_cursor - ban_base, false });
        }
    }

    // 3D Rush M-COM Stations + Pulsing Status Beacons (active sector M-COMs)
    // (on TC maps the stations belong to the level)
    if (!impl_->tc.Active() && frame.hud.rush_active && frame.hud.rush_mcom_count > 0u &&
        impl_->rush_mcom_chassis_mesh.valid() && impl_->rush_mcom_beacon_mesh.valid()) {
        const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
        for (uint8_t mi = 0u; mi < mcnt; ++mi) {
            const auto& mcom = frame.hud.rush_mcoms[mi];
            if (mcom.sector != frame.hud.rush_sector) continue;
            if (obj_cursor + 2u > kMaxGpuObjects) break;
            const float yaw = (mcom.index & 1u) ? -0.22f : 0.22f;
            Mat4 mcom_xf = Mat4::rotation_y(yaw) * Mat4::translation(mcom.pos);
            Vec4 chassis_tint{ 1.0f, 1.0f, 1.0f, 0.0f };
            Vec4 beacon_tint{ 1.25f, 0.78f, 0.16f, 0.0f };
            if (mcom.state == 2u) {
                mcom_xf = Mat4::rotation_z(0.14f) * Mat4::rotation_x(-0.10f) * Mat4::rotation_y(yaw) *
                          Mat4::translation(mcom.pos + Vec3{ 0.0f, -0.06f, 0.0f });
                chassis_tint = { 0.22f, 0.19f, 0.17f, 0.65f };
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

            const uint32_t cbase = obj_cursor;
            GpuObjectDraw& cd = alloc_gpu_obj();
            cd.world = mcom_xf;
            cd.prev_world = mcom_xf;
            cd.color_tint = chassis_tint;
            cd.mat_params = { (mcom.state == 2u) ? 0.88f : 0.46f, (mcom.state == 2u) ? 0.18f : 0.45f, 0.0f, 3.0f };
            cd.tex_indices[0] = cd.tex_indices[1] = cd.tex_indices[2] = cd.tex_indices[3] = 0u;
            draw_calls.push_back({ &impl_->rush_mcom_chassis_mesh, cbase, 1u, false });
            if (impl_->rush_mcom_chassis_mesh.blas_index != UINT32_MAX) {
                RtInstanceDesc ri{};
                ri.blas_index = impl_->rush_mcom_chassis_mesh.blas_index;
                ri.instance_id = impl_->rush_mcom_chassis_mesh.rt_lut_base;
                ri.mask = 0x02u;
                ri.world = mcom_xf;
                rt_instances.push_back(ri);
            }

            const uint32_t bbase = obj_cursor;
            GpuObjectDraw& bd = alloc_gpu_obj();
            bd.world = mcom_xf;
            bd.prev_world = mcom_xf;
            bd.color_tint = beacon_tint;
            bd.mat_params = { 0.18f, 0.05f, 0.0f, -1.0f }; // < -0.5: HDR Emissive M-COM beacon/screen
            bd.tex_indices[0] = bd.tex_indices[1] = bd.tex_indices[2] = bd.tex_indices[3] = 0u;
            draw_calls.push_back({ &impl_->rush_mcom_beacon_mesh, bbase, 1u, false });
        }
    }

    // Sprint 64: Physical 3D Deployed World Gadgets (AmmoBox, MedkitBag, Sticky C4, AT Mine, Claymore, T-UGS, Smoke!)
    if (!frame.deployed_gadgets.empty()) {
        for (const auto& dg : frame.deployed_gadgets) {
            if (obj_cursor >= kMaxGpuObjects) break;
            if (dg.gadget_id == 0u || dg.gadget_id >= static_cast<uint32_t>(KitGadgetId::Count)) continue;
            if (CarriedDraws::Has(impl_->carried_set.get(), dg.gadget_id, static_cast<uint8_t>(dg.team))) continue;
            const GpuMesh* gm = impl_->gadget_meshes[dg.gadget_id].valid()
                ? &impl_->gadget_meshes[dg.gadget_id]
                : resolve_mesh(impl_->gadget_mesh_ids[dg.gadget_id]);
            if (!gm || !gm->valid()) continue;

            Mat4 rot = Mat4::rotation_y(dg.yaw);
            const Vec3 nrm = normalize(dg.normal, { 0.0f, 1.0f, 0.0f });
            if (nrm.y < 0.92f) {
                const Vec3 fwd_ref{ std::sin(dg.yaw), 0.0f, std::cos(dg.yaw) };
                Vec3 rgt_ax = normalize(cross(nrm, fwd_ref), { 1.0f, 0.0f, 0.0f });
                if (length_sq(rgt_ax) < 0.01f) rgt_ax = normalize(cross(nrm, Vec3{ 0.0f, 1.0f, 0.0f }), { 1.0f, 0.0f, 0.0f });
                const Vec3 fwd_ax = normalize(cross(rgt_ax, nrm), { 0.0f, 0.0f, 1.0f });
                rot = Mat4::identity();
                rot.m[0][0] = rgt_ax.x; rot.m[0][1] = rgt_ax.y; rot.m[0][2] = rgt_ax.z;
                rot.m[1][0] = nrm.x;    rot.m[1][1] = nrm.y;    rot.m[1][2] = nrm.z;
                rot.m[2][0] = fwd_ax.x; rot.m[2][1] = fwd_ax.y; rot.m[2][2] = fwd_ax.z;
            }
            Mat4 local_fix = Mat4::identity();
            if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::AtMine) && gm->bounds.valid()) {
                const Vec3 gext = gm->bounds.max_pt - gm->bounds.min_pt;
                if (gext.y > gext.z * 1.6f) {
                    // Lay upright 1P AT Mine disc flat horizontal on ground with pressure-plate facing +Y!
                    const float cy = (gm->bounds.min_pt.y + gm->bounds.max_pt.y) * 0.5f;
                    const float lift_y = std::max(0.01f, -gm->bounds.min_pt.z);
                    local_fix = Mat4::translation({ 0.0f, -cy, 0.0f }) * Mat4::rotation_x(-kHalfPi) * Mat4::translation({ 0.0f, lift_y, 0.0f });
                }
            }
            const uint32_t gbase = obj_cursor;
            GpuObjectDraw& gd = alloc_gpu_obj();
            gd.world = local_fix * rot * Mat4::translation(dg.pos);
            gd.prev_world = gd.world;
            gd.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
            gd.mat_params = { 0.56f, 0.18f, 0.0f, 5.5f }; // >=5.5: TC weapon/gadget PBR in world space (NOT 1P overlay!)
            gd.tex_indices[0] = gm->submeshes[0].albedo_srv;
            gd.tex_indices[1] = gm->submeshes[0].detail_srv;
            gd.tex_indices[2] = gm->submeshes[0].detail_normal_srv;
            gd.tex_indices[3] = gm->submeshes[0].specular_srv;
            draw_calls.push_back({ gm, gbase, 1u, false });
        }
    }

    // 1P 3D Aircraft Cockpit (when flying in Cockpit+Dash mode!)
    if (frame.active_cockpit_mesh_id >= 0 && !frame.hud.vehicle_third_person && obj_cursor < kMaxGpuObjects) {
        if (const GpuMesh* cm = resolve_mesh(frame.active_cockpit_mesh_id)) {
            const uint32_t cbase = obj_cursor;
            GpuObjectDraw& cd = alloc_gpu_obj();
            cd.world = frame.active_cockpit_transform;
            cd.prev_world = frame.active_cockpit_transform;
            cd.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
            cd.mat_params = { 0.42f, 0.38f, 0.0f, 4.0f }; // 4.0 = 1P Overlay (skip TAA ghosting!)
            cd.tex_indices[0] = cm->submeshes[0].albedo_srv;
            cd.tex_indices[1] = cm->submeshes[0].detail_srv;
            cd.tex_indices[2] = cm->submeshes[0].detail_normal_srv;
            cd.tex_indices[3] = cm->submeshes[0].specular_srv;
            draw_calls.push_back({ cm, cbase, 1u, true });
        }
    }

    // 1P Handheld Weapon Viewmodel (F-R3b WeaponMountAnchors + ComputeViewmodelCarryAngles + F-R5 shared vm_proj/vm_vp)
    bool drew_1p_weapon = false;
    bool has_fp_weapon_world = false;
    bool hide_for_8x_scope_active = false; // Also while looking through the binoculars
    Mat4 fp_weapon_world = Mat4::identity();
    WeaponMountAnchors fp_active_anchors = frame.held_model ? frame.held_model->anchors : DefaultWeaponMountAnchors(frame.hud.kit);
    std::vector<std::pair<const GpuMesh*, uint32_t>> fp_glass_draws;
    UploadAllocation vm_alloc{};
    {
        const float fdt = (frame.dt_sec > 0.0f) ? frame.dt_sec : (1.0f / 60.0f);
        const bool hud_reloading = (frame.hud.reload_progress > 0.001f);
        const bool slot_allows_ads = (frame.hud.active_slot <= 1u) ||
            ((frame.hud.active_slot == 2u && frame.hud.gadget1_id == KitGadgetId::M320GrenadeLauncher) ||
             (frame.hud.active_slot == 3u && frame.hud.gadget2_id == KitGadgetId::M320GrenadeLauncher));
        const float target_ads = (frame.hud.ads_active && slot_allows_ads && !hud_reloading && !frame.hud.swimming) ? 1.0f : 0.0f;
        const float ads_rate = clamp_val(fdt * 14.0f, 0.0f, 1.0f);
        impl_->fp_ads_blend = (frame.dt_sec > 0.0f) ? lerp(impl_->fp_ads_blend, target_ads, ads_rate) : target_ads;
        if (std::abs(impl_->fp_ads_blend - target_ads) < 0.008f) impl_->fp_ads_blend = target_ads;
    }
    const float vm_aspect = static_cast<float>(impl_->width) / static_cast<float>(std::max<uint32_t>(1u, impl_->height));
    const float vm_fov_deg = frame.held_model ? frame.held_fov_deg : lerp(58.0f, 48.0f, clamp_val(impl_->fp_ads_blend, 0.0f, 1.0f));
    const Mat4 vm_proj = Mat4::perspective_lh(deg_to_rad(vm_fov_deg), vm_aspect, 0.015f, 20.0f);
    const Mat4 vm_vp = frame.camera_view * vm_proj;

    Mat4 cam_to_world = Mat4::identity();
    cam_to_world.m[0][0] = frame.camera_right.x; cam_to_world.m[0][1] = frame.camera_right.y; cam_to_world.m[0][2] = frame.camera_right.z;
    cam_to_world.m[1][0] = frame.camera_up.x;    cam_to_world.m[1][1] = frame.camera_up.y;    cam_to_world.m[1][2] = frame.camera_up.z;
    cam_to_world.m[2][0] = frame.camera_fwd.x;   cam_to_world.m[2][1] = frame.camera_fwd.y;   cam_to_world.m[2][2] = frame.camera_fwd.z;
    cam_to_world.m[3][0] = frame.camera_pos.x;   cam_to_world.m[3][1] = frame.camera_pos.y;   cam_to_world.m[3][2] = frame.camera_pos.z;

    bool has_skinned_1p_viewmodel = false;
    for (const auto& sd : frame.skinned_draws) {
        if (sd.is_1p_overlay) {
            has_skinned_1p_viewmodel = true;
            break;
        }
    }

    if (frame.screen == AppScreen::Playing && frame.hud.player_alive && !frame.hud.free_cam && !frame.held_model && !frame.outside.on &&
        (has_skinned_1p_viewmodel || !frame.hud.tc.active || impl_->fp_weapon_meshes[static_cast<size_t>(frame.hud.kit) % static_cast<size_t>(KitId::Count)].valid()) &&
        frame.hud.in_vehicle_idx < 0 && !frame.player_parachuting && !frame.hud.parachuting &&
        !frame.hud.swimming && !LooksThroughDevice(frame.hud.tc.remote)) {
        const size_t kit_i = static_cast<size_t>(frame.hud.kit) % static_cast<size_t>(KitId::Count);
        const uint8_t slot = HudHoldsPrimary(frame.hud) ? 0u : frame.hud.active_slot;
        const KitGadgetId held_gadget = HudHeldGadget(frame.hud);
        const KitLoadoutSelection def_sel = DefaultKitLoadout(frame.hud.kit);
        const bool optic_valid = IsOpticValidForKit(frame.hud.kit, frame.hud.active_optic);
        const OpticAttachment eff_optic = optic_valid ? frame.hud.active_optic : def_sel.optic;
        const bool hide_for_8x_scope = HudUsesBinoculars(frame.hud) || frame.through_scope ||
                                       (!frame.own_gun_moves && slot == 0u && frame.hud.ads_active &&
                                        (eff_optic == OpticAttachment::RifleScope8x ||
                                         frame.hud.weapon_idx == 3 ||
                                         (frame.hud.kit == KitId::Sniper && !optic_valid)));
        hide_for_8x_scope_active = hide_for_8x_scope;

        if (!has_skinned_1p_viewmodel && !hide_for_8x_scope &&
            distance_sq(frame.camera_pos, frame.hud.pos) <= 12.0f &&
            obj_cursor + 5u < kMaxGpuObjects) {
            const float ads = clamp_val(impl_->fp_ads_blend, 0.0f, 1.0f);
            const bool is_reloading = (frame.hud.reload_progress > 0.001f);
            const float rel_prog = clamp_val(frame.hud.reload_progress, 0.0f, 1.0f);

            const GpuMesh* main_mesh = nullptr;
            const GpuMesh* optic_mesh = nullptr;
            const GpuMesh* barrel_mesh = nullptr;
            const GpuMesh* under_mesh = nullptr;
            Mat4 optic_local_xf  = Mat4::identity();
            Mat4 barrel_local_xf = Mat4::identity();
            Mat4 under_local_xf  = Mat4::identity();
            Vec3 sight = impl_->fp_sight_anchor[kit_i];
            float sight_rear_z = impl_->fp_sight_rear_z[kit_i];

            float hip_x = 0.168f;
            float hip_sight_y = -0.092f;
            float hip_sight_z = 0.315f;
            float eye_relief_z = 0.255f;

            if (slot == 0u) {
                bool use_base_anchors = false;
                const uint8_t pwid = static_cast<uint8_t>(ClampPrimaryWeaponId(frame.hud.primary_weapon_id));
                const int32_t ex_1p_idx = (pwid > 0u && pwid < static_cast<uint8_t>(PrimaryWeaponId::Count))
                    ? impl_->extra_weapon_1p_idx[pwid] : -1;
                if (ex_1p_idx >= 0 && static_cast<size_t>(ex_1p_idx) < impl_->extra_weapon_meshes.size() &&
                    impl_->extra_weapon_meshes[static_cast<size_t>(ex_1p_idx)].valid()) {
                    main_mesh = &impl_->extra_weapon_meshes[static_cast<size_t>(ex_1p_idx)];
                    const AABB& wb = main_mesh->bounds;
                    if (wb.valid()) {
                        sight = { 0.0f, wb.max_pt.y - 0.012f, (wb.min_pt.z + wb.max_pt.z) * 0.25f };
                        sight_rear_z = sight.z - 0.055f;
                    }
                    use_base_anchors = (impl_->extra_weapon_ant_anchors[pwid].valid);
                } else if (impl_->fp_base_weapon_meshes[kit_i].valid()) {
                    main_mesh = &impl_->fp_base_weapon_meshes[kit_i];
                    sight = impl_->fp_base_sight_anchor[kit_i];
                    sight_rear_z = impl_->fp_base_sight_rear_z[kit_i];
                    use_base_anchors = true;
                } else if (impl_->fp_weapon_meshes[kit_i].valid()) {
                    main_mesh = &impl_->fp_weapon_meshes[kit_i];
                }

                fp_active_anchors = (ex_1p_idx >= 0 && impl_->extra_weapon_ant_anchors[pwid].valid)
                    ? impl_->extra_weapon_ant_anchors[pwid]
                    : (use_base_anchors ? impl_->fp_base_mount_anchors[kit_i]
                                        : impl_->fp_mount_anchors[kit_i]);

                if (use_base_anchors) {
                    const size_t oi = static_cast<size_t>(eff_optic);
                    if (oi < kOpticSlots && impl_->fp_optic_meshes[oi].valid()) {
                        optic_mesh = &impl_->fp_optic_meshes[oi];
                        const Vec3 optic_local_ofs = fp_active_anchors.effective_optic_mount();
                        const float oscale = (fp_active_anchors.optic_scale > 0.01f) ? fp_active_anchors.optic_scale : 1.0f;
                        optic_local_xf = Mat4::scale(oscale) * Mat4::translation(optic_local_ofs);
                        sight = optic_local_ofs + impl_->fp_optic_sight_anchor[oi] * oscale;
                        sight_rear_z = optic_local_ofs.z + impl_->fp_optic_sight_rear_z[oi] * oscale;
                    }
                }

                // Mount Barrel attachment (Suppressor / Heavy Barrel) coaxially flush on WeaponMountAnchors::barrel_muzzle_offset!
                const size_t bi = static_cast<size_t>(frame.hud.active_barrel);
                if (main_mesh && bi > 0u && bi < kBarrelSlots && impl_->fp_barrel_meshes[bi].valid()) {
                    barrel_mesh = &impl_->fp_barrel_meshes[bi];
                    const Vec3& ba = fp_active_anchors.barrel_muzzle_offset;
                    if (bi == 1u) {
                        const Vec3 supp_pos{ ba.x, ba.y, ba.z - 0.025f };
                        barrel_local_xf = Mat4::scale({ 0.72f, 0.72f, 1.06f }) * Mat4::translation(supp_pos);
                    } else {
                        const Vec3 hb_pos{ ba.x, ba.y, ba.z - 0.012f };
                        barrel_local_xf = Mat4::scale({ 0.74f, 0.74f, 1.05f }) * Mat4::translation(hb_pos);
                    }
                }
                // Mount Underbarrel / Rail attachment using WeaponMountAnchors::handguard_bottom_offset & handguard_right_offset!
                const size_t ui = static_cast<size_t>(frame.hud.active_underbarrel);
                if (main_mesh && ui > 0u && ui < kUnderbarrelSlots && impl_->fp_underbarrel_meshes[ui].valid()) {
                    under_mesh = &impl_->fp_underbarrel_meshes[ui];
                    if (ui == 1u) {
                        under_local_xf = Mat4::translation(fp_active_anchors.handguard_bottom_offset);
                    } else if (ui == 2u) {
                        const float lms = (fp_active_anchors.laser_mount_scale > 0.01f) ? fp_active_anchors.laser_mount_scale : 0.76f;
                        under_local_xf = Mat4::scale(lms) * Mat4::translation(fp_active_anchors.handguard_right_offset);
                    } else {
                        const Vec3 uext = under_mesh->bounds.max_pt - under_mesh->bounds.min_pt;
                        const Mat4 bipod_rot = (uext.x > uext.z * 1.5f) ? Mat4::rotation_y(-kHalfPi) : Mat4::identity();
                        const Vec3& hb = fp_active_anchors.handguard_bottom_offset;
                        under_local_xf = bipod_rot * Mat4::translation({ hb.x, hb.y, hb.z + 0.08f });
                    }
                }

                // Per-kit hip framing + exact per-optic ADS eye relief (zero clipping, full glass sight picture!)
                if (frame.hud.kit == KitId::Sniper) {
                    hip_x = 0.180f; hip_sight_y = -0.094f; hip_sight_z = 0.325f;
                } else if (frame.hud.kit == KitId::Support) {
                    hip_x = 0.186f; hip_sight_y = -0.090f; hip_sight_z = 0.320f;
                } else if (frame.hud.kit == KitId::Medic) {
                    hip_x = 0.166f; hip_sight_y = -0.090f; hip_sight_z = 0.310f;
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
            } else if (slot == 1u) {
                if (impl_->fp_sidearm_mesh.valid()) {
                    main_mesh = &impl_->fp_sidearm_mesh;
                    sight = impl_->fp_sidearm_sight_anchor;
                    sight_rear_z = impl_->fp_sidearm_sight_rear_z;
                    hip_x = 0.130f; hip_sight_y = -0.095f; hip_sight_z = 0.300f; eye_relief_z = 0.275f;
                }
            } else if (held_gadget != KitGadgetId::None) {
                const KitGadgetId gid = held_gadget;
                const size_t gi = static_cast<size_t>(gid);
                if (gi > 0u && gi < static_cast<size_t>(KitGadgetId::Count) && impl_->gadget_meshes[gi].valid()) {
                    main_mesh = &impl_->gadget_meshes[gi];
                    const AABB& gb = main_mesh->bounds;
                    const Vec3 gc = (gb.min_pt + gb.max_pt) * 0.5f;
                    sight = { gc.x, gb.max_pt.y - 0.015f, gc.z };
                    sight_rear_z = gb.min_pt.z;
                    if (gid == KitGadgetId::M320GrenadeLauncher) {
                        hip_x = 0.165f; hip_sight_y = -0.095f; hip_sight_z = 0.335f; eye_relief_z = 0.260f;
                    } else if (gid == KitGadgetId::AtLauncher) {
                        hip_x = 0.200f; hip_sight_y = -0.072f; hip_sight_z = 0.325f; eye_relief_z = 0.205f;
                    } else if (gid == KitGadgetId::Knife) {
                        hip_x = 0.145f; hip_sight_y = -0.105f; hip_sight_z = 0.340f; eye_relief_z = 0.310f;
                    } else {
                        hip_x = 0.150f; hip_sight_y = -0.115f; hip_sight_z = 0.390f; eye_relief_z = 0.350f;
                    }
                }
            } else if (slot == 4u && impl_->grenade_mesh.valid()) {
                main_mesh = &impl_->grenade_mesh;
                sight = { 0.0f, 0.03f, 0.0f };
                sight_rear_z = -0.06f;
                hip_x = 0.145f; hip_sight_y = -0.110f; hip_sight_z = 0.340f; eye_relief_z = 0.340f;
            }

            if (main_mesh && main_mesh->valid()) {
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
                Vec3 ofs = lerp(hip_ofs, ads_ofs, ads);

                const float spd = frame.own_gun_moves ? 0.0f : clamp_val(frame.hud.move_speed_norm, 0.0f, 1.0f);
                const float sprint_f = frame.hud.sprinting
                    ? 1.0f
                    : clamp_val((spd - 0.65f) / 0.35f, 0.0f, 1.0f);
                const float rec = clamp_val(frame.hud.weapon_recoil, 0.0f, 1.5f);
                const float sway_damp = 1.0f - ads * 0.88f;
                const float bob = std::sin(frame.time_sec * (frame.hud.sprinting ? 8.2f : 5.8f)) * (0.008f + 0.007f * sprint_f) * spd * sway_damp;
                const float sway_x = std::cos(frame.time_sec * (frame.hud.sprinting ? 4.1f : 2.9f)) * (0.006f + 0.008f * sprint_f) * spd * sway_damp;
                ofs.x += sway_x;
                ofs.y += bob + rec * lerp(0.010f, 0.004f, ads);
                ofs.z -= rec * lerp(0.042f, 0.018f, ads);

                const float ready = clamp_val(frame.hud.weapon_ready_blend, 0.0f, 1.0f);
                const float carry_raw = clamp_val(frame.tactical_beam.viewmodel_carry_blend, 0.0f, 1.0f);
                const float fallback_carry = (1.0f - ads) * (1.0f - ready);
                const float carry = (slot == 0u) ? ((carry_raw > 0.001f ? carry_raw : fallback_carry) * (is_reloading ? 0.0f : 1.0f)) : 0.0f;
                const ViewmodelCarryAngles ca = ComputeViewmodelCarryAngles(carry, sprint_f, ads, true);
                float pitch_kick = -rec * lerp(0.11f, 0.045f, ads) + ca.pitch_rad;
                float yaw_local  = ca.yaw_rad;
                float roll_local = ca.roll_rad;
                if (carry > 0.001f) {
                    ofs.x += lerp(-0.025f, -0.045f, sprint_f) * carry;
                    ofs.y += lerp(-0.045f, -0.065f, sprint_f) * carry;
                    ofs.z += lerp(-0.030f, -0.045f, sprint_f) * carry;
                }

                if (slot == 5u && frame.hud.knife_swing01 > 0.0f) {
                    const ViewmodelSlashPose sl = ComputeViewmodelSlashPose(frame.hud.knife_swing01);
                    ofs += sl.ofs;
                    pitch_kick += sl.pitch_rad;
                    yaw_local += sl.yaw_rad;
                    roll_local += sl.roll_rad;
                }
                if (is_reloading) {
                    const float env = std::sin(rel_prog * kPi);
                    roll_local += deg_to_rad(32.0f) * env;
                    pitch_kick += deg_to_rad(12.0f) * env;
                    ofs.y -= 0.12f * env;
                    ofs.x -= 0.04f * env;
                }

                const Mat4 rot_only = Mat4::rotation_z(roll_local) * Mat4::rotation_x(pitch_kick) * Mat4::rotation_y(yaw_local);
                const Vec3 eye_local{ sight.x, sight.y, sight_rear_z };
                const float eye_cam_z = rot_only.transform_dir(eye_local).z + ofs.z;
                if (eye_cam_z < 0.045f) {
                    ofs.z += (0.045f - eye_cam_z);
                }

                const Mat4 weapon_world = rot_only * Mat4::translation(ofs) * (frame.own_gun_moves ? frame.gun_moves : Mat4::identity()) * cam_to_world;
                fp_weapon_world = weapon_world;
                has_fp_weapon_world = (slot == 0u);
                auto push_1p_part = [&](const GpuMesh* m, const Mat4& world_xf) {
                    if (!m || !m->valid() || obj_cursor >= kMaxGpuObjects) return;
                    const uint32_t wbase = obj_cursor;
                    GpuObjectDraw& wd = alloc_gpu_obj();
                    wd.world = world_xf;
                    wd.prev_world = world_xf;
                    wd.color_tint = { 0.94f, 0.95f, 0.97f, 0.0f };
                    wd.mat_params = { 0.48f, 0.22f, 0.0f, 5.0f }; // 5.0 = Turncoat TC Weapon PBR + 1P Overlay!
                    wd.tex_indices[0] = m->submeshes[0].albedo_srv;
                    wd.tex_indices[1] = m->submeshes[0].detail_srv;
                    wd.tex_indices[2] = m->submeshes[0].detail_normal_srv;
                    wd.tex_indices[3] = m->submeshes[0].specular_srv;
                    draw_calls.push_back({ m, wbase, 1u, true });
                    for (const auto& sm : m->submeshes) {
                        if (sm.is_optic_glass && sm.index_count > 0u) {
                            fp_glass_draws.push_back({ m, wbase });
                            break;
                        }
                    }
                };

                push_1p_part(main_mesh, weapon_world);
                if (slot == 0u) {
                    const uint8_t u = frame.player_uniform != 0u ? frame.player_uniform : frame.hud.player_team;
                    const GpuMesh* arms_m = (u == 2u && impl_->fp_arms_mesh_t2.valid()) ? &impl_->fp_arms_mesh_t2
                                          : (impl_->fp_arms_mesh_t1.valid() ? &impl_->fp_arms_mesh_t1 : nullptr);
                    if (arms_m) push_1p_part(arms_m, weapon_world);
                }
                if (optic_mesh)  push_1p_part(optic_mesh,  optic_local_xf  * weapon_world);
                if (barrel_mesh) push_1p_part(barrel_mesh, barrel_local_xf * weapon_world);
                if (under_mesh)  push_1p_part(under_mesh,  under_local_xf  * weapon_world);
                drew_1p_weapon = true;
            }
        }
    }

    StageClock::Mark("vehicles, gadgets, own weapon");
    // Partition live Soldiers by Variant Mesh + build spatially matched prev_soldier_buf for ghost-free TAA motion vectors!
    const bool inject_chute_player = (frame.player_parachuting || frame.hud.parachuting) && frame.hud.player_alive && !frame.hud.tc.active;
    const bool inject_downed_player = frame.player_downed_3p && !inject_chute_player;
    const uint32_t extra_player_n = (inject_chute_player ? 1u : 0u) + (inject_downed_player ? 1u : 0u);
    const uint32_t base_soldier_count = static_cast<uint32_t>(std::min<size_t>(
        frame.soldiers.size(),
        (kMaxGpuSoldiers > extra_player_n) ? (kMaxGpuSoldiers - extra_player_n) : 0u));

    struct SoldierBucketDraw {
        const GpuMesh* mesh = nullptr;
        uint32_t base_inst = 0u;
        uint32_t count = 0u;
        uint32_t lod_idx = 0u;
    };
    std::vector<SoldierBucketDraw> soldier_bucket_draws;
    std::vector<uint32_t> dst_to_orig_si;
    uint32_t soldier_count = 0u;

    // Guns and gadgets, carried or lying about
    const auto draw_carried = [&](const SoldierInstance* own) {
        const bool armed = impl_->BuildCarried(frame, frustum, own, fov_y_rad, viewport_h);
        if (!impl_->carried_gpu) return armed;
        const GpuMesh& cm = impl_->carried_gpu->parts[HeldModel::Always];
        for (const CarriedDraws::Batch& b : impl_->carried.seen) {
            const uint32_t cbase = obj_cursor;
            const GpuSubMesh& csm = cm.submeshes[b.first_sub];
            for (uint32_t k = b.first; k < b.first + b.count && obj_cursor < kMaxGpuObjects; ++k) {
                GpuObjectDraw& wd = alloc_gpu_obj();
                wd.world = impl_->carried.instances[k].world;
                wd.prev_world = camera_cut ? wd.world : impl_->carried.instances[k].before;
                wd.color_tint = { 0.94f, 0.95f, 0.97f, impl_->carried.instances[k].warm };
                wd.mat_params = { 0.48f, 0.22f, 0.0f, 6.0f };
                wd.tex_indices[0] = csm.albedo_srv;
                wd.tex_indices[1] = csm.detail_srv;
                wd.tex_indices[2] = csm.detail_normal_srv;
                wd.tex_indices[3] = csm.specular_srv;
            }
            if (obj_cursor <= cbase) continue;
            draw_calls.push_back({ &cm, cbase, obj_cursor - cbase, false, false, 0u, b.first_sub, b.subs });
            draw_calls.back().coat = b.coat;
        }
        for (const CarriedDraws::Near& c : impl_->carried.near_by) {
            const Impl::CarriedRt& rt = impl_->carried_rt[c.mesh][c.level];
            if (rt.blas == UINT32_MAX) continue;
            RtInstanceDesc ri{};
            ri.blas_index = rt.blas;
            ri.instance_id = rt.lut;
            ri.mask = 0x04u;
            ri.world = c.world;
            rt_instances.push_back(ri);
        }
        return armed;
    };
    if (base_soldier_count + extra_player_n == 0u) draw_carried(nullptr);
    if (base_soldier_count + extra_player_n > 0u) {
        // put together here: reading the graphics card's own memory back is slow
        impl_->soldiers_now.resize(base_soldier_count + 2u);
        SoldierInstance* const s_dst = impl_->soldiers_now.data();
        SoldierInstance extra_insts[2]{};
        uint8_t extra_camos[2]{};
        uint8_t extra_kits[2]{};
        uint32_t extra_written = 0u;
        if (inject_chute_player) {
            SoldierInstance ps{};
            ps.pos = frame.player_parachute_pos;
            ps.yaw = frame.player_parachute_yaw;
            const uint32_t pteam = (frame.player_uniform != 0u ? frame.player_uniform : frame.hud.player_team) == 2 ? 2u : 1u;
            const uint32_t pweap = soldier_held_item(frame.hud.kit, static_cast<KitEquipSlot>(frame.hud.active_slot));
            ps.team_and_flags = pack_soldier_flags(pteam, pweap, false, false, false, false, 0u, 0.0f, 0.20f,
                                                   static_cast<uint32_t>(frame.hud.kit), false);
            ps.anim_phase = frame.time_sec * 1.9f;
            ps.pitch_or_muzzle = 0.0f;
            ps.hp_frac = clamp_val(frame.hud.hp / std::max(1.0f, frame.hud.max_hp), 0.0f, 1.0f);
            extra_camos[extra_written] = frame.hud.soldier_camo;
            extra_kits[extra_written] = static_cast<uint8_t>(frame.hud.kit);
            extra_insts[extra_written++] = ps;
        }
        if (inject_downed_player) {
            SoldierInstance ps{};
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

        const size_t var_cnt = impl_->soldier_variant_meshes.size();
        const size_t fallback_t1_b = var_cnt;
        const size_t fallback_t2_b = var_cnt + 1u;
        const size_t fallback_cap_b = var_cnt + 2u;
        const size_t total_buckets = var_cnt + 3u;

        auto bucket_mesh_ptr = [&](size_t b) -> const GpuMesh* {
            if (b < var_cnt) {
                const GpuMesh& gm = impl_->soldier_variant_meshes[b];
                if (gm.valid()) return &gm;
            }
            if (b == fallback_t1_b && impl_->soldier_mesh_t1.valid()) return &impl_->soldier_mesh_t1;
            if (b == fallback_t2_b && impl_->soldier_mesh_t2.valid()) return &impl_->soldier_mesh_t2;
            return &impl_->soldier_mesh;
        };

        auto resolve_soldier_bucket = [&](uint32_t team_u, KitId kit, int32_t explicit_var) -> size_t {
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
            if (team_u == 2u) return impl_->soldier_mesh_t2.valid() ? fallback_t2_b : fallback_cap_b;
            return impl_->soldier_mesh_t1.valid() ? fallback_t1_b : fallback_cap_b;
        };

        const bool dressed = tc_look && !impl_->people.paints.empty();
        auto resolve_camo_srv = [&](uint32_t team_u, uint8_t camo_id) -> uint32_t {
            const size_t ti = (team_u == 2u) ? 1u : 0u;
            uint8_t cid = static_cast<uint8_t>(ClampSoldierCamo(camo_id));
            if (cid == 0u) cid = 1u;
            uint32_t srv = impl_->ResolveTexSrv(impl_->soldier_camo_tex_ids[ti][cid]);
            if (srv == 0u) srv = impl_->ResolveTexSrv(impl_->soldier_camo_tex_ids[ti][1]);
            return srv;
        };

        struct BucketEntry { uint32_t src_si; int32_t extra_idx; uint32_t lod_idx; };
        std::vector<std::vector<BucketEntry>> bucket_lists(total_buckets * 4u);
        cur_perf.soldier_total = base_soldier_count + extra_written;

        auto classify_soldier = [&](const SoldierInstance& s, uint32_t si, int32_t extra_idx, uint32_t tm, KitId kit, int32_t ev) {
            const size_t b = resolve_soldier_bucket(tm, kit, ev);
            const GpuMesh* bgm = bucket_mesh_ptr(b);
            const Vec3 s_center = s.pos + Vec3{ 0.0f, 0.90f, 0.0f };
            const float s_rad = 1.35f;
            const bool in_frustum = TestSphereInFrustum(frustum, s_center, s_rad);
            const float dist = length(s_center - frame.camera_pos);
            const float proj_px = ComputeProjectedScreenPx(s_rad, dist, fov_y_rad, viewport_h);
            if (!in_frustum || proj_px < 1.5f) {
                ++cur_perf.soldier_culled;
                return;
            }
            const uint32_t lod_idx = SelectMeshLodIndex(proj_px, bgm ? bgm->MaxLodIndex() : 0u);
            bucket_lists[b * 4u + lod_idx].push_back({ si, extra_idx, lod_idx });
        };

        for (uint32_t si = 0u; si < base_soldier_count; ++si) {
            const uint32_t fl = frame.soldiers[si].team_and_flags;
            const uint32_t tm = ((fl & 3u) == 2u) ? 2u : 1u;
            const KitId kit = static_cast<KitId>(std::min<uint32_t>(unpack_soldier_kit(fl), static_cast<uint32_t>(KitId::Count) - 1u));
            const int32_t ev = (si < frame.soldier_variant_indices.size())
                ? static_cast<int32_t>(frame.soldier_variant_indices[si]) : -1;
            classify_soldier(frame.soldiers[si], si, -1, tm, kit, ev);
        }
        for (uint32_t ei = 0u; ei < extra_written; ++ei) {
            const uint32_t fl = extra_insts[ei].team_and_flags;
            const uint32_t tm = ((fl & 3u) == 2u) ? 2u : 1u;
            const KitId kit = static_cast<KitId>(std::min<uint8_t>(extra_kits[ei], static_cast<uint8_t>(KitId::Count) - 1u));
            classify_soldier(extra_insts[ei], UINT32_MAX, static_cast<int32_t>(ei), tm, kit,
                             inject_downed_player ? frame.player_downed_variant : -1);
        }

        auto* s_meta_dst = reinterpret_cast<SoldierSkinMetaGpu*>(impl_->soldier_skin_meta_cpu[bb_idx]);
        const bool has_soldier_pal = !frame.soldier_palette_offsets.empty() && !frame.soldier_palette_counts.empty() && !frame.skin_palettes.empty();
        dst_to_orig_si.reserve(base_soldier_count + extra_written);
        uint32_t own_dst_si = UINT32_MAX; // the player: under the canopy, or lying on the ground

        auto write_soldier_meta = [&](uint32_t dst_idx, int32_t src_si, uint32_t team_idx,
                                      uint8_t camo_id, const GpuMesh* s_gm, bool& bucket_has_skel) {
            SoldierSkinMetaGpu sm{};
            const uint32_t camo_srv = dressed ? static_cast<uint32_t>(ClampSoldierCamo(camo_id)) : resolve_camo_srv(team_idx, camo_id);
            bool has_skel = false;
            uint32_t pofs = UINT32_MAX, prev_pofs = UINT32_MAX, bcnt = 0u;
            if (src_si < 0) {
                if (inject_downed_player) {
                    pofs = frame.player_downed_palette_offset;
                    prev_pofs = frame.player_downed_prev_palette_offset;
                    bcnt = frame.player_downed_palette_count;
                }
            } else if (has_soldier_pal &&
                       static_cast<size_t>(src_si) < frame.soldier_palette_offsets.size() &&
                       static_cast<size_t>(src_si) < frame.soldier_palette_counts.size()) {
                pofs = frame.soldier_palette_offsets[static_cast<size_t>(src_si)];
                bcnt = frame.soldier_palette_counts[static_cast<size_t>(src_si)];
                if (static_cast<size_t>(src_si) < frame.soldier_prev_palette_offsets.size()) {
                    prev_pofs = frame.soldier_prev_palette_offsets[static_cast<size_t>(src_si)];
                }
            }
            if (pofs != UINT32_MAX && bcnt > 0u && static_cast<uint64_t>(pofs) + bcnt <= raw_pal_cnt) {
                sm.palette_offset = impl_->palettes.Find(s_gm, pofs, bcnt, false);
                if (prev_pofs != UINT32_MAX && static_cast<uint64_t>(prev_pofs) + bcnt <= raw_prev_cnt) {
                    sm.prev_palette_offset = impl_->prev_palettes.Find(s_gm, prev_pofs, bcnt, false);
                } else {
                    sm.prev_palette_offset = UINT32_MAX;
                }
                sm.bone_count = bcnt;
                has_skel = true;
                bucket_has_skel = true;
            }
            sm.flags = (has_skel ? 1u : 0u) | ((camo_srv & 0xFFFFFFu) << 8);
            s_meta_dst[dst_idx] = sm;
        };

        for (size_t b = 0u; b < total_buckets; ++b) {
            const GpuMesh* bgm = bucket_mesh_ptr(b);
            for (uint32_t l = 0u; l < 4u; ++l) {
                const auto& bl = bucket_lists[b * 4u + l];
                if (bl.empty()) continue;
                const uint32_t bbase = soldier_count;
                bool bucket_has_skel = false;
                for (const BucketEntry& be : bl) {
                    if (be.extra_idx >= 0) {
                        const uint32_t ei = static_cast<uint32_t>(be.extra_idx);
                        const uint32_t tm = ((extra_insts[ei].team_and_flags & 3u) == 2u) ? 2u : 1u;
                        own_dst_si = soldier_count;
                        write_soldier_meta(soldier_count, -1, tm, extra_camos[ei], bgm, bucket_has_skel);
                        s_dst[soldier_count++] = extra_insts[ei];
                        dst_to_orig_si.push_back(UINT32_MAX);
                    } else {
                        const uint32_t si = be.src_si;
                        const uint32_t tm = ((frame.soldiers[si].team_and_flags & 3u) == 2u) ? 2u : 1u;
                        const uint8_t cid = (si < frame.soldier_camo_ids.size()) ? frame.soldier_camo_ids[si] : 1u;
                        write_soldier_meta(soldier_count, static_cast<int32_t>(si), tm, cid, bgm, bucket_has_skel);
                        s_dst[soldier_count++] = frame.soldiers[si];
                        dst_to_orig_si.push_back(si);
                    }
                }
                const uint32_t bcnt = soldier_count - bbase;
                if (bcnt > 0u) {
                    soldier_bucket_draws.push_back({ bgm, bbase, bcnt, l });
                    cur_perf.soldier_drawn += bcnt;
                    cur_perf.lod_draws[l] += bcnt;
                    if (bucket_has_skel && bgm && bgm->has_skinning) {
                        ++cur_skin_stats.skinned_draw_calls;
                        cur_skin_stats.nonzero_skinned_vertices += bgm->nonzero_skin_vertex_count;
                    }
                }
            }
        }

        impl_->soldiers_before.assign(s_dst, s_dst + soldier_count);
        SoldierInstance* const s_prev_dst = impl_->soldiers_before.data();
        if (!camera_cut && !impl_->prev_frame_soldiers.empty() && frame.soldier_ids.size() == frame.soldiers.size() && !impl_->prev_soldier_at.empty()) {
            const std::vector<SoldierInstance>& was = impl_->prev_frame_soldiers;
            for (uint32_t si = 0u; si < soldier_count; ++si) {
                const SoldierInstance& cur = s_dst[si];
                float nearest = 3.5f * 3.5f; // further away: started anew somewhere else
                const auto look_at = [&](size_t pj) {
                    if (pj >= was.size() || ((was[pj].team_and_flags ^ cur.team_and_flags) & 3u) != 0u) return;
                    const float d2 = distance_sq(cur.pos, was[pj].pos);
                    if (d2 >= nearest) return;
                    nearest = d2;
                    s_prev_dst[si] = was[pj];
                };
                const uint32_t orig = si < dst_to_orig_si.size() ? dst_to_orig_si[si] : UINT32_MAX;
                if (orig != UINT32_MAX) {
                    const uint32_t id = frame.soldier_ids[orig];
                    if (id < impl_->prev_soldier_at.size() && impl_->prev_soldier_at[id] >= 0) look_at(static_cast<size_t>(impl_->prev_soldier_at[id]));
                } else {
                    for (size_t pj = impl_->prev_soldier_count; pj < was.size(); ++pj) look_at(pj);
                }
            }
        } else if (!camera_cut && !impl_->prev_frame_soldiers.empty()) { // not told who is who: the closest one
            auto pack_cell = [](float x, float z) -> uint64_t {
                const int32_t cx = static_cast<int32_t>(std::floor(x * 0.25f));
                const int32_t cz = static_cast<int32_t>(std::floor(z * 0.25f));
                return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
                       static_cast<uint64_t>(static_cast<uint32_t>(cz));
            };
            std::unordered_map<uint64_t, std::vector<uint32_t>> prev_grid;
            prev_grid.reserve(impl_->prev_frame_soldiers.size() + 16u);
            for (uint32_t pj = 0u; pj < static_cast<uint32_t>(impl_->prev_frame_soldiers.size()); ++pj) {
                const auto& ps = impl_->prev_frame_soldiers[pj];
                prev_grid[pack_cell(ps.pos.x, ps.pos.z)].push_back(pj);
            }
            for (uint32_t si = 0u; si < soldier_count; ++si) {
                const auto& cur = s_dst[si];
                const uint32_t team = cur.team_and_flags & 3u;
                const int32_t cx = static_cast<int32_t>(std::floor(cur.pos.x * 0.25f));
                const int32_t cz = static_cast<int32_t>(std::floor(cur.pos.z * 0.25f));
                float best_d2 = 3.5f * 3.5f;
                int32_t best_pj = -1;
                for (int32_t dz = -1; dz <= 1; ++dz) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cx + dx)) << 32) |
                                             static_cast<uint64_t>(static_cast<uint32_t>(cz + dz));
                        auto git = prev_grid.find(key);
                        if (git == prev_grid.end()) continue;
                        for (uint32_t pj : git->second) {
                            const auto& prev = impl_->prev_frame_soldiers[pj];
                            if ((prev.team_and_flags & 3u) != team) continue;
                            const float d2 = distance_sq(cur.pos, prev.pos);
                            if (d2 < best_d2) {
                                best_d2 = d2;
                                best_pj = static_cast<int32_t>(pj);
                            }
                        }
                    }
                }
                if (best_pj >= 0) {
                    s_prev_dst[si] = impl_->prev_frame_soldiers[static_cast<size_t>(best_pj)];
                }
            }
        }
        impl_->prev_frame_soldiers.clear();
        impl_->prev_frame_soldiers.reserve(base_soldier_count + extra_written);
        impl_->prev_frame_soldiers.insert(impl_->prev_frame_soldiers.end(),
                                          frame.soldiers.begin(),
                                          frame.soldiers.begin() + base_soldier_count);
        std::memcpy(impl_->soldier_cpu[bb_idx], s_dst, soldier_count * sizeof(SoldierInstance));
        std::memcpy(impl_->prev_soldier_cpu[bb_idx], s_prev_dst, soldier_count * sizeof(SoldierInstance));
        impl_->prev_soldier_count = impl_->prev_frame_soldiers.size();
        for (uint32_t ei = 0u; ei < extra_written; ++ei) {
            impl_->prev_frame_soldiers.push_back(extra_insts[ei]);
        }
        impl_->prev_soldier_at.assign(impl_->prev_soldier_at.size(), -1);
        if (frame.soldier_ids.size() == frame.soldiers.size()) {
            for (uint32_t i = 0u; i < base_soldier_count; ++i) {
                const uint32_t id = frame.soldier_ids[i];
                if (id >= 1000000u) continue;
                if (id >= impl_->prev_soldier_at.size()) impl_->prev_soldier_at.resize(id + 1u, -1);
                impl_->prev_soldier_at[id] = static_cast<int32_t>(i);
            }
        } else {
            impl_->prev_soldier_at.clear();
        }

        // GPU-Instanced TC 3P Weapons for visible living soldiers within 165m of camera
        bool frame_has_3p_extra_wep = false;
        for (const auto& sd : frame.skinned_draws) {
            if (!sd.is_1p_overlay && sd.slot == SkinnedMeshSlot::ExtraWeapon) {
                frame_has_3p_extra_wep = true;
                break;
            }
        }
        const uint8_t p_pwid = static_cast<uint8_t>(ClampPrimaryWeaponId(frame.hud.primary_weapon_id));
        const bool own_gun_shows = inject_chute_player || (inject_downed_player && frame.player_downed_has_weapon);
        const int32_t own_extra_idx = (own_gun_shows && frame.hud.active_slot == 0u &&
                                       p_pwid > 0u && p_pwid < static_cast<uint8_t>(PrimaryWeaponId::Count))
            ? impl_->extra_weapon_3p_idx[p_pwid] : -1;
        const GpuMesh* own_extra_mesh = (own_extra_idx >= 0 &&
                                         static_cast<size_t>(own_extra_idx) < impl_->extra_weapon_meshes.size() &&
                                         impl_->extra_weapon_meshes[static_cast<size_t>(own_extra_idx)].valid())
            ? &impl_->extra_weapon_meshes[static_cast<size_t>(own_extra_idx)] : nullptr;
        std::vector<uint32_t> own_extra_bucket;
        // Where the pose puts a soldier's weapon. The dead have let go of theirs, but a ragdoll leaves it lying about.
        auto placed_weapon = [&](uint32_t si) -> const Mat4* {
            const uint32_t orig_si = (si < dst_to_orig_si.size()) ? dst_to_orig_si[si] : UINT32_MAX;
            const Mat4* m = nullptr;
            if (orig_si < frame.soldier_weapon_transforms.size()) m = &frame.soldier_weapon_transforms[orig_si];
            else if (si == own_dst_si && inject_downed_player && frame.player_downed_has_weapon) m = &frame.player_downed_weapon;
            return (m && m->m[3][3] > 0.5f) ? m : nullptr;
        };

        constexpr size_t kKitN = static_cast<size_t>(KitId::Count);
        std::vector<uint32_t> tp_buckets[2][kKitN];
        std::vector<uint32_t> tp_at_launcher_bucket;
        std::vector<uint32_t> tp_knife_bucket;
        std::vector<uint32_t> tp_sidearm_bucket;
        std::vector<uint32_t> tp_carbine_buckets[2];
        constexpr float kTpMaxDistSq = 165.0f * 165.0f;
        SoldierInstance own_body{};
        if (own_dst_si != UINT32_MAX) own_body = s_dst[own_dst_si];
        StageClock::Mark("people: what is seen");
        const bool use_carried = draw_carried(own_dst_si != UINT32_MAX ? &own_body : nullptr);
        StageClock::Mark("guns: what is seen");
        for (uint32_t si = 0u; !use_carried && si < soldier_count; ++si) {
            const auto& s = s_dst[si];
            const uint32_t fl = s.team_and_flags;
            if (((fl & 64u) != 0u && !placed_weapon(si)) || unpack_soldier_swimming(fl)) continue;
            if (distance_sq(s.pos, frame.camera_pos) > kTpMaxDistSq) continue;
            if (si == own_dst_si) {
                if (frame_has_3p_extra_wep) continue;
                if (own_extra_mesh != nullptr) {
                    own_extra_bucket.push_back(si);
                    continue;
                }
            }
            const uint32_t tidx = ((fl & 3u) == 2u) ? 1u : 0u;
            const uint32_t wtype = (fl >> 2) & 3u;
            uint32_t kidx = unpack_soldier_kit(fl);
            if (kidx >= kKitN) kidx = 0u;

            if (wtype == 2u) {
                if (impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)].valid()) {
                    tp_at_launcher_bucket.push_back(si);
                } else {
                    tp_buckets[tidx][static_cast<size_t>(KitId::AntiTank)].push_back(si);
                }
            } else if (wtype == 3u) {
                if (impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)].valid()) {
                    tp_knife_bucket.push_back(si);
                }
            } else if (wtype == 1u && impl_->tp_sidearm_mesh.valid()) {
                tp_sidearm_bucket.push_back(si);
            } else if (wtype == 0u && kidx == static_cast<uint32_t>(KitId::AntiTank)) {
                const uint8_t carb_id = static_cast<uint8_t>(tidx == 0u ? PrimaryWeaponId::G36C : PrimaryWeaponId::Aks74u);
                const int32_t carb_idx = impl_->extra_weapon_3p_idx[carb_id];
                if (carb_idx >= 0 && static_cast<size_t>(carb_idx) < impl_->extra_weapon_meshes.size() &&
                    impl_->extra_weapon_meshes[static_cast<size_t>(carb_idx)].valid()) {
                    tp_carbine_buckets[tidx].push_back(si);
                } else {
                    tp_buckets[tidx][kidx].push_back(si);
                }
            } else {
                tp_buckets[tidx][kidx].push_back(si);
            }
        }

        auto emit_tp_weapon_bucket = [&](const std::vector<uint32_t>& lst, const GpuMesh& wm, size_t kidx) {
            if (lst.empty() || !wm.valid() || wm.submeshes.empty()) return;
            const uint32_t wbase = obj_cursor;
            const Mat4 on_bone = WeaponMeshOnBone(wm.needs_palette_mirror_x && wm.has_skin_post_xform, wm.skin_inv_post_xform, wm.bounds);
            const bool is_at = (kidx == static_cast<size_t>(KitId::AntiTank));
            const bool is_heavy = (kidx == static_cast<size_t>(KitId::Support) || kidx == static_cast<size_t>(KitId::Sniper));
            for (uint32_t si : lst) {
                if (obj_cursor >= kMaxGpuObjects) break;
                const auto& s = s_dst[si];
                const auto& ps = s_prev_dst[si];
                const uint32_t fl = s.team_and_flags;
                const bool is_prone = unpack_soldier_prone(fl);
                const bool crouched = !is_prone && ((fl & 128u) != 0u);
                const bool firing   = (fl & 16u) != 0u;
                const float move_amp = static_cast<float>((fl >> 24) & 255u) / 255.0f;
                const float raw_aim  = unpack_soldier_aim_blend(fl);
                const float aim_blend = firing ? std::max(raw_aim, 0.85f) : raw_aim;
                const float carry = 1.0f - aim_blend;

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

                    const float hr_pitch = is_at ? -deg_to_rad(30.0f) : -deg_to_rad(46.0f);
                    const float hr_yaw   = is_at ? -deg_to_rad(14.0f) : -deg_to_rad(20.0f);
                    const float hr_roll  = is_at ?  deg_to_rad(6.0f)  :  deg_to_rad(12.0f);
                    const float bob_y = std::abs(std::cos(s.anim_phase)) * 0.020f * move_amp * (crouched ? 0.55f : 1.0f);
                    const float sway_y = std::sin(s.anim_phase) * 0.055f * move_amp * (0.25f + 0.75f * carry);

                    w_pitch     = hr_pitch * carry + (firing ? -0.045f : 0.0f);
                    w_yaw_local = hr_yaw * carry + sway_y;
                    w_roll      = hr_roll * carry;
                    up_ofs     += bob_y;
                    fwd_ofs    += (0.05f * move_amp * (crouched ? 0.4f : 1.0f)) - (firing ? 0.040f : 0.0f);
                }

                const Mat4 local_x = Mat4::rotation_z(w_roll) * Mat4::rotation_x(w_pitch) *
                                     Mat4::rotation_y(w_yaw_local) * Mat4::translation({ right_ofs, up_ofs, fwd_ofs });
                GpuObjectDraw& wd = alloc_gpu_obj();
                if (const Mat4* at = placed_weapon(si)) {
                    wd.world = on_bone * *at;
                    wd.prev_world = wd.world;
                } else {
                    wd.world = local_x * Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos);
                    wd.prev_world = local_x * Mat4::rotation_y(ps.yaw) * Mat4::translation(ps.pos);
                }
                wd.color_tint = { 0.94f, 0.95f, 0.97f, 0.0f };
                wd.mat_params = { 0.48f, 0.22f, 0.0f, 6.0f }; // 6.0 = 3P TC Weapon PBR (*_d + *_s + Sobel micro-normal)
                wd.tex_indices[0] = wm.submeshes[0].albedo_srv;
                wd.tex_indices[1] = wm.submeshes[0].detail_srv;
                wd.tex_indices[2] = wm.submeshes[0].detail_normal_srv;
                wd.tex_indices[3] = wm.submeshes[0].specular_srv;
            }
            if (obj_cursor > wbase) {
                draw_calls.push_back({ &wm, wbase, obj_cursor - wbase, false });
            }
        };

        for (uint32_t tidx = 0u; tidx < 2u; ++tidx) {
            for (size_t kidx = 0u; kidx < kKitN; ++kidx) {
                const GpuMesh& wm = (tidx == 0u) ? impl_->tp_weapon_meshes_t1[kidx] : impl_->tp_weapon_meshes_t2[kidx];
                emit_tp_weapon_bucket(tp_buckets[tidx][kidx], wm, kidx);
            }
            const uint8_t carb_id = static_cast<uint8_t>(tidx == 0u ? PrimaryWeaponId::G36C : PrimaryWeaponId::Aks74u);
            const int32_t carb_idx = impl_->extra_weapon_3p_idx[carb_id];
            if (!tp_carbine_buckets[tidx].empty() && carb_idx >= 0 &&
                static_cast<size_t>(carb_idx) < impl_->extra_weapon_meshes.size()) {
                emit_tp_weapon_bucket(tp_carbine_buckets[tidx],
                                      impl_->extra_weapon_meshes[static_cast<size_t>(carb_idx)],
                                      static_cast<size_t>(KitId::Assault));
            }
        }
        if (!tp_at_launcher_bucket.empty() &&
            impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)].valid()) {
            emit_tp_weapon_bucket(tp_at_launcher_bucket,
                                  impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::AtLauncher)],
                                  static_cast<size_t>(KitId::AntiTank));
        }
        if (!tp_knife_bucket.empty() &&
            impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)].valid()) {
            emit_tp_weapon_bucket(tp_knife_bucket,
                                  impl_->gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)],
                                  static_cast<size_t>(KitId::Assault));
        }
        if (!tp_sidearm_bucket.empty() && impl_->tp_sidearm_mesh.valid()) {
            emit_tp_weapon_bucket(tp_sidearm_bucket, impl_->tp_sidearm_mesh, static_cast<size_t>(KitId::Assault));
        }
        if (own_extra_mesh && !own_extra_bucket.empty()) {
            emit_tp_weapon_bucket(own_extra_bucket, *own_extra_mesh,
                                  std::min<size_t>(static_cast<size_t>(frame.hud.kit), kKitN - 1u));
        }
    } else {
        impl_->prev_frame_soldiers.clear();
    }

    StageClock::Mark("guns of TC2");
    // M2 + M4: Generic Skinned Mesh Draws (3P/1P Gloved Arms/Weapons/Gadgets/Optics + DXR compute skinning!)
    for (const auto& sd : frame.skinned_draws) {
        if (obj_cursor >= kMaxGpuObjects) break;
        if (hide_for_8x_scope_active && sd.is_1p_overlay) continue;
        const GpuMesh* gm = nullptr;
        switch (sd.slot) {
            case SkinnedMeshSlot::LevelMesh:
            case SkinnedMeshSlot::Vehicle:
                gm = resolve_mesh(sd.mesh_id);
                break;
            case SkinnedMeshSlot::SoldierT1:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->soldier_variant_meshes.size() &&
                    impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                    gm = &impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)];
                } else {
                    gm = impl_->soldier_mesh_t1.valid() ? &impl_->soldier_mesh_t1 : &impl_->soldier_mesh;
                }
                break;
            case SkinnedMeshSlot::SoldierT2:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < impl_->soldier_variant_meshes.size() &&
                    impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                    gm = &impl_->soldier_variant_meshes[static_cast<size_t>(sd.mesh_id)];
                } else {
                    gm = impl_->soldier_mesh_t2.valid() ? &impl_->soldier_mesh_t2 : &impl_->soldier_mesh;
                }
                break;
            case SkinnedMeshSlot::FpWeapon:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < static_cast<size_t>(KitId::Count)) {
                    gm = (sd.is_1p_overlay && impl_->fp_weapon_ant_meshes[static_cast<size_t>(sd.mesh_id)].valid())
                        ? &impl_->fp_weapon_ant_meshes[static_cast<size_t>(sd.mesh_id)]
                        : &impl_->fp_weapon_meshes[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::TpWeaponT1:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < static_cast<size_t>(KitId::Count)) {
                    gm = &impl_->tp_weapon_meshes_t1[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::TpWeaponT2:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < static_cast<size_t>(KitId::Count)) {
                    gm = &impl_->tp_weapon_meshes_t2[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::ExtraWeapon:
                if (sd.mesh_id >= 0) {
                    const size_t ei = static_cast<size_t>(sd.mesh_id);
                    if (sd.is_1p_overlay && ei < impl_->extra_weapon_ant_meshes.size() &&
                        impl_->extra_weapon_ant_meshes[ei].valid()) {
                        gm = &impl_->extra_weapon_ant_meshes[ei];
                    } else if (ei < impl_->extra_weapon_meshes.size() &&
                               impl_->extra_weapon_meshes[ei].valid()) {
                        gm = &impl_->extra_weapon_meshes[ei];
                    }
                }
                break;
            case SkinnedMeshSlot::FpArmsT1:
                if (impl_->fp_arms_mesh_t1.valid()) gm = &impl_->fp_arms_mesh_t1;
                break;
            case SkinnedMeshSlot::FpArmsT2:
                if (impl_->fp_arms_mesh_t2.valid()) gm = &impl_->fp_arms_mesh_t2;
                break;
            case SkinnedMeshSlot::FpSidearm:
                gm = impl_->fp_sidearm_ant_mesh.valid()
                    ? &impl_->fp_sidearm_ant_mesh
                    : (impl_->fp_sidearm_mesh.valid() ? &impl_->fp_sidearm_mesh : nullptr);
                break;
            case SkinnedMeshSlot::FpGadget:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < static_cast<size_t>(KitGadgetId::Count)) {
                    const size_t gi = static_cast<size_t>(sd.mesh_id);
                    gm = (sd.is_1p_overlay && impl_->fp_gadget_ant_meshes[gi].valid())
                        ? &impl_->fp_gadget_ant_meshes[gi]
                        : (impl_->gadget_meshes[gi].valid() ? &impl_->gadget_meshes[gi] : nullptr);
                }
                break;
            case SkinnedMeshSlot::FpOptic:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < 7u &&
                    impl_->fp_optic_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                    gm = &impl_->fp_optic_meshes[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::FpBarrel:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < 3u &&
                    impl_->fp_barrel_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                    gm = &impl_->fp_barrel_meshes[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::FpUnderbarrel:
                if (sd.mesh_id >= 0 && static_cast<size_t>(sd.mesh_id) < 4u &&
                    impl_->fp_underbarrel_meshes[static_cast<size_t>(sd.mesh_id)].valid()) {
                    gm = &impl_->fp_underbarrel_meshes[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            case SkinnedMeshSlot::FpGrenade:
                if (impl_->fp_grenade_ant_mesh.valid()) gm = &impl_->fp_grenade_ant_mesh;
                break;
            case SkinnedMeshSlot::HeldItem:
                if (impl_->held_now && sd.mesh_id >= 0 && sd.mesh_id < HeldModel::PartCount) {
                    gm = &impl_->held_now->parts[static_cast<size_t>(sd.mesh_id)];
                }
                break;
            default:
                break;
        }
        if (!gm || !gm->valid()) continue;

        const bool active_skin = sd.has_skinning && sd.bone_count > 0u &&
                                 sd.palette_offset != UINT32_MAX &&
                                 (static_cast<uint64_t>(sd.palette_offset) + sd.bone_count <= raw_pal_cnt) &&
                                 gm->has_skinning && gm->skin_vb.valid();
        uint32_t resolved_pal_ofs = UINT32_MAX;
        uint32_t resolved_prev_pal_ofs = UINT32_MAX;
        if (active_skin) {
            resolved_pal_ofs = impl_->palettes.Find(gm, sd.palette_offset, sd.bone_count, sd.palette_in_mesh_space);
            if (sd.prev_palette_offset != UINT32_MAX &&
                static_cast<uint64_t>(sd.prev_palette_offset) + sd.bone_count <= raw_prev_cnt) {
                resolved_prev_pal_ofs = impl_->prev_palettes.Find(gm, sd.prev_palette_offset, sd.bone_count, sd.palette_in_mesh_space);
            }
        }
        const uint32_t sbase = obj_cursor;
        GpuObjectDraw& d = alloc_gpu_obj();
        if (sd.is_1p_overlay && sd.slot != SkinnedMeshSlot::LevelMesh) {
            d.world = sd.world * cam_to_world;
            d.prev_world = sd.prev_world * (camera_cut ? cam_to_world : impl_->prev_cam_to_world);
        } else {
            d.world = sd.world;
            d.prev_world = sd.prev_world;
        }
        // Keep 1P gloved arms fingers/skin untinted unless masked shader support tints cloth only
        d.color_tint = (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2)
            ? Vec4{ 1.0f, 1.0f, 1.0f, 0.0f }
            : sd.color_tint;
        const bool is_tc_wep_3p = !sd.is_1p_overlay &&
            (sd.slot == SkinnedMeshSlot::ExtraWeapon || sd.slot == SkinnedMeshSlot::TpWeaponT1 || sd.slot == SkinnedMeshSlot::TpWeaponT2 ||
             sd.slot == SkinnedMeshSlot::HeldItem || sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2);
        const float sd_flags = sd.is_1p_overlay ? (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2 ? 5.25f : 5.0f)
            : (is_tc_wep_3p ? 6.0f
            : (sd.slot == SkinnedMeshSlot::LevelMesh ? 2.8f
            : (sd.slot == SkinnedMeshSlot::Vehicle ? 2.0f : 0.0f)));
        d.mat_params = { sd.roughness, sd.metallic, 0.0f, sd_flags };
        if (sd.is_1p_overlay && !has_fp_weapon_world &&
            (sd.slot == SkinnedMeshSlot::FpWeapon || sd.slot == SkinnedMeshSlot::ExtraWeapon || sd.slot == SkinnedMeshSlot::HeldItem ||
             (frame.own_gun_moves && (sd.slot == SkinnedMeshSlot::FpSidearm || sd.slot == SkinnedMeshSlot::FpGadget)))) {
            fp_weapon_world = sd.has_weapon_root_cam
                ? (sd.weapon_root_cam * cam_to_world)
                : d.world;
            has_fp_weapon_world = true;
        }
        d.tex_indices[0] = gm->submeshes[0].albedo_srv;
        d.tex_indices[1] = gm->submeshes[0].detail_srv;
        d.tex_indices[2] = gm->submeshes[0].detail_normal_srv;
        d.tex_indices[3] = gm->submeshes[0].specular_srv;
        if (active_skin) {
            d.skin_data[0] = resolved_pal_ofs;
            d.skin_data[1] = resolved_prev_pal_ofs;
            d.skin_data[2] = sd.bone_count;
            d.skin_data[3] = 1u;
            ++cur_skin_stats.skinned_draw_calls;
            cur_skin_stats.nonzero_skinned_vertices += gm->nonzero_skin_vertex_count;
        }
        const Vec3 sd_pos{ d.world.m[3][0], d.world.m[3][1], d.world.m[3][2] };
        const float sd_dist = length(sd_pos - frame.camera_pos);
        float sd_rad = 1.25f;
        uint32_t sd_lod = 0u;
        bool sd_in_frustum = true;
        // The player's own arms in a takedown: their bones have them right before the camera, wherever the scene stands
        const bool own_hands = !sd.is_1p_overlay && (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2 || sd.slot == SkinnedMeshSlot::HeldItem);
        int32_t first_wear = -1;
        uint32_t uniform = sd.camo;
        if (tc_look && !impl_->people.paints.empty()) {
            if (sd.slot == SkinnedMeshSlot::SoldierT1 || sd.slot == SkinnedMeshSlot::SoldierT2) first_wear = 0;
            if (sd.slot == SkinnedMeshSlot::FpArmsT1 || sd.slot == SkinnedMeshSlot::FpArmsT2) {
                first_wear = impl_->people.arms[sd.slot == SkinnedMeshSlot::FpArmsT2 ? 1 : 0][static_cast<size_t>(KitToTcSoldierClass(frame.hud.kit)) & 3u];
                uniform = static_cast<uint32_t>(ClampSoldierCamo(frame.hud.soldier_camo));
            }
        }
        if (own_hands) {
            draw_calls.push_back({ gm, sbase, 1u, false, false, 0u, 0u, UINT32_MAX, first_wear, uniform });
        } else if (!sd.is_1p_overlay) {
            const AABB sd_wb = transform_aabb(gm->bounds, d.world);
            if (sd_wb.valid()) {
                sd_rad = std::max(0.35f, length((sd_wb.max_pt - sd_wb.min_pt) * 0.5f));
                sd_in_frustum = TestAabbInFrustum(frustum, sd_wb);
            } else {
                sd_in_frustum = TestSphereInFrustum(frustum, sd_pos, sd_rad);
            }
            const float sd_px = ComputeProjectedScreenPx(sd_rad, sd_dist, fov_y_rad, viewport_h);
            sd_lod = gm->clamp_lod0 ? 0u : SelectMeshLodIndex(sd_px, gm->MaxLodIndex());
            if (sd_in_frustum && sd_px >= 1.5f) {
                draw_calls.push_back({ gm, sbase, 1u, false, false, sd_lod, 0u, UINT32_MAX, first_wear, uniform });
                cur_perf.lod_draws[sd_lod] += 1u;
            } else {
                --obj_cursor;
            }
        } else {
            draw_calls.push_back({ gm, sbase, 1u, true, false, 0u, 0u, UINT32_MAX, first_wear, uniform });
            for (const auto& sm : gm->submeshes) {
                if (sm.is_optic_glass && sm.index_count > 0u) {
                    fp_glass_draws.push_back({ gm, sbase });
                    break;
                }
            }
        }

        const float sd_px = ComputeProjectedScreenPx(sd_rad, sd_dist, fov_y_rad, viewport_h);
        if (active_skin && sd.cast_rt_shadows && !sd.is_1p_overlay &&
            dyn_skin_jobs.size() < 256u &&
            sd_dist <= 350.0f &&
            gm->vb.srv_index != kInvalidDescriptor && gm->skin_vb.srv_index != kInvalidDescriptor &&
            impl_->ctx.Caps().supports_dxr11) {
            dyn_skin_jobs.push_back({ gm, sd.world, resolved_pal_ofs, sd.bone_count, sd_dist, sd_px });
        } else if (sd.cast_rt_shadows && !sd.is_1p_overlay && gm->blas_index != UINT32_MAX &&
                   (sd_in_frustum || sd_dist <= 350.0f)) {
            RtInstanceDesc ri{};
            ri.blas_index = gm->blas_index;
            ri.instance_id = gm->rt_lut_base;
            ri.mask = 0x04u;
            ri.world = sd.world;
            rt_instances.push_back(ri);
        }
    }

    StageClock::Mark("things with bones: what is seen");
    // Upload transformed GPU bone palettes AFTER draw collection (which may append tail slices)
    // and BEFORE FrameCB / SkinMeshCS dispatch!
    {
        const auto upload = [&](const PaletteSlices& slices, auto& bufs, auto& cpus, auto& srvs, auto& caps) {
            impl_->EnsurePaletteBufferCapacity(bb_idx, slices.Count(), fc, bufs, cpus, srvs, caps); // if there is none to be had: as many as fit
            Mat4* const to = reinterpret_cast<Mat4*>(cpus[bb_idx]);
            if (slices.Count() == 0u) *to = Mat4::identity();
            slices.Write(to, caps[bb_idx]);
            return std::min(slices.Count(), caps[bb_idx]);
        };
        cur_skin_stats.total_palette_matrices_uploaded =
            upload(impl_->palettes, impl_->bone_palette_buf, impl_->bone_palette_cpu, impl_->bone_palette_srv, impl_->bone_palette_cap);
        upload(impl_->prev_palettes, impl_->prev_bone_palette_buf, impl_->prev_bone_palette_cpu, impl_->prev_bone_palette_srv, impl_->prev_bone_palette_cap);
        // A big army comes with its last poses: copying megabytes for nobody can be left out
        if (frame.prev_skin_palettes.empty() || frame.skin_palettes.size() <= 4096u) {
            impl_->palettes_before = frame.skin_palettes;
        } else {
            impl_->palettes_before.clear();
        }
    }

    StageClock::Mark("poses: upload");
    // Upload lingering TC destruction dust volumes into per-frame bindless StructuredBuffer
    auto* dust_gpu = reinterpret_cast<DustVolumeGpu*>(impl_->dust_cpu[bb_idx]);
    const uint32_t dust_count = static_cast<uint32_t>(std::min<size_t>(impl_->lingering_dust.size(), kMaxDustVolumes));
    for (uint32_t di = 0; di < dust_count; ++di) {
        const auto& ld = impl_->lingering_dust[di];
        const float life_t = clamp_val(ld.age / std::max(0.1f, ld.max_life), 0.0f, 1.0f);
        const float env = std::sin(clamp_val(life_t * 3.14159f, 0.0f, 3.14159f));
        dust_gpu[di].pos_radius = { ld.pos.x, ld.pos.y, ld.pos.z, ld.radius };
        dust_gpu[di].col_alpha = { ld.color.x, ld.color.y, ld.color.z, ld.peak_density * env };
    }

    // ------------------------------------------------------------------------
    // 2. Populate FrameCB & DynamicLightsCB, Run Compute Skinning + Dynamic BLAS, Rebuild TLAS!
    // ------------------------------------------------------------------------
    WeatherVisuals wv = get_weather_visuals(frame.weather);
    if (frame.weather == WeatherPreset::TropicalNoon) wv.sun_dir = impl_->map_sun_dir;
    FrameCBData fcb{};
    fcb.view = frame.camera_view;
    fcb.proj = jittered_proj;
    fcb.view_proj = jittered_vp;
    fcb.inv_view_proj = jittered_vp.inverse();
    fcb.prev_view_proj = camera_cut ? jittered_vp : impl_->prev_view_proj;
    fcb.inv_proj = jittered_proj.inverse();
    fcb.view_proj_unjittered = frame.camera_view_proj;
    fcb.inv_view_proj_unjittered = frame.camera_view_proj.inverse();
    fcb.prev_view_proj_unjittered = camera_cut ? frame.camera_view_proj : impl_->prev_view_proj_unjittered;

    float ug_blend = 0.0f;
    const bool may_be_underground = !frame.static_point_lights.empty() || frame.audio_env_zone == AudioEnvZone::Interior;
    if (may_be_underground && impl_->cached_terrain.valid()) {
        const float cam_terr_y = impl_->cached_terrain.sample_height(frame.camera_pos.x, frame.camera_pos.z);
        if (frame.camera_pos.y < cam_terr_y - 1.0f) {
            ug_blend = clamp_val((cam_terr_y - 1.0f - frame.camera_pos.y) / 1.8f, 0.0f, 1.0f);
        }
    }
    const float eff_sun_int = lerp(wv.sun_intensity, wv.sun_intensity * 0.06f, ug_blend);
    const Vec3 eff_sky_top = lerp(wv.sky_top, Vec3{ 0.030f, 0.045f, 0.070f }, ug_blend * 0.90f);
    const Vec3 eff_sky_hor = lerp(wv.sky_horizon, Vec3{ 0.048f, 0.068f, 0.098f }, ug_blend * 0.90f);
    const Vec3 eff_fog_col = lerp(wv.fog_color, Vec3{ 0.035f, 0.050f, 0.075f }, ug_blend * 0.88f);
    const float eff_fog_start = lerp(wv.fog_start, 50.0f, ug_blend);
    const float eff_fog_end = lerp(std::max(std::min(wv.fog_end, wv.fog_start + 250.0f), std::min(wv.fog_end, impl_->view_distance)), 360.0f, ug_blend);
    const Vec3 eff_amb_col = {
        lerp(wv.ambient_col.x, 0.16f, ug_blend),
        lerp(wv.ambient_col.y, 0.19f, ug_blend),
        lerp(wv.ambient_col.z, 0.24f, ug_blend)
    };
    const float eff_amb_w = lerp(wv.ambient_weight, 0.96f, ug_blend);

    fcb.cam_pos_time = { frame.camera_pos.x, frame.camera_pos.y, frame.camera_pos.z, frame.time_sec };
    fcb.cam_fwd_water = { frame.camera_fwd.x, frame.camera_fwd.y, frame.camera_fwd.z, impl_->water_height };
    fcb.sun_dir_intensity = { wv.sun_dir.x, wv.sun_dir.y, wv.sun_dir.z, eff_sun_int };
    fcb.sun_color = { wv.sun_color.x, wv.sun_color.y, wv.sun_color.z, wv.exposure };
    fcb.sky_top = { eff_sky_top.x, eff_sky_top.y, eff_sky_top.z, 0.0f };
    fcb.sky_horizon = { eff_sky_hor.x, eff_sky_hor.y, eff_sky_hor.z, impl_->terrain_world_x };
    fcb.fog_color_start = { eff_fog_col.x, eff_fog_col.y, eff_fog_col.z, eff_fog_start };
    fcb.fog_params = { eff_fog_end, impl_->terrain_world_z, clamp_val(frame.combat_intensity, 0.0f, 1.0f),
                       static_cast<float>(impl_->width) / static_cast<float>(std::max<uint32_t>(1u, impl_->height)) };
    fcb.screen_size = { static_cast<float>(impl_->width), static_cast<float>(impl_->height),
                        1.0f / static_cast<float>(impl_->width), 1.0f / static_cast<float>(impl_->height) };
    fcb.ambient_weather = { eff_amb_col.x, eff_amb_col.y, eff_amb_col.z, eff_amb_w };
    fcb.thermal_params = { static_cast<float>(frame.flir_mode ? frame.flir_mode : frame.hud.flir_mode),
                           (frame.tv_missile_cam || frame.hud.tv_missile_active) ? 1.0f : 0.0f,
                           static_cast<float>(frame.weather), static_cast<float>(impl_->frame_counter) };
    fcb.sensor_colors = frame.sensor_colors;
    fcb.options = { BrightnessExponent(impl_->picture.brightness), impl_->picture.ambient_occlusion ? 0.0f : 1.0f, 0.0f, 0.0f };
    fcb.cloud_params = { impl_->water_height + 185.0f, impl_->water_height + 385.0f, wv.cloud_cov, wv.cloud_dens };
    fcb.cloud_style = { wv.cloud_tint.x, wv.cloud_tint.y, wv.cloud_tint.z, camera_cut ? 1.0f : 0.0f };
    fcb.injury_params = { frame.hud.injury_pink_amount, frame.hud.injury_grey_desat,
                          frame.hud.player_alive ? 1.0f : 0.0f, clamp_val(frame.hud.suppression, 0.0f, 1.0f) };
    fcb.cinema_params = { frame.shockwave_screen_uv.x, frame.shockwave_screen_uv.y,
                          frame.shockwave_radius, frame.shockwave_intensity };
    fcb.fx_params = { frame.heat_haze_strength, impl_->tc_fx.Active() ? 1.0f : 0.0f, wv.golden_warmth, wv.bloom_int };
    fcb.jitter_params = { cur_jitter_uv.x, cur_jitter_uv.y, impl_->prev_jitter_uv.x, impl_->prev_jitter_uv.y };

    if (tc_look) {
        // The older effect shaders think in the brightness of the finished picture; what they draw is scaled back
        // by the exposure (see B3EmitScale), so they get the level's colours the way the screen shows them
        const TcLookConstants& bc = impl_->tc.look.constants;
        const float k = bc.on.z;
        const float open = clamp_val(impl_->tc.look.OpenSky(frame.camera_pos) * 4.0f, 0.0f, 1.0f) * bc.sun_color.w;
        const Vec3 amb = impl_->tc.look.FieldLight(frame.camera_pos);
        fcb.sun_dir_intensity = { bc.sun_dir.x, bc.sun_dir.y, bc.sun_dir.z, 1.0f };
        fcb.sun_color = { bc.sun_color.x * k * open, bc.sun_color.y * k * open, bc.sun_color.z * k * open, k };
        fcb.sky_top = { amb.x * k * 2.0f, amb.y * k * 2.0f, amb.z * k * 2.0f, 0.0f };
        fcb.sky_horizon = { amb.x * k * 3.0f, amb.y * k * 3.0f, amb.z * k * 3.0f, impl_->terrain_world_x };
        fcb.fog_color_start = { amb.x * k, amb.y * k, amb.z * k, 4000.0f };
        fcb.fog_params.x = 9000.0f;
        fcb.thermal_params.x = 0.0f; // the infrared sight of a gun has a picture of its own in this look
        fcb.ambient_weather = { amb.x * k, amb.y * k, amb.z * k, 0.0f };
        fcb.injury_params.w = 0.0f;
    }

    fcb.bindless_a[0] = impl_->gbuf_albedo.srv_index;
    fcb.bindless_a[1] = impl_->gbuf_normal.srv_index;
    fcb.bindless_a[2] = impl_->gbuf_emissive.srv_index;
    fcb.bindless_a[3] = impl_->depth_tex.srv_index;
    fcb.bindless_b[0] = impl_->rt_raw.srv_index;
    fcb.bindless_b[1] = impl_->rt_raw.uav_index;
    fcb.bindless_b[2] = impl_->rt_denoise[cur_ping].srv_index;
    fcb.bindless_b[3] = impl_->rt_denoise[cur_ping].uav_index;
    fcb.bindless_c[0] = impl_->rt_denoise[prev_ping].srv_index;
    fcb.bindless_c[1] = impl_->rt_reflections.srv_index;
    fcb.bindless_c[2] = impl_->rt_reflections.uav_index;
    fcb.bindless_c[3] = impl_->hdr_color.srv_index;
    fcb.bindless_d[0] = impl_->hdr_color.uav_index;
    fcb.bindless_d[1] = impl_->taa_history[prev_ping].srv_index;
    fcb.bindless_d[2] = impl_->taa_history[cur_ping].uav_index;
    fcb.bindless_d[3] = impl_->ldr_output.uav_index;
    fcb.bindless_e[0] = impl_->terrain_heightmap.valid() ? impl_->terrain_heightmap.srv_index : 0u;
    fcb.bindless_e[1] = impl_->terrain_colormap.valid() ? impl_->terrain_colormap.srv_index : 0u;
    fcb.bindless_e[2] = impl_->soldier_srv[bb_idx];
    fcb.bindless_e[3] = impl_->dust_srv[bb_idx];
    fcb.bindless_f[0] = impl_->terrain_detail.valid() ? impl_->terrain_detail.srv_index : 0u;
    fcb.bindless_f[1] = impl_->rt_mat_lut_buf.valid() ? impl_->rt_mat_lut_buf.srv_index : 0u;
    fcb.bindless_f[2] = impl_->gbuf_velocity.srv_index;
    fcb.bindless_f[3] = impl_->prev_soldier_srv[bb_idx];
    fcb.bindless_g[0] = static_cast<uint32_t>(impl_->rt_mat_lut_cpu.size());
    fcb.bindless_g[1] = impl_->bone_palette_srv[bb_idx];
    fcb.bindless_g[2] = impl_->prev_bone_palette_srv[bb_idx];
    fcb.bindless_g[3] = impl_->soldier_skin_meta_srv[bb_idx];

    UploadAllocation pre_fcb_alloc = fc.AllocUpload(sizeof(FrameCBData), 256u);
    std::memcpy(pre_fcb_alloc.cpu_ptr, &fcb, sizeof(FrameCBData));

    DynamicLightsCBData lcb{};
    lcb.dust_count = dust_count;
    {
        struct ScoredLight12 {
            DynamicPointLight light;
            float score = 0.0f;
        };
        std::vector<ScoredLight12> stat_cands;
        std::vector<ScoredLight12> dyn_cands;
        stat_cands.reserve(frame.static_point_lights.size());
        dyn_cands.reserve(frame.point_lights.size() + 2u);
        const Vec3 cp = frame.camera_pos;
        auto push_c = [&](std::vector<ScoredLight12>& dst, const DynamicPointLight& pl, float prio) {
            if (pl.radius <= 0.25f || pl.intensity <= 0.005f) return;
            const float dist = std::sqrt(distance_sq(pl.pos, cp));
            if (dist > 520.0f + pl.radius) return;
            const float sc = prio * (pl.intensity * pl.radius) / (dist + 8.0f);
            dst.push_back({ pl, sc });
        };
        if (!tc_look) {
            for (const auto& sl : frame.static_point_lights) {
                push_c(stat_cands, sl, 1.0f);
            }
        }
        // Flashes and fires of TC's effects carry their own light; the guesses below are for everything else
        const bool own_flashes = frame.fx.active;
        for (const auto& pl : frame.point_lights) {
            if (!own_flashes) push_c(dyn_cands, pl, 1.0f);
        }
        if (!tc_look && frame.hud.rush_active && frame.hud.rush_mcom_count > 0u) {
            const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
            for (uint8_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = frame.hud.rush_mcoms[mi];
                if (mcom.sector != frame.hud.rush_sector || mcom.state == 2u) continue;
                const Vec3 lpos = mcom.pos + Vec3{ 0.0f, 1.38f, 0.0f };
                if (mcom.state == 1u) {
                    const float freq = (mcom.fuse_timer > 0.0f && mcom.fuse_timer < 8.0f) ? 20.0f : 12.0f;
                    const float pulse = 0.25f + 0.75f * (0.5f + 0.5f * std::sin(frame.time_sec * freq + static_cast<float>(mi) * 1.4f));
                    push_c(dyn_cands, { lpos, 11.0f, { 1.0f, 0.28f, 0.06f }, 2.25f * pulse }, 4.5f);
                } else {
                    push_c(dyn_cands, { lpos, 4.8f, { 1.0f, 0.72f, 0.22f }, 0.65f }, 1.8f);
                }
            }
        }
        if (own_flashes) {
            // nothing
        } else if (frame.player_ads_muzzle_light) {
            const float mf_env = (frame.hud.muzzle_flash_timer > 0.001f)
                ? clamp_val(frame.hud.muzzle_flash_timer * 18.0f, 0.65f, 1.0f)
                : 1.0f;
            push_c(dyn_cands, { frame.player_ads_muzzle_light_pos, 18.0f, { 1.0f, 0.5789f, 0.2237f }, 1.15f * mf_env }, 120.0f);
        } else if (frame.hud.muzzle_flash_timer > 0.01f && frame.hud.player_alive) {
            const float mf_env = clamp_val(frame.hud.muzzle_flash_timer * 15.0f, 0.35f, 1.0f);
            const Vec3 mf_pos = frame.camera_pos + frame.camera_fwd * 1.20f + frame.camera_right * 0.16f - frame.camera_up * 0.10f;
            push_c(dyn_cands, { mf_pos, 15.0f, { 1.0f, 0.74f, 0.30f }, 3.4f * mf_env }, 100.0f);
        }
        if (frame.fx.guest) {
            for (const TcFxLight& l : frame.fx.lights) {
                const float much = std::max(l.color.x, std::max(l.color.y, l.color.z));
                if (much > 0.0f) push_c(dyn_cands, { l.pos, l.radius, l.color / much, much }, 6.2f);
            }
        }
        // Extract active ExplosionFire / MuzzleFlash dynamic lights from frame.particles with cluster deduplication
        const size_t part_start = dyn_cands.size();
        for (const auto& p : frame.particles) {
            const auto ptype = static_cast<ParticleType>(p.type);
            float rad = 0.0f;
            Vec3 col = { 1.0f, 0.55f, 0.18f };
            float inten = 0.0f;
            float prio = 1.0f;
            float merge_d2 = 36.0f;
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
                merge_d2 = 36.0f;
            } else if (ptype == ParticleType::MuzzleFlash) {
                const float age_env = 1.0f - clamp_val(p.age_frac, 0.0f, 1.0f);
                const bool heavy = (p.size >= 1.15f);
                rad = heavy ? clamp_val(18.0f + p.size * 3.0f, 18.0f, 28.0f) : 13.0f;
                col = heavy ? Vec3{ 1.0f, 0.66f, 0.24f } : Vec3{ 1.0f, 0.74f, 0.30f };
                inten = age_env * (heavy ? 3.4f : 2.15f) * FlashGlowOf(FlashShapeOf(p));
                prio = heavy ? 2.6f : 1.45f;
                merge_d2 = 4.5f * 4.5f;
            } else {
                continue;
            }
            if (inten <= 0.05f) continue;
            const float dist = std::sqrt(distance_sq(p.pos, cp));
            if (dist > 480.0f + rad) continue;
            bool merged = false;
            for (size_t k = part_start; k < dyn_cands.size(); ++k) {
                if (distance_sq(dyn_cands[k].light.pos, p.pos) < merge_d2) {
                    if (inten > dyn_cands[k].light.intensity) {
                        dyn_cands[k].light.pos = p.pos;
                        dyn_cands[k].light.intensity = std::min(inten * 1.12f, 9.5f);
                        dyn_cands[k].light.radius = std::max(dyn_cands[k].light.radius, rad);
                        dyn_cands[k].score = std::max(dyn_cands[k].score, prio * (dyn_cands[k].light.intensity * dyn_cands[k].light.radius) / (dist + 8.0f));
                    }
                    merged = true;
                    break;
                }
            }
            if (!merged && dyn_cands.size() < 160u) {
                push_c(dyn_cands, { p.pos, rad, col, inten }, prio);
            }
        }
        auto cmp_sc = [](const ScoredLight12& a, const ScoredLight12& b) { return a.score > b.score; };
        std::sort(stat_cands.begin(), stat_cands.end(), cmp_sc);
        std::sort(dyn_cands.begin(), dyn_cands.end(), cmp_sc);

        // Split 32-light budget: reserve up to 18 static tunnel lights + 14 dynamic lights,
        // reallocating any unused quota from one pool to the other up to 32 total.
        const size_t take_stat_base = std::min<size_t>(stat_cands.size(), 18u);
        const size_t take_dyn_base  = std::min<size_t>(dyn_cands.size(), 14u);
        size_t take_stat = take_stat_base;
        size_t take_dyn  = take_dyn_base;
        if (take_stat + take_dyn < 32u) {
            const size_t spare = 32u - (take_stat + take_dyn);
            const size_t add_stat = std::min(spare, stat_cands.size() - take_stat);
            take_stat += add_stat;
            const size_t spare2 = 32u - (take_stat + take_dyn);
            take_dyn += std::min(spare2, dyn_cands.size() - take_dyn);
        }
        auto emit_l = [&](const DynamicPointLight& dl) {
            if (lcb.light_count >= 32u) return;
            lcb.pos_rad[lcb.light_count] = { dl.pos.x, dl.pos.y, dl.pos.z, 1.0f / std::max(1.0f, dl.radius) };
            lcb.col_int[lcb.light_count] = { dl.color.x, dl.color.y, dl.color.z, dl.intensity };
            ++lcb.light_count;
        };
        for (const TcFxLight& l : frame.fx.lights) {
            if (lcb.light_count >= 32u || frame.fx.guest) break;
            lcb.pos_rad[lcb.light_count] = { l.pos.x, l.pos.y, l.pos.z, 1.0f / std::max(0.05f, std::max(l.radius, l.reach)) };
            lcb.col_int[lcb.light_count] = { l.color.x, l.color.y, l.color.z, l.lamp ? -2.0f : l.reach > 0.0f ? -1.0f - std::min(l.radius, 90.0f) / 200.0f : -1.0f }; // negative: TC's falloff, see B3FlashFall
            ++lcb.light_count;
            if (l.lamp && lcb.light_count < 32u) {
                lcb.pos_rad[lcb.light_count] = { l.axis.x, l.axis.y, l.axis.z, l.cos_outer };
                lcb.col_int[lcb.light_count] = { l.cos_inner, l.half_m2, 0.0f, 0.0f };
                ++lcb.light_count;
            }
        }
        for (size_t i = 0; i < take_stat; ++i) emit_l(stat_cands[i].light);
        for (size_t i = 0; i < take_dyn; ++i) emit_l(dyn_cands[i].light);
    }
    UploadAllocation lcb_alloc = fc.AllocUpload(sizeof(DynamicLightsCBData), 256u);
    std::memcpy(lcb_alloc.cpu_ptr, &lcb, sizeof(DynamicLightsCBData));

    StageClock::Mark("constants, lights");
    // Bind global descriptor heaps & root signature BEFORE SkinMeshCS & UpdateTlas!
    impl_->descs.BindHeaps(cmd);
    cmd->SetGraphicsRootSignature(impl_->root_sig.Get());
    cmd->SetComputeRootSignature(impl_->root_sig.Get());
    cmd->SetGraphicsRootConstantBufferView(4, impl_->tc.Constants());
    cmd->SetComputeRootConstantBufferView(4, impl_->tc.Constants());
    cmd->SetComputeRootConstantBufferView(0, pre_fcb_alloc.gpu_va);
    cmd->SetComputeRootConstantBufferView(1, lcb_alloc.gpu_va);

    // 2a. Coalesced Compute Skinning + Range-Gated Dynamic BLAS Initial Build / Refit (<= 3 barrier batches total!)
    if (!dyn_skin_jobs.empty() && impl_->ctx.Caps().supports_dxr11 && impl_->pso_skin_mesh_cs) {
        struct ActiveSkinDispatch {
            const DynSkinBlasJob* job = nullptr;
            uint32_t slot_idx = 0u;
        };
        std::vector<ActiveSkinDispatch> active_jobs;
        active_jobs.reserve(dyn_skin_jobs.size());

        // Acquire all slots FIRST so dyn_slots_ never reallocates while pointers/barriers are active
        for (uint32_t ji = 0u; ji < static_cast<uint32_t>(dyn_skin_jobs.size()); ++ji) {
            const auto& job = dyn_skin_jobs[ji];
            DynamicBlasSlot* slot = impl_->rt_scene.AcquireDynamicSlot(
                impl_->ctx.Device(), fc, ji, job.mesh, job.mesh->vb.count, job.mesh->ib.count);
            if (!slot || !slot->skinned_vb.resource) continue;
            active_jobs.push_back({ &job, ji });
        }

        if (!active_jobs.empty()) {
            // Phase A: Coalesce all unique skinned_vb transitions -> UNORDERED_ACCESS into ONE barrier call
            std::vector<D3D12_RESOURCE_BARRIER> pre_barriers;
            pre_barriers.reserve(active_jobs.size());
            for (const auto& aj : active_jobs) {
                DynamicBlasSlot* slot = impl_->rt_scene.GetDynamicSlotMutable(aj.slot_idx);
                if (!slot || !slot->skinned_vb.resource) continue;
                if (slot->skinned_vb.state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
                    ID3D12Resource* res = slot->skinned_vb.resource.Get();
                    bool dup = false;
                    for (const auto& b : pre_barriers) {
                        if (b.Transition.pResource == res) { dup = true; break; }
                    }
                    if (!dup) {
                        D3D12_RESOURCE_BARRIER b{};
                        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        b.Transition.pResource = res;
                        b.Transition.StateBefore = slot->skinned_vb.state;
                        b.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                        pre_barriers.push_back(b);
                    }
                    slot->skinned_vb.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                }
            }
            if (!pre_barriers.empty()) {
                cmd->ResourceBarrier(static_cast<UINT>(pre_barriers.size()), pre_barriers.data());
                ++cur_perf.skin_barrier_batches;
            }

            // Phase B: Set pso_skin_mesh_cs ONCE and dispatch ALL active jobs back-to-back with ZERO intermediate barriers
            cmd->SetPipelineState(impl_->pso_skin_mesh_cs.Get());
            for (const auto& aj : active_jobs) {
                const auto& job = *aj.job;
                DynamicBlasSlot* slot = impl_->rt_scene.GetDynamicSlotMutable(aj.slot_idx);
                if (!slot || !slot->skinned_vb.valid()) continue;
                DrawPushData spush{};
                spush.p0 = job.mesh->vb.srv_index;
                spush.p1 = job.mesh->skin_vb.srv_index;
                spush.p2 = slot->skinned_vb.uav_index;
                spush.p3 = job.mesh->vb.count;
                spush.f0 = { std::bit_cast<float>(job.palette_offset), std::bit_cast<float>(job.bone_count), 0.0f, 0.0f };
                cmd->SetComputeRoot32BitConstants(2, 16, &spush, 0);
                cmd->Dispatch((job.mesh->vb.count + 63u) / 64u, 1u, 1u);
                ++cur_perf.skin_dispatch_count;
            }

            // Phase C: ONE coalesced ResourceBarrier transitioning all unique skinned_vb buffers UAV -> NON_PIXEL_SHADER_RESOURCE
            std::vector<D3D12_RESOURCE_BARRIER> post_barriers;
            post_barriers.reserve(active_jobs.size());
            for (const auto& aj : active_jobs) {
                DynamicBlasSlot* slot = impl_->rt_scene.GetDynamicSlotMutable(aj.slot_idx);
                if (!slot || !slot->skinned_vb.resource) continue;
                if (slot->skinned_vb.state != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) {
                    ID3D12Resource* res = slot->skinned_vb.resource.Get();
                    bool dup = false;
                    for (const auto& b : post_barriers) {
                        if (b.Transition.pResource == res) { dup = true; break; }
                    }
                    if (!dup) {
                        D3D12_RESOURCE_BARRIER b{};
                        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        b.Transition.pResource = res;
                        b.Transition.StateBefore = slot->skinned_vb.state;
                        b.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                        post_barriers.push_back(b);
                    }
                    slot->skinned_vb.state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                }
            }
            if (!post_barriers.empty()) {
                cmd->ResourceBarrier(static_cast<UINT>(post_barriers.size()), post_barriers.data());
                ++cur_perf.skin_barrier_batches;
            }

            // Phase D: Refit/rebuild dynamic BLAS only within DXR shadow/reflection range (<= 120m or proj_px >= 24px),
            // coalescing all BLAS UAV barriers into ONE ResourceBarrier call!
            std::vector<DynamicBlasSlot*> refitted_slots;
            refitted_slots.reserve(active_jobs.size());
            for (const auto& aj : active_jobs) {
                const auto& job = *aj.job;
                DynamicBlasSlot* slot = impl_->rt_scene.GetDynamicSlotMutable(aj.slot_idx);
                if (!slot || !slot->skinned_vb.valid()) continue;
                const bool in_rt_refit_range = (job.dist_m <= 120.0f) || (job.proj_px >= 24.0f);
                if (in_rt_refit_range) {
                    const D3D12_GPU_VIRTUAL_ADDRESS dyn_va = impl_->rt_scene.BuildOrRefitDynamicBlas(
                        impl_->ctx.Device(), cmd, fc, *slot, job.mesh->ib.gpu_va, job.mesh->ib.count,
                        job.mesh->rt_geometries, !job.mesh->is_foliage, false);
                    if (dyn_va != 0) {
                        refitted_slots.push_back(slot);
                        RtInstanceDesc ri{};
                        ri.blas_index = 0u;
                        ri.instance_id = job.mesh->rt_lut_base;
                        ri.mask = 0x04u;
                        ri.world = job.world;
                        ri.override_blas_va = dyn_va;
                        rt_instances.push_back(ri);
                        ++cur_skin_stats.compute_skinned_blas_updates;
                        ++cur_perf.dynamic_blas_refits;
                    }
                } else if (job.mesh->blas_index != UINT32_MAX) {
                    RtInstanceDesc ri{};
                    ri.blas_index = job.mesh->blas_index;
                    ri.instance_id = job.mesh->rt_lut_base;
                    ri.mask = 0x04u;
                    ri.world = job.world;
                    rt_instances.push_back(ri);
                }
            }
            if (!refitted_slots.empty()) {
                Dx12RaytracingScene::EmitDynamicBlasUavBarriers(cmd, refitted_slots);
                ++cur_perf.skin_barrier_batches;
            }
        }
    }

    impl_->ctx.Stage(cmd, "skinning, shapes for rays");
    // Objects with missing pieces: objects that look alike share one shape
    if (impl_->ctx.Caps().supports_dxr11 && impl_->shadows_enabled) {
        uint32_t budget = 8u;
        for (const PartialBlasJob& job : partial_jobs) {
            const auto pm = impl_->piece_meshes.find(job.mesh_idx);
            if (pm == impl_->piece_meshes.end()) continue;
            const GpuMesh& gm = impl_->level_meshes[job.mesh_idx];
            const auto key = std::make_pair(job.mesh_idx, job.gone);
            auto it = impl_->partial_blas.find(key);
            if (it == impl_->partial_blas.end()) {
                if (budget == 0u) continue;
                --budget;
                std::vector<uint32_t> indices = pm->second.indices;
                bool any = false;
                for (size_t t = 0u; t + 2u < indices.size(); t += 3u) {
                    if ((job.gone >> pm->second.piece[indices[t]]) & 1ull) indices[t + 1u] = indices[t + 2u] = indices[t];
                    else any = true;
                }
                RtMeshSource src{};
                src.vb_va = gm.vb.gpu_va;
                src.vertex_count = gm.vb.count;
                src.vertex_stride = sizeof(MeshVertex);
                src.geometries = gm.rt_geometries;
                PartialBlas pb;
                if (any) {
                    pb.va = impl_->rt_scene.BuildFrameBlas(impl_->ctx.Device(), cmd, fc, src, indices, pb.buffer);
                    if (pb.va == 0) continue; // no room in this frame: once more in the next one
                }
                it = impl_->partial_blas.emplace(key, std::move(pb)).first;
            }
            it->second.last_used = impl_->frame_counter;
            if (it->second.va != 0) rt_instances[job.rt_instance].override_blas_va = it->second.va;
            else rt_instances[job.rt_instance].mask = 0u; // nothing solid is left of it
        }
        if (impl_->partial_blas.size() > 600u) {
            for (auto it = impl_->partial_blas.begin(); it != impl_->partial_blas.end();) {
                if (impl_->frame_counter - it->second.last_used > 240u) {
                    if (it->second.buffer) fc.retired_resources.push_back(std::move(it->second.buffer));
                    it = impl_->partial_blas.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }

    impl_->ctx.Stage(cmd, "broken things for rays");
    // 2b. Rebuild Dynamic DXR 1.1 TLAS on GPU (after dynamic skinned BLASes complete!)
    bool rt_active = false;
    if (impl_->ctx.Caps().supports_dxr11 && impl_->shadows_enabled && !rt_instances.empty()) {
        const bool sun = !tc_look || impl_->tc.look.constants.sun_color.w > 0.5f;
        impl_->PlacePeople(frame, frustum, sun ? Vec3{ fcb.sun_dir_intensity.x, fcb.sun_dir_intensity.y, fcb.sun_dir_intensity.z } : Vec3{}, rt_instances);
        StageClock::Mark("people for rays: choice");
        rt_active = impl_->rt_scene.UpdateTlas(impl_->ctx.Device(), cmd, fc, { rt_instances.data(), rt_instances.size() });
    }

    impl_->ctx.Stage(cmd, "world for rays");
    fcb.sky_top.w = rt_active ? 1.0f : 0.0f;
    UploadAllocation fcb_alloc = fc.AllocUpload(sizeof(FrameCBData), 256u);
    std::memcpy(fcb_alloc.cpu_ptr, &fcb, sizeof(FrameCBData));

    D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(impl_->width), static_cast<float>(impl_->height), 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, static_cast<LONG>(impl_->width), static_cast<LONG>(impl_->height) };

    // ------------------------------------------------------------------------
    // 4. Pass 1: 4-RT G-Buffer Geometry Pass (Terrain + PBR Roads + StaticMeshes + Vehicles + Soldiers)
    // ------------------------------------------------------------------------
    impl_->gbuf_albedo.Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    impl_->gbuf_normal.Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    impl_->gbuf_emissive.Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    impl_->gbuf_velocity.Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_DEPTH_WRITE);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[4] = {
        impl_->descs.RtvCpu(impl_->gbuf_albedo.rtv_index),
        impl_->descs.RtvCpu(impl_->gbuf_normal.rtv_index),
        impl_->descs.RtvCpu(impl_->gbuf_emissive.rtv_index),
        impl_->descs.RtvCpu(impl_->gbuf_velocity.rtv_index)
    };
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = impl_->descs.DsvCpu(impl_->depth_tex.dsv_index);
    const float clr_zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const float clr_nrm[4]  = { 0.5f, 1.0f, 0.5f, 1.0f };
    const float clr_vel[4]  = { 0.0f, 0.0f, 0.0f, 1.0f };
    cmd->ClearRenderTargetView(rtvs[0], clr_zero, 0, nullptr);
    cmd->ClearRenderTargetView(rtvs[1], clr_nrm,  0, nullptr);
    cmd->ClearRenderTargetView(rtvs[2], clr_zero, 0, nullptr);
    cmd->ClearRenderTargetView(rtvs[3], clr_vel,  0, nullptr);
    cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    // What a list has to know from here on
    const auto set_up = [&](ID3D12GraphicsCommandList4* list) {
        impl_->descs.BindHeaps(list);
        list->SetGraphicsRootSignature(impl_->root_sig.Get());
        list->SetComputeRootSignature(impl_->root_sig.Get());
        list->SetGraphicsRootConstantBufferView(4, impl_->tc.Constants());
        list->SetComputeRootConstantBufferView(4, impl_->tc.Constants());
        list->SetGraphicsRootConstantBufferView(0, fcb_alloc.gpu_va);
        list->SetGraphicsRootConstantBufferView(1, lcb_alloc.gpu_va);
        list->SetComputeRootConstantBufferView(0, fcb_alloc.gpu_va);
        list->SetComputeRootConstantBufferView(1, lcb_alloc.gpu_va);
        if (rt_active) {
            list->SetGraphicsRootShaderResourceView(3, impl_->rt_scene.TlasGpuVa());
            list->SetComputeRootShaderResourceView(3, impl_->rt_scene.TlasGpuVa());
        }
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &sc);
        list->OMSetRenderTargets(4, rtvs, FALSE, &dsv);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    };
    set_up(cmd);

    if (frame.render_3d_world) {
        // 4b. StaticMeshes & Vehicles (world pass — multi-material per-submesh bindless BaseDetail + DetailNormal + Specular!)
        const auto bind_mesh_vbs = [](ID3D12GraphicsCommandList4* list, const GpuMesh& gm, uint32_t lod_idx) {
            const Dx12Buffer* lvb = nullptr;
            const Dx12Buffer* lsvb = nullptr;
            const Dx12Buffer* lib = nullptr;
            const std::vector<GpuSubMesh>* lsms = nullptr;
            bool lskin = false, ltrans = false;
            gm.GetLodViews(lod_idx, lvb, lsvb, lib, lsms, lskin, ltrans);
            D3D12_INDEX_BUFFER_VIEW ibv{ lib->gpu_va, static_cast<UINT>(lib->size_bytes), DXGI_FORMAT_R32_UINT };
            list->IASetIndexBuffer(&ibv);
            if (lskin && lsvb->valid()) {
                D3D12_VERTEX_BUFFER_VIEW vbvs[2] = {
                    { lvb->gpu_va, static_cast<UINT>(lvb->size_bytes), sizeof(MeshVertex) },
                    { lsvb->gpu_va, static_cast<UINT>(lsvb->size_bytes), sizeof(SkinVertexData) }
                };
                list->IASetVertexBuffers(0, 2, vbvs);
            } else {
                D3D12_VERTEX_BUFFER_VIEW vbv{ lvb->gpu_va, static_cast<UINT>(lvb->size_bytes), sizeof(MeshVertex) };
                list->IASetVertexBuffers(0, 1, &vbv);
            }
        };

        struct Recorder {
            ID3D12GraphicsCommandList4* list;
            ID3D12PipelineState* used = nullptr;
            void Use(ID3D12PipelineState* pso) { if (pso != used) list->SetPipelineState(used = pso); }
        };
        const auto emit_draw_batch = [&](Recorder& rec, const DrawBatchCall& dc) { // called by several threads at once
            ID3D12GraphicsCommandList4* const list = rec.list;
            if (!dc.mesh || !dc.mesh->valid() || dc.instance_count == 0u) return;
            const Dx12Buffer* lvb = nullptr;
            const Dx12Buffer* lsvb = nullptr;
            const Dx12Buffer* lib = nullptr;
            const std::vector<GpuSubMesh>* lsms = nullptr;
            bool lskin = false, ltrans = false;
            dc.mesh->GetLodViews(dc.lod_idx, lvb, lsvb, lib, lsms, lskin, ltrans);
            bind_mesh_vbs(list, *dc.mesh, dc.lod_idx);
            const bool is_skinned = lskin && lsvb->valid();
            const uint32_t own_extra = is_skinned || dc.is_1p_overlay ? 0u : impl_->BindGraphVertices(list, *dc.mesh, dc.lod_idx, *lsms);
            if (tc_look && is_skinned && dc.first_wear >= 0) {
                for (const bool glass : { false, true }) { // goggles let through what is behind them
                    rec.Use(impl_->pso_dressed[glass ? 1u : 0u].Get());
                    for (const GpuSubMesh& sm : *lsms) {
                        DrawPushData push{};
                        push.p0 = impl_->obj_srv[bb_idx];
                        push.p1 = dc.base_obj;
                        const auto* paint = impl_->PaintOfPerson(dc.first_wear, sm, dc.uniform, push);
                        if (!paint || sm.index_count == 0u || (paint->cover < 0.95f) != glass) continue;
                        const float cover[4] = { paint->cover, paint->cover, paint->cover, paint->cover };
                        if (glass) list->OMSetBlendFactor(cover);
                        list->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                        list->DrawIndexedInstanced(sm.index_count, dc.instance_count, sm.index_offset, 0, 0);
                    }
                }
                return;
            }

            const size_t sub_end = std::min(lsms->size(), static_cast<size_t>(dc.first_sub) + dc.sub_count);
            for (size_t sub = dc.first_sub; sub < sub_end; ++sub) {
                const GpuSubMesh& sm = (*lsms)[sub];
                if (sm.index_count == 0u || sm.is_optic_glass || sm.alpha_blend || sm.is_rotor_blur || sm.is_decal_overlay) continue;
                DrawPushData push{};
                push.p0 = impl_->obj_srv[bb_idx];
                push.p1 = dc.base_obj;
                push.p2 = sm.albedo_srv;
                push.p3 = sm.detail_srv;
                push.f0 = { sm.roughness, sm.metallic, sm.alpha_cutoff, std::bit_cast<float>(sm.detail_normal_srv) };
                push.f1 = sm.base_color;
                push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                ID3D12PipelineState* own = tc_look && !is_skinned && sm.graph >= 0 ? impl_->tc_graphs.Pipeline(sm.graph, sm.double_sided) : nullptr;
                const bool painted = tc_look && sm.paint >= 0;
                if (own) {
                    push.p2 = impl_->tc_graphs.Row(sm.graph);
                    push.p3 = own_extra;
                    push.f0.x = std::bit_cast<float>(impl_->tc_graphs.Table());
                } else if (painted) {
                    push.p3 = sm.paint_table;
                    push.f0.x = std::bit_cast<float>(static_cast<uint32_t>(sm.paint));
                    const Impl::HeldGpu* coat = dc.coat >= 0 ? impl_->coat_gpu[static_cast<size_t>(dc.coat)].get() : nullptr;
                    if (const int32_t row = coat && coat->paints.valid() ? CarriedDraws::CoatPaint(*impl_->carried_set, frame.coats[static_cast<size_t>(dc.coat)].get(), static_cast<uint32_t>(sub)) : -1; row >= 0) {
                        push.p3 = coat->paints.srv_index;
                        push.f0.x = std::bit_cast<float>(static_cast<uint32_t>(row));
                    }
                }
                list->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                if (own) {
                    rec.Use(own);
                } else if (painted) {
                    rec.Use(impl_->pso_gun[(sm.double_sided ? 1u : 0u) + (is_skinned ? 2u : 0u)].Get());
                } else if (is_skinned) {
                    rec.Use(sm.double_sided ? impl_->pso_static_skinned_nocull.Get() : impl_->pso_static_skinned_cull.Get());
                } else {
                    rec.Use(sm.double_sided ? impl_->pso_static_nocull.Get() : impl_->pso_static_cull.Get());
                }
                list->DrawIndexedInstanced(sm.index_count, dc.instance_count, sm.index_offset, 0, 0);
            }
        };

        // What stands is most of all: several threads put it into lists of their own while the rest of the world is drawn here
        std::vector<uint32_t>& standing = impl_->standing;
        standing.clear();
        for (size_t i = 0u; i < draw_calls.size(); ++i) if (!draw_calls[i].is_1p_overlay && draw_calls[i].stands) standing.push_back(static_cast<uint32_t>(i));
        const auto emit_some = [&](ID3D12GraphicsCommandList4* list, size_t from, size_t to) {
            Recorder rec{ list };
            for (size_t i = from; i < to; ++i) emit_draw_batch(rec, draw_calls[standing[i]]);
        };
        constexpr size_t kFewestForAList = 100u, kMostLists = 4u;
        const size_t shares = std::min(kMostLists, standing.size() / kFewestForAList);
        const std::span<ID3D12GraphicsCommandList4* const> lists = shares > 1u ? impl_->ctx.MoreLists(static_cast<uint32_t>(shares) + 1u) : std::span<ID3D12GraphicsCommandList4* const>{};
        const auto record_level = [&](uint32_t, uint32_t first, uint32_t last) {
            for (size_t k = first; k < last; ++k) {
                set_up(lists[k]);
                emit_some(lists[k], standing.size() * k / shares, standing.size() * (k + 1u) / shares);
            }
        };
        if (!lists.empty()) Helpers().begin(static_cast<uint32_t>(shares), 1u, record_level);

        // 4a. Terrain
        if (impl_->terrain_vb.valid() && impl_->terrain_index_count > 0u) {
            cmd->SetPipelineState(impl_->pso_terrain.Get());
            D3D12_VERTEX_BUFFER_VIEW vbv{ impl_->terrain_vb.gpu_va, static_cast<UINT>(impl_->terrain_vb.size_bytes), sizeof(TerrainVertex) };
            D3D12_INDEX_BUFFER_VIEW ibv{ impl_->terrain_ib.gpu_va, static_cast<UINT>(impl_->terrain_ib.size_bytes), DXGI_FORMAT_R32_UINT };
            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->IASetIndexBuffer(&ibv);
            const auto push_ground = [&](uint32_t row, uint32_t table) {
                DrawPushData push{};
                push.p2 = row;
                push.f0.x = std::bit_cast<float>(table);
                cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
            };
            if (tc_look && impl_->tc_ground.Draw(cmd, impl_->tc_graphs, impl_->terrain_index_count, push_ground)) {
                impl_->tc_ground.DrawScatter(cmd, fc, impl_->tc_graphs, frame.camera_pos, frame.camera_view_proj,
                                              reinterpret_cast<const TcGroundVertex*>(impl_->terrain_verts_cpu.data()), push_ground);
            } else {
                cmd->DrawIndexedInstanced(impl_->terrain_index_count, 1, 0, 0, 0);
            }
        }

        impl_->ctx.Stage(cmd, "draw ground");
        // 4a-1b. R1.2: Terrain-Draped PBR Road Ribbons (sorted by priority ascending)
        if (!impl_->road_meshes.empty() && road_obj_idx != UINT32_MAX && impl_->pso_road) {
            cmd->SetPipelineState(impl_->pso_road.Get());
            for (const auto& rm : impl_->road_meshes) {
                if (!rm.valid()) continue;
                D3D12_VERTEX_BUFFER_VIEW vbv{ rm.vb.gpu_va, static_cast<UINT>(rm.vb.size_bytes), sizeof(MeshVertex) };
                D3D12_INDEX_BUFFER_VIEW ibv{ rm.ib.gpu_va, static_cast<UINT>(rm.ib.size_bytes), DXGI_FORMAT_R32_UINT };
                cmd->IASetVertexBuffers(0, 1, &vbv);
                cmd->IASetIndexBuffer(&ibv);
                for (const auto& sm : rm.submeshes) {
                    if (sm.index_count == 0u || sm.is_optic_glass || sm.is_rotor_blur || sm.is_decal_overlay) continue;
                    DrawPushData push{};
                    push.p0 = impl_->obj_srv[bb_idx];
                    push.p1 = road_obj_idx;
                    push.p2 = sm.albedo_srv;
                    push.p3 = sm.detail_srv;
                    push.f0 = { sm.roughness, sm.metallic, sm.alpha_cutoff, std::bit_cast<float>(sm.detail_normal_srv) };
                    push.f1 = sm.base_color;
                    push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, 1u, sm.index_offset, 0, 0);
                }
            }
        }

        // 4a-2. GPU-Instanced Swaying Grass & Tropical Undergrowth (G-Buffer Foliage)
        if (impl_->undergrowth_instance_count > 0u && impl_->undergrowth_vb.valid() &&
            impl_->undergrowth_ib.valid() && impl_->undergrowth_inst_buf.valid()) {
            cmd->SetPipelineState(impl_->pso_undergrowth.Get());
            D3D12_VERTEX_BUFFER_VIEW vbv{ impl_->undergrowth_vb.gpu_va, static_cast<UINT>(impl_->undergrowth_vb.size_bytes), sizeof(TerrainVertex) };
            D3D12_INDEX_BUFFER_VIEW ibv{ impl_->undergrowth_ib.gpu_va, static_cast<UINT>(impl_->undergrowth_ib.size_bytes), DXGI_FORMAT_R32_UINT };
            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->IASetIndexBuffer(&ibv);
            DrawPushData ug_push{};
            ug_push.p0 = impl_->undergrowth_inst_buf.srv_index;
            ug_push.p1 = impl_->undergrowth_atlas_tex.valid() ? impl_->undergrowth_atlas_tex.srv_index : 0u;
            ug_push.f0 = { impl_->undergrowth_atlas_cols, impl_->undergrowth_atlas_rows, 0.36f, 0.0f };
            cmd->SetGraphicsRoot32BitConstants(2, 16, &ug_push, 0);
            const uint32_t some = static_cast<uint32_t>(static_cast<float>(impl_->undergrowth_instance_count) * DecorationAt(impl_->picture.decoration));
            cmd->DrawIndexedInstanced(impl_->undergrowth_index_count, some, 0, 0, 0);
        }

        if (lists.empty()) {
            emit_some(cmd, 0u, standing.size());
        } else { // what comes now goes behind the lists of the others
            cmd = lists.back();
            set_up(cmd);
        }

        impl_->ctx.Stage(cmd, "draw level");
        // 4b-2. Marks belong to the level: nothing that moves is in the depth buffer yet
        if (impl_->tc_fx.HasMarks()) {
            impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            const D3D12_CPU_DESCRIPTOR_HANDLE read_only = impl_->descs.DsvCpu(impl_->depth_ro_dsv_index);
            cmd->OMSetRenderTargets(4, rtvs, FALSE, &read_only);
            impl_->tc_fx.DrawMarks(cmd, impl_->depth_tex.srv_index);
            impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            cmd->OMSetRenderTargets(4, rtvs, FALSE, &dsv);
        }
        impl_->ctx.Stage(cmd, "draw marks");
        Recorder moving{ cmd };
        for (const auto& dc : draw_calls) if (!dc.is_1p_overlay && !dc.stands) emit_draw_batch(moving, dc);

        impl_->ctx.Stage(cmd, "draw what moves, guns");
        // 4c. 10,000 GPU-Instanced Real Turncoat Modular Soldiers (Team 1 US Marine & Team 2 RU Spetsnaz)
        auto draw_soldier_team = [&](const GpuMesh& real_m, uint32_t base_inst, uint32_t inst_cnt, uint32_t lod_idx) {
            if (inst_cnt == 0u) return;
            const bool is_real = real_m.valid() && !real_m.submeshes.empty();
            const GpuMesh& m = is_real ? real_m : impl_->soldier_mesh;
            if (!m.valid()) return;
            const Dx12Buffer* lvb = nullptr;
            const Dx12Buffer* lsvb = nullptr;
            const Dx12Buffer* lib = nullptr;
            const std::vector<GpuSubMesh>* lsms = nullptr;
            bool lskin = false, ltrans = false;
            m.GetLodViews(lod_idx, lvb, lsvb, lib, lsms, lskin, ltrans);
            const bool is_skinned = lskin && lsvb->valid();
            cmd->SetPipelineState(is_skinned ? impl_->pso_soldier_skinned.Get() : impl_->pso_soldier.Get());
            bind_mesh_vbs(cmd, m, lod_idx);
            if (is_real && tc_look && !impl_->people.paints.empty()) {
                for (const bool glass : { false, true }) {
                    cmd->SetPipelineState(impl_->pso_person[(glass ? 1u : 0u) + (is_skinned ? 2u : 0u)].Get());
                    for (const GpuSubMesh& sm : *lsms) {
                        DrawPushData push{};
                        push.p0 = base_inst;
                        push.p2 = 1u;
                        const auto* paint = impl_->PaintOfPerson(0, sm, 0u, push);
                        if (!paint || sm.index_count == 0u || (paint->cover < 0.95f) != glass) continue;
                        const float cover[4] = { paint->cover, paint->cover, paint->cover, paint->cover };
                        if (glass) cmd->OMSetBlendFactor(cover);
                        cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                        cmd->DrawIndexedInstanced(sm.index_count, inst_cnt, sm.index_offset, 0, 0);
                    }
                }
            } else if (is_real && lsms && !lsms->empty()) {
                for (const auto& sm : *lsms) {
                    if (sm.index_count == 0u) continue;
                    DrawPushData push{};
                    push.p0 = base_inst;
                    push.p1 = sm.albedo_srv;
                    push.p2 = 1u;
                    push.p3 = sm.detail_normal_srv;
                    push.f0 = { sm.roughness, sm.metallic, sm.alpha_cutoff, std::bit_cast<float>(sm.mask_srv) };
                    push.f1 = { sm.base_color.x, sm.base_color.y, sm.base_color.z, sm.camo_tile_factor };
                    push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, inst_cnt, sm.index_offset, 0, 0);
                }
            } else {
                DrawPushData push{};
                push.p0 = base_inst;
                push.p1 = 0u;
                push.p2 = 0u;
                cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                cmd->DrawIndexedInstanced(lib->count, inst_cnt, 0, 0, 0);
            }
        };
        for (const auto& sbd : soldier_bucket_draws) {
            if (sbd.mesh && sbd.count > 0u) {
                draw_soldier_team(*sbd.mesh, sbd.base_inst, sbd.count, sbd.lod_idx);
            }
        }

        impl_->ctx.Stage(cmd, "draw people");
        // 4d. 1P Viewmodel & 3D Aircraft Cockpit Overlay (shared unjittered vm_proj / vm_vp, [0..0.04] depth range)
        bool has_1p_overlay = false;
        for (const auto& dc : draw_calls) {
            if (dc.is_1p_overlay) { has_1p_overlay = true; break; }
        }
        const bool use_vm_1p = drew_1p_weapon || (has_skinned_1p_viewmodel && !hide_for_8x_scope_active);
        if (has_1p_overlay) {
            D3D12_VIEWPORT vp_1p = vp;
            vp_1p.MinDepth = 0.0f;
            vp_1p.MaxDepth = 0.04f;
            cmd->RSSetViewports(1, &vp_1p);
            if (use_vm_1p) {
                FrameCBData vm_cb = fcb;
                vm_cb.proj = vm_proj;
                vm_cb.view_proj = vm_vp;
                vm_cb.inv_view_proj = vm_vp.inverse();
                vm_cb.inv_proj = vm_proj.inverse();
                vm_cb.view_proj_unjittered = vm_vp;
                vm_cb.inv_view_proj_unjittered = vm_cb.inv_view_proj;
                vm_cb.prev_view_proj_unjittered = vm_vp;
                vm_alloc = fc.AllocUpload(sizeof(FrameCBData), 256u);
                if (vm_alloc.cpu_ptr) {
                    std::memcpy(vm_alloc.cpu_ptr, &vm_cb, sizeof(FrameCBData));
                    cmd->SetGraphicsRootConstantBufferView(0, vm_alloc.gpu_va);
                }
            }
            Recorder own{ cmd };
            for (const auto& dc : draw_calls) {
                if (dc.is_1p_overlay) emit_draw_batch(own, dc);
            }
            cmd->RSSetViewports(1, &vp);
            if (use_vm_1p) {
                cmd->SetGraphicsRootConstantBufferView(0, fcb_alloc.gpu_va);
            }
        }
        impl_->ctx.Stage(cmd, "draw own hands");
        if (!lists.empty()) Helpers().finish();
        StageClock::Mark("waiting for the level's lists");
    }

    // ------------------------------------------------------------------------
    // 5. Pass 2: RTX 4090 Hardware Ray Tracing Compute Passes (Shadows + GI + Denoise + Reflections)
    // ------------------------------------------------------------------------
    impl_->gbuf_albedo.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->gbuf_normal.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->gbuf_emissive.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->gbuf_velocity.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    const uint32_t gx = (impl_->width + 7u) / 8u;
    const uint32_t gy = (impl_->height + 7u) / 8u;

    // 5a. Ray-Traced Soft Sun Shadows + 2-Ray RTAO + 1-Bounce GI
    impl_->rt_raw.Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (impl_->shadow_level.shared_rays) {
        cmd->SetPipelineState(tc_look ? impl_->tc.pso_shadows_ao_pairs.Get() : impl_->pso_rt_shadows_gi_pairs.Get());
        cmd->Dispatch((impl_->width + 15u) / 16u, gy, 1);
    } else {
        cmd->SetPipelineState(tc_look ? impl_->tc.pso_shadows_ao.Get() : impl_->pso_rt_shadows_gi.Get());
        cmd->Dispatch(gx, gy, 1);
    }

    impl_->ctx.Stage(cmd, "rays: sun, corners");
    // 5b. Spatio-Temporal Edge-Aware SVGF Denoiser
    impl_->rt_raw.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->rt_denoise[prev_ping].Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->rt_denoise[cur_ping].Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cmd->SetPipelineState(tc_look ? impl_->tc.pso_denoise.Get() : impl_->pso_rt_denoise.Get());
    cmd->Dispatch(gx, gy, 1);

    impl_->ctx.Stage(cmd, "rays: smoothing");
    // 5c. Ray-Traced Glossy & Wet-Sand Reflections
    impl_->rt_reflections.Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cmd->SetPipelineState(tc_look ? impl_->tc.pso_reflections.Get() : impl_->pso_rt_reflections.Get());
    cmd->Dispatch(gx, gy, 1);

    // ------------------------------------------------------------------------
    // 6. Pass 3: Deferred PBR + Volumetric Clouds + Ray-Traced Volumetric Sun Shafts & Dust Fog
    // ------------------------------------------------------------------------
    impl_->ctx.Stage(cmd, "rays: mirrors");
    impl_->rt_denoise[cur_ping].Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->rt_reflections.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->hdr_color.Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cmd->SetPipelineState(tc_look ? impl_->tc.pso_deferred.Get() : impl_->pso_deferred_lighting.Get());
    cmd->Dispatch(gx, gy, 1);

    // ------------------------------------------------------------------------
    // 7. Pass 4: Forward Ocean Water (Live DXR 1.1 Water Reflections!) + Decals + Tracers + Soft-Depth Particles
    // ------------------------------------------------------------------------
    impl_->ctx.Stage(cmd, "light");
    impl_->hdr_color.Transition(cmd, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (tc_look) impl_->rt_denoise[cur_ping].Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    D3D12_CPU_DESCRIPTOR_HANDLE hdr_rtv = impl_->descs.RtvCpu(impl_->hdr_color.rtv_index);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv_ro = impl_->descs.DsvCpu(impl_->depth_ro_dsv_index);
    if (impl_->tc_fx.Active()) impl_->gbuf_emissive.Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    cmd->OMSetRenderTargets(1, &hdr_rtv, FALSE, &dsv_ro);
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &sc);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (frame.render_3d_world) {
        impl_->tc_fx.DrawShade(cmd, impl_->depth_tex.srv_index, impl_->gbuf_emissive.srv_index);
        // 7a. Ocean Water
        if (impl_->water_vb.valid() && impl_->water_index_count > 0u) {
            cmd->SetPipelineState(impl_->pso_water.Get());
            D3D12_VERTEX_BUFFER_VIEW vbv{ impl_->water_vb.gpu_va, static_cast<UINT>(impl_->water_vb.size_bytes), sizeof(WaterVertex) };
            D3D12_INDEX_BUFFER_VIEW ibv{ impl_->water_ib.gpu_va, static_cast<UINT>(impl_->water_ib.size_bytes), DXGI_FORMAT_R32_UINT };
            cmd->IASetVertexBuffers(0, 1, &vbv);
            cmd->IASetIndexBuffer(&ibv);
            cmd->DrawIndexedInstanced(impl_->water_index_count, 1, 0, 0, 0);
        }

        impl_->ctx.Stage(cmd, "shade of effects, water");
        // 7a-2a. R2.5: Terrain-Conforming 7x7 Subdivided Scorch Craters (DX12 Z-flipped heightmap UV!)
        const bool use_scorch_grid = !frame.scorch_decals.empty() && impl_->scorch_vb.valid() &&
                                       impl_->scorch_ib.valid() && impl_->scorch_index_count > 0u &&
                                       impl_->pso_scorch;
        if (use_scorch_grid) {
            const uint32_t scorch_cnt = static_cast<uint32_t>(std::min<size_t>(frame.scorch_decals.size(), 512u));
            UploadAllocation sa = fc.AllocUpload(static_cast<uint64_t>(scorch_cnt) * sizeof(ScorchDecal), 16u);
            if (sa.cpu_ptr) {
                std::memcpy(sa.cpu_ptr, frame.scorch_decals.data(), static_cast<size_t>(scorch_cnt) * sizeof(ScorchDecal));
                D3D12_VERTEX_BUFFER_VIEW svb[2] = {
                    { impl_->scorch_vb.gpu_va, static_cast<UINT>(impl_->scorch_vb.size_bytes), sizeof(Vec2) },
                    { sa.gpu_va, static_cast<UINT>(sa.size), sizeof(ScorchDecal) }
                };
                D3D12_INDEX_BUFFER_VIEW sib{ impl_->scorch_ib.gpu_va, static_cast<UINT>(impl_->scorch_ib.size_bytes), DXGI_FORMAT_R16_UINT };
                cmd->SetPipelineState(impl_->pso_scorch.Get());
                cmd->IASetVertexBuffers(0, 2, svb);
                cmd->IASetIndexBuffer(&sib);
                cmd->DrawIndexedInstanced(impl_->scorch_index_count, scorch_cnt, 0, 0, 0);
            }
        }

        // 7a-2. Bullet/Wall-Breach Decals + Grounded Horizontal <=20m Blast Rings (+ scorch fallback if grid invalid)
        if ((!use_scorch_grid && !frame.scorch_decals.empty()) || !frame.bullet_decals.empty() || !frame.blast_waves.empty()) {
            std::vector<VfxVertex> dv;
            dv.reserve(std::min<size_t>((frame.scorch_decals.size() + frame.bullet_decals.size() + frame.blast_waves.size()) * 6u, kMaxVfxVertices));
            for (const auto& bw : frame.blast_waves) {
                if (dv.size() + 6u > kMaxVfxVertices) break;
                if (bw.alpha <= 0.005f || bw.radius <= 0.2f || bw.radius > 20.5f) continue;
                const float r = bw.radius;
                const Vec3 c = bw.pos;
                const Vec4 col{ 0.72f, 0.64f, 0.52f, clamp_val(bw.alpha, 0.0f, 1.0f) };
                // Flat HORIZONTAL XZ ground-plane ring quad!
                VfxVertex v0{ c + Vec3{ -r, 0.0f, -r }, {0, 0}, col, 3.0f };
                VfxVertex v1{ c + Vec3{  r, 0.0f, -r }, {1, 0}, col, 3.0f };
                VfxVertex v2{ c + Vec3{  r, 0.0f,  r }, {1, 1}, col, 3.0f };
                VfxVertex v3{ c + Vec3{ -r, 0.0f,  r }, {0, 1}, col, 3.0f };
                dv.push_back(v0); dv.push_back(v1); dv.push_back(v2);
                dv.push_back(v0); dv.push_back(v2); dv.push_back(v3);
            }
            if (!use_scorch_grid) {
                for (const auto& scd : frame.scorch_decals) {
                    if (dv.size() + 6u > kMaxVfxVertices) break;
                    const float r = std::max(0.5f, scd.radius);
                    const float fade = 1.0f - clamp_val(scd.age / std::max(1.0f, scd.max_age), 0.0f, 1.0f);
                    const Vec3 c = scd.pos + Vec3{ 0.0f, 0.09f, 0.0f };
                    const Vec4 col{ 0.1f, 0.1f, 0.1f, fade };
                    VfxVertex v0{ c + Vec3{ -r, 0, -r }, {0, 0}, col, 0.0f };
                    VfxVertex v1{ c + Vec3{  r, 0, -r }, {1, 0}, col, 0.0f };
                    VfxVertex v2{ c + Vec3{  r, 0,  r }, {1, 1}, col, 0.0f };
                    VfxVertex v3{ c + Vec3{ -r, 0,  r }, {0, 1}, col, 0.0f };
                    dv.push_back(v0); dv.push_back(v1); dv.push_back(v2);
                    dv.push_back(v0); dv.push_back(v2); dv.push_back(v3);
                }
            }
            for (const auto& bd : frame.bullet_decals) {
                if (dv.size() + 6u > kMaxVfxVertices) break;
                const Vec3 n = normalize(bd.normal, Vec3{ 0, 1, 0 });
                const Vec3 ref = (std::fabs(n.y) < 0.92f) ? Vec3{ 0, 1, 0 } : Vec3{ 1, 0, 0 };
                const Vec3 t = normalize(cross(ref, n));
                const Vec3 b = cross(n, t);
                const float r = std::max(0.08f, bd.size * 0.5f);
                const Vec3 c = bd.pos + n * 0.03f;
                const float mode = (bd.kind == 3u) ? 2.0f : 1.0f;
                const float fade = 1.0f - clamp_val(bd.age_frac, 0.0f, 1.0f);
                const Vec4 col{ 0.25f, 0.23f, 0.20f, fade };
                VfxVertex v0{ c - t * r - b * r, {0, 0}, col, mode };
                VfxVertex v1{ c + t * r - b * r, {1, 0}, col, mode };
                VfxVertex v2{ c + t * r + b * r, {1, 1}, col, mode };
                VfxVertex v3{ c - t * r + b * r, {0, 1}, col, mode };
                dv.push_back(v0); dv.push_back(v1); dv.push_back(v2);
                dv.push_back(v0); dv.push_back(v2); dv.push_back(v3);
            }
            if (!dv.empty()) {
                UploadAllocation va = fc.AllocUpload(dv.size() * sizeof(VfxVertex), 16u);
                if (va.cpu_ptr) {
                    std::memcpy(va.cpu_ptr, dv.data(), dv.size() * sizeof(VfxVertex));
                    cmd->SetPipelineState(impl_->pso_decal.Get());
                    D3D12_VERTEX_BUFFER_VIEW vbv{ va.gpu_va, static_cast<UINT>(va.size), sizeof(VfxVertex) };
                    cmd->IASetVertexBuffers(0, 1, &vbv);
                    cmd->DrawInstanced(static_cast<UINT>(dv.size()), 1, 0, 0);
                }
            }
        }

        // 7a-2b. R2.3: Depth-Biased StaticMesh Decal Overlays (signs, dirt trim, graffiti — alpha_mode == 1)
        {
            for (const auto& dc : draw_calls) {
                if (dc.is_1p_overlay || !dc.mesh || !dc.mesh->valid() || dc.instance_count == 0u) continue;
                const Dx12Buffer* lvb = nullptr;
                const Dx12Buffer* lsvb = nullptr;
                const Dx12Buffer* lib = nullptr;
                const std::vector<GpuSubMesh>* lsms = nullptr;
                bool lskin = false, ltrans = false;
                dc.mesh->GetLodViews(dc.lod_idx, lvb, lsvb, lib, lsms, lskin, ltrans);
                if (!ltrans) continue;
                bool bound_vb = false;
                for (const auto& sm : *lsms) {
                    if (!sm.is_decal_overlay || sm.index_count == 0u) continue;
                    cmd->SetPipelineState(sm.double_sided ? impl_->pso_mesh_decal_nocull.Get() : impl_->pso_mesh_decal_cull.Get());
                    if (!bound_vb) {
                        D3D12_VERTEX_BUFFER_VIEW vbv{ lvb->gpu_va, static_cast<UINT>(lvb->size_bytes), sizeof(MeshVertex) };
                        D3D12_INDEX_BUFFER_VIEW ibv{ lib->gpu_va, static_cast<UINT>(lib->size_bytes), DXGI_FORMAT_R32_UINT };
                        cmd->IASetVertexBuffers(0, 1, &vbv);
                        cmd->IASetIndexBuffer(&ibv);
                        bound_vb = true;
                    }
                    DrawPushData push{};
                    push.p0 = impl_->obj_srv[bb_idx];
                    push.p1 = dc.base_obj;
                    push.p2 = sm.albedo_srv;
                    push.p3 = sm.detail_srv;
                    push.f0 = { sm.roughness, sm.metallic, 0.0f, std::bit_cast<float>(sm.detail_normal_srv) };
                    push.f1 = sm.base_color;
                    push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, dc.instance_count, sm.index_offset, 0, 0);
                }
            }
        }

        // 7a-3. Translucent World Canopy Glass & Spinning Rotor Blur Discs (Forward HDR pass)
        {
            for (const auto& dc : draw_calls) {
                if (dc.is_1p_overlay || !dc.mesh || !dc.mesh->valid() || dc.instance_count == 0u) continue;
                const Dx12Buffer* lvb = nullptr;
                const Dx12Buffer* lsvb = nullptr;
                const Dx12Buffer* lib = nullptr;
                const std::vector<GpuSubMesh>* lsms = nullptr;
                bool lskin = false, ltrans = false;
                dc.mesh->GetLodViews(dc.lod_idx, lvb, lsvb, lib, lsms, lskin, ltrans);
                if (!ltrans) continue;
                bool bound_vb = false;
                const bool is_skinned = lskin && lsvb->valid();
                uint32_t own_extra = 0u;
                for (const auto& sm : *lsms) {
                    if (sm.index_count == 0u || sm.is_optic_glass || sm.is_decal_overlay) continue;
                    if (!sm.alpha_blend && !sm.is_rotor_blur) continue;
                    if (dc.is_wreck && sm.is_rotor_blur) continue; // Stopped wreck rotors never show animated motion-blur streaks!
                    ID3D12PipelineState* own = tc_look && !is_skinned && sm.graph >= 0 ? impl_->tc_graphs.Pipeline(sm.graph, sm.double_sided) : nullptr;
                    cmd->SetPipelineState(own ? own : is_skinned ? impl_->pso_translucent_skinned.Get() : impl_->pso_translucent_world.Get());
                    if (!bound_vb) {
                        D3D12_INDEX_BUFFER_VIEW ibv{ lib->gpu_va, static_cast<UINT>(lib->size_bytes), DXGI_FORMAT_R32_UINT };
                        cmd->IASetIndexBuffer(&ibv);
                        if (is_skinned) {
                            D3D12_VERTEX_BUFFER_VIEW vbvs[2] = {
                                { lvb->gpu_va, static_cast<UINT>(lvb->size_bytes), sizeof(MeshVertex) },
                                { lsvb->gpu_va, static_cast<UINT>(lsvb->size_bytes), sizeof(SkinVertexData) }
                            };
                            cmd->IASetVertexBuffers(0, 2, vbvs);
                        } else {
                            D3D12_VERTEX_BUFFER_VIEW vbv{ lvb->gpu_va, static_cast<UINT>(lvb->size_bytes), sizeof(MeshVertex) };
                            cmd->IASetVertexBuffers(0, 1, &vbv);
                            own_extra = impl_->BindGraphVertices(cmd, *dc.mesh, dc.lod_idx, *lsms);
                        }
                        bound_vb = true;
                    }
                    DrawPushData push{};
                    push.p0 = impl_->obj_srv[bb_idx];
                    push.p1 = dc.base_obj;
                    push.p2 = sm.albedo_srv;
                    push.p3 = sm.detail_srv;
                    push.f0 = { sm.roughness, sm.metallic, 0.0f, std::bit_cast<float>(sm.detail_normal_srv) };
                    push.f1 = sm.base_color;
                    push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                    if (own) {
                        push.p2 = impl_->tc_graphs.Row(sm.graph);
                        push.p3 = own_extra;
                        push.f0.x = std::bit_cast<float>(impl_->tc_graphs.Table());
                    }
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, dc.instance_count, sm.index_offset, 0, 0);
                }
            }
        }

        impl_->ctx.Stage(cmd, "glass, signs");
        // F-R5: Resolve 1P PEQ-15 Laser Start via shared vm_vp -> screen NDC -> inverse(camera_view_proj) world ray
        Vec3 eff_laser_start = frame.tactical_beam.laser_start;
        Vec3 eff_laser_target = frame.tactical_beam.has_converged_target
            ? frame.tactical_beam.converged_target
            : frame.tactical_beam.laser_end;
        bool laser_is_carry_or_sprint = false;
        if (frame.tactical_beam.laser_active && has_fp_weapon_world) {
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
            const Vec3 emitter_weapon_local = has_explicit_leo ? leo : fp_active_anchors.laser_emitter_weapon_pos();
            const Vec3 vm_emitter_world = fp_weapon_world.transform_point(emitter_weapon_local);
            const Vec3 wep_fwd_world = normalize(fp_weapon_world.transform_dir({ 0.0f, 0.0f, 1.0f }), frame.camera_fwd);
            const float align_dot = dot(wep_fwd_world, normalize(frame.camera_fwd, { 0.0f, 0.0f, 1.0f }));
            laser_is_carry_or_sprint = (align_dot < 0.94f);
            const Vec4 clip = mul_row_mat4({ vm_emitter_world.x, vm_emitter_world.y, vm_emitter_world.z, 1.0f }, vm_vp);
            if (clip.w > 1e-4f) {
                const float ndc_x = clamp_val(clip.x / clip.w, -2.5f, 2.5f);
                const float ndc_y = clamp_val(clip.y / clip.w, -2.5f, 2.5f);
                const Mat4 inv_world_vp = frame.camera_view_proj.inverse();
                const Vec4 wp_near4 = mul_row_mat4({ ndc_x, ndc_y, 0.0f, 1.0f }, inv_world_vp);
                const Vec4 wp_far4  = mul_row_mat4({ ndc_x, ndc_y, 1.0f, 1.0f }, inv_world_vp);
                if (std::fabs(wp_near4.w) > 1e-6f && std::fabs(wp_far4.w) > 1e-6f) {
                    const Vec3 p_near{ wp_near4.x / wp_near4.w, wp_near4.y / wp_near4.w, wp_near4.z / wp_near4.w };
                    const Vec3 p_far { wp_far4.x  / wp_far4.w,  wp_far4.y  / wp_far4.w,  wp_far4.z  / wp_far4.w };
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

        // 7b. Thin Screen-Space Ballistic Tracers + Sprint 64 Laser Sight Beam & Repair Torch Plasma Arc!
        const bool show_laser_beam = frame.tactical_beam.laser_active && !hide_for_8x_scope_active;
        const bool has_tactical_beam = show_laser_beam || frame.tactical_beam.repair_torch_active;
        if (!frame.tracers.empty() || has_tactical_beam) {
            std::vector<VfxVertex> tv;
            tv.reserve(std::min<size_t>((frame.tracers.size() + 8u) * 6u, kMaxVfxVertices));
            auto append_beam = [&](const Vec3& a, const Vec3& b, float thick, const Vec4& col, float em, bool tail_fade = true) {
                if (tv.size() + 6u > kMaxVfxVertices) return;
                Vec3 seg = b - a;
                if (length_sq(seg) < 1e-6f) return;
                Vec3 mid = (a + b) * 0.5f;
                Vec3 to_cam = frame.camera_pos - mid;
                Vec3 side = normalize(cross(seg, to_cam), frame.camera_right) * std::max(0.0005f, thick);
                const float u0 = tail_fade ? 0.0f : -1.0f;
                const float u1 = tail_fade ? 1.0f : -2.0f;
                VfxVertex v0{ a - side, {u0, 0}, col, em };
                VfxVertex v1{ a + side, {u0, 1}, col, em };
                VfxVertex v2{ b + side, {u1, 1}, col, em };
                VfxVertex v3{ b - side, {u1, 0}, col, em };
                tv.push_back(v0); tv.push_back(v1); tv.push_back(v2);
                tv.push_back(v0); tv.push_back(v2); tv.push_back(v3);
            };
            for (const auto& tr : frame.tracers) {
                append_beam(tr.start, tr.end, std::max(0.015f, tr.thickness), tr.color, tr.intensity);
            }
            if (show_laser_beam) {
                const float fov_scale = (std::fabs(frame.camera_proj.m[1][1]) > 0.1f)
                    ? clamp_val(1.48f / std::fabs(frame.camera_proj.m[1][1]), 0.15f, 1.0f)
                    : 1.0f;
                const float laser_thick = (frame.fx.active ? 0.0035f : 0.010f) * fov_scale; // as thin as in DX11 on TC levels
                append_beam(eff_laser_start, eff_laser_target,
                            laser_thick, frame.tactical_beam.laser_color, 5.2f, false);
            }
            if (frame.tactical_beam.repair_torch_active) {
                const Vec4 arc_col = frame.tactical_beam.repair_torch_damaging_enemy
                    ? Vec4{ 1.0f, 0.56f, 0.14f, 0.96f }
                    : Vec4{ 0.36f, 0.88f, 1.0f, 0.96f };
                const float em_arc = 5.5f * std::max(0.4f, frame.tactical_beam.repair_intensity);
                const Vec3 mid_arc = (frame.tactical_beam.repair_origin + frame.tactical_beam.repair_hit_pos) * 0.5f +
                    Vec3{ std::sin(frame.time_sec * 41.0f) * 0.03f, std::cos(frame.time_sec * 37.0f) * 0.03f, 0.0f };
                append_beam(frame.tactical_beam.repair_origin, mid_arc, 0.020f, arc_col, em_arc);
                append_beam(mid_arc, frame.tactical_beam.repair_hit_pos, 0.024f, arc_col, em_arc * 1.15f);
            }
            if (!tv.empty()) {
                UploadAllocation va = fc.AllocUpload(tv.size() * sizeof(VfxVertex), 16u);
                if (va.cpu_ptr) {
                    std::memcpy(va.cpu_ptr, tv.data(), tv.size() * sizeof(VfxVertex));
                    cmd->SetPipelineState(impl_->pso_tracer.Get());
                    D3D12_VERTEX_BUFFER_VIEW vbv{ va.gpu_va, static_cast<UINT>(va.size), sizeof(VfxVertex) };
                    cmd->IASetVertexBuffers(0, 1, &vbv);
                    cmd->DrawInstanced(static_cast<UINT>(tv.size()), 1, 0, 0);
                }
            }
        }

        // 7c. Billboarded Particles (Explosions, Fire, Smoke, Muzzle Flash, Sparks, Blood + Laser Dot / Torch Flare / Gadget LEDs!)
        const bool has_gadget_leds = !frame.deployed_gadgets.empty() && !impl_->carried_set;
        if (!frame.particles.empty() || frame.tactical_beam.laser_active || frame.tactical_beam.repair_torch_active || has_gadget_leds) {
            std::vector<VfxVertex> pv;
            pv.reserve(std::min<size_t>((frame.particles.size() + 32u) * 6u, kMaxVfxVertices));
            const Vec3 rgt = frame.camera_right;
            const Vec3 up = frame.camera_up;
            const bool in_inf_ads = (frame.hud.in_vehicle_idx < 0 && !frame.hud.free_cam && frame.hud.ads_active);
            const bool in_sniper_scope = (in_inf_ads && frame.hud.active_slot == 0u &&
                                          (frame.hud.active_optic == OpticAttachment::RifleScope8x || frame.hud.weapon_idx == 3));
            const bool in_vehicle_cam = (frame.hud.in_vehicle_idx >= 0 && !frame.hud.free_cam);
            auto append_billboard = [&](const Vec3& p, float draw_size, const Vec4& col, float em, uint32_t flash = 0u) {
                if (pv.size() + 6u > kMaxVfxVertices) return;
                const float hs = draw_size * 0.5f;
                const Vec3 rx = rgt * hs;
                const Vec3 uy = up * hs;
                const float u = 4.0f * static_cast<float>(flash); // the number of its shape, for the shader
                VfxVertex v0{ p - rx - uy, {u, 1}, col, em };
                VfxVertex v1{ p - rx + uy, {u, 0}, col, em };
                VfxVertex v2{ p + rx + uy, {u + 1.0f, 0}, col, em };
                VfxVertex v3{ p + rx - uy, {u + 1.0f, 1}, col, em };
                pv.push_back(v0); pv.push_back(v1); pv.push_back(v2);
                pv.push_back(v0); pv.push_back(v2); pv.push_back(v3);
            };
            const auto append_flame = [&](const ParticleInstance& p) { // out of a muzzle
                if (pv.size() + 6u > kMaxVfxVertices) return;
                VfxVertex v[4]{};
                constexpr Vec2 kCorners[4] = { { -1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, -1.0f } };
                for (int i = 0; i < 4; ++i) {
                    Vec2 at{};
                    float reach = 0.0f;
                    const Vec3 pos = FlameCorner(p, kCorners[i], frame.camera_pos, rgt, at, reach);
                    v[i] = { pos, at, { reach, p.rotation, p.emissive, p.color.w }, -1.0f - p.age_frac };
                }
                for (const int i : { 0, 1, 2, 0, 2, 3 }) pv.push_back(v[i]);
            };
            // Back-to-front depth sort guarantees dark smoke & fireballs composite cleanly around 3D rubble (zero white cutouts!)
            std::vector<std::pair<float, uint32_t>> p_order;
            p_order.reserve(frame.particles.size());
            for (uint32_t pi = 0u; pi < static_cast<uint32_t>(frame.particles.size()); ++pi) {
                p_order.emplace_back(distance_sq(frame.particles[pi].pos, frame.camera_pos), pi);
            }
            std::sort(p_order.begin(), p_order.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& po : p_order) {
                ParticleInstance pt = frame.particles[po.second];
                if (pv.size() + 6u > kMaxVfxVertices) break;
                if (pt.type == static_cast<uint32_t>(ParticleType::GunFlame)) {
                    append_flame(pt);
                    continue;
                }
                const float dist = std::sqrt(std::max(0.0f, po.first));
                if (in_inf_ads && dist < 2.6f && pt.type == static_cast<uint32_t>(ParticleType::MuzzleFlash)) DimFlash(pt);
                float alpha = pt.color.w;
                float em = pt.emissive;
                Vec3 rgb = { pt.color.x, pt.color.y, pt.color.z };
                float draw_size = pt.size;
                if (pt.type == static_cast<uint32_t>(ParticleType::MuzzleFlash)) {
                    // Sprint 53: TC Non-Blinding Optics Protection — NEVER white out scopes, ADS, or cockpit sights!
                    if (in_sniper_scope && dist < 4.0f) {
                        continue;
                    }
                    if (in_inf_ads && dist < 2.6f) {
                        // dimmed already
                    } else if (in_vehicle_cam && dist < 5.0f) {
                        alpha *= clamp_val((dist - 0.7f) / 4.3f, 0.14f, 0.65f);
                        em = std::min(em, 1.65f);
                    } else if (dist < 1.8f) {
                        em = std::min(em, 2.2f);
                    }
                }
                if (draw_size > 1.8f && dist < 12.0f) {
                    alpha *= clamp_val((dist - 2.0f) / 10.0f, 0.0f, 1.0f);
                }
                if (alpha <= 0.01f) continue;
                const uint32_t flash = FlashShapeOf(pt);
                append_billboard(pt.pos, flash != 0u ? draw_size * 1.2f : draw_size, { rgb.x, rgb.y, rgb.z, alpha }, em, flash);
            }
            // Laser Sight bright surface dot & Repair Torch sizzling weld flare
            if (frame.tactical_beam.laser_active && !laser_is_carry_or_sprint) {
                const Vec3 ldir = normalize(eff_laser_target - eff_laser_start, frame.camera_fwd);
                const Vec3 dot_p = eff_laser_target - ldir * 0.04f;
                append_billboard(dot_p, 0.095f, { 1.0f, 0.18f, 0.10f, 0.96f }, 2.1f);
            }
            if (frame.tactical_beam.repair_torch_active) {
                const Vec4 fl_col = frame.tactical_beam.repair_torch_damaging_enemy
                    ? Vec4{ 1.0f, 0.62f, 0.18f, 0.96f }
                    : Vec4{ 0.52f, 0.92f, 1.0f, 0.96f };
                append_billboard(frame.tactical_beam.repair_hit_pos, 0.28f, fl_col, 4.5f);
            }
            // Subtle armed LED indicator blips on deployed C4, T-UGS & Claymore!
            for (const auto& dg : frame.deployed_gadgets) {
                if (!has_gadget_leds || (dg.flags & 0x01u) == 0u) continue;
                const float blink = 0.5f + 0.5f * std::sin(dg.pulse_phase * 5.0f + frame.time_sec * 6.0f);
                if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::C4Explosive) && blink > 0.55f) {
                    append_billboard(dg.pos + normalize(dg.normal) * 0.14f, 0.10f, { 1.0f, 0.15f, 0.08f, 0.92f }, 2.0f);
                } else if (dg.gadget_id == static_cast<uint32_t>(KitGadgetId::TugsSensor) && blink > 0.45f) {
                    append_billboard(dg.pos + Vec3{ 0.0f, 0.68f, 0.0f }, 0.12f, { 0.25f, 0.88f, 1.0f, 0.88f }, 2.0f);
                }
            }
            if (!pv.empty()) {
                UploadAllocation va = fc.AllocUpload(pv.size() * sizeof(VfxVertex), 16u);
                if (va.cpu_ptr) {
                    std::memcpy(va.cpu_ptr, pv.data(), pv.size() * sizeof(VfxVertex));
                    cmd->SetPipelineState(impl_->pso_particle.Get());
                    D3D12_VERTEX_BUFFER_VIEW vbv{ va.gpu_va, static_cast<UINT>(va.size), sizeof(VfxVertex) };
                    cmd->IASetVertexBuffers(0, 1, &vbv);
                    cmd->DrawInstanced(static_cast<UINT>(pv.size()), 1, 0, 0);
                }
            }
        }

        impl_->ctx.Stage(cmd, "beams, old particles");
        impl_->tc_fx.DrawParticles(cmd, impl_->depth_tex.srv_index);
        impl_->ctx.Stage(cmd, "effects");

        // 7d. Sprint 59+64: Translucent Multi-Coated AR TC Optic Glass Lens Pass (integrated + mounted custom optics + 1P SkinnedMeshDraw overlays!)
        if (!fp_glass_draws.empty()) {
            D3D12_VIEWPORT vp_1p = vp;
            vp_1p.MinDepth = 0.0f;
            vp_1p.MaxDepth = 0.04f;
            cmd->RSSetViewports(1, &vp_1p);
            const bool use_vm = (drew_1p_weapon || (has_skinned_1p_viewmodel && !hide_for_8x_scope_active)) && (vm_alloc.cpu_ptr != nullptr);
            cmd->SetGraphicsRootConstantBufferView(0, use_vm ? vm_alloc.gpu_va : fcb_alloc.gpu_va);
            for (const auto& gd : fp_glass_draws) {
                const GpuMesh* gm = gd.first;
                const bool is_skinned = gm->has_skinning && gm->skin_vb.valid();
                cmd->SetPipelineState(is_skinned ? impl_->pso_optic_glass_skinned.Get() : impl_->pso_optic_glass.Get());
                D3D12_INDEX_BUFFER_VIEW ibv{ gm->ib.gpu_va, static_cast<UINT>(gm->ib.size_bytes), DXGI_FORMAT_R32_UINT };
                cmd->IASetIndexBuffer(&ibv);
                if (is_skinned) {
                    D3D12_VERTEX_BUFFER_VIEW vbvs[2] = {
                        { gm->vb.gpu_va, static_cast<UINT>(gm->vb.size_bytes), sizeof(MeshVertex) },
                        { gm->skin_vb.gpu_va, static_cast<UINT>(gm->skin_vb.size_bytes), sizeof(SkinVertexData) }
                    };
                    cmd->IASetVertexBuffers(0, 2, vbvs);
                } else {
                    D3D12_VERTEX_BUFFER_VIEW vbv{ gm->vb.gpu_va, static_cast<UINT>(gm->vb.size_bytes), sizeof(MeshVertex) };
                    cmd->IASetVertexBuffers(0, 1, &vbv);
                }
                for (const auto& sm : gm->submeshes) {
                    if (!sm.is_optic_glass || sm.index_count == 0u) continue;
                    DrawPushData push{};
                    push.p0 = impl_->obj_srv[bb_idx];
                    push.p1 = gd.second;
                    push.p2 = sm.albedo_srv;
                    push.f1 = sm.base_color;
                    push.f2.x = impl_->held_now || sm.material_class == MaterialClass::OpticGlass ? 1.0f : 0.0f; // the real shape of a lens, no painted rim
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, 1u, sm.index_offset, 0, 0);
                }
            }
            cmd->RSSetViewports(1, &vp);
            if (use_vm) {
                cmd->SetGraphicsRootConstantBufferView(0, fcb_alloc.gpu_va);
            }
        }

        // 7d-2. Translucent 1P Overlay Glass (Aircraft Cockpit Canopy + alpha_blend submeshes on 1P SkinnedMeshDraw) in [0..0.04] depth range
        {
            bool set_cp_glass_pso = false;
            const bool use_vm = (drew_1p_weapon || (has_skinned_1p_viewmodel && !hide_for_8x_scope_active)) && (vm_alloc.cpu_ptr != nullptr);
            for (const auto& dc : draw_calls) {
                if (!dc.is_1p_overlay || !dc.mesh || !dc.mesh->valid() || !dc.mesh->has_translucent) continue;
                bool bound_vb = false;
                for (const auto& sm : dc.mesh->submeshes) {
                    if (sm.index_count == 0u || sm.is_optic_glass || sm.is_decal_overlay) continue;
                    if (!sm.alpha_blend && !sm.is_rotor_blur && sm.material_class != MaterialClass::SightMark) continue;
                    const bool is_skinned = dc.mesh->has_skinning && dc.mesh->skin_vb.valid();
                    if (!set_cp_glass_pso) {
                        D3D12_VIEWPORT vp_1p = vp;
                        vp_1p.MinDepth = 0.0f;
                        vp_1p.MaxDepth = 0.04f;
                        cmd->RSSetViewports(1, &vp_1p);
                        if (use_vm) {
                            cmd->SetGraphicsRootConstantBufferView(0, vm_alloc.gpu_va);
                        }
                        set_cp_glass_pso = true;
                    }
                    cmd->SetPipelineState(is_skinned ? impl_->pso_translucent_skinned.Get() : impl_->pso_translucent_world.Get());
                    if (!bound_vb) {
                        D3D12_INDEX_BUFFER_VIEW ibv{ dc.mesh->ib.gpu_va, static_cast<UINT>(dc.mesh->ib.size_bytes), DXGI_FORMAT_R32_UINT };
                        cmd->IASetIndexBuffer(&ibv);
                        if (is_skinned) {
                            D3D12_VERTEX_BUFFER_VIEW vbvs[2] = {
                                { dc.mesh->vb.gpu_va, static_cast<UINT>(dc.mesh->vb.size_bytes), sizeof(MeshVertex) },
                                { dc.mesh->skin_vb.gpu_va, static_cast<UINT>(dc.mesh->skin_vb.size_bytes), sizeof(SkinVertexData) }
                            };
                            cmd->IASetVertexBuffers(0, 2, vbvs);
                        } else {
                            D3D12_VERTEX_BUFFER_VIEW vbv{ dc.mesh->vb.gpu_va, static_cast<UINT>(dc.mesh->vb.size_bytes), sizeof(MeshVertex) };
                            cmd->IASetVertexBuffers(0, 1, &vbv);
                        }
                        bound_vb = true;
                    }
                    DrawPushData push{};
                    push.p0 = impl_->obj_srv[bb_idx];
                    push.p1 = dc.base_obj;
                    push.p2 = sm.albedo_srv;
                    push.p3 = sm.detail_srv;
                    push.f0 = { sm.roughness, sm.metallic, 0.0f, std::bit_cast<float>(sm.detail_normal_srv) };
                    push.f1 = sm.base_color;
                    push.f2 = { std::bit_cast<float>(sm.specular_srv), std::bit_cast<float>(pack_mat_flags(sm)), sm.roughness_scale, sm.metallic_scale };
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &push, 0);
                    cmd->DrawIndexedInstanced(sm.index_count, dc.instance_count, sm.index_offset, 0, 0);
                }
            }
            if (set_cp_glass_pso) {
                cmd->RSSetViewports(1, &vp);
                if (use_vm) {
                    cmd->SetGraphicsRootConstantBufferView(0, fcb_alloc.gpu_va);
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // 8. Pass 5: Motion-Vector TAA + CAS + TC Split-Tone ACES + FLIR/TV CRT -> LDR
    // ------------------------------------------------------------------------
    impl_->ctx.Stage(cmd, "own glass");
    impl_->hdr_color.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->depth_tex.Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->taa_history[prev_ping].Transition(cmd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    impl_->taa_history[cur_ping].Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    impl_->ldr_output.Transition(cmd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    cmd->SetPipelineState(impl_->pso_taa_post.Get());
    cmd->Dispatch(gx, gy, 1);
    if (tc_look && frame.render_3d_world) {
        impl_->tc.RunPost(cmd, { &impl_->taa_history[cur_ping], &impl_->depth_tex, &impl_->gbuf_velocity, &impl_->ldr_output }, impl_->width, impl_->height);
    }

    impl_->ctx.Stage(cmd, "smoothing edges, post");
    // Copy LDR compute result into SwapChain BackBuffer
    ID3D12Resource* bb_res = impl_->ctx.BackBuffer(bb_idx);
    impl_->ldr_output.Transition(cmd, D3D12_RESOURCE_STATE_COPY_SOURCE);
    {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = bb_res;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }
    cmd->CopyResource(bb_res, impl_->ldr_output.resource.Get());
    {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = bb_res;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }

    // ------------------------------------------------------------------------
    // 9. Pass 6: Shared 2D TC2/TC HUD, Minimap, Flight HUD, Commo-Rose & Menus!
    // ------------------------------------------------------------------------
    impl_->ctx.Stage(cmd, "copy to the screen");
    impl_->hud_job.Finish();
    StageClock::Mark("waiting for the display");
    impl_->DrawHud(cmd, fc, bb_idx);
    impl_->ctx.Stage(cmd, "display");

    // Transition BackBuffer -> PRESENT and execute!
    {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = bb_res;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }

    impl_->ctx.ExecuteAndPresent(cmd, impl_->vsync);
    impl_->prev_view_proj = jittered_vp;
    impl_->prev_view_proj_unjittered = frame.camera_view_proj;
    impl_->prev_cam_to_world = cam_to_world;
    impl_->prev_jitter_uv = cur_jitter_uv;
    impl_->prev_camera_pos = frame.camera_pos;
    impl_->prev_camera_fwd = frame.camera_fwd;
    impl_->prev_weather = frame.weather;
    impl_->taa_reset_pending = false;
    cur_skin_stats.fp_weapon_world_resolved = fp_weapon_world;
    cur_skin_stats.has_fp_weapon_world_resolved = has_fp_weapon_world;
    impl_->skin_stats = std::move(cur_skin_stats);
    cur_perf.tlas_instances = rt_active ? impl_->rt_scene.ActiveInstanceCount() : 0u;
    cur_perf.cpu_render_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - cpu_render_start).count();
    cur_perf.gpu_ms = impl_->ctx.LastGpuMs();
    cur_perf.waited_ms = impl_->ctx.WaitedMs();
    if (tc_look) {
        cur_perf.exposure = impl_->tc.look.constants.on.z;
        cur_perf.mean_light = impl_->tc.look.MeasuredLuminance();
    }
    impl_->perf_stats = cur_perf;
    ++impl_->frame_counter;
}

SkinningRuntimeStats Dx12Renderer::GetSkinningRuntimeStats() const {
    if (!impl_) return {};
    SkinningRuntimeStats s = impl_->skin_stats;
    impl_->palette_facts.AddTo(s);
    return s;
}

RenderPerfStats Dx12Renderer::GetRenderPerfStats() const {
    return impl_ ? impl_->perf_stats : RenderPerfStats{};
}

float Dx12Renderer::MaterialsReady() const { return impl_ ? impl_->tc_graphs.Ready() : 1.0f; }

bool Dx12Renderer::ReadbackLastSkinnedVertices(uint32_t slot_index, std::vector<MeshVertex>& out_vertices) const {
    out_vertices.clear();
    if (!impl_ || !impl_->initialized) return false;
    impl_->ctx.WaitForGpu();
    DynamicBlasSlot* slot = impl_->rt_scene.GetDynamicSlotMutable(slot_index);
    if (!slot || !slot->skinned_vb.valid() || slot->vertex_count == 0u) return false;

    const uint64_t bytes = static_cast<uint64_t>(slot->vertex_count) * sizeof(MeshVertex);
    D3D12_HEAP_PROPERTIES rb_hp{};
    rb_hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> rb;
    if (FAILED(impl_->ctx.Device()->CreateCommittedResource(&rb_hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                            IID_PPV_ARGS(&rb)))) {
        return false;
    }

    auto* cmd = impl_->ctx.BeginImmediate();
    const D3D12_RESOURCE_STATES prev_state = slot->skinned_vb.state;
    slot->skinned_vb.Transition(cmd, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmd->CopyBufferRegion(rb.Get(), 0, slot->skinned_vb.resource.Get(), 0, bytes);
    slot->skinned_vb.Transition(cmd, prev_state);
    impl_->ctx.EndImmediateAndWait();

    void* mapped = nullptr;
    D3D12_RANGE range{ 0, static_cast<SIZE_T>(bytes) };
    if (FAILED(rb->Map(0, &range, &mapped)) || !mapped) return false;
    out_vertices.resize(slot->vertex_count);
    std::memcpy(out_vertices.data(), mapped, static_cast<size_t>(bytes));
    D3D12_RANGE empty_range{ 0, 0 };
    rb->Unmap(0, &empty_range);
    return true;
}

bool Dx12Renderer::CaptureScreenshotBmp(const std::string& path) {
    if (!impl_->initialized) return false;
    return CaptureResourceToImage(impl_->ctx, impl_->ctx.BackBuffer(impl_->last_presented_bb),
                                  D3D12_RESOURCE_STATE_PRESENT, impl_->width, impl_->height, path, false);
}

bool Dx12Renderer::CaptureScreenshotPng(const std::string& path) {
    if (!impl_->initialized) return false;
    return CaptureResourceToImage(impl_->ctx, impl_->ctx.BackBuffer(impl_->last_presented_bb),
                                  D3D12_RESOURCE_STATE_PRESENT, impl_->width, impl_->height, path, true);
}

void Dx12Renderer::Shutdown() {
    if (!impl_) return;
    HeldModelUploads::Get().Clear(impl_.get());
    if (impl_->initialized) {
        impl_->ctx.WaitForGpu();
        impl_->DrainRetiredBindlessDescriptors();
    }
    impl_->ReleaseLevelResources();
    impl_->ReleaseLevelHud();
    impl_->held_now.reset();
    impl_->DropUnusedHeldItems(true);
    impl_->tc.Shutdown();
    impl_->tc_fx.Shutdown();
    impl_->hud_font_tex.Release(impl_->descs);
    impl_->hud_ui_atlas_tex.Release(impl_->descs);
    impl_->ReleaseScreenTargets();

    for (uint32_t f = 0; f < kFrameCount; ++f) {
        if (impl_->obj_buf[f] && impl_->obj_cpu[f]) { impl_->obj_buf[f]->Unmap(0, nullptr); impl_->obj_cpu[f] = nullptr; }
        if (impl_->soldier_buf[f] && impl_->soldier_cpu[f]) { impl_->soldier_buf[f]->Unmap(0, nullptr); impl_->soldier_cpu[f] = nullptr; }
        if (impl_->prev_soldier_buf[f] && impl_->prev_soldier_cpu[f]) { impl_->prev_soldier_buf[f]->Unmap(0, nullptr); impl_->prev_soldier_cpu[f] = nullptr; }
        if (impl_->dust_buf[f] && impl_->dust_cpu[f]) { impl_->dust_buf[f]->Unmap(0, nullptr); impl_->dust_cpu[f] = nullptr; }
        if (impl_->bone_palette_buf[f] && impl_->bone_palette_cpu[f]) { impl_->bone_palette_buf[f]->Unmap(0, nullptr); impl_->bone_palette_cpu[f] = nullptr; }
        if (impl_->prev_bone_palette_buf[f] && impl_->prev_bone_palette_cpu[f]) { impl_->prev_bone_palette_buf[f]->Unmap(0, nullptr); impl_->prev_bone_palette_cpu[f] = nullptr; }
        if (impl_->soldier_skin_meta_buf[f] && impl_->soldier_skin_meta_cpu[f]) { impl_->soldier_skin_meta_buf[f]->Unmap(0, nullptr); impl_->soldier_skin_meta_cpu[f] = nullptr; }
        impl_->obj_buf[f].Reset();
        impl_->soldier_buf[f].Reset();
        impl_->prev_soldier_buf[f].Reset();
        impl_->dust_buf[f].Reset();
        impl_->bone_palette_buf[f].Reset();
        impl_->prev_bone_palette_buf[f].Reset();
        impl_->soldier_skin_meta_buf[f].Reset();
        if (impl_->obj_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->obj_srv[f]); impl_->obj_srv[f] = kInvalidDescriptor; }
        if (impl_->soldier_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->soldier_srv[f]); impl_->soldier_srv[f] = kInvalidDescriptor; }
        if (impl_->prev_soldier_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->prev_soldier_srv[f]); impl_->prev_soldier_srv[f] = kInvalidDescriptor; }
        if (impl_->dust_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->dust_srv[f]); impl_->dust_srv[f] = kInvalidDescriptor; }
        if (impl_->bone_palette_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->bone_palette_srv[f]); impl_->bone_palette_srv[f] = kInvalidDescriptor; }
        if (impl_->prev_bone_palette_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->prev_bone_palette_srv[f]); impl_->prev_bone_palette_srv[f] = kInvalidDescriptor; }
        if (impl_->soldier_skin_meta_srv[f] != kInvalidDescriptor) { impl_->descs.FreeBindless(impl_->soldier_skin_meta_srv[f]); impl_->soldier_skin_meta_srv[f] = kInvalidDescriptor; }
    }

    impl_->pso_terrain.Reset();
    impl_->pso_road.Reset();
    impl_->pso_undergrowth.Reset();
    impl_->pso_static_cull.Reset();
    impl_->pso_static_nocull.Reset();
    impl_->pso_static_skinned_cull.Reset();
    impl_->pso_static_skinned_nocull.Reset();
    for (auto& p : impl_->pso_gun) p.Reset();
    for (auto& p : impl_->pso_person) p.Reset();
    for (auto& p : impl_->pso_dressed) p.Reset();
    impl_->pso_mesh_decal_cull.Reset();
    impl_->pso_mesh_decal_nocull.Reset();
    impl_->pso_optic_glass.Reset();
    impl_->pso_optic_glass_skinned.Reset();
    impl_->pso_translucent_world.Reset();
    impl_->pso_translucent_skinned.Reset();
    impl_->pso_soldier.Reset();
    impl_->pso_soldier_skinned.Reset();
    impl_->pso_skin_mesh_cs.Reset();
    impl_->pso_water.Reset();
    impl_->pso_decal.Reset();
    impl_->pso_scorch.Reset();
    impl_->pso_particle.Reset();
    impl_->pso_tracer.Reset();
    impl_->pso_hud.Reset();
    impl_->pso_rt_shadows_gi.Reset();
    impl_->pso_rt_shadows_gi_pairs.Reset();
    impl_->pso_rt_denoise.Reset();
    impl_->pso_rt_reflections.Reset();
    impl_->pso_deferred_lighting.Reset();
    impl_->pso_taa_post.Reset();
    impl_->root_sig.Reset();

    impl_->hud_cpu.Shutdown();
    impl_->rt_scene.Shutdown();
    impl_->compiler.Shutdown();
    impl_->descs.Shutdown();
    impl_->ctx.Shutdown();
    impl_->initialized = false;
}

} // namespace turncoat::render
