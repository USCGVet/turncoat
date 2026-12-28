#include "dx11_tc_fx.h"

#include "tc_fx_hlsl.h"
#include "dx11_tc_hlsl.h"
#include "../core/tc_fx_data.h"

#include <algorithm>
#include <cstring>

namespace turncoat::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr const char* kDx11FxHLSL = R"HLSL(
float FxSun(float3 pos)
{
    return SampleShadowCSM(pos, gB3.sun_dir.xyz, fxShadowMap, fxShadowSampler) * B3CloudShadow(pos);
}

float3 FxOwnSun(float3 pos, out float3 to_sun)
{
    to_sun = normalize(gSunDirIntensity.xyz);
    return SrgbToLinear(gSunColor.rgb) * (gSunDirIntensity.w * SampleShadowCSM(pos, to_sun, fxShadowMap, fxShadowSampler));
}

void FxOwnSky(out float3 above, out float3 below)
{
    above = ComputeHemisphereAmbient(float3(0.0, 1.0, 0.0));
    below = ComputeHemisphereAmbient(float3(0.0, -1.0, 0.0));
}

float4 FxOwnFog(float3 pos)
{
    float3 none = ApplyAtmosphericFog(float3(0.0, 0.0, 0.0), pos);
    return float4(none, saturate(ApplyAtmosphericFog(float3(1.0, 1.0, 1.0), pos).g - none.g));
}

float FxOwnHeat() { return gThermalParams.x; }

float4 FxDecalMap(FxDecal d, uint which, float2 uv, float2 dx, float2 dy)
{
    if (which == 1u) return fxDecalNormal.SampleGrad(fxAniso, uv, dx, dy);
    if (which == 2u) return fxDecalExtra.SampleGrad(fxAniso, uv, dx, dy);
    return fxDecalColor.SampleGrad(fxAniso, uv, dx, dy);
}

float4 FxDecalPS(FxBoxV i) : SV_Target0
{
    FxDecal d = FxDecalAt(i.index);
    FxMark m = FxReadMark(i.sv.xy, d);
    if (m.alpha < 0.004) discard;
    float mirrors = B3Dull + (d.kind > 1.5 && d.kind < 3.5 ? 0.04 : 0.0); // blood shines a little at any angle, soot not at all
    float4 baked = B3Field(m.pos, m.N);
    float shadow = 1.0;
    [branch]
    if (B3SunAsked(m.pos, m.geom)) shadow = SampleShadowCSM(m.pos, m.geom, fxShadowMap, fxShadowSampler);
    float3 c = B3Lit(m.pos, m.N, normalize(gB3.cam.xyz - m.pos), m.albedo, mirrors, m.rough, 1.0, shadow, baked, 0u);
    return float4(B3Fog(c, m.pos), m.alpha);
}

bool FxMoves(int2 px) { return fxDepth.Load(int3(px, 0)) < fxStillDepth.Load(int3(px, 0)); }

float4 FxShadePS(FxBoxV i) : SV_Target0
{
    int2 px = int2(i.sv.xy);
    if (FxMoves(px)) discard;
    float3 pos = FxPosition(px);
    float a = FxBodyShade(FxPersonAt(i.index), pos, FxSurfaceNormal(px, pos));
    if (a < 0.004) discard;
    return float4(0.0, 0.0, 0.0, a);
}

float4 FxMaskPS(float4 sv : SV_Position) : SV_Target0
{
    return float4(0.0, 0.0, FxMoves(int2(sv.xy)) ? 1.0 : 0.0, 0.0);
}

// The body part next to a pixel tells how that pixel has moved
float4 FxMotionPS(FxBoxV i) : SV_Target0
{
    int2 px = int2(i.sv.xy);
    if (!FxMoves(px)) discard;
    FxPerson p = FxPersonAt(i.index);
    float3 pos = FxPosition(px);
    float3 sum = float3(0.0, 0.0, 0.0);
    float all = 0.0, nearest = 10.0;
    uint first = (uint)p.first, count = min((uint)p.count, 16u);
    [loop]
    for (uint k = 0u; k < count; ++k)
    {
        FxBall b = FxBallAt(first + k);
        float d = distance(pos, b.pos) - b.radius;
        float w = exp(-18.0 * d);
        nearest = min(nearest, d);
        sum += b.moved * w;
        all += w;
    }
    if (nearest > 0.45 || all <= 0.0) discard;
    float4 now = mul(float4(pos, 1.0), fxLastViewProj), was = mul(float4(pos - sum / all, 1.0), fxLastViewProj);
    if (now.w < 0.05 || was.w < 0.05) discard;
    return float4((was.xy / was.w - now.xy / now.w) * float2(0.5, -0.5), 1.0, 1.0);
}
)HLSL";

