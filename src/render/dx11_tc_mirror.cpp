#include "dx11_tc_mirror.h"

#include "dx11_tc_hlsl.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace turncoat::render {

namespace {

constexpr const char* kMirrorHLSL = R"HLSL(
Texture2DArray<float> mrSun : register(t2);  // the shadow maps
SamplerComparisonState mrSunSamp : register(s2);
Texture2D<float> mrDepth : register(t90);
Texture2D<float2> mrNormal : register(t91);
Texture2D<float4> mrMirror : register(t92);
Texture2D<float2> mrParts : register(t93);
Texture2D<float2> mrShade : register(t94);   // half size: what the surroundings leave of the light, distance
Texture2D<float4> mrPicture : register(t95);
Texture2D<float4> mrSoft : register(t96);    // the picture in half size and smaller
Texture2D<float2> mrSpan : register(t97);    // nearest and farthest distance in 2x2, 4x4, .. pixels
cbuffer MrCB : register(b6) { float4 gMr; };

float4 MrFullVS(uint vid : SV_VertexID) : SV_Position
{
    return float4(vid == 1u ? 3.0 : -1.0, vid == 2u ? 3.0 : -1.0, 0.0, 1.0);
}

float MrFar(float depth) { return gProj._m32 / (depth - gProj._m22); }
int2 MrOnScreen(int2 px) { return clamp(px, int2(0, 0), int2(gScreenSize.xy) - 1); }

// Pixels to places before the camera and back
float3 MrPlace(float2 at, float far)
{
    float2 ndc = at * gScreenSize.zw * float2(2.0, -2.0) + float2(-1.0, 1.0);
    return float3((ndc - gProj._m20_m21) / gProj._m00_m11, 1.0) * far;
}
float2 MrPixel(float3 p)
{
    float2 ndc = p.xy * gProj._m00_m11 / p.z + gProj._m20_m21;
    return (ndc * float2(0.5, -0.5) + 0.5) * gScreenSize.xy;
}
float3 MrPlaceOf(int2 px) { return MrPlace(float2(px) + 0.5, MrFar(mrDepth.Load(int3(MrOnScreen(px), 0)))); }

float3 MrUnfold(float2 e)
{
    e = e * 2.0 - 1.0;
    float3 n = float3(e.x, 1.0 - abs(e.x) - abs(e.y), e.y);
    if (n.y < 0.0) n.xz = (1.0 - abs(n.zx)) * float2(n.x >= 0.0 ? 1.0 : -1.0, n.z >= 0.0 ? 1.0 : -1.0);
    return normalize(n);
}

float MrGrain(float2 at) { return frac(52.9829189 * frac(dot(at + 5.588238 * fmod(gB3.cam.w, 64.0), float2(0.06711056, 0.00583715)))); }

// ------------------------------------------------------------------------------------------- shade under standing things
struct MrThing
{
    float4 at, x, y, z;    // a box around it: corner and edges; at.w = strength, below 0 for a mirrored thing
    float4 u, v, up;       // from places in the world to 0..1 in the box
    float4 map;            // its part of the atlas
};
StructuredBuffer<MrThing> mrThings : register(t98);
Texture2D<float2> mrGround : register(t99);

struct MrThingOut
{
    float4 pos : SV_Position;
    nointerpolation uint id : THING;
};

MrThingOut MrThingVS(uint vid : SV_VertexID, uint id : SV_InstanceID)
{
    // A box as one strip of triangles
    uint bit = 1u << vid;
    float3 c = float3((0x287Au & bit) != 0u ? 1.0 : 0.0, (0x02AFu & bit) != 0u ? 1.0 : 0.0, (0x31E3u & bit) != 0u ? 1.0 : 0.0);
    MrThing t = mrThings[id];
    MrThingOut o;
    o.pos = mul(float4(t.at.xyz + t.x.xyz * c.x + t.y.xyz * c.y + t.z.xyz * c.z, 1.0), gViewProj);
    o.id = id;
    return o;
}

float2 MrThingPS(MrThingOut i, bool front : SV_IsFrontFace) : SV_Target0
{
    MrThing t = mrThings[i.id];
    if (front == (t.at.w > 0.0)) discard; // the far sides are enough, and the camera may stand in the box
    int2 px = MrOnScreen(int2(i.pos.xy) * 2);
    float3 pos = gB3.cam.xyz + mul((float3x3)gView, MrPlaceOf(px)) - t.at.xyz;
    float3 l = float3(dot(pos, t.u.xyz), dot(pos, t.up.xyz), dot(pos, t.v.xyz));
    if (any(abs(l - 0.5) > 0.5)) discard;
    // The map is made for ground at the feet of the thing
    float fits = smoothstep(0.0, 0.3, l.y) * (1.0 - smoothstep(0.55, 1.0, l.y));
    fits *= smoothstep(0.35, 0.8, dot(MrUnfold(mrNormal.Load(int3(px, 0))), normalize(t.up.xyz)));
    float2 ground = mrGround.SampleLevel(B3_CLAMP, t.map.xy + l.xz * t.map.zw, 0.0);
    // Not lower than where the thing begins: the thing itself, such as the floor of a room. Right at its feet the ground may lie a little higher
    float begins = ground.y * 2.0, over = l.y * 0.9 - 0.4 - begins;
    fits *= 1.0 - (begins > 0.05 ? smoothstep(-0.08, -0.03, over) : smoothstep(0.04, 0.1, over));
    float shut = ground.x * fits * abs(t.at.w);
    return float2(pow(saturate(1.0 - shut * 0.85), 1.0 + 0.5 * saturate(gB3.ao.y)), 0.0);
}

// ------------------------------------------------------------------------------------------------------- contact shade
// Follows the picture along four directions for what rises above the surface. A slope up to an angle h hides sin^2(h) of
// the light from that side; what is d away counts 1 - (d / reach)^2, as with the rays of DX12
float2 MrShadePS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = MrOnScreen(int2(sv.xy) * 2);
    float3 P = MrPlaceOf(px);
    float reach = max(gB3.ao.x, 0.1) * 1.35, ao = 1.0;
    float2 size = gProj._m00_m11 * gScreenSize.xy * (0.5 * reach / P.z);
    size *= min(1.0, 0.5 * gScreenSize.y / size.y);
    [branch]
    if (P.z < 160.0 && size.y > 2.0)
    {
        float3 r = MrPlaceOf(px + int2(1, 0)) - P, l = P - MrPlaceOf(px - int2(1, 0));
        float3 d = MrPlaceOf(px + int2(0, 1)) - P, u = P - MrPlaceOf(px - int2(0, 1));
        float3 N = normalize(cross(abs(r.z) < abs(l.z) ? r : l, abs(d.z) < abs(u.z) ? d : u));
        if (dot(N, P) > 0.0) N = -N;
        float turn = MrGrain(sv.xy), begin = MrGrain(sv.xy + float2(47.0, 17.0)), shut = 0.0;
        [unroll]
        for (uint k = 0u; k < 4u; ++k)
        {
            float2 way;
            sincos(((float)k + turn) * 1.5707963, way.y, way.x);
            float top = 0.05, before = 1.0;
            [unroll]
            for (uint s = 0u; s < 6u; ++s)
            {
                float t = ((float)s + 0.25 + begin * 0.75) / 6.0;
                float2 go = way * size * (t * t);
                go += way * min(1.0, (float)s * 0.5 + 0.75); // never the pixel itself
                float3 v = MrPlaceOf(px + int2(round(go))) - P;
                float d2 = max(dot(v, v), 1e-6);
                float rise = dot(v, N) * rsqrt(d2);
                if (rise > top)
                {
                    // Between two samples it rises, too: the mean of both, but nothing of what stands far before the surface
                    float counts = saturate(1.0 - d2 / (reach * reach));
                    shut += (rise * rise - top * top) * min(0.5 * (counts + before), 2.0 * counts);
                    before = counts;
                    top = rise;
                }
            }
        }
        ao = pow(saturate(1.0 - shut * 0.25), 1.0 + 0.5 * saturate(gB3.ao.y));
    }
    return float2(ao, P.z);
}

