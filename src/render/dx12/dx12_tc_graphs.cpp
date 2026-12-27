#include "dx12_tc_graphs.h"

#include "../../core/tc_graph_data.h"
#include "../../core/user_paths.h"
#include "../tc_look.h"
#include "../tc_graph_hlsl.h"
#include "../tc_ground_hlsl.h"
#include "dx12_level_upload.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace turncoat::render::dx12 {

namespace {

constexpr uint32_t kHeadRows = 4u; // colour bits and texture numbers, then the numbers of the material

constexpr const char* kTableHLSL = R"HLSL(
uint4 B3GraphRow(uint i)
{
    StructuredBuffer<uint4> rows = ResourceDescriptorHeap[asuint(gPush.f0.x)];
    return rows[gPush.p2 + i];
}
float4 B3GraphTex(uint k, float2 uv)
{
    Texture2D<float4> t = ResourceDescriptorHeap[B3GraphRow((k + 1u) >> 2)[(k + 1u) & 3u]];
    return B3GraphColor(t.Sample(SampAniso16xWrap(), uv), B3GraphRow(0u).x >> k);
}
float4 B3GraphTexHeld(uint k, float2 uv)
{
    Texture2D<float4> t = ResourceDescriptorHeap[B3GraphRow((k + 1u) >> 2)[(k + 1u) & 3u]];
    return B3GraphColor(t.Sample(SampAniso16xClamp(), uv), B3GraphRow(0u).x >> k);
}
// For vertex shaders: colours of a hand's breadth, but every value of a mask
float4 B3GraphTexAt(uint k, float2 uv, float mip)
{
    Texture2D<float4> t = ResourceDescriptorHeap[B3GraphRow((k + 1u) >> 2)[(k + 1u) & 3u]];
    return B3GraphColor(t.SampleLevel(SampLinearWrap(), uv, mip), B3GraphRow(0u).x >> k);
}
float4 B3GraphTexSlope(uint k, float2 uv, float2 dx, float2 dy)
{
    Texture2D<float4> t = ResourceDescriptorHeap[B3GraphRow((k + 1u) >> 2)[(k + 1u) & 3u]];
    return B3GraphColor(t.SampleGrad(SampAniso16xWrap(), uv, dx, dy), B3GraphRow(0u).x >> k);
}
#define GC(n) asfloat(B3GraphRow(4u + n))
)HLSL";

constexpr const char* kGraphPS = R"HLSL(
struct B3GraphV2P
{
    MeshPSIn m;
    float4 color : TEXCOORD7;
    float2 uv1   : TEXCOORD8;
};

B3GraphV2P TcGraphVS(MeshVSIn v, uint4 extra : BONEINDICES, float4 color : BONEWEIGHTS, uint inst : SV_InstanceID)
{
    B3GraphV2P o;
    o.m = StaticMeshVS(v, inst);
    bool own = gPush.p3 != 0u;
    o.color = own ? color : float4(1.0, 1.0, 1.0, 1.0);
    o.uv1 = own ? f16tof32(extra.xz | (extra.yw << 8)) : v.uv;
    return o;
}

#ifdef B3_GRAPH_GLASS
float4 TcGraphPS(B3GraphV2P i, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    float3 n = normalize(isFrontFace ? i.m.wnrm : -i.m.wnrm);
    return B3GraphSeeThrough(B3GraphInput(i.m.wpos, n, i.m.uv0, i.uv1, i.color, gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w), i.m.wpos);
}
#elif defined(B3_GRAPH_GROUND)
struct B3GroundV2P
{
    TerrainPSIn t;
    float burnt : TEXCOORD5;
};

B3GroundV2P TcGroundVS(TerrainVSIn v)
{
    B3GroundV2P o;
    o.t = TerrainVS(v);
    o.burnt = saturate(length(v.normal) - 1.0);
    return o;
}

