#pragma once
// Shaders of the picture chain (tc_post.cpp), after tc_look_hlsl.h in the same source

namespace turncoat::render::tchlsl {

inline constexpr const char* kTcPostHLSL = R"HLSL(
#ifdef B3_DX12
// p0..p3, f0.xy = inputs, f0.zw = outputs, f1 and f2 = parameters
#define P_IN(n, index) Texture2D<float4> pIn##n = ResourceDescriptorHeap[index];
#define P_IN0 P_IN(0, gPush.p0)
#define P_IN1 P_IN(1, gPush.p1)
#define P_IN2 P_IN(2, gPush.p2)
#define P_IN3 P_IN(3, gPush.p3)
#define P_IN4 P_IN(4, asuint(gPush.f0.x))
#define P_IN5 P_IN(5, asuint(gPush.f0.y))
#define P_OUT0 RWTexture2D<float4> pOut0 = ResourceDescriptorHeap[asuint(gPush.f0.z)];
#define P_K0 gPush.f1
#define P_K1 gPush.f2
#define P_PICTURE pOut0
#else
cbuffer PostCB : register(b6) { float4 pK0; float4 pK1; };
Texture2D<float4> pIn0 : register(t0);
Texture2D<float4> pIn1 : register(t1);
Texture2D<float4> pIn2 : register(t2);
Texture2D<float4> pIn3 : register(t3);
Texture2D<float4> pIn4 : register(t4);
Texture2D<float4> pIn5 : register(t5);
RWTexture2D<float4> pOut0 : register(u0);
RWTexture2D<unorm float4> pPicture : register(u0); // the finished picture has eight bits per channel
#define P_IN0
#define P_IN1
#define P_IN2
#define P_IN3
#define P_IN4
#define P_IN5
#define P_OUT0
#define P_K0 pK0
#define P_K1 pK1
#define P_PICTURE pPicture
#endif

float3 B3Clean(float3 c) { return min(max(c, 0.0), 20000.0); }

// Half size, 13 taps; the first step weighs out single bright pixels so that they do not flicker in the bloom
[numthreads(8, 8, 1)]
void B3BloomDownCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_OUT0
    float2 uv = (float2(id.xy) + 0.5) * P_K1.xy;
    float2 t = P_K0.xy;
    float3 a = pIn0.SampleLevel(B3_CLAMP, uv + t * float2(-1.0, -1.0), 0).rgb;
    float3 b = pIn0.SampleLevel(B3_CLAMP, uv + t * float2(1.0, -1.0), 0).rgb;
    float3 c = pIn0.SampleLevel(B3_CLAMP, uv + t * float2(-1.0, 1.0), 0).rgb;
    float3 d = pIn0.SampleLevel(B3_CLAMP, uv + t * float2(1.0, 1.0), 0).rgb;
    float3 e = pIn0.SampleLevel(B3_CLAMP, uv, 0).rgb;
    float3 r;
    if (P_K0.z > 0.5)
    {
        a = B3Clean(a); b = B3Clean(b); c = B3Clean(c); d = B3Clean(d); e = B3Clean(e);
        float k = gB3.on.z;
        float4 w = 1.0 / (1.0 + k * float4(B3Luma(a), B3Luma(b), B3Luma(c), B3Luma(d)));
        float we = 1.0 / (1.0 + k * B3Luma(e));
        r = (a * w.x + b * w.y + c * w.z + d * w.w + e * we) / (w.x + w.y + w.z + w.w + we);
    }
    else
    {
        float3 f = pIn0.SampleLevel(B3_CLAMP, uv + t * float2(-2.0, 0.0), 0).rgb + pIn0.SampleLevel(B3_CLAMP, uv + t * float2(2.0, 0.0), 0).rgb
                 + pIn0.SampleLevel(B3_CLAMP, uv + t * float2(0.0, -2.0), 0).rgb + pIn0.SampleLevel(B3_CLAMP, uv + t * float2(0.0, 2.0), 0).rgb;
        r = (a + b + c + d) * 0.16 + e * 0.16 + f * 0.05;
    }
    pOut0[id.xy] = float4(r, 1.0);
}