// Smooths along gMr.xy, across the noise of the directions but not across edges
float2 MrSmoothPS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = int2(sv.xy), way = int2(gMr.xy);
    float2 c = mrShade.Load(int3(px, 0));
    float a = mrShade.Load(int3(px + way, 0)).y - c.y, b = c.y - mrShade.Load(int3(px - way, 0)).y;
    float slope = abs(a) < abs(b) ? a : b, sum = c.x, all = 1.0;
    float sharp = 1.0 / (0.02 + 0.006 * c.y);
    [unroll]
    for (int k = -3; k <= 3; ++k)
    {
        if (k == 0) continue;
        float2 s = mrShade.Load(int3(px + way * k, 0));
        float w = exp(-0.11 * (float)(k * k) - abs(s.y - c.y - slope * (float)k) * sharp);
        sum += s.x * w;
        all += w;
    }
    return float2(sum / all, c.y);
}

float MrShadeAt(int2 px, float far)
{
    int2 base = px >> 1, last = (int2(gScreenSize.xy) - 1) >> 1;
    float2 f = float2(px & 1) * 0.5;
    float sum = 0.0, all = 0.0;
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        int2 o = int2(k & 1, k >> 1);
        float2 s = mrShade.Load(int3(min(base + o, last), 0));
        float2 near2 = lerp(1.0 - f, f, float2(o));
        float w = near2.x * near2.y * (1e-3 + saturate(1.0 - abs(s.y - far) / (0.04 * far + 0.03)));
        sum += s.x * w;
        all += w;
    }
    return sum / max(all, 1e-6);
}

