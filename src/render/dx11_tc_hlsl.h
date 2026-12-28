#pragma once
// Shader text of the TC look for the forward renderer (DX11). CommonWithLook() goes before the text of every world
// shader; kTcStaticHLSL goes after kStaticBody and shades the pieces of a TC level.

#include "tc_look_hlsl.h"
#include "tc_flash_hlsl.h"
#include "dx11_shaders.h"
#include "vehicle_soot_hlsl.h"

#include <string>

namespace turncoat::render::shaders {

inline constexpr const char* kTcForwardHLSL = R"HLSL(
static float b3Dither = -1.0; // noise of this pixel; shaders that know where they draw set it with B3SetDither
void B3SetDither(float2 px) { b3Dither = frac(52.9829189 * frac(dot(px + 5.588238 * fmod(gB3.cam.w, 64.0), float2(0.06711056, 0.00583715)))); }

float2 B3Spiral(uint k, float turn)
{
    float s, c;
    sincos((float)k * 2.3999632 + turn * 6.2831853, s, c);
    return float2(c, s);
}

// Light of the sun that gets past the shadow maps of a TC level. Every sample is compared with the height the surface
// itself has there, so shadows start right at the foot of things; their edges soften with the distance to what throws them
float B3SunShadow(float3 pos, float3 n, Texture2DArray<float> maps, SamplerComparisonState samp)
{
    float dither = b3Dither >= 0.0 ? b3Dither : Hash12(pos.xz * 7.13 + pos.y * 3.71);
    uint map = 3u;
    float3 at = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint c = 0u; c < 3u; ++c)
    {
        at = mul(float4(pos, 1.0), gLightViewProj[c]).xyz;
        if (max(abs(at.x), abs(at.y)) + dither * 0.06 < 0.97 && at.z > 0.0 && at.z < 1.0) { map = c; break; }
    }
    if (map > 2u) return 1.0;

    row_major float4x4 m = gLightViewProj[map];
    float3 X = float3(m._11, m._21, m._31), Y = float3(m._12, m._22, m._32), Z = float3(m._13, m._23, m._33);
    float across = length(X) * 0.5, deep = length(Z); // of the map in one metre
    float texel = gCascadeSplits.w / across;
    float3 lie = float3(dot(n, X) / (across * 2.0), dot(n, Y) / (across * 2.0), dot(n, Z) / deep);
    float2 rise = lie.z < -0.01 ? float2(-lie.x, lie.y) / lie.z : float2(0.0, 0.0);
    rise *= min(1.0, 12.0 / max(length(rise), 1e-3));
    float2 uv = at.xy * float2(0.5, -0.5) + 0.5;
    float z = at.z - deep * (0.012 + texel * 0.6 * (abs(rise.x) + abs(rise.y)));

    float reach = max(min(0.35, texel * 12.0), texel), shut = 0.0, gap = 0.0;
    [unroll]
    for (uint k = 0u; k < 8u; ++k)
    {
        float2 o = B3Spiral(k, dither) * (reach * ((float)k + dither) / 8.0);
        float d = z + deep * dot(rise, o) - maps.Load(int4(int2((uv + o * across) / gCascadeSplits.w), (int)map, 0));
        if (d > 0.0) { shut += 1.0; gap += d; }
    }
    if (shut < 0.5) return 1.0;
    float wide = clamp(gap / (shut * deep) * 0.009, texel * 0.75, reach), sum = 0.0;
    [unroll]
    for (uint j = 0u; j < 12u; ++j)
    {
        float2 o = B3Spiral(j, dither) * (wide * sqrt(((float)j + 0.5) / 12.0));
        sum += maps.SampleCmpLevelZero(samp, float3(uv + o * across, (float)map), z + deep * dot(rise, o));
    }
    return sum / 12.0;
}

// Whether to ask the shadow maps at all: B3SunLight keeps the sun out of the halls below the ground of a level anyway
bool B3SunAsked(float3 pos, float3 n)
{
    float open = gB3.sun_color.w > 0.5 ? 1.0 : 0.0;
    [branch]
    if (open > 0.5 && pos.y < gB3.field_texel.w) open = B3UnderSky(pos, n);
    return open > 0.0;
}

