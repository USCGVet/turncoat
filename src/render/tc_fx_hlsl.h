#pragma once
// Shader text for the effects of TC levels: smoke, fire and sparks (quads), marks on surfaces (boxes projected onto what
// the depth buffer shows) and the shade soldiers throw on what is next to them. Goes after CommonWithLook() of either
// renderer and before the short part that belongs to only one of them.

namespace turncoat::render::tchlsl {

inline constexpr const char* kTcFxHLSL = R"HLSL(
struct FxQuad
{
    float3 pos; float turn;
    float2 half_size; float2 pivot;
    float3 color; float alpha;
    float3 dir; float kind;
    float4 uv;
    float2 uv_size; float blend; float soft;
    float level_min; float level_max; float level_power; float light;
    float4 normal_uv;
    float normal_blend; float in_hand; float wrap; float glow;
};
struct FxDecal
{
    float3 x; float kind;
    float3 y; float clip;
    float3 z; float age;
    float3 pos; float alpha;
    float4 uv;
    float strength; float channel; float black; float repeat_v;
    int color_map; int normal_map; int extra_map; uint tint;
};
struct FxBall { float3 pos; float radius; float3 moved; float spare; };
struct FxPerson { float3 middle; float radius; float first; float count; float shade; float spare; };

#ifdef B3_DX12
#define FX_VIEW gFrame.gView
#define FX_PROJ gFrame.gProj
#define FX_VIEWPROJ gFrame.gViewProj
#define FX_SCREEN gFrame.gScreenSize
#define FX_LIGHT_COUNT gLights.gLightCount
#define FX_LIGHT_POS gLights.gLightPosRad
#define FX_LIGHT_COLOR gLights.gLightColInt
#define FX_CAM gFrame.gCamPosTime.xyz
FxQuad FxQuadAt(uint i) { StructuredBuffer<FxQuad> b = ResourceDescriptorHeap[gPush.p0]; return b[i]; }
FxDecal FxDecalAt(uint i) { StructuredBuffer<FxDecal> b = ResourceDescriptorHeap[gPush.p0]; return b[i]; }
FxPerson FxPersonAt(uint i) { StructuredBuffer<FxPerson> b = ResourceDescriptorHeap[gPush.p0]; return b[i]; }
FxBall FxBallAt(uint i) { StructuredBuffer<FxBall> b = ResourceDescriptorHeap[gPush.p1]; return b[i]; }
float4 FxSheet(float2 uv, float level) { Texture2D<float4> t = ResourceDescriptorHeap[gPush.p1]; return t.SampleLevel(B3_CLAMP, uv, level); }
float4 FxNormalSheet(float2 uv, float level) { Texture2D<float4> t = ResourceDescriptorHeap[gPush.p2]; return t.SampleLevel(B3_CLAMP, uv, level); }
float FxDepth(int2 px) { Texture2D<float> t = ResourceDescriptorHeap[gPush.p3]; return t.Load(int3(px, 0)); }
#else
#define FX_VIEW gView
#define FX_PROJ gProj
#define FX_VIEWPROJ gViewProj
#define FX_SCREEN gScreenSize
#define FX_LIGHT_COUNT gLightCount
#define FX_LIGHT_POS gLightPosRad
#define FX_LIGHT_COLOR gLightColInt
#define FX_CAM gCamPosTime.xyz
StructuredBuffer<FxQuad> fxQuads : register(t90);
Texture2D<float4> fxSheet : register(t91);
Texture2D<float4> fxNormals : register(t92);
Texture2D<float> fxDepth : register(t93);
StructuredBuffer<FxDecal> fxDecals : register(t94);
Texture2D<float4> fxDecalColor : register(t95);
Texture2D<float4> fxDecalNormal : register(t96);
Texture2D<float4> fxDecalExtra : register(t97);
Texture2DArray<float> fxShadowMap : register(t98);
StructuredBuffer<FxBall> fxBalls : register(t99);
StructuredBuffer<FxPerson> fxPeople : register(t100);
Texture2D<float> fxStillDepth : register(t101);
SamplerComparisonState fxShadowSampler : register(s2);
SamplerState fxAniso : register(s10);
cbuffer FxCB : register(b6) { float4 fxFirst; row_major float4x4 fxNowViewProj; row_major float4x4 fxLastViewProj; };
FxQuad FxQuadAt(uint i) { return fxQuads[i]; }
FxDecal FxDecalAt(uint i) { return fxDecals[i]; }
FxPerson FxPersonAt(uint i) { return fxPeople[i]; }
FxBall FxBallAt(uint i) { return fxBalls[i]; }
float4 FxSheet(float2 uv, float level) { return fxSheet.SampleLevel(B3_CLAMP, uv, level); }
float4 FxNormalSheet(float2 uv, float level) { return fxNormals.SampleLevel(B3_CLAMP, uv, level); }
float FxDepth(int2 px) { return fxDepth.Load(int3(px, 0)); }
#endif

float FxLinear(float depth) { return FX_PROJ[3][2] / min(depth - FX_PROJ[2][2], -1e-9); }

void FxCamera(out float3 right, out float3 up, out float3 fwd)
{
    right = float3(FX_VIEW[0][0], FX_VIEW[1][0], FX_VIEW[2][0]);
    up = float3(FX_VIEW[0][1], FX_VIEW[1][1], FX_VIEW[2][1]);
    fwd = float3(FX_VIEW[0][2], FX_VIEW[1][2], FX_VIEW[2][2]);
}

// From the camera through a pixel, one metre deep
float3 FxRay(float2 px)
{
    float3 right, up, fwd;
    FxCamera(right, up, fwd);
    float2 ndc = float2(px.x * FX_SCREEN.z * 2.0 - 1.0, 1.0 - px.y * FX_SCREEN.w * 2.0);
    return fwd + right * ((ndc.x - FX_PROJ[2][0]) / FX_PROJ[0][0]) + up * ((ndc.y - FX_PROJ[2][1]) / FX_PROJ[1][1]);
}

float3 FxPosition(int2 px) { return gB3.cam.xyz + FxRay(float2(px) + 0.5) * FxLinear(FxDepth(px)); }

// Which way the surface behind a pixel faces, from its neighbours in the depth buffer; edges of things do not count
float3 FxSurfaceNormal(int2 px, float3 pos)
{
    int2 last = int2(FX_SCREEN.xy) - 1;
    float3 l = pos - FxPosition(max(px - int2(1, 0), int2(0, 0))), r = FxPosition(min(px + int2(1, 0), last)) - pos;
    float3 u = pos - FxPosition(max(px - int2(0, 1), int2(0, 0))), d = FxPosition(min(px + int2(0, 1), last)) - pos;
    float3 a = dot(l, l) > 0.0 && dot(l, l) < dot(r, r) ? l : r;
    float3 b = dot(u, u) > 0.0 && dot(u, u) < dot(d, d) ? u : d;
    float3 n = cross(b, a);
    n = dot(n, n) > 1e-20 ? normalize(n) : normalize(gB3.cam.xyz - pos);
    return dot(n, gB3.cam.xyz - pos) < 0.0 ? -n : n;
}

// xyz = light the air adds on the way to the camera, w = what is left of the light behind it
float4 FxFog(float3 pos)
{
    // Worked out at the corners of smoke, which know nothing of the glass of a sight in front of its middle
    float3 none = B3FogSeen(float3(0.0, 0.0, 0.0), pos, false);
    return float4(none, saturate(B3FogSeen(float3(1.0, 1.0, 1.0), pos, false).g - none.g));
}

// Light of a flash or fire at a point (without N.L). A negative strength means TC's own numbers.
float3 FxFlash(uint i, float3 pos, out float3 L)
{
    float3 to = FX_LIGHT_POS[i].xyz - pos;
    float d2 = dot(to, to);
    float d = sqrt(max(d2, 1e-6));
    L = to / d;
    float4 c = FX_LIGHT_COLOR[i];
    float inv = FX_LIGHT_POS[i].w;
    float att = saturate(1.0 - d * inv);
    att = att * att / (1.5 + d2 * 0.045);
    float3 e = min(c.rgb * c.w * att, float3(2.6, 2.2, 1.8)) * (B3LightScale() * 0.32);
    if (c.w < 0.0) e = c.rgb * (-c.w * max(1.0 / (d2 + 1.0) - inv * inv / (1.0 + inv * inv), 0.0));
    if (c.w < -1.5) // a lamp, see B3LampLight
    {
        float4 beam = FX_LIGHT_POS[min(i + 1u, 31u)];
        float4 more = FX_LIGHT_COLOR[min(i + 1u, 31u)];
        float edge = saturate((dot(-L, beam.xyz) - beam.w) / max(more.x - beam.w, 1e-4));
        float fade = saturate(1.0 - d2 * inv * inv);
        e = c.rgb * (edge * edge * (3.0 - 2.0 * edge) * fade * fade * more.y / (d2 + more.y));
    }
    return e;
}

float FxSun(float3 pos);

// On the maps of other games the light, the air and the heat picture are theirs
float3 FxOwnSun(float3 pos, out float3 to_sun);
void FxOwnSky(out float3 above, out float3 below);
float4 FxOwnFog(float3 pos);
float FxOwnHeat();                        // 1 = seen through a thermal camera that wants heat instead of colours

// x = whatever its direction, yzw = along each axis of the picture, for a cloud lit from L
float4 FxOnCloud(float3x3 frame, float3 L, float wrap)
{
    return float4(0.25 * (1.0 + wrap), mul(frame, L) * (0.5 / (1.0 + wrap)));
}

void FxOwnLight(float3 at, float3x3 frame, float wrap, out float4 r, out float4 g, out float4 b)
{
    float3 to_sun, above, below;
    float3 sun = FxOwnSun(at, to_sun);
    FxOwnSky(above, below);
    float3 mid = (above + below) * 0.5, rise = (above - below) * 0.5;
    float3 y = float3(frame[0].y, frame[1].y, frame[2].y);
    float through = saturate(dot(normalize(at - FX_CAM), to_sun));
    float4 k = FxOnCloud(frame, to_sun, wrap);
    k.x += wrap * 0.5 * through * through * through;
    r = float4(mid.r, y * rise.r) + k * sun.r;
    g = float4(mid.g, y * rise.g) + k * sun.g;
    b = float4(mid.b, y * rise.b) + k * sun.b;
    uint count = min(FX_LIGHT_COUNT, 32u);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        float4 c = FX_LIGHT_COLOR[i];
        float3 to = FX_LIGHT_POS[i].xyz - at;
        float d2 = dot(to, to), d = sqrt(max(d2, 1e-4));
        float fade = saturate(1.0 - d * FX_LIGHT_POS[i].w);
        float3 e = c.rgb * (max(c.w, 0.0) * fade * fade / (1.0 + d2 * 0.03));
        e /= 1.0 + max(e.r, max(e.g, e.b)) * 0.5;
        float4 q = FxOnCloud(frame, to / d, wrap);
        r += q * e.r;
        g += q * e.g;
        b += q * e.b;
    }
}

