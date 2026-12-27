#pragma once
// How TC paints guns: its shaders weaponpresetshadowfp (a pattern over the bare gun), weaponpresetshadownocamofp,
// weaponpresetfp (small parts), weaponpreset3p and weaponpresetnocamo3p (from a distance), bullets_base and those of tape and
// cloth, written once for both renderers. What differs from gun to gun comes from its files, see core/tc_held_model.h.
// Goes after the text of the look.

#include "../core/tc_held_model.h"

#include <cstdint>

namespace turncoat::render {

// B3Paint in the shader; the numbers of the textures are only for DX12
struct GunPaintGpu {
    Vec3 dark;
    float wear;
    Vec3 camo_dark;
    float wear_power;
    Vec2 camo_tiles, scratch_tiles;
    float smooth_worn, smooth, smooth_masked, shine;
    Vec2 normal_tiles;
    uint32_t kind, scoped;
    uint32_t diffuse = 0u, specular = 0u, camo = 0u, scratches = 0u;
    uint32_t normal = 0u;
    float grey = 0.0f;
    uint32_t unused[2] = {};
};
static_assert(sizeof(GunPaintGpu) == 112u);

inline GunPaintGpu PackGunPaint(const GunPaint& p) {
    GunPaintGpu g{ p.dark, p.wear, p.camo_dark, p.wear_power, p.camo_tiles, p.scratch_tiles, p.smooth_worn, p.smooth, p.smooth_masked, p.shine,
                   p.normal >= 0 ? p.normal_tiles : Vec2{}, p.kind, p.scoped ? 1u : 0u };
    g.grey = p.grey;
    return g;
}

// What the paints of guns and people share, goes before either
inline constexpr const char* kTcPaintHLSL = R"HLSL(
float3 B3FromSrgb(float4 c) { return c.rgb * (c.rgb * (c.rgb * 0.305306011 + 0.682171111) + 0.012522878); }

// Normal of a surface with bumps; T and B come from how the texture lies on it
float3 B3Bumps(float2 tilt, float2 uv, float3 n, float3 pos)
{
    float3 dp1 = ddx(pos), dp2 = ddy(pos);
    float2 duv1 = ddx(uv), duv2 = ddy(uv);
    float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float len = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-24)) * (dot(dp1, dp2perp) < 0.0 ? -1.0 : 1.0);
    return normalize(n * sqrt(max(1.0 - dot(tilt, tilt), 1e-4)) + (T * tilt.x - B * tilt.y) * len);
}
float2 B3Tilt(float4 bump) { return float2(bump.r * bump.a, bump.g) * 2.0 - 1.0; }

// The highlight of TC has the exponent 2^(10 s + 1)
float B3RoughOf(float smoothness) { return sqrt(sqrt(2.0 / (exp2(saturate(smoothness) * 10.0 + 1.0) + 2.0))); }
)HLSL";

inline constexpr const char* kTcGunHLSL = R"HLSL(
struct B3Paint
{
    float3 dark;
    float wear;
    float3 camo_dark;
    float wear_power;
    float4 tiles;       // of the pattern, of the scratches
    float4 gloss;       // smoothness where worn, painted, masked; w = reflectance per brightness of cloth
    float2 bump_tiles;  // 0 = no bumps
    uint kind;          // GunPaint::Kind
    uint scoped;
    uint diffuse, specular, camo, scratches;
    uint normal;
    float grey;
    uint2 unused;
};

struct B3GunSurf
{
    float3 N;
    float3 albedo;
    float metallic; // carries TC's reflectance, see B3F0
    float rough;
};

B3GunSurf B3PaintGun(B3Paint p, Texture2D<float4> diffuse, Texture2D<float4> specular, Texture2D<float4> camo, Texture2D<float4> scratches,
                     Texture2D<float4> bumps, SamplerState samp, float2 uv, float3 n, float3 pos, float3 V)
{
    float3 color = B3FromSrgb(diffuse.Sample(samp, uv));
    float3 spec = B3FromSrgb(specular.Sample(samp, uv)); // r shade, g reflectance, b shade below a sight, or where small parts are smooth
    float3 pattern = B3FromSrgb(camo.Sample(samp, uv * p.tiles.xy)) * p.camo_dark;
    float3 scratch = B3FromSrgb(scratches.Sample(samp, uv * p.tiles.zw));
    float2 tilt = B3Tilt(bumps.Sample(samp, uv * p.bump_tiles));

    B3GunSurf s;
    s.N = B3Bumps(p.bump_tiles.x > 0.0 ? tilt : float2(0.0, 0.0), uv, n, pos);

    // Along the edges, where the reflectance is painted high, the pattern is worn off
    float worn = min(pow(max(spec.g * p.wear, 1e-6), p.wear_power), 1.0);
    float shade = p.scoped != 0u ? spec.b : spec.r;
    float flat_angle = 1.001 - dot(s.N, V);
    float grow = 4.5 * saturate(flat_angle * flat_angle * flat_angle) + 0.5;
    float reflectance = spec.g * grow, gloss = 0.5;
    s.albedo = color * p.dark;
    if (p.kind == 1u)
    {
        // Which channel of the scratches runs through a piece is told by where it lies in the texture
        float part = uv.y < 0.0 ? 0.0 : uv.y > 1.0 ? scratch.b : uv.x < 0.0 ? scratch.g : scratch.r;
        float mask = part * (1.0 - worn);
        gloss = uv.x >= 1.0 ? p.gloss.z : lerp(p.gloss.x, p.gloss.y, mask);
        s.albedo = lerp(s.albedo, pattern, mask) * shade;
    }
    else if (p.kind == 2u)
    {
        gloss = uv.x >= 1.0 ? p.gloss.z : p.gloss.y;
        s.albedo *= shade;
    }
    else if (p.kind == 3u) gloss = lerp(p.gloss.y, p.gloss.z, spec.b);
    else if (p.kind == 4u)
    {
        s.albedo = lerp(s.albedo, pattern, uv.y < 0.0 ? 0.0 : 0.6 * (1.0 - worn)) * spec.r;
        reflectance = spec.g;
    }
    else if (p.kind == 5u) reflectance = spec.g;
    else if (p.kind == 6u)
    {
        s.albedo = lerp(color, dot(color, float3(0.299, 0.587, 0.114)), p.grey) * p.dark;
        gloss = (0.55 - 0.25 * spec.b) * p.gloss.y;
        reflectance = saturate(reflectance * 100.0);
    }
    else
    {
        gloss = p.gloss.y;
        reflectance = color.r * p.gloss.w;
    }
    s.metallic = B3Dull + (p.kind == 6u ? -saturate(reflectance) : saturate(reflectance));
    s.rough = B3RoughOf(gloss);
    return s;
}
)HLSL";

} // namespace turncoat::render
