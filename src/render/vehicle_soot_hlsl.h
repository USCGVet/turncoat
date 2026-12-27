#pragma once
// Shader text shared by both renderers: soot on damaged vehicles. A vehicle in use gets sooty patches, one that has burnt
// out is charred all over with a little of its paint left. Nothing glows: fire and smoke are particles of their own.

namespace turncoat::render {

inline constexpr const char* kVehicleSootHLSL = R"HLSL(
float SootHash(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}
float SootNoise(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float4 a = float4(SootHash(i), SootHash(i + float3(1, 0, 0)), SootHash(i + float3(0, 1, 0)), SootHash(i + float3(1, 1, 0)));
    float4 b = float4(SootHash(i + float3(0, 0, 1)), SootHash(i + float3(1, 0, 1)), SootHash(i + float3(0, 1, 1)), SootHash(i + float3(1, 1, 1)));
    float4 c = lerp(a, b, f.z);
    float2 d = lerp(c.xy, c.zw, f.y);
    return lerp(d.x, d.y, f.x);
}
// How burnt a place of the hull is, 0..1. `at` in the vehicle's own space (metres), damage 0 whole .. 1 burnt out.
float VehicleSoot(float3 at, float damage)
{
    float broad = SootNoise(at * 0.95 + float3(3.1, 1.7, 5.3));
    float streak = SootNoise(at * float3(2.4, 0.65, 2.2) + float3(7.4, 2.1, 11.2));
    float fine = SootNoise(at * 6.8 + float3(13.7, 9.2, 4.8));
    float pattern = broad * 0.42 + streak * 0.40 + fine * 0.18;
    float drive = damage > 0.995 ? 1.0 : 0.52 * smoothstep(0.25, 1.0, damage);
    return smoothstep(0.90 - drive * 0.86, 1.05 - drive * 0.68, pattern) * lerp(0.72, 0.96, drive);
}
// Colour of the burnt paint: soot, here and there grey ash or a breath of rust
float3 VehicleSootColor(float3 at)
{
    float ash = SootNoise(at * 3.1 + float3(5.2, 8.8, 1.4));
    float rust = SootNoise(at * 1.7 + float3(11.3, 2.6, 7.9));
    float3 c = lerp(float3(0.011, 0.010, 0.010), float3(0.040, 0.039, 0.038), smoothstep(0.45, 0.95, ash));
    return lerp(c, float3(0.040, 0.025, 0.018), smoothstep(0.62, 0.95, rust) * 0.6);
}
)HLSL";

} // namespace turncoat::render