[numthreads(8, 8, 1)]
void B3BloomUpCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_IN1
    P_OUT0
    float2 uv = (float2(id.xy) + 0.5) * P_K1.xy;
    float2 t = P_K0.xy;
    float3 s = pIn1.SampleLevel(B3_CLAMP, uv, 0).rgb * 4.0;
    s += (pIn1.SampleLevel(B3_CLAMP, uv + t * float2(1.0, 0.0), 0).rgb + pIn1.SampleLevel(B3_CLAMP, uv + t * float2(-1.0, 0.0), 0).rgb
        + pIn1.SampleLevel(B3_CLAMP, uv + t * float2(0.0, 1.0), 0).rgb + pIn1.SampleLevel(B3_CLAMP, uv + t * float2(0.0, -1.0), 0).rgb) * 2.0;
    s += pIn1.SampleLevel(B3_CLAMP, uv + t, 0).rgb + pIn1.SampleLevel(B3_CLAMP, uv - t, 0).rgb
       + pIn1.SampleLevel(B3_CLAMP, uv + t * float2(1.0, -1.0), 0).rgb + pIn1.SampleLevel(B3_CLAMP, uv + t * float2(-1.0, 1.0), 0).rgb;
    float3 own = pIn0.Load(int3(id.xy, 0)).rgb;
    pOut0[id.xy] = float4(lerp(own, s / 16.0, 0.62), 1.0);
}

// Where a point of the screen is on the glass of an infrared sight: its edge is a circle of radius 1
float2 B3OnGlass(float2 uv)
{
    float2 p = float2((uv.x * 2.0 - 1.0) * gB3.screen.x * gB3.screen.w, 1.0 - uv.y * 2.0);
    return p / max(gB3.glass_on.w, 1e-3) - float2(gB3.glass_right.w, gB3.glass_up.w);
}

// Mean brightness of the picture for the exposure, taken over logarithms as in TC: a few lamps do not darken a whole hall,
// floors and vaults between them stay readable. The limits of the environments are made for this kind of mean.
// P_K0.x = share of the picture around its middle that counts. The glass of an infrared sight has a mean of its own (y)
[numthreads(8, 8, 1)]
void B3MeanCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_OUT0
    if (id.x != 0u || id.y != 0u) return;
    bool glass = gB3.glass_ahead.w > 0.5;
    float sum = 0.0, count = 0.0;
    [loop]
    for (int y = 0; y < 27; ++y)
    {
        [loop]
        for (int x = 0; x < 48; ++x)
        {
            float2 uv = 0.5 + ((float2(x, y) + 0.5) / float2(48.0, 27.0) - 0.5) * P_K0.x;
            if (glass && dot(B3OnGlass(uv), B3OnGlass(uv)) < 1.0) continue;
            float l = B3Luma(pIn0.SampleLevel(B3_CLAMP, uv, 0).rgb);
            sum += log(max(l, 0.0) + 1e-5);
            count += 1.0;
        }
    }
    float seen = 0.0;
    if (glass)
    {
        // People shine in there and must not make the rest dark: green tells what is not warm
        float n = 0.0;
        [loop]
        for (uint k = 0u; k < 24u * 24u; ++k)
        {
            float2 q = (float2(k % 24u, k / 24u) + 0.5) / 12.0 - 1.0;
            if (dot(q, q) > 0.9) continue;
            float2 p = (q + float2(gB3.glass_right.w, gB3.glass_up.w)) * gB3.glass_on.w;
            float3 c = pIn0.SampleLevel(B3_CLAMP, float2(p.x * gB3.screen.y * gB3.screen.z, -p.y) * 0.5 + 0.5, 0).rgb;
            if (c.r > c.g * 1.6 && c.b > c.g * 1.6) continue;
            seen += log(max(B3Luma(c), 0.0) + 1e-6);
            n += 1.0;
        }
        seen = n > 0.5 ? exp(seen / n) : 0.0;
    }
    pOut0[uint2(0, 0)] = float4(exp(sum / max(count, 1.0)), seen, 0.0, 1.0);
}