ComPtr<ID3D11ShaderResourceView> make_sheet(ID3D11Device* device, const TextureData& t) {
    ComPtr<ID3D11ShaderResourceView> srv;
    D3D11_TEXTURE2D_DESC d{};
    d.Format = static_cast<DXGI_FORMAT>(t.format);
    if (!t.valid() || t.mips.empty()) return srv;
    d.Width = t.width;
    d.Height = t.height;
    d.MipLevels = static_cast<UINT>(t.mips.size());
    d.ArraySize = 1;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    std::vector<D3D11_SUBRESOURCE_DATA> init(t.mips.size());
    for (size_t i = 0u; i < init.size(); ++i) {
        init[i].pSysMem = t.data.data() + t.mips[i].data_offset;
        init[i].SysMemPitch = t.mips[i].row_pitch;
    }
    ComPtr<ID3D11Texture2D> tex;
    if (SUCCEEDED(device->CreateTexture2D(&d, init.data(), &tex))) device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    return srv;
}

} // namespace

bool Dx11TcFx::CreatePipelines(ID3D11Device* device, const Compile& compile) {
    device_ = device;
    const std::string src = shaders::CommonWithLook() + tchlsl::kTcFxHLSL + kDx11FxHLSL;
    ComPtr<ID3DBlob> code;
    const auto vs = [&](const char* entry, ComPtr<ID3D11VertexShader>& out) {
        return compile(src, entry, "vs_5_0", code) && SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
    };
    const auto ps = [&](const char* entry, ComPtr<ID3D11PixelShader>& out) {
        return compile(src, entry, "ps_5_0", code) && SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
    };
    if (!vs("FxQuadVS", quad_vs_) || !vs("FxDecalVS", decal_vs_) || !vs("FxPersonVS", person_vs_) || !vs("FxFullVS", full_vs_) ||
        !ps("FxQuadPS", quad_ps_) || !ps("FxDecalPS", decal_ps_) || !ps("FxShadePS", shade_ps_) || !ps("FxMaskPS", mask_ps_) ||
        !ps("FxMotionPS", motion_ps_) || !ps("FxZeroPS", zero_ps_)) return false;

    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID;
    r.CullMode = D3D11_CULL_NONE;
    r.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&r, &both_sides_))) return false;
    r.CullMode = D3D11_CULL_FRONT;
    r.DepthClipEnable = FALSE;
    if (FAILED(device->CreateRasterizerState(&r, &far_sides_))) return false;

    D3D11_DEPTH_STENCIL_DESC z{};
    z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    z.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&z, &no_depth_))) return false;
    z.DepthEnable = TRUE;
    z.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&z, &behind_))) return false;
    z.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&z, &in_front_))) return false;

    D3D11_BLEND_DESC b{};
    auto& t = b.RenderTarget[0];
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&b, &replace_))) return false;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    t.BlendEnable = TRUE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.SrcBlend = D3D11_BLEND_ONE;
    t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    if (FAILED(device->CreateBlendState(&b, &premultiplied_))) return false;
    t.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    if (FAILED(device->CreateBlendState(&b, &over_))) return false;
    // Particles leave in the picture's alpha how new a pixel is
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    t.SrcBlend = D3D11_BLEND_ONE;
    t.DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
    t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOpAlpha = D3D11_BLEND_OP_MAX;
    if (FAILED(device->CreateBlendState(&b, &particles_))) return false;
    t.BlendEnable = FALSE;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;
    if (FAILED(device->CreateBlendState(&b, &alpha_only_))) return false;

    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_ANISOTROPIC;
    s.MaxAnisotropy = kMostAnisotropy;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&s, &aniso_))) return false;
    D3D11_BUFFER_DESC c{};
    c.ByteWidth = sizeof(Constants);
    c.Usage = D3D11_USAGE_DYNAMIC;
    c.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    c.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    return SUCCEEDED(device->CreateBuffer(&c, nullptr, &constants_));
}

void Dx11TcFx::SetAnisotropy(ID3D11Device* device, uint32_t most) {
    if (!aniso_) return;
    D3D11_SAMPLER_DESC s{};
    aniso_->GetDesc(&s);
    s.MaxAnisotropy = std::min(most, kMostAnisotropy);
    ComPtr<ID3D11SamplerState> changed;
    if (SUCCEEDED(device->CreateSamplerState(&s, &changed))) aniso_ = changed;
}

