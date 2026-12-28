#pragma once
// Compute passes for TC levels on DX12: they take the place of the shadow, reflection and lighting passes of
// dx12_hlsl_sm66.h while a level with its own look is shown. Order in the source: look, common, this.

#include "../tc_look_hlsl.h"
#include "../tc_flash_hlsl.h"
#include "../tc_post.h"
#include "../tc_post_hlsl.h"
#include "../vehicle_soot_hlsl.h"
#include "dx12_hlsl_sm66.h"

#include <string>

namespace turncoat::render::dx12::shaders {

// Goes before every shader of the renderer: all of them may ask B3On()
inline std::string CommonWithLook() {
    return std::string("#define B3_DX12 1\n") + render::tchlsl::kTcLookHLSL + "\n" + render::kVehicleSootHLSL + render::kMuzzleFlashHLSL + kDx12CommonHLSL + "\n";
}

// Guns and what else is carried on TC maps; goes after kDx12GeometryHLSL and kTcGunHLSL. p3 = table of the paints, f0.x = which
inline constexpr const char* kDx12TcGunHLSL = R"HLSL(
GBufferOut TcGunPS(MeshPSIn inp, bool isFrontFace : SV_IsFrontFace)
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    StructuredBuffer<B3Paint> paints = ResourceDescriptorHeap[gPush.p3];
    B3Paint p = paints[asuint(gPush.f0.x)];
    bool held = objs[inp.obj_idx].mat_params.w < 5.5; // by the player
    Texture2D<float4> diffuse = ResourceDescriptorHeap[p.diffuse];
    Texture2D<float4> specular = ResourceDescriptorHeap[p.specular];
    Texture2D<float4> camo = ResourceDescriptorHeap[p.camo];
    Texture2D<float4> scratches = ResourceDescriptorHeap[p.scratches];
    Texture2D<float4> bumps = ResourceDescriptorHeap[p.normal];
    float alpha = diffuse.Sample(SampAniso16xWrap(), inp.uv0).a;
    float3 geomN = normalize(isFrontFace ? inp.wnrm : -inp.wnrm);
    B3GunSurf g = B3PaintGun(p, diffuse, specular, camo, scratches, bumps, SampAniso16xWrap(), inp.uv0, geomN, inp.wpos,
                             normalize(gFrame.gCamPosTime.xyz - inp.wpos));
    if (gPush.f0.z > 0.01 && alpha < gPush.f0.z) discard;
    GBufferOut o;
    o.albedo_metallic  = float4(saturate(g.albedo * gPush.f1.rgb), g.metallic);
    o.normal_roughness = float4(g.N * 0.5 + 0.5, g.rough);
    float warm = held ? 0.0 : objs[inp.obj_idx].color_tint.a; // gear on the ground, seen through an infrared sight: as a person is
    o.emissive_flags   = float4(0.0, 0.0, 0.0, held ? 0.95 : (warm > 0.0 ? 0.56 + 0.08 * warm : 0.20));
    o.velocity_geomN   = float4(held ? float2(0.0, 0.0) : ComputeMotionVel(inp.cur_unjit, inp.prev_unjit), OctEncode(geomN));
    return o;
}
)HLSL";

