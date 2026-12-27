#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "hud_geometry.h"

#include "../core/game_state.h"
#include "../core/types.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::assets {
struct TcUiAssetPack;
}

namespace turncoat::render {

class TcHud;

class HudRenderer {
public:
    HudRenderer();
    ~HudRenderer();

    bool Init(
        ID3D11Device* device,
        const LoadedLevel& level,
        ID3D11VertexShader* hud_vs,
        ID3D11PixelShader* hud_ps,
        ID3D11InputLayout* hud_layout,
        ID3D11SamplerState* point_sampler,
        ID3D11SamplerState* linear_sampler,
        ID3D11BlendState* alpha_blend,
        ID3D11DepthStencilState* no_depth,
        ID3D11RasterizerState* no_cull);

    // API-agnostic CPU-only mode for DirectX 12 Ultimate (shares 100% of TC2/TC HUD & UI layout!)
    void InitCpuOnly(const LoadedLevel& level);
    void SetUiAssetPack(const assets::TcUiAssetPack& pack);
    void SetTerrainWorldSize(float world_x, float world_z);
    static void BuildMinimapRGBA8(
        const TerrainData& terrain,
        float terrain_world_x,
        float terrain_world_z,
        uint32_t map_size,
        std::vector<uint8_t>& out_rgba);
    void BuildFrameGeometry(
        uint32_t screen_w,
        uint32_t screen_h,
        const RenderFrameData& frame,
        HudFrameGeometry& out_geom);

    void RebuildMinimap(ID3D11Device* device, const LoadedLevel& level);

    void Render(
        ID3D11DeviceContext* ctx,
        uint32_t screen_w,
        uint32_t screen_h,
        const RenderFrameData& frame);

    void Shutdown();

    // TC HUD textures for the DX12 backend (the DX11 path uploads them itself). Null without TC's UI.
    HudDynamicTexture* TcAtlas();
    HudDynamicTexture* TcMap();

private:
    struct HudCB {
        float inv_w;
        float inv_h;
        float pad0;
        float pad1;
    };

    void PushQuad(
        float x0, float y0, float x1, float y1,
        float u0, float v0, float u1, float v1,
        const Vec4& col);

    void PushRect(float x, float y, float w, float h, const Vec4& col);
    void PushRectOutline(float x, float y, float w, float h, float thick, const Vec4& col);
    void PushLine(float x0, float y0, float x1, float y1, float thick, const Vec4& col);
    void PushDashedLine(
        float x0, float y0, float x1, float y1,
        float dash_len, float gap_len, float thick, const Vec4& col);
    void PushTri(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& col);
    void PushCircleOutline(float cx, float cy, float radius, float thick, int segments, const Vec4& col);
    void PushText(float x, float y, float scale, const std::string& text, const Vec4& col, bool shadow = true);
    void PushPlainText(float x, float y, float scale, const std::string& text, const Vec4& col, bool shadow);
    void PushVectorSpriteFallback(float x, float y, float w, float h, TcUiSpriteId sprite, const Vec4& tint, uint8_t fallback_shape);
    void PushSprite(ID3D11DeviceContext* ctx, float x, float y, float w, float h, TcUiSpriteId sprite, const Vec4& tint, uint8_t fallback_shape);
    void PushTacticalCursor(float x, float y, const Vec4& accent);
    void PushTacticalMapCommanderOverlays(
        float mx, float my, float mw, float mh,
        const RenderFrameData& frame,
        bool show_labels);
    void PushTacticalMapOverlay(const UiDrawCmd& cmd, const RenderFrameData& frame);

    void RenderInGameHud(
        ID3D11DeviceContext* ctx,
        float W,
        float H,
        const RenderFrameData& frame);

    void RenderFlightHud(
        float W,
        float H,
        float top_safe_y,
        float bottom_left_panel_top_y,
        const RenderFrameData& frame,
        float U = 1.0f);

    void RenderBinocularView(
        float W,
        float H,
        const RenderFrameData& frame,
        float U);

    void RenderSniperScope(
        float W,
        float H,
        const RenderFrameData& frame,
        float U = 1.0f);

    void RenderGunnerTadsHud(
        float W,
        float H,
        float top_safe_y,
        const RenderFrameData& frame,
        float U = 1.0f);

    void RenderTvMissileHud(
        float W,
        float H,
        float top_safe_y,
        const RenderFrameData& frame,
        float U = 1.0f);

    void RenderAiInspectorPanel(
        float x,
        float y,
        float w,
        float h,
        const TacticalAiHudSnapshot& ai);

    void DrawTcScanlines(float x, float y, float w, float h, float U);
    void DrawTcCornerBrackets(float x, float y, float w, float h, float len, float thick, const Vec4& col);

    void RenderUiDrawList(
        ID3D11DeviceContext* ctx,
        const RenderFrameData& frame);

    void FlushBatch(ID3D11DeviceContext* ctx, HudTextureKind tex_kind);
    void BuildMinimapTexture(ID3D11Device* device, const LoadedLevel& level);
    void FlushTc(ID3D11DeviceContext* ctx);
    void RenderCommon(ID3D11DeviceContext* ctx, float W, float H, const RenderFrameData& frame);

    Microsoft::WRL::ComPtr<ID3D11Buffer> vb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> font_srv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> minimap_srv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ui_atlas_srv_;

    // TC maps: TC's own HUD and menu look, with textures filled while the game runs.
    struct DynamicTex {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t generation = 0u;
    };
    void SyncDynamicTexture(ID3D11DeviceContext* ctx, HudDynamicTexture& src, DynamicTex& dst);
    std::unique_ptr<TcHud> tc_;
    DynamicTex tc_atlas_tex_;
    DynamicTex tc_map_tex_;

    struct HudUiSpriteUv {
        float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
        bool loaded = false;
    };
    std::array<HudUiSpriteUv, static_cast<size_t>(TcUiSpriteId::Count)> ui_sprites_{};

    // Borrowed pipeline states owned by Dx11Renderer
    ID3D11VertexShader* hud_vs_ = nullptr;
    ID3D11PixelShader* hud_ps_ = nullptr;
    ID3D11InputLayout* hud_layout_ = nullptr;
    ID3D11SamplerState* point_sampler_ = nullptr;
    ID3D11SamplerState* linear_sampler_ = nullptr;
    ID3D11BlendState* alpha_blend_ = nullptr;
    ID3D11DepthStencilState* no_depth_ = nullptr;
    ID3D11RasterizerState* no_cull_ = nullptr;

    float terrain_world_x_ = 1024.0f;
    float terrain_world_z_ = 1024.0f;
    MinimapWorldBounds level_minimap_bounds_{};
    bool has_minimap_cpu_ = false;
    HudFrameGeometry* record_geom_ = nullptr;

    std::vector<HudVertex> verts_;
    static constexpr uint32_t kMaxHudVertices = 262144; // Supports 10,000+ live dots + full menus & tactical map
};

} // namespace turncoat::render
