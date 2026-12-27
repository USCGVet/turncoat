#include "dx11_tc_graphs.h"

#include "../core/tc_graph_data.h"
#include "../core/load_progress.h"
#include "tc_graph_hlsl.h"
#include "tc_ground_hlsl.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace turncoat::render {

namespace {

constexpr UINT kFirstTexture = 40u;
constexpr UINT kNumbers = 6u;
constexpr size_t kMaxNumbers = 48u;

constexpr const char* kGraphPS = R"HLSL(
#ifdef B3_GRAPH_GLASS
float4 TcGraphPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float3 n = normalize(isFrontFace ? i.normal : -i.normal);
    return B3GraphSeeThrough(B3GraphInput(i.worldPos, n, i.uv, i.detailInfo.xy, float4(i.localPos, i.detailInfo.z), gCamPosTime.xyz, gCamPosTime.w), i.worldPos);
}
#elif defined(B3_GRAPH_GROUND)
struct B3GroundV2P
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normal   : TEXCOORD1;
    float3 uv       : TEXCOORD2; // z = how burnt
};

B3GroundV2P TcGroundVS(float3 pos : POSITION, float3 normal : NORMAL, float2 uv : TEXCOORD0)
{
    B3GroundV2P o;
    float len = length(normal);
    o.worldPos = pos;
    o.normal = normal / max(len, 1e-4);
    o.uv = float3(uv, saturate(len - 1.0));
    o.pos = mul(float4(pos, 1.0), gViewProj);
    return o;
}

B3Out TcGraphPS(B3GroundV2P i)
{
    B3SetDither(i.pos.xy);
    b3Seen = true;
    float3 geomN = normalize(i.normal);
    B3GraphIn g = B3GraphInput(i.worldPos, geomN, i.uv.xy, i.uv.xy, float4(i.uv.z, 0.0, 0.0, 1.0), gCamPosTime.xyz, gCamPosTime.w);
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);
    float4 baked = B3Ground(i.worldPos, m.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, m.N)) shadow = B3SunOn(i.worldPos, geomN, 0u, gShadowMap, gShadowSamp);
    float3 c = B3Lit(i.worldPos, m.N, normalize(gCamPosTime.xyz - i.worldPos), m.albedo, m.metallic, m.rough, 1.0, shadow, baked, 0u);
    return B3Put(float4(B3Fog(c, i.worldPos), 1.0), i.worldPos, m.N, m.rough, true);
}
#elif defined(B3_GRAPH_SCATTER)
struct B3ScatterV2P
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normal   : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float4 far0     : TEXCOORD3;
    float4 far1     : TEXCOORD4;
};

B3ScatterV2P TcScatterVS(float3 pos : POSITION, float3 normal : NORMAL, float2 uv : TEXCOORD0, float4 place : PLACE, float4 shape : SHAPE)
{
    B3ScatterV2P o;
    float3 up;
    o.normal = normal;
    o.worldPos = B3ScatterPlace(pos, o.normal, place, shape, gCamPosTime.xyz, gCamPosTime.w, up);
    o.uv = uv;
    B3ScatterGround(o.worldPos, up, o.far0, o.far1);
    o.pos = mul(float4(o.worldPos, 1.0), gViewProj);
    return o;
}

