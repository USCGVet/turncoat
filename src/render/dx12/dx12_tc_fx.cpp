#include "dx12_tc_fx.h"

#include "../tc_fx_hlsl.h"
#include "dx12_tc_hlsl.h"
#include "../../core/tc_fx_data.h"

#include <algorithm>
#include <cstring>

namespace turncoat::render::dx12 {

namespace {

constexpr const char* kDx12FxHLSL = R"HLSL(
float FxSun(float3 pos)
{
    float open = gFrame.gSkyTop.w < 0.5 ? 1.0 : B3Blocked(pos, gB3.sun_dir.xyz, 0.05, 900.0, 0xFFu) ? 0.0 : 1.0;
    return open * B3CloudShadow(pos);
}

float3 FxOwnSun(float3 pos, out float3 to_sun)
{
    to_sun = normalize(gFrame.gSunDirIntensity.xyz);
    float open = 1.0;
    [branch]
    if (gFrame.gSkyTop.w > 0.5)
    {
        RayDesc r;
        r.Origin = pos;
        r.Direction = to_sun;
        r.TMin = 0.05;
        r.TMax = 900.0;
        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_CULL_NON_OPAQUE> q;
        q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, r);
        q.Proceed();
        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) open = 0.0;
    }
    return gFrame.gSunColor.rgb * (gFrame.gSunDirIntensity.w * open);
}

void FxOwnSky(out float3 above, out float3 below)
{
    above = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, 0.65) * 0.45;
    below = gFrame.gSkyHorizon.rgb * 0.16;
}

float4 FxOwnFog(float3 pos)
{
    float start = gFrame.gFogColorStart.w;
    float much = saturate((distance(gFrame.gCamPosTime.xyz, pos) - start) / max(gFrame.gFogParams.x - start, 10.0));
    much *= much * 0.72;
    return float4(gFrame.gFogColorStart.rgb * much, 1.0 - much);
}

float FxOwnHeat() { return gFrame.gThermalParams.x; }

float4 FxDecalMap(FxDecal d, uint which, float2 uv, float2 dx, float2 dy)
{
    int at = which == 1u ? d.normal_map : which == 2u ? d.extra_map : d.color_map;
    Texture2D<float4> t = ResourceDescriptorHeap[NonUniformResourceIndex((uint)at)];
    return t.SampleGrad(SampAniso16xWrap(), uv, dx, dy);
}

struct FxMarkOut
{
    float4 albedo : SV_Target0;
    float4 normal : SV_Target1;
    float4 glow : SV_Target2;
};

// The light around the mark goes where the level's own surfaces bring theirs: as a negative glow
FxMarkOut FxDecalPS(FxBoxV i)
{
    FxMark m = FxReadMark(i.sv.xy, FxDecalAt(i.index));
    if (m.alpha < 0.004) discard;
    FxMarkOut o;
    o.albedo = float4(m.albedo, m.alpha);
    // Mixed into one surface the relief of black soot would shine on the bright wall it lies on: it counts for as much as
    // the mark sends of the light, against a surface of middling brightness
    float share = m.alpha * dot(m.albedo, 0.3333), rest = (1.0 - m.alpha) * 0.35;
    float3 n = normalize(lerp(m.geom, m.N, share / max(share + rest, 1e-4)));
    o.normal = float4(n * 0.5 + 0.5, m.alpha);
    o.glow = float4(-(m.albedo * B3Ambient(B3Field(m.pos, m.N), m.N, m.pos)) - 1e-5, m.alpha);
    return o;
}

// Blood shines: only its roughness and reflectance
FxMarkOut FxWetPS(FxBoxV i)
{
    FxDecal d = FxDecalAt(i.index);
    if (d.kind < 1.5 || d.kind > 3.5) discard;
    FxMark m = FxReadMark(i.sv.xy, d);
    if (m.alpha < 0.5) discard;
    FxMarkOut o;
    o.albedo = float4(0.0, 0.0, 0.0, B3Dull + 0.04);
    o.normal = float4(0.0, 0.0, 0.0, m.rough);
    o.glow = float4(0.0, 0.0, 0.0, 0.0);
    return o;
}

float4 FxShadePS(FxBoxV i) : SV_Target0
{
    int2 px = int2(i.sv.xy);
    Texture2D<float4> tags = ResourceDescriptorHeap[gPush.p2];
    float tag = tags.Load(int3(px, 0)).w;
    if (tag > 0.55) discard;
    float3 pos = FxPosition(px);
    float a = FxBodyShade(FxPersonAt(i.index), pos, FxSurfaceNormal(px, pos));
    if (a < 0.004) discard;
    return float4(0.0, 0.0, 0.0, a);
}
)HLSL";

} // namespace

