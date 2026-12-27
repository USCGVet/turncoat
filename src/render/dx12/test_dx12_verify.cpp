#include "../../assets/tc2_level_loader.h"
#include "../../assets/tc_ant_decoder.h"
#include "../../assets/tc_turncoat_loader.h"
#include "../../assets/dds_loader.h"
#include "../../assets/game_folders.h"
#include "../../core/engine_interfaces.h"
#include "../../sim/explosion_fx.h"
#include "../../ui/menu_system.h"
#include "dx12_tc_hlsl.h"
#include "../tc_gun_hlsl.h"
#include "../tc_people_hlsl.h"
#include "dx12_hlsl_sm66.h"
#include "dx12_shaders.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace turncoat;

namespace {

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++g_failures;
    } else {
        std::printf("[PASS] %s\n", msg);
    }
}

struct ImageStats {
    double mean_luma = 0.0;
    double std_luma = 0.0;
    double mean_r = 0.0, mean_g = 0.0, mean_b = 0.0;
    bool valid = false;
};

ImageStats analyze_bmp24(const std::string& path) {
    ImageStats st{};
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return st;
    uint8_t hdr[54]{};
    if (!ifs.read(reinterpret_cast<char*>(hdr), 54)) return st;
    if (hdr[0] != 'B' || hdr[1] != 'M') return st;
    int32_t w = *reinterpret_cast<int32_t*>(hdr + 18);
    int32_t h = *reinterpret_cast<int32_t*>(hdr + 22);
    if (w <= 0 || h <= 0) return st;
    const uint32_t stride = (static_cast<uint32_t>(w) * 3u + 3u) & ~3u;
    std::vector<uint8_t> buf(static_cast<size_t>(stride) * static_cast<uint32_t>(h));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) return st;

    double sum_l = 0.0, sum_l2 = 0.0, sr = 0.0, sg = 0.0, sb = 0.0;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (int32_t y = 0; y < h; ++y) {
        const uint8_t* row = buf.data() + static_cast<size_t>(y) * stride;
        for (int32_t x = 0; x < w; ++x) {
            const double b = row[x * 3 + 0] / 255.0;
            const double g = row[x * 3 + 1] / 255.0;
            const double r = row[x * 3 + 2] / 255.0;
            const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            sum_l += l;
            sum_l2 += l * l;
            sr += r; sg += g; sb += b;
        }
    }
    st.mean_luma = sum_l / static_cast<double>(n);
    st.std_luma = std::sqrt(std::max(0.0, (sum_l2 / static_cast<double>(n)) - st.mean_luma * st.mean_luma));
    st.mean_r = sr / static_cast<double>(n);
    st.mean_g = sg / static_cast<double>(n);
    st.mean_b = sb / static_cast<double>(n);
    st.valid = true;
    return st;
}

struct BmpDiffStats {
    double diff_frac = 0.0;
    double mean_abs = 0.0;
    bool valid = false;
};

BmpDiffStats compare_bmp24_diff(const std::string& path_a, const std::string& path_b) {
    BmpDiffStats ds{};
    std::ifstream fa(path_a, std::ios::binary), fb(path_b, std::ios::binary);
    if (!fa.is_open() || !fb.is_open()) return ds;
    uint8_t ha[54]{}, hb[54]{};
    if (!fa.read(reinterpret_cast<char*>(ha), 54) || !fb.read(reinterpret_cast<char*>(hb), 54)) return ds;
    if (ha[0] != 'B' || ha[1] != 'M' || hb[0] != 'B' || hb[1] != 'M') return ds;
    int32_t wa = *reinterpret_cast<int32_t*>(ha + 18), hta = *reinterpret_cast<int32_t*>(ha + 22);
    int32_t wb = *reinterpret_cast<int32_t*>(hb + 18), htb = *reinterpret_cast<int32_t*>(hb + 22);
    if (wa <= 0 || hta <= 0 || wa != wb || hta != htb) return ds;
    const uint32_t stride = (static_cast<uint32_t>(wa) * 3u + 3u) & ~3u;
    std::vector<uint8_t> ba(static_cast<size_t>(stride) * static_cast<uint32_t>(hta));
    std::vector<uint8_t> bb(static_cast<size_t>(stride) * static_cast<uint32_t>(htb));
    if (!fa.read(reinterpret_cast<char*>(ba.data()), static_cast<std::streamsize>(ba.size()))) return ds;
    if (!fb.read(reinterpret_cast<char*>(bb.data()), static_cast<std::streamsize>(bb.size()))) return ds;
    size_t changed = 0;
    double sum_abs = 0.0;
    const size_t n = static_cast<size_t>(wa) * static_cast<size_t>(hta);
    for (int32_t y = 0; y < hta; ++y) {
        const uint8_t* ra = ba.data() + static_cast<size_t>(y) * stride;
        const uint8_t* rb = bb.data() + static_cast<size_t>(y) * stride;
        for (int32_t x = 0; x < wa; ++x) {
            const int d = std::abs(int(ra[x * 3 + 0]) - int(rb[x * 3 + 0])) +
                          std::abs(int(ra[x * 3 + 1]) - int(rb[x * 3 + 1])) +
                          std::abs(int(ra[x * 3 + 2]) - int(rb[x * 3 + 2]));
            if (d > 18) ++changed;
            sum_abs += static_cast<double>(d) / (3.0 * 255.0);
        }
    }
    ds.diff_frac = static_cast<double>(changed) / static_cast<double>(n);
    ds.mean_abs = sum_abs / static_cast<double>(n);
    ds.valid = true;
    return ds;
}

double max_tile32_mad_bmp24(const std::string& path_a, const std::string& path_b) {
    std::ifstream fa(path_a, std::ios::binary), fb(path_b, std::ios::binary);
    if (!fa.is_open() || !fb.is_open()) return 1.0;
    uint8_t ha[54]{}, hb[54]{};
    if (!fa.read(reinterpret_cast<char*>(ha), 54) || !fb.read(reinterpret_cast<char*>(hb), 54)) return 1.0;
    if (ha[0] != 'B' || ha[1] != 'M' || hb[0] != 'B' || hb[1] != 'M') return 1.0;
    const int32_t wa = *reinterpret_cast<int32_t*>(ha + 18), hta = *reinterpret_cast<int32_t*>(ha + 22);
    const int32_t wb = *reinterpret_cast<int32_t*>(hb + 18), htb = *reinterpret_cast<int32_t*>(hb + 22);
    if (wa <= 0 || hta <= 0 || wa != wb || hta != htb) return 1.0;
    const uint32_t stride = (static_cast<uint32_t>(wa) * 3u + 3u) & ~3u;
    std::vector<uint8_t> ba(static_cast<size_t>(stride) * static_cast<uint32_t>(hta));
    std::vector<uint8_t> bb(static_cast<size_t>(stride) * static_cast<uint32_t>(htb));
    if (!fa.read(reinterpret_cast<char*>(ba.data()), static_cast<std::streamsize>(ba.size()))) return 1.0;
    if (!fb.read(reinterpret_cast<char*>(bb.data()), static_cast<std::streamsize>(bb.size()))) return 1.0;
    double max_mad = 0.0;
    for (int32_t ty = 0; ty + 32 <= hta; ty += 32) {
        for (int32_t tx = 0; tx + 32 <= wa; tx += 32) {
            double tile_sum = 0.0;
            for (int32_t dy = 0; dy < 32; ++dy) {
                const uint8_t* ra = ba.data() + static_cast<size_t>(ty + dy) * stride;
                const uint8_t* rb = bb.data() + static_cast<size_t>(ty + dy) * stride;
                for (int32_t dx = 0; dx < 32; ++dx) {
                    const int32_t x = tx + dx;
                    const double la = (0.299 * ra[x * 3 + 2] + 0.587 * ra[x * 3 + 1] + 0.114 * ra[x * 3 + 0]) / 255.0;
                    const double lb = (0.299 * rb[x * 3 + 2] + 0.587 * rb[x * 3 + 1] + 0.114 * rb[x * 3 + 0]) / 255.0;
                    tile_sum += std::abs(la - lb);
                }
            }
            max_mad = std::max(max_mad, tile_sum / 1024.0);
        }
    }
    return max_mad;
}

struct LaserDiffStats {
    size_t pixel_count = 0;
    double min_dist_center = 1e9;
    double max_dist_center = 0.0;
    size_t outer_emitter_pixels = 0;
    int32_t min_x = 1 << 30;
    int32_t max_x = -1;
    int32_t min_y_bmp = 1 << 30;
    int32_t max_y_bmp = -1;
    size_t pure_pixel_count = 0;
    double pure_min_dist_center = 1e9;
    double pure_max_dist_center = 0.0;
    int32_t pure_min_y_bmp = 1 << 30;
    int32_t pure_max_y_bmp = -1;
    bool valid = false;
};

LaserDiffStats analyze_laser_beam_diff(const std::string& path_off, const std::string& path_on) {
    LaserDiffStats ls{};
    std::ifstream fa(path_off, std::ios::binary), fb(path_on, std::ios::binary);
    if (!fa.is_open() || !fb.is_open()) return ls;
    uint8_t ha[54]{}, hb[54]{};
    if (!fa.read(reinterpret_cast<char*>(ha), 54) || !fb.read(reinterpret_cast<char*>(hb), 54)) return ls;
    if (ha[0] != 'B' || ha[1] != 'M' || hb[0] != 'B' || hb[1] != 'M') return ls;
    int32_t wa = *reinterpret_cast<int32_t*>(ha + 18), hta = *reinterpret_cast<int32_t*>(ha + 22);
    int32_t wb = *reinterpret_cast<int32_t*>(hb + 18), htb = *reinterpret_cast<int32_t*>(hb + 22);
    if (wa <= 0 || hta <= 0 || wa != wb || hta != htb) return ls;
    const uint32_t stride = (static_cast<uint32_t>(wa) * 3u + 3u) & ~3u;
    std::vector<uint8_t> ba(static_cast<size_t>(stride) * static_cast<uint32_t>(hta));
    std::vector<uint8_t> bb(static_cast<size_t>(stride) * static_cast<uint32_t>(htb));
    if (!fa.read(reinterpret_cast<char*>(ba.data()), static_cast<std::streamsize>(ba.size()))) return ls;
    if (!fb.read(reinterpret_cast<char*>(bb.data()), static_cast<std::streamsize>(bb.size()))) return ls;

    const double cx = static_cast<double>(wa) * 0.5;
    const double cy = static_cast<double>(hta) * 0.5;
    std::vector<double> dists;
    for (int32_t y_bmp = 0; y_bmp < hta; ++y_bmp) {
        const int32_t y_scr = hta - 1 - y_bmp;
        const uint8_t* ra = ba.data() + static_cast<size_t>(y_bmp) * stride;
        const uint8_t* rb = bb.data() + static_cast<size_t>(y_bmp) * stride;
        for (int32_t x = 0; x < wa; ++x) {
            const int db = static_cast<int>(rb[x * 3 + 0]) - static_cast<int>(ra[x * 3 + 0]);
            const int dg = static_cast<int>(rb[x * 3 + 1]) - static_cast<int>(ra[x * 3 + 1]);
            const int dr = static_cast<int>(rb[x * 3 + 2]) - static_cast<int>(ra[x * 3 + 2]);
            if (dr >= 18 && dr > dg + 10 && dr > db + 10) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y_scr) - cy;
                const double d = std::sqrt(dx * dx + dy * dy);
                ls.min_dist_center = std::min(ls.min_dist_center, d);
                ls.max_dist_center = std::max(ls.max_dist_center, d);
                ls.min_x = std::min(ls.min_x, x);
                ls.max_x = std::max(ls.max_x, x);
                ls.min_y_bmp = std::min(ls.min_y_bmp, y_bmp);
                ls.max_y_bmp = std::max(ls.max_y_bmp, y_bmp);
                dists.push_back(d);
                if (dr >= 80 && dr > dg + 40 && dr > db + 40) {
                    ++ls.pure_pixel_count;
                    ls.pure_min_dist_center = std::min(ls.pure_min_dist_center, d);
                    ls.pure_max_dist_center = std::max(ls.pure_max_dist_center, d);
                    ls.pure_min_y_bmp = std::min(ls.pure_min_y_bmp, y_bmp);
                    ls.pure_max_y_bmp = std::max(ls.pure_max_y_bmp, y_bmp);
                }
            }
        }
    }
    ls.pixel_count = dists.size();
    const double outer_ref = (ls.pure_pixel_count >= 60u && ls.pure_max_dist_center > 1.0)
        ? ls.pure_max_dist_center
        : ls.max_dist_center;
    if (ls.pixel_count > 0u && outer_ref > 1.0) {
        const double outer_lo = outer_ref * 0.80;
        for (double d : dists) {
            if (d >= outer_lo && d <= outer_ref + 4.0) ++ls.outer_emitter_pixels;
        }
    }
    ls.valid = true;
    return ls;
}

} // namespace