float4 MrApplyPS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = int2(sv.xy);
    float depth = mrDepth.Load(int3(px, 0));
    float keep = 1.0;
    if (depth < 1.0)
    {
        float ao = MrShadeAt(px, MrFar(depth));
        float2 parts = mrParts.Load(int3(px, 0));
        keep = 1.0 - (1.0 - ao) * parts.x - (1.0 - ao * ao) * parts.y;
    }
    return float4(keep.xxx, 1.0);
}
)HLSL" R"HLSL(
// ------------------------------------------------------------------------------------------------------- mirror images
float2 MrSpanPS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = int2(sv.xy) * 2;
    float2 r = float2(1e9, 0.0);
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        int2 q = px + int2(k & 1, k >> 1);
        float2 s = float2(0.0, 0.0);
        if (gMr.x < 0.5) s = MrFar(mrDepth.Load(int3(MrOnScreen(q), 0))).xx;
        else s = mrSpan.Load(int3(q, 0));
        r = float2(min(r.x, s.x), max(r.y, s.y));
    }
    return r;
}

// Single bright pixels would dance in the small pictures
float4 MrSoftPS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = int2(sv.xy) * 2;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        float3 c = mrPicture.Load(int3(MrOnScreen(px + int2(k & 1, k >> 1)), 0)).rgb;
        sum += float4(c, 1.0) / (1.0 + B3Luma(c) * gB3.on.z * 0.25);
    }
    return float4(sum.rgb / sum.w, 1.0);
}

float3 MrColor(float2 at, float wide)
{
    float mip = log2(max(wide, 1.0));
    float2 half_size = floor((gScreenSize.xy + 1.0) * 0.5);
    float3 soft = mrSoft.SampleLevel(B3_CLAMP, at / (half_size * 2.0), max(mip - 1.0, 0.0)).rgb;
    float3 sharp = mrPicture.SampleLevel(B3_CLAMP, at * gScreenSize.zw, 0.0).rgb;
    return lerp(sharp, soft, saturate(mip));
}

// Goes through the picture along a straight line, in steps as large as the nearest and farthest distances around allow.
// Between s0 and s0 + move the ray runs at 1 / lerp(k0, k1, u). True: u and `far` are where it meets something
bool MrMarch(float2 s0, float2 move, float k0, float k1, float last, inout float u, out float far)
{
    far = 0.0;
    bool hit = false;
    uint level = 0u;
    float2 ahead = float2(move.x > 0.0 ? 1.0 : 0.0, move.y > 0.0 ? 1.0 : 0.0);
    float pixel = 1.0 / max(max(abs(move.x), abs(move.y)), 1e-3);
    [loop]
    for (uint i = 0u; i < 96u; ++i)
    {
        if (u >= last) break;
        float2 s = s0 + move * u;
        float cell = (float)(1u << level);
        float2 leave = ((floor(s / cell) + ahead) * cell - s0) / move;
        float to = max(min(leave.x, leave.y), u) + pixel * 0.03;
        float za = 1.0 / lerp(k0, k1, u), zb = 1.0 / lerp(k0, k1, min(to, 1.0));
        float2 span = float2(0.0, 0.0);
        [branch]
        if (level == 0u) span = MrFar(mrDepth.Load(int3(MrOnScreen(int2(s)), 0))).xx;
        else span = mrSpan.Load(int3(int2(s) >> level, (int)level - 1));
        // Things are taken to be this deep; a ray that passes farther behind them goes on
        if (max(za, zb) < span.x || min(za, zb) > span.y * 1.03 + 0.12)
        {
            u = to;
            level = min(level + 1u, 6u);
        }
        else if (level > 0u) --level;
        else
        {
            hit = true;
            far = span.x;
            if (abs(k1 - k0) > 1e-9) u = clamp((1.0 / far - k0) / (k1 - k0), u, to);
            break;
        }
    }
    return hit;
}