// Of the sun on a piece of the level. Bumps of a surface that faces away from the sun do not catch it either
float B3SunOn(float3 pos, float3 geomN, uint kind, Texture2DArray<float> maps, SamplerComparisonState samp)
{
    float sun = 0.0;
    [branch]
    if (kind == 3u || dot(geomN, gB3.sun_dir.xyz) > 0.005) sun = SampleShadowCSM(pos + gB3.sun_dir.xyz * (kind == 3u ? B3LeafDepth : 0.0), geomN, maps, samp);
    return sun;
}

// Light of a flash or fire at distance d (squared d2). A negative strength marks TC's own lights with TC's own falloff.
float3 B3FlashLight(float4 color, float inv_radius, float d2, float d, float3 pos)
{
    float att = saturate(1.0 - d * inv_radius);
    att = att * att / (1.5 + d2 * 0.045);
    float3 r = min(color.rgb * color.w * att, float3(2.6, 2.2, 1.8)) * (B3LightScale() * 0.32);
    [branch] if (color.w < 0.0) r = color.rgb * B3FlashFall(color.w, inv_radius, d2, pos);
    return r;
}

// A lamp takes two entries: strength -2 and next to it the axis of its beam. L points from the surface to the lamp.
float3 B3LampLight(uint i, float3 L, float d2)
{
    float4 beam = gLightPosRad[min(i + 1u, 31u)];
    float4 more = gLightColInt[min(i + 1u, 31u)]; // x cosine of the bright middle, y square of the distance where it has halved
    float c = dot(-L, beam.xyz);
    float edge = saturate((c - beam.w) / max(more.x - beam.w, 1e-4));
    float fade = saturate(1.0 - d2 * gLightPosRad[i].w * gLightPosRad[i].w);
    return gLightColInt[i].rgb * (edge * edge * (3.0 - 2.0 * edge) * fade * fade * more.y / (d2 + more.y));
}

// Flashes and fires of this moment, the lights the renderer picks for each frame
float3 B3Flashes(B3Surface s)
{
    float3 F0 = B3F0(s.albedo, s.metallic);
    float NV = max(dot(s.N, s.V), 1e-3);
    // The gun in hand is right behind its own flash; at full strength it would glitter with every shot,
    // and as one point before the eye (like in DX12) its sides get some of the light, too
    float share = s.kind == 2u ? 0.35 : 1.0, rough = max(s.rough, s.kind == 2u ? 0.45 : 0.15);
    float3 at = s.kind == 2u ? gCamPosTime.xyz - s.V * 0.45 : s.pos;
    float3 r = float3(0.0, 0.0, 0.0);
    uint count = min(gLightCount, kMaxDynamicLights);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        float3 to = gLightPosRad[i].xyz - at;
        float d2 = dot(to, to);
        float d = sqrt(max(d2, 1e-4));
        if (d * gLightPosRad[i].w < 1.0)
        {
            float3 L = to / d;
            float NL = saturate(dot(s.N, L));
            float3 e = gLightColInt[i].w < -1.5 ? B3LampLight(i, L, d2) : B3FlashLight(gLightColInt[i], gLightPosRad[i].w, d2, d, at);
            r += e * share * (s.albedo * B3Matte(s.metallic) * NL + B3Gloss(s, L, NV, NL, F0, rough));
        }
    }
    return r;
}

static float b3Warm = 0.0; // set by the shader of people before it asks for light

B3Surface B3MakeSurface(float3 pos, float3 N, float3 V, float3 albedo, float metallic, float rough, float ao, float shadow, float4 baked, uint kind)
{
    B3Surface s;
    s.pos = pos;
    s.N = N;
    s.V = V;
    s.albedo = saturate(albedo);
    s.metallic = metallic > -0.5 ? saturate(metallic) : metallic;
    s.rough = clamp(rough, 0.04, 1.0);
    s.ao = saturate(ao);
    s.sun = shadow * B3CloudShadow(pos); // not less where the baked light sees no sky: it takes glass roofs for solid ones
    s.baked = baked;
    s.kind = kind;
    s.warm = b3Warm;
    return s;
}