B3Out TcGraphPS(B3ScatterV2P i)
{
    B3SetDither(i.pos.xy);
    b3Seen = true;
    float3 geomN = normalize(i.normal);
    B3GraphIn g = B3GraphInput(i.worldPos, geomN, i.uv, i.uv, float4(0.0, 0.0, 0.0, 1.0), gCamPosTime.xyz, gCamPosTime.w);
    g_far0 = i.far0;
    g_far1 = i.far1;
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);
    float4 baked = B3Ground(i.worldPos, m.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, m.N)) shadow = SampleShadowCSM(i.worldPos, m.N, gShadowMap, gShadowSamp);
    float3 c = B3Lit(i.worldPos, m.N, normalize(gCamPosTime.xyz - i.worldPos), m.albedo, m.metallic, m.rough, 1.0, shadow, baked, 0u);
    return B3Put(float4(B3Fog(c, i.worldPos), 1.0), i.worldPos, m.N, m.rough, true);
}
#else
B3Out TcGraphPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace)
{
    B3SetDither(i.pos.xy);
    b3Seen = true;
    float3 geomN = normalize(isFrontFace ? i.normal : -i.normal);
    B3GraphIn g = B3GraphInput(i.worldPos, geomN, i.uv, i.detailInfo.xy, float4(i.localPos, i.detailInfo.z), gCamPosTime.xyz, gCamPosTime.w);
#ifdef B3_GRAPH_WALLS
    B3GraphWall(g, (uint)(i.light + 0.5));
#endif
    float4 o0, o1, o2;
    B3GraphSurface(g, o0, o1, o2);
    if (g_cut) discard;
    B3GraphSurf m = B3GraphRead(o0, o1, o2, geomN);

    // Soot of damaged buildings; the renderer passes the damage as tint.w = -1 - damage
    float damage = i.tint.w < -1.001 ? saturate(-(i.tint.w + 1.0)) : 0.0;
    if (damage > 0.10)
    {
        float soot = Fbm4(i.worldPos.xz * 0.38 + i.worldPos.yy * 0.45);
        m.albedo = lerp(m.albedo, float3(0.05, 0.048, 0.045), saturate(damage * soot * 1.25));
    }

    float4 baked = B3BakedOn(i, m.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, m.N)) shadow = B3SunOn(i.worldPos, geomN, m.kind, gShadowMap, gShadowSamp);
    float3 c = B3Lit(i.worldPos, m.N, normalize(gCamPosTime.xyz - i.worldPos), m.albedo, m.metallic, m.rough, 1.0, shadow, baked, m.kind);
#ifdef B3_GRAPH_GLOWS
    B3GraphGlow(g, o0, o1, o2);
    c += max(o0.rgb, 0.0) * (i.light > 0.5 && B3LampLit((uint)(i.light + 0.5) - 1u) ? B3LampOn((uint)(i.light + 0.5) - 1u) : B3Power(i.worldPos).y);
#endif
    return B3Put(float4(B3Fog(c, i.worldPos), 1.0), i.worldPos, m.N, m.rough, true);
}
#endif
)HLSL";

constexpr const char* kFilmPS = R"HLSL(
float4 TcGraphPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float3 geomN = normalize(isFrontFace ? i.normal : -i.normal);
    float4 o0, o1, o2;
    B3GraphSurface(B3GraphInput(i.worldPos, geomN, i.uv, i.detailInfo.xy, float4(i.localPos, i.detailInfo.z), gCamPosTime.xyz, gCamPosTime.w), o0, o1, o2);
    float a = saturate(o1.w);
    if (g_cut || a < 0.004) discard;
    B3GraphSurf m = B3GraphReadFilm(o0, o1, geomN);
    float4 baked = B3BakedOn(i, m.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, m.N)) shadow = B3SunOn(i.worldPos, geomN, 0u, gShadowMap, gShadowSamp);
    float3 c = B3Lit(i.worldPos, m.N, normalize(gCamPosTime.xyz - i.worldPos), m.albedo, m.metallic, m.rough, 1.0, shadow, baked, 0u);
    return float4(B3Fog(c, i.worldPos) * a, a);
}
)HLSL";

} // namespace

