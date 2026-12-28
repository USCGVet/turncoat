#pragma once
#include "../core/types.h"

#include <cmath>

// The flash at the muzzle of a gun, written once for both renderers. No two look alike: every shot has a number (FlashShapeOf in
// core/types.h), and the number says how large it is, how torn the edge of its ball of burning gas, and how many tongues of flame
// shoot out of it, which way and how far. A third of them are nothing but spikes, a third nothing but a ball, the others have both.
// Those of pistols (numbers above 256) are mostly balls. Machine guns (above 512) have a ball with large flames all around it, and
// those, like the one that rifles throw along their barrel, are pictures of their own: GunFlame.

namespace turncoat::render {

inline constexpr const char* kMuzzleFlashHLSL = R"HLSL(
// 0 .. 1, always the same for the same shot and k
float FlashDie(float shot, float k)
{
    float3 p = frac(float3(shot * 0.6180340 + k * 0.1031, k * 0.7548777 + shot * 0.0973, (shot + k) * 0.5698403 + 0.31));
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float FlashSpeck(float2 i)
{
    float3 p = frac(float3(i.x, i.y, i.x) * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

// Only near 0: far out its cells no longer meet, because the whole numbers get too large for FlashSpeck
float FlashNoise(float2 x)
{
    float2 i = floor(x);
    float2 f = x - i;
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(FlashSpeck(i), FlashSpeck(i + float2(1.0, 0.0)), f.x),
                lerp(FlashSpeck(i + float2(0.0, 1.0)), FlashSpeck(i + float2(1.0, 1.0)), f.x), f.y);
}

// Another piece of the noise for every shot
float2 FlashDrift(float shot) { return 40.0 + 60.0 * float2(FlashDie(shot, 50.0), FlashDie(shot, 51.0)); }

// White in the middle, yellow to orange further out. Some are brighter than others and light up more around them (FlashGlowOf)
float3 FlashColour(float3 srgb, float emissive, float hot, float shot)
{
    float3 flame = pow(max(srgb, 0.0), 2.2) * (clamp(emissive, 0.8, 2.6) * 1.9);
    return lerp(flame, float3(4.2, 3.3, 1.6), hot * 0.78) * (0.80 + 0.40 * frac(shot * 0.6180340));
}

// A third, half, two thirds or all of the largest one. FlashSizeOf in core/types.h counts the same way
float FlashSize(float shot)
{
    float n = fmod(floor(shot + 0.5), 8.0);
    if (shot > 512.5) return n < 3.5 ? 0.85 : 1.0;
    if (shot > 256.5) return n < 2.5 ? 0.55 : n < 5.5 ? 0.75 : 1.0;
    return n < 0.5 ? 0.38 : n < 2.5 ? 0.50 : n < 4.5 ? 0.67 : n < 5.5 ? 0.85 : 1.0;
}

// d = place in the picture, -1 .. 1, y up. x = how much fire there is, y = how hot it is
float2 MuzzleFlash(float2 d, float shot)
{
    float big = FlashSize(shot) * lerp(0.92, 1.0, FlashDie(shot, 1.0));
    float sort = fmod(floor(shot + 0.5), 9.0);
    bool pistol = shot > 256.5 && shot < 512.5, heavy = shot > 512.5;
    float star = sort < 2.5 && !pistol && !heavy ? 1.0 : 0.0;                                    // nothing but spikes
    float puff = (sort < 5.5 && pistol) || (sort > 2.5 && sort < 5.5 && !heavy) ? 1.0 : 0.0;     // nothing but a ball
    d /= big;
    float away = FlashDie(shot, 2.0) * 6.2831853;
    d -= float2(cos(away), sin(away)) * 0.05;
    float kind = lerp(FlashDie(shot, 3.0) * (heavy ? 0.30 : pistol ? 0.38 : 0.8), lerp(0.40, 1.0, FlashDie(shot, 3.0)), star) * (1.0 - puff); // 0 = one spike, 1 = seven
    float spiky = smoothstep(0.15, 0.62, kind);
    float r = length(d);
    float a = atan2(d.y, d.x + ((abs(d.x) < 1e-5) ? 1e-5 : 0.0));

    // The ball: never quite round, its edge torn
    float wob = 0.50 * sin(a * 2.0 + FlashDie(shot, 4.0) * 6.2831853)
              + 0.32 * sin(a * 3.0 + FlashDie(shot, 5.0) * 6.2831853)
              + 0.22 * sin(a * 5.0 + FlashDie(shot, 6.0) * 6.2831853);
    float2 drift = FlashDrift(shot);
    float lick = FlashNoise(d / max(r, 1e-4) * 3.6 + d * 1.6 + drift); // runs outward, as flames do
    float fine = FlashNoise(d * 9.0 + drift.yx);
    float torn = lick * 0.72 + fine * 0.28 - 0.5;
    float ball = lerp(0.50, 0.29, spiky) * lerp(0.84, 1.12, FlashDie(shot, 7.0)) * (1.0 + lerp(0.20, 0.10, puff) * wob + lerp(0.95, lerp(0.30, 0.80, FlashDie(shot, 12.5)), puff) * torn);
    float gas = (1.0 - smoothstep(0.38, 1.0, r / max(ball, 0.05))) * (1.0 - star);

    // The tongues: long and short ones, fat and thin ones, a little bent, and not evenly round the muzzle
    float many = floor(lerp(1.0, 7.99, saturate(kind * 0.95 + 0.12 * (FlashDie(shot, 8.0) - 0.5))));
    float turn = FlashDie(shot, 9.0) * 6.2831853;
    many *= 1.0 - puff;
    float left = 1.0;
    [unroll]
    for (int i = 0; i < 7; ++i)
    {
        float n = float(i);
        float k = 10.0 + n * 5.0;
        float at = turn + 6.2831853 * (n + 0.95 * (FlashDie(shot, k) - 0.5)) / max(many, 1.0);
        float reach = lerp(lerp(0.62, 0.42, spiky), 0.98, pow(FlashDie(shot, k + 1.0) + 1e-4, 1.25));
        float fat = lerp(0.085, 0.260, pow(FlashDie(shot, k + 2.0) + 1e-4, 1.5)) * lerp(1.0, 0.86, spiky);
        float2 way = float2(cos(at), sin(at));
        float along = dot(d, way);
        float t = saturate(along / reach);
        float side = d.y * way.x - d.x * way.y + (FlashDie(shot, k + 3.0) - 0.5) * 0.42 * along * along;
        float wide = fat * (1.0 - t) * (0.70 + 1.3 * t) * (1.0 + 0.9 * torn);
        float tongue = smoothstep(0.0, 0.85, 1.0 - abs(side) / max(wide, 1e-4)) * (1.0 - t * t * 0.70);
        tongue *= (n < many && along > 0.0 && t < 1.0) ? lerp(0.62, 1.0, FlashDie(shot, k + 4.0)) : 0.0;
        left *= 1.0 - tongue;
    }

    float fire = 1.0 - left * (1.0 - gas);
    float hot = exp(-r * r * lerp(10.0, 17.0, spiky)) * lerp(0.80, 1.0, FlashDie(shot, 11.5)) + fire * fire * 0.16;
    fire = saturate(fire * (0.90 + 0.4 * torn)) * (1.0 - smoothstep(0.86, 1.0, r * big));
    float glow = exp(-r * r * lerp(20.0, 90.0, star)) * 0.95 * (1.0 - smoothstep(0.30, 0.62, r)); // ends softly
    return saturate(float2(max(fire, glow), hot));
}

// How far p is outside of the hull of two circles above each other: one at 0 with the radius a, one at h with the radius b
float FlashHull(float2 p, float a, float b, float h)
{
    p.x = abs(p.x);
    if (h <= abs(a - b) + 1e-4) return a > b ? length(p) - a : length(p - float2(0.0, h)) - b; // one lies within the other
    float s = (a - b) / h, c = sqrt(1.0 - s * s), k = dot(p, float2(-s, c));
    if (k < 0.0) return length(p) - a;
    if (k > c * h) return length(p - float2(0.0, h)) - b;
    return dot(p, float2(c, s)) - a;
}

// A flame that shoots out of a muzzle. p = place in it in its own widths, x across, y from the opening to its tip at `reach`: the
// more somebody looks along it the shorter that is. heat: 0 = a thin flame, 1 = a blast. x = how much fire there is, y = how hot it is
float2 GunFlame(float2 p, float reach, float shot, float heat, float age)
{
    shot = round(shot); // on its way through the corners it is no whole number any more, and FlashDie would throw another die for every pixel
    float thick = lerp(0.40, 0.50, FlashDie(shot, 72.0)), next = thick * lerp(0.55, 0.90, FlashDie(shot, 73.0));
    float along = 1.0 - smoothstep(0.7, 2.4, reach); // 1 = seen along it, as they see their own. It has to surround the opening then, or it seems to hang beside the gun
    float y1 = reach * lerp(0.20, 0.36, FlashDie(shot, 70.0)) * (1.0 - along), y2 = reach * lerp(0.52, 0.72, FlashDie(shot, 71.0)) * (1.0 - 0.3 * along);
    float way = saturate(p.y / max(reach, 0.25));
    p.x -= (FlashDie(shot, 75.0) - 0.5) * 0.30 * way * way; // a little bent
    float d = FlashHull(p, lerp(lerp(0.13, 0.22, heat), thick, along), thick, y1);
    d = min(d, FlashHull(p - float2(0.0, y1), thick, next, y2 - y1));
    d = min(d, FlashHull(p - float2(0.0, y2), next, lerp(0.05, 0.14, FlashDie(shot, 74.0)), reach - y2));
    float2 drift = FlashDrift(shot);
    float torn = FlashNoise(p * float2(2.4, 1.5) + drift) * 0.62 + FlashNoise(p * float2(6.0, 3.6) + drift.yx) * 0.38 - 0.5;
    d += torn * lerp(0.16, 0.46, way);
    float fire = 1.0 - smoothstep(-0.17, 0.05, d);
    float hot = 1.0 - smoothstep(-lerp(0.36, 0.24, heat), -0.03, d);
    hot *= 1.0 - 0.75 * smoothstep(0.45, 1.0, way) * (1.0 - 0.5 * heat);
    fire *= lerp(smoothstep(age * 0.9 - 0.45, age * 0.9 + 0.05, way + 0.02), 1.0, along); // by and by it leaves the muzzle
    return saturate(float2(fire, hot));
}

float3 FlameColour(float hot, float shot, float heat)
{
    return FlashColour(float3(1.0, 0.74, 0.36), 2.6, hot, round(shot)) * lerp(0.85, 1.7, heat);
}

// Where it is drawn: a strip from the muzzle to its tip that turns towards the eye, with room for round ends. at = place in it (GunFlame)
float3 FlameCorner(float3 from, float3 way, float wide, float2 corner, float3 eye, float3 right, out float2 at, out float reach)
{
    float far_out = max(length(way), 1e-4);
    float3 a = way / far_out, e = normalize(eye - (from + way * 0.5)), s = cross(a, e);
    float sn = length(s);
    float3 side = sn > 1e-3 ? s / sn : right, up = cross(e, side);
    float room = wide * (0.5 * abs(dot(a, e)) + 0.3);
    reach = far_out * sn / wide;
    at = float2(corner.x * 0.8, corner.y > 0.0 ? reach + room / wide : -room / wide);
    return from + side * (corner.x * 0.8 * wide) + (corner.y > 0.0 ? way + up * room : -up * room);
}
)HLSL";

// FlameCorner for a renderer that places the corners itself
inline Vec3 FlameCorner(const ParticleInstance& p, const Vec2& corner, const Vec3& eye, const Vec3& right, Vec2& at, float& reach) {
    const Vec3 way{ p.color.x, p.color.y, p.color.z };
    const float far_out = std::max(length(way), 1.0e-4f);
    const Vec3 a = way / far_out, e = normalize(eye - (p.pos + way * 0.5f)), s = cross(a, e);
    const float sn = length(s);
    const Vec3 side = sn > 1.0e-3f ? s / sn : right, up = cross(e, side);
    const float room = p.size * (0.5f * std::abs(dot(a, e)) + 0.3f);
    reach = far_out * sn / p.size;
    at = { corner.x * 0.8f, corner.y > 0.0f ? reach + room / p.size : -room / p.size };
    return p.pos + side * (corner.x * 0.8f * p.size) + (corner.y > 0.0f ? way + up * room : up * -room);
}

} // namespace turncoat::render