// Parts of the light B3Lit found last: from all around, out of the cubes; and the share of a mirror image the surface throws back
static float3 b3Around = float3(0.0, 0.0, 0.0), b3Mirrored = float3(0.0, 0.0, 0.0), b3MirrorShare = float3(0.0, 0.0, 0.0);
static bool b3Seen = false; // set by shaders whose pixels dx11_tc_mirror.cpp sees: it brings the clear mirror images

// How much of a clear mirror image of what is around a surface shows, the rest are the cubes. As with the rays of DX12
float B3MirrorShow(float rough, float3 pos)
{
    return (1.0 - smoothstep(0.20, 0.42, rough)) * (1.0 - smoothstep(60.0, 90.0, length(pos - gB3.cam.xyz)));
}

// All light on a surface; shadow = what the shadow maps leave of the sun
float3 B3Lit(float3 pos, float3 N, float3 V, float3 albedo, float metallic, float rough, float ao, float shadow, float4 baked, uint kind)
{
    B3Surface s = B3MakeSurface(pos, N, V, albedo, metallic, rough, ao, shadow, baked, kind);
    b3Around = s.albedo * B3Matte(s.metallic) * max(B3Ambient(s.baked, s.N, s.pos) + (s.kind == 1u ? B3Person(s.N) * B3Power(s.pos).z : 0.0), 0.0);
    b3MirrorShare = B3Reflect(s, float3(1.0, 1.0, 1.0));
    b3Mirrored = float3(0.0, 0.0, 0.0);
    float cubes = b3Seen ? 1.0 - B3MirrorShow(s.rough, s.pos) : 1.0;
    [branch]
    if (cubes > 0.004) b3Mirrored = b3MirrorShare * B3Mirror(s.pos, s.N, reflect(-s.V, s.N), B3MirrorRough(s)) * cubes;
    return B3Light(s) + b3Mirrored + B3Flashes(s);
}

// What is drawn into a TC level before the sky: its colour, and for contact shade and mirror images (dx11_tc_mirror.cpp)
// what the colour is made of. Hair is mixed into all of them, so each has an alpha
struct B3Out
{
    float4 color  : SV_Target0;
    float4 normal : SV_Target1; // xy: folded into a square
    float4 mirror : SV_Target2; // root of the share of a mirror image, roughness
    float4 parts  : SV_Target3; // xy: of the brightness: from all around, out of the cubes
};

// seen = the light of B3Lit after the fog
B3Out B3Put(float4 seen, float3 pos, float3 N, float rough, bool baked)
{
    float len = length(pos - gB3.cam.xyz);
    float haze = max(B3Curve(gB3.fog_curve, saturate((len - gB3.fog.x) * gB3.fog.y)), gB3.daylight.w * (1.0 - exp(-len * 0.006)));
    float clear = (1.0 - haze) * // what the fog leaves of it, see B3Fog
        (1.0 - B3Curve(gB3.fog_color_curve, saturate((len - gB3.fog.z) * gB3.fog.w)));
    float around = B3Luma(b3Around);
    if (baked) around *= 1.0 - saturate(around * 2.0); // bright baked light holds the shade of corners already
    float2 n = N.xz / (abs(N.x) + abs(N.y) + abs(N.z));
    if (N.y < 0.0) n = (1.0 - abs(n.yx)) * float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    B3Out o;
    o.color = seen;
    o.normal = float4(n * 0.5 + 0.5, 0.0, 1.0);
    o.mirror = b3Seen ? float4(sqrt(saturate(b3MirrorShare)), rough) : float4(0.0, 0.0, 0.0, 1.0);
    o.parts = float4(saturate(float2(around, B3Luma(b3Mirrored)) * (clear / max(B3Luma(seen.rgb), 1e-6))), 0.0, 1.0);
    return o;
}
)HLSL";