// Filmic curve after Hable, with the gamma of the screen
float3 B3FilmCurve(float3 x) { return (x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.5) + 0.06) - 0.066667; }
float3 B3Film(float3 x)
{
    return pow(saturate(B3FilmCurve(max(x, 0.0) * 2.4) / B3FilmCurve(11.2).x), 1.0 / 2.2);
}

float3 B3Grade(float3 c)
{
    c = saturate((c - 0.5) * gB3.contrast.rgb + 0.5) * gB3.brightness.rgb;
    c = saturate(lerp(B3Luma(c).xxx, c, gB3.saturation.rgb));
    if (gB3.contrast.w > 0.004)
    {
        B3_SRV(Texture3D<float4>, b3ColorCubeA, 16)
        B3_SRV(Texture3D<float4>, b3ColorCubeB, 17)
        float3 at = c * (31.0 / 32.0) + 0.5 / 32.0;
        c = lerp(c, lerp(b3ColorCubeA.SampleLevel(B3_CLAMP, at, 0).rgb, b3ColorCubeB.SampleLevel(B3_CLAMP, at, 0).rgb, gB3.brightness.w), gB3.contrast.w);
    }
    return c;
}

// What the glass of an infrared sight shows of the light c that falls into it: all in the greens of its colour cube, with
// what is warm in orange. In front of it stands the mark of the sight, the only pure red there is.
float3 B3GlassPicture(float3 c, float3 bloom, float2 uv, float2 at)
{
    float mark = saturate(1.25 - max(c.g, c.b) * 6.0 / max(c.r, 1e-3)) * saturate(c.r * 1.2 - 0.3);
    bloom.r = min(bloom.r, max(bloom.g, bloom.b)); // the mark does not shine into the picture
    float3 o = B3Film((lerp(c, float3(0.0, 0.0, 0.0), mark) + bloom * gB3.glass_tone.rgb) * gB3.glass_on.x);
    o = saturate((o - 0.5) * gB3.glass_contrast.rgb + 0.5) * gB3.glass_brightness.rgb;
    o = saturate(lerp(B3Luma(o).xxx, o, gB3.glass_saturation.rgb));
    B3_SRV(Texture3D<float4>, b3ColorCubeGlass, 22)
    o = lerp(o, b3ColorCubeGlass.SampleLevel(B3_CLAMP, o * (31.0 / 32.0) + 0.5 / 32.0, 0).rgb, gB3.glass_contrast.w);
    float2 v = (uv - 0.5) * gB3.glass_vignette.xy;
    o *= lerp(float3(1.0, 1.0, 1.0), gB3.glass_vignette_color.rgb, gB3.glass_vignette.w * saturate(pow(dot(v, v), max(gB3.glass_vignette.z, 0.1))));
    if (gB3.glass_grain.x + gB3.glass_grain.y + gB3.glass_grain.z > 0.001)
    {
        B3_SRV(Texture2D<float4>, b3Noise, 20)
        o += (b3Noise.SampleLevel(B3_WRAP, uv * gB3.glass_grain_at.xy + gB3.glass_grain_at.zw, 0).r - gB3.glass_grain.w) * 2.0 * gB3.glass_grain.rgb;
    }
    // Darker towards the edge like every eyepiece, and dark altogether until it is switched on
    o = saturate(o) * lerp(1.0, 0.35, smoothstep(0.72, 1.0, length(at))) * gB3.glass_on.y;
    return lerp(o, float3(1.0, 0.93, 0.60), mark);
}

// The held weapon stands in a depth buffer of its own in DX11 and in the front of the common one in DX12
#ifdef B3_DX12
bool B3Gun(float d) { return d < 0.04; }
#else
bool B3Gun(float d) { return d < 1.0; }
#endif

// How strongly fire from the enemy blurs this point: only the edges, the middle stays clear
float B3UnderFire(float2 uv)
{
    float2 d = (uv - 0.5) * 2.0;
    return gB3.edges.x * smoothstep(0.12, 1.25, length(d));
}
)HLSL" R"HLSL(
static const float2 B3Disc[12] =
{
    float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696, 0.457), float2(-0.203, 0.621),
    float2(0.962, -0.195), float2(0.473, -0.480), float2(0.519, 0.767), float2(0.185, -0.893),
    float2(0.507, 0.064), float2(0.896, 0.412), float2(-0.322, -0.933), float2(-0.792, -0.598)
};