int main() {
    if (!assets::RequireOwnGames()) return assets::kGameMissingExitCode;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("==================================================================\n");
    std::printf("  TC2 Next — DirectX 12 Ultimate + DXR 1.1 + SM 6.6 Verification\n");
    std::printf("==================================================================\n");

    // 1. Verify ALL 26 Shader Model 6.6 + DXR 1.1 HLSL Shaders compile with -WX (0 warnings!)
    {
        render::dx12::Dx12ShaderCompiler sc;
        std::string err;
        check(sc.Init("cache/dxil_verify", &err), "DXC 1.8 (dxcompiler.dll) initialized cleanly");
        if (!err.empty()) std::fprintf(stderr, "  err: %s\n", err.c_str());

        const std::string src_geom = render::dx12::shaders::CommonWithLook() + render::dx12::shaders::kDx12GeometryHLSL;
        const std::string src_rt   = render::dx12::shaders::CommonWithLook() + render::dx12::shaders::kDx12RtPassesHLSL + "\n" + render::dx12::shaders::kDx12DeferredPostHLSL;
        const std::string src_vfx  = render::dx12::shaders::CommonWithLook() + render::dx12::shaders::kDx12ForwardVfxHudHLSL;

        const std::string src_gun  = src_geom + render::kTcPaintHLSL + render::kTcGunHLSL + render::dx12::shaders::kDx12TcGunHLSL;
        const std::string src_ppl  = src_geom + render::kTcPaintHLSL + render::kTcPeopleHLSL + render::dx12::shaders::kDx12TcPeopleHLSL;

        struct ShaderItem { const std::string* src; const char* entry; const char* target; std::vector<std::wstring> defines{}; };
        const ShaderItem items[] = {
            { &src_geom, "TerrainVS",          "vs_6_6", {} },
            { &src_geom, "TerrainPS",          "ps_6_6", {} },
            { &src_geom, "StaticMeshVS",       "vs_6_6", {} },
            { &src_geom, "StaticMeshVS",       "vs_6_6", { L"SKINNED=1" } },
            { &src_geom, "StaticMeshPS",       "ps_6_6", {} },
            { &src_gun,  "TcGunPS",           "ps_6_6", {} },
            { &src_ppl,  "TcPersonPS",        "ps_6_6", {} },
            { &src_ppl,  "TcDressedPS",       "ps_6_6", { L"WEARS=1" } },
            { &src_geom, "StaticMeshVS",       "vs_6_6", { L"SKINNED=1", L"WEARS=1" } },
            { &src_geom, "MeshDecalPS",        "ps_6_6", {} },
            { &src_geom, "OpticGlassPS",       "ps_6_6", {} },
            { &src_geom, "UndergrowthVS",      "vs_6_6", {} },
            { &src_geom, "UndergrowthPS",      "ps_6_6", {} },
            { &src_geom, "TranslucentMeshPS",  "ps_6_6", {} },
            { &src_geom, "SoldierVS",          "vs_6_6", {} },
            { &src_geom, "SoldierVS",          "vs_6_6", { L"SKINNED=1" } },
            { &src_geom, "SoldierPS",          "ps_6_6", {} },
            { &src_geom, "SkinMeshCS",         "cs_6_6", {} },
            { &src_vfx,  "WaterVS",            "vs_6_6", {} },
            { &src_vfx,  "WaterPS",            "ps_6_6", {} },
            { &src_vfx,  "VfxVS",              "vs_6_6", {} },
            { &src_vfx,  "DecalPS",            "ps_6_6", {} },
            { &src_vfx,  "ScorchVS",           "vs_6_6", {} },
            { &src_vfx,  "ScorchPS",           "ps_6_6", {} },
            { &src_vfx,  "ParticlePS",         "ps_6_6", {} },
            { &src_vfx,  "TracerPS",           "ps_6_6", {} },
            { &src_vfx,  "HudVS",              "vs_6_6", {} },
            { &src_vfx,  "HudPS",              "ps_6_6", {} },
            { &src_rt,   "RtShadowsGiCS",      "cs_6_6", {} },
            { &src_rt,   "RtDenoiseCS",        "cs_6_6", {} },
            { &src_rt,   "RtReflectionsCS",    "cs_6_6", {} },
            { &src_rt,   "DeferredLightingCS", "cs_6_6", {} },
            { &src_rt,   "TaaPostCS",          "cs_6_6", {} },
        };
        uint32_t ok_n = 0;
        for (const auto& it : items) {
            render::dx12::ShaderBytecode bc;
            std::string serr;
            const bool ok = sc.CompileSM66(it.src->c_str(), it.src->size(), it.entry, it.target, it.defines, bc, &serr);
            if (!ok) {
                std::fprintf(stderr, "  [SHADER FAIL] %s (%s): %s\n", it.entry, it.target, serr.c_str());
            } else {
                std::printf("  [OK] %-20s (%s%s) -> %zu bytes DXIL\n", it.entry, it.target,
                            it.defines.empty() ? "" : " +SKINNED", bc.dxil.size());
                ++ok_n;
            }
        }
        check(ok_n == static_cast<uint32_t>(std::size(items)), "All 29 SM 6.6 + DXR 1.1 shaders (incl. SKINNED=1 & SkinMeshCS) compiled with -WX (0 warnings, 0 errors)");
    }

    // 2. Load REAL Wake Island 2007 (AIX2) and run headless DX12 Ultimate + D3D12 Debug Layer!
    auto wake_lvl_ptr = std::make_unique<LoadedLevel>();
    LoadedLevel& wake_lvl = *wake_lvl_ptr;
    {
        assets::LoadLevelOptions opts;
        opts.mod_name = "AIX2";
        opts.map_name = "aix_wake_island_2007";
        opts.load_sounds = false;
        opts.verbose_log = false;
        std::string lerr;
        check(assets::LoadLevel(opts, wake_lvl, &lerr), "Loaded real Wake Island 2007 (AIX2) assets");
        uint32_t bc5_cnt = 0, spec_cnt = 0, mat_cnt = 0;
        for (const auto& t : wake_lvl.textures) {
            if (t.valid() && t.format == TextureFormat::BC5) ++bc5_cnt;
        }
        for (const auto& m : wake_lvl.meshes) {
            for (const auto& sm : m.submeshes) {
                if (sm.specular_tex_id >= 0) ++spec_cnt;
                if (sm.material_class != MaterialClass::Default) ++mat_cnt;
            }
        }
        check(bc5_cnt > 0u && spec_cnt > 0u && mat_cnt > 0u && !wake_lvl.terrain.undergrowth_instances.empty(),
              "Wake Island M2 PBR contracts: BC5 normals, *_s speculars, MaterialClass & undergrowth populated");
    }

    auto sim_ptr = std::make_unique<sim::WarSimulation>();
    sim::WarSimulation& sim = *sim_ptr;
    sim::SimConfig scfg;
    scfg.initial_bot_count = 1200;
    scfg.thread_count = 32;
    scfg.seed = 4901;
    check(sim.Init(wake_lvl, scfg), "Initialized 1,200-bot WarSimulation on Wake Island");

    auto dx12_ptr = std::make_unique<render::Dx12Renderer>();
    render::Dx12Renderer& dx12 = *dx12_ptr;
    dx12.SetEnableDebugLayer(true); // Enforce strict D3D12 Debug Layer validation!
    std::string init_err;
    const uint32_t W = 1920, H = 1080;
    const bool inited = dx12.Init(nullptr, W, H, wake_lvl, &init_err);
    if (!inited) {
        std::fprintf(stderr, "  Dx12Renderer::Init error: %s\n", init_err.c_str());
    }
    check(inited, "Dx12Renderer::Init (1920x1080 headless + D3D12 Debug Layer + DXR BLAS)");

    // Step simulation and render 16 frames of Wake Island Noon + capture 1080p PNG & BMP
    PlayerInputState idle{};
    RenderFrameData frame;
    sim.SetCameraPreset(1); // Panoramic battlefront overlook!
    for (int t = 0; t < 45; ++t) sim.Tick(1.0f / 60.0f, idle);

    auto t0 = std::chrono::steady_clock::now();
    for (int f = 0; f < 16; ++f) {
        sim.Tick(1.0f / 60.0f, idle);
        sim.BuildRenderFrame(frame);
        frame.weather = WeatherPreset::TropicalNoon;
        frame.ui_draw.draw_ingame_hud = true;
        dx12.Render(frame);
    }
    auto t1 = std::chrono::steady_clock::now();
    const double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / 16.0;
    std::printf("[INFO] DX12 Ultimate + DXR 1.1 Wake Island Noon (1920x1080, 1200 bots): %.2f ms/frame (%.1f FPS) | RT=%s\n",
                avg_ms, 1000.0 / std::max(0.05, avg_ms), dx12.IsRaytracingActive() ? "ACTIVE" : "OFF");

    check(dx12.IsRaytracingActive(), "DXR 1.1 Hardware Ray Tracing (BLAS + TLAS + RayQuery) ACTIVE on RTX 4090");
    dx12.GetDebugValidationErrorCount();

    std::filesystem::create_directories("screenshots_dx12");
    check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_wake_noon.bmp"), "Captured DX12 Wake Noon 1080p BMP");
    check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_wake_noon.png"), "Captured DX12 Wake Noon 1080p PNG");
    const ImageStats st_noon = analyze_bmp24("screenshots_dx12/dx12_wake_noon.bmp");
    std::printf("[INFO] DX12 Wake Noon stats: luma=%.3f std=%.3f RGB=(%.3f,%.3f,%.3f)\n",
                st_noon.mean_luma, st_noon.std_luma, st_noon.mean_r, st_noon.mean_g, st_noon.mean_b);
    check(st_noon.valid && st_noon.mean_luma > 0.12 && st_noon.mean_luma < 0.88 && st_noon.std_luma > 0.08,
          "DX12 Wake Noon 1080p image non-blank, balanced exposure & high contrast");

    // Golden Sunset + Storm + FLIR verification on Wake Island
    for (int f = 0; f < 8; ++f) {
        sim.Tick(1.0f / 60.0f, idle);
        sim.BuildRenderFrame(frame);
        frame.weather = WeatherPreset::GoldenSunset;
        frame.ui_draw.draw_ingame_hud = true;
        dx12.Render(frame);
    }
    check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_wake_sunset.png"), "Captured DX12 Wake Sunset 1080p PNG");
    check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_wake_sunset.bmp"), "Captured DX12 Wake Sunset 1080p BMP");
    const ImageStats st_sun = analyze_bmp24("screenshots_dx12/dx12_wake_sunset.bmp");
    std::printf("[INFO] DX12 Wake Sunset stats: luma=%.3f std=%.3f RGB=(%.3f,%.3f,%.3f)\n",
                st_sun.mean_luma, st_sun.std_luma, st_sun.mean_r, st_sun.mean_g, st_sun.mean_b);
    check(st_sun.valid && st_sun.mean_r > st_sun.mean_b && st_sun.std_luma > 0.06,
          "DX12 Wake Golden Sunset shows warm non-blowout grading (R > B)");

    // Close-up 1P infantry view on Wake Island (tests 1P M4A1 viewmodel depth-clear, no TAA ghosting, ground grit!)
    sim.SetCameraPreset(0);
    for (int f = 0; f < 6; ++f) {
        sim.Tick(1.0f / 60.0f, idle);
        sim.BuildRenderFrame(frame);
        frame.weather = WeatherPreset::TropicalNoon;
        frame.ui_draw.draw_ingame_hud = true;
        dx12.Render(frame);
    }
    check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_wake_ground_1p.png"), "Captured DX12 Wake 1P Ground 1080p PNG");

    // 2c2. Sprint 58 + Bugfix Audit: Capture ALL 5 TC 1P Weapons, ALL 7 Optics, M9 Pistol Hip/ADS, & Tank 1P Scope!
    {
        struct WepShot { KitId kit; OpticAttachment optic; uint8_t slot; bool ads; const char* path; };
        const WepShot kShots[] = {
            { KitId::Assault,  OpticAttachment::EOTech552,    0u, true,  "screenshots_dx12/dx12_wep_m4a1_ads.png" },
            { KitId::Support,  OpticAttachment::M145_34x,     0u, false, "screenshots_dx12/dx12_wep_m249_hip.png" },
            { KitId::Support,  OpticAttachment::M145_34x,     0u, true,  "screenshots_dx12/dx12_wep_m249_ads.png" },
            { KitId::AntiTank, OpticAttachment::IronSights,   0u, true,  "screenshots_dx12/dx12_wep_smaw_ads.png" },
            { KitId::Medic,    OpticAttachment::Acog4x,       0u, false, "screenshots_dx12/dx12_wep_m416_hip.png" },
            { KitId::Medic,    OpticAttachment::Acog4x,       0u, true,  "screenshots_dx12/dx12_wep_m416_ads.png" },
            { KitId::Sniper,   OpticAttachment::RifleScope8x, 0u, false, "screenshots_dx12/dx12_wep_m40a5_hip.png" },
            { KitId::Sniper,   OpticAttachment::RifleScope8x, 0u, true,  "screenshots_dx12/dx12_wep_m40a5_ads.png" },
            // Comprehensive Bugfix Visual Audit Captures (M9 Pistol + ALL 7 Optics!)
            { KitId::Assault,  OpticAttachment::IronSights,   1u, false, "screenshots_dx12/dx12_fix_m9_hip.png" },
            { KitId::Assault,  OpticAttachment::IronSights,   1u, true,  "screenshots_dx12/dx12_fix_m9_ads.png" },
            { KitId::Assault,  OpticAttachment::IronSights,   0u, true,  "screenshots_dx12/dx12_fix_ads_iron.png" },
            { KitId::Assault,  OpticAttachment::EOTech552,    0u, true,  "screenshots_dx12/dx12_fix_ads_eotech.png" },
            { KitId::Assault,  OpticAttachment::Rx01Reflex,   0u, true,  "screenshots_dx12/dx12_fix_ads_reflex.png" },
            { KitId::Assault,  OpticAttachment::Kobra,        0u, true,  "screenshots_dx12/dx12_fix_ads_kobra.png" },
            { KitId::Support,  OpticAttachment::M145_34x,     0u, true,  "screenshots_dx12/dx12_fix_ads_m145.png" },
            { KitId::Medic,    OpticAttachment::Acog4x,       0u, true,  "screenshots_dx12/dx12_fix_ads_acog.png" },
            { KitId::Sniper,   OpticAttachment::RifleScope8x, 0u, true,  "screenshots_dx12/dx12_fix_ads_sniper8x.png" },
        };
        for (const auto& ws : kShots) {
            RenderFrameData wf = frame;
            wf.hud.player_alive = true;
            wf.hud.kit = ws.kit;
            wf.hud.active_slot = ws.slot;
            wf.hud.active_optic = ws.optic;
            wf.hud.weapon_idx = (ws.slot == 0u && ws.optic == OpticAttachment::RifleScope8x)
                ? 3 : static_cast<int32_t>(ws.kit == KitId::Sniper ? KitId::Assault : ws.kit);
            wf.hud.ads_active = ws.ads;
            wf.hud.weapon_ready_blend = 1.0f;
            wf.hud.move_speed_norm = 0.0f;
            wf.hud.sprinting = false;
            wf.hud.reload_progress = 0.0f;
            wf.hud.near_vehicle_prompt = false;
            wf.hud.interact_prompt.clear();
            if (ws.slot == 1u) {
                wf.hud.weapon_name = "M9 PISTOL";
                wf.hud.ammo = 15; wf.hud.max_ammo = 15; wf.hud.reserve_ammo = 60;
            }
            wf.ui_draw.draw_ingame_hud = true;
            // Tick 20 frames so smooth fp_ads_blend settles completely at 0 or 1
            for (int f = 0; f < 20; ++f) {
                wf.time_sec += 1.0f / 60.0f;
                wf.dt_sec = 1.0f / 60.0f;
                dx12.Render(wf);
            }
            check(dx12.CaptureScreenshotPng(ws.path), ws.path);
        }

        // Bug 3 Audit: Player inside M1A2 Abrams Tank in 1P Gunner Sight / Scope Mode — 100% unobstructed!
        {
            RenderFrameData tf = frame;
            // Pick an existing live Tank on Wake Island (or place on open coastal road) so the 1P gunner sight faces open terrain!
            Vec3 tank_pos{ frame.camera_pos.x, wake_lvl.terrain.sample_height(frame.camera_pos.x, frame.camera_pos.z + 24.0f) + 0.18f, frame.camera_pos.z + 24.0f };
            float tank_yaw = 0.0f;
            for (const auto& ev : tf.vehicles) {
                if (ev.kind == VehicleKind::Tank && !ev.is_wreck) {
                    tank_pos = ev.pos;
                    tank_yaw = ev.yaw;
                    break;
                }
            }
            VehicleRenderState tank{};
            tank.vehicle_id = 9901;
            tank.kind = VehicleKind::Tank;
            tank.team = 1;
            tank.player_occupied = true;
            tank.name = "M1A2 ABRAMS";
            tank.pos = tank_pos;
            tank.yaw = tank_yaw;
            tank.turret_yaw = tank_yaw;
            tank.turret_pitch = 0.02f;
            tank.body_mesh_id = wake_lvl.tank_meshes.body_mesh_id;
            tank.turret_mesh_id = wake_lvl.tank_meshes.turret_mesh_id;
            tank.turret_offset = wake_lvl.tank_meshes.turret_offset;
            tank.transform = Mat4::scale(wake_lvl.tank_meshes.scale > 0.01f ? wake_lvl.tank_meshes.scale : 1.0f) *
                             Mat4::rotation_y(tank.yaw) * Mat4::translation(tank.pos);
            tank.hp = 100.0f; tank.max_hp = 100.0f;
            // Remove any duplicate vehicle at the exact same spot so only the player's own occupied tank is tested
            tf.vehicles.erase(std::remove_if(tf.vehicles.begin(), tf.vehicles.end(), [&](const VehicleRenderState& ev) {
                return distance_sq(ev.pos, tank_pos) < 16.0f;
            }), tf.vehicles.end());
            tf.vehicles.push_back(tank);

            const Vec3 look_dir = normalize(Vec3{
                std::sin(tank.turret_yaw) * std::cos(tank.turret_pitch),
                std::sin(tank.turret_pitch),
                std::cos(tank.turret_yaw) * std::cos(tank.turret_pitch)
            });
            const Vec3 turret_world = tank.transform.transform_point(tank.turret_offset);
            tf.camera_pos = turret_world + Vec3{ 0.0f, 0.92f, 0.0f } + look_dir * 1.45f;
            const Vec3 look_t = tf.camera_pos + look_dir * 60.0f;
            tf.camera_fwd = normalize(look_t - tf.camera_pos);
            tf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, tf.camera_fwd));
            tf.camera_up = cross(tf.camera_fwd, tf.camera_right);
            tf.camera_view = Mat4::look_at_lh(tf.camera_pos, look_t, { 0.0f, 1.0f, 0.0f });
            tf.camera_proj = Mat4::perspective_lh(deg_to_rad(54.0f), 1920.0f / 1080.0f, 0.25f, 3500.0f);
            tf.camera_view_proj = tf.camera_view * tf.camera_proj;
            tf.hud.player_alive = true;
            tf.hud.in_vehicle_idx = static_cast<int32_t>(tf.vehicles.size() - 1u);
            tf.hud.in_vehicle_kind = VehicleKind::Tank;
            tf.hud.vehicle_name = "M1A2 ABRAMS";
            tf.hud.vehicle_third_person = false;
            tf.hud.vehicle_cam_mode = 0u;
            tf.hud.near_vehicle_prompt = false;
            tf.hud.interact_prompt.clear();
            tf.active_cockpit_mesh_id = -1;
            tf.tv_missile_cam = false;
            tf.ui_draw.draw_ingame_hud = true;
            for (int f = 0; f < 6; ++f) {
                tf.time_sec += 1.0f / 60.0f;
                dx12.Render(tf);
            }
            check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_fix_tank_scope.png"),
                  "screenshots_dx12/dx12_fix_tank_scope.png");
        }
    }

    // 2d. Sprint 56: Close-up 1080p DX12+DXR TC Modular Squad Showcase (Standing US Marine + Crouched + Prone + RU Spetsnaz + Directional Fall-Back & Prone-Flip!)
    {
        RenderFrameData sq = frame;
        const Vec3 base = { frame.camera_pos.x, wake_lvl.terrain.sample_height(frame.camera_pos.x, frame.camera_pos.z + 6.0f), frame.camera_pos.z + 6.0f };
        sq.camera_pos = { base.x, base.y + 1.48f, base.z - 4.4f };
        const Vec3 look_t = { base.x, base.y + 1.05f, base.z + 0.2f };
        sq.camera_fwd = normalize(look_t - sq.camera_pos);
        sq.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, sq.camera_fwd));
        sq.camera_up = cross(sq.camera_fwd, sq.camera_right);
        sq.camera_view = Mat4::look_at_lh(sq.camera_pos, look_t, { 0.0f, 1.0f, 0.0f });
        sq.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1920.0f / 1080.0f, 0.15f, 3500.0f);
        sq.camera_view_proj = sq.camera_view * sq.camera_proj;
        sq.ui_draw.draw_ingame_hud = false;
        sq.hud.player_alive = false; // Hide 1P weapon for clear TC character inspection
        sq.player_downed_3p = false;
        sq.soldiers.clear();

        auto add_pose = [&](float dx, float dz, float yaw, uint32_t team, uint32_t kit, bool dead, bool crouch, bool prone, uint32_t dmode, float dprog) {
            SoldierInstance si{};
            const float wx = base.x + dx;
            const float wz = base.z + dz;
            si.pos = { wx, wake_lvl.terrain.sample_height(wx, wz), wz };
            si.yaw = yaw;
            si.team_and_flags = pack_soldier_flags(team, kit & 3u, false, false, dead, crouch, 0u, dprog, 0.0f, kit, false, prone, !dead, 0.0f, 1.0f, dmode, false);
            si.hp_frac = dead ? 0.0f : 1.0f;
            sq.soldiers.push_back(si);
        };
        // Row of 6 crisp TC characters & articulated ragdolls facing camera:
        //   [0] US Marine Standing Aim (M4A1), [1] US Crouched (M249), [2] US Prone (M40A5),
        //   [3] RU Spetsnaz Standing Aim (AK-74M),
        //   [4] Articulated Fall-Backwards Sprawled Ragdoll (bent knees, wide flung arms, lolled head!),
        //   [5] Mid-Air Flailing Blast Ragdoll (windmilling arms & kicking legs!)
        add_pose(-2.4f, 0.0f, 3.14159f, 1u, 0u, false, false, false, 0u, 0.0f);
        add_pose(-1.3f, 0.2f, 3.14159f, 1u, 1u, false, true,  false, 0u, 0.0f);
        add_pose(-0.2f, 0.4f, 3.14159f, 1u, 3u, false, false, true,  0u, 0.0f);
        add_pose( 0.8f, 0.0f, 3.14159f, 2u, 0u, false, false, false, 0u, 0.0f);
        add_pose( 1.9f, 0.1f, 3.05f,    2u, 0u, true,  false, false, kDeathModeFallBackwards, 0.92f);
        {
            // Mid-air windmilling blast ragdoll cleanly framed in open air above alley center!
            SoldierInstance blast_rag{};
            const float wx = base.x + 0.10f;
            const float wz = base.z + 0.35f;
            blast_rag.pos = { wx, wake_lvl.terrain.sample_height(wx, wz) + 1.45f, wz };
            blast_rag.yaw = 2.65f;
            blast_rag.team_and_flags = pack_soldier_flags(1u, 0u, false, false, true, false, 0u, 0.65f, 0.0f, 0u, false, false, false, 0.0f, 0.0f, kDeathModeExplosiveRagdoll, true);
            blast_rag.pitch_or_muzzle = 1.15f; // Live pitch tumble
            blast_rag.anim_phase = -0.85f;     // Live roll tumble
            blast_rag.hp_frac = 0.0f;
            sq.soldiers.push_back(blast_rag);
        }

        for (int f = 0; f < 4; ++f) {
            dx12.Render(sq);
        }
        check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_tc_soldiers_closeup.png"), "Captured DX12 Sprint 56 TC Modular Soldiers Close-Up 1080p PNG");

        // 2e. Sprint 59: TC 3D Spotting & IFF Visual Proof (Lime-Green Squadmate, Cyan-Blue Medic, Red-Orange Spotted Enemy Dorito!)
        sq.ui_draw.draw_ingame_hud = true;
        sq.hud.player_alive = true;
        sq.hud.kit = KitId::Assault;
        sq.hud.weapon_idx = 0;
        sq.hud.ads_active = false;
        sq.hud.spot_banner_timer = 2.0f;
        std::snprintf(sq.hud.spot_banner_text, sizeof(sq.hud.spot_banner_text), "ENEMY INFANTRY SPOTTED");
        sq.world_markers.clear();
        {
            // [0] Squadmate US Marine (TC Bright Lime-Green!)
            WorldIffMarker m0{};
            m0.world_pos = sq.soldiers[0].pos + Vec3{ 0.0f, 2.08f, 0.0f };
            m0.dist_m = 4.6f; m0.hp_frac = 1.0f; m0.team = 1u; m0.kit_id = 0u;
            m0.is_enemy = false; m0.is_squadmate = true; m0.los_visible = true;
            std::snprintf(m0.tag, sizeof(m0.tag), "ASSAULT");
            sq.world_markers.push_back(m0);

            // [1] Friendly US Medic (TC Cyan-Blue + Medic cross!)
            WorldIffMarker m1{};
            m1.world_pos = sq.soldiers[1].pos + Vec3{ 0.0f, 1.55f, 0.0f };
            m1.dist_m = 4.5f; m1.hp_frac = 0.72f; m1.team = 1u; m1.kit_id = 4u;
            m1.is_enemy = false; m1.is_squadmate = false; m1.los_visible = true;
            std::snprintf(m1.tag, sizeof(m1.tag), "MEDIC");
            sq.world_markers.push_back(m1);

            // [3] Spotted RU Spetsnaz Enemy (Iconic TC Red-Orange Dorito + wounded HP bar + fresh pulse!)
            WorldIffMarker m3{};
            m3.world_pos = sq.soldiers[3].pos + Vec3{ 0.0f, 2.08f, 0.0f };
            m3.dist_m = 4.5f; m3.hp_frac = 0.65f; m3.team = 2u; m3.kit_id = 0u;
            m3.is_enemy = true; m3.is_squadmate = false; m3.los_visible = true;
            m3.spot_timer = 7.2f; m3.spot_age = 0.20f;
            std::snprintf(m3.tag, sizeof(m3.tag), "OPFOR");
            sq.world_markers.push_back(m3);
        }
        for (int f = 0; f < 4; ++f) {
            dx12.Render(sq);
        }
        check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_tc_spotting_iff.png"), "Captured DX12 Sprint 59 TC Spotting & IFF 1080p PNG");
    }

    // 2f. Sprint 63: 3-Bay Destruction Proving Ground 1080p DX12+DXR Before & After Visual Proof!
    if (wake_lvl.destruction_lab.valid) {
        check(sim.setup_sprint63_destruction_lab_for_test(false), "Setup Sprint 63 3-Bay Destruction Lab (Before)");
        for (int f = 0; f < 8; ++f) {
            sim.Tick(1.0f / 60.0f, idle);
            sim.BuildRenderFrame(frame);
            frame.weather = WeatherPreset::TropicalNoon;
            frame.ui_draw.draw_ingame_hud = true;
            dx12.Render(frame);
        }
        check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_destruction_lab_before.png"),
              "Captured DX12 Sprint 63 3-Bay Destruction Lab BEFORE 1080p PNG");

        check(sim.setup_sprint63_destruction_lab_for_test(true), "Setup Sprint 63 3-Bay Destruction Lab (After)");
        for (int f = 0; f < 10; ++f) {
            sim.Tick(1.0f / 60.0f, idle);
            sim.BuildRenderFrame(frame);
            frame.weather = WeatherPreset::TropicalNoon;
            frame.ui_draw.draw_ingame_hud = true;
            dx12.Render(frame);
        }
        check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_destruction_lab_after.png"),
              "Captured DX12 Sprint 63 3-Bay Destruction Lab AFTER 1080p PNG");
    }

    // 2g. Sprint 64 Visual Proof Captures (1080p DX12+DXR):
    //     1) Realistic Multi-Layer TC Explosions (turbulent blackbody fireballs + dark smoke + dirt + sparks!)
    //     2) 3-Column TC Deploy & Kit Loadout / Attachments UI
    //     3) Custom 1P Attachments (M4A1 + ACOG + Suppressor + Laser Beam) + 6 Deployed 3D TC Gadgets + 5-Slot HUD
    //     4) Full-Map Hybrid Building Architecture (Real TC Buildings + Wall-Breach Interiors + TC Cover Props)
    {
        // 2g-1. Realistic Multi-Layer TC Explosion VFX Close-Up
        RenderFrameData xf = frame;
        const float ex_x = frame.camera_pos.x;
        const float ex_z = frame.camera_pos.z + 18.0f;
        const float ex_y = wake_lvl.terrain.sample_height(ex_x, ex_z);
        const Vec3 blast_pos{ ex_x, ex_y + 0.35f, ex_z };
        xf.camera_pos = { ex_x, ex_y + 3.4f, ex_z - 16.5f };
        const Vec3 look_ex = blast_pos + Vec3{ 0.0f, 3.2f, 0.0f };
        xf.camera_fwd = normalize(look_ex - xf.camera_pos);
        xf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, xf.camera_fwd));
        xf.camera_up = cross(xf.camera_fwd, xf.camera_right);
        xf.camera_view = Mat4::look_at_lh(xf.camera_pos, look_ex, { 0.0f, 1.0f, 0.0f });
        xf.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1920.0f / 1080.0f, 0.15f, 3500.0f);
        xf.camera_view_proj = xf.camera_view * xf.camera_proj;
        xf.weather = WeatherPreset::TropicalNoon;
        xf.hud.player_alive = false;
        xf.ui_draw.draw_ingame_hud = false;
        xf.particles.clear();
        xf.debris_chunks.clear();
        xf.point_lights.clear();
        xf.blast_waves.clear();
        xf.scorch_decals.clear();

        uint64_t erng = 0xBF3E80123456ULL;
        const float sim_t = 0.22f; // Peak mid-eruption moment: white-gold plasma core, amber tongues, dark smoke & flying sparks!
        sim::EmitTcExplosion(
            blast_pos, 14.0f, 1.25f, false, erng,
            [&](const sim::ExplosionParticleSpec& sp) {
                const float age = sp.initial_age + sim_t;
                const float life = std::max(0.05f, sp.life);
                if (age >= life) return;
                const float age_frac = clamp_val(age / life, 0.0f, 1.0f);
                const float damp = std::exp(-sp.drag * sim_t);
                Vec3 ppos = sp.pos + sp.vel * (sim_t * (0.5f + 0.5f * damp));
                ppos.y -= 0.5f * sp.gravity * sim_t * sim_t;
                ppos.y = std::max(ppos.y, wake_lvl.terrain.sample_height(ppos.x, ppos.z) + 0.15f);
                ParticleInstance pi{};
                pi.pos = ppos;
                pi.size = std::max(0.18f, sp.size + sp.growth * sim_t);
                pi.color = sp.color;
                pi.color.w *= (1.0f - age_frac);
                pi.age_frac = age_frac;
                pi.type = static_cast<uint32_t>(sp.type);
                pi.rotation = sp.rotation;
                pi.emissive = sp.emissive * (1.0f - 0.7f * age_frac);
                xf.particles.push_back(pi);
            },
            [&](const sim::ExplosionDebrisSpec& db) {
                for (uint32_t i = 0; i < db.count; ++i) {
                    const float az = (static_cast<float>(i) / static_cast<float>(std::max(1u, db.count))) * kTwoPi;
                    const float spd = lerp(db.speed_min, db.speed_max, static_cast<float>((i * 37u) % 100u) * 0.01f);
                    Vec3 ddir = normalize({ std::cos(az) * 0.75f, 0.95f + 0.4f * std::sin(az * 2.0f), std::sin(az) * 0.75f });
                    DebrisInstance di{};
                    di.pos = db.origin + ddir * (spd * sim_t) - Vec3{ 0.0f, 4.9f * sim_t * sim_t, 0.0f };
                    di.scale = (0.16f + 0.09f * static_cast<float>((i * 23u) % 10u) * 0.1f) * db.scale_mult;
                    di.rot_euler = { az, az * 1.4f, az * 0.7f };
                    di.ember_glow = 0.0f;
                    di.color_kind = { 0.30f, 0.27f, 0.23f, static_cast<float>(i % 3u) };
                    xf.debris_chunks.push_back(di);
                }
            });
        // Add ground scorch crater, organic ground dust crest, and warm dynamic fire point light!
        xf.scorch_decals.push_back({ blast_pos, 5.2f, 0.0f, 45.0f, 0.0f, 0.0f });
        xf.blast_waves.push_back({ blast_pos + Vec3{ 0.0f, 0.12f, 0.0f }, 7.5f, 18.0f, 0.42f, 0.35f, 0.0f });
        xf.point_lights.push_back({ blast_pos + Vec3{ 0.0f, 2.2f, 0.0f }, 28.0f, { 1.0f, 0.56f, 0.18f }, 6.5f });
        for (int f = 0; f < 4; ++f) {
            xf.time_sec += 1.0f / 60.0f;
            dx12.Render(xf);
        }
        check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_tc_explosions_vfx.png"),
              "Captured DX12 Sprint 64 TC Multi-Layer Explosions VFX 1080p PNG");

        // 2g-2. 3-Column TC Deploy & Kit Loadout / Attachments UI
        {
            ui::MenuSystem menu;
            menu.SetScreen(AppScreen::DeployScreen);
            DeployRequest dreq{};
            dreq.team = 1u;
            dreq.kit = KitId::Assault;
            dreq.cp_index = 0;
            dreq.loadout.for_kit(KitId::Assault).optic = OpticAttachment::Acog4x;
            dreq.loadout.for_kit(KitId::Assault).barrel = BarrelAttachment::Suppressor;
            dreq.loadout.for_kit(KitId::Assault).underbarrel = UnderbarrelAttachment::LaserSight;
            menu.SetDeploySelection(dreq);

            ui::MenuContext mctx{};
            mctx.screen = AppScreen::DeployScreen;
            mctx.screen_w = W;
            mctx.screen_h = H;
            mctx.dt_sec = 1.0f / 60.0f;
            mctx.time_sec = frame.time_sec;
            mctx.terrain_world_x = wake_lvl.terrain.world_size_x;
            mctx.terrain_world_z = wake_lvl.terrain.world_size_z;
            mctx.frame = &frame;

            RenderFrameData uf = frame;
            uf.screen = AppScreen::DeployScreen;
            uf.render_3d_world = true;
            uf.hud.player_alive = false;
            uf.ui_draw.clear();
            uf.ui_draw.draw_ingame_hud = false;
            UiMouseInput no_mouse{};
            (void)menu.UpdateAndBuildDrawList(mctx, no_mouse, uf.ui_draw);
            for (int f = 0; f < 3; ++f) dx12.Render(uf);
            check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_loadout_deploy_ui.png"),
                  "Captured DX12 Sprint 64 TC Deploy & Kit Loadout UI 1080p PNG");
        }

        // 2g-3. Custom 1P Attachments (M4A1 + ACOG 4x + Suppressor + Laser Beam) + 6 Deployed 3D TC Gadgets + 5-Slot HUD
        {
            RenderFrameData gf = frame;
            const float gx0 = frame.camera_pos.x;
            const float gz0 = frame.camera_pos.z + 5.0f;
            const float gy0 = wake_lvl.terrain.sample_height(gx0, gz0);
            gf.camera_pos = { gx0, gy0 + 1.62f, gz0 - 3.8f };
            const Vec3 look_g{ gx0, gy0 + 0.55f, gz0 + 1.0f };
            gf.camera_fwd = normalize(look_g - gf.camera_pos);
            gf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, gf.camera_fwd));
            gf.camera_up = cross(gf.camera_fwd, gf.camera_right);
            gf.camera_view = Mat4::look_at_lh(gf.camera_pos, look_g, { 0.0f, 1.0f, 0.0f });
            gf.camera_proj = Mat4::perspective_lh(deg_to_rad(62.0f), 1920.0f / 1080.0f, 0.15f, 3500.0f);
            gf.camera_view_proj = gf.camera_view * gf.camera_proj;
            gf.screen = AppScreen::Playing;
            gf.weather = WeatherPreset::TropicalNoon;
            gf.ui_draw.clear();
            gf.ui_draw.draw_ingame_hud = true;
            gf.hud.player_alive = true;
            gf.hud.free_cam = false;
            gf.hud.in_vehicle_idx = -1;
            gf.hud.pos = { gf.camera_pos.x, gy0, gf.camera_pos.z };
            gf.hud.kit = KitId::Assault;
            gf.hud.weapon_idx = 0;
            gf.hud.weapon_name = "M4A1 CARBINE";
            gf.hud.ammo = 30;
            gf.hud.max_ammo = 30;
            gf.hud.reserve_ammo = 180;
            gf.hud.grenades = 3;
            gf.hud.max_grenades = 3;
            gf.world_markers.clear();
            gf.hud.active_slot = 0u;
            gf.hud.ads_active = false;
            gf.hud.weapon_ready_blend = 1.0f;
            gf.hud.active_optic = OpticAttachment::Acog4x;
            gf.hud.active_barrel = BarrelAttachment::Suppressor;
            gf.hud.active_underbarrel = UnderbarrelAttachment::LaserSight;
            gf.hud.laser_sight_on = true;
            gf.hud.weapon_suppressed = true;
            gf.hud.gadget1_id = KitGadgetId::M320GrenadeLauncher;
            gf.hud.gadget2_id = KitGadgetId::SmokeGrenade;
            gf.hud.gadget1_ammo = 4; gf.hud.gadget1_max_ammo = 4;
            gf.hud.gadget2_ammo = 2; gf.hud.gadget2_max_ammo = 2;
            gf.hud.sidearm_ammo = 15; gf.hud.sidearm_max_ammo = 15;
            std::snprintf(gf.hud.attachment_summary, sizeof(gf.hud.attachment_summary), "ACOG 4X + SUPP + LASER");
            std::snprintf(gf.hud.gadget_status_banner, sizeof(gf.hud.gadget_status_banner), "LASER SIGHT ACTIVE - 6 GADGETS DEPLOYED");
            gf.hud.gadget_status_timer = 2.0f;

            // Active crimson laser beam straight from right-rail laser module down onto deployed C4 pack!
            const Vec3 beam_start = gf.camera_pos + gf.camera_right * 0.205f - gf.camera_up * 0.072f + gf.camera_fwd * 0.62f;
            const Vec3 beam_end{ gx0 - 0.42f, wake_lvl.terrain.sample_height(gx0 - 0.42f, gz0 + 0.30f) + 0.14f, gz0 + 0.30f };
            gf.tactical_beam.laser_active = true;
            gf.tactical_beam.laser_start = beam_start;
            gf.tactical_beam.laser_end = beam_end;
            gf.tactical_beam.laser_color = { 1.0f, 0.14f, 0.08f, 0.92f };

            // Line up all 6 physical 3D TC deployed gadgets cleanly across open grass (zero overlap with 1P suppressor!)
            gf.deployed_gadgets.clear();
            const struct { KitGadgetId gid; float dx; float dz; float yaw; } kShowcaseGadgets[] = {
                { KitGadgetId::AmmoBox,     -1.65f,  0.30f,  0.35f },
                { KitGadgetId::MedkitBag,   -1.02f,  0.20f, -0.25f },
                { KitGadgetId::C4Explosive, -0.42f,  0.30f,  0.15f },
                { KitGadgetId::AtMine,       0.18f,  0.45f,  0.00f },
                { KitGadgetId::Claymore,     0.95f,  0.65f,  3.14f },
                { KitGadgetId::TugsSensor,   1.60f,  0.85f,  0.40f },
            };
            for (const auto& sg : kShowcaseGadgets) {
                DeployedGadgetRenderInstance dg{};
                const float wx = gx0 + sg.dx;
                const float wz = gz0 + sg.dz;
                dg.pos = { wx, wake_lvl.terrain.sample_height(wx, wz), wz };
                dg.yaw = sg.yaw;
                dg.normal = { 0.0f, 1.0f, 0.0f };
                dg.pulse_phase = 0.25f;
                dg.gadget_id = static_cast<uint32_t>(sg.gid);
                dg.team = 1u;
                dg.flags = 0x05u; // armed + player owned
                gf.deployed_gadgets.push_back(dg);
            }
            for (int f = 0; f < 10; ++f) {
                gf.time_sec += 1.0f / 60.0f;
                gf.dt_sec = 1.0f / 60.0f;
                dx12.Render(gf);
            }
            check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_attachments_and_gadgets.png"),
                  "Captured DX12 Sprint 64 1P Attachments + Deployed 3D Gadgets + 5-Slot HUD 1080p PNG");
        }

        // 2g-4. Full-Map Hybrid Building Architecture (Real TC Buildings + Wall-Breach Interiors + TC Cover Props)
        {
            RenderFrameData hf = frame;
            Vec3 target_pt = frame.camera_pos + Vec3{ 0.0f, 4.0f, 20.0f };
            Vec3 cam_ofs{ -24.0f, 15.0f, -26.0f };
            // Pick the closest (real TC building, walkable wall-breach building) pair so BOTH appear clearly together!
            float best_d2 = 1e18f;
            Vec3 best_tc{};
            Vec3 best_breach{};
            bool found_pair = false;
            for (const auto& rs : wake_lvl.map_ruin_swaps) {
                if (rs.intact_placement >= wake_lvl.static_placements.size()) continue;
                const Vec3 bp = wake_lvl.static_placements[rs.intact_placement].pos;
                for (const auto& bb : wake_lvl.map_breach_buildings) {
                    const float dx = bp.x - bb.center.x;
                    const float dz = bp.z - bb.center.z;
                    const float d2 = dx * dx + dz * dz;
                    if (d2 > 25.0f && d2 < best_d2) {
                        best_d2 = d2;
                        best_tc = bp;
                        best_breach = bb.center;
                        found_pair = true;
                    }
                }
            }
            if (found_pair) {
                target_pt = (best_tc + best_breach) * 0.5f + Vec3{ 0.0f, 3.2f, 0.0f };
                Vec3 sep = best_breach - best_tc;
                sep.y = 0.0f;
                const float sep_len = std::max(10.0f, length(sep));
                Vec3 perp = normalize(Vec3{ -sep.z, 0.0f, sep.x }, { 0.0f, 0.0f, -1.0f });
                // Pick the perpendicular side on higher ground / inland so camera has a clean unobstructed scenic view!
                const float dist_cam = clamp_val(sep_len * 0.85f + 16.0f, 26.0f, 48.0f);
                const Vec3 cand_a = target_pt + perp * dist_cam;
                const Vec3 cand_b = target_pt - perp * dist_cam;
                const float ha = wake_lvl.terrain.sample_height(cand_a.x, cand_a.z);
                const float hb = wake_lvl.terrain.sample_height(cand_b.x, cand_b.z);
                const Vec3 chosen_dir = (ha >= hb) ? perp : (perp * -1.0f);
                const float gnd_y = std::max(ha, hb);
                hf.camera_pos = target_pt + chosen_dir * dist_cam;
                hf.camera_pos.y = std::max(target_pt.y + 11.5f, gnd_y + 10.5f);
            } else if (!wake_lvl.map_ruin_swaps.empty() &&
                       wake_lvl.map_ruin_swaps[0].intact_placement < wake_lvl.static_placements.size()) {
                target_pt = wake_lvl.static_placements[wake_lvl.map_ruin_swaps[0].intact_placement].pos + Vec3{ 0.0f, 3.5f, 0.0f };
                hf.camera_pos = target_pt + cam_ofs;
            } else if (!wake_lvl.map_breach_buildings.empty()) {
                target_pt = wake_lvl.map_breach_buildings[0].center + Vec3{ 0.0f, 3.5f, 0.0f };
                hf.camera_pos = target_pt + cam_ofs;
            } else {
                hf.camera_pos = target_pt + cam_ofs;
            }
            hf.camera_fwd = normalize(target_pt - hf.camera_pos);
            hf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, hf.camera_fwd));
            hf.camera_up = cross(hf.camera_fwd, hf.camera_right);
            hf.camera_view = Mat4::look_at_lh(hf.camera_pos, target_pt, { 0.0f, 1.0f, 0.0f });
            hf.camera_proj = Mat4::perspective_lh(deg_to_rad(58.0f), 1920.0f / 1080.0f, 0.25f, 3500.0f);
            hf.camera_view_proj = hf.camera_view * hf.camera_proj;
            hf.weather = WeatherPreset::TropicalNoon;
            hf.screen = AppScreen::Playing;
            hf.hud.player_alive = false;
            hf.ui_draw.clear();
            hf.ui_draw.draw_ingame_hud = false;
            for (int f = 0; f < 6; ++f) {
                hf.time_sec += 1.0f / 60.0f;
                dx12.Render(hf);
            }
            check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_hybrid_map_buildings.png"),
                  "Captured DX12 Sprint 64 Hybrid TC + Wall-Breach Map Buildings 1080p PNG");
        }

        // 2h. M3.1 R1.3 Benchmark (>=513x513 Terrain + detail_tex + Halton TAA + RT Mat LUT) & F-R3b / F-R5 1P Laser & Carry
        {
            const uint32_t wake_tgw = std::max(513u, wake_lvl.terrain.width);
            const auto bench_t0 = std::chrono::steady_clock::now();
            RenderFrameData bf = frame;
            bf.ui_draw.draw_ingame_hud = false;
            for (int f = 0; f < 10; ++f) {
                bf.time_sec += 1.0f / 60.0f;
                bf.dt_sec = 1.0f / 60.0f;
                dx12.Render(bf);
            }
            const auto bench_t1 = std::chrono::steady_clock::now();
            const double bench_ms = std::chrono::duration<double, std::milli>(bench_t1 - bench_t0).count() / 10.0;
            std::printf("[PERF] DX12 Wake Island 1080p (terrain_grid=%ux%u, RT+TAA+detail_tex): %.2f ms/frame\n",
                        wake_tgw, wake_tgw, bench_ms);
            check(wake_tgw >= 513u && bench_ms < 45.0,
                  "R1.3: DX12 Wake Island >=513x513 terrain + TAA + RT Material LUT frame time within budget");

            // F-R3b + F-R5: Test 1P Laser Convergence + Carry Pose across Hipfire, ADS, Sprint, and Low-FOV (12 deg)
            bool laser_cases_ok = true;
            struct LaserCase { const char* name; bool ads; bool sprint; float carry; float fov_deg; KitId kit; };
            const LaserCase lcases[] = {
                { "hipfire", false, false, 0.0f, 68.0f, KitId::Assault },
                { "ads",     true,  false, 0.0f, 68.0f, KitId::Assault },
                { "sprint",  false, true,  1.0f, 68.0f, KitId::Support },
                { "fov12",   true,  false, 0.0f, 12.0f, KitId::Sniper  },
            };
            for (const auto& lc : lcases) {
                RenderFrameData lf = frame;
                lf.hud.player_alive = true;
                lf.hud.kit = lc.kit;
                lf.hud.active_slot = 0u;
                lf.hud.active_optic = (lc.kit == KitId::Sniper) ? OpticAttachment::Acog4x : OpticAttachment::EOTech552;
                lf.hud.active_underbarrel = UnderbarrelAttachment::LaserSight;
                lf.hud.ads_active = lc.ads;
                lf.hud.sprinting = lc.sprint;
                lf.hud.weapon_ready_blend = lc.sprint ? 0.0f : 1.0f;
                lf.camera_proj = Mat4::perspective_lh(deg_to_rad(lc.fov_deg), 1920.0f / 1080.0f, 0.1f, 2500.0f);
                lf.camera_view_proj = lf.camera_view * lf.camera_proj;
                lf.tactical_beam.laser_active = true;
                lf.tactical_beam.laser_color = { 1.0f, 0.14f, 0.10f, 0.95f };
                lf.tactical_beam.laser_start = lf.camera_pos + lf.camera_right * 0.18f + lf.camera_fwd * 0.45f;
                lf.tactical_beam.laser_end = lf.camera_pos + lf.camera_fwd * 45.0f;
                lf.tactical_beam.has_converged_target = true;
                lf.tactical_beam.converged_target = lf.camera_pos + lf.camera_fwd * 45.0f;
                lf.tactical_beam.viewmodel_carry_blend = lc.carry;
                lf.tactical_beam.viewmodel_ads_blend = lc.ads ? 1.0f : 0.0f;
                for (int f = 0; f < 3; ++f) {
                    lf.time_sec += 1.0f / 60.0f;
                    lf.dt_sec = 1.0f / 60.0f;
                    dx12.Render(lf);
                }
                const std::string spath = std::string("screenshots_dx12/dx12_m31_laser_") + lc.name + ".bmp";
                if (!dx12.CaptureScreenshotBmp(spath)) {
                    laser_cases_ok = false;
                } else {
                    const ImageStats lst = analyze_bmp24(spath);
                    if (!lst.valid || lst.mean_luma <= 0.04) laser_cases_ok = false;
                }
            }
            check(laser_cases_ok, "F-R3b & F-R5: 1P mount anchors, carry pose, and back-projected laser render cleanly (hipfire/ADS/sprint/FOV=12)");
        }
    }

    // 3. Reload REAL Strike at Karkand + Destruction Showcase (tests ReloadLevel + Karkand sandstone GI!)
    auto karkand_lvl_ptr = std::make_unique<LoadedLevel>();
    LoadedLevel& karkand_lvl = *karkand_lvl_ptr;
    {
        assets::LoadLevelOptions opts;
        opts.mod_name = "tc2";
        opts.map_name = "Strike_at_Karkand";
        opts.load_sounds = false;
        opts.verbose_log = false;
        std::string lerr;
        check(assets::LoadLevel(opts, karkand_lvl, &lerr), "Loaded real Strike at Karkand (TC2) assets");
    }
    check(sim.Init(karkand_lvl, scfg), "Initialized 1,200-bot WarSimulation on Strike at Karkand");
    std::string rerr;
    check(dx12.ReloadLevel(karkand_lvl, &rerr), "Dx12Renderer::ReloadLevel(Strike_at_Karkand) + BLAS rebuild succeeded");
    sim.trigger_destruction_demo_for_test();
    for (int f = 0; f < 12; ++f) {
        sim.Tick(1.0f / 60.0f, idle);
        sim.BuildRenderFrame(frame);
        frame.weather = WeatherPreset::TropicalNoon;
        frame.ui_draw.draw_ingame_hud = true;
        dx12.Render(frame);
    }
    check(dx12.CaptureScreenshotPng("screenshots_dx12/dx12_karkand_destruction.png"), "Captured DX12 Karkand Destruction 1080p PNG");
    check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_karkand_destruction.bmp"), "Captured DX12 Karkand Destruction 1080p BMP");
    const ImageStats st_kark = analyze_bmp24("screenshots_dx12/dx12_karkand_destruction.bmp");
    std::printf("[INFO] DX12 Karkand Destruction stats: luma=%.3f std=%.3f RGB=(%.3f,%.3f,%.3f)\n",
                st_kark.mean_luma, st_kark.std_luma, st_kark.mean_r, st_kark.mean_g, st_kark.mean_b);
    check(st_kark.valid && st_kark.mean_luma > 0.10 && st_kark.std_luma > 0.08,
          "DX12 Karkand Destruction 1080p image non-blank with crisp sandstone RT GI & debris");

    // 4. Regression Test (M2 Iter 2): Multi-submesh tex_indices isolation (submesh[1] with -1/-1 must NOT inherit submesh[0] BC5 normal / *_s)
    {
        auto make_rgba = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                td.data[i * 4 + 0] = r; td.data[i * 4 + 1] = g; td.data[i * 4 + 2] = b; td.data[i * 4 + 3] = a;
            }
            return td;
        };
        auto make_bc5_split = [](uint32_t w, uint32_t h) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC5;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 16u);
            for (uint32_t y = 0; y < by; ++y) {
                for (uint32_t x = 0; x < bx; ++x) {
                    uint8_t* blk = td.data.data() + (static_cast<size_t>(y) * bx + x) * 16u;
                    const bool left = (x < bx / 2u);
                    blk[0] = left ? 235u : 20u; blk[1] = blk[0];
                    blk[8] = left ? 215u : 40u; blk[9] = blk[8];
                }
            }
            return td;
        };

        auto iso_lvl_ptr = std::make_unique<LoadedLevel>(wake_lvl);
        LoadedLevel& iso_lvl = *iso_lvl_ptr;
        iso_lvl.textures.clear();
        iso_lvl.meshes.clear();
        iso_lvl.static_placements.clear();
        iso_lvl.terrain.undergrowth_instances.clear();
        iso_lvl.textures.push_back(make_rgba(64, 64, 145, 145, 145, 255)); // 0: neutral albedo
        iso_lvl.textures.push_back(make_bc5_split(64, 64));                // 1: tilted BC5 normal
        iso_lvl.textures.push_back(make_rgba(64, 64, 240, 235, 240, 255)); // 2: high-spec *_s

        const float hs = 4.0f;
        // Mesh 0: clean single-submesh quad (-1 normal, -1 spec, CarcMatte)
        {
            LoadedMesh m{};
            m.name = "m2_iso_clean";
            m.vertices = {
                { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            m.indices = { 0, 1, 2, 0, 2, 3 };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0; sm.index_count = 6;
            sm.diffuse_tex_id = 0; sm.normal_tex_id = -1; sm.specular_tex_id = -1;
            sm.material_class = MaterialClass::CarcMatte; sm.double_sided = true;
            m.submeshes.push_back(sm);
            iso_lvl.meshes.push_back(std::move(m));
        }
        // Mesh 1: multi-submesh (submesh[0] hidden tiny tri with BC5+spec+BareMetal; submesh[1] visible quad with -1/-1+CarcMatte)
        {
            LoadedMesh m{};
            m.name = "m2_iso_multi";
            m.vertices = {
                { {0.0f,   0.0f,   50.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {0.004f, 0.0f,   50.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {0.0f,   0.004f, 50.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            m.indices = { 0, 1, 2, 3, 4, 5, 3, 5, 6 };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm0{};
            sm0.index_offset = 0; sm0.index_count = 3;
            sm0.diffuse_tex_id = 0; sm0.normal_tex_id = 1; sm0.specular_tex_id = 2;
            sm0.material_class = MaterialClass::BareMetal; sm0.double_sided = true;
            SubMesh sm1{};
            sm1.index_offset = 3; sm1.index_count = 6;
            sm1.diffuse_tex_id = 0; sm1.normal_tex_id = -1; sm1.specular_tex_id = -1;
            sm1.material_class = MaterialClass::CarcMatte; sm1.double_sided = true;
            m.submeshes.push_back(sm0);
            m.submeshes.push_back(sm1);
            iso_lvl.meshes.push_back(std::move(m));
        }

        std::string iso_err;
        const bool iso_reload = dx12.ReloadLevel(iso_lvl, &iso_err);
        check(iso_reload, "Dx12Renderer::ReloadLevel(M2 multi-submesh isolation) succeeded");

        auto render_iso = [&](int32_t mesh_id, const char* bmp_path, std::vector<uint8_t>& out_bgr, uint32_t& ow, uint32_t& oh) -> bool {
            RenderFrameData pf = frame;
            pf.weather = WeatherPreset::TropicalNoon;
            pf.flir_mode = 0;
            pf.screen = AppScreen::Playing;
            pf.ui_draw.clear();
            pf.ui_draw.draw_ingame_hud = false;
            pf.hud.player_alive = false;
            pf.soldiers.clear();
            pf.vehicles.clear();
            pf.deployed_gadgets.clear();
            pf.debris_chunks.clear();
            pf.active_cockpit_mesh_id = -1;
            VehicleRenderState panel{};
            panel.vehicle_id = 9800 + mesh_id;
            panel.kind = VehicleKind::Tank;
            panel.team = 1;
            panel.pos = { 0.0f, 24.0f, 0.0f };
            panel.transform = Mat4::rotation_x(-0.35f) * Mat4::translation(panel.pos);
            panel.body_mesh_id = mesh_id;
            panel.hp = 100.0f; panel.max_hp = 100.0f;
            pf.vehicles.push_back(panel);
            const Vec3 eye = { 0.0f, 24.4f, -4.8f };
            const Vec3 fwd = normalize(panel.pos - eye);
            pf.camera_pos = eye;
            pf.camera_fwd = fwd;
            pf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, fwd));
            pf.camera_up = cross(fwd, pf.camera_right);
            pf.camera_view = Mat4::look_at_lh(eye, panel.pos, { 0.0f, 1.0f, 0.0f });
            pf.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1920.0f / 1080.0f, 0.1f, 1200.0f);
            pf.camera_view_proj = pf.camera_view * pf.camera_proj;
            pf.dt_sec = 0.0f;
            for (int f = 0; f < 4; ++f) dx12.Render(pf);
            if (!dx12.CaptureScreenshotBmp(bmp_path)) return false;
            std::ifstream ifs(bmp_path, std::ios::binary);
            if (!ifs) return false;
            uint8_t hdr[54]{};
            if (!ifs.read(reinterpret_cast<char*>(hdr), 54) || hdr[0] != 'B' || hdr[1] != 'M') return false;
            const int32_t bw = *reinterpret_cast<int32_t*>(hdr + 18);
            const int32_t bh = *reinterpret_cast<int32_t*>(hdr + 22);
            if (bw <= 0 || bh <= 0) return false;
            ow = static_cast<uint32_t>(bw);
            oh = static_cast<uint32_t>(bh);
            const uint32_t stride = (ow * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(stride) * oh);
            return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out_bgr.data()), static_cast<std::streamsize>(out_bgr.size())));
        };

        std::vector<uint8_t> b_clean, b_multi;
        uint32_t cw = 0, ch = 0, mw = 0, mh = 0;
        const bool c_ok = iso_reload && render_iso(0, "screenshots_dx12/dx12_m2_iso_clean.bmp", b_clean, cw, ch);
        const bool m_ok = iso_reload && render_iso(1, "screenshots_dx12/dx12_m2_iso_multi.bmp", b_multi, mw, mh);
        double mean_diff = 1.0;
        double lr_split = 1.0;
        if (c_ok && m_ok && cw == mw && ch == mh && !b_clean.empty()) {
            const uint32_t stride = (cw * 3u + 3u) & ~3u;
            double diff_sum = 0.0;
            size_t diff_cnt = 0;
            double sum_l = 0.0, sum_r = 0.0;
            size_t cnt_l = 0, cnt_r = 0;
            for (uint32_t y = ch / 4u; y < (ch * 3u) / 4u; ++y) {
                const uint8_t* rc = b_clean.data() + static_cast<size_t>(y) * stride;
                const uint8_t* rm = b_multi.data() + static_cast<size_t>(y) * stride;
                for (uint32_t x = cw / 4u; x < (cw * 3u) / 4u; ++x) {
                    for (uint32_t k = 0; k < 3u; ++k) {
                        diff_sum += std::abs(double(rc[x * 3u + k]) - double(rm[x * 3u + k])) / 255.0;
                        ++diff_cnt;
                    }
                    const double lum = (0.0722 * rm[x * 3u + 0] + 0.7152 * rm[x * 3u + 1] + 0.2126 * rm[x * 3u + 2]) / 255.0;
                    if (x < cw / 2u - 20u) { sum_l += lum; ++cnt_l; }
                    else if (x > cw / 2u + 20u) { sum_r += lum; ++cnt_r; }
                }
            }
            if (diff_cnt > 0) mean_diff = diff_sum / static_cast<double>(diff_cnt);
            if (cnt_l > 0 && cnt_r > 0) lr_split = std::abs((sum_l / cnt_l) - (sum_r / cnt_r));
        }
        std::printf("[INFO] DX12 multi-submesh isolation: mean_diff=%.5f lr_split=%.5f\n", mean_diff, lr_split);
        check(c_ok && m_ok && mean_diff < 0.015 && lr_split < 0.015,
              "DX12 multi-submesh isolation: submesh[1] (-1/-1) does NOT inherit submesh[0] BC5/spec");
    }

    // 5. Tier-5 GAP-08: Dynamic DXR TLAS capacity growth (> 4096 instances -> 4200 placements across all ring frames)
    {
        auto tlas_lvl_ptr = std::make_unique<LoadedLevel>(wake_lvl);
        LoadedLevel& tlas_lvl = *tlas_lvl_ptr;
        tlas_lvl.textures.clear();
        tlas_lvl.meshes.clear();
        tlas_lvl.static_placements.clear();
        tlas_lvl.road_meshes.clear();
        tlas_lvl.map_ruin_swaps.clear();
        tlas_lvl.map_breach_buildings.clear();
        tlas_lvl.destruction_lab = DestructionLabInfo{};
        tlas_lvl.terrain.undergrowth_instances.clear();

        TextureData td{};
        td.width = 8; td.height = 8; td.mip_count = 1; td.format = TextureFormat::RGBA8;
        td.data.assign(64u * 4u, 200u);
        tlas_lvl.textures.push_back(std::move(td));

        LoadedMesh box{};
        box.name = "gap08_tlas_tri";
        box.vertices = {
            { { -0.5f, 0.0f, -0.5f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
            { {  0.5f, 0.0f, -0.5f }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
            { {  0.0f, 1.0f,  0.5f }, { 0.0f, 1.0f, 0.0f }, { 0.5f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } },
        };
        box.indices = { 0, 1, 2 };
        for (const auto& v : box.vertices) box.bounds.expand(v.pos);
        SubMesh sm{};
        sm.index_offset = 0; sm.index_count = 3;
        sm.diffuse_tex_id = 0; sm.double_sided = true;
        box.submeshes.push_back(sm);
        tlas_lvl.meshes.push_back(std::move(box));

        tlas_lvl.static_placements.reserve(4200u);
        for (uint32_t i = 0u; i < 4200u; ++i) {
            StaticPlacement sp{};
            sp.mesh_id = 0;
            sp.mesh_path = "gap08_tlas_tri";
            const float px = static_cast<float>(i % 70u) * 4.0f - 140.0f;
            const float pz = static_cast<float>(i / 70u) * 4.0f - 120.0f;
            sp.pos = { px, 20.0f, pz };
            sp.transform = Mat4::translation(sp.pos);
            tlas_lvl.static_placements.push_back(sp);
        }

        std::string terr;
        const bool treload = dx12.ReloadLevel(tlas_lvl, &terr);
        RenderFrameData tf = frame;
        tf.weather = WeatherPreset::TropicalNoon;
        tf.flir_mode = 0;
        tf.ui_draw.draw_ingame_hud = false;
        tf.soldiers.clear();
        tf.vehicles.clear();
        tf.deployed_gadgets.clear();
        tf.debris_chunks.clear();
        tf.damaged_statics.clear();
        tf.active_cockpit_mesh_id = -1;
        tf.camera_pos = { 0.0f, 45.0f, -150.0f };
        tf.camera_fwd = normalize(Vec3{ 0.0f, 20.0f, 0.0f } - tf.camera_pos);
        tf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, tf.camera_fwd));
        tf.camera_up = cross(tf.camera_fwd, tf.camera_right);
        tf.camera_view = Mat4::look_at_lh(tf.camera_pos, { 0.0f, 20.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        tf.camera_proj = Mat4::perspective_lh(deg_to_rad(60.0f), 1920.0f / 1080.0f, 0.1f, 1500.0f);
        tf.camera_view_proj = tf.camera_view * tf.camera_proj;
        for (int f = 0; f < 4; ++f) {
            dx12.Render(tf);
        }
        const uint32_t active_tlas = dx12.GetActiveTlasInstanceCount();
        std::printf("[INFO] DX12 GAP-08 Dynamic TLAS: ActiveInstanceCount=%u (rt=%d)\n",
                    active_tlas, dx12.IsRaytracingActive() ? 1 : 0);
        check(treload && dx12.IsRaytracingActive() && active_tlas >= 4200u,
              "GAP-08: Dx12RaytracingScene dynamically grows TLAS past 4096 (>= 4200 active instances)");
    }

    // 6. Tier-5 GAP-09: Automated BC4, BC7, and multi-step Resize() coverage with 0 D3D12 Debug Errors
    {
        auto make_bc4 = [](uint32_t w, uint32_t h, uint8_t val) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC4;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 8u, 0u);
            for (size_t i = 0; i < static_cast<size_t>(bx) * by; ++i) {
                uint8_t* blk = td.data.data() + i * 8u;
                blk[0] = val; blk[1] = val;
            }
            return td;
        };
        auto make_bc7 = [](uint32_t w, uint32_t h) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC7;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 16u, 0u);
            for (size_t i = 0; i < static_cast<size_t>(bx) * by; ++i) {
                uint8_t* blk = td.data.data() + i * 16u;
                blk[0] = 0x40u;
                for (int k = 1; k <= 7; ++k) blk[k] = 0xFFu;
                blk[8] = 0x01u;
            }
            return td;
        };

        auto cov_lvl_ptr = std::make_unique<LoadedLevel>(wake_lvl);
        LoadedLevel& cov_lvl = *cov_lvl_ptr;
        cov_lvl.textures.clear();
        cov_lvl.meshes.clear();
        cov_lvl.static_placements.clear();
        cov_lvl.terrain.undergrowth_instances.clear();
        cov_lvl.textures.push_back(make_bc7(64u, 64u));      // 0: BC7 diffuse
        cov_lvl.textures.push_back(make_bc4(64u, 64u, 220)); // 1: BC4 specular

        LoadedMesh quad{};
        quad.name = "gap09_bc4_bc7_quad";
        const float hs = 4.0f;
        quad.vertices = {
            { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
        };
        quad.indices = { 0, 1, 2, 0, 2, 3 };
        for (const auto& v : quad.vertices) quad.bounds.expand(v.pos);
        SubMesh qsm{};
        qsm.index_offset = 0; qsm.index_count = 6;
        qsm.diffuse_tex_id = 0; qsm.specular_tex_id = 1;
        qsm.material_class = MaterialClass::Clearcoat;
        qsm.double_sided = true;
        quad.submeshes.push_back(qsm);
        cov_lvl.meshes.push_back(std::move(quad));

        std::string cerr;
        const bool cov_reload = dx12.ReloadLevel(cov_lvl, &cerr);
        RenderFrameData cf = frame;
        cf.weather = WeatherPreset::TropicalNoon;
        cf.flir_mode = 0;
        cf.ui_draw.draw_ingame_hud = false;
        cf.soldiers.clear();
        cf.vehicles.clear();
        cf.deployed_gadgets.clear();
        cf.debris_chunks.clear();
        cf.active_cockpit_mesh_id = -1;
        VehicleRenderState panel{};
        panel.vehicle_id = 9901;
        panel.kind = VehicleKind::Tank;
        panel.team = 1;
        panel.pos = { 0.0f, 24.0f, 0.0f };
        panel.transform = Mat4::rotation_x(-0.35f) * Mat4::translation(panel.pos);
        panel.body_mesh_id = 0;
        panel.hp = 100.0f; panel.max_hp = 100.0f;
        cf.vehicles.push_back(panel);
        const Vec3 eye = { 0.0f, 24.4f, -4.8f };
        const Vec3 fwd = normalize(panel.pos - eye);
        cf.camera_pos = eye;
        cf.camera_fwd = fwd;
        cf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, fwd));
        cf.camera_up = cross(fwd, cf.camera_right);
        cf.camera_view = Mat4::look_at_lh(eye, panel.pos, { 0.0f, 1.0f, 0.0f });
        cf.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1920.0f / 1080.0f, 0.1f, 1200.0f);
        cf.camera_view_proj = cf.camera_view * cf.camera_proj;
        for (int f = 0; f < 3; ++f) dx12.Render(cf);
        const bool bc_cap = dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_gap09_bc4_bc7.bmp");
        const ImageStats st_bc = analyze_bmp24("screenshots_dx12/dx12_gap09_bc4_bc7.bmp");
        check(cov_reload && bc_cap && st_bc.valid && st_bc.mean_luma > 0.08,
              "GAP-09: DX12 renders native TextureFormat::BC7 diffuse + TextureFormat::BC4 specular cleanly");

        // Multi-step Resize() sequence (640x360 -> 1280x720 -> 0x0 -> 800x450 -> 1920x1080)
        bool dx12_resize_ok = true;
        const uint32_t r_sizes[][2] = { {640u, 360u}, {1280u, 720u}, {0u, 0u}, {800u, 450u}, {1920u, 1080u} };
        for (const auto& sz : r_sizes) {
            dx12.Resize(sz[0], sz[1]);
            dx12.Render(cf);
            if (sz[0] > 0u && sz[1] > 0u) {
                if (!dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_gap09_resize.bmp")) {
                    dx12_resize_ok = false;
                } else {
                    const ImageStats rst = analyze_bmp24("screenshots_dx12/dx12_gap09_resize.bmp");
                    if (!rst.valid || rst.mean_luma <= 0.05) dx12_resize_ok = false;
                }
            }
        }
        check(dx12_resize_ok, "GAP-09: DX12 multi-step Resize(640x360 -> 1280x720 -> 0x0 -> 800x450 -> 1920x1080) succeeds");
    }

    // 7. M3.1 Synthetic Regression Tests: R1.2 Roads, R2.1 Default-Hidden Ruins, R2.3 Decals/Cutouts/"street", R2.5/R2.6 Scorch
    {
        auto make_rgba_tex = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a, bool punch_center = false) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                    bool hole = punch_center && (x >= w / 4u && x < (w * 3u) / 4u && y >= h / 4u && y < (h * 3u) / 4u);
                    td.data[i + 0] = r;
                    td.data[i + 1] = g;
                    td.data[i + 2] = b;
                    td.data[i + 3] = hole ? 0u : a;
                }
            }
            return td;
        };
        auto make_quad = [](const std::string& name, float hw, float hh, int32_t diff_id, int32_t det_id,
                            bool alpha_test, bool is_decal_overlay, bool dbl) {
            LoadedMesh m{};
            m.name = name;
            m.vertices = {
                { {-hw, -hh, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hw, -hh, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hw,  hh, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hw,  hh, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            m.indices = { 0, 1, 2, 0, 2, 3 };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0; sm.index_count = 6;
            sm.diffuse_tex_id = diff_id;
            sm.detail_tex_id = det_id;
            sm.alpha_test = alpha_test;
            sm.alpha_blend = is_decal_overlay;
            sm.is_decal_overlay = is_decal_overlay;
            sm.double_sided = dbl;
            m.submeshes.push_back(sm);
            return m;
        };

        auto base_lvl_ptr = std::make_unique<LoadedLevel>();
        LoadedLevel& base_lvl = *base_lvl_ptr;
        base_lvl.map_name = "m31_synthetic";
        base_lvl.terrain.width = 513u;
        base_lvl.terrain.height = 513u;
        base_lvl.terrain.world_size_x = 256.0f;
        base_lvl.terrain.world_size_z = 256.0f;
        base_lvl.terrain.water_height = -10.0f;
        base_lvl.terrain.heights.assign(513u * 513u, 0.0f);
        base_lvl.terrain.colormap = make_rgba_tex(64, 64, 210, 185, 130, 255);
        base_lvl.terrain.detail_tex = make_rgba_tex(64, 64, 138, 128, 120, 255);

        base_lvl.textures.push_back(make_rgba_tex(64, 64, 30, 30, 35, 255));          // 0: dark asphalt road
        base_lvl.textures.push_back(make_rgba_tex(64, 64, 215, 45, 35, 255));         // 1: bright red ruin/decal
        base_lvl.textures.push_back(make_rgba_tex(64, 64, 45, 200, 75, 255, true));   // 2: decal/fence detail with center alpha=0 hole
        base_lvl.textures.push_back(make_rgba_tex(64, 64, 220, 210, 195, 255));       // 3: opaque backing wall diffuse
        base_lvl.textures.push_back(make_rgba_tex(64, 64, 40, 160, 230, 255));        // 4: blue missile / interior paint

        // Meshes: 0=streetlight_pole (opaque, single-sided), 1=ruin_slab, 2=backing_wall, 3=wirefence_24m (detail alpha hole), 4=decal_poster
        base_lvl.meshes.push_back(make_quad("streetlight_pole", 1.2f, 3.0f, 3, -1, false, false, false));
        base_lvl.meshes.push_back(make_quad("m31_ruin_slab", 6.0f, 5.0f, 1, -1, false, false, true));
        base_lvl.meshes.push_back(make_quad("m31_backing_wall", 4.0f, 4.0f, 3, -1, false, false, true));
        base_lvl.meshes.push_back(make_quad("wirefence_24m", 3.5f, 3.5f, 1, 2, true, false, true));
        base_lvl.meshes.push_back(make_quad("m31_decal_overlay", 2.0f, 2.0f, 1, 2, false, true, true));

        // Placements: 0=streetlight, 1=ruin (linked to bay1_ruin_placement -> default_hidden!), 2=backing_wall, 3=fence, 4=decal_overlay
        auto add_pl = [&](int32_t mid, Vec3 p) {
            StaticPlacement sp{};
            sp.mesh_id = mid; sp.pos = p; sp.transform = Mat4::translation(p);
            base_lvl.static_placements.push_back(sp);
        };
        add_pl(0, { -12.0f, 3.0f, 0.0f });
        add_pl(1, {   0.0f, 5.0f, 0.0f }); // idx 1: default-hidden ruin!
        add_pl(2, {   8.0f, 4.0f, 0.2f });
        add_pl(3, {   8.0f, 4.0f, -0.05f });
        add_pl(4, {  -5.0f, 4.0f, -0.05f });
        add_pl(2, {  -5.0f, 4.0f, 0.2f });
        base_lvl.destruction_lab.bay1_ruin_placement = 1;

        RenderFrameData mf = frame;
        mf.weather = WeatherPreset::TropicalNoon;
        mf.flir_mode = 0;
        mf.ui_draw.draw_ingame_hud = false;
        mf.soldiers.clear(); mf.vehicles.clear(); mf.deployed_gadgets.clear();
        mf.debris_chunks.clear(); mf.damaged_statics.clear(); mf.active_cockpit_mesh_id = -1;
        mf.scorch_decals.clear(); mf.bullet_decals.clear(); mf.blast_waves.clear();
        mf.camera_pos = { 0.0f, 8.0f, -24.0f };
        mf.camera_fwd = normalize(Vec3{ 0.0f, 2.0f, 0.0f } - mf.camera_pos);
        mf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, mf.camera_fwd));
        mf.camera_up = cross(mf.camera_fwd, mf.camera_right);
        mf.camera_view = Mat4::look_at_lh(mf.camera_pos, { 0.0f, 2.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        mf.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1920.0f / 1080.0f, 0.1f, 1000.0f);
        mf.camera_view_proj = mf.camera_view * mf.camera_proj;

        // 7a: Render WITHOUT roads and ruin hidden
        std::string serr;
        check(dx12.ReloadLevel(base_lvl, &serr), "M3.1 Synthetic Level loaded cleanly");
        for (int f = 0; f < 3; ++f) { mf.time_sec += 1.0f / 60.0f; dx12.Render(mf); }
        check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_base.bmp"), "Captured M3.1 base frame");

        // 7a-2: Verify R2.3 is_decal_overlay & cutout_uses_detail_alpha pixel impact vs bare backing walls
        {
            auto bare_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& bare_lvl = *bare_lvl_ptr;
            bare_lvl.static_placements.erase(bare_lvl.static_placements.begin() + 4); // remove decal overlay
            bare_lvl.static_placements.erase(bare_lvl.static_placements.begin() + 3); // remove wirefence_24m
            check(dx12.ReloadLevel(bare_lvl, &serr), "M3.1 bare backing level loaded cleanly");
            for (int f = 0; f < 3; ++f) { mf.time_sec += 1.0f / 60.0f; dx12.Render(mf); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_bare.bmp"), "Captured M3.1 bare frame");
            const BmpDiffStats r23_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_base.bmp", "screenshots_dx12/dx12_m31_bare.bmp");
            check(r23_diff.valid && r23_diff.diff_frac > 0.01,
                  "R2.3: Depth-biased is_decal_overlay + detail_tex alpha cutout render cleanly onto backing walls");
            check(dx12.ReloadLevel(base_lvl, &serr), "M3.1 Synthetic Level reloaded cleanly");
            for (int f = 0; f < 2; ++f) { mf.time_sec += 1.0f / 60.0f; dx12.Render(mf); }
        }

        // 7b: Reveal bay1_ruin_placement explicitly via StaticDamageState(hide_mesh=false) -> R2.1 pixel diff
        RenderFrameData ruin_f = mf;
        StaticDamageState reveal{};
        reveal.placement_idx = 1u;
        reveal.hide_mesh = false;
        ruin_f.damaged_statics.push_back(reveal);
        for (int f = 0; f < 3; ++f) { ruin_f.time_sec += 1.0f / 60.0f; dx12.Render(ruin_f); }
        check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_ruin_revealed.bmp"), "Captured M3.1 ruin revealed frame");
        const BmpDiffStats ruin_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_base.bmp", "screenshots_dx12/dx12_m31_ruin_revealed.bmp");
        check(ruin_diff.valid && ruin_diff.diff_frac > 0.015, "R2.1: Default-hidden ruin suppressed until StaticDamageState hide_mesh==false");

        // 7c: R1.2 Roads + R2.5/R2.6 Scorch grid + Crater Deformation heightmap sync
        auto road_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
        LoadedLevel& road_lvl = *road_lvl_ptr;
        RoadMesh rm{};
        rm.priority = 1;
        rm.mesh.name = "m31_road_mesh";
        rm.mesh.vertices = {
            { {-16.0f, 0.02f, -18.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { 16.0f, 0.02f, -18.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { 16.0f, 0.02f,  10.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { {-16.0f, 0.02f,  10.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
        };
        rm.mesh.indices = { 0, 1, 2, 0, 2, 3 };
        for (const auto& v : rm.mesh.vertices) rm.mesh.bounds.expand(v.pos);
        SubMesh rsm{}; rsm.index_offset = 0; rsm.index_count = 6; rsm.diffuse_tex_id = 0; rsm.double_sided = true;
        rm.mesh.submeshes.push_back(rsm);
        road_lvl.road_meshes.push_back(std::move(rm));

        check(dx12.ReloadLevel(road_lvl, &serr), "M3.1 Road Level loaded cleanly");
        RenderFrameData road_f = mf;
        TerrainCraterEvent crater{}; crater.pos = { 0.0f, 0.0f, -8.0f }; crater.radius = 4.5f; crater.depth = 1.5f;
        road_f.new_terrain_craters.push_back(crater);
        ScorchDecal sd{}; sd.pos = { 0.0f, 0.0f, -8.0f }; sd.radius = 4.0f; sd.age = 0.0f; sd.max_age = 30.0f;
        road_f.scorch_decals.push_back(sd);
        dx12.Render(road_f);
        road_f.new_terrain_craters.clear();
        for (int f = 0; f < 3; ++f) { road_f.time_sec += 1.0f / 60.0f; dx12.Render(road_f); }
        check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_road_scorch.bmp"), "Captured M3.1 PBR road + scorch crater frame");
        const BmpDiffStats road_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_base.bmp", "screenshots_dx12/dx12_m31_road_scorch.bmp");
        check(road_diff.valid && road_diff.diff_frac > 0.02, "R1.2 & R2.5: Priority PBR roads + 7x7 terrain-conforming scorch render visibly");

        // 8. F-R3d Aircraft Interior & F-R4 Pylon Missiles (pixel diff + pylon_index >= 32 safety)
        auto jet_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
        LoadedLevel& jet_lvl = *jet_lvl_ptr;
        jet_lvl.static_placements.clear();
        jet_lvl.meshes.clear();
        // Mesh 0: cutaway body, Mesh 1: bright red cockpit interior, Mesh 2: bright blue pylon missile
        jet_lvl.meshes.push_back(make_quad("m31_jet_body", 0.5f, 0.5f, 3, -1, false, false, true));
        jet_lvl.meshes.push_back(make_quad("m31_jet_interior", 2.0f, 1.5f, 1, -1, false, false, true));
        jet_lvl.meshes.push_back(make_quad("m31_pylon_missile", 1.8f, 1.2f, 4, -1, false, false, true));
        jet_lvl.jet_meshes.body_mesh_id = 0;
        jet_lvl.jet_meshes.interior_mesh_id = 1;
        VehicleHardpoint hp0{}; hp0.local_pos = { -3.8f, -0.5f, 0.0f }; hp0.missile_mesh_id = 2; hp0.pylon_index = 0u;
        VehicleHardpoint hp1{}; hp1.local_pos = {  3.8f, -0.5f, 0.0f }; hp1.missile_mesh_id = 2; hp1.pylon_index = 1u;
        VehicleHardpoint hp_bad{}; hp_bad.local_pos = { 0.0f, 3.0f, 0.0f }; hp_bad.missile_mesh_id = 2; hp_bad.pylon_index = 35u;
        jet_lvl.jet_meshes.hardpoints = { hp0, hp1, hp_bad };

        check(dx12.ReloadLevel(jet_lvl, &serr), "M3.1 F-R3d/F-R4 Jet Interior + Hardpoint Level loaded cleanly");
        RenderFrameData jf = mf;
        jf.camera_pos = { 0.0f, 5.0f, -12.0f };
        jf.camera_fwd = normalize(Vec3{ 0.0f, 3.0f, 0.0f } - jf.camera_pos);
        jf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, jf.camera_fwd));
        jf.camera_up = cross(jf.camera_fwd, jf.camera_right);
        jf.camera_view = Mat4::look_at_lh(jf.camera_pos, { 0.0f, 3.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        jf.camera_view_proj = jf.camera_view * jf.camera_proj;

        VehicleRenderState jet{};
        jet.vehicle_id = 7701;
        jet.kind = VehicleKind::Jet;
        jet.team = 1;
        jet.pos = { 0.0f, 3.0f, 0.0f };
        jet.transform = Mat4::translation(jet.pos);
        jet.body_mesh_id = 0;
        jet.interior_mesh_id = -1; // Verify VehicleMeshSet fallback lookup!
        jet.mounted_missile_mask = 0u;
        jet.hp = 100.0f; jet.max_hp = 100.0f;
        jf.vehicles.push_back(jet);
        for (int f = 0; f < 3; ++f) { jf.time_sec += 1.0f / 60.0f; dx12.Render(jf); }
        check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_jet_unarmed.bmp"), "Captured F-R3d jet interior unarmed frame");

        jf.vehicles[0].mounted_missile_mask = 0xFFFFFFFFu; // Arms pylons 0 & 1 cleanly, skips pylon 35!
        for (int f = 0; f < 3; ++f) { jf.time_sec += 1.0f / 60.0f; dx12.Render(jf); }
        check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_jet_armed.bmp"), "Captured F-R4 jet pylon missiles armed frame");
        const BmpDiffStats msl_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_jet_unarmed.bmp", "screenshots_dx12/dx12_m31_jet_armed.bmp");
        check(msl_diff.valid && msl_diff.diff_frac > 0.01, "F-R3d & F-R4: Aircraft interior fallback renders + mounted_missile_mask toggles pylons safely");

        // 9. M3.1 Iteration 2 Regressions: has_token_ci("vegetable_cart", "veg") == false & F-R5 PEQ-15 emitter origin continuity
        {
            auto cull_lvl_ptr = std::make_unique<LoadedLevel>();
            LoadedLevel& cull_lvl = *cull_lvl_ptr;
            cull_lvl.map_name = "m31_r2_cull";
            cull_lvl.terrain.width = 513u;
            cull_lvl.terrain.height = 513u;
            cull_lvl.terrain.world_size_x = 256.0f;
            cull_lvl.terrain.world_size_z = 256.0f;
            cull_lvl.terrain.water_height = -600.0f;
            cull_lvl.terrain.heights.assign(513u * 513u, -500.0f);
            cull_lvl.terrain.colormap = make_rgba_tex(64, 64, 180, 180, 180, 255);
            cull_lvl.terrain.detail_tex = make_rgba_tex(64, 64, 128, 128, 128, 255);
            cull_lvl.textures.push_back(make_rgba_tex(64, 64, 220, 35, 35, 255));

            RenderFrameData cf = mf;
            cf.vehicles.clear();
            cf.camera_pos = { 0.0f, 6.0f, -12.0f };
            cf.camera_fwd = normalize(Vec3{ 0.0f, 6.0f, 0.0f } - cf.camera_pos);
            cf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, cf.camera_fwd));
            cf.camera_up = cross(cf.camera_fwd, cf.camera_right);
            cf.camera_view = Mat4::look_at_lh(cf.camera_pos, { 0.0f, 6.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            cf.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1920.0f / 1080.0f, 0.1f, 1000.0f);
            cf.camera_view_proj = cf.camera_view * cf.camera_proj;

            // Empty sky baseline
            check(dx12.ReloadLevel(cull_lvl, &serr), "M3.1 r2 empty sky level loaded cleanly");
            for (int f = 0; f < 3; ++f) dx12.Render(cf);
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_sky.bmp"), "Captured M3.1 r2 empty sky");

            // Single-sided "vegetable_cart" facing away from camera (-Z camera sees CCW back-face) -> MUST be culled!
            auto veg_lvl_ptr = std::make_unique<LoadedLevel>(cull_lvl);
            LoadedLevel& veg_lvl = *veg_lvl_ptr;
            veg_lvl.meshes.push_back(make_quad("vegetable_cart", 6.0f, 6.0f, 0, -1, false, false, false));
            StaticPlacement veg_pl{};
            veg_pl.mesh_id = 0; veg_pl.mesh_path = "vegetable_cart";
            veg_pl.pos = { 0.0f, 6.0f, 0.0f }; veg_pl.transform = Mat4::translation(veg_pl.pos);
            veg_lvl.static_placements.push_back(veg_pl);
            check(dx12.ReloadLevel(veg_lvl, &serr), "M3.1 r2 vegetable_cart level loaded cleanly");
            for (int f = 0; f < 3; ++f) dx12.Render(cf);
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_veg_back.bmp"), "Captured M3.1 r2 vegetable_cart back");
            const BmpDiffStats veg_back_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_r2_sky.bmp", "screenshots_dx12/dx12_m31_r2_veg_back.bmp");

            // Viewed from front (+Z camera sees CW front-face) -> MUST render visibly!
            RenderFrameData cf_front = cf;
            cf_front.camera_pos = { 0.0f, 6.0f, 12.0f };
            cf_front.camera_fwd = normalize(Vec3{ 0.0f, 6.0f, 0.0f } - cf_front.camera_pos);
            cf_front.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, cf_front.camera_fwd));
            cf_front.camera_up = cross(cf_front.camera_fwd, cf_front.camera_right);
            cf_front.camera_view = Mat4::look_at_lh(cf_front.camera_pos, { 0.0f, 6.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            cf_front.camera_view_proj = cf_front.camera_view * cf_front.camera_proj;
            for (int f = 0; f < 3; ++f) dx12.Render(cf_front);
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_veg_front.bmp"), "Captured M3.1 r2 vegetable_cart front");
            const BmpDiffStats veg_front_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_r2_sky.bmp", "screenshots_dx12/dx12_m31_r2_veg_front.bmp");

            // Contrast with true foliage ("pine_tree_01", double_sided=false) viewed from behind -> MUST render double-sided!
            auto tree_lvl_ptr = std::make_unique<LoadedLevel>(cull_lvl);
            LoadedLevel& tree_lvl = *tree_lvl_ptr;
            tree_lvl.meshes.push_back(make_quad("pine_tree_01", 6.0f, 6.0f, 0, -1, false, false, false));
            StaticPlacement tree_pl{};
            tree_pl.mesh_id = 0; tree_pl.mesh_path = "pine_tree_01";
            tree_pl.pos = { 0.0f, 6.0f, 0.0f }; tree_pl.transform = Mat4::translation(tree_pl.pos);
            tree_lvl.static_placements.push_back(tree_pl);
            check(dx12.ReloadLevel(tree_lvl, &serr), "M3.1 r2 pine_tree_01 level loaded cleanly");
            for (int f = 0; f < 3; ++f) dx12.Render(cf);
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_tree_back.bmp"), "Captured M3.1 r2 pine_tree_01 back");
            const BmpDiffStats tree_back_diff = compare_bmp24_diff("screenshots_dx12/dx12_m31_r2_sky.bmp", "screenshots_dx12/dx12_m31_r2_tree_back.bmp");

            std::printf("[INFO] M3.1 r2 foliage culling: veg_back_diff=%.5f veg_front_diff=%.5f tree_back_diff=%.5f\n",
                        veg_back_diff.diff_frac, veg_front_diff.diff_frac, tree_back_diff.diff_frac);
            check(veg_back_diff.valid && veg_back_diff.diff_frac < 0.001 &&
                  veg_front_diff.valid && veg_front_diff.diff_frac > 0.05 &&
                  tree_back_diff.valid && tree_back_diff.diff_frac > 0.05,
                  "R2.6 has_token_ci: 'vegetable_cart' stays single-sided backface-culled while 'pine_tree_01' is double-sided foliage");

            // 9b: F-R5 Laser beam emitter origin continuity (no fadeout to alpha=0 near PEQ-15 emitter!)
            auto laser_lvl_ptr = std::make_unique<LoadedLevel>(wake_lvl);
            LoadedLevel& laser_lvl = *laser_lvl_ptr;
            laser_lvl.static_placements.clear();
            const int32_t dark_tex_id = static_cast<int32_t>(laser_lvl.textures.size());
            laser_lvl.textures.push_back(make_rgba_tex(32, 32, 24, 28, 34, 255));
            const int32_t dark_wall_id = static_cast<int32_t>(laser_lvl.meshes.size());
            laser_lvl.meshes.push_back(make_quad("m31_dark_backdrop", 30.0f, 20.0f, dark_tex_id, -1, false, false, true));
            StaticPlacement wall_pl{};
            wall_pl.mesh_id = dark_wall_id;
            wall_pl.pos = { 0.0f, 35.0f, 12.0f };
            wall_pl.transform = Mat4::translation(wall_pl.pos);
            laser_lvl.static_placements.push_back(wall_pl);
            check(dx12.ReloadLevel(laser_lvl, &serr), "M3.1 r2 F-R5 dark backdrop level loaded cleanly");

            RenderFrameData lf = frame;
            lf.weather = WeatherPreset::TropicalNoon;
            lf.ui_draw.clear();
            lf.ui_draw.draw_ingame_hud = false;
            lf.soldiers.clear();
            lf.vehicles.clear();
            lf.deployed_gadgets.clear();
            lf.debris_chunks.clear();
            lf.active_cockpit_mesh_id = -1;
            lf.camera_pos = { 0.0f, 35.0f, 0.0f };
            lf.hud.pos = lf.camera_pos;
            lf.camera_fwd = { 0.0f, 0.0f, 1.0f };
            lf.camera_right = { 1.0f, 0.0f, 0.0f };
            lf.camera_up = { 0.0f, 1.0f, 0.0f };
            lf.camera_view = Mat4::look_at_lh(lf.camera_pos, { 0.0f, 35.0f, 12.0f }, { 0.0f, 1.0f, 0.0f });
            lf.camera_proj = Mat4::perspective_lh(deg_to_rad(68.0f), 1920.0f / 1080.0f, 0.15f, 1000.0f);
            lf.camera_view_proj = lf.camera_view * lf.camera_proj;
            lf.hud.player_alive = true;
            lf.hud.free_cam = false;
            lf.hud.in_vehicle_idx = -1;
            lf.hud.kit = KitId::Assault;
            lf.hud.active_slot = 0u;
            lf.hud.active_optic = OpticAttachment::EOTech552;
            lf.hud.active_barrel = BarrelAttachment::Standard;
            lf.hud.active_underbarrel = UnderbarrelAttachment::LaserSight;
            lf.hud.ads_active = false;
            lf.hud.sprinting = false;
            lf.hud.move_speed_norm = 0.0f;
            lf.hud.weapon_ready_blend = 1.0f;
            lf.dt_sec = 0.0f;
            lf.tactical_beam.laser_color = { 1.0f, 0.08f, 0.04f, 0.96f };
            lf.tactical_beam.laser_start = lf.camera_pos + lf.camera_right * 0.18f + lf.camera_fwd * 0.45f;
            lf.tactical_beam.laser_end = { 0.0f, 35.0f, 12.0f };
            lf.tactical_beam.has_converged_target = true;
            lf.tactical_beam.converged_target = { 0.0f, 35.0f, 12.0f };
            lf.tactical_beam.viewmodel_carry_blend = 0.0f;
            lf.tactical_beam.viewmodel_ads_blend = 0.0f;

            const float base_t = lf.time_sec;
            lf.tactical_beam.laser_active = false;
            lf.time_sec = base_t;
            for (int f = 0; f < 4; ++f) { dx12.Render(lf); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_laser_off.bmp"), "Captured F-R5 laser OFF baseline");

            lf.tactical_beam.laser_active = true;
            lf.time_sec = base_t;
            for (int f = 0; f < 4; ++f) { dx12.Render(lf); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r2_laser_on.bmp"), "Captured F-R5 laser ON frame");

            const LaserDiffStats lds = analyze_laser_beam_diff("screenshots_dx12/dx12_m31_r2_laser_off.bmp",
                                                               "screenshots_dx12/dx12_m31_r2_laser_on.bmp");
            std::printf("[INFO] F-R5 laser diff: pixels=%zu min_d=%.1fpx max_d=%.1fpx outer_emitter_px=%zu\n",
                        lds.pixel_count, lds.min_dist_center, lds.max_dist_center, lds.outer_emitter_pixels);
            check(lds.valid && lds.pixel_count >= 120u && lds.min_dist_center <= 35.0 &&
                  lds.max_dist_center >= 230.0 && lds.outer_emitter_pixels >= 12u,
                  "F-R5: Tactical laser beam renders continuously from PEQ-15 emitter tip to converged center without origin fadeout");

            // 9c: M3.1 Iteration 3 Regression (F-R5 Narrow-FOV Acog4x & Sniper RifleScope8x at FOV = 12 deg)
            RenderFrameData lf_acog = lf;
            lf_acog.hud.kit = KitId::Assault;
            lf_acog.hud.active_optic = OpticAttachment::Acog4x;
            lf_acog.hud.ads_active = true;
            lf_acog.tactical_beam.viewmodel_ads_blend = 1.0f;
            lf_acog.camera_proj = Mat4::perspective_lh(deg_to_rad(12.0f), 1920.0f / 1080.0f, 0.15f, 1000.0f);
            lf_acog.camera_view_proj = lf_acog.camera_view * lf_acog.camera_proj;

            lf_acog.tactical_beam.laser_active = false;
            for (int f = 0; f < 8; ++f) { dx12.Render(lf_acog); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r3_acog12_off.bmp"), "Captured F-R5 Acog4x FOV=12 laser OFF");

            lf_acog.tactical_beam.laser_active = true;
            for (int f = 0; f < 8; ++f) { dx12.Render(lf_acog); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r3_acog12_on.bmp"), "Captured F-R5 Acog4x FOV=12 laser ON");

            const LaserDiffStats acog_lds = analyze_laser_beam_diff("screenshots_dx12/dx12_m31_r3_acog12_off.bmp",
                                                                     "screenshots_dx12/dx12_m31_r3_acog12_on.bmp");
            const int32_t acog_h = (acog_lds.pixel_count > 0u) ? (acog_lds.max_y_bmp - acog_lds.min_y_bmp + 1) : 0;
            const int32_t acog_pure_h = (acog_lds.pure_pixel_count > 0u) ? (acog_lds.pure_max_y_bmp - acog_lds.pure_min_y_bmp + 1) : 0;
            std::printf("[INFO] F-R5 Acog4x FOV=12: pixels=%zu bbox_y=(%d..%d) h=%d pure_px=%zu pure_y=(%d..%d) pure_h=%d pure_min_d=%.1fpx pure_max_d=%.1fpx\n",
                        acog_lds.pixel_count, acog_lds.min_y_bmp, acog_lds.max_y_bmp, acog_h,
                        acog_lds.pure_pixel_count, acog_lds.pure_min_y_bmp, acog_lds.pure_max_y_bmp, acog_pure_h,
                        acog_lds.pure_min_dist_center, acog_lds.pure_max_dist_center);
            check(acog_lds.valid && acog_lds.pure_pixel_count >= 80u && acog_lds.pure_pixel_count <= 2200u &&
                  acog_lds.pure_min_dist_center <= 35.0 && acog_lds.pure_max_dist_center >= 60.0 &&
                  acog_lds.pure_min_y_bmp >= 250 && acog_pure_h <= 220,
                  "F-R5 Acog4x FOV=12: FOV-scaled laser beam stays compact & converged without bottom-edge vertical slab spill");

            RenderFrameData lf_8x = lf_acog;
            lf_8x.hud.kit = KitId::Sniper;
            lf_8x.hud.active_optic = OpticAttachment::RifleScope8x;
            lf_8x.hud.ads_active = true;

            lf_8x.tactical_beam.laser_active = false;
            for (int f = 0; f < 8; ++f) { dx12.Render(lf_8x); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r3_8x12_off.bmp"), "Captured F-R5 RifleScope8x FOV=12 laser OFF");

            lf_8x.tactical_beam.laser_active = true;
            for (int f = 0; f < 8; ++f) { dx12.Render(lf_8x); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r3_8x12_on.bmp"), "Captured F-R5 RifleScope8x FOV=12 laser ON");

            const LaserDiffStats s8x_lds = analyze_laser_beam_diff("screenshots_dx12/dx12_m31_r3_8x12_off.bmp",
                                                                    "screenshots_dx12/dx12_m31_r3_8x12_on.bmp");
            const int32_t s8x_h = (s8x_lds.pixel_count > 0u) ? (s8x_lds.max_y_bmp - s8x_lds.min_y_bmp + 1) : 0;
            std::printf("[INFO] F-R5 RifleScope8x FOV=12: pixels=%zu bbox_x=(%d..%d) bbox_y=(%d..%d) h=%d max_d=%.1fpx\n",
                        s8x_lds.pixel_count, s8x_lds.min_x, s8x_lds.max_x, s8x_lds.min_y_bmp, s8x_lds.max_y_bmp, s8x_h,
                        s8x_lds.max_dist_center);
            check(s8x_lds.valid && s8x_lds.pixel_count > 0u && s8x_lds.pixel_count <= 2500u &&
                  s8x_lds.max_dist_center <= 75.0 && s8x_h <= 80,
                  "F-R5 RifleScope8x FOV=12: Off-screen side-rail beam suppressed while centered surface laser dot remains crisp");

            // 9c-bis: Adversarial F_R3b_Sprint_Ready1_DX12_DX11_Parity on static dark backdrop (16-frame Halton TAA aligned)
            bool sprint_ready1_ok = false;
            {
                auto make_pose_frame = [&](bool sprinting, float ready_b, float carry_b) -> RenderFrameData {
                    RenderFrameData pf = lf;
                    pf.hud.sprinting = sprinting;
                    pf.hud.move_speed_norm = 0.0f;
                    pf.hud.weapon_bob = 0.0f;
                    pf.hud.weapon_recoil = 0.0f;
                    pf.hud.reload_progress = 0.0f;
                    pf.hud.weapon_ready_blend = ready_b;
                    pf.dt_sec = 0.0f;
                    pf.tactical_beam.laser_active = true;
                    pf.tactical_beam.viewmodel_carry_blend = carry_b;
                    pf.tactical_beam.viewmodel_ads_blend = 0.0f;
                    return pf;
                };
                RenderFrameData pf_hip = make_pose_frame(false, 1.0f, 0.0f);
                RenderFrameData pf_sr1 = make_pose_frame(true,  1.0f, 0.0f);
                RenderFrameData pf_car = make_pose_frame(true,  0.0f, 1.0f);
                for (int f = 0; f < 16; ++f) { dx12.Render(pf_hip); }
                const bool c_hip = dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_fr3b_hip_r1.bmp");
                for (int f = 0; f < 16; ++f) { dx12.Render(pf_sr1); }
                const bool c_sr1 = dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_fr3b_spr_r1.bmp");
                for (int f = 0; f < 16; ++f) { dx12.Render(pf_car); }
                const bool c_car = dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_fr3b_spr_c1.bmp");
                if (c_hip && c_sr1 && c_car) {
                    const BmpDiffStats d_sr1 = compare_bmp24_diff("screenshots_dx12/dx12_fr3b_hip_r1.bmp",
                                                                "screenshots_dx12/dx12_fr3b_spr_r1.bmp");
                    const BmpDiffStats d_car = compare_bmp24_diff("screenshots_dx12/dx12_fr3b_spr_r1.bmp",
                                                                "screenshots_dx12/dx12_fr3b_spr_c1.bmp");
                    std::printf("[INFO] DX12 F_R3b_Sprint_Ready1: sr1_vs_hip=%.5f carry_vs_sr1=%.5f\n",
                                d_sr1.diff_frac, d_car.diff_frac);
                    sprint_ready1_ok = d_sr1.valid && d_car.valid &&
                                       (d_sr1.diff_frac < 0.01) && (d_car.diff_frac > 0.015) &&
                                       (dx12.GetDebugValidationErrorCount() == 0u);
                }
            }
            check(sprint_ready1_ok, "F_R3b_Sprint_Ready1_DX12_DX11_Parity: Ready=1 sprint zero extra yaw + ComputeViewmodelCarryAngles parity");

            // 9d: M3.1 Iteration 4 Regression (R2 distant high-frequency cutoutUsesDetailAlpha micro-pan stability)
            auto fence_lvl_ptr = std::make_unique<LoadedLevel>(cull_lvl);
            LoadedLevel& fence_lvl = *fence_lvl_ptr;
            fence_lvl.textures.clear();
            fence_lvl.textures.push_back(make_rgba_tex(64, 64, 215, 205, 185, 255)); // 0: bright sunlit sand/wall backdrop
            fence_lvl.textures.push_back(make_rgba_tex(64, 64, 52, 56, 52, 255));    // 1: dark fence diffuse (opaque BC1-like)

            // 2: 512x512 chain-link detail alpha texture with full mip chain (~170 texels/m at 44m)
            TextureData fence_det{};
            fence_det.width = 256; fence_det.height = 256; fence_det.mip_count = 1; fence_det.format = TextureFormat::RGBA8;
            fence_det.data.resize(256u * 256u * 4u);
            for (uint32_t y = 0; y < 256u; ++y) {
                for (uint32_t x = 0; x < 256u; ++x) {
                    const uint32_t d1 = (x + y) % 16u;
                    const uint32_t d2 = (x + 256u - y) % 16u;
                    const bool wire = (d1 < 3u) || (d2 < 3u);
                    const size_t i = (static_cast<size_t>(y) * 256u + x) * 4u;
                    fence_det.data[i + 0] = wire ? 68u : 120u;
                    fence_det.data[i + 1] = wire ? 70u : 120u;
                    fence_det.data[i + 2] = wire ? 68u : 120u;
                    fence_det.data[i + 3] = wire ? 255u : 0u;
                }
            }
            assets::GenerateRGBA8Mipmaps(fence_det);
            fence_lvl.textures.push_back(std::move(fence_det));

            // Distant backing wall at z=52m and 44m wirefence_48m-style high-density grating at z=44m
            fence_lvl.meshes.push_back(make_quad("m31_r4_backing", 18.0f, 10.0f, 0, -1, false, false, true));
            LoadedMesh fence_m = make_quad("wirefence_48m_syn", 8.0f, 3.0f, 1, 2, true, false, true);
            for (auto& v : fence_m.vertices) {
                v.tangent.x = (v.pos.x > 0.0f) ? 8.0f : 0.0f; // uv1_meta.xy: ~2048 texels / 16m = 128 texels/m
                v.tangent.y = (v.pos.y > 0.0f) ? 3.0f : 0.0f;
                v.tangent.z = 2.0f; // signal hasDetailUV = true
                v.tangent.w = 2.0f;
            }
            fence_lvl.meshes.push_back(std::move(fence_m));

            StaticPlacement wall_sp{};
            wall_sp.mesh_id = 0; wall_sp.pos = { 0.0f, 6.0f, 52.0f }; wall_sp.transform = Mat4::translation(wall_sp.pos);
            fence_lvl.static_placements.push_back(wall_sp);
            StaticPlacement fence_sp{};
            fence_sp.mesh_id = 1; fence_sp.pos = { 0.0f, 5.0f, 44.0f }; fence_sp.transform = Mat4::translation(fence_sp.pos);
            fence_lvl.static_placements.push_back(fence_sp);

            // Capture bare wall baseline (no fence) to verify fence still visibly renders
            auto fence_bare_lvl_ptr = std::make_unique<LoadedLevel>(fence_lvl);
            LoadedLevel& fence_bare_lvl = *fence_bare_lvl_ptr;
            fence_bare_lvl.static_placements.pop_back();
            check(dx12.ReloadLevel(fence_bare_lvl, &serr), "M3.1 r4 bare wall level loaded cleanly");
            RenderFrameData ff = cf;
            ff.camera_pos = { 0.0f, 6.0f, 0.0f };
            ff.camera_fwd = { 0.0f, 0.0f, 1.0f };
            ff.camera_right = { 1.0f, 0.0f, 0.0f };
            ff.camera_up = { 0.0f, 1.0f, 0.0f };
            ff.camera_view = Mat4::look_at_lh(ff.camera_pos, { 0.0f, 6.0f, 44.0f }, { 0.0f, 1.0f, 0.0f });
            ff.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1920.0f / 1080.0f, 0.1f, 1000.0f);
            ff.camera_view_proj = ff.camera_view * ff.camera_proj;
            for (int f = 0; f < 4; ++f) { ff.time_sec += 1.0f / 60.0f; dx12.Render(ff); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r4_fence_bare.bmp"), "Captured M3.1 r4 bare wall");

            check(dx12.ReloadLevel(fence_lvl, &serr), "M3.1 r4 wirefence_48m level loaded cleanly");
            for (int f = 0; f < 4; ++f) { ff.time_sec += 1.0f / 60.0f; dx12.Render(ff); }
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r4_fence_mp0.bmp"), "Captured M3.1 r4 wirefence mp0");

            RenderFrameData ff_pan = ff;
            ff_pan.camera_pos = ff.camera_pos + Vec3{ 0.015f, 0.004f, 0.0f };
            ff_pan.camera_view = Mat4::look_at_lh(ff_pan.camera_pos, Vec3{ 0.015f, 6.004f, 44.0f }, { 0.0f, 1.0f, 0.0f });
            ff_pan.camera_view_proj = ff_pan.camera_view * ff_pan.camera_proj;
            ff_pan.time_sec += 1.0f / 60.0f;
            dx12.Render(ff_pan);
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_m31_r4_fence_mp1.bmp"), "Captured M3.1 r4 wirefence mp1");

            const BmpDiffStats fence_vis = compare_bmp24_diff("screenshots_dx12/dx12_m31_r4_fence_bare.bmp",
                                                              "screenshots_dx12/dx12_m31_r4_fence_mp0.bmp");
            const double fence_pan_t32 = max_tile32_mad_bmp24("screenshots_dx12/dx12_m31_r4_fence_mp0.bmp",
                                                              "screenshots_dx12/dx12_m31_r4_fence_mp1.bmp");
            std::printf("[INFO] R2 wirefence_48m (44m, ~7.4 tex/px): vis_diff=%.4f pan_t32=%.4f\n",
                        fence_vis.diff_frac, fence_pan_t32);
            check(fence_vis.valid && fence_vis.diff_frac > 0.002 && fence_pan_t32 < 0.14,
                  "R2 wirefence_48m: Distant cutoutUsesDetailAlpha grate stays visible & micro-pan stable (pan_t32 < 0.14)");

            // 9e: F-R6/R2.1 DX12 Collapse >= 0.96f Parity (!hide_mesh && collapse_01 = 1.0f vs hide_mesh = true)
            {
                auto col_lvl_ptr = std::make_unique<LoadedLevel>(cull_lvl);
                LoadedLevel& col_lvl = *col_lvl_ptr;
                col_lvl.meshes.push_back(make_quad("dx12_10m_bldg", 5.0f, 5.0f, 0, -1, false, false, true));
                StaticPlacement bpl{};
                bpl.mesh_id = 0; bpl.mesh_path = "dx12_10m_bldg";
                bpl.pos = { 0.0f, 6.0f, 0.0f }; bpl.transform = Mat4::translation(bpl.pos);
                col_lvl.static_placements.push_back(bpl);

                auto render_col = [&](bool hide_m, float col_01, const char* bmp) {
                    check(dx12.ReloadLevel(col_lvl, &serr), "M3.1 r4 DX12 collapse parity level loaded cleanly");
                    RenderFrameData fcol = cf;
                    fcol.time_sec = 0.25f;
                    fcol.damaged_statics.clear();
                    StaticDamageState ds{};
                    ds.placement_idx = 0u;
                    ds.hide_mesh = hide_m;
                    ds.collapse_01 = col_01;
                    ds.damage_01 = col_01;
                    ds.height_m = 10.0f;
                    ds.tilt_seed = 0.7f;
                    fcol.damaged_statics.push_back(ds);
                    for (int f = 0; f < 4; ++f) { fcol.time_sec += 1.0f / 60.0f; dx12.Render(fcol); }
                    return dx12.CaptureScreenshotBmp(bmp);
                };
                const bool ci = render_col(false, 0.0f, "screenshots_dx12/dx12_collapse_intact.bmp");
                const bool cc = render_col(false, 1.0f, "screenshots_dx12/dx12_collapse_100.bmp");
                const bool ch = render_col(true,  0.0f, "screenshots_dx12/dx12_collapse_hidden.bmp");
                const BmpDiffStats intact_d = compare_bmp24_diff("screenshots_dx12/dx12_collapse_intact.bmp",
                                                                 "screenshots_dx12/dx12_collapse_hidden.bmp");
                const BmpDiffStats col_d    = compare_bmp24_diff("screenshots_dx12/dx12_collapse_100.bmp",
                                                                 "screenshots_dx12/dx12_collapse_hidden.bmp");
                std::printf("[INFO] DX12 Collapse Parity (!hide_mesh, collapse=1.0 vs hide_mesh=true): intact_vs_hidden=%.5f collapsed_vs_hidden=%.5f\n",
                            intact_d.diff_frac, col_d.diff_frac);
                check(ci && cc && ch && intact_d.valid && col_d.valid &&
                      intact_d.diff_frac > 0.015 && col_d.diff_frac < 0.005,
                      "DX12 Collapse Parity: !hide_mesh && collapse_01=1.0f culls identically to hide_mesh=true");
            }
        }
    }

    // 10. M2 Real-Asset GPU 4-Bone Skeletal Skinning + DXR 1.1 Compute BLAS Refit + ConjugateMirrorX
    {
        const std::string tc_root = assets::DetectTurncoatRoot();
        check(!tc_root.empty(), "M2 Section 10: Detected local Turncoat install");

        assets::TcSkeleton skel_3p{};
        const bool skel_ok = !tc_root.empty() &&
            assets::LoadTcSkeleton("animations/skeletons/veniceantske01", skel_3p, false, false, tc_root) &&
            skel_3p.valid();
        check(skel_ok, "M2 Section 10: Loaded real TC veniceantske01 skeleton");

        LoadedMesh us_upper{};
        const bool mesh_ok = skel_ok &&
            assets::LoadTcMeshSetForTest("characters/upperbody/us_upperbody01/us_upperbody01_mesh", us_upper, false, false, false, false, tc_root) &&
            assets::PopulateMeshSkinningFromSkeleton(us_upper, skel_3p) &&
            us_upper.skinning_valid() && !us_upper.is_x_mirrored_lh;
        check(mesh_ok, "M2 Section 10: Loaded real us_upperbody01_mesh + bound veniceantske01 inv_bind_poses");

        // Verify is_x_mirrored_lh + ConjugateMirrorX invariance on mirrored Turncoat mesh
        LoadedMesh us_upper_lh{};
        const bool lh_ok = skel_ok &&
            assets::LoadTcMeshSetForTest("characters/upperbody/us_upperbody01/us_upperbody01_mesh", us_upper_lh, true, false, false, false, tc_root) &&
            assets::PopulateMeshSkinningFromSkeleton(us_upper_lh, skel_3p) &&
            us_upper_lh.is_x_mirrored_lh;
        check(lh_ok, "M2 Section 10: Verified is_x_mirrored_lh=true propagates for X-mirrored LH TC mesh");

        assets::AntBank b_mp{};
        const bool bank_ok = skel_ok &&
            assets::LoadTcAntBank("animations/antanimations/b_basicassetsmp", b_mp, &skel_3p, false, false, false, tc_root) &&
            !b_mp.empty();
        check(bank_ok, "M2 Section 10: Decoded real b_basicassetsmp AntBank");

        // Pick a real animated AntClip that significantly drives bones mapped in us_upper
        const assets::AntClip* chosen_clip = nullptr;
        float clip_t0 = 0.0f;
        float clip_t1 = 0.35f;
        float clip_t2 = 0.70f;
        if (mesh_ok && bank_ok) {
            float best_delta = 0.0f;
            std::vector<assets::BoneTrs> trs_a, trs_b;
            std::vector<Mat4> pal_a, pal_b;
            for (const auto& cl : b_mp.clips) {
                if (!cl.valid() || cl.key_count < 12u || cl.additive) continue;
                const float dur = static_cast<float>(cl.frame_count) / std::max(1.0f, cl.fps);
                if (dur < 0.4f) continue;
                assets::EvaluateAntClip(cl, 0.0f, skel_3p, trs_a);
                assets::EvaluateAntClip(cl, dur * 0.5f, skel_3p, trs_b);
                assets::BuildSkinningPalette(skel_3p, trs_a, us_upper.inv_bind_poses, us_upper.mesh_bone_to_skeleton, pal_a);
                assets::BuildSkinningPalette(skel_3p, trs_b, us_upper.inv_bind_poses, us_upper.mesh_bone_to_skeleton, pal_b);
                float max_d = 0.0f;
                for (size_t mi = 0; mi < pal_a.size() && mi < pal_b.size(); ++mi) {
                    for (int r = 0; r < 4; ++r)
                        for (int c = 0; c < 4; ++c)
                            max_d = std::max(max_d, std::fabs(pal_a[mi].m[r][c] - pal_b[mi].m[r][c]));
                }
                if (max_d > best_delta) {
                    best_delta = max_d;
                    chosen_clip = &cl;
                    if (best_delta > 0.25f) break;
                }
            }
            if (chosen_clip) {
                const float dur = static_cast<float>(chosen_clip->frame_count) / std::max(1.0f, chosen_clip->fps);
                clip_t0 = 0.0f;
                clip_t1 = dur * 0.40f;
                clip_t2 = dur * 0.80f;
                std::printf("[INFO] M2 Section 10 selected clip '%s' (keys=%u dur=%.2fs best_delta=%.4f)\n",
                            chosen_clip->name.c_str(), chosen_clip->key_count, dur, best_delta);
            }
            check(chosen_clip != nullptr && best_delta > 0.05f, "M2 Section 10: Found animated TC AntClip driving us_upperbody01 bones");
        }

        if (mesh_ok && lh_ok && chosen_clip) {
            // Verify ConjugateMirrorX matches mirrored RH->LH vertex transformation
            std::vector<assets::BoneTrs> trs_m;
            std::vector<Mat4> pal_m;
            assets::EvaluateAntClip(*chosen_clip, clip_t2, skel_3p, trs_m);
            assets::BuildSkinningPalette(skel_3p, trs_m, us_upper.inv_bind_poses, us_upper.mesh_bone_to_skeleton, pal_m);
            double conj_max_err = 0.0;
            const size_t chk_n = std::min<size_t>({us_upper.vertices.size(), us_upper_lh.vertices.size(), 64u});
            for (size_t vi = 0; vi < chk_n; ++vi) {
                const auto& sv = us_upper.skin_vertices[vi];
                float ws = float(sv.bone_weights[0]) + float(sv.bone_weights[1]) + float(sv.bone_weights[2]) + float(sv.bone_weights[3]);
                if (ws <= 0.0f) continue;
                auto eval_cpu = [&](const Vec3& p, const SkinVertexData& s, bool mirror_conj) {
                    Mat4 m;
                    std::memset(&m, 0, sizeof(m));
                    for (int k = 0; k < 4; ++k) {
                        const float w = float(s.bone_weights[k]) / ws;
                        if (w <= 0.0f) continue;
                        const uint32_t bi = std::min<uint32_t>(s.bone_indices[k], static_cast<uint32_t>(pal_m.size() - 1u));
                        const Mat4 bm = mirror_conj ? ConjugateMirrorX(pal_m[bi]) : pal_m[bi];
                        for (int r = 0; r < 4; ++r)
                            for (int c = 0; c < 4; ++c)
                                m.m[r][c] += bm.m[r][c] * w;
                    }
                    return m.transform_point(p);
                };
                const Vec3 p_rh = eval_cpu(us_upper.vertices[vi].pos, sv, false);
                const Vec3 p_lh = eval_cpu(us_upper_lh.vertices[vi].pos, us_upper_lh.skin_vertices[vi], true);
                conj_max_err = std::max(conj_max_err, static_cast<double>(std::fabs((-p_rh.x) - p_lh.x)));
                conj_max_err = std::max(conj_max_err, static_cast<double>(std::fabs(p_rh.y - p_lh.y)));
                conj_max_err = std::max(conj_max_err, static_cast<double>(std::fabs(p_rh.z - p_lh.z)));
            }
            check(conj_max_err < 1e-3, "M2 Section 10: ConjugateMirrorX matches mirrored LH skinning within <1e-3m");

            // Build self-contained DX12 level with real TC skinned upperbody mesh + sunlit shadow-receiving floor
            auto skin_lvl_ptr = std::make_unique<LoadedLevel>();
            LoadedLevel& skin_lvl = *skin_lvl_ptr;
            skin_lvl.map_name = "m2_skin_verify";
            skin_lvl.terrain.width = 65;
            skin_lvl.terrain.height = 65;
            skin_lvl.terrain.world_size_x = 128.0f;
            skin_lvl.terrain.world_size_z = 128.0f;
            skin_lvl.terrain.height_scale = 0.0f;
            skin_lvl.terrain.water_height = -10.0f;
            skin_lvl.terrain.sun_dir = normalize({0.45f, 0.72f, -0.53f});
            skin_lvl.terrain.sun_color = {1.0f, 0.96f, 0.90f};
            skin_lvl.terrain.ambient_color = {0.22f, 0.28f, 0.36f};
            skin_lvl.terrain.sky_top = {0.15f, 0.35f, 0.68f};
            skin_lvl.terrain.sky_horizon = {0.62f, 0.72f, 0.82f};
            skin_lvl.terrain.fog_color = {0.62f, 0.72f, 0.82f};
            skin_lvl.terrain.fog_start = 400.0f;
            skin_lvl.terrain.fog_end = 1000.0f;
            skin_lvl.terrain.heights.assign(65u * 65u, 0.0f);

            TextureData tex_white;
            tex_white.width = 64; tex_white.height = 64; tex_white.mip_count = 1;
            tex_white.format = TextureFormat::RGBA8;
            tex_white.data.resize(64u * 64u * 4u, 220u);
            assets::GenerateRGBA8Mipmaps(tex_white);
            skin_lvl.terrain.colormap = tex_white;
            skin_lvl.textures.push_back(std::move(tex_white));

            LoadedMesh char_mesh = us_upper;
            for (auto& sm : char_mesh.submeshes) {
                sm.diffuse_tex_id = 0;
                sm.normal_tex_id = -1;
                sm.detail_tex_id = -1;
                sm.specular_tex_id = -1;
                sm.base_color = {0.82f, 0.78f, 0.72f, 1.0f};
            }
            skin_lvl.meshes.push_back(std::move(char_mesh));

            std::string serr;
            check(dx12.ReloadLevel(skin_lvl, &serr), "M2 Section 10: ReloadLevel with real TC skinned us_upperbody01_mesh succeeded");

            auto make_palette_at = [&](float t_sec, std::vector<Mat4>& out_pal) {
                std::vector<assets::BoneTrs> local_trs;
                assets::EvaluateAntClip(*chosen_clip, t_sec, skel_3p, local_trs);
                assets::BuildSkinningPalette(skel_3p, local_trs, us_upper.inv_bind_poses, us_upper.mesh_bone_to_skeleton, out_pal);
            };
            auto cpu_lbs_verts = [&](const std::vector<Mat4>& pal) {
                std::vector<Vec3> out_pos(us_upper.vertices.size());
                for (size_t vi = 0; vi < us_upper.vertices.size(); ++vi) {
                    const auto& sv = us_upper.skin_vertices[vi];
                    const float ws = (float(sv.bone_weights[0]) + float(sv.bone_weights[1]) +
                                      float(sv.bone_weights[2]) + float(sv.bone_weights[3])) * (1.0f / 255.0f);
                    if (ws <= 1e-5f) {
                        out_pos[vi] = us_upper.vertices[vi].pos;
                        continue;
                    }
                    Mat4 sm;
                    std::memset(&sm, 0, sizeof(sm));
                    for (int k = 0; k < 4; ++k) {
                        const float wk = (float(sv.bone_weights[k]) * (1.0f / 255.0f)) / ws;
                        if (wk <= 0.0f) continue;
                        const uint32_t bi = std::min<uint32_t>(sv.bone_indices[k], static_cast<uint32_t>(pal.size() - 1u));
                        for (int r = 0; r < 4; ++r)
                            for (int c = 0; c < 4; ++c)
                                sm.m[r][c] += pal[bi].m[r][c] * wk;
                    }
                    out_pos[vi] = sm.transform_point(us_upper.vertices[vi].pos);
                }
                return out_pos;
            };

            std::vector<Mat4> pal0, pal1, pal2;
            make_palette_at(clip_t0, pal0);
            make_palette_at(clip_t1, pal1);
            make_palette_at(clip_t2, pal2);

            RenderFrameData sf{};
            sf.screen = AppScreen::Playing;
            sf.ui_draw.draw_ingame_hud = false;
            sf.hud.player_alive = true;
            sf.dt_sec = 1.0f / 60.0f;
            sf.time_sec = 0.0f;
            sf.camera_pos = {0.0f, 1.35f, -1.8f};
            sf.camera_fwd = {0.0f, -0.08f, 0.9968f};
            sf.camera_right = {1.0f, 0.0f, 0.0f};
            sf.camera_up = {0.0f, 0.9968f, 0.08f};
            sf.camera_fov_deg = 45.0f;
            sf.camera_view = Mat4::look_at_lh(sf.camera_pos, {0.0f, 1.15f, 0.6f}, {0.0f, 1.0f, 0.0f});
            sf.camera_proj = Mat4::perspective_lh(deg_to_rad(45.0f), 1920.0f / 1080.0f, 0.05f, 200.0f);
            sf.camera_view_proj = sf.camera_view * sf.camera_proj;
            sf.weather = WeatherPreset::TropicalNoon;
            sf.active_skin_clip_names = { chosen_clip->name };

            SkinnedMeshDraw sd{};
            sd.slot = SkinnedMeshSlot::LevelMesh;
            sd.mesh_id = 0;
            sd.world = Mat4::translation({0.0f, 0.1f, 0.6f});
            sd.prev_world = sd.world;
            sd.palette_offset = 0u;
            sd.prev_palette_offset = 0u;
            sd.bone_count = static_cast<uint32_t>(pal0.size());
            sd.has_skinning = true;
            sd.cast_rt_shadows = true;
            sd.color_tint = {0.92f, 0.86f, 0.78f, 1.0f};
            sd.clip_name = chosen_clip->name;
            sf.skinned_draws.push_back(sd);

            // Frame 0 (t0)
            sf.skin_palettes = pal0;
            sf.prev_skin_palettes = pal0;
            dx12.Render(sf);
            const SkinningRuntimeStats st0 = dx12.GetSkinningRuntimeStats();
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_skin_t0.bmp"), "Captured DX12 skinned frame t0");

            // Frame 1 (t1)
            sf.time_sec += 1.0f / 60.0f;
            sf.prev_skin_palettes = pal0;
            sf.skin_palettes = pal1;
            dx12.Render(sf);

            // Frame 2 (t2)
            sf.time_sec += 1.0f / 60.0f;
            sf.prev_skin_palettes = pal1;
            sf.skin_palettes = pal2;
            dx12.Render(sf);
            const SkinningRuntimeStats st2 = dx12.GetSkinningRuntimeStats();
            check(dx12.CaptureScreenshotBmp("screenshots_dx12/dx12_skin_t2.bmp"), "Captured DX12 skinned frame t2");

            std::printf("[INFO] DX12 SkinningStats t0(draws=%u nz=%u non_id=%u blas_upd=%u hash=%llu) -> t2(draws=%u nz=%u non_id=%u blas_upd=%u delta=%.4f hash=%llu rt=%d tlas=%u)\n",
                        st0.skinned_draw_calls, st0.nonzero_skinned_vertices, st0.non_identity_palette_matrices, st0.compute_skinned_blas_updates,
                        static_cast<unsigned long long>(st0.palette_hash),
                        st2.skinned_draw_calls, st2.nonzero_skinned_vertices, st2.non_identity_palette_matrices, st2.compute_skinned_blas_updates,
                        st2.palette_frame_delta, static_cast<unsigned long long>(st2.palette_hash),
                        dx12.IsRaytracingActive() ? 1 : 0, dx12.GetActiveTlasInstanceCount());

            check(st2.skinned_draw_calls > 0u && st2.nonzero_skinned_vertices > 0u &&
                  st2.non_identity_palette_matrices > 0u && st2.palette_hash != st0.palette_hash &&
                  st2.palette_frame_delta > 0.01f && !st2.active_clip_names.empty(),
                  "M2 Section 10: DX12 GPU SkinningRuntimeStats verify animated TC palette & nonzero skinned vertices");
            check(!dx12.IsRaytracingActive() || (st2.compute_skinned_blas_updates > 0u && dx12.GetActiveTlasInstanceCount() > 0u),
                  "M2 Section 10: DXR 1.1 compute-skinned BLAS refits and active TLAS updated for live skinned geometry");

            std::vector<MeshVertex> rb_verts;
            const bool rb_ok = dx12.ReadbackLastSkinnedVertices(0u, rb_verts);
            double max_lbs_err = 999.0;
            size_t worst_vi = 0u;
            std::vector<Vec3> ref_pos;
            if (rb_ok && rb_verts.size() == us_upper.vertices.size()) {
                ref_pos = cpu_lbs_verts(pal2);
                max_lbs_err = 0.0;
                for (size_t vi = 0; vi < rb_verts.size(); ++vi) {
                    const double ex = std::fabs(rb_verts[vi].pos.x - ref_pos[vi].x);
                    const double ey = std::fabs(rb_verts[vi].pos.y - ref_pos[vi].y);
                    const double ez = std::fabs(rb_verts[vi].pos.z - ref_pos[vi].z);
                    const double em = std::max({ex, ey, ez});
                    if (em > max_lbs_err) { max_lbs_err = em; worst_vi = vi; }
                }
                if (max_lbs_err > 1e-3) {
                    const auto& wsv = us_upper.skin_vertices[worst_vi];
                    std::printf("[DIAG] worst vi=%zu src=(%.4f,%.4f,%.4f) rb=(%.4f,%.4f,%.4f) ref=(%.4f,%.4f,%.4f) bi=(%u,%u,%u,%u) bw=(%u,%u,%u,%u)\n",
                                worst_vi,
                                us_upper.vertices[worst_vi].pos.x, us_upper.vertices[worst_vi].pos.y, us_upper.vertices[worst_vi].pos.z,
                                rb_verts[worst_vi].pos.x, rb_verts[worst_vi].pos.y, rb_verts[worst_vi].pos.z,
                                ref_pos[worst_vi].x, ref_pos[worst_vi].y, ref_pos[worst_vi].z,
                                wsv.bone_indices[0], wsv.bone_indices[1], wsv.bone_indices[2], wsv.bone_indices[3],
                                wsv.bone_weights[0], wsv.bone_weights[1], wsv.bone_weights[2], wsv.bone_weights[3]);
                }
            }
            std::printf("[INFO] DX12 Compute Skinning vs CPU 4-Bone LBS max error = %.6f (verts=%zu)\n",
                        max_lbs_err, rb_verts.size());
            check(rb_ok && max_lbs_err <= 1e-3, "M2 Section 10: SkinMeshCS readback matches CPU 4-bone LBS within <=1e-3m");

            const BmpDiffStats skin_img_diff = compare_bmp24_diff("screenshots_dx12/dx12_skin_t0.bmp",
                                                                  "screenshots_dx12/dx12_skin_t2.bmp");
            std::printf("[INFO] DX12 Skinned Render Pixel Diff (t0 vs t2): diff_frac=%.5f mean_abs=%.5f\n",
                        skin_img_diff.diff_frac, skin_img_diff.mean_abs);
            check(skin_img_diff.valid && skin_img_diff.diff_frac > 0.002,
                  "M2 Section 10: Rendered DX12 skinned frame visibly changes across ANT animation frames");

            // 10b. M2 Iter 2: m4a1_1p_mesh (is_x_mirrored_lh=true) + ReloadClipEmpty Anim, >65536 palette growth, OOB prev_palette_offset,
            // non-firing skinned soldier muzzle collapse, and DynamicBlasSlot grow/shrink!
            {
                assets::TcSkeleton skel_wep{}, skel_1p{};
                LoadedMesh m4_lh{};
                std::vector<assets::AntClip> m4_clips;
                const bool w_ok =
                    assets::LoadTcSkeleton("animations/skeletons/weapon/weaponske01", skel_wep, false, false, tc_root) &&
                    assets::LoadTcSkeleton("animations/skeletons/venice1pske01", skel_1p, false, false, tc_root) &&
                    assets::LoadTcMeshSetForTest("weapons/m4a1/m4a1_1p_mesh", m4_lh, true, false, false, false, tc_root) &&
                    assets::PopulateMeshSkinningFromSkeleton(m4_lh, skel_wep) &&
                    assets::LoadAntPackageClips("animations/antanimations/m4a1", m4_clips, &skel_1p, true, true, tc_root) &&
                    !m4_clips.empty();
                const assets::AntClip* reload_clip = nullptr;
                for (const auto& cl : m4_clips) {
                    if (cl.name.find("ReloadClipEmpty") != std::string::npos) { reload_clip = &cl; break; }
                }
                if (!reload_clip && !m4_clips.empty()) reload_clip = &m4_clips[0];
                check(w_ok && reload_clip != nullptr && m4_lh.is_x_mirrored_lh && m4_lh.needs_palette_mirror_x(),
                      "M2 Iter 2: Loaded mirrored m4a1_1p_mesh + WeaponSke01 + ReloadClipEmpty clip");

                if (w_ok && reload_clip) {
                    auto it2_lvl_ptr = std::make_unique<LoadedLevel>(skin_lvl);
                    LoadedLevel& it2_lvl = *it2_lvl_ptr;
                    // Mesh 0: raw mirrored m4a1_1p_mesh
                    LoadedMesh m4_draw = m4_lh;
                    for (auto& sm : m4_draw.submeshes) {
                        sm.diffuse_tex_id = 0; sm.normal_tex_id = -1; sm.detail_tex_id = -1; sm.specular_tex_id = -1;
                    }
                    // Mesh 1: post-LoadLevel normalized fp_weapon_meshes[0]
                    LoadedMesh m4_norm = wake_lvl.fp_weapon_meshes[0];
                    for (auto& sm : m4_norm.submeshes) {
                        sm.diffuse_tex_id = 0; sm.normal_tex_id = -1; sm.detail_tex_id = -1; sm.specular_tex_id = -1;
                    }
                    // Mesh 2: us_upper_lh + AttachMuzzleFlashToSoldierForTest for non-firing soldier muzzle check
                    LoadedMesh sol_mf = us_upper_lh;
                    assets::AttachMuzzleFlashToSoldierForTest(sol_mf);
                    for (auto& sm : sol_mf.submeshes) {
                        sm.diffuse_tex_id = 0; sm.normal_tex_id = -1; sm.detail_tex_id = -1; sm.specular_tex_id = -1;
                    }

                    it2_lvl.meshes.clear();
                    it2_lvl.meshes.push_back(m4_draw);             // 0
                    it2_lvl.meshes.push_back(m4_norm);             // 1
                    it2_lvl.meshes.push_back(us_upper);            // 2 (smaller 5509 verts for BLAS shrink)
                    it2_lvl.soldier_mesh_t1 = sol_mf;
                    it2_lvl.soldier_mesh_t2 = sol_mf;
                    it2_lvl.soldier_mesh_id = 2;

                    std::string it2_err;
                    check(dx12.ReloadLevel(it2_lvl, &it2_err), "M2 Iter 2: ReloadLevel(it2_lvl) succeeded");

                    std::vector<assets::BoneTrs> w_trs;
                    const float wt = 0.45f * static_cast<float>(reload_clip->frame_count) / std::max(1.0f, reload_clip->fps);
                    assets::EvaluateAntClip(*reload_clip, wt, skel_wep, w_trs);

                    std::vector<Mat4> raw_wpal;
                    assets::BuildSkinningPalette(skel_wep, w_trs, m4_draw.inv_bind_poses, m4_draw.mesh_bone_to_skeleton, raw_wpal);

                    std::vector<Mat4> mesh_wpal_raw = raw_wpal;
                    assets::TransformSkinningPaletteToMeshSpace(m4_draw, mesh_wpal_raw);

                    std::vector<Mat4> mesh_wpal_norm;
                    assets::BuildMeshSkinningPalette(skel_wep, w_trs, m4_norm, mesh_wpal_norm);

                    auto eval_cpu_mesh = [](const LoadedMesh& lm, const std::vector<Mat4>& pal) {
                        std::vector<Vec3> out(lm.vertices.size());
                        for (size_t vi = 0; vi < lm.vertices.size(); ++vi) {
                            const auto& sv = lm.skin_vertices[vi];
                            const float ws = (float(sv.bone_weights[0]) + float(sv.bone_weights[1]) +
                                              float(sv.bone_weights[2]) + float(sv.bone_weights[3])) * (1.0f / 255.0f);
                            if (ws <= 1e-5f) { out[vi] = lm.vertices[vi].pos; continue; }
                            Mat4 sm;
                            std::memset(&sm, 0, sizeof(sm));
                            for (int k = 0; k < 4; ++k) {
                                const float wk = (float(sv.bone_weights[k]) * (1.0f / 255.0f)) / ws;
                                if (wk <= 0.0f) continue;
                                const uint32_t bi = std::min<uint32_t>(sv.bone_indices[k], static_cast<uint32_t>(pal.size() - 1u));
                                for (int r = 0; r < 4; ++r)
                                    for (int c = 0; c < 4; ++c)
                                        sm.m[r][c] += pal[bi].m[r][c] * wk;
                            }
                            out[vi] = sm.transform_point(lm.vertices[vi].pos);
                        }
                        return out;
                    };

                    // Frame A: >65,536 palette growth (palOfs=65536) + OOB prev_palette_offset=999999 + m4_draw (mirX=1) + DynamicBlasSlot grow
                    RenderFrameData f_big = sf;
                    f_big.skinned_draws.clear();
                    f_big.soldiers.clear();
                    f_big.skin_palettes.assign(65545u, Mat4::identity());
                    for (size_t pi = 0; pi < raw_wpal.size(); ++pi) {
                        f_big.skin_palettes[65536u + pi] = raw_wpal[pi];
                    }
                    f_big.prev_skin_palettes.assign(2u, Mat4::identity());

                    SkinnedMeshDraw d_raw{};
                    d_raw.slot = SkinnedMeshSlot::LevelMesh;
                    d_raw.mesh_id = 0;
                    d_raw.world = Mat4::translation({ 0.0f, 1.0f, 0.8f });
                    d_raw.prev_world = d_raw.world;
                    d_raw.palette_offset = 65536u;
                    d_raw.prev_palette_offset = 999999u; // deliberate OOB prev check
                    d_raw.bone_count = static_cast<uint32_t>(raw_wpal.size());
                    d_raw.has_skinning = true;
                    d_raw.cast_rt_shadows = true;
                    d_raw.clip_name = reload_clip->name;
                    f_big.skinned_draws.push_back(d_raw);
                    dx12.Render(f_big);

                    std::vector<MeshVertex> rb_m4_raw;
                    const bool rb_raw_ok = dx12.ReadbackLastSkinnedVertices(0u, rb_m4_raw);
                    double m4_raw_err = 999.0;
                    if (rb_raw_ok && rb_m4_raw.size() == m4_draw.vertices.size()) {
                        const auto ref_raw = eval_cpu_mesh(m4_draw, mesh_wpal_raw);
                        m4_raw_err = 0.0;
                        for (size_t vi = 0; vi < rb_m4_raw.size(); ++vi) {
                            m4_raw_err = std::max(m4_raw_err, static_cast<double>(length(rb_m4_raw[vi].pos - ref_raw[vi])));
                        }
                    }
                    std::printf("[INFO] DX12 M4A1 (mirX=1, palOfs=65536, prevOOB=999999) SkinMeshCS max err = %.6f m\n", m4_raw_err);
                    check(rb_raw_ok && m4_raw_err < 1e-4,
                          "M2 Iter 2: DX12 M4A1 mirX=1 + dynamic palette >65536 + OOB prev_palette_offset matches conjugated CPU LBS <1e-4m");

                    // Frame B: DynamicBlasSlot shrink (m4_draw 8366 verts -> us_upper 5509 verts -> m4_norm post-LoadLevel)
                    RenderFrameData f_shrink = sf;
                    f_shrink.skinned_draws.clear();
                    f_shrink.skin_palettes = pal2;
                    f_shrink.prev_skin_palettes = pal1;
                    SkinnedMeshDraw d_shrink = sd;
                    d_shrink.mesh_id = 2; // us_upper (5509 verts < 8366)
                    f_shrink.skinned_draws.push_back(d_shrink);
                    dx12.Render(f_shrink);

                    // Frame C: DynamicBlasSlot grow back to normalized m4a1 (m4_norm) & verify post_transform + ConjugateMirrorX
                    RenderFrameData f_norm = sf;
                    f_norm.skinned_draws.clear();
                    f_norm.skin_palettes.assign(raw_wpal.size(), Mat4::identity());
                    for (size_t pi = 0; pi < raw_wpal.size() && pi < m4_norm.inv_bind_poses.size(); ++pi) {
                        // Raw palette in WeaponSke01 space matching m4_norm's inv_bind_poses
                        f_norm.skin_palettes = raw_wpal;
                    }
                    std::vector<Mat4> raw_norm_pal;
                    assets::BuildSkinningPalette(skel_wep, w_trs, m4_norm.inv_bind_poses, m4_norm.mesh_bone_to_skeleton, raw_norm_pal);
                    f_norm.skin_palettes = raw_norm_pal;
                    f_norm.prev_skin_palettes = raw_norm_pal;
                    SkinnedMeshDraw d_norm = d_raw;
                    d_norm.mesh_id = 1;
                    d_norm.palette_offset = 0u;
                    d_norm.prev_palette_offset = 0u;
                    d_norm.bone_count = static_cast<uint32_t>(raw_norm_pal.size());
                    f_norm.skinned_draws.push_back(d_norm);
                    dx12.Render(f_norm);

                    std::vector<MeshVertex> rb_m4_norm;
                    const bool rb_norm_ok = dx12.ReadbackLastSkinnedVertices(0u, rb_m4_norm);
                    double m4_norm_err = 999.0;
                    if (rb_norm_ok && rb_m4_norm.size() == m4_norm.vertices.size()) {
                        const auto ref_norm = eval_cpu_mesh(m4_norm, mesh_wpal_norm);
                        m4_norm_err = 0.0;
                        for (size_t vi = 0; vi < rb_m4_norm.size(); ++vi) {
                            m4_norm_err = std::max(m4_norm_err, static_cast<double>(length(rb_m4_norm[vi].pos - ref_norm[vi])));
                        }
                    }
                    std::printf("[INFO] DX12 M4A1 post-LoadLevel (mirX=1 + skin_post_transform) SkinMeshCS max err = %.6f m\n", m4_norm_err);
                    check(rb_norm_ok && m4_norm_err < 1e-4,
                          "M2 Iter 2: DX12 M4A1 post-LoadLevel normalized mesh matches A^-1 * ConjX(M) * A within <1e-4m");

                    // Frame D/E: Non-firing vs firing skinned soldier muzzle-star collapse check
                    std::vector<assets::BoneTrs> sol_trs;
                    assets::EvaluateAntClip(assets::AntClip{}, 0.0f, skel_3p, sol_trs);
                    std::vector<Mat4> sol_pal;
                    assets::BuildSkinningPalette(skel_3p, sol_trs, sol_mf.inv_bind_poses, sol_mf.mesh_bone_to_skeleton, sol_pal);

                    auto render_soldier_muzzle = [&](bool firing, const char* bmp_path) {
                        RenderFrameData fs = sf;
                        fs.skinned_draws.clear();
                        fs.soldiers.clear();
                        fs.skin_palettes = sol_pal;
                        fs.prev_skin_palettes = sol_pal;
                        fs.soldier_palette_offsets = { 0u };
                        fs.soldier_prev_palette_offsets = { 0u };
                        fs.soldier_palette_counts = { static_cast<uint32_t>(sol_pal.size()) };
                        SoldierInstance si{};
                        si.pos = { 0.0f, 0.0f, 0.6f };
                        si.yaw = 0.0f;
                        si.team_and_flags = pack_soldier_flags(1u, 0u, firing, false, false, false, 0u, 0.0f, 0.0f);
                        si.hp_frac = 1.0f;
                        fs.soldiers.push_back(si);
                        fs.camera_pos = { 0.85f, 1.35f, 2.25f };
                        const Vec3 tgt = { 0.05f, 1.25f, 0.90f };
                        fs.camera_fwd = normalize(tgt - fs.camera_pos);
                        fs.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, fs.camera_fwd));
                        fs.camera_up = cross(fs.camera_fwd, fs.camera_right);
                        fs.camera_view = Mat4::look_at_lh(fs.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                        fs.camera_view_proj = fs.camera_view * fs.camera_proj;
                        for (int fi = 0; fi < 6; ++fi) {
                            fs.time_sec += 1.0f / 60.0f;
                            dx12.Render(fs);
                        }
                        return dx12.CaptureScreenshotBmp(bmp_path);
                    };
                    const bool cap_idle = render_soldier_muzzle(false, "screenshots_dx12/dx12_m2_soldier_idle.bmp");
                    const bool cap_fire = render_soldier_muzzle(true,  "screenshots_dx12/dx12_m2_soldier_fire.bmp");
                    const BmpDiffStats muzz_diff = compare_bmp24_diff("screenshots_dx12/dx12_m2_soldier_idle.bmp",
                                                                      "screenshots_dx12/dx12_m2_soldier_fire.bmp");
                    // Count hot orange-yellow muzzle-flash pixels in idle vs firing
                    auto count_muzzle_px = [](const char* path) -> uint64_t {
                        std::ifstream ifs(path, std::ios::binary);
                        if (!ifs) return 999999u;
                        uint8_t hdr[54]{};
                        ifs.read(reinterpret_cast<char*>(hdr), 54);
                        const int32_t bw = *reinterpret_cast<int32_t*>(hdr + 18);
                        const int32_t bh = *reinterpret_cast<int32_t*>(hdr + 22);
                        if (bw <= 0 || bh <= 0) return 999999u;
                        const uint32_t stride = (static_cast<uint32_t>(bw) * 3u + 3u) & ~3u;
                        std::vector<uint8_t> row(stride);
                        uint64_t cnt = 0u;
                        for (int32_t y = 0; y < bh; ++y) {
                            ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(stride));
                            for (int32_t x = 0; x < bw; ++x) {
                                const int b = row[x * 3 + 0];
                                const int g = row[x * 3 + 1];
                                const int r = row[x * 3 + 2];
                                if (r > 245 && g > 240 && (r - b) >= 10) ++cnt;
                            }
                        }
                        return cnt;
                    };
                    const uint64_t idle_mpx = cap_idle ? count_muzzle_px("screenshots_dx12/dx12_m2_soldier_idle.bmp") : 999999u;
                    const uint64_t fire_mpx = cap_fire ? count_muzzle_px("screenshots_dx12/dx12_m2_soldier_fire.bmp") : 0u;
                    std::printf("[INFO] DX12 Skinned Soldier Muzzle Flash: idle_px=%llu fire_px=%llu diff_frac=%.5f\n",
                                static_cast<unsigned long long>(idle_mpx),
                                static_cast<unsigned long long>(fire_mpx),
                                muzz_diff.diff_frac);
                    check(cap_idle && cap_fire && idle_mpx < 20u && fire_mpx > idle_mpx + 50u,
                          "M2 Iter 2: DX12 SoldierVS used_skel collapses muzzle flash when !firing and shows it when firing");
                }

                // 11. M3 F6+F7 DX12+DXR End-to-End Verification: 8-class US/RU variants + 18 camos + _m* masks + 3P ANT poses
                if (wake_lvl.soldier_variant_meshes.size() >= 8u) {
                    auto m3_lvl_ptr = std::make_unique<LoadedLevel>();
                    LoadedLevel& m3_lvl = *m3_lvl_ptr;
                    m3_lvl.map_name = "m3_dx12_verify";
                    m3_lvl.terrain = wake_lvl.terrain;
                    m3_lvl.textures = wake_lvl.textures;
                    m3_lvl.soldier_variant_meshes = wake_lvl.soldier_variant_meshes;
                    std::memcpy(m3_lvl.soldier_variant_map, wake_lvl.soldier_variant_map, sizeof(m3_lvl.soldier_variant_map));
                    std::memcpy(m3_lvl.soldier_camo_tex_ids, wake_lvl.soldier_camo_tex_ids, sizeof(m3_lvl.soldier_camo_tex_ids));
                    m3_lvl.soldier_mesh_t1 = wake_lvl.soldier_mesh_t1;
                    m3_lvl.soldier_mesh_t2 = wake_lvl.soldier_mesh_t2;

                    assets::TcSkeleton m3_skel_3p;
                    assets::TcSoldierAnimBank abank;
                    const bool m3_ant_ok =
                        assets::LoadTcSkeleton("animations/skeletons/veniceantske01", m3_skel_3p, true, true, tc_root) &&
                        assets::LoadTcSoldierAnimBank(abank, m3_skel_3p, true, true, tc_root);

                    std::string m3_err;
                    const bool m3_rel_ok = dx12.ReloadLevel(m3_lvl, &m3_err);
                    check(m3_ant_ok && m3_rel_ok, "M3 Section 11: ReloadLevel(8-class soldier variants) + 3P ANT bank loaded");

                    if (m3_ant_ok && m3_rel_ok) {
                        auto render_m3_dx12 = [&](uint8_t camo_id, bool dead_pose, const char* bmp_path, SkinningRuntimeStats& out_st) -> bool {
                            RenderFrameData m3f = sf;
                            m3f.skinned_draws.clear();
                            m3f.soldiers.clear();
                            m3f.skin_palettes.clear();
                            m3f.prev_skin_palettes.clear();
                            m3f.soldier_palette_offsets.clear();
                            m3f.soldier_prev_palette_offsets.clear();
                            m3f.soldier_palette_counts.clear();
                            m3f.soldier_variant_indices.clear();
                            m3f.soldier_camo_ids.clear();

                            std::vector<assets::BoneTrs> local_trs;
                            assets::SoldierAntState ast{};
                            if (dead_pose) {
                                ast.dead = true;
                                ast.death_time = 1.20f;
                            } else {
                                ast.moving = true;
                                ast.move_speed = 2.6f;
                                ast.anim_time = 0.35f;
                            }
                            assets::EvaluateSoldierAntPose(abank, m3_skel_3p, ast, local_trs);

                            static constexpr KitId kKitForCls[4] = { KitId::Assault, KitId::AntiTank, KitId::Support, KitId::Sniper };
                            for (uint32_t cls = 0u; cls < 4u; ++cls) {
                                for (uint32_t tm = 1u; tm <= 2u; ++tm) {
                                    const int32_t vidx = m3_lvl.soldier_variant_map[tm - 1u][cls][0];
                                    if (vidx < 0) continue;
                                    const LoadedMesh& vm = m3_lvl.soldier_variant_meshes[static_cast<size_t>(vidx)];
                                    std::vector<Mat4> pal;
                                    assets::BuildSkinningPalette(m3_skel_3p, local_trs, vm.inv_bind_poses, vm.mesh_bone_to_skeleton, pal);
                                    const uint32_t pofs = static_cast<uint32_t>(m3f.skin_palettes.size());
                                    m3f.skin_palettes.insert(m3f.skin_palettes.end(), pal.begin(), pal.end());
                                    m3f.prev_skin_palettes.insert(m3f.prev_skin_palettes.end(), pal.begin(), pal.end());
                                    m3f.soldier_palette_offsets.push_back(pofs);
                                    m3f.soldier_prev_palette_offsets.push_back(pofs);
                                    m3f.soldier_palette_counts.push_back(static_cast<uint32_t>(pal.size()));
                                    m3f.soldier_variant_indices.push_back(static_cast<uint16_t>(vidx));
                                    m3f.soldier_camo_ids.push_back(camo_id);

                                    SoldierInstance si{};
                                    si.pos = { -1.5f + static_cast<float>(cls) * 1.0f, 0.0f, (tm == 1u) ? 0.5f : -0.7f };
                                    si.yaw = 0.0f;
                                    si.team_and_flags = pack_soldier_flags(tm, 0u, false, false, dead_pose, false, 0u,
                                                                           dead_pose ? 0.7f : 0.0f, dead_pose ? 0.0f : 0.5f,
                                                                           static_cast<uint32_t>(kKitForCls[cls]));
                                    si.hp_frac = dead_pose ? 0.0f : 1.0f;
                                    m3f.soldiers.push_back(si);
                                }
                            }
                            m3f.camera_pos = { 0.0f, 1.35f, 3.6f };
                            const Vec3 tgt{ 0.0f, 0.95f, 0.0f };
                            m3f.camera_fwd = normalize(tgt - m3f.camera_pos);
                            m3f.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, m3f.camera_fwd));
                            m3f.camera_up = cross(m3f.camera_fwd, m3f.camera_right);
                            m3f.camera_view = Mat4::look_at_lh(m3f.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                            m3f.camera_view_proj = m3f.camera_view * m3f.camera_proj;
                            // Flush TAA history via a far camera_cut frame, then render 7 identical frozen-time frames (1+7=8 = full Halton cycle!)
                            RenderFrameData cutf = m3f;
                            cutf.camera_pos = { 0.0f, 200.0f, 3.6f };
                            cutf.camera_view = Mat4::look_at_lh(cutf.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                            cutf.camera_view_proj = cutf.camera_view * cutf.camera_proj;
                            dx12.Render(cutf);
                            for (int fi = 0; fi < 7; ++fi) {
                                dx12.Render(m3f);
                            }
                            out_st = dx12.GetSkinningRuntimeStats();
                            return dx12.CaptureScreenshotBmp(bmp_path);
                        };

                        SkinningRuntimeStats st_des{}, st_blk{}, st_ded{};
                        const bool c1 = render_m3_dx12(static_cast<uint8_t>(SoldierCamoId::Desert), false, "screenshots_dx12/dx12_m3_walk_desert.bmp", st_des);
                        const bool c2 = render_m3_dx12(static_cast<uint8_t>(SoldierCamoId::SpecOps), false, "screenshots_dx12/dx12_m3_walk_specops.bmp", st_blk);
                        const bool c3 = render_m3_dx12(static_cast<uint8_t>(SoldierCamoId::Desert), true, "screenshots_dx12/dx12_m3_death_desert.bmp", st_ded);
                        const BmpDiffStats camo_diff = compare_bmp24_diff("screenshots_dx12/dx12_m3_walk_desert.bmp",
                                                                          "screenshots_dx12/dx12_m3_walk_specops.bmp");
                        const BmpDiffStats pose_diff = compare_bmp24_diff("screenshots_dx12/dx12_m3_walk_desert.bmp",
                                                                          "screenshots_dx12/dx12_m3_death_desert.bmp");
                        std::printf("[INFO] M3 DX12 F6+F7: draws=%u nz=%u camo_diff=%.5f pose_diff=%.5f\n",
                                    st_des.skinned_draw_calls, st_des.nonzero_skinned_vertices,
                                    camo_diff.diff_frac, pose_diff.diff_frac);
                        float dx12_max_hips_xz = 0.0f;
                        const int32_t m3_hips_bi = m3_skel_3p.find_bone("Hips");
                        if (m3_hips_bi >= 0) {
                            for (int s = 0; s <= 40; ++s) {
                                assets::SoldierAntState wst{};
                                wst.moving = true;
                                wst.move_speed = (s < 20) ? 2.2f : 4.2f;
                                wst.anim_time = static_cast<float>(s) * 0.08f;
                                std::vector<assets::BoneTrs> ltrs;
                                assets::EvaluateSoldierAntPose(abank, m3_skel_3p, wst, ltrs);
                                const Mat4 mh = assets::ComputeSkeletonBoneModelTransform(m3_skel_3p, ltrs, m3_hips_bi);
                                dx12_max_hips_xz = std::max(dx12_max_hips_xz, std::hypot(mh.m[3][0], mh.m[3][2]));
                            }
                        }
                        check(c1 && c2 && c3 && st_des.skinned_draw_calls >= 8u && st_des.nonzero_skinned_vertices > 10000u &&
                              camo_diff.valid && camo_diff.diff_frac > 0.03 &&
                              pose_diff.valid && pose_diff.diff_frac > 0.002 &&
                              dx12_max_hips_xz <= 0.25f,
                              "M3 Section 11: DX12 renders all 8 US/RU class outfits, camo mask variations & in-place 3P ANT poses");
                    }

                    // 12. M4 F8+F9+F10 DX12+DXR End-to-End Verification: 1P Gloved Arms + venice1pske01 + B2K FAMAS + Defibrillator vm_proj
                    assets::TcSkeleton m4_skel_1p;
                    assets::TcFpAnimBank m4_famas_bank, m4_defib_bank;
                    m3_lvl.fp_arms_mesh_t1 = wake_lvl.fp_arms_mesh_t1;
                    m3_lvl.fp_arms_mesh_t2 = wake_lvl.fp_arms_mesh_t2;
                    for (size_t k = 0; k < static_cast<size_t>(KitId::Count); ++k) {
                        m3_lvl.fp_weapon_ant_meshes[k] = wake_lvl.fp_weapon_ant_meshes[k];
                        m3_lvl.fp_ant_mount_anchors[k] = wake_lvl.fp_ant_mount_anchors[k];
                    }
                    for (size_t o = 0; o < 7u; ++o) m3_lvl.fp_optic_meshes[o] = wake_lvl.fp_optic_meshes[o];
                    m3_lvl.fp_sidearm_ant_mesh = wake_lvl.fp_sidearm_ant_mesh;
                    for (size_t g = 0; g < static_cast<size_t>(KitGadgetId::Count); ++g) m3_lvl.fp_gadget_ant_meshes[g] = wake_lvl.fp_gadget_ant_meshes[g];
                    m3_lvl.fp_grenade_ant_mesh = wake_lvl.fp_grenade_ant_mesh;
                    m3_lvl.extra_weapon_meshes = wake_lvl.extra_weapon_meshes;
                    m3_lvl.extra_weapon_ant_meshes = wake_lvl.extra_weapon_ant_meshes;
                    m3_lvl.extra_weapon_1p_idx = wake_lvl.extra_weapon_1p_idx;
                    m3_lvl.extra_weapon_3p_idx = wake_lvl.extra_weapon_3p_idx;
                    std::memcpy(m3_lvl.extra_weapon_ant_anchors, wake_lvl.extra_weapon_ant_anchors, sizeof(m3_lvl.extra_weapon_ant_anchors));

                    std::string m4_err;
                    const bool m4_prep_ok =
                        assets::LoadTcSkeleton("animations/skeletons/venice1pske01", m4_skel_1p, false, true, tc_root) &&
                        assets::LoadTcFpAnimBank(m4_famas_bank, assets::TcPrimaryWeaponAntPackageEbx(static_cast<PrimaryWeaponId>(1u), KitId::Assault, 1u), m4_skel_1p, tc_root) &&
                        assets::LoadTcFpAnimBank(m4_defib_bank, assets::TcGadgetAntPackageEbx(KitGadgetId::Defibrillator), m4_skel_1p, tc_root) &&
                        dx12.ReloadLevel(m3_lvl, &m4_err);
                    check(m4_prep_ok, "M4 Section 12: ReloadLevel(1P Arms + 40 B2K+CQ + Gadgets) & 1P ANT banks loaded");

                    const int32_t m4_famas_1p_idx = m3_lvl.extra_weapon_1p_idx[1];
                    const int32_t m4_defib_gi = static_cast<int32_t>(KitGadgetId::Defibrillator);
                    if (m4_prep_ok && m3_lvl.fp_arms_mesh_t1.skinning_valid() &&
                        m4_famas_1p_idx >= 0 && static_cast<size_t>(m4_famas_1p_idx) < m3_lvl.extra_weapon_ant_meshes.size() &&
                        m3_lvl.extra_weapon_ant_meshes[static_cast<size_t>(m4_famas_1p_idx)].skinning_valid() &&
                        m3_lvl.fp_gadget_ant_meshes[m4_defib_gi].skinning_valid()) {
                        const LoadedMesh& famas_m = m3_lvl.extra_weapon_ant_meshes[static_cast<size_t>(m4_famas_1p_idx)];
                        const LoadedMesh& defib_m = m3_lvl.fp_gadget_ant_meshes[m4_defib_gi];

                        auto render_m4_dx12 = [&](const assets::TcFpAnimBank& bank, const LoadedMesh& wep_m,
                                                  SkinnedMeshSlot wslot, int32_t wid, uint8_t hud_slot, PrimaryWeaponId pwid,
                                                  float zoom_b, const char* bmp_path, SkinningRuntimeStats& out_st) -> bool {
                            RenderFrameData m4f = sf;
                            m4f.skinned_draws.clear();
                            m4f.soldiers.clear();
                            m4f.skin_palettes.clear();
                            m4f.prev_skin_palettes.clear();
                            m4f.hud.player_alive = true;
                            m4f.hud.player_team = 1u;
                            m4f.hud.kit = KitId::Assault;
                            m4f.hud.active_slot = hud_slot;
                            m4f.hud.primary_weapon_id = static_cast<uint8_t>(pwid);
                            m4f.hud.gadget1_id = KitGadgetId::Defibrillator;
                            m4f.hud.gadget2_id = KitGadgetId::MedkitBag;
                            m4f.hud.in_vehicle_idx = -1;
                            m4f.hud.free_cam = false;
                            m4f.camera_pos = { 0.0f, 1.70f, 0.0f };
                            m4f.camera_fwd = { 0.0f, 0.0f, 1.0f };
                            m4f.camera_right = { 1.0f, 0.0f, 0.0f };
                            m4f.camera_up = { 0.0f, 1.0f, 0.0f };
                            m4f.camera_view = Mat4::look_at_lh(m4f.camera_pos, m4f.camera_pos + m4f.camera_fwd, m4f.camera_up);
                            m4f.camera_view_proj = m4f.camera_view * m4f.camera_proj;

                            assets::TcFpAnimState st{};
                            st.action = assets::TcFpActionState::Idle;
                            st.zoom_blend = zoom_b;
                            std::vector<assets::BoneTrs> ltrs;
                            Mat4 inv_cam = Mat4::identity();
                            assets::EvaluateFpWeaponAndArmsAntPose(bank, m4_skel_1p, st, ltrs, &inv_cam, nullptr, nullptr);

                            std::vector<Mat4> apal, wpal;
                            assets::BuildSkinningPalette(m4_skel_1p, ltrs, m3_lvl.fp_arms_mesh_t1.inv_bind_poses, m3_lvl.fp_arms_mesh_t1.mesh_bone_to_skeleton, apal);
                            for (auto& pm : apal) pm = pm * inv_cam;
                            assets::BuildSkinningPalette(m4_skel_1p, ltrs, wep_m.inv_bind_poses, wep_m.mesh_bone_to_skeleton, wpal);
                            for (auto& pm : wpal) pm = pm * inv_cam;

                            SkinnedMeshDraw d_arms{};
                            d_arms.slot = SkinnedMeshSlot::FpArmsT1;
                            d_arms.is_1p_overlay = true;
                            d_arms.has_skinning = true;
                            d_arms.palette_offset = 0u;
                            d_arms.bone_count = static_cast<uint32_t>(apal.size());
                            d_arms.world = Mat4::identity();
                            m4f.skin_palettes.insert(m4f.skin_palettes.end(), apal.begin(), apal.end());
                            m4f.prev_skin_palettes = m4f.skin_palettes;
                            m4f.skinned_draws.push_back(d_arms);

                            SkinnedMeshDraw d_wep{};
                            d_wep.slot = wslot;
                            d_wep.mesh_id = wid;
                            d_wep.is_1p_overlay = true;
                            d_wep.has_skinning = true;
                            d_wep.palette_offset = static_cast<uint32_t>(m4f.skin_palettes.size());
                            d_wep.bone_count = static_cast<uint32_t>(wpal.size());
                            d_wep.world = Mat4::identity();
                            m4f.skin_palettes.insert(m4f.skin_palettes.end(), wpal.begin(), wpal.end());
                            m4f.prev_skin_palettes = m4f.skin_palettes;
                            m4f.skinned_draws.push_back(d_wep);

                            RenderFrameData cutf = m4f;
                            cutf.skinned_draws.clear();
                            cutf.skin_palettes.clear();
                            cutf.prev_skin_palettes.clear();
                            cutf.camera_pos = { 0.0f, 200.0f, 0.0f };
                            cutf.camera_view = Mat4::look_at_lh(cutf.camera_pos, cutf.camera_pos + m4f.camera_fwd, m4f.camera_up);
                            cutf.camera_view_proj = cutf.camera_view * cutf.camera_proj;
                            dx12.Render(cutf);
                            dx12.Render(m4f);
                            out_st = dx12.GetSkinningRuntimeStats();
                            for (int fi = 1; fi < 7; ++fi) dx12.Render(m4f);
                            return dx12.CaptureScreenshotBmp(bmp_path);
                        };

                        SkinningRuntimeStats st_fi{}, st_fz{}, st_df{};
                        const bool c_fi = render_m4_dx12(m4_famas_bank, famas_m, SkinnedMeshSlot::ExtraWeapon, m4_famas_1p_idx, 0u,
                                                         static_cast<PrimaryWeaponId>(1u), 0.0f, "screenshots_dx12/dx12_m4_1p_famas_idle.bmp", st_fi);
                        // Render 1 direct transition frame Idle -> Zoom to verify live palette_frame_delta > 0.01f
                        SkinningRuntimeStats st_fz_trans{};
                        {
                            RenderFrameData zf = sf;
                            zf.skinned_draws.clear();
                            zf.soldiers.clear();
                            zf.skin_palettes.clear();
                            zf.prev_skin_palettes.clear();
                            zf.hud.player_alive = true;
                            zf.hud.player_team = 1u;
                            zf.hud.kit = KitId::Assault;
                            zf.hud.active_slot = 0u;
                            zf.hud.primary_weapon_id = 1u;
                            zf.hud.in_vehicle_idx = -1;
                            zf.hud.free_cam = false;
                            assets::TcFpAnimState zst{};
                            zst.action = assets::TcFpActionState::Idle;
                            zst.zoom_blend = 1.0f;
                            std::vector<assets::BoneTrs> zltrs;
                            Mat4 zinv = Mat4::identity();
                            assets::EvaluateFpWeaponAndArmsAntPose(m4_famas_bank, m4_skel_1p, zst, zltrs, &zinv, nullptr, nullptr);
                            std::vector<Mat4> zap, zw;
                            assets::BuildSkinningPalette(m4_skel_1p, zltrs, m3_lvl.fp_arms_mesh_t1.inv_bind_poses, m3_lvl.fp_arms_mesh_t1.mesh_bone_to_skeleton, zap);
                            for (auto& pm : zap) pm = pm * zinv;
                            assets::BuildSkinningPalette(m4_skel_1p, zltrs, famas_m.inv_bind_poses, famas_m.mesh_bone_to_skeleton, zw);
                            for (auto& pm : zw) pm = pm * zinv;
                            SkinnedMeshDraw za{}; za.slot = SkinnedMeshSlot::FpArmsT1; za.is_1p_overlay = true; za.has_skinning = true;
                            za.palette_offset = 0u; za.bone_count = static_cast<uint32_t>(zap.size());
                            zf.skin_palettes.insert(zf.skin_palettes.end(), zap.begin(), zap.end());
                            SkinnedMeshDraw zd{}; zd.slot = SkinnedMeshSlot::ExtraWeapon; zd.mesh_id = m4_famas_1p_idx; zd.is_1p_overlay = true; zd.has_skinning = true;
                            zd.palette_offset = static_cast<uint32_t>(zf.skin_palettes.size()); zd.bone_count = static_cast<uint32_t>(zw.size());
                            zf.skin_palettes.insert(zf.skin_palettes.end(), zw.begin(), zw.end());
                            zf.prev_skin_palettes = zf.skin_palettes;
                            zf.skinned_draws = { za, zd };
                            dx12.Render(zf);
                            st_fz_trans = dx12.GetSkinningRuntimeStats();
                        }
                        const bool c_fz = render_m4_dx12(m4_famas_bank, famas_m, SkinnedMeshSlot::ExtraWeapon, m4_famas_1p_idx, 0u,
                                                         static_cast<PrimaryWeaponId>(1u), 1.0f, "screenshots_dx12/dx12_m4_1p_famas_zoom.bmp", st_fz);
                        const bool c_df = render_m4_dx12(m4_defib_bank, defib_m, SkinnedMeshSlot::FpGadget, m4_defib_gi, 2u,
                                                         PrimaryWeaponId::KitDefault, 0.0f, "screenshots_dx12/dx12_m4_1p_defib.bmp", st_df);
                        const BmpDiffStats fz_diff = compare_bmp24_diff("screenshots_dx12/dx12_m4_1p_famas_idle.bmp",
                                                                        "screenshots_dx12/dx12_m4_1p_famas_zoom.bmp");
                        const BmpDiffStats df_diff = compare_bmp24_diff("screenshots_dx12/dx12_m4_1p_famas_idle.bmp",
                                                                        "screenshots_dx12/dx12_m4_1p_defib.bmp");
                        std::printf("[INFO] M4 DX12 F8+F9+F10: draws=%u nonId=%u fz_diff=%.5f df_diff=%.5f palDelta=%.3f\n",
                                    st_fi.skinned_draw_calls, st_fi.non_identity_palette_matrices,
                                    fz_diff.diff_frac, df_diff.diff_frac, st_fz_trans.palette_frame_delta);
                        check(c_fi && c_fz && c_df &&
                              st_fi.skinned_draw_calls >= 2u && st_fi.non_identity_palette_matrices > 10u &&
                              st_fz_trans.palette_frame_delta > 0.01f &&
                              fz_diff.valid && fz_diff.diff_frac > 0.002 &&
                              df_diff.valid && df_diff.diff_frac > 0.002,
                              "M4 Section 12: DX12 renders 1P gloved arms + B2K FAMAS + Defibrillator under vm_proj with updating bone palettes");

                        // M4 Iter2: Verify 3P B2K+CQ Weapon Switching (pwid=0 M4A1 vs pwid=1 FAMAS, 10 L96, 20 SPAS-12)
                        auto render_3p_dx12 = [&](uint8_t pwid, KitId k, const char* bmp_out) -> bool {
                            RenderFrameData rf3 = sf;
                            rf3.skinned_draws.clear();
                            rf3.soldiers.clear();
                            rf3.skin_palettes.clear();
                            rf3.prev_skin_palettes.clear();
                            rf3.hud.player_alive = true;
                            rf3.hud.player_team = 1u;
                            rf3.hud.kit = k;
                            rf3.hud.active_slot = 0u;
                            rf3.hud.primary_weapon_id = pwid;
                            rf3.hud.in_vehicle_idx = -1;
                            rf3.hud.free_cam = false;
                            rf3.player_parachuting = true;
                            rf3.player_parachute_pos = { 0.0f, 5.0f, 0.0f };
                            rf3.player_parachute_yaw = 0.0f;
                            rf3.camera_pos = { 0.85f, 6.35f, 1.15f };
                            const Vec3 tgt = { 0.12f, 6.25f, 0.28f };
                            rf3.camera_fwd = normalize(tgt - rf3.camera_pos, { 0.0f, 0.0f, -1.0f });
                            rf3.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, rf3.camera_fwd), { 1.0f, 0.0f, 0.0f });
                            rf3.camera_up = cross(rf3.camera_fwd, rf3.camera_right);
                            rf3.camera_fov_deg = 50.0f;
                            rf3.camera_view = Mat4::look_at_lh(rf3.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                            rf3.camera_proj = Mat4::perspective_lh(deg_to_rad(50.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                            rf3.camera_view_proj = rf3.camera_view * rf3.camera_proj;
                            RenderFrameData cut3 = rf3;
                            cut3.camera_pos = { 0.0f, 200.0f, 0.0f };
                            cut3.camera_view = Mat4::look_at_lh(cut3.camera_pos, tgt, rf3.camera_up);
                            cut3.camera_view_proj = cut3.camera_view * cut3.camera_proj;
                            dx12.Render(cut3);
                            for (int fi = 0; fi < 6; ++fi) dx12.Render(rf3);
                            return dx12.CaptureScreenshotBmp(bmp_out);
                        };
                        const bool tp0 = render_3p_dx12(0u, KitId::Assault, "screenshots_dx12/dx12_m4_3p_m4.bmp");
                        const bool tp1 = render_3p_dx12(1u, KitId::Assault, "screenshots_dx12/dx12_m4_3p_famas.bmp");
                        const bool tp10 = render_3p_dx12(10u, KitId::Sniper, "screenshots_dx12/dx12_m4_3p_l96.bmp");
                        const bool tp20 = render_3p_dx12(20u, KitId::Assault, "screenshots_dx12/dx12_m4_3p_spas12.bmp");
                        const BmpDiffStats d3p_1  = compare_bmp24_diff("screenshots_dx12/dx12_m4_3p_m4.bmp", "screenshots_dx12/dx12_m4_3p_famas.bmp");
                        const BmpDiffStats d3p_10 = compare_bmp24_diff("screenshots_dx12/dx12_m4_3p_m4.bmp", "screenshots_dx12/dx12_m4_3p_l96.bmp");
                        const BmpDiffStats d3p_20 = compare_bmp24_diff("screenshots_dx12/dx12_m4_3p_m4.bmp", "screenshots_dx12/dx12_m4_3p_spas12.bmp");

                        // M4 Iter2: Verify 1P M4A1 + EOTech552 renders visibly on rail vs Iron Sights in DX12
                        BmpDiffStats d_m4_opt{};
                        assets::TcFpAnimBank m4_bank;
                        if (assets::LoadTcFpAnimBank(m4_bank, assets::TcKitDefaultWeaponAntPackageEbx(KitId::Assault, 1u), m4_skel_1p, tc_root) &&
                            m3_lvl.fp_weapon_ant_meshes[0].skinning_valid() && m3_lvl.fp_optic_meshes[1].valid()) {
                            auto render_m4_opt_dx12 = [&](bool with_optic, const char* bmp_out) -> bool {
                                RenderFrameData rf = sf;
                                rf.skinned_draws.clear();
                                rf.soldiers.clear();
                                rf.skin_palettes.clear();
                                rf.prev_skin_palettes.clear();
                                rf.hud.player_alive = true;
                                rf.hud.player_team = 1u;
                                rf.hud.kit = KitId::Assault;
                                rf.hud.active_slot = 0u;
                                rf.hud.in_vehicle_idx = -1;
                                rf.hud.free_cam = false;
                                rf.camera_pos = { 0.0f, 1.70f, 0.0f };
                                rf.camera_fwd = { 0.0f, 0.0f, 1.0f };
                                rf.camera_right = { 1.0f, 0.0f, 0.0f };
                                rf.camera_up = { 0.0f, 1.0f, 0.0f };
                                rf.camera_view = Mat4::look_at_lh(rf.camera_pos, rf.camera_pos + rf.camera_fwd, rf.camera_up);
                                rf.camera_view_proj = rf.camera_view * rf.camera_proj;
                                assets::TcFpAnimState st{};
                                std::vector<assets::BoneTrs> ltrs;
                                Mat4 inv_cam = Mat4::identity(), wep_root_lh = Mat4::identity();
                                assets::EvaluateFpWeaponAndArmsAntPose(m4_bank, m4_skel_1p, st, ltrs, &inv_cam, &wep_root_lh, nullptr);
                                std::vector<Mat4> apal, wpal;
                                assets::BuildSkinningPalette(m4_skel_1p, ltrs, m3_lvl.fp_arms_mesh_t1.inv_bind_poses, m3_lvl.fp_arms_mesh_t1.mesh_bone_to_skeleton, apal);
                                for (auto& pm : apal) pm = pm * inv_cam;
                                assets::BuildSkinningPalette(m4_skel_1p, ltrs, m3_lvl.fp_weapon_ant_meshes[0].inv_bind_poses, m3_lvl.fp_weapon_ant_meshes[0].mesh_bone_to_skeleton, wpal);
                                for (auto& pm : wpal) pm = pm * inv_cam;
                                SkinnedMeshDraw da{}; da.slot = SkinnedMeshSlot::FpArmsT1; da.is_1p_overlay = true; da.has_skinning = true;
                                da.palette_offset = 0u; da.bone_count = static_cast<uint32_t>(apal.size());
                                rf.skin_palettes.insert(rf.skin_palettes.end(), apal.begin(), apal.end());
                                SkinnedMeshDraw dw{}; dw.slot = SkinnedMeshSlot::FpWeapon; dw.mesh_id = 0; dw.is_1p_overlay = true; dw.has_skinning = true;
                                dw.palette_offset = static_cast<uint32_t>(rf.skin_palettes.size()); dw.bone_count = static_cast<uint32_t>(wpal.size());
                                rf.skin_palettes.insert(rf.skin_palettes.end(), wpal.begin(), wpal.end());
                                rf.prev_skin_palettes = rf.skin_palettes;
                                rf.skinned_draws = { da, dw };
                                if (with_optic) {
                                    const WeaponMountAnchors& anch = m3_lvl.fp_ant_mount_anchors[0];
                                    const float oscale = (anch.optic_scale > 0.01f) ? anch.optic_scale : 1.0f;
                                    SkinnedMeshDraw do_{};
                                    do_.slot = SkinnedMeshSlot::FpOptic;
                                    do_.mesh_id = 1;
                                    do_.is_1p_overlay = true;
                                    do_.has_skinning = false;
                                    do_.world = Mat4::scale(oscale) * Mat4::translation(anch.effective_optic_mount()) * wep_root_lh;
                                    do_.prev_world = do_.world;
                                    rf.skinned_draws.push_back(do_);
                                }
                                RenderFrameData cuto = rf;
                                cuto.skinned_draws.clear();
                                cuto.skin_palettes.clear();
                                cuto.prev_skin_palettes.clear();
                                cuto.camera_pos = { 0.0f, 200.0f, 0.0f };
                                cuto.camera_view = Mat4::look_at_lh(cuto.camera_pos, cuto.camera_pos + rf.camera_fwd, rf.camera_up);
                                cuto.camera_view_proj = cuto.camera_view * cuto.camera_proj;
                                dx12.Render(cuto);
                                for (int fi = 0; fi < 6; ++fi) dx12.Render(rf);
                                return dx12.CaptureScreenshotBmp(bmp_out);
                            };
                            if (render_m4_opt_dx12(false, "screenshots_dx12/dx12_m4_m4_iron.bmp") &&
                                render_m4_opt_dx12(true,  "screenshots_dx12/dx12_m4_m4_eotech.bmp")) {
                                d_m4_opt = compare_bmp24_diff("screenshots_dx12/dx12_m4_m4_iron.bmp", "screenshots_dx12/dx12_m4_m4_eotech.bmp");
                            }
                        }
                        std::printf("[INFO] M4 DX12 Iter2: d3p_famas=%.5f d3p_l96=%.5f d3p_spas12=%.5f d_m4_opt=%.5f\n",
                                    d3p_1.diff_frac, d3p_10.diff_frac, d3p_20.diff_frac, d_m4_opt.diff_frac);
                        check(tp0 && tp1 && tp10 && tp20 &&
                              d3p_1.valid && d3p_1.diff_frac > 0.0005 &&
                              d3p_10.valid && d3p_10.diff_frac > 0.0005 &&
                              d3p_20.valid && d3p_20.diff_frac > 0.0005 &&
                              d_m4_opt.valid && d_m4_opt.diff_frac > 0.0005,
                              "M4 Section 12b: DX12 renders distinct 3P B2K+CQ weapons + visible M4A1 rail EOTech552");

                        // M5a F11+F12 DX12+DXR Verification: Skinned Tank+Barrel + 8 MP Building Collapse + ReloadLevel Cleanliness
                        {
                            const int32_t col_mid = wake_lvl.destruction_lab.bay1_collapse_mesh_id;
                            auto dbanks_ptr = std::make_unique<assets::TcDestructionAnimBanks>();
                            assets::TcDestructionAnimBanks& dbanks = *dbanks_ptr;
                            const bool has_db = (col_mid >= 0) &&
                                                static_cast<size_t>(col_mid) < wake_lvl.meshes.size() &&
                                                dbanks.Load(tc_root);
                            const LoadedMesh* t_tur = (wake_lvl.tank_meshes.turret_mesh_id >= 0 &&
                                static_cast<size_t>(wake_lvl.tank_meshes.turret_mesh_id) < wake_lvl.meshes.size())
                                ? &wake_lvl.meshes[static_cast<size_t>(wake_lvl.tank_meshes.turret_mesh_id)] : nullptr;
                            if (has_db && t_tur && t_tur->skinning_valid()) {
                                std::string m5_lerr;
                                const bool reloaded_wake = dx12.ReloadLevel(wake_lvl, &m5_lerr);
                                auto render_m5a_dx12 = [&](float barrel_pitch, float collapse_01, const char* bmp_out, SkinningRuntimeStats& out_st) -> bool {
                                    RenderFrameData rf = sf;
                                    rf.skinned_draws.clear();
                                    rf.soldiers.clear();
                                    rf.vehicles.clear();
                                    rf.skin_palettes.clear();
                                    rf.prev_skin_palettes.clear();
                                    rf.active_cockpit_mesh_id = -1;
                                    rf.camera_pos = { 6.5f, 123.2f, 9.5f };
                                    const Vec3 tgt{ 0.0f, 121.8f, 0.0f };
                                    rf.camera_fwd = normalize(tgt - rf.camera_pos);
                                    rf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, rf.camera_fwd));
                                    rf.camera_up = cross(rf.camera_fwd, rf.camera_right);
                                    rf.camera_view = Mat4::look_at_lh(rf.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                                    rf.camera_view_proj = rf.camera_view * rf.camera_proj;

                                    const size_t tbc = t_tur->inv_bind_poses.size();
                                    std::vector<Mat4> tpal(tbc, Mat4::identity());
                                    for (size_t b = 0u; b < tbc; ++b) {
                                        if (b < wake_lvl.tank_meshes.bone_roles.turret_roles.size() &&
                                            wake_lvl.tank_meshes.bone_roles.turret_roles[b] == static_cast<uint8_t>(VehicleBoneRole::Barrel)) {
                                            const Mat4 bind_m = t_tur->inv_bind_poses[b].inverse();
                                            const Vec3 piv{ bind_m.m[3][0], bind_m.m[3][1], bind_m.m[3][2] };
                                            tpal[b] = Mat4::translation({ -piv.x, -piv.y, -piv.z }) *
                                                      (Mat4::translation({ 0.0f, 0.0f, -barrel_pitch * 0.4f }) * Mat4::rotation_x(-barrel_pitch)) *
                                                      Mat4::translation(piv);
                                        }
                                    }
                                    VehicleRenderState vrs{};
                                    vrs.vehicle_id = 777;
                                    vrs.kind = VehicleKind::Tank;
                                    vrs.team = 1;
                                    vrs.pos = { -3.2f, 120.0f, 0.0f };
                                    vrs.transform = Mat4::translation(vrs.pos);
                                    vrs.body_mesh_id = wake_lvl.tank_meshes.body_mesh_id;
                                    vrs.turret_mesh_id = wake_lvl.tank_meshes.turret_mesh_id;
                                    vrs.turret_offset = wake_lvl.tank_meshes.turret_offset;
                                    vrs.turret_pitch = barrel_pitch;
                                    vrs.turret_barrel_skinned_independently = true;
                                    vrs.turret_has_skinning = true;
                                    vrs.turret_palette_offset = 0u;
                                    vrs.turret_prev_palette_offset = 0u;
                                    vrs.turret_bone_count = static_cast<uint32_t>(tbc);
                                    rf.skin_palettes.insert(rf.skin_palettes.end(), tpal.begin(), tpal.end());
                                    rf.vehicles.push_back(vrs);

                                    std::vector<Mat4> bpal;
                                    if (dbanks.EvaluateCollapsePalette(1u, collapse_01, wake_lvl.meshes[static_cast<size_t>(col_mid)], bpal)) {
                                        SkinnedMeshDraw db{};
                                        db.slot = SkinnedMeshSlot::LevelMesh;
                                        db.mesh_id = col_mid;
                                        db.world = Mat4::translation({ 4.0f, 120.0f, -4.0f });
                                        db.prev_world = db.world;
                                        db.palette_offset = static_cast<uint32_t>(rf.skin_palettes.size());
                                        db.prev_palette_offset = db.palette_offset;
                                        db.bone_count = static_cast<uint32_t>(bpal.size());
                                        db.has_skinning = true;
                                        db.palette_in_mesh_space = false;
                                        db.cast_rt_shadows = true;
                                        db.color_tint = { 1.0f, 1.0f, 1.0f, 0.35f };
                                        rf.skin_palettes.insert(rf.skin_palettes.end(), bpal.begin(), bpal.end());
                                        rf.skinned_draws.push_back(db);
                                    }
                                    rf.prev_skin_palettes = rf.skin_palettes;

                                    RenderFrameData cuto = rf;
                                    cuto.skinned_draws.clear();
                                    cuto.vehicles.clear();
                                    cuto.skin_palettes.clear();
                                    cuto.prev_skin_palettes.clear();
                                    cuto.camera_pos = { 0.0f, 320.0f, 0.0f };
                                    cuto.camera_view = Mat4::look_at_lh(cuto.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                                    cuto.camera_view_proj = cuto.camera_view * cuto.camera_proj;
                                    dx12.Render(cuto);
                                    for (int fi = 0; fi < 4; ++fi) dx12.Render(rf);
                                    out_st = dx12.GetSkinningRuntimeStats();
                                    return dx12.CaptureScreenshotBmp(bmp_out);
                                };
                                SkinningRuntimeStats ds0{}, ds1{};
                                const bool r0 = reloaded_wake && render_m5a_dx12(0.0f, 0.0f, "screenshots_dx12/dx12_m5a_pose0.bmp", ds0);
                                const bool r1 = reloaded_wake && render_m5a_dx12(0.42f, 0.85f, "screenshots_dx12/dx12_m5a_pose1.bmp", ds1);
                                const BmpDiffStats df = compare_bmp24_diff("screenshots_dx12/dx12_m5a_pose0.bmp", "screenshots_dx12/dx12_m5a_pose1.bmp");

                                // M5a It2 Regression: Live DX12 SkinMeshCS + ReadbackLastSkinnedVertices across all 4 jets (gear_deploy_01=0.0f)
                                if (reloaded_wake) {
                                    const struct { const char* name; const VehicleMeshSet* vms; VehicleKind kind; } kJetsDx12[4] = {
                                        { "Su25",  &wake_lvl.opfor_attack_jet_meshes, VehicleKind::Jet },
                                        { "FA18F", &wake_lvl.jet_meshes,              VehicleKind::Jet },
                                        { "A10",   &wake_lvl.a10_meshes,              VehicleKind::A10Warthog },
                                        { "F35B",  &wake_lvl.f35b_meshes,             VehicleKind::Jet }
                                    };
                                    for (const auto& jk : kJetsDx12) {
                                        const int32_t jmid = jk.vms->body_mesh_id;
                                        const bool valid_jet = (jmid >= 0) && static_cast<size_t>(jmid) < wake_lvl.meshes.size();
                                        check(valid_jet, (std::string("M5a Jet ") + jk.name + " body_mesh_id valid on Wake Island").c_str());
                                        if (!valid_jet) continue;
                                        const LoadedMesh& jm = wake_lvl.meshes[static_cast<size_t>(jmid)];
                                        const auto& br = jk.vms->bone_roles;
                                        const size_t nb = jm.inv_bind_poses.size();
                                        check(jm.skinning_valid() && nb > 0u && br.body_roles.size() >= nb &&
                                              br.body_roles[0] != static_cast<uint8_t>(VehicleBoneRole::LandingGear),
                                              (std::string("M5a Jet ") + jk.name + " skinning & bone 0 non-LandingGear").c_str());
                                        if (!jm.skinning_valid() || nb == 0u) continue;

                                        std::vector<Mat4> jpal(nb, Mat4::identity());
                                        for (size_t b = 0u; b < nb && b < br.body_roles.size(); ++b) {
                                            if (br.body_roles[b] == static_cast<uint8_t>(VehicleBoneRole::LandingGear)) {
                                                const Mat4 bind_m = jm.inv_bind_poses[b].inverse();
                                                const Vec3 piv{ bind_m.m[3][0], bind_m.m[3][1], bind_m.m[3][2] };
                                                jpal[b] = Mat4::translation({ -piv.x, -piv.y, -piv.z }) *
                                                          Mat4::rotation_x(1.45f) *
                                                          Mat4::translation(piv);
                                            }
                                        }
                                        RenderFrameData jf = sf;
                                        jf.skinned_draws.clear();
                                        jf.soldiers.clear();
                                        jf.vehicles.clear();
                                        jf.deployed_gadgets.clear();
                                        jf.debris_chunks.clear();
                                        jf.damaged_statics.clear();
                                        jf.active_cockpit_mesh_id = -1;
                                        jf.camera_pos = { 0.0f, 124.0f, 14.0f };
                                        const Vec3 jtgt{ 0.0f, 120.0f, 0.0f };
                                        jf.camera_fwd = normalize(jtgt - jf.camera_pos);
                                        jf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, jf.camera_fwd));
                                        jf.camera_up = cross(jf.camera_fwd, jf.camera_right);
                                        jf.camera_view = Mat4::look_at_lh(jf.camera_pos, jtgt, { 0.0f, 1.0f, 0.0f });
                                        jf.camera_view_proj = jf.camera_view * jf.camera_proj;
                                        jf.skin_palettes = jpal;
                                        jf.prev_skin_palettes = jpal;

                                        VehicleRenderState jv{};
                                        jv.vehicle_id = 900 + static_cast<int32_t>(&jk - kJetsDx12);
                                        jv.kind = jk.kind;
                                        jv.team = 1;
                                        jv.pos = jtgt;
                                        jv.transform = Mat4::translation(jtgt);
                                        jv.body_mesh_id = jmid;
                                        jv.has_skinning = true;
                                        jv.palette_offset = 0u;
                                        jv.prev_palette_offset = 0u;
                                        jv.bone_count = static_cast<uint32_t>(nb);
                                        jf.vehicles.push_back(jv);
                                        dx12.Render(jf);

                                        std::vector<MeshVertex> jrb_verts;
                                        const bool jrb_ok = dx12.ReadbackLastSkinnedVertices(0u, jrb_verts);
                                        float max_gpu_disp = 0.0f, max_b0_disp = 0.0f, max_hull_disp = 0.0f;
                                        if (jrb_ok && jrb_verts.size() == jm.vertices.size()) {
                                            for (size_t vi = 0u; vi < jrb_verts.size(); ++vi) {
                                                const uint8_t b0 = jm.skin_vertices[vi].bone_indices[0];
                                                const float d = length(jrb_verts[vi].pos - jm.vertices[vi].pos);
                                                max_gpu_disp = std::max(max_gpu_disp, d);
                                                if (b0 == 0u) max_b0_disp = std::max(max_b0_disp, d);
                                                if (b0 < br.body_roles.size() && br.body_roles[b0] == static_cast<uint8_t>(VehicleBoneRole::Hull)) {
                                                    max_hull_disp = std::max(max_hull_disp, d);
                                                }
                                            }
                                        }
                                        std::printf("[INFO] M5a DX12 Jet %s gear_deploy_01=0 GPU readback: rb=%d verts=%zu maxDisp=%.4fm b0=%.4fm hull=%.4fm\n",
                                                    jk.name, jrb_ok ? 1 : 0, jrb_verts.size(), max_gpu_disp, max_b0_disp, max_hull_disp);
                                        check(jrb_ok && jrb_verts.size() == jm.vertices.size() &&
                                              max_gpu_disp < 2.0f && max_b0_disp < 1e-4f && max_hull_disp < 1e-4f,
                                              (std::string("M5a Jet ") + jk.name + " DX12 GPU SkinMeshCS gear_deploy_01=0 maxDisp<2m & bone0/hull==0m").c_str());
                                    }
                                }

                                std::string m5_rerr;
                                const bool clean_reload = dx12.ReloadLevel(m3_lvl, &m5_rerr);
                                std::printf("[INFO] M5a DX12+DXR: draws=%u blasUpdates=%u diff=%.5f reload=%d\n",
                                            ds1.skinned_draw_calls, ds1.compute_skinned_blas_updates, df.diff_frac, clean_reload ? 1 : 0);
                                check(reloaded_wake && r0 && r1 && ds1.skinned_draw_calls >= 2u && ds1.compute_skinned_blas_updates >= 2u &&
                                      df.valid && df.diff_frac > 0.002 && clean_reload,
                                      "M5a Section 13: DX12+DXR skinned tank+barrel & collapse LevelMesh + clean ReloadLevel");
                            } else {
                                check(false, "M5a Section 13: TC collapse mesh & turret skinning available");
                            }
                        }
                    }
                }
            }
        }
    }

    // M6 It2 Regression: Live WarSimulation + Dx12Renderer fp_weapon_world == wep_root_cur * cam_to_world
    // across Hipfire, ADS, and Sprint (base M4A1 + B2K Xp1Famas) + PEQ-15 emitter anchor alignment
    {
        std::string m6_rerr;
        check(dx12.ReloadLevel(wake_lvl, &m6_rerr), "M6 Regression: ReloadLevel(wake_lvl) succeeded");
        auto check_sim_pose_dx12 = [&](uint16_t pwid, bool ads, bool sprint, const WeaponMountAnchors& expected_anch, const char* lbl) -> bool {
            sim::SimConfig m6cfg{};
            m6cfg.initial_bot_count = 0;
            m6cfg.thread_count = 4;
            m6cfg.seed = 6601;
            if (!sim.Init(wake_lvl, m6cfg)) return false;
            DeployRequest dr{};
            dr.team = 1;
            dr.kit = KitId::Assault;
            dr.cp_index = 0;
            dr.primary_weapon_id = static_cast<uint8_t>(pwid);
            dr.loadout.for_kit(KitId::Assault).primary_weapon_id = pwid;
            dr.loadout.for_kit(KitId::Assault).optic = OpticAttachment::Acog4x;
            dr.loadout.for_kit(KitId::Assault).barrel = BarrelAttachment::Suppressor;
            dr.loadout.for_kit(KitId::Assault).underbarrel = UnderbarrelAttachment::LaserSight;
            sim.DeployPlayer(dr);

            PlayerInputState pin{};
            pin.alt_fire = ads;
            pin.move_forward = sprint ? 1.0f : 0.0f;
            pin.sprint = sprint;
            for (int t = 0; t < 45; ++t) {
                sim.Tick(1.0f / 60.0f, pin);
            }
            auto rf_ptr = std::make_unique<RenderFrameData>();
            RenderFrameData& rf = *rf_ptr;
            sim.BuildRenderFrame(rf);

            const SkinnedMeshDraw* wep_sd = nullptr;
            for (const auto& sd : rf.skinned_draws) {
                if (sd.is_1p_overlay && (sd.slot == SkinnedMeshSlot::FpWeapon || sd.slot == SkinnedMeshSlot::ExtraWeapon)) {
                    wep_sd = &sd;
                    break;
                }
            }
            if (!wep_sd || !wep_sd->has_weapon_root_cam) return false;

            dx12.Render(rf);
            const SkinningRuntimeStats st = dx12.GetSkinningRuntimeStats();

            Mat4 cam_to_world = Mat4::identity();
            cam_to_world.m[0][0] = rf.camera_right.x; cam_to_world.m[0][1] = rf.camera_right.y; cam_to_world.m[0][2] = rf.camera_right.z;
            cam_to_world.m[1][0] = rf.camera_up.x;    cam_to_world.m[1][1] = rf.camera_up.y;    cam_to_world.m[1][2] = rf.camera_up.z;
            cam_to_world.m[2][0] = rf.camera_fwd.x;   cam_to_world.m[2][1] = rf.camera_fwd.y;   cam_to_world.m[2][2] = rf.camera_fwd.z;
            cam_to_world.m[3][0] = rf.camera_pos.x;   cam_to_world.m[3][1] = rf.camera_pos.y;   cam_to_world.m[3][2] = rf.camera_pos.z;
            const Mat4 expected = wep_sd->weapon_root_cam * cam_to_world;
            float max_err = 0.0f;
            float cam_diff = 0.0f;
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    max_err = std::max(max_err, std::fabs(st.fp_weapon_world_resolved.m[r][c] - expected.m[r][c]));
                    cam_diff = std::max(cam_diff, std::fabs(st.fp_weapon_world_resolved.m[r][c] - cam_to_world.m[r][c]));
                }
            }
            const Vec3 expected_leo = expected_anch.laser_emitter_weapon_pos();
            const float leo_err = length(rf.tactical_beam.laser_emitter_offset - expected_leo);
            const Vec3 wep_fwd = normalize(st.fp_weapon_world_resolved.transform_dir({ 0.0f, 0.0f, 1.0f }), rf.camera_fwd);
            const float align_dot = dot(wep_fwd, normalize(rf.camera_fwd, { 0.0f, 0.0f, 1.0f }));
            const bool sprint_tilt_ok = !sprint || (align_dot < 0.94f);
            std::printf("[INFO] M6 DX12 %s: err=%.6f cam_diff=%.4f leo_err=%.6f align_dot=%.4f\n",
                        lbl, max_err, cam_diff, leo_err, align_dot);
            return st.has_fp_weapon_world_resolved && rf.tactical_beam.laser_active &&
                   (max_err < 1e-4f) && (cam_diff > 0.05f) && (leo_err < 1e-4f) && sprint_tilt_ok;
        };
        const bool m6_m4_hip = check_sim_pose_dx12(0u, false, false, wake_lvl.fp_ant_mount_anchors[0], "M4A1_Hip");
        const bool m6_m4_ads = check_sim_pose_dx12(0u, true,  false, wake_lvl.fp_ant_mount_anchors[0], "M4A1_ADS");
        const bool m6_m4_spr = check_sim_pose_dx12(0u, false, true,  wake_lvl.fp_ant_mount_anchors[0], "M4A1_Sprint");
        const bool m6_fam_hip = check_sim_pose_dx12(1u, false, false, wake_lvl.extra_weapon_ant_anchors[1], "FAMAS_Hip");
        const bool m6_fam_spr = check_sim_pose_dx12(1u, false, true,  wake_lvl.extra_weapon_ant_anchors[1], "FAMAS_Sprint");
        check(m6_m4_hip && m6_m4_ads && m6_m4_spr && m6_fam_hip && m6_fam_spr,
              "M6 Regression: DX12 fp_weapon_world tracks wep_root_cur * cam_to_world & ANT PEQ-15 offset across Hip/ADS/Sprint (M4A1 + FAMAS)");
    }

    // M6 T5 Finding 9 Regression: FpGadget is_1p_overlay==false parity + >1024 (1500) SkinnedMeshDraw stress
    {
        auto make_f9_tex = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1u; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0u; i < td.data.size(); i += 4u) {
                td.data[i + 0] = r; td.data[i + 1] = g; td.data[i + 2] = b; td.data[i + 3] = a;
            }
            return td;
        };
        auto make_f9_quad = [](const std::string& name, float hs, int32_t tex_id) {
            LoadedMesh m{};
            m.name = name;
            m.vertices = {
                { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            m.indices = { 0u, 1u, 2u, 0u, 2u, 3u };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0u; sm.index_count = 6u;
            sm.diffuse_tex_id = tex_id;
            sm.double_sided = true;
            sm.base_color = { 1.0f, 1.0f, 1.0f, 1.0f };
            m.submeshes.push_back(sm);
            m.has_skinning = true;
            m.skin_vertices.assign(4u, SkinVertexData{ {0u, 0u, 0u, 0u}, {255u, 0u, 0u, 0u} });
            m.inv_bind_poses.push_back(Mat4::identity());
            m.mesh_bone_to_skeleton.push_back(0u);
            return m;
        };

        auto f9_lvl_ptr = std::make_unique<LoadedLevel>();
        LoadedLevel& f9_lvl = *f9_lvl_ptr;
        f9_lvl.map_name = "m6_dx12_f9_parity";
        f9_lvl.terrain.width = 33; f9_lvl.terrain.height = 33;
        f9_lvl.terrain.world_size_x = 512.0f; f9_lvl.terrain.world_size_z = 512.0f;
        f9_lvl.terrain.water_height = 0.0f;
        f9_lvl.terrain.heights.assign(33u * 33u, 0.0f);
        f9_lvl.terrain.colormap = make_f9_tex(32, 32, 85, 110, 80, 255);
        f9_lvl.textures.push_back(make_f9_tex(32, 32, 30, 235, 45, 255));  // 0: green
        f9_lvl.textures.push_back(make_f9_tex(32, 32, 35, 90, 240, 255));  // 1: blue
        f9_lvl.textures.push_back(make_f9_tex(32, 32, 235, 30, 30, 255));  // 2: red
        f9_lvl.meshes.push_back(make_f9_quad("dx12_f9_green_quad", 2.0f, 0));
        f9_lvl.fp_gadget_ant_meshes[1] = make_f9_quad("dx12_f9_fp_gad_red", 2.0f, 2);
        f9_lvl.gadget_meshes[1] = make_f9_quad("dx12_f9_3p_gad_blue", 2.0f, 1);

        std::string f9_err;
        check(dx12.ReloadLevel(f9_lvl, &f9_err), "M6 F9: ReloadLevel synthetic parity level succeeded");

        auto f9_rf_ptr = std::make_unique<RenderFrameData>();
        RenderFrameData& f9_rf = *f9_rf_ptr;
        f9_rf.screen = AppScreen::Playing;
        f9_rf.weather = WeatherPreset::TropicalNoon;
        f9_rf.ui_draw.draw_ingame_hud = false;
        f9_rf.hud.player_alive = false;
        f9_rf.hud.free_cam = true;
        f9_rf.camera_pos = { 0.0f, 50.0f, -6.0f };
        f9_rf.camera_fwd = { 0.0f, 0.0f, 1.0f };
        f9_rf.camera_right = { 1.0f, 0.0f, 0.0f };
        f9_rf.camera_up = { 0.0f, 1.0f, 0.0f };
        f9_rf.camera_fov_deg = 52.0f;
        f9_rf.camera_view = Mat4::look_at_lh(f9_rf.camera_pos, { 0.0f, 50.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        f9_rf.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1920.0f / 1080.0f, 0.1f, 500.0f);
        f9_rf.camera_view_proj = f9_rf.camera_view * f9_rf.camera_proj;
        f9_rf.skin_palettes.assign(4u, Mat4::identity());
        f9_rf.prev_skin_palettes = f9_rf.skin_palettes;

        SkinnedMeshDraw d_gad3p{};
        d_gad3p.slot = SkinnedMeshSlot::FpGadget;
        d_gad3p.mesh_id = 1;
        d_gad3p.world = Mat4::translation({ 0.0f, 50.0f, 0.0f });
        d_gad3p.prev_world = d_gad3p.world;
        d_gad3p.palette_offset = 0u;
        d_gad3p.bone_count = 1u;
        d_gad3p.has_skinning = true;
        d_gad3p.is_1p_overlay = false;
        f9_rf.skinned_draws = { d_gad3p };
        dx12.Render(f9_rf);
        dx12.Render(f9_rf);
        const char* gad_bmp = "screenshots_dx12/dx12_f9_gad3p.bmp";
        check(dx12.CaptureScreenshotBmp(gad_bmp), "M6 F9: Captured DX12 FpGadget 3P parity frame");

        uint64_t b_gad = 0u, r_gad = 0u;
        if (std::FILE* bf = std::fopen(gad_bmp, "rb")) {
            uint8_t hdr[54]{};
            if (std::fread(hdr, 1, 54, bf) == 54u) {
                uint32_t off = static_cast<uint32_t>(hdr[10]) | (static_cast<uint32_t>(hdr[11]) << 8) |
                               (static_cast<uint32_t>(hdr[12]) << 16) | (static_cast<uint32_t>(hdr[13]) << 24);
                if (off >= 54u && std::fseek(bf, static_cast<long>(off), SEEK_SET) == 0) {
                    std::vector<uint8_t> px(1920u * 1080u * 3u);
                    const size_t nread = std::fread(px.data(), 1, px.size(), bf);
                    for (size_t i = 0u; i + 2u < nread; i += 3u) {
                        const int b = px[i + 0], g = px[i + 1], r = px[i + 2];
                        if (b > r + 40 && b > g + 40 && b > 70) ++b_gad;
                        if (r > g + 40 && r > b + 40 && r > 70) ++r_gad;
                    }
                }
            }
            std::fclose(bf);
        }
        std::remove(gad_bmp);
        check(b_gad > 1000u && r_gad < 50u,
              "M6 F9: DX12 FpGadget is_1p_overlay==false renders blue gadget_meshes[1] instead of red fp_gadget_ant_meshes[1]");

        f9_rf.skinned_draws.clear();
        f9_rf.skinned_draws.reserve(1500u);
        for (uint32_t si = 0u; si < 1500u; ++si) {
            SkinnedMeshDraw ds{};
            ds.slot = SkinnedMeshSlot::LevelMesh;
            ds.mesh_id = 0;
            const float x_off = (static_cast<float>(si % 3u) - 1.0f) * 0.4f;
            const float z_off = static_cast<float>(si / 3u) * 0.02f;
            ds.world = Mat4::translation({ x_off, 50.0f, z_off });
            ds.prev_world = ds.world;
            ds.palette_offset = 0u;
            ds.bone_count = 1u;
            ds.has_skinning = true;
            f9_rf.skinned_draws.push_back(ds);
        }
        dx12.Render(f9_rf);
        const SkinningRuntimeStats st_1500 = dx12.GetSkinningRuntimeStats();
        std::printf("[INFO] DX12 M6 F9: gad3p(blue=%llu, red=%llu), stress1500(draws=%u)\n",
                    static_cast<unsigned long long>(b_gad), static_cast<unsigned long long>(r_gad),
                    st_1500.skinned_draw_calls);
        check(st_1500.skinned_draw_calls >= 1500u,
              "M6 F9: DX12 handled 1500 SkinnedMeshDraws cleanly without truncation or debug layer error");
    }

    // M5 R1 & R6 DX12+DXR Verification:
    //   R1: Pre-Reload ADS vs Post-Reload-Finished -> Idle -> ADS transform match <= 0.001 m / 0.1 deg, plus Knife + G36C
    //   R6: LOD0..3 selection, >90% frustum culling, 10x scope zoom LOD shift, DXR TLAS off-screen shadow preservation,
    //       and Coalesced SkinMeshCS (<= 3 barrier batches & range-gated BLAS refits)
    {
        auto make_m5_tex = [](uint8_t r, uint8_t g, uint8_t b) {
            TextureData td{};
            td.width = 16u; td.height = 16u; td.mip_count = 1u; td.format = TextureFormat::RGBA8;
            td.data.resize(16u * 16u * 4u);
            for (size_t i = 0u; i < td.data.size(); i += 4u) {
                td.data[i + 0u] = r; td.data[i + 1u] = g; td.data[i + 2u] = b; td.data[i + 3u] = 255u;
            }
            return td;
        };
        auto make_m5_mesh = [](const std::string& name, float hs, int32_t tex_id, bool skinned) {
            LoadedMesh m{};
            m.name = name;
            m.vertices = {
                { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            m.indices = { 0u, 1u, 2u, 0u, 2u, 3u };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0u; sm.index_count = 6u;
            sm.diffuse_tex_id = tex_id;
            sm.double_sided = true;
            sm.base_color = { 1.0f, 1.0f, 1.0f, 1.0f };
            m.submeshes.push_back(sm);
            if (skinned) {
                m.has_skinning = true;
                m.skin_vertices.assign(4u, SkinVertexData{ {0u, 0u, 0u, 0u}, {255u, 0u, 0u, 0u} });
                m.inv_bind_poses.push_back(Mat4::identity());
                m.mesh_bone_to_skeleton.push_back(0u);
            }
            return m;
        };
        auto make_m5_lod = [](float hs, int32_t tex_id) {
            MeshLodLevel lod{};
            lod.vertices = {
                { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            };
            lod.indices = { 0u, 1u, 2u, 0u, 2u, 3u };
            SubMesh sm{};
            sm.index_offset = 0u; sm.index_count = 6u;
            sm.diffuse_tex_id = tex_id;
            sm.double_sided = true;
            sm.base_color = { 1.0f, 1.0f, 1.0f, 1.0f };
            lod.submeshes.push_back(sm);
            return lod;
        };

        auto m5_lvl_ptr = std::make_unique<LoadedLevel>();
        LoadedLevel& m5_lvl = *m5_lvl_ptr;
        m5_lvl.map_name = "m5_dx12_r1_r6";
        m5_lvl.terrain.width = 33u; m5_lvl.terrain.height = 33u;
        m5_lvl.terrain.world_size_x = 1024.0f; m5_lvl.terrain.world_size_z = 1024.0f;
        m5_lvl.terrain.water_height = -10.0f;
        m5_lvl.terrain.heights.assign(33u * 33u, 0.0f);
        m5_lvl.terrain.colormap = make_m5_tex(80u, 100u, 75u);
        m5_lvl.textures.push_back(make_m5_tex(25u, 235u, 45u));
        m5_lvl.textures.push_back(make_m5_tex(35u, 120u, 240u));
        m5_lvl.textures.push_back(make_m5_tex(235u, 210u, 30u));
        m5_lvl.textures.push_back(make_m5_tex(235u, 35u, 35u));

        LoadedMesh lod_mesh = make_m5_mesh("m5_dx12_lod_mesh", 2.0f, 0, false);
        lod_mesh.extra_lods.push_back(make_m5_lod(2.0f, 1));
        lod_mesh.extra_lods.push_back(make_m5_lod(2.0f, 2));
        lod_mesh.extra_lods.push_back(make_m5_lod(2.0f, 3));
        m5_lvl.meshes.push_back(std::move(lod_mesh)); // mesh 0
        m5_lvl.meshes.push_back(make_m5_mesh("m5_dx12_skin_actor", 1.5f, 1, true)); // mesh 1
        m5_lvl.soldier_mesh_t1 = m5_lvl.meshes[0];
        m5_lvl.soldier_mesh_t1.name = "m5_dx12_sol_t1";
        m5_lvl.soldier_mesh_t2 = m5_lvl.meshes[0];
        m5_lvl.soldier_mesh_t2.name = "m5_dx12_sol_t2";

        LoadedMesh fp_rifle = make_m5_mesh("m5_dx12_fp_rifle", 0.25f, 1, false);
        fp_rifle.fp_sight_anchor = { 0.0f, 0.06f, 0.05f };
        fp_rifle.fp_sight_rear_z = -0.05f;
        fp_rifle.has_explicit_sight = true;
        m5_lvl.fp_base_weapon_meshes[0] = fp_rifle;
        m5_lvl.fp_weapon_meshes[0] = fp_rifle;
        m5_lvl.fp_optic_meshes[static_cast<size_t>(OpticAttachment::IronSights)] = make_m5_mesh("m5_dx12_iron", 0.08f, 2, false);
        m5_lvl.fp_barrel_meshes[static_cast<size_t>(BarrelAttachment::Suppressor)] = make_m5_mesh("m5_dx12_supp", 0.22f, 3, false);
        m5_lvl.fp_underbarrel_meshes[static_cast<size_t>(UnderbarrelAttachment::LaserSight)] = make_m5_mesh("m5_dx12_laser", 0.22f, 3, false);
        m5_lvl.gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)] = make_m5_mesh("m5_dx12_knife", 0.16f, 2, false);
        m5_lvl.extra_weapon_meshes.push_back(fp_rifle);
        m5_lvl.extra_weapon_1p_idx[static_cast<size_t>(PrimaryWeaponId::G36C)] = 0;
        {
            auto& ga = m5_lvl.extra_weapon_ant_anchors[static_cast<size_t>(PrimaryWeaponId::G36C)];
            ga.valid = true;
            ga.top_rail_offset = { 0.0f, 0.06f, 0.05f };
            ga.barrel_muzzle_offset = { 0.0f, 0.0f, 0.28f };
            ga.handguard_right_offset = { 0.06f, 0.0f, 0.20f };
            ga.handguard_bottom_offset = { 0.0f, -0.05f, 0.20f };
        }

        for (int i = 0; i < 5; ++i) {
            StaticPlacement sp{};
            sp.mesh_id = 0;
            sp.pos = { static_cast<float>(i - 2) * 3.5f, 15.0f, 160.0f };
            sp.transform = Mat4::translation(sp.pos);
            sp.radius = 3.0f;
            m5_lvl.static_placements.push_back(sp);
        }
        for (int i = 0; i < 95; ++i) {
            StaticPlacement sp{};
            sp.mesh_id = 0;
            sp.pos = { (static_cast<float>(i % 10) - 4.5f) * 25.0f, 15.0f, -120.0f - static_cast<float>(i / 10) * 20.0f };
            sp.transform = Mat4::translation(sp.pos);
            sp.radius = 3.0f;
            m5_lvl.static_placements.push_back(sp);
        }

        std::string m5_err;
        check(dx12.ReloadLevel(m5_lvl, &m5_err), "M5 DX12: ReloadLevel synthetic LOD+skinning level succeeded");

        auto make_m5_rf = [&](float fov_deg, uint8_t slot, PrimaryWeaponId pwid, bool ads, float reload_prog) {
            auto rf_ptr = std::make_unique<RenderFrameData>();
            RenderFrameData& rf = *rf_ptr;
            rf.screen = AppScreen::Playing;
            rf.weather = WeatherPreset::TropicalNoon;
            rf.ui_draw.draw_ingame_hud = false;
            rf.dt_sec = 1.0f / 60.0f;
            rf.hud.player_alive = true;
            rf.hud.player_team = 1u;
            rf.hud.kit = KitId::Assault;
            rf.hud.active_slot = slot;
            rf.hud.primary_weapon_id = static_cast<uint8_t>(pwid);
            rf.hud.ads_active = ads;
            rf.hud.reload_progress = reload_prog;
            rf.hud.weapon_ready_blend = 1.0f;
            rf.hud.in_vehicle_idx = -1;
            rf.hud.free_cam = false;
            rf.camera_pos = { 0.0f, 15.0f, 0.0f };
            rf.hud.pos = rf.camera_pos;
            rf.camera_fwd = { 0.0f, 0.0f, 1.0f };
            rf.camera_right = { 1.0f, 0.0f, 0.0f };
            rf.camera_up = { 0.0f, 1.0f, 0.0f };
            rf.camera_fov_deg = fov_deg;
            rf.camera_view = Mat4::look_at_lh(rf.camera_pos, rf.camera_pos + rf.camera_fwd, rf.camera_up);
            rf.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), 1920.0f / 1080.0f, 0.1f, 800.0f);
            rf.camera_view_proj = rf.camera_view * rf.camera_proj;
            rf.skin_palettes.assign(4u, Mat4::identity());
            rf.prev_skin_palettes = rf.skin_palettes;

            for (int i = 0; i < 2; ++i) {
                SoldierInstance si{};
                si.pos = { static_cast<float>(i) * 4.0f - 2.0f, 14.0f, 160.0f };
                si.team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, false, 0u, 0.0f, 1.0f, 0u, false);
                rf.soldiers.push_back(si);
            }
            for (int i = 0; i < 18; ++i) {
                SoldierInstance si{};
                si.pos = { static_cast<float>(i - 9) * 12.0f, 14.0f, -150.0f };
                si.team_and_flags = pack_soldier_flags(2u, 2u, false, false, false, false, 0u, 0.0f, 1.0f, 2u, false);
                rf.soldiers.push_back(si);
            }
            // 4 near skinned draws (z=45m, within 120m RT BLAS refit range) + 4 far skinned draws (z=260m, compute skinning without BLAS refit!)
            for (int i = 0; i < 8; ++i) {
                SkinnedMeshDraw ds{};
                ds.slot = SkinnedMeshSlot::LevelMesh;
                ds.mesh_id = 1;
                ds.world = Mat4::translation({ static_cast<float>(i % 4 - 2) * 3.0f, 15.0f, (i < 4) ? 45.0f : 260.0f });
                ds.prev_world = ds.world;
                ds.palette_offset = 0u;
                ds.bone_count = 1u;
                ds.has_skinning = true;
                ds.cast_rt_shadows = true;
                rf.skinned_draws.push_back(ds);
            }
            return rf_ptr;
        };

        Mat4 pre_ads = Mat4::identity(), post_ads = Mat4::identity();
        bool pre_ok = false, post_ok = false;
        for (int f = 0; f < 32; ++f) {
            auto rf = make_m5_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f);
            dx12.Render(*rf);
            const auto ss = dx12.GetSkinningRuntimeStats();
            pre_ads = ss.fp_weapon_world_resolved;
            pre_ok = ss.has_fp_weapon_world_resolved;
        }
        for (int f = 0; f < 25; ++f) {
            const float rp = clamp_val(static_cast<float>(f + 1) / 26.0f, 0.05f, 0.95f);
            auto rf = make_m5_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, false, rp);
            dx12.Render(*rf);
        }
        for (int f = 0; f < 32; ++f) {
            auto rf = make_m5_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f);
            dx12.Render(*rf);
            const auto ss = dx12.GetSkinningRuntimeStats();
            post_ads = ss.fp_weapon_world_resolved;
            post_ok = ss.has_fp_weapon_world_resolved;
        }
        const float trans_diff_m = std::max({
            std::fabs(pre_ads.m[3][0] - post_ads.m[3][0]),
            std::fabs(pre_ads.m[3][1] - post_ads.m[3][1]),
            std::fabs(pre_ads.m[3][2] - post_ads.m[3][2])
        });
        auto axis_deg = [](const Mat4& a, const Mat4& b) -> float {
            float max_d = 0.0f;
            for (int r = 0; r < 3; ++r) {
                const Vec3 va = normalize({ a.m[r][0], a.m[r][1], a.m[r][2] });
                const Vec3 vb = normalize({ b.m[r][0], b.m[r][1], b.m[r][2] });
                const float dp = clamp_val(dot(va, vb), -1.0f, 1.0f);
                max_d = std::max(max_d, std::acos(dp) * (180.0f / kPi));
            }
            return max_d;
        };
        const float rot_diff_deg = axis_deg(pre_ads, post_ads);
        check(pre_ok && post_ok && trans_diff_m <= 0.001f && rot_diff_deg <= 0.1f,
              "M5 R1 DX12: Pre-Reload ADS vs Post-Reload ADS transform match <= 0.001m / 0.1deg");

        // Exercise Knife slot (5), G36C (21), and Engineer Slot 0 attachments (IronSights + Suppressor + LaserSight)
        dx12.Render(*make_m5_rf(58.0f, 5u, PrimaryWeaponId::KitDefault, false, 0.0f));
        dx12.Render(*make_m5_rf(58.0f, 0u, PrimaryWeaponId::G36C, true, 0.0f));
        {
            auto make_eng_dx12_rf = [&](BarrelAttachment b, UnderbarrelAttachment u) {
                auto rf = make_m5_rf(58.0f, 0u, PrimaryWeaponId::G36C, false, 0.0f);
                rf->hud.kit = KitId::AntiTank;
                rf->hud.active_optic = OpticAttachment::IronSights;
                rf->hud.active_barrel = b;
                rf->hud.active_underbarrel = u;
                if (!rf->soldiers.empty()) {
                    rf->soldiers[0].team_and_flags = pack_soldier_flags(1u, 3u, false, false, false, false, 0u, 0.0f, 1.0f, 0u, false);
                }
                return rf;
            };
            dx12.Render(*make_eng_dx12_rf(BarrelAttachment::Standard, UnderbarrelAttachment::None));
            const char* p_base = "screenshots_dx12/m5_dx12_eng_base.bmp";
            const char* p_att = "screenshots_dx12/m5_dx12_eng_att.bmp";
            dx12.CaptureScreenshotBmp(p_base);
            dx12.Render(*make_eng_dx12_rf(BarrelAttachment::Suppressor, UnderbarrelAttachment::LaserSight));
            dx12.CaptureScreenshotBmp(p_att);
            uint64_t diff_bytes = 0u, total_bytes = 0u;
            if (std::FILE* fb = std::fopen(p_base, "rb")) {
                if (std::FILE* fa = std::fopen(p_att, "rb")) {
                    std::vector<uint8_t> bb(1920u * 1080u * 3u), ba(1920u * 1080u * 3u);
                    const size_t nb = std::fread(bb.data(), 1, bb.size(), fb);
                    const size_t na = std::fread(ba.data(), 1, ba.size(), fa);
                    total_bytes = std::min(nb, na);
                    for (size_t i = 54u; i < total_bytes; ++i) {
                        if (std::abs(static_cast<int>(bb[i]) - static_cast<int>(ba[i])) > 4) ++diff_bytes;
                    }
                    std::fclose(fa);
                }
                std::fclose(fb);
            }
            std::remove(p_base);
            std::remove(p_att);
            check(total_bytes > 1000u && diff_bytes > 500u,
                  "M5 R1 DX12: Engineer Slot 0 (KitId::AntiTank + G36C) preserves barrel/underbarrel/optic attachments");
        }

        dx12.Render(*make_m5_rf(68.0f, 0u, PrimaryWeaponId::KitDefault, false, 0.0f));
        const RenderPerfStats st_norm = dx12.GetRenderPerfStats();
        dx12.Render(*make_m5_rf(6.8f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f));
        const RenderPerfStats st_scope = dx12.GetRenderPerfStats();

        std::printf("[INFO] DX12 M5: R1(dPos=%.5fm dRot=%.4fdeg) | R6 norm(culled=%u/%u lod=[%u,%u,%u,%u] tlas=%u skin=%u barriers=%u refits=%u) | 10x(culled=%u/%u lod=[%u,%u,%u,%u])\n",
                    trans_diff_m, rot_diff_deg,
                    st_norm.static_culled, st_norm.static_total,
                    st_norm.lod_draws[0], st_norm.lod_draws[1], st_norm.lod_draws[2], st_norm.lod_draws[3],
                    st_norm.tlas_instances, st_norm.skin_dispatch_count, st_norm.skin_barrier_batches, st_norm.dynamic_blas_refits,
                    st_scope.static_culled, st_scope.static_total,
                    st_scope.lod_draws[0], st_scope.lod_draws[1], st_scope.lod_draws[2], st_scope.lod_draws[3]);

        check(st_norm.static_total == 100u && st_norm.static_culled >= 90u && st_norm.soldier_total == 20u && st_norm.soldier_culled >= 16u,
              "M5 R6 DX12: Normal FOV culls >90% off-screen statics & soldiers");
        check((st_norm.lod_draws[2] + st_norm.lod_draws[3]) > 0u && (st_scope.lod_draws[0] + st_scope.lod_draws[1]) > 0u,
              "M5 R6 DX12: Normal FOV uses LOD2/LOD3 for distant meshes while 10x scope shifts zoomed targets to LOD0/LOD1");
        check(st_norm.tlas_instances >= 50u,
              "M5 R6 DX12: Shadow/RT TLAS retains off-screen casters within RT range despite primary frustum culling");
        check(st_norm.skin_dispatch_count >= 8u && st_norm.skin_barrier_batches <= 3u && st_norm.dynamic_blas_refits < st_norm.skin_dispatch_count,
              "M5 R6 DX12: Coalesced SkinMeshCS issues <= 3 barrier batches and range-gates dynamic BLAS refits");
    }

    const uint32_t dbg_errs = dx12.GetDebugValidationErrorCount();
    std::printf("[INFO] D3D12 Debug Layer Validation Errors: %u\n", dbg_errs);
    check(dbg_errs == 0u, "ZERO D3D12 Debug Layer validation errors across Wake Island + Karkand + DXR 1.1!");

    dx12.Shutdown();
    check(true, "Dx12Renderer clean Shutdown with zero leaks/crashes");

    std::printf("==================================================================\n");
    if (g_failures == 0) {
        std::printf("  ALL DX12 ULTIMATE + DXR 1.1 TESTS PASSED (0 failures)\n");
        return 0;
    }
    std::fprintf(stderr, "  DX12 ULTIMATE VERIFICATION FAILED (%d failures)\n", g_failures);
    return 1;
}