// Does the sun reach a place somewhere in the level?
float MrSunAt(float3 at)
{
    float sun = saturate(B3Field(at, gB3.sun_dir.xyz).a * 12.0);
    [loop]
    for (uint c = 0u; c < 3u && sun > 0.0; ++c)
    {
        row_major float4x4 m = gLightViewProj[c];
        float3 p = mul(float4(at, 1.0), m).xyz;
        if (max(abs(p.x), abs(p.y)) < 0.98 && p.z > 0.0 && p.z < 1.0)
        {
            sun *= mrSun.SampleCmpLevelZero(mrSunSamp, float3(p.xy * float2(0.5, -0.5) + 0.5, (float)c), p.z - 0.3 * length(float3(m._13, m._23, m._33)));
            break;
        }
    }
    return sun;
}

// What lies in direction R where the picture does not show it: sky above the houses, else a grey wall or ground a few
// metres off in the light the level has there. The rays of DX12 light what they meet in the same way
float3 MrUnseen(float3 pos, float3 R)
{
    // A wall that looks that way sees the less sky the higher the houses opposite are
    float open = B3Field(pos, normalize(float3(R.x, 1e-3, R.z))).a;
    float roofs = 1.0 - pow(saturate(open * 2.0), 0.7);
    float sky = open > 0.004 ? smoothstep(roofs - 0.12, roofs + 0.12, R.y) : 0.0;
    float3 c = float3(0.0, 0.0, 0.0);
    [branch]
    if (sky < 0.996)
    {
        float3 at = pos + R * (R.y < -0.05 ? clamp(-1.5 / R.y, 1.0, 5.0) : lerp(2.5, 5.0, saturate(open * 8.0)));
        float sun = 0.0;
        [branch]
        if (gB3.sun_color.w > 0.5 && open > 0.01) sun = MrSunAt(at);
        c = 0.3 * B3VolumeLight(at, -R, sun);
    }
    if (sky > 0.004) c = lerp(c, B3Sky(R, 0.0), sky);
    return c;
}