std::string Dx11TcGraphs::Source(const std::string& base, const std::string& frame, const TcGraphCode& code, bool vertex) {
    std::string s = base;
    if (code.glows) s += "#define B3_GRAPH_GLOWS 1\n";
    if (code.glass && !code.film) s += "#define B3_GRAPH_GLASS 1\n";
    if (code.ground) s += "#define B3_GRAPH_GROUND 1\n";
    if (code.scatter) s += "#define B3_GRAPH_SCATTER 1\n";
    if (code.walls) s += "#define B3_GRAPH_WALLS 1\n";
    s += frame;
    if (code.ground || code.scatter) s += kTcGroundHLSL;
    s += "SamplerState b3GraphHeld : register(s1);\ncbuffer B3GraphCB : register(b6) { uint4 gGraphInfo; float4 gGraphNumbers[" + std::to_string(kMaxNumbers) + "]; };\n#define GC(n) gGraphNumbers[n]\n";
    for (uint32_t k = 0u; k < TcGraphMaterial::kMaxTextures; ++k) {
        const std::string n = std::to_string(k);
        s += "Texture2D<float4> gGraphTex" + n + " : register(t" + std::to_string(kFirstTexture + k) + ");\n";
        if (vertex) { // colours of a hand's breadth, but every value of a mask
            s += "#define GTEX" + n + "(uv) B3GraphColor(gGraphTex" + n + ".SampleLevel(gAnisoWrap, uv, 3.0), gGraphInfo.x >> " + n + "u)\n#define GTEX" + n +
                 "C(uv) B3GraphColor(gGraphTex" + n + ".SampleLevel(gAnisoWrap, uv, 0.0), gGraphInfo.x >> " + n + "u)\n";
            continue;
        }
        s += "#define GTEX" + n +
             "(uv) B3GraphColor(gGraphTex" + n + ".Sample(gAnisoWrap, uv), gGraphInfo.x >> " + n + "u)\n#define GTEX" + n +
             "C(uv) B3GraphColor(gGraphTex" + n + ".Sample(b3GraphHeld, uv), gGraphInfo.x >> " + n + "u)\n#define GTEX" + n +
             "G(uv, dx, dy) B3GraphColor(gGraphTex" + n + ".SampleGrad(gAnisoWrap, uv, dx, dy), gGraphInfo.x >> " + n + "u)\n";
    }
    return code.film ? s + kTcFilmHLSL + code.text + kFilmPS : s + code.text + kGraphPS;
}

void Dx11TcGraphs::Stop() {
    stop_ = true;
    for (std::thread& t : workers_) if (t.joinable()) t.join();
    workers_.clear();
    for (size_t i = 0u; i < shader_count_; ++i) if (ID3D11PixelShader* p = shaders_[i].exchange(nullptr)) p->Release();
    for (std::atomic<ID3D11VertexShader*>* v : { &ground_vs_, &scatter_vs_ }) if (ID3D11VertexShader* p = v->exchange(nullptr)) p->Release();
    if (ID3D11InputLayout* p = scatter_layout_.exchange(nullptr)) p->Release();
    shader_count_ = 0u;
    shaders_.reset();
    materials_.clear();
    data_.reset();
    bound_ = nullptr;
}