float2 FxCorner(uint vid)
{
    return float2(vid == 2u || vid == 4u || vid == 5u ? 1.0 : -1.0, vid == 1u || vid == 2u || vid == 4u ? 1.0 : -1.0);
}

struct FxQuadV
{
    float4 sv : SV_Position;
    float3 at : TEXCOORD0;                // place in the picture -1..1, distance along the view
    float4 light_r : TEXCOORD1;           // light = dot(light_*, float4(1, normal in the picture's frame))
    float4 light_g : TEXCOORD2;
    float4 light_b : TEXCOORD3;
    float4 fog : TEXCOORD4;
    nointerpolation float level : TEXCOORD5;
    nointerpolation uint index : TEXCOORD6;
};
)HLSL" R"HLSL(
FxQuadV FxQuadVS(uint vid : SV_VertexID, uint index : SV_InstanceID)
{
    FxQuad q = FxQuadAt(index);
    float3 right, up, fwd;
    FxCamera(right, up, fwd);
    float3 cam = FX_CAM;
    float3 ax = right, ay = up;
    if (q.kind > 1.5 && q.kind < 2.5)
    {
        ax = normalize(cross(abs(q.dir.y) < 0.95 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0), q.dir));
        ay = cross(q.dir, ax);
    }
    else if (q.kind > 0.5 && q.kind < 3.5)
    {
        ax = q.dir;
        ay = cross(q.pos - cam, ax);
        ay = dot(ay, ay) > 1e-10 ? normalize(ay) : up;
    }
    float s, c;
    sincos(q.turn, s, c);
    float3 rx = ax * c + ay * s, ry = ay * c - ax * s;
    float2 corner = FxCorner(vid);
    float2 o = (corner - q.pivot) * q.half_size;
    float3 pos = q.pos + rx * o.x + ry * o.y;

    FxQuadV v;
    v.sv = mul(float4(pos, 1.0), FX_VIEWPROJ);
    v.at = float3(corner, dot(pos - cam, fwd));
    v.index = index;
    v.fog = float4(0.0, 0.0, 0.0, 1.0);
    [branch]
    if (!B3On()) v.fog = FxOwnFog(pos);
    else if (q.in_hand < 0.5) v.fog = FxFog(pos);

    float2 texels = q.uv_size * 4096.0;
    float2 pixels = 2.0 * q.half_size * FX_PROJ[1][1] * 0.5 * FX_SCREEN.y / max(dot(q.pos - cam, fwd), 0.05);
    float most = max(log2(min(texels.x, texels.y)) - 2.0, 0.0);
    v.level = clamp(log2(max(texels.x / max(pixels.x, 0.5), texels.y / max(pixels.y, 0.5))), 0.0, most);

    v.light_r = v.light_g = v.light_b = float4(0.0, 0.0, 0.0, 0.0);
    [branch]
    if (q.light > 0.0 && !B3On())
    {
        float3 rz = cross(ry, rx);
        if (dot(rz, cam - q.pos) < 0.0) rz = -rz;
        FxOwnLight(q.pos + (pos - q.pos) * 0.6, float3x3(rx, ry, rz), q.wrap, v.light_r, v.light_g, v.light_b);
    }
    else if (q.light > 0.0)
    {
        B3_SRV(Texture3D<float4>, b3Field0, 2)
        B3_SRV(Texture3D<float4>, b3Field1, 3)
        B3_SRV(Texture3D<float4>, b3Field2, 4)
        B3_SRV(Texture3D<float4>, b3Field3, 5)
        B3_SRV(StructuredBuffer<B3Lamp>, b3Lamps, 7)
        B3_SRV(StructuredBuffer<uint>, b3LampIndices, 9)
        float3 rz = cross(ry, rx);
        if (dot(rz, cam - q.pos) < 0.0) rz = -rz;
        // Corners of a big cloud can be inside a wall or the ground, where there is no light
        float3 at = q.pos + (pos - q.pos) * 0.6;
        float3 uvw = (at - gB3.field_min.xyz) * gB3.field_scale.xyz + gB3.field_texel.xyz;
        float4 fr = b3Field0.SampleLevel(B3_CLAMP, uvw, 0), fg = b3Field1.SampleLevel(B3_CLAMP, uvw, 0);
        float4 fb = b3Field2.SampleLevel(B3_CLAMP, uvw, 0), fs = b3Field3.SampleLevel(B3_CLAMP, uvw, 0);
        float3x3 frame = float3x3(rx, ry, rz);
        float sky = fs.w * 0.866;
        float3 day = lerp(float3(1.0, 1.0, 1.0), gB3.daylight.rgb, saturate(sky * 4.0)) * B3Power(at).x;
        float3 mid = (gB3.sky_light.rgb + gB3.ground_light.rgb) * 0.5, rise = (gB3.sky_light.rgb - gB3.ground_light.rgb) * (0.5 * sky);
        float3 y = float3(rx.y, ry.y, rz.y);
        float3 gs = mul(frame, fs.xyz) * 1.1547;
        // A cloud is lit around its edge as well, and against the light some of it comes through
        float2 body = float2(0.25 * (1.0 + q.wrap), 0.5 / (1.0 + q.wrap));
        float through = saturate(dot(normalize(at - cam), gB3.sun_dir.xyz));
        float4 r = float4(fr.w * 0.866 * day.r + sky * mid.r, mul(frame, fr.xyz) * (1.1547 * day.r) + gs * mid.r + y * rise.r);
        float4 g = float4(fg.w * 0.866 * day.g + sky * mid.g, mul(frame, fg.xyz) * (1.1547 * day.g) + gs * mid.g + y * rise.g);
        float4 b = float4(fb.w * 0.866 * day.b + sky * mid.b, mul(frame, fb.xyz) * (1.1547 * day.b) + gs * mid.b + y * rise.b);
        [branch]
        if (gB3.sun_color.w > 0.5 && fs.w > 0.004)
        {
            float3 sun = gB3.sun_color.rgb * (FxSun(at) * saturate(fs.w * 12.0));
            float4 k = float4(body.x + q.wrap * 0.5 * through * through * through, mul(frame, gB3.sun_dir.xyz) * body.y);
            r += k * sun.r;
            g += k * sun.g;
            b += k * sun.b;
        }
        uint2 range = B3LampRange(at);
        uint count = min(range.y, 24u);
        float3 L;
        [loop]
        for (uint i = 0u; i < count; ++i)
        {
            float3 e = B3LampLight(b3Lamps[b3LampIndices[range.x + i]], at, L);
            float4 k = float4(body.x, mul(frame, L) * body.y);
            r += k * e.r;
            g += k * e.g;
            b += k * e.b;
        }
        uint flashes = min(FX_LIGHT_COUNT, 32u);
        [loop]
        for (uint j = 0u; j < flashes; ++j)
        {
            float3 e = FxFlash(j, at, L);
            e /= 1.0 + max(e.r, max(e.g, e.b)) * 0.12; // smoke right at a flash would be nothing but white
            float4 k = float4(body.x, mul(frame, L) * body.y);
            r += k * e.r;
            g += k * e.g;
            b += k * e.b;
        }
        [branch]
        if (q.glow > 0.0) // the flames in the middle of a bank of smoke
        {
            float4 k = float4(body.x, mul(frame, q.dir) * body.y) * q.glow;
            r += k;
            g += k * 0.42;
            b += k * 0.12;
        }
        v.light_r = r;
        v.light_g = g;
        v.light_b = b;
    }
    return v;
}

