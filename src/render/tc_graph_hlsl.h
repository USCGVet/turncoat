#pragma once
// Frame around the texts the loader makes from TC's own material shaders (assets/tc_shader_graphs.h). Goes after the
// text of the look and before that of a material. A renderer defines GC(n), the numbers of the material, and
// GTEX0(uv).., its textures, with B3GraphColor for those that hold colours: GTEX0C(uv) with held edges, GTEX0G(uv, ddx, ddy).

#include <string>
#include <utility>

namespace turncoat::render {

inline constexpr const char* kTcGraphHLSL = R"HLSL(
struct B3GraphIn
{
    float3 world;   // as in TC's own world
    float3 n;
    float3 du, dv;  // directions in which the texture coordinates grow
    float2 uv0, uv1, uv2;
    float4 color;
    float4 eye, time;
    float4 top, bottom; // light from above and from below, for things that light themselves
    float4 ax, ay, az;  // of a wall that can be shot open: where its own axes point
    uint2 holes;        // where its lines start in b3Walls, how many holes it has
    float per_metre;    // how fast the distance to them grows
};
#define GROWU g.du
#define GROWV (-g.dv)
#define GCUBE(dir, mip) B3GraphMirror(g, dir, mip)
static bool g_cut = false;
float GDIV1(float a, float b) { return a / (b + 1e-12 * step(abs(b), 1e-12)); }
float2 GDIV2(float2 a, float2 b) { return a / (b + 1e-12 * step(abs(b), float2(1e-12, 1e-12))); }
float3 GDIV3(float3 a, float3 b) { return a / (b + 1e-12 * step(abs(b), float3(1e-12, 1e-12, 1e-12))); }
float4 GDIV4(float4 a, float4 b) { return a / (b + 1e-12 * step(abs(b), float4(1e-12, 1e-12, 1e-12, 1e-12))); }

// 1 inside of a picture, 0 on its border
float B3GraphInside(float2 uv) { return all(abs(uv - 0.5) <= 0.5) ? 1.0 : 0.0; }
float B3GraphFold(float x) { return abs(x - 2.0 * floor(x * 0.5 + 0.5)); }

float4 B3GraphColor(float4 c, uint is_color)
{
    float3 l = c.rgb * (c.rgb * (c.rgb * 0.305306011 + 0.682171111) + 0.012522878);
    return float4(lerp(c.rgb, l, (float)(is_color & 1u)), c.a);
}

// Our world is TC's, mirrored in x and moved
float3 B3GraphPlace(float3 p) { return float3(-110.0 - p.x, p.y, p.z - 220.0); }
float3 B3GraphTurn(float3 d) { return float3(-d.x, d.y, d.z); }

// What a mirror shows: our own cubes of the surroundings stand for those of TC
float4 B3GraphMirror(B3GraphIn g, float3 dir, float mip)
{
    float m = saturate(mip / 6.5);
    return float4(B3Mirror(float3(-110.0 - g.world.x, g.world.y, g.world.z + 220.0), B3GraphTurn(g.n), normalize(B3GraphTurn(dir)), max(m * m, 0.01)), 1.0);
}

// How whole the plaster of a wall is, for the bricks behind it. TC draws the distance to the wall's holes into a coarse
// volume; here it comes from the holes themselves. The file has the size of a pixel of that volume (2 m). That the number in
// it runs from 0 to 1 over one pixel to either side is a guess, but then the edges look like those on DICE's own pictures.
float4 B3GraphHole(B3GraphIn g)
{
    float whole = 1.0;
#ifdef B3_GRAPH_WALLS
    [branch]
    if (g.holes.y != 0u)
    {
        B3_SRV(StructuredBuffer<float4>, b3Walls, 29)
        float3 p = float3(-110.0 - g.world.x, g.world.y, g.world.z + 220.0);
        float away = 1e3;
        for (uint k = 0u; k < g.holes.y; ++k)
        {
            float4 hole = b3Walls[g.holes.x + 3u + k];
            away = min(away, distance(p, hole.xyz) - hole.w);
        }
        whole = saturate(0.5 + away * g.per_metre);
    }
#endif
    return float4(whole, whole, whole, whole);
}

// Its pictures of bricks are repeated by the shader itself: at the seam the jump back is no distance
float2 B3GraphStep(float2 d) { return d - round(d * 4.0) * 0.25; }

#ifdef B3_GRAPH_WALLS
// instance: 1 + where the baked light of the object is, 0 = nowhere
void B3GraphWall(inout B3GraphIn g, uint instance)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    B3_SRV(StructuredBuffer<float4>, b3Walls, 29)
    uint own = instance != 0u ? b3Instances[instance - 1u].lamp : 0u;
    if ((int)own >= 0) return;
    float4 wall = b3Walls[own & 0x7FFFFFFFu];
    g.holes = (uint2)(wall.xy + 0.5);
    g.per_metre = wall.z;
    if (g.holes.y == 0u) return;
    g.ax = b3Walls[g.holes.x];
    g.ay = b3Walls[g.holes.x + 1u];
    g.az = b3Walls[g.holes.x + 2u];
}
#endif