// People on TC maps; goes after kDx12GeometryHLSL, kTcPaintHLSL and kTcPeopleHLSL. p3 = row of the paint's first uniform,
// f0.x = its kind, f0.y = table of the rows, f0.z = uniform where the instances have none of their own
inline constexpr const char* kDx12TcPeopleHLSL = R"HLSL(
B3PersonSurf B3Dressed(uint uniform_id, float2 uv, float2 uv1, float3 corner, float3 n, float3 pos)
{
    StructuredBuffer<B3Wear> rows = ResourceDescriptorHeap[asuint(gPush.f0.y)];
    B3Wear same = rows[gPush.p3], w = rows[gPush.p3 + min(uniform_id, 18u)];
    uint kind = asuint(gPush.f0.x);
    Texture2D<float4> color = ResourceDescriptorHeap[same.pictures.x];
    Texture2D<float4> bumps = ResourceDescriptorHeap[same.pictures.y];
    Texture2D<float4> specular = ResourceDescriptorHeap[same.pictures.z];
    Texture2D<float4> shade = ResourceDescriptorHeap[same.pictures.w];
    Texture2D<float4> threads = ResourceDescriptorHeap[same.threads.x];
    Texture2D<float4> threads2 = ResourceDescriptorHeap[same.threads.y];
    Texture2D<float4> threads3 = ResourceDescriptorHeap[same.threads.z];
    Texture2D<float4> pattern = ResourceDescriptorHeap[NonUniformResourceIndex(w.pattern)];
    Texture2D<float4> mask = ResourceDescriptorHeap[NonUniformResourceIndex(w.mask)];
    float4 dye = pattern.Sample(SampAniso16xWrap(), B3PatternUv(w, kind, uv, uv1)), open = mask.Sample(SampAniso16xWrap(), uv);
    B3PersonSurf s = B3PaintPerson(w, kind, dye, open, color, bumps, specular, shade, threads, threads2, threads3, SampAniso16xWrap(),
                                   uv, uv1, corner, n, pos, normalize(gFrame.gCamPosTime.xyz - pos));
    if (kind == 5u && s.cover < 0.4) discard;
    return s;
}

GBufferOut B3PersonOut(B3PersonSurf s, float3 geomN, float tag, float2 vel)
{
    GBufferOut o;
    // Goggles take their share of the light behind them away while they are blended in, and mirror in proportion to it
    o.albedo_metallic  = float4(s.albedo, asuint(gPush.f0.x) == 6u ? lerp(B3Dull, s.metallic, s.cover) : s.metallic);
    o.normal_roughness = float4(s.N * 0.5 + 0.5, s.rough);
    o.emissive_flags   = float4(0.0, 0.0, 0.0, tag);
    o.velocity_geomN   = float4(vel, OctEncode(geomN));
    return o;
}

GBufferOut TcPersonPS(SoldierPSIn inp, bool front : SV_IsFrontFace)
{
    float3 geomN = normalize(front ? inp.wnrm : -inp.wnrm);
    B3PersonSurf s = B3Dressed(inp.camoSrv, inp.uv, inp.uv1, inp.corner, geomN, inp.wpos);
    return B3PersonOut(s, geomN, 0.56 + 0.08 * s.warm * inp.yaw_pad.y, ComputeMotionVel(inp.cur_unjit, inp.prev_unjit));
}

#ifdef WEARS
GBufferOut TcDressedPS(MeshPSIn inp, bool front : SV_IsFrontFace)
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    bool own = objs[inp.obj_idx].mat_params.w >= 3.5 && objs[inp.obj_idx].mat_params.w < 5.5; // held into the picture by the player
    float3 geomN = normalize(front ? inp.wnrm : -inp.wnrm);
    B3PersonSurf s = B3Dressed(asuint(gPush.f0.z), inp.uv0, inp.uv1_meta.xy, inp.corner, geomN, inp.wpos);
    return B3PersonOut(s, geomN, own ? 0.95 : 0.56 + 0.08 * s.warm, own ? float2(0.0, 0.0) : ComputeMotionVel(inp.cur_unjit, inp.prev_unjit));
}
#endif
)HLSL";

inline constexpr const char* kDx12TcHLSL = R"HLSL(
struct B3Pixel
{
    float3 wpos;
    float3 N;
    float3 geomN;
    float rough;
    float tag;
    bool held;    // first person weapon: its depth is squeezed, so it counts as right at the camera
};