// The mirror images of smooth surfaces: what the picture shows in that direction, else what may be there
float4 MrMirrorPS(float4 sv : SV_Position) : SV_Target0
{
    int2 px = int2(sv.xy);
    float depth = mrDepth.Load(int3(px, 0));
    float4 m = mrMirror.Load(int3(px, 0));
    float3 share = m.rgb * m.rgb;
    float3 P = MrPlace(sv.xy, MrFar(depth));
    float3 Nw = MrUnfold(mrNormal.Load(int3(px, 0)));
    float3 N = mul(Nw, (float3x3)gView);
    float dist = length(P);
    float3 R = reflect(P / dist, N);
    float bend = max(length(ddx(R)), length(ddy(R)));
    float3 pos = gB3.cam.xyz + mul((float3x3)gView, P);
    float show = B3MirrorShow(m.a, pos);
    float4 r = float4(0.0, 0.0, 0.0, 0.0);
    [branch]
    if (depth < 1.0 && show > 0.01 && max(share.r, max(share.g, share.b)) > 0.002)
    {
        float3 from = P + N * max(0.01, dist * 0.0008);
        float reach = R.z < 0.0 ? min(160.0, (from.z - 0.12) / -R.z) : 160.0;
        float3 end = from + R * max(reach, 0.01);
        float2 s0 = MrPixel(from), move = MrPixel(end) - s0;
        move = float2(abs(move.x) < 1e-3 ? 1e-3 : move.x, abs(move.y) < 1e-3 ? 1e-3 : move.y);
        float2 border = (float2(move.x > 0.0 ? gScreenSize.x : 0.0, move.y > 0.0 ? gScreenSize.y : 0.0) - s0) / move;
        float last = min(1.0, min(border.x, border.y));
        float k0 = 1.0 / from.z, k1 = 1.0 / end.z, far = 0.0;
        float u = 1.5 / max(abs(move.x), abs(move.y));
        bool hit = MrMarch(s0, move, k0, k1, last, u, far);
        float2 at = s0 + move * min(u, last);
        int2 there = MrOnScreen(int2(at));
        float back = mrDepth.Load(int3(there, 0));
        float3 Rw = mul((float3x3)gView, R);
        float sure = 0.0, t = reach;
        float3 c = float3(0.0, 0.0, 0.0);
        if (hit)
        {
            t = length(MrPlace(at, 1.0 / lerp(k0, k1, u)) - from);
            float wide = length(float2(m.a * m.a * 0.30, bend)) * t * gProj._m11 * 0.5 * gScreenSize.y / far;
            c = MrColor(at, min(wide, 48.0));
            sure = 1.0;
            // The back of a thing looks different from the side the picture shows
            sure = saturate(1.0 - 4.0 * dot(mul(MrUnfold(mrNormal.Load(int3(there, 0))), (float3x3)gView), R));
        }
        else if (last >= 1.0 && u >= last && R.z > 0.0 && end.z < MrFar(back))
        {
            sure = 1.0;
            c = back >= 1.0 ? B3Sky(Rw, 0.0) : MrColor(at, 1.0);
        }
        float2 rim = min(at, gScreenSize.xy - at) * gScreenSize.zw;
        float inside = smoothstep(0.0, 0.05, rim.x) * smoothstep(0.0, 0.08, rim.y);
        sure *= inside;
        [branch]
        if (sure < 0.99)
        {
            // Where the ray leaves the picture, what shows there mostly goes on outside, the less the farther out it points
            float goes_on = (1.0 - inside) * smoothstep(0.82, 0.985, dot(R, normalize(MrPlace(at, 1.0))));
            if (MrFar(back) < 1.0 / lerp(k0, k1, min(u, last))) goes_on = 0.0;
            float3 unseen = float3(0.0, 0.0, 0.0);
            [branch]
            if (goes_on < 0.99) unseen = MrUnseen(pos, Rw);
            if (goes_on > 0.01) unseen = lerp(unseen, back >= 1.0 ? B3Sky(Rw, 0.0) : MrColor(at, 64.0), goes_on);
            c = lerp(unseen, c, sure);
        }

        // Same limit as on DX12: tiles below the ground would glitter wherever they happen to face a lamp
        float4 here = B3Field(pos, Nw);
        float most = lerp(12.0, 30.0, saturate(Nw.y * 2.0 - 0.6)) * max(B3Luma(B3Ambient(here, Nw, pos)), 0.002);
        c *= lerp(1.0 / (1.0 + B3Luma(c) / most), 1.0, smoothstep(0.02, 0.1, here.a));

        float ao = MrShadeAt(px, P.z);
        float clear = saturate(B3Luma(B3Fog(float3(1.0, 1.0, 1.0), pos) - B3Fog(float3(0.0, 0.0, 0.0), pos)));
        r = float4(min(c, 60.0) * share * (show * ao * ao * clear), 0.0);
    }
    return r;
}
)HLSL";

} // namespace

bool Dx11TcMirror::CreatePipelines(ID3D11Device* device, const Compile& compile) {
    device_ = device;
    const std::string src = shaders::CommonWithLook() + kMirrorHLSL;
    ComPtr<ID3DBlob> code;
    const auto ps = [&](const char* entry, ComPtr<ID3D11PixelShader>& out) {
        return compile(src, entry, "ps_5_0", code) && SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
    };
    if (!compile(src, "MrFullVS", "vs_5_0", code) || FAILED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &full_vs_)) ||
        !ps("MrShadePS", shade_ps_) || !ps("MrSmoothPS", smooth_ps_) || !ps("MrApplyPS", apply_ps_) || !ps("MrSpanPS", span_ps_) ||
        !ps("MrSoftPS", soft_ps_) || !ps("MrMirrorPS", mirror_ps_) || !ps("MrThingPS", thing_ps_) ||
        !compile(src, "MrThingVS", "vs_5_0", code) || FAILED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &thing_vs_))) return false;

    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID;
    r.CullMode = D3D11_CULL_NONE;
    r.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&r, &raster_))) return false;
    D3D11_DEPTH_STENCIL_DESC z{};
    z.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&z, &no_depth_))) return false;

    D3D11_BLEND_DESC b{};
    auto& t = b.RenderTarget[0];
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&b, &replace_))) return false;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    t.BlendEnable = TRUE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.SrcBlend = D3D11_BLEND_ZERO;
    t.DestBlend = D3D11_BLEND_SRC_COLOR;
    if (FAILED(device->CreateBlendState(&b, &multiply_))) return false;
    t.SrcBlend = t.DestBlend = D3D11_BLEND_ONE;
    if (FAILED(device->CreateBlendState(&b, &add_))) return false;
    t.BlendOp = D3D11_BLEND_OP_MIN;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
    if (FAILED(device->CreateBlendState(&b, &darkest_))) return false;

    D3D11_BUFFER_DESC c{};
    c.ByteWidth = 16u;
    c.Usage = D3D11_USAGE_DYNAMIC;
    c.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    c.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    return SUCCEEDED(device->CreateBuffer(&c, nullptr, &constants_));
}

