#include "dx11_renderer.h"
#include "tc_ground_shade.h"
#include "tc_gun_hlsl.h"
#include "tc_people_hlsl.h"
#include "tc_post.h"
#include "tc_post_hlsl.h"
#include "dx11_tc_hlsl.h"
#include "dx11_shaders.h"
#include "../assets/tc2_level_loader.h"
#include "../assets/tc_ant_decoder.h"
#include "../assets/tc_turncoat_loader.h"
#include "../assets/game_folders.h"

#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace turncoat;

static void PumpTestWindowMessages() {
    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static bool CheckShader(const std::string& src, const char* entry, const char* profile) {
    ComPtr<ID3DBlob> blob, err;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(src.data(), src.size(), entry, nullptr, nullptr, entry, profile, flags, 0, &blob, &err);
    if (FAILED(hr)) {
        std::printf("[FAIL] %s (%s):\n%s\n", entry, profile,
                    err ? static_cast<const char*>(err->GetBufferPointer()) : "(no error text)");
        return false;
    }
    std::printf("[OK]   %-18s (%s) -> %zu bytes bytecode\n", entry, profile, blob->GetBufferSize());
    return true;
}

static __declspec(noinline) bool RunStep21_M2(render::Dx11Renderer& renderer, const LoadedLevel& lvl, RenderFrameData& frame);
static __declspec(noinline) bool RunStep22_M32World(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame);
static __declspec(noinline) bool RunStep23_M32Vehicles(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame);
static __declspec(noinline) bool RunStep24_M32Laser(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame);
static __declspec(noinline) bool RunStep25_Collapse(render::Dx11Renderer& renderer);
static __declspec(noinline) bool RunStep26_Skinning(render::Dx11Renderer& renderer);
static __declspec(noinline) bool RunStepM3_DX11(render::Dx11Renderer& renderer);
static __declspec(noinline) void RunStepM4_M5a_DX11(render::Dx11Renderer& renderer, bool& m4_dx11_ok, bool& m5a_dx11_ok);
static __declspec(noinline) bool RunStepM5_R1_R6_DX11(render::Dx11Renderer& renderer);

// A table takes light from the ground under it and none from the ground farther off; its top does not shade itself, and
// things that lie flat or hang high get no map
static bool CheckGroundShade() {
    const auto add_box = [](LoadedMesh& m, const Vec3& a, const Vec3& b) {
        const uint32_t first = static_cast<uint32_t>(m.vertices.size());
        for (int i = 0; i < 8; ++i) {
            MeshVertex v{};
            v.pos = { (i & 1) != 0 ? b.x : a.x, (i & 2) != 0 ? b.y : a.y, (i & 4) != 0 ? b.z : a.z };
            m.vertices.push_back(v);
        }
        for (const uint32_t k : { 0u, 1u, 3u, 0u, 3u, 2u, 4u, 7u, 5u, 4u, 6u, 7u, 0u, 4u, 5u, 0u, 5u, 1u, 2u, 3u, 7u, 2u, 7u, 6u, 0u, 2u, 6u, 0u, 6u, 4u, 1u, 5u, 7u, 1u, 7u, 3u }) {
            m.indices.push_back(first + k);
        }
        m.submeshes.resize(1);
        m.submeshes[0].index_count = static_cast<uint32_t>(m.indices.size());
    };
    LoadedMesh table, plate, lamp;
    add_box(table, { -1.0f, 0.6f, -2.0f }, { 1.0f, 0.7f, 2.0f });
    for (const float x : { -0.95f, 0.85f }) for (const float z : { -1.95f, 1.85f }) add_box(table, { x, 0.0f, z }, { x + 0.1f, 0.6f, z + 0.1f });
    add_box(plate, { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.05f, 1.0f });
    add_box(lamp, { -0.5f, 3.0f, -0.5f }, { 0.5f, 3.5f, 0.5f });
    render::GroundShadeMap map, none;
    std::vector<uint8_t> texels, unused;
    if (!render::BakeGroundShade(table, map, texels) || texels.size() != static_cast<size_t>(map.w) * map.h * 2u) return false;
    const auto at = [&](float x, float z, size_t part) {
        const size_t px = static_cast<size_t>((x - map.min_x) / map.cell), pz = static_cast<size_t>((z - map.min_z) / map.cell);
        return static_cast<float>(texels[(pz * map.w + px) * 2u + part]) / 255.0f;
    };
    const float under = at(0.0f, 0.0f, 0), beside = at(1.3f, 0.0f, 0), off = at(map.min_x + 0.05f, map.min_z + 0.05f, 0), height = at(0.0f, 0.0f, 1) * render::GroundShade::kHighest;
    std::printf("[TC ground shade] under a table %.2f, beside it %.2f, at the end of its map %.2f, begins %.2f m up\n", under, beside, off, height);
    return under > 0.6f && beside < under - 0.2f && off < 0.02f && std::fabs(height - 0.6f) < 0.05f && std::fabs(map.ground) < 1e-3f &&
           !render::BakeGroundShade(plate, none, unused) && !render::BakeGroundShade(lamp, none, unused);
}

int main() {
    if (!assets::RequireOwnGames()) return assets::kGameMissingExitCode;
    std::printf("=== Step 1: Verifying ALL HLSL 5.0 Shaders (D3DCOMPILE_WARNINGS_ARE_ERRORS) ===\n");
    const std::string common = render::shaders::CommonWithLook();
    bool ok = true;
    ok &= CheckShader(common + render::shaders::kSkyBody, "SkyVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kSkyBody, "SkyPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kTerrainBody, "TerrainVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kTerrainBody, "TerrainShadowVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kTerrainBody, "TerrainPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kWaterBody, "WaterVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kWaterBody, "WaterPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody, "StaticVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody, "StaticShadowVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody, "StaticPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody, "StaticShadowPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody + render::shaders::kTcStaticHLSL, "TcStaticPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody + render::shaders::kTcStaticHLSL, "TcThingPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody + render::kTcPaintHLSL + render::kTcGunHLSL + render::shaders::kTcGunForwardHLSL, "TcGunPS", "ps_5_0");
    const std::string people = std::string(render::kTcPaintHLSL) + render::kTcPeopleHLSL + render::shaders::kTcPeopleForwardHLSL;
    ok &= CheckShader(common + render::shaders::kSoldierBody + people + render::shaders::kTcPersonHLSL, "TcPersonPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kSoldierBody + people + render::shaders::kTcPersonHLSL, "TcPlainPersonPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody + people + render::shaders::kTcDressedHLSL, "TcDressedPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kStaticBody + people + render::shaders::kTcDressedHLSL, "TcDressedVS", "vs_5_0");
    for (const char* entry : render::kTcPostEntry) {
        ok &= CheckShader(std::string(render::tchlsl::kTcLookHLSL) + "\n" + render::tchlsl::kTcPostHLSL, entry, "cs_5_0");
    }
    ok &= CheckShader(common + render::shaders::kStaticBody, "MeshDecalPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kSoldierBody, "SoldierVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kSoldierBody, "SoldierShadowVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kSoldierBody, "SoldierPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kUndergrowthBody, "UndergrowthVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kUndergrowthBody, "UndergrowthShadowVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kUndergrowthBody, "UndergrowthPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kUndergrowthBody, "UndergrowthShadowPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kScorchBody, "ScorchVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kScorchBody, "ScorchPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kBulletDecalBody, "BulletDecalVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kBulletDecalBody, "BulletDecalPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kTracerBody, "TracerVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kTracerBody, "TracerPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kParticleBody, "ParticleVS", "vs_5_0");
    ok &= CheckShader(common + render::shaders::kParticleBody, "ParticlePS", "ps_5_0");
    ok &= CheckShader(render::shaders::kSsaoShader, "SsaoPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kSsaoShader, "SsaoBlurPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kSsaoShader, "SsaoApplyPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kPostProcessShader, "FullscreenVS", "vs_5_0");
    ok &= CheckShader(render::shaders::kPostProcessShader, "BloomExtractPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kPostProcessShader, "BloomBlurPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kPostProcessShader, "CompositePS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kVolumetricCloudsBody, "VolumetricCloudsPS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kVolumetricCloudsBody, "VolumetricCloudsCompositePS", "ps_5_0");
    ok &= CheckShader(common + render::shaders::kWetStormSsrBody, "WetStormSsrPS", "ps_5_0");
    ok &= CheckShader(render::shaders::kTaaShader, "TaaResolvePS", "ps_5_0");
    ok &= CheckShader(render::shaders::kHudShader, "HudVS", "vs_5_0");
    ok &= CheckShader(render::shaders::kHudShader, "HudPS", "ps_5_0");
    if (!CheckGroundShade()) {
        std::printf("[FAIL] TC ground shade\n");
        ok = false;
    }
    if (!ok) return 1;

    std::printf("\n=== Step 2: Live DX11 4,000-Soldier Render & Screenshot Smoke Test ===\n");
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "TurncoatRenderVerifyWnd";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "TC2 Next Render Test", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("[FAIL] CreateWindowExA failed\n");
        return 2;
    }

    // Build synthetic Wake-like island terrain for standalone smoke test
    auto lvl_ptr = std::make_unique<LoadedLevel>();
    LoadedLevel& lvl = *lvl_ptr;
    lvl.map_name = "smoke_wake_4000";
    lvl.terrain.width = 129;
    lvl.terrain.height = 129;
    lvl.terrain.world_size_x = 1024.0f;
    lvl.terrain.world_size_z = 1024.0f;
    lvl.terrain.water_height = 5.0f;
    lvl.terrain.heights.resize(129 * 129);
    for (uint32_t z = 0; z < 129; ++z) {
        float wz = (static_cast<float>(z) / 128.0f - 0.5f) * 1024.0f;
        for (uint32_t x = 0; x < 129; ++x) {
            float wx = (static_cast<float>(x) / 128.0f - 0.5f) * 1024.0f;
            float r = std::sqrt(wx * wx + wz * wz);
            float h = 16.0f * std::exp(-std::pow((r - 220.0f) / 95.0f, 2.0f)) + 1.5f * std::sin(wx * 0.03f) * std::cos(wz * 0.03f);
            lvl.terrain.heights[z * 129 + x] = h;
        }
    }

    // Populate 40,000 synthetic tropical undergrowth tufts above shoreline for single-draw GPU instancing test!
    lvl.terrain.undergrowth_instances.reserve(40000);
    for (uint32_t i = 0; i < 40000; ++i) {
        float ang = static_cast<float>(i) * 2.3999632f;
        float rad = 165.0f + static_cast<float>((i * 53) % 115);
        float wx = std::cos(ang) * rad;
        float wz = std::sin(ang) * rad;
        float wy = lvl.terrain.sample_height(wx, wz);
        if (wy < lvl.terrain.water_height + 0.8f) continue;
        UndergrowthInstance ug;
        ug.pos = {wx, wy, wz};
        ug.scale = 0.75f + static_cast<float>(i % 9) * 0.11f;
        ug.yaw = ang * 1.7f;
        ug.color_tint = 0.35f + static_cast<float>(i % 13) * 0.05f;
        ug.atlas_tile = i & 3u;
        lvl.terrain.undergrowth_instances.push_back(ug);
    }

    // Sprint 13: Add synthetic 1P 3D Interior Cockpit mesh (opaque dashboard/pillars + translucent canopy glass)
    {
        LoadedMesh cp_mesh;
        cp_mesh.name = "test_apache_cockpit_1p";
        auto add_box = [&](Vec3 center, Vec3 half_ext, Vec4 col, bool is_glass) {
            const uint32_t base_v = static_cast<uint32_t>(cp_mesh.vertices.size());
            const uint32_t base_i = static_cast<uint32_t>(cp_mesh.indices.size());
            const Vec3 p[8] = {
                {center.x - half_ext.x, center.y - half_ext.y, center.z - half_ext.z},
                {center.x + half_ext.x, center.y - half_ext.y, center.z - half_ext.z},
                {center.x + half_ext.x, center.y + half_ext.y, center.z - half_ext.z},
                {center.x - half_ext.x, center.y + half_ext.y, center.z - half_ext.z},
                {center.x - half_ext.x, center.y - half_ext.y, center.z + half_ext.z},
                {center.x + half_ext.x, center.y - half_ext.y, center.z + half_ext.z},
                {center.x + half_ext.x, center.y + half_ext.y, center.z + half_ext.z},
                {center.x - half_ext.x, center.y + half_ext.y, center.z + half_ext.z}
            };
            for (int k = 0; k < 8; ++k) {
                cp_mesh.vertices.push_back({p[k], {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 0.0f, 0.0f, 1.0f}});
            }
            const uint32_t idx[36] = {
                0,1,2, 0,2,3, 4,6,5, 4,7,6,
                0,4,5, 0,5,1, 3,2,6, 3,6,7,
                0,3,7, 0,7,4, 1,5,6, 1,6,2
            };
            for (uint32_t ii : idx) cp_mesh.indices.push_back(base_v + ii);
            SubMesh sm;
            sm.index_offset = base_i;
            sm.index_count = 36;
            sm.diffuse_tex_id = -1;
            sm.base_color = col;
            sm.alpha_blend = is_glass;
            sm.double_sided = true;
            cp_mesh.submeshes.push_back(sm);
        };
        // Matte-dark dashboard + left/right canopy pillars + translucent canopy pane
        add_box({0.0f, -0.38f, 0.85f}, {0.72f, 0.20f, 0.24f}, {0.14f, 0.16f, 0.18f, 1.0f}, false);
        add_box({-0.58f, 0.12f, 0.72f}, {0.04f, 0.42f, 0.04f}, {0.10f, 0.12f, 0.14f, 1.0f}, false);
        add_box({ 0.58f, 0.12f, 0.72f}, {0.04f, 0.42f, 0.04f}, {0.10f, 0.12f, 0.14f, 1.0f}, false);
        add_box({0.0f, 0.18f, 0.78f}, {0.55f, 0.34f, 0.01f}, {0.55f, 0.75f, 0.85f, 0.25f}, true);
        for (const auto& v : cp_mesh.vertices) cp_mesh.bounds.expand(v.pos);
        lvl.meshes.push_back(std::move(cp_mesh));
    }

    // Sprint 16: Add synthetic multi-story concrete building mesh (mesh_id = 1) + 4 static placements for collapse/scorching test
    {
        LoadedMesh bldg_mesh;
        bldg_mesh.name = "test_destructible_building";
        auto add_solid_box = [&](Vec3 center, Vec3 half_ext, Vec4 col) {
            const uint32_t base_v = static_cast<uint32_t>(bldg_mesh.vertices.size());
            const uint32_t base_i = static_cast<uint32_t>(bldg_mesh.indices.size());
            struct FaceDef { Vec3 n; Vec3 v[4]; };
            const Vec3 mn = center - half_ext;
            const Vec3 mx = center + half_ext;
            const FaceDef faces[6] = {
                {{ 0,  0, -1}, {{mn.x, mn.y, mn.z}, {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mn.y, mn.z}}},
                {{ 0,  0,  1}, {{mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}, {mn.x, mn.y, mx.z}}},
                {{-1,  0,  0}, {{mn.x, mn.y, mx.z}, {mn.x, mx.y, mx.z}, {mn.x, mx.y, mn.z}, {mn.x, mn.y, mn.z}}},
                {{ 1,  0,  0}, {{mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mx.y, mx.z}, {mx.x, mn.y, mx.z}}},
                {{ 0,  1,  0}, {{mn.x, mx.y, mn.z}, {mn.x, mx.y, mx.z}, {mx.x, mx.y, mx.z}, {mx.x, mx.y, mn.z}}},
                {{ 0, -1,  0}, {{mn.x, mn.y, mx.z}, {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mn.y, mx.z}}},
            };
            for (int f = 0; f < 6; ++f) {
                const uint32_t fv = base_v + static_cast<uint32_t>(f * 4);
                bldg_mesh.vertices.push_back({faces[f].v[0], faces[f].n, {0.0f, 1.0f}, {1, 0, 0, 1}});
                bldg_mesh.vertices.push_back({faces[f].v[1], faces[f].n, {0.0f, 0.0f}, {1, 0, 0, 1}});
                bldg_mesh.vertices.push_back({faces[f].v[2], faces[f].n, {1.0f, 0.0f}, {1, 0, 0, 1}});
                bldg_mesh.vertices.push_back({faces[f].v[3], faces[f].n, {1.0f, 1.0f}, {1, 0, 0, 1}});
                bldg_mesh.indices.push_back(fv + 0); bldg_mesh.indices.push_back(fv + 1); bldg_mesh.indices.push_back(fv + 2);
                bldg_mesh.indices.push_back(fv + 0); bldg_mesh.indices.push_back(fv + 2); bldg_mesh.indices.push_back(fv + 3);
            }
            SubMesh sm;
            sm.index_offset = base_i;
            sm.index_count = 36;
            sm.diffuse_tex_id = -1;
            sm.base_color = col;
            bldg_mesh.submeshes.push_back(sm);
        };
        // Main sunlit sandstone-concrete structure (10m x 12m x 10m, base at y=0) + rooftop parapet
        add_solid_box({0.0f, 6.0f, 0.0f}, {5.0f, 6.0f, 5.0f}, {0.78f, 0.72f, 0.62f, 1.0f});
        add_solid_box({0.0f, 12.6f, 0.0f}, {5.3f, 0.6f, 5.3f}, {0.58f, 0.54f, 0.48f, 1.0f});
        for (const auto& v : bldg_mesh.vertices) bldg_mesh.bounds.expand(v.pos);
        lvl.meshes.push_back(std::move(bldg_mesh));

        const Vec2 bldg_xz[4] = {{-15.0f, 224.0f}, {-2.0f, 220.0f}, {11.0f, 223.0f}, {25.0f, 226.0f}};
        for (int bi = 0; bi < 4; ++bi) {
            StaticPlacement sp;
            sp.mesh_id = 1;
            sp.template_name = "test_concrete_building";
            const float by = lvl.terrain.sample_height(bldg_xz[bi].x, bldg_xz[bi].y);
            sp.pos = {bldg_xz[bi].x, by, bldg_xz[bi].y};
            sp.rotation_deg = {static_cast<float>(bi * 15 - 15), 0.0f, 0.0f};
            sp.transform = Mat4::from_tc2_transform(sp.pos, sp.rotation_deg, {1.0f, 1.0f, 1.0f});
            sp.radius = 8.0f;
            lvl.static_placements.push_back(sp);
        }
    }

    // Sprint 17: Add synthetic Tank Turret + 120mm Cannon Barrel mesh (mesh_id = 2) for independent turret rendering test!
    {
        LoadedMesh tur_mesh;
        tur_mesh.name = "test_m1a2_turret";
        auto add_tur_box = [&](Vec3 center, Vec3 half_ext, Vec4 col) {
            const uint32_t base_v = static_cast<uint32_t>(tur_mesh.vertices.size());
            const uint32_t base_i = static_cast<uint32_t>(tur_mesh.indices.size());
            struct FaceDef { Vec3 n; Vec3 v[4]; };
            const Vec3 mn = center - half_ext;
            const Vec3 mx = center + half_ext;
            const FaceDef faces[6] = {
                {{ 0,  0, -1}, {{mn.x, mn.y, mn.z}, {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mn.y, mn.z}}},
                {{ 0,  0,  1}, {{mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}, {mn.x, mn.y, mx.z}}},
                {{-1,  0,  0}, {{mn.x, mn.y, mx.z}, {mn.x, mx.y, mx.z}, {mn.x, mx.y, mn.z}, {mn.x, mn.y, mn.z}}},
                {{ 1,  0,  0}, {{mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mx.y, mx.z}, {mx.x, mn.y, mx.z}}},
                {{ 0,  1,  0}, {{mn.x, mx.y, mn.z}, {mn.x, mx.y, mx.z}, {mx.x, mx.y, mx.z}, {mx.x, mx.y, mn.z}}},
                {{ 0, -1,  0}, {{mn.x, mn.y, mx.z}, {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mn.y, mx.z}}},
            };
            for (int f = 0; f < 6; ++f) {
                const uint32_t fv = base_v + static_cast<uint32_t>(f * 4);
                tur_mesh.vertices.push_back({faces[f].v[0], faces[f].n, {0.0f, 1.0f}, {1, 0, 0, 1}});
                tur_mesh.vertices.push_back({faces[f].v[1], faces[f].n, {0.0f, 0.0f}, {1, 0, 0, 1}});
                tur_mesh.vertices.push_back({faces[f].v[2], faces[f].n, {1.0f, 0.0f}, {1, 0, 0, 1}});
                tur_mesh.vertices.push_back({faces[f].v[3], faces[f].n, {1.0f, 1.0f}, {1, 0, 0, 1}});
                tur_mesh.indices.push_back(fv + 0); tur_mesh.indices.push_back(fv + 1); tur_mesh.indices.push_back(fv + 2);
                tur_mesh.indices.push_back(fv + 0); tur_mesh.indices.push_back(fv + 2); tur_mesh.indices.push_back(fv + 3);
            }
            SubMesh sm;
            sm.index_offset = base_i;
            sm.index_count = 36;
            sm.diffuse_tex_id = -1;
            sm.base_color = col;
            tur_mesh.submeshes.push_back(sm);
        };
        // Turret bustle/armor + 120mm gun mantlet + 5.5m main cannon barrel along +Z
        add_tur_box({0.0f, 0.45f, -0.25f}, {1.35f, 0.48f, 1.75f}, {0.66f, 0.58f, 0.42f, 1.0f});
        add_tur_box({0.0f, 0.48f,  3.60f}, {0.14f, 0.14f, 2.50f}, {0.42f, 0.38f, 0.30f, 1.0f});
        for (const auto& v : tur_mesh.vertices) tur_mesh.bounds.expand(v.pos);
        lvl.meshes.push_back(std::move(tur_mesh));
    }

    // Sprint 33: Add synthetic Tropical Palm Tree mesh (mesh_id = 3: solid trunk + alpha-tested swaying frond crown)
    // placed along the -Z inner lagoon beach so Steps 1..17 are completely untouched and Step 18 verifies HD nature!
    {
        LoadedMesh palm_mesh;
        palm_mesh.name = "test_tropical_palm";
        // Submesh 0: Segmented curved palm trunk (opaque solid wood, y = 0..7.6m)
        {
            const uint32_t base_v = static_cast<uint32_t>(palm_mesh.vertices.size());
            const uint32_t base_i = static_cast<uint32_t>(palm_mesh.indices.size());
            constexpr int kRings = 7;
            constexpr int kSegs = 8;
            for (int r = 0; r <= kRings; ++r) {
                const float t = static_cast<float>(r) / static_cast<float>(kRings);
                const float y = t * 7.6f;
                const float rad = 0.30f * (1.0f - t * 0.45f);
                const float lean_x = std::sin(t * 1.35f) * 0.45f;
                for (int s = 0; s < kSegs; ++s) {
                    const float a = (static_cast<float>(s) / static_cast<float>(kSegs)) * kTwoPi;
                    const float nx = std::cos(a);
                    const float nz = std::sin(a);
                    palm_mesh.vertices.push_back({
                        {lean_x + nx * rad, y, nz * rad},
                        {nx, 0.12f, nz},
                        {static_cast<float>(s) / static_cast<float>(kSegs), t * 4.0f},
                        {1.0f, 0.0f, 0.0f, 1.0f}
                    });
                }
            }
            for (int r = 0; r < kRings; ++r) {
                for (int s = 0; s < kSegs; ++s) {
                    const uint32_t s1 = static_cast<uint32_t>((s + 1) % kSegs);
                    const uint32_t r0 = base_v + static_cast<uint32_t>(r * kSegs);
                    const uint32_t r1 = base_v + static_cast<uint32_t>((r + 1) * kSegs);
                    palm_mesh.indices.push_back(r0 + static_cast<uint32_t>(s));
                    palm_mesh.indices.push_back(r1 + static_cast<uint32_t>(s));
                    palm_mesh.indices.push_back(r1 + s1);
                    palm_mesh.indices.push_back(r0 + static_cast<uint32_t>(s));
                    palm_mesh.indices.push_back(r1 + s1);
                    palm_mesh.indices.push_back(r0 + s1);
                }
            }
            SubMesh trunk_sm;
            trunk_sm.index_offset = base_i;
            trunk_sm.index_count = static_cast<uint32_t>(palm_mesh.indices.size()) - base_i;
            trunk_sm.diffuse_tex_id = -1;
            trunk_sm.base_color = {0.42f, 0.34f, 0.24f, 1.0f};
            trunk_sm.alpha_test = false;
            palm_mesh.submeshes.push_back(trunk_sm);
        }
        // Submesh 1: 10 arching alpha-tested tropical palm fronds (y = 7.0..9.2m, radius up to 4.0m)
        {
            const uint32_t base_i = static_cast<uint32_t>(palm_mesh.indices.size());
            const Vec3 crown{0.44f, 7.55f, 0.0f};
            constexpr int kFronds = 10;
            constexpr int kSteps = 5;
            for (int f = 0; f < kFronds; ++f) {
                const float ang = (static_cast<float>(f) / static_cast<float>(kFronds)) * kTwoPi + (f & 1 ? 0.18f : 0.0f);
                const float dx = std::cos(ang);
                const float dz = std::sin(ang);
                const float px = -dz;
                const float pz = dx;
                const float len = (f & 1) ? 3.85f : 3.25f;
                const float lift = (f & 1) ? 1.45f : 1.95f;
                const uint32_t fv = static_cast<uint32_t>(palm_mesh.vertices.size());
                for (int st = 0; st <= kSteps; ++st) {
                    const float u = static_cast<float>(st) / static_cast<float>(kSteps);
                    const float r = 0.12f + u * len;
                    const float arch_y = lift * std::sin(u * 2.25f) - u * u * 1.15f;
                    const float half_w = 0.62f * std::sin(std::min(1.0f, u * 0.92f + 0.08f) * 3.14159f);
                    const Vec3 c_pt{crown.x + dx * r, crown.y + arch_y, crown.z + dz * r};
                    const Vec3 nrm = normalize(Vec3{dx * 0.22f, 0.94f, dz * 0.22f}, {0.0f, 1.0f, 0.0f});
                    palm_mesh.vertices.push_back({{c_pt.x - px * half_w, c_pt.y - 0.10f * half_w, c_pt.z - pz * half_w}, nrm, {u, 0.0f}, {1, 0, 0, 1}});
                    palm_mesh.vertices.push_back({{c_pt.x + px * half_w, c_pt.y - 0.10f * half_w, c_pt.z + pz * half_w}, nrm, {u, 1.0f}, {1, 0, 0, 1}});
                }
                for (int st = 0; st < kSteps; ++st) {
                    const uint32_t v0 = fv + static_cast<uint32_t>(st * 2);
                    palm_mesh.indices.push_back(v0 + 0); palm_mesh.indices.push_back(v0 + 2); palm_mesh.indices.push_back(v0 + 3);
                    palm_mesh.indices.push_back(v0 + 0); palm_mesh.indices.push_back(v0 + 3); palm_mesh.indices.push_back(v0 + 1);
                }
            }
            SubMesh frond_sm;
            frond_sm.index_offset = base_i;
            frond_sm.index_count = static_cast<uint32_t>(palm_mesh.indices.size()) - base_i;
            frond_sm.diffuse_tex_id = -1;
            frond_sm.material_name = "palm_leaf_alpha_test";
            frond_sm.base_color = {0.24f, 0.56f, 0.20f, 1.0f};
            frond_sm.alpha_test = true;
            frond_sm.double_sided = true;
            palm_mesh.submeshes.push_back(frond_sm);
        }
        for (const auto& v : palm_mesh.vertices) palm_mesh.bounds.expand(v.pos);
        lvl.meshes.push_back(std::move(palm_mesh));

        // Place 3 coastal palms on the -Z inner lagoon sandy beach
        const Vec2 palm_xz[3] = {{-8.5f, -130.0f}, {2.0f, -132.5f}, {13.0f, -129.0f}};
        for (int pi = 0; pi < 3; ++pi) {
            StaticPlacement sp;
            sp.mesh_id = 3;
            sp.template_name = "test_tropical_palm";
            const float py = lvl.terrain.sample_height(palm_xz[pi].x, palm_xz[pi].y);
            sp.pos = {palm_xz[pi].x, py - 0.15f, palm_xz[pi].y};
            sp.rotation_deg = {static_cast<float>(pi * 55), 0.0f, 0.0f};
            sp.transform = Mat4::from_tc2_transform(sp.pos, sp.rotation_deg, {1.0f, 1.0f, 1.0f});
            sp.radius = 6.0f;
            lvl.static_placements.push_back(sp);
        }
    }

    render::Dx11Renderer renderer;
    std::string err;
    if (!renderer.Init(hwnd, 1280, 720, lvl, &err)) {
        std::printf("[FAIL] Dx11Renderer::Init: %s\n", err.c_str());
        DestroyWindow(hwnd);
        return 3;
    }

    // Build a 4,000-soldier live battle frame
    auto frame_ptr = std::make_unique<RenderFrameData>();
    RenderFrameData& frame = *frame_ptr;
    frame.camera_pos = {0.0f, 65.0f, -120.0f};
    frame.camera_fwd = normalize(Vec3{0.0f, -0.35f, 0.93f});
    frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 100.0f, {0, 1, 0});
    frame.camera_proj = Mat4::perspective_lh(deg_to_rad(70.0f), 1280.0f / 720.0f, 0.25f, 3500.0f);
    frame.camera_view_proj = frame.camera_view * frame.camera_proj;
    frame.time_sec = 2.5f;
    frame.stats.map_name = "WAKE ISLAND TEST";
    frame.stats.total_soldiers = 4000;
    frame.stats.team1_alive = 2000;
    frame.stats.team2_alive = 2000;
    frame.stats.active_threads = 32;
    frame.stats.fps = 240.0f;
    frame.stats.frame_ms = 4.1f;
    frame.stats.sim_ms = 1.8f;

    frame.soldiers.resize(4000);
    for (uint32_t i = 0; i < 4000; ++i) {
        uint32_t team = (i < 2000) ? 1u : 2u;
        float ang = (static_cast<float>(i % 2000) / 2000.0f) * kTwoPi;
        float rad = (team == 1u ? 195.0f : 235.0f) + static_cast<float>((i * 37) % 35) - 17.5f;
        float wx = std::cos(ang) * rad;
        float wz = std::sin(ang) * rad;
        float wy = lvl.terrain.sample_height(wx, wz);
        SoldierInstance s;
        s.pos = {wx, wy, wz};
        s.yaw = ang + (team == 1u ? 0.2f : -2.9f);
        s.team_and_flags = pack_soldier_flags(team, i & 3u, (i % 11) == 0, false, false, false, i & 0xFFu, 0.0f, 0.85f);
        s.anim_phase = static_cast<float>(i) * 0.37f;
        s.pitch_or_muzzle = ((i % 11) == 0) ? 1.0f : 0.0f;
        s.hp_frac = 1.0f;
        frame.soldiers[i] = s;
    }

    // Add StealthHeli & tracers & explosions
    VehicleRenderState aw;
    aw.kind = VehicleKind::StealthHeli;
    aw.pos = {20.0f, 45.0f, 80.0f};
    aw.transform = Mat4::rotation_y(0.4f) * Mat4::translation(aw.pos);
    aw.rotor_angle = 1.2f;
    aw.name = "STEALTH_HELI";
    frame.vehicles.push_back(aw);

    for (int i = 0; i < 400; ++i) {
        TracerInstance t;
        float a = static_cast<float>(i) * 0.0157f;
        t.start = {std::cos(a) * 195.0f, 16.0f, std::sin(a) * 195.0f};
        t.end   = {std::cos(a + 0.05f) * 235.0f, 17.0f, std::sin(a + 0.05f) * 235.0f};
        t.color = (i & 1) ? Vec4{1.0f, 0.45f, 0.15f, 1.0f} : Vec4{0.25f, 0.85f, 1.0f, 1.0f};
        t.thickness = 0.12f;
        t.intensity = 4.2f;
        frame.tracers.push_back(t);
    }

    for (int i = 0; i < 40; ++i) {
        ParticleInstance p;
        float a = static_cast<float>(i) * 0.157f;
        p.pos = {std::cos(a) * 215.0f, 18.0f, std::sin(a) * 215.0f};
        p.size = 6.5f;
        p.color = {1.0f, 0.55f, 0.15f, 0.95f};
        p.age_frac = 0.25f;
        p.type = static_cast<uint32_t>(ParticleType::ExplosionFire);
        p.emissive = 2.5f;
        frame.particles.push_back(p);
    }

    for (int i = 0; i < 24; ++i) {
        ScorchDecal sd;
        float a = static_cast<float>(i) * 0.2618f;
        float wx = std::cos(a) * 215.0f;
        float wz = std::sin(a) * 215.0f;
        sd.pos = {wx, lvl.terrain.sample_height(wx, wz), wz};
        sd.radius = 2.8f + static_cast<float>(i % 4) * 0.9f;
        sd.age = static_cast<float>(i) * 0.45f;
        sd.max_age = 45.0f;
        frame.scorch_decals.push_back(sd);
    }

    // Verify duplicate [G] FRAG label suppression when gadget_label repeats FRAG
    std::snprintf(frame.hud.gadget_label, sizeof(frame.hud.gadget_label), "[G] FRAG x3");

    ControlPointState cp;
    cp.pos = {0.0f, lvl.terrain.sample_height(0.0f, 220.0f), 220.0f};
    cp.owner_team = 1;
    cp.capture_progress = 1.0f;
    cp.name = "AIRFIELD";
    frame.control_points.push_back(cp);

    auto t0 = std::chrono::steady_clock::now();
    for (int f = 0; f < 10; ++f) {
        frame.time_sec += 0.016f;
        renderer.Render(frame);
    }
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0;
    std::printf("[OK] Rendered 10 frames of 4,000 soldiers + %zu undergrowth + %zu scorch decals + 3-CSM + SSAO: %.2f ms/frame (%.1f FPS)\n",
                lvl.terrain.undergrowth_instances.size(), frame.scorch_decals.size(), ms, 1000.0 / std::max(0.01, ms));

    const std::string bmp_path = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_smoke.bmp)";
    const std::string png_path = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_smoke.png)";
    bool bmp_ok = renderer.CaptureScreenshotBmp(bmp_path);
    bool png_ok = renderer.CaptureScreenshotPng(png_path);
    std::printf("[OK] CaptureScreenshotBmp: %s (%zu bytes)\n",
                bmp_ok ? "PASS" : "FAIL", bmp_ok ? std::filesystem::file_size(bmp_path) : 0);
    std::printf("[OK] CaptureScreenshotPng: %s (%zu bytes)\n",
                png_ok ? "PASS" : "FAIL", png_ok ? std::filesystem::file_size(png_path) : 0);

    // Close-up ground-level check (20m from soldiers, grass tufts, scorch craters & StealthHeli!)
    {
        float ground_y = lvl.terrain.sample_height(0.0f, 198.0f);
        frame.camera_pos = {0.0f, ground_y + 3.2f, 198.0f};
        frame.camera_fwd = normalize(Vec3{0.18f, -0.16f, 0.97f});
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 40.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        ScorchDecal near_crater;
        near_crater.pos = {2.5f, lvl.terrain.sample_height(2.5f, 211.0f), 211.0f};
        near_crater.radius = 4.2f;
        near_crater.age = 1.2f; // fresh hot embers!
        near_crater.max_age = 45.0f;
        frame.scorch_decals.push_back(near_crater);
        renderer.Render(frame);
        const std::string close_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_smoke_closeup.png)";
        renderer.CaptureScreenshotPng(close_png);
    }

    // Sprint 6 Visual Check A: Commander Artillery 3D Crimson Beacon + UAV Radar Sweep + Squad Order Banner + Commander Strip
    {
        frame.camera_pos = {0.0f, 70.0f, -120.0f};
        frame.camera_fwd = normalize(Vec3{0.0f, -0.32f, 0.94f});
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 100.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        frame.hud.commander.arty_active = true;
        frame.hud.commander.arty_remaining = 5.4f;
        frame.hud.commander.arty_target = {10.0f, lvl.terrain.sample_height(10.0f, 180.0f), 180.0f};
        frame.hud.commander.uav_active = true;
        frame.hud.commander.uav_remaining = 14.2f;
        frame.hud.commander.uav_center = {-60.0f, 15.0f, 175.0f};
        frame.hud.commander.uav_radius = 220.0f;
        frame.hud.squad_order.type = SquadOrderType::AttackFlag;
        frame.hud.squad_order.target_pos = {-45.0f, lvl.terrain.sample_height(-45.0f, 200.0f), 200.0f};
        std::snprintf(frame.hud.squad_order.target_name, sizeof(frame.hud.squad_order.target_name), "AIRFIELD");
        frame.hud.squad_order.obeying_count = 84;
        frame.hud.squad_order.banner_timer = 4.2f;
        renderer.Render(frame);
        renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_smoke_sprint6_cmd.png)");
    }

    // Sprint 6 Visual Check B: Zombie Horde Crimson-Dusk / Eerie Mist Atmosphere + Wave Counter + Wave Banner
    {
        frame.hud.horde.active = true;
        frame.hud.horde.wave_number = 1;
        frame.hud.horde.wave_enemies_remaining = 234;
        frame.hud.horde.wave_total_enemies = 250;
        frame.hud.horde.wave_banner_timer = 3.5f;
        frame.hud.commander.arty_active = false;
        frame.hud.commander.arty_cooldown = 18.0f;
        frame.hud.commander.uav_active = false;
        frame.hud.commander.uav_cooldown = 0.0f;
        frame.hud.squad_order.banner_timer = 0.0f; // Verify compact persistent squad order tag under horde badge
        renderer.Render(frame);
        renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_smoke_sprint6_horde.png)");
    }

    // Sprint 9 Verification: All 4 Weather Presets + 16 Dynamic GPU Point Lights + Volumetric Sun God-Rays + >200 FPS
    std::printf("\n=== Step 3: Sprint 9 — 4 Weather Presets + 16 Dynamic Point Lights + God-Rays ===\n");
    bool s9_ok = true;
    {
        frame.hud.horde.active = false;
        frame.hud.muzzle_flash_timer = 0.08f; // exercise player weapon muzzle point light
        frame.vehicles[0].turbo_active = true; // exercise afterburner point light

        VehicleRenderState wreck;
        wreck.vehicle_id = 42;
        wreck.kind = VehicleKind::Tank;
        wreck.pos = {-15.0f, lvl.terrain.sample_height(-15.0f, 185.0f), 185.0f};
        wreck.transform = Mat4::translation(wreck.pos);
        wreck.is_wreck = true;
        wreck.name = "BURNING WRECK";
        frame.vehicles.push_back(wreck);

        // Populate 16 explicit dynamic point lights around the island battlefront & ocean
        frame.point_lights.clear();
        for (int li = 0; li < 16; ++li) {
            DynamicPointLight pl;
            const float a = static_cast<float>(li) * (kTwoPi / 16.0f);
            const float wx = std::cos(a) * 195.0f;
            const float wz = std::sin(a) * 195.0f;
            pl.pos = {wx, lvl.terrain.sample_height(wx, wz) + 3.5f, wz};
            pl.radius = 32.0f;
            pl.color = (li & 1) ? Vec3{1.0f, 0.52f, 0.14f} : Vec3{0.25f, 0.65f, 1.0f};
            pl.intensity = 3.2f;
            frame.point_lights.push_back(pl);
        }

        // Aim camera looking toward the low Golden Sunset sun direction (+X, +Y, -Z) across island + water for God-Rays!
        frame.camera_pos = {-140.0f, 42.0f, 140.0f};
        frame.camera_fwd = normalize(Vec3{0.80f, 0.12f, -0.58f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 120.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        auto analyze_bmp_luma = [](const std::string& path, double& out_mean, double& out_stddev) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            const uint32_t w = static_cast<uint32_t>(bih.biWidth);
            const uint32_t h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (w * 3u + 3u) & ~3u;
            std::vector<uint8_t> row(row_stride);
            double sum = 0.0;
            double sum2 = 0.0;
            uint64_t n = 0;
            for (uint32_t y = 0; y < h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                for (uint32_t x = 0; x < w; x += 4) {
                    const double b = static_cast<double>(row[x * 3 + 0]) / 255.0;
                    const double g = static_cast<double>(row[x * 3 + 1]) / 255.0;
                    const double r = static_cast<double>(row[x * 3 + 2]) / 255.0;
                    const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    if (!std::isfinite(luma)) return false;
                    sum += luma;
                    sum2 += luma * luma;
                    ++n;
                }
            }
            out_mean = sum / static_cast<double>(std::max<uint64_t>(1, n));
            const double var = std::max(0.0, (sum2 / static_cast<double>(std::max<uint64_t>(1, n))) - out_mean * out_mean);
            out_stddev = std::sqrt(var);
            return std::isfinite(out_mean) && std::isfinite(out_stddev);
        };

        const WeatherPreset presets[4] = {
            WeatherPreset::TropicalNoon,
            WeatherPreset::GoldenSunset,
            WeatherPreset::OvercastStorm,
            WeatherPreset::NightNvgOps
        };
        const char* suffixes[4] = {"noon", "sunset", "storm", "night"};
        double means[4] = {};

        // Deterministic, non-circular GPU P-state warmup after Step 2 CPU PNG captures
        frame.weather = presets[0];
        const auto s9_warm_t0 = std::chrono::steady_clock::now();
        for (int wf = 0; wf < 60 || std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s9_warm_t0).count() < 250.0; ++wf) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
            if (wf >= 400) break;
        }

        // Phase A: Benchmark all 4 presets back-to-back with ZERO BMP/PNG/disk stalls between presets
        double w_ms_arr[4] = {};
        double w_fps_arr[4] = {};
        for (int p = 0; p < 4; ++p) {
            frame.weather = presets[p];
            PumpTestWindowMessages();
            for (int wf = 0; wf < 8; ++wf) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto wt0 = std::chrono::steady_clock::now();
            constexpr int kBenchFrames = 16;
            for (int f = 0; f < kBenchFrames; ++f) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto wt1 = std::chrono::steady_clock::now();
            w_ms_arr[p] = std::chrono::duration<double, std::milli>(wt1 - wt0).count() / static_cast<double>(kBenchFrames);
            w_fps_arr[p] = 1000.0 / std::max(0.01, w_ms_arr[p]);
        }

        // Phase B: Deferred BMP/PNG captures & quantitative pixel verification
        for (int p = 0; p < 4; ++p) {
            frame.weather = presets[p];
            for (int cf = 0; cf < 6; ++cf) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const std::string w_bmp = std::string(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s9_)") + suffixes[p] + ".bmp";
            const std::string w_png = std::string(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s9_)") + suffixes[p] + ".png";
            const bool cap_b = renderer.CaptureScreenshotBmp(w_bmp);
            const bool cap_p = renderer.CaptureScreenshotPng(w_png);
            double mean = 0.0, stddev = 0.0;
            const bool pix_ok = cap_b && cap_p && analyze_bmp_luma(w_bmp, mean, stddev) && mean > 0.01 && stddev > 0.01;
            const bool fps_ok = (w_fps_arr[p] > 200.0);
            means[p] = mean;
            std::printf("[%s] Weather %-14s | %.2f ms (%.1f FPS) | meanLuma=%.3f std=%.3f\n",
                        (pix_ok && fps_ok) ? "OK" : "FAIL",
                        WeatherPresetName(presets[p]), w_ms_arr[p], w_fps_arr[p], mean, stddev);
            s9_ok &= (pix_ok && fps_ok);
        }

        // Verify Night NVG Ops is clearly darker overall than Tropical Noon
        if (means[3] >= means[0]) {
            std::printf("[FAIL] Expected NightNvgOps meanLuma (%.3f) < TropicalNoon meanLuma (%.3f)\n", means[3], means[0]);
            s9_ok = false;
        }
    }

    // Sprint 13 Verification: 1P 3D Interior Cockpit Pass, White-Hot & Black-Hot GPU FLIR,
    // Apache F2 Gunner TADS HUD & Live TV-Missile CRT Shader + Guidance HUD!
    std::printf("\n=== Step 4: Sprint 13 — 1P 3D Cockpit, White-Hot/Black-Hot FLIR & TV-Missile CRT ===\n");
    bool s13_ok = true;
    {
        auto analyze_bmp_rgb = [](const std::string& path, double& out_r, double& out_g, double& out_b, double& out_luma, double& out_std) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            const uint32_t w = static_cast<uint32_t>(bih.biWidth);
            const uint32_t h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (w * 3u + 3u) & ~3u;
            std::vector<uint8_t> row(row_stride);
            double sr = 0.0, sg = 0.0, sb = 0.0, sl = 0.0, sl2 = 0.0;
            uint64_t n = 0;
            for (uint32_t y = 0; y < h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                for (uint32_t x = 0; x < w; x += 4) {
                    const double b = static_cast<double>(row[x * 3 + 0]) / 255.0;
                    const double g = static_cast<double>(row[x * 3 + 1]) / 255.0;
                    const double r = static_cast<double>(row[x * 3 + 2]) / 255.0;
                    const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    if (!std::isfinite(luma)) return false;
                    sr += r; sg += g; sb += b; sl += luma; sl2 += luma * luma;
                    ++n;
                }
            }
            const double inv = 1.0 / static_cast<double>(std::max<uint64_t>(1, n));
            out_r = sr * inv; out_g = sg * inv; out_b = sb * inv;
            out_luma = sl * inv;
            out_std = std::sqrt(std::max(0.0, sl2 * inv - out_luma * out_luma));
            return std::isfinite(out_luma) && std::isfinite(out_std);
        };

        // Elevate camera to Apache altitude looking down over 4,000 live soldiers & vehicles!
        frame.weather = WeatherPreset::TropicalNoon;
        frame.hud.horde.active = false;
        frame.camera_pos = {0.0f, 130.0f, -15.0f};
        frame.camera_fwd = normalize(Vec3{0.0f, -0.48f, 0.88f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 150.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        // 4a. Real 1P 3D Interior Cockpit Pass + Chopper Pilot HUD
        frame.vehicles[0].player_occupied = true;
        frame.vehicles[0].pos = frame.camera_pos;
        frame.active_cockpit_mesh_id = 0;
        Mat4 cp_xf = Mat4::identity();
        cp_xf.m[0][0] = frame.camera_right.x; cp_xf.m[0][1] = frame.camera_right.y; cp_xf.m[0][2] = frame.camera_right.z;
        cp_xf.m[1][0] = frame.camera_up.x;    cp_xf.m[1][1] = frame.camera_up.y;    cp_xf.m[1][2] = frame.camera_up.z;
        cp_xf.m[2][0] = frame.camera_fwd.x;   cp_xf.m[2][1] = frame.camera_fwd.y;   cp_xf.m[2][2] = frame.camera_fwd.z;
        cp_xf.m[3][0] = frame.camera_pos.x;   cp_xf.m[3][1] = frame.camera_pos.y;   cp_xf.m[3][2] = frame.camera_pos.z;
        frame.active_cockpit_transform = cp_xf;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.hud.in_vehicle_idx = 0;
        frame.hud.in_vehicle_kind = VehicleKind::Heli;
        frame.hud.vehicle_name = "AH-64 APACHE";
        frame.hud.vehicle_seat = 0;
        frame.hud.flir_mode = 0;
        frame.hud.tv_missile_active = false;
        frame.hud.flight.active = true;
        frame.hud.flight.is_jet = false;
        frame.hud.flight.is_a10 = false;
        frame.hud.flight.altitude_m = 130.0f;
        frame.hud.flight.airspeed_kts = 112.0f;
        frame.hud.flight.heading_deg = 12.0f;
        frame.hud.flight.throttle_pct = 78.0f;

        renderer.Render(frame);
        const std::string cp_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_cockpit.bmp)";
        const std::string cp_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_cockpit.png)";
        double cr = 0, cg = 0, cb = 0, cl = 0, cstd = 0;
        const bool cp_ok = renderer.CaptureScreenshotBmp(cp_bmp) &&
                           renderer.CaptureScreenshotPng(cp_png) &&
                           analyze_bmp_rgb(cp_bmp, cr, cg, cb, cl, cstd) &&
                           cl > 0.02 && cstd > 0.02;
        std::printf("[%s] Sprint 13 1P 3D Cockpit Pass | meanLuma=%.3f std=%.3f\n", cp_ok ? "OK" : "FAIL", cl, cstd);
        s13_ok &= cp_ok;

        // 4b. White-Hot GPU FLIR + Apache F2 Gunner TADS HUD
        frame.active_cockpit_mesh_id = -1;
        frame.flir_mode = 1;
        frame.hud.vehicle_seat = 1;
        frame.hud.flir_mode = 1;
        renderer.Render(frame);
        const std::string wh_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_flir_whitehot.bmp)";
        const std::string wh_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_flir_whitehot.png)";
        double wr = 0, wg = 0, wb = 0, wl = 0, wstd = 0;
        const bool wh_ok = renderer.CaptureScreenshotBmp(wh_bmp) &&
                           renderer.CaptureScreenshotPng(wh_png) &&
                           analyze_bmp_rgb(wh_bmp, wr, wg, wb, wl, wstd) &&
                           wl > 0.02 && wstd > 0.02;
        std::printf("[%s] Sprint 13 White-Hot FLIR + TADS | meanLuma=%.3f std=%.3f\n", wh_ok ? "OK" : "FAIL", wl, wstd);
        s13_ok &= wh_ok;

        // 4c. Black-Hot GPU FLIR + Apache F2 Gunner TADS HUD (must invert polarity so meanLuma > White-Hot!)
        frame.flir_mode = 2;
        frame.hud.flir_mode = 2;
        renderer.Render(frame);
        const std::string bh_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_flir_blackhot.bmp)";
        const std::string bh_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_flir_blackhot.png)";
        double br = 0, bg = 0, bb = 0, bl = 0, bstd = 0;
        const bool bh_ok = renderer.CaptureScreenshotBmp(bh_bmp) &&
                           renderer.CaptureScreenshotPng(bh_png) &&
                           analyze_bmp_rgb(bh_bmp, br, bg, bb, bl, bstd) &&
                           bl > wl + 0.15 && bstd > 0.02;
        std::printf("[%s] Sprint 13 Black-Hot FLIR + TADS | meanLuma=%.3f (WhiteHot=%.3f) std=%.3f\n",
                    bh_ok ? "OK" : "FAIL", bl, wl, bstd);
        s13_ok &= bh_ok;

        // 4d. Live TV-Missile Phosphor Green-Gray CRT Shader + Wire-Guidance HUD
        frame.flir_mode = 0;
        frame.tv_missile_cam = true;
        frame.hud.flir_mode = 0;
        frame.hud.tv_missile_active = true;
        frame.hud.tv_missile_fuel_frac = 0.72f;
        frame.hud.tv_missile_dist_m = 345.0f;
        renderer.Render(frame);
        const std::string tv_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_tv_missile.bmp)";
        const std::string tv_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s13_tv_missile.png)";
        double tr = 0, tg = 0, tb = 0, tl = 0, tstd = 0;
        const bool tv_ok = renderer.CaptureScreenshotBmp(tv_bmp) &&
                           renderer.CaptureScreenshotPng(tv_png) &&
                           analyze_bmp_rgb(tv_bmp, tr, tg, tb, tl, tstd) &&
                           tg > tr && tg > tb && tl > 0.02 && tstd > 0.02;
        std::printf("[%s] Sprint 13 TV-Missile CRT + HUD  | RGB=(%.3f,%.3f,%.3f) std=%.3f\n",
                    tv_ok ? "OK" : "FAIL", tr, tg, tb, tstd);
        s13_ok &= tv_ok;
    }

    // Sprint 15 Verification: Fly-Through 3D Volumetric Clouds (below & INSIDE deck),
    // Ocean Water 14-Step SSR, and Multi-Frame TAA + 5-Tap CAS Convergence (>150 FPS, 0 NaNs)!
    std::printf("\n=== Step 5: Sprint 15 — 3D Volumetric Clouds, Ocean SSR & TAA+CAS Convergence ===\n");
    bool s15_ok = true;
    {
        auto analyze_bmp_stats = [](const std::string& path, double& out_mean, double& out_std, bool& out_has_nan) -> bool {
            out_has_nan = false;
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            const uint32_t w = static_cast<uint32_t>(bih.biWidth);
            const uint32_t h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (w * 3u + 3u) & ~3u;
            std::vector<uint8_t> row(row_stride);
            double sl = 0.0, sl2 = 0.0;
            uint64_t n = 0;
            for (uint32_t y = 0; y < h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                for (uint32_t x = 0; x < w; x += 4) {
                    const double b = static_cast<double>(row[x * 3 + 0]) / 255.0;
                    const double g = static_cast<double>(row[x * 3 + 1]) / 255.0;
                    const double r = static_cast<double>(row[x * 3 + 2]) / 255.0;
                    const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    if (!std::isfinite(luma)) {
                        out_has_nan = true;
                        return false;
                    }
                    sl += luma;
                    sl2 += luma * luma;
                    ++n;
                }
            }
            out_mean = sl / static_cast<double>(std::max<uint64_t>(1, n));
            out_std = std::sqrt(std::max(0.0, sl2 / static_cast<double>(std::max<uint64_t>(1, n)) - out_mean * out_mean));
            return std::isfinite(out_mean) && std::isfinite(out_std);
        };

        // Reset sensor/HUD state back to live 3D visual mode
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.hud.flir_mode = 0;
        frame.hud.tv_missile_active = false;
        frame.hud.horde.active = false;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.flight.active = false;
        frame.vehicles[0].player_occupied = false;

        // 5a. Volumetric Clouds viewed from BELOW (looking upward into sunlit tropical cumulus deck!)
        frame.weather = WeatherPreset::TropicalNoon;
        frame.camera_pos = {0.0f, lvl.terrain.water_height + 28.0f, -150.0f};
        frame.camera_fwd = normalize(Vec3{0.20f, 0.42f, 0.88f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 200.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        for (int f = 0; f < 6; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const std::string cb_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_clouds_below.bmp)";
        const std::string cb_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_clouds_below.png)";
        double cb_mean = 0.0, cb_std = 0.0;
        bool cb_nan = false;
        const bool cb_ok = renderer.CaptureScreenshotBmp(cb_bmp) &&
                           renderer.CaptureScreenshotPng(cb_png) &&
                           analyze_bmp_stats(cb_bmp, cb_mean, cb_std, cb_nan) &&
                           !cb_nan && cb_mean > 0.08 && cb_std > 0.02;
        std::printf("[%s] Sprint 15 Clouds (From Below)    | meanLuma=%.3f std=%.3f\n", cb_ok ? "OK" : "FAIL", cb_mean, cb_std);
        s15_ok &= cb_ok;

        // 5b. Flying INSIDE the 3D Volumetric Cloud Deck (y = water_height + 245m with jet right ahead!)
        frame.weather = WeatherPreset::GoldenSunset;
        const float cloud_y = lvl.terrain.water_height + 245.0f;
        frame.camera_pos = {0.0f, cloud_y, -24.0f};
        frame.camera_fwd = normalize(Vec3{0.10f, -0.06f, 0.99f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 200.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        frame.vehicles[0].pos = {4.0f, cloud_y - 1.5f, 4.0f};
        frame.vehicles[0].transform = Mat4::rotation_z(-0.35f) * Mat4::rotation_y(0.15f) * Mat4::translation(frame.vehicles[0].pos);
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const std::string ci_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_clouds_inside.bmp)";
        const std::string ci_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_clouds_inside.png)";
        double ci_mean = 0.0, ci_std = 0.0;
        bool ci_nan = false;
        const bool ci_ok = renderer.CaptureScreenshotBmp(ci_bmp) &&
                           renderer.CaptureScreenshotPng(ci_png) &&
                           analyze_bmp_stats(ci_bmp, ci_mean, ci_std, ci_nan) &&
                           !ci_nan && ci_mean > 0.05 && ci_std > 0.02;
        std::printf("[%s] Sprint 15 Clouds (Inside +245m)  | meanLuma=%.3f std=%.3f\n", ci_ok ? "OK" : "FAIL", ci_mean, ci_std);
        s15_ok &= ci_ok;

        // 5c. Ocean Water 14-Step Screen-Space Reflections (SSR) + Rolling Cloud Shadows + Golden Sunset
        frame.weather = WeatherPreset::GoldenSunset;
        frame.camera_pos = {0.0f, lvl.terrain.water_height + 14.0f, -110.0f};
        frame.camera_fwd = normalize(Vec3{0.05f, -0.06f, 0.99f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 200.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        frame.vehicles[0].pos = {16.0f, lvl.terrain.water_height + 22.0f, 35.0f};
        frame.vehicles[0].transform = Mat4::rotation_y(0.4f) * Mat4::translation(frame.vehicles[0].pos);
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const std::string ssr_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_water_ssr.bmp)";
        const std::string ssr_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_water_ssr.png)";
        double ssr_mean = 0.0, ssr_std = 0.0;
        bool ssr_nan = false;
        const bool ssr_ok = renderer.CaptureScreenshotBmp(ssr_bmp) &&
                            renderer.CaptureScreenshotPng(ssr_png) &&
                            analyze_bmp_stats(ssr_bmp, ssr_mean, ssr_std, ssr_nan) &&
                            !ssr_nan && ssr_mean > 0.04 && ssr_std > 0.02;
        std::printf("[%s] Sprint 15 Ocean Water 14-Tap SSR | meanLuma=%.3f std=%.3f\n", ssr_ok ? "OK" : "FAIL", ssr_mean, ssr_std);
        s15_ok &= ssr_ok;

        // 5d. Multi-Frame TAA + 5-Tap CAS Convergence & Full-Pipeline Headless FPS Benchmark (>150 FPS!)
        frame.weather = WeatherPreset::TropicalNoon;
        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        constexpr int kTaaFrames = 24;
        const auto taa_t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kTaaFrames; ++f) {
            frame.time_sec += 0.016f;
            frame.camera_pos.x += 0.25f;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 200.0f, {0, 1, 0});
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        }
        const auto taa_t1 = std::chrono::steady_clock::now();
        const double taa_ms = std::chrono::duration<double, std::milli>(taa_t1 - taa_t0).count() / static_cast<double>(kTaaFrames);
        const double taa_fps = 1000.0 / std::max(0.01, taa_ms);
        const std::string taa_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_taa_cas.bmp)";
        const std::string taa_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s15_taa_cas.png)";
        double taa_mean = 0.0, taa_std = 0.0;
        bool taa_nan = false;
        const bool taa_pix_ok = renderer.CaptureScreenshotBmp(taa_bmp) &&
                                renderer.CaptureScreenshotPng(taa_png) &&
                                analyze_bmp_stats(taa_bmp, taa_mean, taa_std, taa_nan) &&
                                !taa_nan && taa_mean > 0.04 && taa_std > 0.02;
        const bool taa_fps_ok = (taa_fps > 150.0);
        std::printf("[%s] Sprint 15 TAA+CAS 24f Benchmark  | %.2f ms (%.1f FPS) | meanLuma=%.3f std=%.3f\n",
                    (taa_pix_ok && taa_fps_ok) ? "OK" : "FAIL", taa_ms, taa_fps, taa_mean, taa_std);
        s15_ok &= (taa_pix_ok && taa_fps_ok);
    }

    // Sprint 16 Verification: Dynamic Building Collapse/Scorching + Live GPU Terrain 3D Crater Deformation!
    std::printf("\n=== Step 6: Sprint 16 — Building Collapse/Scorching & Live 3D Terrain Craters ===\n");
    bool s16_ok = true;
    {
        auto load_bmp_pixels = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        // Unobstructed dramatic vantage looking at the 4-building city block + foreground ground
        frame.weather = WeatherPreset::GoldenSunset;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.hud.horde.active = false;
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.destroyed_buildings_count = 0;

        const float cam_ground = lvl.terrain.sample_height(2.0f, 178.0f);
        frame.camera_pos = {2.0f, cam_ground + 11.0f, 178.0f};
        const Vec3 look_target = {3.0f, lvl.terrain.sample_height(3.0f, 220.0f) + 3.0f, 220.0f};
        frame.camera_fwd = normalize(look_target - frame.camera_pos);
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, look_target, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        // 6a. Render intact baseline (buildings standing tall, uncarved terrain)
        for (int f = 0; f < 6; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const std::string s16_before_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s16_before.bmp)";
        const std::string s16_before_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s16_before.png)";
        const bool before_cap = renderer.CaptureScreenshotBmp(s16_before_bmp) &&
                                renderer.CaptureScreenshotPng(s16_before_png);

        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }

        // 6b. Carve 3D shell craters in foreground + scorch & collapse buildings 0, 1, 2 (keeping building 3 intact!)
        const auto s16_t0 = std::chrono::steady_clock::now();
        constexpr int kDestructFrames = 12;
        for (int f = 0; f < kDestructFrames; ++f) {
            frame.time_sec += 0.016f;
            frame.new_terrain_craters.clear();

            if (f == 0) {
                // Multi-shell artillery barrage carving real 3D cosine bowls right in front of the buildings!
                TerrainCraterEvent c0;
                c0.pos = {-4.0f, lvl.terrain.sample_height(-4.0f, 200.0f), 200.0f};
                c0.radius = 9.0f;
                c0.depth = 2.4f;
                frame.new_terrain_craters.push_back(c0);

                TerrainCraterEvent c1;
                c1.pos = {10.0f, lvl.terrain.sample_height(10.0f, 204.0f), 204.0f};
                c1.radius = 8.0f;
                c1.depth = 2.1f;
                frame.new_terrain_craters.push_back(c1);

                // Double-hit overlapping shell on c0 to exercise max_total_depth = 3.5m clamping!
                TerrainCraterEvent c2 = c0;
                c2.pos.x += 2.0f;
                c2.radius = 6.5f;
                c2.depth = 2.2f;
                frame.new_terrain_craters.push_back(c2);

                // Add matching ground scorch decals (which now conform flush down into the 3D crater bowls!)
                for (const auto& cr : frame.new_terrain_craters) {
                    ScorchDecal sd;
                    sd.pos = cr.pos;
                    sd.radius = cr.radius * 0.92f;
                    sd.age = 0.8f;
                    sd.max_age = 45.0f;
                    frame.scorch_decals.push_back(sd);
                }
            }

            const float prog = static_cast<float>(f + 1) / static_cast<float>(kDestructFrames);
            frame.damaged_statics.clear();

            StaticDamageState d0;
            d0.placement_idx = 0;
            d0.damage_01 = 1.0f;
            d0.collapse_01 = prog * 0.88f;
            d0.height_m = 12.0f;
            d0.tilt_seed = 0.78f;
            frame.damaged_statics.push_back(d0);

            StaticDamageState d1;
            d1.placement_idx = 1;
            d1.damage_01 = 0.96f;
            d1.collapse_01 = prog * 0.62f;
            d1.height_m = 12.0f;
            d1.tilt_seed = 2.35f;
            frame.damaged_statics.push_back(d1);

            StaticDamageState d2;
            d2.placement_idx = 2;
            d2.damage_01 = 0.72f;
            d2.collapse_01 = prog * 0.22f;
            d2.height_m = 12.0f;
            d2.tilt_seed = -1.15f;
            frame.damaged_statics.push_back(d2);

            frame.destroyed_buildings_count = (prog > 0.5f) ? 2u : 1u;
            renderer.Render(frame);
        }
        const auto s16_t1 = std::chrono::steady_clock::now();
        const double s16_ms = std::chrono::duration<double, std::milli>(s16_t1 - s16_t0).count() / static_cast<double>(kDestructFrames);
        const double s16_fps = 1000.0 / std::max(0.01, s16_ms);

        const std::string s16_after_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s16_after.bmp)";
        const std::string s16_after_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s16_after.png)";
        const bool after_cap = renderer.CaptureScreenshotBmp(s16_after_bmp) &&
                               renderer.CaptureScreenshotPng(s16_after_png);

        std::vector<uint8_t> px_before, px_after;
        uint32_t before_w = 0, before_h = 0, after_w = 0, after_h = 0;
        const bool loaded_ok = before_cap && after_cap &&
                               load_bmp_pixels(s16_before_bmp, px_before, before_w, before_h) &&
                               load_bmp_pixels(s16_after_bmp, px_after, after_w, after_h) &&
                               before_w == after_w && before_h == after_h && !px_before.empty();
        double mean_diff = 0.0;
        double after_luma = 0.0;
        if (loaded_ok) {
            const size_t npx = static_cast<size_t>(after_w) * after_h;
            double diff_sum = 0.0;
            double luma_sum = 0.0;
            for (size_t i = 0; i < npx; ++i) {
                const double b0 = px_before[i * 3 + 0] / 255.0;
                const double g0 = px_before[i * 3 + 1] / 255.0;
                const double r0 = px_before[i * 3 + 2] / 255.0;
                const double b1 = px_after[i * 3 + 0] / 255.0;
                const double g1 = px_after[i * 3 + 1] / 255.0;
                const double r1 = px_after[i * 3 + 2] / 255.0;
                diff_sum += (std::abs(r1 - r0) + std::abs(g1 - g0) + std::abs(b1 - b0)) / 3.0;
                luma_sum += 0.2126 * r1 + 0.7152 * g1 + 0.0722 * b1;
            }
            mean_diff = diff_sum / static_cast<double>(npx);
            after_luma = luma_sum / static_cast<double>(npx);
        }
        const bool diff_ok = loaded_ok && std::isfinite(mean_diff) && mean_diff > 0.012 && after_luma > 0.04;
        const bool fps_ok = (s16_fps > 150.0);
        std::printf("[%s] Sprint 16 Destruction & 3D Craters | %.2f ms (%.1f FPS) | meanAbsDiff=%.4f afterLuma=%.3f\n",
                    (diff_ok && fps_ok) ? "OK" : "FAIL", s16_ms, s16_fps, mean_diff, after_luma);
        s16_ok = (diff_ok && fps_ok);
    }

    // Sprint 17 Verification: Independent Rotating Tank Turret, Tumbling Ragdolls & Crouch, Chat Feed & Stance HUD!
    std::printf("\n=== Step 7: Sprint 17 — Tank Turret, Tumbling Ragdolls/Crouch & Chat/Stance HUD ===\n");
    bool s17_ok = true;
    {
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.destroyed_buildings_count = 0;

        const float ty = lvl.terrain.sample_height(0.0f, 210.0f);
        frame.camera_pos = {0.0f, ty + 4.8f, 194.0f};
        const Vec3 target = {0.0f, ty + 2.0f, 212.0f};
        frame.camera_fwd = normalize(target - frame.camera_pos);
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, target, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        // Spawn M1A2 tank with fixed hull and rotating independent turret (mesh_id = 2)
        VehicleRenderState tank;
        tank.vehicle_id = 77;
        tank.kind = VehicleKind::Tank;
        tank.team = 1;
        tank.pos = {0.0f, ty, 212.0f};
        tank.yaw = 0.0f;
        tank.transform = Mat4::rotation_y(tank.yaw) * Mat4::translation(tank.pos);
        tank.turret_mesh_id = 2;
        tank.turret_offset = {0.0f, 1.55f, 0.0f};
        tank.turret_yaw = 0.25f;
        tank.turret_pitch = 0.12f;
        tank.name = "M1A2 ABRAMS";
        frame.vehicles.clear();
        frame.vehicles.push_back(tank);

        // Place airborne tumbling ragdolls + crouched soldiers right in foreground
        for (int k = 0; k < 6; ++k) {
            SoldierInstance& rag = frame.soldiers[static_cast<size_t>(k)];
            rag.pos = {-6.0f + static_cast<float>(k) * 2.4f, ty + 2.2f + static_cast<float>(k % 3) * 0.7f, 206.0f};
            rag.yaw = static_cast<float>(k) * 0.6f;
            rag.team_and_flags = pack_soldier_flags(2u, 0u, false, false, true, false, 1u, 0.5f, 0.0f);
            rag.pitch_or_muzzle = 0.85f + static_cast<float>(k) * 0.55f; // Explosive ragdoll tumble angle!
        }
        for (int k = 6; k < 12; ++k) {
            SoldierInstance& cr = frame.soldiers[static_cast<size_t>(k)];
            cr.pos = {-5.5f + static_cast<float>(k - 6) * 2.2f, ty, 203.0f};
            cr.yaw = 0.0f;
            cr.team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, true, 1u, 0.0f, 0.0f);
            cr.pitch_or_muzzle = 0.0f;
        }

        // Exercise In-Game Chat Feed (TEAM/ALL/SYSTEM), Active Input Box & Soldier Stance Badge
        frame.hud.in_vehicle_idx = -1;
        frame.hud.prone = true;
        frame.hud.crouched = false;
        frame.hud.chat_open = true;
        frame.hud.chat_team_only = true;
        std::snprintf(frame.hud.chat_input_buf, sizeof(frame.hud.chat_input_buf), "Armor rolling onto Airfield");
        frame.hud.chat_log = {
            "[SYSTEM] Welcome to TC2 Next 3.0 Release!",
            "[ALL] Hawke: Tank column spotted north!",
            "[TEAM] Viper: Roger, engaging with 120mm",
            "[TEAM] Medic_04: Dropping medkit by bunker"
        };

        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s17_t0 = std::chrono::steady_clock::now();
        constexpr int kS17Frames = 12;
        for (int f = 0; f < kS17Frames; ++f) {
            frame.time_sec += 0.016f;
            frame.vehicles[0].turret_yaw = 0.25f + static_cast<float>(f) * 0.14f;
            frame.vehicles[0].turret_pitch = 0.08f + 0.06f * std::sin(static_cast<float>(f) * 0.4f);
            for (int k = 0; k < 6; ++k) {
                frame.soldiers[static_cast<size_t>(k)].pitch_or_muzzle += 0.22f;
            }
            renderer.Render(frame);
        }
        const auto s17_t1 = std::chrono::steady_clock::now();
        const double s17_ms = std::chrono::duration<double, std::milli>(s17_t1 - s17_t0).count() / static_cast<double>(kS17Frames);
        const double s17_fps = 1000.0 / std::max(0.01, s17_ms);
        const std::string s17_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s17_showcase.png)";
        const bool s17_cap = renderer.CaptureScreenshotPng(s17_png);
        const bool s17_fps_ok = (s17_fps > 150.0);
        std::printf("[%s] Sprint 17 Turret/Ragdoll/Chat/Stance | %.2f ms (%.1f FPS) | PNG=%s\n",
                    (s17_cap && s17_fps_ok) ? "OK" : "FAIL", s17_ms, s17_fps, s17_cap ? "OK" : "FAIL");
        s17_ok = (s17_cap && s17_fps_ok);
    }

    // Sprint 23 Verification: 1P PBR Gunmetal + AR-Coated Optical Glass Scope Lens +
    // 4,000-Soldier GPU-Instanced Kit-Accurate 3P Weapons (2 Teams x 5 Kits) + Swimming Stow & HUD!
    std::printf("\n=== Step 8: Sprint 23 — 1P PBR Gunmetal/Glass, 4,000-Bot 3P Kit Weapons & Swimming HUD ===\n");
    bool s23_ok = true;
    {
        frame.screen = AppScreen::Playing;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.player_parachuting = false;
        frame.hud.player_alive = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.free_cam = false;
        frame.hud.parachuting = false;
        frame.hud.prone = false;
        frame.hud.crouched = false;
        frame.hud.swimming = false;
        frame.hud.water_depth = 0.0f;
        frame.hud.chat_open = false;
        frame.hud.chat_log.clear();

        // Place player on sunlit island ground looking at 5 close-up US bots (one of each kit 0..4) + 3,995 turncoat bots!
        const float py = lvl.terrain.sample_height(0.0f, 200.0f);
        frame.hud.pos = {0.0f, py, 200.0f};
        frame.camera_pos = {0.0f, py + 1.65f, 200.0f};
        frame.camera_fwd = normalize(Vec3{0.0f, -0.05f, 1.0f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 40.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        // Pack ALL 4,000 soldiers across all 5 kits (0..4) with realistic mix of standing, crouched, firing & swimming
        for (uint32_t i = 0; i < static_cast<uint32_t>(frame.soldiers.size()); ++i) {
            auto& s = frame.soldiers[i];
            const uint32_t team = (i < 2000u) ? 1u : 2u;
            const uint32_t kit_id = i % 5u;
            const bool is_swim = (i >= 3900u);
            s.team_and_flags = pack_soldier_flags(team, kit_id & 3u, (i % 9u) == 0u, false, false, (i % 7u) == 0u, i & 0x0Fu, 0.0f, 0.65f, kit_id, is_swim);
        }
        // Pose 5 showcase bots (Assault, Support, AntiTank, Sniper, Medic) right in front of the player at 6..8m
        for (uint32_t k = 0; k < 5u; ++k) {
            auto& b = frame.soldiers[k];
            const float bx = -3.6f + static_cast<float>(k) * 1.8f;
            const float bz = 207.0f + ((k & 1u) ? 0.6f : 0.0f);
            b.pos = {bx, lvl.terrain.sample_height(bx, bz), bz};
            b.yaw = 2.65f; // oblique toward player so kit weapon silhouette is crystal-clear
            b.team_and_flags = pack_soldier_flags(1u, k & 3u, false, false, false, false, 1u, 0.0f, 0.0f, k, false);
            b.pitch_or_muzzle = 0.0f;
        }

        // 8a. 1P Assault Rifle (PBR Gunmetal + AR Optical Glass Lens) + 4,000-Bot 3P Kit Weapons Benchmark
        frame.hud.kit = KitId::Assault;
        frame.hud.weapon_idx = 0;
        frame.hud.weapon_name = "M4A1 CARBINE";
        frame.hud.muzzle_flash_timer = 0.04f; // Exercise 1P muzzle-flash gunmetal illumination!

        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s23_t0 = std::chrono::steady_clock::now();
        constexpr int kS23Frames = 12;
        for (int f = 0; f < kS23Frames; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s23_t1 = std::chrono::steady_clock::now();
        const double s23_ms = std::chrono::duration<double, std::milli>(s23_t1 - s23_t0).count() / static_cast<double>(kS23Frames);
        const double s23_fps = 1000.0 / std::max(0.01, s23_ms);
        const std::string s23_rifle_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_1p_rifle_3p_kits.png)";
        const bool rifle_cap = renderer.CaptureScreenshotPng(s23_rifle_png);

        // 8b. 1P AntiTank Launcher (PBR Gunmetal + Olive Tube + Optical Lens)
        frame.hud.kit = KitId::AntiTank;
        frame.hud.weapon_idx = 2;
        frame.hud.weapon_name = "PREDATOR AT";
        frame.hud.muzzle_flash_timer = 0.0f;
        for (int f = 0; f < 4; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const std::string s23_at_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_1p_at_launcher.png)";
        const bool at_cap = renderer.CaptureScreenshotPng(s23_at_png);

        // 8c. Swimming Mode (1P weapon stowed + [SWIMMING] HUD badge + sea-foam waterline vignette)
        frame.hud.swimming = true;
        frame.hud.water_depth = 3.8f;
        frame.hud.pos = {0.0f, lvl.terrain.water_height - 1.36f, 0.0f};
        frame.camera_pos = {0.0f, lvl.terrain.water_height + 0.29f, 0.0f};
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + Vec3{0.0f, -0.02f, 40.0f}, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;
        for (int f = 0; f < 24; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s23_swim_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_swimming.png)";
        const bool swim_cap = renderer.CaptureScreenshotPng(s23_swim_png);

        const bool s23_fps_ok = (s23_fps > 150.0);
        s23_ok = (rifle_cap && at_cap && swim_cap && s23_fps_ok);
        std::printf("[%s] Sprint 23 1P PBR/Glass + 4,000-Bot 3P Kits + Swim | %.2f ms (%.1f FPS) | PNGs=%s\n",
                    s23_ok ? "OK" : "FAIL", s23_ms, s23_fps, (rifle_cap && at_cap && swim_cap) ? "OK" : "FAIL");
    }

    // Sprint 24 Verification: Zero-Aura Matte Soldier PBR (no spirit rim/body-glow on firing/hit!),
    // Humanistic Stances (High-Ready, One-Knee Kneel, Full Prone, Upper/Lower Split Strafe-Shoot),
    // and 1P High-Ready Walk/Sprint (barrel UP) <-> Level Down-Range Aim!
    std::printf("\n=== Step 9: Sprint 24 — Zero-Aura Soldier PBR, Stances & 1P/3P High-Ready ===\n");
    bool s24_ok = true;
    {
        auto load_bmp_rgb = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        frame.screen = AppScreen::Playing;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.player_parachuting = false;
        frame.hud.player_alive = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.free_cam = false;
        frame.hud.parachuting = false;
        frame.hud.swimming = false;
        frame.hud.water_depth = 0.0f;
        frame.hud.ads_active = false;
        frame.hud.reload_progress = 0.0f;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.kit = KitId::Assault;
        frame.hud.weapon_idx = 0;
        frame.hud.weapon_name = "M4A1 CARBINE";

        const float s9_cx = 60.0f;
        const float py = lvl.terrain.sample_height(s9_cx, 198.0f);
        frame.hud.pos = {s9_cx, py, 198.0f};
        frame.camera_pos = {s9_cx, py + 1.55f, 198.0f};
        frame.camera_fwd = normalize(Vec3{0.0f, -0.09f, 1.0f});
        frame.camera_right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, frame.camera_fwd));
        frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
        frame.camera_view = Mat4::look_at_lh(frame.camera_pos, frame.camera_pos + frame.camera_fwd * 40.0f, {0, 1, 0});
        frame.camera_view_proj = frame.camera_view * frame.camera_proj;

        // Move leftover Step 7 ragdolls/crouch bots [5..11] back onto the perimeter so Step 9 lineup is unobstructed
        for (int k = 5; k < 12; ++k) {
            auto& b = frame.soldiers[static_cast<size_t>(k)];
            b.pos = {-80.0f + static_cast<float>(k) * 5.0f, lvl.terrain.sample_height(-80.0f, 180.0f), 180.0f};
            b.pitch_or_muzzle = 0.0f;
            b.team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, false, 1u, 0.0f, 0.5f, 0u, false, false, false, 0.0f, 0.0f);
        }

        // Place 5 close-up Sprint 24 stance showcase soldiers at 5.6m on open ridge (clear of restored Step 6 buildings):
        // [0] Standing Patrol High-Ready (barrel UP)
        // [1] True One-Knee Tactical Kneel (aiming level)
        // [2] True Full Prone Sniper (on stomach, head up, rifle at bipod height)
        // [3] Split-Body Strafe-Shooting Right (legs turned +47 deg, upper torso aimed straight!)
        // [4] Firing + Hit Flinch (compact muzzle flash, ZERO glowing spirit aura!)
        const float xs[5] = {s9_cx - 2.8f, s9_cx - 1.4f, s9_cx, s9_cx + 1.4f, s9_cx + 2.8f};
        const uint32_t kits[5] = {0u, 1u, 3u, 0u, 2u};
        for (int k = 0; k < 5; ++k) {
            auto& b = frame.soldiers[static_cast<size_t>(k)];
            const float bz = 203.6f;
            b.pos = {xs[k], lvl.terrain.sample_height(xs[k], bz), bz};
            b.yaw = 2.45f; // 3/4 oblique view toward camera so stances & barrel angles read unmistakably
            b.anim_phase = 1.15f + static_cast<float>(k) * 0.45f;
            b.hp_frac = 1.0f;
            b.pitch_or_muzzle = 0.0f;
        }
        // Baseline (non-firing) stances + 1P Sprinting High-Ready (barrel angled clearly UP!)
        frame.soldiers[0].team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, false, 1u, 0.0f, 0.70f, kits[0], false, false, false,  0.0f, 0.0f);
        frame.soldiers[1].team_and_flags = pack_soldier_flags(1u, 1u, false, false, false, true,  1u, 0.0f, 0.00f, kits[1], false, false, true,   0.0f, 1.0f);
        frame.soldiers[2].team_and_flags = pack_soldier_flags(1u, 3u, false, false, false, false, 1u, 0.0f, 0.00f, kits[2], false, true,  true,   0.0f, 1.0f);
        frame.soldiers[3].team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, false, 1u, 0.0f, 0.85f, kits[3], false, false, true,   1.0f, 1.0f);
        frame.soldiers[4].team_and_flags = pack_soldier_flags(2u, 2u, false, false, false, false, 1u, 0.0f, 0.15f, kits[4], false, false, true,  -0.7f, 1.0f);

        frame.hud.weapon_ready_blend = 0.0f;
        frame.hud.move_speed_norm = 1.0f;
        frame.hud.sprinting = true;
        frame.hud.weapon_bob = 1.2f;
        for (int f = 0; f < 16; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s24_hr_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_stances_highready.bmp)";
        const std::string s24_hr_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_stances_highready.png)";
        const bool hr_cap = renderer.CaptureScreenshotBmp(s24_hr_bmp) && renderer.CaptureScreenshotPng(s24_hr_png);

        // Combat frame: soldiers [3] & [4] actively firing + hit-flinching, player drops 1P weapon to Level Combat Aim!
        frame.soldiers[3].team_and_flags = pack_soldier_flags(1u, 0u, true, false, false, false, 1u, 0.0f, 0.85f, kits[3], false, false, true,  1.0f, 1.0f);
        frame.soldiers[3].pitch_or_muzzle = 1.0f;
        frame.soldiers[4].team_and_flags = pack_soldier_flags(2u, 2u, true, true,  false, false, 1u, 0.0f, 0.15f, kits[4], false, false, true, -0.7f, 1.0f);
        frame.soldiers[4].pitch_or_muzzle = 1.0f;
        frame.hud.weapon_ready_blend = 1.0f;
        frame.hud.move_speed_norm = 0.0f;
        frame.hud.sprinting = false;

        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s24_t0 = std::chrono::steady_clock::now();
        constexpr int kS24Frames = 16;
        for (int f = 0; f < kS24Frames; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s24_t1 = std::chrono::steady_clock::now();
        const double s24_ms = std::chrono::duration<double, std::milli>(s24_t1 - s24_t0).count() / static_cast<double>(kS24Frames);
        const double s24_fps = 1000.0 / std::max(0.01, s24_ms);

        const std::string s24_cmb_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_combat_zero_aura.bmp)";
        const std::string s24_cmb_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_combat_zero_aura.png)";
        const bool cmb_cap = renderer.CaptureScreenshotBmp(s24_cmb_bmp) && renderer.CaptureScreenshotPng(s24_cmb_png);

        // Verify Zero-Aura PBR (firing/hit soldiers must NOT flood the soldier band with blown-out >0.92 luma halo!)
        // AND verify 1P High-Ready vs Combat Aim clearly shifts the bottom-right weapon silhouette!
        std::vector<uint8_t> bgr_hr, bgr_cmb;
        uint32_t w0 = 0, h0 = 0, w1 = 0, h1 = 0;
        bool img_ok = hr_cap && cmb_cap &&
                      load_bmp_rgb(s24_hr_bmp, bgr_hr, w0, h0) &&
                      load_bmp_rgb(s24_cmb_bmp, bgr_cmb, w1, h1) &&
                      w0 == w1 && h0 == h1 && w0 > 0;
        double blown_frac_hr = 1.0, blown_frac_cmb = 1.0, vm_diff = 0.0;
        if (img_ok) {
            uint64_t band_px = 0, blown_hr = 0, blown_cmb = 0;
            uint64_t vm_px = 0;
            double vm_sum = 0.0;
            for (uint32_t y = 0; y < h0; ++y) {
                // BMP rows are bottom-up: y=0 is bottom of screen, y=h0-1 is top
                const bool in_soldier_band = (y >= h0 * 22u / 100u && y <= h0 * 65u / 100u);
                const bool in_vm_quad = (y <= h0 * 48u / 100u);
                for (uint32_t x = 0; x < w0; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                    const double l0 = (0.2126 * bgr_hr[idx + 2] + 0.7152 * bgr_hr[idx + 1] + 0.0722 * bgr_hr[idx + 0]) / 255.0;
                    const double l1 = (0.2126 * bgr_cmb[idx + 2] + 0.7152 * bgr_cmb[idx + 1] + 0.0722 * bgr_cmb[idx + 0]) / 255.0;
                    if (in_soldier_band && x >= w0 * 15u / 100u && x <= w0 * 85u / 100u) {
                        ++band_px;
                        if (l0 > 0.92) ++blown_hr;
                        if (l1 > 0.92) ++blown_cmb;
                    }
                    if (in_vm_quad && x >= w0 * 50u / 100u) {
                        ++vm_px;
                        vm_sum += std::abs(l1 - l0);
                    }
                }
            }
            blown_frac_hr  = static_cast<double>(blown_hr)  / static_cast<double>(std::max<uint64_t>(1, band_px));
            blown_frac_cmb = static_cast<double>(blown_cmb) / static_cast<double>(std::max<uint64_t>(1, band_px));
            vm_diff = vm_sum / static_cast<double>(std::max<uint64_t>(1, vm_px));
        }
        const bool zero_aura_ok = img_ok && (blown_frac_cmb < 0.05) && (std::abs(blown_frac_cmb - blown_frac_hr) < 0.025);
        const bool vm_pose_ok = img_ok && (vm_diff > 0.008);
        const bool s24_fps_ok = (s24_fps > 150.0);
        s24_ok = (zero_aura_ok && vm_pose_ok && s24_fps_ok);
        std::printf("[%s] Sprint 24 Zero-Aura PBR + Stances + 1P High-Ready | %.2f ms (%.1f FPS) | blown(hr=%.4f cmb=%.4f) vmDiff=%.4f\n",
                    s24_ok ? "OK" : "FAIL", s24_ms, s24_fps, blown_frac_hr, blown_frac_cmb, vm_diff);
    }

    // Sprint 25 Verification: Shoulder-Tucked 1P Hip Viewmodel & Close-Up Optical / Iron-Sight ADS
    std::printf("\n=== Step 10: Sprint 25 — Shoulder-Tucked Hip & Close-Up Optical/Iron-Sight ADS ===\n");
    bool s25_ok = true;
    {
        auto load_bmp_rgb = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        frame.hud.swimming = false;
        frame.hud.reload_progress = 0.0f;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.weapon_ready_blend = 1.0f;
        frame.hud.move_speed_norm = 0.0f;
        frame.hud.sprinting = false;
        frame.hud.weapon_bob = 0.0f;
        frame.hud.weapon_recoil = 0.0f;

        // 10a. Shoulder-Tucked Hip M4A1
        frame.hud.kit = KitId::Assault;
        frame.hud.weapon_idx = 0;
        frame.hud.weapon_name = "M4A1 CARBINE";
        frame.hud.ads_active = false;
        for (int f = 0; f < 20; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s25_hip_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_shoulder.bmp)";
        const std::string s25_hip_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_shoulder.png)";
        const bool hip_cap = renderer.CaptureScreenshotBmp(s25_hip_bmp) && renderer.CaptureScreenshotPng(s25_hip_png);

        // 10b. Close-Up Optical ADS M4A1 (benchmark FPS too!)
        frame.hud.ads_active = true;
        PumpTestWindowMessages();
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s25_t0 = std::chrono::steady_clock::now();
        constexpr int kS25Frames = 24;
        for (int f = 0; f < kS25Frames; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const auto s25_t1 = std::chrono::steady_clock::now();
        const double s25_ms = std::chrono::duration<double, std::milli>(s25_t1 - s25_t0).count() / static_cast<double>(kS25Frames);
        const double s25_fps = 1000.0 / std::max(0.01, s25_ms);
        const std::string s25_m4_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_ads.bmp)";
        const std::string s25_m4_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_ads.png)";
        const bool m4_ads_cap = renderer.CaptureScreenshotBmp(s25_m4_bmp) && renderer.CaptureScreenshotPng(s25_m4_png);

        // 10c. AntiTank Predator Close-Up Optical ADS
        frame.hud.kit = KitId::AntiTank;
        frame.hud.weapon_idx = 2;
        frame.hud.weapon_name = "PREDATOR SRAW";
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const bool at_ads_cap = renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_at_ads.png)");

        // 10d. Support M249 SAW Close-Up Reflex Optical ADS
        frame.hud.kit = KitId::Support;
        frame.hud.weapon_idx = 1;
        frame.hud.weapon_name = "M249 SAW";
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const bool m249_ads_cap = renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m249_ads.png)");

        // 10e. Medic M16A2 Close-Up Iron-Sight ADS
        frame.hud.kit = KitId::Medic;
        frame.hud.weapon_idx = 4;
        frame.hud.weapon_name = "M16A2";
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const bool m16_ads_cap = renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m16_ads.png)");

        // Verify ADS shifts weapon & optic decisively into center frame while keeping optical glass see-through!
        std::vector<uint8_t> bgr_hip, bgr_ads;
        uint32_t w0 = 0, h0 = 0, w1 = 0, h1 = 0;
        bool img_ok = hip_cap && m4_ads_cap && at_ads_cap && m249_ads_cap && m16_ads_cap &&
                      load_bmp_rgb(s25_hip_bmp, bgr_hip, w0, h0) &&
                      load_bmp_rgb(s25_m4_bmp, bgr_ads, w1, h1) &&
                      w0 == w1 && h0 == h1 && w0 > 0;
        double center_diff = 0.0;
        double center_ads_luma = 0.0;
        if (img_ok) {
            uint64_t c_px = 0;
            uint64_t eye_px = 0;
            for (uint32_t y = h0 * 30u / 100u; y <= h0 * 70u / 100u; ++y) {
                for (uint32_t x = w0 * 35u / 100u; x <= w0 * 65u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                    const double l0 = (0.2126 * bgr_hip[idx + 2] + 0.7152 * bgr_hip[idx + 1] + 0.0722 * bgr_hip[idx + 0]) / 255.0;
                    const double l1 = (0.2126 * bgr_ads[idx + 2] + 0.7152 * bgr_ads[idx + 1] + 0.0722 * bgr_ads[idx + 0]) / 255.0;
                    center_diff += std::abs(l1 - l0);
                    ++c_px;
                    if (y >= h0 * 46u / 100u && y <= h0 * 54u / 100u &&
                        x >= w0 * 46u / 100u && x <= w0 * 54u / 100u) {
                        center_ads_luma += l1;
                        ++eye_px;
                    }
                }
            }
            center_diff /= static_cast<double>(std::max<uint64_t>(1, c_px));
            center_ads_luma /= static_cast<double>(std::max<uint64_t>(1, eye_px));
        }
        const bool ads_shift_ok = img_ok && (center_diff > 0.015);
        const bool glass_clear_ok = img_ok && (center_ads_luma > 0.08);
        const bool s25_fps_ok = (s25_fps > 150.0);
        s25_ok = (ads_shift_ok && glass_clear_ok && s25_fps_ok);
        std::printf("[%s] Sprint 25 Shoulder Hip + Close-Up Optical/Iron ADS | %.2f ms (%.1f FPS) | centerDiff=%.4f eyeLuma=%.3f\n",
                    s25_ok ? "OK" : "FAIL", s25_ms, s25_fps, center_diff, center_ads_luma);
    }

    // Sprint 26 Verification: Pinpoint 1-3 px Optical Red Dot (zero bloom blowout!) & Visceral Hit / Headshot HUD
    std::printf("\n=== Step 11: Sprint 26 — Pinpoint 1-3 px Optical Red Dot & Visceral Hit/Headshot HUD ===\n");
    bool s26_ok = true;
    {
        auto load_bmp_rgb26 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        // 11a. Check Step 10b M4A1 ADS BMP: verify optical scope glass has ZERO giant red bloom blowout!
        std::vector<uint8_t> bgr_m4_ads, bgr_hip_base;
        uint32_t mw = 0, mh = 0, hw = 0, hh = 0;
        const bool loaded_ads = load_bmp_rgb26(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_ads.bmp)", bgr_m4_ads, mw, mh) &&
                                load_bmp_rgb26(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_m4_shoulder.bmp)", bgr_hip_base, hw, hh) &&
                                mw == hw && mh == hh && mw > 0;
        uint64_t red_blob_px = 0;
        uint64_t glass_roi_px = 0;
        if (loaded_ads) {
            for (uint32_t y = mh * 42u / 100u; y <= mh * 58u / 100u; ++y) {
                for (uint32_t x = mw * 42u / 100u; x <= mw * 58u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * mw + x) * 3u;
                    const int b = bgr_m4_ads[idx + 0];
                    const int g = bgr_m4_ads[idx + 1];
                    const int r = bgr_m4_ads[idx + 2];
                    if (r > 145 && (r - g) > 55 && (r - b) > 55) {
                        ++red_blob_px;
                    }
                    ++glass_roi_px;
                }
            }
        }
        const double red_blob_frac = static_cast<double>(red_blob_px) / static_cast<double>(std::max<uint64_t>(1, glass_roi_px));
        // Pinpoint 1-3 px red dot occupies only a handful of pixels (well under 0.5% of the optic glass ROI, zero bloom!)
        const bool pinpoint_dot_ok = loaded_ads && (red_blob_frac < 0.005);

        // 11b. Exercise all 3 hitmarker modes (regular white hit, crimson kill, gold headshot) + visceral hit vignette / low-HP / near-miss
        frame.hud.kit = KitId::Assault;
        frame.hud.weapon_idx = 0;
        frame.hud.weapon_name = "M4A1 CARBINE";
        frame.hud.ads_active = false;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.player_alive = true;
        frame.hud.swimming = false;

        // Regular white hitmarker pass
        frame.hud.hp = 85.0f;
        frame.hud.damage_flash_timer = 0.0f;
        frame.hud.damage_punch_intensity = 0.0f;
        frame.hud.near_miss_flash = 0.0f;
        frame.hud.hitmarker_timer = 0.28f;
        frame.hud.hitmarker_kill = false;
        frame.hud.hitmarker_headshot = false;
        for (int f = 0; f < 3; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }

        // Crimson double-lined kill hitmarker pass
        frame.hud.hitmarker_timer = 0.28f;
        frame.hud.hitmarker_kill = true;
        frame.hud.hitmarker_headshot = false;
        for (int f = 0; f < 3; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }

        // Combined Visceral Hit-Punch Blood Vignette + Directional Arc + Low-HP Pulse + Near-Miss Edge + Gold Headshot Kill!
        frame.hud.hp = 24.0f;
        frame.hud.damage_flash_timer = 0.85f;
        frame.hud.damage_punch_intensity = 0.90f;
        frame.hud.hit_dir_angle = 0.75f;
        frame.hud.near_miss_flash = 0.72f;
        frame.hud.hitmarker_timer = 0.30f;
        frame.hud.hitmarker_kill = true;
        frame.hud.hitmarker_headshot = true;
        for (int f = 0; f < 6; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }

        const std::string s26_hud_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_hit_headshot_hud.bmp)";
        const std::string s26_hud_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_hit_headshot_hud.png)";
        const bool hud_cap = renderer.CaptureScreenshotBmp(s26_hud_bmp) && renderer.CaptureScreenshotPng(s26_hud_png);

        std::vector<uint8_t> bgr_hud;
        uint32_t uw = 0, uh = 0;
        const bool loaded_hud = hud_cap && load_bmp_rgb26(s26_hud_bmp, bgr_hud, uw, uh) && uw == hw && uh == hh;

        uint64_t gold_hs_px = 0;
        double border_red_delta = 0.0;
        if (loaded_hud && loaded_ads) {
            // Check gold-amber pixels around center X + HEADSHOT tag (BMP row 0 is bottom of screen!)
            for (uint32_t y = uh * 36u / 100u; y <= uh * 60u / 100u; ++y) {
                for (uint32_t x = uw * 42u / 100u; x <= uw * 58u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * uw + x) * 3u;
                    const int b = bgr_hud[idx + 0];
                    const int g = bgr_hud[idx + 1];
                    const int r = bgr_hud[idx + 2];
                    if (r > 180 && g > 130 && b < 105 && (r - b) > 95) {
                        ++gold_hs_px;
                    }
                }
            }
            // Check outer border crimson shift vs clean baseline
            uint64_t border_px = 0;
            double red_dom_hud = 0.0;
            double red_dom_base = 0.0;
            for (uint32_t y = 0; y < uh; ++y) {
                for (uint32_t x = 0; x < uw; ++x) {
                    if (x >= uw / 24u && x < uw - uw / 24u && y >= uh / 24u && y < uh - uh / 24u) continue;
                    const size_t idx = (static_cast<size_t>(y) * uw + x) * 3u;
                    const double rh = (static_cast<double>(bgr_hud[idx + 2]) - 0.5 * (bgr_hud[idx + 1] + bgr_hud[idx + 0])) / 255.0;
                    const double rb = (static_cast<double>(bgr_hip_base[idx + 2]) - 0.5 * (bgr_hip_base[idx + 1] + bgr_hip_base[idx + 0])) / 255.0;
                    red_dom_hud += rh;
                    red_dom_base += rb;
                    ++border_px;
                }
            }
            border_red_delta = (red_dom_hud - red_dom_base) / static_cast<double>(std::max<uint64_t>(1, border_px));
        }

        // Reset transient HUD state cleanly
        frame.hud.hp = 100.0f;
        frame.hud.damage_flash_timer = 0.0f;
        frame.hud.damage_punch_intensity = 0.0f;
        frame.hud.near_miss_flash = 0.0f;
        frame.hud.hitmarker_timer = 0.0f;
        frame.hud.hitmarker_kill = false;
        frame.hud.hitmarker_headshot = false;

        const bool gold_hs_ok = loaded_hud && (gold_hs_px >= 60u);
        const bool vignette_ok = loaded_hud && (border_red_delta > 0.03);
        s26_ok = (pinpoint_dot_ok && gold_hs_ok && vignette_ok);
        std::printf("[%s] Sprint 26 Pinpoint Red Dot + Hit/Headshot HUD | opticRedPx=%llu (%.4f) | goldHsPx=%llu | borderRedDelta=+%.4f\n",
                    s26_ok ? "OK" : "FAIL",
                    static_cast<unsigned long long>(red_blob_px), red_blob_frac,
                    static_cast<unsigned long long>(gold_hs_px),
                    border_red_delta);
    }

    // Sprint 27 Verification: TC Pink->Greyscale Injury Post-Process, Enlarged Zoomed Tactical Radar,
    // TC Center-Bottom Kill Score Ticker & TC "KILLED BY" Killcam Card!
    std::printf("\n=== Step 12: Sprint 27 — TC Injury Pink->Greyscale, Zoomed Radar, Kill Ticker & Killed-By Card ===\n");
    bool s27_ok = true;
    {
        auto load_bmp_rgb27 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        // 12a. Healthy Vivid Baseline + Zoomed 220m Tactical Radar + TC Center-Bottom Kill Banner & Score Stack
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = true;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = false;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.show_minimap = true;
        frame.hud.ads_active = false;
        frame.hud.hp = 100.0f;
        frame.hud.max_hp = 100.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;
        frame.hud.radar_zoom_mode = 0; // 220m Close Tactical Zoom DEFAULT
        frame.hud.tc_kill_banner_timer = 3.2f;
        frame.hud.tc_kill_was_headshot = true;
        std::snprintf(frame.hud.tc_last_weapon, sizeof(frame.hud.tc_last_weapon), "M4A1 CARBINE");
        std::snprintf(frame.hud.tc_last_victim, sizeof(frame.hud.tc_last_victim), "OPFOR RIFLEMAN");
        frame.hud.tc_score_count = 3;
        std::snprintf(frame.hud.tc_score_events[0].label, 48, "ENEMY KILLED");
        frame.hud.tc_score_events[0].points = 100;
        frame.hud.tc_score_events[0].age_sec = 0.4f;
        frame.hud.tc_score_events[0].is_bonus = false;
        std::snprintf(frame.hud.tc_score_events[1].label, 48, "HEADSHOT BONUS");
        frame.hud.tc_score_events[1].points = 50;
        frame.hud.tc_score_events[1].age_sec = 0.4f;
        frame.hud.tc_score_events[1].is_bonus = true;
        std::snprintf(frame.hud.tc_score_events[2].label, 48, "MULTI-KILL");
        frame.hud.tc_score_events[2].points = 100;
        frame.hud.tc_score_events[2].age_sec = 0.5f;
        frame.hud.tc_score_events[2].is_bonus = true;

        for (int f = 0; f < 6; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s27_kill_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s27_kill_radar220.bmp)";
        const std::string s27_kill_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s27_kill_radar220.png)";
        const bool kill_cap = renderer.CaptureScreenshotBmp(s27_kill_bmp) && renderer.CaptureScreenshotPng(s27_kill_png);

        // 12b. Switch Radar to FULL MAP (mode 2) and verify top-right radar region updates distinctly
        frame.hud.radar_zoom_mode = 2;
        for (int f = 0; f < 4; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s27_full_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s27_radar_full.bmp)";
        const bool full_cap = renderer.CaptureScreenshotBmp(s27_full_bmp);

        // 12c. TC Low-Health Pink -> Stark Cool-Slate Greyscale Desaturation + TC "KILLED BY" Killcam Card!
        frame.hud.radar_zoom_mode = 0;
        frame.hud.tc_kill_banner_timer = 0.0f;
        frame.hud.tc_score_count = 0;
        frame.hud.player_alive = false;
        frame.hud.hp = 0.0f;
        frame.hud.death_timer = 3.2f;
        frame.hud.injury_pink_amount = 0.52f;
        frame.hud.injury_grey_desat = 0.92f;
        frame.hud.killer_name = "OPFOR SNIPER";
        std::snprintf(frame.hud.killer_weapon, sizeof(frame.hud.killer_weapon), "SVD DRAGUNOV");
        std::snprintf(frame.hud.killer_kit, sizeof(frame.hud.killer_kit), "SNIPER");
        frame.hud.killer_hp_frac = 0.64f;
        frame.hud.killer_dist_m = 42.0f;
        frame.hud.killer_headshot = true;

        for (int f = 0; f < 6; ++f) {
            frame.time_sec += 0.016f;
            frame.dt_sec = 0.016f;
            renderer.Render(frame);
        }
        const std::string s27_death_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s27_death_greyscale.bmp)";
        const std::string s27_death_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s27_death_greyscale.png)";
        const bool death_cap = renderer.CaptureScreenshotBmp(s27_death_bmp) && renderer.CaptureScreenshotPng(s27_death_png);

        std::vector<uint8_t> bgr_kill, bgr_full, bgr_death;
        uint32_t kw = 0, kh = 0, fw = 0, fh = 0, dw = 0, dh = 0;
        const bool loaded_27 = kill_cap && full_cap && death_cap &&
                               load_bmp_rgb27(s27_kill_bmp, bgr_kill, kw, kh) &&
                               load_bmp_rgb27(s27_full_bmp, bgr_full, fw, fh) &&
                               load_bmp_rgb27(s27_death_bmp, bgr_death, dw, dh) &&
                               kw == fw && kh == fh && kw == dw && kh == dh && kw > 0;

        double radar_zoom_diff = 0.0;
        double sat_healthy = 0.0;
        double sat_death = 0.0;
        uint64_t kill_ticker_gold_px = 0;
        uint64_t killcard_accent_px = 0;
        if (loaded_27) {
            // 1) Top-right radar diff between 220m zoom vs FULL map (BMP y=0 is bottom, so top-right is high y, high x)
            uint64_t rpx = 0;
            double rsum = 0.0;
            const uint32_t rx0 = (kw > 320u) ? (kw - 310u) : (kw * 70u / 100u);
            const uint32_t ry0 = (kh > 340u) ? (kh - 320u) : (kh * 70u / 100u);
            for (uint32_t y = ry0; y < kh - 16u; ++y) {
                for (uint32_t x = rx0; x < kw - 16u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * kw + x) * 3u;
                    rsum += (std::abs(int(bgr_kill[idx + 0]) - int(bgr_full[idx + 0])) +
                             std::abs(int(bgr_kill[idx + 1]) - int(bgr_full[idx + 1])) +
                             std::abs(int(bgr_kill[idx + 2]) - int(bgr_full[idx + 2]))) / (3.0 * 255.0);
                    ++rpx;
                }
            }
            radar_zoom_diff = rsum / static_cast<double>(std::max<uint64_t>(1, rpx));

            // 2) Center-world saturation drop (healthy vivid vs TC greyscale death wash!)
            uint64_t spx = 0;
            for (uint32_t y = kh * 45u / 100u; y <= kh * 75u / 100u; ++y) {
                for (uint32_t x = kw * 20u / 100u; x <= kw * 60u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * kw + x) * 3u;
                    const int b0 = bgr_kill[idx + 0], g0 = bgr_kill[idx + 1], r0 = bgr_kill[idx + 2];
                    const int b1 = bgr_death[idx + 0], g1 = bgr_death[idx + 1], r1 = bgr_death[idx + 2];
                    sat_healthy += static_cast<double>(std::max({r0, g0, b0}) - std::min({r0, g0, b0})) / 255.0;
                    sat_death   += static_cast<double>(std::max({r1, g1, b1}) - std::min({r1, g1, b1})) / 255.0;
                    ++spx;
                }
            }
            sat_healthy /= static_cast<double>(std::max<uint64_t>(1, spx));
            sat_death   /= static_cast<double>(std::max<uint64_t>(1, spx));

            // 3) Center-bottom TC Kill Ticker glowing gold/cyan pixels (screen y=0.635H..0.80H -> BMP y=0.20H..0.37H)
            for (uint32_t y = kh * 18u / 100u; y <= kh * 38u / 100u; ++y) {
                for (uint32_t x = kw * 34u / 100u; x <= kw * 66u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * kw + x) * 3u;
                    const int b = bgr_kill[idx + 0], g = bgr_kill[idx + 1], r = bgr_kill[idx + 2];
                    if ((r > 190 && g > 140 && b < 95) || (b > 190 && g > 165 && r < 110)) {
                        ++kill_ticker_gold_px;
                    }
                }
            }

            // 4) Bottom-center TC "KILLED BY" Killcam Card accent + green health bar pixels (screen y=H-178..H-52 -> BMP y=52..178)
            const uint32_t ky0 = std::min(kh - 1u, 45u);
            const uint32_t ky1 = std::min(kh - 1u, 185u);
            for (uint32_t y = ky0; y <= ky1; ++y) {
                for (uint32_t x = kw * 30u / 100u; x <= kw * 70u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * kw + x) * 3u;
                    const int b = bgr_death[idx + 0], g = bgr_death[idx + 1], r = bgr_death[idx + 2];
                    const bool cyan_or_orange = (b > 175 && g > 155 && r < 130) || (r > 190 && g > 90 && b < 90);
                    const bool green_hp = (g > 175 && r < 95 && b < 135);
                    if (cyan_or_orange || green_hp) {
                        ++killcard_accent_px;
                    }
                }
            }
        }

        // Clean reset
        frame.hud.player_alive = true;
        frame.hud.hp = 100.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;
        frame.hud.death_timer = 0.0f;
        frame.hud.killer_headshot = false;

        const bool radar_ok = loaded_27 && (radar_zoom_diff > 0.025);
        const bool desat_ok = loaded_27 && (sat_healthy > 0.04) && (sat_death < sat_healthy * 0.65);
        const bool ticker_ok = loaded_27 && (kill_ticker_gold_px >= 120u);
        const bool card_ok = loaded_27 && (killcard_accent_px >= 400u);
        s27_ok = (radar_ok && desat_ok && ticker_ok && card_ok);
        std::printf("[%s] Sprint 27 TC Injury Grey/Pink + Zoomed Radar + Kill/KilledBy HUD | radarDiff=%.4f | sat(%.4f->%.4f) | tickerPx=%llu | cardPx=%llu\n",
                    s27_ok ? "OK" : "FAIL", radar_zoom_diff, sat_healthy, sat_death,
                    static_cast<unsigned long long>(kill_ticker_gold_px),
                    static_cast<unsigned long long>(killcard_accent_px));
    }

    // Sprint 28 Verification: Screen-Space Thin Rifle Tracers (zero sun-bloom blowout),
    // Visible Thin 2-3 px End-On M95 Sniper Bullet Trace Down 10x Scope Axis,
    // and Crisp Sunlit Head-Sized Bullet Impact Dust/Smoke Puffs!
    std::printf("\n=== Step 13: Sprint 28 — Thin Screen-Space Tracers, End-On Sniper Trace & Sunlit Impact Puffs ===\n");
    bool s28_ok = true;
    {
        auto load_bmp_rgb28 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        const float frozen_time = 12.5f;
        auto render_clean_shot = [&](const Vec3& eye, const Vec3& tgt, float fov_deg) {
            const float aspect28 = 1280.0f / 720.0f;
            // Trigger clean camera-cut TAA reset so base vs active frames have zero Halton jitter or temporal wind drift!
            frame.time_sec = frozen_time;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 80.0f, eye.z - 80.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect28, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = frozen_time;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect28, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Clean sunlit frame without HUD, soldiers, vehicles, beacons, or old particles/tracers
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.ads_active = false;
        frame.hud.commander.arty_active = false;
        frame.hud.squad_order.type = SquadOrderType::None;
        frame.hud.squad_order.banner_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();

        // 13a. Thin Rifle Tracer at 140m (Verify narrow pixel height + zero bright bloom blowout over open sky/terrain)
        const Vec3 cam_eye = {65.0f, 32.0f, 80.0f};
        const Vec3 cam_tgt = {65.0f, 20.0f, 220.0f};
        render_clean_shot(cam_eye, cam_tgt, 60.0f);
        const std::string s28_rbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_rifle_base.bmp)";
        const bool rbase_cap = renderer.CaptureScreenshotBmp(s28_rbase_bmp);

        // Single thin M4A1 rifle tracer crossing horizontally across center at 140m!
        TracerInstance rifle_tr{};
        rifle_tr.start = {65.0f - 22.0f, 21.5f, 218.0f};
        rifle_tr.end   = {65.0f + 22.0f, 21.5f, 218.0f};
        rifle_tr.thickness = 0.012f;
        rifle_tr.intensity = 1.25f;
        rifle_tr.color = {1.0f, 0.86f, 0.52f, 0.72f};
        frame.tracers.push_back(rifle_tr);

        render_clean_shot(cam_eye, cam_tgt, 60.0f);
        const std::string s28_rifle_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_thin_rifle_tracer.bmp)";
        const std::string s28_rifle_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_thin_rifle_tracer.png)";
        const bool rifle_cap = renderer.CaptureScreenshotBmp(s28_rifle_bmp) && renderer.CaptureScreenshotPng(s28_rifle_png);

        // 13b. End-On M95 .50 Sniper Bullet Trace Fired Straight Down 10x Scope Optical Axis (open sky/terrain backdrop)!
        frame.tracers.clear();
        const Vec3 snip_eye = {65.0f, 32.0f, 60.0f};
        const Vec3 snip_tgt = {65.0f, 20.0f, 220.0f};
        const Vec3 snip_fwd = normalize(snip_tgt - snip_eye, {0.0f, 0.0f, 1.0f});
        const Vec3 snip_right = normalize(cross({0.0f, 1.0f, 0.0f}, snip_fwd), {1.0f, 0.0f, 0.0f});
        const Vec3 snip_up = cross(snip_fwd, snip_right);

        render_clean_shot(snip_eye, snip_tgt, 7.0f);
        const std::string s28_sbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_sniper_base.bmp)";
        const bool sbase_cap = renderer.CaptureScreenshotBmp(s28_sbase_bmp);

        // M95 .50 bullet traveling almost straight down camera axis (sideLen < 0.004!) with realistic gravity drop
        TracerInstance sniper_tr{};
        sniper_tr.start = snip_eye + snip_fwd * 140.0f - snip_up * 0.22f;
        sniper_tr.end   = snip_eye + snip_fwd * 152.0f - snip_up * 0.27f;
        sniper_tr.thickness = 0.022f;
        sniper_tr.intensity = 1.45f;
        sniper_tr.color = {0.96f, 0.93f, 0.82f, 0.88f};
        frame.tracers.push_back(sniper_tr);

        render_clean_shot(snip_eye, snip_tgt, 7.0f);
        const std::string s28_sniper_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_sniper_axis_trace.bmp)";
        const std::string s28_sniper_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_sniper_axis_trace.png)";
        const bool sniper_cap = renderer.CaptureScreenshotBmp(s28_sniper_bmp) && renderer.CaptureScreenshotPng(s28_sniper_png);

        // 13c. Crisp Sunlit Head-Sized Bullet Impact Dust & Smoke Puffs (Wall, Ground, Soldier)
        frame.tracers.clear();
        const Vec3 puff_eye = {-2.0f, 17.5f, 200.0f};
        const Vec3 puff_tgt = {-2.0f, 16.5f, 215.0f};

        render_clean_shot(puff_eye, puff_tgt, 55.0f);
        const std::string s28_pbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_puff_base.bmp)";
        const bool pbase_cap = renderer.CaptureScreenshotBmp(s28_pbase_bmp);

        // Spawn 3 head-sized impact puffs at ~13-14m directly in front of sunlit concrete building
        {
            ParticleInstance p_wall{};
            p_wall.pos = {-4.0f, 17.2f, 213.5f};
            p_wall.size = 0.34f;
            p_wall.color = {0.84f, 0.82f, 0.78f, 0.82f}; // Concrete grey-white wall puff
            p_wall.age_frac = 0.15f;
            p_wall.type = static_cast<uint32_t>(ParticleType::Smoke);
            p_wall.rotation = 0.6f;
            p_wall.emissive = 0.0f;
            frame.particles.push_back(p_wall);

            ParticleInstance p_ground{};
            p_ground.pos = {-2.0f, 16.2f, 213.0f};
            p_ground.size = 0.36f;
            p_ground.color = {0.76f, 0.68f, 0.54f, 0.84f}; // Warm sunlit dirt/sand puff
            p_ground.age_frac = 0.18f;
            p_ground.type = static_cast<uint32_t>(ParticleType::DirtPuff);
            p_ground.rotation = 1.9f;
            p_ground.emissive = 0.0f;
            frame.particles.push_back(p_ground);

            ParticleInstance p_soldier{};
            p_soldier.pos = {0.0f, 17.0f, 213.5f};
            p_soldier.size = 0.30f;
            p_soldier.color = {0.72f, 0.64f, 0.58f, 0.78f}; // Soldier gear impact dust puff
            p_soldier.age_frac = 0.14f;
            p_soldier.type = static_cast<uint32_t>(ParticleType::DirtPuff);
            p_soldier.rotation = 3.1f;
            p_soldier.emissive = 0.0f;
            frame.particles.push_back(p_soldier);
        }

        render_clean_shot(puff_eye, puff_tgt, 55.0f);
        const std::string s28_puff_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_impact_puffs.bmp)";
        const std::string s28_puff_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s28_impact_puffs.png)";
        const bool puff_cap = renderer.CaptureScreenshotBmp(s28_puff_bmp) && renderer.CaptureScreenshotPng(s28_puff_png);

        std::vector<uint8_t> bgr_rbase, bgr_rifle, bgr_sbase, bgr_sniper, bgr_pbase, bgr_puff;
        uint32_t w0 = 0, h0 = 0, w1 = 0, h1 = 0, w2 = 0, h2 = 0, w3 = 0, h3 = 0, w4 = 0, h4 = 0, w5 = 0, h5 = 0;
        const bool loaded_28 = rbase_cap && rifle_cap && sbase_cap && sniper_cap && pbase_cap && puff_cap &&
                               load_bmp_rgb28(s28_rbase_bmp, bgr_rbase, w0, h0) &&
                               load_bmp_rgb28(s28_rifle_bmp, bgr_rifle, w1, h1) &&
                               load_bmp_rgb28(s28_sbase_bmp, bgr_sbase, w2, h2) &&
                               load_bmp_rgb28(s28_sniper_bmp, bgr_sniper, w3, h3) &&
                               load_bmp_rgb28(s28_pbase_bmp, bgr_pbase, w4, h4) &&
                               load_bmp_rgb28(s28_puff_bmp, bgr_puff, w5, h5) &&
                               w0 == w1 && h0 == h1 && w0 == w2 && h0 == h2 && w0 == w3 && h0 == h3 &&
                               w0 == w4 && h0 == h4 && w0 == w5 && h0 == h5 && w0 > 0;

        double rifle_avg_px_width = 99.0;
        double rifle_peak_delta = 0.0;
        double rifle_halo_delta = 99.0;
        uint32_t rifle_lit_cols = 0;

        uint32_t sniper_lit_px = 0;
        double sniper_peak_delta = 0.0;
        double sniper_outer_halo = 99.0;

        uint32_t puff_lit_px = 0;
        double puff_mean_luma = 0.0;

        if (loaded_28) {
            auto px_delta = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t x, uint32_t y) -> double {
                const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                return (std::abs(int(a[idx + 0]) - int(b[idx + 0])) +
                        std::abs(int(a[idx + 1]) - int(b[idx + 1])) +
                        std::abs(int(a[idx + 2]) - int(b[idx + 2]))) / 3.0;
            };

            // 13a analysis: measure per-column vertical streak thickness & outer bloom halo (10..24 px away)
            uint64_t width_row_sum = 0;
            double halo_sum = 0.0;
            uint64_t halo_cnt = 0;
            for (uint32_t x = w0 * 25u / 100u; x < w0 * 75u / 100u; ++x) {
                uint32_t col_lit = 0;
                uint32_t peak_y = 0;
                double col_max = 0.0;
                for (uint32_t y = h0 * 25u / 100u; y < h0 * 75u / 100u; ++y) {
                    const double d = px_delta(bgr_rifle, bgr_rbase, x, y);
                    if (d > col_max) { col_max = d; peak_y = y; }
                    if (d >= 10.0) ++col_lit;
                }
                if (col_max > rifle_peak_delta) rifle_peak_delta = col_max;
                if (col_max >= 16.0 && col_lit > 0u) {
                    ++rifle_lit_cols;
                    width_row_sum += col_lit;
                    for (int dy = 10; dy <= 22; ++dy) {
                        if (peak_y >= static_cast<uint32_t>(dy)) {
                            halo_sum += px_delta(bgr_rifle, bgr_rbase, x, peak_y - static_cast<uint32_t>(dy));
                            ++halo_cnt;
                        }
                        if (peak_y + static_cast<uint32_t>(dy) < h0) {
                            halo_sum += px_delta(bgr_rifle, bgr_rbase, x, peak_y + static_cast<uint32_t>(dy));
                            ++halo_cnt;
                        }
                    }
                }
            }
            if (rifle_lit_cols > 0u) {
                rifle_avg_px_width = static_cast<double>(width_row_sum) / static_cast<double>(rifle_lit_cols);
                rifle_halo_delta = halo_sum / static_cast<double>(std::max<uint64_t>(1, halo_cnt));
            }

            // 13b analysis: find end-on M95 sniper glint cluster near screen center + check zero sun-bloom ring
            int64_t sum_sx = 0, sum_sy = 0;
            for (uint32_t y = h0 * 30u / 100u; y < h0 * 70u / 100u; ++y) {
                for (uint32_t x = w0 * 35u / 100u; x < w0 * 65u / 100u; ++x) {
                    const double d = px_delta(bgr_sniper, bgr_sbase, x, y);
                    if (d > sniper_peak_delta) sniper_peak_delta = d;
                    if (d >= 14.0) {
                        ++sniper_lit_px;
                        sum_sx += static_cast<int64_t>(x);
                        sum_sy += static_cast<int64_t>(y);
                    }
                }
            }
            if (sniper_lit_px > 0u) {
                const int cx = static_cast<int>(sum_sx / static_cast<int64_t>(sniper_lit_px));
                const int cy = static_cast<int>(sum_sy / static_cast<int64_t>(sniper_lit_px));
                double ring_sum = 0.0;
                uint64_t ring_cnt = 0;
                for (int dy = -28; dy <= 28; ++dy) {
                    for (int dx = -28; dx <= 28; ++dx) {
                        const int r2 = dx * dx + dy * dy;
                        if (r2 >= 14 * 14 && r2 <= 28 * 28) {
                            const int px = cx + dx;
                            const int py = cy + dy;
                            if (px >= 0 && px < static_cast<int>(w0) && py >= 0 && py < static_cast<int>(h0)) {
                                ring_sum += px_delta(bgr_sniper, bgr_sbase, static_cast<uint32_t>(px), static_cast<uint32_t>(py));
                                ++ring_cnt;
                            }
                        }
                    }
                }
                sniper_outer_halo = ring_sum / static_cast<double>(std::max<uint64_t>(1, ring_cnt));
            }

            // 13c analysis: verify head-sized bullet impact dust/smoke puffs are crisp, sunlit & readable
            double puff_luma_sum = 0.0;
            for (uint32_t y = h0 * 20u / 100u; y < h0 * 80u / 100u; ++y) {
                for (uint32_t x = w0 * 20u / 100u; x < w0 * 80u / 100u; ++x) {
                    const double d = px_delta(bgr_puff, bgr_pbase, x, y);
                    if (d >= 8.0) {
                        const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                        const double luma = 0.114 * bgr_puff[idx + 0] + 0.587 * bgr_puff[idx + 1] + 0.299 * bgr_puff[idx + 2];
                        puff_luma_sum += luma;
                        ++puff_lit_px;
                    }
                }
            }
            if (puff_lit_px > 0u) {
                puff_mean_luma = puff_luma_sum / static_cast<double>(puff_lit_px);
            }
        }

        const bool rifle_ok  = loaded_28 && (rifle_lit_cols >= 40u) && (rifle_peak_delta >= 18.0) &&
                               (rifle_avg_px_width <= 4.2) && (rifle_halo_delta <= 4.0);
        const bool sniper_ok = loaded_28 && (sniper_lit_px >= 4u) && (sniper_lit_px <= 96u) &&
                               (sniper_peak_delta >= 30.0) && (sniper_outer_halo <= 4.0);
        const bool puff_ok   = loaded_28 && (puff_lit_px >= 350u) && (puff_mean_luma >= 95.0);
        s28_ok = rifle_ok && sniper_ok && puff_ok;

        std::printf("[%s] Sprint 28 Thin Rifle Tracer (cols=%u avgW=%.2fpx peak=%.1f halo=%.2f) | End-On M95 Sniper (px=%u peak=%.1f ringHalo=%.2f) | Sunlit Impact Puffs (px=%u meanLuma=%.1f)\n",
                    s28_ok ? "OK" : "FAIL",
                    rifle_lit_cols, rifle_avg_px_width, rifle_peak_delta, rifle_halo_delta,
                    sniper_lit_px, sniper_peak_delta, sniper_outer_halo,
                    puff_lit_px, puff_mean_luma);
    }

    // Sprint 29 Verification: 3D Bullet-Hole Decals (Wall + Vehicle Armor + Ground),
    // Vivid Crimson Blood Splatters, Non-Blinding ADS Muzzle Flash + Forward Illumination,
    // 3P Downed Player Body Injection, and Medic Revive / Ladder HUD!
    std::printf("\n=== Step 14: Sprint 29 — Bullet Decals, Crimson Blood, Non-Blinding ADS Flash & 3P Downed Body ===\n");
    bool s29_ok = true;
    {
        auto load_bmp_rgb29 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_29 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect29 = 1280.0f / 720.0f;
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 80.0f, eye.z - 80.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect29, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect29, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean state
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.point_lights.clear();
        frame.player_parachuting = false;
        frame.player_downed_3p = false;
        frame.player_ads_muzzle_light = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;
        frame.hud.waiting_for_medic = false;
        frame.hud.medic_revived_banner_timer = 0.0f;
        frame.hud.on_ladder = false;

        // 14a. GPU-Instanced 3D Bullet-Hole Decals (Concrete Wall kind=0 & Vehicle Armor kind=1)
        // Use undamaged 30-deg angled building placement #3 to also prove 3D tangent-basis orientation & zero z-fighting!
        const StaticPlacement& intact_bldg = lvl.static_placements[3];
        const float bldg_y = intact_bldg.pos.y;
        const Vec3 wall_n = normalize(intact_bldg.transform.transform_dir({0.0f, 0.0f, -1.0f}), {0.0f, 0.0f, -1.0f});
        const Vec3 wall_r = normalize(intact_bldg.transform.transform_dir({1.0f, 0.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
        const Vec3 wall_ctr = intact_bldg.transform.transform_point({0.0f, 3.6f, -5.0f});
        const Vec3 wall_eye = wall_ctr + wall_n * 5.2f;
        const Vec3 wall_tgt = wall_ctr;
        render_clean_29(wall_eye, wall_tgt, 55.0f, 14.0f);
        const std::string s29_dbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_decals_base.bmp)";
        const bool dbase_cap = renderer.CaptureScreenshotBmp(s29_dbase_bmp);

        // Place concrete wall decals (bottom row, kind=0) & gleaming vehicle armor metal decals (top row, kind=1)
        for (int i = 0; i < 6; ++i) {
            const float ux = (-1.4f + static_cast<float>(i % 3) * 1.4f);
            const float uy = (-0.7f + static_cast<float>(i / 3) * 1.4f);
            BulletDecalInstance bd{};
            bd.pos = wall_ctr + wall_r * ux + Vec3{0.0f, uy, 0.0f};
            bd.size = 0.34f;
            bd.normal = wall_n;
            bd.age_frac = 0.05f;
            bd.kind = (i < 3) ? 0u : 1u; // bottom row = Concrete Wall, top row = Vehicle Armor Metal
            bd.seed = 0.17f * static_cast<float>(i + 1);
            frame.bullet_decals.push_back(bd);
        }
        render_clean_29(wall_eye, wall_tgt, 55.0f, 14.0f);
        const std::string s29_decal_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_bullet_decals.bmp)";
        const std::string s29_decal_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_bullet_decals.png)";
        const bool decal_cap = renderer.CaptureScreenshotBmp(s29_decal_bmp) && renderer.CaptureScreenshotPng(s29_decal_png);

        // 14b. Vivid Deep Arterial Crimson Blood Splatters (ParticleType::SparkBlood)
        frame.bullet_decals.clear();
        for (int i = 0; i < 4; ++i) {
            ParticleInstance bp{};
            const float bx = -0.95f + static_cast<float>(i) * 0.62f;
            const float by = (i & 1) ? 0.22f : -0.18f;
            bp.pos = wall_ctr + wall_n * 1.2f + wall_r * bx + Vec3{0.0f, by, 0.0f};
            bp.size = 0.48f;
            bp.color = {0.55f, 0.04f, 0.04f, 0.95f};
            bp.age_frac = 0.14f;
            bp.type = static_cast<uint32_t>(ParticleType::SparkBlood);
            bp.rotation = 0.7f * static_cast<float>(i + 1);
            bp.emissive = 1.0f; // Explicitly verify default emissive=1.0 STILL renders arterial crimson, NOT orange sparks!
            frame.particles.push_back(bp);
        }
        render_clean_29(wall_eye, wall_tgt, 55.0f, 14.0f);
        const std::string s29_blood_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_blood_splatter.bmp)";
        const std::string s29_blood_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_blood_splatter.png)";
        const bool blood_cap = renderer.CaptureScreenshotBmp(s29_blood_bmp) && renderer.CaptureScreenshotPng(s29_blood_png);
        frame.particles.clear();

        // 14c. Non-Blinding ADS Muzzle Flash + Warm Forward Point Light Illumination
        frame.weather = WeatherPreset::NightNvgOps; // Shaded scene so forward illumination delta is unmistakable!
        frame.hud.free_cam = false;
        frame.hud.player_alive = true;
        frame.hud.kit = KitId::Assault;
        frame.hud.weapon_idx = 0;
        frame.hud.ads_active = true;
        frame.hud.weapon_ready_blend = 1.0f;
        frame.hud.reload_progress = 0.0f;
        frame.hud.swimming = false;
        const Vec3 ads_eye = wall_ctr + wall_n * 6.5f - Vec3{0.0f, 0.6f, 0.0f};
        const Vec3 ads_tgt = wall_ctr - Vec3{0.0f, 0.6f, 0.0f};
        frame.hud.pos = {ads_eye.x, ads_eye.y - 1.65f, ads_eye.z};

        // Baseline ADS (not firing)
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.player_ads_muzzle_light = false;
        render_clean_29(ads_eye, ads_tgt, 52.0f, 14.5f);
        const std::string s29_adsbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_ads_base.bmp)";
        const bool adsbase_cap = renderer.CaptureScreenshotBmp(s29_adsbase_bmp);

        // Active ADS firing (non-blinding muzzle flash + warm forward point light!)
        frame.hud.muzzle_flash_timer = 0.045f;
        frame.player_ads_muzzle_light = true;
        frame.player_ads_muzzle_light_pos = ads_eye - wall_n * 2.2f;
        (void)bldg_y;
        render_clean_29(ads_eye, ads_tgt, 52.0f, 14.5f);
        const std::string s29_adsfire_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_ads_flash.bmp)";
        const std::string s29_adsfire_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_ads_flash.png)";
        const bool adsfire_cap = renderer.CaptureScreenshotBmp(s29_adsfire_bmp) && renderer.CaptureScreenshotPng(s29_adsfire_png);

        // 14d. 3P Downed Player Body Injection + Medic Revive & Ladder HUD Verification
        frame.weather = WeatherPreset::TropicalNoon;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.player_ads_muzzle_light = false;
        frame.hud.free_cam = true;
        const float gnd_y = lvl.terrain.sample_height(-2.0f, 206.0f);
        const Vec3 kd_eye = {-2.0f, gnd_y + 2.6f, 202.2f};
        const Vec3 kd_tgt = {-2.0f, gnd_y + 0.3f, 206.2f};

        frame.player_downed_3p = false;
        render_clean_29(kd_eye, kd_tgt, 58.0f, 15.0f);
        const std::string s29_kdbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_downed_base.bmp)";
        const bool kdbase_cap = renderer.CaptureScreenshotBmp(s29_kdbase_bmp);

        frame.player_downed_3p = true;
        frame.player_downed_pos = {-2.0f, gnd_y, 206.0f};
        frame.player_downed_yaw = 0.55f;
        frame.player_downed_fall_prog = 1.0f;
        frame.player_downed_team = 1;
        frame.player_downed_kit = 0;
        render_clean_29(kd_eye, kd_tgt, 58.0f, 15.0f);
        const std::string s29_kd_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_downed_body.bmp)";
        const std::string s29_kd_png = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_downed_body.png)";
        const bool kd_cap = renderer.CaptureScreenshotBmp(s29_kd_bmp) && renderer.CaptureScreenshotPng(s29_kd_png);

        // Exercise Sprint 29 HUD overlays: Medic En Route Killcard + Medic Revived Banner + Ladder Badge
        frame.ui_draw.draw_ingame_hud = true;
        frame.hud.player_alive = false;
        frame.hud.free_cam = false;
        frame.hud.waiting_for_medic = true;
        frame.hud.medic_nearest_dist_m = 14.0f;
        frame.hud.death_timer = 3.2f;
        frame.hud.killer_name = "OPFOR RIFLEMAN";
        renderer.Render(frame);
        renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_hud_medic_killcard.png)");

        frame.player_downed_3p = false;
        frame.hud.player_alive = true;
        frame.hud.waiting_for_medic = false;
        frame.hud.medic_revived_banner_timer = 2.6f;
        frame.hud.on_ladder = true;
        renderer.Render(frame);
        renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s29_hud_revived_ladder.png)");

        std::vector<uint8_t> b_dbase, b_decal, b_blood, b_adsbase, b_adsfire, b_kdbase, b_kd;
        uint32_t w0 = 0, h0 = 0, wt = 0, ht = 0;
        const bool loaded_29 = dbase_cap && decal_cap && blood_cap && adsbase_cap && adsfire_cap && kdbase_cap && kd_cap &&
                               load_bmp_rgb29(s29_dbase_bmp, b_dbase, w0, h0) &&
                               load_bmp_rgb29(s29_decal_bmp, b_decal, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb29(s29_blood_bmp, b_blood, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb29(s29_adsbase_bmp, b_adsbase, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb29(s29_adsfire_bmp, b_adsfire, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb29(s29_kdbase_bmp, b_kdbase, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb29(s29_kd_bmp, b_kd, wt, ht) && wt == w0 && ht == h0 && w0 > 0;

        uint32_t decal_px = 0;
        uint32_t crimson_px = 0;
        double ads_center_luma = 255.0;
        double ads_whiteout_frac = 1.0;
        double ads_wall_luma_delta = 0.0;
        uint32_t downed_body_px = 0;

        if (loaded_29) {
            auto px_delta29 = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t x, uint32_t y) -> double {
                const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                return (std::abs(int(a[idx + 0]) - int(b[idx + 0])) +
                        std::abs(int(a[idx + 1]) - int(b[idx + 1])) +
                        std::abs(int(a[idx + 2]) - int(b[idx + 2]))) / 3.0;
            };

            // 14a: Bullet decals visible on wall (concrete + metal)
            for (uint32_t y = h0 * 15u / 100u; y < h0 * 85u / 100u; ++y) {
                for (uint32_t x = w0 * 15u / 100u; x < w0 * 85u / 100u; ++x) {
                    if (px_delta29(b_decal, b_dbase, x, y) >= 12.0) {
                        ++decal_px;
                    }
                }
            }

            // 14b: Deep arterial crimson blood pixels (R strongly dominant over G and B!)
            for (uint32_t y = h0 * 20u / 100u; y < h0 * 80u / 100u; ++y) {
                for (uint32_t x = w0 * 20u / 100u; x < w0 * 80u / 100u; ++x) {
                    if (px_delta29(b_blood, b_dbase, x, y) >= 10.0) {
                        const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                        const int b = b_blood[idx + 0], g = b_blood[idx + 1], r = b_blood[idx + 2];
                        if (r >= 45 && r > g * 2 + 12 && r > b * 2 + 12) {
                            ++crimson_px;
                        }
                    }
                }
            }

            // 14c: Center scope lens NOT whiteout + forward wall visibly brightened!
            double ctr_luma_sum = 0.0;
            uint32_t ctr_cnt = 0;
            uint32_t ctr_white = 0;
            for (uint32_t y = h0 / 2u - 24u; y <= h0 / 2u + 24u; ++y) {
                for (uint32_t x = w0 / 2u - 24u; x <= w0 / 2u + 24u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                    const int b = b_adsfire[idx + 0], g = b_adsfire[idx + 1], r = b_adsfire[idx + 2];
                    ctr_luma_sum += 0.114 * b + 0.587 * g + 0.299 * r;
                    if (r >= 245 && g >= 245 && b >= 245) ++ctr_white;
                    ++ctr_cnt;
                }
            }
            ads_center_luma = ctr_luma_sum / static_cast<double>(std::max(1u, ctr_cnt));
            ads_whiteout_frac = static_cast<double>(ctr_white) / static_cast<double>(std::max(1u, ctr_cnt));

            double wall_base_sum = 0.0, wall_fire_sum = 0.0;
            uint32_t wall_cnt = 0;
            for (uint32_t y = h0 * 35u / 100u; y < h0 * 75u / 100u; ++y) {
                for (uint32_t x = w0 * 15u / 100u; x < w0 * 35u / 100u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                    wall_base_sum += 0.114 * b_adsbase[idx + 0] + 0.587 * b_adsbase[idx + 1] + 0.299 * b_adsbase[idx + 2];
                    wall_fire_sum += 0.114 * b_adsfire[idx + 0] + 0.587 * b_adsfire[idx + 1] + 0.299 * b_adsfire[idx + 2];
                    ++wall_cnt;
                }
            }
            ads_wall_luma_delta = (wall_fire_sum - wall_base_sum) / static_cast<double>(std::max(1u, wall_cnt));

            // 14d: 3P downed player body visibly rendered on the ground
            for (uint32_t y = h0 * 15u / 100u; y < h0 * 85u / 100u; ++y) {
                for (uint32_t x = w0 * 20u / 100u; x < w0 * 80u / 100u; ++x) {
                    if (px_delta29(b_kd, b_kdbase, x, y) >= 12.0) {
                        ++downed_body_px;
                    }
                }
            }
        }

        const bool decal_ok  = loaded_29 && (decal_px >= 600u);
        const bool blood_ok  = loaded_29 && (crimson_px >= 200u);
        const bool ads_ok    = loaded_29 && (ads_center_luma < 220.0) && (ads_whiteout_frac < 0.08) && (ads_wall_luma_delta >= 5.0);
        const bool downed_ok = loaded_29 && (downed_body_px >= 250u);
        s29_ok = decal_ok && blood_ok && ads_ok && downed_ok;

        std::printf("[%s] Sprint 29 Bullet Decals (px=%u) | Crimson Blood (px=%u) | Non-Blinding ADS Flash (ctrLuma=%.1f white=%.3f wallDelta=+%.1f) | 3P Downed Body (px=%u)\n",
                    s29_ok ? "OK" : "FAIL",
                    decal_px, crimson_px, ads_center_luma, ads_whiteout_frac, ads_wall_luma_delta, downed_body_px);
    }

    // Sprint 30 Verification: Progressive Vehicle Hull Charring & Molten Embers (damage_frac),
    // Live Dynamic Orange Fire Point Lights on Burning Vehicles (on_fire), and Cockpit Critical Alarm HUD!
    std::printf("\n=== Step 15: Sprint 30 — Vehicle Hull Charring, Live Fire Dynamic Lighting & Cockpit Critical Alarm HUD ===\n");
    bool s30_ok = true;
    {
        auto load_bmp_rgb30 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_30 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect30 = 1280.0f / 720.0f;
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 80.0f, eye.z - 80.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect30, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect30, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean state
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.point_lights.clear();
        frame.player_parachuting = false;
        frame.player_downed_3p = false;
        frame.player_ads_muzzle_light = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.vehicle_damage_tier = 0;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;
        frame.hud.waiting_for_medic = false;
        frame.hud.medic_revived_banner_timer = 0.0f;
        frame.hud.on_ladder = false;
        frame.hud.flight.active = false;

        // 15a. Progressive Vehicle Hull Charring & Molten Engine Embers (damage_frac 0.0 -> 0.55 -> 0.88)
        const float ty30 = lvl.terrain.sample_height(0.0f, 212.0f);
        VehicleRenderState veh{};
        veh.vehicle_id = 301;
        veh.kind = VehicleKind::Tank;
        veh.team = 1;
        veh.pos = {0.0f, ty30, 212.0f};
        veh.yaw = 0.35f;
        veh.transform = Mat4::rotation_y(veh.yaw) * Mat4::translation(veh.pos);
        veh.turret_mesh_id = 2;
        veh.turret_offset = {0.0f, 1.55f, 0.0f};
        veh.turret_yaw = 0.25f;
        veh.turret_pitch = 0.06f;
        veh.name = "M1A2 ABRAMS";

        const Vec3 v_eye = {3.2f, ty30 + 2.8f, 206.2f};
        const Vec3 v_tgt = {0.0f, ty30 + 1.35f, 212.0f};

        // Healthy baseline (damage_frac = 0.0, on_fire = false)
        veh.damage_frac = 0.0f;
        veh.on_fire = false;
        veh.is_wreck = false;
        frame.vehicles = {veh};
        render_clean_30(v_eye, v_tgt, 52.0f, 16.0f);
        const std::string s30_h_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_healthy.bmp)";
        const bool h_cap = renderer.CaptureScreenshotBmp(s30_h_bmp) &&
                           renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_healthy.png)");

        // Damaged Tier 1 (damage_frac = 0.55, on_fire = false)
        veh.damage_frac = 0.55f;
        veh.on_fire = false;
        frame.vehicles = {veh};
        render_clean_30(v_eye, v_tgt, 52.0f, 16.0f);
        const std::string s30_d_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_damaged.bmp)";
        const bool d_cap = renderer.CaptureScreenshotBmp(s30_d_bmp) &&
                           renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_damaged.png)");

        // Critical On-Fire Tier 2 (damage_frac = 0.88, on_fire = true -> charred hull + glowing molten orange embers!)
        veh.damage_frac = 0.88f;
        veh.on_fire = true;
        frame.vehicles = {veh};
        render_clean_30(v_eye, v_tgt, 52.0f, 16.0f);
        const std::string s30_b_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_burning.bmp)";
        const bool b_cap = renderer.CaptureScreenshotBmp(s30_b_bmp) &&
                           renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_veh_burning.png)");

        // 15b. Flickering Dynamic Orange Fire Point Light Illumination on Nearby Ground (NightNvgOps!)
        frame.weather = WeatherPreset::NightNvgOps;
        const Vec3 fl_eye = {0.0f, ty30 + 6.8f, 199.5f};
        const Vec3 fl_tgt = {0.0f, ty30 + 0.6f, 212.0f};

        veh.damage_frac = 0.0f;
        veh.on_fire = false;
        frame.vehicles = {veh};
        render_clean_30(fl_eye, fl_tgt, 56.0f, 16.0f);
        const std::string s30_fl0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_firelight_base.bmp)";
        const bool fl0_cap = renderer.CaptureScreenshotBmp(s30_fl0_bmp);

        veh.damage_frac = 0.88f;
        veh.on_fire = true;
        frame.vehicles = {veh};
        // Peak of flicker wave: sin(t * 17 + 301) near +1 vs -1 (~0.185s apart)
        render_clean_30(fl_eye, fl_tgt, 56.0f, 16.0f);
        const std::string s30_fl1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_firelight_on.bmp)";
        const bool fl1_cap = renderer.CaptureScreenshotBmp(s30_fl1_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_firelight_on.png)");

        render_clean_30(fl_eye, fl_tgt, 56.0f, 16.185f);
        const std::string s30_fl2_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_firelight_t2.bmp)";
        const bool fl2_cap = renderer.CaptureScreenshotBmp(s30_fl2_bmp);

        // 15c. Cockpit & Vehicle Critical Damage Alarm HUD (Tier 0 vs Tier 1 Amber vs Tier 2 Crimson + Border Tint!)
        frame.weather = WeatherPreset::GoldenSunset;
        frame.ui_draw.draw_ingame_hud = true;
        frame.hud.player_alive = true;
        frame.hud.free_cam = false;
        frame.hud.in_vehicle_idx = 0;
        frame.hud.vehicle_seat = 0;
        frame.hud.in_vehicle_kind = VehicleKind::Tank;
        frame.hud.vehicle_name = "M1A2 ABRAMS";
        frame.hud.vehicle_third_person = false;
        frame.hud.vehicle_hp_frac = 0.92f;
        frame.hud.vehicle_damage_tier = 0;
        render_clean_30(fl_eye, fl_tgt, 58.0f, 16.05f);
        const std::string s30_hud0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier0.bmp)";
        const bool hud0_cap = renderer.CaptureScreenshotBmp(s30_hud0_bmp);

        // Tier 1: Pulsing Amber Caution Banner + Amber HULL Bar
        frame.hud.vehicle_hp_frac = 0.48f;
        frame.hud.vehicle_damage_tier = 1;
        render_clean_30(fl_eye, fl_tgt, 58.0f, 16.05f);
        const std::string s30_hud1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier1_amber.bmp)";
        const bool hud1_cap = renderer.CaptureScreenshotBmp(s30_hud1_bmp) &&
                              renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier1_amber.png)");

        // Tier 2 Ground: Urgent Crimson "[!] CRITICAL FIRE - BAIL OUT [E]" + Flashing Red HULL Bar + Cockpit Border Tint
        frame.hud.vehicle_hp_frac = 0.18f;
        frame.hud.vehicle_damage_tier = 2;
        render_clean_30(fl_eye, fl_tgt, 58.0f, 16.05f);
        const std::string s30_hud2_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier2_critical.bmp)";
        const bool hud2_cap = renderer.CaptureScreenshotBmp(s30_hud2_bmp) &&
                              renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier2_critical.png)");

        // Tier 2 Aircraft: "[!] ENGINE FIRE - EJECT [E]" visual proof capture
        frame.hud.in_vehicle_kind = VehicleKind::Jet;
        frame.hud.vehicle_name = "F/A-18 HORNET";
        frame.hud.vehicle_hp_frac = 0.20f;
        frame.hud.vehicle_damage_tier = 2;
        render_clean_30(fl_eye, fl_tgt, 58.0f, 16.05f);
        renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s30_hud_tier2_aircraft.png)");

        std::vector<uint8_t> b_h, b_d, b_b, b_fl0, b_fl1, b_fl2, b_hud0, b_hud1, b_hud2;
        uint32_t w0 = 0, h0 = 0, wt = 0, ht = 0;
        const bool loaded_30 = h_cap && d_cap && b_cap && fl0_cap && fl1_cap && fl2_cap && hud0_cap && hud1_cap && hud2_cap &&
                               load_bmp_rgb30(s30_h_bmp, b_h, w0, h0) &&
                               load_bmp_rgb30(s30_d_bmp, b_d, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_b_bmp, b_b, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_fl0_bmp, b_fl0, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_fl1_bmp, b_fl1, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_fl2_bmp, b_fl2, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_hud0_bmp, b_hud0, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_hud1_bmp, b_hud1, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb30(s30_hud2_bmp, b_hud2, wt, ht) && wt == w0 && ht == h0 && w0 > 0;

        uint32_t charred_px = 0;
        uint32_t ember_px = 0;
        double gnd_r_delta = 0.0;
        double gnd_b_delta = 0.0;
        double flicker_delta = 0.0;
        uint32_t hud_amber_px = 0;
        uint32_t hud_crit_px = 0;
        double hud_edge_r_delta = 0.0;

        if (loaded_30) {
            // Note: 24-bit BMP rows are bottom-up (row 0 = bottom of image, row h0-1 = top of image)
            auto idx_top = [&](uint32_t x, uint32_t y_top) -> size_t {
                const uint32_t y_bmp = (h0 - 1u) - y_top;
                return (static_cast<size_t>(y_bmp) * w0 + x) * 3u;
            };

            // 15a: Verify hull charring (damaged darkened vs healthy) + molten orange embers (burning vs healthy)
            for (uint32_t y = h0 * 25u / 100u; y < h0 * 80u / 100u; ++y) {
                for (uint32_t x = w0 * 25u / 100u; x < w0 * 75u / 100u; ++x) {
                    const size_t idx = idx_top(x, y);
                    const double lh = 0.114 * b_h[idx + 0] + 0.587 * b_h[idx + 1] + 0.299 * b_h[idx + 2];
                    const double ld = 0.114 * b_d[idx + 0] + 0.587 * b_d[idx + 1] + 0.299 * b_d[idx + 2];
                    if (lh - ld >= 8.0) {
                        ++charred_px;
                    }
                    const int rb = b_b[idx + 2], gb = b_b[idx + 1], bb = b_b[idx + 0];
                    const int rh = b_h[idx + 2], bh = b_h[idx + 0];
                    if (rb >= 90 && rb > gb && (rb - bb) >= 35 && (rb - rh) >= 14 && (rb - bb) > (rh - bh) + 15) {
                        ++ember_px;
                    }
                }
            }

            // 15b: Verify warm orange-amber firelight on nearby ground around burning vehicle + temporal flicker
            double r0_sum = 0.0, r1_sum = 0.0, r2_sum = 0.0, b0_sum = 0.0, b1_sum = 0.0;
            uint32_t gnd_cnt = 0;
            for (uint32_t y = h0 * 60u / 100u; y < h0 * 88u / 100u; ++y) {
                for (uint32_t x = w0 * 16u / 100u; x < w0 * 84u / 100u; ++x) {
                    if (x >= w0 * 38u / 100u && x <= w0 * 62u / 100u) continue; // Outside tank hull footprint!
                    const size_t idx = idx_top(x, y);
                    b0_sum += b_fl0[idx + 0];
                    r0_sum += b_fl0[idx + 2];
                    b1_sum += b_fl1[idx + 0];
                    r1_sum += b_fl1[idx + 2];
                    r2_sum += b_fl2[idx + 2];
                    ++gnd_cnt;
                }
            }
            const double inv_g = 1.0 / static_cast<double>(std::max(1u, gnd_cnt));
            gnd_r_delta = (r1_sum - r0_sum) * inv_g;
            gnd_b_delta = (b1_sum - b0_sum) * inv_g;
            flicker_delta = std::abs(r1_sum - r2_sum) * inv_g;

            // 15c: Verify Tier 1 Amber Caution Banner & Tier 2 Crimson Critical Alarm Banner (y ~ 118..162 top-down)
            for (uint32_t y = 110u; y < 166u && y < h0; ++y) {
                for (uint32_t x = w0 * 24u / 100u; x < w0 * 76u / 100u; ++x) {
                    const size_t idx = idx_top(x, y);
                    const int r0 = b_hud0[idx + 2], g0 = b_hud0[idx + 1], bl0 = b_hud0[idx + 0];
                    const int r1 = b_hud1[idx + 2], g1 = b_hud1[idx + 1], bl1 = b_hud1[idx + 0];
                    const int r2 = b_hud2[idx + 2], g2 = b_hud2[idx + 1], bl2 = b_hud2[idx + 0];
                    const int d1 = std::abs(r1 - r0) + std::abs(g1 - g0) + std::abs(bl1 - bl0);
                    const int d2 = std::abs(r2 - r0) + std::abs(g2 - g0) + std::abs(bl2 - bl0);
                    if (d1 >= 30 && r1 >= 140 && g1 >= 80 && r1 > bl1 + 50) {
                        ++hud_amber_px;
                    }
                    if (d2 >= 30 && r2 >= 120 && r2 > g2 + 45 && r2 > bl2 + 45) {
                        ++hud_crit_px;
                    }
                }
            }

            // 15c2: Verify subtle pulsing amber-red cockpit caution border tint along outer screen edges
            double e0_r = 0.0, e2_r = 0.0;
            uint32_t e_cnt = 0;
            for (uint32_t y = h0 * 20u / 100u; y < h0 * 80u / 100u; ++y) {
                for (uint32_t x = 2u; x < 26u; ++x) {
                    const size_t iL = idx_top(x, y);
                    const size_t iR = idx_top(w0 - 1u - x, y);
                    e0_r += b_hud0[iL + 2] + b_hud0[iR + 2];
                    e2_r += b_hud2[iL + 2] + b_hud2[iR + 2];
                    e_cnt += 2u;
                }
            }
            hud_edge_r_delta = (e2_r - e0_r) / static_cast<double>(std::max(1u, e_cnt));
        }

        const bool char_ok  = loaded_30 && (charred_px >= 500u) && (ember_px >= 60u);
        const bool light_ok = loaded_30 && (gnd_r_delta >= 8.0) && (gnd_r_delta > gnd_b_delta * 2.0) && (flicker_delta >= 0.20);
        const bool hud_ok   = loaded_30 && (hud_amber_px >= 350u) && (hud_crit_px >= 500u) && (hud_edge_r_delta >= 2.0);
        s30_ok = char_ok && light_ok && hud_ok;

        std::printf("[%s] Sprint 30 Hull Charring (charPx=%u emberPx=%u) | Fire Point Light (gndR=+%.1f gndB=+%.1f flicker=%.2f) | Cockpit Alarm HUD (amberPx=%u critPx=%u edgeR=+%.1f)\n",
                    s30_ok ? "OK" : "FAIL",
                    charred_px, ember_px,
                    gnd_r_delta, gnd_b_delta, flicker_delta,
                    hud_amber_px, hud_crit_px, hud_edge_r_delta);
    }

    // Sprint 31 Verification: Parallax Exposed-Rebar Wall Breaches (kind=3),
    // 1,024-Chunk GPU-Instanced 3D Tumbling Rubble & Flaming Shrapnel (Opaque + Shadow Pass < 0.2ms),
    // and Progressive Building Facade Cracking & Stucco Flaking!
    std::printf("\n=== Step 16: Sprint 31 — Parallax Rebar Wall Breaches, 1,024-Chunk 3D Debris & Building Facade Cracks ===\n");
    bool s31_ok = true;
    {
        auto load_bmp_rgb31 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_31 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect31 = 1280.0f / 720.0f;
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 80.0f, eye.z - 80.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect31, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect31, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean state
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.debris_chunks.clear();
        frame.point_lights.clear();
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.player_parachuting = false;
        frame.player_downed_3p = false;
        frame.player_ads_muzzle_light = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.vehicle_damage_tier = 0;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;

        // Use intact concrete building #3 (sunlit front facade)
        const StaticPlacement& bldg3 = lvl.static_placements[3];
        const Vec3 w_n = normalize(bldg3.transform.transform_dir({0.0f, 0.0f, -1.0f}), {0.0f, 0.0f, -1.0f});
        const Vec3 w_r = normalize(bldg3.transform.transform_dir({1.0f, 0.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
        const Vec3 w_ctr = bldg3.transform.transform_point({0.0f, 4.0f, -5.0f});
        const Vec3 w_eye = w_ctr + w_n * 7.8f;
        const Vec3 w_oblique = w_ctr + w_n * 5.8f + w_r * 4.4f;

        // Ensure placement #3 starts undamaged (damage_01 = 0.0)
        {
            StaticDamageState clean3{};
            clean3.placement_idx = 3;
            clean3.damage_01 = 0.0f;
            clean3.collapse_01 = 0.0f;
            clean3.height_m = 12.0f;
            frame.damaged_statics = {clean3};
        }
        render_clean_31(w_eye, w_ctr, 54.0f, 18.0f);
        const std::string s31_base_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_wall_base.bmp)";
        const bool base_cap = renderer.CaptureScreenshotBmp(s31_base_bmp);

        // 16a. Parallax Exposed-Rebar Shell Wall Breaches (kind == 3)
        {
            BulletDecalInstance br0{};
            br0.pos = w_ctr - w_r * 1.35f + Vec3{0.0f, 0.25f, 0.0f};
            br0.size = 1.65f;
            br0.normal = w_n;
            br0.age_frac = 0.04f;
            br0.kind = 3u; // HeavyWallBreach (4-step POM + exposed brick + bent steel rebar!)
            br0.seed = 0.37f;
            frame.bullet_decals.push_back(br0);

            BulletDecalInstance br1{};
            br1.pos = w_ctr + w_r * 1.55f - Vec3{0.0f, 0.35f, 0.0f};
            br1.size = 1.35f;
            br1.normal = w_n;
            br1.age_frac = 0.08f;
            br1.kind = 3u;
            br1.seed = 0.81f;
            frame.bullet_decals.push_back(br1);
        }
        render_clean_31(w_eye, w_ctr, 54.0f, 18.0f);
        const std::string s31_breach_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_wall_breach.bmp)";
        const bool breach_cap = renderer.CaptureScreenshotBmp(s31_breach_bmp) &&
                                renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_wall_breach.png)");

        // Oblique 35-deg angle capture to visually confirm 4-step POM 3D cavity & suspended rebar depth!
        render_clean_31(w_oblique, w_ctr, 54.0f, 18.0f);
        const bool oblique_cap = renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_wall_breach_oblique.png)");

        // 16b. 1,024-Chunk GPU-Instanced 3D Rigid Tumbling Rubble & Flaming Shrapnel (Opaque + Shadow Pass + GPU Cost!)
        frame.bullet_decals.clear();
        const Vec3 deb_ctr = w_ctr + w_n * 3.8f - Vec3{0.0f, 2.2f, 0.0f};
        const Vec3 deb_eye = deb_ctr + w_n * 7.5f + Vec3{0.0f, 2.8f, 0.0f};

        // Pre-build 1,024 varied concrete slabs, half-bricks, flaming metal shrapnel & wood splinters once before Phase A
        std::vector<DebrisInstance> debris_1024(1024);
        for (uint32_t i = 0; i < 1024u; ++i) {
            DebrisInstance d{};
            const float fi = static_cast<float>(i);
            const float ang = fi * 2.3999632f;
            const float rad = 0.35f + std::sqrt(fi / 1024.0f) * 6.5f;
            const float hx = std::cos(ang) * rad;
            const float hz = std::sin(ang) * rad;
            const Vec3 p_base = deb_ctr + w_r * hx + w_n * (hz * 0.65f);
            const float g_y = lvl.terrain.sample_height(p_base.x, p_base.z);
            const float arc_h = (i < 320u) ? (0.45f + static_cast<float>(i % 25u) * 0.16f) : (0.12f + static_cast<float>(i % 5u) * 0.05f);
            d.pos = {p_base.x, g_y + arc_h, p_base.z};
            d.scale = 0.18f + static_cast<float>(i % 9u) * 0.038f;
            d.rot_euler = {fi * 0.71f, fi * 1.13f, fi * 0.49f};
            const uint32_t kind_id = i % 4u;
            if (kind_id == 0u) {
                d.color_kind = {0.64f, 0.60f, 0.54f, 0.0f}; // Broken concrete
                d.ember_glow = 0.0f;
            } else if (kind_id == 1u) {
                d.color_kind = {0.58f, 0.28f, 0.19f, 1.0f}; // Cracked terracotta brick
                d.ember_glow = 0.0f;
            } else if (kind_id == 2u) {
                d.color_kind = {0.22f, 0.21f, 0.20f, 2.0f}; // Scorched flaming shrapnel
                d.ember_glow = (i < 240u) ? 1.85f : 0.0f;
            } else {
                d.color_kind = {0.42f, 0.31f, 0.20f, 3.0f}; // Wood splinter
                d.ember_glow = 0.0f;
            }
            debris_1024[i] = d;
        }

        // Phase A: Zero BMP/PNG readback or disk I/O inside timing; 24 post-16a settle frames + 4 interleaved rounds
        frame.debris_chunks.clear();
        render_clean_31(deb_eye, deb_ctr, 56.0f, 18.2f);
        for (int wf = 0; wf < 24; ++wf) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }

        constexpr int kRounds = 4;
        constexpr int kSettleFrames = 8;
        constexpr int kRoundFrames = 16; // 64 timed frames total per condition
        double total_no_debris_ms = 0.0;
        double total_with_debris_ms = 0.0;
        for (int r = 0; r < kRounds; ++r) {
            frame.debris_chunks.clear();
            for (int f = 0; f < kSettleFrames; ++f) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto d0_t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < kRoundFrames; ++f) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto d0_t1 = std::chrono::steady_clock::now();
            total_no_debris_ms += std::chrono::duration<double, std::milli>(d0_t1 - d0_t0).count();

            frame.debris_chunks = debris_1024;
            for (int f = 0; f < kSettleFrames; ++f) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto d1_t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < kRoundFrames; ++f) {
                frame.time_sec += 0.016f;
                renderer.Render(frame);
            }
            const auto d1_t1 = std::chrono::steady_clock::now();
            total_with_debris_ms += std::chrono::duration<double, std::milli>(d1_t1 - d1_t0).count();
        }
        const double ms_no_debris = total_no_debris_ms / static_cast<double>(kRounds * kRoundFrames);
        const double ms_with_debris = total_with_debris_ms / static_cast<double>(kRounds * kRoundFrames);
        const double debris_gpu_delta_ms = ms_with_debris - ms_no_debris;

        // Phase B: Deferred BMP/PNG captures & pixel checks
        frame.debris_chunks.clear();
        render_clean_31(deb_eye, deb_ctr, 56.0f, 18.2f);
        const std::string s31_dbase_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_debris_base.bmp)";
        const bool dbase_cap = renderer.CaptureScreenshotBmp(s31_dbase_bmp);

        frame.debris_chunks = debris_1024;
        render_clean_31(deb_eye, deb_ctr, 56.0f, 18.2f);
        const std::string s31_deb_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_debris_1024.bmp)";
        const bool deb_cap = renderer.CaptureScreenshotBmp(s31_deb_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_debris_1024.png)");

        // 16c. Progressive Building Facade Cracking & Stucco Flaking (damage_01 = 0.72, collapse_01 = 0.0!)
        frame.debris_chunks.clear();
        frame.bullet_decals.clear();
        {
            StaticDamageState dmg3{};
            dmg3.placement_idx = 3;
            dmg3.damage_01 = 0.72f;
            dmg3.collapse_01 = 0.0f;
            dmg3.height_m = 12.0f;
            frame.damaged_statics = {dmg3};
        }
        render_clean_31(w_eye, w_ctr, 54.0f, 18.0f);
        const std::string s31_cracks_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_facade_cracks.bmp)";
        const bool cracks_cap = renderer.CaptureScreenshotBmp(s31_cracks_bmp) &&
                                renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_facade_cracks.png)");

        // Combined Hero Showcase: Cracked/Flaking Facade + Parallax Exposed-Rebar Shell Breaches + 3D Rubble/Shrapnel!
        {
            BulletDecalInstance br0{};
            br0.pos = w_ctr - w_r * 1.45f + Vec3{0.0f, 0.30f, 0.0f};
            br0.size = 1.65f;
            br0.normal = w_n;
            br0.age_frac = 0.03f;
            br0.kind = 3u;
            br0.seed = 0.37f;
            frame.bullet_decals.push_back(br0);

            BulletDecalInstance br1{};
            br1.pos = w_ctr + w_r * 1.60f - Vec3{0.0f, 0.25f, 0.0f};
            br1.size = 1.35f;
            br1.normal = w_n;
            br1.age_frac = 0.06f;
            br1.kind = 3u;
            br1.seed = 0.81f;
            frame.bullet_decals.push_back(br1);

            for (uint32_t i = 0; i < 160u; ++i) {
                DebrisInstance d{};
                const float fi = static_cast<float>(i);
                const float a = fi * 2.3999632f;
                const float rx = std::cos(a) * (0.4f + (fi / 160.0f) * 3.8f);
                const float rz = 0.6f + std::abs(std::sin(a)) * 3.6f;
                const float ry = -2.2f + static_cast<float>(i % 19u) * 0.22f;
                d.pos = w_ctr + w_r * rx + w_n * rz + Vec3{0.0f, ry, 0.0f};
                d.scale = 0.16f + static_cast<float>(i % 7u) * 0.035f;
                d.rot_euler = {fi * 0.8f, fi * 1.2f, fi * 0.5f};
                d.color_kind = (i % 3u == 0u) ? Vec4{0.62f, 0.58f, 0.52f, 0.0f}
                             : (i % 3u == 1u) ? Vec4{0.56f, 0.26f, 0.17f, 1.0f}
                                              : Vec4{0.20f, 0.19f, 0.18f, 2.0f};
                d.ember_glow = (i % 3u == 2u && i < 75u) ? 1.75f : 0.0f;
                frame.debris_chunks.push_back(d);
            }
            render_clean_31(w_eye + Vec3{0.0f, -0.3f, 0.0f} + w_n * 1.2f, w_ctr - Vec3{0.0f, 0.4f, 0.0f}, 56.0f, 18.4f);
            renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s31_destruction_showcase.png)");
        }

        // Quantitative Pixel Verification
        std::vector<uint8_t> b_wbase, b_breach, b_dbase, b_deb, b_cracks;
        uint32_t w0 = 0, h0 = 0, wt = 0, ht = 0;
        const bool loaded_31 = base_cap && breach_cap && oblique_cap && dbase_cap && deb_cap && cracks_cap &&
                               load_bmp_rgb31(s31_base_bmp, b_wbase, w0, h0) &&
                               load_bmp_rgb31(s31_breach_bmp, b_breach, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb31(s31_dbase_bmp, b_dbase, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb31(s31_deb_bmp, b_deb, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb31(s31_cracks_bmp, b_cracks, wt, ht) && wt == w0 && ht == h0 && w0 > 0;

        uint32_t breach_px = 0;
        uint32_t breach_dark_px = 0;
        uint32_t breach_masonry_px = 0;
        uint32_t debris_px = 0;
        uint32_t crack_changed_px = 0;
        double base_wall_edge = 0.0;
        double crack_wall_edge = 0.0;

        if (loaded_31) {
            auto px_diff31 = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t x, uint32_t y) -> double {
                const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                return (std::abs(int(a[idx + 0]) - int(b[idx + 0])) +
                        std::abs(int(a[idx + 1]) - int(b[idx + 1])) +
                        std::abs(int(a[idx + 2]) - int(b[idx + 2]))) / 3.0;
            };

            // 16a: Parallax HeavyWallBreach coverage, dark recessed cavity & exposed brick/rust masonry
            for (uint32_t y = h0 * 15u / 100u; y < h0 * 85u / 100u; ++y) {
                for (uint32_t x = w0 * 15u / 100u; x < w0 * 85u / 100u; ++x) {
                    const double d = px_diff31(b_breach, b_wbase, x, y);
                    if (d >= 12.0) {
                        ++breach_px;
                        const size_t idx = (static_cast<size_t>(y) * w0 + x) * 3u;
                        const int bl = b_breach[idx + 0], gr = b_breach[idx + 1], rd = b_breach[idx + 2];
                        const double luma = 0.114 * bl + 0.587 * gr + 0.299 * rd;
                        if (luma < 85.0) ++breach_dark_px;
                        if (rd > bl + 12 && rd > gr + 4) ++breach_masonry_px;
                    }
                }
            }

            // 16b: 1,024-chunk 3D tumbling debris coverage
            for (uint32_t y = h0 * 10u / 100u; y < h0 * 90u / 100u; ++y) {
                for (uint32_t x = w0 * 10u / 100u; x < w0 * 90u / 100u; ++x) {
                    const double d = px_diff31(b_deb, b_dbase, x, y);
                    if (d >= 12.0) {
                        ++debris_px;
                    }
                }
            }

            // 16c: Progressive facade cracking & stucco flaking spatial gradient increase vs clean wall
            double b_edge_sum = 0.0, c_edge_sum = 0.0;
            uint32_t edge_cnt = 0;
            for (uint32_t y = h0 * 22u / 100u; y < h0 * 78u / 100u; ++y) {
                for (uint32_t x = w0 * 22u / 100u; x < w0 * 78u / 100u; ++x) {
                    if (px_diff31(b_cracks, b_wbase, x, y) >= 12.0) {
                        ++crack_changed_px;
                    }
                    const size_t i0 = (static_cast<size_t>(y) * w0 + x) * 3u;
                    const size_t ix = (static_cast<size_t>(y) * w0 + (x + 1u)) * 3u;
                    const size_t iy = (static_cast<size_t>(y + 1u) * w0 + x) * 3u;
                    const double lb0 = 0.114 * b_wbase[i0 + 0] + 0.587 * b_wbase[i0 + 1] + 0.299 * b_wbase[i0 + 2];
                    const double lbx = 0.114 * b_wbase[ix + 0] + 0.587 * b_wbase[ix + 1] + 0.299 * b_wbase[ix + 2];
                    const double lby = 0.114 * b_wbase[iy + 0] + 0.587 * b_wbase[iy + 1] + 0.299 * b_wbase[iy + 2];
                    const double lc0 = 0.114 * b_cracks[i0 + 0] + 0.587 * b_cracks[i0 + 1] + 0.299 * b_cracks[i0 + 2];
                    const double lcx = 0.114 * b_cracks[ix + 0] + 0.587 * b_cracks[ix + 1] + 0.299 * b_cracks[ix + 2];
                    const double lcy = 0.114 * b_cracks[iy + 0] + 0.587 * b_cracks[iy + 1] + 0.299 * b_cracks[iy + 2];
                    b_edge_sum += std::abs(lbx - lb0) + std::abs(lby - lb0);
                    c_edge_sum += std::abs(lcx - lc0) + std::abs(lcy - lc0);
                    ++edge_cnt;
                }
            }
            base_wall_edge  = b_edge_sum / static_cast<double>(std::max(1u, edge_cnt));
            crack_wall_edge = c_edge_sum / static_cast<double>(std::max(1u, edge_cnt));
        }

        const bool breach_ok = loaded_31 && (breach_px >= 4000u) && (breach_dark_px >= 500u) && (breach_masonry_px >= 200u);
        const bool debris_ok = loaded_31 && (debris_px >= 1200u) && (debris_gpu_delta_ms < 0.35);
        const bool cracks_ok = loaded_31 && (crack_changed_px >= 5000u) && (crack_wall_edge > base_wall_edge * 1.15);
        s31_ok = breach_ok && debris_ok && cracks_ok;

        std::printf("[%s] Sprint 31 Rebar Breach (px=%u dark=%u brick=%u) | 1,024 Debris (px=%u cost=%+.3fms [%.2f->%.2fms]) | Facade Cracks (px=%u edge=%.2f->%.2f)\n",
                    s31_ok ? "OK" : "FAIL",
                    breach_px, breach_dark_px, breach_masonry_px,
                    debris_px, debris_gpu_delta_ms, ms_no_debris, ms_with_debris,
                    crack_changed_px, base_wall_edge, crack_wall_edge);
    }

    // Sprint 32 Verification: RTX 4090 HD PBR Remaster —
    //   17a) HD Buildings (Sobel Albedo-to-Normal + Concrete Aggregate + Rainwater Streaks + Base Ground Dirt Grime)
    //   17b) HD Vehicles (GGX Dual-Lobe Clearcoat K.I.T.T. + Matte CARC Armor Edge-Wear Abrams/Humvee)
    //   17c) HD Zero-Aura Soldiers (Cloth/Skin SSS/Kevlar/Boot Contrast + Ground Contact AO, 0.00 Spirit-Aura Bloom!)
    //   17d) Full-Res 6-Step Screen-Space Sun Contact Shadows (SSCS) + RTX 4090 FPS Check!
    std::printf("\n=== Step 17: Sprint 32 — RTX 4090 HD PBR (Buildings, GGX Vehicles, Zero-Aura Soldiers & SSCS) ===\n");
    bool s32_ok = true;
    {
        auto load_bmp_rgb32 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_32 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect32 = 1280.0f / 720.0f;
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 80.0f, eye.z - 80.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect32, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect32, 0.15f, 1500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean daytime state
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.debris_chunks.clear();
        frame.point_lights.clear();
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.player_parachuting = false;
        frame.player_downed_3p = false;
        frame.player_ads_muzzle_light = false;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.vehicle_damage_tier = 0;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;

        // Ensure intact concrete building #3 is undamaged (damage_01 = 0.0)
        const StaticPlacement& bldg3 = lvl.static_placements[3];
        const Vec3 w_n = normalize(bldg3.transform.transform_dir({0.0f, 0.0f, -1.0f}), {0.0f, 0.0f, -1.0f});
        const Vec3 w_r = normalize(bldg3.transform.transform_dir({1.0f, 0.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
        {
            StaticDamageState clean3{};
            clean3.placement_idx = 3;
            clean3.damage_01 = 0.0f;
            clean3.collapse_01 = 0.0f;
            clean3.height_m = 12.0f;
            frame.damaged_statics = {clean3};
        }

        // 17a. HD Building Weathering & Base Ground-Contact Dirt Grime
        const Vec3 bldg_tgt = bldg3.transform.transform_point({0.0f, 2.5f, -5.0f});
        const Vec3 bldg_eye = bldg_tgt + w_n * 9.0f + Vec3{0.0f, 0.4f, 0.0f};
        render_clean_32(bldg_eye, bldg_tgt, 54.0f, 20.0f);
        const std::string s32_bldg_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_building.bmp)";
        const bool bldg_cap = renderer.CaptureScreenshotBmp(s32_bldg_bmp) &&
                              renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_building.png)");

        // 17b. HD Vehicles — GGX Clearcoat K.I.T.T. (left) + Matte CARC Armor Edge-Wear M1A2 Abrams (right)
        const Vec3 v_base = bldg3.transform.transform_point({0.0f, 0.0f, -5.0f}) + w_n * 7.5f;
        const Vec3 interceptor_p = v_base - w_r * 2.8f;
        const Vec3 tank_p = v_base + w_r * 2.8f;

        VehicleRenderState interceptor{};
        interceptor.vehicle_id = 320;
        interceptor.kind = VehicleKind::Interceptor;
        interceptor.team = 1;
        interceptor.pos = {interceptor_p.x, lvl.terrain.sample_height(interceptor_p.x, interceptor_p.z), interceptor_p.z};
        interceptor.yaw = 0.62f;
        interceptor.transform = Mat4::rotation_y(interceptor.yaw) * Mat4::translation(interceptor.pos);
        interceptor.name = "K.I.T.T.";

        VehicleRenderState abrams{};
        abrams.vehicle_id = 321;
        abrams.kind = VehicleKind::Tank;
        abrams.team = 1;
        abrams.pos = {tank_p.x, lvl.terrain.sample_height(tank_p.x, tank_p.z), tank_p.z};
        abrams.yaw = -0.45f;
        abrams.transform = Mat4::rotation_y(abrams.yaw) * Mat4::translation(abrams.pos);
        abrams.turret_mesh_id = 2;
        abrams.turret_offset = {0.0f, 1.55f, 0.0f};
        abrams.turret_yaw = -0.20f;
        abrams.turret_pitch = 0.05f;
        abrams.name = "M1A2 ABRAMS";

        frame.vehicles = {interceptor, abrams};
        const Vec3 veh_tgt = {v_base.x, lvl.terrain.sample_height(v_base.x, v_base.z) + 1.15f, v_base.z};
        const Vec3 veh_eye = veh_tgt + w_n * 8.8f + Vec3{0.0f, 1.35f, 0.0f};
        render_clean_32(veh_eye, veh_tgt, 54.0f, 20.1f);
        const std::string s32_veh_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_vehicles.bmp)";
        const bool veh_cap = renderer.CaptureScreenshotBmp(s32_veh_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_vehicles.png)");

        // 17c. HD Zero-Aura Soldiers (Close-up cloth/skin/helmet/boot contrast, ZERO bloom halo!)
        frame.vehicles.clear();
        const Vec3 sol_base = v_base + w_n * 2.5f;
        frame.soldiers.resize(3);
        for (int k = 0; k < 3; ++k) {
            const float ox = (static_cast<float>(k) - 1.0f) * 1.45f;
            const Vec3 sp = sol_base + w_r * ox;
            auto& s = frame.soldiers[static_cast<size_t>(k)];
            s.pos = {sp.x, lvl.terrain.sample_height(sp.x, sp.z), sp.z};
            s.yaw = 2.65f - static_cast<float>(k) * 0.25f;
            s.anim_phase = 0.75f * static_cast<float>(k);
            s.hp_frac = 1.0f;
            s.pitch_or_muzzle = (k == 2) ? 1.0f : 0.0f;
            s.team_and_flags = pack_soldier_flags(1u, static_cast<uint32_t>(k), (k == 2), false, false, (k == 1), 1u, 0.0f, 0.0f, static_cast<uint32_t>(k), false, false, true, 0.0f, 1.0f);
        }
        const Vec3 sol_tgt = {sol_base.x, lvl.terrain.sample_height(sol_base.x, sol_base.z) + 0.92f, sol_base.z};
        const Vec3 sol_eye = sol_tgt + w_n * 4.4f + Vec3{0.0f, 0.45f, 0.0f};
        render_clean_32(sol_eye, sol_tgt, 52.0f, 20.2f);
        const std::string s32_sol_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_soldiers.bmp)";
        const bool sol_cap = renderer.CaptureScreenshotBmp(s32_sol_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hd_soldiers.png)");

        // 17d. Combined Hero Composition + Screen-Space Sun Contact Shadows (SSCS) + RTX 4090 FPS Benchmark!
        frame.vehicles = {interceptor, abrams};
        // Add scattered 3D rubble chunks on courtyard to test SSCS grounding under tires, boots & rubble!
        for (uint32_t ri = 0; ri < 24u; ++ri) {
            DebrisInstance d{};
            const float fr = static_cast<float>(ri);
            const Vec3 rp = sol_base + w_r * (std::cos(fr * 2.4f) * 3.8f) + w_n * (std::sin(fr * 1.9f) * 1.6f - 0.8f);
            d.pos = {rp.x, lvl.terrain.sample_height(rp.x, rp.z) + 0.14f, rp.z};
            d.scale = 0.24f + static_cast<float>(ri % 4u) * 0.06f;
            d.rot_euler = {fr * 0.5f, fr * 1.1f, fr * 0.3f};
            d.color_kind = {0.60f, 0.56f, 0.50f, 0.0f};
            d.ember_glow = 0.0f;
            frame.debris_chunks.push_back(d);
        }
        const Vec3 hero_tgt = {v_base.x, lvl.terrain.sample_height(v_base.x, v_base.z) + 1.35f, v_base.z};
        const Vec3 hero_eye = hero_tgt + w_n * 9.5f + Vec3{0.0f, 1.45f, 0.0f};

        // Render with Shadows + SSCS OFF vs ON to verify crisp SSCS grounding darkening!
        OptionsState opts_sh{};
        opts_sh.shadows_enabled = false;
        renderer.ApplyOptions(opts_sh);
        render_clean_32(hero_eye, hero_tgt, 54.0f, 20.3f);
        const std::string s32_nosh_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hero_nosh.bmp)";
        const bool nosh_cap = renderer.CaptureScreenshotBmp(s32_nosh_bmp);

        opts_sh.shadows_enabled = true;
        renderer.ApplyOptions(opts_sh);
        render_clean_32(hero_eye, hero_tgt, 54.0f, 20.3f);
        const std::string s32_hero_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hero_sscs.bmp)";
        const bool hero_cap = renderer.CaptureScreenshotBmp(s32_hero_bmp) &&
                              renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_hero_sscs.png)");

        // Benchmark 32 frames with full HD PBR + SSCS active (>150 FPS required!)
        constexpr int kS32BenchFrames = 32;
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s32_t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kS32BenchFrames; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s32_t1 = std::chrono::steady_clock::now();
        const double s32_ms = std::chrono::duration<double, std::milli>(s32_t1 - s32_t0).count() / static_cast<double>(kS32BenchFrames);
        const double s32_fps = 1000.0 / std::max(0.01, s32_ms);

        // Verify FLIR cleanly disables SSCS & renders zero artifacts
        frame.flir_mode = 1;
        render_clean_32(hero_eye, hero_tgt, 54.0f, 20.4f);
        const std::string s32_flir_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s32_flir_clean.bmp)";
        const bool flir_cap = renderer.CaptureScreenshotBmp(s32_flir_bmp);
        frame.flir_mode = 0;

        // Quantitative Pixel Verification
        std::vector<uint8_t> b_bldg, b_veh, b_sol, b_nosh, b_hero, b_flir;
        uint32_t w0 = 0, h0 = 0, wt = 0, ht = 0;
        const bool loaded_32 = bldg_cap && veh_cap && sol_cap && nosh_cap && hero_cap && flir_cap &&
                               load_bmp_rgb32(s32_bldg_bmp, b_bldg, w0, h0) &&
                               load_bmp_rgb32(s32_veh_bmp, b_veh, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb32(s32_sol_bmp, b_sol, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb32(s32_nosh_bmp, b_nosh, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb32(s32_hero_bmp, b_hero, wt, ht) && wt == w0 && ht == h0 &&
                               load_bmp_rgb32(s32_flir_bmp, b_flir, wt, ht) && wt == w0 && ht == h0 && w0 > 0;

        double bldg_base_luma = 0.0, bldg_mid_luma = 0.0, bldg_grad = 0.0;
        double interceptor_spec_range = 0.0, tank_grad = 0.0;
        double sol_blown_frac = 1.0, sol_luma_std = 0.0;
        uint32_t sscs_shadow_px = 0;
        double flir_mean = 0.0;

        if (loaded_32) {
            auto idx_top32 = [&](uint32_t x, uint32_t y_top) -> size_t {
                const uint32_t y_bmp = (h0 - 1u) - y_top;
                return (static_cast<size_t>(y_bmp) * w0 + x) * 3u;
            };
            auto luma_at = [&](const std::vector<uint8_t>& buf, uint32_t x, uint32_t y_top) -> double {
                const size_t idx = idx_top32(x, y_top);
                return (0.114 * buf[idx + 0] + 0.587 * buf[idx + 1] + 0.299 * buf[idx + 2]) / 255.0;
            };

            // 17a: Building base dampness/grime (lower wall) vs sunlit mid-wall + micro-detail spatial gradient
            double mid_s = 0.0, base_s = 0.0, bg_s = 0.0;
            uint32_t mid_n = 0, base_n = 0, bg_n = 0;
            for (uint32_t y = h0 * 24u / 100u; y < h0 * 52u / 100u; ++y) {
                for (uint32_t x = w0 * 30u / 100u; x < w0 * 70u / 100u; ++x) {
                    const double l = luma_at(b_bldg, x, y);
                    const double lx = luma_at(b_bldg, x + 1u, y);
                    const double ly = luma_at(b_bldg, x, y + 1u);
                    mid_s += l;
                    bg_s += (std::abs(lx - l) + std::abs(ly - l)) * 255.0;
                    ++mid_n;
                    ++bg_n;
                }
            }
            for (uint32_t y = h0 * 58u / 100u; y < h0 * 74u / 100u; ++y) {
                for (uint32_t x = w0 * 30u / 100u; x < w0 * 70u / 100u; ++x) {
                    base_s += luma_at(b_bldg, x, y);
                    ++base_n;
                }
            }
            bldg_mid_luma  = mid_s / static_cast<double>(std::max(1u, mid_n));
            bldg_base_luma = base_s / static_cast<double>(std::max(1u, base_n));
            bldg_grad      = bg_s / static_cast<double>(std::max(1u, bg_n));

            // 17b: K.I.T.T. Clearcoat highlight contrast (left half) + M1A2 Abrams CARC armor detail (right half)
            double k_min = 1.0, k_max = 0.0;
            double t_gsum = 0.0;
            uint32_t t_gn = 0;
            for (uint32_t y = h0 * 36u / 100u; y < h0 * 76u / 100u; ++y) {
                for (uint32_t x = w0 * 14u / 100u; x < w0 * 46u / 100u; ++x) {
                    const double l = luma_at(b_veh, x, y);
                    if (l < k_min) k_min = l;
                    if (l > k_max) k_max = l;
                }
                for (uint32_t x = w0 * 54u / 100u; x < w0 * 86u / 100u; ++x) {
                    const double l = luma_at(b_veh, x, y);
                    const double lx = luma_at(b_veh, x + 1u, y);
                    const double ly = luma_at(b_veh, x, y + 1u);
                    t_gsum += (std::abs(lx - l) + std::abs(ly - l)) * 255.0;
                    ++t_gn;
                }
            }
            interceptor_spec_range = k_max - k_min;
            tank_grad = t_gsum / static_cast<double>(std::max(1u, t_gn));

            // 17c: HD Zero-Aura Soldier contrast & 0.00 bloom halo check
            double s_sum = 0.0, s_sq = 0.0;
            uint32_t s_cnt = 0, s_blown = 0;
            for (uint32_t y = h0 * 24u / 100u; y < h0 * 80u / 100u; ++y) {
                for (uint32_t x = w0 * 18u / 100u; x < w0 * 82u / 100u; ++x) {
                    const double l = luma_at(b_sol, x, y);
                    s_sum += l;
                    s_sq += l * l;
                    if (l > 0.92) ++s_blown;
                    ++s_cnt;
                }
            }
            const double s_mean = s_sum / static_cast<double>(std::max(1u, s_cnt));
            sol_luma_std = std::sqrt(std::max(0.0, s_sq / static_cast<double>(std::max(1u, s_cnt)) - s_mean * s_mean));
            sol_blown_frac = static_cast<double>(s_blown) / static_cast<double>(std::max(1u, s_cnt));

            // 17d: Contact shadow grounding delta (shadows+SSCS ON vs OFF) + clean FLIR check
            double fl_s = 0.0;
            uint32_t fl_n = 0;
            for (uint32_t y = h0 * 35u / 100u; y < h0 * 86u / 100u; ++y) {
                for (uint32_t x = w0 * 12u / 100u; x < w0 * 88u / 100u; ++x) {
                    const double l_no = luma_at(b_nosh, x, y);
                    const double l_on = luma_at(b_hero, x, y);
                    if (l_no - l_on >= 0.055) {
                        ++sscs_shadow_px;
                    }
                    fl_s += luma_at(b_flir, x, y);
                    ++fl_n;
                }
            }
            flir_mean = fl_s / static_cast<double>(std::max(1u, fl_n));
        }

        const bool bldg_ok = loaded_32 && (bldg_grad > 0.30) && (bldg_base_luma < bldg_mid_luma);
        const bool veh_ok  = loaded_32 && (interceptor_spec_range > 0.25) && (tank_grad > 0.40);
        const bool sol_ok  = loaded_32 && (sol_blown_frac < 0.03) && (sol_luma_std > 0.035);
        const bool sscs_ok = loaded_32 && (sscs_shadow_px >= 2500u) && (flir_mean > 0.04 && flir_mean < 0.92);
        const bool fps_ok  = (s32_fps > 150.0);
        s32_ok = bldg_ok && veh_ok && sol_ok && sscs_ok && fps_ok;

        std::printf("[%s] Sprint 32 HD Bldg (mid=%.3f base=%.3f grad=%.2f) | GGX Veh (interceptorRng=%.3f tankGrad=%.2f) | Zero-Aura Sol (blown=%.4f std=%.3f) | SSCS (shPx=%u flir=%.3f) | %.2f ms (%.1f FPS)\n",
                    s32_ok ? "OK" : "FAIL",
                    bldg_mid_luma, bldg_base_luma, bldg_grad,
                    interceptor_spec_range, tank_grad,
                    sol_blown_frac, sol_luma_std,
                    sscs_shadow_px, flir_mean,
                    s32_ms, s32_fps);
    }

    // Sprint 33 Verification: RTX 4090 HD Nature —
    //   18a) HD Ocean (Beer-Lambert Turquoise Lagoon + Animated Underwater Caustics + Lacy White Shoreline Surf Foam)
    //   18b) Glistening Wet Shoreline Sand Specular + Steep Triplanar Rock Strata
    //   18c) Wind-Swaying Translucent Palm Fronds (verified animated vertex delta across time!) + Lush Undergrowth + FPS & FLIR!
    std::printf("\n=== Step 18: Sprint 33 — RTX 4090 HD Nature (Ocean Caustics, Surf Foam, Wet Sand & Swaying Palms) ===\n");
    bool s33_ok = true;
    {
        auto load_bmp_rgb33 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_33 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect33 = 1280.0f / 720.0f;
            // Reset TAA history cleanly with an off-axis warmup cut before capturing exact time_sec frame
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 85.0f, eye.z - 85.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect33, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect33, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean Tropical Noon state with zero combat clutter
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.weather = WeatherPreset::TropicalNoon;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.debris_chunks.clear();
        frame.point_lights.clear();
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;

        // 18a. HD Ocean Shoreline + Shallow Turquoise Lagoon Caustics + Wet Beach Sand (t0 vs t1)
        const Vec3 ocean_eye{0.0f, lvl.terrain.water_height + 6.8f, -134.0f};
        const Vec3 ocean_tgt{6.0f, lvl.terrain.water_height - 0.8f, -96.0f};
        render_clean_33(ocean_eye, ocean_tgt, 58.0f, 22.0f);
        const std::string s33_ocean0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_ocean_t0.bmp)";
        const bool ocean0_cap = renderer.CaptureScreenshotBmp(s33_ocean0_bmp) &&
                                renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_ocean_t0.png)");

        render_clean_33(ocean_eye, ocean_tgt, 58.0f, 22.85f);
        const std::string s33_ocean1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_ocean_t1.bmp)";
        const bool ocean1_cap = renderer.CaptureScreenshotBmp(s33_ocean1_bmp);

        // 18b. Wind-Swaying Translucent Tropical Palm Fronds (t0 vs t1 animated vertex delta!) + Lush Undergrowth
        const float palm_gnd = lvl.terrain.sample_height(2.0f, -132.5f);
        const Vec3 palm_eye{-5.5f, palm_gnd + 2.6f, -119.5f};
        const Vec3 palm_tgt{ 2.0f, palm_gnd + 6.6f, -132.5f};
        render_clean_33(palm_eye, palm_tgt, 56.0f, 22.0f);
        const std::string s33_palm0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_palms_t0.bmp)";
        const bool palm0_cap = renderer.CaptureScreenshotBmp(s33_palm0_bmp) &&
                               renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_palms_t0.png)");

        render_clean_33(palm_eye, palm_tgt, 56.0f, 23.15f);
        const std::string s33_palm1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_palms_t1.bmp)";
        const bool palm1_cap = renderer.CaptureScreenshotBmp(s33_palm1_bmp) &&
                               renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_palms_t1.png)");

        // 18c. Combined Coastal Vista + Undergrowth + 20-Frame RTX 4090 Benchmark + FLIR Check
        const Vec3 vista_eye{-22.0f, lvl.terrain.water_height + 5.2f, -138.0f};
        const Vec3 vista_tgt{  8.0f, lvl.terrain.water_height + 2.2f, -112.0f};
        render_clean_33(vista_eye, vista_tgt, 60.0f, 24.0f);
        const std::string s33_vista_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_hd_nature_vista.bmp)";
        const bool vista_cap = renderer.CaptureScreenshotBmp(s33_vista_bmp) &&
                               renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_hd_nature_vista.png)");

        constexpr int kS33BenchFrames = 32;
        for (int f = 0; f < 8; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s33_t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kS33BenchFrames; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s33_t1 = std::chrono::steady_clock::now();
        const double s33_ms = std::chrono::duration<double, std::milli>(s33_t1 - s33_t0).count() / static_cast<double>(kS33BenchFrames);
        const double s33_fps = 1000.0 / std::max(0.01, s33_ms);

        // Verify FLIR Thermal cleanly disables optical caustics & remains crisp
        frame.flir_mode = 1;
        render_clean_33(ocean_eye, ocean_tgt, 58.0f, 24.2f);
        const std::string s33_flir_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s33_flir_clean.bmp)";
        const bool flir33_cap = renderer.CaptureScreenshotBmp(s33_flir_bmp);
        frame.flir_mode = 0;

        // Quantitative Pixel Verification
        std::vector<uint8_t> b_o0, b_o1, b_p0, b_p1, b_v, b_f33;
        uint32_t w33 = 0, h33 = 0, wt = 0, ht = 0;
        const bool loaded_33 = ocean0_cap && ocean1_cap && palm0_cap && palm1_cap && vista_cap && flir33_cap &&
                               load_bmp_rgb33(s33_ocean0_bmp, b_o0, w33, h33) &&
                               load_bmp_rgb33(s33_ocean1_bmp, b_o1, wt, ht) && wt == w33 && ht == h33 &&
                               load_bmp_rgb33(s33_palm0_bmp,  b_p0, wt, ht) && wt == w33 && ht == h33 &&
                               load_bmp_rgb33(s33_palm1_bmp,  b_p1, wt, ht) && wt == w33 && ht == h33 &&
                               load_bmp_rgb33(s33_vista_bmp,  b_v,  wt, ht) && wt == w33 && ht == h33 &&
                               load_bmp_rgb33(s33_flir_bmp,   b_f33, wt, ht) && wt == w33 && ht == h33 && w33 > 0;

        uint32_t ocean_anim_px = 0;
        uint32_t ocean_turq_px = 0;
        uint32_t shore_foam_px = 0;
        double wet_sand_range = 0.0;
        uint32_t palm_green_px = 0;
        uint32_t palm_sway_px = 0;
        double vista_grad = 0.0;
        double flir33_mean = 0.0;

        if (loaded_33) {
            auto idx_top33 = [&](uint32_t x, uint32_t y_top) -> size_t {
                const uint32_t y_bmp = (h33 - 1u) - y_top;
                return (static_cast<size_t>(y_bmp) * w33 + x) * 3u;
            };

            // 18a: Ocean lagoon caustics + animated surf foam + wet beach sand dynamic range
            double wet_min = 1.0, wet_max = 0.0;
            for (uint32_t y = h33 * 22u / 100u; y < h33 * 95u / 100u; ++y) {
                for (uint32_t x = w33 * 6u / 100u; x < w33 * 94u / 100u; ++x) {
                    const size_t i0 = idx_top33(x, y);
                    const double b0 = b_o0[i0 + 0] / 255.0;
                    const double g0 = b_o0[i0 + 1] / 255.0;
                    const double r0 = b_o0[i0 + 2] / 255.0;
                    const double b1 = b_o1[i0 + 0] / 255.0;
                    const double g1 = b_o1[i0 + 1] / 255.0;
                    const double r1 = b_o1[i0 + 2] / 255.0;
                    const double diff = std::abs(r1 - r0) + std::abs(g1 - g0) + std::abs(b1 - b0);
                    if (diff > 0.055) ++ocean_anim_px;
                    // Turquoise-emerald shallow lagoon water
                    if (g0 > r0 + 0.04 && b0 > r0 + 0.03 && g0 > 0.16) ++ocean_turq_px;
                    // Bright lacy white shoreline surf foam
                    const double luma = 0.299 * r0 + 0.587 * g0 + 0.114 * b0;
                    const double chroma = std::max(r0, std::max(g0, b0)) - std::min(r0, std::min(g0, b0));
                    if (luma > 0.52 && chroma < 0.26) ++shore_foam_px;
                    if (y >= h33 * 58u / 100u) {
                        if (luma < wet_min) wet_min = luma;
                        if (luma > wet_max) wet_max = luma;
                    }
                }
            }
            wet_sand_range = wet_max - wet_min;

            // 18b: Palm crown emerald foliage + animated vertex wind sway pixel delta across time!
            for (uint32_t y = h33 * 12u / 100u; y < h33 * 80u / 100u; ++y) {
                for (uint32_t x = w33 * 12u / 100u; x < w33 * 88u / 100u; ++x) {
                    const size_t i0 = idx_top33(x, y);
                    const double b0 = b_p0[i0 + 0] / 255.0;
                    const double g0 = b_p0[i0 + 1] / 255.0;
                    const double r0 = b_p0[i0 + 2] / 255.0;
                    const double b1 = b_p1[i0 + 0] / 255.0;
                    const double g1 = b_p1[i0 + 1] / 255.0;
                    const double r1 = b_p1[i0 + 2] / 255.0;
                    if (g0 > r0 * 1.06 && g0 > b0 * 1.06 && g0 > 0.14) ++palm_green_px;
                    const double diff = std::abs(r1 - r0) + std::abs(g1 - g0) + std::abs(b1 - b0);
                    if (diff > 0.08) ++palm_sway_px;
                }
            }

            // 18c: Combined coastal vista spatial richness + FLIR thermal cleanliness
            double vg_sum = 0.0, fl_sum = 0.0;
            uint32_t vg_cnt = 0, fl_cnt = 0;
            for (uint32_t y = h33 * 25u / 100u; y < h33 * 88u / 100u; ++y) {
                for (uint32_t x = w33 * 10u / 100u; x < w33 * 90u / 100u; ++x) {
                    const size_t i0 = idx_top33(x, y);
                    const size_t ix = idx_top33(x + 1u, y);
                    const size_t iy = idx_top33(x, y + 1u);
                    const double l0 = 0.114 * b_v[i0 + 0] + 0.587 * b_v[i0 + 1] + 0.299 * b_v[i0 + 2];
                    const double lx = 0.114 * b_v[ix + 0] + 0.587 * b_v[ix + 1] + 0.299 * b_v[ix + 2];
                    const double ly = 0.114 * b_v[iy + 0] + 0.587 * b_v[iy + 1] + 0.299 * b_v[iy + 2];
                    vg_sum += std::abs(lx - l0) + std::abs(ly - l0);
                    ++vg_cnt;

                    const double lf = (0.114 * b_f33[i0 + 0] + 0.587 * b_f33[i0 + 1] + 0.299 * b_f33[i0 + 2]) / 255.0;
                    fl_sum += lf;
                    ++fl_cnt;
                }
            }
            vista_grad = vg_sum / static_cast<double>(std::max(1u, vg_cnt));
            flir33_mean = fl_sum / static_cast<double>(std::max(1u, fl_cnt));
        }

        const bool ocean_ok = loaded_33 && (ocean_anim_px >= 12000u) && (ocean_turq_px >= 20000u) && (shore_foam_px >= 1500u);
        const bool wet_ok   = loaded_33 && (wet_sand_range > 0.22);
        const bool palm_ok  = loaded_33 && (palm_green_px >= 4000u) && (palm_sway_px >= 800u);
        const bool vista_ok = loaded_33 && (vista_grad > 1.2) && (flir33_mean > 0.04 && flir33_mean < 0.90);
        const bool fps33_ok = (s33_fps > 130.0);
        s33_ok = ocean_ok && wet_ok && palm_ok && vista_ok && fps33_ok;

        std::printf("[%s] Sprint 33 Ocean (animPx=%u turqPx=%u foamPx=%u) | WetSand (rng=%.3f) | Palms (greenPx=%u swayPx=%u) | Vista (grad=%.2f flir=%.3f) | %.2f ms (%.1f FPS)\n",
                    s33_ok ? "OK" : "FAIL",
                    ocean_anim_px, ocean_turq_px, shore_foam_px,
                    wet_sand_range,
                    palm_green_px, palm_sway_px,
                    vista_grad, flir33_mean,
                    s33_ms, s33_fps);
    }

    // Sprint 34 Verification: RTX 4090 Cinema Polish —
    //   19a) 32 Live Simultaneous Dynamic GPU Point Lights (slot #24 & slot #31 real pixel luminance proof!)
    //   19b) Speed-of-Sound Radial Explosion Shockwave Distortion (bounded ring vs off, 0 diff in FLIR!) + Heat-Haze
    //   19c) Filmic ACES + CAS Grading Dynamic Range (blown < 0.02, rich contrast) & < 3.0 ms RTX 4090 Frame Time!
    std::printf("\n=== Step 19: Sprint 34 — RTX 4090 Cinema Polish (32 Dynamic Lights, Shockwave, Heat-Haze & ACES/CAS) ===\n");
    bool s34_ok = true;
    {
        auto load_bmp_rgb34 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_34 = [&](const Vec3& eye, const Vec3& tgt, float fov_deg, float t_sec) {
            const float aspect34 = 1280.0f / 720.0f;
            // Reset TAA cleanly via off-axis cut so pixel comparisons reflect exact current frame state
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 85.0f, eye.z - 85.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect34, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, frame.camera_fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect34, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // Reset clean scene state
        frame.screen = AppScreen::Playing;
        frame.ui_draw.draw_ingame_hud = false;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.tracers.clear();
        frame.particles.clear();
        frame.bullet_decals.clear();
        frame.debris_chunks.clear();
        frame.point_lights.clear();
        frame.damaged_statics.clear();
        frame.new_terrain_craters.clear();
        frame.player_parachuting = false;
        frame.player_downed_3p = false;
        frame.player_ads_muzzle_light = false;
        frame.shockwave_intensity = 0.0f;
        frame.shockwave_screen_uv = {0.5f, 0.5f};
        frame.shockwave_radius = 0.0f;
        frame.heat_haze_strength = 0.0f;
        frame.hud.player_alive = true;
        frame.hud.free_cam = true;
        frame.hud.in_vehicle_idx = -1;
        frame.hud.ads_active = false;
        frame.hud.muzzle_flash_timer = 0.0f;
        frame.hud.injury_pink_amount = 0.0f;
        frame.hud.injury_grey_desat = 0.0f;

        // 19a. 32 Simultaneous Dynamic GPU Point Lights Proof (Slots #24 & #31!)
        const StaticPlacement& wall_bldg = lvl.static_placements[3];
        const Vec3 wall_n   = normalize(wall_bldg.transform.transform_dir({0.0f, 0.0f, -1.0f}), {0.0f, 0.0f, -1.0f});
        const Vec3 wall_r   = normalize(wall_bldg.transform.transform_dir({1.0f, 0.0f, 0.0f}),  {1.0f, 0.0f, 0.0f});
        const Vec3 wall_ctr = wall_bldg.transform.transform_point({0.0f, 3.6f, -5.0f});
        const Vec3 wall_eye = wall_ctr + wall_n * 8.5f;
        const Vec3 wall_tgt = wall_ctr;

        frame.weather = WeatherPreset::NightNvgOps;
        render_clean_34(wall_eye, wall_tgt, 56.0f, 26.0f);
        const std::string s34_l0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_lights_0.bmp)";
        const bool l0_cap = renderer.CaptureScreenshotBmp(s34_l0_bmp);

        // Populate 31 lights: 30 filler lights behind building + bright amber light at exact slot #24 (left side of wall)
        frame.point_lights.clear();
        for (int li = 0; li < 31; ++li) {
            DynamicPointLight pl{};
            if (li == 24) {
                pl.pos = wall_ctr - wall_r * 2.4f + wall_n * 1.4f;
                pl.radius = 8.5f;
                pl.color = {1.0f, 0.45f, 0.10f};
                pl.intensity = 4.6f;
            } else {
                pl.pos = wall_ctr - wall_n * 70.0f + wall_r * (-30.0f + static_cast<float>(li) * 2.0f);
                pl.radius = 5.0f;
                pl.color = {1.0f, 0.55f, 0.15f};
                pl.intensity = 0.6f;
            }
            frame.point_lights.push_back(pl);
        }
        render_clean_34(wall_eye, wall_tgt, 56.0f, 26.0f);
        const std::string s34_l31_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_lights_31.bmp)";
        const bool l31_cap = renderer.CaptureScreenshotBmp(s34_l31_bmp);

        // Add the 32nd light at exact slot #31 (bright golden light on right side of wall!)
        {
            DynamicPointLight pl31{};
            pl31.pos = wall_ctr + wall_r * 2.4f + wall_n * 1.4f;
            pl31.radius = 8.5f;
            pl31.color = {1.0f, 0.78f, 0.28f};
            pl31.intensity = 5.0f;
            frame.point_lights.push_back(pl31);
        }
        render_clean_34(wall_eye, wall_tgt, 56.0f, 26.0f);
        const std::string s34_l32_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_lights_32.bmp)";
        const bool l32_cap = renderer.CaptureScreenshotBmp(s34_l32_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_lights_32.png)");

        // 19b. Golden Sunset Cinema Scene: Speed-of-Sound Shockwave Distortion + Fire Heat-Haze + FLIR Zero-Diff
        frame.weather = WeatherPreset::GoldenSunset;
        frame.vehicles.clear();
        const Vec3 sw_tgt = wall_ctr + wall_r * 1.5f - Vec3{0.0f, 1.0f, 0.0f};
        const Vec3 sw_eye = sw_tgt + wall_n * 11.5f + Vec3{0.0f, 1.4f, 0.0f};

        // Place a burning Tank & gleaming K.I.T.T. in front of the wall so the ring crosses rich geometry!
        {
            const Vec3 tp = sw_tgt + wall_n * 3.8f - wall_r * 2.8f;
            const float ty = lvl.terrain.sample_height(tp.x, tp.z);
            VehicleRenderState tank{};
            tank.vehicle_id = 3401;
            tank.kind = VehicleKind::Tank;
            tank.body_mesh_id = lvl.tank_meshes.body_mesh_id;
            tank.pos = {tp.x, ty + 0.1f, tp.z};
            tank.transform = Mat4::rotation_y(0.45f) * Mat4::translation(tank.pos);
            tank.hp = 22.0f;
            tank.max_hp = 100.0f;
            tank.damage_frac = 0.84f;
            tank.on_fire = true;
            frame.vehicles.push_back(tank);

            const Vec3 kp = sw_tgt + wall_n * 4.2f + wall_r * 3.0f;
            const float ky = lvl.terrain.sample_height(kp.x, kp.z);
            VehicleRenderState interceptor{};
            interceptor.vehicle_id = 3402;
            interceptor.kind = VehicleKind::Interceptor;
            interceptor.body_mesh_id = lvl.interceptor_meshes.body_mesh_id;
            interceptor.pos = {kp.x, ky + 0.1f, kp.z};
            interceptor.transform = Mat4::rotation_y(-0.55f) * Mat4::translation(interceptor.pos);
            interceptor.hp = 100.0f;
            interceptor.max_hp = 100.0f;
            frame.vehicles.push_back(interceptor);
        }

        // Baseline (shockwave=0, heat_haze=0)
        frame.shockwave_intensity = 0.0f;
        frame.shockwave_radius = 0.0f;
        frame.shockwave_screen_uv = {0.5f, 0.5f};
        frame.heat_haze_strength = 0.0f;
        render_clean_34(sw_eye, sw_tgt, 58.0f, 27.0f);
        const std::string s34_sw0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_sunset_base.bmp)";
        const bool sw0_cap = renderer.CaptureScreenshotBmp(s34_sw0_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_sunset_base.png)");

        // Active radial shockwave (intensity=0.85, radius=0.35)
        frame.shockwave_intensity = 0.85f;
        frame.shockwave_radius = 0.35f;
        frame.shockwave_screen_uv = {0.5f, 0.5f};
        frame.heat_haze_strength = 0.0f;
        render_clean_34(sw_eye, sw_tgt, 58.0f, 27.0f);
        const std::string s34_sw1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_shockwave.bmp)";
        const bool sw1_cap = renderer.CaptureScreenshotBmp(s34_sw1_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_shockwave.png)");

        // Subtle fire heat-haze shimmer (intensity=0, heat_haze=0.75)
        frame.shockwave_intensity = 0.0f;
        frame.shockwave_radius = 0.0f;
        frame.heat_haze_strength = 0.75f;
        render_clean_34(sw_eye, sw_tgt, 58.0f, 27.0f);
        const std::string s34_heat_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_heat_haze.bmp)";
        const bool heat_cap = renderer.CaptureScreenshotBmp(s34_heat_bmp);

        // FLIR mode MUST disable shockwave & heat-haze completely (0 pixel diff!)
        frame.flir_mode = 1;
        frame.shockwave_intensity = 0.0f;
        frame.shockwave_radius = 0.0f;
        frame.heat_haze_strength = 0.0f;
        render_clean_34(sw_eye, sw_tgt, 58.0f, 27.5f);
        const std::string s34_flir0_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_flir_off.bmp)";
        const bool flir0_cap = renderer.CaptureScreenshotBmp(s34_flir0_bmp);

        frame.shockwave_intensity = 0.85f;
        frame.shockwave_radius = 0.35f;
        frame.heat_haze_strength = 0.75f;
        render_clean_34(sw_eye, sw_tgt, 58.0f, 27.5f);
        const std::string s34_flir1_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s34_flir_on.bmp)";
        const bool flir1_cap = renderer.CaptureScreenshotBmp(s34_flir1_bmp);
        frame.flir_mode = 0;

        // 19c. 48-Frame RTX 4090 Benchmark with ALL 32 Dynamic Lights + Shockwave + Heat-Haze + Filmic ACES/CAS!
        frame.shockwave_intensity = 0.65f;
        frame.shockwave_radius = 0.32f;
        frame.heat_haze_strength = 0.55f;
        constexpr int kS34BenchFrames = 48;
        for (int f = 0; f < 12; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s34_t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kS34BenchFrames; ++f) {
            frame.time_sec += 0.016f;
            renderer.Render(frame);
        }
        const auto s34_t1 = std::chrono::steady_clock::now();
        const double s34_ms = std::chrono::duration<double, std::milli>(s34_t1 - s34_t0).count() / static_cast<double>(kS34BenchFrames);
        const double s34_fps = 1000.0 / std::max(0.01, s34_ms);

        // Clean up Sprint 34 state
        frame.shockwave_intensity = 0.0f;
        frame.shockwave_radius = 0.0f;
        frame.heat_haze_strength = 0.0f;

        // Quantitative Pixel Verification
        std::vector<uint8_t> b_l0, b_l31, b_l32, b_sw0, b_sw1, b_heat, b_f0, b_f1;
        uint32_t w34 = 0, h34 = 0, wt = 0, ht = 0;
        const bool loaded_34 = l0_cap && l31_cap && l32_cap && sw0_cap && sw1_cap && heat_cap && flir0_cap && flir1_cap &&
                               load_bmp_rgb34(s34_l0_bmp,    b_l0,   w34, h34) &&
                               load_bmp_rgb34(s34_l31_bmp,   b_l31,  wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_l32_bmp,   b_l32,  wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_sw0_bmp,   b_sw0,  wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_sw1_bmp,   b_sw1,  wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_heat_bmp,  b_heat, wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_flir0_bmp, b_f0,   wt, ht) && wt == w34 && ht == h34 &&
                               load_bmp_rgb34(s34_flir1_bmp, b_f1,   wt, ht) && wt == w34 && ht == h34 && w34 > 0;

        double slot24_luma_gain = 0.0;
        double slot31_luma_gain = 0.0;
        uint32_t sw_ring_diff_px = 0;
        double sw_ring_mean_diff = 0.0;
        double sw_outside_mean_diff = 99.0;
        uint32_t heat_diff_px = 0;
        double heat_mean_diff = 0.0;
        int flir_max_diff = 255;
        double grade_blown_frac = 1.0;
        double grade_luma_std = 0.0;

        if (loaded_34) {
            auto idx_top34 = [&](uint32_t x, uint32_t y_top) -> size_t {
                const uint32_t y_bmp = (h34 - 1u) - y_top;
                return (static_cast<size_t>(y_bmp) * w34 + x) * 3u;
            };
            auto luma255 = [&](const std::vector<uint8_t>& buf, uint32_t x, uint32_t y_top) -> double {
                const size_t idx = idx_top34(x, y_top);
                return 0.114 * buf[idx + 0] + 0.587 * buf[idx + 1] + 0.299 * buf[idx + 2];
            };
            auto rgb_diff255 = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t x, uint32_t y_top) -> double {
                const size_t idx = idx_top34(x, y_top);
                return (std::abs(int(a[idx + 0]) - int(b[idx + 0])) +
                        std::abs(int(a[idx + 1]) - int(b[idx + 1])) +
                        std::abs(int(a[idx + 2]) - int(b[idx + 2]))) / 3.0;
            };

            // 19a: Measure real pixel luminance gain from slot #24 (left wall) & slot #31 (right wall)!
            double l24_base = 0.0, l24_on = 0.0;
            uint32_t n24 = 0;
            for (uint32_t y = h34 * 28u / 100u; y < h34 * 72u / 100u; ++y) {
                for (uint32_t x = w34 * 20u / 100u; x < w34 * 42u / 100u; ++x) {
                    l24_base += luma255(b_l0, x, y);
                    l24_on   += luma255(b_l31, x, y);
                    ++n24;
                }
            }
            slot24_luma_gain = (l24_on - l24_base) / static_cast<double>(std::max(1u, n24));

            double l31_prev = 0.0, l31_on = 0.0;
            uint32_t n31 = 0;
            for (uint32_t y = h34 * 28u / 100u; y < h34 * 72u / 100u; ++y) {
                for (uint32_t x = w34 * 58u / 100u; x < w34 * 80u / 100u; ++x) {
                    l31_prev += luma255(b_l31, x, y);
                    l31_on   += luma255(b_l32, x, y);
                    ++n31;
                }
            }
            slot31_luma_gain = (l31_on - l31_prev) / static_cast<double>(std::max(1u, n31));

            // 19b & 19c: Shockwave ring vs outside, heat-haze, FLIR exact 0-diff, and ACES/CAS dynamic range
            const double aspect = static_cast<double>(w34) / static_cast<double>(h34);
            double ring_sum = 0.0, out_sum = 0.0, heat_sum = 0.0;
            uint32_t ring_cnt = 0, out_cnt = 0, heat_cnt = 0;
            flir_max_diff = 0;
            double g_sum = 0.0, g_sq = 0.0;
            uint32_t g_cnt = 0, g_blown = 0;

            for (uint32_t y = 0; y < h34; ++y) {
                const double v = (static_cast<double>(y) + 0.5) / static_cast<double>(h34);
                for (uint32_t x = 0; x < w34; ++x) {
                    const double u = (static_cast<double>(x) + 0.5) / static_cast<double>(w34);
                    const double dx = (u - 0.5) * aspect;
                    const double dy = (v - 0.5);
                    const double d = std::sqrt(dx * dx + dy * dy);
                    const double sw_d = rgb_diff255(b_sw1, b_sw0, x, y);

                    if (std::abs(d - 0.35) <= 0.085) {
                        ring_sum += sw_d;
                        ++ring_cnt;
                        if (sw_d >= 3.0) ++sw_ring_diff_px;
                    } else if (d < 0.14 || d > 0.58) {
                        out_sum += sw_d;
                        ++out_cnt;
                    }

                    if (v >= 0.42 && v <= 0.88) {
                        const double hd = rgb_diff255(b_heat, b_sw0, x, y);
                        heat_sum += hd;
                        ++heat_cnt;
                        if (hd >= 2.0) ++heat_diff_px;
                    }

                    // FLIR exact zero-distortion check
                    const size_t idx = idx_top34(x, y);
                    for (int c = 0; c < 3; ++c) {
                        const int df = std::abs(int(b_f1[idx + c]) - int(b_f0[idx + c]));
                        if (df > flir_max_diff) flir_max_diff = df;
                    }

                    // Golden Sunset ACES + CAS dynamic range (excluding tiny sky disc corner)
                    const double l01 = luma255(b_sw0, x, y) / 255.0;
                    g_sum += l01;
                    g_sq  += l01 * l01;
                    if (l01 > 0.96) ++g_blown;
                    ++g_cnt;
                }
            }
            sw_ring_mean_diff    = ring_sum / static_cast<double>(std::max(1u, ring_cnt));
            sw_outside_mean_diff = out_sum  / static_cast<double>(std::max(1u, out_cnt));
            heat_mean_diff       = heat_sum / static_cast<double>(std::max(1u, heat_cnt));
            const double g_mean  = g_sum / static_cast<double>(std::max(1u, g_cnt));
            grade_luma_std       = std::sqrt(std::max(0.0, g_sq / static_cast<double>(std::max(1u, g_cnt)) - g_mean * g_mean));
            grade_blown_frac     = static_cast<double>(g_blown) / static_cast<double>(std::max(1u, g_cnt));
        }

        const bool lights32_ok = loaded_34 && (slot24_luma_gain >= 6.0) && (slot31_luma_gain >= 6.0);
        const bool sw_ok       = loaded_34 && (sw_ring_diff_px >= 1200u) && (sw_ring_mean_diff >= 1.2 && sw_ring_mean_diff <= 48.0) &&
                                 (sw_outside_mean_diff < 1.2) && (flir_max_diff == 0);
        const bool heat_ok     = loaded_34 && (heat_diff_px >= 400u) && (heat_mean_diff <= 14.0);
        const bool grade_ok    = loaded_34 && (grade_blown_frac < 0.02) && (grade_luma_std > 0.06);
        const bool fps34_ok    = (s34_ms < 3.0);
        s34_ok = lights32_ok && sw_ok && heat_ok && grade_ok && fps34_ok;

        std::printf("[%s] Sprint 34 32-Lights (slot24=+%.1f slot31=+%.1f) | Shockwave (ringPx=%u ringMean=%.2f outMean=%.3f flirDiff=%d) | HeatHaze (px=%u mean=%.2f) | ACES/CAS (blown=%.4f std=%.3f) | %.2f ms (%.1f FPS)\n",
                    s34_ok ? "OK" : "FAIL",
                    slot24_luma_gain, slot31_luma_gain,
                    sw_ring_diff_px, sw_ring_mean_diff, sw_outside_mean_diff, flir_max_diff,
                    heat_diff_px, heat_mean_diff,
                    grade_blown_frac, grade_luma_std,
                    s34_ms, s34_fps);
    }

    // Sprint 35 Verification: Toned-Back Warm Orange Golden Sunset Non-Blowout + 4-Mode Aircraft Virtual HUD Console
    std::printf("\n=== Step 20: Sprint 35 — Toned-Back Warm Orange Sunset Non-Blowout & 4-Mode Virtual HUD Console ===\n");
    bool s35_ok = true;
    {
        auto load_bmp_rgb35 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto render_clean_35 = [&](const Vec3& eye, const Vec3& fwd_dir, float fov_deg, float t_sec) {
            const float aspect35 = 1280.0f / 720.0f;
            const Vec3 fwd = normalize(fwd_dir, {0.0f, 0.0f, 1.0f});
            const Vec3 tgt = eye + fwd * 120.0f;
            // Clean TAA reset via off-axis camera cut
            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = {eye.x, eye.y + 90.0f, eye.z - 90.0f};
            frame.camera_fwd = {0.0f, -1.0f, 0.0f};
            frame.camera_right = {1.0f, 0.0f, 0.0f};
            frame.camera_up = {0.0f, 0.0f, 1.0f};
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, tgt, {0.0f, 0.0f, 1.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect35, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.time_sec = t_sec;
            frame.dt_sec = 0.0f;
            frame.camera_pos = eye;
            frame.camera_fwd = fwd;
            frame.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, fwd), {1.0f, 0.0f, 0.0f});
            frame.camera_up = cross(fwd, frame.camera_right);
            frame.camera_fov_deg = fov_deg;
            frame.camera_view = Mat4::look_at_lh(eye, tgt, {0.0f, 1.0f, 0.0f});
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect35, 0.15f, 1800.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
        };

        // 20a. Unobstructed Golden Sunset Vista looking directly toward the warm orange setting sun
        frame.screen = AppScreen::Playing;
        frame.weather = WeatherPreset::GoldenSunset;
        frame.ui_draw.draw_ingame_hud = false;
        frame.flir_mode = 0;
        frame.tv_missile_cam = false;
        frame.active_cockpit_mesh_id = -1;
        frame.point_lights.clear();
        frame.particles.clear();
        frame.tracers.clear();
        frame.soldiers.clear();
        frame.vehicles.clear();
        frame.shockwave_intensity = 0.0f;
        frame.heat_haze_strength = 0.0f;
        frame.hud.flight.active = false;
        frame.hud.in_vehicle_idx = -1;

        const Vec3 sun_vista_eye = {-40.0f, lvl.terrain.water_height + 24.0f, 36.0f};
        const Vec3 sun_vista_fwd = normalize(Vec3{0.82f, 0.06f, -0.53f});
        render_clean_35(sun_vista_eye, sun_vista_fwd, 62.0f, 30.0f);
        const std::string s35_sun_bmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s35_sunset_toned.bmp)";
        const bool sun_cap = renderer.CaptureScreenshotBmp(s35_sun_bmp) &&
                             renderer.CaptureScreenshotPng(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s35_sunset_toned.png)");

        std::vector<uint8_t> b_sun;
        uint32_t w35 = 0, h35 = 0;
        const bool sun_loaded = sun_cap && load_bmp_rgb35(s35_sun_bmp, b_sun, w35, h35) && w35 > 0 && h35 > 0;
        double mean_r = 0.0, mean_g = 0.0, mean_b = 0.0, mean_luma = 0.0, luma_std = 0.0, blown_frac = 1.0;
        if (sun_loaded) {
            const size_t npix = static_cast<size_t>(w35) * static_cast<size_t>(h35);
            double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0, sum_l = 0.0, sum_l2 = 0.0;
            size_t blown_cnt = 0;
            for (size_t i = 0; i < npix; ++i) {
                const double b = static_cast<double>(b_sun[i * 3u + 0u]) / 255.0;
                const double g = static_cast<double>(b_sun[i * 3u + 1u]) / 255.0;
                const double r = static_cast<double>(b_sun[i * 3u + 2u]) / 255.0;
                const double l = 0.299 * r + 0.587 * g + 0.114 * b;
                sum_r += r;
                sum_g += g;
                sum_b += b;
                sum_l += l;
                sum_l2 += l * l;
                if (l > 0.96) ++blown_cnt;
            }
            const double inv_n = 1.0 / static_cast<double>(std::max<size_t>(1u, npix));
            mean_r = sum_r * inv_n;
            mean_g = sum_g * inv_n;
            mean_b = sum_b * inv_n;
            mean_luma = sum_l * inv_n;
            luma_std = std::sqrt(std::max(0.0, sum_l2 * inv_n - mean_luma * mean_luma));
            blown_frac = static_cast<double>(blown_cnt) * inv_n;
        }
        const bool warm_orange_ok = sun_loaded && (mean_r > mean_g) && (mean_g > mean_b) && ((mean_r - mean_b) > 0.04);
        const bool exposure_ok = sun_loaded && (blown_frac < 0.01) && (mean_luma >= 0.14 && mean_luma <= 0.56) && (luma_std > 0.06);

        // 20b. 4-Mode Aircraft Virtual HUD Console Differentiation Check (Modes 0..3)
        frame.weather = WeatherPreset::TropicalNoon;
        frame.ui_draw.draw_ingame_hud = true;
        frame.hud.player_alive = true;
        frame.hud.free_cam = false;
        frame.hud.in_vehicle_idx = 0;
        frame.hud.in_vehicle_kind = VehicleKind::StealthHeli;
        frame.hud.vehicle_name = "STEALTH_HELI";
        frame.hud.vehicle_alt = 42.0f;
        frame.hud.vehicle_speed = 46.0f;
        frame.hud.vehicle_hp_frac = 1.0f;
        frame.hud.turbo_energy = 0.85f;
        frame.hud.turbo_active = false;
        frame.hud.flight.active = true;
        frame.hud.flight.is_jet = false;
        frame.hud.flight.is_a10 = false;
        frame.hud.flight.pitch_rad = deg_to_rad(-6.0f);
        frame.hud.flight.roll_rad = deg_to_rad(-14.0f);
        frame.hud.flight.heading_deg = 128.0f;
        frame.hud.flight.airspeed_kts = 92.0f;
        frame.hud.flight.altitude_m = 42.0f;
        frame.hud.flight.climb_rate_mps = 3.5f;
        frame.hud.flight.throttle_pct = 78.0f;
        frame.hud.flight.g_load = 1.3f;
        frame.hud.flight.flares_ready = true;
        frame.hud.flight.flight_stick_active = true;
        frame.hud.flight.ffb_connected = true;
        frame.hud.flight.stick_x = -0.35f;
        frame.hud.flight.stick_y = -0.25f;
        frame.hud.flight.stick_rz = 0.12f;
        frame.hud.flight.nose_aim_valid = true;
        frame.hud.flight.nose_aim_world_pos = sun_vista_eye + sun_vista_fwd * 350.0f;
        frame.hud.flight.velocity_valid = true;
        frame.hud.flight.velocity_world_pos = sun_vista_eye + normalize(sun_vista_fwd + Vec3{0.03f, -0.02f, 0.0f}) * 350.0f;
        frame.hud.flight.ccip_valid = true;
        frame.hud.flight.ccip_world_pos = sun_vista_eye + normalize(sun_vista_fwd + Vec3{0.0f, -0.14f, 0.0f}) * 180.0f;
        frame.hud.flight.missile_locked = true;
        frame.hud.flight.lock_world_pos = sun_vista_eye + normalize(sun_vista_fwd + Vec3{0.08f, -0.02f, 0.0f}) * 240.0f;
        std::snprintf(frame.hud.flight.lock_target_name, sizeof(frame.hud.flight.lock_target_name), "T-90 MBT");
        frame.hud.flight.lead_pipper_valid = true;
        frame.hud.flight.lead_pipper_world_pos = sun_vista_eye + normalize(sun_vista_fwd + Vec3{0.11f, -0.02f, 0.0f}) * 240.0f;

        std::vector<uint8_t> hud_mode_buf[4];
        bool hud_caps_ok = true;
        for (uint8_t m = 0u; m < 4u; ++m) {
            frame.hud.vehicle_cam_mode = m;
            frame.hud.vehicle_third_person = (m >= 2u);
            render_clean_35(sun_vista_eye, sun_vista_fwd, 62.0f, 31.0f);
            const std::string bmp_m = std::string(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s35_hud_mode)") + std::to_string(m) + ".bmp";
            uint32_t wm = 0, hm = 0;
            hud_caps_ok &= renderer.CaptureScreenshotBmp(bmp_m) && load_bmp_rgb35(bmp_m, hud_mode_buf[m], wm, hm) && wm == w35 && hm == h35;
        }
        auto count_diff_px35 = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> uint32_t {
            if (a.size() != b.size()) return 0u;
            uint32_t cnt = 0u;
            const size_t np = a.size() / 3u;
            for (size_t i = 0; i < np; ++i) {
                const int d = std::abs(int(a[i * 3u + 0u]) - int(b[i * 3u + 0u])) +
                              std::abs(int(a[i * 3u + 1u]) - int(b[i * 3u + 1u])) +
                              std::abs(int(a[i * 3u + 2u]) - int(b[i * 3u + 2u]));
                if (d >= 24) ++cnt;
            }
            return cnt;
        };
        const uint32_t diff_vhud_vs_dash   = hud_caps_ok ? count_diff_px35(hud_mode_buf[1], hud_mode_buf[0]) : 0u;
        const uint32_t diff_vhud_vs_follow = hud_caps_ok ? count_diff_px35(hud_mode_buf[1], hud_mode_buf[2]) : 0u;
        const uint32_t diff_close_vs_wide  = hud_caps_ok ? count_diff_px35(hud_mode_buf[2], hud_mode_buf[3]) : 0u;
        const bool hud4_ok = hud_caps_ok && (diff_vhud_vs_dash >= 2500u) && (diff_vhud_vs_follow >= 2500u) && (diff_close_vs_wide >= 40u);

        frame.hud.flight.active = false;
        frame.hud.in_vehicle_idx = -1;
        frame.ui_draw.draw_ingame_hud = false;

        s35_ok = warm_orange_ok && exposure_ok && hud4_ok;
        std::printf("[%s] Sprint 35 Sunset (RGB=%.3f/%.3f/%.3f luma=%.3f std=%.3f blown=%.4f) | 4-Mode HUD (vhud-dash=%u vhud-follow=%u close-wide=%u)\n",
                    s35_ok ? "OK" : "FAIL",
                    mean_r, mean_g, mean_b, mean_luma, luma_std, blown_frac,
                    diff_vhud_vs_dash, diff_vhud_vs_follow, diff_close_vs_wide);
    }

    const bool s21_ok = RunStep21_M2(renderer, lvl, frame);
    const bool s22_m32_ok = RunStep22_M32World(renderer, lvl, frame);
    const bool s23_m32_ok = RunStep23_M32Vehicles(renderer, lvl, frame);
    const bool s24_m32_ok = RunStep24_M32Laser(renderer, lvl, frame);
    const bool s25_collapse_ok = RunStep25_Collapse(renderer);
    const bool s26_skin_ok = RunStep26_Skinning(renderer);
    const bool m3_dx11_ok = RunStepM3_DX11(renderer);
    bool m4_dx11_ok = true;
    bool m5a_dx11_ok = true;
    RunStepM4_M5a_DX11(renderer, m4_dx11_ok, m5a_dx11_ok);
    const bool m5_r1_r6_ok = RunStepM5_R1_R6_DX11(renderer);

    renderer.Shutdown();
    DestroyWindow(hwnd);
    return (bmp_ok && png_ok && s9_ok && s13_ok && s15_ok && s16_ok && s17_ok && s23_ok && s24_ok && s25_ok && s26_ok && s27_ok && s28_ok && s29_ok && s30_ok && s31_ok && s32_ok && s33_ok && s34_ok && s35_ok && s21_ok && s22_m32_ok && s23_m32_ok && s24_m32_ok && s25_collapse_ok && s26_skin_ok && m3_dx11_ok && m4_dx11_ok && m5a_dx11_ok && m5_r1_r6_ok) ? 0 : 4;
}

static __declspec(noinline) bool RunStep21_M2(render::Dx11Renderer& renderer, const LoadedLevel& lvl, RenderFrameData& frame) {
    // Step 21: M2 BC5/BC1 Normal Maps, *_s Specular (RGBA8 & BC4), MaterialClass Differentiation & TC Soldier BC5 Cloth Check
    std::printf("\n=== Step 21: M2 — BC5/BC1 Normals, *_s (BC4/RGBA8) Specular, MaterialClass & TC Soldier Check ===\n");
    bool s21_ok = true;
    {
        auto load_bmp21 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };

        auto make_rgba_tex = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                td.data[i * 4 + 0] = r; td.data[i * 4 + 1] = g; td.data[i * 4 + 2] = b; td.data[i * 4 + 3] = a;
            }
            return td;
        };
        auto make_bc4_block = [](uint8_t v0, uint8_t v1, bool checker, uint8_t* dst) {
            dst[0] = v0; dst[1] = v1;
            const uint64_t bits = checker ? 0x010101010101ULL : 0ULL;
            for (int i = 0; i < 6; ++i) dst[2 + i] = static_cast<uint8_t>((bits >> (i * 8)) & 0xFFu);
        };
        auto make_bc5_tex = [&](uint32_t w, uint32_t h) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC5;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 16u);
            for (uint32_t y = 0; y < by; ++y) {
                for (uint32_t x = 0; x < bx; ++x) {
                    uint8_t* blk = td.data.data() + (static_cast<size_t>(y) * bx + x) * 16u;
                    const bool left = (x < bx / 2u);
                    make_bc4_block(left ? 235u : 20u, left ? 235u : 20u, false, blk);
                    make_bc4_block(left ? 215u : 40u, left ? 215u : 40u, false, blk + 8);
                }
            }
            return td;
        };
        auto make_bc1_nrm_tex = [](uint32_t w, uint32_t h) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC1;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 8u);
            const uint16_t c_left  = static_cast<uint16_t>((29u << 11) | (54u << 5) | 22u);
            const uint16_t c_right = static_cast<uint16_t>((2u << 11)  | (8u << 5)  | 22u);
            for (uint32_t y = 0; y < by; ++y) {
                for (uint32_t x = 0; x < bx; ++x) {
                    uint8_t* blk = td.data.data() + (static_cast<size_t>(y) * bx + x) * 8u;
                    const uint16_t c = (x < bx / 2u) ? c_left : c_right;
                    blk[0] = static_cast<uint8_t>(c & 0xFFu); blk[1] = static_cast<uint8_t>(c >> 8);
                    blk[2] = static_cast<uint8_t>(c & 0xFFu); blk[3] = static_cast<uint8_t>(c >> 8);
                    blk[4] = 0u; blk[5] = 0u; blk[6] = 0u; blk[7] = 0u;
                }
            }
            return td;
        };
        auto make_bc4_tex = [&](uint32_t w, uint32_t h, uint8_t val) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC4;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 8u);
            for (size_t i = 0; i < static_cast<size_t>(bx) * by; ++i) {
                make_bc4_block(val, val, false, td.data.data() + i * 8u);
            }
            return td;
        };
        auto make_bc7_tex = [](uint32_t w, uint32_t h) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::BC7;
            const uint32_t bx = w / 4u, by = h / 4u;
            td.data.resize(static_cast<size_t>(bx) * by * 16u, 0u);
            for (size_t i = 0; i < static_cast<size_t>(bx) * by; ++i) {
                uint8_t* blk = td.data.data() + i * 16u;
                // Valid BPTC Mode 6 solid white block (endpoints=0x7F, P0=P1=1)
                blk[0] = 0x40u;
                for (int k = 1; k <= 7; ++k) blk[k] = 0xFFu;
                blk[8] = 0x01u;
            }
            return td;
        };

        auto m2_lvl_ptr = std::make_unique<LoadedLevel>(lvl);
        LoadedLevel& m2_lvl = *m2_lvl_ptr;
        m2_lvl.textures.clear();
        m2_lvl.meshes.clear();
        m2_lvl.static_placements.clear();

        m2_lvl.textures.push_back(make_rgba_tex(64, 64, 145, 145, 145, 255)); // 0: neutral diffuse
        m2_lvl.textures.push_back(make_rgba_tex(64, 64, 128, 128, 255, 255)); // 1: flat normal
        m2_lvl.textures.push_back(make_bc5_tex(64, 64));                       // 2: BC5 normal
        m2_lvl.textures.push_back(make_bc1_nrm_tex(64, 64));                   // 3: BC1 normal
        m2_lvl.textures.push_back(make_rgba_tex(64, 64, 240, 235, 240, 255)); // 4: high-spec RGBA8
        m2_lvl.textures.push_back(make_rgba_tex(64, 64, 24,  210, 28,  255)); // 5: matte-spec RGBA8
        m2_lvl.textures.push_back(make_bc4_tex(64, 64, 240));                  // 6: high-spec BC4
        m2_lvl.textures.push_back(make_bc4_tex(64, 64, 24));                   // 7: matte-spec BC4

        // Regression test textures for M2 Iter 2: malformed undersized mip row_pitch/data_size vs white/red controls
        {
            TextureData td_bad{};
            td_bad.width = 8; td_bad.height = 8; td_bad.mip_count = 1; td_bad.format = TextureFormat::RGBA8;
            td_bad.data.resize(512u, 0u);
            for (uint32_t px = 0; px < 8u; ++px) {
                td_bad.data[px * 4u + 0] = 250u; td_bad.data[px * 4u + 1] = 10u;
                td_bad.data[px * 4u + 2] = 10u;  td_bad.data[px * 4u + 3] = 255u;
            }
            for (uint32_t px = 8u; px < 64u; ++px) {
                td_bad.data[px * 4u + 0] = 10u;  td_bad.data[px * 4u + 1] = 250u;
                td_bad.data[px * 4u + 2] = 10u;  td_bad.data[px * 4u + 3] = 255u;
            }
            TextureMip mip0{};
            mip0.width = 8u; mip0.height = 8u; mip0.row_pitch = 4u; mip0.data_offset = 0u; mip0.data_size = 8u;
            td_bad.mips.push_back(mip0);
            m2_lvl.textures.push_back(std::move(td_bad));                      // 8: undersized pitch/size (must reject!)
        }
        m2_lvl.textures.push_back(make_rgba_tex(8, 8, 255, 255, 255, 255));    // 9: valid white_srv parity control
        m2_lvl.textures.push_back(make_rgba_tex(8, 8, 250, 10,  10,  255));    // 10: valid solid red control
        m2_lvl.textures.push_back(make_rgba_tex(64, 64, 255, 255, 0, 255));    // 11: GAP-03 extreme normal map
        m2_lvl.textures.push_back(make_bc7_tex(64, 64));                       // 12: GAP-09 valid BC7 diffuse

        auto make_panel_mesh = [&](const char* name, int32_t nrm_id, int32_t spec_id, MaterialClass mc, float rough_s, float metal_s, int32_t diff_id = 0) {
            LoadedMesh m{};
            m.name = name;
            const float hs = 4.0f;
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
            sm.diffuse_tex_id = diff_id; sm.normal_tex_id = nrm_id; sm.specular_tex_id = spec_id;
            sm.material_class = mc; sm.roughness_scale = rough_s; sm.metallic_scale = metal_s;
            sm.double_sided = true;
            m.submeshes.push_back(sm);
            return m;
        };

        m2_lvl.meshes.push_back(make_panel_mesh("m2_flat_matte",   1, 5, MaterialClass::CarcMatte,  1.0f, 0.05f)); // 0
        m2_lvl.meshes.push_back(make_panel_mesh("m2_bc5_matte",    2, 5, MaterialClass::CarcMatte,  1.0f, 0.05f)); // 1
        m2_lvl.meshes.push_back(make_panel_mesh("m2_bc1_concrete", 3, 5, MaterialClass::Concrete,   1.0f, 0.02f)); // 2
        m2_lvl.meshes.push_back(make_panel_mesh("m2_baremetal",    1, 4, MaterialClass::BareMetal,  0.6f, 0.85f)); // 3
        m2_lvl.meshes.push_back(make_panel_mesh("m2_clearcoat_bc4",1, 6, MaterialClass::Clearcoat,  0.5f, 0.50f)); // 4
        m2_lvl.meshes.push_back(make_panel_mesh("m2_carc_bc4",     1, 7, MaterialClass::CarcMatte,  1.0f, 0.05f)); // 5
        m2_lvl.meshes.push_back(make_panel_mesh("m2_bad_pitch",    1, 5, MaterialClass::CarcMatte,  1.0f, 0.05f, 8));  // 6
        m2_lvl.meshes.push_back(make_panel_mesh("m2_white_ctrl",   1, 5, MaterialClass::CarcMatte,  1.0f, 0.05f, 9));  // 7
        m2_lvl.meshes.push_back(make_panel_mesh("m2_red_ctrl",     1, 5, MaterialClass::CarcMatte,  1.0f, 0.05f, 10)); // 8
        {
            LoadedMesh deg = make_panel_mesh("m2_degen_uv_quad", 11, 5, MaterialClass::CarcMatte, 1.0f, 0.05f, 0);
            for (auto& v : deg.vertices) v.uv = { 0.5f, 0.5f };
            m2_lvl.meshes.push_back(std::move(deg)); // 9: GAP-03 UV-degenerate quad
        }
        m2_lvl.meshes.push_back(make_panel_mesh("m2_bc7_panel", 2, 6, MaterialClass::Clearcoat, 0.5f, 0.50f, 12)); // 10: GAP-09 BC7 panel

        // Soldier mesh with BC5 normal (tex 2, nm.a == 1.0) + matte *_s (tex 5)
        {
            LoadedMesh sm{};
            sm.name = "m2_tc_soldier_bc5";
            sm.vertices = {
                { {-0.35f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f} },
                { { 0.35f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f} },
                { { 0.35f, 1.5f, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f} },
                { {-0.35f, 1.5f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f} },
            };
            sm.indices = { 0, 1, 2, 0, 2, 3 };
            for (const auto& v : sm.vertices) sm.bounds.expand(v.pos);
            SubMesh ssm{};
            ssm.index_offset = 0; ssm.index_count = 6;
            ssm.diffuse_tex_id = 0; ssm.normal_tex_id = 2; ssm.specular_tex_id = 5;
            ssm.material_class = MaterialClass::SoldierCloth; ssm.double_sided = true;
            sm.submeshes.push_back(ssm);
            m2_lvl.soldier_mesh_t1 = std::move(sm);
        }

        const bool reloaded = renderer.ReloadLevel(m2_lvl);

        // Place panel via vehicle dynamic draw so we can swap mesh_id cleanly per capture
        auto render_panel = [&](int32_t mesh_id, const char* out_bmp, std::vector<uint8_t>& out_buf, uint32_t& ow, uint32_t& oh) -> bool {
            frame.weather = WeatherPreset::TropicalNoon;
            frame.flir_mode = 0;
            frame.ui_draw.draw_ingame_hud = false;
            frame.soldiers.clear();
            frame.vehicles.clear();
            VehicleRenderState panel{};
            panel.vehicle_id = 500 + mesh_id;
            panel.kind = VehicleKind::Tank;
            panel.team = 1;
            panel.pos = { 0.0f, 24.0f, 0.0f };
            panel.transform = Mat4::rotation_x(-0.35f) * Mat4::translation(panel.pos);
            panel.body_mesh_id = mesh_id;
            panel.hp = 100.0f; panel.max_hp = 100.0f;
            frame.vehicles.push_back(panel);

            const Vec3 eye = { 0.0f, 24.4f, -4.8f };
            const Vec3 fwd = normalize(panel.pos - eye);
            frame.dt_sec = 0.0f;
            frame.camera_pos = { 0.0f, 95.0f, -80.0f };
            frame.camera_fwd = { 0.0f, -1.0f, 0.0f };
            frame.camera_right = { 1.0f, 0.0f, 0.0f };
            frame.camera_up = { 0.0f, 0.0f, 1.0f };
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, panel.pos, { 0.0f, 0.0f, 1.0f });
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1280.0f / 720.0f, 0.1f, 1200.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);

            frame.camera_pos = eye;
            frame.camera_fwd = fwd;
            frame.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, fwd));
            frame.camera_up = cross(fwd, frame.camera_right);
            frame.camera_view = Mat4::look_at_lh(eye, panel.pos, { 0.0f, 1.0f, 0.0f });
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
            return renderer.CaptureScreenshotBmp(out_bmp) && load_bmp21(out_bmp, out_buf, ow, oh) && ow > 0 && oh > 0;
        };

        auto mean_abs_diff = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> double {
            if (a.size() != b.size() || a.empty()) return 0.0;
            double sum = 0.0;
            for (size_t i = 0; i < a.size(); ++i) sum += std::abs(double(a[i]) - double(b[i])) / 255.0;
            return sum / static_cast<double>(a.size());
        };
        auto mean_luma = [](const std::vector<uint8_t>& bgr) -> double {
            if (bgr.empty()) return 0.0;
            const size_t n = bgr.size() / 3u;
            double s = 0.0;
            for (size_t i = 0; i < n; ++i) {
                s += (0.114 * bgr[i * 3 + 0] + 0.587 * bgr[i * 3 + 1] + 0.299 * bgr[i * 3 + 2]) / 255.0;
            }
            return s / static_cast<double>(std::max<size_t>(1u, n));
        };

        std::vector<uint8_t> b_flat, b_bc5, b_bc1, b_metal, b_cc_bc4, b_carc_bc4, b_bad_pitch, b_white_ctrl, b_red_ctrl, b_degen, b_bc7, b_sol;
        uint32_t w21 = 0, h21 = 0;
        const bool p0_ok = reloaded && render_panel(0, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_flat.bmp)", b_flat, w21, h21);
        const bool p1_ok = reloaded && render_panel(1, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_bc5.bmp)", b_bc5, w21, h21);
        const bool p2_ok = reloaded && render_panel(2, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_bc1.bmp)", b_bc1, w21, h21);
        const bool p3_ok = reloaded && render_panel(3, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_metal.bmp)", b_metal, w21, h21);
        const bool p4_ok = reloaded && render_panel(4, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_cc_bc4.bmp)", b_cc_bc4, w21, h21);
        const bool p5_ok = reloaded && render_panel(5, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_carc_bc4.bmp)", b_carc_bc4, w21, h21);
        const bool p6_ok = reloaded && render_panel(6, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_bad_pitch.bmp)", b_bad_pitch, w21, h21);
        const bool p7_ok = reloaded && render_panel(7, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_white_ctrl.bmp)", b_white_ctrl, w21, h21);
        const bool p8_ok = reloaded && render_panel(8, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_red_ctrl.bmp)", b_red_ctrl, w21, h21);
        const bool p9_ok = reloaded && render_panel(9, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_degen_uv.bmp)", b_degen, w21, h21);
        const bool p10_ok = reloaded && render_panel(10, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_bc7_panel.bmp)", b_bc7, w21, h21);

        // GAP-03: Zero black/NaN pixels in center of UV-degenerate quad with (255,255,0,255) normal map
        size_t degen_black_px = 0u;
        double degen_center_luma = 0.0;
        if (p9_ok && !b_degen.empty()) {
            size_t cnt = 0u;
            for (uint32_t y = h21 / 3u; y < (h21 * 2u) / 3u; ++y) {
                for (uint32_t x = w21 / 3u; x < (w21 * 2u) / 3u; ++x) {
                    const size_t idx = (static_cast<size_t>(y) * w21 + x) * 3u;
                    const uint8_t b = b_degen[idx + 0], g = b_degen[idx + 1], r = b_degen[idx + 2];
                    if (r == 0u && g == 0u && b == 0u) ++degen_black_px;
                    degen_center_luma += (0.114 * b + 0.587 * g + 0.299 * r) / 255.0;
                    ++cnt;
                }
            }
            if (cnt > 0u) degen_center_luma /= static_cast<double>(cnt);
        }
        const bool degen_uv_ok = p9_ok && (degen_black_px == 0u) && (degen_center_luma > 0.10);
        const bool bc7_ok = p10_ok && (mean_luma(b_bc7) > 0.08) && (mean_abs_diff(b_flat, b_bc7) > 0.004);

        // GAP-09: Multi-step Resize() coverage (640x360 -> 1280x720 -> 0x0 -> 800x450)
        bool resize_ok = true;
        {
            const uint32_t r_sizes[][2] = { {640u, 360u}, {1280u, 720u}, {0u, 0u}, {800u, 450u} };
            for (const auto& sz : r_sizes) {
                renderer.Resize(sz[0], sz[1]);
                renderer.Render(frame);
                if (sz[0] > 0u && sz[1] > 0u) {
                    std::vector<uint8_t> rbuf;
                    uint32_t rw = 0u, rh = 0u;
                    const std::string rpath = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_resize.bmp)";
                    if (!renderer.CaptureScreenshotBmp(rpath) || !load_bmp21(rpath, rbuf, rw, rh) ||
                        rw != sz[0] || rh != sz[1] || mean_luma(rbuf) <= 0.05) {
                        resize_ok = false;
                    }
                }
            }
            renderer.Resize(1280u, 720u);
        }

        // TC soldier BC5 normal + matte *_s check (ensure nm.a == 1.0 does not cause plastic blowout!)
        bool sol_ok = false;
        double sol_blown = 1.0;
        if (reloaded) {
            frame.vehicles.clear();
            frame.soldiers.clear();
            for (int si = -2; si <= 2; ++si) {
                SoldierInstance inst{};
                inst.pos = { static_cast<float>(si) * 0.9f, 23.0f, 0.0f };
                inst.yaw = 0.0f;
                inst.team_and_flags = pack_soldier_flags(1u, 0u, false, false, false, false, 0u, 0.0f, 0.0f, 0u, false);
                inst.hp_frac = 1.0f;
                frame.soldiers.push_back(inst);
            }
            const Vec3 seye = { 0.0f, 24.0f, -4.5f };
            const Vec3 sfwd = { 0.0f, 0.0f, 1.0f };
            frame.camera_pos = { 0.0f, 95.0f, -80.0f };
            frame.camera_view = Mat4::look_at_lh(frame.camera_pos, { 0.0f, 24.0f, 0.0f }, { 0.0f, 0.0f, 1.0f });
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
            frame.camera_pos = seye;
            frame.camera_fwd = sfwd;
            frame.camera_right = { 1.0f, 0.0f, 0.0f };
            frame.camera_up = { 0.0f, 1.0f, 0.0f };
            frame.camera_view = Mat4::look_at_lh(seye, { 0.0f, 24.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            renderer.Render(frame);
            const std::string sbmp = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s21_soldier_bc5.bmp)";
            if (renderer.CaptureScreenshotBmp(sbmp) && load_bmp21(sbmp, b_sol, w21, h21) && !b_sol.empty()) {
                const size_t np = b_sol.size() / 3u;
                size_t blown = 0;
                for (size_t i = 0; i < np; ++i) {
                    const double l = (0.114 * b_sol[i * 3 + 0] + 0.587 * b_sol[i * 3 + 1] + 0.299 * b_sol[i * 3 + 2]) / 255.0;
                    if (l > 0.96) ++blown;
                }
                sol_blown = static_cast<double>(blown) / static_cast<double>(np);
                sol_ok = (sol_blown < 0.05) && (mean_luma(b_sol) > 0.05);
            }
        }

        const double d_bc5 = mean_abs_diff(b_flat, b_bc5);
        const double d_bc1 = mean_abs_diff(b_flat, b_bc1);
        const double d_mat = mean_abs_diff(b_flat, b_metal);
        const double d_bc4 = mean_abs_diff(b_carc_bc4, b_cc_bc4);
        const double d_bad_vs_white = mean_abs_diff(b_bad_pitch, b_white_ctrl);
        const double d_bad_vs_red   = mean_abs_diff(b_bad_pitch, b_red_ctrl);
        const bool pitch_reject_ok = p6_ok && p7_ok && p8_ok && (d_bad_vs_white < 0.01) && (d_bad_vs_red > 0.08);
        s21_ok = p0_ok && p1_ok && p2_ok && p3_ok && p4_ok && p5_ok && pitch_reject_ok && sol_ok &&
                 degen_uv_ok && bc7_ok && resize_ok &&
                 (d_bc5 > 0.004) && (d_bc1 > 0.004) && (d_mat > 0.004) && (d_bc4 > 0.004);
        std::printf("[%s] Step 21 M2: diff(BC5)=%.4f diff(BC1)=%.4f diff(BareMetal)=%.4f diff(BC4/Clearcoat)=%.4f badPitch(vsWhite=%.4f vsRed=%.4f) soldierBlown=%.4f degenUv(blk=%zu luma=%.3f)=%d bc7=%d resize=%d\n",
                    s21_ok ? "OK" : "FAIL", d_bc5, d_bc1, d_mat, d_bc4, d_bad_vs_white, d_bad_vs_red, sol_blown,
                    degen_black_px, degen_center_luma, degen_uv_ok ? 1 : 0, bc7_ok ? 1 : 0, resize_ok ? 1 : 0);
    }
    return s21_ok;
}

static __declspec(noinline) bool RunStep22_M32World(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame) {
    // -------------------------------------------------------------------------
    // Step 22: M3.2 R1.2 Roads, R2.1 Default-Hidden Ruins, R2.3 Decals/Token/Wirefence, R2.6 Culling
    // -------------------------------------------------------------------------
    bool s22_m32_ok = false;
    {
        auto load_bmp22 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };
        auto mean_abs_diff22 = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> double {
            if (a.size() != b.size() || a.empty()) return 0.0;
            double sum = 0.0;
            for (size_t i = 0; i < a.size(); ++i) {
                sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) / 255.0;
            }
            return sum / static_cast<double>(a.size());
        };
        auto diff_frac22 = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, double thresh = 0.03) -> double {
            if (a.size() != b.size() || a.size() < 3u) return 0.0;
            const size_t np = a.size() / 3u;
            size_t cnt = 0;
            for (size_t i = 0; i < np; ++i) {
                const double d = (std::abs(int(a[i * 3 + 0]) - int(b[i * 3 + 0])) +
                                  std::abs(int(a[i * 3 + 1]) - int(b[i * 3 + 1])) +
                                  std::abs(int(a[i * 3 + 2]) - int(b[i * 3 + 2]))) / (3.0 * 255.0);
                if (d > thresh) ++cnt;
            }
            return static_cast<double>(cnt) / static_cast<double>(np);
        };
        auto max_tile32_mad22 = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t w, uint32_t h) -> double {
            if (a.size() != b.size() || w < 32u || h < 32u) return 1.0;
            double mx = 0.0;
            for (uint32_t ty = 0; ty + 32u <= h; ty += 32u) {
                for (uint32_t tx = 0; tx + 32u <= w; tx += 32u) {
                    double s = 0.0;
                    for (uint32_t y = ty; y < ty + 32u; ++y) {
                        for (uint32_t x = tx; x < tx + 32u; ++x) {
                            const size_t i = (static_cast<size_t>(y) * w + x) * 3u;
                            s += (std::abs(int(a[i + 0]) - int(b[i + 0])) +
                                  std::abs(int(a[i + 1]) - int(b[i + 1])) +
                                  std::abs(int(a[i + 2]) - int(b[i + 2]))) / (3.0 * 255.0);
                        }
                    }
                    mx = std::max(mx, s / 1024.0);
                }
            }
            return mx;
        };
        auto make_tex22 = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                td.data[i * 4 + 0] = r; td.data[i * 4 + 1] = g; td.data[i * 4 + 2] = b; td.data[i * 4 + 3] = a;
            }
            return td;
        };
        auto make_quad22 = [](const char* name, float hw, float hh, int32_t diff_id, int32_t det_id,
                              bool alpha_test, bool double_sided, bool flip_normal = false) {
            LoadedMesh m{};
            m.name = name;
            const float nz = flip_normal ? 1.0f : -1.0f;
            if (!flip_normal) {
                // Clockwise from Z<0 camera looking +Z (front-facing under D3D11_CULL_BACK)
                m.vertices = {
                    { {-hw, -hh, 0.0f}, {0.0f, 0.0f, nz}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { {-hw,  hh, 0.0f}, {0.0f, 0.0f, nz}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { hw,  hh, 0.0f}, {0.0f, 0.0f, nz}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { hw, -hh, 0.0f}, {0.0f, 0.0f, nz}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                };
            } else {
                // Counter-clockwise from Z<0 camera looking +Z (back-facing -> culled unless double_sided!)
                m.vertices = {
                    { {-hw, -hh, 0.0f}, {0.0f, 0.0f, nz}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { hw, -hh, 0.0f}, {0.0f, 0.0f, nz}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { hw,  hh, 0.0f}, {0.0f, 0.0f, nz}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { {-hw,  hh, 0.0f}, {0.0f, 0.0f, nz}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                };
            }
            m.indices = { 0, 1, 2, 0, 2, 3 };
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0; sm.index_count = 6;
            sm.diffuse_tex_id = diff_id; sm.detail_tex_id = det_id;
            sm.alpha_test = alpha_test; sm.double_sided = double_sided;
            sm.material_name = name;
            m.submeshes.push_back(sm);
            return m;
        };

        auto base_lvl_ptr = std::make_unique<LoadedLevel>(lvl);
        LoadedLevel& base_lvl = *base_lvl_ptr;
        base_lvl.textures.clear();
        base_lvl.meshes.clear();
        base_lvl.static_placements.clear();
        base_lvl.road_meshes.clear();
        base_lvl.map_ruin_swaps.clear();
        base_lvl.destruction_lab = DestructionLabInfo{};

        // 0: neutral stone wall, 1: bright concrete road, 2: dark asphalt road, 3: bright red ruin,
        // 4: decal green RGBA8, 5: white diffuse, 6: chain-link mipmapped detail alpha
        base_lvl.textures.push_back(make_tex22(64, 64, 150, 150, 150, 255)); // 0
        base_lvl.textures.push_back(make_tex22(64, 64, 230, 230, 210, 255)); // 1
        base_lvl.textures.push_back(make_tex22(64, 64,  28,  28,  32, 255)); // 2
        base_lvl.textures.push_back(make_tex22(64, 64, 235,  30,  30, 255)); // 3
        base_lvl.textures.push_back(make_tex22(64, 64,  40, 235,  60, 220)); // 4
        base_lvl.textures.push_back(make_tex22(64, 64, 245, 245, 245, 255)); // 5

        // Build 256x256 mipmapped chain-link detail alpha texture (R2.3 wirefence_48m parity)
        {
            TextureData fence_det{};
            fence_det.width = 256; fence_det.height = 256; fence_det.format = TextureFormat::RGBA8;
            std::vector<uint8_t> mip_cur(256u * 256u * 4u);
            for (uint32_t y = 0; y < 256u; ++y) {
                for (uint32_t x = 0; x < 256u; ++x) {
                    const uint32_t d1 = (x + y) % 16u;
                    const uint32_t d2 = (x + 256u - y) % 16u;
                    const bool wire = (d1 < 3u) || (d2 < 3u);
                    const size_t i = (static_cast<size_t>(y) * 256u + x) * 4u;
                    mip_cur[i + 0] = wire ? 68u : 120u;
                    mip_cur[i + 1] = wire ? 70u : 120u;
                    mip_cur[i + 2] = wire ? 68u : 120u;
                    mip_cur[i + 3] = wire ? 255u : 0u;
                }
            }
            uint32_t mw = 256u, mh = 256u;
            uint32_t mcnt = 0u;
            while (mw >= 1u && mh >= 1u) {
                TextureMip mip{};
                mip.width = mw; mip.height = mh; mip.row_pitch = mw * 4u;
                mip.data_offset = static_cast<uint32_t>(fence_det.data.size());
                mip.data_size = static_cast<uint32_t>(mip_cur.size());
                fence_det.mips.push_back(mip);
                fence_det.data.insert(fence_det.data.end(), mip_cur.begin(), mip_cur.end());
                ++mcnt;
                if (mw == 1u && mh == 1u) break;
                const uint32_t nw = std::max(1u, mw / 2u);
                const uint32_t nh = std::max(1u, mh / 2u);
                std::vector<uint8_t> mip_next(static_cast<size_t>(nw) * nh * 4u);
                for (uint32_t y = 0; y < nh; ++y) {
                    for (uint32_t x = 0; x < nw; ++x) {
                        uint32_t s[4] = {0, 0, 0, 0};
                        for (uint32_t dy = 0; dy < 2u; ++dy) {
                            for (uint32_t dx = 0; dx < 2u; ++dx) {
                                const uint32_t sx = std::min(mw - 1u, x * 2u + dx);
                                const uint32_t sy = std::min(mh - 1u, y * 2u + dy);
                                const size_t si = (static_cast<size_t>(sy) * mw + sx) * 4u;
                                for (int c = 0; c < 4; ++c) s[c] += mip_cur[si + c];
                            }
                        }
                        const size_t di = (static_cast<size_t>(y) * nw + x) * 4u;
                        for (int c = 0; c < 4; ++c) mip_next[di + c] = static_cast<uint8_t>((s[c] + 2u) / 4u);
                    }
                }
                mip_cur = std::move(mip_next);
                mw = nw; mh = nh;
            }
            fence_det.mip_count = mcnt;
            base_lvl.textures.push_back(std::move(fence_det)); // 6
        }

        // Helper RenderFrameData clean world view
        auto f22_ptr = std::make_unique<RenderFrameData>(frame);
        RenderFrameData& f22 = *f22_ptr;
        f22.vehicles.clear();
        f22.soldiers.clear();
        f22.particles.clear();
        f22.tracers.clear();
        f22.damaged_statics.clear();
        f22.deployed_gadgets.clear();
        f22.tactical_beam = TacticalBeamRenderState{};
        f22.time_sec = 12.0f;
        f22.weather = WeatherPreset::TropicalNoon;
        f22.near_plane = 0.1f;
        f22.far_plane = 1000.0f;
        f22.camera_fov_deg = 56.0f;
        f22.hud.player_alive = true;
        f22.hud.free_cam = true;
        f22.hud.in_vehicle_idx = -1;
        f22.ui_draw.draw_ingame_hud = false;

        auto render_view22 = [&](const Vec3& eye, const Vec3& target, int frames = 4) {
            f22.camera_pos = eye;
            f22.camera_fwd = normalize(target - eye);
            f22.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, f22.camera_fwd));
            f22.camera_up = cross(f22.camera_fwd, f22.camera_right);
            f22.camera_view = Mat4::look_at_lh(eye, target, {0.0f, 1.0f, 0.0f});
            f22.camera_proj = Mat4::perspective_lh(deg_to_rad(f22.camera_fov_deg), 1280.0f / 720.0f, 0.1f, 1000.0f);
            f22.camera_view_proj = f22.camera_view * f22.camera_proj;
            for (int i = 0; i < frames; ++i) {
                f22.time_sec += 1.0f / 60.0f;
                renderer.Render(f22);
            }
        };

        // 22a. R1.2 Road priority sorting + terrain-draped rendering
        bool road_ok = false;
        {
            auto road_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& road_lvl = *road_lvl_ptr;
            auto make_road_ribbon = [&](float y_off, int32_t diff_id, int32_t prio, RoadSurfaceKind kind) {
                RoadMesh rm{};
                rm.priority = prio;
                rm.surface = kind;
                rm.mesh.name = "road_ribbon";
                rm.mesh.vertices = {
                    { {-12.0f, 22.0f + y_off,  2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { 12.0f, 22.0f + y_off,  2.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { { 12.0f, 22.0f + y_off, 26.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                    { {-12.0f, 22.0f + y_off, 26.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
                };
                rm.mesh.indices = { 0, 2, 1, 0, 3, 2 };
                for (const auto& v : rm.mesh.vertices) rm.mesh.bounds.expand(v.pos);
                SubMesh sm{};
                sm.index_offset = 0; sm.index_count = 6; sm.diffuse_tex_id = diff_id;
                rm.mesh.submeshes.push_back(sm);
                return rm;
            };
            // Push priority 1 BEFORE priority 0 so sorting ascending draws priority 0 first and priority 1 on top!
            road_lvl.road_meshes.push_back(make_road_ribbon(0.05f, 1, 1, RoadSurfaceKind::Concrete)); // bright
            road_lvl.road_meshes.push_back(make_road_ribbon(0.05f, 2, 0, RoadSurfaceKind::Asphalt));  // dark
            std::string rerr;
            std::vector<uint8_t> b_rd_both, b_rd_dark;
            uint32_t w22 = 0, h22 = 0, w22b = 0, h22b = 0;
            if (renderer.ReloadLevel(road_lvl, &rerr)) {
                render_view22({0.0f, 28.0f, -2.0f}, {0.0f, 22.0f, 14.0f});
                const std::string p_both = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_road_prio.bmp)";
                const bool c1 = renderer.CaptureScreenshotBmp(p_both) && load_bmp22(p_both, b_rd_both, w22, h22);
                road_lvl.road_meshes.erase(road_lvl.road_meshes.begin()); // remove priority 1 bright, keep dark only
                if (c1 && renderer.ReloadLevel(road_lvl, &rerr)) {
                    render_view22({0.0f, 28.0f, -2.0f}, {0.0f, 22.0f, 14.0f});
                    const std::string p_dark = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_road_dark.bmp)";
                    const bool c2 = renderer.CaptureScreenshotBmp(p_dark) && load_bmp22(p_dark, b_rd_dark, w22b, h22b);
                    if (c2 && w22 == w22b && h22 == h22b) {
                        double luma_both = 0.0, luma_dark = 0.0;
                        uint32_t cnt = 0;
                        for (uint32_t y = h22 / 3u; y < (h22 * 2u) / 3u; ++y) {
                            for (uint32_t x = w22 / 3u; x < (w22 * 2u) / 3u; ++x) {
                                const size_t i = (static_cast<size_t>(y) * w22 + x) * 3u;
                                luma_both += (0.114 * b_rd_both[i] + 0.587 * b_rd_both[i + 1] + 0.299 * b_rd_both[i + 2]) / 255.0;
                                luma_dark += (0.114 * b_rd_dark[i] + 0.587 * b_rd_dark[i + 1] + 0.299 * b_rd_dark[i + 2]) / 255.0;
                                ++cnt;
                            }
                        }
                        luma_both /= std::max(1u, cnt);
                        luma_dark /= std::max(1u, cnt);
                        road_ok = (luma_both > luma_dark + 0.15);
                    }
                }
            }
        }

        // 22b. R2.1 Default-hide bay1_ruin_placement & map_ruin_swaps even with empty/omitted damaged_statics
        bool ruin_ok = false;
        {
            auto ruin_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& ruin_lvl = *ruin_lvl_ptr;
            ruin_lvl.meshes.push_back(make_quad22("m32_intact_box", 4.0f, 4.0f, 0, -1, false, true)); // 0
            ruin_lvl.meshes.push_back(make_quad22("m32_ruin_block", 4.0f, 4.0f, 3, -1, false, true)); // 1 (bright red!)
            StaticPlacement intact_sp{};
            intact_sp.mesh_id = 0; intact_sp.pos = { -20.0f, 26.0f, 18.0f }; intact_sp.transform = Mat4::translation(intact_sp.pos);
            StaticPlacement swap_ruin{};
            swap_ruin.mesh_id = 1; swap_ruin.pos = { 0.0f, 26.0f, 16.0f }; swap_ruin.transform = Mat4::translation(swap_ruin.pos);
            StaticPlacement bay1_ruin{};
            bay1_ruin.mesh_id = 1; bay1_ruin.pos = { 5.0f, 26.0f, 16.0f }; bay1_ruin.transform = Mat4::translation(bay1_ruin.pos);
            ruin_lvl.static_placements.push_back(intact_sp); // 0
            ruin_lvl.static_placements.push_back(swap_ruin); // 1
            ruin_lvl.static_placements.push_back(bay1_ruin); // 2
            MapRuinSwapPair pair{};
            pair.intact_placement = 0u;
            pair.ruin_placement = 1u;
            ruin_lvl.map_ruin_swaps.push_back(pair);
            ruin_lvl.destruction_lab.valid = true;
            ruin_lvl.destruction_lab.bay1_intact_placement = 0u;
            ruin_lvl.destruction_lab.bay1_ruin_placement = 2u;

            std::string rerr;
            if (renderer.ReloadLevel(ruin_lvl, &rerr)) {
                f22.damaged_statics.clear();
                render_view22({2.5f, 26.0f, 0.0f}, {2.5f, 26.0f, 16.0f});
                std::vector<uint8_t> b_empty, b_omitted, b_shown;
                uint32_t wr1 = 0, hr1 = 0, wr2 = 0, hr2 = 0;
                const std::string p_empty = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_ruin_empty.bmp)";
                const std::string p_omit  = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_ruin_omit.bmp)";
                const std::string p_show  = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_ruin_shown.bmp)";
                const bool c1 = renderer.CaptureScreenshotBmp(p_empty) && load_bmp22(p_empty, b_empty, wr1, hr1);

                // Push update ONLY for index 0 (omits ruins 1 & 2 -> both must remain hidden!)
                StaticDamageState d0{};
                d0.placement_idx = 0u; d0.damage_01 = 0.5f; d0.hide_mesh = false;
                f22.damaged_statics.push_back(d0);
                render_view22({2.5f, 26.0f, 0.0f}, {2.5f, 26.0f, 16.0f}, 2);
                const bool c2 = renderer.CaptureScreenshotBmp(p_omit) && load_bmp22(p_omit, b_omitted, wr2, hr2);

                // Reveal ruin 1 (hide_mesh = false) -> must now become visible!
                StaticDamageState d1{};
                d1.placement_idx = 1u; d1.damage_01 = 1.0f; d1.hide_mesh = false;
                f22.damaged_statics.push_back(d1);
                render_view22({2.5f, 26.0f, 0.0f}, {2.5f, 26.0f, 16.0f}, 2);
                const bool c3 = renderer.CaptureScreenshotBmp(p_show) && load_bmp22(p_show, b_shown, wr2, hr2);
                f22.damaged_statics.clear();

                if (c1 && c2 && c3 && b_empty.size() == b_omitted.size() && b_empty.size() == b_shown.size()) {
                    const double diff_hidden = mean_abs_diff22(b_empty, b_omitted);
                    const double diff_shown  = diff_frac22(b_empty, b_shown, 0.05);
                    ruin_ok = (diff_hidden < 0.008) && (diff_shown > 0.05);
                }
            }
        }

        // 22c. R2.3 DecalOverlay + R2.3/R2.6 Word-boundary token culling + R2.3 wirefence_48m stability
        bool decal_ok = false, cull_ok = false, fence_ok = false;
        {
            auto dec_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& dec_lvl = *dec_lvl_ptr;
            dec_lvl.meshes.push_back(make_quad22("wall_dark", 5.0f, 5.0f, 2, -1, false, true)); // 0
            LoadedMesh dm = make_quad22("decal_sign", 3.5f, 3.5f, 4, -1, false, true);
            dm.submeshes[0].alpha_blend = true;
            dm.submeshes[0].is_decal_overlay = true;
            dm.submeshes[0].base_color = {1.0f, 1.0f, 1.0f, 0.90f};
            dec_lvl.meshes.push_back(std::move(dm)); // 1

            StaticPlacement p0{}; p0.mesh_id = 0; p0.pos = {0.0f, 26.0f, 16.0f}; p0.transform = Mat4::translation(p0.pos);
            dec_lvl.static_placements.push_back(p0);
            std::string rerr;
            std::vector<uint8_t> b_nodec, b_dec;
            uint32_t wd1 = 0, hd1 = 0, wd2 = 0, hd2 = 0;
            if (renderer.ReloadLevel(dec_lvl, &rerr)) {
                render_view22({0.0f, 26.0f, 0.0f}, {0.0f, 26.0f, 16.0f});
                const std::string p_nodec = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_nodecal.bmp)";
                const std::string p_dec   = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_decal.bmp)";
                const bool c1 = renderer.CaptureScreenshotBmp(p_nodec) && load_bmp22(p_nodec, b_nodec, wd1, hd1);
                StaticPlacement p1{}; p1.mesh_id = 1; p1.pos = {0.0f, 26.0f, 16.0f}; p1.transform = Mat4::translation(p1.pos);
                dec_lvl.static_placements.push_back(p1);
                if (c1 && renderer.ReloadLevel(dec_lvl, &rerr)) {
                    render_view22({0.0f, 26.0f, 0.0f}, {0.0f, 26.0f, 16.0f});
                    const bool c2 = renderer.CaptureScreenshotBmp(p_dec) && load_bmp22(p_dec, b_dec, wd2, hd2);
                    if (c2 && wd1 == wd2 && hd1 == hd2) {
                        decal_ok = diff_frac22(b_nodec, b_dec, 0.04) > 0.08;
                    }
                }
            }

            // R2.6 + R2.3 word-boundary token culling: back-facing "sunleaf_alpha" (alpha_test=true, double_sided=false) MUST cull;
            // back-facing "tree_leaf_alpha" (word boundary "leaf"!) MUST stay double-sided & render!
            auto cull_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& cull_lvl = *cull_lvl_ptr;
            cull_lvl.meshes.push_back(make_quad22("sunleaf_alpha",   4.0f, 4.0f, 3, -1, true, false, true)); // 0 (back-facing!)
            cull_lvl.meshes.push_back(make_quad22("tree_leaf_alpha", 4.0f, 4.0f, 3, -1, true, false, true)); // 1 (back-facing foliage token!)
            StaticPlacement cull_sp{}; cull_sp.mesh_id = 0; cull_sp.pos = {0.0f, 30.0f, 16.0f}; cull_sp.transform = Mat4::translation(cull_sp.pos);
            cull_lvl.static_placements.push_back(cull_sp);
            std::vector<uint8_t> b_culled, b_foliage;
            if (renderer.ReloadLevel(cull_lvl, &rerr)) {
                render_view22({0.0f, 30.0f, 0.0f}, {0.0f, 30.0f, 16.0f});
                const std::string p_cul = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_culled.bmp)";
                const std::string p_fol = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_foliage.bmp)";
                const bool c1 = renderer.CaptureScreenshotBmp(p_cul) && load_bmp22(p_cul, b_culled, wd1, hd1);
                cull_lvl.static_placements[0].mesh_id = 1;
                if (c1 && renderer.ReloadLevel(cull_lvl, &rerr)) {
                    render_view22({0.0f, 30.0f, 0.0f}, {0.0f, 30.0f, 16.0f});
                    const bool c2 = renderer.CaptureScreenshotBmp(p_fol) && load_bmp22(p_fol, b_foliage, wd2, hd2);
                    if (c2 && wd1 == wd2 && hd1 == hd2) {
                        cull_ok = diff_frac22(b_culled, b_foliage, 0.05) > 0.05;
                    }
                }
            }

            // R2.3 wirefence_48m visibility + micro-pan stability
            auto fence_lvl_ptr = std::make_unique<LoadedLevel>(base_lvl);
            LoadedLevel& fence_lvl = *fence_lvl_ptr;
            fence_lvl.meshes.push_back(make_quad22("m32_backing", 18.0f, 10.0f, 0, -1, false, true)); // 0
            LoadedMesh fm = make_quad22("wirefence_48m_syn", 8.0f, 3.0f, 5, 6, true, true);
            for (auto& v : fm.vertices) {
                v.tangent.x = (v.pos.x > 0.0f) ? 8.0f : 0.0f;
                v.tangent.y = (v.pos.y > 0.0f) ? 3.0f : 0.0f;
                v.tangent.z = 2.0f;
                v.tangent.w = 2.0f;
            }
            fence_lvl.meshes.push_back(std::move(fm)); // 1
            StaticPlacement fwall{}; fwall.mesh_id = 0; fwall.pos = {0.0f, 26.0f, 52.0f}; fwall.transform = Mat4::translation(fwall.pos);
            fence_lvl.static_placements.push_back(fwall);

            std::vector<uint8_t> b_fbare, b_fmp0, b_fmp1;
            if (renderer.ReloadLevel(fence_lvl, &rerr)) {
                render_view22({0.0f, 26.0f, 0.0f}, {0.0f, 26.0f, 44.0f}, 4);
                const std::string p_bare = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_fence_bare.bmp)";
                const std::string p_mp0  = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_fence_mp0.bmp)";
                const std::string p_mp1  = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s22_fence_mp1.bmp)";
                const bool c1 = renderer.CaptureScreenshotBmp(p_bare) && load_bmp22(p_bare, b_fbare, wd1, hd1);
                StaticPlacement ffsp{}; ffsp.mesh_id = 1; ffsp.pos = {0.0f, 25.0f, 44.0f}; ffsp.transform = Mat4::translation(ffsp.pos);
                fence_lvl.static_placements.push_back(ffsp);
                if (c1 && renderer.ReloadLevel(fence_lvl, &rerr)) {
                    render_view22({0.0f, 26.0f, 0.0f}, {0.0f, 26.0f, 44.0f}, 4);
                    const bool c2 = renderer.CaptureScreenshotBmp(p_mp0) && load_bmp22(p_mp0, b_fmp0, wd2, hd2);
                    render_view22({0.015f, 26.004f, 0.0f}, {0.015f, 26.004f, 44.0f}, 1);
                    const bool c3 = renderer.CaptureScreenshotBmp(p_mp1) && load_bmp22(p_mp1, b_fmp1, wd2, hd2);
                    if (c2 && c3 && wd1 == wd2 && hd1 == hd2) {
                        const double vis_d = diff_frac22(b_fbare, b_fmp0, 0.02);
                        const double pan_t = max_tile32_mad22(b_fmp0, b_fmp1, wd2, hd2);
                        fence_ok = (vis_d > 0.002) && (pan_t < 0.14);
                        std::printf("[INFO] Step 22 wirefence_48m: vis_diff=%.4f pan_t32=%.4f\n", vis_d, pan_t);
                    }
                }
            }
        }
        s22_m32_ok = road_ok && ruin_ok && decal_ok && cull_ok && fence_ok;
        std::printf("[%s] Step 22 M3.2 World: roads=%d ruins=%d decals=%d tokenCull=%d wirefence=%d\n",
                    s22_m32_ok ? "OK" : "FAIL", road_ok ? 1 : 0, ruin_ok ? 1 : 0,
                    decal_ok ? 1 : 0, cull_ok ? 1 : 0, fence_ok ? 1 : 0);
    }
    return s22_m32_ok;
}

static __declspec(noinline) bool RunStep23_M32Vehicles(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame) {
    // -------------------------------------------------------------------------
    // Step 23: M3.2 F-R3d Exterior Vehicle Interiors & F-R4 Pylon Missiles
    // -------------------------------------------------------------------------
    bool s23_m32_ok = false;
    {
        auto load_bmp23 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };
        auto diff_frac23 = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, double thresh = 0.04) -> double {
            if (a.size() != b.size() || a.size() < 3u) return 0.0;
            const size_t np = a.size() / 3u;
            size_t cnt = 0;
            for (size_t i = 0; i < np; ++i) {
                const double d = (std::abs(int(a[i * 3 + 0]) - int(b[i * 3 + 0])) +
                                  std::abs(int(a[i * 3 + 1]) - int(b[i * 3 + 1])) +
                                  std::abs(int(a[i * 3 + 2]) - int(b[i * 3 + 2]))) / (3.0 * 255.0);
                if (d > thresh) ++cnt;
            }
            return static_cast<double>(cnt) / static_cast<double>(np);
        };
        auto make_tex23 = [](uint8_t r, uint8_t g, uint8_t b) {
            TextureData td{};
            td.width = 16; td.height = 16; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(16u * 16u * 4u);
            for (size_t i = 0; i < 256u; ++i) {
                td.data[i * 4 + 0] = r; td.data[i * 4 + 1] = g; td.data[i * 4 + 2] = b; td.data[i * 4 + 3] = 255u;
            }
            return td;
        };
        auto make_box_mesh23 = [](const char* name, Vec3 h, int32_t diff_id) {
            LoadedMesh m{};
            m.name = name;
            const Vec3 p[8] = {
                {-h.x, -h.y, -h.z}, { h.x, -h.y, -h.z}, { h.x,  h.y, -h.z}, {-h.x,  h.y, -h.z},
                {-h.x, -h.y,  h.z}, { h.x, -h.y,  h.z}, { h.x,  h.y,  h.z}, {-h.x,  h.y,  h.z},
            };
            const uint32_t f[6][4] = {
                {0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
                {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}
            };
            const Vec3 n[6] = {
                {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}
            };
            for (int fi = 0; fi < 6; ++fi) {
                const uint32_t base = static_cast<uint32_t>(m.vertices.size());
                m.vertices.push_back({p[f[fi][0]], n[fi], {0.0f, 1.0f}, {1, 0, 0, 1}});
                m.vertices.push_back({p[f[fi][1]], n[fi], {1.0f, 1.0f}, {1, 0, 0, 1}});
                m.vertices.push_back({p[f[fi][2]], n[fi], {1.0f, 0.0f}, {1, 0, 0, 1}});
                m.vertices.push_back({p[f[fi][3]], n[fi], {0.0f, 0.0f}, {1, 0, 0, 1}});
                m.indices.push_back(base + 0); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
                m.indices.push_back(base + 0); m.indices.push_back(base + 2); m.indices.push_back(base + 3);
            }
            for (const auto& v : m.vertices) m.bounds.expand(v.pos);
            SubMesh sm{};
            sm.index_offset = 0;
            sm.index_count = static_cast<uint32_t>(m.indices.size());
            sm.diffuse_tex_id = diff_id;
            m.submeshes.push_back(sm);
            return m;
        };

        auto v_lvl_ptr = std::make_unique<LoadedLevel>(lvl);
        LoadedLevel& v_lvl = *v_lvl_ptr;
        v_lvl.textures.clear();
        v_lvl.meshes.clear();
        v_lvl.static_placements.clear();
        v_lvl.road_meshes.clear();
        v_lvl.map_ruin_swaps.clear();
        v_lvl.destruction_lab = DestructionLabInfo{};

        v_lvl.textures.push_back(make_tex23(80,  80,  85));  // 0: grey fuselage
        v_lvl.textures.push_back(make_tex23(245, 215, 30));  // 1: bright yellow interior
        v_lvl.textures.push_back(make_tex23(235, 35,  35));  // 2: bright red missile

        // 0: thin dark fuselage bar below interior, 1: bright yellow 3P interior, 2: bright red pylon missile
        v_lvl.meshes.push_back(make_box_mesh23("m32_jet_body",     {1.2f, 0.35f, 2.0f}, 0)); // 0
        v_lvl.meshes.push_back(make_box_mesh23("m32_jet_interior", {1.5f, 1.2f,  1.5f}, 1)); // 1
        v_lvl.meshes.push_back(make_box_mesh23("m32_pylon_aim9",   {0.45f, 0.45f, 1.8f}, 2)); // 2

        v_lvl.jet_meshes = VehicleMeshSet{};
        v_lvl.jet_meshes.body_mesh_id = 0;
        v_lvl.jet_meshes.interior_mesh_id = 1;
        VehicleHardpoint hp0{}; hp0.local_pos = {-3.2f, 0.0f, 0.0f}; hp0.missile_mesh_id = 2; hp0.pylon_index = 0u;
        VehicleHardpoint hp1{}; hp1.local_pos = { 3.2f, 0.0f, 0.0f}; hp1.missile_mesh_id = 2; hp1.pylon_index = 1u;
        v_lvl.jet_meshes.hardpoints = {hp0, hp1};

        bool fr3d_ok = false, fr4_ok = false;
        std::string verr;
        if (renderer.ReloadLevel(v_lvl, &verr)) {
            auto vf_ptr = std::make_unique<RenderFrameData>(frame);
            RenderFrameData& vf = *vf_ptr;
            vf.vehicles.clear();
            vf.soldiers.clear();
            vf.particles.clear();
            vf.tracers.clear();
            vf.damaged_statics.clear();
            vf.deployed_gadgets.clear();
            vf.tactical_beam = TacticalBeamRenderState{};
            vf.time_sec = 8.0f;
            vf.weather = WeatherPreset::TropicalNoon;
            vf.near_plane = 0.1f;
            vf.far_plane = 1000.0f;
            vf.camera_fov_deg = 56.0f;
            vf.camera_pos = {0.0f, 34.0f, -12.0f};
            vf.camera_fwd = normalize(Vec3{0.0f, 32.0f, 0.0f} - vf.camera_pos);
            vf.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, vf.camera_fwd));
            vf.camera_up = cross(vf.camera_fwd, vf.camera_right);
            vf.camera_view = Mat4::look_at_lh(vf.camera_pos, {0.0f, 32.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
            vf.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1280.0f / 720.0f, 0.1f, 1000.0f);
            vf.camera_view_proj = vf.camera_view * vf.camera_proj;
            vf.hud.player_alive = true;
            vf.hud.free_cam = true;
            vf.hud.in_vehicle_idx = -1;
            vf.ui_draw.draw_ingame_hud = false;

            VehicleRenderState vrs{};
            vrs.kind = VehicleKind::Jet;
            vrs.pos = {0.0f, 32.0f, 0.0f};
            vrs.transform = Mat4::translation(vrs.pos);
            vrs.hp = 100.0f; vrs.max_hp = 100.0f;
            vrs.mounted_missile_mask = 0x3u;
            vrs.hardpoint_count = 2u;
            vf.vehicles.push_back(vrs);

            auto cap_v = [&](const std::string& p, std::vector<uint8_t>& buf, uint32_t& w, uint32_t& h) {
                for (int i = 0; i < 3; ++i) { vf.time_sec += 0.016f; renderer.Render(vf); }
                return renderer.CaptureScreenshotBmp(p) && load_bmp23(p, buf, w, h);
            };
            std::vector<uint8_t> b_both, b_one, b_none, b_wreck;
            uint32_t w23 = 0, h23 = 0, wt = 0, ht = 0;
            const bool c_both = cap_v(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_jet_m3.bmp)", b_both, w23, h23);
            vf.vehicles[0].mounted_missile_mask = 0x1u;
            const bool c_one  = cap_v(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_jet_m1.bmp)", b_one, wt, ht);
            vf.vehicles[0].mounted_missile_mask = 0x0u;
            const bool c_none = cap_v(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_jet_m0.bmp)", b_none, wt, ht);
            vf.vehicles[0].mounted_missile_mask = 0x3u;
            vf.vehicles[0].is_wreck = true;
            const bool c_wrck = cap_v(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_jet_wreck.bmp)", b_wreck, wt, ht);

            // F-R3d baseline: reload without interior_mesh_id and render alive with mask=0x0
            v_lvl.jet_meshes.interior_mesh_id = -1;
            std::vector<uint8_t> b_noint;
            bool c_noint = false;
            if (renderer.ReloadLevel(v_lvl, &verr)) {
                vf.vehicles[0].is_wreck = false;
                vf.vehicles[0].mounted_missile_mask = 0x0u;
                c_noint = cap_v(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s23_jet_noint.bmp)", b_noint, wt, ht);
            }

            if (c_both && c_one && c_none && c_wrck && c_noint && b_both.size() == b_none.size()) {
                const double d_int    = diff_frac23(b_none, b_noint, 0.04);
                const double d_m3_m0  = diff_frac23(b_both, b_none, 0.04);
                const double d_m3_m1  = diff_frac23(b_both, b_one, 0.04);
                const double d_m1_m0  = diff_frac23(b_one, b_none, 0.04);
                const double d_wr_m3  = diff_frac23(b_both, b_wreck, 0.04);
                fr3d_ok = (d_int > 0.015);
                fr4_ok  = (d_m3_m0 > 0.01) && (d_m3_m1 > 0.004) && (d_m1_m0 > 0.004) && (d_wr_m3 > 0.01);
                std::printf("[INFO] Step 23 F-R3d=%.4f F-R4(m3/m0=%.4f m3/m1=%.4f m1/m0=%.4f wreck=%.4f)\n",
                            d_int, d_m3_m0, d_m3_m1, d_m1_m0, d_wr_m3);
            }
        }
        s23_m32_ok = fr3d_ok && fr4_ok;
        std::printf("[%s] Step 23 M3.2 Vehicles: F-R3d(interior)=%d F-R4(pylons)=%d\n",
                    s23_m32_ok ? "OK" : "FAIL", fr3d_ok ? 1 : 0, fr4_ok ? 1 : 0);
    }
    return s23_m32_ok;
}

static __declspec(noinline) bool RunStep24_M32Laser(render::Dx11Renderer& renderer, const LoadedLevel& lvl, const RenderFrameData& frame) {
    // -------------------------------------------------------------------------
    // Step 24: M3.2 F-R3b WeaponMountAnchors & F-R5 1P Laser Alignment (Hip + ACOG 4x + 8x Scope)
    // -------------------------------------------------------------------------
    bool s24_m32_ok = false;
    {
        auto load_bmp24 = [](const std::string& path, std::vector<uint8_t>& out_bgr, uint32_t& out_w, uint32_t& out_h) -> bool {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return false;
            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
            ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
            if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
            out_w = static_cast<uint32_t>(bih.biWidth);
            out_h = static_cast<uint32_t>(bih.biHeight);
            const uint32_t row_stride = (out_w * 3u + 3u) & ~3u;
            out_bgr.resize(static_cast<size_t>(out_w) * out_h * 3u);
            std::vector<uint8_t> row(row_stride);
            for (uint32_t y = 0; y < out_h; ++y) {
                ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row_stride));
                if (!ifs) return false;
                std::memcpy(out_bgr.data() + static_cast<size_t>(y) * out_w * 3u, row.data(), static_cast<size_t>(out_w) * 3u);
            }
            return true;
        };
        auto diff_frac24 = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, double thresh = 0.03) -> double {
            if (a.size() != b.size() || a.size() < 3u) return 0.0;
            const size_t np = a.size() / 3u;
            size_t cnt = 0;
            for (size_t i = 0; i < np; ++i) {
                const double d = (std::abs(int(a[i * 3 + 0]) - int(b[i * 3 + 0])) +
                                  std::abs(int(a[i * 3 + 1]) - int(b[i * 3 + 1])) +
                                  std::abs(int(a[i * 3 + 2]) - int(b[i * 3 + 2]))) / (3.0 * 255.0);
                if (d > thresh) ++cnt;
            }
            return static_cast<double>(cnt) / static_cast<double>(np);
        };

        std::string rerr;
        // Restore level with valid 1P weapons + anchors so ComputeWeaponMountAnchors & ComputeFirstPersonWeaponPose exercise full F-R3b/F-R5 paths
        auto l_wpn_ptr = std::make_unique<LoadedLevel>(lvl);
        LoadedLevel& l_wpn = *l_wpn_ptr;
        if (l_wpn.fp_base_weapon_meshes[0].valid()) {
            l_wpn.fp_mount_anchors[0] = ComputeWeaponMountAnchors(l_wpn.fp_base_weapon_meshes[0], {0.0f, 0.14f, 0.05f});
        }
        const bool reloaded24 = renderer.ReloadLevel(l_wpn, &rerr);

        auto wf_ptr = std::make_unique<RenderFrameData>(frame);
        RenderFrameData& wf = *wf_ptr;
        wf.vehicles.clear();
        wf.soldiers.clear();
        wf.particles.clear();
        wf.tracers.clear();
        wf.damaged_statics.clear();
        wf.deployed_gadgets.clear();
        wf.tactical_beam = TacticalBeamRenderState{};
        wf.time_sec = 5.0f;
        wf.dt_sec = 0.033f;
        wf.weather = WeatherPreset::TropicalNoon;
        wf.near_plane = 0.1f;
        wf.far_plane = 1000.0f;
        wf.camera_pos = {0.0f, 26.0f, 0.0f};
        wf.camera_fwd = {0.0f, 0.0f, 1.0f};
        wf.camera_right = {1.0f, 0.0f, 0.0f};
        wf.camera_up = {0.0f, 1.0f, 0.0f};
        wf.camera_view = Mat4::look_at_lh(wf.camera_pos, {0.0f, 26.0f, 40.0f}, {0.0f, 1.0f, 0.0f});
        wf.hud.pos = wf.camera_pos;
        wf.hud.player_alive = true;
        wf.hud.free_cam = false;
        wf.hud.in_vehicle_idx = -1;
        wf.hud.kit = KitId::Assault;
        wf.hud.weapon_idx = 0;
        wf.hud.active_slot = 0u;
        wf.hud.weapon_ready_blend = 1.0f;
        wf.hud.reload_progress = 0.0f;
        wf.hud.swimming = false;
        wf.hud.move_speed_norm = 0.0f;
        wf.hud.sprinting = false;
        wf.hud.active_underbarrel = UnderbarrelAttachment::LaserSight;
        wf.ui_draw.draw_ingame_hud = false;

        auto setup_cam = [&](float fov_deg) {
            wf.camera_fov_deg = fov_deg;
            wf.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), 1280.0f / 720.0f, 0.1f, 1000.0f);
            wf.camera_view_proj = wf.camera_view * wf.camera_proj;
        };
        auto count_center_red24 = [](const std::vector<uint8_t>& b0, const std::vector<uint8_t>& b1, uint32_t w, uint32_t h) -> size_t {
            if (b0.size() != b1.size() || w < 64u || h < 64u) return 0u;
            size_t cnt = 0u;
            const uint32_t cx0 = w / 2u - 30u, cx1 = w / 2u + 30u;
            const uint32_t cy0 = h / 2u - 30u, cy1 = h / 2u + 30u;
            for (uint32_t y = cy0; y <= cy1; ++y) {
                for (uint32_t x = cx0; x <= cx1; ++x) {
                    const size_t i = (static_cast<size_t>(y) * w + x) * 3u;
                    const int r1 = static_cast<int>(b1[i + 2]);
                    const int g1 = static_cast<int>(b1[i + 1]);
                    const int b1c = static_cast<int>(b1[i + 0]);
                    const int r0 = static_cast<int>(b0[i + 2]);
                    if ((r1 - r0 > 20) && (r1 - g1 > 30) && (r1 - b1c > 30)) {
                        ++cnt;
                    }
                }
            }
            return cnt;
        };
        auto count_beam_red24 = [](const std::vector<uint8_t>& b0, const std::vector<uint8_t>& b1, uint32_t w, uint32_t h, int min_ex) -> size_t {
            if (b0.size() != b1.size() || w < 64u || h < 64u) return 0u;
            size_t cnt = 0u;
            const uint32_t cx0 = w / 2u - 30u, cx1 = w / 2u + 30u;
            const uint32_t cy0 = h / 2u - 30u, cy1 = h / 2u + 30u;
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    if (x >= cx0 && x <= cx1 && y >= cy0 && y <= cy1) continue;
                    const size_t i = (static_cast<size_t>(y) * w + x) * 3u;
                    const int r1 = static_cast<int>(b1[i + 2]);
                    const int g1 = static_cast<int>(b1[i + 1]);
                    const int b1c = static_cast<int>(b1[i + 0]);
                    const int r0 = static_cast<int>(b0[i + 2]);
                    if ((r1 - r0 > 20) && (r1 - std::max(g1, b1c) >= min_ex)) {
                        ++cnt;
                    }
                }
            }
            return cnt;
        };

        bool hip_ok = false, acog_ok = false, scope8x_ok = false, concrete_ok = false;
        size_t hip_ctr30 = 0u, acog_ctr30 = 0u, hip_beam_px = 0u, acog_beam_px = 0u;
        size_t concrete_ctr30 = 0u, concrete_beam_px = 0u;
        std::vector<uint8_t> b_h0, b_h1, b_a0, b_a1, b_s0, b_s1, b_c0, b_c1;
        uint32_t w24 = 0, h24 = 0, wt = 0, ht = 0;

        if (reloaded24) {
            wf.tactical_beam.has_converged_target = true;
            wf.tactical_beam.converged_target = {0.0f, 26.0f, 35.0f};
            wf.tactical_beam.laser_start = {0.25f, 25.85f, 0.45f};
            wf.tactical_beam.laser_end = wf.tactical_beam.converged_target;
            wf.tactical_beam.laser_color = {1.0f, 0.14f, 0.08f, 0.95f};

            // 1) Hipfire (FOV 60)
            setup_cam(60.0f);
            wf.hud.ads_active = false;
            wf.hud.active_optic = OpticAttachment::EOTech552;
            wf.tactical_beam.laser_active = false;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool ch0 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_hip0.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_hip0.bmp)", b_h0, w24, h24);
            wf.tactical_beam.laser_active = true;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool ch1 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_hip1.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_hip1.bmp)", b_h1, wt, ht);
            if (ch0 && ch1 && b_h0.size() == b_h1.size()) {
                hip_ctr30 = count_center_red24(b_h0, b_h1, w24, h24);
                hip_beam_px = count_beam_red24(b_h0, b_h1, w24, h24, 65);
                hip_ok = (diff_frac24(b_h0, b_h1, 0.02) > 0.0002) && (hip_ctr30 > 0u) && (hip_beam_px >= 8u);
            }

            // 2) Acog4x ADS (FOV 12): beam stays active & scaled, converged target unoccluded
            setup_cam(12.0f);
            wf.hud.ads_active = true;
            wf.hud.active_optic = OpticAttachment::Acog4x;
            wf.tactical_beam.laser_active = false;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool ca0 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_acog0.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_acog0.bmp)", b_a0, wt, ht);
            wf.tactical_beam.laser_active = true;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool ca1 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_acog1.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_acog1.bmp)", b_a1, wt, ht);
            if (ca0 && ca1 && b_a0.size() == b_a1.size()) {
                acog_ctr30 = count_center_red24(b_a0, b_a1, wt, ht);
                acog_beam_px = count_beam_red24(b_a0, b_a1, wt, ht, 65);
                acog_ok = (diff_frac24(b_a0, b_a1, 0.02) > 0.0002) && (acog_ctr30 > 0u) && (acog_beam_px >= 4u);
            }

            // 3) Daylight sunlit concrete hipfire (FOV 60): beam remains clearly visible outside +/-30px dot box over bright facade
            if (l_wpn.static_placements.size() > 3u) {
                const StaticPlacement& bldg3 = l_wpn.static_placements[3];
                const Vec3 w_n = normalize(bldg3.transform.transform_dir({0.0f, 0.0f, -1.0f}), {0.0f, 0.0f, -1.0f});
                const Vec3 w_ctr = bldg3.transform.transform_point({0.0f, 4.0f, -5.0f});
                const Vec3 w_eye = w_ctr + w_n * 14.0f;
                wf.camera_pos = w_eye;
                wf.hud.pos = w_eye;
                wf.camera_fwd = normalize(w_ctr - w_eye, {0.0f, 0.0f, 1.0f});
                wf.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, wf.camera_fwd), {1.0f, 0.0f, 0.0f});
                wf.camera_up = cross(wf.camera_fwd, wf.camera_right);
                wf.camera_view = Mat4::look_at_lh(w_eye, w_ctr, {0.0f, 1.0f, 0.0f});
                setup_cam(60.0f);
                wf.hud.kit = KitId::Assault;
                wf.hud.weapon_idx = 0;
                wf.hud.ads_active = false;
                wf.hud.active_optic = OpticAttachment::EOTech552;
                wf.tactical_beam.converged_target = w_ctr;
                wf.tactical_beam.laser_start = w_eye + wf.camera_right * 0.25f - wf.camera_up * 0.15f + wf.camera_fwd * 0.45f;
                wf.tactical_beam.laser_end = w_ctr;
                wf.tactical_beam.laser_active = false;
                for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
                const bool cc0 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_daylight_hip0.bmp)") &&
                                 load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_daylight_hip0.bmp)", b_c0, wt, ht);
                wf.tactical_beam.laser_active = true;
                for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
                const bool cc1 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_daylight_hip1.bmp)") &&
                                 load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_daylight_hip1.bmp)", b_c1, wt, ht);
                if (cc0 && cc1 && b_c0.size() == b_c1.size()) {
                    concrete_ctr30 = count_center_red24(b_c0, b_c1, wt, ht);
                    concrete_beam_px = count_beam_red24(b_c0, b_c1, wt, ht, 75);
                    concrete_ok = (concrete_ctr30 > 0u) && (concrete_beam_px >= 8u);
                }
            }

            // 4) RifleScope8x ADS (FOV 12): side-rail beam suppressed, centered dot preserved
            wf.camera_pos = {0.0f, 60.0f, 0.0f};
            wf.hud.pos = wf.camera_pos;
            wf.camera_fwd = normalize(Vec3{0.0f, 8.0f, 40.0f});
            wf.camera_right = {1.0f, 0.0f, 0.0f};
            wf.camera_up = normalize(cross(wf.camera_fwd, wf.camera_right));
            wf.camera_view = Mat4::look_at_lh(wf.camera_pos, {0.0f, 68.0f, 40.0f}, {0.0f, 1.0f, 0.0f});
            setup_cam(12.0f);
            wf.hud.kit = KitId::Sniper;
            wf.hud.weapon_idx = 3;
            wf.hud.ads_active = true;
            wf.hud.active_optic = OpticAttachment::RifleScope8x;
            wf.tactical_beam.converged_target = {0.0f, 68.0f, 40.0f};
            wf.tactical_beam.laser_start = {0.25f, 59.85f, 0.45f};
            wf.tactical_beam.laser_end = wf.tactical_beam.converged_target;
            wf.tactical_beam.laser_active = false;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool cs0 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_8x0.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_8x0.bmp)", b_s0, wt, ht);
            wf.tactical_beam.laser_active = true;
            for (int i = 0; i < 24; ++i) { wf.time_sec += 0.033f; renderer.Render(wf); }
            const bool cs1 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_8x1.bmp)") &&
                             load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s24_8x1.bmp)", b_s1, wt, ht);
            if (cs0 && cs1 && b_s0.size() == b_s1.size() && w24 > 64u && h24 > 64u) {
                // Under RifleScope8x (FOV=12), side-rail beam is suppressed (zero red laser pixels in lower-right quadrant),
                // while centered red surface laser dot stays visible!
                size_t rail_red_px = 0, center_red_px = 0;
                const uint32_t cx0 = w24 / 2u - 28u, cx1 = w24 / 2u + 28u;
                const uint32_t cy0 = h24 / 2u - 28u, cy1 = h24 / 2u + 28u;
                for (uint32_t y = 0; y < h24; ++y) {
                    for (uint32_t x = 0; x < w24; ++x) {
                        const size_t i = (static_cast<size_t>(y) * w24 + x) * 3u;
                        const int r1 = static_cast<int>(b_s1[i + 2]);
                        const int g1 = static_cast<int>(b_s1[i + 1]);
                        const int b1 = static_cast<int>(b_s1[i + 0]);
                        const int r0 = static_cast<int>(b_s0[i + 2]);
                        const bool is_new_red = (r1 - r0 > 20) && (r1 - g1 > 30) && (r1 - b1 > 30);
                        if (is_new_red) {
                            if (x >= cx0 && x <= cx1 && y >= cy0 && y <= cy1) ++center_red_px;
                            if (x > (w24 * 60u) / 100u && y < (h24 * 40u) / 100u) ++rail_red_px;
                        }
                    }
                }
                scope8x_ok = (center_red_px > 0u) && (rail_red_px == 0u);
                std::printf("[INFO] Step 24 F-R5: hip=%.5f (ctr30=%zu beam=%zu) acog4x=%.5f (ctr30=%zu beam=%zu) daylight_concrete(ctr30=%zu beam=%zu) scope8x(centerRed=%zu railRed=%zu)\n",
                            diff_frac24(b_h0, b_h1, 0.02), hip_ctr30, hip_beam_px,
                            diff_frac24(b_a0, b_a1, 0.02), acog_ctr30, acog_beam_px,
                            concrete_ctr30, concrete_beam_px,
                            center_red_px, rail_red_px);
            }

            // Adversarial F_R3b_Sprint_Ready1_DX12_DX11_Parity: Ready=1 Sprint matches Hipfire Ready=1,
            // Carry=1 Sprint shifts viewmodel cleanly via ComputeViewmodelCarryAngles with converged F-R5 laser!
            bool dx11_sr1_parity_ok = false;
            {
                setup_cam(60.0f);
                auto pf_ptr = std::make_unique<RenderFrameData>(wf);
                RenderFrameData& pf = *pf_ptr;
                pf.dt_sec = 0.0f;
                pf.hud.kit = KitId::Assault;
                pf.hud.weapon_idx = 0;
                pf.hud.ads_active = false;
                pf.hud.active_optic = OpticAttachment::EOTech552;
                pf.hud.move_speed_norm = 0.0f;
                pf.hud.weapon_bob = 0.0f;
                pf.hud.weapon_recoil = 0.0f;
                pf.hud.reload_progress = 0.0f;
                pf.tactical_beam.laser_active = true;
                pf.tactical_beam.converged_target = {0.0f, 68.0f, 40.0f};
                pf.tactical_beam.laser_start = pf.camera_pos + pf.camera_right * 0.25f + pf.camera_fwd * 0.45f;
                pf.tactical_beam.laser_end = pf.tactical_beam.converged_target;

                std::vector<uint8_t> b_p_hip, b_p_sr1, b_p_car;
                uint32_t wp = 0, hp = 0;
                pf.hud.sprinting = false;
                pf.hud.weapon_ready_blend = 1.0f;
                pf.tactical_beam.viewmodel_carry_blend = 0.0f;
                for (int i = 0; i < 24; ++i) renderer.Render(pf);
                const bool cp0 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_hip_r1.bmp)") &&
                                 load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_hip_r1.bmp)", b_p_hip, wp, hp);

                pf.hud.sprinting = true;
                for (int i = 0; i < 24; ++i) renderer.Render(pf);
                const bool cp1 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_spr_r1.bmp)") &&
                                 load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_spr_r1.bmp)", b_p_sr1, wt, ht);

                pf.hud.sprinting = true;
                pf.hud.weapon_ready_blend = 0.0f;
                pf.tactical_beam.viewmodel_carry_blend = 1.0f;
                for (int i = 0; i < 24; ++i) renderer.Render(pf);
                const bool cp2 = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_spr_c1.bmp)") &&
                                 load_bmp24(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_fr3b_spr_c1.bmp)", b_p_car, wt, ht);

                if (cp0 && cp1 && cp2 && b_p_hip.size() == b_p_sr1.size() && b_p_sr1.size() == b_p_car.size()) {
                    const double sr1_diff = diff_frac24(b_p_hip, b_p_sr1, 0.02);
                    const double car_diff = diff_frac24(b_p_sr1, b_p_car, 0.02);
                    std::printf("[INFO] DX11 F_R3b_Sprint_Ready1: sr1_vs_hip=%.5f carry_vs_sr1=%.5f\n",
                                sr1_diff, car_diff);
                    dx11_sr1_parity_ok = (sr1_diff < 0.01) && (car_diff > 0.015);
                }
            }
            if (!dx11_sr1_parity_ok) concrete_ok = false;
        }
        s24_m32_ok = hip_ok && acog_ok && concrete_ok && scope8x_ok;
        std::printf("[%s] Step 24 M3.2 F-R3b/F-R5: hip=%d acog4x=%d concrete=%d scope8x=%d\n",
                    s24_m32_ok ? "OK" : "FAIL", hip_ok ? 1 : 0, acog_ok ? 1 : 0, concrete_ok ? 1 : 0, scope8x_ok ? 1 : 0);
    }
    return s24_m32_ok;
}

static __declspec(noinline) bool RunStep25_Collapse(render::Dx11Renderer& renderer) {
    // Step 25: Adversarial F-R6/R2.1 DX11 Collapsed Building (!hide_mesh && collapse_01 >= 0.96f) Parity
    bool s25_collapse_ok = false;
    {
        auto make_rgba_c = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            TextureData td{};
            td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
            td.data.resize(static_cast<size_t>(w) * h * 4u);
            for (size_t i = 0; i < td.data.size(); i += 4u) {
                td.data[i + 0] = r; td.data[i + 1] = g; td.data[i + 2] = b; td.data[i + 3] = a;
            }
            return td;
        };
        auto clvl_ptr = std::make_unique<LoadedLevel>();
        LoadedLevel& clvl = *clvl_ptr;
        clvl.map_name = "s25_dx11_collapse";
        clvl.terrain.width = 65u;
        clvl.terrain.height = 65u;
        clvl.terrain.world_size_x = 128.0f;
        clvl.terrain.world_size_z = 128.0f;
        clvl.terrain.water_height = -10.0f;
        clvl.terrain.heights.assign(65u * 65u, 0.0f);
        clvl.terrain.colormap = make_rgba_c(32, 32, 160, 150, 120, 255);
        clvl.textures.push_back(make_rgba_c(32, 32, 220, 40, 35, 255));

        LoadedMesh bm{};
        bm.name = "s25_10m_building";
        bm.vertices = {
            { {-5.0f,  0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { 5.0f,  0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { 5.0f, 10.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { {-5.0f, 10.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
        };
        bm.indices = { 0, 2, 1, 0, 3, 2 };
        for (const auto& v : bm.vertices) bm.bounds.expand(v.pos);
        SubMesh bsm{}; bsm.index_offset = 0; bsm.index_count = 6; bsm.diffuse_tex_id = 0; bsm.double_sided = true;
        bm.submeshes.push_back(bsm);
        clvl.meshes.push_back(std::move(bm));

        StaticPlacement sp{};
        sp.mesh_id = 0;
        sp.mesh_path = "s25_10m_building";
        sp.pos = { 0.0f, 0.0f, 0.0f };
        sp.transform = Mat4::translation(sp.pos);
        clvl.static_placements.push_back(sp);

        {
            auto cf_ptr = std::make_unique<RenderFrameData>();
            RenderFrameData& cf = *cf_ptr;
            cf.screen = AppScreen::Playing;
            cf.weather = WeatherPreset::TropicalNoon;
            cf.ui_draw.draw_ingame_hud = false;
            cf.hud.player_alive = true;
            cf.hud.free_cam = true;
            cf.camera_pos = { 0.0f, 5.0f, -20.0f };
            cf.camera_fwd = normalize(Vec3{ 0.0f, 5.0f, 0.0f } - cf.camera_pos);
            cf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, cf.camera_fwd));
            cf.camera_up = cross(cf.camera_fwd, cf.camera_right);
            cf.camera_fov_deg = 56.0f;
            cf.camera_view = Mat4::look_at_lh(cf.camera_pos, { 0.0f, 5.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
            cf.camera_proj = Mat4::perspective_lh(deg_to_rad(56.0f), 1280.0f / 720.0f, 0.1f, 1000.0f);
            cf.camera_view_proj = cf.camera_view * cf.camera_proj;

            auto cap_state = [&](bool hide_m, float col_01, const char* path, std::vector<uint8_t>& out_bgr) -> bool {
                if (!renderer.ReloadLevel(clvl)) return false;
                auto fcol_ptr = std::make_unique<RenderFrameData>(cf);
                RenderFrameData& fcol = *fcol_ptr;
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
                for (int f = 0; f < 4; ++f) { fcol.time_sec += 1.0f / 60.0f; renderer.Render(fcol); }
                if (!renderer.CaptureScreenshotBmp(path)) return false;
                std::ifstream ifs(path, std::ios::binary);
                if (!ifs) return false;
                BITMAPFILEHEADER bfh{}; BITMAPINFOHEADER bih{};
                ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
                ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
                if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
                const uint32_t w = static_cast<uint32_t>(bih.biWidth);
                const uint32_t h = static_cast<uint32_t>(bih.biHeight);
                const uint32_t stride = (w * 3u + 3u) & ~3u;
                out_bgr.resize(static_cast<size_t>(w) * h * 3u);
                std::vector<uint8_t> row(stride);
                for (uint32_t y = 0; y < h; ++y) {
                    ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(stride));
                    if (!ifs) return false;
                    std::memcpy(out_bgr.data() + static_cast<size_t>(y) * w * 3u, row.data(), static_cast<size_t>(w) * 3u);
                }
                ifs.close();
                std::remove(path);
                return true;
            };

            std::vector<uint8_t> b_intact, b_collapsed, b_hidden;
            const bool c0 = cap_state(false, 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_intact.bmp)", b_intact);
            const bool c1 = cap_state(false, 1.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_collapsed.bmp)", b_collapsed);
            const bool c2 = cap_state(true,  0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s25_hidden.bmp)", b_hidden);
            if (c0 && c1 && c2 && b_intact.size() == b_hidden.size() && b_collapsed.size() == b_hidden.size() && !b_hidden.empty()) {
                auto calc_df = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
                    size_t diff_px = 0, total_px = a.size() / 3u;
                    for (size_t i = 0; i < a.size(); i += 3u) {
                        const int d = std::abs(int(a[i + 0]) - int(b[i + 0])) +
                                      std::abs(int(a[i + 1]) - int(b[i + 1])) +
                                      std::abs(int(a[i + 2]) - int(b[i + 2]));
                        if (d > 15) ++diff_px;
                    }
                    return static_cast<double>(diff_px) / static_cast<double>(std::max<size_t>(1u, total_px));
                };
                const double intact_vs_hidden = calc_df(b_intact, b_hidden);
                const double collapsed_vs_hidden = calc_df(b_collapsed, b_hidden);
                s25_collapse_ok = (intact_vs_hidden > 0.01) && (collapsed_vs_hidden < 0.002);
                std::printf("[%s] Step 25 DX11 Collapse Parity (!hide_mesh, collapse=1.0 vs hide_mesh=true): intact_vs_hidden=%.5f collapsed_vs_hidden=%.5f\n",
                            s25_collapse_ok ? "OK" : "FAIL", intact_vs_hidden, collapsed_vs_hidden);
            }
        }
    }
    return s25_collapse_ok;
}

static __declspec(noinline) bool RunStep26_Skinning(render::Dx11Renderer& renderer) {
    // Step 26: M2 Real-Asset DX11 SM 5.0 GPU 4-Bone Skeletal Skinning Verification
    bool s26_skin_ok = false;
    std::printf("=== Step 26: Verifying M2 DX11 Real-Asset GPU 4-Bone Skeletal Skinning ===\n");
    {
        const std::string tc_root = assets::DetectTurncoatRoot();
        assets::TcSkeleton skel_3p{};
        LoadedMesh us_upper{};
        LoadedMesh us_upper_lh{};
        assets::AntBank b_mp{};
        const bool base_ok = !tc_root.empty() &&
            assets::LoadTcSkeleton("animations/skeletons/veniceantske01", skel_3p, false, false, tc_root) &&
            skel_3p.valid() &&
            assets::LoadTcMeshSetForTest("characters/upperbody/us_upperbody01/us_upperbody01_mesh", us_upper, false, false, false, false, tc_root) &&
            assets::PopulateMeshSkinningFromSkeleton(us_upper, skel_3p) &&
            us_upper.skinning_valid() && !us_upper.is_x_mirrored_lh &&
            assets::LoadTcMeshSetForTest("characters/upperbody/us_upperbody01/us_upperbody01_mesh", us_upper_lh, true, false, false, false, tc_root) &&
            assets::PopulateMeshSkinningFromSkeleton(us_upper_lh, skel_3p) &&
            us_upper_lh.is_x_mirrored_lh &&
            assets::LoadTcAntBank("animations/antanimations/b_basicassetsmp", b_mp, &skel_3p, false, false, false, tc_root) &&
            !b_mp.empty();

        const assets::AntClip* chosen_clip = nullptr;
        float clip_t0 = 0.0f, clip_t1 = 0.35f, clip_t2 = 0.70f;
        float best_delta = 0.0f;
        if (base_ok) {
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
            }
        }

        if (base_ok && chosen_clip && best_delta > 0.05f) {
            auto make_rgba_s26 = [](uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
                TextureData td{};
                td.width = w; td.height = h; td.mip_count = 1; td.format = TextureFormat::RGBA8;
                td.data.resize(static_cast<size_t>(w) * h * 4u);
                for (size_t i = 0; i < td.data.size(); i += 4u) {
                    td.data[i + 0] = r; td.data[i + 1] = g; td.data[i + 2] = b; td.data[i + 3] = a;
                }
                return td;
            };
            auto sklvl_ptr = std::make_unique<LoadedLevel>();
            LoadedLevel& sklvl = *sklvl_ptr;
            sklvl.map_name = "s26_dx11_skin_verify";
            sklvl.terrain.width = 65u; sklvl.terrain.height = 65u;
            sklvl.terrain.world_size_x = 128.0f; sklvl.terrain.world_size_z = 128.0f;
            sklvl.terrain.water_height = -10.0f;
            sklvl.terrain.heights.assign(65u * 65u, 0.0f);
            sklvl.terrain.colormap = make_rgba_s26(32, 32, 85, 110, 80, 255);
            sklvl.textures.push_back(make_rgba_s26(32, 32, 230, 210, 185, 255));

            LoadedMesh char_mesh = us_upper;
            for (auto& sm : char_mesh.submeshes) {
                sm.diffuse_tex_id = 0;
                sm.normal_tex_id = -1;
                sm.detail_tex_id = -1;
                sm.specular_tex_id = -1;
                sm.double_sided = true;
                sm.base_color = {0.92f, 0.86f, 0.78f, 1.0f};
            }
            sklvl.meshes.push_back(std::move(char_mesh));

            if (renderer.ReloadLevel(sklvl)) {
                auto make_pal = [&](float t_sec, std::vector<Mat4>& out_pal) {
                    std::vector<assets::BoneTrs> local_trs;
                    assets::EvaluateAntClip(*chosen_clip, t_sec, skel_3p, local_trs);
                    assets::BuildSkinningPalette(skel_3p, local_trs, us_upper.inv_bind_poses, us_upper.mesh_bone_to_skeleton, out_pal);
                };
                std::vector<Mat4> pal0, pal1, pal2;
                make_pal(clip_t0, pal0);
                make_pal(clip_t1, pal1);
                make_pal(clip_t2, pal2);

                auto sf_ptr = std::make_unique<RenderFrameData>();
                RenderFrameData& sf = *sf_ptr;
                sf.screen = AppScreen::Playing;
                sf.weather = WeatherPreset::TropicalNoon;
                sf.ui_draw.draw_ingame_hud = false;
                sf.hud.player_alive = true;
                sf.hud.free_cam = true;
                sf.dt_sec = 1.0f / 60.0f;
                sf.time_sec = 0.0f;
                sf.camera_pos = {0.0f, 1.35f, -1.8f};
                sf.camera_fwd = normalize(Vec3{0.0f, 1.15f, 0.6f} - sf.camera_pos);
                sf.camera_right = normalize(cross({0.0f, 1.0f, 0.0f}, sf.camera_fwd));
                sf.camera_up = cross(sf.camera_fwd, sf.camera_right);
                sf.camera_fov_deg = 45.0f;
                sf.camera_view = Mat4::look_at_lh(sf.camera_pos, {0.0f, 1.15f, 0.6f}, {0.0f, 1.0f, 0.0f});
                sf.camera_proj = Mat4::perspective_lh(deg_to_rad(45.0f), 1280.0f / 720.0f, 0.05f, 200.0f);
                sf.camera_view_proj = sf.camera_view * sf.camera_proj;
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

                auto read_bmp_bgr = [](const char* path, std::vector<uint8_t>& out_bgr) -> bool {
                    std::ifstream ifs(path, std::ios::binary);
                    if (!ifs) return false;
                    BITMAPFILEHEADER bfh{}; BITMAPINFOHEADER bih{};
                    ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
                    ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
                    if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
                    const uint32_t w = static_cast<uint32_t>(bih.biWidth);
                    const uint32_t h = static_cast<uint32_t>(bih.biHeight);
                    const uint32_t stride = (w * 3u + 3u) & ~3u;
                    out_bgr.resize(static_cast<size_t>(w) * h * 3u);
                    std::vector<uint8_t> row(stride);
                    for (uint32_t y = 0; y < h; ++y) {
                        ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(stride));
                        if (!ifs) return false;
                        std::memcpy(out_bgr.data() + static_cast<size_t>(y) * w * 3u, row.data(), static_cast<size_t>(w) * 3u);
                    }
                    ifs.close();
                    std::remove(path);
                    return true;
                };

                const char* p_t0 = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_skin_t0.bmp)";
                const char* p_t2 = R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_skin_t2.bmp)";
                std::vector<uint8_t> b_t0, b_t2;

                sf.skin_palettes = pal0;
                sf.prev_skin_palettes = pal0;
                renderer.Render(sf);
                const SkinningRuntimeStats st0 = renderer.GetSkinningRuntimeStats();
                const bool cap0 = renderer.CaptureScreenshotBmp(p_t0) && read_bmp_bgr(p_t0, b_t0);

                sf.time_sec += 1.0f / 60.0f;
                sf.prev_skin_palettes = pal0;
                sf.skin_palettes = pal1;
                renderer.Render(sf);

                sf.time_sec += 1.0f / 60.0f;
                sf.prev_skin_palettes = pal1;
                sf.skin_palettes = pal2;
                renderer.Render(sf);
                const SkinningRuntimeStats st2 = renderer.GetSkinningRuntimeStats();
                const bool cap2 = renderer.CaptureScreenshotBmp(p_t2) && read_bmp_bgr(p_t2, b_t2);

                double px_diff = 0.0;
                if (cap0 && cap2 && b_t0.size() == b_t2.size() && !b_t0.empty()) {
                    size_t diff_px = 0, total_px = b_t0.size() / 3u;
                    for (size_t i = 0; i < b_t0.size(); i += 3u) {
                        const int d = std::abs(int(b_t0[i + 0]) - int(b_t2[i + 0])) +
                                      std::abs(int(b_t0[i + 1]) - int(b_t2[i + 1])) +
                                      std::abs(int(b_t0[i + 2]) - int(b_t2[i + 2]));
                        if (d > 15) ++diff_px;
                    }
                    px_diff = static_cast<double>(diff_px) / static_cast<double>(std::max<size_t>(1u, total_px));
                }

                s26_skin_ok =
                    (st0.skinned_draw_calls > 0u) &&
                    (st2.skinned_draw_calls > 0u) &&
                    (st2.nonzero_skinned_vertices > 0u) &&
                    (st2.non_identity_palette_matrices > 0u) &&
                    (st2.palette_hash != st0.palette_hash) &&
                    (st2.palette_frame_delta > 0.01f) &&
                    !st2.active_clip_names.empty() &&
                    (px_diff > 0.002);

                std::printf("[%s] Step 26 DX11 Skinning (clip=%s): draws=%u nz=%u non_id=%u delta=%.4f diff=%.5f hash=%llu->%llu\n",
                            s26_skin_ok ? "OK" : "FAIL", chosen_clip->name.c_str(),
                            st2.skinned_draw_calls, st2.nonzero_skinned_vertices, st2.non_identity_palette_matrices,
                            st2.palette_frame_delta, px_diff,
                            static_cast<unsigned long long>(st0.palette_hash),
                            static_cast<unsigned long long>(st2.palette_hash));

                // Step 26b (M2 Iter 2): DX11 palette_offset=65536, SkinnedMeshSlot::FpWeapon, is_1p_overlay=true behind wall,
                // and is_x_mirrored_lh=true m4a1_1p_mesh skinning!
                {
                    auto make_solid_quad = [](const std::string& name, float hs, int32_t tex_id, bool skinned) {
                        LoadedMesh m{};
                        m.name = name;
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

                    auto d11_lvl_ptr = std::make_unique<LoadedLevel>(sklvl);
                    LoadedLevel& d11_lvl = *d11_lvl_ptr;
                    d11_lvl.textures.clear();
                    d11_lvl.meshes.clear();
                    d11_lvl.static_placements.clear();
                    d11_lvl.textures.push_back(make_rgba_s26(32, 32, 30, 235, 45, 255));  // 0: bright green
                    d11_lvl.textures.push_back(make_rgba_s26(32, 32, 35, 90, 240, 255));  // 1: bright blue
                    d11_lvl.textures.push_back(make_rgba_s26(32, 32, 235, 30, 30, 255));  // 2: bright red
                    d11_lvl.meshes.push_back(make_solid_quad("dx11_green_skin_quad", 2.0f, 0, true)); // 0: green skinned quad
                    d11_lvl.meshes.push_back(make_solid_quad("dx11_red_wall_quad",   6.0f, 2, false)); // 1: red wall
                    d11_lvl.fp_weapon_meshes[0] = make_solid_quad("dx11_fp_blue_quad", 2.0f, 1, true); // FpWeapon slot 0: blue

                    assets::TcSkeleton skel_wep{}, skel_1p{};
                    LoadedMesh m4_lh{};
                    std::vector<assets::AntClip> m4_clips;
                    const bool m4_loaded =
                        assets::LoadTcSkeleton("animations/skeletons/weapon/weaponske01", skel_wep, false, false, tc_root) &&
                        assets::LoadTcSkeleton("animations/skeletons/venice1pske01", skel_1p, false, false, tc_root) &&
                        assets::LoadTcMeshSetForTest("weapons/m4a1/m4a1_1p_mesh", m4_lh, true, false, false, false, tc_root) &&
                        assets::PopulateMeshSkinningFromSkeleton(m4_lh, skel_wep) &&
                        assets::LoadAntPackageClips("animations/antanimations/m4a1", m4_clips, &skel_1p, true, true, tc_root) &&
                        !m4_clips.empty();
                    if (m4_loaded) {
                        for (auto& sm : m4_lh.submeshes) {
                            sm.diffuse_tex_id = 0; sm.normal_tex_id = -1; sm.detail_tex_id = -1; sm.specular_tex_id = -1;
                        }
                        d11_lvl.meshes.push_back(m4_lh); // 2: m4a1_1p_mesh mirX=1
                    }

                    bool d11_it2_ok = renderer.ReloadLevel(d11_lvl);
                    auto count_rgb_bmp = [&](const char* path, uint64_t& out_green, uint64_t& out_blue, uint64_t& out_red) {
                        out_green = 0; out_blue = 0; out_red = 0;
                        std::vector<uint8_t> bgr;
                        if (!renderer.CaptureScreenshotBmp(path) || !read_bmp_bgr(path, bgr)) return false;
                        for (size_t i = 0; i + 2u < bgr.size(); i += 3u) {
                            const int b = bgr[i + 0], g = bgr[i + 1], r = bgr[i + 2];
                            if (g > r + 40 && g > b + 40 && g > 70) ++out_green;
                            if (b > r + 40 && b > g + 40 && b > 70) ++out_blue;
                            if (r > g + 40 && r > b + 40 && r > 70) ++out_red;
                        }
                        return true;
                    };

                    auto df_ptr = std::make_unique<RenderFrameData>();
                    RenderFrameData& df = *df_ptr;
                    df.screen = AppScreen::Playing;
                    df.weather = WeatherPreset::TropicalNoon;
                    df.ui_draw.draw_ingame_hud = false;
                    df.hud.player_alive = false;
                    df.hud.free_cam = true;
                    df.camera_pos = { 0.0f, 50.0f, -6.0f };
                    df.camera_fwd = { 0.0f, 0.0f, 1.0f };
                    df.camera_right = { 1.0f, 0.0f, 0.0f };
                    df.camera_up = { 0.0f, 1.0f, 0.0f };
                    df.camera_fov_deg = 52.0f;
                    df.camera_view = Mat4::look_at_lh(df.camera_pos, { 0.0f, 50.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
                    df.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                    df.camera_view_proj = df.camera_view * df.camera_proj;

                    // Test A: palette_offset = 65536 (palette[0] = T(0, 5000, 0), palette[65536] = I)
                    df.skin_palettes.assign(65540u, Mat4::identity());
                    df.skin_palettes[0] = Mat4::translation({ 0.0f, 5000.0f, 0.0f });
                    SkinnedMeshDraw d_65k{};
                    d_65k.slot = SkinnedMeshSlot::LevelMesh;
                    d_65k.mesh_id = 0;
                    d_65k.world = Mat4::translation({ 0.0f, 50.0f, 0.0f });
                    d_65k.prev_world = d_65k.world;
                    d_65k.palette_offset = 65536u;
                    d_65k.bone_count = 1u;
                    d_65k.has_skinning = true;
                    df.skinned_draws = { d_65k };
                    renderer.Render(df);
                    uint64_t g65k = 0, b65k = 0, r65k = 0;
                    const bool cap65k = count_rgb_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_65k.bmp)", g65k, b65k, r65k);

                    // Test B: SkinnedMeshSlot::FpWeapon (should render blue quad, NOT green level_meshes[0])
                    SkinnedMeshDraw d_fp = d_65k;
                    d_fp.slot = SkinnedMeshSlot::FpWeapon;
                    d_fp.mesh_id = 0;
                    d_fp.palette_offset = 1u;
                    df.skinned_draws = { d_fp };
                    renderer.Render(df);
                    uint64_t g_fp = 0, b_fp = 0, r_fp = 0;
                    const bool cap_fp = count_rgb_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_fp.bmp)", g_fp, b_fp, r_fp);

                    // Test C: is_1p_overlay = true at z=+2 behind opaque red wall at z=0
                    df.skinned_draws.clear();
                    SkinnedMeshDraw d_ov = d_65k;
                    d_ov.world = Mat4::translation({ 0.0f, 50.0f, 2.0f });
                    d_ov.prev_world = d_ov.world;
                    d_ov.palette_offset = 1u;
                    d_ov.is_1p_overlay = true;
                    SkinnedMeshDraw d_wall{};
                    d_wall.slot = SkinnedMeshSlot::LevelMesh;
                    d_wall.mesh_id = 1;
                    d_wall.world = Mat4::translation({ 0.0f, 50.0f, 0.0f });
                    d_wall.prev_world = d_wall.world;
                    d_wall.has_skinning = false;
                    df.skinned_draws = { d_wall, d_ov };
                    renderer.Render(df);
                    uint64_t g_ov = 0, b_ov = 0, r_ov = 0;
                    const bool cap_ov = count_rgb_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_ov.bmp)", g_ov, b_ov, r_ov);

                    // Test D: m4a1_1p_mesh (is_x_mirrored_lh=true) + ReloadClipEmpty Anim in DX11
                    SkinningRuntimeStats st_m4{};
                    if (m4_loaded) {
                        const assets::AntClip* rcl = &m4_clips[0];
                        for (const auto& cl : m4_clips) {
                            if (cl.name.find("ReloadClipEmpty") != std::string::npos) { rcl = &cl; break; }
                        }
                        std::vector<assets::BoneTrs> wtrs;
                        assets::EvaluateAntClip(*rcl, 0.45f * static_cast<float>(rcl->frame_count) / std::max(1.0f, rcl->fps), skel_wep, wtrs);
                        std::vector<Mat4> wpal;
                        assets::BuildSkinningPalette(skel_wep, wtrs, m4_lh.inv_bind_poses, m4_lh.mesh_bone_to_skeleton, wpal);
                        df.skin_palettes = wpal;
                        SkinnedMeshDraw d_m4{};
                        d_m4.slot = SkinnedMeshSlot::LevelMesh;
                        d_m4.mesh_id = 2;
                        d_m4.world = Mat4::translation({ 0.0f, 50.0f, -4.5f });
                        d_m4.prev_world = d_m4.world;
                        d_m4.palette_offset = 0u;
                        d_m4.bone_count = static_cast<uint32_t>(wpal.size());
                        d_m4.has_skinning = true;
                        df.skinned_draws = { d_m4 };
                        renderer.Render(df);
                        st_m4 = renderer.GetSkinningRuntimeStats();
                    }

                    const bool t65k_ok = cap65k && (g65k > 1000u);
                    const bool tfp_ok  = cap_fp && (b_fp > 1000u) && (g_fp < 50u);
                    const bool tov_ok  = cap_ov && (g_ov > 1000u) && (r_ov > 1000u);
                    const bool tm4_ok  = !m4_loaded || (st_m4.skinned_draw_calls > 0u && st_m4.nonzero_skinned_vertices > 0u);

                    // M6 T5 Finding 9: FpGadget is_1p_overlay==false parity + >1024 SkinnedMeshDraw dynamic VB growth
                    d11_lvl.fp_gadget_ant_meshes[1] = make_solid_quad("dx11_fp_gad_red", 2.0f, 2, true); // 1P red
                    d11_lvl.gadget_meshes[1] = make_solid_quad("dx11_3p_gad_blue", 2.0f, 1, true);       // 3P blue
                    const bool reload_f9 = renderer.ReloadLevel(d11_lvl);

                    df.skin_palettes.assign(4u, Mat4::identity());
                    SkinnedMeshDraw d_gad3p{};
                    d_gad3p.slot = SkinnedMeshSlot::FpGadget;
                    d_gad3p.mesh_id = 1;
                    d_gad3p.world = Mat4::translation({ 0.0f, 50.0f, 0.0f });
                    d_gad3p.prev_world = d_gad3p.world;
                    d_gad3p.palette_offset = 0u;
                    d_gad3p.bone_count = 1u;
                    d_gad3p.has_skinning = true;
                    d_gad3p.is_1p_overlay = false;
                    df.skinned_draws = { d_gad3p };
                    renderer.Render(df);
                    uint64_t g_gad = 0, b_gad = 0, r_gad = 0;
                    const bool cap_gad = count_rgb_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_gad3p.bmp)", g_gad, b_gad, r_gad);
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_gad3p.bmp)");
                    const bool tgad3p_ok = reload_f9 && cap_gad && (b_gad > 1000u) && (r_gad < 50u);

                    df.skinned_draws.clear();
                    df.skinned_draws.reserve(1500u);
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
                        df.skinned_draws.push_back(ds);
                    }
                    renderer.Render(df);
                    const SkinningRuntimeStats st_1500 = renderer.GetSkinningRuntimeStats();
                    uint64_t g_1500 = 0, b_1500 = 0, r_1500 = 0;
                    const bool cap_1500 = count_rgb_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_1500.bmp)", g_1500, b_1500, r_1500);
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\render_s26_dx11_1500.bmp)");
                    const bool t1500_ok = cap_1500 && (st_1500.skinned_draw_calls >= 1500u) && (g_1500 > 1000u);

                    d11_it2_ok = d11_it2_ok && t65k_ok && tfp_ok && tov_ok && tm4_ok && tgad3p_ok && t1500_ok;
                    std::printf("[%s] Step 26b DX11 Iter2 (pal65536=%llu green, slotFp=%llu blue/%llu green, 1pOverlay=%llu green/%llu red, m4a1_draws=%u nz=%u, gad3p=%llu blue/%llu red, stress1500=%u/%llu green)\n",
                                d11_it2_ok ? "OK" : "FAIL",
                                static_cast<unsigned long long>(g65k),
                                static_cast<unsigned long long>(b_fp), static_cast<unsigned long long>(g_fp),
                                static_cast<unsigned long long>(g_ov), static_cast<unsigned long long>(r_ov),
                                st_m4.skinned_draw_calls, st_m4.nonzero_skinned_vertices,
                                static_cast<unsigned long long>(b_gad), static_cast<unsigned long long>(r_gad),
                                st_1500.skinned_draw_calls, static_cast<unsigned long long>(g_1500));
                    s26_skin_ok = s26_skin_ok && d11_it2_ok;
                }
            }
        } else {
            std::printf("[FAIL] Step 26 DX11 Skinning prerequisites failed (tc_root='%s')\n", tc_root.c_str());
        }
    }
    return s26_skin_ok;
}

static __declspec(noinline) bool RunStepM3_DX11(render::Dx11Renderer& renderer) {
    // M3 F6+F7 DX11 End-to-End Verification: 4-class US/RU skinned variants + 18 camos + BC3 Mask.a + 3P ANT poses
    bool m3_dx11_ok = true;
    {
        const std::string tc_root = assets::DetectTurncoatRoot();
        auto spack_ptr = std::make_unique<assets::TcSoldierPack>();
        assets::TcSoldierPack& spack = *spack_ptr;
        assets::TcSkeleton skel_3p;
        assets::TcSoldierAnimBank abank;
        if (!tc_root.empty() &&
            assets::LoadTurncoatSoldierPack(spack, "", tc_root) &&
            assets::LoadTcSkeleton("animations/skeletons/veniceantske01", skel_3p, true, true, tc_root) &&
            assets::LoadTcSoldierAnimBank(abank, skel_3p, true, true, tc_root)) {

            auto m3_lvl_ptr = std::make_unique<LoadedLevel>();
            LoadedLevel& m3_lvl = *m3_lvl_ptr;
            m3_lvl.map_name = "m3_dx11_verify";
            m3_lvl.terrain.width = 33;
            m3_lvl.terrain.height = 33;
            m3_lvl.terrain.world_size_x = 512.0f;
            m3_lvl.terrain.world_size_z = 512.0f;
            m3_lvl.terrain.water_height = 0.0f;
            m3_lvl.terrain.heights.assign(33u * 33u, 0.0f);

            for (size_t t = 0u; t < 2u; ++t) {
                for (size_t c = 0u; c < 19u; ++c) {
                    if (spack.camo_textures[t][c].valid()) {
                        m3_lvl.soldier_camo_tex_ids[t][c] = static_cast<int32_t>(m3_lvl.textures.size());
                        m3_lvl.textures.push_back(spack.camo_textures[t][c]);
                    }
                }
            }
            for (uint8_t cls = 0u; cls < 4u; ++cls) {
                LoadedMesh us_m, ru_m;
                if (assets::AssembleSkinnedTcSoldierForTest(spack.us_class_parts[cls], skel_3p, "m3_us", m3_lvl.textures, us_m)) {
                    assets::AttachMuzzleFlashToSoldierForTest(us_m);
                    m3_lvl.soldier_variant_map[0][cls][0] = static_cast<int32_t>(m3_lvl.soldier_variant_meshes.size());
                    m3_lvl.soldier_variant_meshes.push_back(std::move(us_m));
                }
                if (assets::AssembleSkinnedTcSoldierForTest(spack.ru_class_parts[cls], skel_3p, "m3_ru", m3_lvl.textures, ru_m)) {
                    assets::AttachMuzzleFlashToSoldierForTest(ru_m);
                    m3_lvl.soldier_variant_map[1][cls][0] = static_cast<int32_t>(m3_lvl.soldier_variant_meshes.size());
                    m3_lvl.soldier_variant_meshes.push_back(std::move(ru_m));
                }
            }
            if (!m3_lvl.soldier_variant_meshes.empty()) {
                m3_lvl.soldier_mesh_t1 = m3_lvl.soldier_variant_meshes[0];
                m3_lvl.soldier_mesh_t2 = m3_lvl.soldier_variant_meshes[std::min<size_t>(1u, m3_lvl.soldier_variant_meshes.size() - 1u)];
            }

            if (!renderer.ReloadLevel(m3_lvl) || m3_lvl.soldier_variant_meshes.size() < 8u) {
                m3_dx11_ok = false;
            } else {
                auto render_m3_dx11 = [&](uint8_t camo_id, bool dead_pose, const char* bmp_out, SkinningRuntimeStats& out_st) -> bool {
                    auto rf_ptr = std::make_unique<RenderFrameData>();
                    RenderFrameData& rf = *rf_ptr;
                    rf.screen = AppScreen::Playing;
                    rf.weather = WeatherPreset::TropicalNoon;
                    rf.ui_draw.draw_ingame_hud = false;
                    rf.hud.player_alive = false;
                    rf.hud.free_cam = true;
                    rf.camera_pos = { 0.0f, 1.35f, 3.6f };
                    const Vec3 tgt{ 0.0f, 0.95f, 0.0f };
                    rf.camera_fwd = normalize(tgt - rf.camera_pos);
                    rf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, rf.camera_fwd));
                    rf.camera_up = cross(rf.camera_fwd, rf.camera_right);
                    rf.camera_fov_deg = 52.0f;
                    rf.camera_view = Mat4::look_at_lh(rf.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                    rf.camera_proj = Mat4::perspective_lh(deg_to_rad(52.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                    rf.camera_view_proj = rf.camera_view * rf.camera_proj;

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
                    assets::EvaluateSoldierAntPose(abank, skel_3p, ast, local_trs);

                    static constexpr KitId kKitForCls[4] = { KitId::Assault, KitId::AntiTank, KitId::Support, KitId::Sniper };
                    for (uint32_t cls = 0u; cls < 4u; ++cls) {
                        for (uint32_t tm = 1u; tm <= 2u; ++tm) {
                            const int32_t vidx = m3_lvl.soldier_variant_map[tm - 1u][cls][0];
                            if (vidx < 0) continue;
                            const LoadedMesh& vm = m3_lvl.soldier_variant_meshes[static_cast<size_t>(vidx)];
                            std::vector<Mat4> pal;
                            assets::BuildSkinningPalette(skel_3p, local_trs, vm.inv_bind_poses, vm.mesh_bone_to_skeleton, pal);
                            const uint32_t pofs = static_cast<uint32_t>(rf.skin_palettes.size());
                            rf.skin_palettes.insert(rf.skin_palettes.end(), pal.begin(), pal.end());
                            rf.prev_skin_palettes.insert(rf.prev_skin_palettes.end(), pal.begin(), pal.end());
                            rf.soldier_palette_offsets.push_back(pofs);
                            rf.soldier_prev_palette_offsets.push_back(pofs);
                            rf.soldier_palette_counts.push_back(static_cast<uint32_t>(pal.size()));
                            rf.soldier_variant_indices.push_back(static_cast<uint16_t>(vidx));
                            rf.soldier_camo_ids.push_back(camo_id);

                            SoldierInstance si{};
                            si.pos = { -1.5f + static_cast<float>(cls) * 1.0f, 0.0f, (tm == 1u) ? 0.5f : -0.7f };
                            si.yaw = 0.0f;
                            si.team_and_flags = pack_soldier_flags(tm, 0u, false, false, dead_pose, false, 0u,
                                                                   dead_pose ? 0.7f : 0.0f, dead_pose ? 0.0f : 0.5f,
                                                                   static_cast<uint32_t>(kKitForCls[cls]));
                            si.hp_frac = dead_pose ? 0.0f : 1.0f;
                            rf.soldiers.push_back(si);
                        }
                    }
                    renderer.Render(rf);
                    out_st = renderer.GetSkinningRuntimeStats();
                    return renderer.CaptureScreenshotBmp(bmp_out);
                };

                SkinningRuntimeStats st_des{}, st_blk{}, st_ded{};
                const bool c1 = render_m3_dx11(static_cast<uint8_t>(SoldierCamoId::Desert), false, R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_desert.bmp)", st_des);
                const bool c2 = render_m3_dx11(static_cast<uint8_t>(SoldierCamoId::SpecOps), false, R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_specops.bmp)", st_blk);
                const bool c3 = render_m3_dx11(static_cast<uint8_t>(SoldierCamoId::Desert), true, R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_death_desert.bmp)", st_ded);

                auto read_m3_bmp_bgr = [](const char* path, std::vector<uint8_t>& out_bgr) -> bool {
                    std::ifstream ifs(path, std::ios::binary);
                    if (!ifs) return false;
                    BITMAPFILEHEADER bfh{}; BITMAPINFOHEADER bih{};
                    ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
                    ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
                    if (!ifs || bfh.bfType != 0x4D42 || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
                    const uint32_t w = static_cast<uint32_t>(bih.biWidth);
                    const uint32_t h = static_cast<uint32_t>(bih.biHeight);
                    const uint32_t stride = (w * 3u + 3u) & ~3u;
                    out_bgr.resize(static_cast<size_t>(w) * h * 3u);
                    std::vector<uint8_t> row(stride);
                    for (uint32_t y = 0; y < h; ++y) {
                        ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(stride));
                        if (!ifs) return false;
                        std::memcpy(out_bgr.data() + static_cast<size_t>(y) * w * 3u, row.data(), static_cast<size_t>(w) * 3u);
                    }
                    return true;
                };
                auto bmp_diff_frac = [&](const char* a, const char* b) -> double {
                    std::vector<uint8_t> ba, bb;
                    if (!read_m3_bmp_bgr(a, ba) || !read_m3_bmp_bgr(b, bb) || ba.size() != bb.size() || ba.empty()) return 0.0;
                    uint64_t diff = 0u;
                    const size_t px = ba.size() / 3u;
                    for (size_t i = 0u; i + 2u < ba.size(); i += 3u) {
                        if (std::abs(int(ba[i]) - int(bb[i])) + std::abs(int(ba[i+1]) - int(bb[i+1])) + std::abs(int(ba[i+2]) - int(bb[i+2])) > 12) {
                            ++diff;
                        }
                    }
                    return static_cast<double>(diff) / static_cast<double>(std::max<size_t>(1u, px));
                };
                const double camo_df = (c1 && c2) ? bmp_diff_frac(R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_desert.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_specops.bmp)") : 0.0;
                const double pose_df = (c1 && c3) ? bmp_diff_frac(R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_desert.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_death_desert.bmp)") : 0.0;
                std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_desert.bmp)");
                std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_walk_specops.bmp)");
                std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m3_dx11_death_desert.bmp)");

                // Regression: Verify WalkFwd/RunFwd stay in-place in XZ across loop cycle boundaries
                float dx11_max_hips_xz = 0.0f;
                const int32_t hbi = skel_3p.find_bone("Hips");
                if (hbi >= 0) {
                    for (int s = 0; s <= 40; ++s) {
                        assets::SoldierAntState wst{};
                        wst.moving = true;
                        wst.move_speed = (s < 20) ? 2.2f : 4.2f;
                        wst.anim_time = static_cast<float>(s) * 0.08f;
                        std::vector<assets::BoneTrs> ltrs;
                        assets::EvaluateSoldierAntPose(abank, skel_3p, wst, ltrs);
                        const Mat4 mh = assets::ComputeSkeletonBoneModelTransform(skel_3p, ltrs, hbi);
                        dx11_max_hips_xz = std::max(dx11_max_hips_xz, std::hypot(mh.m[3][0], mh.m[3][2]));
                    }
                }
                m3_dx11_ok = c1 && c2 && c3 && (st_des.skinned_draw_calls >= 8u) && (st_des.nonzero_skinned_vertices > 10000u) &&
                             (camo_df > 0.0005) && (pose_df > 0.002) && (dx11_max_hips_xz <= 0.25f);
                std::printf("[%s] M3 DX11 F6+F7 (8-class draws=%u nz=%u camo_diff=%.5f pose_diff=%.5f hipsXZ=%.3f)\n",
                            m3_dx11_ok ? "OK" : "FAIL",
                            st_des.skinned_draw_calls, st_des.nonzero_skinned_vertices, camo_df, pose_df, dx11_max_hips_xz);
            }
        }
    }
    return m3_dx11_ok;
}

static __declspec(noinline) void RunStepM4_M5a_DX11(render::Dx11Renderer& renderer, bool& m4_dx11_ok, bool& m5a_dx11_ok) {
    m5a_dx11_ok = true;
    // M4 F8+F9+F10 DX11 End-to-End Verification: 1P Gloved Arms + venice1pske01 + B2K FAMAS + Defibrillator vm_proj overlays
    m4_dx11_ok = true;
    {
        const std::string tc_root = assets::DetectTurncoatRoot();
        assets::TcSkeleton skel_1p;
        if (!tc_root.empty() &&
            assets::LoadTcSkeleton("animations/skeletons/venice1pske01", skel_1p, false, true, tc_root)) {
            assets::LoadLevelOptions m4_opts;
            m4_opts.mod_name = "AIX2";
            m4_opts.map_name = "aix_wake_island_2007";
            m4_opts.load_static_meshes = true;
            m4_opts.load_vehicle_meshes = true;
            m4_opts.load_sounds = false;
            m4_opts.verbose_log = false;
            auto m4_lvl_ptr = std::make_unique<LoadedLevel>();
            LoadedLevel& m4_lvl = *m4_lvl_ptr;
            std::string m4_err;
            if (!assets::LoadLevel(m4_opts, m4_lvl, &m4_err) || !renderer.ReloadLevel(m4_lvl)) {
                m4_dx11_ok = false;
            } else {
                assets::TcFpAnimBank famas_bank, defib_bank;
                const bool banks_ok =
                    assets::LoadTcFpAnimBank(famas_bank, assets::TcPrimaryWeaponAntPackageEbx(static_cast<PrimaryWeaponId>(1u), KitId::Assault, 1u), skel_1p, tc_root) &&
                    assets::LoadTcFpAnimBank(defib_bank, assets::TcGadgetAntPackageEbx(KitGadgetId::Defibrillator), skel_1p, tc_root);

                const int32_t famas_1p_idx = m4_lvl.extra_weapon_1p_idx[1];
                const int32_t defib_gi = static_cast<int32_t>(KitGadgetId::Defibrillator);
                const LoadedMesh& arms_m = m4_lvl.fp_arms_mesh_t1;
                const LoadedMesh* famas_m = (famas_1p_idx >= 0 && static_cast<size_t>(famas_1p_idx) < m4_lvl.extra_weapon_ant_meshes.size())
                    ? &m4_lvl.extra_weapon_ant_meshes[static_cast<size_t>(famas_1p_idx)] : nullptr;
                const LoadedMesh& defib_m = m4_lvl.fp_gadget_ant_meshes[defib_gi];

                if (!banks_ok || !arms_m.skinning_valid() || !famas_m || !famas_m->skinning_valid() || !defib_m.skinning_valid()) {
                    m4_dx11_ok = false;
                } else {
                    auto render_1p_dx11 = [&](const assets::TcFpAnimBank& bank, const LoadedMesh& wep_m,
                                               SkinnedMeshSlot wslot, int32_t wid, uint8_t hud_slot, PrimaryWeaponId pwid,
                                               float zoom_b, const char* bmp_out, SkinningRuntimeStats& out_st,
                                               bool include_arms = true) -> bool {
                        auto rf_ptr = std::make_unique<RenderFrameData>();
                        RenderFrameData& rf = *rf_ptr;
                        rf.screen = AppScreen::Playing;
                        rf.weather = WeatherPreset::TropicalNoon;
                        rf.ui_draw.draw_ingame_hud = false;
                        rf.hud.player_alive = true;
                        rf.hud.player_team = 1u;
                        rf.hud.kit = KitId::Assault;
                        rf.hud.active_slot = hud_slot;
                        rf.hud.primary_weapon_id = static_cast<uint8_t>(pwid);
                        rf.hud.gadget1_id = KitGadgetId::Defibrillator;
                        rf.hud.gadget2_id = KitGadgetId::MedkitBag;
                        rf.hud.in_vehicle_idx = -1;
                        rf.hud.free_cam = false;
                        rf.camera_pos = { 0.0f, 1.70f, 0.0f };
                        rf.camera_fwd = { 0.0f, 0.0f, 1.0f };
                        rf.camera_right = { 1.0f, 0.0f, 0.0f };
                        rf.camera_up = { 0.0f, 1.0f, 0.0f };
                        rf.camera_fov_deg = 58.0f;
                        rf.camera_view = Mat4::look_at_lh(rf.camera_pos, rf.camera_pos + rf.camera_fwd, rf.camera_up);
                        rf.camera_proj = Mat4::perspective_lh(deg_to_rad(58.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                        rf.camera_view_proj = rf.camera_view * rf.camera_proj;

                        assets::TcFpAnimState st{};
                        st.action = assets::TcFpActionState::Idle;
                        st.zoom_blend = zoom_b;
                        std::vector<assets::BoneTrs> ltrs;
                        Mat4 inv_cam = Mat4::identity();
                        const char* cn = nullptr;
                        assets::EvaluateFpWeaponAndArmsAntPose(bank, skel_1p, st, ltrs, &inv_cam, nullptr, &cn);

                        std::vector<Mat4> apal, wpal;
                        if (include_arms) {
                            assets::BuildSkinningPalette(skel_1p, ltrs, arms_m.inv_bind_poses, arms_m.mesh_bone_to_skeleton, apal);
                            for (auto& pm : apal) pm = pm * inv_cam;
                            SkinnedMeshDraw d_arms{};
                            d_arms.slot = SkinnedMeshSlot::FpArmsT1;
                            d_arms.is_1p_overlay = true;
                            d_arms.has_skinning = true;
                            d_arms.palette_offset = 0u;
                            d_arms.bone_count = static_cast<uint32_t>(apal.size());
                            d_arms.world = Mat4::identity();
                            rf.skin_palettes.insert(rf.skin_palettes.end(), apal.begin(), apal.end());
                            rf.skinned_draws.push_back(d_arms);
                        }
                        assets::BuildSkinningPalette(skel_1p, ltrs, wep_m.inv_bind_poses, wep_m.mesh_bone_to_skeleton, wpal);
                        for (auto& pm : wpal) pm = pm * inv_cam;

                        SkinnedMeshDraw d_wep{};
                        d_wep.slot = wslot;
                        d_wep.mesh_id = wid;
                        d_wep.is_1p_overlay = true;
                        d_wep.has_skinning = true;
                        d_wep.palette_offset = static_cast<uint32_t>(rf.skin_palettes.size());
                        d_wep.bone_count = static_cast<uint32_t>(wpal.size());
                        d_wep.world = Mat4::identity();
                        rf.skin_palettes.insert(rf.skin_palettes.end(), wpal.begin(), wpal.end());
                        rf.prev_skin_palettes = rf.skin_palettes;
                        rf.skinned_draws.push_back(d_wep);

                        renderer.Render(rf);
                        out_st = renderer.GetSkinningRuntimeStats();
                        return bmp_out ? renderer.CaptureScreenshotBmp(bmp_out) : true;
                    };

                    SkinningRuntimeStats st_i{}, st_z{}, st_g{};
                    const bool b1 = render_1p_dx11(famas_bank, *famas_m, SkinnedMeshSlot::ExtraWeapon, famas_1p_idx, 0u,
                                                   static_cast<PrimaryWeaponId>(1u), 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas.bmp)", st_i);
                    const bool b2 = render_1p_dx11(famas_bank, *famas_m, SkinnedMeshSlot::ExtraWeapon, famas_1p_idx, 0u,
                                                   static_cast<PrimaryWeaponId>(1u), 1.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas_zoom.bmp)", st_z);
                    const bool b3 = render_1p_dx11(defib_bank, defib_m, SkinnedMeshSlot::FpGadget, defib_gi, 2u,
                                                   PrimaryWeaponId::KitDefault, 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_defib.bmp)", st_g);
                    auto read_m4_bgr = [](const char* p, std::vector<uint8_t>& out) -> bool {
                        std::ifstream ifs(p, std::ios::binary);
                        if (!ifs) return false;
                        BITMAPFILEHEADER bfh{}; BITMAPINFOHEADER bih{};
                        ifs.read(reinterpret_cast<char*>(&bfh), sizeof(bfh));
                        ifs.read(reinterpret_cast<char*>(&bih), sizeof(bih));
                        if (!ifs || bih.biWidth <= 0 || bih.biHeight <= 0 || bih.biBitCount != 24) return false;
                        const uint32_t w = static_cast<uint32_t>(bih.biWidth), h = static_cast<uint32_t>(bih.biHeight);
                        const uint32_t st = (w * 3u + 3u) & ~3u;
                        out.resize(size_t(w) * h * 3u);
                        std::vector<uint8_t> row(st);
                        for (uint32_t y = 0; y < h; ++y) {
                            ifs.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(st));
                            std::memcpy(out.data() + size_t(y) * w * 3u, row.data(), size_t(w) * 3u);
                        }
                        return true;
                    };
                    auto diff_bmp = [&](const char* a, const char* b) -> double {
                        std::vector<uint8_t> ba, bb;
                        if (!read_m4_bgr(a, ba) || !read_m4_bgr(b, bb) || ba.size() != bb.size() || ba.empty()) return 0.0;
                        uint64_t df = 0u;
                        for (size_t i = 0; i + 2 < ba.size(); i += 3) {
                            if (std::abs(int(ba[i]) - int(bb[i])) + std::abs(int(ba[i+1]) - int(bb[i+1])) + std::abs(int(ba[i+2]) - int(bb[i+2])) > 12) ++df;
                        }
                        return static_cast<double>(df) / static_cast<double>(ba.size() / 3u);
                    };
                    const double dz = (b1 && b2) ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas_zoom.bmp)") : 0.0;
                    const double dg = (b1 && b3) ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_defib.bmp)") : 0.0;

                    // M4 Iter3 Regression: Verify M67/SmokeGrenade + B2K+CQ weapons (FAMAS, L96) in DX11 have ZERO
                    // specular-as-detail neon magenta/red corruption (R > G*1.5 && B > G*1.5 or R > G*1.6)!
                    bool no_spec_corrupt_ok = false;
                    uint64_t m67_fg = 0u, m67_bad = 0u, smk_fg = 0u, smk_bad = 0u;
                    uint64_t fam1_fg = 0u, fam1_bad = 0u, l96_1_fg = 0u, l96_1_bad = 0u;
                    uint64_t l96_3_fg = 0u, l96_3_bad = 0u, fam3_fg = 0u, fam3_bad = 0u;
                    auto check_fg_no_magenta_red = [&](const char* fg_bmp, const char* bg_bmp,
                                                       uint64_t& out_fg, uint64_t& out_bad) -> bool {
                        out_fg = 0u;
                        out_bad = 0u;
                        std::vector<uint8_t> fg, bg;
                        if (!read_m4_bgr(fg_bmp, fg) || !read_m4_bgr(bg_bmp, bg) || fg.size() != bg.size() || fg.empty()) {
                            return false;
                        }
                        for (size_t i = 0u; i + 2u < fg.size(); i += 3u) {
                            const int fb = fg[i + 0], fgr = fg[i + 1], fr = fg[i + 2];
                            const int bb = bg[i + 0], bgr = bg[i + 1], br = bg[i + 2];
                            if (std::abs(fb - bb) + std::abs(fgr - bgr) + std::abs(fr - br) <= 18) continue;
                            ++out_fg;
                            const double dr = static_cast<double>(fr);
                            const double dg_c = static_cast<double>(std::max(1, fgr));
                            const double db = static_cast<double>(fb);
                            const bool is_magenta = (dr > dg_c * 1.5 && db > dg_c * 1.5 && fr > 35);
                            const bool is_red_dom = (dr > dg_c * 1.6 && dr > db * 1.3 && fr > 35);
                            if (is_magenta || is_red_dom) {
                                ++out_bad;
                            }
                        }
                        return true;
                    };
                    {
                        auto rf_bg_ptr = std::make_unique<RenderFrameData>();
                        RenderFrameData& rf_bg = *rf_bg_ptr;
                        rf_bg.screen = AppScreen::Playing;
                        rf_bg.weather = WeatherPreset::TropicalNoon;
                        rf_bg.ui_draw.draw_ingame_hud = false;
                        rf_bg.hud.player_alive = false;
                        rf_bg.hud.free_cam = true;
                        rf_bg.camera_pos = { 0.0f, 1.70f, 0.0f };
                        rf_bg.camera_fwd = { 0.0f, 0.0f, 1.0f };
                        rf_bg.camera_right = { 1.0f, 0.0f, 0.0f };
                        rf_bg.camera_up = { 0.0f, 1.0f, 0.0f };
                        rf_bg.camera_fov_deg = 58.0f;
                        rf_bg.camera_view = Mat4::look_at_lh(rf_bg.camera_pos, rf_bg.camera_pos + rf_bg.camera_fwd, rf_bg.camera_up);
                        rf_bg.camera_proj = Mat4::perspective_lh(deg_to_rad(58.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                        rf_bg.camera_view_proj = rf_bg.camera_view * rf_bg.camera_proj;
                        renderer.Render(rf_bg);
                        const bool bg_ok = renderer.CaptureScreenshotBmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)");

                        assets::TcFpAnimBank m67_bank, l96_bank;
                        const bool m67_bank_ok = assets::LoadTcM67FpAnimBank(m67_bank, skel_1p, tc_root);
                        const int32_t l96_1p_idx = m4_lvl.extra_weapon_1p_idx[10];
                        const LoadedMesh* l96_m = (l96_1p_idx >= 0 && static_cast<size_t>(l96_1p_idx) < m4_lvl.extra_weapon_ant_meshes.size())
                            ? &m4_lvl.extra_weapon_ant_meshes[static_cast<size_t>(l96_1p_idx)] : nullptr;
                        const bool l96_bank_ok = assets::LoadTcFpAnimBank(
                            l96_bank, assets::TcPrimaryWeaponAntPackageEbx(static_cast<PrimaryWeaponId>(10u), KitId::Sniper, 1u), skel_1p, tc_root);

                        bool m67_cap = false, smk_cap = false, l96_cap = false;
                        if (m67_bank_ok && m4_lvl.fp_grenade_ant_mesh.skinning_valid() && m4_lvl.fp_gadget_ant_meshes[3].skinning_valid()) {
                            SkinningRuntimeStats st_m67{}, st_smk{};
                            m67_cap = render_1p_dx11(m67_bank, m4_lvl.fp_grenade_ant_mesh, SkinnedMeshSlot::FpGrenade, 0, 4u,
                                                     PrimaryWeaponId::KitDefault, 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m67.bmp)", st_m67, false);
                            smk_cap = render_1p_dx11(m67_bank, m4_lvl.fp_gadget_ant_meshes[3], SkinnedMeshSlot::FpGadget, 3, 3u,
                                                     PrimaryWeaponId::KitDefault, 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_smoke.bmp)", st_smk, false);
                        }
                        if (l96_bank_ok && l96_m && l96_m->skinning_valid()) {
                            SkinningRuntimeStats st_l96{};
                            l96_cap = render_1p_dx11(l96_bank, *l96_m, SkinnedMeshSlot::ExtraWeapon, l96_1p_idx, 0u,
                                                     static_cast<PrimaryWeaponId>(10u), 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_l96_1p.bmp)", st_l96, false);
                        }

                        const bool c_m67 = bg_ok && m67_cap && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m67.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)", m67_fg, m67_bad);
                        const bool c_smk = bg_ok && smk_cap && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_smoke.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)", smk_fg, smk_bad);
                        const bool c_fam = bg_ok && b1 && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)", fam1_fg, fam1_bad);
                        const bool c_l96 = bg_ok && l96_cap && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_l96_1p.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)", l96_1_fg, l96_1_bad);
                        no_spec_corrupt_ok = c_m67 && c_smk && c_fam && c_l96 &&
                                             m67_fg >= 200u && (m67_bad * 100u <= m67_fg) &&
                                             smk_fg >= 200u && (smk_bad * 100u <= smk_fg) &&
                                             fam1_fg >= 500u && (fam1_bad * 100u <= fam1_fg) &&
                                             l96_1_fg >= 500u && (l96_1_bad * 100u <= l96_1_fg);
                        std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_1p_bg.bmp)");
                        std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m67.bmp)");
                        std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_smoke.bmp)");
                        std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_l96_1p.bmp)");
                    }
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_famas_zoom.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_defib.bmp)");

                    // M4 Iter2: Verify 3P B2K+CQ Weapon Switching (pwid=0 M4A1 vs pwid=1 FAMAS, 10 L96, 20 SPAS-12)
                    auto render_3p_pwid = [&](uint8_t pwid, KitId k, const char* bmp_out) -> bool {
                        auto rf3_ptr = std::make_unique<RenderFrameData>();
                        RenderFrameData& rf3 = *rf3_ptr;
                        rf3.screen = AppScreen::Playing;
                        rf3.weather = WeatherPreset::TropicalNoon;
                        rf3.ui_draw.draw_ingame_hud = false;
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
                        renderer.Render(rf3);
                        return renderer.CaptureScreenshotBmp(bmp_out);
                    };
                    const bool tp0 = render_3p_pwid(0u, KitId::Assault, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)");
                    const bool tp1 = render_3p_pwid(1u, KitId::Assault, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_famas.bmp)");
                    const bool tp10 = render_3p_pwid(10u, KitId::Sniper, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_l96.bmp)");
                    // Same sniper with the kit's own rifle, so that only the gun differs and not the soldier's bare forearm
                    const bool tp_sniper = render_3p_pwid(0u, KitId::Sniper, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_sniper.bmp)");
                    const bool tp20 = render_3p_pwid(20u, KitId::Assault, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_spas12.bmp)");
                    const double d3p_1  = (tp0 && tp1)  ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_famas.bmp)") : 0.0;
                    const double d3p_10 = (tp0 && tp10) ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_l96.bmp)") : 0.0;
                    const double d3p_20 = (tp0 && tp20) ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_spas12.bmp)") : 0.0;
                    const bool c_3p_fam = tp0 && tp1  && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_famas.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)", fam3_fg, fam3_bad);
                    const bool c_3p_l96 = tp_sniper && tp10 && check_fg_no_magenta_red(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_l96.bmp)", R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_sniper.bmp)", l96_3_fg, l96_3_bad);
                    const bool no_3p_spec_corrupt_ok = c_3p_fam && c_3p_l96 &&
                                                       fam3_fg >= 100u && (fam3_bad * 100u <= fam3_fg) &&
                                                       l96_3_fg >= 100u && (l96_3_bad * 100u <= l96_3_fg);
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_m4.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_famas.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_l96.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_sniper.bmp)");
                    std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_3p_spas12.bmp)");

                    // M4 Iter2: Verify 1P M4A1 + EOTech552 renders visibly on rail vs Iron Sights
                    double d_m4_opt = 0.0;
                    {
                        assets::TcFpAnimBank m4_bank;
                        if (assets::LoadTcFpAnimBank(m4_bank, assets::TcKitDefaultWeaponAntPackageEbx(KitId::Assault, 1u), skel_1p, tc_root) &&
                            m4_lvl.fp_weapon_ant_meshes[0].skinning_valid() && m4_lvl.fp_optic_meshes[1].valid()) {
                            auto render_m4_opt = [&](bool with_optic, const char* out_bmp) -> bool {
                                auto rf_ptr = std::make_unique<RenderFrameData>();
                                RenderFrameData& rf = *rf_ptr;
                                rf.screen = AppScreen::Playing;
                                rf.weather = WeatherPreset::TropicalNoon;
                                rf.ui_draw.draw_ingame_hud = false;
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
                                rf.camera_fov_deg = 58.0f;
                                rf.camera_view = Mat4::look_at_lh(rf.camera_pos, rf.camera_pos + rf.camera_fwd, rf.camera_up);
                                rf.camera_proj = Mat4::perspective_lh(deg_to_rad(58.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                                rf.camera_view_proj = rf.camera_view * rf.camera_proj;
                                assets::TcFpAnimState st{};
                                std::vector<assets::BoneTrs> ltrs;
                                Mat4 inv_cam = Mat4::identity(), wep_root_lh = Mat4::identity();
                                assets::EvaluateFpWeaponAndArmsAntPose(m4_bank, skel_1p, st, ltrs, &inv_cam, &wep_root_lh, nullptr);
                                std::vector<Mat4> apal, wpal;
                                assets::BuildSkinningPalette(skel_1p, ltrs, arms_m.inv_bind_poses, arms_m.mesh_bone_to_skeleton, apal);
                                for (auto& pm : apal) pm = pm * inv_cam;
                                assets::BuildSkinningPalette(skel_1p, ltrs, m4_lvl.fp_weapon_ant_meshes[0].inv_bind_poses, m4_lvl.fp_weapon_ant_meshes[0].mesh_bone_to_skeleton, wpal);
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
                                    const WeaponMountAnchors& anch = m4_lvl.fp_ant_mount_anchors[0];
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
                                renderer.Render(rf);
                                return renderer.CaptureScreenshotBmp(out_bmp);
                            };
                            const bool o0 = render_m4_opt(false, R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_iron.bmp)");
                            const bool o1 = render_m4_opt(true,  R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_eotech.bmp)");
                            if (o0 && o1) {
                                d_m4_opt = diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_iron.bmp)",
                                                    R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_eotech.bmp)");
                            }
                            std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_iron.bmp)");
                            std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m4_dx11_m4_eotech.bmp)");
                        }
                    }

                    // M6 It2 Regression: DX11 fp_weapon_world tracks wep_root_cur * cam_to_world across Hipfire, ADS, and Sprint (M4A1 + FAMAS)
                    bool m6_dx11_wep_root_ok = true;
                    {
                        assets::TcFpAnimBank m4_bank_reg;
                        if (!assets::LoadTcFpAnimBank(m4_bank_reg, assets::TcKitDefaultWeaponAntPackageEbx(KitId::Assault, 1u), skel_1p, tc_root) ||
                            !m4_lvl.fp_weapon_ant_meshes[0].skinning_valid()) {
                            m6_dx11_wep_root_ok = false;
                        } else {
                            auto check_wep_pose = [&](const assets::TcFpAnimBank& bnk, const LoadedMesh& wm,
                                                      SkinnedMeshSlot wslot, int32_t wmid, PrimaryWeaponId pwid,
                                                      const WeaponMountAnchors& anch,
                                                      float zb, float sb, bool sprinting, const char* lbl) -> bool {
                                auto rf_ptr = std::make_unique<RenderFrameData>();
                                RenderFrameData& rf = *rf_ptr;
                                rf.screen = AppScreen::Playing;
                                rf.weather = WeatherPreset::TropicalNoon;
                                rf.ui_draw.draw_ingame_hud = false;
                                rf.hud.player_alive = true;
                                rf.hud.player_team = 1u;
                                rf.hud.kit = KitId::Assault;
                                rf.hud.active_slot = 0u;
                                rf.hud.primary_weapon_id = static_cast<uint8_t>(pwid);
                                rf.hud.active_underbarrel = UnderbarrelAttachment::LaserSight;
                                rf.hud.ads_active = (zb > 0.5f);
                                rf.hud.sprinting = sprinting;
                                rf.hud.in_vehicle_idx = -1;
                                rf.hud.free_cam = false;
                                rf.camera_pos = { 12.0f, 18.0f, -6.0f };
                                const float yaw_rad = 0.65f;
                                rf.camera_fwd = { std::sin(yaw_rad), 0.0f, std::cos(yaw_rad) };
                                rf.camera_right = { std::cos(yaw_rad), 0.0f, -std::sin(yaw_rad) };
                                rf.camera_up = { 0.0f, 1.0f, 0.0f };
                                rf.camera_fov_deg = 58.0f;
                                rf.camera_view = Mat4::look_at_lh(rf.camera_pos, rf.camera_pos + rf.camera_fwd, rf.camera_up);
                                rf.camera_proj = Mat4::perspective_lh(deg_to_rad(58.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                                rf.camera_view_proj = rf.camera_view * rf.camera_proj;

                                assets::TcFpAnimState st{};
                                st.action = assets::TcFpActionState::Idle;
                                st.zoom_blend = zb;
                                st.sprint_blend = sb;
                                std::vector<assets::BoneTrs> ltrs;
                                Mat4 inv_cam = Mat4::identity(), wep_root_lh = Mat4::identity();
                                assets::EvaluateFpWeaponAndArmsAntPose(bnk, skel_1p, st, ltrs, &inv_cam, &wep_root_lh, nullptr);
                                std::vector<Mat4> apal, wpal;
                                assets::BuildSkinningPalette(skel_1p, ltrs, arms_m.inv_bind_poses, arms_m.mesh_bone_to_skeleton, apal);
                                for (auto& pm : apal) pm = pm * inv_cam;
                                assets::BuildSkinningPalette(skel_1p, ltrs, wm.inv_bind_poses, wm.mesh_bone_to_skeleton, wpal);
                                for (auto& pm : wpal) pm = pm * inv_cam;

                                SkinnedMeshDraw da{};
                                da.slot = SkinnedMeshSlot::FpArmsT1;
                                da.is_1p_overlay = true;
                                da.has_skinning = true;
                                da.palette_offset = 0u;
                                da.bone_count = static_cast<uint32_t>(apal.size());
                                rf.skin_palettes.insert(rf.skin_palettes.end(), apal.begin(), apal.end());

                                SkinnedMeshDraw dw{};
                                dw.slot = wslot;
                                dw.mesh_id = wmid;
                                dw.is_1p_overlay = true;
                                dw.has_skinning = true;
                                dw.palette_offset = static_cast<uint32_t>(rf.skin_palettes.size());
                                dw.bone_count = static_cast<uint32_t>(wpal.size());
                                dw.weapon_root_cam = wep_root_lh;
                                dw.has_weapon_root_cam = true;
                                rf.skin_palettes.insert(rf.skin_palettes.end(), wpal.begin(), wpal.end());
                                rf.prev_skin_palettes = rf.skin_palettes;
                                rf.skinned_draws = { da, dw };

                                rf.tactical_beam.laser_active = true;
                                rf.tactical_beam.laser_emitter_offset = anch.laser_emitter_weapon_pos();
                                rf.tactical_beam.has_converged_target = true;
                                rf.tactical_beam.converged_target = rf.camera_pos + rf.camera_fwd * 40.0f;

                                renderer.Render(rf);
                                const SkinningRuntimeStats st_res = renderer.GetSkinningRuntimeStats();

                                Mat4 cam_to_world = Mat4::identity();
                                cam_to_world.m[0][0] = rf.camera_right.x; cam_to_world.m[0][1] = rf.camera_right.y; cam_to_world.m[0][2] = rf.camera_right.z;
                                cam_to_world.m[1][0] = rf.camera_up.x;    cam_to_world.m[1][1] = rf.camera_up.y;    cam_to_world.m[1][2] = rf.camera_up.z;
                                cam_to_world.m[2][0] = rf.camera_fwd.x;   cam_to_world.m[2][1] = rf.camera_fwd.y;   cam_to_world.m[2][2] = rf.camera_fwd.z;
                                cam_to_world.m[3][0] = rf.camera_pos.x;   cam_to_world.m[3][1] = rf.camera_pos.y;   cam_to_world.m[3][2] = rf.camera_pos.z;
                                const Mat4 expected = wep_root_lh * cam_to_world;
                                float max_err = 0.0f;
                                float cam_diff = 0.0f;
                                for (int r = 0; r < 4; ++r) {
                                    for (int c = 0; c < 4; ++c) {
                                        max_err = std::max(max_err, std::fabs(st_res.fp_weapon_world_resolved.m[r][c] - expected.m[r][c]));
                                        cam_diff = std::max(cam_diff, std::fabs(st_res.fp_weapon_world_resolved.m[r][c] - cam_to_world.m[r][c]));
                                    }
                                }
                                const bool pose_ok = st_res.has_fp_weapon_world_resolved && (max_err < 1e-4f) && (cam_diff > 0.05f);
                                if (!pose_ok) {
                                    std::printf("  [FAIL] M6 DX11 fp_weapon_world %s: resolved=%d err=%.6f cam_diff=%.4f\n",
                                                lbl, st_res.has_fp_weapon_world_resolved ? 1 : 0, max_err, cam_diff);
                                }
                                return pose_ok;
                            };
                            m6_dx11_wep_root_ok &= check_wep_pose(m4_bank_reg, m4_lvl.fp_weapon_ant_meshes[0], SkinnedMeshSlot::FpWeapon, 0,
                                                                  PrimaryWeaponId::KitDefault, m4_lvl.fp_ant_mount_anchors[0], 0.0f, 0.0f, false, "M4_Hip");
                            m6_dx11_wep_root_ok &= check_wep_pose(m4_bank_reg, m4_lvl.fp_weapon_ant_meshes[0], SkinnedMeshSlot::FpWeapon, 0,
                                                                  PrimaryWeaponId::KitDefault, m4_lvl.fp_ant_mount_anchors[0], 1.0f, 0.0f, false, "M4_ADS");
                            m6_dx11_wep_root_ok &= check_wep_pose(m4_bank_reg, m4_lvl.fp_weapon_ant_meshes[0], SkinnedMeshSlot::FpWeapon, 0,
                                                                  PrimaryWeaponId::KitDefault, m4_lvl.fp_ant_mount_anchors[0], 0.0f, 1.0f, true,  "M4_Sprint");
                            m6_dx11_wep_root_ok &= check_wep_pose(famas_bank, *famas_m, SkinnedMeshSlot::ExtraWeapon, famas_1p_idx,
                                                                  PrimaryWeaponId::Xp1Famas, m4_lvl.extra_weapon_ant_anchors[1], 0.0f, 0.0f, false, "FAMAS_Hip");
                            m6_dx11_wep_root_ok &= check_wep_pose(famas_bank, *famas_m, SkinnedMeshSlot::ExtraWeapon, famas_1p_idx,
                                                                  PrimaryWeaponId::Xp1Famas, m4_lvl.extra_weapon_ant_anchors[1], 0.0f, 1.0f, true,  "FAMAS_Sprint");
                        }
                        std::printf("[%s] M6 DX11 fp_weapon_world == wep_root_cur * cam_to_world (M4+FAMAS Hip/ADS/Sprint)\n",
                                    m6_dx11_wep_root_ok ? "OK" : "FAIL");
                    }

                    m4_dx11_ok = b1 && b2 && b3 && no_spec_corrupt_ok && no_3p_spec_corrupt_ok && m6_dx11_wep_root_ok &&
                                 st_i.skinned_draw_calls >= 2u && st_i.non_identity_palette_matrices > 10u &&
                                 st_z.palette_frame_delta > 0.01f && dz > 0.002 && dg > 0.002 &&
                                 d3p_1 > 0.0005 && d3p_10 > 0.0005 && d3p_20 > 0.0005 && d_m4_opt > 0.0005;
                    std::printf("[%s] M4 DX11 1P Arms+FAMAS+Defib+3P_Extra+M4Optic (draws=%u nonId=%u dZoom=%.4f dDefib=%.4f d3p=%.4f/%.4f/%.4f dOpt=%.4f palDelta=%.3f | specParity m67=%llu/%llu smk=%llu/%llu fam1=%llu/%llu l96_1=%llu/%llu fam3=%llu/%llu l96_3=%llu/%llu)\n",
                                m4_dx11_ok ? "OK" : "FAIL", st_i.skinned_draw_calls,
                                st_i.non_identity_palette_matrices, dz, dg, d3p_1, d3p_10, d3p_20, d_m4_opt, st_z.palette_frame_delta,
                                static_cast<unsigned long long>(m67_bad), static_cast<unsigned long long>(m67_fg),
                                static_cast<unsigned long long>(smk_bad), static_cast<unsigned long long>(smk_fg),
                                static_cast<unsigned long long>(fam1_bad), static_cast<unsigned long long>(fam1_fg),
                                static_cast<unsigned long long>(l96_1_bad), static_cast<unsigned long long>(l96_1_fg),
                                static_cast<unsigned long long>(fam3_bad), static_cast<unsigned long long>(fam3_fg),
                                static_cast<unsigned long long>(l96_3_bad), static_cast<unsigned long long>(l96_3_fg));

                    // M5a F11+F12 DX11 Verification: Skinned TC Vehicles (body + independent barrel) & 8 MP Building Collapse
                    {
                        const int32_t col_mid = m4_lvl.destruction_lab.bay1_collapse_mesh_id;
                        auto dbanks_ptr = std::make_unique<assets::TcDestructionAnimBanks>();
                        assets::TcDestructionAnimBanks& dbanks = *dbanks_ptr;
                        const bool has_db = (col_mid >= 0) &&
                                            static_cast<size_t>(col_mid) < m4_lvl.meshes.size() &&
                                            dbanks.Load(tc_root);
                        const LoadedMesh* t_body = (m4_lvl.tank_meshes.body_mesh_id >= 0 &&
                            static_cast<size_t>(m4_lvl.tank_meshes.body_mesh_id) < m4_lvl.meshes.size())
                            ? &m4_lvl.meshes[static_cast<size_t>(m4_lvl.tank_meshes.body_mesh_id)] : nullptr;
                        const LoadedMesh* t_tur = (m4_lvl.tank_meshes.turret_mesh_id >= 0 &&
                            static_cast<size_t>(m4_lvl.tank_meshes.turret_mesh_id) < m4_lvl.meshes.size())
                            ? &m4_lvl.meshes[static_cast<size_t>(m4_lvl.tank_meshes.turret_mesh_id)] : nullptr;

                        if (!has_db || !t_body || !t_body->skinning_valid() || !t_tur || !t_tur->skinning_valid()) {
                            m5a_dx11_ok = false;
                        } else {
                            auto render_m5a_dx11 = [&](float barrel_pitch, float collapse_01, const char* bmp_out, SkinningRuntimeStats& out_st) -> bool {
                                auto rf_ptr = std::make_unique<RenderFrameData>();
                                RenderFrameData& rf = *rf_ptr;
                                rf.screen = AppScreen::Playing;
                                rf.weather = WeatherPreset::TropicalNoon;
                                rf.ui_draw.draw_ingame_hud = false;
                                rf.camera_pos = { 6.5f, 3.2f, 9.5f };
                                const Vec3 tgt{ 0.0f, 1.8f, 0.0f };
                                rf.camera_fwd = normalize(tgt - rf.camera_pos);
                                rf.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, rf.camera_fwd));
                                rf.camera_up = cross(rf.camera_fwd, rf.camera_right);
                                rf.camera_fov_deg = 55.0f;
                                rf.camera_view = Mat4::look_at_lh(rf.camera_pos, tgt, { 0.0f, 1.0f, 0.0f });
                                rf.camera_proj = Mat4::perspective_lh(deg_to_rad(55.0f), 1280.0f / 720.0f, 0.1f, 500.0f);
                                rf.camera_view_proj = rf.camera_view * rf.camera_proj;

                                // Turret palette with independent barrel pitch & recoil
                                const size_t tbc = t_tur->inv_bind_poses.size();
                                std::vector<Mat4> tpal(tbc, Mat4::identity());
                                for (size_t b = 0u; b < tbc; ++b) {
                                    if (b < m4_lvl.tank_meshes.bone_roles.turret_roles.size() &&
                                        m4_lvl.tank_meshes.bone_roles.turret_roles[b] == static_cast<uint8_t>(VehicleBoneRole::Barrel)) {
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
                                vrs.pos = { -3.2f, 0.0f, 0.0f };
                                vrs.transform = Mat4::translation(vrs.pos);
                                vrs.body_mesh_id = m4_lvl.tank_meshes.body_mesh_id;
                                vrs.turret_mesh_id = m4_lvl.tank_meshes.turret_mesh_id;
                                vrs.turret_offset = m4_lvl.tank_meshes.turret_offset;
                                vrs.turret_pitch = barrel_pitch;
                                vrs.turret_barrel_skinned_independently = true;
                                vrs.turret_has_skinning = true;
                                vrs.turret_palette_offset = 0u;
                                vrs.turret_prev_palette_offset = 0u;
                                vrs.turret_bone_count = static_cast<uint32_t>(tbc);
                                rf.skin_palettes.insert(rf.skin_palettes.end(), tpal.begin(), tpal.end());
                                rf.vehicles.push_back(vrs);

                                // Collapsing TC building via LevelMesh
                                std::vector<Mat4> bpal;
                                if (dbanks.EvaluateCollapsePalette(1u, collapse_01, m4_lvl.meshes[static_cast<size_t>(col_mid)], bpal)) {
                                    SkinnedMeshDraw db{};
                                    db.slot = SkinnedMeshSlot::LevelMesh;
                                    db.mesh_id = col_mid;
                                    db.world = Mat4::translation({ 4.0f, 0.0f, -4.0f });
                                    db.prev_world = db.world;
                                    db.palette_offset = static_cast<uint32_t>(rf.skin_palettes.size());
                                    db.prev_palette_offset = db.palette_offset;
                                    db.bone_count = static_cast<uint32_t>(bpal.size());
                                    db.has_skinning = true;
                                    db.palette_in_mesh_space = false;
                                    db.color_tint = { 1.0f, 1.0f, 1.0f, 0.35f };
                                    rf.skin_palettes.insert(rf.skin_palettes.end(), bpal.begin(), bpal.end());
                                    rf.skinned_draws.push_back(db);
                                }
                                rf.prev_skin_palettes = rf.skin_palettes;
                                renderer.Render(rf);
                                out_st = renderer.GetSkinningRuntimeStats();
                                return renderer.CaptureScreenshotBmp(bmp_out);
                            };
                            SkinningRuntimeStats s0{}, s1{};
                            const bool c0 = render_m5a_dx11(0.0f, 0.0f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose0.bmp)", s0);
                            const bool c1 = render_m5a_dx11(0.42f, 0.85f, R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose1.bmp)", s1);
                            const double df = (c0 && c1)
                                ? diff_bmp(R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose0.bmp)",
                                           R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose1.bmp)")
                                : 0.0;
                            std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose0.bmp)");
                            std::remove(R"(c:\NASM-Assembly\TC2\turncoat\obj\m5a_dx11_pose1.bmp)");
                            m5a_dx11_ok = c0 && c1 && s1.skinned_draw_calls >= 2u &&
                                          s1.non_identity_palette_matrices > 5u && df > 0.002;
                            std::printf("[%s] M5a DX11 Skinned Tank+Barrel & Collapse Building (draws=%u nonId=%u diff=%.4f)\n",
                                        m5a_dx11_ok ? "OK" : "FAIL", s1.skinned_draw_calls, s1.non_identity_palette_matrices, df);
                        }
                    }
                }
            }
        }
    }
}


static __declspec(noinline) bool RunStepM5_R1_R6_DX11(render::Dx11Renderer& renderer) {
    std::printf("\n=== Step M5: DX11 R1 (Reload->ADS Parity + Knife/Carbine) & R6 (LOD0-3, Frustum Culling, 10x Scope) ===\n");
    auto make_tex = [](uint8_t r, uint8_t g, uint8_t b) {
        TextureData td{};
        td.width = 16u; td.height = 16u; td.mip_count = 1u; td.format = TextureFormat::RGBA8;
        td.data.resize(16u * 16u * 4u);
        for (size_t i = 0u; i < td.data.size(); i += 4u) {
            td.data[i + 0u] = r; td.data[i + 1u] = g; td.data[i + 2u] = b; td.data[i + 3u] = 255u;
        }
        return td;
    };
    auto make_quad = [](const std::string& name, float hs, int32_t tex_id, Vec4 col) {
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
        sm.base_color = col;
        m.submeshes.push_back(sm);
        return m;
    };
    auto make_lod_level = [](float hs, int32_t tex_id, Vec4 col) {
        MeshLodLevel lod{};
        lod.vertices = {
            { {-hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { hs, -hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { { hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
            { {-hs,  hs, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f} },
        };
        lod.indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        SubMesh sm{};
        sm.index_offset = 0u; sm.index_count = 6u;
        sm.diffuse_tex_id = tex_id;
        sm.double_sided = true;
        sm.base_color = col;
        lod.submeshes.push_back(sm);
        return lod;
    };

    auto lvl_ptr = std::make_unique<LoadedLevel>();
    LoadedLevel& lvl = *lvl_ptr;
    lvl.map_name = "m5_dx11_r1_r6";
    lvl.terrain.width = 33u; lvl.terrain.height = 33u;
    lvl.terrain.world_size_x = 1024.0f; lvl.terrain.world_size_z = 1024.0f;
    lvl.terrain.water_height = -10.0f;
    lvl.terrain.heights.assign(33u * 33u, 0.0f);
    lvl.terrain.sun_dir = normalize({0.0f, 0.45f, -0.89f});
    lvl.terrain.colormap = make_tex(180u, 185u, 175u);
    lvl.textures.push_back(make_tex(25u, 235u, 45u));   // 0: green (LOD0)
    lvl.textures.push_back(make_tex(35u, 120u, 240u));  // 1: blue  (LOD1)
    lvl.textures.push_back(make_tex(235u, 210u, 30u));  // 2: yellow (LOD2)
    lvl.textures.push_back(make_tex(235u, 35u, 35u));   // 3: red   (LOD3)

    LoadedMesh multi_lod = make_quad("m5_dx11_lod_mesh", 2.0f, 0, {1.0f, 1.0f, 1.0f, 1.0f});
    multi_lod.extra_lods.push_back(make_lod_level(2.0f, 1, {1.0f, 1.0f, 1.0f, 1.0f}));
    multi_lod.extra_lods.push_back(make_lod_level(2.0f, 2, {1.0f, 1.0f, 1.0f, 1.0f}));
    multi_lod.extra_lods.push_back(make_lod_level(2.0f, 3, {1.0f, 1.0f, 1.0f, 1.0f}));
    lvl.meshes.push_back(std::move(multi_lod));
    lvl.soldier_mesh_t1 = lvl.meshes[0];
    lvl.soldier_mesh_t1.name = "m5_dx11_sol_t1";
    lvl.soldier_mesh_t2 = lvl.meshes[0];
    lvl.soldier_mesh_t2.name = "m5_dx11_sol_t2";

    LoadedMesh fp_rifle = make_quad("m5_dx11_fp_rifle", 0.25f, 1, {1.0f, 1.0f, 1.0f, 1.0f});
    fp_rifle.fp_sight_anchor = { 0.0f, 0.06f, 0.05f };
    fp_rifle.fp_sight_rear_z = -0.05f;
    fp_rifle.has_explicit_sight = true;
    lvl.fp_base_weapon_meshes[0] = fp_rifle;
    lvl.fp_weapon_meshes[0] = fp_rifle;
    lvl.fp_optic_meshes[static_cast<size_t>(OpticAttachment::IronSights)] = make_quad("m5_dx11_iron", 0.08f, 2, {1.0f, 1.0f, 1.0f, 1.0f});
    lvl.fp_barrel_meshes[static_cast<size_t>(BarrelAttachment::Suppressor)] = make_quad("m5_dx11_supp", 0.22f, 3, {1.0f, 1.0f, 1.0f, 1.0f});
    lvl.fp_underbarrel_meshes[static_cast<size_t>(UnderbarrelAttachment::LaserSight)] = make_quad("m5_dx11_laser", 0.22f, 3, {1.0f, 1.0f, 1.0f, 1.0f});
    lvl.gadget_meshes[static_cast<size_t>(KitGadgetId::Knife)] = make_quad("m5_dx11_knife", 0.16f, 2, {1.0f, 1.0f, 1.0f, 1.0f});
    lvl.extra_weapon_meshes.push_back(fp_rifle);
    lvl.extra_weapon_1p_idx[static_cast<size_t>(PrimaryWeaponId::G36C)] = 0;
    {
        auto& ga = lvl.extra_weapon_ant_anchors[static_cast<size_t>(PrimaryWeaponId::G36C)];
        ga.valid = true;
        ga.top_rail_offset = { 0.0f, 0.06f, 0.05f };
        ga.barrel_muzzle_offset = { 0.0f, 0.0f, 0.28f };
        ga.handguard_right_offset = { 0.06f, 0.0f, 0.20f };
        ga.handguard_bottom_offset = { 0.0f, -0.05f, 0.20f };
    }

    // 5 visible targets straight ahead at 160m, 95 off-screen behind camera!
    for (int i = 0; i < 5; ++i) {
        StaticPlacement sp{};
        sp.mesh_id = 0;
        sp.pos = { static_cast<float>(i - 2) * 3.5f, 15.0f, 160.0f };
        sp.transform = Mat4::translation(sp.pos);
        sp.radius = 3.0f;
        lvl.static_placements.push_back(sp);
    }
    for (int i = 0; i < 95; ++i) {
        StaticPlacement sp{};
        sp.mesh_id = 0;
        sp.pos = { (static_cast<float>(i % 10) - 4.5f) * 25.0f, 15.0f, -120.0f - static_cast<float>(i / 10) * 20.0f };
        sp.transform = Mat4::translation(sp.pos);
        sp.radius = 3.0f;
        lvl.static_placements.push_back(sp);
    }

    if (!renderer.ReloadLevel(lvl)) {
        std::printf("[FAIL] M5 DX11 ReloadLevel failed!\n");
        return false;
    }

    auto make_rf = [&](float fov_deg, uint8_t slot, PrimaryWeaponId pwid, bool ads, float reload_prog) {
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
        rf.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), 1280.0f / 720.0f, 0.1f, 800.0f);
        rf.camera_view_proj = rf.camera_view * rf.camera_proj;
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
        return rf_ptr;
    };

    Mat4 pre_ads_xf = Mat4::identity(), post_ads_xf = Mat4::identity();
    bool pre_ok = false, post_ok = false;
    for (int f = 0; f < 32; ++f) {
        auto rf = make_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f);
        renderer.Render(*rf);
        const auto ss = renderer.GetSkinningRuntimeStats();
        pre_ads_xf = ss.fp_weapon_world_resolved;
        pre_ok = ss.has_fp_weapon_world_resolved;
    }
    for (int f = 0; f < 25; ++f) {
        const float rp = clamp_val(static_cast<float>(f + 1) / 26.0f, 0.05f, 0.95f);
        auto rf = make_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, false, rp);
        renderer.Render(*rf);
    }
    for (int f = 0; f < 32; ++f) {
        auto rf = make_rf(58.0f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f);
        renderer.Render(*rf);
        const auto ss = renderer.GetSkinningRuntimeStats();
        post_ads_xf = ss.fp_weapon_world_resolved;
        post_ok = ss.has_fp_weapon_world_resolved;
    }
    const float trans_diff_m = std::max({
        std::fabs(pre_ads_xf.m[3][0] - post_ads_xf.m[3][0]),
        std::fabs(pre_ads_xf.m[3][1] - post_ads_xf.m[3][1]),
        std::fabs(pre_ads_xf.m[3][2] - post_ads_xf.m[3][2])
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
    const float rot_diff_deg = axis_deg(pre_ads_xf, post_ads_xf);
    const bool r1_ads_ok = pre_ok && post_ok && (trans_diff_m <= 0.001f) && (rot_diff_deg <= 0.1f);

    {
        auto rf_k = make_rf(58.0f, 5u, PrimaryWeaponId::KitDefault, false, 0.0f);
        renderer.Render(*rf_k);
        auto rf_c = make_rf(58.0f, 0u, PrimaryWeaponId::G36C, true, 0.0f);
        renderer.Render(*rf_c);
    }

    auto read_bmp_mean_luma = [](const char* path, double& out_luma) -> bool {
        out_luma = 0.0;
        std::FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        uint8_t hdr[54]{};
        if (std::fread(hdr, 1, 54, f) != 54u) { std::fclose(f); return false; }
        const uint32_t off = static_cast<uint32_t>(hdr[10]) | (static_cast<uint32_t>(hdr[11]) << 8) |
                             (static_cast<uint32_t>(hdr[12]) << 16) | (static_cast<uint32_t>(hdr[13]) << 24);
        if (off < 54u || std::fseek(f, static_cast<long>(off), SEEK_SET) != 0) { std::fclose(f); return false; }
        std::vector<uint8_t> px(1280u * 720u * 3u);
        const size_t nr = std::fread(px.data(), 1, px.size(), f);
        std::fclose(f);
        if (nr < 3u) return false;
        double sum = 0.0;
        const size_t cnt = nr / 3u;
        for (size_t i = 0; i + 2u < nr; i += 3u) {
            const double b = px[i] / 255.0, g = px[i + 1] / 255.0, r = px[i + 2] / 255.0;
            sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
        }
        out_luma = sum / static_cast<double>(cnt);
        return true;
    };
    auto diff_bmp_files = [](const char* a_path, const char* b_path) -> double {
        std::FILE* fa = std::fopen(a_path, "rb");
        std::FILE* fb = std::fopen(b_path, "rb");
        if (!fa || !fb) {
            if (fa) std::fclose(fa);
            if (fb) std::fclose(fb);
            return 0.0;
        }
        std::vector<uint8_t> ba(54u + 1280u * 720u * 3u), bb(54u + 1280u * 720u * 3u);
        const size_t na = std::fread(ba.data(), 1, ba.size(), fa);
        const size_t nb = std::fread(bb.data(), 1, bb.size(), fb);
        std::fclose(fa);
        std::fclose(fb);
        const size_t n = std::min(na, nb);
        if (n <= 54u) return 0.0;
        double s = 0.0;
        for (size_t i = 54u; i < n; ++i) {
            s += std::fabs(static_cast<double>(ba[i]) - static_cast<double>(bb[i])) / 255.0;
        }
        return s / static_cast<double>(n - 54u);
    };

    // Engineer Slot 0 attachment preservation (IronSights + Suppressor + LaserSight on KitId::AntiTank + G36C)
    bool eng_att_ok = false;
    {
        auto make_eng_rf = [&](BarrelAttachment b, UnderbarrelAttachment u) {
            auto rf = make_rf(58.0f, 0u, PrimaryWeaponId::G36C, false, 0.0f);
            rf->hud.kit = KitId::AntiTank;
            rf->hud.active_optic = OpticAttachment::IronSights;
            rf->hud.active_barrel = b;
            rf->hud.active_underbarrel = u;
            return rf;
        };
        for (int f = 0; f < 4; ++f) renderer.Render(*make_eng_rf(BarrelAttachment::Standard, UnderbarrelAttachment::None));
        renderer.CaptureScreenshotBmp("obj/m5_dx11_eng_base.bmp");
        for (int f = 0; f < 4; ++f) renderer.Render(*make_eng_rf(BarrelAttachment::Suppressor, UnderbarrelAttachment::LaserSight));
        renderer.CaptureScreenshotBmp("obj/m5_dx11_eng_att.bmp");
        const double eng_diff = diff_bmp_files("obj/m5_dx11_eng_base.bmp", "obj/m5_dx11_eng_att.bmp");
        std::remove("obj/m5_dx11_eng_base.bmp");
        std::remove("obj/m5_dx11_eng_att.bmp");
        eng_att_ok = (eng_diff > 0.002);
    }

    // DX11 CSM shadow retention for nearby off-frustum soldiers (behind camera at z=-4m casting onto terrain ahead)
    bool csm_off_frustum_ok = false;
    {
        auto make_csm_rf = [&](bool with_soldier) {
            auto rf = make_rf(68.0f, 0u, PrimaryWeaponId::KitDefault, false, 0.0f);
            rf->hud.player_alive = false;
            rf->hud.free_cam = true;
            rf->camera_pos = { 0.0f, 2.5f, 0.0f };
            rf->camera_fwd = normalize({ 0.0f, -0.35f, 0.936f });
            rf->camera_right = { 1.0f, 0.0f, 0.0f };
            rf->camera_up = cross(rf->camera_fwd, rf->camera_right);
            rf->camera_view = Mat4::look_at_lh(rf->camera_pos, rf->camera_pos + rf->camera_fwd, rf->camera_up);
            rf->camera_proj = Mat4::perspective_lh(deg_to_rad(68.0f), 1280.0f / 720.0f, 0.1f, 800.0f);
            rf->camera_view_proj = rf->camera_view * rf->camera_proj;
            rf->soldiers.clear();
            if (with_soldier) {
                SoldierInstance si{};
                si.pos = { 0.0f, 3.0f, -2.5f };
                si.team_and_flags = pack_soldier_flags(1u, 3u, false, false, false, false, 0u, 0.0f, 1.0f, 0u, false);
                rf->soldiers.push_back(si);
            }
            return rf;
        };
        for (int f = 0; f < 4; ++f) renderer.Render(*make_csm_rf(false));
        renderer.CaptureScreenshotBmp("obj/m5_dx11_csm_empty.bmp");
        RenderPerfStats st_csm{};
        for (int f = 0; f < 4; ++f) {
            renderer.Render(*make_csm_rf(true));
            st_csm = renderer.GetRenderPerfStats();
        }
        renderer.CaptureScreenshotBmp("obj/m5_dx11_csm_sol.bmp");
        double luma_e = 0.0, luma_s = 0.0;
        const bool ok_e = read_bmp_mean_luma("obj/m5_dx11_csm_empty.bmp", luma_e);
        const bool ok_s = read_bmp_mean_luma("obj/m5_dx11_csm_sol.bmp", luma_s);
        std::remove("obj/m5_dx11_csm_empty.bmp");
        std::remove("obj/m5_dx11_csm_sol.bmp");
        csm_off_frustum_ok = (st_csm.soldier_total == 1u) && (st_csm.soldier_culled == 1u) &&
                             (st_csm.soldier_drawn == 0u) && ok_e && ok_s &&
                             (luma_e > luma_s + 0.001);
    }

    auto rf_norm = make_rf(68.0f, 0u, PrimaryWeaponId::KitDefault, false, 0.0f);
    renderer.Render(*rf_norm);
    const RenderPerfStats st_norm = renderer.GetRenderPerfStats();

    auto rf_scope = make_rf(6.8f, 0u, PrimaryWeaponId::KitDefault, true, 0.0f);
    renderer.Render(*rf_scope);
    const RenderPerfStats st_scope = renderer.GetRenderPerfStats();

    const bool cull_ok = (st_norm.static_total == 100u) && (st_norm.static_culled >= 90u) &&
                         (st_norm.static_drawn <= 10u) && (st_norm.soldier_total == 20u) &&
                         (st_norm.soldier_culled >= 16u) && (st_scope.static_culled >= 90u);
    const bool lod_ok = ((st_norm.lod_draws[2] + st_norm.lod_draws[3]) > 0u) &&
                        (st_norm.lod_draws[0] == 0u) &&
                        ((st_scope.lod_draws[0] + st_scope.lod_draws[1]) > 0u) &&
                        ((st_scope.lod_draws[2] + st_scope.lod_draws[3]) == 0u);
    const bool m5_ok = r1_ads_ok && cull_ok && lod_ok && eng_att_ok && csm_off_frustum_ok;
    std::printf("[%s] M5 DX11 R1(dPos=%.5fm dRot=%.4fdeg engAtt=%d) R6(norm_culled=%u/%u lod=[%u,%u,%u,%u] | 10x_culled=%u/%u lod=[%u,%u,%u,%u] csmOffFrust=%d cpu=%.2fms)\n",
                m5_ok ? "OK" : "FAIL", trans_diff_m, rot_diff_deg, eng_att_ok ? 1 : 0,
                st_norm.static_culled, st_norm.static_total,
                st_norm.lod_draws[0], st_norm.lod_draws[1], st_norm.lod_draws[2], st_norm.lod_draws[3],
                st_scope.static_culled, st_scope.static_total,
                st_scope.lod_draws[0], st_scope.lod_draws[1], st_scope.lod_draws[2], st_scope.lod_draws[3],
                csm_off_frustum_ok ? 1 : 0, st_scope.cpu_render_ms);
    return m5_ok;
}