B3Pixel B3ReadPixel(uint2 id, float depth)
{
    Texture2D<float4> nrmTex = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> emsTex = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
    B3Pixel p;
    float4 n = nrmTex.Load(int3(id, 0));
    p.N = normalize(n.xyz * 2.0 - 1.0);
    p.rough = clamp(n.a, 0.04, 1.0);
    p.geomN = OctDecode(velTex.Load(int3(id, 0)).ba);
    p.tag = emsTex.Load(int3(id, 0)).w;
    p.held = p.tag > 0.90;
    float2 uv = (float2(id) + 0.5) * gFrame.gScreenSize.zw;
    float3 far_pos = ReconstructWorldPos(uv, p.held ? 1.0 : depth);
    p.wpos = p.held ? gFrame.gCamPosTime.xyz + normalize(far_pos - gFrame.gCamPosTime.xyz) * 0.45 : far_pos;
    return p;
}

// Leaves and fences are full of holes: is the texture solid where a ray meets triangle `prim` of `geometry`?
bool B3Solid(uint geometry, uint prim, float2 bary)
{
    B3_SRV(StructuredBuffer<uint2>, table, 30)
    uint count, stride;
    table.GetDimensions(count, stride);
    if (geometry >= count) return true;
    uint2 e = table[geometry];
    if (e.y == 0xFFFFFFFFu) return true;
    B3_SRV(StructuredBuffer<uint3>, corners, 31)
    uint3 t = corners[e.x + prim];
    float2 a = f16tof32(uint2(t.x & 0xFFFFu, t.x >> 16));
    float2 b = f16tof32(uint2(t.y & 0xFFFFu, t.y >> 16));
    float2 c = f16tof32(uint2(t.z & 0xFFFFu, t.z >> 16));
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(e.y)];
    return tex.SampleLevel(B3_WRAP, a + (b - a) * bary.x + (c - a) * bary.y, 1.0).a > 0.35;
}

bool B3Blocked(float3 origin, float3 dir, float from, float to, uint mask)
{
    RayDesc r;
    r.Origin = origin;
    r.Direction = dir;
    r.TMin = from;
    r.TMax = to;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, mask, r);
    while (q.Proceed())
    {
        if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            B3Solid(q.CandidateInstanceID() + q.CandidateGeometryIndex(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics()))
            q.CommitNonOpaqueTriangleHit();
    }
    return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// rgb = ambient occlusion of the near surroundings, a = sun; goes through the same filter as the passes of other maps
float4 B3ShadowsAo(uint2 tid)
{
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999) return float4(1.0, 1.0, 1.0, 1.0);
    B3Pixel p = B3ReadPixel(tid.xy, depth);
    bool leaf = p.tag >= 0.45 && p.tag < 0.55;
    // People stand in the scene as rigid parts that do not follow their cloth exactly (mask 16): on themselves those count from a hand's breadth on
    bool person = p.tag >= 0.55 && p.tag < 0.65;
    uint seen = person ? 0xEFu : 0xFFu;
    float dist = length(p.wpos - gFrame.gCamPosTime.xyz);
    float bias = max(0.02, dist * (0.00045 + dist * 0.000002)); // places read from the depth buffer are half a metre off at 600 m
    float3 sunDir = gB3.sun_dir.xyz;
    float ign0 = InterleavedGradientNoise(float2(tid.xy), gFrame.gThermalParams.w);
    float ign1 = InterleavedGradientNoise(float2(tid.xy) + float2(37.0, 17.0), gFrame.gThermalParams.w + 1.0);
    bool rays = gFrame.gSkyTop.w > 0.5;

    float sun = 0.0;
    if (gB3.sun_color.w > 0.5 && (leaf || dot(p.geomN, sunDir) > 0.005))
    {
        if (rays)
        {
            float3 sT, sB;
            BuildOrthonormalBasis(sunDir, sT, sB);
            float r = sqrt(ign0) * 0.009;
            float phi = ign1 * kTwoPi;
            float3 dir = normalize(sunDir + (sT * cos(phi) + sB * sin(phi)) * r);
            // The ray starts right at the surface: a start further along it lies above the ceiling for the upper edge of a wall
            float3 at = p.wpos + p.geomN * (bias + 0.02) + sunDir * (leaf ? B3LeafDepth : 0.0);
            bool shut = B3Blocked(at, dir, leaf ? 0.03 : 0.001, 900.0, seen);
            if (person && !shut) shut = B3Blocked(at, dir, 0.08, 40.0, 0x10u);
            sun = shut ? 0.0 : 1.0;
        }
        else sun = saturate(B3Field(p.wpos, sunDir).a * 5.0);
    }

    float ao = 1.0;
    if (rays && !p.held && gB3.ao.w < 0.5)
    {
        float reach = gB3.ao.x * 1.35;
        float3 nT, nB;
        BuildOrthonormalBasis(p.N, nT, nB);
        float shut = 0.0;
        [unroll]
        for (int i = 0; i < 2; ++i)
        {
            float u1 = frac(ign0 + 0.5 * float(i) + 0.21);
            float az = frac(ign1 + 0.37 * float(i) + 0.63) * kTwoPi;
            float sinT = sqrt(max(0.0, 1.0 - u1));
            float3 dir = normalize(nT * (cos(az) * sinT) + nB * (sin(az) * sinT) + p.N * sqrt(u1));
            float up = dot(dir, p.geomN);
            if (up < 0.05) dir = normalize(dir + p.geomN * (0.12 - up));
            RayDesc a;
            a.Origin = p.wpos + p.geomN * bias;
            a.Direction = dir;
            a.TMin = 0.02;
            a.TMax = reach;
            RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
            q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, seen, a);
            while (q.Proceed()) {}
            if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
            {
                float t = q.CommittedRayT() / reach;
                shut += (1.0 - t * t) * 0.5;
            }
        }
        ao = pow(saturate(1.0 - shut * 0.85), 1.0 + 0.5 * saturate(gB3.ao.y));
    }
    return float4(ao, ao, ao, sun);
}