void Dx11TcFx::LoadLevel(ID3D11Device* device, const LoadedLevel& level) {
    sheet_.Reset();
    normals_.Reset();
    active_ = false;
    if (!level.tc_fx) return;
    sheet_ = make_sheet(device, level.tc_fx->sheet);
    normals_ = make_sheet(device, level.tc_fx->normal_sheet);
}

void Dx11TcFx::Upload(ID3D11DeviceContext* ctx, Rows& rows, const void* data, size_t count, uint32_t stride) {
    if (count == 0u) return;
    if (count > rows.room) {
        rows = Rows{};
        rows.room = static_cast<uint32_t>(count + count / 2u + 64u);
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = rows.room * stride;
        d.Usage = D3D11_USAGE_DYNAMIC;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        d.StructureByteStride = stride;
        if (FAILED(device_->CreateBuffer(&d, nullptr, &rows.buffer)) ||
            FAILED(device_->CreateShaderResourceView(rows.buffer.Get(), nullptr, &rows.srv))) {
            rows = Rows{};
            return;
        }
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(rows.buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, data, count * stride);
        ctx->Unmap(rows.buffer.Get(), 0);
    }
}

void Dx11TcFx::BeginFrame(ID3D11DeviceContext* ctx, const RenderFrameData& frame) {
    const TcFxFrame& f = frame.fx;
    active_ = ((f.active || f.guest) && sheet_ && normals_) || f.people_only;
    guest_ = f.guest;
    have_still_ = false;
    quad_count_ = person_count_ = 0u;
    batches_.clear();
    if (!active_) return;
    Upload(ctx, quads_, f.quads.data(), f.quads.size(), sizeof(TcFxQuad));
    Upload(ctx, decals_, f.decals.data(), f.decals.size(), sizeof(TcFxDecalBox));
    Upload(ctx, balls_, f.balls.data(), f.balls.size(), sizeof(TcFxBall));
    Upload(ctx, people_, f.people.data(), f.people.size(), sizeof(TcFxPerson));
    if (quads_.srv) quad_count_ = static_cast<uint32_t>(f.quads.size());
    if (people_.srv && balls_.srv) person_count_ = static_cast<uint32_t>(f.people.size());
    if (!decals_.srv) return;
    for (size_t i = 0u; i < f.decals.size(); ++i) {
        const TcFxDecalBox& d = f.decals[i];
        if (batches_.empty() || batches_.back().color != d.texture || batches_.back().normals != d.normals || batches_.back().extra != d.extra) {
            batches_.push_back({ d.texture, d.normals, d.extra, static_cast<uint32_t>(i), 0u });
        }
        ++batches_.back().count;
    }
}

void Dx11TcFx::SetConstants(ID3D11DeviceContext* ctx, const Constants& c) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, &c, sizeof(c));
        ctx->Unmap(constants_.Get(), 0);
    }
}

void Dx11TcFx::Bind(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth) {
    ID3D11ShaderResourceView* views[12] = { quads_.srv.Get(), sheet_.Get(), normals_.Get(), depth, decals_.srv.Get(), nullptr, nullptr, nullptr,
                                            scene.shadows, balls_.srv.Get(), people_.srv.Get(), have_still_ ? still_srv_.Get() : nullptr };
    ctx->VSSetShaderResources(90, 12, views);
    ctx->PSSetShaderResources(90, 12, views);
    ID3D11Buffer* light = scene.light_constants;
    ID3D11Buffer* own = constants_.Get();
    ctx->VSSetConstantBuffers(0, 1, &scene.frame_constants);
    ctx->PSSetConstantBuffers(0, 1, &scene.frame_constants);
    ctx->VSSetConstantBuffers(4, 1, &light);
    ctx->PSSetConstantBuffers(4, 1, &light);
    ctx->VSSetConstantBuffers(6, 1, &own);
    ctx->PSSetConstantBuffers(6, 1, &own);
    ID3D11SamplerState* aniso = aniso_.Get();
    ctx->VSSetSamplers(2, 1, &scene.shadow_sampler);
    ctx->PSSetSamplers(2, 1, &scene.shadow_sampler);
    ctx->PSSetSamplers(10, 1, &aniso);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void Dx11TcFx::Unbind(ID3D11DeviceContext* ctx) {
    ID3D11ShaderResourceView* none[12] = {};
    ctx->VSSetShaderResources(90, 12, none);
    ctx->PSSetShaderResources(90, 12, none);
}

bool Dx11TcFx::MakePictures(uint32_t w, uint32_t h, DXGI_FORMAT depth_format) {
    if (still_srv_ && motion_rtv_ && w == w_ && h == h_ && depth_format == depth_format_) return true;
    still_.Reset(); still_srv_.Reset();
    motion_.Reset(); motion_srv_.Reset(); motion_rtv_.Reset();
    w_ = w;
    h_ = h;
    depth_format_ = depth_format;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.SampleDesc.Count = 1;
    d.Format = depth_format;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL;
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = depth_format == DXGI_FORMAT_R24G8_TYPELESS ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : DXGI_FORMAT_R32_FLOAT;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &still_)) || FAILED(device_->CreateShaderResourceView(still_.Get(), &v, &still_srv_))) return false;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    return SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &motion_)) &&
           SUCCEEDED(device_->CreateShaderResourceView(motion_.Get(), nullptr, &motion_srv_)) &&
           SUCCEEDED(device_->CreateRenderTargetView(motion_.Get(), nullptr, &motion_rtv_));
}