bool Dx11TcMirror::MakePicture(Picture& p, uint32_t w, uint32_t h, DXGI_FORMAT format, uint32_t sizes, bool generated) {
    p = Picture{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = sizes;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (generated) d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &p.tex)) || FAILED(device_->CreateShaderResourceView(p.tex.Get(), nullptr, &p.srv))) return false;
    for (uint32_t s = 0u; s < (generated ? 1u : sizes); ++s) {
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format = format;
        v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        v.Texture2D.MostDetailedMip = s;
        v.Texture2D.MipLevels = 1;
        D3D11_RENDER_TARGET_VIEW_DESC t{};
        t.Format = format;
        t.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        t.Texture2D.MipSlice = s;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11RenderTargetView> rtv;
        if (FAILED(device_->CreateShaderResourceView(p.tex.Get(), &v, &srv)) || FAILED(device_->CreateRenderTargetView(p.tex.Get(), &t, &rtv))) return false;
        p.each.push_back(std::move(srv));
        p.rtv.push_back(std::move(rtv));
    }
    return true;
}

bool Dx11TcMirror::MakePictures(uint32_t w, uint32_t h) {
    if (w == w_ && h == h_) return true;
    w_ = h_ = 0u;
    const uint32_t hw = std::max(1u, (w + 1u) / 2u), hh = std::max(1u, (h + 1u) / 2u);
    // Rounded up, so that a pixel of every size stands for exactly four of the size before
    const uint32_t whole = 1u << kSpanSizes, sw = (w + whole - 1u) / whole * whole / 2u, sh = (h + whole - 1u) / whole * whole / 2u;
    if (!MakePicture(normal_, w, h, DXGI_FORMAT_R16G16_UNORM, 1u, false) || !MakePicture(mirror_, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, false) ||
        !MakePicture(parts_, w, h, DXGI_FORMAT_R8G8_UNORM, 1u, false) || !MakePicture(shade_[0], hw, hh, DXGI_FORMAT_R16G16_FLOAT, 1u, false) ||
        !MakePicture(shade_[1], hw, hh, DXGI_FORMAT_R16G16_FLOAT, 1u, false) || !MakePicture(span_, sw, sh, DXGI_FORMAT_R32G32_FLOAT, kSpanSizes, false) ||
        !MakePicture(soft_, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, std::min(kSoftSizes, [&] { uint32_t n = 1u; while ((std::max(hw, hh) >> n) > 0u) ++n; return n; }()), true)) return false;
    w_ = w;
    h_ = h;
    return true;
}

void Dx11TcMirror::LoadLevel(const LoadedLevel& level) {
    ground_srv_.Reset();
    things_.clear();
    ground_ = BakeGroundShade(level);
    if (ground_.maps.empty() || !device_) return;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = ground_.width;
    d.Height = ground_.height;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{ ground_.texels.data(), ground_.width * 2u, 0u };
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device_->CreateTexture2D(&d, &data, &tex)) || FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, &ground_srv_))) ground_srv_.Reset();
    std::vector<uint8_t>().swap(ground_.texels);
}