[numthreads(8, 8, 1)]
void B3ShadowsAoCS(uint3 tid : SV_DispatchThreadID)
{
    RWTexture2D<float4> outRt = ResourceDescriptorHeap[gFrame.gBindlessB.y];
    if (all(tid.xy < uint2(gFrame.gScreenSize.xy))) outRt[tid.xy] = B3ShadowsAo(tid.xy);
}

// One run for two neighbours, which share their rays when they lie on one surface
[numthreads(8, 8, 1)]
void B3ShadowsAoPairsCS(uint3 tid : SV_DispatchThreadID)
{
    RWTexture2D<float4> outRt = ResourceDescriptorHeap[gFrame.gBindlessB.y];
    uint2 dim = uint2(gFrame.gScreenSize.xy), at = uint2(tid.x * 2u, tid.y), last = uint2(min(at.x + 1u, dim.x - 1u), at.y);
    if (any(at >= dim)) return;
    [loop]
    for (uint k = 0u; k < 2u; ++k)
    {
        float4 lit = B3ShadowsAo(at);
        outRt[at] = lit;
        if (at.x == last.x) break;
        if (OnOneSurface(at, last)) { outRt[last] = lit; break; }
        at = last;
    }
}

// Three rays a picture are few, so what the last pictures saw counts as well: but only where they saw this very spot, or everybody who runs by
// leaves a ghost behind. r = how open the spot is, a = how much of the sun it sees, b = how deep in the picture it lies, g = pictures added up,
// and behind its point the sun of the last two or three pictures alone
[numthreads(8, 8, 1)]
void B3DenoiseCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> emsTex = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
    Texture2D<float4> raw = ResourceDescriptorHeap[gFrame.gBindlessB.x];
    Texture2D<float4> past = ResourceDescriptorHeap[gFrame.gBindlessC.x];
    RWTexture2D<float4> outRt = ResourceDescriptorHeap[gFrame.gBindlessB.w];
    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999)
    {
        outRt[tid.xy] = float4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    B3Pixel p = B3ReadPixel(tid.xy, depth);
    float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;
    float deep = mul(float4(p.wpos, 1.0), gFrame.gViewProj).w;

    float2 before = float2(1.0, 1.0);
    float count = 0.0, quick = 1.0;
    float2 was = uv + velTex.Load(int3(tid.xy, 0)).rg;
    float4 then = mul(float4(p.wpos, 1.0), gFrame.gPrevViewProjUnjittered);
    if (gFrame.gCloudStyle.w < 0.5 && all(was > 0.0) && all(was < 1.0) && (p.held || then.w > 0.05))
    {
        float expected = p.held ? deep : then.w;
        float2 stood = float2(then.x, -then.y) / max(then.w, 0.05) * 0.5 + 0.5;
        bool moves = !p.held && length((was - stood) * gFrame.gScreenSize.xy) > 1.0;
        // how much deeper the neighbours on the same surface lie
        float3 view = normalize(p.wpos - gFrame.gCamPosTime.xyz);
        float slope = deep * gFrame.gScreenSize.w * 2.0 / max(abs(dot(view, p.geomN)), 0.03);
        float off = (moves ? 0.35 : 0.03) + expected * 0.004 + slope;
        float2 at = was * gFrame.gScreenSize.xy - 0.5;
        float2 f = frac(at);
        float2 mid = (floor(at) + 1.0) * gFrame.gScreenSize.zw;
        float4 w = float4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));
        w *= float4(abs(past.GatherBlue(SampPointClamp(), mid) - expected) < off);
        float found = dot(w, float4(1.0, 1.0, 1.0, 1.0));
        if (found > 0.1)
        {
            before = float2(dot(w, past.GatherRed(SampPointClamp(), mid)), dot(w, past.GatherAlpha(SampPointClamp(), mid))) / found;
            float4 green = past.GatherGreen(SampPointClamp(), mid);
            count = dot(w, floor(green)) / found;
            quick = saturate(dot(w, frac(green)) / (found * 0.96));
        }
    }

    // Neighbours on the same surface; a spot that has only just come into view asks more of them
    int reach = count < 3.0 ? 2 : 1;
    float2 sum = float2(0.0, 0.0), least = float2(1.0, 1.0), most = float2(0.0, 0.0);
    float weights = 0.0;
    [loop]
    for (int dy = -reach; dy <= reach; ++dy)
    {
        [loop]
        for (int dx = -reach; dx <= reach; ++dx)
        {
            int2 sp = clamp(int2(tid.xy) + int2(dx, dy), int2(0, 0), int2(dim) - int2(1, 1));
            float2 seen = raw.Load(int3(sp, 0)).ra;
            float w = exp(-0.5 * float(dx * dx + dy * dy));
            if (dx != 0 || dy != 0)
            {
                bool held = emsTex.Load(int3(sp, 0)).w > 0.90;
                float3 there = ReconstructWorldPos((float2(sp) + 0.5) * gFrame.gScreenSize.zw, depthTex.Load(int3(sp, 0)));
                float beside = p.held ? 0.0 : abs(dot(there - p.wpos, p.geomN));
                float turned = saturate(dot(p.geomN, OctDecode(velTex.Load(int3(sp, 0)).ba)));
                w *= held == p.held ? exp(-beside / (0.01 + deep * 0.002)) * pow(turned, 8.0) : 0.0;
            }
            sum += seen * w;
            weights += w;
            if (w > 0.05 && abs(dx) < 2 && abs(dy) < 2)
            {
                least = min(least, seen);
                most = max(most, seen);
            }
        }
    }
    float2 now = sum / max(weights, 1e-4);

    // The rays of this picture bound the past: no shadow lags behind the man who throws it. A single picture cannot say that of the soft edge of
    // a shadow: a bound taken from it would let one spot jump and the next one wait, which tears the edge of every shadow that moves
    before.x = clamp(before.x, max(now.x * 0.55 - 0.12, least.x - 0.08), min(now.x * 1.45 + 0.12, most.x + 0.08));
    quick = count < 1.0 ? now.y : lerp(quick, now.y, 0.5);
    float unsure = 0.04 + 0.36 * sqrt(quick * (1.0 - quick));
    before.y = clamp(before.y, quick - unsure, quick + unsure);
    count = min(count + 1.0, 8.0);
    now = lerp(before, now, 1.0 / count);
    outRt[tid.xy] = float4(now.x, floor(count + 0.5) + quick * 0.96, deep, now.y);
}