GBufferOut TcGraphPS(B3GroundV2P i)
{
    float3 geomN = normalize(i.t.wnrm);
    B3GraphIn g = B3GraphInput(i.t.wpos, geomN, i.t.uv, i.t.uv, float4(i.burnt, 0.0, 0.0, 1.0), gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w);
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);
    GBufferOut o;
    o.albedo_metallic  = float4(m.albedo, m.metallic);
    o.normal_roughness = float4(m.N * 0.5 + 0.5, m.rough);
    o.emissive_flags   = float4(-m.albedo * B3Ambient(B3Ground(i.t.wpos, m.N), m.N, i.t.wpos) - 1e-5, 0.0);
    o.velocity_geomN   = float4(ComputeMotionVel(i.t.cur_unjit, i.t.prev_unjit), OctEncode(geomN));
    return o;
}
#elif defined(B3_GRAPH_SCATTER)
struct B3ScatterV2P
{
    TerrainPSIn t;
    float4 far0 : TEXCOORD5;
    float4 far1 : TEXCOORD6;
};

B3ScatterV2P TcScatterVS(TerrainVSIn v, float4 place : PLACE, float4 shape : SHAPE)
{
    B3ScatterV2P o;
    float3 up, n = v.normal;
    v.pos = B3ScatterPlace(v.pos, n, place, shape, gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w, up);
    v.normal = n;
    o.t = TerrainVS(v);
    B3ScatterGround(v.pos, up, o.far0, o.far1);
    return o;
}

GBufferOut TcGraphPS(B3ScatterV2P i)
{
    float3 geomN = normalize(i.t.wnrm);
    B3GraphIn g = B3GraphInput(i.t.wpos, geomN, i.t.uv, i.t.uv, float4(0.0, 0.0, 0.0, 1.0), gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w);
    g_far0 = i.far0;
    g_far1 = i.far1;
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);
    GBufferOut o;
    o.albedo_metallic  = float4(m.albedo, m.metallic);
    o.normal_roughness = float4(m.N * 0.5 + 0.5, m.rough);
    o.emissive_flags   = float4(-m.albedo * B3Ambient(B3Ground(i.t.wpos, m.N), m.N, i.t.wpos) - 1e-5, 0.0);
    o.velocity_geomN   = float4(ComputeMotionVel(i.t.cur_unjit, i.t.prev_unjit), OctEncode(m.N));
    return o;
}
#else
GBufferOut TcGraphPS(B3GraphV2P i, bool isFrontFace : SV_IsFrontFace)
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    GpuObjectDraw obj = objs[i.m.obj_idx];
    float3 geomN = normalize(isFrontFace ? i.m.wnrm : -i.m.wnrm);
    B3GraphIn g = B3GraphInput(i.m.wpos, geomN, i.m.uv0, i.uv1, i.color, gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w);
    uint light = obj.skin_data.z == 0u ? (obj.skin_data.w & 0x7FFFFFFFu) : 0u; // 1 + its baked light
#ifdef B3_GRAPH_WALLS
    B3GraphWall(g, light);
#endif
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);

    // Soot of damaged buildings
    if (obj.mat_params.w >= 2.5 && obj.mat_params.w < 3.5)
    {
        float damage = saturate(obj.color_tint.a);
        if (damage > 0.10)
        {
            float soot = Fbm2D(i.m.wpos.xz * 0.38 + i.m.wpos.yy * 0.45);
            m.albedo = lerp(m.albedo, float3(0.05, 0.048, 0.045), saturate(damage * soot * 1.25));
        }
    }

    // Baked light and glow go to the lighting pass as a negative emission
    float3 lit = m.albedo * B3Ambient(B3BakedOn(obj, i.m.uv1_meta, i.m.wpos, m.N), m.N, i.m.wpos);
#ifdef B3_GRAPH_GLOWS
    B3GraphGlow(g, o0, o1, o2);
    lit += max(o0.rgb, 0.0) * (light != 0u && B3LampLit(light - 1u) ? B3LampOn(light - 1u) : B3Power(i.m.wpos).y);
#endif
    GBufferOut o;
    o.albedo_metallic  = float4(m.albedo, m.metallic);
    o.normal_roughness = float4(m.N * 0.5 + 0.5, m.rough);
    o.emissive_flags   = float4(-lit - 1e-5, m.kind == 3u ? 0.50 : 0.10);
    o.velocity_geomN   = float4(ComputeMotionVel(i.m.cur_unjit, i.m.prev_unjit), OctEncode(geomN));
    return o;
}
#endif
)HLSL";