void Dx11TcMirror::AddThing(int32_t mesh, const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& at, float dist) {
    if (!StandsOnGround(mesh) || things_.size() >= kMostThings) return;
    const GroundShadeMap& m = ground_.maps[static_cast<size_t>(ground_.map_of_mesh[static_cast<size_t>(mesh)])];
    const float seen_to = std::clamp(m.size * 25.0f, 12.0f, 80.0f), strength = std::min(1.0f, (seen_to - dist) / (0.25f * seen_to));
    if (strength <= 0.0f || y.y < 0.75f * length(y)) return; // also nothing that has fallen over
    constexpr float kBelow = 0.4f, kAbove = 0.5f; // how far the ground may lie off
    const float wide = static_cast<float>(m.w) * m.cell, deep = static_cast<float>(m.h) * m.cell;
    const Vec3 ex = x * wide, ey = y * (kBelow + kAbove), ez = z * deep;
    const Vec3 corner = at + x * m.min_x + y * (m.ground - kBelow) + z * m.min_z;
    const float space = dot(ex, cross(ey, ez));
    if (std::fabs(space) < 1e-9f) return;
    const Vec3 u = cross(ey, ez) * (1.0f / space), up = cross(ez, ex) * (1.0f / space), v = cross(ex, ey) * (1.0f / space);
    const float aw = 1.0f / static_cast<float>(ground_.width), ah = 1.0f / static_cast<float>(ground_.height);
    things_.push_back({ { corner.x, corner.y, corner.z, space < 0.0f ? -strength : strength }, { ex.x, ex.y, ex.z, 0.0f }, { ey.x, ey.y, ey.z, 0.0f }, { ez.x, ez.y, ez.z, 0.0f },
                        { u.x, u.y, u.z, 0.0f }, { v.x, v.y, v.z, 0.0f }, { up.x, up.y, up.z, 0.0f },
                        { static_cast<float>(m.x) * aw, static_cast<float>(m.y) * ah, static_cast<float>(m.w) * aw, static_cast<float>(m.h) * ah } });
}