struct FxQuadOut
{
    float4 color : SV_Target0;            // a = how new the pixel is, for the antialiasing over time
    float4 cover : SV_Target1;            // a = how much of what is behind it goes away
};

float FxFresh(float3 c, float a)
{
    float glow = max(c.r, max(c.g, c.b));
    return saturate(a * 0.7 + glow / (glow + 0.25));
}

FxQuadOut FxQuadPS(FxQuadV i)
{
    FxQuadOut o;
    FxQuad q = FxQuadAt(i.index);
    float2 inset = min(exp2(ceil(i.level)) * 0.5 / 4096.0, q.uv_size * 0.25);
    float2 u = clamp(float2(i.at.x * 0.5 + 0.5, 0.5 - i.at.y * 0.5) * q.uv_size, inset, q.uv_size - inset);
    float4 t = FxSheet(q.uv.xy + u, i.level);
    [branch]
    if (q.blend > 0.004) t = lerp(t, FxSheet(q.uv.zw + u, i.level), q.blend);
    [branch]
    if (q.kind > 2.5)
    {
        // Without a picture. 3: the beam before a lamp, at the glass level_min times as wide as at its end, where level_max
        // of its light is left; 4: a dot
        float along = i.at.x * 0.5 + 0.5;
        t = float4(1.0, 1.0, 1.0, q.kind > 3.5 ? saturate(2.0 - 2.0 * dot(i.at.xy, i.at.xy)) : abs(i.at.y) < lerp(q.level_min, 1.0, along) ? lerp(1.0, q.level_max, along) : 0.0);
        q.level_min = 0.0;
        q.level_max = 1.0;
    }
    // A power below one lifts the faint rim of a picture into sight: it needs a soft end
    float shape = saturate((t.a - q.level_min) / max(q.level_max - q.level_min, 1e-3));
    float a = pow(shape, max(q.level_power, 1e-3)) * saturate(shape * 14.0) * q.alpha;
    if (a < 0.002) discard;
    if (q.in_hand < 0.5) a *= saturate((i.at.z - 0.1) / (0.3 * max(q.half_size.x, q.half_size.y) + 0.1));
    if (q.soft > 0.0) a *= saturate((FxLinear(FxDepth(int2(i.sv.xy))) - i.at.z) / q.soft);
    float3 c = q.color * pow(max(t.rgb, 0.0), 2.2);
    [branch]
    if (!B3On() && FxOwnHeat() > 0.5)
    {
        // Flames are the hottest thing in sight, smoke cools down at once and only veils what is behind it
        float hot = q.light == 0.0 ? 2.6 * saturate(dot(c, float3(0.6, 0.35, 0.05))) : 0.34;
        float veil = q.light == 0.0 ? 0.0 : 0.45 * a;
        o.color = float4((hot * (q.light == 0.0 ? a : veil)).xxx, FxFresh(hot.xxx, a));
        o.cover = veil.xxxx;
        return o;
    }
    if (q.light <= 0.0)
    {
        // Glows, or (below zero) has its final colour whatever the light
        float hides = q.light < 0.0 ? a : 0.0;
        c = min(c, 4000.0) * (a * i.fog.w) + i.fog.rgb * hides;
        o.color = float4(c, FxFresh(c, hides));
        o.cover = hides.xxxx;
        return o;
    }

    float2 side = float2(i.at.x, i.at.y);
    float3 n = float3(side, sqrt(saturate(1.0 - dot(side, side) * 0.5)));
    float3 map = float3(0.0, 0.0, 1.0);
    [branch]
    if (q.normal_uv.x > 0.0)
    {
        float level = max(i.level - 1.0, 0.0);
        float4 m = FxNormalSheet((q.uv.xy + u) * q.normal_uv.xy + q.normal_uv.zw, level);
        [branch]
        if (q.blend > 0.004) m = lerp(m, FxNormalSheet((q.uv.zw + u) * q.normal_uv.xy + q.normal_uv.zw, level), q.blend);
        map = m.rag * 2.0 - 1.0;
    }
    n = normalize(lerp(n, map, q.normal_blend));
    float4 k = float4(1.0, n);
    float3 light = float3(dot(i.light_r, k), dot(i.light_g, k), dot(i.light_b, k));
    light = max(light, float3(i.light_r.x, i.light_g.x, i.light_b.x) * 0.15) * q.light;
    c = (c * light * i.fog.w + i.fog.rgb) * a;
    o.color = float4(c, FxFresh(max(c - 1.0, 0.0), a));
    o.cover = float4(a, a, a, a);
    return o;
}