// Blur of a moving view and of fire from the enemy, in one go
[numthreads(8, 8, 1)]
void B3BlurCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_IN1
    P_IN2
    P_OUT0
    int2 dim = int2(gB3.screen.xy);
    if ((int)id.x >= dim.x || (int)id.y >= dim.y) return;
    int2 p = int2(id.xy);
    float2 uv = (float2(id.xy) + 0.5) * gB3.screen.zw;
    float3 own = B3Clean(pIn0.Load(int3(p, 0)).rgb);

    float2 move = float2(0.0, 0.0);
    bool gun = B3Gun(pIn2.Load(int3(p, 0)).r);
    if (!gun && gB3.edges.z > 0.0)
    {
        float2 at = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
        float z = pIn1.Load(int3(p, 0)).r;
        float3 was = at.x * gB3.reproject[0].xyz + at.y * gB3.reproject[1].xyz + z * gB3.reproject[2].xyz + gB3.reproject[3].xyz;
        if (was.z > 0.01)
        {
            move = (at - was.xy / was.z) * float2(0.5, -0.5) * gB3.screen.xy * gB3.edges.z; // pixels
            float len = length(move), most = gB3.screen.y * 0.035;
            if (len > most) move *= most / len;
        }
    }
    float wide = B3UnderFire(uv) * gB3.edges.y * gB3.screen.y * 0.0125;
    float moved = length(move);
    float3 c = own;
    if (moved > 0.75 || wide > 0.4)
    {
        // The seams between the samples are broken up by a pattern that differs from pixel to pixel
        float turn = frac(52.9829189 * frac(dot(float2(id.xy), float2(0.06711056, 0.00583715))));
        float3 sum = own;
        float n = 1.0;
        [loop]
        for (int i = 0; i < 12; ++i)
        {
            float2 at = B3Disc[i] * wide + move * (((float)i + turn) / 12.0 - 0.5);
            float2 q = clamp(float2(id.xy) + 0.5 + at, float2(0.5, 0.5), gB3.screen.xy - 0.5);
            // The gun does not move with the view, so it must not smear into it
            float w = !gun && B3Gun(pIn2.Load(int3(int2(q), 0)).r) ? saturate(wide * 0.25) : 1.0;
            sum += B3Clean(pIn0.SampleLevel(B3_CLAMP, q * gB3.screen.zw, 0).rgb) * w;
            n += w;
        }
        c = sum / n;
    }
    pOut0[id.xy] = float4(c, 1.0);
}

// How much of each light of a lens flare is covered, one pixel per light
[numthreads(8, 8, 1)]
void B3FlareSeenCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_IN1
    P_OUT0
    if (id.y != 0u || id.x >= (uint)gB3.flare_count.x) return;
    float4 l = gB3.flare_lights[id.x];
    float ahead = 1.0 / max(l.w - 0.12, 0.05);
    float covered = 0.0;
    [loop]
    for (int y = 0; y < 8; ++y)
    {
        [loop]
        for (int x = 0; x < 8; ++x)
        {
            float2 d = (float2(x, y) + 0.5) / 4.0 - 1.0;
            float2 at = l.xy + d * max(l.z, gB3.screen.w) * float2(1.0 / gB3.vignette_color.w, 1.0);
            float hidden = 1.0;
            if (at.x > 0.0 && at.x < 1.0 && at.y > 0.0 && at.y < 1.0)
            {
                int3 q = int3(int2(at * gB3.screen.xy), 0);
                float z = pIn0.Load(q).r;
                hidden = z * gB3.reproject[2].w + gB3.reproject[3].w > ahead || B3Gun(pIn1.Load(q).r) ? 1.0 : 0.0;
            }
            covered += hidden;
        }
    }
    pOut0[uint2(id.x, 0)] = float4(covered / 64.0, 0.0, 0.0, 1.0);
}