B3GraphIn B3GraphInput(float3 pos, float3 N, float2 uv0, float2 uv1, float4 color, float3 eye, float time)
{
    B3GraphIn g;
    float3 dp1 = ddx(pos), dp2 = ddy(pos);
    float2 duv1 = ddx(uv0), duv2 = ddy(uv0);
    float3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float len = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-24)) * (dot(dp1, dp2perp) < 0.0 ? -1.0 : 1.0);
    g.du = B3GraphTurn(T * len);
    g.dv = B3GraphTurn(B * len);
    g.n = B3GraphTurn(N);
    g.world = B3GraphPlace(pos);
    g.uv0 = uv0;
    g.uv1 = uv1;
    g.uv2 = uv1;
    g.color = color;
    g.eye = float4(B3GraphPlace(eye), 1.0);
    g.time = float4(time, 0.0, 0.0, 0.0);
    g.top = float4(0.0, 0.0, 0.0, 0.0);
    g.bottom = g.top;
    g.ax = float4(1.0, 0.0, 0.0, 0.0);
    g.ay = float4(0.0, 1.0, 0.0, 0.0);
    g.az = float4(0.0, 0.0, 1.0, 0.0);
    g.holes = uint2(0u, 0u);
    g.per_metre = 0.0;
    return g;
}

struct B3GraphSurf
{
    float3 N;
    float3 albedo;
    float metallic; // carries TC's reflectance, see B3F0
    float rough;
    uint kind;      // as in B3Surface
};

#ifdef B3_GRAPH_GLASS
void B3GraphGlass(B3GraphIn g, out float4 o0, out float4 o1, out float4 o2);
// Colour times opacity, opacity
float4 B3GraphSeeThrough(B3GraphIn g, float3 pos)
{
    const float3 up = float3(0.0, 1.0, 0.0);
    g.top = float4(B3Ambient(B3Field(pos, up), up, pos), 1.0);
    g.bottom = float4(B3Ambient(B3Field(pos, -up), -up, pos), 1.0);
    float4 o0, o1, o2;
    B3GraphGlass(g, o0, o1, o2);
    float a = saturate(o0.a);
    // What covers nothing is light in the air: the haze before it takes some of it away and adds nothing of its own
    float4 seen = float4(B3Fog(max(o0.rgb, 0.0) / max(a, 1e-3), pos) * a, a);
    [branch]
    if (a < 1e-3) seen = float4(max(B3Fog(max(o0.rgb, 0.0), pos) - B3Fog(float3(0.0, 0.0, 0.0), pos), 0.0), 0.0);
    return seen;
}
#endif

// Reads what TC's shader writes: normal and smoothness, roots of colour and reflectance, sort of surface
B3GraphSurf B3GraphRead(float4 o0, float4 o1, float4 o2, float3 geomN)
{
    B3GraphSurf s;
    float3 n = B3GraphTurn(o0.xyz * 2.0 - 1.0);
    float len = dot(n, n);
    s.N = len > 1e-4 ? n * rsqrt(max(len, 1e-4)) : geomN;
    s.albedo = saturate(o1.xyz * o1.xyz);
    float reflectance = saturate(o1.w * o1.w);
    uint sort = (uint)(saturate(o2.w) * 255.0 + 0.5);
    s.metallic = B3Dull + (sort == 1u ? -reflectance : reflectance);
    // The highlight of TC has the exponent 2^(10 s + 1)
    s.rough = sqrt(sqrt(2.0 / (exp2(saturate(o0.w) * 10.0 + 1.0) + 2.0)));
    s.kind = sort == 2u ? 3u : 0u;
    return s;
}
)HLSL";

// Added for TcGraphCode::film. What a stain writes is already times its opacity; how smooth it is TC leaves to what lies
// under it, here it is dull.
inline constexpr const char* kTcFilmHLSL = R"HLSL(
B3GraphSurf B3GraphReadFilm(float4 o0, float4 o1, float3 geomN)
{
    float a = max(saturate(o1.w), 1e-3);
    return B3GraphRead(float4(o0.xyz / a, 0.2), float4(o1.xyz / a, 0.2), float4(0.0, 0.0, 0.0, 0.0), geomN);
}
)HLSL";

// The same for a level whose middle lies elsewhere than that of Operation Metro
inline std::string TcGraphFrame(float middle_x, float middle_z) {
    std::string s = kTcGraphHLSL;
    if (middle_x == -110.0f && middle_z == -220.0f) return s;
    const std::string x = "(" + std::to_string(middle_x) + ")", z = "(" + std::to_string(middle_z) + ")";
    for (const auto& [metro, own] : { std::pair<std::string, std::string>{ "-110.0", x }, { "p.z - 220.0", "p.z + " + z }, { "g.world.z + 220.0", "g.world.z - " + z } }) {
        for (size_t at = s.find(metro); at != std::string::npos; at = s.find(metro, at + own.size())) s.replace(at, metro.size(), own);
    }
    return s;
}

} // namespace turncoat::render