float4 FxFullVS(uint vid : SV_VertexID) : SV_Position
{
    return float4(vid == 1u ? 3.0 : -1.0, vid == 2u ? 3.0 : -1.0, 0.0, 1.0);
}

float4 FxZeroPS() : SV_Target0 { return float4(0.0, 0.0, 0.0, 0.0); }
)HLSL" R"HLSL(
// ---------------------------------------------------------------------------------------------------- marks on surfaces
struct FxBoxV
{
    float4 sv : SV_Position;
    nointerpolation uint index : TEXCOORD0;
};

float3 FxBoxCorner(uint vid)
{
    uint face = vid / 6u, k = vid % 6u;
    float s = (face & 1u) != 0u ? 1.0 : -1.0;
    float2 q = float2(k == 1u || k == 2u || k == 4u ? 1.0 : -1.0, k == 2u || k == 4u || k == 5u ? 1.0 : -1.0);
    q.x *= s;
    uint axis = face >> 1;
    return axis == 0u ? float3(s, q.x, q.y) : axis == 1u ? float3(q.y, s, q.x) : float3(q.x, q.y, s);
}

struct FxMark
{
    float3 pos;
    float3 geom;
    float3 N;
    float3 albedo;
    float alpha;
    float rough;
};

float4 FxDecalMap(FxDecal d, uint which, float2 uv, float2 dx, float2 dy);

// What a mark looks like on the surface behind a pixel; alpha 0 = nothing
FxMark FxReadMark(float2 sv, FxDecal d)
{
    FxMark m;
    int2 px = int2(sv);
    float3 cam = gB3.cam.xyz;
    m.pos = cam + FxRay(sv) * FxLinear(FxDepth(px));
    m.geom = m.N = float3(0.0, 1.0, 0.0);
    m.albedo = float3(0.0, 0.0, 0.0);
    m.alpha = 0.0;
    m.rough = 0.85;
    float3 rel = m.pos - d.pos;
    float3 sx = d.x / dot(d.x, d.x), sy = d.y / dot(d.y, d.y), sz = d.z / dot(d.z, d.z);
    float3 l = float3(dot(rel, sx), dot(rel, sy), dot(rel, sz));
    [branch]
    if (max(abs(l.x), max(abs(l.y), abs(l.z))) < 1.0)
    {
        m.geom = FxSurfaceNormal(px, m.pos);
        float facing = -dot(m.geom, normalize(d.z));
        float fade = saturate((facing - d.clip) * 8.0) * saturate((1.0 - abs(l.z)) * 4.0) * d.alpha;
        // How the picture is stretched on the screen, on the plane of the surface
        float3 eye = m.pos - cam;
        float h = dot(eye, m.geom);
        float3 rx = FxRay(sv + float2(1.0, 0.0)), ry = FxRay(sv + float2(0.0, 1.0));
        float3 ex = rx * (h / min(dot(rx, m.geom), -1e-3)) - eye, ey = ry * (h / min(dot(ry, m.geom), -1e-3)) - eye;
        float2 span = float2(d.uv.z - d.uv.x, (d.uv.w - d.uv.y) * d.repeat_v) * float2(0.5, -0.5);
        float2 dx = float2(dot(ex, sx), dot(ex, sy)) * span, dy = float2(dot(ey, sx), dot(ey, sy)) * span;
        float2 place = float2(l.x * 0.5 + 0.5, (0.5 - l.y * 0.5) * d.repeat_v);
        float2 uv = d.uv.xy + place * (d.uv.zw - d.uv.xy);
        float3 X = normalize(d.x), Y = normalize(d.y);
        if (d.kind > 3.5 && d.kind < 4.5) uv.x = m.pos.x * 0.5;
        if (d.kind > 0.5 && d.kind < 1.5 && d.extra_map >= 0)
        {
            float height = FxDecalMap(d, 2u, uv, dx, dy).r * 2.0 - 1.0;
            float3 V = normalize(-eye);
            uv += float2(dot(V, X), -dot(V, Y)) * (0.1 * height) * abs(d.uv.zw - d.uv.xy);
        }
        float4 t = FxDecalMap(d, 0u, uv, dx, dy);
        float a = d.channel < 0.5 ? t.r : d.channel < 1.5 ? t.g : d.channel < 2.5 ? t.b : t.a;
        a *= d.strength;
        m.albedo = d.black > 0.5 ? float3(0.004, 0.004, 0.004) : pow(max(t.rgb, 0.0), 2.2);
        if (d.kind > 1.5 && d.kind < 2.5)
        {
            m.albedo *= float3(0.64, 0.05, 0.05);
            m.rough = 0.32;
        }
        else if (d.kind > 2.5 && d.kind < 3.5)
        {
            float dry = 1.0 - saturate((0.5 + d.age) * 0.15);
            a = saturate((t.r - dry * dry) * 10.0);
            m.albedo = float3(0.052, 0.004, 0.004) + float3(0.075, 0.0, 0.0) * t.g;
            m.rough = 0.16;
        }
        else if (d.kind > 5.5)
        {
            float dark = pow(max(t.r, 0.0), 2.2), fresh = saturate(t.g * 1.05 - 0.05);
            a = 1.0 - (1.0 - fresh) * dark;
            float3 under = float3((d.tint >> 16u) & 255u, (d.tint >> 8u) & 255u, d.tint & 255u) / 255.0;
            m.albedo = pow(under, 2.2) * (fresh * dark / max(a, 1e-3));
        }
        else if (d.kind > 4.5)
        {
            float w = d.extra_map >= 0 ? FxDecalMap(d, 2u, m.pos.xz * 0.3, float2(ex.x, ex.z) * 0.3, float2(ey.x, ey.z) * 0.3).r : 0.5;
            a = a < 0.5 ? 2.0 * a * w : 1.0 - 2.0 * (1.0 - a) * (1.0 - w);
        }
        m.alpha = saturate(a) * fade;
        m.N = m.geom;
        [branch]
        if (d.normal_map >= 0 && m.alpha > 0.004)
        {
            float4 n = FxDecalMap(d, 1u, uv, dx, dy);
            float2 e = float2(n.r * n.a, n.g) * 2.0 - 1.0;
            m.N = normalize(m.geom * sqrt(saturate(1.0 - dot(e, e))) + X * e.x + Y * e.y);
        }
    }
    return m;
}

FxBoxV FxDecalVS(uint vid : SV_VertexID, uint index : SV_InstanceID)
{
#ifdef B3_DX12
    uint i = index;
#else
    uint i = index + (uint)fxFirst.x;
#endif
    FxDecal d = FxDecalAt(i);
    float3 c = FxBoxCorner(vid);
    if (dot(cross(d.x, d.y), d.z) < 0.0) c.x = -c.x;
    FxBoxV v;
    v.sv = mul(float4(d.pos + d.x * c.x + d.y * c.y + d.z * c.z, 1.0), FX_VIEWPROJ);
    v.index = i;
    return v;
}

// ------------------------------------------------------------------------------------------------------------- soldiers
FxBoxV FxPersonVS(uint vid : SV_VertexID, uint index : SV_InstanceID)
{
    FxPerson p = FxPersonAt(index);
    FxBoxV v;
    v.sv = mul(float4(p.middle + FxBoxCorner(vid) * p.radius, 1.0), FX_VIEWPROJ);
    v.index = index;
    return v;
}

// How much of the light from around a soldier's body takes away from a surface, 0 = nothing
float FxBodyShade(FxPerson p, float3 pos, float3 n)
{
    float3 rel = pos - p.middle;
    float near = saturate((1.0 - dot(rel, rel) / (p.radius * p.radius)) * 2.5);
    if (near <= 0.0) return 0.0;
    float open = 1.0;
    uint first = (uint)p.first, count = min((uint)p.count, 16u);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        FxBall b = FxBallAt(first + i);
        float3 d = b.pos - pos;
        float d2 = max(dot(d, d), b.radius * b.radius);
        open *= 1.0 - saturate(dot(n, d) * rsqrt(d2)) * (b.radius * b.radius / d2);
    }
    return (1.0 - open) * near * p.shade;
}
)HLSL";

} // namespace turncoat::render::tchlsl
