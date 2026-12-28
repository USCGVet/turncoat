#include "hud_renderer.h"
#include "tc_hud.h"
#include "hud_font.h"
#include "../assets/tc_turncoat_loader.h"
#include "../core/tc_side_colors.h"
#include "../core/load_clock.h"
#include "../core/tc_ui_cost.h"
#include "../core/tc_ui_theme.h"
#include "../input/key_bindings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace turncoat::render {

namespace {

// As wide as PushText draws it, with the player's own keys
float MeasureUiTextWidth(std::string_view text, float scale) {
    if (text.find_first_of("[{") == std::string_view::npos) return turncoat::MeasureUiTextWidth(text, scale);
    return turncoat::MeasureUiTextWidth(input::TheKeys().Prompts(text), scale);
}

// Solid white UV coordinate inside glyph 127 (col 15, row 5 of 16x6 atlas)
constexpr float kWhiteU = (15.5f / 16.0f);
constexpr float kWhiteV = (5.5f / 6.0f);

// TC Turncoat team colors: Friendly Cyan-Blue vs Enemy Red-Orange
inline Vec4 TeamColor(int32_t team, float alpha = 1.0f) {
    if (team == 1) return TcWithAlpha(kTcFriendlyBlue, alpha);
    if (team == 2) return TcEnemyTint(TcWithAlpha(kTcEnemyRedOrange, alpha));
    return {0.76f, 0.82f, 0.88f, alpha};
}

inline MinimapWorldBounds ResolveMapBounds(
    const RenderFrameData& frame,
    const MinimapWorldBounds& fallback_bounds,
    float world_x,
    float world_z)
{
    if (frame.minimap_bounds.valid()) return frame.minimap_bounds;
    if (fallback_bounds.valid()) return fallback_bounds;
    return { -world_x * 0.5f, world_x * 0.5f, -world_z * 0.5f, world_z * 0.5f };
}

inline std::string FormatInt(int64_t v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
    return buf;
}

inline std::string CleanCpShortName(const std::string& raw, size_t idx) {
    if (raw.empty()) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "FLAG %c", static_cast<char>('A' + (idx % 26)));
        return buf;
    }
    // Strip common TC2 prefixes like "cpname_wake_64_" or "CP_64_"
    std::string s = raw;
    auto strip_prefix = [&](const char* pfx) {
        size_t len = std::strlen(pfx);
        if (s.size() > len) {
            bool match = true;
            for (size_t i = 0; i < len; ++i) {
                if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(pfx[i]))) {
                    match = false;
                    break;
                }
            }
            if (match) s = s.substr(len);
        }
    };
    strip_prefix("cpname_");
    strip_prefix("cp_");
    // Strip trailing parentheticals like "US DEPLOY (PARK)" so short labels never clip mid-paren
    const size_t paren = s.find('(');
    if (paren != std::string::npos && paren >= 3u) {
        s.resize(paren);
    }
    for (char& c : s) {
        if (c == '_') c = ' ';
        else c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    // Trim leading/trailing spaces
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();

    // Concise clean names (<= 11 chars, zero mid-word truncation)
    if (s == "LOCKERS / METRO" || s.find("LOCKERS") != std::string::npos) {
        s = "LOCKERS";
    } else if (s == "CAFE / STREET" || s.find("CAFE / ST") != std::string::npos) {
        s = "CAFE ST";
    } else if (s == "US PARK HQ") {
        s = "US PARK";
    } else if (s == "RU STREET HQ") {
        s = "RU STREET";
    } else if (s == "TICKET HALL") {
        s = "TICKET HALL";
    } else if (s.size() > 11u) {
        const size_t slash = s.find('/');
        if (slash != std::string::npos && slash >= 3u) {
            s.resize(slash);
            while (!s.empty() && s.back() == ' ') s.pop_back();
        }
        if (s.size() > 11u && s.size() > 3u && s.compare(s.size() - 3u, 3u, " HQ") == 0) {
            s.resize(s.size() - 3u);
        }
        if (s.size() > 11u) {
            const size_t sp = s.rfind(' ', 11u);
            if (sp != std::string::npos && sp >= 4u) {
                s.resize(sp);
            } else {
                s.resize(11u);
            }
            while (!s.empty() && s.back() == ' ') s.pop_back();
        }
    }
    if (s.empty()) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "FLAG %c", static_cast<char>('A' + (idx % 26)));
        return buf;
    }
    return s;
}

inline void FormatCpBadgeText(
    const std::vector<ControlPointState>& cps,
    size_t idx,
    char out_buf[4],
    bool& out_is_hq)
{
    const auto& cp = cps[idx];
    out_is_hq = cp.unable_to_change_team;
    if (out_is_hq) {
        if (cp.owner_team == 1) {
            std::snprintf(out_buf, 4, "US");
        } else if (cp.owner_team == 2) {
            std::snprintf(out_buf, 4, "RU");
        } else {
            std::string lo = cp.name;
            for (char& c : lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (lo.find("ru") != std::string::npos || lo.find("opfor") != std::string::npos || lo.find("mec") != std::string::npos) {
                std::snprintf(out_buf, 4, "RU");
            } else if (lo.find("us") != std::string::npos) {
                std::snprintf(out_buf, 4, "US");
            } else {
                std::snprintf(out_buf, 4, "HQ");
            }
        }
        return;
    }
    size_t cap_ord = 0u;
    for (size_t j = 0u; j < idx; ++j) {
        if (!cps[j].unable_to_change_team) ++cap_ord;
    }
    out_buf[0] = static_cast<char>('A' + (cap_ord % 26u));
    out_buf[1] = '\0';
}

inline std::string FitHudText(std::string_view s, float max_w, float scale) {
    if (max_w <= 2.0f || scale <= 0.01f || s.empty()) return {};
    if (MeasureUiTextWidth(s, scale) <= max_w) return std::string(s);
    std::string out(s);
    while (out.size() > 1u && MeasureUiTextWidth(out + "..", scale) > max_w) {
        out.pop_back();
    }
    if (out.size() > 1u) {
        out += "..";
    } else if (MeasureUiTextWidth(out, scale) > max_w) {
        out.clear();
    }
    return out;
}

} // namespace

HudRenderer::HudRenderer() = default;
HudRenderer::~HudRenderer() = default;

HudDynamicTexture* HudRenderer::TcAtlas() { return tc_ ? &tc_->canvas().atlas() : nullptr; }
HudDynamicTexture* HudRenderer::TcMap() { return tc_ ? &tc_->map_texture() : nullptr; }

bool HudRenderer::Init(
    ID3D11Device* device,
    const LoadedLevel& level,
    ID3D11VertexShader* hud_vs,
    ID3D11PixelShader* hud_ps,
    ID3D11InputLayout* hud_layout,
    ID3D11SamplerState* point_sampler,
    ID3D11SamplerState* linear_sampler,
    ID3D11BlendState* alpha_blend,
    ID3D11DepthStencilState* no_depth,
    ID3D11RasterizerState* no_cull)
{
    if (!device) return false;
    Shutdown();

    hud_vs_ = hud_vs;
    hud_ps_ = hud_ps;
    hud_layout_ = hud_layout;
    point_sampler_ = point_sampler;
    linear_sampler_ = linear_sampler;
    alpha_blend_ = alpha_blend;
    no_depth_ = no_depth;
    no_cull_ = no_cull;

    terrain_world_x_ = std::max(64.0f, level.terrain.world_size_x);
    terrain_world_z_ = std::max(64.0f, level.terrain.world_size_z);
    level_minimap_bounds_ = level.minimap_bounds;

    // Dynamic vertex buffer for all HUD primitives, menus, tactical map & 4,000-10,000 dots
    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = kMaxHudVertices * sizeof(HudVertex);
    vbd.Usage = D3D11_USAGE_DYNAMIC;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&vbd, nullptr, &vb_))) return false;

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(HudCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbd, nullptr, &cb_))) return false;

    // Upload 1024x384 high-DPI condensed font atlas with full mipmap chain (1024x384 .. 16x6)
    uint32_t fw = 0, fh = 0;
    std::vector<std::vector<uint8_t>> mips;
    BuildFontAtlasMipsRGBA8(fw, fh, mips);
    if (mips.empty()) return false;

    D3D11_TEXTURE2D_DESC fdesc{};
    fdesc.Width = fw;
    fdesc.Height = fh;
    fdesc.MipLevels = static_cast<UINT>(mips.size());
    fdesc.ArraySize = 1;
    fdesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    fdesc.SampleDesc.Count = 1;
    fdesc.Usage = D3D11_USAGE_IMMUTABLE;
    fdesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA fdata[8]{};
    uint32_t mw = fw;
    for (size_t mi = 0; mi < mips.size() && mi < 8u; ++mi) {
        fdata[mi].pSysMem = mips[mi].data();
        fdata[mi].SysMemPitch = mw * 4u;
        mw = std::max(1u, mw / 2u);
    }

    Microsoft::WRL::ComPtr<ID3D11Texture2D> font_tex;
    if (FAILED(device->CreateTexture2D(&fdesc, fdata, &font_tex))) return false;
    if (FAILED(device->CreateShaderResourceView(font_tex.Get(), nullptr, &font_srv_))) return false;

    BuildMinimapTexture(device, level);

    // Wave B.2 (R1.4): Load authentic TC UI texture atlas (or leave ui_atlas_srv_ null for crisp vector fallback)
    assets::TcUiAssetPack ui_pack;
    LoadClock::Steps steps;
    steps.Next("signs");
    if (assets::LoadTurncoatUiAssets(ui_pack) && ui_pack.atlas_rgba8.valid()) {
        const auto& atlas = ui_pack.atlas_rgba8;
        const UINT mip_cnt = static_cast<UINT>(std::min<size_t>(atlas.mips.size(), 12u));
        if (mip_cnt > 0u) {
            D3D11_TEXTURE2D_DESC udesc{};
            udesc.Width = atlas.width;
            udesc.Height = atlas.height;
            udesc.MipLevels = mip_cnt;
            udesc.ArraySize = 1;
            udesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            udesc.SampleDesc.Count = 1;
            udesc.Usage = D3D11_USAGE_IMMUTABLE;
            udesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

            D3D11_SUBRESOURCE_DATA udata[12]{};
            bool mips_ok = true;
            for (UINT mi = 0u; mi < mip_cnt; ++mi) {
                const auto& m = atlas.mips[mi];
                if (static_cast<size_t>(m.data_offset) + m.data_size > atlas.data.size()) {
                    mips_ok = false;
                    break;
                }
                udata[mi].pSysMem = atlas.data.data() + m.data_offset;
                udata[mi].SysMemPitch = m.row_pitch;
            }
            Microsoft::WRL::ComPtr<ID3D11Texture2D> ui_tex;
            if (mips_ok && SUCCEEDED(device->CreateTexture2D(&udesc, udata, &ui_tex))) {
                device->CreateShaderResourceView(ui_tex.Get(), nullptr, &ui_atlas_srv_);
            }
        }
        SetUiAssetPack(ui_pack);
    }

    steps.Next("menus and signs of TC");
    tc_ = TcHud::Create(level);
    verts_.reserve(65536);
    return true;
}

void HudRenderer::SetUiAssetPack(const assets::TcUiAssetPack& pack) {
    ui_sprites_.fill(HudUiSpriteUv{});
    const size_t n = std::min(ui_sprites_.size(), pack.sprites.size());
    for (size_t i = 0u; i < n; ++i) {
        ui_sprites_[i].u0 = pack.sprites[i].u0;
        ui_sprites_[i].v0 = pack.sprites[i].v0;
        ui_sprites_[i].u1 = pack.sprites[i].u1;
        ui_sprites_[i].v1 = pack.sprites[i].v1;
        ui_sprites_[i].loaded = pack.sprites[i].loaded;
    }
}

void HudRenderer::InitCpuOnly(const LoadedLevel& level) {
    Shutdown();
    terrain_world_x_ = std::max(64.0f, level.terrain.world_size_x);
    terrain_world_z_ = std::max(64.0f, level.terrain.world_size_z);
    level_minimap_bounds_ = level.minimap_bounds;
    has_minimap_cpu_ = true;
    tc_ = TcHud::Create(level);
    verts_.reserve(65536);
}

void HudRenderer::SetTerrainWorldSize(float world_x, float world_z) {
    terrain_world_x_ = std::max(64.0f, world_x);
    terrain_world_z_ = std::max(64.0f, world_z);
}

void HudRenderer::RebuildMinimap(ID3D11Device* device, const LoadedLevel& level) {
    if (!device) return;
    terrain_world_x_ = std::max(64.0f, level.terrain.world_size_x);
    terrain_world_z_ = std::max(64.0f, level.terrain.world_size_z);
    level_minimap_bounds_ = level.minimap_bounds;
    BuildMinimapTexture(device, level);
}

void HudRenderer::BuildMinimapRGBA8(
    const TerrainData& terrain,
    float terrain_world_x,
    float terrain_world_z,
    uint32_t map_size,
    std::vector<uint8_t>& out_rgba)
{
    const uint32_t kMapSize = std::max<uint32_t>(64u, map_size);
    const float safe_wx = std::max(64.0f, terrain_world_x);
    const float safe_wz = std::max(64.0f, terrain_world_z);
    out_rgba.assign(static_cast<size_t>(kMapSize) * kMapSize * 4u, 255u);

    const bool has_rgba_color =
        terrain.colormap.valid() &&
        (terrain.colormap.format == TextureFormat::RGBA8 ||
         terrain.colormap.format == TextureFormat::RGBA8_SRGB ||
         terrain.colormap.format == TextureFormat::BGRA8);
    const bool is_bgra = (terrain.colormap.format == TextureFormat::BGRA8);

    const float water_h = terrain.water_height;
    const Vec3 sun_l = normalize(Vec3{0.55f, 0.72f, 0.42f});

    for (uint32_t py = 0; py < kMapSize; ++py) {
        // Minimap top = +Z (North), bottom = -Z (South)
        const float v_north = 1.0f - (static_cast<float>(py) + 0.5f) / static_cast<float>(kMapSize);
        const float wz = (v_north - 0.5f) * safe_wz;

        for (uint32_t px = 0; px < kMapSize; ++px) {
            const float u_east = (static_cast<float>(px) + 0.5f) / static_cast<float>(kMapSize);
            const float wx = (u_east - 0.5f) * safe_wx;

            float h = terrain.valid() ? terrain.sample_height(wx, wz) : 0.0f;
            Vec3 n = terrain.valid() ? terrain.sample_normal(wx, wz) : Vec3{0, 1, 0};

            // Crisp directional hillshade from NW
            float shade = clamp_val(0.55f + dot(n, sun_l) * 0.45f, 0.35f, 1.15f);

            float r = 0.0f, g = 0.0f, b = 0.0f;
            if (h <= water_h + 0.08f) {
                float depth = clamp_val((water_h - h) / 18.0f, 0.0f, 1.0f);
                r = lerp(0.08f, 0.025f, depth);
                g = lerp(0.28f, 0.085f, depth);
                b = lerp(0.38f, 0.175f, depth);
                // Crisp shallow shoreline highlight
                if (water_h - h < 1.25f) {
                    r += 0.08f; g += 0.12f; b += 0.10f;
                }
            } else {
                if (has_rgba_color) {
                    uint32_t cx = std::min(terrain.colormap.width - 1,
                        static_cast<uint32_t>(clamp_val(u_east, 0.0f, 0.9999f) * terrain.colormap.width));
                    uint32_t cz = std::min(terrain.colormap.height - 1,
                        static_cast<uint32_t>(clamp_val(v_north, 0.0f, 0.9999f) * terrain.colormap.height));
                    size_t cidx = (static_cast<size_t>(cz) * terrain.colormap.width + cx) * 4;
                    if (cidx + 3 < terrain.colormap.data.size()) {
                        float cr = terrain.colormap.data[cidx + (is_bgra ? 2 : 0)] / 255.0f;
                        float cg = terrain.colormap.data[cidx + 1] / 255.0f;
                        float cb = terrain.colormap.data[cidx + (is_bgra ? 0 : 2)] / 255.0f;
                        r = cr * shade * 0.90f;
                        g = cg * shade * 0.90f;
                        b = cb * shade * 0.90f;
                    }
                } else {
                    float elev = clamp_val((h - water_h) / std::max(15.0f, terrain.max_height - water_h), 0.0f, 1.0f);
                    if (elev < 0.09f) {
                        r = 0.62f * shade; g = 0.56f * shade; b = 0.41f * shade;
                    } else {
                        r = lerp(0.22f, 0.44f, elev) * shade;
                        g = lerp(0.36f, 0.46f, elev) * shade;
                        b = lerp(0.20f, 0.34f, elev) * shade;
                    }
                }
            }

            // Subtle tactical radar grid lines every 128 px
            if ((px % 128 == 0) || (py % 128 == 0)) {
                r = lerp(r, 0.48f, 0.18f);
                g = lerp(g, 0.68f, 0.18f);
                b = lerp(b, 0.76f, 0.18f);
            }

            const size_t idx = (static_cast<size_t>(py) * kMapSize + px) * 4;
            out_rgba[idx + 0] = static_cast<uint8_t>(clamp_val(r, 0.0f, 1.0f) * 255.0f);
            out_rgba[idx + 1] = static_cast<uint8_t>(clamp_val(g, 0.0f, 1.0f) * 255.0f);
            out_rgba[idx + 2] = static_cast<uint8_t>(clamp_val(b, 0.0f, 1.0f) * 255.0f);
            out_rgba[idx + 3] = 240;
        }
    }
}

void HudRenderer::BuildMinimapTexture(ID3D11Device* device, const LoadedLevel& level) {
    minimap_srv_.Reset();

    const TextureData& ovr = level.minimap_override;
    const bool use_override =
        ovr.valid() &&
        (ovr.format == TextureFormat::RGBA8 || ovr.format == TextureFormat::RGBA8_SRGB) &&
        ovr.data.size() >= static_cast<size_t>(ovr.width) * ovr.height * 4u;

    std::vector<uint8_t> rgba;
    const uint8_t* src_pixels = nullptr;
    uint32_t tex_w = 512u;
    uint32_t tex_h = 512u;
    if (use_override) {
        tex_w = ovr.width;
        tex_h = ovr.height;
        src_pixels = ovr.data.data();
    } else {
        BuildMinimapRGBA8(level.terrain, terrain_world_x_, terrain_world_z_, tex_w, rgba);
        src_pixels = rgba.data();
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = tex_w;
    desc.Height = tex_h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = src_pixels;
    init.SysMemPitch = tex_w * 4u;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    if (SUCCEEDED(device->CreateTexture2D(&desc, &init, &tex))) {
        device->CreateShaderResourceView(tex.Get(), nullptr, &minimap_srv_);
    }
}

void HudRenderer::PushQuad(
    float x0, float y0, float x1, float y1,
    float u0, float v0, float u1, float v1,
    const Vec4& col)
{
    if (verts_.size() + 6 > kMaxHudVertices) return;
    HudVertex a{x0, y0, u0, v0, col.x, col.y, col.z, col.w};
    HudVertex b{x1, y0, u1, v0, col.x, col.y, col.z, col.w};
    HudVertex c{x1, y1, u1, v1, col.x, col.y, col.z, col.w};
    HudVertex d{x0, y1, u0, v1, col.x, col.y, col.z, col.w};
    verts_.push_back(a);
    verts_.push_back(b);
    verts_.push_back(c);
    verts_.push_back(a);
    verts_.push_back(c);
    verts_.push_back(d);
}

void HudRenderer::PushRect(float x, float y, float w, float h, const Vec4& col) {
    if (w <= 0.0f || h <= 0.0f) return;
    PushQuad(x, y, x + w, y + h, kWhiteU, kWhiteV, kWhiteU, kWhiteV, col);
}

void HudRenderer::PushRectOutline(float x, float y, float w, float h, float thick, const Vec4& col) {
    if (w <= 0.0f || h <= 0.0f || thick <= 0.0f) return;
    float t = std::min(thick, std::min(w, h) * 0.5f);
    PushRect(x, y, w, t, col);
    PushRect(x, y + h - t, w, t, col);
    PushRect(x, y + t, t, h - t * 2.0f, col);
    PushRect(x + w - t, y + t, t, h - t * 2.0f, col);
}

void HudRenderer::PushLine(float x0, float y0, float x1, float y1, float thick, const Vec4& col) {
    if (verts_.size() + 6 > kMaxHudVertices) return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = (-dy / len) * (thick * 0.5f);
    float ny = (dx / len) * (thick * 0.5f);

    HudVertex a{x0 + nx, y0 + ny, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w};
    HudVertex b{x1 + nx, y1 + ny, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w};
    HudVertex c{x1 - nx, y1 - ny, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w};
    HudVertex d{x0 - nx, y0 - ny, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w};
    verts_.push_back(a);
    verts_.push_back(b);
    verts_.push_back(c);
    verts_.push_back(a);
    verts_.push_back(c);
    verts_.push_back(d);
}

void HudRenderer::PushDashedLine(
    float x0, float y0, float x1, float y1,
    float dash_len, float gap_len, float thick, const Vec4& col)
{
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 1.0f || dash_len <= 0.5f) return;
    const float ux = dx / dist;
    const float uy = dy / dist;
    const float step = dash_len + std::max(0.5f, gap_len);
    for (float t = 0.0f; t < dist; t += step) {
        const float t_end = std::min(dist, t + dash_len);
        PushLine(x0 + ux * t, y0 + uy * t, x0 + ux * t_end, y0 + uy * t_end, thick, col);
    }
}

void HudRenderer::PushTri(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& col) {
    if (verts_.size() + 3 > kMaxHudVertices) return;
    verts_.push_back({x0, y0, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w});
    verts_.push_back({x1, y1, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w});
    verts_.push_back({x2, y2, kWhiteU, kWhiteV, col.x, col.y, col.z, col.w});
}

void HudRenderer::PushCircleOutline(float cx, float cy, float radius, float thick, int segments, const Vec4& col) {
    if (segments < 6 || radius <= 0.5f) return;
    const float step = kTwoPi / static_cast<float>(segments);
    float px = cx + std::cos(0.0f) * radius;
    float py = cy + std::sin(0.0f) * radius;
    for (int i = 1; i <= segments; ++i) {
        float a = static_cast<float>(i) * step;
        float nx = cx + std::cos(a) * radius;
        float ny = cy + std::sin(a) * radius;
        PushLine(px, py, nx, ny, thick, col);
        px = nx;
        py = ny;
    }
}

void HudRenderer::DrawTcScanlines(float x, float y, float w, float h, float U) {
    if (w <= 2.0f || h <= 4.0f) return;
    const float pitch = std::max(2.0f, std::floor(3.0f * U));
    const float thick = std::max(1.0f, std::floor(1.0f * U));
    const int max_lines = 48;
    const int count = std::min(max_lines, static_cast<int>(h / pitch));
    const float step = (count > 0) ? std::max(pitch, h / static_cast<float>(count)) : pitch;
    for (float sy = y + 1.0f; sy + thick < y + h; sy += step) {
        PushRect(x + 1.0f, std::floor(sy), w - 2.0f, thick, kTcScanlineCol);
    }
}

void HudRenderer::DrawTcCornerBrackets(float x, float y, float w, float h, float len, float thick, const Vec4& col) {
    const float l = std::min(len, std::min(w, h) * 0.35f);
    const float t = std::max(1.0f, thick);
    PushRect(x, y, l, t, col);
    PushRect(x, y, t, l, col);
    PushRect(x + w - l, y, l, t, col);
    PushRect(x + w - t, y, t, l, col);
    PushRect(x, y + h - t, l, t, col);
    PushRect(x, y + h - l, t, l, col);
    PushRect(x + w - l, y + h - t, l, t, col);
    PushRect(x + w - t, y + h - l, t, l, col);
}

void HudRenderer::PushText(float x, float y, float scale, const std::string& text, const Vec4& col, bool shadow) {
    PushPlainText(x, y, scale, input::TheKeys().Prompts(text), col, shadow); // "[E]" is whatever key the player has for it
}

void HudRenderer::PushPlainText(float x, float y, float scale, const std::string& text, const Vec4& col, bool shadow) {
    if (text.empty() || scale <= 0.01f) return;
    const auto& metrics = GetHudFontGlyphMetrics();
    const bool snap = (scale >= 0.85f);

    auto emit = [&](float ox, float oy, const Vec4& c) {
        float cx = x + ox;
        for (char ch : text) {
            const unsigned char uc = static_cast<unsigned char>(ch);
            const uint32_t g = (uc >= 32u && uc <= 126u) ? static_cast<uint32_t>(uc - 32u) : 0u;
            const HudFontGlyphMetric& m = metrics[g];
            if (g != 0u && m.quad_w > 0.0f && m.quad_h > 0.0f && m.uv_u1 > m.uv_u0 && m.uv_v1 > m.uv_v0) {
                float gx = cx + m.quad_off_x * kHudFontEmUnits * scale;
                float gy = y + oy + m.quad_off_y * kHudFontEmUnits * scale;
                const float gw = m.quad_w * kHudFontEmUnits * scale;
                const float gh = m.quad_h * kHudFontEmUnits * scale;
                if (snap) {
                    gx = std::floor(gx + 0.5f);
                    gy = std::floor(gy + 0.5f);
                }
                PushQuad(gx, gy, gx + gw, gy + gh, m.uv_u0, m.uv_v0, m.uv_u1, m.uv_v1, c);
            }
            cx += m.advance_em * kHudFontEmUnits * scale;
        }
    };

    if (shadow) {
        const float sox = std::max(1.0f, scale * 0.72f);
        const float soy = std::max(1.0f, scale * 0.72f);
        emit(sox, soy, {0.0f, 0.0f, 0.0f, col.w * 0.88f});
    }
    emit(0.0f, 0.0f, col);
}

void HudRenderer::PushVectorSpriteFallback(
    float x, float y, float w, float h,
    TcUiSpriteId sprite, const Vec4& tint, uint8_t /*fallback_shape*/)
{
    if (w <= 1.0f || h <= 1.0f) return;
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float m  = std::min(w, h);
    const Vec4 c   = tint;
    const Vec4 dim = { tint.x * 0.55f, tint.y * 0.55f, tint.z * 0.55f, tint.w * 0.45f };

    switch (sprite) {
    case TcUiSpriteId::KitAssault: {
        PushRectOutline(x + m * 0.14f, y + m * 0.14f, m * 0.72f, m * 0.72f, std::max(1.2f, m * 0.07f), c);
        PushRect(cx - m * 0.24f, cy - m * 0.08f, m * 0.48f, m * 0.16f, c);
        PushRect(cx - m * 0.08f, cy - m * 0.24f, m * 0.16f, m * 0.48f, c);
        break;
    }
    case TcUiSpriteId::KitEngineer: {
        PushRectOutline(x + m * 0.14f, y + m * 0.14f, m * 0.72f, m * 0.72f, std::max(1.2f, m * 0.07f), c);
        PushLine(x + m * 0.28f, y + m * 0.72f, x + m * 0.72f, y + m * 0.28f, std::max(2.0f, m * 0.12f), c);
        PushRect(x + m * 0.58f, y + m * 0.20f, m * 0.22f, m * 0.14f, c);
        PushRect(x + m * 0.20f, y + m * 0.64f, m * 0.18f, m * 0.16f, c);
        break;
    }
    case TcUiSpriteId::KitSupport: {
        PushRectOutline(x + m * 0.14f, y + m * 0.14f, m * 0.72f, m * 0.72f, std::max(1.2f, m * 0.07f), c);
        for (int b = -1; b <= 1; ++b) {
            const float bx = cx + static_cast<float>(b) * (m * 0.18f) - m * 0.05f;
            PushRect(bx, cy - m * 0.12f, m * 0.10f, m * 0.34f, c);
            PushTri(bx, cy - m * 0.12f, bx + m * 0.10f, cy - m * 0.12f, bx + m * 0.05f, cy - m * 0.25f, c);
        }
        break;
    }
    case TcUiSpriteId::KitRecon: {
        PushCircleOutline(cx, cy, m * 0.34f, std::max(1.2f, m * 0.07f), 16, c);
        PushLine(cx - m * 0.44f, cy, cx + m * 0.44f, cy, std::max(1.2f, m * 0.06f), c);
        PushLine(cx, cy - m * 0.44f, cx, cy + m * 0.44f, std::max(1.2f, m * 0.06f), c);
        PushRect(cx - m * 0.05f, cy - m * 0.05f, m * 0.10f, m * 0.10f, c);
        break;
    }
    case TcUiSpriteId::VehMbt:
    case TcUiSpriteId::VehIfv:
    case TcUiSpriteId::VehMobileAa: {
        PushRect(x + w * 0.12f, cy + h * 0.04f, w * 0.76f, h * 0.28f, c);
        PushRect(x + w * 0.24f, cy - h * 0.16f, w * 0.40f, h * 0.20f, c);
        PushLine(cx + w * 0.10f, cy - h * 0.08f, x + w * 0.90f, cy - h * 0.12f, std::max(1.5f, h * 0.08f), c);
        break;
    }
    case TcUiSpriteId::VehJet: {
        PushTri(cx, y + h * 0.12f, x + w * 0.14f, y + h * 0.72f, x + w * 0.86f, y + h * 0.72f, c);
        PushRect(cx - w * 0.06f, y + h * 0.14f, w * 0.12f, h * 0.72f, c);
        break;
    }
    case TcUiSpriteId::VehAttackHeli:
    case TcUiSpriteId::VehScoutHeli: {
        PushLine(x + w * 0.10f, y + h * 0.22f, x + w * 0.90f, y + h * 0.22f, std::max(1.5f, h * 0.08f), c);
        PushRect(cx - w * 0.04f, y + h * 0.22f, w * 0.08f, h * 0.14f, c);
        PushRect(x + w * 0.26f, cy - h * 0.12f, w * 0.48f, h * 0.28f, c);
        PushLine(x + w * 0.12f, cy, x + w * 0.88f, cy, std::max(1.2f, h * 0.07f), c);
        break;
    }
    case TcUiSpriteId::ModeConquest:
    case TcUiSpriteId::ObjectiveFlag: {
        PushLine(x + w * 0.28f, y + h * 0.14f, x + w * 0.28f, y + h * 0.86f, std::max(1.4f, m * 0.08f), c);
        PushTri(x + w * 0.30f, y + h * 0.16f, x + w * 0.84f, y + h * 0.34f, x + w * 0.30f, y + h * 0.52f, c);
        break;
    }
    case TcUiSpriteId::ModeRush:
    case TcUiSpriteId::ObjectiveMcom: {
        PushRectOutline(x + w * 0.22f, y + h * 0.22f, w * 0.56f, h * 0.62f, std::max(1.4f, m * 0.08f), c);
        PushRect(x + w * 0.32f, y + h * 0.36f, w * 0.36f, h * 0.14f, c);
        PushLine(cx, y + h * 0.08f, cx, y + h * 0.22f, std::max(1.2f, m * 0.06f), c);
        break;
    }
    case TcUiSpriteId::LevelThumbMetro: {
        PushRect(x, y, w, h, {0.04f, 0.09f, 0.15f, c.w * 0.92f});
        PushRectOutline(x, y, w, h, 1.5f, dim);
        PushCircleOutline(cx, cy + h * 0.06f, std::min(w, h) * 0.36f, 2.0f, 16, c);
        PushLine(x + w * 0.15f, y + h * 0.82f, cx - w * 0.08f, cy + h * 0.08f, 1.6f, c);
        PushLine(x + w * 0.85f, y + h * 0.82f, cx + w * 0.08f, cy + h * 0.08f, 1.6f, c);
        break;
    }
    case TcUiSpriteId::HudBgContainer:
    case TcUiSpriteId::HudBgContainerBox: {
        PushRect(x, y, w, h, {0.025f, 0.055f, 0.095f, c.w * 0.38f});
        PushRectOutline(x, y, w, h, 1.0f, {c.x, c.y, c.z, c.w * 0.45f});
        break;
    }
    case TcUiSpriteId::WeaponM4A1:
    case TcUiSpriteId::WeaponM249:
    case TcUiSpriteId::WeaponSmaw:
    case TcUiSpriteId::WeaponSniper: {
        PushRect(x + w * 0.14f, cy - h * 0.12f, w * 0.56f, h * 0.16f, c);
        PushRect(x + w * 0.70f, cy - h * 0.08f, w * 0.20f, h * 0.07f, c);
        PushRect(x + w * 0.08f, cy - h * 0.04f, w * 0.10f, h * 0.18f, c);
        PushRect(x + w * 0.44f, cy + h * 0.04f, w * 0.09f, h * 0.22f, c);
        break;
    }
    case TcUiSpriteId::GadgetMedkit: {
        PushRectOutline(x + w * 0.16f, y + h * 0.22f, w * 0.68f, h * 0.58f, std::max(1.2f, m * 0.07f), c);
        PushRect(cx - m * 0.18f, cy + m * 0.01f, m * 0.36f, m * 0.10f, c);
        PushRect(cx - m * 0.05f, cy - m * 0.12f, m * 0.10f, m * 0.36f, c);
        break;
    }
    case TcUiSpriteId::FactionUs:
    case TcUiSpriteId::FactionRu:
    default: {
        PushRectOutline(x + m * 0.16f, y + m * 0.16f, m * 0.68f, m * 0.68f, std::max(1.2f, m * 0.07f), c);
        PushTri(cx, y + h * 0.24f, x + w * 0.26f, y + h * 0.72f, x + w * 0.74f, y + h * 0.72f, c);
        break;
    }
    }
}

void HudRenderer::PushSprite(
    ID3D11DeviceContext* ctx,
    float x, float y, float w, float h,
    TcUiSpriteId sprite, const Vec4& tint, uint8_t fallback_shape)
{
    const size_t sid = static_cast<size_t>(sprite);
    if (sid < ui_sprites_.size() && ui_sprites_[sid].loaded &&
        ui_sprites_[sid].u1 > ui_sprites_[sid].u0 &&
        (ui_atlas_srv_ || record_geom_)) {
        FlushBatch(ctx, HudTextureKind::Font);
        const auto& uv = ui_sprites_[sid];
        PushQuad(x, y, x + w, y + h, uv.u0, uv.v0, uv.u1, uv.v1, tint);
        FlushBatch(ctx, HudTextureKind::UiAtlas);
    } else {
        PushVectorSpriteFallback(x, y, w, h, sprite, tint, fallback_shape);
    }
}

void HudRenderer::PushTacticalCursor(float x, float y, const Vec4& accent) {
    // Crisp dark shadow silhouette for contrast over both bright terrain & dark panels
    const Vec4 shadow{0.02f, 0.03f, 0.05f, 0.92f};
    PushTri(x - 1.0f, y - 1.0f, x + 17.5f, y + 11.5f, x + 6.5f, y + 19.5f, shadow);
    PushTri(x + 2.0f, y + 2.0f, x + 17.0f, y + 12.0f, x + 7.5f, y + 19.0f, shadow);

    // Main bright white/ivory tactical pointer body
    const Vec4 body{0.96f, 0.98f, 1.00f, 1.00f};
    PushTri(x, y, x + 15.0f, y + 10.5f, x + 6.5f, y + 11.5f, body);
    PushTri(x, y, x + 6.5f, y + 11.5f, x + 5.5f, y + 17.5f, body);

    // TC2 Amber-Gold precision tip & tail accent
    PushTri(x, y, x + 6.5f, y + 4.5f, x + 2.8f, y + 7.2f, accent);
    PushLine(x + 6.0f, y + 10.5f, x + 11.5f, y + 17.5f, 2.2f, shadow);
    PushLine(x + 5.8f, y + 10.2f, x + 10.8f, y + 16.8f, 1.4f, accent);
}

void HudRenderer::PushTacticalMapCommanderOverlays(
    float mx, float my, float mw, float mh,
    const RenderFrameData& frame,
    bool show_labels)
{
    const auto& hud = frame.hud;
    const auto& cmd = hud.commander;
    const auto& ord = hud.squad_order;
    const MinimapWorldBounds mb = ResolveMapBounds(frame, level_minimap_bounds_, terrain_world_x_, terrain_world_z_);
    const float mb_wx = std::max(64.0f, mb.max_x - mb.min_x);
    const float mb_wz = std::max(64.0f, mb.max_z - mb.min_z);

    auto world_to_map = [&](float wx, float wz) -> Vec2 {
        float u = clamp_val((wx - mb.min_x) / mb_wx, 0.015f, 0.985f);
        float v = clamp_val((mb.max_z - wz) / mb_wz, 0.015f, 0.985f);
        return {mx + u * mw, my + v * mh};
    };
    auto clamp_pt = [&](Vec2 p) -> Vec2 {
        return {
            clamp_val(p.x, mx + 2.0f, mx + mw - 2.0f),
            clamp_val(p.y, my + 2.0f, my + mh - 2.0f)
        };
    };

    const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 7.5f);

    // 1. Emerald UAV Radar Circle + Rotating Sweep Line + Sweep Cone
    if (cmd.uav_active) {
        const Vec2 uc = world_to_map(cmd.uav_center.x, cmd.uav_center.z);
        const float r_x = (std::max(25.0f, cmd.uav_radius) / terrain_world_x_) * mw;
        const float r_y = (std::max(25.0f, cmd.uav_radius) / terrain_world_z_) * mh;
        const float r_map = std::max(12.0f, 0.5f * (r_x + r_y));

        // Translucent radar fill + crisp outer emerald perimeter (clamped inside map frame!)
        constexpr int kSegs = 28;
        const Vec4 fill_col{0.10f, 0.85f, 0.45f, 0.11f};
        const Vec4 ring_col{0.20f, 1.00f, 0.56f, 0.88f};
        const Vec4 inner_col{0.20f, 1.00f, 0.56f, 0.34f};
        for (int i = 0; i < kSegs; ++i) {
            const float a0 = static_cast<float>(i) * (kTwoPi / static_cast<float>(kSegs));
            const float a1 = static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kSegs));
            const Vec2 p0 = clamp_pt({uc.x + std::cos(a0) * r_map, uc.y + std::sin(a0) * r_map});
            const Vec2 p1 = clamp_pt({uc.x + std::cos(a1) * r_map, uc.y + std::sin(a1) * r_map});
            PushTri(uc.x, uc.y, p0.x, p0.y, p1.x, p1.y, fill_col);
            PushLine(p0.x, p0.y, p1.x, p1.y, 1.8f, ring_col);

            const Vec2 q0 = clamp_pt({uc.x + std::cos(a0) * r_map * 0.5f, uc.y + std::sin(a0) * r_map * 0.5f});
            const Vec2 q1 = clamp_pt({uc.x + std::cos(a1) * r_map * 0.5f, uc.y + std::sin(a1) * r_map * 0.5f});
            PushLine(q0.x, q0.y, q1.x, q1.y, 1.0f, inner_col);
        }

        // Rotating emerald radar sweep wedge + bright leading arm
        const float sweep_ang = frame.time_sec * 2.6f;
        for (int s = 0; s < 4; ++s) {
            const float a0 = sweep_ang - static_cast<float>(s) * 0.18f;
            const float a1 = sweep_ang - static_cast<float>(s + 1) * 0.18f;
            const Vec2 p0 = clamp_pt({uc.x + std::cos(a0) * r_map, uc.y + std::sin(a0) * r_map});
            const Vec2 p1 = clamp_pt({uc.x + std::cos(a1) * r_map, uc.y + std::sin(a1) * r_map});
            const float alpha = 0.28f * (1.0f - static_cast<float>(s) * 0.22f);
            PushTri(uc.x, uc.y, p0.x, p0.y, p1.x, p1.y, {0.22f, 1.0f, 0.58f, alpha});
        }
        const Vec2 tip = clamp_pt({uc.x + std::cos(sweep_ang) * r_map, uc.y + std::sin(sweep_ang) * r_map});
        PushLine(uc.x, uc.y, tip.x, tip.y, 2.2f, {0.55f, 1.0f, 0.78f, 0.98f});
        PushRect(uc.x - 2.5f, uc.y - 2.5f, 5.0f, 5.0f, {0.35f, 1.0f, 0.65f, 1.0f});

        if (show_labels) {
            const float lx = clamp_val(uc.x - 16.0f, mx + 4.0f, mx + mw - 36.0f);
            const float ly = clamp_val(uc.y - r_map - 13.0f, my + 4.0f, my + mh - 14.0f);
            PushText(lx, ly, 0.92f, "UAV", {0.32f, 1.0f, 0.62f, 0.98f}, true);
        }
    }

    // 2. Pulsing Red Artillery Target Ring + Crosshair
    if (cmd.arty_active) {
        const Vec2 ac = world_to_map(cmd.arty_target.x, cmd.arty_target.z);
        const float base_r = clamp_val(mw * 0.068f, 10.0f, 20.0f);
        const float r_out = base_r + pulse * 4.5f;
        const float r_in = base_r * 0.48f;
        const Vec4 red_bright{1.0f, 0.20f, 0.14f, 0.98f};
        const Vec4 red_fill{1.0f, 0.14f, 0.10f, 0.16f + pulse * 0.12f};

        constexpr int kArtySegs = 20;
        for (int i = 0; i < kArtySegs; ++i) {
            const float a0 = static_cast<float>(i) * (kTwoPi / static_cast<float>(kArtySegs));
            const float a1 = static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kArtySegs));
            const Vec2 p0 = clamp_pt({ac.x + std::cos(a0) * r_out, ac.y + std::sin(a0) * r_out});
            const Vec2 p1 = clamp_pt({ac.x + std::cos(a1) * r_out, ac.y + std::sin(a1) * r_out});
            PushTri(ac.x, ac.y, p0.x, p0.y, p1.x, p1.y, red_fill);
            PushLine(p0.x, p0.y, p1.x, p1.y, 2.2f, red_bright);

            const Vec2 q0 = clamp_pt({ac.x + std::cos(a0) * r_in, ac.y + std::sin(a0) * r_in});
            const Vec2 q1 = clamp_pt({ac.x + std::cos(a1) * r_in, ac.y + std::sin(a1) * r_in});
            PushLine(q0.x, q0.y, q1.x, q1.y, 1.5f, {1.0f, 0.72f, 0.30f, 0.92f});
        }

        // Crosshair arms
        const float arm = r_out + 5.0f;
        const Vec2 hL = clamp_pt({ac.x - arm, ac.y});
        const Vec2 hR = clamp_pt({ac.x + arm, ac.y});
        const Vec2 vT = clamp_pt({ac.x, ac.y - arm});
        const Vec2 vB = clamp_pt({ac.x, ac.y + arm});
        PushLine(hL.x, hL.y, hR.x, hR.y, 1.8f, red_bright);
        PushLine(vT.x, vT.y, vB.x, vB.y, 1.8f, red_bright);
        PushRect(ac.x - 2.5f, ac.y - 2.5f, 5.0f, 5.0f, {1.0f, 0.92f, 0.65f, 1.0f});

        if (show_labels) {
            const float lx = clamp_val(ac.x - 16.0f, mx + 4.0f, mx + mw - 40.0f);
            const float ly = clamp_val(ac.y + r_out + 4.0f, my + 4.0f, my + mh - 14.0f);
            PushRect(lx - 2.0f, ly - 1.0f, 36.0f, 11.0f, {0.16f, 0.02f, 0.02f, 0.85f});
            PushText(lx, ly + 1.0f, 0.90f, "ARTY", {1.0f, 0.42f, 0.34f, 1.0f}, true);
        }
    }

    // 3. Squad Order Waypoint (Amber / Cyan / Emerald Pulsing Diamond + Chevron)
    if (ord.type != SquadOrderType::None) {
        const Vec2 sp = world_to_map(ord.target_pos.x, ord.target_pos.z);
        Vec4 ocol = {1.0f, 0.82f, 0.18f, 1.0f}; // AttackFlag = Amber
        if (ord.type == SquadOrderType::DefendFlag) {
            ocol = {0.26f, 0.88f, 1.0f, 1.0f};  // DefendFlag = Cyan
        } else if (ord.type == SquadOrderType::FollowMe) {
            ocol = {0.28f, 0.98f, 0.52f, 1.0f}; // FollowMe = Emerald
        }

        const float ring_r = 9.5f + pulse * 3.5f;
        PushCircleOutline(sp.x, sp.y, ring_r, 1.8f, 16, {ocol.x, ocol.y, ocol.z, 0.80f + 0.20f * pulse});

        // Bold dark-backed tactical diamond
        const float dr = 6.5f;
        const Vec4 dk{0.03f, 0.04f, 0.06f, 0.95f};
        PushTri(sp.x, sp.y - dr - 1.5f, sp.x + dr + 1.5f, sp.y, sp.x, sp.y + dr + 1.5f, dk);
        PushTri(sp.x, sp.y - dr - 1.5f, sp.x, sp.y + dr + 1.5f, sp.x - dr - 1.5f, sp.y, dk);
        PushTri(sp.x, sp.y - dr, sp.x + dr, sp.y, sp.x, sp.y + dr, ocol);
        PushTri(sp.x, sp.y - dr, sp.x, sp.y + dr, sp.x - dr, sp.y, ocol);
        PushRect(sp.x - 1.5f, sp.y - 1.5f, 3.0f, 3.0f, {1.0f, 0.98f, 0.90f, 1.0f});
    }
}

void HudRenderer::PushTacticalMapOverlay(const UiDrawCmd& cmd, const RenderFrameData& frame) {
    const float mx = cmd.x;
    const float my = cmd.y;
    const float mw = cmd.w;
    const float mh = cmd.h;
    if (mw <= 8.0f || mh <= 8.0f) return;

    const float M_U = clamp_val(mw / 360.0f, 0.72f, 2.50f);
    const MinimapWorldBounds mb = ResolveMapBounds(frame, level_minimap_bounds_, terrain_world_x_, terrain_world_z_);
    const float mb_wx = std::max(64.0f, mb.max_x - mb.min_x);
    const float mb_wz = std::max(64.0f, mb.max_z - mb.min_z);

    // TC blue-tinted Turncoat radar overlay + subtle scanlines
    PushRect(mx, my, mw, mh, {0.02f, 0.09f, 0.16f, 0.22f});
    DrawTcScanlines(mx, my, mw, mh, M_U);

    // Outer tactical frame & glowing ice-cyan / amber corner brackets
    PushRectOutline(mx - 2.0f, my - 2.0f, mw + 4.0f, mh + 4.0f, 2.0f, kTcBorderCyan);
    const float brk = std::min(18.0f * M_U, mw * 0.06f);
    DrawTcCornerBrackets(mx - 2.0f, my - 2.0f, mw + 4.0f, mh + 4.0f, brk, 2.4f, kTcAmberBright);

    // TC 4x4 tactical map coordinate grid (A..D, 1..4)
    const Vec4 grid_col{0.322f, 0.769f, 1.000f, 0.20f};
    const Vec4 lbl_col{0.549f, 0.886f, 1.000f, 0.65f};
    for (int g = 1; g < 4; ++g) {
        float gx = mx + (mw * static_cast<float>(g)) / 4.0f;
        float gy = my + (mh * static_cast<float>(g)) / 4.0f;
        PushRect(gx, my, 1.0f, mh, grid_col);
        PushRect(mx, gy, mw, 1.0f, grid_col);
    }
    const char cols[4] = {'A', 'B', 'C', 'D'};
    for (int g = 0; g < 4; ++g) {
        char cstr[2] = {cols[g], '\0'};
        char rstr[2] = {static_cast<char>('1' + g), '\0'};
        PushText(mx + (mw * (static_cast<float>(g) + 0.5f)) / 4.0f - MeasureUiTextWidth(cstr, M_U) * 0.5f,
                 my + 5.0f * M_U, M_U, cstr, lbl_col, true);
        PushText(mx + 5.0f * M_U,
                 my + (mh * (static_cast<float>(g) + 0.5f)) / 4.0f - 4.0f * M_U, M_U, rstr, lbl_col, true);
    }

    // North compass badge
    const float nb_w = 20.0f * M_U;
    const float nb_h = 14.0f * M_U;
    PushRect(mx + mw * 0.5f - nb_w * 0.5f, my + 3.0f * M_U, nb_w, nb_h, {0.024f, 0.047f, 0.075f, 0.85f});
    PushText(mx + mw * 0.5f - MeasureUiTextWidth("N", 1.05f * M_U) * 0.5f, my + 5.0f * M_U, 1.05f * M_U, "N", kTcAmberBright, true);

    auto world_to_map = [&](float wx, float wz) -> Vec2 {
        float u = clamp_val((wx - mb.min_x) / mb_wx, 0.02f, 0.98f);
        float v = clamp_val((mb.max_z - wz) / mb_wz, 0.02f, 0.98f);
        return {mx + u * mw, my + v * mh};
    };

    // 1. Live 4,000-10,000 Soldier Dots (with UAV radar highlight for spotted enemies!)
    if (cmd.flag0) {
        const Vec4 t1_dot = TeamColor(1, 0.92f);
        const Vec4 t2_dot = TeamColor(2, 0.92f);
        const Vec4 uav_enemy_dot = {1.0f, 0.14f, 0.10f, 1.0f};
        const float dot_sz = clamp_val(mw / 195.0f, 2.0f, 4.2f);
        const float half_dot = dot_sz * 0.5f;

        const bool uav_on = frame.hud.commander.uav_active;
        const uint32_t enemy_team = (frame.hud.player_team == 2) ? 1u : 2u;
        const float uav_cx = frame.hud.commander.uav_center.x;
        const float uav_cz = frame.hud.commander.uav_center.z;
        const float uav_r2 = frame.hud.commander.uav_radius * frame.hud.commander.uav_radius;

        for (const auto& s : frame.soldiers) {
            if ((s.team_and_flags & 64u) != 0u) continue; // skip dead
            const float u = (s.pos.x - mb.min_x) / mb_wx;
            const float v = (mb.max_z - s.pos.z) / mb_wz;
            if (u < 0.008f || u > 0.992f || v < 0.008f || v > 0.992f) continue;
            const uint32_t team = s.team_and_flags & 3u;
            const float px = mx + u * mw;
            const float py = my + v * mh;
            if (uav_on && team == enemy_team) {
                const float dx = s.pos.x - uav_cx;
                const float dz = s.pos.z - uav_cz;
                if (dx * dx + dz * dz <= uav_r2) {
                    const float hs = dot_sz * 1.65f;
                    PushRect(px - hs * 0.5f, py - hs * 0.5f, hs, hs, uav_enemy_dot);
                    continue;
                }
            }
            PushRect(px - half_dot, py - half_dot, dot_sz, dot_sz, (team == 1u) ? t1_dot : t2_dot);
        }
    }

    // 2. Vehicles
    for (const auto& v : frame.vehicles) {
        Vec2 p = world_to_map(v.pos.x, v.pos.z);
        const float vsz = 3.0f * M_U;
        if (v.is_wreck) {
            PushRect(p.x - vsz * 0.8f, p.y - vsz * 0.8f, vsz * 1.6f, vsz * 1.6f, {0.26f, 0.24f, 0.23f, 0.78f});
            PushRectOutline(p.x - vsz * 0.8f, p.y - vsz * 0.8f, vsz * 1.6f, vsz * 1.6f, 1.0f, {0.06f, 0.06f, 0.06f, 0.90f});
        } else if (v.kind == VehicleKind::StealthHeli) {
            const float r = 5.5f * M_U;
            const Vec4 aw_col = kTcAmberBright;
            PushTri(p.x, p.y - r, p.x + r, p.y, p.x, p.y + r, aw_col);
            PushTri(p.x, p.y - r, p.x, p.y + r, p.x - r, p.y, aw_col);
            PushRectOutline(p.x - 4.0f * M_U, p.y - 4.0f * M_U, 8.0f * M_U, 8.0f * M_U, 1.0f, {0.06f, 0.06f, 0.06f, 0.95f});
        } else {
            const Vec4 vcol = (v.kind == VehicleKind::Interceptor || v.kind == VehicleKind::ATeamVan)
                ? kTcAmberBright
                : ((v.team == 1) ? kTcFriendlyBlue : ((v.team == 2) ? kTcEnemyRedOrange : kTcIceCyanBright));
            PushRect(p.x - vsz, p.y - vsz, vsz * 2.0f, vsz * 2.0f, vcol);
            PushRectOutline(p.x - vsz, p.y - vsz, vsz * 2.0f, vsz * 2.0f, 1.0f, {0.05f, 0.06f, 0.08f, 0.95f});
        }
    }

    // 3. Clickable Control Points + Pulsing Selected Spawn Target Ring + non-overlapping short labels!
    if (cmd.flag1) {
        const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 6.0f);
        struct MapRect { float x, y, w, h; };
        const size_t ncp = frame.control_points.size();
        std::vector<Vec2> cp_pts(ncp);
        std::vector<MapRect> icon_rects;
        icon_rects.reserve(ncp + 10u);

        for (size_t i = 0; i < ncp; ++i) {
            const auto& cp = frame.control_points[i];
            const Vec2 p = world_to_map(cp.pos.x, cp.pos.z);
            cp_pts[i] = p;
            const bool is_selected = (static_cast<int32_t>(i) == cmd.int_param);
            const bool is_friendly = (cp.owner_team == static_cast<int32_t>(cmd.team_filter));
            const float bsz = (is_selected ? 20.0f : 17.0f) * M_U;
            const float hb = bsz * 0.5f;
            const float pad_i = is_selected
                ? (21.0f * M_U)
                : (is_friendly ? (10.0f * M_U) : (6.0f * M_U));
            icon_rects.push_back({ p.x - hb - pad_i, p.y - hb - pad_i, bsz + pad_i * 2.0f, bsz + pad_i * 2.0f });
            if (is_selected) {
                // Reserve space below selected flag for BuildDeployScreen's "SPAWN" pill
                const float sp_w = 56.0f * M_U;
                const float sp_h = 26.0f * M_U;
                icon_rects.push_back({ p.x - sp_w * 0.5f, p.y + hb + 3.0f * M_U, sp_w, sp_h });
            }
        }
        if (frame.hud.rush_active) {
            const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
            for (uint8_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = frame.hud.rush_mcoms[mi];
                if (mcom.sector != frame.hud.rush_sector && mcom.state != 2u) continue;
                const Vec2 mp = world_to_map(mcom.pos.x, mcom.pos.z);
                const float dr = 10.0f * M_U;
                icon_rects.push_back({ mp.x - dr, mp.y - dr, dr * 2.0f, dr * 2.0f });
            }
        }

        std::vector<MapRect> placed_labels;
        placed_labels.reserve(ncp);
        auto rect_overlap_area = [](const MapRect& a, const MapRect& b, float pad_x, float pad_y) -> float {
            const float ox = std::min(a.x + a.w + pad_x, b.x + b.w) - std::max(a.x - pad_x, b.x);
            const float oy = std::min(a.y + a.h + pad_y, b.y + b.h) - std::max(a.y - pad_y, b.y);
            return (ox > 0.0f && oy > 0.0f) ? (ox * oy) : 0.0f;
        };
        auto overlap_score = [&](const MapRect& cand) -> float {
            float score = 0.0f;
            for (const auto& ir : icon_rects) {
                score += rect_overlap_area(cand, ir, 2.0f * M_U, 2.0f * M_U) * 4.0f;
            }
            for (const auto& lr : placed_labels) {
                score += rect_overlap_area(cand, lr, 3.0f * M_U, 2.0f * M_U);
            }
            return score;
        };

        // Pass 3a: Place and draw all CP short-name labels strictly clear of all CP icon boxes & SPAWN pills
        for (size_t i = 0; i < ncp; ++i) {
            const auto& cp = frame.control_points[i];
            const Vec2 p = cp_pts[i];
            const bool is_selected = (static_cast<int32_t>(i) == cmd.int_param);
            const bool is_friendly = (cp.owner_team == static_cast<int32_t>(cmd.team_filter));
            const float bsz = (is_selected ? 20.0f : 17.0f) * M_U;
            const float hb = bsz * 0.5f;

            std::string short_name = CleanCpShortName(cp.name, i);
            const float nscale = 0.92f * M_U;
            const float nw = MeasureUiTextWidth(short_name, nscale) + 8.0f * M_U;
            const float nh = 13.0f * M_U;
            const float min_x = mx + 4.0f;
            const float max_x = std::max(min_x, mx + mw - nw - 4.0f);
            const float min_y = my + 4.0f;
            const float max_y = std::max(min_y, my + mh - nh - 4.0f);
            const float ring_pad = is_selected
                ? (33.5f * M_U)
                : (is_friendly ? (hb + 12.5f * M_U) : (hb + 8.5f * M_U));

            auto make_cand = [&](float cx_raw, float cy_raw) -> MapRect {
                return { clamp_val(cx_raw, min_x, max_x), clamp_val(cy_raw, min_y, max_y), nw, nh };
            };
            const float gap_x = ring_pad;
            const MapRect cands[10] = {
                make_cand(p.x - nw * 0.5f, p.y - ring_pad - nh),               // above (preferred for selected)
                make_cand(p.x - nw * 0.5f, p.y + ring_pad),                    // below
                make_cand(p.x + gap_x,     p.y - nh * 0.5f),                   // right
                make_cand(p.x - gap_x - nw, p.y - nh * 0.5f),                  // left
                make_cand(p.x - nw * 0.5f, p.y - ring_pad - nh * 2.2f),        // further above
                make_cand(p.x - nw * 0.5f, p.y + ring_pad + nh * 1.2f),        // further below
                make_cand(p.x + gap_x,     p.y - ring_pad - nh * 0.6f),        // upper-right
                make_cand(p.x - gap_x - nw, p.y - ring_pad - nh * 0.6f),       // upper-left
                make_cand(p.x + gap_x,     p.y + ring_pad * 0.7f),             // lower-right
                make_cand(p.x - gap_x - nw, p.y + ring_pad * 0.7f)             // lower-left
            };

            // For non-selected CPs try below first (index 1) then above (0), right (2), left (3)...
            const int order_sel[10]  = {0, 2, 3, 4, 6, 7, 1, 5, 8, 9};
            const int order_norm[10] = {1, 0, 2, 3, 4, 5, 6, 7, 8, 9};
            const int* order = is_selected ? order_sel : order_norm;

            MapRect best = cands[order[0]];
            float best_score = overlap_score(best);
            if (best_score > 0.0f) {
                for (int k = 1; k < 10; ++k) {
                    const MapRect& c = cands[order[k]];
                    const float sc = overlap_score(c);
                    if (sc < best_score) {
                        best = c;
                        best_score = sc;
                        if (best_score <= 0.0f) break;
                    }
                }
            }

            placed_labels.push_back(best);
            PushRect(best.x, best.y, best.w, best.h, kTcPanelBgDeep);
            if (is_selected) {
                PushRectOutline(best.x, best.y, best.w, best.h, 1.0f, kTcAmberBright);
            }
            PushText(best.x + 4.0f * M_U, best.y + 2.5f * M_U, nscale, short_name,
                     is_selected ? kTcAmberBright : kTcTextPrimary, true);
        }

        // Pass 3b: Draw all CP pulsing rings, flag icon boxes, and letter badges cleanly on top
        for (size_t i = 0; i < ncp; ++i) {
            const auto& cp = frame.control_points[i];
            const Vec2 p = cp_pts[i];
            const bool is_selected = (static_cast<int32_t>(i) == cmd.int_param);
            const bool is_friendly = (cp.owner_team == static_cast<int32_t>(cmd.team_filter));

            if (is_friendly) {
                PushCircleOutline(p.x, p.y, (15.5f + pulse * 2.0f) * M_U, 1.8f, 16, TeamColor(cp.owner_team, 0.72f + pulse * 0.25f));
            }

            if (is_selected) {
                const float r_outer = (21.0f + pulse * 5.0f) * M_U;
                PushCircleOutline(p.x, p.y, r_outer, 2.4f, 20, kTcAmberBright);
                PushCircleOutline(p.x, p.y, 14.0f * M_U, 1.8f, 16, kTcIceCyanBright);
                PushLine(p.x - r_outer - 7.0f * M_U, p.y, p.x - r_outer + 2.0f * M_U, p.y, 2.0f, kTcAmberBright);
                PushLine(p.x + r_outer - 2.0f * M_U, p.y, p.x + r_outer + 7.0f * M_U, p.y, 2.0f, kTcAmberBright);
                PushLine(p.x, p.y - r_outer - 7.0f * M_U, p.x, p.y - r_outer + 2.0f * M_U, 2.0f, kTcAmberBright);
                PushLine(p.x, p.y + r_outer - 2.0f * M_U, p.x, p.y + r_outer + 7.0f * M_U, 2.0f, kTcAmberBright);
            }

            char badge[4] = {};
            bool is_hq = false;
            FormatCpBadgeText(frame.control_points, i, badge, is_hq);
            if (is_hq) {
                const float r = (is_selected ? 11.2f : 9.6f) * M_U;
                const Vec4 tcol = TeamColor(cp.owner_team, 0.96f);
                const Vec4 bg_col{0.03f, 0.05f, 0.08f, 0.95f};
                constexpr int kSegs = 12;
                for (int s = 0; s < kSegs; ++s) {
                    const float a0 = static_cast<float>(s) * (kTwoPi / static_cast<float>(kSegs));
                    const float a1 = static_cast<float>(s + 1) * (kTwoPi / static_cast<float>(kSegs));
                    PushTri(p.x, p.y,
                            p.x + std::cos(a0) * r, p.y + std::sin(a0) * r,
                            p.x + std::cos(a1) * r, p.y + std::sin(a1) * r, bg_col);
                }
                PushCircleOutline(p.x, p.y, r, is_selected ? 2.2f : 1.7f, kSegs, is_selected ? kTcAmberBright : tcol);
                PushCircleOutline(p.x, p.y, r + 1.5f, 1.0f, kSegs, {1.0f, 1.0f, 1.0f, 0.65f});
                const float lscale = (is_selected ? 1.02f : 0.90f) * M_U;
                PushText(p.x - MeasureUiTextWidth(badge, lscale) * 0.5f, p.y - 4.0f * lscale, lscale, badge, tcol, true);
            } else {
                const float bsz = (is_selected ? 20.0f : 17.0f) * M_U;
                const float hb = bsz * 0.5f;
                PushRect(p.x - hb - 1.5f, p.y - hb - 1.5f, bsz + 3.0f, bsz + 3.0f, {0.02f, 0.04f, 0.06f, 0.92f});
                PushRect(p.x - hb, p.y - hb, bsz, bsz, TeamColor(cp.owner_team, 0.96f));
                PushRectOutline(p.x - hb, p.y - hb, bsz, bsz, is_selected ? 2.0f : 1.3f,
                                is_selected ? kTcAmberBright : kTcTextPrimary);

                const float lscale = (is_selected ? 1.3f : 1.15f) * M_U;
                PushText(p.x - MeasureUiTextWidth(badge, lscale) * 0.5f, p.y - 4.0f * lscale, lscale, badge, {0.03f, 0.04f, 0.06f, 1.0f}, false);
            }
        }

        // Rush M-COM markers on Deploy Tactical Map
        if (frame.hud.rush_active) {
            const uint8_t mcnt = std::min<uint8_t>(frame.hud.rush_mcom_count, 8u);
            for (uint8_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = frame.hud.rush_mcoms[mi];
                if (mcom.sector != frame.hud.rush_sector && mcom.state != 2u) continue;
                const Vec2 mp = world_to_map(mcom.pos.x, mcom.pos.z);
                const float dr = 8.0f * M_U;
                const Vec4 mcol = (mcom.state == 2u)
                    ? Vec4{0.35f, 0.40f, 0.46f, 0.72f}
                    : ((mcom.state == 1u) ? lerp(kTcEnemyRedOrange, kTcAmberBright, pulse) : kTcAmberBright);
                PushTri(mp.x, mp.y - dr, mp.x + dr, mp.y, mp.x, mp.y + dr, mcol);
                PushTri(mp.x, mp.y - dr, mp.x, mp.y + dr, mp.x - dr, mp.y, mcol);
                char ml[2] = { mcom.label[0] ? mcom.label[0] : static_cast<char>('A' + (mcom.index % 26)), '\0' };
                PushText(mp.x - MeasureUiTextWidth(ml, 0.9f * M_U) * 0.5f, mp.y - 3.6f * M_U, 0.9f * M_U, ml, {0.02f, 0.04f, 0.06f, 1.0f}, false);
            }
        }
    }

    // 4. Commander Artillery, UAV Sweep & Squad Order Waypoint Tactical Icons
    PushTacticalMapCommanderOverlays(mx, my, mw, mh, frame, true);
}

void HudRenderer::FlushBatch(ID3D11DeviceContext* ctx, HudTextureKind tex_kind) {
    if (verts_.empty()) return;

    if (record_geom_) {
        const size_t avail = (record_geom_->vertices.size() < kMaxHudVertices)
            ? (kMaxHudVertices - record_geom_->vertices.size())
            : 0u;
        const size_t count = std::min(verts_.size(), avail);
        if (count > 0u) {
            const uint32_t first = static_cast<uint32_t>(record_geom_->vertices.size());
            record_geom_->vertices.insert(record_geom_->vertices.end(), verts_.begin(), verts_.begin() + count);
            if (!record_geom_->batches.empty() && record_geom_->batches.back().texture == tex_kind) {
                record_geom_->batches.back().vertex_count += static_cast<uint32_t>(count);
            } else {
                record_geom_->batches.push_back({ tex_kind, first, static_cast<uint32_t>(count) });
            }
        }
        verts_.clear();
        return;
    }

    if (!ctx || !vb_) {
        verts_.clear();
        return;
    }

    ID3D11ShaderResourceView* srv = font_srv_.Get();
    if (tex_kind == HudTextureKind::Minimap) {
        srv = minimap_srv_.Get();
    } else if (tex_kind == HudTextureKind::UiAtlas) {
        srv = ui_atlas_srv_ ? ui_atlas_srv_.Get() : font_srv_.Get();
    } else if (tex_kind == HudTextureKind::TcAtlas && tc_) {
        SyncDynamicTexture(ctx, tc_->canvas().atlas(), tc_atlas_tex_);
        srv = tc_atlas_tex_.srv.Get();
    } else if (tex_kind == HudTextureKind::TcMap && tc_) {
        SyncDynamicTexture(ctx, tc_->map_texture(), tc_map_tex_);
        srv = tc_map_tex_.srv.Get();
    }
    ID3D11SamplerState* samp = linear_sampler_ ? linear_sampler_ : point_sampler_;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(ctx->Map(vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        const size_t count = std::min(verts_.size(), static_cast<size_t>(kMaxHudVertices));
        std::memcpy(mapped.pData, verts_.data(), count * sizeof(HudVertex));
        ctx->Unmap(vb_.Get(), 0);

        UINT stride = sizeof(HudVertex);
        UINT offset = 0;
        ID3D11Buffer* vb_ptr = vb_.Get();
        ctx->IASetVertexBuffers(0, 1, &vb_ptr, &stride, &offset);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->PSSetSamplers(0, 1, &samp);
        ctx->Draw(static_cast<UINT>(count), 0);
    }
    verts_.clear();
}

// Copies what changed since the last draw; a new size or a new level map makes a new texture.
void HudRenderer::SyncDynamicTexture(ID3D11DeviceContext* ctx, HudDynamicTexture& src, DynamicTex& dst) {
    if (src.w == 0u || src.h == 0u) return;
    if (!dst.tex || dst.generation != src.generation) {
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = src.w;
        d.Height = src.h;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{src.rgba.data(), src.w * 4u, 0u};
        dst.tex.Reset();
        dst.srv.Reset();
        if (FAILED(device->CreateTexture2D(&d, &init, &dst.tex))) return;
        device->CreateShaderResourceView(dst.tex.Get(), nullptr, &dst.srv);
        dst.generation = src.generation;
        src.Clean();
        return;
    }
    if (!src.dirty()) return;
    for (const HudDynamicTexture::Box& b : src.touched) {
        const D3D11_BOX box{b.x0, b.y0, 0u, b.x1, b.y1, 1u};
        ctx->UpdateSubresource(dst.tex.Get(), 0u, &box, src.rgba.data() + (static_cast<size_t>(b.y0) * src.w + b.x0) * 4u, src.w * 4u, 0u);
    }
    src.Clean();
}

// Hands the TC canvas' triangles to the normal batch path.
void HudRenderer::FlushTc(ID3D11DeviceContext* ctx) {
    const TcCanvas& c = tc_->canvas();
    for (const HudDrawBatch& b : c.batches()) {
        verts_.assign(c.verts().begin() + b.first_vertex, c.verts().begin() + b.first_vertex + b.vertex_count);
        FlushBatch(ctx, b.texture);
    }
    tc_->canvas().ClearGeometry();
}

void HudRenderer::RenderFlightHud(
    float W,
    float H,
    float top_safe_y,
    float bottom_left_panel_top_y,
    const RenderFrameData& frame,
    float U)
{
    const auto& hud = frame.hud;
    const auto& fl = hud.flight;
    if (!fl.active) return;

    // Authentic Military NVG-Green Phosphor Aviation HUD Palette
    const Vec4 kGreen     = {0.18f, 1.00f, 0.36f, 0.90f};
    const Vec4 kGreenHi   = {0.36f, 1.00f, 0.54f, 0.98f};
    const Vec4 kGreenDim  = {0.14f, 0.80f, 0.30f, 0.46f};
    const Vec4 kFpmCyan   = {0.22f, 1.00f, 0.76f, 0.96f};
    const Vec4 kCcipGreen = {0.74f, 1.00f, 0.24f, 0.94f};
    const Vec4 kAmber     = {1.00f, 0.78f, 0.15f, 0.95f};
    const Vec4 kRed       = {1.00f, 0.20f, 0.18f, 0.96f};
    const Vec4 kAbCyan    = {0.26f, 0.92f, 1.00f, 0.96f};
    const Vec4 kAbOrange  = {1.00f, 0.54f, 0.14f, 0.96f};
    const Vec4 kGlassBg   = {0.015f, 0.055f, 0.030f, 0.56f};
    const Vec4 kVHudCyan  = {0.20f, 0.98f, 0.80f, 0.92f};
    const Vec4 kVHudFrame = {0.16f, 0.88f, 0.62f, 0.42f};

    // Sprint 35: 4-Stage Helicopter / Aircraft Camera HUD Differentiation
    //   0 = Inside Cockpit + Physical 3D Dash (keep lower 3D cockpit dash clean & visible!)
    //   1 = Inside Virtual HUD (No Dash) — FULL Military Virtual Avionics Console!
    //   2 = External Follow Close (unobstructed 3D chopper silhouette + compact tactical HUD)
    //   3 = External Follow Wide  (unobstructed 3D chopper silhouette + compact tactical HUD)
    const uint8_t cam_mode = (hud.vehicle_cam_mode <= 3u)
        ? hud.vehicle_cam_mode
        : (hud.vehicle_third_person ? 2u : 0u);
    const bool mode_cockpit_dash = (cam_mode == 0u);
    const bool mode_virtual_hud  = (cam_mode == 1u);
    const bool mode_follow_cam   = (cam_mode >= 2u);
    const bool is_stealth_heli_heli   = (hud.in_vehicle_idx >= 0 && hud.in_vehicle_kind == VehicleKind::StealthHeli);

    const float S = clamp_val(U > 0.05f ? U : (H / 1080.0f), 0.68f, 2.50f);
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;

    // Central HUD Combiner Glass Zone (slightly wider in Virtual HUD Console mode)
    const float glass_w = clamp_val(W * (mode_virtual_hud ? 0.44f : 0.42f), 320.0f, H * 0.78f);
    const float glass_h = H * (mode_virtual_hud ? 0.44f : 0.42f);
    const float clip_x0 = cx - glass_w * 0.5f;
    const float clip_x1 = cx + glass_w * 0.5f;
    const float clip_y0 = cy - glass_h * 0.5f;
    const float clip_y1 = cy + glass_h * 0.5f;

    // 3D World -> 2D Screen projection through live camera ViewProj matrix
    auto project_world_to_screen = [&](const Vec3& world_pos, float& out_x, float& out_y) -> bool {
        const Vec4 clip = frame.camera_view_proj.transform_vec4({
            world_pos.x, world_pos.y, world_pos.z, 1.0f
        });
        if (clip.w <= 0.1f) return false;
        const float inv_w = 1.0f / clip.w;
        const float ndc_x = clip.x * inv_w;
        const float ndc_y = clip.y * inv_w;
        out_x = (ndc_x * 0.5f + 0.5f) * W;
        out_y = (0.5f - ndc_y * 0.5f) * H;
        return std::isfinite(out_x) && std::isfinite(out_y);
    };

    // Liang-Barsky 2D segment clipper against the central HUD glass rectangle
    auto push_clipped_line = [&](float x0, float y0, float x1, float y1, float thick, const Vec4& col) {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        float t0 = 0.0f;
        float t1 = 1.0f;
        auto clip_edge = [&](float p, float q) -> bool {
            if (std::abs(p) < 1e-6f) {
                return q >= 0.0f;
            }
            const float r = q / p;
            if (p < 0.0f) {
                if (r > t1) return false;
                if (r > t0) t0 = r;
            } else {
                if (r < t0) return false;
                if (r < t1) t1 = r;
            }
            return true;
        };
        if (!clip_edge(-dx, x0 - clip_x0)) return;
        if (!clip_edge( dx, clip_x1 - x0)) return;
        if (!clip_edge(-dy, y0 - clip_y0)) return;
        if (!clip_edge( dy, clip_y1 - y0)) return;
        if (t1 < t0) return;
        PushLine(x0 + t0 * dx, y0 + t0 * dy, x0 + t1 * dx, y0 + t1 * dy, thick, col);
    };

    auto to_upper_trimmed = [](const char* src, size_t max_chars) -> std::string {
        std::string s = src ? src : "";
        for (char& ch : s) {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (s.size() > max_chars && max_chars > 2) {
            s.resize(max_chars - 2);
            s += "..";
        }
        return s;
    };

    // ------------------------------------------------------------------------
    // 0. Mode-Aware Canopy / Virtual Console Framing
    //    - Mode 0 (Cockpit+Dash): ONLY subtle upper canopy glass corner ticks (zero clutter over 3D dash!)
    //    - Mode 1 (Virtual HUD):  Illuminated translucent virtual canopy/console framing + lower avionics rail
    //    - Mode 2/3 (Follow):     OMITTED so the 3D aircraft body & spinning rotors stay 100% crisp!
    // ------------------------------------------------------------------------
    if (mode_cockpit_dash) {
        // Upper combiner corner ticks only (keeps physical lower 3D cockpit dash completely unobstructed)
        const float brk = 14.0f * S;
        const float t = 1.4f;
        PushRect(clip_x0, clip_y0, brk, t, kGreenDim);
        PushRect(clip_x0, clip_y0, t, brk, kGreenDim);
        PushRect(clip_x1 - brk, clip_y0, brk, t, kGreenDim);
        PushRect(clip_x1 - t, clip_y0, t, brk, kGreenDim);
    } else if (mode_virtual_hud) {
        // Inner combiner glass corner brackets
        const float brk = 20.0f * S;
        const float t = 1.8f;
        PushRect(clip_x0, clip_y0, brk, t, kVHudCyan);
        PushRect(clip_x0, clip_y0, t, brk, kVHudCyan);
        PushRect(clip_x1 - brk, clip_y0, brk, t, kVHudCyan);
        PushRect(clip_x1 - t, clip_y0, t, brk, kVHudCyan);
        PushRect(clip_x0, clip_y1 - t, brk, t, kVHudCyan);
        PushRect(clip_x0, clip_y1 - brk, t, brk, kVHudCyan);
        PushRect(clip_x1 - brk, clip_y1 - t, brk, t, kVHudCyan);
        PushRect(clip_x1 - t, clip_y1 - brk, t, brk, kVHudCyan);

        // Outer translucent holographic virtual canopy perimeter framing (chamfered military visor rails)
        const float vx_hi = std::max(130.0f, clip_x0 - 150.0f * S);
        const float vx0 = clamp_val(W * 0.135f, 130.0f, vx_hi);
        const float vx1 = W - vx0;
        const float vy0 = std::max(top_safe_y + 16.0f * S, H * 0.135f);
        const float vy1 = std::max(vy0 + 80.0f, std::min(H - 134.0f * S, H * 0.855f));
        const float cham = 34.0f * S;
        const float arm_x = 68.0f * S;
        const float arm_y = 54.0f * S;
        const Vec4 visor_glow = {0.10f, 0.58f, 0.40f, 0.24f};

        // Top-left & Top-right virtual canopy chamfer corners
        PushLine(vx0 + cham, vy0, vx0 + cham + arm_x, vy0, 1.5f, kVHudFrame);
        PushLine(vx0, vy0 + cham, vx0 + cham, vy0, 1.6f, kVHudFrame);
        PushLine(vx0, vy0 + cham, vx0, vy0 + cham + arm_y, 1.5f, kVHudFrame);

        PushLine(vx1 - cham - arm_x, vy0, vx1 - cham, vy0, 1.5f, kVHudFrame);
        PushLine(vx1 - cham, vy0, vx1, vy0 + cham, 1.6f, kVHudFrame);
        PushLine(vx1, vy0 + cham, vx1, vy0 + cham + arm_y, 1.5f, kVHudFrame);

        // Bottom-left & Bottom-right virtual console chamfer corners
        PushLine(vx0, vy1 - cham - arm_y, vx0, vy1 - cham, 1.5f, kVHudFrame);
        PushLine(vx0, vy1 - cham, vx0 + cham, vy1, 1.6f, kVHudFrame);
        PushLine(vx0 + cham, vy1, vx0 + cham + arm_x, vy1, 1.5f, kVHudFrame);

        PushLine(vx1, vy1 - cham - arm_y, vx1, vy1 - cham, 1.5f, kVHudFrame);
        PushLine(vx1, vy1 - cham, vx1 - cham, vy1, 1.6f, kVHudFrame);
        PushLine(vx1 - cham - arm_x, vy1, vx1 - cham, vy1, 1.5f, kVHudFrame);

        // Subtle side perimeter scale ticks on outer virtual canopy frame
        for (int ti = -2; ti <= 2; ++ti) {
            const float ty = cy + static_cast<float>(ti) * 44.0f * S;
            if (ty > vy0 + cham + 12.0f && ty < vy1 - cham - 12.0f) {
                const float tl = (ti == 0) ? (12.0f * S) : (6.0f * S);
                PushLine(vx0, ty, vx0 + tl, ty, 1.2f, visor_glow);
                PushLine(vx1 - tl, ty, vx1, ty, 1.2f, visor_glow);
            }
        }

        // Sleek translucent lower Virtual Console Telemetry Rail below combiner glass
        const float rail_w = clamp_val(glass_w * 0.94f, 340.0f * S, 620.0f * S);
        const float rail_h = 22.0f * S;
        const float rail_x = cx - rail_w * 0.5f;
        const float rail_y = std::min(vy1 - rail_h - 4.0f * S, clip_y1 + 16.0f * S);
        PushRect(rail_x, rail_y, rail_w, rail_h, {0.012f, 0.055f, 0.042f, 0.58f});
        PushLine(rail_x, rail_y, rail_x + rail_w, rail_y, 1.3f, kVHudCyan);
        PushLine(rail_x + 12.0f * S, rail_y + rail_h, rail_x + rail_w - 12.0f * S, rail_y + rail_h, 1.0f, kVHudFrame);
        PushLine(rail_x, rail_y, rail_x + 12.0f * S, rail_y + rail_h, 1.2f, kVHudFrame);
        PushLine(rail_x + rail_w, rail_y, rail_x + rail_w - 12.0f * S, rail_y + rail_h, 1.2f, kVHudFrame);

        const int pitch_deg_i = static_cast<int>(std::round(fl.pitch_rad * (180.0f / kPi)));
        const int roll_deg_i  = static_cast<int>(std::round(fl.roll_rad  * (180.0f / kPi)));
        const char* arm_str   = fl.missile_locked ? "LOCK" : (hud.turbo_active ? (is_stealth_heli_heli ? "MACH!" : "AB!") : "ARMED");
        char vcon_buf[96];
        std::snprintf(vcon_buf, sizeof(vcon_buf),
                      "V-HUD // PITCH %+03d  ROLL %+03d  AGL %3.0fM  %s:%3.0f%%  [%s]",
                      pitch_deg_i, roll_deg_i, std::max(0.0f, fl.altitude_m),
                      fl.is_jet ? "THR" : (is_stealth_heli_heli ? "V-THR" : "COLL"),
                      clamp_val(fl.throttle_pct, 0.0f, 100.0f), arm_str);
        const float vs_c = clamp_val((rail_w - 30.0f * S) / std::max(1.0f, MeasureUiTextWidth(vcon_buf, 1.0f)), 0.72f * S, 0.90f * S);
        const float vtw = MeasureUiTextWidth(vcon_buf, vs_c);
        PushText(cx - vtw * 0.5f, rail_y + (rail_h - 8.0f * vs_c) * 0.5f, vs_c, vcon_buf,
                 fl.missile_locked ? kAmber : kVHudCyan, true);
    }

    // ------------------------------------------------------------------------
    // 1. Rotating Artificial Horizon & Pitch Ladder (Mode 1 Virtual HUD ONLY!)
    //    + 3D-Projected Boresight, Flight Path Marker & CCIP Targeting Suite
    // ------------------------------------------------------------------------
    {
        if (mode_virtual_hud) {
            const float roll = -fl.roll_rad;
            const float cos_r = std::cos(roll);
            const float sin_r = std::sin(roll);
            const float px_per_deg = (glass_h * 0.5f) / 24.0f;
            const float px_per_rad = px_per_deg * (180.0f / kPi);

            auto rot_pt = [&](float lx, float ly) -> Vec2 {
                return {
                    cx + lx * cos_r - ly * sin_r,
                    cy + lx * sin_r + ly * cos_r
                };
            };
            auto draw_ladder_seg = [&](float x0, float y0, float x1, float y1, float thick, const Vec4& col) {
                Vec2 a = rot_pt(x0, y0);
                Vec2 b = rot_pt(x1, y1);
                push_clipped_line(a.x, a.y, b.x, b.y, thick, col);
            };

            // 0-deg solid horizon line with center gap + extended horizon wings & end ticks
            {
                const float y_hor = fl.pitch_rad * px_per_rad;
                const float gap = 26.0f * S;
                const float span = 148.0f * S;
                const float tick = 8.0f * S;
                draw_ladder_seg(-span, y_hor, -gap, y_hor, 2.2f, kGreenHi);
                draw_ladder_seg( gap,  y_hor,  span, y_hor, 2.2f, kGreenHi);
                draw_ladder_seg(-span, y_hor, -span, y_hor + tick, 1.8f, kGreenHi);
                draw_ladder_seg( span, y_hor,  span, y_hor + tick, 1.8f, kGreenHi);
            }

            // Pitch rungs at -30, -20, -10, +10, +20, +30 degrees
            const int pitch_degs[6] = {-30, -20, -10, 10, 20, 30};
            const float rung_in = 28.0f * S;
            const float rung_out = 88.0f * S;
            const float lbl_scale = 0.90f * S;
            for (int deg : pitch_degs) {
                const float y_rung = (fl.pitch_rad - deg_to_rad(static_cast<float>(deg))) * px_per_rad;
                const float hook = (deg > 0) ? (7.0f * S) : (-7.0f * S);

                if (deg > 0) {
                    // Positive climb rungs: crisp solid bars with downward horizon-pointing hooks
                    draw_ladder_seg(-rung_out, y_rung, -rung_in, y_rung, 1.7f, kGreen);
                    draw_ladder_seg( rung_in,  y_rung,  rung_out, y_rung, 1.7f, kGreen);
                } else {
                    // Negative dive rungs: crisp 3-segment dashed bars with upward horizon-pointing hooks
                    const float seg_len = (rung_out - rung_in) / 5.0f;
                    for (int d = 0; d < 3; ++d) {
                        const float a = rung_in + static_cast<float>(d * 2) * seg_len;
                        const float b = a + seg_len;
                        draw_ladder_seg(-b, y_rung, -a, y_rung, 1.6f, kGreen);
                        draw_ladder_seg( a, y_rung,  b, y_rung, 1.6f, kGreen);
                    }
                }
                // End hooks pointing toward the 0-deg horizon
                draw_ladder_seg(-rung_out, y_rung, -rung_out, y_rung + hook, 1.5f, kGreen);
                draw_ladder_seg( rung_out, y_rung,  rung_out, y_rung + hook, 1.5f, kGreen);

                // Pitch degree readouts outside rung ends when inside combiner glass
                char pbuf[16];
                std::snprintf(pbuf, sizeof(pbuf), "%+d", deg);
                const float pw_txt = MeasureUiTextWidth(pbuf, lbl_scale);
                const float ph_txt = 8.0f * lbl_scale;
                Vec2 lp = rot_pt(-(rung_out + 18.0f * S), y_rung);
                Vec2 rp = rot_pt( (rung_out + 18.0f * S), y_rung);
                if (lp.x - pw_txt * 0.5f >= clip_x0 + 4.0f && lp.x + pw_txt * 0.5f <= clip_x1 - 4.0f &&
                    lp.y - ph_txt * 0.5f >= clip_y0 + 4.0f && lp.y + ph_txt * 0.5f <= clip_y1 - 4.0f)
                {
                    PushText(lp.x - pw_txt * 0.5f, lp.y - ph_txt * 0.5f, lbl_scale, pbuf, kGreen, true);
                }
                if (rp.x - pw_txt * 0.5f >= clip_x0 + 4.0f && rp.x + pw_txt * 0.5f <= clip_x1 - 4.0f &&
                    rp.y - ph_txt * 0.5f >= clip_y0 + 4.0f && rp.y + ph_txt * 0.5f <= clip_y1 - 4.0f)
                {
                    PushText(rp.x - pw_txt * 0.5f, rp.y - ph_txt * 0.5f, lbl_scale, pbuf, kGreen, true);
                }
            }

            // Bottom Roll-Bank Scale Arc (-45..+45 deg) + Moving Bank Caret
            {
                const float bank_r = glass_h * 0.43f;
                const int bank_ticks[7] = {-45, -30, -15, 0, 15, 30, 45};
                for (int bdeg : bank_ticks) {
                    const float ba = deg_to_rad(static_cast<float>(bdeg));
                    const float sa = std::sin(ba);
                    const float ca = std::cos(ba);
                    const float tlen = (bdeg == 0 || std::abs(bdeg) == 30) ? (8.5f * S) : (5.0f * S);
                    PushLine(cx + sa * bank_r, cy + ca * bank_r,
                             cx + sa * (bank_r + tlen), cy + ca * (bank_r + tlen),
                             (bdeg == 0) ? 2.0f : 1.3f, kGreenDim);
                }
                const float clamped_roll = clamp_val(-fl.roll_rad, -deg_to_rad(52.0f), deg_to_rad(52.0f));
                const float sr = std::sin(clamped_roll);
                const float cr = std::cos(clamped_roll);
                const float bx = cx + sr * (bank_r - 2.0f * S);
                const float by = cy + cr * (bank_r - 2.0f * S);
                const float rnx = -cr;
                const float rny = sr;
                PushTri(bx, by,
                        bx - sr * 7.5f * S + rnx * 4.8f * S, by - cr * 7.5f * S + rny * 4.8f * S,
                        bx - sr * 7.5f * S - rnx * 4.8f * S, by - cr * 7.5f * S - rny * 4.8f * S,
                        kGreenHi);
            }
        }

        // --------------------------------------------------------------------
        // Sprint 8 + Sprint 35: 3D-Projected Dynamic Nose Boresight (+),
        // Velocity Vector (FPM —O— in Cockpit & Virtual HUD) & CCIP Ground Pipper
        // --------------------------------------------------------------------
        {
            const float hud_pad = 18.0f * S;
            const float hud_min_x = mode_follow_cam ? (W * 0.16f) : (clip_x0 + hud_pad);
            const float hud_max_x = mode_follow_cam ? (W * 0.84f) : (clip_x1 - hud_pad);
            const float hud_min_y = mode_follow_cam ? (top_safe_y + 42.0f * S) : (clip_y0 + hud_pad);
            const float hud_max_y = mode_follow_cam ? (H - 64.0f * S) : (clip_y1 - hud_pad);

            // 1a. 3D-Projected Dynamic Nose / Gun Boresight (nx, ny)
            float nx = cx;
            float ny = cy;
            bool nose_clamped = false;
            if (fl.nose_aim_valid) {
                float raw_nx = cx;
                float raw_ny = cy;
                if (project_world_to_screen(fl.nose_aim_world_pos, raw_nx, raw_ny)) {
                    nx = clamp_val(raw_nx, hud_min_x, hud_max_x);
                    ny = clamp_val(raw_ny, hud_min_y, hud_max_y);
                    nose_clamped = (std::abs(raw_nx - nx) > 1.0f || std::abs(raw_ny - ny) > 1.0f);
                }
            }

            // 1b. 3D-Projected Velocity Vector / Flight Path Marker (vx, vy)
            //     Shown in Mode 0 (Cockpit+Dash) & Mode 1 (Virtual HUD); omitted in external follow cams to keep 3D chopper clean!
            float vx = nx;
            float vy = ny;
            bool has_vel = false;
            bool vel_clamped = false;
            if (!mode_follow_cam && fl.velocity_valid) {
                float raw_vx = cx;
                float raw_vy = cy;
                if (project_world_to_screen(fl.velocity_world_pos, raw_vx, raw_vy)) {
                    vx = clamp_val(raw_vx, hud_min_x, hud_max_x);
                    vy = clamp_val(raw_vy, hud_min_y, hud_max_y);
                    vel_clamped = (std::abs(raw_vx - vx) > 1.0f || std::abs(raw_vy - vy) > 1.0f);
                    has_vel = true;
                }
            }

            // Subtle fixed HUD center reference watermark (- v -) in Mode 1 Virtual HUD (or Mode 0 when nose swings off-center)
            if (!mode_follow_cam) {
                const float dx_c = nx - cx;
                const float dy_c = ny - cy;
                if (mode_virtual_hud || (dx_c * dx_c + dy_c * dy_c > (10.0f * S) * (10.0f * S))) {
                    const Vec4 wm_col = {kGreenDim.x, kGreenDim.y, kGreenDim.z, mode_virtual_hud ? 0.56f : 0.42f};
                    PushLine(cx - 14.0f * S, cy, cx - 5.5f * S, cy, 1.4f, wm_col);
                    PushLine(cx - 5.5f * S, cy, cx, cy + 5.0f * S, 1.4f, wm_col);
                    PushLine(cx, cy + 5.0f * S, cx + 5.5f * S, cy, 1.4f, wm_col);
                    PushLine(cx + 5.5f * S, cy, cx + 14.0f * S, cy, 1.4f, wm_col);
                }
            }

            // 1c. Faint dotted AOA / Slip Tether connecting Nose Boresight -> Velocity Vector
            const float fpm_r = 9.0f * S;
            if (!mode_follow_cam && (fl.flight_stick_active || mode_virtual_hud) && has_vel) {
                const float dx = vx - nx;
                const float dy = vy - ny;
                const float sep = std::sqrt(dx * dx + dy * dy);
                if (sep > 7.0f * S) {
                    const float ux = dx / sep;
                    const float uy = dy / sep;
                    const float start_off = std::min(sep * 0.4f, 5.0f * S);
                    const float end_off = std::min(sep * 0.45f, fpm_r + 2.5f * S);
                    if (sep > start_off + end_off + 2.0f) {
                        const Vec4 aoa_line = {0.26f, 1.00f, 0.56f, 0.36f};
                        PushDashedLine(
                            nx + ux * start_off, ny + uy * start_off,
                            vx - ux * end_off,   vy - uy * end_off,
                            4.0f * S, 4.5f * S, 1.3f, aoa_line);
                    }
                }
            }

            // 1d. 3D-Projected CCIP Ground / Rocket / Bomb Impact Pipper + Dashed Bomb Fall Line (BFL)
            if (fl.ccip_valid) {
                float raw_ix = 0.0f;
                float raw_iy = 0.0f;
                if (project_world_to_screen(fl.ccip_world_pos, raw_ix, raw_iy)) {
                    const float ccip_margin_x = 32.0f * S;
                    const float ccip_min_y = top_safe_y + 42.0f * S;
                    const float ccip_max_y = H - 38.0f * S;
                    if (raw_ix >= ccip_margin_x && raw_ix <= W - ccip_margin_x &&
                        raw_iy >= ccip_min_y && raw_iy <= H + 260.0f * S)
                    {
                        const bool clamped_bot = (raw_iy > ccip_max_y);
                        const float ix = raw_ix;
                        const float iy = clamped_bot ? ccip_max_y : raw_iy;
                        const float ccip_r = (mode_follow_cam ? 10.5f : 12.5f) * S;
                        const float alpha_mul = clamped_bot ? 0.55f : 1.0f;
                        const bool is_ccip_bomb = ((fl.is_jet || fl.is_a10) && hud.aircraft_ordnance_mode == 1);
                        const Vec4 ccip_base = is_ccip_bomb ? kAmber : kCcipGreen;
                        const Vec4 ccip_ring = {ccip_base.x, ccip_base.y, ccip_base.z, ccip_base.w * alpha_mul};
                        const Vec4 ccip_dot  = {1.00f, 0.88f, 0.24f, alpha_mul};
                        const Vec4 bfl_col   = {ccip_base.x, ccip_base.y, ccip_base.z, (mode_follow_cam ? 0.34f : 0.54f) * alpha_mul};

                        // Dashed Bomb Fall Line (BFL) down from Velocity Vector (or Nose if no vel)
                        const float bfl_sx = has_vel ? vx : nx;
                        const float bfl_sy = has_vel ? vy : ny;
                        const float bdx = ix - bfl_sx;
                        const float bdy = iy - bfl_sy;
                        const float bdist = std::sqrt(bdx * bdx + bdy * bdy);
                        const float bstart = (has_vel ? fpm_r : 12.0f * S) + 3.0f * S;
                        const float bend = ccip_r + 3.0f * S;
                        if (bdist > bstart + bend + 4.0f * S) {
                            const float bux = bdx / bdist;
                            const float buy = bdy / bdist;
                            PushDashedLine(
                                bfl_sx + bux * bstart, bfl_sy + buy * bstart,
                                ix - bux * bend,       iy - buy * bend,
                                7.0f * S, 6.0f * S, 1.4f, bfl_col);
                        }

                        // Amber-green CCIP Bomb/Rocket Impact Ring + 4 micro ticks + bright center dot
                        PushCircleOutline(ix, iy, ccip_r, 1.8f, 24, ccip_ring);
                        PushLine(ix - ccip_r - 3.5f * S, iy, ix - ccip_r + 1.5f * S, iy, 1.4f, ccip_ring);
                        PushLine(ix + ccip_r - 1.5f * S, iy, ix + ccip_r + 3.5f * S, iy, 1.4f, ccip_ring);
                        PushLine(ix, iy - ccip_r - 3.5f * S, ix, iy - ccip_r + 1.5f * S, 1.4f, ccip_ring);
                        PushLine(ix, iy + ccip_r - 1.5f * S, ix, iy + ccip_r + 3.5f * S, 1.4f, ccip_ring);
                        PushRect(ix - 2.0f, iy - 2.0f, 4.0f, 4.0f, ccip_dot);

                        // Sprint 10: Tag CCIP ground pipper with crisp "CCIP BOMB" label in Jet Mk-82 Bomb mode
                        if (is_ccip_bomb) {
                            const char* ccip_lbl = "CCIP BOMB";
                            const float cs = 0.80f * S;
                            const float cw = MeasureUiTextWidth(ccip_lbl, cs);
                            const float lx = clamp_val(ix - cw * 0.5f, 14.0f, W - cw - 14.0f);
                            const float ly = clamp_val(iy + ccip_r + 6.0f * S, top_safe_y + 16.0f, H - 8.0f * cs - 10.0f);
                            PushRect(lx - 3.0f, ly - 1.5f, cw + 6.0f, 8.0f * cs + 3.0f, {0.08f, 0.055f, 0.01f, 0.78f * alpha_mul});
                            PushText(lx, ly, cs, ccip_lbl, {kAmber.x, kAmber.y, kAmber.z, alpha_mul}, true);
                        }
                    }
                }
            }

            // 1e. Classic NATO/TC2 Flight Path Marker (—O—) at projected Velocity Vector (vx, vy)
            if (has_vel) {
                const Vec4 fpm_col = vel_clamped
                    ? Vec4{kFpmCyan.x, kFpmCyan.y, kFpmCyan.z, 0.62f}
                    : kFpmCyan;
                const float wing_len = 11.5f * S;
                const float tail_len = 8.5f * S;
                PushCircleOutline(vx, vy, fpm_r, 2.0f, 24, fpm_col);
                // Left wing, right wing, top vertical tail fin
                PushLine(vx - fpm_r - wing_len, vy, vx - fpm_r, vy, 2.0f, fpm_col);
                PushLine(vx + fpm_r, vy, vx + fpm_r + wing_len, vy, 2.0f, fpm_col);
                PushLine(vx, vy - fpm_r, vx, vy - fpm_r - tail_len, 2.0f, fpm_col);
                PushRect(vx - 1.25f, vy - 1.25f, 2.5f, 2.5f, fpm_col);
            }

            // 1f. Dynamic Phosphor-Green Gun Cross (+) & Boresight Ring at projected (nx, ny)
            {
                const float ret_r = (mode_follow_cam ? 20.0f : 26.0f) * S;
                const float alpha_scale = mode_follow_cam ? 0.85f : 1.0f;
                const Vec4 ring_col = nose_clamped
                    ? Vec4{kGreen.x, kGreen.y, kGreen.z, 0.65f * alpha_scale}
                    : Vec4{kGreen.x, kGreen.y, kGreen.z, kGreen.w * alpha_scale};
                const Vec4 cross_col = nose_clamped
                    ? Vec4{kGreenHi.x, kGreenHi.y, kGreenHi.z, 0.78f * alpha_scale}
                    : Vec4{kGreenHi.x, kGreenHi.y, kGreenHi.z, kGreenHi.w * alpha_scale};

                PushCircleOutline(nx, ny, ret_r, 1.5f, 32, ring_col);
                // 4 cardinal outer ticks on boresight ring
                PushLine(nx, ny - ret_r - 4.5f * S, nx, ny - ret_r + 2.5f * S, 1.5f, ring_col);
                PushLine(nx, ny + ret_r - 2.5f * S, nx, ny + ret_r + 4.5f * S, 1.5f, ring_col);
                PushLine(nx - ret_r - 4.5f * S, ny, nx - ret_r + 2.5f * S, ny, 1.5f, ring_col);
                PushLine(nx + ret_r - 2.5f * S, ny, nx + ret_r + 4.5f * S, ny, 1.5f, ring_col);

                // Crisp Gun Cross (+) with center aiming gap + phosphor center dot
                const float gap = 4.5f * S;
                const float arm = (mode_follow_cam ? 11.0f : 13.5f) * S;
                PushLine(nx - arm, ny, nx - gap, ny, 2.0f, cross_col);
                PushLine(nx + gap, ny, nx + arm, ny, 2.0f, cross_col);
                PushLine(nx, ny - arm, nx, ny - gap, 2.0f, cross_col);
                PushLine(nx, ny + gap, nx, ny + arm, 2.0f, cross_col);
                PushRect(nx - 1.5f, ny - 1.5f, 3.0f, 3.0f, cross_col);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 2. Left Airspeed & Power / G-Load Telemetry (Mode-Differentiated!)
    //    - Mode 1 (Virtual HUD):  Full scrolling Airspeed Tape + Vertical THR/MACH/COLL Bar + G-Meter (+ AOA)
    //    - Mode 0 (Cockpit+Dash): Compact digital Airspeed & Power pill tucked cleanly near UPPER canopy glass!
    //    - Mode 2/3 (Follow):     Compact outer-left digital Airspeed & Power pill (zero clutter over 3D chopper!)
    // ------------------------------------------------------------------------
    if (mode_virtual_hud) {
        const float tape_h = glass_h * 0.86f;
        const float tape_top = cy - tape_h * 0.5f;
        const float tape_bot = cy + tape_h * 0.5f;
        const float rail_x = clip_x0 - 16.0f * S;

        // Vertical airspeed tick ladder scrolling with fl.airspeed_kts
        PushLine(rail_x, tape_top, rail_x, tape_bot, 1.6f, kGreen);
        PushLine(rail_x - 7.0f * S, tape_top, rail_x, tape_top, 1.5f, kGreen);
        PushLine(rail_x - 7.0f * S, tape_bot, rail_x, tape_bot, 1.5f, kGreen);

        const float spd = std::max(0.0f, fl.airspeed_kts);
        const float px_per_kt = tape_h / 120.0f;
        const int base_kt = static_cast<int>(std::floor(spd / 10.0f)) * 10;
        for (int kt = std::max(0, base_kt - 70); kt <= base_kt + 70; kt += 10) {
            const float ty = cy - (static_cast<float>(kt) - spd) * px_per_kt;
            if (ty < tape_top + 2.0f || ty > tape_bot - 2.0f) continue;
            const bool major = (kt % 20 == 0);
            const float tlen = major ? (9.0f * S) : (5.0f * S);
            PushLine(rail_x - tlen, ty, rail_x, ty, major ? 1.5f : 1.1f, kGreen);
            if (major && std::abs(ty - cy) > 17.0f * S) {
                char kbuf[16];
                std::snprintf(kbuf, sizeof(kbuf), "%d", kt);
                const float ks = 0.85f * S;
                const float kw = MeasureUiTextWidth(kbuf, ks);
                PushText(rail_x - tlen - kw - 4.0f * S, ty - 4.0f * ks, ks, kbuf, kGreenDim, true);
            }
        }

        // Framed Airspeed Readout Box: "SPD  248 KTS"
        const float box_w = 114.0f * S;
        const float box_h = 24.0f * S;
        const float box_x = rail_x - box_w - 8.0f * S;
        const float box_y = cy - box_h * 0.5f;
        PushRect(box_x, box_y, box_w, box_h, kGlassBg);
        PushRectOutline(box_x, box_y, box_w, box_h, 1.6f, kGreenHi);
        // Caret pointing right at the tick rail
        PushTri(rail_x - 1.0f, cy,
                box_x + box_w, cy - 5.5f * S,
                box_x + box_w, cy + 5.5f * S, kGreenHi);

        char spd_buf[32];
        std::snprintf(spd_buf, sizeof(spd_buf), "SPD %3.0f KTS", spd);
        const float ss = 1.02f * S;
        PushText(box_x + 7.0f * S, box_y + (box_h - 8.0f * ss) * 0.5f, ss, spd_buf, kGreenHi, true);

        // Vertical THR / MACH / COLL Vectored-Thruster Bar (0-100%, cyan/orange when Turbo/AB active)
        const float thr_w = 14.0f * S;
        const float thr_h = tape_h * 0.78f;
        const float thr_x = std::max(18.0f, box_x - thr_w - 16.0f * S);
        const float thr_y = cy - thr_h * 0.5f;
        const float thr_pct_val = clamp_val(fl.throttle_pct, 0.0f, 100.0f);
        const float thr_frac = clamp_val(thr_pct_val / 100.0f, 0.0f, 1.0f);
        const Vec4 thr_col = hud.turbo_active ? (fl.is_jet ? kAbOrange : kAbCyan) : kGreen;

        PushRect(thr_x, thr_y, thr_w, thr_h, kGlassBg);
        PushRectOutline(thr_x, thr_y, thr_w, thr_h, 1.3f, hud.turbo_active ? thr_col : kGreen);
        const float fill_h = (thr_h - 4.0f) * thr_frac;
        if (fill_h > 0.5f) {
            PushRect(thr_x + 2.0f, thr_y + thr_h - 2.0f - fill_h, thr_w - 4.0f, fill_h, thr_col);
        }
        // Mid-point hover tick on throttle/collective bar
        PushRect(thr_x - 3.0f * S, thr_y + thr_h * 0.5f, 3.0f * S, 1.5f, kGreenDim);

        const char* thr_lbl = fl.is_jet ? "THR" : (is_stealth_heli_heli ? "MACH" : "COLL");
        const float ts = 0.86f * S;
        const float tlw = MeasureUiTextWidth(thr_lbl, ts);
        PushText(thr_x + (thr_w - tlw) * 0.5f, thr_y - 14.0f * S, ts, thr_lbl, thr_col, true);

        char tval[16];
        if (hud.turbo_active) {
            std::snprintf(tval, sizeof(tval), fl.is_jet ? "AB!" : "MAX");
        } else {
            std::snprintf(tval, sizeof(tval), "%d%%", static_cast<int>(thr_pct_val + 0.5f));
        }
        const float tvw = MeasureUiTextWidth(tval, ts);
        PushText(thr_x + (thr_w - tvw) * 0.5f, thr_y + thr_h + 6.0f * S, ts, tval, thr_col, true);

        // Compact G-Meter below airspeed readout (amber > 4.5G, crimson > 6.5G)
        const float g_abs = std::abs(fl.g_load);
        const Vec4 g_col = (g_abs > 6.5f) ? kRed : ((g_abs > 4.5f) ? kAmber : kGreen);
        const float g_h = 20.0f * S;
        const float g_y = tape_bot + 10.0f * S;
        PushRect(box_x, g_y, box_w, g_h, kGlassBg);
        PushRectOutline(box_x, g_y, box_w, g_h, (g_abs > 4.5f) ? 1.8f : 1.2f, g_col);
        char gbuf[32];
        std::snprintf(gbuf, sizeof(gbuf), "G  %4.1f", fl.g_load);
        const float gs = 0.98f * S;
        PushText(box_x + 10.0f * S, g_y + (g_h - 8.0f * gs) * 0.5f, gs, gbuf, g_col, true);

        // Sprint 8: Compact Angle of Attack ("AOA 6.4°") readout below G-meter when flying a jet
        if (fl.is_jet) {
            const float aoa_abs = std::abs(fl.aoa_deg);
            const Vec4 aoa_col = (aoa_abs > 18.0f) ? kRed : ((aoa_abs > 12.0f) ? kAmber : kGreen);
            const float aoa_h = 18.0f * S;
            const float aoa_y = g_y + g_h + 5.0f * S;
            PushRect(box_x, aoa_y, box_w, aoa_h, kGlassBg);
            PushRectOutline(box_x, aoa_y, box_w, aoa_h, (aoa_abs > 12.0f) ? 1.5f : 1.1f, aoa_col);

            char abuf[32];
            std::snprintf(abuf, sizeof(abuf), "AOA %4.1f", fl.aoa_deg);
            const float as_aoa = 0.92f * S;
            const float ax_txt = box_x + 9.0f * S;
            const float ay_txt = aoa_y + (aoa_h - 8.0f * as_aoa) * 0.5f;
            PushText(ax_txt, ay_txt, as_aoa, abuf, aoa_col, true);
            const float deg_cx = ax_txt + MeasureUiTextWidth(abuf, as_aoa) + 3.0f * S;
            const float deg_cy = ay_txt + 2.0f * S;
            PushCircleOutline(deg_cx, deg_cy, 1.9f * S, 1.1f, 8, aoa_col);
        }
    } else {
        // Compact Digital Airspeed & Power Pill:
        //   - Mode 0 (Cockpit+Dash): tucked cleanly at UPPER-LEFT canopy glass (zero overlap with 3D cockpit dash!)
        //   - Mode 2/3 (Follow):     tucked cleanly on OUTER-LEFT flank (zero overlap with centered 3D aircraft!)
        const float spd = std::max(0.0f, fl.airspeed_kts);
        const float box_w = 114.0f * S;
        const float box_h = 22.0f * S;
        const float box_x = mode_cockpit_dash
            ? std::max(18.0f, clip_x0 - box_w - 14.0f * S)
            : std::max(24.0f, cx - glass_w * 0.56f - box_w);
        const float box_y = mode_cockpit_dash
            ? (clip_y0 + 8.0f * S)
            : (cy - 22.0f * S);

        PushRect(box_x, box_y, box_w, box_h, kGlassBg);
        PushRectOutline(box_x, box_y, box_w, box_h, 1.4f, kGreenHi);
        char spd_buf[32];
        std::snprintf(spd_buf, sizeof(spd_buf), "SPD %3.0f KTS", spd);
        const float ss = 0.98f * S;
        PushText(box_x + 7.0f * S, box_y + (box_h - 8.0f * ss) * 0.5f, ss, spd_buf, kGreenHi, true);

        // Compact horizontal Power / Collective bar directly below digital SPD box
        const float thr_pct_val = clamp_val(fl.throttle_pct, 0.0f, 100.0f);
        const float thr_frac = clamp_val(thr_pct_val / 100.0f, 0.0f, 1.0f);
        const Vec4 thr_col = hud.turbo_active ? (fl.is_jet ? kAbOrange : kAbCyan) : kGreen;
        const float pbh = 16.0f * S;
        const float pby = box_y + box_h + 5.0f * S;
        PushRect(box_x, pby, box_w, pbh, kGlassBg);
        PushRectOutline(box_x, pby, box_w, pbh, 1.1f, thr_col);
        const float bar_x = box_x + 44.0f * S;
        const float bar_w = box_w - 50.0f * S;
        PushRect(bar_x, pby + 4.0f * S, bar_w, pbh - 8.0f * S, {0.01f, 0.04f, 0.02f, 0.80f});
        if (thr_frac > 0.01f) {
            PushRect(bar_x, pby + 4.0f * S, bar_w * thr_frac, pbh - 8.0f * S, thr_col);
        }
        const char* plbl = hud.turbo_active
            ? (fl.is_jet ? "AB!" : "MAX")
            : (fl.is_jet ? "THR" : "COLL");
        PushText(box_x + 6.0f * S, pby + (pbh - 8.0f * 0.84f * S) * 0.5f, 0.84f * S, plbl, thr_col, true);
    }

    // ------------------------------------------------------------------------
    // 3. Right Altitude / Elevation, VSI & Flares / Ordnance Telemetry (Mode-Differentiated!)
    //    - Mode 1 (Virtual HUD):  Full scrolling Altitude Tape (ALT M + AGL) + VSI Bar + Flares + Ordnance
    //    - Mode 0 (Cockpit+Dash): Compact digital ALT + VSI + Flares/Ord tucked cleanly near UPPER canopy glass!
    //    - Mode 2/3 (Follow):     Compact outer-right digital ALT + VSI + Flares/Ord (unobstructed 3D chopper!)
    // ------------------------------------------------------------------------
    if (mode_virtual_hud) {
        const float tape_h = glass_h * 0.86f;
        const float tape_top = cy - tape_h * 0.5f;
        const float tape_bot = cy + tape_h * 0.5f;
        const float rail_x = clip_x1 + 16.0f * S;

        // Vertical altitude tick ladder scrolling with fl.altitude_m
        PushLine(rail_x, tape_top, rail_x, tape_bot, 1.6f, kGreen);
        PushLine(rail_x, tape_top, rail_x + 7.0f * S, tape_top, 1.5f, kGreen);
        PushLine(rail_x, tape_bot, rail_x + 7.0f * S, tape_bot, 1.5f, kGreen);

        const float alt = fl.altitude_m;
        const float px_per_m = tape_h / 200.0f;
        const int base_m = static_cast<int>(std::floor(alt / 20.0f)) * 20;
        for (int m = base_m - 120; m <= base_m + 120; m += 20) {
            if (m < 0) continue;
            const float ty = cy - (static_cast<float>(m) - alt) * px_per_m;
            if (ty < tape_top + 2.0f || ty > tape_bot - 2.0f) continue;
            const bool major = (m % 40 == 0);
            const float tlen = major ? (9.0f * S) : (5.0f * S);
            PushLine(rail_x, ty, rail_x + tlen, ty, major ? 1.5f : 1.1f, kGreen);
            if (major && (ty < cy - 30.0f * S || ty > cy + 20.0f * S)) {
                char mbuf[16];
                std::snprintf(mbuf, sizeof(mbuf), "%d", m);
                const float ms = 0.85f * S;
                PushText(rail_x + tlen + 4.0f * S, ty - 4.0f * ms, ms, mbuf, kGreenDim, true);
            }
        }

        // Framed Altitude Readout Box: "ALT  142 M" + crisp "ELEV // AGL" header pill cleanly above box
        const float box_w = 116.0f * S;
        const float box_h = 24.0f * S;
        const float box_x = rail_x + 8.0f * S;
        const float box_y = cy - box_h * 0.5f;
        PushRect(box_x, box_y, box_w, box_h, kGlassBg);
        PushRectOutline(box_x, box_y, box_w, box_h, 1.6f, kGreenHi);
        // Caret pointing left at the tick rail
        PushTri(rail_x + 1.0f, cy,
                box_x, cy - 5.5f * S,
                box_x, cy + 5.5f * S, kGreenHi);

        char alt_buf[32];
        std::snprintf(alt_buf, sizeof(alt_buf), "ALT %4.0f M", alt);
        const float as = 1.02f * S;
        PushText(box_x + 8.0f * S, box_y + (box_h - 8.0f * as) * 0.5f, as, alt_buf, kGreenHi, true);
        {
            const float hdr_h = 12.0f * S;
            const float hdr_y = box_y - hdr_h - 5.0f * S;
            const float hs_el = 0.78f * S;
            PushRect(box_x, hdr_y, box_w, hdr_h, {0.012f, 0.055f, 0.042f, 0.68f});
            PushText(box_x + 8.0f * S, hdr_y + (hdr_h - 8.0f * hs_el) * 0.5f, hs_el, "ELEV // AGL", kVHudCyan, true);
        }

        // Vertical Climb Indicator ("+14 M/S" / "-8 M/S") + Compact VSI Vector Bar
        const float climb = fl.climb_rate_mps;
        const Vec4 vsi_col = (climb < -22.0f && alt < 120.0f) ? kRed : ((climb < -12.0f) ? kAmber : kGreen);
        char vsi_buf[32];
        std::snprintf(vsi_buf, sizeof(vsi_buf), "%+3.0f M/S", climb);
        const float vsi_y = box_y + box_h + 6.0f * S;
        const float vsi_h = 18.0f * S;
        PushRect(box_x, vsi_y, box_w, vsi_h, kGlassBg);
        PushRectOutline(box_x, vsi_y, box_w, vsi_h, 1.1f, vsi_col);
        const float vs = 0.92f * S;
        PushText(box_x + 8.0f * S, vsi_y + (vsi_h - 8.0f * vs) * 0.5f, vs, vsi_buf, vsi_col, true);

        // Thin vertical VSI climb/sink vector bar right of the altitude box
        const float vbar_x = box_x + box_w + 8.0f * S;
        const float vbar_h = tape_h * 0.68f;
        const float vbar_y = cy - vbar_h * 0.5f;
        if (vbar_x + 8.0f * S < W - 16.0f) {
            PushRect(vbar_x, vbar_y, 6.0f * S, vbar_h, kGlassBg);
            PushRect(vbar_x - 2.0f * S, cy - 0.75f, 10.0f * S, 1.5f, kGreenDim);
            const float c_norm = clamp_val(climb / 40.0f, -1.0f, 1.0f);
            const float seg = std::abs(c_norm) * (vbar_h * 0.5f);
            if (seg > 0.5f) {
                if (c_norm >= 0.0f) {
                    PushRect(vbar_x + 1.0f, cy - seg, 4.0f * S, seg, kGreen);
                } else {
                    PushRect(vbar_x + 1.0f, cy, 4.0f * S, seg, vsi_col);
                }
            }
        }

        // Below Altitude Tape: Flares Countermeasure Readiness Pill
        const float fl_y = tape_bot + 10.0f * S;
        const float fl_h = 20.0f * S;
        char flare_buf[40];
        Vec4 flare_col = kGreenHi;
        if (fl.flares_ready) {
            std::snprintf(flare_buf, sizeof(flare_buf), "FLARES: READY [X]");
        } else {
            std::snprintf(flare_buf, sizeof(flare_buf), "FLARES: %.1fs", std::max(0.0f, fl.flares_cooldown));
            flare_col = kAmber;
        }
        const float fs = 0.90f * S;
        const float ftw = MeasureUiTextWidth(flare_buf, fs);
        const float fl_w = std::max(box_w, ftw + 14.0f * S);
        const float fl_x = std::min(box_x, W - fl_w - 14.0f);
        PushRect(fl_x, fl_y, fl_w, fl_h, kGlassBg);
        PushRectOutline(fl_x, fl_y, fl_w, fl_h, 1.3f, flare_col);
        PushText(fl_x + 7.0f * S, fl_y + (fl_h - 8.0f * fs) * 0.5f, fs, flare_buf, flare_col, true);

        // Aircraft Ordnance Mode Readout directly under Flares pill (with live Sprint 48 finite ammo counts!)
        {
            const bool mode1 = (hud.aircraft_ordnance_mode == 1);
            const char* base_lbl = fl.is_a10
                ? (mode1 ? "[V] MK-82" : "[V] AGM-65")
                : (fl.is_jet
                    ? (mode1 ? "[V] MK-82" : "[V] AIM-9")
                    : (mode1 ? "[V] HELLFIRE" : "[V] HYDRA"));
            char ord_lbl[48];
            if (hud.veh_secondary_ammo_max > 0) {
                std::snprintf(ord_lbl, sizeof(ord_lbl), "%s %d/%d", base_lbl, hud.veh_secondary_ammo, hud.veh_secondary_ammo_max);
            } else {
                std::snprintf(ord_lbl, sizeof(ord_lbl), "UNARMED TRANSPORT");
            }
            const bool ord_empty = (hud.veh_secondary_ammo_max > 0 && hud.veh_secondary_ammo <= 0);
            const Vec4 ord_col = ord_empty ? kRed : (mode1 ? kAmber : kGreenHi);
            const Vec4 ord_bg = ord_empty
                ? Vec4{0.14f, 0.03f, 0.03f, 0.72f}
                : (mode1 ? Vec4{0.075f, 0.055f, 0.015f, 0.66f} : kGlassBg);
            const float os = 0.86f * S;
            const float otw = MeasureUiTextWidth(ord_lbl, os);
            const float ord_w = std::max(fl_w, otw + 14.0f * S);
            const float ord_h = 18.0f * S;
            const float ord_x = std::min(box_x, W - ord_w - 14.0f);
            const float ord_y = fl_y + fl_h + 5.0f * S;

            PushRect(ord_x, ord_y, ord_w, ord_h, ord_bg);
            PushRectOutline(ord_x, ord_y, ord_w, ord_h, 1.2f, ord_col);
            PushRect(ord_x, ord_y, 3.0f * S, ord_h, ord_col);
            PushText(ord_x + 7.0f * S, ord_y + (ord_h - 8.0f * os) * 0.5f, os, ord_lbl, ord_col, true);
        }
    } else {
        // Compact Digital Elevation (ALT M) + VSI + Flares & Ordnance Pills:
        //   - Mode 0 (Cockpit+Dash): tucked cleanly at UPPER-RIGHT canopy glass (zero overlap with 3D cockpit dash!)
        //   - Mode 2/3 (Follow):     tucked cleanly on OUTER-RIGHT flank (zero overlap with centered 3D aircraft!)
        const float alt = fl.altitude_m;
        const float climb = fl.climb_rate_mps;
        const Vec4 vsi_col = (climb < -22.0f && alt < 120.0f) ? kRed : ((climb < -12.0f) ? kAmber : kGreen);
        const float box_w = 116.0f * S;
        const float box_h = 22.0f * S;
        const float box_x = mode_cockpit_dash
            ? std::min(W - box_w - 18.0f, clip_x1 + 14.0f * S)
            : std::min(W - box_w - 24.0f, cx + glass_w * 0.56f);
        const float box_y = mode_cockpit_dash
            ? (clip_y0 + 8.0f * S)
            : (cy - 22.0f * S);

        PushRect(box_x, box_y, box_w, box_h, kGlassBg);
        PushRectOutline(box_x, box_y, box_w, box_h, 1.4f, kGreenHi);
        char alt_buf[32];
        std::snprintf(alt_buf, sizeof(alt_buf), "ALT %4.0f M", alt);
        const float as = 0.98f * S;
        PushText(box_x + 8.0f * S, box_y + (box_h - 8.0f * as) * 0.5f, as, alt_buf, kGreenHi, true);

        // Compact VSI line below ALT
        char vsi_buf[32];
        std::snprintf(vsi_buf, sizeof(vsi_buf), "VSI %+3.0f M/S", climb);
        const float vsi_y = box_y + box_h + 5.0f * S;
        const float vsi_h = 16.0f * S;
        PushRect(box_x, vsi_y, box_w, vsi_h, kGlassBg);
        PushRectOutline(box_x, vsi_y, box_w, vsi_h, 1.0f, vsi_col);
        PushText(box_x + 8.0f * S, vsi_y + (vsi_h - 8.0f * 0.84f * S) * 0.5f, 0.84f * S, vsi_buf, vsi_col, true);

        // Compact Flares Pill
        const float fl_y = vsi_y + vsi_h + 6.0f * S;
        const float fl_h = 18.0f * S;
        char flare_buf[36];
        Vec4 flare_col = kGreenHi;
        if (fl.flares_ready) {
            std::snprintf(flare_buf, sizeof(flare_buf), "FLARES: READY [X]");
        } else {
            std::snprintf(flare_buf, sizeof(flare_buf), "FLARES: %.1fs", std::max(0.0f, fl.flares_cooldown));
            flare_col = kAmber;
        }
        const float fs = 0.84f * S;
        const float ftw = MeasureUiTextWidth(flare_buf, fs);
        const float fl_w = std::max(box_w, ftw + 14.0f * S);
        const float fl_x = std::min(box_x, W - fl_w - 14.0f);
        PushRect(fl_x, fl_y, fl_w, fl_h, kGlassBg);
        PushRectOutline(fl_x, fl_y, fl_w, fl_h, 1.2f, flare_col);
        PushText(fl_x + 7.0f * S, fl_y + (fl_h - 8.0f * fs) * 0.5f, fs, flare_buf, flare_col, true);

        // Compact Ordnance Pill (with live Sprint 48 finite ammo counts!)
        const bool mode1 = (hud.aircraft_ordnance_mode == 1);
        const char* base_lbl = fl.is_a10
            ? (mode1 ? "[V] MK-82" : "[V] AGM-65")
            : (fl.is_jet
                ? (mode1 ? "[V] MK-82" : "[V] AIM-9")
                : (mode1 ? "[V] HELLFIRE" : "[V] HYDRA"));
        char ord_lbl[48];
        if (hud.veh_secondary_ammo_max > 0) {
            std::snprintf(ord_lbl, sizeof(ord_lbl), "%s %d/%d", base_lbl, hud.veh_secondary_ammo, hud.veh_secondary_ammo_max);
        } else {
            std::snprintf(ord_lbl, sizeof(ord_lbl), "TRANSPORT (NO ORD)");
        }
        const bool ord_empty = (hud.veh_secondary_ammo_max > 0 && hud.veh_secondary_ammo <= 0);
        const Vec4 ord_col = ord_empty ? kRed : (mode1 ? kAmber : kGreenHi);
        const Vec4 ord_bg = ord_empty ? Vec4{0.14f, 0.03f, 0.03f, 0.72f} : (mode1 ? Vec4{0.075f, 0.055f, 0.015f, 0.66f} : kGlassBg);
        const float os = 0.82f * S;
        const float otw = MeasureUiTextWidth(ord_lbl, os);
        const float ord_w = std::max(fl_w, otw + 14.0f * S);
        const float ord_h = 17.0f * S;
        const float ord_x = std::min(box_x, W - ord_w - 14.0f);
        const float ord_y = fl_y + fl_h + 5.0f * S;
        PushRect(ord_x, ord_y, ord_w, ord_h, ord_bg);
        PushRectOutline(ord_x, ord_y, ord_w, ord_h, 1.1f, ord_col);
        PushRect(ord_x, ord_y, 3.0f * S, ord_h, ord_col);
        PushText(ord_x + 7.0f * S, ord_y + (ord_h - 8.0f * os) * 0.5f, os, ord_lbl, ord_col, true);
    }

    // ------------------------------------------------------------------------
    // 4. Top Heading Compass Strip (tucked below Squad Order / War Bar, ZERO overlap)
    // ------------------------------------------------------------------------
    {
        const float hdg_w = clamp_val(340.0f * S, 240.0f, 440.0f);
        const float hdg_h = 34.0f * S;
        const float hdg_x = cx - hdg_w * 0.5f;
        const float hdg_y = std::min(top_safe_y + 2.0f, clip_y0 - hdg_h - 6.0f);

        PushRect(hdg_x, hdg_y, hdg_w, hdg_h, kGlassBg);
        PushLine(hdg_x, hdg_y + hdg_h, hdg_x + hdg_w, hdg_y + hdg_h, 1.4f, kGreen);
        PushLine(hdg_x, hdg_y, hdg_x, hdg_y + 6.0f * S, 1.3f, kGreenDim);
        PushLine(hdg_x + hdg_w, hdg_y, hdg_x + hdg_w, hdg_y + 6.0f * S, 1.3f, kGreenDim);

        float hdg = std::fmod(fl.heading_deg, 360.0f);
        if (hdg < 0.0f) hdg += 360.0f;
        const int hdg_int = static_cast<int>(std::round(hdg)) % 360;

        // Center framed readout box: "HDG 042"
        char hdg_buf[24];
        std::snprintf(hdg_buf, sizeof(hdg_buf), "HDG %03d", hdg_int);
        const float hs = 0.96f * S;
        const float htw = MeasureUiTextWidth(hdg_buf, hs);
        const float cbox_w = htw + 14.0f * S;
        const float cbox_h = 16.0f * S;
        const float cbox_x = cx - cbox_w * 0.5f;
        const float cbox_y = hdg_y + 2.0f * S;

        const float px_per_deg_h = (hdg_w - 16.0f * S) / 90.0f;
        const int start_d = static_cast<int>(std::floor(hdg / 5.0f)) * 5 - 45;
        const int end_d = start_d + 95;
        const float tick_y_bot = hdg_y + hdg_h;
        for (int d = start_d; d <= end_d; d += 5) {
            const float sx = cx + (static_cast<float>(d) - hdg) * px_per_deg_h;
            if (sx < hdg_x + 6.0f * S || sx > hdg_x + hdg_w - 6.0f * S) continue;

            const int wd = ((d % 360) + 360) % 360;
            const bool major = (wd % 15 == 0);
            const float tlen = major ? (8.0f * S) : (4.5f * S);
            PushLine(sx, tick_y_bot - tlen, sx, tick_y_bot, major ? 1.5f : 1.1f, kGreen);

            // Draw cardinal/intercardinal or numeric degree labels outside the center HDG box
            if (std::abs(sx - cx) > cbox_w * 0.56f) {
                const char* card = nullptr;
                switch (wd) {
                case 0:   card = "N";  break;
                case 45:  card = "NE"; break;
                case 90:  card = "E";  break;
                case 135: card = "SE"; break;
                case 180: card = "S";  break;
                case 225: card = "SW"; break;
                case 270: card = "W";  break;
                case 315: card = "NW"; break;
                default:  break;
                }
                char nbuf[8];
                const char* lbl = card;
                if (!lbl && (wd % 30 == 0)) {
                    std::snprintf(nbuf, sizeof(nbuf), "%02d", wd / 10);
                    lbl = nbuf;
                }
                if (lbl) {
                    const float cs = card ? (0.92f * S) : (0.82f * S);
                    const float cw = MeasureUiTextWidth(lbl, cs);
                    PushText(sx - cw * 0.5f, hdg_y + 6.0f * S, cs, lbl, card ? kGreenHi : kGreenDim, true);
                }
            }
        }

        // Draw center HDG box & index caret on top of tape
        PushRect(cbox_x, cbox_y, cbox_w, cbox_h, {0.01f, 0.06f, 0.03f, 0.88f});
        PushRectOutline(cbox_x, cbox_y, cbox_w, cbox_h, 1.3f, kGreenHi);
        PushText(cbox_x + 7.0f * S, cbox_y + (cbox_h - 8.0f * hs) * 0.5f, hs, hdg_buf, kGreenHi, true);
        PushTri(cx, tick_y_bot - 2.0f,
                cx - 4.5f * S, cbox_y + cbox_h + 1.0f,
                cx + 4.5f * S, cbox_y + cbox_h + 1.0f, kGreenHi);

        // --------------------------------------------------------------------
        // Sprint 35: Crisp 4-Stage Camera Mode Indicator Tag directly below Heading Compass
        // --------------------------------------------------------------------
        const float hdg_bot = hdg_y + hdg_h;
        float cam_pill_bot = hdg_bot;
        {
            const char* cam_mode_lbl =
                (cam_mode == 0u) ? "CAM [C]: 1/4 COCKPIT DASH" :
                (cam_mode == 1u) ? "CAM [C]: 2/4 VIRTUAL HUD" :
                (cam_mode == 2u) ? "CAM [C]: 3/4 FOLLOW CLOSE" :
                                   "CAM [C]: 4/4 FOLLOW WIDE";
            const Vec4 cam_col = mode_virtual_hud ? kVHudCyan : (mode_cockpit_dash ? kGreenHi : kAbCyan);
            const Vec4 cam_bg  = mode_virtual_hud
                ? Vec4{0.012f, 0.068f, 0.056f, 0.78f}
                : Vec4{0.015f, 0.050f, 0.035f, 0.68f};
            const float cs_m = 0.84f * S;
            const float ctw_m = MeasureUiTextWidth(cam_mode_lbl, cs_m);
            const float cpw = ctw_m + 18.0f * S;
            const float cph = 16.0f * S;
            const float cpx = cx - cpw * 0.5f;
            const float cpy = hdg_bot + 3.0f * S;
            PushRect(cpx, cpy, cpw, cph, cam_bg);
            PushRectOutline(cpx, cpy, cpw, cph, mode_virtual_hud ? 1.3f : 1.0f, cam_col);
            PushRect(cpx, cpy, 3.0f * S, cph, cam_col);
            PushText(cpx + (cpw - ctw_m) * 0.5f, cpy + (cph - 8.0f * cs_m) * 0.5f, cs_m, cam_mode_lbl, cam_col, true);
            cam_pill_bot = cpy + cph;
        }

        // --------------------------------------------------------------------
        // Sprint 12: Prominent Top-Center-of-Glass RWR Threat & Flare Spoof Alerts
        // --------------------------------------------------------------------
        const float alert_h = 26.0f * S;
        const float alert_base_y = std::max(cam_pill_bot + 5.0f * S, clip_y0 - alert_h - 8.0f * S);
        bool drew_rwr_banner = false;

        if (fl.rwr_missile_inbound) {
            const float mflash = 0.5f + 0.5f * std::sin(frame.time_sec * 18.0f);
            const float a = 0.62f + 0.38f * mflash;
            const int mdist = std::max(0, static_cast<int>(std::round(fl.rwr_missile_dist_m)));
            char mbuf[96];
            if (fl.rwr_threat_count > 1u) {
                std::snprintf(mbuf, sizeof(mbuf), "! MISSILE INBOUND x%u  %d M  --  POP FLARES [X] !",
                              fl.rwr_threat_count, mdist);
            } else {
                std::snprintf(mbuf, sizeof(mbuf), "! MISSILE INBOUND  %d M  --  POP FLARES [X] !", mdist);
            }
            const float ms = 1.12f * S;
            const float mtw = MeasureUiTextWidth(mbuf, ms);
            const float mbw = mtw + 28.0f * S;
            const float mbx = clamp_val(cx - mbw * 0.5f, 16.0f, W - mbw - 16.0f);
            const float mby = alert_base_y;

            const Vec4 mbg = {0.26f + 0.14f * mflash, 0.015f, 0.020f, 0.86f + 0.10f * mflash};
            const Vec4 mbd = {1.00f, 0.16f + 0.14f * mflash, 0.14f, a};
            const Vec4 mtxt = {1.00f, 0.90f + 0.10f * mflash, 0.86f, 1.00f};

            PushRect(mbx, mby, mbw, alert_h, mbg);
            PushRectOutline(mbx, mby, mbw, alert_h, 2.2f, mbd);
            PushRect(mbx, mby, 5.0f * S, alert_h, mbd);
            PushRect(mbx + mbw - 5.0f * S, mby, 5.0f * S, alert_h, mbd);
            PushText(mbx + (mbw - mtw) * 0.5f, mby + (alert_h - 8.0f * ms) * 0.5f, ms, mbuf, mtxt, true);
            drew_rwr_banner = true;
        } else if (fl.rwr_lock_warning) {
            const float lpulse = 0.5f + 0.5f * std::sin(frame.time_sec * 8.0f);
            const char* lbuf = "RWR: RADAR LOCK WARNING";
            const float ls = 1.10f * S;
            const float ltw = MeasureUiTextWidth(lbuf, ls);
            const float lbw = ltw + 28.0f * S;
            const float lbx = clamp_val(cx - lbw * 0.5f, 16.0f, W - lbw - 16.0f);
            const float lby = alert_base_y;

            const Vec4 lbg = {0.16f, 0.095f, 0.015f, 0.86f};
            const Vec4 lbd = {1.00f, 0.78f, 0.16f, 0.78f + 0.22f * lpulse};
            const Vec4 ltxt = {1.00f, 0.86f, 0.30f, 1.00f};

            PushRect(lbx, lby, lbw, alert_h, lbg);
            PushRectOutline(lbx, lby, lbw, alert_h, 1.8f, lbd);
            PushRect(lbx, lby, 4.5f * S, alert_h, lbd);
            PushRect(lbx + lbw - 4.5f * S, lby, 4.5f * S, alert_h, lbd);
            PushText(lbx + (lbw - ltw) * 0.5f, lby + (alert_h - 8.0f * ls) * 0.5f, ls, lbuf, ltxt, true);
            drew_rwr_banner = true;
        }

        // Emerald Celebration Pill when Flares Decoy an Incoming Missile!
        if (fl.flare_spoof_banner_timer > 0.01f) {
            const float fade = clamp_val(fl.flare_spoof_banner_timer / 0.40f, 0.0f, 1.0f);
            const float epulse = 0.5f + 0.5f * std::sin(frame.time_sec * 10.0f);
            const char* sbuf = "MISSILE SPOOFED BY FLARES!";
            const float ss = 1.08f * S;
            const float stw = MeasureUiTextWidth(sbuf, ss);
            const float sbw = stw + 28.0f * S;
            const float sbh = 24.0f * S;
            const float sbx = clamp_val(cx - sbw * 0.5f, 16.0f, W - sbw - 16.0f);
            const float sby = drew_rwr_banner
                ? std::max(hdg_bot + 4.0f * S, alert_base_y - sbh - 6.0f * S)
                : alert_base_y;

            const Vec4 ebg = {0.020f, 0.155f, 0.085f, 0.90f * fade};
            const Vec4 ebd = {0.20f, 1.00f, 0.56f, (0.76f + 0.24f * epulse) * fade};
            const Vec4 etxt = {0.58f, 1.00f, 0.78f, fade};

            PushRect(sbx, sby, sbw, sbh, ebg);
            PushRectOutline(sbx, sby, sbw, sbh, 1.8f, ebd);
            PushRect(sbx, sby, 4.5f * S, sbh, ebd);
            PushRect(sbx + sbw - 4.5f * S, sby, 4.5f * S, sbh, ebd);
            PushText(sbx + (sbw - stw) * 0.5f, sby + (sbh - 8.0f * ss) * 0.5f, ss, sbuf, etxt, true);
        }
    }

    // ------------------------------------------------------------------------
    // 5. 3D Target Lock-On Diamond & Sprint 8 Air-to-Air Lead-Computing Pipper
    // ------------------------------------------------------------------------
    if (fl.missile_locked) {
        const float margin = 46.0f * S;
        bool lock_valid = false;
        float sx = 0.0f;
        float sy = 0.0f;
        float lock_r = 18.0f * S;

        float raw_sx = 0.0f;
        float raw_sy = 0.0f;
        if (project_world_to_screen(fl.lock_world_pos, raw_sx, raw_sy)) {
            sx = clamp_val(raw_sx, margin, W - margin);
            sy = clamp_val(raw_sy, margin, H - margin);
            lock_valid = true;

            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 12.0f);
            const Vec4 lock_col = lerp(kRed, kAmber, pulse * 0.55f);
            lock_r = (18.0f + pulse * 4.5f) * S;

            // Pulsing Crimson/Amber Diamond Box
            PushLine(sx, sy - lock_r, sx + lock_r, sy, 2.2f, lock_col);
            PushLine(sx + lock_r, sy, sx, sy + lock_r, 2.2f, lock_col);
            PushLine(sx, sy + lock_r, sx - lock_r, sy, 2.2f, lock_col);
            PushLine(sx - lock_r, sy, sx, sy - lock_r, 2.2f, lock_col);

            // Inner lock-on corner pips + center dot
            const float ir = lock_r * 0.42f;
            PushRectOutline(sx - ir, sy - ir, ir * 2.0f, ir * 2.0f, 1.3f, kAmber);
            PushRect(sx - 2.0f, sy - 2.0f, 4.0f, 4.0f, kRed);

            // "LOCK // <TARGET> <DIST>M" label below diamond
            std::string tname = to_upper_trimmed(fl.lock_target_name, 18);
            if (tname.empty()) tname = "TARGET";
            const int lock_dist_m = std::max(1, static_cast<int>(std::round(length(fl.lock_world_pos - frame.camera_pos))));
            char lock_dist_buf[24];
            std::snprintf(lock_dist_buf, sizeof(lock_dist_buf), " %dM", lock_dist_m);
            std::string lock_lbl = "LOCK // " + tname + lock_dist_buf;
            const float ls = 0.96f * S;
            const float lw = MeasureUiTextWidth(lock_lbl, ls);
            const float lx = clamp_val(sx - lw * 0.5f, 12.0f, W - lw - 12.0f);
            const float ly = clamp_val(sy + lock_r + 6.0f * S, 12.0f, H - 20.0f);
            PushRect(lx - 4.0f, ly - 2.0f, lw + 8.0f, 8.0f * ls + 4.0f, {0.16f, 0.02f, 0.02f, 0.78f});
            PushRectOutline(lx - 4.0f, ly - 2.0f, lw + 8.0f, 8.0f * ls + 4.0f, 1.1f, lock_col);
            PushText(lx, ly, ls, lock_lbl, lock_col, true);
        }

        // Sprint 8: 3D-Projected Air-to-Air Lead-Computing Gun Pipper
        if (fl.lead_pipper_valid) {
            float raw_lx = 0.0f;
            float raw_ly = 0.0f;
            if (project_world_to_screen(fl.lead_pipper_world_pos, raw_lx, raw_ly)) {
                const float lpx = clamp_val(raw_lx, margin, W - margin);
                const float lpy = clamp_val(raw_ly, margin, H - margin);

                const float lpulse = 0.5f + 0.5f * std::sin(frame.time_sec * 10.0f);
                const Vec4 lead_col = lerp(kAmber, kRed, 0.35f + 0.45f * lpulse);
                const float lead_r = (11.5f + lpulse * 2.5f) * S;

                // Clean tether line connecting Lead Circle -> Locked Target Diamond
                if (lock_valid) {
                    const float tdx = sx - lpx;
                    const float tdy = sy - lpy;
                    const float tdist = std::sqrt(tdx * tdx + tdy * tdy);
                    const float t_start = lead_r + 2.5f * S;
                    const float t_end = lock_r + 2.5f * S;
                    if (tdist > t_start + t_end + 2.0f) {
                        const float tux = tdx / tdist;
                        const float tuy = tdy / tdist;
                        PushDashedLine(
                            lpx + tux * t_start, lpy + tuy * t_start,
                            sx  - tux * t_end,   sy  - tuy * t_end,
                            5.0f * S, 4.0f * S, 1.5f,
                            {lead_col.x, lead_col.y, lead_col.z, 0.78f});
                    }
                }

                // Pulsing amber-red Lead Circle + aiming micro-ticks + bright center pip
                PushCircleOutline(lpx, lpy, lead_r, 2.0f, 24, lead_col);
                PushLine(lpx - lead_r - 3.5f * S, lpy, lpx - lead_r + 1.5f * S, lpy, 1.4f, lead_col);
                PushLine(lpx + lead_r - 1.5f * S, lpy, lpx + lead_r + 3.5f * S, lpy, 1.4f, lead_col);
                PushLine(lpx, lpy - lead_r - 3.5f * S, lpx, lpy - lead_r + 1.5f * S, 1.4f, lead_col);
                PushLine(lpx, lpy + lead_r - 1.5f * S, lpx, lpy + lead_r + 3.5f * S, 1.4f, lead_col);
                PushRect(lpx - 2.0f, lpy - 2.0f, 4.0f, 4.0f, kAmber);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 6. Stall Warning ("STALL // PULL UP" flashing crimson below boresight)
    // ------------------------------------------------------------------------
    if (fl.stall_warning) {
        const float flash = 0.5f + 0.5f * std::sin(frame.time_sec * 14.0f);
        const float a = 0.48f + 0.52f * flash;
        const Vec4 scol = {kRed.x, kRed.y, kRed.z, a};
        const std::string stxt = "STALL // PULL UP";
        const float ss = 1.35f * S;
        const float stw = MeasureUiTextWidth(stxt, ss);
        const float sbw = stw + 26.0f * S;
        const float sbh = 26.0f * S;
        const float sbx = cx - sbw * 0.5f;
        const float sby = cy + 56.0f * S;

        PushRect(sbx, sby, sbw, sbh, {0.22f, 0.02f, 0.02f, 0.80f * a});
        PushRectOutline(sbx, sby, sbw, sbh, 2.0f, scol);
        PushText(sbx + (sbw - stw) * 0.5f, sby + (sbh - 8.0f * ss) * 0.5f, ss, stxt, scol, true);
    }

    // ------------------------------------------------------------------------
    // 7. Flight Stick / FFB Status Pill, A-10 GAU-8 Tag & Sprint 8 Live Stick Cyclic Box
    // ------------------------------------------------------------------------
    {
        const float px = std::floor(16.0f * S);
        const float pw = std::floor(std::min(352.0f * S, W * 0.36f));
        const float ph = std::floor(22.0f * S);
        const float py = std::max(std::floor(116.0f * S), bottom_left_panel_top_y - ph - std::floor(6.0f * S));

        // Sprint 12: Crisp A-10 Warthog "GAU-8/A 30MM AVENGER" tag directly above bottom-left pills
        float stack_top_y = py;
        if (fl.is_a10) {
            const float kA10H = std::floor(20.0f * S);
            const float a10_y = std::max(std::floor(114.0f * S), py - kA10H - std::floor(5.0f * S));
            const char* a10_lbl = "GAU-8/A 30MM AVENGER";
            const float as = 0.94f * S;
            const float atw = MeasureUiTextWidth(a10_lbl, as);
            const float a10_w = std::max(216.0f * S, atw + 24.0f * S);
            const Vec4 a10_accent = {1.00f, 0.72f, 0.16f, 0.96f};
            const Vec4 a10_bg     = {0.10f, 0.065f, 0.015f, 0.86f};
            const Vec4 a10_txt    = {1.00f, 0.88f, 0.42f, 1.00f};

            PushRect(px, a10_y, a10_w, kA10H, a10_bg);
            PushRectOutline(px, a10_y, a10_w, kA10H, 1.25f, a10_accent);
            PushRect(px, a10_y, 4.0f * S, kA10H, a10_accent);
            PushText(px + 10.0f * S, a10_y + (kA10H - 8.0f * as) * 0.5f, as, a10_lbl, a10_txt, true);
            stack_top_y = a10_y;
        }

        // Sprint 8 + Sprint 35: Compact Cyclic/Stick Deflection Box + Twist Rudder (Rz) bar
        if (fl.flight_stick_active || mode_virtual_hud) {
            const float kBoxSz = std::floor(72.0f * S);
            const float kRzH = std::floor(10.0f * S);
            const float kRzGap = std::floor(2.0f * S);
            const float total_h = kBoxSz + kRzGap + kRzH;
            const float bx = px;
            const float by = std::max(std::floor(112.0f * S), stack_top_y - total_h - std::floor(6.0f * S));
            const float scx = bx + kBoxSz * 0.5f;
            const float scy = by + kBoxSz * 0.5f;
            const float travel = (kBoxSz * 0.5f) - 6.0f * S;

            const Vec4 em_border = {0.18f, 1.00f, 0.52f, 0.86f};
            const Vec4 em_axis   = {0.18f, 0.86f, 0.44f, 0.34f};
            const Vec4 em_tether = {0.22f, 1.00f, 0.56f, 0.82f};
            const Vec4 em_glow   = {0.18f, 1.00f, 0.52f, 0.30f};
            const Vec4 em_dot    = {0.46f, 1.00f, 0.72f, 1.00f};
            const Vec4 box_bg    = {0.015f, 0.065f, 0.040f, 0.72f};

            PushRect(bx, by, kBoxSz, kBoxSz, box_bg);
            PushRectOutline(bx, by, kBoxSz, kBoxSz, 1.25f, em_border);

            PushLine(bx + 4.0f * S, scy, bx + kBoxSz - 4.0f * S, scy, 1.0f, em_axis);
            PushLine(scx, by + 4.0f * S, scx, by + kBoxSz - 4.0f * S, 1.0f, em_axis);
            PushCircleOutline(scx, scy, 5.5f * S, 1.0f, 16, em_axis);

            PushText(bx + 4.0f * S, by + 3.0f * S, 0.68f * S, fl.is_jet ? "STICK" : "CYCL", {0.26f, 0.92f, 0.52f, 0.68f}, false);

            const float sx_val = fl.flight_stick_active
                ? clamp_val(fl.stick_x, -1.0f, 1.0f)
                : clamp_val(-fl.roll_rad / 0.65f, -1.0f, 1.0f);
            const float sy_val = fl.flight_stick_active
                ? clamp_val(fl.stick_y, -1.0f, 1.0f)
                : clamp_val(-fl.pitch_rad / 0.55f, -1.0f, 1.0f);
            const float dot_x = scx + sx_val * travel;
            const float dot_y = scy - sy_val * travel;
            if (std::abs(dot_x - scx) > 0.75f || std::abs(dot_y - scy) > 0.75f) {
                PushLine(scx, scy, dot_x, dot_y, 1.7f, em_tether);
            }
            PushRect(dot_x - 4.5f * S, dot_y - 4.5f * S, 9.0f * S, 9.0f * S, em_glow);
            PushRect(dot_x - 2.5f * S, dot_y - 2.5f * S, 5.0f * S, 5.0f * S, em_dot);

            const float rz_y = by + kBoxSz + kRzGap;
            PushRect(bx, rz_y, kBoxSz, kRzH, box_bg);
            PushRectOutline(bx, rz_y, kBoxSz, kRzH, 1.1f, em_border);
            PushRect(scx - 0.75f, rz_y + 1.0f, 1.5f, kRzH - 2.0f, em_axis);
            const float rz_val = clamp_val(fl.stick_rz, -1.0f, 1.0f);
            const float rz_half_w = (kBoxSz * 0.5f) - 2.0f;
            const float rz_fill = std::abs(rz_val) * rz_half_w;
            if (rz_fill > 0.5f) {
                const float fill_x = (rz_val >= 0.0f) ? scx : (scx - rz_fill);
                PushRect(fill_x, rz_y + 2.0f, rz_fill, kRzH - 4.0f, em_tether);
            }
            const float rz_pip_x = scx + rz_val * rz_half_w;
            PushRect(rz_pip_x - 1.5f, rz_y + 1.0f, 3.0f, kRzH - 2.0f, em_dot);
            PushText(bx + kBoxSz + 5.0f * S, rz_y + 2.0f * S, 0.72f * S, "RZ", {0.26f, 0.92f, 0.52f, 0.75f}, true);
        }

        std::string stick_upper = to_upper_trimmed(fl.stick_name, 26);
        std::string pill_txt;
        Vec4 accent = {0.58f, 0.68f, 0.76f, 0.88f};
        Vec4 bg = {0.04f, 0.06f, 0.09f, 0.80f};
        Vec4 tcol = {0.72f, 0.80f, 0.88f, 0.90f};

        if (fl.flight_stick_active && fl.ffb_connected) {
            pill_txt = "FFB STICK: FULL 6-DOF DYNAMICS";
            accent = {0.18f, 1.00f, 0.52f, 0.96f};
            bg = {0.03f, 0.11f, 0.07f, 0.86f};
            tcol = {0.32f, 1.00f, 0.60f, 1.00f};
        } else if (fl.flight_stick_active) {
            pill_txt = "FLIGHT STICK: FULL 6-DOF DYNAMICS";
            accent = {0.26f, 0.88f, 1.00f, 0.94f};
            bg = {0.03f, 0.08f, 0.12f, 0.84f};
            tcol = {0.42f, 0.92f, 1.00f, 0.98f};
        } else if (fl.ffb_connected || !stick_upper.empty()) {
            pill_txt = "MOUSE/KB: AUTO-STABLE [MOVE STICK=6DOF]";
            accent = {0.26f, 0.88f, 1.00f, 0.94f};
            bg = {0.03f, 0.08f, 0.12f, 0.84f};
            tcol = {0.48f, 0.94f, 1.00f, 0.98f};
        } else {
            pill_txt = "MOUSE/KB: AUTO-STABLE FLIGHT";
        }

        const float ps = 0.94f * S;
        const size_t max_chars = static_cast<size_t>(std::max(8.0f, (pw - 22.0f * S) / (8.0f * kHudFontAdvanceRatio * ps)));
        if (pill_txt.size() > max_chars && max_chars > 2) {
            pill_txt.resize(max_chars - 2);
            pill_txt += "..";
        }

        PushRect(px, py, pw, ph, bg);
        PushRectOutline(px, py, pw, ph, 1.2f, accent);
        PushRect(px, py, 4.0f * S, ph, accent);
        PushText(px + 10.0f * S, py + (ph - 8.0f * ps) * 0.5f, ps, pill_txt, tcol, true);
    }

    // ------------------------------------------------------------------------
    // 8. Sprint 12: Compact Circular Military Green RWR Threat Scope
    // ------------------------------------------------------------------------
    {
        const float kRwrSz = std::floor(74.0f * S);
        const float cmd_top_y = H - std::floor(std::min(90.0f * S, H * 0.14f)) - std::floor(16.0f * S);
        const float rwr_x = W - std::floor(16.0f * S) - kRwrSz;
        const float rwr_y = cmd_top_y - kRwrSz - std::floor(8.0f * S);
        const float rcx = rwr_x + kRwrSz * 0.5f;
        const float rcy = rwr_y + kRwrSz * 0.5f;
        const float r_outer = 33.0f * S;
        const float r_inner = 16.5f * S;

        const float mflash = 0.5f + 0.5f * std::sin(frame.time_sec * 18.0f);
        const float lpulse = 0.5f + 0.5f * std::sin(frame.time_sec * 9.0f);

        const Vec4 scope_bg   = {0.010f, 0.038f, 0.020f, 0.80f};
        const Vec4 disc_fill  = {0.015f, 0.075f, 0.036f, 0.52f};
        const Vec4 ring_outer = fl.rwr_missile_inbound
            ? Vec4{1.00f, 0.20f, 0.16f, 0.65f + 0.35f * mflash}
            : (fl.rwr_lock_warning
                ? Vec4{1.00f, 0.78f, 0.16f, 0.74f + 0.24f * lpulse}
                : Vec4{0.18f, 0.96f, 0.42f, 0.84f});
        const Vec4 frame_bd = fl.rwr_missile_inbound
            ? Vec4{1.00f, 0.18f, 0.14f, 0.70f + 0.30f * mflash}
            : (fl.rwr_lock_warning
                ? Vec4{1.00f, 0.78f, 0.16f, 0.82f}
                : Vec4{0.18f, 0.88f, 0.42f, 0.72f});

        // Dark tactical scope housing + circular green phosphor CRT disc
        PushRect(rwr_x, rwr_y, kRwrSz, kRwrSz, scope_bg);
        PushRectOutline(rwr_x, rwr_y, kRwrSz, kRwrSz, fl.rwr_missile_inbound ? 1.6f : 1.15f, frame_bd);

        constexpr int kDiscSegs = 28;
        const float dstep = kTwoPi / static_cast<float>(kDiscSegs);
        for (int i = 0; i < kDiscSegs; ++i) {
            const float a0 = static_cast<float>(i) * dstep;
            const float a1 = static_cast<float>(i + 1) * dstep;
            PushTri(rcx, rcy,
                    rcx + std::cos(a0) * r_outer, rcy + std::sin(a0) * r_outer,
                    rcx + std::cos(a1) * r_outer, rcy + std::sin(a1) * r_outer,
                    disc_fill);
        }

        // Outer & inner range rings + 12/3/6/9 o'clock cardinal azimuth ticks
        PushCircleOutline(rcx, rcy, r_outer, fl.rwr_missile_inbound ? 1.6f : 1.25f, 28, ring_outer);
        PushCircleOutline(rcx, rcy, r_inner, 1.0f, 20, {0.16f, 0.82f, 0.36f, 0.42f});
        const Vec4 axis_col = {0.16f, 0.82f, 0.36f, 0.34f};
        PushLine(rcx, rcy - r_outer, rcx, rcy - 9.0f, 1.0f, axis_col);
        PushLine(rcx, rcy + 9.0f, rcx, rcy + r_outer, 1.0f, axis_col);
        PushLine(rcx - r_outer, rcy, rcx - 9.0f, rcy, 1.0f, axis_col);
        PushLine(rcx + 9.0f, rcy, rcx + r_outer, rcy, 1.0f, axis_col);

        // Center aircraft silhouette icon pointing UP (12 o'clock = nose forward)
        const Vec4 own_col = {0.36f, 1.00f, 0.56f, 0.96f};
        PushLine(rcx, rcy - 5.5f, rcx, rcy + 5.5f, 1.6f, own_col);         // fuselage
        PushLine(rcx - 6.5f, rcy - 0.5f, rcx + 6.5f, rcy - 0.5f, 1.6f, own_col); // main wing
        PushLine(rcx - 3.2f, rcy + 4.5f, rcx + 3.2f, rcy + 4.5f, 1.3f, own_col); // tailplane

        // Subtle "RWR" corner label (top-left) and threat count if > 1 (top-right)
        PushText(rwr_x + 3.0f * S, rwr_y + 2.5f * S, 0.62f * S, "RWR", {0.30f, 0.96f, 0.50f, 0.80f}, false);
        if (fl.rwr_missile_inbound && fl.rwr_threat_count > 1u) {
            char cnt_buf[12];
            std::snprintf(cnt_buf, sizeof(cnt_buf), "x%u", fl.rwr_threat_count);
            const float cw_txt = MeasureUiTextWidth(cnt_buf, 0.64f * S);
            PushText(rwr_x + kRwrSz - cw_txt - 3.0f * S, rwr_y + 2.5f * S, 0.64f * S, cnt_buf,
                     {1.00f, 0.34f, 0.28f, 0.98f}, false);
        }

        // Threat emitter / incoming missile symbol at relative bearing fl.rwr_threat_bearing_rad
        // (0 = ahead / 12 o'clock, +pi/2 = right / 3 o'clock, pi = behind / 6 o'clock)
        if (fl.rwr_missile_inbound) {
            const float dx = std::sin(fl.rwr_threat_bearing_rad);
            const float dy = -std::cos(fl.rwr_threat_bearing_rad);
            const float dist_norm = (fl.rwr_missile_dist_m > 1.0f)
                ? clamp_val(fl.rwr_missile_dist_m / 520.0f, 0.28f, 0.80f)
                : 0.58f;
            const float tx = rcx + dx * (r_outer * dist_norm);
            const float ty = rcy + dy * (r_outer * dist_norm);

            // Threat bearing vector line + flashing crimson MSL diamond
            const Vec4 mcol = {1.00f, 0.16f + 0.12f * mflash, 0.14f, 0.62f + 0.38f * mflash};
            PushLine(rcx + dx * 7.0f, rcy + dy * 7.0f, tx, ty, 1.3f, {1.00f, 0.18f, 0.14f, 0.45f});

            const float dr = 5.2f + 1.4f * mflash;
            PushLine(tx, ty - dr, tx + dr, ty, 1.8f, mcol);
            PushLine(tx + dr, ty, tx, ty + dr, 1.8f, mcol);
            PushLine(tx, ty + dr, tx - dr, ty, 1.8f, mcol);
            PushLine(tx - dr, ty, tx, ty - dr, 1.8f, mcol);
            PushRect(tx - 1.75f, ty - 1.75f, 3.5f, 3.5f, {1.00f, 0.88f, 0.72f, 0.96f});

            // Compact bottom readout inside scope: "MSL 240M"
            const int mdist = std::max(0, static_cast<int>(std::round(fl.rwr_missile_dist_m)));
            char mtag[20];
            std::snprintf(mtag, sizeof(mtag), "MSL %dM", mdist);
            const float ms = 0.64f * S;
            const float mtw = MeasureUiTextWidth(mtag, ms);
            const float mtx = rcx - mtw * 0.5f;
            const float mty = rwr_y + kRwrSz - 8.5f * S;
            PushRect(rwr_x + 2.0f * S, mty - 1.5f * S, kRwrSz - 4.0f * S, 9.0f * S, {0.20f, 0.02f, 0.02f, 0.86f});
            PushText(mtx, mty, ms, mtag, {1.00f, 0.42f + 0.32f * mflash, 0.34f, 1.00f}, false);
        } else if (fl.rwr_lock_warning) {
            const float dx = std::sin(fl.rwr_threat_bearing_rad);
            const float dy = -std::cos(fl.rwr_threat_bearing_rad);
            const float tx = rcx + dx * (r_outer * 0.74f);
            const float ty = rcy + dy * (r_outer * 0.74f);

            const Vec4 acol = {1.00f, 0.78f, 0.16f, 0.68f + 0.32f * lpulse};
            PushLine(rcx + dx * 7.0f, rcy + dy * 7.0f, tx, ty, 1.1f, {1.00f, 0.78f, 0.16f, 0.34f});

            // Pulsing amber SAM/LOCK caret (^) + center pip
            const float cr = 4.6f + 0.8f * lpulse;
            PushLine(tx - cr, ty + cr * 0.6f, tx, ty - cr * 0.8f, 1.8f, acol);
            PushLine(tx, ty - cr * 0.8f, tx + cr, ty + cr * 0.6f, 1.8f, acol);
            PushRect(tx - 1.5f, ty + 0.5f, 3.0f, 3.0f, acol);

            const char* ltag = "SAM/LOCK";
            const float ls = 0.64f * S;
            const float ltw = MeasureUiTextWidth(ltag, ls);
            const float ltx = rcx - ltw * 0.5f;
            const float lty = rwr_y + kRwrSz - 8.5f * S;
            PushRect(rwr_x + 2.0f * S, lty - 1.5f * S, kRwrSz - 4.0f * S, 9.0f * S, {0.14f, 0.085f, 0.015f, 0.84f});
            PushText(ltx, lty, ls, ltag, {1.00f, 0.84f, 0.28f, 1.00f}, false);
        }
    }

    // ------------------------------------------------------------------------
    // 9. Sprint 13: Compact Bottom-Center Chopper Seat & FLIR Hint Pill
    //    Strictly inside the bottom-center corridor [368..W-362], y = H-38..H-16 (ZERO overlap!)
    // ------------------------------------------------------------------------
    {
        const bool is_attack_chopper = (!fl.is_jet && !fl.is_a10);
        const uint8_t flir = (hud.flir_mode > 0) ? hud.flir_mode : frame.flir_mode;
        if (is_attack_chopper || flir > 0) {
            std::string hint_txt;
            if (is_attack_chopper) {
                if (flir == 1) {
                    hint_txt = "[F1] PILOT / [F2] GUNNER  [N] FLIR: W-HOT";
                } else if (flir == 2) {
                    hint_txt = "[F1] PILOT / [F2] GUNNER  [N] FLIR: B-HOT";
                } else {
                    hint_txt = "[F1] PILOT / [F2] GUNNER  [N] FLIR";
                }
            } else {
                hint_txt = (flir == 2) ? "[N] FLIR: BLACK-HOT" : "[N] FLIR: WHITE-HOT";
            }

            const float hs = 0.90f * S;
            const float htw = MeasureUiTextWidth(hint_txt, hs);
            const float hw = htw + 24.0f * S;
            const float hh = 22.0f * S;
            const float hx = cx - hw * 0.5f;
            const float hy = H - hh - 16.0f * S;

            const Vec4 accent = (flir == 1)
                ? Vec4{0.82f, 0.96f, 1.00f, 0.95f}
                : ((flir == 2) ? Vec4{1.00f, 0.82f, 0.26f, 0.95f} : kGreenHi);
            const Vec4 bg = (flir == 1)
                ? Vec4{0.04f, 0.08f, 0.11f, 0.84f}
                : ((flir == 2) ? Vec4{0.10f, 0.075f, 0.02f, 0.84f} : kGlassBg);

            PushRect(hx, hy, hw, hh, bg);
            PushRectOutline(hx, hy, hw, hh, 1.25f, accent);
            PushRect(hx, hy, 4.0f, hh, accent);
            PushRect(hx + hw - 4.0f, hy, 4.0f, hh, accent);
            PushText(hx + (hw - htw) * 0.5f, hy + (hh - 8.0f * hs) * 0.5f, hs, hint_txt, accent, true);
        }
    }
}

void HudRenderer::RenderGunnerTadsHud(
    float W,
    float H,
    float top_safe_y,
    const RenderFrameData& frame,
    float U)
{
    const auto& hud = frame.hud;
    const auto& fl = hud.flight;
    const uint8_t flir = (hud.flir_mode > 0) ? hud.flir_mode : frame.flir_mode;

    const float S = clamp_val(U > 0.05f ? U : (H / 1080.0f), 0.68f, 2.50f);
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 6.5f);

    // High-contrast Apache TADS Optics Palette (adapts crisply to Normal / White-Hot / Black-Hot!)
    const bool black_hot = (flir == 2);
    const Vec4 kTadsMain  = black_hot ? Vec4{0.08f, 0.10f, 0.12f, 0.95f}
                                      : ((flir == 1) ? Vec4{0.84f, 0.98f, 1.00f, 0.94f} : Vec4{0.22f, 1.00f, 0.44f, 0.94f});
    const Vec4 kTadsDim   = black_hot ? Vec4{0.12f, 0.15f, 0.18f, 0.60f}
                                      : ((flir == 1) ? Vec4{0.62f, 0.88f, 0.94f, 0.56f} : Vec4{0.16f, 0.82f, 0.34f, 0.56f});
    const Vec4 kTadsBg    = {0.020f, 0.045f, 0.035f, 0.84f};
    const Vec4 kTadsHi    = (flir == 1) ? Vec4{0.92f, 1.00f, 1.00f, 1.00f}
                                        : ((flir == 2) ? Vec4{1.00f, 0.84f, 0.26f, 1.00f} : Vec4{0.36f, 1.00f, 0.56f, 1.00f});
    const Vec4 kAmber     = {1.00f, 0.80f, 0.20f, 0.98f};

    // Wide Apache TADS Corner Framing Brackets (clear of all 4 corner HUD panels across 720p..4K)
    const float opt_w = clamp_val(W * 0.46f, 440.0f, H * 0.86f);
    const float opt_h = H * 0.46f;
    const float x0 = cx - opt_w * 0.5f;
    const float x1 = cx + opt_w * 0.5f;
    const float y0 = cy - opt_h * 0.5f;
    const float y1 = cy + opt_h * 0.5f;

    const float brk = 34.0f * S;
    const float bt  = std::max(2.0f, 2.4f * S);
    // 4 Corner Brackets
    PushRect(x0, y0, brk, bt, kTadsMain);
    PushRect(x0, y0, bt, brk, kTadsMain);
    PushRect(x1 - brk, y0, brk, bt, kTadsMain);
    PushRect(x1 - bt, y0, bt, brk, kTadsMain);
    PushRect(x0, y1 - bt, brk, bt, kTadsMain);
    PushRect(x0, y1 - brk, bt, brk, kTadsMain);
    PushRect(x1 - brk, y1 - bt, brk, bt, kTadsMain);
    PushRect(x1 - bt, y1 - brk, bt, brk, kTadsMain);

    // Mid-edge precision TADS alignment ticks
    const float mid_t = 10.0f * S;
    PushRect(cx - mid_t, y0, mid_t * 2.0f, 1.6f, kTadsDim);
    PushRect(cx - mid_t, y1 - 1.6f, mid_t * 2.0f, 1.6f, kTadsDim);
    PushRect(x0, cy - mid_t, 1.6f, mid_t * 2.0f, kTadsDim);
    PushRect(x1 - 1.6f, cy - mid_t, 1.6f, mid_t * 2.0f, kTadsDim);

    // Central Precision Apache TADS Turret Reticle (crosshair + range stadia ticks + inner gates)
    const float arm_in  = 11.0f * S;
    const float arm_out = 72.0f * S;
    const float ret_t   = std::max(1.6f, 2.0f * S);
    PushLine(cx - arm_out, cy, cx - arm_in, cy, ret_t, kTadsMain);
    PushLine(cx + arm_in,  cy, cx + arm_out, cy, ret_t, kTadsMain);
    PushLine(cx, cy - arm_out, cx, cy - arm_in, ret_t, kTadsMain);
    PushLine(cx, cy + arm_in,  cx, cy + arm_out, ret_t, kTadsMain);

    // Range stadia tick marks along reticle axes
    for (int k = 1; k <= 3; ++k) {
        const float d = (24.0f + static_cast<float>(k - 1) * 18.0f) * S;
        const float tk = (k == 2) ? (6.5f * S) : (4.0f * S);
        PushLine(cx - d, cy - tk, cx - d, cy + tk, 1.4f, kTadsMain);
        PushLine(cx + d, cy - tk, cx + d, cy + tk, 1.4f, kTadsMain);
        PushLine(cx - tk, cy - d, cx + tk, cy - d, 1.4f, kTadsMain);
        PushLine(cx - tk, cy + d, cx + tk, cy + d, 1.4f, kTadsMain);
    }

    // Inner TADS targeting gate corners + subtle outer turret tracking ring + center pip
    const float gate = 24.0f * S;
    const float g_arm = 7.0f * S;
    PushRect(cx - gate, cy - gate, g_arm, 1.6f, kTadsDim);
    PushRect(cx - gate, cy - gate, 1.6f, g_arm, kTadsDim);
    PushRect(cx + gate - g_arm, cy - gate, g_arm, 1.6f, kTadsDim);
    PushRect(cx + gate - 1.6f, cy - gate, 1.6f, g_arm, kTadsDim);
    PushRect(cx - gate, cy + gate - 1.6f, g_arm, 1.6f, kTadsDim);
    PushRect(cx - gate, cy + gate - g_arm, 1.6f, g_arm, kTadsDim);
    PushRect(cx + gate - g_arm, cy + gate - 1.6f, g_arm, 1.6f, kTadsDim);
    PushRect(cx + gate - 1.6f, cy + gate - g_arm, 1.6f, g_arm, kTadsDim);
    PushCircleOutline(cx, cy, 42.0f * S, 1.25f, 36, kTadsDim);
    PushRect(cx - 2.0f, cy - 2.0f, 4.0f, 4.0f, kAmber);

    // Compact TADS telemetry ticks tucked cleanly inside top corners of the optics frame
    {
        char t_left[48];
        char t_right[48];
        const float alt_m = fl.active ? fl.altitude_m : hud.vehicle_alt;
        const float spd_k = fl.active ? fl.airspeed_kts : (hud.vehicle_speed * 1.94384f);
        float hdg = fl.active ? std::fmod(fl.heading_deg, 360.0f) : 0.0f;
        if (hdg < 0.0f) hdg += 360.0f;
        std::snprintf(t_left, sizeof(t_left), "TADS // SPD %3.0f KTS", spd_k);
        std::snprintf(t_right, sizeof(t_right), "ALT %4.0f M // HDG %03d", alt_m, static_cast<int>(std::round(hdg)) % 360);
        const float ts = std::max(0.95f, 0.95f * S);
        const float rtw = MeasureUiTextWidth(t_right, ts);
        const float ltw = MeasureUiTextWidth(t_left, ts);
        const float pad_x = 5.0f * S;
        const float pad_y = 3.0f * S;
        const float bh_t = 8.0f * ts + pad_y * 2.0f;
        PushRect(x0 + 8.0f * S, y0 + 8.0f * S, ltw + pad_x * 2.0f, bh_t, {0.015f, 0.035f, 0.025f, 0.76f});
        PushText(x0 + 8.0f * S + pad_x, y0 + 8.0f * S + pad_y, ts, t_left, kTadsHi, true);
        PushRect(x1 - rtw - 8.0f * S - pad_x * 2.0f, y0 + 8.0f * S, rtw + pad_x * 2.0f, bh_t, {0.015f, 0.035f, 0.025f, 0.76f});
        PushText(x1 - rtw - 8.0f * S - pad_x, y0 + 8.0f * S + pad_y, ts, t_right, kTadsHi, true);
    }

    // Top-Center Gunner Seat Status Banner: "[F2] GUNNER SEAT  //  AI PILOT ORBITING  //  [F1] PILOT"
    {
        const char* gtxt = "[F2] GUNNER SEAT  //  AI PILOT ORBITING  //  [F1] PILOT";
        const float gs = std::max(1.00f, 1.04f * S);
        const float gtw = MeasureUiTextWidth(gtxt, gs);
        const float gbw = gtw + 28.0f * S;
        const float gbh = std::max(24.0f, 26.0f * S);
        const float gbx = cx - gbw * 0.5f;
        const float gby = std::max(top_safe_y + 8.0f * S, y0 - gbh - 12.0f * S);

        PushRect(gbx, gby, gbw, gbh, kTadsBg);
        PushRectOutline(gbx, gby, gbw, gbh, 1.6f, kTadsHi);
        PushRect(gbx, gby, 4.5f * S, gbh, kAmber);
        PushRect(gbx + gbw - 4.5f * S, gby, 4.5f * S, gbh, kAmber);
        PushText(gbx + (gbw - gtw) * 0.5f, gby + (gbh - 8.0f * gs) * 0.5f, gs, gtxt, kTadsHi, true);
    }

    // Bottom-Center Live FLIR Pill + Weapon Controls Bar (strictly inside [368..W-362], above H-16)
    {
        const char* flir_txt = (flir == 1) ? "[N] FLIR: WHITE-HOT"
                             : ((flir == 2) ? "[N] FLIR: BLACK-HOT" : "[N] FLIR: OFF");
        const Vec4 flir_accent = (flir == 1)
            ? Vec4{0.88f, 0.98f, 1.00f, 0.98f}
            : ((flir == 2) ? Vec4{1.00f, 0.84f, 0.24f, 0.98f} : Vec4{0.34f, 0.92f, 0.52f, 0.90f});
        const Vec4 flir_bg = (flir == 1)
            ? Vec4{0.05f, 0.10f, 0.14f, 0.88f}
            : ((flir == 2) ? Vec4{0.14f, 0.10f, 0.02f, 0.88f} : kTadsBg);

        const float fs = std::max(1.00f, 1.04f * S);
        const float ftw = MeasureUiTextWidth(flir_txt, fs);
        const float fbw = ftw + 28.0f * S;
        const float fbh = std::max(22.0f, 24.0f * S);
        const float fbx = cx - fbw * 0.5f;
        const float fby = y1 + 10.0f * S;

        PushRect(fbx, fby, fbw, fbh, flir_bg);
        PushRectOutline(fbx, fby, fbw, fbh, (flir > 0) ? 1.8f : 1.3f,
                        {flir_accent.x, flir_accent.y, flir_accent.z, (flir > 0) ? (0.78f + 0.22f * pulse) : 0.82f});
        PushRect(fbx, fby, 4.0f * S, fbh, flir_accent);
        PushRect(fbx + fbw - 4.0f * S, fby, 4.0f * S, fbh, flir_accent);
        PushText(fbx + (fbw - ftw) * 0.5f, fby + (fbh - 8.0f * fs) * 0.5f, fs, flir_txt, flir_accent, true);

        const char* wtxt = "[LMB] 30MM CHAIN GUN  |  [RMB] LAUNCH TV-MISSILE";
        const float ws = std::max(0.95f, 0.96f * S);
        const float wtw = MeasureUiTextWidth(wtxt, ws);
        const float wbw = wtw + 24.0f * S;
        const float wbh = std::max(20.0f, 22.0f * S);
        const float wbx = cx - wbw * 0.5f;
        const float wby = fby + fbh + 6.0f * S;

        PushRect(wbx, wby, wbw, wbh, kTadsBg);
        PushRectOutline(wbx, wby, wbw, wbh, 1.3f, kTadsHi);
        PushText(wbx + (wbw - wtw) * 0.5f, wby + (wbh - 8.0f * ws) * 0.5f, ws, wtxt, kAmber, true);
    }
}

void HudRenderer::RenderTvMissileHud(
    float W,
    float H,
    float top_safe_y,
    const RenderFrameData& frame,
    float U)
{
    const auto& hud = frame.hud;
    const float S = clamp_val(U > 0.05f ? U : (H / 1080.0f), 0.68f, 2.50f);
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 10.0f);

    // Authentic TC2 Monochrome Phosphor Green-White TV-Missile Guidance Palette
    const Vec4 kTvMain  = {0.72f, 0.98f, 0.78f, 0.96f};
    const Vec4 kTvDim   = {0.48f, 0.80f, 0.56f, 0.58f};
    const Vec4 kTvBg    = {0.018f, 0.042f, 0.026f, 0.86f};
    const Vec4 kTvAlert = {1.00f, 0.30f, 0.22f, 0.98f};
    const Vec4 kTvAmber = {1.00f, 0.82f, 0.22f, 0.98f};

    // Large CRT Corner Framing Brackets
    const float opt_w = clamp_val(W * 0.48f, 460.0f, H * 0.88f);
    const float opt_h = H * 0.48f;
    const float x0 = cx - opt_w * 0.5f;
    const float x1 = cx + opt_w * 0.5f;
    const float y0 = cy - opt_h * 0.5f;
    const float y1 = cy + opt_h * 0.5f;

    const float brk = 44.0f * S;
    const float bt  = std::max(2.2f, 2.8f * S);
    PushRect(x0, y0, brk, bt, kTvMain);
    PushRect(x0, y0, bt, brk, kTvMain);
    PushRect(x1 - brk, y0, brk, bt, kTvMain);
    PushRect(x1 - bt, y0, bt, brk, kTvMain);
    PushRect(x0, y1 - bt, brk, bt, kTvMain);
    PushRect(x0, y1 - brk, bt, brk, kTvMain);
    PushRect(x1 - brk, y1 - bt, brk, bt, kTvMain);
    PushRect(x1 - bt, y1 - brk, bt, brk, kTvMain);

    // Subtle secondary CRT border rails along sides
    PushLine(x0, cy - 36.0f * S, x0, cy + 36.0f * S, 1.5f, kTvDim);
    PushLine(x1, cy - 36.0f * S, x1, cy + 36.0f * S, 1.5f, kTvDim);
    PushLine(cx - 42.0f * S, y0, cx + 42.0f * S, y0, 1.5f, kTvDim);
    PushLine(cx - 42.0f * S, y1, cx + 42.0f * S, y1, 1.5f, kTvDim);

    // Crisp Center Precision Wire-Guidance Crosshair (+ with range ticks & center guidance box)
    const float gap = 8.0f * S;
    const float arm = 88.0f * S;
    const float xt  = std::max(1.8f, 2.2f * S);
    PushLine(cx - arm, cy, cx - gap, cy, xt, kTvMain);
    PushLine(cx + gap, cy, cx + arm, cy, xt, kTvMain);
    PushLine(cx, cy - arm, cx, cy - gap, xt, kTvMain);
    PushLine(cx, cy + gap, cx, cy + arm, xt, kTvMain);

    // Precision range tick marks along all 4 crosshair arms
    for (int k = 1; k <= 4; ++k) {
        const float d = (20.0f + static_cast<float>(k - 1) * 18.0f) * S;
        const float tk = ((k % 2) == 0) ? (7.5f * S) : (4.2f * S);
        PushLine(cx - d, cy - tk, cx - d, cy + tk, 1.5f, kTvMain);
        PushLine(cx + d, cy - tk, cx + d, cy + tk, 1.5f, kTvMain);
        PushLine(cx - tk, cy - d, cx + tk, cy - d, 1.5f, kTvMain);
        PushLine(cx - tk, cy + d, cx + tk, cy + d, 1.5f, kTvMain);
    }

    // Center precision guidance box + hot aiming pip
    const float cbox = 14.0f * S;
    PushRectOutline(cx - cbox, cy - cbox, cbox * 2.0f, cbox * 2.0f, 1.4f, kTvDim);
    PushRect(cx - 2.0f, cy - 2.0f, 4.0f, 4.0f, {0.95f, 1.00f, 0.96f, 1.00f});

    // Top-Center Pulsing Badge: "TV-MISSILE LIVE  //  WIRE GUIDED  //  [MOUSE/STICK] STEER"
    {
        const char* tv_txt = "TV-MISSILE LIVE  //  WIRE GUIDED  //  [MOUSE/STICK] STEER";
        const float ts = std::max(1.00f, 1.04f * S);
        const float ttw = MeasureUiTextWidth(tv_txt, ts);
        const float tbw = ttw + 28.0f * S;
        const float tbh = std::max(24.0f, 26.0f * S);
        const float tbx = cx - tbw * 0.5f;
        const float tby = std::max(top_safe_y + 8.0f * S, y0 - tbh - 12.0f * S);

        const Vec4 border_col = {0.72f, 1.00f, 0.78f, 0.68f + 0.32f * pulse};
        const Vec4 strip_col  = {1.00f, 0.28f + 0.20f * pulse, 0.18f, 0.85f + 0.15f * pulse};

        PushRect(tbx, tby, tbw, tbh, kTvBg);
        PushRectOutline(tbx, tby, tbw, tbh, 1.8f, border_col);
        PushRect(tbx, tby, 5.0f * S, tbh, strip_col);
        PushRect(tbx + tbw - 5.0f * S, tby, 5.0f * S, tbh, strip_col);
        PushText(tbx + (tbw - ttw) * 0.5f, tby + (tbh - 8.0f * ts) * 0.5f, ts, tv_txt, kTvMain, true);
    }

    // Bottom-Center Wire Fuel Bar & Live Distance Readout ("WIRE FUEL" + "RNG XXX M")
    {
        const float fuel = clamp_val(hud.tv_missile_fuel_frac, 0.0f, 1.0f);
        const int dist_m = std::max(0, static_cast<int>(std::round(hud.tv_missile_dist_m)));

        const float pw = std::max(340.0f, 380.0f * S);
        const float ph = std::max(42.0f, 44.0f * S);
        const float px = cx - pw * 0.5f;
        const float py = y1 + 10.0f * S;

        const Vec4 fuel_col = (fuel < 0.18f)
            ? Vec4{kTvAlert.x, kTvAlert.y, kTvAlert.z, 0.65f + 0.35f * pulse}
            : ((fuel < 0.38f) ? kTvAmber : kTvMain);

        PushRect(px, py, pw, ph, kTvBg);
        PushRectOutline(px, py, pw, ph, 1.5f, (fuel < 0.18f) ? fuel_col : kTvMain);
        PushRect(px, py, 4.0f * S, ph, fuel_col);
        PushRect(px + pw - 4.0f * S, py, 4.0f * S, ph, fuel_col);

        const float ls = std::max(1.00f, 1.00f * S);
        char fuel_lbl[48];
        std::snprintf(fuel_lbl, sizeof(fuel_lbl), "WIRE FUEL %3d%%", static_cast<int>(std::round(fuel * 100.0f)));
        char rng_lbl[48];
        std::snprintf(rng_lbl, sizeof(rng_lbl), "RNG %03d M", dist_m);

        const float rtw = MeasureUiTextWidth(rng_lbl, ls);
        PushText(px + 12.0f * S, py + 7.0f * S, ls, fuel_lbl, fuel_col, true);
        PushText(px + pw - rtw - 12.0f * S, py + 7.0f * S, ls, rng_lbl, kTvMain, true);

        // Fuel progress bar along bottom half of telemetry box
        const float bx = px + 12.0f * S;
        const float by = py + ph - 16.0f * S;
        const float bw = pw - 24.0f * S;
        const float bh = 10.0f * S;
        PushRect(bx, by, bw, bh, {0.06f, 0.10f, 0.07f, 0.94f});
        PushRectOutline(bx, by, bw, bh, 1.1f, kTvDim);
        if (fuel > 0.002f) {
            PushRect(bx + 1.5f * S, by + 1.5f * S, std::max(0.0f, (bw - 3.0f * S) * fuel), bh - 3.0f * S, fuel_col);
        }
    }
}

namespace {

// The view through binoculars: two overlapping round fields either side of the screen centre
struct BinocularGlass {
    float cy, r;
    float cx[2];

    BinocularGlass(float W, float H)
        : cy(H * 0.5f), r(std::min(H * 0.45f, W * 0.29f)),
          cx{ W * 0.5f - r * 0.64f, W * 0.5f + r * 0.64f } {}

    bool contains(float x, float y, float margin) const {
        const float lim = r - margin;
        for (const float c : cx) {
            if ((x - c) * (x - c) + (y - cy) * (y - cy) <= lim * lim) return true;
        }
        return false;
    }
};

} // namespace

void HudRenderer::RenderBinocularView(
    float W,
    float H,
    const RenderFrameData& frame,
    float U)
{
    const float S = clamp_val(U > 0.05f ? U : (H / 1080.0f), 0.68f, 2.50f);
    const BinocularGlass glass(W, H);
    const float cx = W * 0.5f;
    const float cy = glass.cy;
    const float R = glass.r;
    const Vec4 black = {0.008f, 0.010f, 0.012f, 1.0f};

    // Everything outside the two fields is black; each field shades off towards its rim
    const float a_meet = std::acos(-(glass.cx[1] - cx) / R); // where the two circles cross
    constexpr int kSegs = 72;
    for (const float side : {-1.0f, 1.0f}) {
        const float ccx = cx + side * (glass.cx[1] - cx);
        const float edge = ccx + side * R;
        const float screen_edge = (side < 0.0f) ? 0.0f : W;
        PushRect(std::min(edge, screen_edge), 0.0f, std::fabs(screen_edge - edge), H, black);
        for (const float vert : {-1.0f, 1.0f}) {
            const float screen_y = (vert < 0.0f) ? 0.0f : H;
            for (int i = 0; i < kSegs; ++i) {
                const float a0 = a_meet * static_cast<float>(i) / static_cast<float>(kSegs);
                const float a1 = a_meet * static_cast<float>(i + 1) / static_cast<float>(kSegs);
                const Vec2 d0{side * std::cos(a0), vert * std::sin(a0)};
                const Vec2 d1{side * std::cos(a1), vert * std::sin(a1)};
                const Vec2 p0{ccx + d0.x * R, cy + d0.y * R};
                const Vec2 p1{ccx + d1.x * R, cy + d1.y * R};
                PushTri(p0.x, p0.y, p0.x, screen_y, p1.x, screen_y, black);
                PushTri(p0.x, p0.y, p1.x, screen_y, p1.x, p1.y, black);
                for (int ring = 1; ring <= 4; ++ring) {
                    const float ri = R - 7.0f * S * static_cast<float>(ring);
                    const Vec2 q0{ccx + d0.x * ri, cy + d0.y * ri};
                    const Vec2 q1{ccx + d1.x * ri, cy + d1.y * ri};
                    const Vec4 shade{0.010f, 0.014f, 0.016f, 0.24f};
                    PushTri(p0.x, p0.y, p1.x, p1.y, q1.x, q1.y, shade);
                    PushTri(p0.x, p0.y, q1.x, q1.y, q0.x, q0.y, shade);
                }
            }
        }
    }

    // Mil scale, true to the magnified view: 10 mil per numbered tick
    const float px_per_rad = H * 0.5f * frame.camera_proj.m[1][1];
    const float mil = px_per_rad * 0.001f;
    const Vec4 ink = {0.015f, 0.022f, 0.020f, 0.94f};
    const float t = std::max(1.25f, 1.4f * S);
    const Vec4 halo = {0.80f, 0.90f, 0.84f, 0.26f}; // keeps the ink readable against dark ground
    const float span = std::min(R * 0.72f, 50.0f * mil);
    const auto stroke = [&](float x, float y, float w, float h) {
        PushRect(x - t * 0.8f, y - t * 0.8f, w + t * 1.6f, h + t * 1.6f, halo);
        PushRect(x, y, w, h, ink);
    };
    stroke(cx - span, cy - t * 0.5f, span * 2.0f, t);
    for (int m = -50; m <= 50; m += 5) {
        const float off = static_cast<float>(m) * mil;
        if (m == 0 || std::fabs(off) > span + 0.5f) continue;
        const bool major = (m % 10) == 0;
        const float h = (major ? 11.0f : 6.0f) * S;
        stroke(cx + off - t * 0.5f, cy - h, t, h);
        if (major) {
            char num[8];
            std::snprintf(num, sizeof(num), "%d", std::abs(m));
            const float ns = 0.90f * S;
            PushText(cx + off - MeasureUiTextWidth(num, ns) * 0.5f, cy - h - 11.0f * S, ns, num, {0.80f, 0.90f, 0.84f, 0.72f}, true);
        }
    }
    for (int m = 5; m <= 30; m += 5) {
        const float w = (((m % 10) == 0) ? 9.0f : 5.0f) * S;
        stroke(cx - w, cy - static_cast<float>(m) * mil - t * 0.5f, w * 2.0f, t);
    }
    stroke(cx - t * 0.5f, cy - 14.0f * S, t, 28.0f * S);
    PushRect(cx - 1.6f * S, cy - 1.6f * S, 3.2f * S, 3.2f * S, {1.00f, 0.24f, 0.16f, 0.96f}); // visible in the dark

    char line[64];
    const float bearing = std::fmod(frame.hud.yaw * (180.0f / kPi) + 720.0f, 360.0f);
    std::snprintf(line, sizeof(line), "%.0fX  //  BRG %03.0f  //  [LMB] SPOT", kBinocularZoom, std::floor(bearing));
    const float ts = 0.96f * S;
    const float tw = MeasureUiTextWidth(line, ts);
    const float bx = cx - tw * 0.5f - 12.0f * S;
    const float by = cy + R * 0.60f;
    PushRect(bx, by, tw + 24.0f * S, 8.0f * ts + 10.0f * S, {0.015f, 0.032f, 0.026f, 0.78f});
    PushText(cx - tw * 0.5f, by + 5.0f * S, ts, line, {0.52f, 0.98f, 0.68f, 0.96f}, true);
}

void HudRenderer::RenderSniperScope(
    float W,
    float H,
    const RenderFrameData& frame,
    float U)
{
    (void)frame;
    const float S = clamp_val(U > 0.05f ? U : (H / 1080.0f), 0.68f, 2.50f);
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    const float R = std::min(W, H) * 0.42f;

    // 1. Matte-black outer scope surround: 4 framing rects + exact 4-quadrant circular spandrel fans
    const Vec4 matte_black = {0.012f, 0.015f, 0.018f, 0.985f};
    const float sq_x0 = cx - R;
    const float sq_x1 = cx + R;
    const float sq_y0 = cy - R;
    const float sq_y1 = cy + R;

    PushRect(0.0f, 0.0f, W, std::max(0.0f, sq_y0), matte_black);
    PushRect(0.0f, sq_y1, W, std::max(0.0f, H - sq_y1), matte_black);
    PushRect(0.0f, sq_y0, std::max(0.0f, sq_x0), R * 2.0f, matte_black);
    PushRect(sq_x1, sq_y0, std::max(0.0f, W - sq_x1), R * 2.0f, matte_black);

    // Quadrant spandrels fill the exact polygonal complement of the 96-segment lens opening inside [sq_x0..sq_x1] x [sq_y0..sq_y1]
    constexpr int kQuadSegs = 24;
    const Vec2 quad_corners[4] = {
        {sq_x1, sq_y1}, // Q0: 0 .. pi/2       (bottom-right)
        {sq_x0, sq_y1}, // Q1: pi/2 .. pi      (bottom-left)
        {sq_x0, sq_y0}, // Q2: pi .. 3*pi/2    (top-left)
        {sq_x1, sq_y0}  // Q3: 3*pi/2 .. 2*pi  (top-right)
    };
    const float q_step = (kPi * 0.5f) / static_cast<float>(kQuadSegs);
    for (int q = 0; q < 4; ++q) {
        const float a_base = static_cast<float>(q) * (kPi * 0.5f);
        const Vec2 corner = quad_corners[q];
        for (int i = 0; i < kQuadSegs; ++i) {
            const float a0 = a_base + static_cast<float>(i) * q_step;
            const float a1 = a_base + static_cast<float>(i + 1) * q_step;
            const float p0x = cx + std::cos(a0) * R;
            const float p0y = cy + std::sin(a0) * R;
            const float p1x = cx + std::cos(a1) * R;
            const float p1y = cy + std::sin(a1) * R;
            PushTri(corner.x, corner.y, p0x, p0y, p1x, p1y, matte_black);
        }
    }

    // 2. Subtle multi-coated optical glass edge shading + dark-green/slate rim & inner bevel rings
    {
        constexpr int kRingSegs = 64;
        const float r_step = kTwoPi / static_cast<float>(kRingSegs);
        const float r_shade_in = R - 13.0f * S;
        const Vec4 glass_shade = {0.02f, 0.06f, 0.05f, 0.30f};
        for (int i = 0; i < kRingSegs; ++i) {
            const float a0 = static_cast<float>(i) * r_step;
            const float a1 = static_cast<float>(i + 1) * r_step;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const float ox0 = cx + c0 * R,          oy0 = cy + s0 * R;
            const float ox1 = cx + c1 * R,          oy1 = cy + s1 * R;
            const float ix0 = cx + c0 * r_shade_in, iy0 = cy + s0 * r_shade_in;
            const float ix1 = cx + c1 * r_shade_in, iy1 = cy + s1 * r_shade_in;
            PushTri(ox0, oy0, ox1, oy1, ix1, iy1, glass_shade);
            PushTri(ox0, oy0, ix1, iy1, ix0, iy0, glass_shade);
        }

        // Machined outer scope housing collar, dark-green/slate optical rim, and fine inner bevel ring
        PushCircleOutline(cx, cy, R + 2.5f * S, 6.0f * S, 96, {0.045f, 0.058f, 0.064f, 0.98f});
        PushCircleOutline(cx, cy, R - 1.5f * S, 2.5f * S, 96, {0.16f, 0.32f, 0.26f, 0.86f});
        PushCircleOutline(cx, cy, R - 6.0f * S, 1.2f * S, 96, {0.30f, 0.50f, 0.42f, 0.44f});
    }

    // 3. Fine black vertical & horizontal stadia crosshairs + heavy outer duplex posts
    const Vec4 stadia_col = {0.015f, 0.022f, 0.020f, 0.96f};
    const float stadia_t = std::max(1.25f, 1.45f * S);
    PushRect(cx - R, cy - stadia_t * 0.5f, R * 2.0f, stadia_t, stadia_col);
    PushRect(cx - stadia_t * 0.5f, cy - R, stadia_t, R * 2.0f, stadia_col);

    // Thick outer duplex posts (Barrett M95 Leupold Mark 4 style)
    const float duplex_in = R * 0.52f;
    const float duplex_top_in = R * 0.64f;
    const float duplex_t = std::max(4.0f, 5.6f * S);
    const float duplex_half = duplex_t * 0.5f;
    const float taper = 9.0f * S;

    // Left post + inner taper
    PushRect(cx - R, cy - duplex_half, R - duplex_in, duplex_t, stadia_col);
    PushTri(cx - duplex_in, cy - duplex_half, cx - duplex_in + taper, cy, cx - duplex_in, cy + duplex_half, stadia_col);
    // Right post + inner taper
    PushRect(cx + duplex_in, cy - duplex_half, R - duplex_in, duplex_t, stadia_col);
    PushTri(cx + duplex_in, cy - duplex_half, cx + duplex_in - taper, cy, cx + duplex_in, cy + duplex_half, stadia_col);
    // Bottom post + inner taper
    PushRect(cx - duplex_half, cy + duplex_in, duplex_t, R - duplex_in, stadia_col);
    PushTri(cx - duplex_half, cy + duplex_in, cx, cy + duplex_in - taper, cx + duplex_half, cy + duplex_in, stadia_col);
    // Top post + inner taper
    PushRect(cx - duplex_half, cy - R, duplex_t, R - duplex_top_in, stadia_col);
    PushTri(cx - duplex_half, cy - duplex_top_in, cx, cy - duplex_top_in + taper, cx + duplex_half, cy - duplex_top_in, stadia_col);

    // 4. Crisp Mil-Dot range ticks along horizontal & lower/upper vertical stadia axes
    const float mil_step = R * 0.095f;
    const float dot_sz = std::max(3.0f, 3.8f * S);
    const float dot_half = dot_sz * 0.5f;
    const float hash_t = std::max(1.2f, 1.4f * S);

    // Horizontal windage Mil-Dots (-4 .. +4)
    for (int m = -4; m <= 4; ++m) {
        if (m == 0) continue;
        const float mx = cx + static_cast<float>(m) * mil_step;
        const float tick_h = ((std::abs(m) % 2) == 0) ? (8.5f * S) : (5.0f * S);
        PushRect(mx - hash_t * 0.5f, cy - tick_h, hash_t, tick_h * 2.0f, stadia_col);
        PushRect(mx - dot_half, cy - dot_half, dot_sz, dot_sz, stadia_col);
    }

    // Lower vertical ballistic elevation Mil-Dots & BDC range stadia bars (+1 .. +5)
    for (int m = 1; m <= 5; ++m) {
        const float my = cy + static_cast<float>(m) * mil_step;
        const float half_w = ((m % 2) == 0) ? (10.5f * S) : (6.0f * S);
        PushRect(cx - half_w, my - hash_t * 0.5f, half_w * 2.0f, hash_t, stadia_col);
        PushRect(cx - dot_half, my - dot_half, dot_sz, dot_sz, stadia_col);
    }

    // Upper vertical precision Mil-Dots (-1 .. -4)
    for (int m = -4; m <= -1; ++m) {
        const float my = cy + static_cast<float>(m) * mil_step;
        const float half_w = ((std::abs(m) % 2) == 0) ? (7.0f * S) : (4.5f * S);
        PushRect(cx - half_w, my - hash_t * 0.5f, half_w * 2.0f, hash_t, stadia_col);
        PushRect(cx - dot_half, my - dot_half, dot_sz, dot_sz, stadia_col);
    }

    // 5. Glowing red center micro-dot (outer crimson glow + illuminated core + hot pinpoint)
    const float glow_r = 4.2f * S;
    const float core_r = 1.9f * S;
    const float pin_r  = 0.85f * S;
    PushRect(cx - glow_r, cy - glow_r, glow_r * 2.0f, glow_r * 2.0f, {1.00f, 0.12f, 0.08f, 0.26f});
    PushRect(cx - core_r, cy - core_r, core_r * 2.0f, core_r * 2.0f, {1.00f, 0.20f, 0.14f, 0.98f});
    PushRect(cx - pin_r,  cy - pin_r,  pin_r  * 2.0f, pin_r  * 2.0f, {1.00f, 0.86f, 0.74f, 0.96f});

    // 6. Compact tactical scope telemetry tucked neatly inside the bottom of the circular lens
    {
        const std::string telem = "M40A5 7.62  //  8X  //  [SHIFT] HOLD BREATH";
        const float ts = 0.96f * S;
        const float tw = MeasureUiTextWidth(telem, ts);
        const float th = 8.0f * ts;
        const float pad_x = 12.0f * S;
        const float pad_y = 5.0f * S;
        const float pw = tw + pad_x * 2.0f;
        const float ph = th + pad_y * 2.0f;
        const float px = cx - pw * 0.5f;
        const float py = cy + R * 0.78f - ph * 0.5f;

        PushRect(px, py, pw, ph, {0.015f, 0.032f, 0.026f, 0.82f});
        PushRectOutline(px, py, pw, ph, 1.15f, {0.26f, 0.66f, 0.46f, 0.72f});
        PushText(px + pad_x, py + pad_y, ts, telem, {0.52f, 0.98f, 0.68f, 0.96f}, true);
    }
}

void HudRenderer::RenderAiInspectorPanel(
    float x,
    float y,
    float w,
    float h,
    const TacticalAiHudSnapshot& ai)
{
    const float A_U = std::max(0.55f, std::min(w / 348.0f, h / 156.0f));

    auto read_safe_bounded = [](const char* buf, size_t cap, const char* fallback, size_t max_chars) -> std::string {
        const size_t len = buf ? ::strnlen(buf, cap) : 0;
        std::string s = (len > 0) ? std::string(buf, len) : std::string(fallback);
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (s.empty()) s = fallback;
        if (s.size() > max_chars && max_chars > 2) {
            s.resize(max_chars - 2);
            s += "..";
        }
        return s;
    };

    const Vec4 kGlassBg   = kTcPanelBgDeep;
    const Vec4 kBorderCol = kTcBorderCyan;
    const Vec4 kCyanHi    = kTcIceCyanBright;
    const Vec4 kUsBlue    = kTcFriendlyBlue;
    const Vec4 kOpCoral   = kTcEnemyRedOrange;
    const Vec4 kAmberGold = kTcAmberBright;
    const Vec4 kWhiteSoft = kTcTextPrimary;

    PushRect(x, y, w, h, kGlassBg);
    DrawTcScanlines(x, y, w, h, A_U);
    PushRectOutline(x, y, w, h, std::max(1.0f, A_U), kBorderCol);
    PushRect(x, y, 3.5f * A_U, h, kTcIceCyan);

    PushRect(x + 3.5f * A_U, y + 1.0f, w - 4.5f * A_U, 20.0f * A_U, kTcHeaderBg);
    PushRect(x + 4.0f * A_U, y + 21.0f * A_U, w - 8.0f * A_U, 1.0f, TcWithAlpha(kTcIceCyan, 0.45f));

    const float pad_l = 10.0f * A_U;
    const float pad_r = 9.0f * A_U;
    const float inner_w = std::max(64.0f, w - pad_l - pad_r);

    // Header row: AI THEATER GENERAL [F7] + right-aligned RL: <rl_adaptations>
    {
        const float hs = 0.94f * A_U;
        PushText(x + pad_l, y + 7.0f * A_U, hs, "AI THEATER GENERAL [F7]", kCyanHi, true);

        char rl_buf[32];
        std::snprintf(rl_buf, sizeof(rl_buf), "RL: %u", ai.rl_adaptations);
        const float rlw = MeasureUiTextWidth(rl_buf, hs);
        PushText(x + w - rlw - pad_r, y + 7.0f * A_U, hs, rl_buf, kCyanHi, true);
    }

    // Strategy rows (US sky-blue, OPFOR coral-red)
    {
        const float ss = 0.88f * A_U;
        const size_t max_chars = static_cast<size_t>(inner_w / std::max(1.0f, 8.0f * kHudFontAdvanceRatio * ss));
        const size_t strat_max = (max_chars > 5) ? (max_chars - 4) : 16;

        std::string us_line = "US: " + read_safe_bounded(ai.t1_strategy, sizeof(ai.t1_strategy), "ADAPTIVE ASSAULT", strat_max);
        std::string op_line = "OP: " + read_safe_bounded(ai.t2_strategy, sizeof(ai.t2_strategy), "ADAPTIVE DEFENSE", strat_max);
        PushText(x + pad_l, y + 27.0f * A_U, ss, us_line, kUsBlue, true);
        PushText(x + pad_l, y + 42.0f * A_U, ss, op_line, kOpCoral, true);
    }

    // Squad Mission breakdown row
    {
        const float sqs = 0.84f * A_U;
        const size_t max_chars = static_cast<size_t>(inner_w / std::max(1.0f, 8.0f * kHudFontAdvanceRatio * sqs));
        char sq_buf[96];
        std::snprintf(
            sq_buf, sizeof(sq_buf),
            "SQ ASL:%u FLK:%u BRH:%u DEF:%u AIR:%u",
            static_cast<unsigned>(ai.squads_assault),
            static_cast<unsigned>(ai.squads_flank),
            static_cast<unsigned>(ai.squads_breach),
            static_cast<unsigned>(ai.squads_defend),
            static_cast<unsigned>(ai.active_air_assaults));
        std::string sq_str(sq_buf);
        if (sq_str.size() > max_chars && max_chars > 2) {
            sq_str.resize(max_chars - 2);
            sq_str += "..";
        }
        PushText(x + pad_l, y + 58.0f * A_U, sqs, sq_str, kWhiteSoft, true);
    }

    // Live Air Combat BFM status row (warm amber-gold)
    {
        const float bs = 0.86f * A_U;
        const size_t max_chars = static_cast<size_t>(inner_w / std::max(1.0f, 8.0f * kHudFontAdvanceRatio * bs));
        const size_t bfm_max = (max_chars > 6) ? (max_chars - 5) : 16;
        std::string bfm_line = "BFM: " + read_safe_bounded(ai.ace_bfm_status, sizeof(ai.ace_bfm_status), "CAP PATROL // SCANNING", bfm_max);
        PushText(x + pad_l, y + 73.0f * A_U, bs, bfm_line, kAmberGold, true);
    }

    // Thin divider + RL policy sub-header
    PushRect(x + pad_l, y + 87.0f * A_U, inner_w, 1.0f, TcWithAlpha(kTcIceCyan, 0.34f));
    PushText(x + pad_l, y + 92.0f * A_U, 0.76f * A_U, "ONLINE RL POLICY", kTcTextMuted, true);
    {
        const char* hm_tag = "HEATMAP: LIVE";
        const float htw = MeasureUiTextWidth(hm_tag, 0.76f * A_U);
        PushText(x + w - htw - pad_r, y + 92.0f * A_U, 0.76f * A_U, hm_tag, kTcAmber, true);
    }

    struct PolicyItem {
        const char* label;
        float weight;
    };
    const PolicyItem items[4] = {
        {"FLK", ai.rl_flank_weight},
        {"BRH", ai.rl_breach_weight},
        {"AIR", ai.rl_air_weight},
        {"A-A", ai.rl_aa_weight}
    };

    const float col_gap = 12.0f * A_U;
    const float col_w = (inner_w - col_gap) * 0.5f;
    const float row_y0 = y + 107.0f * A_U;
    const float row_step = 22.0f * A_U;
    constexpr float kMinW = 0.25f;
    constexpr float kMaxW = 2.00f;
    constexpr float kBaseTickFrac = (1.00f - kMinW) / (kMaxW - kMinW);

    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        const float cx = x + pad_l + static_cast<float>(col) * (col_w + col_gap);
        const float cy = row_y0 + static_cast<float>(row) * row_step;

        const float clamped = clamp_val(items[i].weight, kMinW, kMaxW);
        const float frac = clamp_val((clamped - kMinW) / (kMaxW - kMinW), 0.04f, 1.0f);

        PushText(cx, cy + 2.5f * A_U, 0.84f * A_U, items[i].label, kCyanHi, true);

        char vbuf[16];
        std::snprintf(vbuf, sizeof(vbuf), "%.2f", clamped);
        const float vs = 0.80f * A_U;
        const float vw = MeasureUiTextWidth(vbuf, vs);

        const float bar_x = cx + 25.0f * A_U;
        const float bar_w = std::max(28.0f * A_U, col_w - 25.0f * A_U - vw - 5.0f * A_U);
        const float bar_y = cy + 1.5f * A_U;
        const float bar_h = 10.0f * A_U;

        PushRect(bar_x, bar_y, bar_w, bar_h, {0.06f, 0.10f, 0.15f, 0.95f});
        PushRectOutline(bar_x, bar_y, bar_w, bar_h, 1.0f, TcWithAlpha(kTcBorderCyan, 0.65f));

        const Vec4 fill_col = (clamped >= 1.15f)
            ? kTcAmberBright
            : ((clamped >= 0.75f)
                ? kTcIceCyan
                : kTcFriendlyBlue);
        const float fill_w = std::max(2.0f, (bar_w - 2.0f) * frac);
        PushRect(bar_x + 1.0f, bar_y + 1.0f, fill_w, bar_h - 2.0f, fill_col);
        PushRect(bar_x + 1.0f, bar_y + 1.0f, fill_w, 2.0f * A_U, {1.0f, 1.0f, 1.0f, 0.28f});

        const float tick_x = bar_x + bar_w * kBaseTickFrac;
        PushRect(tick_x, bar_y, 1.0f, bar_h, {0.92f, 0.96f, 1.00f, 0.55f});

        const Vec4 val_col = (clamped >= 1.15f) ? kAmberGold : kWhiteSoft;
        PushText(cx + col_w - vw, cy + 2.5f * A_U, vs, vbuf, val_col, true);
    }
}

void HudRenderer::RenderInGameHud(
    ID3D11DeviceContext* ctx,
    float W,
    float H,
    const RenderFrameData& frame)
{
    const auto& hud = frame.hud;
    const auto& st = frame.stats;
    const float U = clamp_val(frame.ui_scale > 0.05f ? frame.ui_scale : (H / 1080.0f), 0.68f, 3.50f);
    const MinimapWorldBounds map_bounds = ResolveMapBounds(frame, level_minimap_bounds_, terrain_world_x_, terrain_world_z_);
    const bool sniper_scope = (!frame.held_model && hud.in_vehicle_idx < 0 && !hud.free_cam && // TC's scopes bring their own surround
                               hud.player_alive && (frame.own_gun_moves ? frame.through_scope : hud.weapon_idx == 3 && hud.ads_active));
    const bool binoculars = HudUsesBinoculars(hud);

    // ------------------------------------------------------------------------
    // Pass 0: Authentic M95 .50 Barrett Optical Scope Surround & Mil-Dot Reticle
    // Drawn before Minimap & corner HUD panels so tactical HUD stays crisp over the matte bezel.
    // ------------------------------------------------------------------------
    if (sniper_scope || binoculars) {
        verts_.clear();
        if (binoculars) RenderBinocularView(W, H, frame, U);
        else RenderSniperScope(W, H, frame, U);
        FlushBatch(ctx, HudTextureKind::Font);
    }

    // ------------------------------------------------------------------------
    // Pass A: Sprint 27 Enlarged, Zoomed-In TC Tactical Radar Background (Top-Right)
    // ------------------------------------------------------------------------
    const float mm_size = std::floor(clamp_val(288.0f * U, 180.0f, std::min(W * 0.28f, H * 0.34f)));
    const float R_U = std::max(0.55f, mm_size / 288.0f);
    const float mm_x = std::floor(W - mm_size - 16.0f * U);
    const float mm_y = std::floor(16.0f * U);

    const Vec3 radar_ppos = hud.free_cam ? frame.camera_pos : hud.pos;
    const uint8_t radar_mode = (hud.radar_zoom_mode <= 2u) ? hud.radar_zoom_mode : 0u;
    const float map_span_x = std::max(1.0f, map_bounds.max_x - map_bounds.min_x);
    const float map_span_z = std::max(1.0f, map_bounds.max_z - map_bounds.min_z);
    float win_x0 = map_bounds.min_x;
    float win_x1 = map_bounds.max_x;
    float win_z0 = map_bounds.min_z;
    float win_z1 = map_bounds.max_z;
    if (radar_mode != 2u) {
        const float half_span = (radar_mode == 0u) ? 220.0f : 420.0f;
        const float eff_half_x = std::min(half_span, map_span_x * 0.5f);
        const float eff_half_z = std::min(half_span, map_span_z * 0.5f);
        const float min_cx = map_bounds.min_x + eff_half_x * 0.75f;
        const float max_cx = map_bounds.max_x - eff_half_x * 0.75f;
        const float min_cz = map_bounds.min_z + eff_half_z * 0.75f;
        const float max_cz = map_bounds.max_z - eff_half_z * 0.75f;
        const float rc_x = clamp_val(radar_ppos.x, std::min(min_cx, max_cx), std::max(min_cx, max_cx));
        const float rc_z = clamp_val(radar_ppos.z, std::min(min_cz, max_cz), std::max(min_cz, max_cz));
        win_x0 = rc_x - half_span;
        win_x1 = rc_x + half_span;
        win_z0 = rc_z - half_span;
        win_z1 = rc_z + half_span;
    }
    const float win_w = std::max(1.0f, win_x1 - win_x0);
    const float win_h = std::max(1.0f, win_z1 - win_z0);

    if (hud.show_minimap) {
        // Crisp Turncoat dark navy backdrop behind the radar (shows cleanly beyond map bounds)
        verts_.clear();
        PushRect(mm_x, mm_y, mm_size, mm_size, {0.015f, 0.048f, 0.095f, 0.94f});
        FlushBatch(ctx, HudTextureKind::Font);

        if (minimap_srv_ || has_minimap_cpu_) {
            const float ix0 = std::max(win_x0, map_bounds.min_x);
            const float ix1 = std::min(win_x1, map_bounds.max_x);
            const float iz0 = std::max(win_z0, map_bounds.min_z);
            const float iz1 = std::min(win_z1, map_bounds.max_z);
            if (ix1 > ix0 && iz1 > iz0) {
                const float sx0 = mm_x + ((ix0 - win_x0) / win_w) * mm_size;
                const float sx1 = mm_x + ((ix1 - win_x0) / win_w) * mm_size;
                const float sy0 = mm_y + ((win_z1 - iz1) / win_h) * mm_size;
                const float sy1 = mm_y + ((win_z1 - iz0) / win_h) * mm_size;
                const float u0 = clamp_val((ix0 - map_bounds.min_x) / map_span_x, 0.0f, 1.0f);
                const float u1 = clamp_val((ix1 - map_bounds.min_x) / map_span_x, 0.0f, 1.0f);
                const float v0 = clamp_val((map_bounds.max_z - iz1) / map_span_z, 0.0f, 1.0f);
                const float v1 = clamp_val((map_bounds.max_z - iz0) / map_span_z, 0.0f, 1.0f);
                verts_.clear();
                PushQuad(sx0, sy0, sx1, sy1, u0, v0, u1, v1, {0.82f, 0.94f, 1.0f, 0.95f});
                FlushBatch(ctx, HudTextureKind::Minimap);
            }
        }
    }

    // ------------------------------------------------------------------------
    // Pass B: All Vector UI, TC 3D IFF / Spotted Doritos, Crosshair & Minimap!
    // ------------------------------------------------------------------------
    verts_.clear();

    // 0. Sprint 59: Authentic Turncoat 3D World-Space IFF Markers & Spotted Red-Orange Doritos!
    //    - Friendly Squadmates: Bright TC Lime-Green (#4DF057) kit chevron/badge
    //    - Friendly Teammates : Crisp TC Cyan-Blue (#33C2FF) kit chevron/dot
    //    - Spotted Enemies    : Iconic TC Red-Orange Inverted Dorito (#FF3D1F) with pop-in pulse & LOS fade!
    if (!frame.world_markers.empty() && !hud.commo_rose_open) {
        const float S_iff = clamp_val(U, 0.72f, 2.50f);
        const float cx_scr = W * 0.5f;
        const float cy_scr = H * 0.5f;
        const float scope_r = std::min(W, H) * 0.41f;

        for (const auto& m : frame.world_markers) {
            // Sprint 63: Crisp 3D Floating Destruction Proving Ground Bay Signboard (OPT 1 / OPT 2 / OPT 3)
            if (m.is_lab_banner && m.tag[0] != '\0') {
                const Vec4 clip = frame.camera_view_proj.transform_vec4({ m.world_pos.x, m.world_pos.y, m.world_pos.z, 1.0f });
                if (clip.w <= 0.5f) continue;
                const float inv_w = 1.0f / clip.w;
                const float sx = (clip.x * inv_w * 0.5f + 0.5f) * W;
                const float sy = (0.5f - clip.y * inv_w * 0.5f) * H;
                if (!std::isfinite(sx) || !std::isfinite(sy)) continue;
                if (sx < 16.0f || sx > W - 16.0f || sy < 52.0f || sy > H - 40.0f) continue;

                const float ts = 0.92f * S_iff;
                const float tw = MeasureUiTextWidth(m.tag, ts);
                const float pad_x = 10.0f * S_iff;
                const float bh = 22.0f * S_iff;
                const float bw = tw + pad_x * 2.0f;
                const float bx = clamp_val(sx - bw * 0.5f, 8.0f, W - bw - 8.0f);
                const float by = sy - bh - 10.0f * S_iff;

                // Color-code the 3 test bays cleanly: Bay 1=Amber Gold, Bay 2=Tactical Cyan, Bay 3=Emerald Green
                Vec4 accent{ 0.98f, 0.72f, 0.18f, 0.98f };
                if (m.kit_id == 1u)      accent = { 0.22f, 0.84f, 1.00f, 0.98f };
                else if (m.kit_id == 2u) accent = { 0.34f, 0.96f, 0.46f, 0.98f };

                PushRect(bx, by, bw, bh, { 0.03f, 0.05f, 0.08f, 0.86f });
                PushRect(bx, by, 4.0f * S_iff, bh, accent);
                PushRect(bx, by + bh - 2.0f, bw, 2.0f, { accent.x, accent.y, accent.z, 0.65f });
                PushLine(sx, by + bh, sx, sy + 2.0f * S_iff, 2.0f, accent);
                PushTri(sx - 5.0f * S_iff, sy - 2.0f * S_iff, sx + 5.0f * S_iff, sy - 2.0f * S_iff,
                        sx, sy + 5.0f * S_iff, accent);
                PushText(bx + pad_x, by + 6.0f * S_iff, ts, m.tag, { 0.97f, 0.98f, 1.00f, 0.98f }, true);
                continue;
            }

            // Authentic TC anti-wallhack decay: spotted enemies behind solid cover hide cleanly (no wallhacks!);
            // friendlies behind walls dim softly so you know teammate direction without visual clutter!
            float los_alpha = 1.0f;
            if (!m.los_visible) {
                if (m.is_enemy) {
                    if (m.spot_age > 0.35f) continue;
                    los_alpha = clamp_val(1.0f - (m.spot_age / 0.35f), 0.0f, 1.0f) * 0.35f;
                } else {
                    if (m.dist_m > 75.0f && !m.is_squadmate) continue;
                    los_alpha = m.is_squadmate ? 0.42f : 0.28f;
                }
            }
            if (los_alpha <= 0.04f) continue;

            const Vec4 clip = frame.camera_view_proj.transform_vec4({ m.world_pos.x, m.world_pos.y, m.world_pos.z, 1.0f });
            if (clip.w <= 0.25f) continue;
            const float inv_w = 1.0f / clip.w;
            const float sx = (clip.x * inv_w * 0.5f + 0.5f) * W;
            const float sy = (0.5f - clip.y * inv_w * 0.5f) * H;
            if (!std::isfinite(sx) || !std::isfinite(sy)) continue;
            if (sx < 18.0f || sx > W - 18.0f || sy < 46.0f || sy > H - 24.0f) continue;
            // Never draw world icons on top of the top-right minimap frame
            if (hud.show_minimap && sx > mm_x - 10.0f && sy < mm_y + mm_size + 30.0f) continue;
            // When looking through the 8x sniper scope, keep markers cleanly inside the circular glass opening!
            if (binoculars && !BinocularGlass(W, H).contains(sx, sy, 12.0f * S_iff)) continue;
            if (sniper_scope) {
                const float dx_s = sx - cx_scr;
                const float dy_s = sy - cy_scr;
                if (dx_s * dx_s + dy_s * dy_s > scope_r * scope_r) continue;
            }

            const float cross_dx = sx - cx_scr;
            const float cross_dy = sy - cy_scr;
            const float cross_dist = std::sqrt(cross_dx * cross_dx + cross_dy * cross_dy);
            const bool near_reticle = (cross_dist < 85.0f * S_iff);

            if (m.is_enemy) {
                // Iconic TC Enemy Red-Orange Inverted Dorito (#FF3D1F)
                const float fade_end = clamp_val(m.spot_timer / 0.85f, 0.0f, 1.0f);
                const float dist_fade = clamp_val(1.15f - m.dist_m / (m.is_vehicle ? 620.0f : 330.0f), 0.42f, 1.0f);
                const float a = clamp_val(fade_end * dist_fade * los_alpha * 0.96f, 0.0f, 0.98f);
                const float pop = (m.spot_age < 0.35f) ? lerp(1.40f, 1.0f, m.spot_age / 0.35f) : 1.0f;
                const float dist_scale = clamp_val(1.08f - (m.dist_m / 240.0f) * 0.45f, 0.62f, 1.12f);
                const float sz = (m.is_vehicle ? 8.2f : 6.4f) * S_iff * dist_scale * pop;

                const Vec4 dorito_col = TcEnemyTint({ 1.00f, 0.24f, 0.12f, a });
                const Vec4 dorito_hi  = TcEnemyTint({ 1.00f, 0.56f, 0.26f, a * 0.95f });
                const Vec4 outline   { 0.04f, 0.01f, 0.01f, a * 0.92f };

                // Fresh-spot expanding orange diamond ping (authentic TC spot confirmation flash!)
                if (m.spot_age < 0.55f) {
                    const float pt = m.spot_age / 0.55f;
                    const float pr = sz * (1.2f + pt * 1.9f);
                    const Vec4 pcol{ 1.00f, 0.36f, 0.14f, (1.0f - pt) * 0.72f * a };
                    PushLine(sx, sy - pr, sx + pr, sy, 1.5f, pcol);
                    PushLine(sx + pr, sy, sx, sy + pr, 1.5f, pcol);
                    PushLine(sx, sy + pr, sx - pr, sy, 1.5f, pcol);
                    PushLine(sx - pr, sy, sx, sy - pr, 1.5f, pcol);
                }

                // Crisp dark backing + bright TC Red-Orange inverted triangle (tip pointing down at head!)
                const float tip_y = sy + sz * 0.55f;
                const float top_y = sy - sz * 0.95f;
                const float hw    = sz * 0.95f;
                PushTri(sx - hw - 1.8f, top_y - 1.4f, sx + hw + 1.8f, top_y - 1.4f, sx, tip_y + 2.2f, outline);
                PushTri(sx - hw, top_y, sx + hw, top_y, sx, tip_y, dorito_col);
                // Bright upper highlight edge for crisp sunlit readability
                PushLine(sx - hw * 0.85f, top_y + 0.8f, sx + hw * 0.85f, top_y + 0.8f, 1.3f, dorito_hi);

                // Vehicle silhouette badge directly above the red dorito
                if (m.is_vehicle) {
                    const float vy = top_y - 7.0f * S_iff;
                    const bool is_air = (m.vehicle_kind == VehicleKind::Jet || m.vehicle_kind == VehicleKind::A10Warthog ||
                                         m.vehicle_kind == VehicleKind::Heli || m.vehicle_kind == VehicleKind::StealthHeli ||
                                         m.vehicle_kind == VehicleKind::BlackHawk);
                    const bool is_armor = (m.vehicle_kind == VehicleKind::Tank || m.vehicle_kind == VehicleKind::MobileAA);
                    if (is_air) {
                        PushLine(sx - 9.0f * S_iff, vy, sx + 9.0f * S_iff, vy, 2.2f, dorito_col);
                        PushLine(sx, vy - 4.0f * S_iff, sx, vy + 3.0f * S_iff, 2.0f, dorito_col);
                    } else if (is_armor) {
                        PushRect(sx - 7.5f * S_iff, vy - 3.5f * S_iff, 15.0f * S_iff, 6.0f * S_iff, outline);
                        PushRect(sx - 6.2f * S_iff, vy - 2.4f * S_iff, 12.4f * S_iff, 4.0f * S_iff, dorito_col);
                        PushLine(sx, vy - 2.4f * S_iff, sx + 9.0f * S_iff, vy - 4.5f * S_iff, 1.8f, dorito_col);
                    } else {
                        PushRect(sx - 5.5f * S_iff, vy - 2.8f * S_iff, 11.0f * S_iff, 5.0f * S_iff, dorito_col);
                    }
                }

                // Wounded enemy mini HP bar (shown when damaged < 95% OR when aiming near reticle)
                if (m.hp_frac < 0.95f || (m.is_vehicle && near_reticle)) {
                    const float bw = (m.is_vehicle ? 34.0f : 22.0f) * S_iff * dist_scale;
                    const float bh = 3.0f * S_iff;
                    const float bx = sx - bw * 0.5f;
                    const float by = tip_y + 3.5f * S_iff;
                    PushRect(bx - 1.0f, by - 1.0f, bw + 2.0f, bh + 2.0f, outline);
                    PushRect(bx, by, bw, bh, { 0.16f, 0.04f, 0.03f, a * 0.85f });
                    PushRect(bx, by, bw * clamp_val(m.hp_frac, 0.0f, 1.0f), bh, dorito_col);
                }

                // Compact target label + range ONLY when aiming near crosshair (zero clutter!)
                if (near_reticle && m.tag[0] != '\0') {
                    char lbuf[40];
                    std::snprintf(lbuf, sizeof(lbuf), "%s %dM", m.tag, static_cast<int>(m.dist_m + 0.5f));
                    const float ts = 0.78f * S_iff;
                    const float tw = MeasureUiTextWidth(lbuf, ts);
                    PushText(sx - tw * 0.5f, top_y - (m.is_vehicle ? 19.0f : 12.0f) * S_iff, ts, lbuf,
                             { 1.00f, 0.42f, 0.24f, a }, true);
                }
            } else {
                // Friendly Teammate (TC Cyan-Blue #33C2FF) or Squadmate (TC Bright Lime-Green #4DF057)
                const float dist_fade = clamp_val(1.12f - m.dist_m / (m.is_vehicle ? 280.0f : 155.0f), 0.30f, 0.94f);
                const float a = (near_reticle ? std::max(dist_fade, 0.88f) : dist_fade) * los_alpha;
                const Vec4 fcol = m.is_squadmate
                    ? TcSquadTint({ 0.30f, 0.94f, 0.34f, a })
                    : Vec4{ 0.20f, 0.76f, 1.00f, a };
                const Vec4 outline{ 0.02f, 0.04f, 0.07f, a * 0.86f };

                if (m.is_vehicle) {
                    const float sz = 6.8f * S_iff;
                    PushRect(sx - sz - 1.2f, sy - sz * 0.6f - 1.2f, sz * 2.0f + 2.4f, sz * 1.2f + 2.4f, outline);
                    PushRect(sx - sz, sy - sz * 0.6f, sz * 2.0f, sz * 1.2f, fcol);
                    if (near_reticle && m.tag[0] != '\0') {
                        const float ts = 0.76f * S_iff;
                        const float tw = MeasureUiTextWidth(m.tag, ts);
                        PushText(sx - tw * 0.5f, sy - sz * 0.6f - 11.0f * S_iff, ts, m.tag, fcol, true);
                    }
                } else if (m.dist_m < 52.0f || m.is_squadmate || near_reticle) {
                    // Authentic TC Kit Class Badge (Medic '+', Support ammo bars, Recon crosshair, AT diamond, Assault chevron)
                    const float r = clamp_val(6.2f - m.dist_m * 0.032f, 4.0f, 6.2f) * S_iff;
                    // Subtle dark backing diamond/square + crisp TC kit glyph
                    PushTri(sx - r - 1.4f, sy - r * 0.8f - 1.0f, sx + r + 1.4f, sy - r * 0.8f - 1.0f, sx, sy + r * 0.95f + 1.6f, outline);
                    PushTri(sx - r, sy - r * 0.8f, sx + r, sy - r * 0.8f, sx, sy + r * 0.95f, fcol);

                    if (m.kit_id == static_cast<uint8_t>(KitId::Medic)) {
                        // Crisp white Medic cross above chevron
                        const float cr = r * 0.62f;
                        const float cy_i = sy - r * 1.65f;
                        PushRect(sx - cr, cy_i - 1.2f, cr * 2.0f, 2.4f, fcol);
                        PushRect(sx - 1.2f, cy_i - cr, 2.4f, cr * 2.0f, fcol);
                    } else if (m.kit_id == static_cast<uint8_t>(KitId::Support)) {
                        const float cy_i = sy - r * 1.65f;
                        PushRect(sx - 3.5f, cy_i - 2.2f, 7.0f, 1.5f, fcol);
                        PushRect(sx - 3.5f, cy_i + 0.6f, 7.0f, 1.5f, fcol);
                    } else if (m.kit_id == static_cast<uint8_t>(KitId::Sniper)) {
                        const float cy_i = sy - r * 1.65f;
                        PushCircleOutline(sx, cy_i, 3.2f * S_iff, 1.2f, 12, fcol);
                    }

                    // Friendly wounded HP bar
                    if (m.hp_frac < 0.90f) {
                        const float bw = 18.0f * S_iff;
                        const float bx = sx - bw * 0.5f;
                        const float by = sy + r + 3.0f * S_iff;
                        PushRect(bx - 1.0f, by - 1.0f, bw + 2.0f, 4.4f, outline);
                        PushRect(bx, by, bw * clamp_val(m.hp_frac, 0.0f, 1.0f), 2.4f, fcol);
                    }
                    // Compact friendly tag ONLY when aiming near them
                    if (near_reticle) {
                        const char* flbl = m.is_squadmate ? "SQUAD" : m.tag;
                        const float ts = 0.72f * S_iff;
                        const float tw = MeasureUiTextWidth(flbl, ts);
                        PushText(sx - tw * 0.5f, sy - r * 2.8f - 4.0f, ts, flbl, fcol, true);
                    }
                } else {
                    // Distant friendly (52m..155m): clean unobtrusive small TC blue triangle dot
                    const float r = 3.4f * S_iff;
                    PushTri(sx - r - 1.0f, sy - r - 0.8f, sx + r + 1.0f, sy - r - 0.8f, sx, sy + r + 1.2f, outline);
                    PushTri(sx - r, sy - r, sx + r, sy - r, sx, sy + r, fcol);
                }
            }
        }
    }

    // 0b. In-World 3D Objective Markers (Conquest Control Points A-I or Rush M-COM Stations)
    if (!hud.commo_rose_open && hud.player_alive && !sniper_scope && !binoculars) {
        const float S_obj = clamp_val(U, 0.75f, 2.25f);
        const float cx_scr = W * 0.5f;
        const float cy_scr = H * 0.5f;
        const float top_guard_y = std::floor(96.0f * U);
        auto project_obj = [&](const Vec3& wp, float& out_sx, float& out_sy) -> bool {
            const Vec4 clip = frame.camera_view_proj.transform_vec4({ wp.x, wp.y, wp.z, 1.0f });
            if (clip.w <= 0.25f) return false;
            const float inv_w = 1.0f / clip.w;
            out_sx = (clip.x * inv_w * 0.5f + 0.5f) * W;
            out_sy = (0.5f - clip.y * inv_w * 0.5f) * H;
            if (!std::isfinite(out_sx) || !std::isfinite(out_sy)) return false;
            if (out_sx < 24.0f || out_sx > W - 24.0f || out_sy < top_guard_y || out_sy > H - 36.0f) return false;
            if (hud.show_minimap && out_sx > mm_x - 18.0f && out_sy < mm_y + mm_size + 40.0f) return false;
            return true;
        };

        auto edge_and_aim_alpha = [&](float sx, float sy) -> float {
            const float edge_x = std::min(sx, W - sx);
            const float edge_y = std::min(sy - top_guard_y, H - sy);
            const float edge_a = clamp_val(std::min(edge_x, edge_y) / (48.0f * S_obj), 0.35f, 1.0f);
            const float dx = sx - cx_scr;
            const float dy = sy - cy_scr;
            const float dist_ret = std::sqrt(dx * dx + dy * dy);
            const float ret_a = (dist_ret < 90.0f * S_obj)
                ? clamp_val(0.32f + 0.68f * (dist_ret / (90.0f * S_obj)), 0.32f, 1.0f)
                : 1.0f;
            return edge_a * ret_a;
        };

        if (hud.rush_active && hud.rush_mcom_count > 0u) {
            const uint32_t mcnt = std::min<uint32_t>(hud.rush_mcom_count, 8u);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 9.0f);
            for (uint32_t mi = 0u; mi < mcnt; ++mi) {
                const auto& mcom = hud.rush_mcoms[mi];
                if (mcom.sector != hud.rush_sector && mcom.state != 1u) continue;
                float sx = 0.0f, sy = 0.0f;
                const Vec3 marker_pos = { mcom.pos.x, mcom.pos.y + 3.2f, mcom.pos.z };
                if (!project_obj(marker_pos, sx, sy)) continue;

                const float a = edge_and_aim_alpha(sx, sy);
                const bool m_armed = (mcom.state == 1u);
                const bool m_destr = (mcom.state == 2u);
                const Vec4 mcol = m_destr
                    ? Vec4{0.42f, 0.46f, 0.52f, 0.55f * a}
                    : (m_armed
                        ? Vec4{1.00f, 0.28f + 0.22f * pulse, 0.14f, (0.85f + 0.15f * pulse) * a}
                        : TcWithAlpha(kTcAmberBright, 0.94f * a));

                const float r = 11.5f * S_obj;
                PushTri(sx, sy - r - 1.5f, sx + r + 1.5f, sy, sx, sy + r + 1.5f, {0.02f, 0.04f, 0.06f, 0.88f * a});
                PushTri(sx, sy - r - 1.5f, sx, sy + r + 1.5f, sx - r - 1.5f, sy, {0.02f, 0.04f, 0.06f, 0.88f * a});
                PushTri(sx, sy - r, sx + r, sy, sx, sy + r, mcol);
                PushTri(sx, sy - r, sx, sy + r, sx - r, sy, mcol);
                PushLine(sx, sy - r, sx + r, sy, 1.3f, {1.0f, 1.0f, 1.0f, 0.92f * a});
                PushLine(sx + r, sy, sx, sy + r, 1.3f, {1.0f, 1.0f, 1.0f, 0.92f * a});
                PushLine(sx, sy + r, sx - r, sy, 1.3f, {1.0f, 1.0f, 1.0f, 0.92f * a});
                PushLine(sx - r, sy, sx, sy - r, 1.3f, {1.0f, 1.0f, 1.0f, 0.92f * a});
                if (m_armed) {
                    PushCircleOutline(sx, sy, r * (1.25f + 0.45f * pulse), 1.6f, 20, {1.0f, 0.36f, 0.18f, 0.88f * a});
                }

                const char def_ml[2] = { static_cast<char>('A' + (mcom.index % 26)), '\0' };
                const char* ml = (mcom.label[0] != '\0') ? mcom.label : def_ml;
                const float ls = 0.96f * S_obj;
                PushText(sx - MeasureUiTextWidth(ml, ls) * 0.5f, sy - 4.0f * ls, ls, ml, {0.02f, 0.04f, 0.06f, a}, false);

                const int dist_m = std::max(1, static_cast<int>(std::round(length(mcom.pos - frame.camera_pos))));
                char dbuf[20];
                std::snprintf(dbuf, sizeof(dbuf), m_destr ? "DESTR" : "%dM", dist_m);
                const float ds = 0.78f * S_obj;
                const float dw = MeasureUiTextWidth(dbuf, ds);
                PushRect(sx - dw * 0.5f - 3.0f * S_obj, sy + r + 3.0f * S_obj, dw + 6.0f * S_obj, 8.0f * ds + 3.0f * S_obj,
                         {0.02f, 0.04f, 0.06f, 0.68f * a});
                PushText(sx - dw * 0.5f, sy + r + 4.5f * S_obj, ds, dbuf, mcol, true);
            }
        } else if (!frame.control_points.empty()) {
            const size_t ncp = std::min<size_t>(frame.control_points.size(), 9u);
            for (size_t ci = 0u; ci < ncp; ++ci) {
                const auto& cp = frame.control_points[ci];
                float sx = 0.0f, sy = 0.0f;
                const Vec3 marker_pos = { cp.pos.x, cp.pos.y + 8.0f, cp.pos.z };
                if (!project_obj(marker_pos, sx, sy)) continue;

                const float a = edge_and_aim_alpha(sx, sy);
                const Vec4 ocol = TeamColor(cp.owner_team, 0.92f * a);
                char badge[4] = {};
                bool is_hq = false;
                FormatCpBadgeText(frame.control_points, ci, badge, is_hq);
                float label_bottom = 0.0f;
                if (is_hq) {
                    const float r = 9.0f * S_obj;
                    const Vec4 bg_col{0.03f, 0.05f, 0.08f, 0.88f * a};
                    constexpr int kSegs = 12;
                    for (int s = 0; s < kSegs; ++s) {
                        const float a0 = static_cast<float>(s) * (kTwoPi / static_cast<float>(kSegs));
                        const float a1 = static_cast<float>(s + 1) * (kTwoPi / static_cast<float>(kSegs));
                        PushTri(sx, sy,
                                sx + std::cos(a0) * r, sy + std::sin(a0) * r,
                                sx + std::cos(a1) * r, sy + std::sin(a1) * r, bg_col);
                    }
                    PushCircleOutline(sx, sy, r, 1.6f, kSegs, ocol);
                    PushCircleOutline(sx, sy, r + 1.4f, 0.9f, kSegs, {1.0f, 1.0f, 1.0f, 0.55f * a});
                    const float ls = 0.82f * S_obj;
                    PushText(sx - MeasureUiTextWidth(badge, ls) * 0.5f, sy - 4.0f * ls, ls, badge, ocol, true);
                    label_bottom = r;
                } else {
                    const float bsz = 16.0f * S_obj;
                    const float hb = bsz * 0.5f;
                    PushRect(sx - hb - 1.5f, sy - hb - 1.5f, bsz + 3.0f, bsz + 3.0f, {0.02f, 0.04f, 0.06f, 0.85f * a});
                    PushRect(sx - hb, sy - hb, bsz, bsz, ocol);
                    PushRectOutline(sx - hb, sy - hb, bsz, bsz, 1.3f, {1.0f, 1.0f, 1.0f, 0.90f * a});

                    const float ls = 1.00f * S_obj;
                    PushText(sx - MeasureUiTextWidth(badge, ls) * 0.5f, sy - 4.0f * ls, ls, badge, {0.02f, 0.04f, 0.06f, a}, false);
                    label_bottom = hb;
                }

                const int dist_m = std::max(1, static_cast<int>(std::round(length(cp.pos - frame.camera_pos))));
                char dbuf[16];
                std::snprintf(dbuf, sizeof(dbuf), "%dM", dist_m);
                const float ds = 0.76f * S_obj;
                const float dw = MeasureUiTextWidth(dbuf, ds);
                PushRect(sx - dw * 0.5f - 3.0f * S_obj, sy + label_bottom + 3.0f * S_obj, dw + 6.0f * S_obj, 8.0f * ds + 3.0f * S_obj,
                         {0.02f, 0.04f, 0.06f, 0.65f * a});
                PushText(sx - dw * 0.5f, sy + label_bottom + 4.5f * S_obj, ds, dbuf, {0.94f, 0.97f, 1.0f, 0.92f * a}, true);
            }
        }
    }

    // 1. Sprint 26: Visceral Peripheral Vignettes (Close-Head Bullet Whiz, Low-HP Heartbeat Pulse,
    //    Layered Directional Hit-Punch Blood Vignette & Bold Directional Crimson Damage-Chevron Arc)
    {
        auto push_layered_edge_vignette = [&](float depth_frac_x, float depth_frac_y,
                                              const Vec3& rgb_outer, const Vec3& rgb_inner,
                                              float max_alpha, float corner_boost) {
            if (max_alpha <= 0.004f) return;
            constexpr int kLayers = 8;
            const float max_bx = W * depth_frac_x;
            const float max_by = H * depth_frac_y;
            const float step_x = max_bx / static_cast<float>(kLayers);
            const float step_y = max_by / static_cast<float>(kLayers);

            for (int l = 0; l < kLayers; ++l) {
                // l = 0 is outermost screen rim, l = kLayers-1 is inner fade edge (center 75%+ stays crystal-clear!)
                const float t = 1.0f - (static_cast<float>(l) + 0.5f) / static_cast<float>(kLayers);
                const float falloff = t * t * (0.70f + 0.30f * t);
                const float la = clamp_val(max_alpha * falloff, 0.0f, 0.85f);
                if (la <= 0.003f) continue;

                const Vec4 col{
                    lerp(rgb_inner.x, rgb_outer.x, t),
                    lerp(rgb_inner.y, rgb_outer.y, t),
                    lerp(rgb_inner.z, rgb_outer.z, t),
                    la
                };

                const float ox0 = static_cast<float>(l) * step_x;
                const float oy0 = static_cast<float>(l) * step_y;
                const float inner_w = std::max(0.0f, W - 2.0f * (ox0 + step_x));
                const float inner_h = std::max(0.0f, H - 2.0f * oy0);

                // Top & bottom horizontal strips spanning between side strips
                PushRect(ox0 + step_x, oy0, inner_w, step_y + 0.5f, col);
                PushRect(ox0 + step_x, H - oy0 - step_y - 0.5f, inner_w, step_y + 0.5f, col);
                // Left & right vertical strips covering corners cleanly without double-seams
                PushRect(ox0, oy0, step_x + 0.5f, inner_h, col);
                PushRect(W - ox0 - step_x - 0.5f, oy0, step_x + 0.5f, inner_h, col);
            }

            // Soft multi-step diagonal corner wedges for a silky, seamless rounded optical vignette contour
            if (corner_boost > 0.004f) {
                constexpr int kCornerSteps = 4;
                for (int cs = 0; cs < kCornerSteps; ++cs) {
                    const float frac = static_cast<float>(cs + 1) / static_cast<float>(kCornerSteps);
                    const float cw = W * (depth_frac_x * (0.75f + 0.95f * frac));
                    const float ch = H * (depth_frac_y * (0.75f + 0.95f * frac));
                    const float w_alpha = clamp_val(corner_boost * (1.0f - 0.55f * frac) / static_cast<float>(kCornerSteps), 0.0f, 0.30f);
                    const Vec4 ccol{rgb_outer.x, rgb_outer.y, rgb_outer.z, w_alpha};
                    PushTri(0.0f, 0.0f, cw, 0.0f, 0.0f, ch, ccol);
                    PushTri(W, 0.0f, W, ch, W - cw, 0.0f, ccol);
                    PushTri(0.0f, H, 0.0f, H - ch, cw, H, ccol);
                    PushTri(W, H, W - cw, H, W, H - ch, ccol);
                }
            }
        };

        // 1a. Close-Head Bullet Whiz Adrenaline Edge (crisp brief dark peripheral tunnel-vision)
        if (hud.near_miss_flash > 0.01f) {
            const float nm = clamp_val(hud.near_miss_flash, 0.0f, 1.0f);
            const float nm_alpha = 0.20f * nm;
            push_layered_edge_vignette(0.11f, 0.115f,
                                       {0.02f, 0.025f, 0.035f},
                                       {0.05f, 0.06f, 0.08f},
                                       nm_alpha,
                                       nm_alpha * 0.65f);
        }

        // 1b. Low-HP Wounded Heartbeat Pulse (<35 HP on foot while alive)
        if (hud.player_alive && hud.hp < 35.0f && hud.in_vehicle_idx < 0) {
            const float low_frac = clamp_val((35.0f - hud.hp) / 35.0f, 0.0f, 1.0f);
            const float hb = 0.5f + 0.5f * std::sin(frame.time_sec * 5.2f);
            const float pulse_a = (0.12f + 0.20f * low_frac) * (0.42f + 0.58f * hb);
            push_layered_edge_vignette(0.105f, 0.110f,
                                       {0.34f, 0.015f, 0.018f},
                                       {0.58f, 0.04f, 0.035f},
                                       pulse_a,
                                       pulse_a * 0.72f);
        }

        // 1b2. Sprint 30: Subtle Pulsing Amber-Red Cockpit Caution Border Tint when in Critical On-Fire Vehicle!
        if (hud.player_alive && hud.in_vehicle_idx >= 0 && hud.vehicle_damage_tier >= 2u) {
            const float fire_pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 12.5f);
            const float border_a = 0.11f + 0.13f * fire_pulse;
            push_layered_edge_vignette(0.088f, 0.092f,
                                       {0.84f, 0.14f, 0.03f},
                                       {1.00f, 0.36f, 0.06f},
                                       border_a,
                                       border_a * 0.68f);
        }

        // 1c. Directional Hit-Punch Crimson Blood Vignette + Bold Directional Damage-Chevron Arc
        const float hit_intensity = clamp_val(std::max(hud.damage_flash_timer, hud.damage_punch_intensity), 0.0f, 1.0f);
        if (hit_intensity > 0.01f) {
            const float punch = clamp_val(hud.damage_punch_intensity, 0.0f, 1.0f);
            const float rim_alpha = clamp_val(hit_intensity * 0.54f + punch * 0.16f, 0.0f, 0.68f);

            // Outer 12% layered crimson blood vignette (leaves center 75%+ sightline crystal-clear!)
            push_layered_edge_vignette(0.120f, 0.122f,
                                       {0.56f, 0.02f, 0.02f},
                                       {0.92f, 0.07f, 0.05f},
                                       rim_alpha,
                                       rim_alpha * 0.58f);

            // Smooth feathered directional edge blood flare biased toward the incoming hit side (zero hard seams!)
            const float ang = hud.hit_dir_angle;
            const float dx = std::sin(ang);
            const float dy = -std::cos(ang);
            const float side_w = W * 0.115f;
            const float side_h = H * 0.120f;
            const float dir_a = clamp_val(hit_intensity * 0.36f + punch * 0.12f, 0.0f, 0.44f);
            constexpr int kDirLayers = 8;
            const float sw_step = side_w / static_cast<float>(kDirLayers);
            const float sh_step = side_h / static_cast<float>(kDirLayers);
            for (int dl = 0; dl < kDirLayers; ++dl) {
                const float dt_t = 1.0f - (static_cast<float>(dl) + 0.5f) / static_cast<float>(kDirLayers);
                const float dfall = dt_t * dt_t;
                const Vec4 dcol{lerp(0.92f, 0.62f, dt_t), lerp(0.07f, 0.02f, dt_t), lerp(0.05f, 0.02f, dt_t), 0.0f};
                if (dx > 0.12f) {
                    Vec4 c = dcol;
                    c.w = dir_a * dx * dfall;
                    PushRect(W - static_cast<float>(dl + 1) * sw_step, 0.0f, sw_step + 0.5f, H, c);
                } else if (dx < -0.12f) {
                    Vec4 c = dcol;
                    c.w = dir_a * (-dx) * dfall;
                    PushRect(static_cast<float>(dl) * sw_step, 0.0f, sw_step + 0.5f, H, c);
                }
                if (dy > 0.12f) {
                    Vec4 c = dcol;
                    c.w = dir_a * dy * dfall;
                    PushRect(0.0f, H - static_cast<float>(dl + 1) * sh_step, W, sh_step + 0.5f, c);
                } else if (dy < -0.12f) {
                    Vec4 c = dcol;
                    c.w = dir_a * (-dy) * dfall;
                    PushRect(0.0f, static_cast<float>(dl) * sh_step, W, sh_step + 0.5f, c);
                }
            }

            // Bold, unmistakable directional crimson damage-chevron arc around center
            const float cx = W * 0.5f;
            const float cy = H * 0.5f;
            const float r_base = clamp_val(H * 0.135f, 84.0f, 146.0f);
            const float arc_half = 0.46f; // ~26.4 deg each side
            constexpr int kArcSegs = 10;
            const float arc_alpha = clamp_val(hit_intensity * 1.35f + punch * 0.25f, 0.0f, 0.96f);

            const Vec4 arc_shadow{0.08f, 0.005f, 0.005f, arc_alpha * 0.72f};
            const Vec4 arc_core{1.0f, 0.11f, 0.08f, arc_alpha};
            const Vec4 arc_hot{1.0f, 0.46f, 0.28f, arc_alpha * 0.88f};

            for (int s = 0; s < kArcSegs; ++s) {
                const float u0 = static_cast<float>(s) / static_cast<float>(kArcSegs);
                const float u1 = static_cast<float>(s + 1) / static_cast<float>(kArcSegs);
                const float a0 = ang - arc_half + u0 * (2.0f * arc_half);
                const float a1 = ang - arc_half + u1 * (2.0f * arc_half);

                // Smooth taper: thickest at center of arc (u=0.5), sharp points at ends
                const float w0 = std::sin(u0 * kPi);
                const float w1 = std::sin(u1 * kPi);
                const float thick0 = 2.0f + 13.5f * w0;
                const float thick1 = 2.0f + 13.5f * w1;

                const float d0x = std::sin(a0), d0y = -std::cos(a0);
                const float d1x = std::sin(a1), d1y = -std::cos(a1);

                // Dark shadow outer backing
                const float sh_in0 = r_base - 2.0f;
                const float sh_out0 = r_base + thick0 + 2.5f;
                const float sh_in1 = r_base - 2.0f;
                const float sh_out1 = r_base + thick1 + 2.5f;
                PushTri(cx + d0x * sh_in0,  cy + d0y * sh_in0,
                        cx + d0x * sh_out0, cy + d0y * sh_out0,
                        cx + d1x * sh_out1, cy + d1y * sh_out1, arc_shadow);
                PushTri(cx + d0x * sh_in0,  cy + d0y * sh_in0,
                        cx + d1x * sh_out1, cy + d1y * sh_out1,
                        cx + d1x * sh_in1,  cy + d1y * sh_in1, arc_shadow);

                // Vivid crimson arc body
                const float r_out0 = r_base + thick0;
                const float r_out1 = r_base + thick1;
                PushTri(cx + d0x * r_base, cy + d0y * r_base,
                        cx + d0x * r_out0, cy + d0y * r_out0,
                        cx + d1x * r_out1, cy + d1y * r_out1, arc_core);
                PushTri(cx + d0x * r_base, cy + d0y * r_base,
                        cx + d1x * r_out1, cy + d1y * r_out1,
                        cx + d1x * r_base, cy + d1y * r_base, arc_core);

                // Crisp bright arterial-red inner edge highlight
                const float hi_out0 = r_base + std::max(1.5f, thick0 * 0.36f);
                const float hi_out1 = r_base + std::max(1.5f, thick1 * 0.36f);
                PushTri(cx + d0x * r_base,  cy + d0y * r_base,
                        cx + d0x * hi_out0, cy + d0y * hi_out0,
                        cx + d1x * hi_out1, cy + d1y * hi_out1, arc_hot);
                PushTri(cx + d0x * r_base,  cy + d0y * r_base,
                        cx + d1x * hi_out1, cy + d1y * hi_out1,
                        cx + d1x * r_base,  cy + d1y * r_base, arc_hot);
            }

            // Sharp outward-pointing chevron apex at the center of the arc
            const float sx = -dy;
            const float sy = dx;
            const float apex_r = r_base + 27.0f;
            const float base_r = r_base + 11.0f;
            PushTri(cx + dx * (apex_r + 2.5f), cy + dy * (apex_r + 2.5f),
                    cx + dx * (base_r - 1.5f) + sx * 15.0f, cy + dy * (base_r - 1.5f) + sy * 15.0f,
                    cx + dx * (base_r - 1.5f) - sx * 15.0f, cy + dy * (base_r - 1.5f) - sy * 15.0f,
                    arc_shadow);
            PushTri(cx + dx * apex_r, cy + dy * apex_r,
                    cx + dx * base_r + sx * 12.0f, cy + dy * base_r + sy * 12.0f,
                    cx + dx * base_r - sx * 12.0f, cy + dy * base_r - sy * 12.0f,
                    arc_core);
            PushTri(cx + dx * (apex_r - 4.5f), cy + dy * (apex_r - 4.5f),
                    cx + dx * (base_r + 1.5f) + sx * 6.0f, cy + dy * (base_r + 1.5f) + sy * 6.0f,
                    cx + dx * (base_r + 1.5f) - sx * 6.0f, cy + dy * (base_r + 1.5f) - sy * 6.0f,
                    arc_hot);
        }
    }

    // 2. Top-Center 4,000-SOLDIER WAR BAR / TC RUSH SECTOR BAR (zero overlap at 720p..4K & 200%!)
    const float left_box_x = std::floor(14.0f * U);
    const float left_box_w = std::floor(std::min(390.0f * U, W * 0.30f));
    const float top_box_y = std::floor(12.0f * U);
    float top_hud_bottom_y = std::floor(84.0f * U);
    {
        const float safe_left = left_box_x + left_box_w + std::floor(14.0f * U);
        const float safe_right = hud.show_minimap ? (mm_x - std::floor(14.0f * U)) : (W - std::floor(16.0f * U));
        const float max_avail = std::max(240.0f, safe_right - safe_left);
        const float actual_w = std::min(std::floor(680.0f * U), max_avail);
        const float bx = std::floor(safe_left + (max_avail - actual_w) * 0.5f);
        const float by = top_box_y;
        const float bh = std::floor(std::min(66.0f * U, H * 0.11f));
        const float W_U = std::max(0.55f, std::min(actual_w / 680.0f, bh / 66.0f));

        PushRect(bx, by, actual_w, bh, TcWithAlpha(kTcPanelBg, 0.86f));
        PushSprite(ctx, bx + 2.0f, by + 2.0f, actual_w - 4.0f, bh - 4.0f,
                   TcUiSpriteId::HudBgContainerBox, {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f}, 1u);
        DrawTcScanlines(bx, by, actual_w, bh, W_U);
        PushRectOutline(bx, by, actual_w, bh, 1.5f, TcWithAlpha(kTcBorderCyan, 0.82f));

        // Team 1 accent strip (left) & Team 2 accent strip (right)
        PushRect(bx, by, std::floor(5.0f * W_U), bh, TeamColor(1, 0.96f));
        PushRect(bx + actual_w - std::floor(5.0f * W_U), by, std::floor(5.0f * W_U), bh, TeamColor(2, 0.96f));

        const float title_scale = ((actual_w < 500.0f * W_U) ? 1.08f : 1.24f) * W_U;
        const float sub_scale = ((actual_w < 500.0f * W_U) ? 0.86f : 0.96f) * W_U;

        char t1_buf[96];
        char t1_sub[96];
        char t2_buf[96];
        char t2_sub[96];
        if (hud.rush_active) {
            const uint8_t tot_sec = std::max<uint8_t>(1u, hud.rush_total_sectors);
            const uint32_t disp_sec = std::min<uint32_t>(static_cast<uint32_t>(hud.rush_sector) + 1u, tot_sec);
            std::snprintf(t1_buf, sizeof(t1_buf), "ATK %d TIX", hud.rush_attacker_tickets);
            std::snprintf(t1_sub, sizeof(t1_sub), "US %u | KIA %u", st.team1_alive, st.team1_casualties);
            std::snprintf(t2_buf, sizeof(t2_buf), "DEF %u", st.team2_alive);
            std::snprintf(t2_sub, sizeof(t2_sub), "KIA %u | SECTOR %u/%u",
                          st.team2_casualties,
                          disp_sec,
                          static_cast<uint32_t>(tot_sec));
        } else {
            std::snprintf(t1_buf, sizeof(t1_buf), "US/AIX %u", st.team1_alive);
            std::snprintf(t1_sub, sizeof(t1_sub), "TIX %d | KIA %u", st.team1_tickets, st.team1_casualties);
            std::snprintf(t2_buf, sizeof(t2_buf), "%u OPFOR", st.team2_alive);
            std::snprintf(t2_sub, sizeof(t2_sub), "KIA %u | TIX %d", st.team2_casualties, st.team2_tickets);
        }

        const float team_ico_sz = std::floor(16.0f * W_U);
        PushSprite(ctx, bx + 9.0f * W_U, by + 7.0f * W_U, team_ico_sz, team_ico_sz,
                   TcUiSpriteId::FactionUs, kTcIceCyanBright, 0u);
        PushText(bx + 12.0f * W_U + team_ico_sz + 3.0f * W_U, by + 8.0f * W_U, title_scale, t1_buf, kTcIceCyanBright);
        PushText(bx + 12.0f * W_U, by + 30.0f * W_U, sub_scale, t1_sub, {0.82f, 0.88f, 0.94f, 0.95f});

        const float t2_w = MeasureUiTextWidth(t2_buf, title_scale);
        PushSprite(ctx, bx + actual_w - 9.0f * W_U - team_ico_sz, by + 7.0f * W_U, team_ico_sz, team_ico_sz,
                   TcUiSpriteId::FactionRu, kTcEnemyRedOrange, 1u);
        PushText(bx + actual_w - 12.0f * W_U - team_ico_sz - 3.0f * W_U - t2_w, by + 8.0f * W_U, title_scale, t2_buf, kTcEnemyRedOrange);

        const float t2_sw = MeasureUiTextWidth(t2_sub, sub_scale);
        PushText(bx + actual_w - 12.0f * W_U - t2_sw, by + 30.0f * W_U, sub_scale, t2_sub, {0.82f, 0.88f, 0.94f, 0.95f});

        if (hud.rush_active) {
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 9.0f);
            const uint8_t cur_sec = hud.rush_sector;
            const uint32_t mcnt = std::min<uint32_t>(hud.rush_mcom_count, 8u);
            uint32_t sec_idxs[2] = {0u, 0u};
            uint32_t sec_n = 0u;
            for (uint32_t mi = 0; mi < mcnt && sec_n < 2u; ++mi) {
                if (hud.rush_mcoms[mi].sector == cur_sec) {
                    sec_idxs[sec_n++] = mi;
                }
            }
            if (sec_n == 0u && mcnt > 0u) {
                sec_n = std::min<uint32_t>(mcnt, 2u);
                for (uint32_t k = 0; k < sec_n; ++k) sec_idxs[k] = k;
            }
            const float m_sz = std::floor(20.0f * W_U);
            const float m_gap = std::floor(8.0f * W_U);
            const float total_mw = (sec_n > 0u)
                ? (static_cast<float>(sec_n) * m_sz + static_cast<float>(sec_n - 1u) * m_gap)
                : m_sz;
            float mx = bx + (actual_w - total_mw) * 0.5f;
            const float my = by + 7.0f * W_U;
            PushSprite(ctx, mx - m_sz - 5.0f * W_U, my + 2.0f * W_U, m_sz * 0.8f, m_sz * 0.8f,
                       TcUiSpriteId::ObjectiveMcom, kTcAmberBright, 0u);
            for (uint32_t k = 0; k < sec_n; ++k) {
                const auto& mcom = hud.rush_mcoms[sec_idxs[k]];
                const bool m_armed = (mcom.state == 1u);
                const bool m_destr = (mcom.state == 2u);
                const char def_lbl[2] = {static_cast<char>('A' + (k % 26)), '\0'};
                const char* lbl = (mcom.label[0] != '\0') ? mcom.label : def_lbl;
                const Vec4 mcol = m_destr
                    ? Vec4{0.28f, 0.32f, 0.36f, 0.72f}
                    : (m_armed
                        ? Vec4{1.00f, 0.24f + 0.20f * pulse, 0.14f, 0.85f + 0.15f * pulse}
                        : TcWithAlpha(kTcAmber, 0.94f));
                PushRect(mx, my, m_sz, m_sz, mcol);
                PushRectOutline(mx, my, m_sz, m_sz, m_armed ? 1.6f : 1.1f,
                                m_armed ? Vec4{1.0f, 0.92f, 0.65f, 1.0f} : Vec4{1.0f, 1.0f, 1.0f, 0.88f});
                const float ms_txt = 1.02f * W_U;
                const float lw = MeasureUiTextWidth(lbl, ms_txt);
                PushText(mx + (m_sz - lw) * 0.5f, my + (m_sz - 8.0f * ms_txt) * 0.5f, ms_txt, lbl,
                         {0.03f, 0.04f, 0.06f, 1.0f}, false);
                mx += m_sz + m_gap;
            }
        } else {
            // Control point flag icons in top-bar center (capturable A/B/C squares vs US/RU HQ shields)
            const size_t ncp = std::min<size_t>(frame.control_points.size(), 9);
            if (ncp > 0) {
                const float cp_sz = ((actual_w < 500.0f * W_U) ? 16.0f : 19.0f) * W_U;
                const float hq_w = std::floor(cp_sz * 1.32f);
                const float cp_gap = 5.0f * W_U;
                float total_cp_w = static_cast<float>(ncp - 1) * cp_gap;
                for (size_t i = 0; i < ncp; ++i) {
                    total_cp_w += frame.control_points[i].unable_to_change_team ? hq_w : cp_sz;
                }
                float cx = bx + (actual_w - total_cp_w) * 0.5f;
                PushSprite(ctx, cx - cp_sz - 4.0f * W_U, by + 10.0f * W_U, cp_sz * 0.85f, cp_sz * 0.85f,
                           TcUiSpriteId::ObjectiveFlag, kTcIceCyanBright, 0u);
                for (size_t i = 0; i < ncp; ++i) {
                    const auto& cp = frame.control_points[i];
                    Vec4 col = TeamColor(cp.owner_team, 0.94f);
                    char badge[4] = {};
                    bool is_hq = false;
                    FormatCpBadgeText(frame.control_points, i, badge, is_hq);
                    const float iy = by + 9.0f * W_U;
                    if (is_hq) {
                        const float r = cp_sz * 0.52f;
                        const float mx_c = cx + hq_w * 0.5f;
                        const float my_c = iy + cp_sz * 0.5f;
                        PushRect(cx, iy, hq_w, cp_sz, {0.03f, 0.05f, 0.08f, 0.94f});
                        PushRectOutline(cx, iy, hq_w, cp_sz, 1.4f, col);
                        PushRectOutline(cx + 1.5f, iy + 1.5f, hq_w - 3.0f, cp_sz - 3.0f, 0.8f, {1.0f, 1.0f, 1.0f, 0.45f});
                        (void)r;
                        (void)mx_c;
                        (void)my_c;
                        const float ls = 0.84f * W_U;
                        const float lw = MeasureUiTextWidth(badge, ls);
                        PushText(cx + (hq_w - lw) * 0.5f, iy + (cp_sz - 8.0f * ls) * 0.5f,
                                 ls, badge, col, true);
                        cx += hq_w + cp_gap;
                    } else {
                        PushRect(cx, iy, cp_sz, cp_sz, col);
                        PushRectOutline(cx, iy, cp_sz, cp_sz, 1.0f, {1, 1, 1, 0.88f});
                        const float ls = 1.02f * W_U;
                        const float lw = MeasureUiTextWidth(badge, ls);
                        PushText(cx + (cp_sz - lw) * 0.5f, iy + (cp_sz - 8.0f * ls) * 0.5f,
                                 ls, badge, {0.03f, 0.04f, 0.06f, 1.0f}, false);
                        cx += cp_sz + cp_gap;
                    }
                }
            } else {
                PushSprite(ctx, bx + actual_w * 0.5f - 8.0f * W_U, by + 10.0f * W_U, 16.0f * W_U, 16.0f * W_U,
                           TcUiSpriteId::ObjectiveFlag, kTcIceCyanBright, 0u);
            }
        }

        // Tug-of-war live army strength bar along bottom of War Bar
        const float total_alive = static_cast<float>(std::max<uint32_t>(1, st.team1_alive + st.team2_alive));
        const float ratio1 = static_cast<float>(st.team1_alive) / total_alive;
        const float pb_x = bx + 12.0f * W_U;
        const float pb_h = std::max(4.0f, std::floor(6.0f * W_U));
        const float pb_y = by + bh - pb_h - 6.0f * W_U;
        const float pb_w = actual_w - 24.0f * W_U;
        PushRect(pb_x, pb_y, pb_w * ratio1, pb_h, TeamColor(1, 0.96f));
        PushRect(pb_x + pb_w * ratio1, pb_y, pb_w * (1.0f - ratio1), pb_h, TeamColor(2, 0.96f));
        PushRect(pb_x + pb_w * ratio1 - 1.0f, pb_y - 1.0f, 2.0f, pb_h + 2.0f, {1, 1, 1, 1});

        // 2b. Zombie Horde Top-Center Crimson Wave Counter Badge + Dramatic Wave Banner
        float next_top_y = by + bh + 6.0f * W_U;
        if (hud.horde.active) {
            char hbuf[128];
            std::snprintf(hbuf, sizeof(hbuf), "HORDE WAVE %u  //  %u HOSTILES REMAINING",
                          hud.horde.wave_number, hud.horde.wave_enemies_remaining);
            const float hscale = ((actual_w < 500.0f * W_U) ? 1.05f : 1.18f) * W_U;
            const float htw = MeasureUiTextWidth(hbuf, hscale);
            const float hbw = clamp_val(htw + 34.0f * W_U, std::min(actual_w, 260.0f * W_U), actual_w);
            const float hbh = std::floor(28.0f * W_U);
            const float hbx = safe_left + (max_avail - hbw) * 0.5f;

            PushRect(hbx, next_top_y, hbw, hbh, {0.14f, 0.025f, 0.030f, 0.88f});
            PushRectOutline(hbx, next_top_y, hbw, hbh, 1.5f, {0.96f, 0.22f, 0.18f, 0.95f});
            PushRect(hbx, next_top_y, 5.0f * W_U, hbh, {1.0f, 0.18f, 0.14f, 1.0f});
            PushRect(hbx + hbw - 5.0f * W_U, next_top_y, 5.0f * W_U, hbh, {1.0f, 0.18f, 0.14f, 1.0f});

            const float text_x = hbx + (hbw - htw) * 0.5f;
            PushText(text_x, next_top_y + (hbh - 8.0f * hscale) * 0.5f, hscale, hbuf, {1.0f, 0.88f, 0.78f, 1.0f}, true);

            if (hud.horde.wave_total_enemies > 0) {
                const float rem_frac = clamp_val(
                    static_cast<float>(hud.horde.wave_enemies_remaining) /
                    static_cast<float>(hud.horde.wave_total_enemies), 0.0f, 1.0f);
                PushRect(hbx + 6.0f * W_U, next_top_y + hbh - 4.0f * W_U, (hbw - 12.0f * W_U) * rem_frac, 2.5f * W_U,
                         {1.0f, 0.24f, 0.18f, 0.96f});
            }
            next_top_y += hbh + 6.0f * W_U;

            // Dramatic brief center-top Wave Incoming banner while wave_banner_timer > 0
            if (hud.horde.wave_banner_timer > 0.01f) {
                const float a = clamp_val(hud.horde.wave_banner_timer, 0.0f, 1.0f);
                const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 8.0f);
                char wb_title[96];
                char wb_sub[96];
                std::snprintf(wb_title, sizeof(wb_title), "HORDE WAVE %u INCOMING", hud.horde.wave_number);
                std::snprintf(wb_sub, sizeof(wb_sub), "%u HOSTILES CLOSING IN  //  HOLD THE LINE!",
                              hud.horde.wave_enemies_remaining);
                const float ts = 2.0f * W_U;
                const float ss = 1.15f * W_U;
                const float tw1 = MeasureUiTextWidth(wb_title, ts);
                const float tw2 = MeasureUiTextWidth(wb_sub, ss);
                const float bw = std::min(W - 40.0f, std::max(tw1, tw2) + 56.0f * W_U);
                const float bh_w = std::floor(58.0f * W_U);
                const float wbx = (W - bw) * 0.5f;
                const float wby = std::max(next_top_y + 8.0f * W_U, clamp_val(H * 0.19f, 134.0f * W_U, 240.0f * W_U));

                PushRect(wbx, wby, bw, bh_w, {0.14f, 0.02f, 0.025f, 0.86f * a});
                PushRectOutline(wbx, wby, bw, bh_w, 2.0f, {1.0f, 0.22f + 0.16f * pulse, 0.18f, 0.96f * a});
                PushRect(wbx, wby, bw, 3.0f * W_U, {1.0f, 0.20f, 0.15f, 0.95f * a});
                PushRect(wbx, wby + bh_w - 3.0f * W_U, bw, 3.0f * W_U, {1.0f, 0.20f, 0.15f, 0.95f * a});
                PushText(wbx + (bw - tw1) * 0.5f, wby + 10.0f * W_U, ts, wb_title, {1.0f, 0.30f, 0.22f, a}, true);
                PushText(wbx + (bw - tw2) * 0.5f, wby + 36.0f * W_U, ss, wb_sub, {1.0f, 0.88f, 0.68f, a}, true);
            }
        }

        // 2c. Squad Order Banner (top-center below War Bar / Horde badge; prominent while banner_timer > 0, compact after)
        if (hud.squad_order.type != SquadOrderType::None) {
            const auto& ord = hud.squad_order;
            const bool prominent = (ord.banner_timer > 0.01f);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 7.0f);

            Vec4 accent = {1.0f, 0.80f, 0.20f, 1.0f}; // Attack = Amber
            std::string verb = "ATTACK";
            if (ord.type == SquadOrderType::DefendFlag) {
                accent = {0.26f, 0.88f, 1.0f, 1.0f};
                verb = "DEFEND";
            } else if (ord.type == SquadOrderType::FollowMe) {
                accent = {0.28f, 0.96f, 0.52f, 1.0f};
                verb = "FOLLOW ME";
            }

            std::string target_clean;
            if (ord.type != SquadOrderType::FollowMe) {
                target_clean = CleanCpShortName(ord.target_name[0] ? std::string(ord.target_name) : std::string("OBJECTIVE"), 0);
            }

            char obuf[160];
            if (ord.type == SquadOrderType::FollowMe) {
                if (ord.obeying_count > 0) {
                    std::snprintf(obuf, sizeof(obuf), "SQUAD ORDER: FOLLOW ME  //  %u TROOPS RALLYING", ord.obeying_count);
                } else {
                    std::snprintf(obuf, sizeof(obuf), "SQUAD ORDER: FOLLOW ME");
                }
            } else {
                if (ord.obeying_count > 0) {
                    std::snprintf(obuf, sizeof(obuf), "SQUAD ORDER: %s %s  //  %u TROOPS ENGAGED",
                                  verb.c_str(), target_clean.c_str(), ord.obeying_count);
                } else {
                    std::snprintf(obuf, sizeof(obuf), "SQUAD ORDER: %s %s",
                                  verb.c_str(), target_clean.c_str());
                }
            }

            float oscale = (prominent ? ((actual_w < 500.0f * W_U) ? 1.05f : 1.18f) : 0.98f) * W_U;
            float otw = MeasureUiTextWidth(obuf, oscale);
            if (otw + 26.0f * W_U > actual_w && otw > 1.0f) {
                oscale *= std::max(0.62f, (actual_w - 26.0f * W_U) / otw);
                otw = MeasureUiTextWidth(obuf, oscale);
            }
            const float obw = clamp_val(otw + (prominent ? 34.0f : 24.0f) * W_U, std::min(actual_w, 240.0f * W_U), actual_w);
            const float obh = std::floor((prominent ? 30.0f : 22.0f) * W_U);
            const float obx = safe_left + (max_avail - obw) * 0.5f;

            const Vec4 bg = prominent
                ? Vec4{0.055f, 0.085f, 0.125f, 0.90f}
                : Vec4{0.035f, 0.055f, 0.085f, 0.78f};
            const Vec4 border = prominent
                ? Vec4{accent.x, accent.y, accent.z, 0.78f + 0.22f * pulse}
                : Vec4{accent.x, accent.y, accent.z, 0.65f};

            PushRect(obx, next_top_y, obw, obh, bg);
            PushRectOutline(obx, next_top_y, obw, obh, prominent ? 1.8f : 1.2f, border);
            PushRect(obx, next_top_y, 4.5f * W_U, obh, accent);
            PushText(obx + (obw - otw) * 0.5f + 2.0f * W_U,
                     next_top_y + (obh - 8.0f * oscale) * 0.5f,
                     oscale, obuf,
                     prominent ? Vec4{1.0f, 0.96f, 0.80f, 1.0f} : accent, true);
            next_top_y += obh + 6.0f * W_U;
        }

        // 2d. Sprint 10: Parachute Deployed Top-Center Emerald Badge (sleek, directly below War Bar)
        if (hud.parachuting) {
            const int alt_m = std::max(0, static_cast<int>(std::round(hud.parachute_alt_m)));
            char pbuf[96];
            std::snprintf(pbuf, sizeof(pbuf), "PARACHUTE DEPLOYED  //  ALT %d M  //  WASD STEER", alt_m);
            float pscale = ((actual_w < 500.0f * W_U) ? 0.96f : 1.10f) * W_U;
            float ptw = MeasureUiTextWidth(pbuf, pscale);
            if (ptw + 30.0f * W_U > actual_w && ptw > 1.0f) {
                pscale *= std::max(0.65f, (actual_w - 30.0f * W_U) / ptw);
                ptw = MeasureUiTextWidth(pbuf, pscale);
            }
            const float pbw = clamp_val(ptw + 30.0f * W_U, std::min(actual_w, 260.0f * W_U), actual_w);
            const float pbh = std::floor(26.0f * W_U);
            const float pbx = safe_left + (max_avail - pbw) * 0.5f;
            const Vec4 em_accent = {0.20f, 1.00f, 0.56f, 0.96f};

            PushRect(pbx, next_top_y, pbw, pbh, {0.025f, 0.125f, 0.075f, 0.88f});
            PushRectOutline(pbx, next_top_y, pbw, pbh, 1.5f, em_accent);
            PushRect(pbx, next_top_y, 4.5f * W_U, pbh, em_accent);
            PushRect(pbx + pbw - 4.5f * W_U, next_top_y, 4.5f * W_U, pbh, em_accent);
            PushText(pbx + (pbw - ptw) * 0.5f,
                     next_top_y + (pbh - 8.0f * pscale) * 0.5f,
                     pscale, pbuf, {0.58f, 1.00f, 0.76f, 1.0f}, true);
            next_top_y += pbh + 6.0f * W_U;
        }

        // 2e. Sprint 29: Pulsing Cyan Top-Center Medic Revived Banner!
        if (hud.medic_revived_banner_timer > 0.01f) {
            const float fade = clamp_val(hud.medic_revived_banner_timer / 0.50f, 0.0f, 1.0f);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 8.5f);
            const char* mbuf = "MEDIC REVIVED YOU - BACK IN THE FIGHT!";
            float mscale = ((actual_w < 500.0f * W_U) ? 0.98f : 1.15f) * W_U;
            float mtw = MeasureUiTextWidth(mbuf, mscale);
            if (mtw + 34.0f * W_U > actual_w && mtw > 1.0f) {
                mscale *= std::max(0.65f, (actual_w - 34.0f * W_U) / mtw);
                mtw = MeasureUiTextWidth(mbuf, mscale);
            }
            const float mbw = clamp_val(mtw + 34.0f * W_U, std::min(actual_w, 260.0f * W_U), actual_w);
            const float mbh = std::floor(28.0f * W_U);
            const float mbx = safe_left + (max_avail - mbw) * 0.5f;
            const Vec4 cyan_accent = {0.20f, 0.92f + 0.08f * pulse, 1.00f, (0.85f + 0.15f * pulse) * fade};

            PushRect(mbx, next_top_y, mbw, mbh, {0.025f, 0.115f, 0.165f, 0.90f * fade});
            PushRectOutline(mbx, next_top_y, mbw, mbh, 1.8f, cyan_accent);
            PushRect(mbx, next_top_y, 5.0f * W_U, mbh, cyan_accent);
            PushRect(mbx + mbw - 5.0f * W_U, next_top_y, 5.0f * W_U, mbh, cyan_accent);
            PushText(mbx + (mbw - mtw) * 0.5f,
                     next_top_y + (mbh - 8.0f * mscale) * 0.5f,
                     mscale, mbuf, {0.68f, 0.98f, 1.00f, fade}, true);
            next_top_y += mbh + 6.0f * W_U;
        }
        // 2e-spot: Active TC [Q] Spot Confirmation / Cooldown Banner (stacked cleanly below War Bar & active top banners)
        if (hud.spot_banner_timer > 0.01f && hud.spot_banner_text[0] != '\0') {
            const float sa = clamp_val(hud.spot_banner_timer * 2.2f, 0.0f, 1.0f);
            const bool is_cd = (std::strstr(hud.spot_banner_text, "COOLDOWN") != nullptr);
            const Vec4 scol = is_cd ? Vec4{ 0.95f, 0.76f, 0.24f, sa } : Vec4{ 1.00f, 0.36f, 0.16f, sa };
            char sb[64];
            std::snprintf(sb, sizeof(sb), "[Q] %s", hud.spot_banner_text);
            const float ts = 0.96f * W_U;
            const float tw = MeasureUiTextWidth(sb, ts);
            const float sbh = std::floor(18.0f * W_U);
            const float sbw = std::min(actual_w, tw + 20.0f * W_U);
            const float sbx = safe_left + (max_avail - sbw) * 0.5f;
            PushRect(sbx, next_top_y, sbw, sbh, { 0.04f, 0.05f, 0.08f, 0.78f * sa });
            PushRectOutline(sbx, next_top_y, sbw, sbh, 1.2f, scol);
            PushText(sbx + (sbw - tw) * 0.5f, next_top_y + (sbh - 8.0f * ts) * 0.5f, ts, sb, scol, true);
            next_top_y += sbh + 6.0f * W_U;
        }
        top_hud_bottom_y = next_top_y;

        // 2f. Sprint 30: Cockpit & Vehicle Progressive Damage Caution / Critical Fire Alarm Banner
        if (hud.player_alive && hud.in_vehicle_idx >= 0 && hud.vehicle_damage_tier > 0u) {
            const bool in_aircraft =
                (hud.in_vehicle_kind == VehicleKind::StealthHeli ||
                 hud.in_vehicle_kind == VehicleKind::Heli ||
                 hud.in_vehicle_kind == VehicleKind::Jet ||
                 hud.in_vehicle_kind == VehicleKind::A10Warthog ||
                 hud.in_vehicle_kind == VehicleKind::BlackHawk);
            const bool is_critical = (hud.vehicle_damage_tier >= 2u);
            const float pulse = is_critical
                ? (0.5f + 0.5f * std::sin(frame.time_sec * 13.5f))
                : (0.5f + 0.5f * std::sin(frame.time_sec * 6.5f));
            const char* vmsg = is_critical
                ? (in_aircraft ? "[!] ENGINE FIRE - EJECT [E]" : "[!] CRITICAL FIRE - BAIL OUT [E]")
                : "[!] VEHICLE DAMAGED - SMOKE";

            float vscale = (is_critical ? 1.28f : 1.16f) * W_U;
            float vtw = MeasureUiTextWidth(vmsg, vscale);
            const float max_bw = std::max(260.0f * W_U, std::min(560.0f * W_U, max_avail));
            if (vtw + 40.0f * W_U > max_bw && vtw > 1.0f) {
                vscale *= std::max(0.68f, (max_bw - 40.0f * W_U) / vtw);
                vtw = MeasureUiTextWidth(vmsg, vscale);
            }
            const float vbw = clamp_val(vtw + (is_critical ? 44.0f : 36.0f) * W_U, std::min(max_bw, 260.0f * W_U), max_bw);
            const float vbh = std::floor((is_critical ? 34.0f : 28.0f) * W_U);
            const float vbx = (W - vbw) * 0.5f;
            const float min_flight_y = hud.flight.active ? (top_hud_bottom_y + 42.0f * W_U) : (118.0f * W_U);
            const float vby = std::max(std::max(118.0f * W_U, min_flight_y), top_hud_bottom_y + 8.0f * W_U);

            const float vhp_frac = clamp_val(hud.vehicle_hp_frac, 0.0f, 1.0f);
            if (is_critical) {
                const Vec4 glow_col = {1.00f, 0.14f, 0.08f, 0.20f + 0.24f * pulse};
                const Vec4 bg_col   = {0.26f + 0.18f * pulse, 0.020f, 0.022f, 0.90f + 0.08f * pulse};
                const Vec4 brd_col  = {1.00f, 0.16f + 0.22f * pulse, 0.10f, 0.76f + 0.24f * pulse};
                const Vec4 txt_col  = {1.00f, 0.88f + 0.12f * pulse, 0.82f, 1.00f};

                PushRect(vbx - 4.0f * W_U, vby - 4.0f * W_U, vbw + 8.0f * W_U, vbh + 8.0f * W_U, glow_col);
                PushRect(vbx, vby, vbw, vbh, bg_col);
                PushRectOutline(vbx, vby, vbw, vbh, 2.4f, brd_col);
                PushRect(vbx, vby, 6.0f * W_U, vbh, brd_col);
                PushRect(vbx + vbw - 6.0f * W_U, vby, 6.0f * W_U, vbh, brd_col);
                PushText(vbx + (vbw - vtw) * 0.5f, vby + (vbh - 8.0f * vscale) * 0.5f - 2.0f * W_U,
                         vscale, vmsg, txt_col, true);
                PushRect(vbx + 10.0f * W_U, vby + vbh - 5.5f * W_U, vbw - 20.0f * W_U, 3.0f * W_U, {0.14f, 0.02f, 0.02f, 0.92f});
                PushRect(vbx + 10.0f * W_U, vby + vbh - 5.5f * W_U, (vbw - 20.0f * W_U) * vhp_frac, 3.0f * W_U,
                         {1.00f, 0.18f + 0.24f * pulse, 0.10f, 0.70f + 0.30f * pulse});
            } else {
                const Vec4 bg_col  = {0.16f, 0.095f, 0.015f, 0.86f + 0.08f * pulse};
                const Vec4 brd_col = {1.00f, 0.72f + 0.16f * pulse, 0.14f, 0.72f + 0.28f * pulse};
                const Vec4 txt_col = {1.00f, 0.86f + 0.08f * pulse, 0.34f, 1.00f};

                PushRect(vbx, vby, vbw, vbh, bg_col);
                PushRectOutline(vbx, vby, vbw, vbh, 1.8f, brd_col);
                PushRect(vbx, vby, 5.0f * W_U, vbh, brd_col);
                PushRect(vbx + vbw - 5.0f * W_U, vby, 5.0f * W_U, vbh, brd_col);
                PushText(vbx + (vbw - vtw) * 0.5f, vby + (vbh - 8.0f * vscale) * 0.5f - 1.5f * W_U,
                         vscale, vmsg, txt_col, true);
                PushRect(vbx + 10.0f * W_U, vby + vbh - 4.5f * W_U, vbw - 20.0f * W_U, 2.5f * W_U, {0.12f, 0.08f, 0.02f, 0.90f});
                PushRect(vbx + 10.0f * W_U, vby + vbh - 4.5f * W_U, (vbw - 20.0f * W_U) * vhp_frac, 2.5f * W_U, brd_col);
            }
        }
    }

    // 3. Top-Left RTX 4090 / i9-14900KF 32T Performance & Controls Telemetry
    float top_left_bottom = top_box_y + std::floor(std::min(122.0f * U, H * 0.16f));
    {
        const float px = left_box_x;
        const float py = top_box_y;
        const float pw = left_box_w;
        const float ph = std::floor(std::min(122.0f * U, H * 0.16f));
        const float T_U = std::max(0.55f, std::min(pw / 400.0f, ph / 122.0f));
        PushRect(px, py, pw, ph, TcWithAlpha(kTcPanelBg, 0.82f));
        PushSprite(ctx, px + 2.0f, py + 2.0f, pw - 4.0f, ph - 4.0f,
                   TcUiSpriteId::HudBgContainer, {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f}, 0u);
        DrawTcScanlines(px, py, pw, ph, T_U);
        PushRectOutline(px, py, pw, ph, 1.0f, TcWithAlpha(kTcBorderCyan, 0.74f));
        PushRect(px, py, std::floor(3.0f * T_U), ph, kTcIceCyan);

        std::string map_short = st.map_name.empty() ? "WAKE ISLAND" : st.map_name;
        if (map_short.size() > 18) map_short.resize(18);
        char line0[128];
        std::snprintf(line0, sizeof(line0), TURNCOAT_PRODUCT_NAME_UPPER " // %s", map_short.c_str());
        PushText(px + 9.0f * T_U, py + 8.0f * T_U, 1.06f * T_U, FitHudText(line0, pw - 18.0f * T_U, 1.06f * T_U), kTcIceCyanBright);

        char line1[128];
        std::snprintf(line1, sizeof(line1), "GPU: %.0f FPS (%.1fms) | i9 %uT: %.2fms",
                      st.fps, st.frame_ms, st.active_threads, st.sim_ms);
        PushText(px + 9.0f * T_U, py + 30.0f * T_U, 0.98f * T_U, FitHudText(line1, pw - 18.0f * T_U, 0.98f * T_U), {0.95f, 0.97f, 0.99f, 1.0f});

        char line2[128];
        std::snprintf(line2, sizeof(line2), "SOLDIERS: %u | TRACERS: %u | FX: %u",
                      static_cast<uint32_t>(frame.soldiers.size()),
                      static_cast<uint32_t>(frame.tracers.size()),
                      static_cast<uint32_t>(frame.fx.active ? frame.fx.quads.size() : frame.particles.size() + frame.fx.quads.size()));
        PushText(px + 9.0f * T_U, py + 51.0f * T_U, 0.98f * T_U, FitHudText(line2, pw - 18.0f * T_U, 0.98f * T_U), kTcAmberBright);

        char line3[128];
        if (hud.is_multiplayer) {
            std::snprintf(line3, sizeof(line3), "MP PING: %.0fms | KIT: %s | %s",
                          hud.ping_ms, KitName(hud.kit), hud.free_cam ? "FREECAM" : "COMBAT");
        } else {
            std::snprintf(line3, sizeof(line3), "PATH: %.2fms | CMBT: %.2fms | %s",
                          st.path_ms, st.combat_ms, hud.free_cam ? "FREECAM" : KitName(hud.kit));
        }
        PushText(px + 9.0f * T_U, py + 72.0f * T_U, 0.94f * T_U, FitHudText(line3, pw - 18.0f * T_U, 0.94f * T_U), {0.72f, 0.86f, 0.95f, 0.96f});

        const float hint_s = 0.86f * T_U;
        const char* hint_str = "{E}:Veh {T}:Cmd {B}:Art {U}:UAV";
        PushText(px + 9.0f * T_U, py + 95.0f * T_U, hint_s, hint_str, {0.65f, 0.76f, 0.86f, 0.92f});
        const float f7_x = px + 9.0f * T_U + MeasureUiTextWidth(hint_str, hint_s) + 8.0f * T_U;
        const Vec4 f7_col = hud.ai_inspector.show_ai_inspector
            ? kTcIceCyanBright
            : Vec4{0.54f, 0.80f, 0.90f, 0.92f};
        char wx_buf[48];
        std::snprintf(wx_buf, sizeof(wx_buf), "F6: %s", frame.fx.active && !frame.weather_chosen ? "AS ON THE MAP" : WeatherPresetName(frame.weather));
        Vec4 wx_col = {0.98f, 0.92f, 0.52f, 0.98f};
        if (frame.weather == WeatherPreset::GoldenSunset) {
            wx_col = {1.00f, 0.68f, 0.30f, 0.98f};
        } else if (frame.weather == WeatherPreset::OvercastStorm) {
            wx_col = {0.68f, 0.84f, 0.96f, 0.98f};
        } else if (frame.weather == WeatherPreset::NightNvgOps) {
            wx_col = {0.36f, 1.00f, 0.60f, 0.98f};
        }
        const float wx_w = MeasureUiTextWidth(wx_buf, hint_s);
        const float wx_x = px + pw - wx_w - 8.0f * T_U;
        if (f7_x + MeasureUiTextWidth("F7:AI", hint_s) + 4.0f * T_U < wx_x) {
            PushText(f7_x, py + 95.0f * T_U, hint_s, "F7:AI", f7_col);
        }
        PushText(wx_x, py + 95.0f * T_U, hint_s, wx_buf, wx_col);

        top_left_bottom = py + ph;
        if (frame.destroyed_buildings_count > 0) {
            const float dy = py + ph + 6.0f * T_U;
            const float dh = std::floor(20.0f * T_U);
            PushRect(px, dy, pw, dh, {0.13f, 0.055f, 0.025f, 0.84f});
            PushRectOutline(px, dy, pw, dh, 1.0f, {1.00f, 0.52f, 0.18f, 0.88f});
            PushRect(px, dy, 4.0f * T_U, dh, {1.00f, 0.44f, 0.12f, 0.98f});
            char dbuf[96];
            std::snprintf(dbuf, sizeof(dbuf), "DESTRUCTION // STRUCTURES COLLAPSED: %u", frame.destroyed_buildings_count);
            PushText(px + 10.0f * T_U, dy + (dh - 8.0f * 0.96f * T_U) * 0.5f, 0.96f * T_U, dbuf, {1.00f, 0.78f, 0.42f, 1.0f}, true);
            top_left_bottom = dy + dh;
        }

        if (hud.ai_inspector.show_ai_inspector) {
            const float ai_x = px;
            const float ai_y = top_left_bottom + 8.0f * T_U;
            const float ai_w = pw;
            const float ai_h = std::floor(std::min(156.0f * T_U, H * 0.24f));
            RenderAiInspectorPanel(ai_x, ai_y, ai_w, ai_h, hud.ai_inspector);
            top_left_bottom = ai_y + ai_h;
        }
    }

    // 4. Top-Right Sprint 27 Zoomed-In TC Tactical Radar Overlays
    if (hud.show_minimap) {
        auto world_to_radar_norm = [&](float wx, float wz) -> Vec2 {
            return {
                (wx - win_x0) / win_w,
                (win_z1 - wz) / win_h
            };
        };
        auto world_to_radar = [&](float wx, float wz) -> Vec2 {
            const Vec2 uv = world_to_radar_norm(wx, wz);
            return {mm_x + uv.x * mm_size, mm_y + uv.y * mm_size};
        };
        auto clamp_radar_pt = [&](Vec2 p) -> Vec2 {
            return {
                clamp_val(p.x, mm_x + 2.0f, mm_x + mm_size - 2.0f),
                clamp_val(p.y, mm_y + 2.0f, mm_y + mm_size - 2.0f)
            };
        };

        // TC Turncoat blue tactical radar wash & subtle scanlines
        PushRect(mm_x, mm_y, mm_size, mm_size, {0.02f, 0.09f, 0.16f, 0.22f});
        DrawTcScanlines(mm_x, mm_y, mm_size, mm_size, R_U);

        // Sprint 22+27: Live 32x32 Danger Heatmap projected through the EXACT same zoomed radar transform!
        if (hud.ai_inspector.show_ai_inspector) {
            constexpr int kHeatDim = 32;
            const float cell_wx = map_span_x / static_cast<float>(kHeatDim);
            const float cell_wz = map_span_z / static_cast<float>(kHeatDim);
            for (int row = 0; row < kHeatDim; ++row) {
                const float wz_top = map_bounds.max_z - static_cast<float>(row) * cell_wz;
                const float wz_bot = map_bounds.max_z - static_cast<float>(row + 1) * cell_wz;
                const float ry0_raw = mm_y + ((win_z1 - wz_top) / win_h) * mm_size;
                const float ry1_raw = mm_y + ((win_z1 - wz_bot) / win_h) * mm_size;
                const float y0 = clamp_val(ry0_raw, mm_y, mm_y + mm_size);
                const float y1 = clamp_val(ry1_raw, mm_y, mm_y + mm_size);
                const float ch = y1 - y0;
                if (ch <= 0.25f) continue;

                for (int col = 0; col < kHeatDim; ++col) {
                    const uint8_t val = hud.ai_inspector.heatmap_danger[row * kHeatDim + col];
                    if (val < 18u) continue;

                    const float wx_l = map_bounds.min_x + static_cast<float>(col) * cell_wx;
                    const float wx_r = map_bounds.min_x + static_cast<float>(col + 1) * cell_wx;
                    const float x0 = clamp_val(mm_x + ((wx_l - win_x0) / win_w) * mm_size, mm_x, mm_x + mm_size);
                    const float x1 = clamp_val(mm_x + ((wx_r - win_x0) / win_w) * mm_size, mm_x, mm_x + mm_size);
                    const float cw = x1 - x0;
                    if (cw <= 0.25f) continue;

                    const float t = clamp_val(static_cast<float>(val) / 255.0f, 0.0f, 1.0f);
                    Vec4 hcol;
                    if (t < 0.45f) {
                        const float u = clamp_val((t - (18.0f / 255.0f)) / (0.45f - (18.0f / 255.0f)), 0.0f, 1.0f);
                        hcol = {
                            1.00f,
                            lerp(0.72f, 0.36f, u),
                            lerp(0.12f, 0.06f, u),
                            lerp(0.22f, 0.38f, u)
                        };
                    } else if (t < 0.78f) {
                        const float u = (t - 0.45f) / (0.78f - 0.45f);
                        hcol = {
                            1.00f,
                            lerp(0.36f, 0.14f, u),
                            lerp(0.06f, 0.07f, u),
                            lerp(0.38f, 0.52f, u)
                        };
                    } else {
                        const float u = (t - 0.78f) / (1.0f - 0.78f);
                        hcol = {
                            1.00f,
                            lerp(0.14f, 0.08f, u),
                            lerp(0.07f, 0.08f, u),
                            lerp(0.52f, 0.68f, u)
                        };
                    }
                    PushRect(x0, y0, cw, ch, hcol);
                }
            }
        }

        // Sleek TC-style Tactical Circular Range Rings (50% & 95% radius), subtle cross-axes & N/E/S/W edge ticks
        {
            const float rcx = mm_x + mm_size * 0.5f;
            const float rcy = mm_y + mm_size * 0.5f;
            const float r_rad = mm_size * 0.5f;
            const Vec4 axis_col{0.24f, 0.84f, 1.00f, 0.16f};
            PushLine(mm_x + 4.0f * R_U, rcy, mm_x + mm_size - 4.0f * R_U, rcy, 1.0f, axis_col);
            PushLine(rcx, mm_y + 4.0f * R_U, rcx, mm_y + mm_size - 4.0f * R_U, 1.0f, axis_col);
            PushCircleOutline(rcx, rcy, r_rad * 0.50f, 1.15f, 40, {0.26f, 0.88f, 1.00f, 0.30f});
            PushCircleOutline(rcx, rcy, r_rad * 0.95f, 1.45f, 48, {0.30f, 0.92f, 1.00f, 0.50f});

            // Crisp N / E / S / W cardinal edge ticks & labels
            const Vec4 tick_col{0.42f, 0.92f, 1.00f, 0.76f};
            const float tk_l = std::floor(6.0f * R_U);
            PushRect(rcx - 0.75f, mm_y, 1.5f, tk_l, TcWithAlpha(kTcAmberBright, 0.94f));
            PushRect(rcx - 0.75f, mm_y + mm_size - tk_l, 1.5f, tk_l, tick_col);
            PushRect(mm_x, rcy - 0.75f, tk_l, 1.5f, tick_col);
            PushRect(mm_x + mm_size - tk_l, rcy - 0.75f, tk_l, 1.5f, tick_col);

            const Vec4 card_col = TcWithAlpha(kTcIceCyanBright, 0.86f);
            const float ns = 1.06f * R_U;
            const float nw = MeasureUiTextWidth("N", ns);
            const float nbw = std::max(20.0f * R_U, nw + 10.0f * R_U);
            const float nbh = 16.0f * R_U;
            PushRect(rcx - nbw * 0.5f, mm_y + 2.0f * R_U, nbw, nbh, {0.03f, 0.06f, 0.10f, 0.78f});
            PushText(rcx - nw * 0.5f, mm_y + 2.0f * R_U + (nbh - 8.0f * ns) * 0.5f, ns, "N", kTcAmberBright, true);
            const float cs = 0.94f * R_U;
            if (!hud.ai_inspector.show_ai_inspector) {
                const float sw = MeasureUiTextWidth("S", cs);
                PushText(rcx - sw * 0.5f, mm_y + mm_size - 16.0f * R_U, cs, "S", card_col, true);
            }
            const float ew = MeasureUiTextWidth("E", cs);
            PushText(mm_x + mm_size - ew - 7.0f * R_U, rcy - 4.0f * cs, cs, "E", card_col, true);
            PushText(mm_x + 7.0f * R_U, rcy - 4.0f * cs, cs, "W", card_col, true);
        }

        // Outer TC Tactical Frame + Glowing Cyan Corner Brackets
        PushRectOutline(mm_x - 2.0f, mm_y - 2.0f, mm_size + 4.0f, mm_size + 4.0f, 2.0f, TcWithAlpha(kTcBorderCyan, 0.90f));
        DrawTcCornerBrackets(mm_x - 2.0f, mm_y - 2.0f, mm_size + 4.0f, mm_size + 4.0f,
                              std::floor(14.0f * R_U), std::max(2.0f, 2.5f * R_U), kTcIceCyanBright);

        // Plot Live Soldier Dots with Sprint 59 Authentic TC IFF & Spotting Dynamics!
        const Vec4 fri_dot   = kTcFriendlyBlue;
        const Vec4 squad_dot = TcSquadTint(kTcSquadGreen);
        const Vec4 spot_dot  = TcEnemyTint(kTcEnemyRedOrange);
        const Vec4 fire_dot  = TcEnemyTint({ 1.00f, 0.36f, 0.18f, 0.92f });
        const Vec4 debug_en  = { 0.85f, 0.26f, 0.22f, 0.72f };
        const float dot_sz = ((radar_mode == 0u)
            ? 3.8f
            : ((radar_mode == 1u) ? 2.9f : ((frame.soldiers.size() > 6000) ? 1.85f : 2.35f))) * R_U;
        const bool uav_on = hud.commander.uav_active;
        const uint32_t player_team_u = (hud.player_team == 2) ? 2u : 1u;
        const uint32_t enemy_team = (player_team_u == 2u) ? 1u : 2u;
        const float uav_cx = hud.commander.uav_center.x;
        const float uav_cz = hud.commander.uav_center.z;
        const float uav_r2 = hud.commander.uav_radius * hud.commander.uav_radius;
        const bool has_iff = (frame.soldier_iff_flags.size() == frame.soldiers.size());
        const bool show_all_enemies = hud.free_cam || hud.ai_inspector.show_ai_inspector;

        for (size_t si = 0; si < frame.soldiers.size(); ++si) {
            const auto& s = frame.soldiers[si];
            if ((s.team_and_flags & 64u) != 0u) continue;
            const Vec2 uv = world_to_radar_norm(s.pos.x, s.pos.z);
            if (uv.x < 0.012f || uv.x > 0.988f || uv.y < 0.012f || uv.y > 0.988f) continue;
            const uint32_t team = s.team_and_flags & 3u;
            const float px = mm_x + uv.x * mm_size;
            const float py = mm_y + uv.y * mm_size;
            const uint8_t iff_b = has_iff ? frame.soldier_iff_flags[si] : 0u;

            if (team == enemy_team) {
                bool in_uav = false;
                if (uav_on) {
                    const float dx = s.pos.x - uav_cx;
                    const float dz = s.pos.z - uav_cz;
                    in_uav = (dx * dx + dz * dz <= uav_r2);
                }
                const bool is_spotted = ((iff_b & 0x02u) != 0u) || in_uav;
                const bool is_firing  = ((iff_b & 0x04u) != 0u);
                if (!is_spotted && !is_firing) {
                    if (show_all_enemies) {
                        PushRect(px - dot_sz * 0.5f, py - dot_sz * 0.5f, dot_sz, dot_sz, debug_en);
                    }
                    continue;
                }
                if (is_spotted) {
                    // Authentic TC Red-Orange Directional Enemy Triangle rotated to enemy facing yaw!
                    const float tr = ((radar_mode == 0u) ? 4.8f : ((radar_mode == 1u) ? 3.8f : 3.0f)) * R_U;
                    const Vec2 fwd{ std::sin(s.yaw), -std::cos(s.yaw) };
                    const Vec2 rgt{ -fwd.y, fwd.x };
                    const float br = tr + 1.1f;
                    PushTri(px + fwd.x * br, py + fwd.y * br,
                            px - fwd.x * (br * 0.68f) + rgt.x * (br * 0.78f), py - fwd.y * (br * 0.68f) + rgt.y * (br * 0.78f),
                            px - fwd.x * (br * 0.68f) - rgt.x * (br * 0.78f), py - fwd.y * (br * 0.68f) - rgt.y * (br * 0.78f),
                            { 0.03f, 0.01f, 0.01f, 0.90f });
                    PushTri(px + fwd.x * tr, py + fwd.y * tr,
                            px - fwd.x * (tr * 0.65f) + rgt.x * (tr * 0.72f), py - fwd.y * (tr * 0.65f) + rgt.y * (tr * 0.72f),
                            px - fwd.x * (tr * 0.65f) - rgt.x * (tr * 0.72f), py - fwd.y * (tr * 0.65f) - rgt.y * (tr * 0.72f),
                            spot_dot);
                    if ((iff_b & 0x08u) != 0u && radar_mode == 0u) {
                        PushCircleOutline(px, py, tr + 2.8f, 1.1f, 12, { 1.00f, 0.42f, 0.16f, 0.75f });
                    }
                } else {
                    // Unsuppressed firing 2D blip
                    const float fs = dot_sz * 1.15f;
                    PushRect(px - fs * 0.5f, py - fs * 0.5f, fs, fs, fire_dot);
                }
                continue;
            }

            const bool is_sq = ((iff_b & 0x01u) != 0u);
            const float fsz = is_sq ? (dot_sz + 0.9f) : dot_sz;
            if (radar_mode == 0u || is_sq) {
                const float bs = fsz + 1.4f;
                PushRect(px - bs * 0.5f, py - bs * 0.5f, bs, bs, {0.02f, 0.03f, 0.05f, 0.78f});
            }
            PushRect(px - fsz * 0.5f, py - fsz * 0.5f, fsz, fsz, is_sq ? squad_dot : fri_dot);
        }

        // Plot Vehicles projected & clipped cleanly to zoomed radar rect (TC Blue=Friendly, Red-Orange=Spotted Enemy, Silver=Empty!)
        const float veh_sz = ((radar_mode == 0u) ? 7.6f : ((radar_mode == 1u) ? 6.8f : 6.0f)) * R_U;
        const float veh_h = veh_sz * 0.5f;
        for (const auto& v : frame.vehicles) {
            const Vec2 uv = world_to_radar_norm(v.pos.x, v.pos.z);
            if (uv.x < 0.015f || uv.x > 0.985f || uv.y < 0.015f || uv.y > 0.985f) continue;
            const bool is_enemy_v = (!v.is_wreck && v.team != 0 && v.team != static_cast<int32_t>(player_team_u));
            if (is_enemy_v && !v.spotted_for_player && !show_all_enemies) continue; // Unspotted enemy vehicles stay hidden on radar!
            const Vec2 p = {mm_x + uv.x * mm_size, mm_y + uv.y * mm_size};
            const Vec4 vcol = v.is_wreck
                ? Vec4{0.26f, 0.24f, 0.23f, 0.78f}
                : (is_enemy_v
                    ? TcEnemyTint({1.00f, 0.24f, 0.12f, 1.00f})
                    : ((v.kind == VehicleKind::StealthHeli || v.kind == VehicleKind::A10Warthog)
                        ? Vec4{1.0f, 0.92f, 0.20f, 1.0f}
                        : (v.team == static_cast<int32_t>(player_team_u)
                            ? Vec4{0.22f, 0.78f, 1.00f, 0.98f}
                            : Vec4{0.84f, 0.88f, 0.92f, 0.90f})));
            PushRect(p.x - veh_h, p.y - veh_h, veh_sz, veh_sz, vcol);
            PushRectOutline(p.x - veh_h, p.y - veh_h, veh_sz, veh_sz, 1.1f, {0.04f, 0.05f, 0.06f, 1.0f});
        }

        // Plot Control Points OR Rush M-COM stations onto Tactical Radar
        if (hud.rush_active && hud.rush_mcom_count > 0u) {
            const float m_rad = ((radar_mode == 0u) ? 7.5f : ((radar_mode == 1u) ? 6.5f : 5.5f)) * R_U;
            const uint32_t mcnt = std::min<uint32_t>(hud.rush_mcom_count, 8u);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 9.0f);
            for (uint32_t mi = 0; mi < mcnt; ++mi) {
                const auto& mcom = hud.rush_mcoms[mi];
                if (mcom.sector != hud.rush_sector && mcom.state != 1u) continue;
                const bool m_armed = (mcom.state == 1u);
                const bool m_destr = (mcom.state == 2u);
                const Vec2 uv = world_to_radar_norm(mcom.pos.x, mcom.pos.z);
                const Vec2 p = (uv.x >= 0.015f && uv.x <= 0.985f && uv.y >= 0.015f && uv.y <= 0.985f)
                    ? Vec2{mm_x + uv.x * mm_size, mm_y + uv.y * mm_size}
                    : clamp_radar_pt({mm_x + uv.x * mm_size, mm_y + uv.y * mm_size});
                const Vec4 mcol = m_destr
                    ? Vec4{0.34f, 0.38f, 0.42f, 0.72f}
                    : (m_armed
                        ? Vec4{1.00f, 0.24f + 0.20f * pulse, 0.14f, 0.90f + 0.10f * pulse}
                        : TcWithAlpha(kTcAmber, 0.96f));
                PushTri(p.x, p.y - m_rad, p.x + m_rad, p.y, p.x, p.y + m_rad, mcol);
                PushTri(p.x, p.y - m_rad, p.x, p.y + m_rad, p.x - m_rad, p.y, mcol);
                PushLine(p.x, p.y - m_rad, p.x + m_rad, p.y, 1.2f, {1.0f, 1.0f, 1.0f, 0.92f});
                PushLine(p.x + m_rad, p.y, p.x, p.y + m_rad, 1.2f, {1.0f, 1.0f, 1.0f, 0.92f});
                PushLine(p.x, p.y + m_rad, p.x - m_rad, p.y, 1.2f, {1.0f, 1.0f, 1.0f, 0.92f});
                PushLine(p.x - m_rad, p.y, p.x, p.y - m_rad, 1.2f, {1.0f, 1.0f, 1.0f, 0.92f});
                if (m_armed && !m_destr) {
                    PushCircleOutline(p.x, p.y, m_rad * (1.25f + 0.45f * pulse), 1.4f, 16, {1.0f, 0.32f, 0.18f, 0.90f});
                }
                if (radar_mode != 2u) {
                    const char def_fl[2] = {static_cast<char>('A' + (mi % 26)), '\0'};
                    const char* fl = (mcom.label[0] != '\0') ? mcom.label : def_fl;
                    const float ls = 0.82f * R_U;
                    const float lw = MeasureUiTextWidth(fl, ls);
                    PushText(p.x - lw * 0.5f, p.y - 4.0f * ls, ls, fl, {0.02f, 0.04f, 0.06f, 1.0f}, false);
                }
            }
        } else {
            const float cp_sz = ((radar_mode == 0u) ? 12.5f : ((radar_mode == 1u) ? 11.0f : 9.5f)) * R_U;
            const float cp_h = cp_sz * 0.5f;
            for (size_t ci = 0; ci < frame.control_points.size(); ++ci) {
                const auto& cp = frame.control_points[ci];
                const Vec2 uv = world_to_radar_norm(cp.pos.x, cp.pos.z);
                char badge[4] = {};
                bool is_hq = false;
                FormatCpBadgeText(frame.control_points, ci, badge, is_hq);
                const Vec4 tcol = TeamColor(cp.owner_team, 1.0f);
                if (uv.x >= 0.015f && uv.x <= 0.985f && uv.y >= 0.015f && uv.y <= 0.985f) {
                    const Vec2 p = {mm_x + uv.x * mm_size, mm_y + uv.y * mm_size};
                    if (is_hq) {
                        const float r = cp_sz * 0.56f;
                        const Vec4 bg_col{0.03f, 0.05f, 0.08f, 0.94f};
                        constexpr int kSegs = 12;
                        for (int s = 0; s < kSegs; ++s) {
                            const float a0 = static_cast<float>(s) * (kTwoPi / static_cast<float>(kSegs));
                            const float a1 = static_cast<float>(s + 1) * (kTwoPi / static_cast<float>(kSegs));
                            PushTri(p.x, p.y,
                                    p.x + std::cos(a0) * r, p.y + std::sin(a0) * r,
                                    p.x + std::cos(a1) * r, p.y + std::sin(a1) * r, bg_col);
                        }
                        PushCircleOutline(p.x, p.y, r, 1.5f, kSegs, tcol);
                        if (radar_mode != 2u) {
                            const float ls = 0.72f * R_U;
                            const float lw = MeasureUiTextWidth(badge, ls);
                            PushText(p.x - lw * 0.5f, p.y - 4.0f * ls, ls, badge, tcol, true);
                        }
                    } else {
                        PushRect(p.x - cp_h - 1.0f, p.y - cp_h - 1.0f, cp_sz + 2.0f, cp_sz + 2.0f, {0.02f, 0.03f, 0.05f, 0.85f});
                        PushRect(p.x - cp_h, p.y - cp_h, cp_sz, cp_sz, tcol);
                        PushRectOutline(p.x - cp_h, p.y - cp_h, cp_sz, cp_sz, 1.35f, {1, 1, 1, 0.96f});
                        if (radar_mode != 2u) {
                            const float ls = 0.88f * R_U;
                            const float lw = MeasureUiTextWidth(badge, ls);
                            PushText(p.x - lw * 0.5f, p.y - 4.0f * ls, ls, badge, {0.02f, 0.04f, 0.06f, 1.0f}, false);
                        }
                    }
                } else {
                    const Vec2 ep = clamp_radar_pt({mm_x + uv.x * mm_size, mm_y + uv.y * mm_size});
                    const float e_sz = std::floor(6.0f * R_U);
                    if (is_hq) {
                        PushCircleOutline(ep.x, ep.y, e_sz * 0.60f, 1.4f, 10, TeamColor(cp.owner_team, 0.88f));
                    } else {
                        PushRect(ep.x - e_sz * 0.5f, ep.y - e_sz * 0.5f, e_sz, e_sz, TeamColor(cp.owner_team, 0.82f));
                        PushRectOutline(ep.x - e_sz * 0.5f, ep.y - e_sz * 0.5f, e_sz, e_sz, 1.0f, {1.0f, 1.0f, 1.0f, 0.78f});
                    }
                }
            }
        }

        // Commander Artillery Target Ring, UAV Sweep Circle & Squad Order Waypoint (exact zoomed projection!)
        if (radar_mode == 2u) {
            PushTacticalMapCommanderOverlays(mm_x, mm_y, mm_size, mm_size, frame, false);
        } else {
            const auto& cmd = hud.commander;
            const auto& ord = hud.squad_order;
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 7.5f);
            if (cmd.uav_active) {
                const Vec2 uc = world_to_radar(cmd.uav_center.x, cmd.uav_center.z);
                const float r_map = (std::max(25.0f, cmd.uav_radius) / win_w) * mm_size;
                constexpr int kSegs = 28;
                const Vec4 ring_col{0.20f, 1.00f, 0.56f, 0.86f};
                for (int si = 0; si < kSegs; ++si) {
                    const float a0 = static_cast<float>(si) * (kTwoPi / static_cast<float>(kSegs));
                    const float a1 = static_cast<float>(si + 1) * (kTwoPi / static_cast<float>(kSegs));
                    const Vec2 p0 = clamp_radar_pt({uc.x + std::cos(a0) * r_map, uc.y + std::sin(a0) * r_map});
                    const Vec2 p1 = clamp_radar_pt({uc.x + std::cos(a1) * r_map, uc.y + std::sin(a1) * r_map});
                    PushLine(p0.x, p0.y, p1.x, p1.y, 1.7f, ring_col);
                }
            }
            if (cmd.arty_active) {
                const Vec2 ac = clamp_radar_pt(world_to_radar(cmd.arty_target.x, cmd.arty_target.z));
                const float r_out = (13.0f + pulse * 4.0f) * R_U;
                const Vec4 red_b{1.0f, 0.20f, 0.14f, 0.96f};
                constexpr int kArtyS = 20;
                for (int si = 0; si < kArtyS; ++si) {
                    const float a0 = static_cast<float>(si) * (kTwoPi / static_cast<float>(kArtyS));
                    const float a1 = static_cast<float>(si + 1) * (kTwoPi / static_cast<float>(kArtyS));
                    const Vec2 p0 = clamp_radar_pt({ac.x + std::cos(a0) * r_out, ac.y + std::sin(a0) * r_out});
                    const Vec2 p1 = clamp_radar_pt({ac.x + std::cos(a1) * r_out, ac.y + std::sin(a1) * r_out});
                    PushLine(p0.x, p0.y, p1.x, p1.y, 2.0f, red_b);
                }
            }
            if (ord.type != SquadOrderType::None) {
                const Vec2 sp = clamp_radar_pt(world_to_radar(ord.target_pos.x, ord.target_pos.z));
                Vec4 ocol = {1.0f, 0.82f, 0.18f, 1.0f};
                if (ord.type == SquadOrderType::DefendFlag) ocol = {0.26f, 0.88f, 1.0f, 1.0f};
                else if (ord.type == SquadOrderType::FollowMe) ocol = {0.28f, 0.98f, 0.52f, 1.0f};
                const float dr = 6.0f * R_U;
                PushTri(sp.x, sp.y - dr, sp.x + dr, sp.y, sp.x, sp.y + dr, ocol);
                PushTri(sp.x, sp.y - dr, sp.x, sp.y + dr, sp.x - dr, sp.y, ocol);
            }
        }

        // Plot Player Position, Directional TC FOV Cone & Bold Player Arrow
        {
            const float pyaw = hud.free_cam ? std::atan2(frame.camera_fwd.x, frame.camera_fwd.z) : hud.yaw;
            const Vec2 pp = clamp_radar_pt(world_to_radar(radar_ppos.x, radar_ppos.z));
            const float cone_len = clamp_val(mm_size * 0.17f, 30.0f * R_U, 56.0f * R_U);
            const float fov_half = 0.54f;
            auto dir_mm = [&](float a) -> Vec2 {
                return {std::sin(a), -std::cos(a)};
            };
            const Vec2 dL = dir_mm(pyaw - fov_half);
            const Vec2 dR = dir_mm(pyaw + fov_half);
            const Vec2 dF = dir_mm(pyaw);
            const Vec2 pL = clamp_radar_pt({pp.x + dL.x * cone_len, pp.y + dL.y * cone_len});
            const Vec2 pR = clamp_radar_pt({pp.x + dR.x * cone_len, pp.y + dR.y * cone_len});

            PushTri(pp.x, pp.y, pL.x, pL.y, pR.x, pR.y, {0.42f, 0.92f, 1.00f, 0.24f});
            PushLine(pp.x, pp.y, pL.x, pL.y, 1.1f, {0.55f, 0.96f, 1.00f, 0.52f});
            PushLine(pp.x, pp.y, pR.x, pR.y, 1.1f, {0.55f, 0.96f, 1.00f, 0.52f});

            const Vec2 side = {-dF.y, dF.x};
            PushTri(pp.x + dF.x * (10.5f * R_U), pp.y + dF.y * (10.5f * R_U),
                    pp.x - dF.x * (6.0f * R_U) + side.x * (6.5f * R_U), pp.y - dF.y * (6.0f * R_U) + side.y * (6.5f * R_U),
                    pp.x - dF.x * (6.0f * R_U) - side.x * (6.5f * R_U), pp.y - dF.y * (6.0f * R_U) - side.y * (6.5f * R_U),
                    {0.02f, 0.04f, 0.06f, 0.92f});
            PushTri(pp.x + dF.x * (8.5f * R_U), pp.y + dF.y * (8.5f * R_U),
                    pp.x - dF.x * (4.8f * R_U) + side.x * (5.0f * R_U), pp.y - dF.y * (4.8f * R_U) + side.y * (5.0f * R_U),
                    pp.x - dF.x * (4.8f * R_U) - side.x * (5.0f * R_U), pp.y - dF.y * (4.8f * R_U) - side.y * (5.0f * R_U),
                    {0.32f, 1.00f, 0.54f, 1.0f});
        }

        // Sprint 22: Crisp bottom-inside Minimap Danger Heatmap legend strip (ZERO overlap with RADAR badge!)
        if (hud.ai_inspector.show_ai_inspector) {
            const float lg_h = std::floor(13.0f * R_U);
            const float lg_y = mm_y + mm_size - lg_h;
            PushRect(mm_x, lg_y, mm_size, lg_h, {0.025f, 0.045f, 0.075f, 0.84f});
            PushRect(mm_x, lg_y, mm_size, 1.0f, {0.18f, 0.78f, 0.96f, 0.65f});
            PushRect(mm_x + 5.0f * R_U,  lg_y + 3.5f * R_U, 5.0f * R_U, 6.0f * R_U, {1.00f, 0.72f, 0.12f, 0.92f});
            PushRect(mm_x + 11.0f * R_U, lg_y + 3.5f * R_U, 5.0f * R_U, 6.0f * R_U, {1.00f, 0.36f, 0.06f, 0.95f});
            PushRect(mm_x + 17.0f * R_U, lg_y + 3.5f * R_U, 5.0f * R_U, 6.0f * R_U, {1.00f, 0.08f, 0.08f, 0.98f});
            PushText(mm_x + 26.0f * R_U, lg_y + 3.5f * R_U, 0.76f * R_U, "HEATMAP: DANGER [F7]", {1.00f, 0.84f, 0.42f, 0.98f}, true);
        }

        // Sprint 27 Radar Footer Badge: "RADAR: 220M [M]  //  XXXX LIVE" (keeps qh <= 49.0f across 1080p..4K so box_kit_cmd qh > 50.0f never matches it!)
        const float foot_y = mm_y + mm_size + std::floor(3.0f * R_U);
        const float foot_h = std::min(49.0f, std::floor(24.0f * R_U));
        PushRect(mm_x, foot_y, mm_size, foot_h, TcWithAlpha(kTcPanelBg, 0.88f));
        PushRectOutline(mm_x, foot_y, mm_size, foot_h, 1.0f, TcWithAlpha(kTcBorderCyan, 0.76f));
        const char* zoom_lbl = (radar_mode == 0u) ? "220M" : ((radar_mode == 1u) ? "420M" : "FULL");
        char mm_lbl[96];
        std::snprintf(mm_lbl, sizeof(mm_lbl), "RADAR: %s [M]  //  %u LIVE", zoom_lbl, st.team1_alive + st.team2_alive);
        const float raw_lbl_w = MeasureUiTextWidth(mm_lbl, 1.0f);
        const float lbl_scale = clamp_val((mm_size - 16.0f * R_U) / std::max(1.0f, raw_lbl_w), 0.72f * R_U, 1.02f * R_U);
        PushText(mm_x + 8.0f * R_U, foot_y + (foot_h - 8.0f * lbl_scale) * 0.5f,
                 lbl_scale, mm_lbl, kTcIceCyanBright, true);
    }

    const float bl_pw = std::floor(std::min(410.0f * U, W * 0.36f));
    const float bl_ph = std::floor(std::min(144.0f * U, H * 0.20f));
    const float bl_px = std::floor(16.0f * U);
    const float bl_py = std::floor(H - bl_ph - 16.0f * U);
    const float BL_U = std::max(0.55f, std::min(bl_pw / 410.0f, bl_ph / 144.0f));

    // 5. Center Crosshair, Sniper Scope, StealthHeli Aviation HUD & Dynamic Hitmarker
    {
        float cx = W * 0.5f;
        float cy = H * 0.5f;
        if (frame.outside.on) { // from over the shoulder shots do not go to the middle of the picture
            const Vec4 at = frame.camera_view_proj.transform_vec4({ frame.outside.aim.x, frame.outside.aim.y, frame.outside.aim.z, 1.0f });
            if (at.w > 0.05f) {
                cx = (at.x / at.w * 0.5f + 0.5f) * W;
                cy = (0.5f - at.y / at.w * 0.5f) * H;
            }
        }
        const bool in_stealth_heli = (hud.in_vehicle_idx >= 0 && hud.in_vehicle_kind == VehicleKind::StealthHeli);

        if (sniper_scope || binoculars) {
            // Scope or binocular view already rendered in Pass 0; skip standard center crosshair!
        } else if (hud.tv_missile_active) {
            RenderTvMissileHud(W, H, top_hud_bottom_y, frame, U);
        } else if (hud.in_vehicle_idx >= 0 && hud.vehicle_seat == 1) {
            RenderGunnerTadsHud(W, H, top_hud_bottom_y, frame, U);
        } else if (hud.flight.active) {
            RenderFlightHud(W, H, top_hud_bottom_y, bl_py, frame, U);
        } else if (in_stealth_heli) {
            const Vec4 gcol = {0.22f, 1.0f, 0.42f, 0.88f};
            PushLine(cx - 110.0f * U, cy - 60.0f * U, cx - 110.0f * U, cy + 60.0f * U, 2.0f, gcol);
            PushLine(cx + 110.0f * U, cy - 60.0f * U, cx + 110.0f * U, cy + 60.0f * U, 2.0f, gcol);
            PushLine(cx - 110.0f * U, cy - 60.0f * U, cx - 96.0f * U, cy - 60.0f * U, 2.0f, gcol);
            PushLine(cx - 110.0f * U, cy + 60.0f * U, cx - 96.0f * U, cy + 60.0f * U, 2.0f, gcol);
            PushLine(cx + 96.0f * U, cy - 60.0f * U, cx + 110.0f * U, cy - 60.0f * U, 2.0f, gcol);
            PushLine(cx + 96.0f * U, cy + 60.0f * U, cx + 110.0f * U, cy + 60.0f * U, 2.0f, gcol);

            PushLine(cx - 22.0f * U, cy, cx - 7.0f * U, cy, 2.0f, gcol);
            PushLine(cx + 7.0f * U, cy, cx + 22.0f * U, cy, 2.0f, gcol);
            PushLine(cx, cy - 22.0f * U, cx, cy - 7.0f * U, 2.0f, gcol);
            PushLine(cx, cy + 7.0f * U, cx, cy + 22.0f * U, 2.0f, gcol);
            PushRect(cx - 1.5f * U, cy - 1.5f * U, 3.0f * U, 3.0f * U, gcol);

            char alt_s[48], spd_s[48];
            std::snprintf(alt_s, sizeof(alt_s), "ALT %3.0fM", hud.vehicle_alt);
            std::snprintf(spd_s, sizeof(spd_s), "SPD %3.0f", hud.vehicle_speed * 3.6f);
            PushText(cx + 118.0f * U, cy - 5.0f * U, 1.2f * U, alt_s, gcol);
            PushText(cx - 118.0f * U - MeasureUiTextWidth(spd_s, 1.2f * U), cy - 5.0f * U, 1.2f * U, spd_s, gcol);
            if (hud.turbo_active) {
                const float mtw = MeasureUiTextWidth("MACH TURBO", 1.3f * U);
                PushText(cx - mtw * 0.5f, cy - 82.0f * U, 1.3f * U, "MACH TURBO", kTcIceCyanBright);
            }
        } else if (hud.player_alive && !hud.free_cam && !hud.commo_rose_open && !hud.parachuting && !hud.swimming) {
            if (hud.in_vehicle_idx < 0 && hud.ads_active) {
                const float S_ret = clamp_val(U, 0.75f, 2.50f);
                const Vec4 ruby = { 1.00f, 0.14f, 0.08f, 0.94f };
                const Vec4 hot  = { 1.00f, 0.62f, 0.48f, 0.92f };
                const Vec4 halo = { 1.00f, 0.18f, 0.10f, 0.24f };
                const Vec4 blk  = { 0.02f, 0.025f, 0.03f, 0.92f };
                if (hud.kit == KitId::Assault) {
                    // Authentic TC EOTech 552 Holographic: subtle segmented 65-MOA laser ring + 4 cardinal ticks + 1-MOA dot!
                    const float rr = 16.0f * S_ret;
                    const Vec4 holo_arc = { 0.90f, 0.36f, 0.30f, 0.22f };
                    constexpr int kArcSteps = 4;
                    for (int q = 0; q < 4; ++q) {
                        const float a_start = static_cast<float>(q) * (kPi * 0.5f) + 0.36f;
                        const float a_end   = static_cast<float>(q + 1) * (kPi * 0.5f) - 0.36f;
                        for (int s = 0; s < kArcSteps; ++s) {
                            const float a0 = lerp(a_start, a_end, static_cast<float>(s) / static_cast<float>(kArcSteps));
                            const float a1 = lerp(a_start, a_end, static_cast<float>(s + 1) / static_cast<float>(kArcSteps));
                            PushLine(cx + std::cos(a0) * rr, cy + std::sin(a0) * rr,
                                     cx + std::cos(a1) * rr, cy + std::sin(a1) * rr, 0.85f * S_ret, holo_arc);
                        }
                    }
                    // 4 crisp cardinal ticks on 65-MOA holographic ring
                    PushRect(cx - rr - 2.2f * S_ret, cy - 0.5f * S_ret, 3.0f * S_ret, 1.0f * S_ret, ruby);
                    PushRect(cx + rr - 0.8f * S_ret, cy - 0.5f * S_ret, 3.0f * S_ret, 1.0f * S_ret, ruby);
                    PushRect(cx - 0.5f * S_ret, cy - rr - 2.2f * S_ret, 1.0f * S_ret, 3.0f * S_ret, ruby);
                    PushRect(cx - 0.5f * S_ret, cy + rr - 0.8f * S_ret, 1.0f * S_ret, 3.0f * S_ret, ruby);
                    // Glowing 1-MOA pinpoint center dot
                    PushRect(cx - 1.5f * S_ret, cy - 1.5f * S_ret, 3.0f * S_ret, 3.0f * S_ret, halo);
                    PushRect(cx - 0.9f * S_ret, cy - 0.9f * S_ret, 1.8f * S_ret, 1.8f * S_ret, ruby);
                    PushRect(cx - 0.4f * S_ret, cy - 0.4f * S_ret, 0.8f * S_ret, 0.8f * S_ret, hot);
                } else if (hud.kit == KitId::Medic) {
                    // Authentic TC Trijicon ACOG 4x TA31: glowing tritium red chevron (^) + crisp black BDC vertical ladder!
                    const float ch = 6.5f * S_ret;
                    PushLine(cx - ch, cy + ch * 0.85f, cx, cy, 3.2f * S_ret, halo);
                    PushLine(cx + ch, cy + ch * 0.85f, cx, cy, 3.2f * S_ret, halo);
                    PushLine(cx - ch, cy + ch * 0.85f, cx, cy, 1.6f * S_ret, ruby);
                    PushLine(cx + ch, cy + ch * 0.85f, cx, cy, 1.6f * S_ret, ruby);
                    PushRect(cx - 0.8f * S_ret, cy - 0.8f * S_ret, 1.6f * S_ret, 1.6f * S_ret, hot);
                    // Fine black BDC drop line & range stadia bars (300m, 400m, 500m) + side horizon posts
                    PushRect(cx - 0.65f * S_ret, cy + 7.0f * S_ret, 1.3f * S_ret, 38.0f * S_ret, blk);
                    PushRect(cx - 5.0f * S_ret, cy + 16.0f * S_ret, 10.0f * S_ret, 1.2f * S_ret, blk);
                    PushRect(cx - 3.6f * S_ret, cy + 25.0f * S_ret, 7.2f * S_ret, 1.2f * S_ret, blk);
                    PushRect(cx - 2.4f * S_ret, cy + 34.0f * S_ret, 4.8f * S_ret, 1.2f * S_ret, blk);
                    PushRect(cx - 42.0f * S_ret, cy - 0.7f * S_ret, 22.0f * S_ret, 1.4f * S_ret, blk);
                    PushRect(cx + 20.0f * S_ret, cy - 0.7f * S_ret, 22.0f * S_ret, 1.4f * S_ret, blk);
                } else if (hud.kit == KitId::Support) {
                    // Authentic TC M145 Elcan 3.4x LMG Optic: crisp black stadia + illuminated red center drop post!
                    PushRect(cx - 46.0f * S_ret, cy - 0.8f * S_ret, 28.0f * S_ret, 1.6f * S_ret, blk);
                    PushRect(cx + 18.0f * S_ret, cy - 0.8f * S_ret, 28.0f * S_ret, 1.6f * S_ret, blk);
                    PushRect(cx - 0.7f * S_ret, cy + 5.0f * S_ret, 1.4f * S_ret, 42.0f * S_ret, blk);
                    for (int k = 1; k <= 3; ++k) {
                        const float yk = cy + static_cast<float>(k) * 11.5f * S_ret;
                        const float wk = (6.5f - static_cast<float>(k) * 1.1f) * S_ret;
                        PushRect(cx - wk, yk - 0.6f * S_ret, wk * 2.0f, 1.2f * S_ret, blk);
                    }
                    // Illuminated red center tip + halo
                    PushRect(cx - 2.6f * S_ret, cy - 2.6f * S_ret, 5.2f * S_ret, 5.2f * S_ret, halo);
                    PushRect(cx - 1.3f * S_ret, cy - 1.3f * S_ret, 2.6f * S_ret, 2.6f * S_ret, ruby);
                    PushRect(cx - 0.6f * S_ret, cy - 0.6f * S_ret, 1.2f * S_ret, 1.2f * S_ret, hot);
                } else {
                    // Mk 153 SMAW Optical Sight: pinpoint ruby aim dot + rocket ballistic drop ticks!
                    PushRect(cx - 2.4f * S_ret, cy - 2.4f * S_ret, 4.8f * S_ret, 4.8f * S_ret, halo);
                    PushRect(cx - 1.1f * S_ret, cy - 1.1f * S_ret, 2.2f * S_ret, 2.2f * S_ret, ruby);
                    PushRect(cx - 14.0f * S_ret, cy - 0.6f * S_ret, 8.0f * S_ret, 1.2f * S_ret, blk);
                    PushRect(cx + 6.0f * S_ret,  cy - 0.6f * S_ret, 8.0f * S_ret, 1.2f * S_ret, blk);
                    PushRect(cx - 0.6f * S_ret,  cy + 5.0f * S_ret, 1.2f * S_ret, 22.0f * S_ret, blk);
                    PushRect(cx - 4.5f * S_ret,  cy + 13.0f * S_ret, 9.0f * S_ret, 1.1f * S_ret, blk);
                    PushRect(cx - 3.2f * S_ret,  cy + 21.0f * S_ret, 6.4f * S_ret, 1.1f * S_ret, blk);
                }
            } else {
                const float X_U = clamp_val(U, 0.75f, 2.25f);
                const float spread = (4.0f + clamp_val(hud.weapon_recoil * 10.0f, 0.0f, 10.0f)) * X_U;
                const float arm_len = 8.0f * X_U;
                const float arm_thk = std::max(1.5f, 2.0f * X_U);
                const Vec4 xcol = {0.95f, 0.98f, 1.0f, 0.86f};
                PushRect(cx - spread - arm_len, cy - arm_thk * 0.5f, arm_len, arm_thk, xcol);
                PushRect(cx + spread,           cy - arm_thk * 0.5f, arm_len, arm_thk, xcol);
                PushRect(cx - arm_thk * 0.5f, cy - spread - arm_len, arm_thk, arm_len, xcol);
                PushRect(cx - arm_thk * 0.5f, cy + spread,           arm_thk, arm_len, xcol);
                PushRect(cx - arm_thk * 0.5f, cy - arm_thk * 0.5f, arm_thk, arm_thk, {1.0f, 0.35f, 0.25f, 0.95f});
            }
        }

        if (hud.hitmarker_timer > 0.01f) {
            const float H_U = clamp_val(U, 0.75f, 2.25f);
            const float a = clamp_val(hud.hitmarker_timer * 4.2f, 0.0f, 1.0f);
            const float pop_px = clamp_val((hud.hitmarker_timer - 0.12f) / 0.14f, 0.0f, 1.0f) * 3.5f * H_U;
            const Vec4 shadow_col{0.02f, 0.02f, 0.02f, a * 0.80f};

            auto draw_diag_arm = [&](float sx, float sy, float gap, float len, float thick, const Vec4& col) {
                const float x0 = cx + sx * gap;
                const float y0 = cy + sy * gap;
                const float x1 = cx + sx * (gap + len);
                const float y1 = cy + sy * (gap + len);
                PushLine(x0, y0, x1, y1, thick + 1.6f * H_U, shadow_col);
                PushLine(x0, y0, x1, y1, thick, col);
            };

            auto draw_double_diag_arm = [&](float sx, float sy, float gap, float len, float thick, const Vec4& col) {
                const float px = -sy * 0.70710678f * 2.45f * H_U;
                const float py =  sx * 0.70710678f * 2.45f * H_U;
                const float x0 = cx + sx * gap;
                const float y0 = cy + sy * gap;
                const float x1 = cx + sx * (gap + len);
                const float y1 = cy + sy * (gap + len);

                PushLine(x0 + px, y0 + py, x1 + px, y1 + py, thick + 1.5f * H_U, shadow_col);
                PushLine(x0 - px, y0 - py, x1 - px, y1 - py, thick + 1.5f * H_U, shadow_col);
                PushLine(x0 + px, y0 + py, x1 + px, y1 + py, thick, col);
                PushLine(x0 - px, y0 - py, x1 - px, y1 - py, thick, col);
            };

            if (hud.hitmarker_headshot) {
                const Vec4 gold_col{1.0f, 0.82f, 0.14f, a};
                const float gap = 7.0f * H_U + pop_px;
                const float len = 15.0f * H_U;
                draw_double_diag_arm(-1.0f, -1.0f, gap, len, 1.9f * H_U, gold_col);
                draw_double_diag_arm( 1.0f, -1.0f, gap, len, 1.9f * H_U, gold_col);
                draw_double_diag_arm(-1.0f,  1.0f, gap, len, 1.9f * H_U, gold_col);
                draw_double_diag_arm( 1.0f,  1.0f, gap, len, 1.9f * H_U, gold_col);

                const char* hs_txt = "HEADSHOT";
                const float hs_scale = 1.15f * H_U;
                const float hs_tw = MeasureUiTextWidth(hs_txt, hs_scale);
                const float hs_bw = hs_tw + 16.0f * H_U;
                const float hs_bh = 16.0f * H_U;
                const float hs_bx = cx - hs_bw * 0.5f;
                const float hs_by = cy + 36.0f * H_U;
                PushRect(hs_bx, hs_by, hs_bw, hs_bh, {0.06f, 0.04f, 0.01f, 0.72f * a});
                PushRect(hs_bx, hs_by, hs_bw, 1.5f * H_U, {1.0f, 0.82f, 0.14f, 0.92f * a});
                PushRect(hs_bx, hs_by + hs_bh - 1.5f * H_U, hs_bw, 1.5f * H_U, {1.0f, 0.82f, 0.14f, 0.92f * a});
                PushText(cx - hs_tw * 0.5f, hs_by + (hs_bh - 8.0f * hs_scale) * 0.5f, hs_scale, hs_txt, gold_col, true);
            } else if (hud.hitmarker_kill) {
                const Vec4 kill_col{1.0f, 0.16f, 0.12f, a};
                const float gap = 7.0f * H_U + pop_px;
                const float len = 15.0f * H_U;
                draw_double_diag_arm(-1.0f, -1.0f, gap, len, 1.85f * H_U, kill_col);
                draw_double_diag_arm( 1.0f, -1.0f, gap, len, 1.85f * H_U, kill_col);
                draw_double_diag_arm(-1.0f,  1.0f, gap, len, 1.85f * H_U, kill_col);
                draw_double_diag_arm( 1.0f,  1.0f, gap, len, 1.85f * H_U, kill_col);
            } else if (hud.hitmarker_vehicle) {
                const Vec4 arm_col{1.0f, 0.62f, 0.12f, a};
                const float gap = 6.5f * H_U + pop_px;
                const float len = 12.5f * H_U;
                draw_diag_arm(-1.0f, -1.0f, gap, len, 2.5f * H_U, arm_col);
                draw_diag_arm( 1.0f, -1.0f, gap, len, 2.5f * H_U, arm_col);
                draw_diag_arm(-1.0f,  1.0f, gap, len, 2.5f * H_U, arm_col);
                draw_diag_arm( 1.0f,  1.0f, gap, len, 2.5f * H_U, arm_col);
                draw_diag_arm(-1.0f, -1.0f, gap + len + 3.5f * H_U, 3.5f * H_U, 2.0f * H_U, {1.0f, 0.84f, 0.34f, a * 0.92f});
                draw_diag_arm( 1.0f, -1.0f, gap + len + 3.5f * H_U, 3.5f * H_U, 2.0f * H_U, {1.0f, 0.84f, 0.34f, a * 0.92f});
                draw_diag_arm(-1.0f,  1.0f, gap + len + 3.5f * H_U, 3.5f * H_U, 2.0f * H_U, {1.0f, 0.84f, 0.34f, a * 0.92f});
                draw_diag_arm( 1.0f,  1.0f, gap + len + 3.5f * H_U, 3.5f * H_U, 2.0f * H_U, {1.0f, 0.84f, 0.34f, a * 0.92f});
            } else {
                const Vec4 hit_col{1.0f, 1.0f, 1.0f, a};
                const float gap = 6.0f * H_U + pop_px * 0.7f;
                const float len = 11.0f * H_U;
                draw_diag_arm(-1.0f, -1.0f, gap, len, 2.2f * H_U, hit_col);
                draw_diag_arm( 1.0f, -1.0f, gap, len, 2.2f * H_U, hit_col);
                draw_diag_arm(-1.0f,  1.0f, gap, len, 2.2f * H_U, hit_col);
                draw_diag_arm( 1.0f,  1.0f, gap, len, 2.2f * H_U, hit_col);
            }
        }

        // Reload progress bar directly under center crosshair when reloading
        if (hud.reload_progress > 0.001f && hud.in_vehicle_idx < 0 && !hud.free_cam) {
            const float R_S = clamp_val(U, 0.75f, 2.25f);
            const float prog = clamp_val(hud.reload_progress, 0.0f, 1.0f);
            const float bw = 132.0f * R_S;
            const float bh = 9.0f * R_S;
            const float bx = cx - bw * 0.5f;
            const float by = cy + 26.0f * R_S;
            PushRect(bx - 2.0f * R_S, by - 2.0f * R_S, bw + 4.0f * R_S, bh + 4.0f * R_S, {0.03f, 0.05f, 0.08f, 0.84f});
            PushRectOutline(bx - 2.0f * R_S, by - 2.0f * R_S, bw + 4.0f * R_S, bh + 4.0f * R_S, 1.25f, {0.98f, 0.82f, 0.24f, 0.92f});
            PushRect(bx, by, bw * prog, bh, {1.0f, 0.84f, 0.24f, 0.96f});

            const char* rel_lbl = "RELOADING";
            const float rlw = MeasureUiTextWidth(rel_lbl, 1.0f * R_S);
            PushText(cx - rlw * 0.5f, by + 13.0f * R_S, 1.0f * R_S, rel_lbl, {1.0f, 0.92f, 0.55f, 0.96f});
        }

        // Vehicle interaction prompt ([E] ENTER STEALTH_HELI / K.I.T.T. / A-TEAM VAN)
        if (hud.near_vehicle_prompt && !hud.interact_prompt.empty()) {
            const float P_U = clamp_val(U, 0.75f, 2.15f);
            const float ps = 1.4f * P_U;
            const float tw = MeasureUiTextWidth(hud.interact_prompt, ps);
            const float pbh = 28.0f * P_U;
            const float pby = cy + 64.0f * P_U;
            PushRect(cx - tw * 0.5f - 12.0f * P_U, pby, tw + 24.0f * P_U, pbh, TcWithAlpha(kTcPanelBg, 0.86f));
            PushRectOutline(cx - tw * 0.5f - 12.0f * P_U, pby, tw + 24.0f * P_U, pbh, 1.5f, TcWithAlpha(kTcAmber, 0.92f));
            PushText(cx - tw * 0.5f, pby + (pbh - 8.0f * ps) * 0.5f, ps, hud.interact_prompt, {1.0f, 0.94f, 0.58f, 1.0f});
        }

        // Sprint 10: Pulsing Amber Center Deploy Parachute Prompt (free-falling above deploy height)
        if (hud.can_deploy_parachute && !hud.parachuting && hud.player_alive && !hud.free_cam) {
            const float P_U = clamp_val(U, 0.80f, 2.10f);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 9.0f);
            const int alt_m = std::max(0, static_cast<int>(std::round(hud.parachute_alt_m)));
            char pbuf[96];
            std::snprintf(pbuf, sizeof(pbuf), "[SPACE] DEPLOY PARACHUTE  (ALT %d M)", alt_m);
            const float ps = 1.15f * P_U;
            const float ptw = MeasureUiTextWidth(pbuf, ps);
            const float pbw = ptw + 32.0f * P_U;
            const float pbh = 30.0f * P_U;
            const float pbx = cx - pbw * 0.5f;
            const float pby = (hud.near_vehicle_prompt && !hud.interact_prompt.empty()) ? (cy + 100.0f * P_U) : (cy + 62.0f * P_U);
            const Vec4 amb_border = {1.00f, 0.78f, 0.16f, 0.68f + 0.32f * pulse};

            PushRect(pbx, pby, pbw, pbh, {0.14f, 0.085f, 0.015f, 0.86f + 0.08f * pulse});
            PushRectOutline(pbx, pby, pbw, pbh, 1.8f, amb_border);
            PushRect(pbx, pby, 4.5f * P_U, pbh, amb_border);
            PushRect(pbx + pbw - 4.5f * P_U, pby, 4.5f * P_U, pbh, amb_border);
            PushText(pbx + (pbw - ptw) * 0.5f, pby + (pbh - 8.0f * ps) * 0.5f, ps, pbuf,
                     {1.00f, 0.88f + 0.08f * pulse, 0.38f, 1.0f}, true);
        }

        // Sprint 10: Airfield Repair & Rearm Pulsing Emerald Pill
        if (hud.airfield_resupply_active && hud.player_alive) {
            const float R_S = clamp_val(U, 0.80f, 2.00f);
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 8.0f);
            const char* rtxt = "AIRFIELD RESUPPLY  //  REPAIRING & REARMING";
            const float rs = 1.0f * R_S;
            const float rtw = MeasureUiTextWidth(rtxt, rs);
            const float rbw = rtw + 32.0f * R_S;
            const float rbh = 28.0f * R_S;
            const float rbx = cx - rbw * 0.5f;
            const float rby = H - clamp_val(H * 0.145f, 148.0f * R_S, 240.0f * R_S);
            const Vec4 em_border = {0.18f, 1.00f, 0.54f, 0.70f + 0.30f * pulse};

            PushRect(rbx, rby, rbw, rbh, {0.02f, 0.13f, 0.075f, 0.88f});
            PushRectOutline(rbx, rby, rbw, rbh, 1.8f, em_border);
            PushRect(rbx, rby, 4.5f * R_S, rbh, em_border);
            PushRect(rbx + rbw - 4.5f * R_S, rby, 4.5f * R_S, rbh, em_border);
            PushText(rbx + (rbw - rtw) * 0.5f, rby + (rbh - 8.0f * rs) * 0.5f, rs, rtxt,
                     {0.42f, 1.00f, 0.66f + 0.14f * pulse, 1.0f}, true);
        }

        // 5b. Sprint 27: Iconic TC Center-Bottom Kill Victim Banner & Stacked Score Ticker
        if (hud.player_alive && !hud.free_cam && !hud.show_scoreboard &&
            (hud.tc_kill_banner_timer > 0.01f || hud.tc_score_count > 0u)) {
            auto safe_upper = [](const char* src, size_t cap, size_t max_chars) -> std::string {
                const size_t len = src ? ::strnlen(src, cap) : 0;
                std::string s(src ? src : "", len);
                for (char& ch : s) {
                    ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                }
                while (!s.empty() && s.front() == ' ') s.erase(s.begin());
                while (!s.empty() && s.back() == ' ') s.pop_back();
                if (s.size() > max_chars && max_chars > 2) {
                    s.resize(max_chars - 2);
                    s += "..";
                }
                return s;
            };

            const float T_S = clamp_val(U, 0.75f, 2.00f);
            float cur_y = H * 0.635f;

            if (hud.tc_kill_banner_timer > 0.01f) {
                const float ba = clamp_val(hud.tc_kill_banner_timer / 0.55f, 0.0f, 1.0f);
                const bool is_hs = hud.tc_kill_was_headshot;
                std::string weap = safe_upper(hud.tc_last_weapon, sizeof(hud.tc_last_weapon), 18);
                if (weap.empty()) weap = "RIFLE";
                std::string vict = safe_upper(hud.tc_last_victim, sizeof(hud.tc_last_victim), 22);
                if (vict.empty()) vict = "ENEMY SOLDIER";

                const std::string weap_tag = "[" + weap + "]";
                const float ws = 1.05f * T_S;
                const float vs = 1.12f * T_S;
                const float hs_tag_s = 0.86f * T_S;
                const float w_weap = MeasureUiTextWidth(weap_tag, ws);
                const float w_vict = MeasureUiTextWidth(vict, vs);
                const float w_hs = is_hs ? (MeasureUiTextWidth("HEADSHOT", hs_tag_s) + 14.0f * T_S) : 0.0f;
                const float inner_w = w_weap + 18.0f * T_S + w_vict + (is_hs ? (14.0f * T_S + w_hs) : 0.0f);
                const float max_kb_w = std::max(260.0f, W - 2.0f * (bl_pw + 40.0f * U));
                const float bw = clamp_val(inner_w + 30.0f * T_S, std::min(max_kb_w, 300.0f * T_S), max_kb_w);
                const float bh = std::floor(28.0f * T_S);
                const float bx = cx - bw * 0.5f;

                const Vec4 accent = is_hs
                    ? Vec4{kTcAmberBright.x, kTcAmberBright.y, kTcAmberBright.z, 0.98f * ba}
                    : TcWithAlpha(kTcIceCyanBright, 0.96f * ba);
                const Vec4 border = is_hs
                    ? TcWithAlpha(kTcAmber, 0.82f * ba)
                    : TcWithAlpha(kTcBorderCyan, 0.68f * ba);

                PushRect(bx, cur_y, bw, bh, TcWithAlpha(kTcPanelBg, 0.88f * ba));
                DrawTcScanlines(bx, cur_y, bw, bh, T_S);
                PushRectOutline(bx, cur_y, bw, bh, 1.25f, border);
                PushRect(bx, cur_y, 5.0f * T_S, bh, accent);
                PushRect(bx + 5.0f * T_S, cur_y, bw - 5.0f * T_S, 1.5f * T_S, {accent.x, accent.y, accent.z, 0.42f * ba});

                const float tx = bx + (bw - inner_w) * 0.5f + 2.0f * T_S;
                PushText(tx, cur_y + (bh - 8.0f * ws) * 0.5f, ws, weap_tag,
                         TcWithAlpha(kTcIceCyanBright, ba), true);
                PushText(tx + w_weap + 18.0f * T_S, cur_y + (bh - 8.0f * vs) * 0.5f, vs, vict,
                         is_hs ? Vec4{1.00f, 0.92f, 0.48f, ba} : Vec4{0.97f, 0.99f, 1.00f, ba}, true);

                if (is_hs) {
                    const float hx = tx + w_weap + 18.0f * T_S + w_vict + 12.0f * T_S;
                    const float hy = cur_y + 5.0f * T_S;
                    const float hh = bh - 10.0f * T_S;
                    PushRect(hx, hy, w_hs, hh, {0.42f, 0.24f, 0.02f, 0.90f * ba});
                    PushRectOutline(hx, hy, w_hs, hh, 1.0f, {1.00f, 0.82f, 0.18f, 0.96f * ba});
                    PushText(hx + 7.0f * T_S, hy + (hh - 8.0f * hs_tag_s) * 0.5f, hs_tag_s, "HEADSHOT",
                             {1.00f, 0.88f, 0.26f, ba}, true);
                }
                cur_y += bh + 6.0f * T_S;
            }

            const uint32_t sc_cnt = std::min<uint32_t>(hud.tc_score_count, 5u);
            const float row_w = std::min(320.0f * T_S, std::max(220.0f, W - 2.0f * (bl_pw + 48.0f * U)));
            const float row_h = std::floor(20.0f * T_S);
            const float row_x = cx - row_w * 0.5f;
            const float stack_top_y = cur_y;
            const float max_stack_y = H * 0.82f;
            bool drew_any_row = false;
            for (uint32_t si = 0; si < sc_cnt; ++si) {
                if (cur_y + row_h > max_stack_y) break;
                const auto& ev = hud.tc_score_events[si];
                if (ev.label[0] == '\0' || ev.age_sec >= 3.80f) continue;

                const float fade_in = clamp_val((ev.age_sec + 0.02f) / 0.12f, 0.0f, 1.0f);
                const float fade_out = clamp_val((3.65f - ev.age_sec) / 0.65f, 0.0f, 1.0f);
                const float ea = fade_in * fade_out;
                if (ea <= 0.01f) continue;

                std::string lbl = safe_upper(ev.label, sizeof(ev.label), 24);
                if (lbl.empty()) continue;

                char pts_buf[24];
                std::snprintf(pts_buf, sizeof(pts_buf), "%d", ev.points);

                const Vec4 row_acc = ev.is_bonus
                    ? TcWithAlpha(kTcAmberBright, 0.94f * ea)
                    : TcWithAlpha(kTcIceCyanBright, 0.86f * ea);
                const Vec4 lbl_col = ev.is_bonus
                    ? Vec4{1.00f, 0.93f, 0.56f, ea}
                    : Vec4{0.93f, 0.98f, 1.00f, ea};
                const Vec4 pts_col = TcWithAlpha(kTcAmberBright, ea);

                PushRect(row_x, cur_y, row_w, row_h, TcWithAlpha(kTcPanelBg, 0.72f * ea));
                PushRect(row_x, cur_y, 3.0f * T_S, row_h, row_acc);

                const float ls = 1.00f * T_S;
                const float ps = 1.08f * T_S;
                const float pts_w = MeasureUiTextWidth(pts_buf, ps);
                PushText(row_x + 11.0f * T_S, cur_y + (row_h - 8.0f * ls) * 0.5f, ls, lbl, lbl_col, true);
                PushText(row_x + row_w - pts_w - 10.0f * T_S, cur_y + (row_h - 8.0f * ps) * 0.5f, ps, pts_buf, pts_col, true);

                cur_y += row_h + 3.0f * T_S;
                drew_any_row = true;
            }

            if (drew_any_row && hud.tc_streak_points > 0 && hud.tc_streak_timer > 0.05f) {
                const float sa = clamp_val(hud.tc_streak_timer / 0.65f, 0.0f, 1.0f);
                char tot_buf[32];
                std::snprintf(tot_buf, sizeof(tot_buf), "+%d", hud.tc_streak_points);
                const float ts = 1.45f * T_S;
                const float tw = MeasureUiTextWidth(tot_buf, ts);
                const float pbw = tw + 18.0f * T_S;
                const float pbh = std::floor(24.0f * T_S);
                const float pbx = row_x + row_w + 8.0f * T_S;
                const float pby = stack_top_y;
                if (pbx + pbw < W - bl_pw - 24.0f * U) {
                    PushRect(pbx, pby, pbw, pbh, TcWithAlpha(kTcPanelBg, 0.84f * sa));
                    PushRectOutline(pbx, pby, pbw, pbh, 1.2f, TcWithAlpha(kTcAmber, 0.88f * sa));
                    PushRect(pbx, pby, 3.5f * T_S, pbh, TcWithAlpha(kTcAmberBright, 0.96f * sa));
                    PushText(pbx + 10.0f * T_S, pby + (pbh - 8.0f * ts) * 0.5f, ts, tot_buf,
                             {1.00f, 0.88f, 0.30f, sa}, true);
                }
            }
        }
    }

    // 5c. Sprint 23: Subtle Translucent Sea-Foam Waterline Immersion Vignette when Swimming!
    if (hud.swimming && hud.player_alive && hud.in_vehicle_idx < 0 && !hud.free_cam) {
        const float vig_h = clamp_val(H * 0.115f, 76.0f, 136.0f);
        constexpr int kBands = 8;
        const float band_h = vig_h / static_cast<float>(kBands);
        const float swell = std::sin(frame.time_sec * 2.4f) * 4.5f;
        for (int b = 0; b < kBands; ++b) {
            const float t = static_cast<float>(b + 1) / static_cast<float>(kBands); // 0=top, 1=bottom edge
            const float by = H - vig_h + static_cast<float>(b) * band_h + swell * (1.0f - t) * 0.45f;
            const float alpha = t * t * 0.24f;
            const Vec4 water_col{
                lerp(0.18f, 0.06f, t),
                lerp(0.76f, 0.46f, t),
                lerp(0.84f, 0.58f, t),
                alpha
            };
            PushRect(0.0f, by, W, band_h + 1.5f, water_col);
        }
        // Delicate animated sea-foam waterline crest segments hugging the lower rim
        constexpr int kFoamSegs = 24;
        const float seg_w = W / static_cast<float>(kFoamSegs);
        for (int s = 0; s < kFoamSegs; ++s) {
            const float sx = static_cast<float>(s) * seg_w;
            const float wave = std::sin(frame.time_sec * 3.1f + static_cast<float>(s) * 0.55f);
            const float wave2 = std::cos(frame.time_sec * 2.2f - static_cast<float>(s) * 0.82f);
            const float fy = H - 15.0f + wave * 5.0f + wave2 * 2.5f;
            const float fa = 0.09f + 0.06f * (wave * 0.5f + 0.5f);
            PushRect(sx, fy, seg_w + 1.0f, 3.5f, {0.72f, 0.96f, 0.98f, fa});
        }
    }

    // 6. Bottom-Left Status Panel (Infantry Kit/Health/Grenades/Gadget OR Vehicle Telemetry + 1P/3P Cam)
    float bl_top_with_stance = bl_py;
    if (!hud.show_scoreboard) {
        const float px = bl_px;
        const float pw = bl_pw;
        const float ph = bl_ph;
        const float py = bl_py;
        const bool veh_dmg_amber = (hud.in_vehicle_idx >= 0 && hud.vehicle_damage_tier == 1u);
        const bool veh_dmg_crit  = (hud.in_vehicle_idx >= 0 && hud.vehicle_damage_tier >= 2u);
        const float veh_dmg_pulse = veh_dmg_crit
            ? (0.5f + 0.5f * std::sin(frame.time_sec * 13.5f))
            : (0.5f + 0.5f * std::sin(frame.time_sec * 6.5f));
        const Vec4 panel_outline = veh_dmg_crit
            ? Vec4{1.00f, 0.18f + 0.16f * veh_dmg_pulse, 0.12f, 0.78f + 0.22f * veh_dmg_pulse}
            : (veh_dmg_amber
                ? Vec4{1.00f, 0.74f + 0.12f * veh_dmg_pulse, 0.16f, 0.86f}
                : TcWithAlpha(kTcBorderCyan, 0.82f));
        PushRect(px, py, pw, ph, veh_dmg_crit ? Vec4{0.10f + 0.05f * veh_dmg_pulse, 0.03f, 0.03f, 0.86f} : TcWithAlpha(kTcPanelBg, 0.86f));
        PushSprite(ctx, px + 2.0f, py + 2.0f, pw - 4.0f, ph - 4.0f,
                   TcUiSpriteId::HudBgContainerBox, {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f}, 1u);
        DrawTcScanlines(px, py, pw, ph, BL_U);
        PushRectOutline(px, py, pw, ph, veh_dmg_crit ? 2.2f : 1.5f, panel_outline);
        PushRect(px, py, std::floor(4.0f * BL_U), ph, veh_dmg_crit ? panel_outline : TeamColor(hud.player_team, 0.95f));

        const float hp_frac = clamp_val(hud.hp / std::max(1.0f, hud.max_hp), 0.0f, 1.0f);
        auto health_color = [](float frac) -> Vec4 {
            if (frac > 0.5f) return {0.22f, 0.88f, 0.44f, 1.0f};
            if (frac > 0.25f) return kTcAmberBright;
            return {0.96f, 0.20f, 0.18f, 1.0f};
        };

        if (hud.in_vehicle_idx >= 0) {
            TcUiSpriteId vspr = TcUiSpriteId::VehMbt;
            switch (hud.in_vehicle_kind) {
            case VehicleKind::Tank:        vspr = TcUiSpriteId::VehMbt; break;
            case VehicleKind::ATeamVan:
            case VehicleKind::Jeep:
            case VehicleKind::Interceptor:
            case VehicleKind::Boat:        vspr = TcUiSpriteId::VehIfv; break;
            case VehicleKind::Jet:
            case VehicleKind::A10Warthog:  vspr = TcUiSpriteId::VehJet; break;
            case VehicleKind::StealthHeli:
            case VehicleKind::Heli:        vspr = TcUiSpriteId::VehAttackHeli; break;
            case VehicleKind::BlackHawk:   vspr = TcUiSpriteId::VehScoutHeli; break;
            case VehicleKind::MobileAA:    vspr = TcUiSpriteId::VehMobileAa; break;
            default:                       vspr = TcUiSpriteId::VehIfv; break;
            }
            const float vico_w = std::floor(24.0f * BL_U);
            const float vico_h = std::floor(16.0f * BL_U);
            PushSprite(ctx, px + 10.0f * BL_U, py + 9.0f * BL_U, vico_w, vico_h, vspr, kTcAmberBright, 0u);
            std::string vtitle = hud.vehicle_name.empty() ? "COMBAT VEHICLE" : hud.vehicle_name;
            const float vts = 1.20f * BL_U;
            PushText(px + 14.0f * BL_U + vico_w, py + 11.0f * BL_U, vts, FitHudText(vtitle, pw - 150.0f * BL_U - vico_w, vts), kTcAmberBright);

            const char* cam_tag = hud.vehicle_third_person ? "[C] 3P CAM" : "[C] 1P CAM";
            if (hud.flight.active) {
                switch (hud.vehicle_cam_mode) {
                case 0u: cam_tag = "[C] 1/4 DASH";  break;
                case 1u: cam_tag = "[C] 2/4 V-HUD"; break;
                case 2u: cam_tag = "[C] 3/4 CLOSE"; break;
                case 3u: cam_tag = "[C] 4/4 WIDE";  break;
                default: break;
                }
            } else if (hud.vehicle_cam_mode == 2u) {
                cam_tag = "[C] 3P CLOSE";
            } else if (hud.vehicle_cam_mode == 3u) {
                cam_tag = "[C] 3P WIDE";
            }
            const float cs_t = 0.94f * BL_U;
            const float ctw = MeasureUiTextWidth(cam_tag, cs_t);
            const float cbox_h = 20.0f * BL_U;
            PushRect(px + pw - ctw - 18.0f * BL_U, py + 9.0f * BL_U, ctw + 12.0f * BL_U, cbox_h, {0.09f, 0.15f, 0.22f, 0.92f});
            PushRectOutline(px + pw - ctw - 18.0f * BL_U, py + 9.0f * BL_U, ctw + 12.0f * BL_U, cbox_h, 1.0f, TcWithAlpha(kTcIceCyan, 0.88f));
            PushText(px + pw - ctw - 12.0f * BL_U, py + 9.0f * BL_U + (cbox_h - 8.0f * cs_t) * 0.5f, cs_t, cam_tag, kTcIceCyanBright);

            char vstats[96];
            std::snprintf(vstats, sizeof(vstats), "ALT %4.0fm  SPD %3.0f KM/H",
                          hud.vehicle_alt, hud.vehicle_speed * 3.6f);
            PushText(px + 12.0f * BL_U, py + 39.0f * BL_U, 1.04f * BL_U, vstats, {0.90f, 0.96f, 1.0f, 1.0f});

            const float vhp_frac = clamp_val(hud.vehicle_hp_frac, 0.0f, 1.0f);
            Vec4 vhp_col = health_color(vhp_frac);
            Vec4 hull_lbl_col = {0.75f, 0.82f, 0.88f, 0.95f};
            if (veh_dmg_crit) {
                vhp_col = {1.00f, 0.12f + 0.20f * veh_dmg_pulse, 0.08f, 0.62f + 0.38f * veh_dmg_pulse};
                hull_lbl_col = {1.00f, 0.32f + 0.24f * veh_dmg_pulse, 0.22f, 1.00f};
            } else if (veh_dmg_amber) {
                vhp_col = {1.00f, 0.68f + 0.16f * veh_dmg_pulse, 0.12f, 1.00f};
                hull_lbl_col = {1.00f, 0.82f, 0.26f, 1.00f};
            }
            const float bar_x = px + 78.0f * BL_U;
            const float bar_w = pw - 146.0f * BL_U;
            PushText(px + 12.0f * BL_U, py + 66.0f * BL_U, 0.96f * BL_U, "HULL", hull_lbl_col);
            PushRect(bar_x, py + 65.0f * BL_U, bar_w, 13.0f * BL_U, {0.10f, 0.13f, 0.17f, 0.95f});
            PushRect(bar_x, py + 65.0f * BL_U, bar_w * vhp_frac, 13.0f * BL_U, vhp_col);
            if (veh_dmg_crit || veh_dmg_amber) {
                PushRectOutline(bar_x - 1.0f, py + 64.0f * BL_U, bar_w + 2.0f, 13.0f * BL_U + 2.0f, 1.2f, vhp_col);
            }
            char vhp_pct[16];
            std::snprintf(vhp_pct, sizeof(vhp_pct), "%3.0f%%", vhp_frac * 100.0f);
            PushText(bar_x + bar_w + 8.0f * BL_U, py + 66.0f * BL_U, 0.98f * BL_U, vhp_pct, vhp_col);

            const float tb_frac = clamp_val(hud.turbo_energy, 0.0f, 1.0f);
            PushText(px + 12.0f * BL_U, py + 92.0f * BL_U, 0.96f * BL_U, "TURBO", TcWithAlpha(kTcIceCyanBright, 0.95f));
            PushRect(bar_x, py + 91.0f * BL_U, bar_w, 12.0f * BL_U, {0.10f, 0.13f, 0.17f, 0.95f});
            PushRect(bar_x, py + 91.0f * BL_U, bar_w * tb_frac, 12.0f * BL_U,
                     hud.turbo_active ? kTcIceCyanBright : Vec4{0.18f, 0.65f, 0.92f, 0.95f});

            char vord[72];
            if (hud.veh_secondary_ammo_max > 0 && hud.veh_secondary_label[0] != '\0') {
                std::snprintf(vord, sizeof(vord), "GUN %d/%d   %s %d/%d",
                              hud.veh_primary_ammo, hud.veh_primary_ammo_max,
                              hud.veh_secondary_label, hud.veh_secondary_ammo, hud.veh_secondary_ammo_max);
            } else if (hud.in_vehicle_kind == VehicleKind::BlackHawk) {
                std::snprintf(vord, sizeof(vord), "TRANSPORT // [F2] DOOR MG %d", hud.veh_primary_ammo);
            } else {
                std::snprintf(vord, sizeof(vord), "MG %d/%d   (NO EXPLOSIVES)",
                              hud.veh_primary_ammo, hud.veh_primary_ammo_max);
            }
            const bool low_ord = (hud.veh_secondary_ammo_max > 0 && hud.veh_secondary_ammo <= 0) ||
                                 (hud.veh_primary_ammo_max > 0 && hud.veh_primary_ammo <= 0);
            const Vec4 vord_col = low_ord ? kTcEnemyRedOrange : kTcAmberBright;
            PushText(px + 12.0f * BL_U, py + 116.0f * BL_U, 0.94f * BL_U, FitHudText(vord, pw - 22.0f * BL_U, 0.94f * BL_U), vord_col);
        } else {
            const Vec4 hp_col = health_color(hp_frac);
            std::string kit_tag = std::string("[") + KitName(hud.kit) + "]";
            const float kts = 0.98f * BL_U;
            const float ktw = MeasureUiTextWidth(kit_tag, kts);
            PushText(px + pw - ktw - 10.0f * BL_U, py + 13.0f * BL_U, kts, kit_tag, TcWithAlpha(kTcAmberBright, 0.96f));
            const float wns = 1.24f * BL_U;
            PushText(px + 12.0f * BL_U, py + 11.0f * BL_U, wns, FitHudText(hud.weapon_name, pw - ktw - 28.0f * BL_U, wns), {0.96f, 0.98f, 1.0f, 1.0f});

            if (hud.reload_progress > 0.001f) {
                PushText(px + 12.0f * BL_U, py + 41.0f * BL_U, 1.16f * BL_U, "RELOADING...", kTcAmberBright);
            } else {
                char ammo_s[64];
                const bool holding_at_launcher =
                    (hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Gadget1) &&
                     (hud.gadget1_id == KitGadgetId::AtLauncher ||
                      (hud.gadget1_id == KitGadgetId::None && hud.weapon_idx == 2))) ||
                    (hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Gadget2) &&
                     hud.gadget2_id == KitGadgetId::AtLauncher);
                if (holding_at_launcher) {
                    std::snprintf(ammo_s, sizeof(ammo_s), "ROCKETS %2d / %2d", hud.ammo, hud.reserve_ammo);
                } else {
                    std::snprintf(ammo_s, sizeof(ammo_s), "AMMO %3d / %3d", hud.ammo, hud.reserve_ammo);
                }
                const Vec4 ammo_col = (hud.ammo == 0 && hud.reserve_ammo == 0)
                    ? Vec4{1.0f, 0.24f, 0.20f, 1.0f}
                    : ((hud.ammo <= std::max(1, hud.max_ammo / 5))
                        ? Vec4{1.0f, 0.48f, 0.22f, 1.0f}
                        : kTcAmberBright);
                PushText(px + 12.0f * BL_U, py + 41.0f * BL_U, 1.18f * BL_U, ammo_s, ammo_col);
            }

            char frag_s[32];
            std::snprintf(frag_s, sizeof(frag_s), "[G] FRAG x%u", hud.grenades);
            const float fgs = 0.98f * BL_U;
            const float fw = MeasureUiTextWidth(frag_s, fgs);
            const Vec4 frag_col = (hud.grenades > 0)
                ? Vec4{0.82f, 0.96f, 0.46f, 1.0f}
                : Vec4{0.48f, 0.52f, 0.56f, 0.85f};
            const float fbox_h = 22.0f * BL_U;
            PushRect(px + pw - fw - 18.0f * BL_U, py + 37.0f * BL_U, fw + 10.0f * BL_U, fbox_h, {0.09f, 0.13f, 0.09f, 0.88f});
            PushRectOutline(px + pw - fw - 18.0f * BL_U, py + 37.0f * BL_U, fw + 10.0f * BL_U, fbox_h, 1.0f,
                            (hud.grenades > 0) ? Vec4{0.58f, 0.78f, 0.34f, 0.85f} : Vec4{0.32f, 0.36f, 0.40f, 0.65f});
            PushText(px + pw - fw - 13.0f * BL_U, py + 37.0f * BL_U + (fbox_h - 8.0f * fgs) * 0.5f, fgs, frag_s, frag_col);

            const float hps = 1.10f * BL_U;
            PushText(px + 12.0f * BL_U, py + 76.0f * BL_U, hps, "HP", {0.78f, 0.85f, 0.90f, 1.0f});
            const float hp_bx = px + 52.0f * BL_U;
            const float hp_bw = pw - 116.0f * BL_U;
            PushRect(hp_bx, py + 74.0f * BL_U, hp_bw, 15.0f * BL_U, {0.10f, 0.13f, 0.17f, 0.95f});
            PushRect(hp_bx, py + 74.0f * BL_U, hp_bw * hp_frac, 15.0f * BL_U, hp_col);
            PushText(hp_bx + hp_bw + 8.0f * BL_U, py + 76.0f * BL_U, hps, FormatInt(static_cast<int64_t>(hud.hp)), hp_col);

            char kd_s[64];
            std::snprintf(kd_s, sizeof(kd_s), "K:%d D:%d SCR:%d", hud.kills, hud.deaths, hud.score);
            PushText(px + 12.0f * BL_U, py + 111.0f * BL_U, 1.02f * BL_U, kd_s, {0.72f, 0.84f, 0.92f, 0.95f});

            std::string gadget;
            if (hud.gadget_label[0] != '\0') {
                std::string raw = hud.gadget_label;
                std::string upper = raw;
                for (char& c : upper) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                if (upper.find("FRAG") == std::string::npos) {
                    gadget = std::move(raw);
                }
            } else if (hud.kit == KitId::Medic) {
                gadget = "[Q] MEDKIT";
            } else if (hud.kit == KitId::Support) {
                gadget = "[Q] AMMO BOX";
            }
            if (!gadget.empty()) {
                const float gds = 0.98f * BL_U;
                const float gw_px = MeasureUiTextWidth(gadget, gds);
                PushText(px + pw - gw_px - 10.0f * BL_U, py + 112.0f * BL_U, gds, gadget, {0.36f, 1.0f, 0.58f, 0.98f});
            }

            {
                const float sb_x = px;
                const float sb_h = std::min(58.0f, std::floor(26.0f * BL_U));
                const float sb_y = py - sb_h - std::floor(4.0f * BL_U);
                float sb_w = std::floor(268.0f * BL_U);

                const char* stance_lbl = "[STAND]";
                const char* hint = "{Z}: PRONE";
                Vec4 stance_col{0.68f, 0.74f, 0.80f, 0.94f};
                Vec4 stance_accent{0.46f, 0.54f, 0.62f, 0.85f};
                Vec4 stance_bg = TcWithAlpha(kTcPanelBg, 0.80f);
                if (hud.on_ladder) {
                    stance_lbl = "[LADDER]  {W}/{S}: CLIMB  {SPACE}: HOP OFF";
                    hint = "";
                    stance_col = {1.00f, 0.90f, 0.42f, 1.0f};
                    stance_accent = kTcAmber;
                    stance_bg = {0.12f, 0.09f, 0.02f, 0.90f};
                    sb_w = std::max(sb_w, MeasureUiTextWidth(stance_lbl, 0.96f * BL_U) + 24.0f * BL_U);
                } else if (hud.swimming) {
                    stance_lbl = "[SWIMMING]";
                    hint = "{SHIFT}: SWIM";
                    stance_col = kTcIceCyanBright;
                    stance_accent = kTcIceCyan;
                    stance_bg = {0.02f, 0.11f, 0.14f, 0.88f};
                } else if (hud.water_depth > 0.25f) {
                    stance_lbl = "[WADING]";
                    hint = "SHALLOW";
                    stance_col = kTcIceCyanBright;
                    stance_accent = kTcBorderCyan;
                    stance_bg = {0.03f, 0.09f, 0.12f, 0.84f};
                } else if (hud.prone) {
                    stance_lbl = "[PRONE]";
                    stance_col = {0.30f, 1.00f, 0.58f, 1.0f};
                    stance_accent = {0.22f, 0.92f, 0.50f, 0.96f};
                    stance_bg = {0.03f, 0.10f, 0.06f, 0.84f};
                } else if (hud.crouched) {
                    stance_lbl = "[CROUCH]";
                    stance_col = kTcIceCyanBright;
                    stance_accent = kTcIceCyan;
                    stance_bg = {0.03f, 0.08f, 0.12f, 0.84f};
                }

                PushRect(sb_x, sb_y, sb_w, sb_h, stance_bg);
                PushRectOutline(sb_x, sb_y, sb_w, sb_h, 1.0f, stance_accent);
                PushRect(sb_x, sb_y, 3.5f * BL_U, sb_h, stance_accent);
                const float lbl_scale = (hud.on_ladder ? 0.96f : 1.02f) * BL_U;
                PushText(sb_x + 9.0f * BL_U, sb_y + (sb_h - 8.0f * lbl_scale) * 0.5f, lbl_scale, stance_lbl, stance_col, true);

                if (hint[0] != '\0') {
                    const float hs_s = 0.92f * BL_U;
                    const float hint_w = MeasureUiTextWidth(hint, hs_s);
                    PushText(sb_x + sb_w - hint_w - 9.0f * BL_U, sb_y + (sb_h - 8.0f * hs_s) * 0.5f, hs_s, hint, {0.66f, 0.78f, 0.86f, 0.90f}, true);
                }
                bl_top_with_stance = sb_y;
            }
        }
    }

    // 6b. Sprint 17+47+Wave B: TC Chat Feed & Active Chat Input Box (idle fade-out + [ALL]/[TEAM]/[SQUAD] tags + tight clamp)
    if (!hud.show_scoreboard && (!hud.chat_log.empty() || hud.chat_open)) {
        const float C_U = std::min(U, std::max(0.65f, (W * 0.40f) / 540.0f));
        const float chat_x = std::floor(16.0f * U);
        const float chat_w = std::floor(std::min(540.0f * C_U, W * 0.40f));
        const float row_h = std::floor(19.0f * C_U);
        const float text_scale = 0.98f * C_U;
        const float max_chat_tw = std::max(40.0f, chat_w - 18.0f * C_U);

        struct VisibleChatRow {
            std::string text;
            Vec4 col;
        };
        std::vector<VisibleChatRow> visible_rows;
        const size_t total_lines = hud.chat_log.size();
        const size_t start_idx = (total_lines > 6u) ? (total_lines - 6u) : 0u;
        for (size_t idx = start_idx; idx < total_lines; ++idx) {
            float alpha = 1.0f;
            if (!hud.chat_open && idx < hud.chat_log_times.size()) {
                const float age = std::max(0.0f, frame.time_sec - hud.chat_log_times[idx]);
                if (age >= 11.5f) continue;
                if (age > 8.0f) {
                    alpha = clamp_val((11.5f - age) / 3.5f, 0.0f, 1.0f);
                }
            }
            if (alpha <= 0.02f) continue;

            std::string entry = hud.chat_log[idx];
            Vec4 col = {0.96f, 0.98f, 1.00f, 0.98f * alpha};
            if (entry.find("[US CMD]") != std::string::npos) {
                col = TcWithAlpha(kTcIceCyanBright, 0.98f * alpha);
            } else if (entry.find("[OPFOR CMD]") != std::string::npos || entry.find("[RU CMD]") != std::string::npos) {
                col = TcWithAlpha(kTcEnemyRedOrange, 0.98f * alpha);
            } else if (entry.find("[SQUAD]") != std::string::npos) {
                col = TcSquadTint(TcWithAlpha(kTcSquadGreen, 0.98f * alpha));
            } else if (entry.find("[TEAM]") != std::string::npos) {
                col = TcWithAlpha(kTcFriendlyBlue, 0.98f * alpha);
            } else if (entry.find("[SYSTEM]") != std::string::npos) {
                col = TcWithAlpha(kTcAmberBright, 0.98f * alpha);
            }
            entry = FitHudText(entry, max_chat_tw, text_scale);
            visible_rows.push_back({std::move(entry), col});
        }

        const float inp_h = hud.chat_open ? std::floor(28.0f * C_U) : 0.0f;
        const float inp_gap = (hud.chat_open && !visible_rows.empty()) ? std::floor(4.0f * C_U) : 0.0f;
        const float chat_min_y = top_left_bottom + std::floor(8.0f * U);
        const float chat_max_bot = bl_top_with_stance - std::floor(8.0f * U);
        const float avail_feed_h = std::max(0.0f, chat_max_bot - chat_min_y - inp_h - inp_gap);
        const size_t fit_rows = static_cast<size_t>(std::max(0.0f, std::floor((avail_feed_h - 8.0f * C_U) / std::max(1.0f, row_h))));
        if (visible_rows.size() > fit_rows) {
            visible_rows.erase(visible_rows.begin(), visible_rows.begin() + (visible_rows.size() - fit_rows));
        }

        const float feed_h = visible_rows.empty() ? 0.0f : (static_cast<float>(visible_rows.size()) * row_h + 8.0f * C_U);
        const float total_chat_h = feed_h + inp_gap + inp_h;
        float chat_y0 = std::max(chat_min_y, H * 0.56f);
        if (chat_y0 + total_chat_h > chat_max_bot) {
            chat_y0 = std::max(chat_min_y, chat_max_bot - total_chat_h);
        }

        float next_y = chat_y0;
        if (!visible_rows.empty() && chat_y0 + feed_h <= chat_max_bot + 1.0f) {
            PushRect(chat_x, chat_y0, chat_w, feed_h, TcWithAlpha(kTcPanelBg, 0.72f));
            DrawTcScanlines(chat_x, chat_y0, chat_w, feed_h, C_U);
            PushRectOutline(chat_x, chat_y0, chat_w, feed_h, 1.0f, TcWithAlpha(kTcBorderCyan, 0.58f));
            PushRect(chat_x, chat_y0, 3.0f * C_U, feed_h, TcWithAlpha(kTcIceCyan, 0.80f));

            for (size_t i = 0; i < visible_rows.size(); ++i) {
                const float ry = chat_y0 + 5.0f * C_U + static_cast<float>(i) * row_h;
                PushPlainText(chat_x + 8.0f * C_U, ry, text_scale, visible_rows[i].text, visible_rows[i].col, true);
            }
            next_y = chat_y0 + feed_h + inp_gap;
        }

        if (hud.chat_open) {
            const bool blink_on = std::fmod(std::max(0.0f, frame.time_sec), 0.90f) < 0.45f;
            const uint8_t eff_chan = (hud.chat_channel != 0u) ? hud.chat_channel : (hud.chat_team_only ? 1u : 0u);
            const Vec4 inp_accent = (eff_chan == 2u)
                ? TcSquadTint(TcWithAlpha(kTcSquadGreen, 0.96f))
                : ((eff_chan == 1u) ? TcWithAlpha(kTcIceCyanBright, 0.96f) : Vec4{0.96f, 0.98f, 1.00f, 0.94f});
            const Vec4 inp_bg = (eff_chan == 2u)
                ? Vec4{0.03f, 0.11f, 0.06f, 0.90f}
                : ((eff_chan == 1u) ? Vec4{0.03f, 0.10f, 0.14f, 0.90f} : TcWithAlpha(kTcPanelBg, 0.92f));

            PushRect(chat_x, next_y, chat_w, inp_h, inp_bg);
            PushRectOutline(chat_x, next_y, chat_w, inp_h, 1.5f, inp_accent);
            PushRect(chat_x, next_y, 3.5f * C_U, inp_h, inp_accent);

            const char* prefix = (eff_chan == 2u) ? "[SQUAD CHAT]: " : ((eff_chan == 1u) ? "[TEAM CHAT]: " : "[ALL CHAT]: ");
            std::string typed(hud.chat_input_buf, strnlen(hud.chat_input_buf, sizeof(hud.chat_input_buf)));
            std::string cursor_s = blink_on ? "_" : "";
            while (!typed.empty() && MeasureUiTextWidth(std::string(prefix) + typed + cursor_s, text_scale) > max_chat_tw) {
                typed.erase(typed.begin());
            }
            std::string line = std::string(prefix) + typed + cursor_s;
            PushText(chat_x + 8.0f * C_U, next_y + (inp_h - 8.0f * text_scale) * 0.5f, text_scale, line, inp_accent, true);
        }
    }

    // 7 & 8. Middle-Right Killfeed + Bottom-Right Commander & KIT 1-9 Strip (hidden behind Scoreboard so TAB is 100% unobstructed)
    if (!hud.show_scoreboard) {
        const auto& cmd = hud.commander;
        const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 8.0f);
        const float cw = std::floor(std::min(388.0f * U, W * 0.30f));
        const float ch = std::floor(std::min(108.0f * U, H * 0.14f));
        const float cx = std::floor(W - cw - 16.0f * U);
        const float cy = std::floor(H - ch - 16.0f * U);
        const float BR_U = std::max(0.55f, std::min(cw / 388.0f, ch / 108.0f));

        // 8. Middle-Right Killfeed (positioned cleanly below Minimap Footer and above Kit Strip; keeps row_h < 60.0f!)
        const float mm_foot_h = std::min(49.0f, std::floor(24.0f * R_U));
        float kf_bottom = hud.show_minimap ? std::floor(mm_y + mm_size + mm_foot_h + 8.0f * U) : std::floor(16.0f * U);
        if (!hud.killfeed.empty()) {
            const float kf_y0 = kf_bottom;
            const float K_U = std::min(U, (W * 0.30f) / 420.0f);
            const float kf_scale = 0.98f * K_U;
            const float row_h = std::min(58.0f, std::floor(21.0f * K_U));
            const float row_step = row_h + std::floor(4.0f * K_U);
            const float max_ew = std::floor(clamp_val(420.0f * U, 220.0f, W * 0.30f));
            const float max_kf_h = std::max(row_step, (cy - 14.0f * U) - kf_y0);
            const size_t max_rows_fit = std::min<size_t>(6u, static_cast<size_t>(std::max(1.0f, std::floor(max_kf_h / std::max(1.0f, row_step)))));
            const size_t max_rows = std::min<size_t>(hud.killfeed.size(), max_rows_fit);
            for (size_t i = 0; i < max_rows; ++i) {
                std::string entry = FitHudText(hud.killfeed[hud.killfeed.size() - max_rows + i],
                                               std::max(60.0f, max_ew - 16.0f * K_U), kf_scale);
                const float ew = std::min(max_ew, MeasureUiTextWidth(entry, kf_scale) + 16.0f * K_U);
                const float ex = W - ew - std::floor(16.0f * U);
                const float ey = kf_y0 + static_cast<float>(i) * row_step;
                PushRect(ex, ey, ew, row_h, TcWithAlpha(kTcPanelBg, 0.76f));
                PushText(ex + 8.0f * K_U, ey + (row_h - 8.0f * kf_scale) * 0.5f, kf_scale, entry, {0.92f, 0.94f, 0.97f, 0.96f});
            }
            kf_bottom = kf_y0 + static_cast<float>(max_rows) * row_step;
        }

        // 7a. Sprint 64 + Wave A R5: TC-Style 1-9 Infantry Kit & Attachment Strip
        if (hud.in_vehicle_idx < 0 && hud.player_alive && !hud.free_cam) {
            const uint16_t eff_mask = (hud.available_slots_mask != 0u)
                ? static_cast<uint16_t>(hud.available_slots_mask & 0x1FFu)
                : 0x1FFu;
            int populated_slots = 0;
            for (int si = 0; si < 9; ++si) {
                if ((eff_mask & (1u << static_cast<unsigned>(si))) != 0u) {
                    ++populated_slots;
                }
            }
            if (populated_slots == 0) populated_slots = 1;

            const bool compact_h = (H < 900.0f);
            const float base_hdr_h = compact_h ? 22.0f : 26.0f;
            const float base_rh = compact_h ? 20.0f : 24.0f;
            const float base_step = compact_h ? 22.0f : 26.5f;
            const float base_kh = base_hdr_h + 4.0f + static_cast<float>(populated_slots) * base_step + 2.0f;
            const float avail_kit_h = std::max(72.0f, (cy - 6.0f * BR_U) - (kf_bottom + 6.0f * U));
            const float kit_fit = std::max(0.45f, std::min(BR_U, avail_kit_h / std::max(1.0f, base_kh)));

            const float hdr_bar_h = std::floor(base_hdr_h * kit_fit);
            const float rh = std::floor(base_rh * kit_fit);
            const float row_step = std::floor(base_step * kit_fit);
            const float kh = hdr_bar_h + std::floor(4.0f * kit_fit) + static_cast<float>(populated_slots) * row_step + std::floor(2.0f * kit_fit);
            const float kx = std::floor(cx);
            const float ky = std::floor(cy - kh - 6.0f * BR_U);

            // Resolve active attachment summary (use hud.attachment_summary if populated, else format from enums)
            std::string att_badge;
            if (hud.attachment_summary[0] != '\0') {
                att_badge.assign(hud.attachment_summary, strnlen(hud.attachment_summary, sizeof(hud.attachment_summary)));
            } else {
                KitLoadoutSelection tmp_sel = DefaultKitLoadout(hud.kit);
                tmp_sel.optic = hud.active_optic;
                tmp_sel.barrel = hud.active_barrel;
                tmp_sel.underbarrel = hud.active_underbarrel;
                att_badge = FormatAttachmentSummary(tmp_sel);
            }

            // Optional contextual Gadget Status Banner directly above the 1-9 kit strip
            std::string status_msg;
            Vec4 status_accent = {0.26f, 0.92f, 1.00f, 0.96f};
            if (hud.gadget_status_timer > 0.01f && hud.gadget_status_banner[0] != '\0') {
                status_msg.assign(hud.gadget_status_banner, strnlen(hud.gadget_status_banner, sizeof(hud.gadget_status_banner)));
                status_accent = {1.00f, 0.80f, 0.22f, 0.98f};
            } else if (hud.c4_planted_count > 0u) {
                char c4b[64];
                std::snprintf(c4b, sizeof(c4b), "C4 ARMED (%u) // [RMB] DETONATE", static_cast<unsigned>(hud.c4_planted_count));
                status_msg = c4b;
                status_accent = {1.00f, 0.56f + 0.24f * pulse, 0.16f, 0.98f};
            } else if (hud.defib_target_in_range) {
                status_msg = "ALLY DOWNED // [LMB] DEFIB REVIVE";
                status_accent = {0.26f, 1.00f, 0.62f, 0.98f};
            } else if (hud.repair_target_in_range) {
                char rpb[64];
                const int hp_p = static_cast<int>(std::round(clamp_val(hud.repair_target_hp_frac, 0.0f, 1.0f) * 100.0f));
                if (hud.repair_target_is_enemy) {
                    std::snprintf(rpb, sizeof(rpb), "ENEMY ARMOR %d%% // [LMB] CUT", hp_p);
                    status_accent = {1.00f, 0.36f, 0.22f, 0.98f};
                } else {
                    std::snprintf(rpb, sizeof(rpb), "VEHICLE HULL %d%% // [LMB] REPAIR", hp_p);
                    status_accent = {0.28f, 0.96f, 0.58f, 0.98f};
                }
                status_msg = rpb;
            }

            if (!status_msg.empty()) {
                const float bh = std::floor((compact_h ? 22.0f : 26.0f) * kit_fit);
                const float by = std::floor(ky - bh - 4.0f * kit_fit);
                if (by >= kf_bottom + 2.0f) {
                    PushRect(kx, by, cw, bh, TcWithAlpha(kTcPanelBg, 0.90f));
                    PushRectOutline(kx, by, cw, bh, 1.3f, status_accent);
                    PushRect(kx, by, 4.0f * kit_fit, bh, status_accent);
                    const float bs_m = 0.98f * kit_fit;
                    const float max_bw = std::max(40.0f, cw - 20.0f * kit_fit);
                    const std::string fit_m = FitHudText(status_msg, max_bw, bs_m);
                    const float bty = std::floor(by + (bh - 8.0f * bs_m) * 0.5f);
                    PushText(kx + 10.0f * kit_fit, bty, bs_m, fit_m, status_accent, true);
                }
            }

            // Main frosted TC 1-9 Kit Panel
            PushRect(kx, ky, cw, kh, TcWithAlpha(kTcPanelBg, 0.88f));
            PushSprite(ctx, kx + 2.0f, ky + 2.0f, cw - 4.0f, kh - 4.0f,
                       TcUiSpriteId::HudBgContainerBox, {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f}, 1u);
            DrawTcScanlines(kx, ky, cw, kh, kit_fit);
            PushRectOutline(kx, ky, cw, kh, 1.4f, TcWithAlpha(kTcBorderCyan, 0.82f));
            PushRect(kx + cw - std::floor(4.0f * kit_fit), ky, std::floor(4.0f * kit_fit), kh, TcWithAlpha(kTcIceCyanBright, 0.92f));

            // Header bar: KIT LOADOUT [1-9] + active attachment summary badges
            PushRect(kx + 1.0f, ky + 1.0f, cw - 5.0f * kit_fit, hdr_bar_h, {0.055f, 0.095f, 0.145f, 0.92f});
            const float hs_k = 1.02f * kit_fit;
            const float hty = std::floor(ky + 1.0f + (hdr_bar_h - 8.0f * hs_k) * 0.5f);
            PushText(kx + 9.0f * kit_fit, hty, hs_k, "KIT 1-9", kTcIceCyanBright, true);

            {
                const float bs = 0.96f * kit_fit;
                const float max_bd_w = std::max(60.0f, cw - 110.0f * kit_fit);
                const std::string badge_fit = FitHudText(att_badge, max_bd_w, bs);
                const float bw = MeasureUiTextWidth(badge_fit, bs);
                const Vec4 bcol = hud.weapon_suppressed
                    ? Vec4{0.34f, 1.00f, 0.62f, 1.00f}
                    : (hud.laser_sight_on ? Vec4{1.00f, 0.42f, 0.34f, 1.00f} : kTcAmberBright);
                PushText(std::floor(kx + cw - bw - 10.0f * kit_fit), hty, bs, badge_fit, bcol, true);
            }

            const KitLoadoutSelection def_sel = DefaultKitLoadout(hud.kit);
            const KitGadgetId g1_id = (hud.gadget1_id != KitGadgetId::None) ? hud.gadget1_id : def_sel.gadget1;
            const KitGadgetId g2_id = (hud.gadget2_id != KitGadgetId::None) ? hud.gadget2_id : def_sel.gadget2;
            const KitGadgetId g3_id = (hud.gadget3_id != KitGadgetId::None) ? hud.gadget3_id : def_sel.gadget3;

            auto format_gadget_right = [&](KitGadgetId gid, int32_t ammo, float cd, bool& out_depleted, float& out_cd_prog, Vec4& out_col) -> std::string {
                out_depleted = false;
                out_cd_prog = -1.0f;
                out_col = {0.82f, 0.96f, 0.54f, 1.00f};
                if (cd > 0.05f) {
                    char buf[24];
                    std::snprintf(buf, sizeof(buf), "CD %ds", static_cast<int>(std::ceil(cd)));
                    out_col = {1.00f, 0.72f, 0.24f, 0.95f};
                    out_cd_prog = 1.0f - clamp_val(cd / 12.0f, 0.0f, 1.0f);
                    return buf;
                }
                if (gid == KitGadgetId::Defibrillator) {
                    if (hud.defib_target_in_range) {
                        out_col = {0.26f, 1.00f, 0.62f, 1.00f};
                        return "REVIVE!";
                    }
                    out_col = {0.42f, 0.96f, 0.72f, 0.98f};
                    return "READY";
                }
                if (gid == KitGadgetId::RepairTorch) {
                    if (hud.repair_target_in_range) {
                        out_col = hud.repair_target_is_enemy ? Vec4{1.0f, 0.42f, 0.24f, 1.0f} : Vec4{0.30f, 1.0f, 0.60f, 1.0f};
                        return hud.repair_target_is_enemy ? "CUT!" : "REPAIR!";
                    }
                    out_col = {0.42f, 0.92f, 1.00f, 0.98f};
                    return "READY";
                }
                if (gid == KitGadgetId::Knife || gid == KitGadgetId::Soflam) {
                    out_col = {0.46f, 0.94f, 1.00f, 0.98f};
                    return "READY";
                }
                if (gid == KitGadgetId::C4Explosive && hud.c4_planted_count > 0u) {
                    char buf[24];
                    std::snprintf(buf, sizeof(buf), "x%d [%u DET]", std::max(0, ammo), static_cast<unsigned>(hud.c4_planted_count));
                    out_col = {1.00f, 0.72f + 0.20f * pulse, 0.22f, 1.00f};
                    return buf;
                }
                if (gid == KitGadgetId::AmmoBox || gid == KitGadgetId::MedkitBag || gid == KitGadgetId::TugsSensor) {
                    if (ammo <= 0) {
                        out_depleted = true;
                        out_col = {0.58f, 0.64f, 0.70f, 0.85f};
                        return "DEPLOYED";
                    }
                    out_col = {0.38f, 1.00f, 0.64f, 1.00f};
                    return "READY";
                }
                char buf[24];
                std::snprintf(buf, sizeof(buf), "x%d", std::max(0, ammo));
                if (ammo <= 0) {
                    out_depleted = true;
                    out_col = {1.00f, 0.34f, 0.26f, 0.92f};
                }
                return buf;
            };

            auto draw_kit_slot = [&](int slot_idx, float ry, const char* key_tag, const std::string& label,
                                     const std::string& right_val, const Vec4& right_col,
                                     bool depleted, float cd_prog, TcUiSpriteId slot_spr) {
                const bool is_active = (static_cast<int>(hud.active_slot) == slot_idx);
                const float rx = kx + 8.0f * kit_fit;
                const float rw = cw - 20.0f * kit_fit;
                const float ry_snap = std::floor(ry);

                const Vec4 rbg = is_active
                    ? Vec4{0.06f, 0.19f, 0.28f, 0.96f}
                    : (depleted ? Vec4{0.045f, 0.055f, 0.072f, 0.84f} : Vec4{0.050f, 0.080f, 0.118f, 0.88f});
                const Vec4 rbd = is_active
                    ? TcWithAlpha(kTcIceCyanBright, 0.98f)
                    : Vec4{0.24f, 0.38f, 0.50f, 0.60f};

                PushRect(rx, ry_snap, rw, rh, rbg);
                PushRectOutline(rx, ry_snap, rw, rh, is_active ? 1.5f : 0.9f, rbd);
                PushRect(rx, ry_snap, (is_active ? 4.5f : 2.5f) * kit_fit, rh,
                         is_active ? kTcIceCyanBright : Vec4{0.24f, 0.64f, 0.84f, 0.72f});

                if (cd_prog >= 0.0f) {
                    PushRect(rx + 4.0f * kit_fit, ry_snap + rh - 2.5f * kit_fit,
                             (rw - 6.0f * kit_fit) * clamp_val(cd_prog, 0.0f, 1.0f), 2.0f * kit_fit,
                             TcWithAlpha(kTcAmber, 0.90f));
                }

                const float ks = (compact_h ? 0.88f : 0.94f) * kit_fit;
                const float kw_pill = (compact_h ? 30.0f : 34.0f) * kit_fit;
                const float kh_pill = (compact_h ? 15.0f : 18.0f) * kit_fit;
                const float kx_pill = rx + 6.0f * kit_fit;
                const float ky_pill = std::floor(ry_snap + (rh - kh_pill) * 0.5f);
                PushRect(kx_pill, ky_pill, kw_pill, kh_pill,
                         is_active ? TcWithAlpha(kTcIceCyanBright, 0.98f) : Vec4{0.08f, 0.13f, 0.19f, 0.96f});
                PushRectOutline(kx_pill, ky_pill, kw_pill, kh_pill, 1.0f,
                                is_active ? Vec4{0.62f, 0.98f, 1.00f, 0.98f} : Vec4{0.26f, 0.44f, 0.58f, 0.72f});
                const float ktw = MeasureUiTextWidth(key_tag, ks);
                const float ktx = std::floor(kx_pill + (kw_pill - ktw) * 0.5f);
                const float kty = std::floor(ky_pill + (kh_pill - 8.0f * ks) * 0.5f);
                PushText(ktx, kty, ks, key_tag,
                         is_active ? Vec4{0.03f, 0.05f, 0.08f, 1.00f} : Vec4{0.86f, 0.94f, 1.00f, 0.98f}, !is_active);

                float ico_advance = 0.0f;
                if (slot_spr != TcUiSpriteId::None) {
                    const float ico_h = std::floor((compact_h ? 12.0f : 14.0f) * kit_fit);
                    const float ico_w = std::floor(ico_h * 1.45f);
                    const float ico_x = std::floor(kx_pill + kw_pill + 5.0f * kit_fit);
                    const float ico_y = std::floor(ry_snap + (rh - ico_h) * 0.5f);
                    PushSprite(ctx, ico_x, ico_y, ico_w, ico_h, slot_spr,
                               is_active ? kTcIceCyanBright : (depleted ? Vec4{0.52f, 0.58f, 0.64f, 0.78f} : Vec4{0.88f, 0.95f, 1.00f, 0.92f}),
                               static_cast<uint8_t>(slot_idx & 3));
                    ico_advance = ico_w + 5.0f * kit_fit;
                }

                const float rs = (compact_h ? 0.90f : 0.96f) * kit_fit;
                const float rv_w = MeasureUiTextWidth(right_val, rs);
                const float rty = std::floor(ry_snap + (rh - 8.0f * rs) * 0.5f);
                PushText(std::floor(rx + rw - rv_w - 7.0f * kit_fit), rty, rs, right_val, right_col, true);

                const float lx_txt = kx_pill + kw_pill + 6.0f * kit_fit + ico_advance;
                const float max_lw = std::max(36.0f * kit_fit, (rx + rw - rv_w - 12.0f * kit_fit) - lx_txt);
                float ls = (compact_h ? 0.90f : 0.96f) * kit_fit;
                const float raw_lw = MeasureUiTextWidth(label, ls);
                if (raw_lw > max_lw && raw_lw > 1.0f) {
                    ls = std::max(0.68f * ls, ls * (max_lw / raw_lw));
                }
                const std::string fit_lbl = FitHudText(label, max_lw, ls);
                const float lty = std::floor(ry_snap + (rh - 8.0f * ls) * 0.5f);
                const Vec4 lcol = is_active
                    ? Vec4{0.74f, 0.98f, 1.00f, 1.00f}
                    : (depleted ? Vec4{0.52f, 0.58f, 0.64f, 0.85f} : Vec4{0.92f, 0.96f, 1.00f, 0.96f});
                PushText(std::floor(lx_txt), lty, ls, fit_lbl, lcol, true);
            };

            float cur_row_y = ky + hdr_bar_h + std::floor(4.0f * kit_fit);

            // [1] PRIMARY + active optic/barrel short tag + ammo
            if ((eff_mask & (1u << 0)) != 0u) {
                const bool in_hand = (hud.active_slot == 0u && !hud.weapon_name.empty()); // carries [RELOADING] too
                std::string p_lbl = in_hand ? hud.weapon_name
                    : (hud.primary_name[0] != '\0')
                        ? std::string(hud.primary_name, strnlen(hud.primary_name, sizeof(hud.primary_name)))
                        : std::string(PrimaryWeaponIdName(ClampPrimaryWeaponId(hud.primary_weapon_id), hud.kit));
                const int32_t p_ammo = in_hand ? hud.ammo : hud.primary_ammo;
                const int32_t p_reserve = in_hand ? hud.reserve_ammo : hud.primary_reserve;
                if (hud.active_optic != OpticAttachment::IronSights || hud.active_barrel != BarrelAttachment::Standard) {
                    std::string tag = " [";
                    if (hud.active_optic != OpticAttachment::IronSights) {
                        tag += OpticAttachmentShortName(hud.active_optic);
                        if (hud.active_barrel != BarrelAttachment::Standard) tag += "+";
                    }
                    if (hud.active_barrel != BarrelAttachment::Standard) {
                        tag += BarrelAttachmentShortName(hud.active_barrel);
                    }
                    tag += "]";
                    if (p_lbl.size() > 8) {
                        const size_t sp = p_lbl.find(' ');
                        if (sp != std::string::npos && sp >= 2 && sp <= 10) {
                            p_lbl.resize(sp);
                        } else {
                            p_lbl.resize(8);
                        }
                    }
                    p_lbl += tag;
                }
                char pammo[24];
                std::snprintf(pammo, sizeof(pammo), "%d/%d", p_ammo, p_reserve);
                const Vec4 pcol = (p_ammo == 0 && p_reserve == 0)
                    ? Vec4{1.00f, 0.28f, 0.22f, 1.00f}
                    : Vec4{1.00f, 0.88f, 0.42f, 1.00f};
                TcUiSpriteId pspr = TcUiSpriteId::WeaponM4A1;
                if (hud.kit == KitId::Support) pspr = TcUiSpriteId::WeaponM249;
                else if (hud.kit == KitId::Sniper) pspr = TcUiSpriteId::WeaponSniper;
                else if (hud.kit == KitId::AntiTank) pspr = TcUiSpriteId::KitEngineer;
                draw_kit_slot(0, cur_row_y, "[1]", p_lbl, pammo, pcol,
                              (p_ammo == 0 && p_reserve == 0), -1.0f, pspr);
                cur_row_y += row_step;
            }

            // [2] M9 PISTOL sidearm
            if ((eff_mask & (1u << 1)) != 0u) {
                char sammo[24];
                std::snprintf(sammo, sizeof(sammo), "%d/%d", hud.sidearm_ammo, hud.sidearm_reserve);
                const Vec4 scol = (hud.sidearm_ammo == 0 && hud.sidearm_reserve == 0)
                    ? Vec4{1.00f, 0.34f, 0.26f, 0.92f}
                    : Vec4{0.82f, 0.92f, 1.00f, 0.98f};
                draw_kit_slot(1, cur_row_y, "[2]", hud.sidearm_name, sammo, scol,
                              (hud.sidearm_ammo == 0 && hud.sidearm_reserve == 0), -1.0f, TcUiSpriteId::WeaponM4A1);
                cur_row_y += row_step;
            }

            // [3] GADGET 1
            if ((eff_mask & (1u << 2)) != 0u) {
                bool dep = false;
                float cd_p = -1.0f;
                Vec4 gcol{};
                std::string gval = format_gadget_right(g1_id, hud.gadget1_ammo, hud.gadget1_cooldown, dep, cd_p, gcol);
                TcUiSpriteId g1spr = TcUiSpriteId::KitAssault;
                if (g1_id == KitGadgetId::AtLauncher) g1spr = TcUiSpriteId::WeaponSmaw;
                else if (g1_id == KitGadgetId::MedkitBag || g1_id == KitGadgetId::Defibrillator) g1spr = TcUiSpriteId::GadgetMedkit;
                else if (g1_id == KitGadgetId::AmmoBox || g1_id == KitGadgetId::RepairTorch) g1spr = TcUiSpriteId::KitSupport;
                draw_kit_slot(2, cur_row_y, "[3]", KitGadgetName(g1_id), gval, gcol, dep, cd_p, g1spr);
                cur_row_y += row_step;
            }

            // [4] GADGET 2
            if ((eff_mask & (1u << 3)) != 0u) {
                bool dep = false;
                float cd_p = -1.0f;
                Vec4 gcol{};
                std::string gval = format_gadget_right(g2_id, hud.gadget2_ammo, hud.gadget2_cooldown, dep, cd_p, gcol);
                TcUiSpriteId g2spr = TcUiSpriteId::KitEngineer;
                if (g2_id == KitGadgetId::AtLauncher) g2spr = TcUiSpriteId::WeaponSmaw;
                else if (g2_id == KitGadgetId::MedkitBag || g2_id == KitGadgetId::Defibrillator) g2spr = TcUiSpriteId::GadgetMedkit;
                else if (g2_id == KitGadgetId::AmmoBox) g2spr = TcUiSpriteId::KitSupport;
                draw_kit_slot(3, cur_row_y, "[4]", KitGadgetName(g2_id), gval, gcol, dep, cd_p, g2spr);
                cur_row_y += row_step;
            }

            // [5] FRAG GRENADE
            if ((eff_mask & (1u << 4)) != 0u) {
                char fval[16];
                std::snprintf(fval, sizeof(fval), "x%u", hud.grenades);
                const Vec4 fcol = (hud.grenades > 0u)
                    ? Vec4{0.82f, 0.96f, 0.46f, 1.00f}
                    : Vec4{0.50f, 0.56f, 0.62f, 0.85f};
                draw_kit_slot(4, cur_row_y, "5/G", "FRAG GRENADE", fval, fcol, (hud.grenades == 0u), -1.0f, TcUiSpriteId::None);
                cur_row_y += row_step;
            }

            // [6] COMBAT KNIFE
            if ((eff_mask & (1u << 5)) != 0u) {
                draw_kit_slot(5, cur_row_y, "[6]", "COMBAT KNIFE", "READY", {0.46f, 0.94f, 1.00f, 0.98f}, false, -1.0f, TcUiSpriteId::None);
                cur_row_y += row_step;
            }

            // [7] GADGET 3
            if ((eff_mask & (1u << 6)) != 0u) {
                bool dep = false;
                float cd_p = -1.0f;
                Vec4 gcol{};
                std::string gval = format_gadget_right(g3_id, hud.gadget3_ammo, hud.gadget3_cooldown, dep, cd_p, gcol);
                TcUiSpriteId g3spr = (g3_id == KitGadgetId::MedkitBag || g3_id == KitGadgetId::Defibrillator)
                    ? TcUiSpriteId::GadgetMedkit : TcUiSpriteId::KitRecon;
                draw_kit_slot(6, cur_row_y, "[7]", KitGadgetName(g3_id), gval, gcol, dep, cd_p, g3spr);
                cur_row_y += row_step;
            }

            // [8] SPECIAL TOOL (C4 Detonator / Tactical Laser / Squad PDA)
            if ((eff_mask & (1u << 7)) != 0u) {
                const KitToolKind tool = HudSpecialTool(hud);
                std::string sval = "READY";
                Vec4 scol = {0.46f, 0.94f, 1.00f, 0.98f};
                const Vec4 idle_col = {0.64f, 0.74f, 0.82f, 0.94f};
                if (tool == KitToolKind::C4Detonator) {
                    char buf[24];
                    std::snprintf(buf, sizeof(buf), "ARMED %u", static_cast<unsigned>(hud.c4_planted_count));
                    sval = (hud.c4_planted_count > 0u) ? buf : "SAFE";
                    scol = (hud.c4_planted_count > 0u) ? Vec4{1.00f, 0.72f + 0.20f * pulse, 0.22f, 1.00f} : idle_col;
                } else if (tool == KitToolKind::LaserSwitch) {
                    sval = hud.laser_sight_on ? "ON" : "OFF";
                    scol = hud.laser_sight_on ? Vec4{1.00f, 0.44f, 0.34f, 1.00f} : idle_col;
                }
                draw_kit_slot(7, cur_row_y, "[8]", KitToolName(tool), sval, scol, false, -1.0f, TcUiSpriteId::None);
                cur_row_y += row_step;
            }

            // [9] TACTICAL GEAR (Field Binoculars)
            if ((eff_mask & (1u << 8)) != 0u) {
                draw_kit_slot(8, cur_row_y, "[9]", KitGadgetName(KitGadgetId::Binoculars), "6X", {0.46f, 0.94f, 1.00f, 0.98f}, false, -1.0f, TcUiSpriteId::KitRecon);
                cur_row_y += row_step;
            }
        }

        PushRect(cx, cy, cw, ch, TcWithAlpha(kTcPanelBg, 0.86f));
        PushSprite(ctx, cx + 2.0f, cy + 2.0f, cw - 4.0f, ch - 4.0f,
                   TcUiSpriteId::HudBgContainerBox, {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f}, 1u);
        DrawTcScanlines(cx, cy, cw, ch, BR_U);
        PushRectOutline(cx, cy, cw, ch, 1.5f, TcWithAlpha(kTcBorderCyan, 0.82f));
        PushRect(cx + cw - std::floor(4.0f * BR_U), cy, std::floor(4.0f * BR_U), ch, TcWithAlpha(kTcAmber, 0.92f));

        PushText(cx + 10.0f * BR_U, cy + 9.0f * BR_U, 1.00f * BR_U, "COMMANDER ASSETS", {0.72f, 0.86f, 0.96f, 0.95f});
        {
            const char* ord_tag = hud.commo_rose_open ? "[T] ORDERS OPEN" : "[T] ORDERS";
            const float os = 0.92f * BR_U;
            const float tw = MeasureUiTextWidth(ord_tag, os);
            const float pw_pill = tw + 12.0f * BR_U;
            const float ph_pill = 20.0f * BR_U;
            const float px_pill = cx + cw - pw_pill - 12.0f * BR_U;
            const float py_pill = cy + 6.0f * BR_U;
            const Vec4 pbg = hud.commo_rose_open
                ? Vec4{0.34f, 0.25f, 0.06f, 0.94f}
                : Vec4{0.09f, 0.14f, 0.20f, 0.92f};
            PushRect(px_pill, py_pill, pw_pill, ph_pill, pbg);
            PushRectOutline(px_pill, py_pill, pw_pill, ph_pill, 1.0f, TcWithAlpha(kTcAmber, 0.90f));
            PushText(px_pill + 6.0f * BR_U, py_pill + (ph_pill - 8.0f * os) * 0.5f, os, ord_tag, kTcAmberBright);
        }

        auto draw_asset_row = [&](float ry, const char* txt, const Vec4& accent, const Vec4& txt_col,
                                  bool active_now, bool ready_now, float cd_progress) {
            const float rx = cx + 10.0f * BR_U;
            const float rw = cw - 24.0f * BR_U;
            const float rh = 29.0f * BR_U;
            Vec4 rbg = {0.06f, 0.09f, 0.13f, 0.92f};
            Vec4 rbd = {0.26f, 0.36f, 0.46f, 0.72f};
            if (active_now) {
                rbg = {accent.x * (0.20f + 0.14f * pulse), accent.y * (0.12f + 0.08f * pulse), accent.z * (0.12f + 0.08f * pulse), 0.94f};
                rbd = {accent.x, accent.y, accent.z, 0.75f + 0.25f * pulse};
            } else if (ready_now) {
                rbg = {0.06f, 0.12f, 0.11f, 0.92f};
                rbd = {accent.x, accent.y, accent.z, 0.88f};
            }
            PushRect(rx, ry, rw, rh, rbg);
            PushRectOutline(rx, ry, rw, rh, active_now ? 1.6f : 1.1f, rbd);
            PushRect(rx, ry, 4.0f * BR_U, rh, ready_now || active_now ? accent : Vec4{0.35f, 0.42f, 0.50f, 0.75f});

            if (!ready_now && !active_now && cd_progress >= 0.0f) {
                const float fill_w = (rw - 6.0f * BR_U) * clamp_val(cd_progress, 0.0f, 1.0f);
                PushRect(rx + 4.0f * BR_U, ry + rh - 4.0f * BR_U, fill_w, 3.0f * BR_U, {accent.x, accent.y, accent.z, 0.85f});
            }
            const float ts = 1.04f * BR_U;
            PushText(rx + 10.0f * BR_U, ry + (rh - 8.0f * ts) * 0.5f, ts, txt, txt_col, true);
        };

        // Row 1: Artillery Strike ([B])
        {
            char arty_s[64];
            Vec4 accent = kTcAmber;
            Vec4 tcol{0.42f, 1.0f, 0.56f, 1.0f};
            bool active_now = cmd.arty_active;
            bool ready_now = (!cmd.arty_active && cmd.arty_cooldown <= 0.05f);
            float cd_prog = -1.0f;
            if (active_now) {
                std::snprintf(arty_s, sizeof(arty_s), "[B] ARTY: ACTIVE %ds",
                              static_cast<int>(std::ceil(std::max(0.0f, cmd.arty_remaining))));
                accent = {1.0f, 0.22f, 0.16f, 1.0f};
                tcol = {1.0f, 0.46f + 0.26f * pulse, 0.36f, 1.0f};
            } else if (ready_now) {
                std::snprintf(arty_s, sizeof(arty_s), "[B] ARTY: READY");
                accent = kTcAmber;
                tcol = {0.45f, 1.0f, 0.54f, 1.0f};
            } else {
                std::snprintf(arty_s, sizeof(arty_s), "[B] ARTY: %ds",
                              static_cast<int>(std::ceil(cmd.arty_cooldown)));
                accent = {0.86f, 0.44f, 0.24f, 1.0f};
                tcol = {0.66f, 0.72f, 0.78f, 0.90f};
                cd_prog = 1.0f - clamp_val(cmd.arty_cooldown / std::max(1.0f, cmd.arty_max_cooldown), 0.0f, 1.0f);
            }
            draw_asset_row(cy + 33.0f * BR_U, arty_s, accent, tcol, active_now, ready_now, cd_prog);
        }

        // Row 2: UAV Recon Radar ([U])
        {
            char uav_s[64];
            Vec4 accent{0.24f, 0.92f, 0.78f, 1.0f};
            Vec4 tcol{0.34f, 1.0f, 0.76f, 1.0f};
            bool active_now = cmd.uav_active;
            bool ready_now = (!cmd.uav_active && cmd.uav_cooldown <= 0.05f);
            float cd_prog = -1.0f;
            if (active_now) {
                std::snprintf(uav_s, sizeof(uav_s), "[U] UAV: SCAN %ds",
                              static_cast<int>(std::ceil(std::max(0.0f, cmd.uav_remaining))));
                accent = {0.20f, 1.0f, 0.56f, 1.0f};
                tcol = {0.38f, 1.0f, 0.66f + 0.20f * pulse, 1.0f};
            } else if (ready_now) {
                std::snprintf(uav_s, sizeof(uav_s), "[U] UAV: READY");
                accent = kTcIceCyanBright;
                tcol = {0.36f, 0.98f, 0.82f, 1.0f};
            } else {
                std::snprintf(uav_s, sizeof(uav_s), "[U] UAV: %ds",
                              static_cast<int>(std::ceil(cmd.uav_cooldown)));
                accent = {0.30f, 0.72f, 0.68f, 1.0f};
                tcol = {0.66f, 0.72f, 0.78f, 0.90f};
                cd_prog = 1.0f - clamp_val(cmd.uav_cooldown / std::max(1.0f, cmd.uav_max_cooldown), 0.0f, 1.0f);
            }
            draw_asset_row(cy + 67.0f * BR_U, uav_s, accent, tcol, active_now, ready_now, cd_prog);
        }
    }

    FlushBatch(ctx, HudTextureKind::Font);
}

void HudRenderer::RenderUiDrawList(ID3D11DeviceContext* ctx, const RenderFrameData& frame) {
    const auto& ui = frame.ui_draw;
    if (ui.commands.empty() && !ui.show_cursor) return;

    verts_.clear();

    for (const auto& cmd : ui.commands) {
        switch (cmd.type) {
        case UiDrawCmdType::Rect:
            PushRect(cmd.x, cmd.y, cmd.w, cmd.h, cmd.color);
            break;
        case UiDrawCmdType::RectOutline:
            PushRectOutline(cmd.x, cmd.y, cmd.w, cmd.h, cmd.p0, cmd.color);
            break;
        case UiDrawCmdType::Line:
            PushLine(cmd.x, cmd.y, cmd.w, cmd.h, cmd.p0, cmd.color);
            break;
        case UiDrawCmdType::Triangle:
            PushTri(cmd.x, cmd.y, cmd.w, cmd.h, cmd.p0, cmd.p1, cmd.color);
            break;
        case UiDrawCmdType::Text:
            PushPlainText(cmd.x, cmd.y, cmd.p0, cmd.text, cmd.color, cmd.flag0);
            break;
        case UiDrawCmdType::Cursor:
            PushTacticalCursor(cmd.x, cmd.y, cmd.color);
            break;
        case UiDrawCmdType::Sprite:
            PushSprite(ctx, cmd.x, cmd.y, cmd.w, cmd.h, cmd.sprite_id, cmd.color, cmd.fallback_shape);
            break;
        case UiDrawCmdType::TacticalMap:
            // Flush prior UI geometry so map draws in exact Z-order
            FlushBatch(ctx, HudTextureKind::Font);
            if (minimap_srv_ || has_minimap_cpu_) {
                PushQuad(cmd.x, cmd.y, cmd.x + cmd.w, cmd.y + cmd.h, 0.0f, 0.0f, 1.0f, 1.0f, {1, 1, 1, 0.97f});
                FlushBatch(ctx, HudTextureKind::Minimap);
            } else {
                PushRect(cmd.x, cmd.y, cmd.w, cmd.h, {0.05f, 0.14f, 0.22f, 0.95f});
            }
            // Accumulate grid, live 4,000 soldier dots, vehicles, and pulsing CPs
            PushTacticalMapOverlay(cmd, frame);
            break;
        default:
            break;
        }
    }

    if (ui.show_cursor && ui.tc.empty()) {
        PushTacticalCursor(ui.cursor_x, ui.cursor_y, {0.98f, 0.78f, 0.22f, 1.0f});
    }

    FlushBatch(ctx, HudTextureKind::Font);
}

void HudRenderer::BuildFrameGeometry(
    uint32_t screen_w,
    uint32_t screen_h,
    const RenderFrameData& frame,
    HudFrameGeometry& out_geom)
{
    out_geom.vertices.clear();
    out_geom.batches.clear();
    if (screen_w == 0 || screen_h == 0) return;

    record_geom_ = &out_geom;
    RenderCommon(nullptr, static_cast<float>(screen_w), static_cast<float>(screen_h), frame);
    record_geom_ = nullptr;
}

void HudRenderer::Render(
    ID3D11DeviceContext* ctx,
    uint32_t screen_w,
    uint32_t screen_h,
    const RenderFrameData& frame)
{
    if (!ctx || !vb_ || !font_srv_ || screen_w == 0 || screen_h == 0) return;

    const float W = static_cast<float>(screen_w);
    const float H = static_cast<float>(screen_h);

    // Update screen size CB
    D3D11_MAPPED_SUBRESOURCE cb_map{};
    if (SUCCEEDED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cb_map))) {
        HudCB data{1.0f / W, 1.0f / H, 0.0f, 0.0f};
        std::memcpy(cb_map.pData, &data, sizeof(data));
        ctx->Unmap(cb_.Get(), 0);
    }

    ctx->IASetInputLayout(hud_layout_);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(hud_vs_, nullptr, 0);
    ctx->PSSetShader(hud_ps_, nullptr, 0);
    ID3D11Buffer* cb_ptr = cb_.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb_ptr);
    ctx->OMSetDepthStencilState(no_depth_, 0);
    ctx->RSSetState(no_cull_);
    const float blend_factor[4] = {0, 0, 0, 0};
    ctx->OMSetBlendState(alpha_blend_, blend_factor, 0xFFFFFFFF);

    record_geom_ = nullptr;
    RenderCommon(ctx, W, H, frame);
}

void HudRenderer::RenderCommon(
    ID3D11DeviceContext* ctx,
    float W,
    float H,
    const RenderFrameData& frame)
{
    if (tc_ && tc_->Handles(frame)) {
        static TcUiCost cost("drawing");
        const TcUiCost::Scope timed(cost);
        verts_.clear();
        tc_->DrawFrame(W, H, frame);
        FlushTc(ctx);
        RenderUiDrawList(ctx, frame);
        if (!frame.ui_draw.tc.empty()) {
            tc_->DrawMenu(frame);
            FlushTc(ctx);
        }
        return;
    }

    if (frame.ui_draw.draw_ingame_hud) {
        RenderInGameHud(ctx, W, H, frame);
    }

    // Sprint 27: Iconic TC "KILLED BY" Killcam Card (shown cleanly at bottom-center while dead!)
    const bool show_tc_killcard =
        !frame.hud.player_alive && !frame.hud.free_cam &&
        (frame.ui_draw.draw_ingame_hud || frame.screen == AppScreen::DeathCam);
    if (show_tc_killcard) {
        verts_.clear();
        const auto& hud = frame.hud;

        auto safe_upper_kc = [](const char* src, size_t cap, const char* fallback, size_t max_chars) -> std::string {
            const size_t len = src ? ::strnlen(src, cap) : 0;
            std::string s = (len > 0) ? std::string(src, len) : std::string(fallback);
            for (char& ch : s) {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            while (!s.empty() && s.back() == ' ') s.pop_back();
            if (s.empty()) s = fallback;
            if (s.size() > max_chars && max_chars > 2) {
                s.resize(max_chars - 2);
                s += "..";
            }
            return s;
        };

        const float U_base = clamp_val(frame.ui_scale > 0.05f ? frame.ui_scale : (H / 1080.0f), 0.72f, 2.50f);
        const bool show_medic_row = hud.waiting_for_medic;
        const float base_ch = show_medic_row ? 152.0f : 126.0f;
        const float U_kc = std::max(0.60f, std::min(U_base, std::min((W * 0.86f) / 460.0f, (H * 0.44f) / base_ch)));
        const float cw = std::floor(460.0f * U_kc);
        const float ch = std::floor(base_ch * U_kc);
        const float cx = std::floor((W - cw) * 0.5f);
        const float cy = std::floor(H - (show_medic_row ? 198.0f : 178.0f) * U_kc);

        PushRect(cx - 3.0f * U_kc, cy - 3.0f * U_kc, cw + 6.0f * U_kc, ch + 6.0f * U_kc, {0.01f, 0.015f, 0.025f, 0.68f});
        PushRect(cx, cy, cw, ch, TcWithAlpha(kTcPanelBg, 0.92f));
        DrawTcScanlines(cx, cy, cw, ch, U_kc);
        PushRectOutline(cx, cy, cw, ch, 1.5f, TcWithAlpha(kTcBorderCyan, 0.88f));

        constexpr int kGradSegs = 12;
        const float seg_w = cw / static_cast<float>(kGradSegs);
        for (int g = 0; g < kGradSegs; ++g) {
            const float u = static_cast<float>(g) / static_cast<float>(kGradSegs - 1);
            const Vec4 gcol{
                lerp(0.18f, 1.00f, u),
                lerp(0.88f, 0.46f, u),
                lerp(1.00f, 0.14f, u),
                0.98f
            };
            PushRect(cx + static_cast<float>(g) * seg_w, cy, seg_w + 0.5f, 4.0f * U_kc, gcol);
        }

        PushRect(cx + 1.5f * U_kc, cy + 4.0f * U_kc, cw - 3.0f * U_kc, 34.0f * U_kc, {0.055f, 0.092f, 0.140f, 0.84f});
        PushRect(cx + 10.0f * U_kc, cy + 38.0f * U_kc, cw - 20.0f * U_kc, 1.0f, TcWithAlpha(kTcBorderCyan, 0.45f));

        const char* kb_lbl = "KILLED BY";
        const float kb_s = 1.05f * U_kc;
        const float kb_w = MeasureUiTextWidth(kb_lbl, kb_s);
        PushText(cx + 14.0f * U_kc, cy + 16.0f * U_kc, kb_s, kb_lbl, kTcIceCyanBright, true);

        std::string kname = safe_upper_kc(hud.killer_name.c_str(), hud.killer_name.size(), "OPFOR SOLDIER",
                                          hud.killer_headshot ? 17 : 26);
        PushText(cx + 14.0f * U_kc + kb_w + 12.0f * U_kc, cy + 14.5f * U_kc, 1.24f * U_kc, kname, {0.98f, 0.99f, 1.00f, 1.00f}, true);

        if (hud.killer_headshot) {
            const char* hs_lbl = "HEADSHOT";
            const float hs_s = 0.88f * U_kc;
            const float hs_tw = MeasureUiTextWidth(hs_lbl, hs_s);
            const float hs_pw = hs_tw + 14.0f * U_kc;
            const float hs_ph = 18.0f * U_kc;
            const float hs_px = cx + cw - hs_pw - 12.0f * U_kc;
            const float hs_py = cy + 12.0f * U_kc;
            PushRect(hs_px, hs_py, hs_pw, hs_ph, {0.54f, 0.06f, 0.07f, 0.95f});
            PushRectOutline(hs_px, hs_py, hs_pw, hs_ph, 1.2f, {1.00f, 0.28f, 0.22f, 0.98f});
            PushText(hs_px + 7.0f * U_kc, hs_py + (hs_ph - 8.0f * hs_s) * 0.5f, hs_s, hs_lbl,
                     {1.00f, 0.90f, 0.72f, 1.00f}, true);
        }

        {
            const std::string kweap = safe_upper_kc(hud.killer_weapon, sizeof(hud.killer_weapon), "AK-101", 20);
            const std::string kkit  = safe_upper_kc(hud.killer_kit, sizeof(hud.killer_kit), "ASSAULT", 14);
            const int dist_m = std::max(0, static_cast<int>(std::round(hud.killer_dist_m)));
            char info_buf[128];
            std::snprintf(info_buf, sizeof(info_buf), "%s   //   %s   //   %dM",
                          kweap.c_str(), kkit.c_str(), dist_m);
            std::string info_str(info_buf);
            if (info_str.size() > 50) {
                info_str.resize(48);
                info_str += "..";
            }
            PushText(cx + 14.0f * U_kc, cy + 48.0f * U_kc, 1.00f * U_kc, info_str, {0.92f, 0.95f, 0.98f, 0.96f}, true);
        }

        {
            const float khp = clamp_val(hud.killer_hp_frac, 0.0f, 1.0f);
            const Vec4 khp_col = (khp > 0.55f)
                ? Vec4{0.22f, 0.90f, 0.44f, 1.00f}
                : ((khp > 0.25f)
                    ? kTcAmberBright
                    : Vec4{0.98f, 0.22f, 0.18f, 1.00f});

            PushText(cx + 14.0f * U_kc, cy + 72.0f * U_kc, 1.00f * U_kc, "HEALTH", {0.72f, 0.86f, 0.96f, 0.96f}, true);

            const float bar_x = cx + 76.0f * U_kc;
            const float bar_y = cy + 69.5f * U_kc;
            const float bar_w = cw - 144.0f * U_kc;
            const float bar_h = 13.0f * U_kc;
            PushRect(bar_x, bar_y, bar_w, bar_h, {0.07f, 0.10f, 0.14f, 0.96f});
            PushRectOutline(bar_x, bar_y, bar_w, bar_h, 1.1f, {0.28f, 0.54f, 0.68f, 0.80f});
            const float fill_w = std::max(0.0f, (bar_w - 2.0f * U_kc) * khp);
            if (fill_w > 0.5f) {
                PushRect(bar_x + 1.0f * U_kc, bar_y + 1.0f * U_kc, fill_w, bar_h - 2.0f * U_kc, khp_col);
                PushRect(bar_x + 1.0f * U_kc, bar_y + 1.0f * U_kc, fill_w, 2.5f * U_kc, {1.0f, 1.0f, 1.0f, 0.30f});
            }

            char hp_buf[16];
            std::snprintf(hp_buf, sizeof(hp_buf), "%3d%%", static_cast<int>(std::round(khp * 100.0f)));
            const float hps = 1.05f * U_kc;
            const float hpw = MeasureUiTextWidth(hp_buf, hps);
            PushText(cx + cw - hpw - 14.0f * U_kc, cy + 71.5f * U_kc, hps, hp_buf, khp_col, true);
        }

        if (show_medic_row) {
            const float pulse = 0.5f + 0.5f * std::sin(frame.time_sec * 7.5f);
            char med_buf[96];
            if (hud.medic_nearest_dist_m < 45.0f) {
                const int mdist = std::max(1, static_cast<int>(std::round(hud.medic_nearest_dist_m)));
                std::snprintf(med_buf, sizeof(med_buf), "MEDIC EN ROUTE: %dM   //   [SPACE] DEPLOY", mdist);
            } else {
                std::snprintf(med_buf, sizeof(med_buf), "WAITING FOR MEDIC...   //   [SPACE] DEPLOY");
            }
            const float mx_row = cx + 14.0f * U_kc;
            const float my_row = cy + 91.0f * U_kc;
            const float mw_row = cw - 28.0f * U_kc;
            const float mh_row = 22.0f * U_kc;
            const Vec4 med_accent{0.20f, 0.90f + 0.10f * pulse, 1.00f, 0.90f + 0.10f * pulse};
            PushRect(mx_row, my_row, mw_row, mh_row, {0.03f, 0.12f, 0.17f, 0.92f});
            PushRectOutline(mx_row, my_row, mw_row, mh_row, 1.2f, med_accent);
            PushRect(mx_row, my_row, 3.5f * U_kc, mh_row, med_accent);
            const float ms = 0.92f * U_kc;
            const float mtw = MeasureUiTextWidth(med_buf, ms);
            PushText(mx_row + (mw_row - mtw) * 0.5f + 2.0f * U_kc,
                     my_row + (mh_row - 8.0f * ms) * 0.5f,
                     ms, med_buf, {0.58f, 0.96f, 1.00f, 1.00f}, true);
        }

        {
            const float rem = clamp_val(hud.death_timer, 0.0f, 10.0f);
            const float prog = clamp_val(1.0f - (rem / 4.5f), 0.0f, 1.0f);
            char dep_buf[48];
            std::snprintf(dep_buf, sizeof(dep_buf), "DEPLOYING IN %.1FS", rem);
            const float ds = 0.94f * U_kc;
            const float dw = MeasureUiTextWidth(dep_buf, ds);
            const float dep_y = cy + (show_medic_row ? 121.0f : 96.0f) * U_kc;
            PushText(cx + (cw - dw) * 0.5f, dep_y, ds, dep_buf, {0.72f, 0.92f, 1.00f, 0.96f}, true);

            const float sx = cx + 14.0f * U_kc;
            const float sy = cy + ch - 11.0f * U_kc;
            const float sw = cw - 28.0f * U_kc;
            const float sh = 5.0f * U_kc;
            PushRect(sx, sy, sw, sh, {0.07f, 0.11f, 0.16f, 0.96f});
            if (prog > 0.005f) {
                PushRect(sx, sy, sw * prog, sh, kTcIceCyanBright);
            }
        }

        FlushBatch(ctx, HudTextureKind::Font);
    }

    RenderUiDrawList(ctx, frame);
}

void HudRenderer::Shutdown() {
    vb_.Reset();
    cb_.Reset();
    font_srv_.Reset();
    minimap_srv_.Reset();
    ui_atlas_srv_.Reset();
    tc_atlas_tex_ = DynamicTex{};
    tc_map_tex_ = DynamicTex{};
    tc_.reset();
    has_minimap_cpu_ = false;
    record_geom_ = nullptr;
}

inline std::string FitHudText(std::string_view s, float max_w, float scale) {
    if (max_w <= 2.0f || scale <= 0.01f || s.empty()) return {};
    if (MeasureUiTextWidth(s, scale) <= max_w) return std::string(s);
    std::string out(s);
    while (out.size() > 1u && MeasureUiTextWidth(out + "..", scale) > max_w) {
        out.pop_back();
    }
    if (out.size() > 1u) {
        out += "..";
    } else if (MeasureUiTextWidth(out, scale) > max_w) {
        out.clear();
    }
    return out;
}

} // namespace turncoat::render