void Dx11TcGraphs::LoadLevel(ID3D11Device* device, const LoadedLevel& level, const std::string& base, const Compile& compile, const Picture& picture) {
    Stop();
    if (!level.tc_graphs || level.tc_graphs->codes.empty()) return;
    data_ = level.tc_graphs;
    base_ = base;
    frame_ = TcGraphFrame(data_->middle_x, data_->middle_z);
    for (const TcGraphMaterial& m : data_->materials) {
        Material g;
        g.code = m.code;
        for (uint32_t k = 0u; k < m.texture_count; ++k) g.textures.push_back(picture(m.textures[k]));
        struct { uint32_t info[4]; Vec4 numbers[kMaxNumbers]; } cb{};
        cb.info[0] = m.colors;
        for (size_t k = 0u; k < std::min(m.numbers.size(), kMaxNumbers); ++k) cb.numbers[k] = m.numbers[k];
        const size_t used = 1u + std::clamp<size_t>(m.numbers.size(), 1u, kMaxNumbers);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(used * 16u);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        const D3D11_SUBRESOURCE_DATA init{ &cb, 0u, 0u };
        device->CreateBuffer(&bd, &init, &g.numbers);
        materials_.push_back(std::move(g));
    }

    shader_count_ = data_->codes.size();
    shaders_ = std::make_unique<std::atomic<ID3D11PixelShader*>[]>(shader_count_);
    for (size_t i = 0u; i < shader_count_; ++i) shaders_[i] = nullptr;
    turn_.Begin(shader_count_);
    done_ = 0u;
    stop_ = false;
    const auto t0 = std::chrono::steady_clock::now();
    auto work = [this, compile, t0, keep = ComPtr<ID3D11Device>(device)] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            const size_t i = turn_.Next();
            if (stop_ || i >= shader_count_) return;
            const TcGraphCode& code = data_->codes[i];
            ComPtr<ID3DBlob> blob;
            ComPtr<ID3D11PixelShader> shader;
            const std::string text = Source(base_, frame_, code, false);
            std::atomic<ID3D11VertexShader*>* own = code.ground ? &ground_vs_ : code.scatter ? &scatter_vs_ : nullptr; // all of a kind share one
            ComPtr<ID3DBlob> vs_blob;
            ComPtr<ID3D11VertexShader> vs;
            if (own && !*own && compile(code.scatter ? Source(base_, frame_, code, true) : text, code.scatter ? "TcScatterVS" : "TcGroundVS", "vs_5_0", vs_blob) &&
                SUCCEEDED(keep->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &vs))) {
                if (code.scatter && !scatter_layout_) {
                    static const D3D11_INPUT_ELEMENT_DESC kLayout[] = {
                        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA,   0 },
                        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0 },
                        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D11_INPUT_PER_VERTEX_DATA,   0 },
                        { "PLACE",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,  D3D11_INPUT_PER_INSTANCE_DATA, 1 },
                        { "SHAPE",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 }
                    };
                    ComPtr<ID3D11InputLayout> layout;
                    keep->CreateInputLayout(kLayout, 5u, vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), &layout);
                    ID3D11InputLayout* none = nullptr;
                    if (scatter_layout_.compare_exchange_strong(none, layout.Get())) layout.Detach();
                }
                if (ID3D11VertexShader* before = own->exchange(vs.Detach())) before->Release();
            }
            if (compile(text, "TcGraphPS", "ps_5_0", blob) &&
                SUCCEEDED(keep->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader))) shaders_[i] = shader.Detach();
            if (++done_ < shader_count_) continue;
            uint32_t ready = 0u;
            for (size_t k = 0u; k < shader_count_; ++k) ready += shaders_[k] ? 1u : 0u;
            std::printf("[DX11] %u of %zu material shaders of the level ready after %.1f s\n", ready, shader_count_,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            std::fflush(stdout);
            const std::lock_guard<std::mutex> lock(mutex_);
            all_done_.notify_all();
        }
    };
    const uint32_t threads = std::clamp(std::thread::hardware_concurrency(), 4u, 34u) - 2u;
    for (uint32_t t = 0u; t < std::min<uint32_t>(threads, static_cast<uint32_t>(shader_count_)); ++t) workers_.emplace_back(work);
    for (const auto since = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - since < std::chrono::milliseconds(1200);) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (all_done_.wait_for(lock, std::chrono::milliseconds(60), [&] { return done_ >= shader_count_; })) break;
        }
        ShowIfDue();
    }
}

bool Dx11TcGraphs::Bind(ID3D11DeviceContext* ctx, int32_t material) {
    if (material < 0 || static_cast<size_t>(material) >= materials_.size()) return false;
    const Material& m = materials_[static_cast<size_t>(material)];
    ID3D11PixelShader* shader = shaders_[m.code].load(std::memory_order_acquire);
    if (!shader) {
        turn_.Ask(m.code);
        return false;
    }
    if (shader != bound_) ctx->PSSetShader(shader, nullptr, 0u);
    bound_ = shader;
    if (!m.textures.empty()) ctx->PSSetShaderResources(kFirstTexture, static_cast<UINT>(m.textures.size()), m.textures.data());
    ctx->PSSetConstantBuffers(kNumbers, 1u, m.numbers.GetAddressOf());
    return true;
}

bool Dx11TcGraphs::BindGround(ID3D11DeviceContext* ctx, int32_t material) {
    ID3D11VertexShader* vs = ground_vs_.load(std::memory_order_acquire);
    if (!vs || !Bind(ctx, material)) return false;
    ctx->VSSetShader(vs, nullptr, 0u);
    return true;
}

bool Dx11TcGraphs::BindScatter(ID3D11DeviceContext* ctx, int32_t material) {
    ID3D11VertexShader* vs = scatter_vs_.load(std::memory_order_acquire);
    ID3D11InputLayout* layout = scatter_layout_.load(std::memory_order_acquire);
    if (!vs || !layout || !Bind(ctx, material)) return false;
    const Material& m = materials_[static_cast<size_t>(material)];
    ctx->VSSetShader(vs, nullptr, 0u);
    ctx->IASetInputLayout(layout);
    ctx->VSSetShaderResources(kFirstTexture, static_cast<UINT>(m.textures.size()), m.textures.data());
    ctx->VSSetConstantBuffers(kNumbers, 1u, m.numbers.GetAddressOf());
    return true;
}

} // namespace turncoat::render