bool Dx12TcFx::CreatePipelines(ID3D12Device* device, ID3D12RootSignature* root, const Dx12TcLook::Compile& compile) {
    const std::string src = shaders::CommonWithLook() + shaders::kDx12TcHLSL + render::tchlsl::kTcFxHLSL + kDx12FxHLSL;
    const auto make = [&](const char* vs_entry, const char* ps_entry, UINT targets, const D3D12_BLEND_DESC& blend, D3D12_CULL_MODE cull,
                          D3D12_COMPARISON_FUNC func, ComPtr<ID3D12PipelineState>& out) {
        ShaderBytecode vs, ps;
        if (!compile(src, vs_entry, "vs_6_6", vs) || !compile(src, ps_entry, "ps_6_6", ps)) return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root;
        d.VS = vs.AsD3D12();
        d.PS = ps.AsD3D12();
        d.BlendState = blend;
        d.SampleMask = UINT_MAX;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = cull;
        d.RasterizerState.DepthClipEnable = cull == D3D12_CULL_MODE_NONE ? TRUE : FALSE;
        d.DepthStencilState.DepthEnable = func != D3D12_COMPARISON_FUNC_ALWAYS ? TRUE : FALSE;
        d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        d.DepthStencilState.DepthFunc = func;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.NumRenderTargets = targets;
        for (UINT i = 0; i < targets; ++i) d.RTVFormats[i] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        d.SampleDesc.Count = 1;
        return SUCCEEDED(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out)));
    };
    constexpr UINT8 rgb = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
    const auto over = [&](D3D12_BLEND source) {
        D3D12_RENDER_TARGET_BLEND_DESC t{};
        t.BlendEnable = TRUE;
        t.SrcBlend = source;
        t.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        t.SrcBlendAlpha = D3D12_BLEND_ZERO;
        t.DestBlendAlpha = D3D12_BLEND_ONE;
        t.BlendOp = t.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        t.RenderTargetWriteMask = rgb;
        return t;
    };
    D3D12_BLEND_DESC premultiplied{}, marks{}, wet{};
    premultiplied.RenderTarget[0] = over(D3D12_BLEND_ONE);
    marks.IndependentBlendEnable = wet.IndependentBlendEnable = TRUE;
    for (int i = 0; i < 3; ++i) marks.RenderTarget[i] = over(D3D12_BLEND_SRC_ALPHA);
    // Soot and dust are dull on polished stone as well: they lead its reflectance towards the blend factor, which is B3Dull,
    // and its roughness towards 1
    marks.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_BLEND_FACTOR;
    marks.RenderTarget[1].SrcBlendAlpha = D3D12_BLEND_ONE;
    for (int i = 0; i < 2; ++i) {
        marks.RenderTarget[i].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        marks.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    wet.RenderTarget[0].RenderTargetWriteMask = wet.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALPHA;
    // Particles leave in the picture's alpha how new a pixel is
    D3D12_BLEND_DESC particles = premultiplied, alpha_only{};
    particles.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC1_ALPHA;
    particles.RenderTarget[0].SrcBlendAlpha = particles.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
    particles.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_MAX;
    particles.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    alpha_only.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALPHA;
    return make("FxFullVS", "FxZeroPS", 1u, alpha_only, D3D12_CULL_MODE_NONE, D3D12_COMPARISON_FUNC_ALWAYS, pso_zero_) &&
           make("FxQuadVS", "FxQuadPS", 1u, particles, D3D12_CULL_MODE_NONE, D3D12_COMPARISON_FUNC_LESS_EQUAL, pso_quads_) &&
           make("FxDecalVS", "FxDecalPS", 4u, marks, D3D12_CULL_MODE_FRONT, D3D12_COMPARISON_FUNC_GREATER_EQUAL, pso_marks_) &&
           make("FxDecalVS", "FxWetPS", 4u, wet, D3D12_CULL_MODE_FRONT, D3D12_COMPARISON_FUNC_GREATER_EQUAL, pso_wet_) &&
           make("FxPersonVS", "FxShadePS", 1u, premultiplied, D3D12_CULL_MODE_FRONT, D3D12_COMPARISON_FUNC_ALWAYS, pso_shade_);
}

void Dx12TcFx::LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                          std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level) {
    if (!level.tc_fx) return;
    CreateTexture2DFromTextureData(device, cmd, descs, staging, level.tc_fx->sheet, sheet_);
    CreateTexture2DFromTextureData(device, cmd, descs, staging, level.tc_fx->normal_sheet, normals_);
}

void Dx12TcFx::ReleaseLevel(Dx12DescriptorManager& descs) {
    sheet_.Release(descs);
    normals_.Release(descs);
    active_ = false;
}