// A stain on a wall is lit like the wall; the shadows and the shade of what lies under it are its own
constexpr const char* kFilmPS = R"HLSL(
struct B3GraphV2P
{
    MeshPSIn m;
    float4 color : TEXCOORD7;
    float2 uv1   : TEXCOORD8;
};

float4 TcGraphPS(B3GraphV2P i, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    GpuObjectDraw obj = objs[i.m.obj_idx];
    float3 geomN = normalize(isFrontFace ? i.m.wnrm : -i.m.wnrm);
    float4 o0, o1, o2;
    B3GraphSurface(B3GraphInput(i.m.wpos, geomN, i.m.uv0, i.uv1, i.color, gFrame.gCamPosTime.xyz, gFrame.gCamPosTime.w), o0, o1, o2);
    float a = saturate(o1.w);
    if (g_cut || a < 0.004) discard;
    B3GraphSurf m = B3GraphReadFilm(o0, o1, geomN);
    Texture2D<float4> rtTex = ResourceDescriptorHeap[gFrame.gBindlessB.z];
    float4 rt = rtTex.Load(int3(i.m.sv_pos.xy, 0));
    B3Surface s;
    s.pos = i.m.wpos;
    s.N = m.N;
    s.V = normalize(gFrame.gCamPosTime.xyz - i.m.wpos);
    s.albedo = m.albedo;
    s.metallic = m.metallic;
    s.rough = m.rough;
    s.ao = rt.r;
    s.sun = rt.a * B3CloudShadow(i.m.wpos);
    s.baked = B3BakedOn(obj, i.m.uv1_meta, i.m.wpos, m.N);
    s.kind = 0u;
    s.warm = 0.0;
    return float4(B3Fog(B3Light(s), i.m.wpos) * a, a);
}
)HLSL";

TextureData OneColor(uint8_t r, uint8_t g, uint8_t b) {
    TextureData t;
    t.width = t.height = t.mip_count = 1u;
    t.format = TextureFormat::RGBA8;
    t.data = { r, g, b, 255u };
    t.mips.push_back({ 1u, 1u, 4u, 4u, 0u, 4u });
    return t;
}

} // namespace

std::string Dx12TcGraphs::Source(const std::string& base, const std::string& frame, const TcGraphCode& code, bool vertex) {
    std::string s = base;
    if (code.glows) s += "#define B3_GRAPH_GLOWS 1\n";
    if (code.glass && !code.film) s += "#define B3_GRAPH_GLASS 1\n";
    if (code.ground) s += "#define B3_GRAPH_GROUND 1\n";
    if (code.scatter) s += "#define B3_GRAPH_SCATTER 1\n";
    if (code.walls) s += "#define B3_GRAPH_WALLS 1\n";
    s += frame;
    if (code.ground || code.scatter) s += kTcGroundHLSL;
    s += kTableHLSL;
    for (uint32_t k = 0u; k < TcGraphMaterial::kMaxTextures; ++k) {
        const std::string n = std::to_string(k);
        if (vertex) {
            s += "#define GTEX" + n + "(uv) B3GraphTexAt(" + n + "u, uv, 3.0)\n#define GTEX" + n + "C(uv) B3GraphTexAt(" + n + "u, uv, 0.0)\n";
            continue;
        }
        s += "#define GTEX" + n + "(uv) B3GraphTex(" + n + "u, uv)\n#define GTEX" + n + "C(uv) B3GraphTexHeld(" + n + "u, uv)\n#define GTEX" + n + "G(uv, dx, dy) B3GraphTexSlope(" + n + "u, uv, dx, dy)\n";
    }
    return code.film ? s + kTcFilmHLSL + code.text + kFilmPS : s + code.text + kGraphPS;
}

void Dx12TcGraphs::Stop() {
    stop_ = true;
    for (std::thread& t : workers_) if (t.joinable()) t.join();
    workers_.clear();
    for (size_t i = 0u; i < code_count_ * 2u; ++i) if (ID3D12PipelineState* p = pipelines_[i].exchange(nullptr)) p->Release();
    code_count_ = 0u;
    pipelines_.reset();
    rows_.clear();
    code_of_.clear();
    data_.reset();
}

void Dx12TcGraphs::ReleaseLevel(Dx12DescriptorManager& descs) {
    Stop();
    table_.Release(descs);
    nothing_.Release(descs);
    for (Dx12Texture& t : plain_) t.Release(descs);
}