inline std::string CommonWithLook() {
    return std::string(render::tchlsl::kTcLookHLSL) + "\n" + render::kVehicleSootHLSL + render::kMuzzleFlashHLSL + kCommonHeader + kTcForwardHLSL;
}

inline constexpr const char* kTcStaticHLSL = R"HLSL(
// Opaque pieces of a TC level: baked light, lamps, sun, glowing lamps and signs
B3Out TcStaticPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace)
{
    B3SetDither(i.pos.xy);
    b3Seen = true;
    float4 tex = gDiffuseTex.Sample(gAnisoWrap, i.uv);
    float4 specRaw = gSpecTex.Sample(gAnisoWrap, i.uv);
    float4 det = gDetailTex.Sample(gAnisoWrap, i.detailInfo.xy);
    bool hasDetail = gMatExtra2.x > 0.5;
    float2 normUv = i.detailInfo.w > 0.5 ? i.detailInfo.xy : i.uv;
    float3 geomN = normalize(isFrontFace ? i.normal : -i.normal);
    float3 N = SampleNormalAndGlossEx(geomN, i.worldPos, normUv, gNormalTex, gAnisoWrap, 0.92, gMatTexFlags.z, gMatPbrExtra.w).xyz;
    if (gMatParams.z > 0.01) clip(((hasDetail && gMatExtra2.y > 0.5) ? det.a : tex.a) - gMatParams.z);

    float3 albedo = SrgbToLinear(tex.rgb) * i.tint.rgb * gColorTint.rgb;
    if (hasDetail) albedo = saturate(albedo * SrgbToLinear(det.rgb * 1.25));

    uint matClass = (uint)(gMatPbrExtra.x + 0.5);
    float roughScale = gMatPbrExtra.y > 0.01 ? gMatPbrExtra.y : 1.0;
    float metalScale = saturate(gMatPbrExtra.z);
    float rough = clamp(gMatParams.x, 0.05, 0.98);
    float metal = saturate(gMatParams.y);
    if (gMatTexFlags.x > 0.5)
    {
        float3 sp = gMatTexFlags.y > 0.5 ? float3(specRaw.r, 1.0, specRaw.r) : specRaw.rgb;
        albedo = saturate(albedo * lerp(0.65, 1.08, sp.g));
        if (matClass == 1u)      { rough = clamp(lerp(0.92, 0.56, sp.b) * roughScale, 0.54, 0.96); metal = clamp(max(metalScale, sp.r * 0.16), 0.0, 0.22); }
        else if (matClass == 2u) { rough = clamp(lerp(0.72, 0.20, sp.b) * roughScale, 0.16, 0.78); metal = clamp(lerp(0.18, 0.88, smoothstep(0.22, 0.78, sp.r)) * max(metalScale, 0.55), 0.12, 0.92); }
        else if (matClass == 3u) { rough = clamp(lerp(0.42, 0.10, sp.b) * roughScale, 0.08, 0.48); metal = clamp(lerp(0.10, 0.55, sp.r) * max(metalScale, 0.45), 0.06, 0.65); }
        else if (matClass == 4u) { rough = clamp(lerp(0.88, 0.60, sp.b) * roughScale, 0.55, 0.94); metal = 0.02; }
        else if (matClass == 7u || matClass == 8u) { rough = clamp(lerp(0.95, 0.62, sp.b) * roughScale, 0.58, 0.96); metal = clamp(sp.r * 0.05, 0.0, 0.06); }
        else                     { rough = clamp(lerp(0.90, 0.32, sp.b) * roughScale, 0.20, 0.94); metal = clamp(max(metal, metalScale) * lerp(0.45, 1.25, sp.r), 0.0, 0.85); }
    }
    else if (matClass == 1u) { rough = clamp(0.84 * roughScale, 0.54, 0.96); metal = min(metalScale, 0.22); }
    else if (matClass == 2u) { rough = clamp(0.36 * roughScale, 0.18, 0.72); metal = clamp(max(metalScale, 0.68), 0.35, 0.92); }
    else if (matClass == 3u) { rough = clamp(0.18 * roughScale, 0.08, 0.42); metal = clamp(max(metalScale, 0.28), 0.10, 0.78); }
    else if (matClass == 4u) { rough = clamp(0.76 * roughScale, 0.55, 0.92); metal = 0.02; }
    else if (matClass == 7u || matClass == 8u) { rough = clamp(0.86 * roughScale, 0.58, 0.96); metal = 0.02; }

    bool leaf = matClass == 4u || (matClass == 0u && gMatParams.z > 0.05 && gMatParams.w < 0.15 &&
                                   albedo.g >= albedo.r * 0.85 && albedo.g >= albedo.b * 0.85);

    // Soot of damaged buildings; the renderer passes the damage as tint.w = -1 - damage
    float damage = i.tint.w < -1.001 ? saturate(-(i.tint.w + 1.0)) : 0.0;
    if (damage > 0.10)
    {
        float soot = Fbm4(i.worldPos.xz * 0.38 + i.worldPos.yy * 0.45);
        albedo = lerp(albedo, float3(0.05, 0.048, 0.045), saturate(damage * soot * 1.25));
        rough = lerp(rough, 0.95, damage * 0.7);
    }

    float4 baked = B3BakedOn(i, N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, N)) shadow = B3SunOn(i.worldPos, geomN, leaf ? 3u : 0u, gShadowMap, gShadowSamp);
    float3 c = B3Lit(i.worldPos, N, normalize(gCamPosTime.xyz - i.worldPos), albedo, metal, rough, 1.0, shadow, baked, leaf ? 3u : 0u);

    float glow = gMatExtra2.w;
    [branch]
    if (glow > 0.0)
    {
        float bright = max(albedo.r, max(albedo.g, albedo.b));
        float3 lamp = i.light > 0.5 ? B3LampGlow((uint)(i.light + 0.5) - 1u) : float3(1.0, 1.0, 1.0);
        c += albedo * smoothstep(0.10, 0.45, bright) * glow * lamp * (i.light > 0.5 && B3LampLit((uint)(i.light + 0.5) - 1u) ? 1.0 : B3Power(i.worldPos).y);
    }
    return B3Put(float4(B3Fog(c, i.worldPos), 1.0), i.worldPos, N, rough, true);
}