float2 B3Turned(float2 d, float a)
{
    float s, c;
    sincos(a, s, c);
    return float2(d.x * c - d.y * s, d.x * s + d.y * c);
}

[numthreads(8, 8, 1)]
void B3FlaresCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_OUT0
    B3_SRV(Texture2DArray<float4>, b3FlarePictures, 21)
    float2 uv = (float2(id.xy) + 0.5) * P_K1.xy;
    float3 sum = float3(0.0, 0.0, 0.0);
    uint count = min((uint)gB3.flare_count.y, 40u);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        B3Flare f = gB3.flares[i];
        float2 d = (uv - f.at) * float2(gB3.vignette_color.w, 1.0);
        float covered = pIn0.Load(int3((int)f.light, 0, 0)).r;
        float4 sc = f.size_covered;
        float size = max(((sc.x * covered + sc.y) * covered + sc.z) * covered + sc.w, 0.0);
        float alpha = f.alpha * B3Curve(f.alpha_covered, covered);
        // A flash thinner than a pixel is a pixel wide and that much fainter, or it would come and go with every step
        float2 half_size = max(f.half_size * size, 1e-5), wide = max(half_size, 0.6 * P_K1.yy);
        alpha *= half_size.x * half_size.y / (wide.x * wide.y);
        d /= wide;
        if (alpha < 1e-3 || dot(d, d) > 2.0) continue;
        float2 a = B3Turned(d, f.turn_a);
        float3 c = float3(0.0, 0.0, 0.0);
        if (max(abs(a.x), abs(a.y)) < 1.0)
        {
            float4 t = b3FlarePictures.SampleLevel(B3_CLAMP, float3(a * 0.5 + 0.5, f.picture), 0);
            if (wide.y < 8.0 * P_K1.y)
            {
                // So small that a pixel covers much of the picture
                float2 q = min(0.25 * P_K1.yy / wide, 0.25);
                t = 0.0;
                [unroll]
                for (int k = 0; k < 4; ++k) t += 0.25 * b3FlarePictures.SampleLevel(B3_CLAMP, float3((a + q * float2((k & 1) * 2 - 1, (k & 2) - 1)) * 0.5 + 0.5, f.picture), 0);
            }
            t.rgb *= t.rgb * t.a;
            if (f.limit > 0.0) t.rgb = min(t.rgb, f.limit);
            c = t.rgb * f.tint_a;
        }
        if (f.tint_b.r + f.tint_b.g + f.tint_b.b > 0.0)
        {
            float2 b = B3Turned(d, f.turn_b);
            if (max(abs(b.x), abs(b.y)) < 1.0)
            {
                float4 t = b3FlarePictures.SampleLevel(B3_CLAMP, float3(b * 0.5 + 0.5, f.picture), 0);
                c += t.rgb * t.rgb * t.a * f.tint_b;
            }
        }
        if (f.dirt_share > 0.0)
        {
            float3 dirt = b3FlarePictures.SampleLevel(B3_CLAMP, float3(uv, f.dirt), 0).rgb;
            c *= lerp(float3(1.0, 1.0, 1.0), dirt * dirt, f.dirt_share);
        }
        c.gb *= lerp(1.0, alpha, f.redder);
        sum += c * alpha;
    }
    pOut0[id.xy] = float4(sum, 1.0);
}

// Blood on the lens: four sorts of drops, more of them the worse a side was hit
float3 B3Blood(float3 o, float2 uv)
{
    B3_SRV(Texture2D<float4>, b3Blood, 18)
    B3_SRV(Texture2D<float4>, b3BloodRim, 19)
    float4 from = float4(uv.y, 1.0 - uv.x, 1.0 - uv.y, uv.x) / max(0.5 * gB3.blood_frame.x, 1e-3); // 0 at the edge, 1 where the frame ends
    float4 near = saturate(1.0 - (from - min(min(from.x, from.y), min(from.z, from.w))) * 3.0);     // which side a point belongs to
    float4 dense = lerp(gB3.blood_frame.yyyy, gB3.blood_frame.zzzz, saturate(from)) * near;
    float harm = saturate(max(max(gB3.blood.x * dense.x, gB3.blood.y * dense.y), max(gB3.blood.z * dense.z, gB3.blood.w * dense.w)));
    if (harm < 0.002) return o;
    float4 drops = b3Blood.SampleLevel(B3_CLAMP, uv, 0);
    float rim = b3BloodRim.SampleLevel(B3_CLAMP, uv, 0).r;
    float cover = saturate(dot(drops, float4(1.0, 1.0, 1.0, 1.0)) * harm * 1.7);
    float3 red = float3(0.075, 0.0015, 0.001) * (0.55 + rim);
    float3 lin = pow(max(o, 0.0), 2.2);
    return pow(max(lerp(lin, red, cover * 0.94), 0.0), 1.0 / 2.2);
}