void Dx12TcFx::Shutdown() {
    pso_quads_.Reset();
    pso_zero_.Reset();
    pso_marks_.Reset();
    pso_wet_.Reset();
    pso_shade_.Reset();
}

void Dx12TcFx::BeginFrame(Dx12Context& ctx, Dx12DescriptorManager& descs, FrameContext& fc, uint32_t slot, const RenderFrameData& frame,
                           const std::function<uint32_t(int32_t)>& level_texture) {
    const TcFxFrame& f = frame.fx;
    slot_ = slot % kFrameCount;
    quad_count_ = mark_count_ = person_count_ = 0u;
    active_ = ((f.active || f.guest) && sheet_.valid() && normals_.valid()) || f.people_only;
    if (!active_) return;
    const auto upload = [&](Table table, const void* rows, size_t count, uint32_t stride) -> uint8_t* {
        if (count == 0u) return nullptr;
        // A view starts at a whole number of rows
        const UploadAllocation up = fc.AllocUpload((count + 1u) * stride, 16u);
        uint32_t& srv = srv_[slot_][table];
        if (srv == kInvalidDescriptor) srv = descs.AllocBindless();
        if (!up.cpu_ptr || srv == kInvalidDescriptor) return nullptr;
        const uint64_t first = (up.offset + stride - 1u) / stride;
        uint8_t* to = static_cast<uint8_t*>(up.cpu_ptr) + (first * stride - up.offset);
        std::memcpy(to, rows, count * stride);
        D3D12_SHADER_RESOURCE_VIEW_DESC v{};
        v.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        v.Buffer.FirstElement = first;
        v.Buffer.NumElements = static_cast<UINT>(count);
        v.Buffer.StructureByteStride = stride;
        ctx.Device()->CreateShaderResourceView(fc.upload_heap.Get(), &v, descs.BindlessCpu(srv));
        return to;
    };
    if (upload(Quads, f.quads.data(), f.quads.size(), sizeof(TcFxQuad))) quad_count_ = static_cast<uint32_t>(f.quads.size());
    if (upload(Balls, f.balls.data(), f.balls.size(), sizeof(TcFxBall)) && upload(People, f.people.data(), f.people.size(), sizeof(TcFxPerson))) {
        person_count_ = static_cast<uint32_t>(f.people.size());
    }
    std::vector<TcFxDecalBox> marks;
    marks.reserve(f.decals.size());
    const auto place = [&](int32_t t) {
        const uint32_t s = t >= 0 ? level_texture(t) : 0u;
        return s != 0u ? static_cast<int32_t>(s) : -1;
    };
    for (const TcFxDecalBox& d : f.decals) {
        TcFxDecalBox m = d;
        m.texture = place(d.texture);
        m.normals = place(d.normals);
        m.extra = place(d.extra);
        if (m.texture >= 0) marks.push_back(m);
    }
    if (upload(Marks, marks.data(), marks.size(), sizeof(TcFxDecalBox))) mark_count_ = static_cast<uint32_t>(marks.size());
}

void Dx12TcFx::Push(ID3D12GraphicsCommandList* cmd, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t p[4] = { a, b, c, d };
    cmd->SetGraphicsRoot32BitConstants(2, 4, p, 0);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void Dx12TcFx::DrawMarks(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv) {
    if (!HasMarks()) return;
    Push(cmd, srv_[slot_][Marks], 0u, 0u, depth_srv);
    constexpr float dull[4] = { 0.0f, 0.0f, 0.0f, -1.75f }; // B3Dull
    cmd->OMSetBlendFactor(dull);
    cmd->SetPipelineState(pso_marks_.Get());
    cmd->DrawInstanced(36, mark_count_, 0, 0);
    cmd->SetPipelineState(pso_wet_.Get());
    cmd->DrawInstanced(36, mark_count_, 0, 0);
}

void Dx12TcFx::DrawShade(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv, uint32_t tags_srv) {
    if (!active_ || person_count_ == 0u) return;
    Push(cmd, srv_[slot_][People], srv_[slot_][Balls], tags_srv, depth_srv);
    cmd->SetPipelineState(pso_shade_.Get());
    cmd->DrawInstanced(36, person_count_, 0, 0);
}

void Dx12TcFx::DrawParticles(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv) {
    if (!active_) return;
    cmd->SetPipelineState(pso_zero_.Get());
    cmd->DrawInstanced(3, 1, 0, 0);
    if (quad_count_ == 0u) return;
    Push(cmd, srv_[slot_][Quads], sheet_.srv_index, normals_.srv_index, depth_srv);
    cmd->SetPipelineState(pso_quads_.Get());
    cmd->DrawInstanced(6, quad_count_, 0, 0);
}

} // namespace turncoat::render::dx12