void Dx12TcGraphs::LoadLevel(ID3D12Device* device, ID3D12RootSignature* root, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                              std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level, const std::string& base,
                              const std::function<uint32_t(int32_t texture)>& picture) {
    Stop();
    if (!level.tc_graphs || level.tc_graphs->codes.empty()) return;
    data_ = level.tc_graphs;
    base_ = base;
    frame_ = TcGraphFrame(data_->middle_x, data_->middle_z);
    CreateTexture2DFromTextureData(device, cmd, descs, staging, OneColor(255u, 255u, 255u), plain_[0]);
    CreateTexture2DFromTextureData(device, cmd, descs, staging, OneColor(128u, 128u, 255u), plain_[1]);
    CreateTexture2DFromTextureData(device, cmd, descs, staging, OneColor(0u, 0u, 0u), plain_[2]);
    const uint32_t zeros[4] = {};
    CreateDefaultBufferWithData(device, cmd, staging, zeros, sizeof(zeros), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, nothing_);

    std::vector<std::array<uint32_t, 4>> table;
    for (const TcGraphMaterial& m : data_->materials) {
        rows_.push_back(static_cast<uint32_t>(table.size()));
        code_of_.push_back(m.code);
        std::array<uint32_t, 4u * kHeadRows> head{};
        head[0] = m.colors;
        for (uint32_t k = 0u; k < TcGraphMaterial::kMaxTextures; ++k) {
            const int32_t t = k < m.texture_count ? m.textures[k] : TcGraphMaterial::kWhite;
            uint32_t srv = t >= 0 ? picture(t) : 0u;
            if (srv == 0u) srv = plain_[t == TcGraphMaterial::kFlat ? 1u : t == TcGraphMaterial::kBlack ? 2u : 0u].srv_index;
            head[k + 1u] = srv;
        }
        for (uint32_t r = 0u; r < kHeadRows; ++r) table.push_back({ head[4u * r], head[4u * r + 1u], head[4u * r + 2u], head[4u * r + 3u] });
        for (const Vec4& n : m.numbers) {
            std::array<uint32_t, 4> row{};
            std::memcpy(row.data(), &n, 16u);
            table.push_back(row);
        }
    }
    CreateStructuredBufferWithData(device, cmd, descs, staging, table.data(), static_cast<uint32_t>(table.size()), 16u, table_);

    code_count_ = data_->codes.size();
    pipelines_ = std::make_unique<std::atomic<ID3D12PipelineState*>[]>(code_count_ * 2u);
    for (size_t i = 0u; i < code_count_ * 2u; ++i) pipelines_[i] = nullptr;
    turn_.Begin(code_count_);
    done_ = 0u;
    stop_ = false;
    const std::string folder = (UserCacheRoot() / "shaders_dx12").string();
    const auto t0 = std::chrono::steady_clock::now();
    auto work = [this, folder, t0, dev = ComPtr<ID3D12Device>(device), sig = ComPtr<ID3D12RootSignature>(root)] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        Dx12ShaderCompiler compiler;
        std::string err;
        if (!compiler.Init(folder, &err)) return;
        ShaderBytecode vs;
        TcGraphCode nothing;
        nothing.glass = true;
        nothing.text = "void B3GraphGlass(B3GraphIn g, out float4 o0, out float4 o1, out float4 o2) { o0 = float4(0.0, 0.0, 0.0, 0.0); o1 = o0; o2 = o0; }\n";
        const std::string plain = Source(base_, frame_, nothing, false);
        if (!compiler.CompileSM66(plain.c_str(), plain.size(), "TcGraphVS", "vs_6_6", {}, vs, &err)) {
            std::printf("[DX12] %.300s\n", err.c_str());
            return;
        }
        for (;;) {
            const size_t i = turn_.Next();
            if (stop_ || i >= code_count_) return;
            const TcGraphCode& code = data_->codes[i];
            const std::string text = Source(base_, frame_, code, false), vs_text = code.scatter ? Source(base_, frame_, code, true) : text;
            const bool own = code.ground || code.scatter; // vertex shader and layout
            ShaderBytecode ps, own_vs;
            err.clear();
            if (compiler.CompileSM66(text.c_str(), text.size(), "TcGraphPS", "ps_6_6", {}, ps, &err) &&
                (!own || compiler.CompileSM66(vs_text.c_str(), vs_text.size(), code.scatter ? "TcScatterVS" : "TcGroundVS", "vs_6_6", {}, own_vs, &err))) {
                static const D3D12_INPUT_ELEMENT_DESC layout[] = {
                    { "POSITION",    0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                    { "NORMAL",      0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                    { "TEXCOORD",    0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                    { "TANGENT",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                    { "BONEINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      1, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
                    { "BONEWEIGHTS", 0, DXGI_FORMAT_R8G8B8A8_UNORM,     1, 4,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
                };
                static const D3D12_INPUT_ELEMENT_DESC strewn[] = {
                    layout[0], layout[1], layout[2],
                    { "PLACE",       0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
                    { "SHAPE",       0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 }
                };
                D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                pd.pRootSignature = sig.Get();
                pd.VS = own ? own_vs.AsD3D12() : vs.AsD3D12();
                pd.PS = ps.AsD3D12();
                pd.SampleMask = UINT_MAX;
                pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                pd.RasterizerState.DepthClipEnable = TRUE;
                pd.DepthStencilState.DepthEnable = TRUE;
                pd.DepthStencilState.DepthWriteMask = code.glass ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL;
                pd.DepthStencilState.DepthFunc = code.glass ? D3D12_COMPARISON_FUNC_LESS_EQUAL : D3D12_COMPARISON_FUNC_LESS;
                pd.InputLayout = code.scatter ? D3D12_INPUT_LAYOUT_DESC{ strewn, 5u } : D3D12_INPUT_LAYOUT_DESC{ layout, code.ground ? 3u : 6u };
                pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                pd.NumRenderTargets = code.glass ? 1u : 4u;
                for (uint32_t k = 0u; k < pd.NumRenderTargets; ++k) {
                    pd.RTVFormats[k] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    pd.BlendState.RenderTarget[k].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                }
                if (code.glass) {
                    D3D12_RENDER_TARGET_BLEND_DESC& b = pd.BlendState.RenderTarget[0];
                    b.BlendEnable = TRUE;
                    b.SrcBlend = b.SrcBlendAlpha = D3D12_BLEND_ONE;
                    b.DestBlend = b.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                    b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                }
                pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
                pd.SampleDesc.Count = 1u;
                for (uint32_t both = 0u; both < 2u; ++both) {
                    pd.RasterizerState.CullMode = both ? D3D12_CULL_MODE_NONE : D3D12_CULL_MODE_BACK;
                    if (both && code.ground) {
                        pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
                        pd.RasterizerState.DepthBias = -48;
                        pd.RasterizerState.SlopeScaledDepthBias = -1.2f;
                        pd.RasterizerState.DepthBiasClamp = -0.002f;
                    }
                    ComPtr<ID3D12PipelineState> pso;
                    if (SUCCEEDED(dev->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso)))) pipelines_[2u * i + both] = pso.Detach();
                }
            } else {
                std::printf("[DX12] %.300s\n", err.c_str());
            }
            if (++done_ < code_count_) continue;
            uint32_t ready = 0u;
            for (size_t k = 0u; k < code_count_; ++k) ready += pipelines_[2u * k] ? 1u : 0u;
            std::printf("[DX12] %u of %zu material shaders of the level ready after %.1f s\n", ready, code_count_,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            std::fflush(stdout);
            const std::lock_guard<std::mutex> lock(mutex_);
            all_done_.notify_all();
        }
    };
    const uint32_t threads = std::clamp(std::thread::hardware_concurrency(), 4u, 34u) - 2u;
    for (uint32_t t = 0u; t < std::min<uint32_t>(threads, static_cast<uint32_t>(code_count_)); ++t) workers_.emplace_back(work);
    for (const auto since = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - since < std::chrono::milliseconds(1200);) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (all_done_.wait_for(lock, std::chrono::milliseconds(60), [&] { return done_ >= code_count_; })) break;
        }
        if (Dx12LevelUpload* upload = Dx12LevelUpload::Here()) upload->Breathe();
    }
}

} // namespace turncoat::render::dx12