[numthreads(8, 8, 1)]
void B3FinalCS(uint3 id : SV_DispatchThreadID)
{
    P_IN0
    P_IN1
    P_IN2
    P_OUT0
    int2 dim = int2(gB3.screen.xy);
    if ((int)id.x >= dim.x || (int)id.y >= dim.y) return;
    float2 uv = (float2(id.xy) + 0.5) * gB3.screen.zw;
    int2 p = int2(id.xy);

    // Slightly sharpened against the softness of the temporal filter
    float3 c = B3Clean(pIn0.Load(int3(p, 0)).rgb);
    float3 n = B3Clean(pIn0.Load(int3(clamp(p + int2(0, -1), int2(0, 0), dim - 1), 0)).rgb) + B3Clean(pIn0.Load(int3(clamp(p + int2(0, 1), int2(0, 0), dim - 1), 0)).rgb)
             + B3Clean(pIn0.Load(int3(clamp(p + int2(-1, 0), int2(0, 0), dim - 1), 0)).rgb) + B3Clean(pIn0.Load(int3(clamp(p + int2(1, 0), int2(0, 0), dim - 1), 0)).rgb);
    float3 mean4 = n * 0.25;
    float k = gB3.on.z;
    float contrast = abs(B3Luma(c) - B3Luma(mean4)) * k;
    c = max(c + (c - mean4) * 0.35 * saturate(1.0 - contrast * 1.5), 0.0);

    float3 bloom = pIn1.SampleLevel(B3_CLAMP, uv, 0).rgb;
    float3 light = c;
    c = (c + bloom * gB3.tone.yzw) * k;
    if (P_K0.x > 0.5) c += pIn2.SampleLevel(B3_CLAMP, uv, 0).rgb;
    float3 o = B3Film(c);
    // Under fire the edges lose their colour and light along with their sharpness
    float fire = B3UnderFire(uv);
    o = lerp(o, B3Luma(o).xxx, fire * 0.45) * (1.0 - fire * 0.35);
    o = B3Grade(o);

    float2 v = (uv - 0.5) * gB3.vignette.xy;
    float dark = gB3.vignette.w * saturate(pow(dot(v, v), max(gB3.vignette.z, 0.1)));
    o *= lerp(float3(1.0, 1.0, 1.0), gB3.vignette_color.rgb, dark);
    if (gB3.grain.x + gB3.grain.y + gB3.grain.z > 0.001)
    {
        B3_SRV(Texture2D<float4>, b3Noise, 20)
        o += (b3Noise.SampleLevel(B3_WRAP, uv * gB3.grain_at.xy + gB3.grain_at.zw, 0).r - gB3.grain.w) * 2.0 * gB3.grain.rgb;
    }
    if (gB3.glass_ahead.w > 0.5)
    {
        float2 at = B3OnGlass(uv);
        float inside = saturate((1.0 - length(at)) * gB3.glass_on.w * 0.5 * gB3.screen.y + 0.5);
        if (inside > 0.0) o = lerp(o, B3GlassPicture(light, bloom, uv, at), inside);
    }
    if (gB3.blood_frame.w > 0.5) o = B3Blood(saturate(o), uv);
    if (gB3.saturation.w > 0.0) o = pow(saturate(o), gB3.saturation.w);
    P_PICTURE[id.xy] = float4(saturate(o) * (1.0 - gB3.edges.w), 1.0);
}
)HLSL";

} // namespace turncoat::render::tchlsl