// Whatever else is drawn with the general shader
B3Out TcThingPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace)
{
    return B3Put(StaticPS(i, isFrontFace), i.worldPos, normalize(isFrontFace ? i.normal : -i.normal), 1.0, false);
}
)HLSL";

// Guns and what else is carried on TC maps; goes after kStaticBody and kTcGunHLSL. Mode 7 = held by the player
inline constexpr const char* kTcGunForwardHLSL = R"HLSL(
cbuffer GunPaintCB : register(b7)
{
    B3Paint gPaint;
};
Texture2D<float4> gScratchTex : register(t89);

B3Out TcGunPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace)
{
    b3Seen = gMatParams.w < 6.5;
    float3 geomN = normalize(isFrontFace ? i.normal : -i.normal);
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);
    float alpha = gDiffuseTex.Sample(gAnisoWrap, i.uv).a;
    B3GunSurf g = B3PaintGun(gPaint, gDiffuseTex, gSpecTex, gDetailTex, gScratchTex, gNormalTex, gAnisoWrap, i.uv, geomN, i.worldPos, V);
    if (gMatParams.z > 0.01) clip(alpha - gMatParams.z);
    float4 baked = B3Field(i.worldPos, g.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(i.worldPos, g.N)) shadow = SampleShadowCSM(i.worldPos, geomN, gShadowMap, gShadowSamp);
    b3Warm = saturate(i.tint.r - 1.0); // gear on the ground, seen through an infrared sight
    float3 c = B3Lit(i.worldPos, g.N, V, g.albedo * gColorTint.rgb, g.metallic, g.rough, 1.0, shadow, baked, gMatParams.w > 6.5 ? 2u : (b3Warm > 0.0 ? 1u : 0u));
    return B3Put(float4(B3Fog(c, i.worldPos), 1.0), i.worldPos, g.N, g.rough, false);
}
)HLSL";