void Dx11TcMirror::DrawThings(ID3D11DeviceContext* ctx, const Scene& scene) {
    if (things_.empty() || !ground_srv_) return;
    if (!things_buffer_) {
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = static_cast<UINT>(kMostThings * sizeof(Thing));
        b.Usage = D3D11_USAGE_DYNAMIC;
        b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        b.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        b.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        b.StructureByteStride = sizeof(Thing);
        if (FAILED(device_->CreateBuffer(&b, nullptr, &things_buffer_)) || FAILED(device_->CreateShaderResourceView(things_buffer_.Get(), nullptr, &things_srv_))) return;
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(things_buffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, things_.data(), things_.size() * sizeof(Thing));
    ctx->Unmap(things_buffer_.Get(), 0);
    ID3D11ShaderResourceView* views[2] = { things_srv_.Get(), ground_srv_.Get() };
    ID3D11ShaderResourceView* none[2] = {};
    ctx->VSSetConstantBuffers(0, 1, &scene.frame_constants);
    ctx->VSSetShaderResources(98, 1, views);
    ctx->PSSetShaderResources(98, 2, views);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(thing_vs_.Get(), nullptr, 0);
    ctx->PSSetShader(thing_ps_.Get(), nullptr, 0);
    ctx->OMSetBlendState(darkest_.Get(), nullptr, 0xFFFFFFFF);
    ctx->DrawInstanced(14, static_cast<UINT>(things_.size()), 0, 0);
    ctx->OMSetBlendState(replace_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(full_vs_.Get(), nullptr, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShaderResources(98, 1, none);
    ctx->PSSetShaderResources(98, 2, none);
}

void Dx11TcMirror::Begin(ID3D11DeviceContext* ctx, const Scene& scene) {
    ready_ = mirror_ps_ && MakePictures(scene.width, scene.height);
    if (!ready_) return;
    const float none[4] = {};
    ctx->ClearRenderTargetView(normal_.rtv[0].Get(), none);
    ctx->ClearRenderTargetView(mirror_.rtv[0].Get(), none);
    ctx->ClearRenderTargetView(parts_.rtv[0].Get(), none);
}

void Dx11TcMirror::BindAll(ID3D11DeviceContext* ctx, const Scene& scene) {
    if (!ready_) return;
    ID3D11RenderTargetView* to[4] = { scene.color, normal_.rtv[0].Get(), mirror_.rtv[0].Get(), parts_.rtv[0].Get() };
    ctx->OMSetRenderTargets(4, to, scene.depth);
}

void Dx11TcMirror::Setup(ID3D11DeviceContext* ctx, const Scene& scene) {
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->RSSetState(raster_.Get());
    ctx->OMSetDepthStencilState(no_depth_.Get(), 0);
    ctx->OMSetBlendState(replace_.Get(), nullptr, 0xFFFFFFFF);
    ctx->VSSetShader(full_vs_.Get(), nullptr, 0);
    ID3D11Buffer* own = constants_.Get();
    ctx->PSSetConstantBuffers(0, 1, &scene.frame_constants);
    ctx->PSSetConstantBuffers(6, 1, &own);
    ID3D11ShaderResourceView* views[8] = { scene.depth_srv, normal_.srv.Get(), mirror_.srv.Get(), parts_.srv.Get() };
    ctx->PSSetShaderResources(90, 8, views);
}

void Dx11TcMirror::Pass(ID3D11DeviceContext* ctx, ID3D11PixelShader* shader, ID3D11RenderTargetView* to, uint32_t w, uint32_t h, float x, float y) {
    const float k[4] = { x, y, 0.0f, 0.0f };
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, k, sizeof(k));
        ctx->Unmap(constants_.Get(), 0);
    }
    const D3D11_VIEWPORT v{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
    ctx->RSSetViewports(1, &v);
    ctx->OMSetRenderTargets(1, &to, nullptr);
    ctx->PSSetShader(shader, nullptr, 0);
    ctx->Draw(3, 0);
}

void Dx11TcMirror::DrawShade(ID3D11DeviceContext* ctx, const Scene& scene, bool wanted) {
    if (!wanted) things_.clear();
    if (!ready_ || !wanted) return;
    Setup(ctx, scene);
    const uint32_t hw = (w_ + 1u) / 2u, hh = (h_ + 1u) / 2u;
    ID3D11ShaderResourceView* none = nullptr;
    Pass(ctx, shade_ps_.Get(), shade_[0].rtv[0].Get(), hw, hh);
    DrawThings(ctx, scene);
    things_.clear();
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(94, 1, shade_[0].srv.GetAddressOf());
    Pass(ctx, smooth_ps_.Get(), shade_[1].rtv[0].Get(), hw, hh, 1.0f, 0.0f);
    ctx->PSSetShaderResources(94, 1, &none);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(94, 1, shade_[1].srv.GetAddressOf());
    Pass(ctx, smooth_ps_.Get(), shade_[0].rtv[0].Get(), hw, hh, 0.0f, 1.0f);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(94, 1, shade_[0].srv.GetAddressOf());
    ctx->OMSetBlendState(multiply_.Get(), nullptr, 0xFFFFFFFF);
    Pass(ctx, apply_ps_.Get(), scene.color, w_, h_);
    ID3D11ShaderResourceView* all[8] = {};
    ctx->PSSetShaderResources(90, 8, all);
}

void Dx11TcMirror::DrawMirrors(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* picture) {
    if (!ready_ || !picture) return;
    Setup(ctx, scene);
    ID3D11ShaderResourceView* none = nullptr;
    uint32_t w = (w_ + (1u << kSpanSizes) - 1u) >> kSpanSizes << kSpanSizes >> 1u, h = (h_ + (1u << kSpanSizes) - 1u) >> kSpanSizes << kSpanSizes >> 1u;
    for (uint32_t s = 0u; s < kSpanSizes; ++s, w /= 2u, h /= 2u) {
        ctx->OMSetRenderTargets(0, nullptr, nullptr); // what is still drawn into cannot be read
        ctx->PSSetShaderResources(97, 1, s > 0u ? span_.each[s - 1u].GetAddressOf() : &none);
        Pass(ctx, span_ps_.Get(), span_.rtv[s].Get(), w, h, s > 0u ? 1.0f : 0.0f);
    }
    ctx->PSSetShaderResources(97, 1, &none);
    ctx->PSSetShaderResources(95, 1, &picture);
    Pass(ctx, soft_ps_.Get(), soft_.rtv[0].Get(), (w_ + 1u) / 2u, (h_ + 1u) / 2u);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->GenerateMips(soft_.srv.Get());

    ID3D11ShaderResourceView* views[4] = { shade_[0].srv.Get(), picture, soft_.srv.Get(), span_.srv.Get() };
    ctx->PSSetShaderResources(94, 4, views);
    ctx->OMSetBlendState(add_.Get(), nullptr, 0xFFFFFFFF);
    Pass(ctx, mirror_ps_.Get(), scene.color, w_, h_);
    ID3D11ShaderResourceView* all[8] = {};
    ctx->PSSetShaderResources(90, 8, all);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace turncoat::render