// Mirror images on smooth surfaces: a = how much of the real surroundings was seen
[numthreads(8, 8, 1)]
void B3ReflectionsCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    RWTexture2D<float4> outRef = ResourceDescriptorHeap[gFrame.gBindlessC.z];
    outRef[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999 || gFrame.gSkyTop.w < 0.5) return;
    B3Pixel p = B3ReadPixel(tid.xy, depth);
    float share = 1.0 - smoothstep(0.20, 0.42, p.rough);
    float dist = length(p.wpos - gFrame.gCamPosTime.xyz);
    share *= 1.0 - smoothstep(60.0, 90.0, dist);
    if (p.held || share <= 0.01) return;

    float3 V = normalize(gFrame.gCamPosTime.xyz - p.wpos);
    float3 R = reflect(-V, p.N);
    float ign0 = InterleavedGradientNoise(float2(tid.xy), gFrame.gThermalParams.w);
    float ign1 = InterleavedGradientNoise(float2(tid.xy) + float2(29.0, 41.0), gFrame.gThermalParams.w + 1.0);
    float3 rT, rB;
    BuildOrthonormalBasis(R, rT, rB);
    float3 dir = normalize(R + (rT * (ign0 - 0.5) + rB * (ign1 - 0.5)) * (p.rough * p.rough * 0.30));
    if (dot(dir, p.geomN) < 0.02) dir = normalize(dir + p.geomN * 0.08);

    RayDesc ray;
    ray.Origin = p.wpos + p.geomN * max(0.02, dist * 0.00045);
    ray.Direction = dir;
    ray.TMin = 0.03;
    ray.TMax = 160.0;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, ray);
    while (q.Proceed()) {}
    float3 c;
    if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        float3 at = ray.Origin + dir * q.CommittedRayT();
        float sun = 0.0;
        if (gB3.sun_color.w > 0.5 && B3Field(at, -dir).a > 0.01) sun = B3Blocked(at - dir * 0.05, gB3.sun_dir.xyz, 0.03, 300.0, 0xFFu) ? 0.0 : 1.0;
        c = DecodeHitBounceAlbedo(q.CommittedInstanceID(), q.CommittedGeometryIndex(), at) * B3VolumeLight(at - dir * 0.1, -dir, sun)
          + DecodeHitEmissive(q.CommittedInstanceID(), q.CommittedGeometryIndex());
        c = B3FogSeen(c, at, false);
    }
    else c = B3Sky(dir, 0.0);
    // Below the ground the reflection cubes of TC hold no more than a few times the light around them. Without a limit
    // every tile of a vault that happens to face a lamp would glitter. Wet floors may show more of the lamps
    float4 here = B3Field(p.wpos, p.N);
    float most = lerp(12.0, 30.0, saturate(p.N.y * 2.0 - 0.6)) * max(B3Luma(B3Ambient(here, p.N, p.wpos)), 0.002);
    c *= lerp(1.0 / (1.0 + B3Luma(c) / most), 1.0, smoothstep(0.02, 0.1, here.a));
    outRef[tid.xy] = float4(min(c, 60.0), share);
}
)HLSL" R"HLSL(
[numthreads(8, 8, 1)]
void B3DeferredCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;
    Texture2D<float4> albTex = ResourceDescriptorHeap[gFrame.gBindlessA.x];
    Texture2D<float4> emsTex = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> rtTex = ResourceDescriptorHeap[gFrame.gBindlessB.z];
    Texture2D<float4> reflTex = ResourceDescriptorHeap[gFrame.gBindlessC.y];
    RWTexture2D<float4> outHdr = ResourceDescriptorHeap[gFrame.gBindlessD.x];

    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999)
    {
        float3 far_pos = ReconstructWorldPos((float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw, 1.0);
        outHdr[tid.xy] = float4(B3SkySeen(normalize(far_pos - gFrame.gCamPosTime.xyz)), 1.0);
        return;
    }
    B3Pixel p = B3ReadPixel(tid.xy, depth);
    float4 alb = albTex.Load(int3(tid.xy, 0));
    float3 ems = emsTex.Load(int3(tid.xy, 0)).rgb;
    float4 rt = rtTex.Load(int3(tid.xy, 0));

    B3Surface s;
    s.pos = p.wpos;
    s.N = p.N;
    s.V = normalize(gFrame.gCamPosTime.xyz - p.wpos);
    s.albedo = alb.rgb;
    s.metallic = alb.a;
    s.rough = p.rough;
    s.ao = saturate(rt.r);
    s.sun = saturate(rt.a) * B3CloudShadow(p.wpos);
    s.kind = p.held ? 2u : (p.tag >= 0.55 && p.tag < 0.65) ? 1u : (p.tag >= 0.45 && p.tag < 0.55) ? 3u : 0u;
    if (s.kind == 1u) s.metallic = min(s.metallic, 0.15);
    s.warm = saturate((p.tag - 0.56) / 0.08); // see SoldierPS
    // Level geometry brings its baked light along as a negative glow
    bool has_baked = ems.r < 0.0;
    s.baked = has_baked ? float4(0.0, 0.0, 0.0, 0.0) : B3Field(p.wpos, p.N);

    float3 hdr = B3Light(s);
    hdr += has_baked ? -ems * lerp(s.ao, 1.0, saturate(B3Luma(-ems) * 2.0)) : ems * B3EmitScale();

    float3 mirror = B3Mirror(p.wpos, p.N, reflect(-s.V, p.N), B3MirrorRough(s));
    float4 seen = reflTex.Load(int3(tid.xy, 0));
    hdr += B3Reflect(s, lerp(mirror, seen.rgb, seen.a));

    // Flashes and fires of this moment
    float3 F0 = B3F0(s.albedo, s.metallic);
    float NV = max(dot(s.N, s.V), 1e-3);
    float scale = B3LightScale();
    // The gun in hand is right behind its own flash; at full strength it would glitter with every shot
    float share = p.held ? 0.35 : 1.0, rough = max(s.rough, p.held ? 0.45 : 0.15);
    uint count = min(gLights.gLightCount, 32u);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        float3 to = gLights.gLightPosRad[i].xyz - p.wpos;
        float d2 = dot(to, to);
        float d = sqrt(max(d2, 1e-4));
        float inv = gLights.gLightPosRad[i].w;
        if (d * inv >= 1.0) continue;
        float3 L = to / d;
        float NL = saturate(dot(s.N, L));
        float4 col = gLights.gLightColInt[i];
        float att = saturate(1.0 - d * inv);
        att = att * att / (1.5 + d2 * 0.045);
        float3 e = min(col.rgb * col.w * att, float3(2.6, 2.2, 1.8)) * (scale * 0.32);
        // A negative strength marks the lights of TC's own effects, which have TC's falloff
        if (col.w < 0.0) e = col.rgb * B3FlashFall(col.w, inv, d2, p.wpos);
        // A lamp takes two entries: strength -2 and next to it the axis of its beam
        if (col.w < -1.5)
        {
            float4 beam = gLights.gLightPosRad[min(i + 1u, 31u)];
            float4 more = gLights.gLightColInt[min(i + 1u, 31u)]; // x cosine of the bright middle, y square of the distance where it has halved
            float edge = saturate((dot(-L, beam.xyz) - beam.w) / max(more.x - beam.w, 1e-4));
            float fade = saturate(1.0 - d2 * inv * inv);
            e = col.rgb * (edge * edge * (3.0 - 2.0 * edge) * fade * fade * more.y / (d2 + more.y));
        }
        hdr += e * share * (s.albedo * B3Matte(s.metallic) * NL + B3Gloss(s, L, NV, NL, F0, rough));
    }
    if (!p.held) hdr = B3Fog(hdr, p.wpos);
    outHdr[tid.xy] = float4(max(hdr, 0.0), 1.0);
}
)HLSL";

} // namespace turncoat::render::dx12::shaders