// People on TC maps; goes after kStaticBody or kSoldierBody, kTcPaintHLSL and kTcPeopleHLSL
inline constexpr const char* kTcPeopleForwardHLSL = R"HLSL(
cbuffer WearCB : register(b8)
{
    B3Wear gWear[19]; // by uniform (SoldierCamoId)
};
Texture2D<float4> gWearTex[7]        : register(t102); // PeoplePaint::Picture
Texture2DArray<float4> gWearPatterns : register(t109);
Texture2DArray<float4> gWearMasks    : register(t110);

B3Out B3PersonLit(uint uniform_id, float2 uv, float2 uv1, float3 corner, float3 n, float3 pos, float alive, uint seen_as)
{
    b3Seen = seen_as != 2u;
    uint kind = gWear[0].kind;
    B3Wear w = gWear[min(uniform_id, 18u)];
    float4 dye = gWearPatterns.Sample(gAnisoWrap, float3(B3PatternUv(w, kind, uv, uv1), (float)w.pattern));
    float4 open = gWearMasks.Sample(gAnisoWrap, float3(uv, (float)w.mask));
    float3 V = normalize(gCamPosTime.xyz - pos);
    B3PersonSurf s = B3PaintPerson(w, kind, dye, open, gWearTex[0], gWearTex[1], gWearTex[2], gWearTex[3], gWearTex[4], gWearTex[5], gWearTex[6],
                                   gAnisoWrap, uv, uv1, corner, n, pos, V);
    if (kind == 5u) clip(s.cover - 0.4);
    float4 baked = B3Field(pos, s.N);
    float shadow = 0.0;
    [branch]
    if (B3SunAsked(pos, s.N)) shadow = SampleShadowCSM(pos, n, gShadowMap, gShadowSamp);
    b3Warm = s.warm * alive;
    float3 c = B3Lit(pos, s.N, V, s.albedo, s.metallic, s.rough, 1.0, shadow, baked, seen_as);
    return B3Put(float4(B3Fog(c, pos), kind == 6u && s.cover < 0.95 ? s.cover : 1.0), pos, s.N, s.rough, false);
}
)HLSL";

// ... soldiers, which are drawn many at once
inline constexpr const char* kTcPersonHLSL = R"HLSL(
B3Out TcPersonPS(SoldierVSOut i, bool front : SV_IsFrontFace)
{
    return B3PersonLit(i.camoMeta & 0xFFFFu, i.uv, i.uv1, i.corner, normalize(front ? i.normal : -i.normal), i.worldPos, (i.camoMeta >> 31) != 0u ? 0.0 : 1.0, 1u);
}

// Without the pictures of their clothes
B3Out TcPlainPersonPS(SoldierVSOut i, bool front : SV_IsFrontFace)
{
    return B3Put(SoldierPS(i, front), i.worldPos, normalize(front ? i.normal : -i.normal), 1.0, false);
}
)HLSL";

// ... and one by one. gMatExtra2: x = 1 for the player's own arms, w = the uniform
inline constexpr const char* kTcDressedHLSL = R"HLSL(
StaticVSOut TcDressedVS(StaticVSIn v)
{
    StaticVSOut o = StaticVS(v);
    uint corner = (uint)max(v.tangent.z, 0.0);
    o.detailInfo = float4(v.tangent.xy, 0.0, 0.0);
    o.localPos = float3(corner & 255u, (corner >> 8) & 255u, corner >> 16) / 255.0;
    return o;
}

B3Out TcDressedPS(StaticVSOut i, bool front : SV_IsFrontFace)
{
    return B3PersonLit((uint)(gMatExtra2.w + 0.5), i.uv, i.detailInfo.xy, i.localPos, normalize(front ? i.normal : -i.normal), i.worldPos, 1.0, gMatExtra2.x > 0.5 ? 2u : 1u);
}
)HLSL";

} // namespace turncoat::render::shaders
