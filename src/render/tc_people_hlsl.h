#pragma once
// How TC paints people: its shaders characterroot (cloth and gear), characterroot_lod (the same from a distance),
// characterroot_skin, characterroot_1p (the player's gloves), characterroot_alphatest (cords), characterroot_alphablend (goggles),
// characterroot_eye_simple and characterroot_eye, written once for both renderers. What differs from piece to piece and from
// uniform to uniform comes from the game's files, see core/tc_people_paint.h. Goes after the look and kTcPaintHLSL.

#include "../core/tc_people_paint.h"

#include <algorithm>
#include <cstdint>

namespace turncoat::render {

// B3Wear in the shader, one for every uniform of a paint
struct WearGpu {
    std::array<float, PeoplePaint::NumberCount> n{};
    uint32_t pattern = 0u, mask = 0u;                                   // DX12: textures, DX11: slices of two arrays
    uint32_t kind = 0u;
    uint32_t flags = 0u;                                                // see below
    std::array<uint32_t, PeoplePaint::PictureCount> pictures{};         // DX12
    float pattern_scale = 1.0f;                                         // DX11: less where a small pattern fills its slice several times

    static constexpr uint32_t kPattern = 7u, kMask = 8u, kThere = 16u;
};
static_assert(sizeof(WearGpu) == 96u);

inline WearGpu PackWear(const PeoplePaint& p, size_t uniform) {
    const PeoplePaint::Uniform& u = p.uniforms[uniform];
    WearGpu g;
    g.n = u.n;
    g.kind = p.kind;
    g.flags = p.numbers | (u.pattern_numbers ? 1u << WearGpu::kPattern : 0u) | (u.mask_numbers ? 1u << WearGpu::kMask : 0u);
    for (size_t i = 0u; i < p.pictures.size(); ++i) if (p.pictures[i] >= 0) g.flags |= 1u << (WearGpu::kThere + i);
    if (u.pattern >= 0) g.flags |= 1u << (WearGpu::kThere + WearGpu::kPattern);
    if (u.mask >= 0) g.flags |= 1u << (WearGpu::kThere + WearGpu::kMask);
    return g;
}

// How much of what is behind goggles they hide
inline float GlassCover(const PeoplePaint& p) { return std::clamp(1.0f + p.uniforms[1].n[PeoplePaint::Tiles], 0.0f, 1.0f); }

inline constexpr const char* kTcPeopleHLSL = R"HLSL(
struct B3Wear
{
    float4 a;       // PeoplePaint::Number: tiles of the pattern, of the threads, dirt from .. to
    float4 b;       // colour of the dirt, shine
    float4 c;       // smooth, rim, heat, bright
    uint pattern;
    uint mask;
    uint kind;      // PeoplePaint::Kind
    uint flags;     // bits 0-6: this picture holds numbers, 7 the pattern does, 8 the mask; from 16 on in the same order: there is one
    uint4 pictures;
    uint3 threads;
    float pattern_scale;
};

struct B3PersonSurf
{
    float3 N;
    float3 albedo;
    float metallic; // carries TC's reflectance, see B3F0
    float rough;
    float warm;     // for infrared sights
    float cover;    // cords: cut out below 0.4; goggles: how much they hide of what is behind
};

// What a paint does not have counts as white
float3 B3WearColor(float4 c, uint flags, uint bit)
{
    if (((flags >> (16u + bit)) & 1u) == 0u) return float3(1.0, 1.0, 1.0);
    return ((flags >> bit) & 1u) != 0u ? c.rgb : B3FromSrgb(c);
}

// Where the pattern of a uniform is looked up
float2 B3PatternUv(B3Wear w, uint kind, float2 uv, float2 uv1) { return (kind == 1u ? uv1 * w.a.x : kind == 2u ? uv * w.a.x : uv) * w.pattern_scale; }

// kind = w.kind from where it is the same for the whole draw; corner = colour of the corners
B3PersonSurf B3PaintPerson(B3Wear w, uint kind, float4 pattern_in, float4 mask_in, Texture2D<float4> color, Texture2D<float4> bumps,
                           Texture2D<float4> specular, Texture2D<float4> shade, Texture2D<float4> threads, Texture2D<float4> threads2,
                           Texture2D<float4> threads3, SamplerState samp, float2 uv, float2 uv1, float3 corner, float3 n, float3 pos, float3 V)
{
    float4 raw = color.Sample(samp, uv);
    float3 diffuse = B3WearColor(raw, w.flags, 0u);
    float3 spec = B3WearColor(specular.Sample(samp, uv), w.flags, 2u);
    float3 ao = B3WearColor(shade.Sample(samp, uv), w.flags, 3u);
    float3 pattern = B3WearColor(pattern_in, w.flags, 7u);
    float4 mask = float4(B3WearColor(mask_in, w.flags, 8u), (w.flags & (1u << 24)) != 0u ? mask_in.a : 1.0);
    float2 tilt = B3Tilt(bumps.Sample(samp, uv));

    B3PersonSurf s;
    s.N = B3Bumps((w.flags & (1u << 17)) != 0u ? tilt : float2(0.0, 0.0), uv, n, pos);
    s.albedo = diffuse;
    s.warm = 1.0;
    s.cover = 1.0;
    float NV = dot(s.N, V);
    float edge = saturate(1.001 - NV), edge5 = edge * edge * edge * edge * edge;
    float rim = min(pow(max(1.0 - NV, 0.0), 3.0), 1.0);
    float reflectance = 0.0, smoothness = w.c.x;
    // What the mask leaves open shows the pattern; both darken or brighten the cloth around a middle grey
    float3 dye = lerp(mask.rgb, pattern, mask.a);

    if (kind == 1u)
    {
        // Threads and seams, where the colour of the corners asks for them
        float3 weave = B3WearColor(threads.Sample(samp, uv1 * w.a.y), w.flags, 4u);
        float seam = B3WearColor(threads.Sample(samp, uv1), w.flags, 4u).r;
        float grime = threads.Sample(samp, uv * 5.0).a;
        float d = 1.0 + (weave.b - 1.0) * corner.b;
        d = lerp(d, d * seam, corner.g);
        d = lerp(d, d * weave.g, corner.r);
        float dirt = saturate(w.a.w * spec.b + w.a.z);
        float3 cloth = diffuse + (1.0 - 0.5 * spec.g) * (2.0 * dye * diffuse - diffuse);
        s.albedo = lerp(cloth * (0.5 + d), grime * w.b.rgb, dirt) * ao;
        reflectance = spec.r * d * 0.75 * w.b.w * ((1.0 - dirt) * spec.r + edge5 * w.c.y);
        smoothness = spec.r * w.c.x;
        s.warm = 2.0 * w.c.z * mask.a + 0.0775;
    }
    else if (kind == 2u)
    {
        float3 d = diffuse * w.c.w;
        s.albedo = (d + (2.0 * dye * d - d) * (1.0 - (spec.g + spec.b) * w.a.y)) * ao;
        reflectance = spec.r * w.b.w * 0.25;
        smoothness = spec.r;
        s.warm = mask.a * w.c.z * 0.75 + 0.3;
    }
    else if (kind == 3u)
    {
        float look = B3WearColor(threads.Sample(samp, uv), w.flags, 4u).r;
        smoothness = lerp(w.a.y, w.a.z, rim) + (1.0 - pattern.r) * 0.1;
        s.albedo = lerp(diffuse * ao, diffuse * ao * pattern, w.a.x) * w.c.w;
        reflectance = (lerp(spec.r * w.b.x, look * spec.r * w.b.y, rim) * w.b.w + (1.0 - pattern.r) * 0.02) * ao.r;
    }
    else if (kind == 4u)
    {
        float d = 1.0 + (B3WearColor(threads3.Sample(samp, uv * w.b.z), w.flags, 6u).r - 1.0) * corner.b;
        d = lerp(d, d * B3WearColor(threads2.Sample(samp, uv * w.b.y), w.flags, 5u).r, corner.g);
        d = lerp(d, d * B3WearColor(threads.Sample(samp, uv * w.b.x), w.flags, 4u).r, corner.r);
        reflectance = d * spec.r * w.b.w + spec.r * edge5 * ao.g;
        smoothness = ao.r * w.c.x;
        s.warm = 0.5775;
    }
    else if (kind == 5u)
    {
        reflectance = spec.r * w.b.w;
        s.warm = 0.0;
        s.cover = raw.a;
    }
    else if (kind == 6u)
    {
        float scratch = B3WearColor(specular.Sample(samp, uv * w.a.y), w.flags, 2u).r;
        s.albedo = float3(0.0, 0.0, 0.0);
        reflectance = (scratch * w.c.y + 0.5) * (0.01 + rim) * w.b.w;
        s.warm = 0.0;
        s.cover = saturate(1.0 + w.a.x);
    }
    else if (kind == 7u)
    {
        float3 white = diffuse * w.a.xyz;
        s.albedo = lerp(white, white * w.b.xyz, spec.r);
        reflectance = w.b.w * clamp(spec.r, 0.25, 1.0);
    }
    else
    {
        s.albedo = diffuse * w.c.w * lerp(w.a.xyz, w.b.xyz, raw.a);
        reflectance = w.b.w * (1.0 - raw.a);
    }
    s.albedo = saturate(s.albedo);
    s.metallic = B3Dull + saturate(reflectance);
    s.rough = B3RoughOf(smoothness);
    s.warm = saturate(s.warm);
    return s;
}
)HLSL";

} // namespace turncoat::render