void Dx11TcFx::DrawMarks(ID3D11DeviceContext* ctx, const Scene& scene) {
    if (!active_ || guest_ || !scene.depth_tex) return;
    D3D11_TEXTURE2D_DESC d{};
    scene.depth_tex->GetDesc(&d);
    if (!MakePictures(d.Width, d.Height, d.Format)) return;
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->CopyResource(still_.Get(), scene.depth_tex);
    have_still_ = true;
    ID3D11RenderTargetView* color = scene.color;
    ctx->OMSetRenderTargets(1, &color, scene.depth);
    if (batches_.empty()) return;
    Bind(ctx, scene, still_srv_.Get());
    ctx->RSSetState(far_sides_.Get());
    ctx->OMSetDepthStencilState(behind_.Get(), 0);
    ctx->OMSetBlendState(over_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(decal_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(decal_ps_.Get(), nullptr, 0);
    for (const Batch& b : batches_) {
        ID3D11ShaderResourceView* maps[3] = { scene.level_texture(b.color), scene.level_texture(b.normals), scene.level_texture(b.extra) };
        if (!maps[0]) continue;
        Constants c;
        c.first[0] = static_cast<float>(b.first);
        SetConstants(ctx, c);
        ctx->PSSetShaderResources(95, 3, maps);
        ctx->DrawInstanced(36, b.count, 0, 0);
    }
    Unbind(ctx);
}

void Dx11TcFx::DrawShade(ID3D11DeviceContext* ctx, const Scene& scene) {
    if (!active_ || person_count_ == 0u || !have_still_) return;
    ID3D11RenderTargetView* color = scene.color;
    ctx->OMSetRenderTargets(1, &color, nullptr);
    Bind(ctx, scene, scene.depth_srv);
    ctx->RSSetState(far_sides_.Get());
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(premultiplied_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(person_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(shade_ps_.Get(), nullptr, 0);
    ctx->DrawInstanced(36, person_count_, 0, 0);
    Unbind(ctx);
    ctx->OMSetRenderTargets(1, &color, scene.depth);
}

void Dx11TcFx::DrawParticles(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth_copy) {
    if (!active_) return;
    Bind(ctx, scene, depth_copy);
    ctx->RSSetState(both_sides_.Get());
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(alpha_only_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(full_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(zero_ps_.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    if (quad_count_ > 0u) {
        ctx->OMSetDepthStencilState(in_front_.Get(), 0);
        ctx->OMSetBlendState(particles_.Get(), nullptr, 0xFFFFFFFF);
        ctx->VSSetShader(quad_vs_.Get(), nullptr, 0);
        ctx->PSSetShader(quad_ps_.Get(), nullptr, 0);
        ctx->DrawInstanced(6, quad_count_, 0, 0);
    }
    Unbind(ctx);
}

ID3D11ShaderResourceView* Dx11TcFx::DrawMotion(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth_copy, const Mat4& last_view_proj) {
    if (!active_ || !have_still_ || !motion_rtv_) return nullptr;
    ID3D11RenderTargetView* rtv = motion_rtv_.Get();
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    Bind(ctx, scene, depth_copy);
    Constants c;
    c.last = last_view_proj;
    SetConstants(ctx, c);
    ctx->RSSetState(both_sides_.Get());
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(replace_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(full_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(mask_ps_.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    if (person_count_ > 0u) {
        ctx->RSSetState(far_sides_.Get());
        ctx->VSSetShader(person_vs_.Get(), nullptr, 0);
        ctx->PSSetShader(motion_ps_.Get(), nullptr, 0);
        ctx->DrawInstanced(36, person_count_, 0, 0);
    }
    Unbind(ctx);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    return motion_srv_.Get();
}

} // namespace turncoat::render
