#pragma once
// Frame around TC's shaders for painted ground. TC first paints the ground into a large texture (B3GroundFar) and lays the
// details near the camera over it (B3GroundNear), so do we, only without the texture in between. Goes after kTcGraphHLSL
// and before the text of a material with TcGraphCode::ground or ::scatter.

namespace turncoat::render {

inline constexpr const char* kTcGroundHLSL = R"HLSL(
static float4 g_far0, g_far1; // as in TC's texture: roots of the colour, normal.x and root of reflectance, normal.y, burnt, normal.z

float4 B3GroundTint(float2 uv) { return float4(0.5, 0.5, 0.5, 1.0); }  // the level has no picture of its own for it, and the shaders double it
float4 B3GroundOne(float2 uv) { return float4(1.0, 1.0, 1.0, 1.0); }
float4 B3GroundFar0(float2 uv) { return g_far0; }
float4 B3GroundFar1(float2 uv) { return g_far1; }
float4 B3GroundOne(float2 uv, float2 dx, float2 dy) { return B3GroundOne(uv); }
float4 B3GroundFar0(float2 uv, float2 dx, float2 dy) { return g_far0; }
float4 B3GroundFar1(float2 uv, float2 dx, float2 dy) { return g_far1; }
float4 B3GroundDug(B3GraphIn g, float2 uv) { return g.color.xxxx; }
// TC finds the slope from four heights around the place; the ground mesh knows it already
float4 B3GroundHeight(B3GraphIn g, float2 at) { return (-dot(g.n.xz, at - g.world.xz) / max(g.n.y, 0.05)).xxxx; }
// The whole part of uv.x says which of the four masks is wanted
float4 B3GroundPick(float4 masks, float2 uv)
{
    float k = clamp(floor(uv.x), 0.0, 3.0);
    return (k < 0.5 ? masks.x : k < 1.5 ? masks.y : k < 2.5 ? masks.z : masks.w).xxxx;
}

// Eight masks: the second four stand beside the first in one texture
float2 B3GroundPlace8(float2 uv) { return float2((clamp(uv.x - floor(uv.x), 0.0005, 0.9995) + (uv.x >= 4.0 ? 1.0 : 0.0)) * 0.5, uv.y); }
float4 B3GroundPick8(float4 masks, float2 uv) { return B3GroundPick(masks, float2(uv.x >= 4.0 ? uv.x - 4.0 : uv.x, uv.y)); }

void B3GroundFar(B3GraphIn g, out float4 o0, out float4 o1, out float4 o2);

#ifdef B3_GRAPH_SCATTER
float3 B3ScatterReach(); // from here on things shrink, there they are gone, how far the wind moves them
// Puts a corner of something strewn over the ground in its place (see TcScatterInstance)
float3 B3ScatterPlace(float3 p, inout float3 n, float4 place, float4 shape, float3 eye, float time, out float3 up)
{
    float3 reach = B3ScatterReach();
    up = float3(shape.z, sqrt(saturate(1.0 - dot(shape.zw, shape.zw))), shape.w);
    float s, c;
    sincos(place.w, s, c);
    float3 side = normalize(cross(up, float3(s, 0.0, c)));
    float3 ahead = cross(side, up);
    float3 l = p * shape.xyx * saturate((reach.y - distance(eye, place.xyz)) / max(reach.y - reach.x, 0.01));
    float3 world = place.xyz + side * l.x + up * l.y + ahead * l.z;
    float gust = time * 1.7 + dot(place.xz, float2(0.35, 0.21));
    world.xz += float2(sin(gust) + 0.5 * sin(gust * 2.7 + place.w), 0.6 * cos(gust * 1.3)) * (l.y * reach.z);
    n = normalize(side * n.x + up * n.y + ahead * n.z);
    return world;
}
// The ground's own colour and bumps under it
void B3ScatterGround(float3 world, float3 up, out float4 far0, out float4 far1)
{
    B3GraphIn g = (B3GraphIn)0;
    g.world = B3GraphPlace(world);
    g.n = B3GraphTurn(up);
    float4 a, b, c;
    B3GroundFar(g, a, b, c);
    far0 = float4(a.y, a.z, c.x, a.x);
    far1 = float4(b.y, b.z, c.y, b.x);
}
#else
float4 B3GroundMasks(float2 uv);
void B3GroundNear(B3GraphIn g, out float4 o0, out float4 o1, out float4 o2);
void B3GroundDetailed(B3GraphIn g, float4 a, float4 b, float4 c, out float4 o0, out float4 o1, out float4 o2)
{
    g_far0 = float4(a.y, a.z, c.x, a.x);
    g_far1 = float4(b.y, b.z, c.y, b.x);
    B3GroundNear(g, o0, o1, o2);
    // Mud and rock have no details of their own there
    float4 masks = B3GroundMasks(g.world.xz * (1.0 / 1024.0) + 0.5);
    float other = (1.0 - masks.w) * saturate(masks.z + (1.0 - masks.z) * (1.0 - masks.y) * masks.x);
    o0 = lerp(o0, float4(a.x, b.z, b.x, 0.5), other);
    o1 = lerp(o1, float4(a.y, a.z, c.x, b.y), other);
}
void B3GroundBoth(B3GraphIn g, out float4 o0, out float4 o1, out float4 o2)
{
    float4 a, b, c;
    B3GroundFar(g, a, b, c);
    B3GroundDetailed(g, a, b, c, o0, o1, o2);
}
// Something that TC paints into the far picture: each of its parts times how much it covers
void B3GroundPainted(B3GraphIn g, float4 p0, float4 p1, float4 p2, out float4 o0, out float4 o1, out float4 o2)
{
    float4 a, b, c;
    B3GroundFar(g, a, b, c);
    if (p0.w < 0.004) g_cut = true;
    a.xyz = a.xyz * (1.0 - saturate(p0.w)) + p0.xyz;
    b.xyz = b.xyz * (1.0 - saturate(p1.w)) + p1.xyz;
    c.xyz = c.xyz * (1.0 - saturate(p2.w)) + p2.xyz;
    B3GroundDetailed(g, a, b, c, o0, o1, o2);
}

// Something that lies on the ground: normal and colour times opacity
void B3GroundLay(float4 p0, float4 p1, inout float4 o0, inout float4 o1)
{
    float a = saturate(p0.w);
    if (a < 0.004) g_cut = true;
    o0.xyz = o0.xyz * (1.0 - a) + p0.xyz;
    o1.xyz = o1.xyz * (1.0 - a) + p1.xyz;
}
#endif
)HLSL";

} // namespace turncoat::render
