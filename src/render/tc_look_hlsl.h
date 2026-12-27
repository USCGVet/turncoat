#pragma once
// Shader text for the look of TC levels, the same for DX11 (shader model 5) and DX12 (6.6). DX12 defines B3_DX12 and
// finds textures through indices in the constants, DX11 has them at fixed registers from t64 on.

namespace turncoat::render::tchlsl {

inline constexpr const char* kTcLookHLSL = R"HLSL(
// One picture of a lens flare, see TcFlareGpu
struct B3Flare
{
    float2 at; float2 half_size;
    float turn_a; float turn_b; float light; float alpha;
    float3 tint_a; float picture;
    float3 tint_b; float dirt;
    float4 size_covered;
    float4 alpha_covered;
    float redder; float dirt_share; float limit; float spare;
};

struct TcCBData
{
    float4 on;               // x = 1 on TC levels, y = seconds, z = exposure, w = 1 / exposure
    float4 cam;              // camera position, w = frame number
    float4 sun_dir;
    float4 sun_color;
    float4 sky_light;        // w = strength of reflections outside
    float4 ground_light;     // w = strength of reflections inside
    float4 fog;
    float4 fog_curve;
    float4 fog_color;
    float4 fog_color_curve;
    float4 sky;
    float4 sky_range;
    float4 sky_tint;
    float4 daylight;
    float4 character_top;    // w = share of all other light that people lose
    float4 character_bottom; // w = how brightly warm bodies shine
    float4 character_up;     // w = how far below the horizon the sky still counts as sky
    float4 field_min;
    float4 field_scale;
    float4 field_texel;
    float4 ground;
    float4 grid_min;
    float4 grid_dim;
    float4 cloud;
    float4 cloud_move;
    float4 cube_mean;
    float4 tone;
    float4 brightness;
    float4 contrast;
    float4 saturation;
    float4 vignette;
    float4 vignette_color;
    float4 ao;
    float4 grain;            // noise added to each colour, w = mean of the noise picture
    float4 grain_at;
    float4 blood;            // harm from ahead, the right, behind, the left
    float4 blood_frame;      // width, density at the outer and inner edge, 1 = there is some
    float4 edges;            // blur under fire, its size, share of the movement that is blurred, darkness
    float4 reproject[4];
    float4 flare_count;
    float4 screen;
    float4 glass_right;      // direction from the eye to the place on the glass of an infrared sight, 1 = at its edge; w = where its middle is
    float4 glass_up;
    float4 glass_ahead;      // w = 1 = there is such a glass
    float4 glass_on;         // exposure, how far it is switched on, spare, radius in half heights of the screen
    float4 glass_sun;
    float4 glass_sky;
    float4 glass_ground;
    float4 glass_fog;
    float4 glass_fog_curve;
    float4 glass_fog_color;
    float4 glass_fog_color_curve;
    float4 glass_top;        // the only light on people there; w = 1 = warm bodies show
    float4 glass_bottom;
    float4 glass_tone;       // bloom r, g, b
    float4 glass_brightness;
    float4 glass_contrast;   // w = share of its colour cube
    float4 glass_saturation;
    float4 glass_vignette;
    float4 glass_vignette_color;
    float4 glass_grain;
    float4 glass_grain_at;
    float4 power_on;         // areas without their usual electric light: how many there are
    float4 power[36];
    float4 flare_lights[16];
    B3Flare flares[40];
    int4 ground_tiles[16];
    uint4 srv[8];
};

struct B3Instance { float4 uv; float2 ofs; uint slice; uint lamp; }; // lamp: 1 + its number; with the highest bit that of a wall
struct B3Lamp
{
    float3 pos; float inv_radius_term;
    float3 color; float falloff;
    float3 axis; float half_width;
    float cone_cos; float cone_scale; float glow; uint flags;
};

#ifdef B3_DX12
ConstantBuffer<TcCBData> gB3 : register(b3);
#define B3_SRV(type, name, slot) type name = ResourceDescriptorHeap[gB3.srv[(slot) >> 2][(slot) & 3]];
SamplerState B3WrapSampler() { return SamplerDescriptorHeap[0]; }
SamplerState B3ClampSampler() { return SamplerDescriptorHeap[1]; }
#define B3_CLAMP B3ClampSampler()
#define B3_WRAP B3WrapSampler()
#else
cbuffer TcCB : register(b5) { TcCBData gB3; };
#define B3_SRV(type, name, slot)
Texture2DArray<float4> b3Irradiance : register(t64);
Texture2DArray<float4> b3Direction : register(t65);
Texture3D<float4> b3Field0 : register(t66);
Texture3D<float4> b3Field1 : register(t67);
Texture3D<float4> b3Field2 : register(t68);
Texture3D<float4> b3Field3 : register(t69);
StructuredBuffer<B3Instance> b3Instances : register(t70);
StructuredBuffer<B3Lamp> b3Lamps : register(t71);
StructuredBuffer<uint> b3LampCells : register(t72);
StructuredBuffer<uint> b3LampIndices : register(t73);
Texture2D<float4> b3SkyPanorama : register(t74);
Texture2D<float4> b3SkyGradient : register(t75);
Texture2D<float4> b3CloudShadow : register(t76);
TextureCube<float4> b3CubeOutsideA : register(t77);
TextureCube<float4> b3CubeOutsideB : register(t78);
TextureCube<float4> b3CubeInside : register(t79);
Texture3D<float4> b3ColorCubeA : register(t80);
Texture3D<float4> b3ColorCubeB : register(t81);
Texture2D<float4> b3Blood : register(t82);
Texture2D<float4> b3BloodRim : register(t83);
Texture2D<float4> b3Noise : register(t84);
Texture2DArray<float4> b3FlarePictures : register(t85);
Texture3D<float4> b3ColorCubeGlass : register(t86);
Texture2DArray<float4> b3LampPictures : register(t87);
Texture2D<float4> b3SkyMask : register(t88);
StructuredBuffer<float4> b3Walls : register(t52);
SamplerState b3LinClamp : register(s8);
SamplerState b3LinWrap : register(s9);
#define B3_CLAMP b3LinClamp
#define B3_WRAP b3LinWrap
#endif

bool B3On() { return gB3.on.x > 0.5; }
float B3Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float B3Curve(float4 c, float t) { return saturate(((c.x * t + c.y) * t + c.z) * t + c.w); }

// Things whose brightness was chosen for a normal exposure (tracers, flashes, glints) times this look right in the dark
float B3EmitScale() { return B3On() ? gB3.on.w : 1.0; }
float B3LightScale() { return B3On() ? pow(max(gB3.on.w, 1e-3), 0.72) : 1.0; }

// Is this point of the world seen through the glass of an infrared sight?
bool B3InGlass(float3 pos)
{
    if (gB3.glass_ahead.w < 0.5) return false;
    float3 d = pos - gB3.cam.xyz;
    float ahead = dot(d, gB3.glass_ahead.xyz);
    float2 p = float2(dot(d, gB3.glass_right.xyz), dot(d, gB3.glass_up.xyz)) / max(ahead, 1e-4) - float2(gB3.glass_right.w, gB3.glass_up.w);
    return ahead > 0.0 && dot(p, p) < 1.0;
}

// What is left of the electric light at a point: x of the baked light, y of everything that glows by itself, z of the light
// TC puts on people. All of it, unless somebody has cut the current there (core/tc_power.h; PowerArea::Share does the same).
// w = the little that eyes make out in the dark all the same
float4 B3Power(float3 pos)
{
    float3 left = float3(1.0, 1.0, 1.0);
    uint n = (uint)gB3.power_on.x;
    [loop]
    for (uint i = 0u; i < n; ++i)
    {
        float4 a = gB3.power[i * 3u], b = gB3.power[i * 3u + 1u], c = gB3.power[i * 3u + 2u];
        float2 d = pos.xz - a.xy;
        float3 o = max(float3(abs(d.x * b.w - d.y * b.z) - a.z, abs(d.x * b.z + d.y * b.w) - a.w, max(b.x - pos.y, pos.y - b.y)), 0.0);
        float s = saturate(1.0 - length(o) * c.x);
        left = min(left, lerp(float3(1.0, 1.0, 1.0), c.yzw, s * s * (3.0 - 2.0 * s)));
    }
    // What is close by, and less and less of what is further away
    float faint = 0.0;
    [branch]
    if (n > 0u)
    {
        float close = lerp(gB3.power_on.y, 1.0, exp(-max(length(pos - gB3.cam.xyz) - 3.0, 0.0) * gB3.power_on.z)), dark = 1.0 - saturate(left.y);
        left.xz *= lerp(1.0, close, dark);
        faint = gB3.power_on.w * close * dark;
    }
    return float4(left, faint);
}

// How much of a flash or a fire arrives at the squared distance d2: TC's falloff, inv = 1 / the radius where it ends. A flash in
// a hall without current has the strength -(1 + its radius / 200); inv then belongs to the reach it has in the dark
float B3FlashFall(float strength, float inv, float d2, float3 pos)
{
    float r = max(1.0 / (d2 + 1.0) - inv * inv / (1.0 + inv * inv), 0.0);
    [branch] if (strength < -1.0004 && r > 0.0)
    {
        float own = (-strength - 1.0) * 200.0;
        r = lerp(max(1.0 / (d2 + 1.0) - 1.0 / (1.0 + own * own), 0.0), r, 1.0 - saturate(B3Power(pos).y));
    }
    return r;
}

// Baked light around a point for a surface facing n: rgb = light / pi, a = how much of the sky it sees
float4 B3Field(float3 pos, float3 n)
{
    B3_SRV(Texture3D<float4>, b3Field0, 2)
    B3_SRV(Texture3D<float4>, b3Field1, 3)
    B3_SRV(Texture3D<float4>, b3Field2, 4)
    B3_SRV(Texture3D<float4>, b3Field3, 5)
    float3 uvw = (pos + n * 0.45 - gB3.field_min.xyz) * gB3.field_scale.xyz + gB3.field_texel.xyz;
    float4 r = b3Field0.SampleLevel(B3_CLAMP, uvw, 0);
    float4 g = b3Field1.SampleLevel(B3_CLAMP, uvw, 0);
    float4 b = b3Field2.SampleLevel(B3_CLAMP, uvw, 0);
    float4 s = b3Field3.SampleLevel(B3_CLAMP, uvw, 0);
    float4 v = float4(n * 1.1547, 0.8660);
    // A strong gradient would go below zero on the far side: keep a little of the mean there
    float4 e = float4(dot(r, v), dot(g, v), dot(b, v), dot(s, v));
    return max(e, float4(r.w, g.w, b.w, s.w) * 0.12);
}

// 0 = deep in a building or under the ground, where nothing of the sky is to be seen: no place for the sun either
float B3UnderSky(float3 pos, float3 n)
{
    B3_SRV(Texture3D<float4>, b3Field3, 5)
    float3 uvw = (pos + n * 0.5 - gB3.field_min.xyz) * gB3.field_scale.xyz + gB3.field_texel.xyz;
    // Close to the front of a house one is still among the walls
    float sky = max(b3Field3.SampleLevel(B3_CLAMP, uvw, 0).w, b3Field3.SampleLevel(B3_CLAMP, uvw + n * 3.0 * gB3.field_scale.xyz, 0).w);
    // Nobody knows what is farther away: the houses on the horizon
    return any(abs(uvw - 0.5) > 0.5) ? 1.0 : saturate(sky * 120.0 - 0.25);
}

float4 B3Atlas(B3Instance it, float2 uv, float3 n)
{
    B3_SRV(Texture2DArray<float4>, b3Irradiance, 0)
    B3_SRV(Texture2DArray<float4>, b3Direction, 1)
    float3 at = float3(uv.x * it.uv.x + uv.y * it.uv.z + it.ofs.x, uv.x * it.uv.y + uv.y * it.uv.w + it.ofs.y, (float)it.slice);
    float4 e = b3Irradiance.SampleLevel(B3_CLAMP, at, 0);
    float4 d = b3Direction.SampleLevel(B3_CLAMP, at, 0);
    float3 dir = float3(1.0 - d.z * 2.0, d.y * 2.0 - 1.0, d.x * 2.0 - 1.0);
    return float4(e.rgb * ((0.5 * dot(n, dir) + 0.5) / max(d.a, 0.1)), e.a);
}

// Light texture of a placed object; w < 0 = it has none
float4 B3Lightmap(uint instance, float2 uv, float3 n)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    B3Instance it = b3Instances[instance];
    float4 r = float4(0.0, 0.0, 0.0, -1.0);
    if (it.slice <= 15u) r = B3Atlas(it, uv, n);
    return r;
}

// How bright the lamp of a placed lamp object is right now, 1 = normal
float3 B3LampGlow(uint instance)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    B3_SRV(StructuredBuffer<B3Lamp>, b3Lamps, 7)
    uint lamp = b3Instances[instance].lamp;
    if ((int)lamp <= 0) return float3(1.0, 1.0, 1.0);
    B3Lamp l = b3Lamps[lamp - 1u];
    float m = max(l.color.r, max(l.color.g, l.color.b));
    float3 tint = m > 1e-5 ? l.color / m : float3(1.0, 1.0, 1.0);
    return lerp(tint, float3(1.0, 1.0, 1.0), (l.flags & 2u) != 0u ? 0.06 : 0.45) * l.glow;
}

// Has the placed object a lamp of its own? Then that one knows whether there is current
bool B3LampLit(uint instance)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    return (int)b3Instances[instance].lamp > 0;
}

// 0 = the lamp of a placed lamp object is off or broken, 1 = it burns
float B3LampOn(uint instance)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    B3_SRV(StructuredBuffer<B3Lamp>, b3Lamps, 7)
    uint lamp = b3Instances[instance].lamp;
    if ((int)lamp <= 0) return 1.0;
    return b3Lamps[lamp - 1u].glow;
}

float4 B3Ground(float3 pos, float3 n)
{
    B3_SRV(StructuredBuffer<B3Instance>, b3Instances, 6)
    int2 t = int2(floor((pos.xz - gB3.ground.xy) * gB3.ground.z));
    int id = -1;
    if (t.x >= 0 && t.y >= 0 && t.x < (int)gB3.ground.w && t.y < (int)gB3.cloud.w)
    {
        uint tile = min((uint)(t.y * (int)gB3.ground.w + t.x), 63u);
        id = gB3.ground_tiles[tile >> 2][tile & 3u];
    }
    float4 r = B3Field(pos, n);
    if (id >= 0) r = B3Atlas(b3Instances[id], pos.xz, n);
    return r;
}

// What all baked light adds up to on a surface, light / pi
float3 B3Ambient(float4 baked, float3 n, float3 pos)
{
    float3 day = lerp(float3(1.0, 1.0, 1.0), gB3.daylight.rgb, saturate(baked.a * 4.0));
    float4 power = B3Power(pos);
    return baked.rgb * day * power.x + float3(0.82, 1.0, 1.12) * (power.w * (0.8 + 0.2 * n.y)) + baked.a * lerp(gB3.ground_light.rgb, gB3.sky_light.rgb, n.y * 0.5 + 0.5);
}

float3 B3Person(float3 n)
{
    return lerp(gB3.character_bottom.rgb, gB3.character_top.rgb, dot(n, gB3.character_up.xyz) * 0.5 + 0.5);
}

// Shadows of passing clouds on the sunlight
float B3CloudShadow(float3 pos)
{
    if (gB3.cloud.x < 0.01) return 1.0;
    B3_SRV(Texture2D<float4>, b3CloudShadow, 12)
    float2 uv = (pos.xz + gB3.sun_dir.xz * (120.0 / max(gB3.sun_dir.y, 0.15))) * gB3.cloud.z + gB3.cloud_move.xy;
    float c = b3CloudShadow.SampleLevel(B3_WRAP, uv, 0).r;
    return 1.0 - 0.75 * saturate((gB3.cloud.x - c) * gB3.cloud.y * 0.35 + 0.5) * saturate(gB3.cloud.x * 2.0);
}
)HLSL" R"HLSL(
// TC's sky (systems/sky/shaders/skymain): colours that run over the whole sphere, in front of them a picture of the clouds
// round the horizon with a mask of its own, and light that gathers round the sun
float3 B3SkyLinear(float3 c) { return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }

float4 B3Around(Texture2D<float4> t, float2 uv) // it goes on sideways, but not up and down
{
    float w, h;
    t.GetDimensions(w, h);
    return t.SampleLevel(B3_WRAP, float2(uv.x, clamp(uv.y, 0.5 / h, 1.0 - 0.5 / h)), 0);
}

// Colour of the sky without clouds, which the distance fades into; a = how far one sees that way, as a share of the fog's range
float4 B3SkyBehind(float3 dir)
{
    B3_SRV(Texture2D<float4>, b3SkyGradient, 11)
    float2 uv = float2(0.5 + atan2(dir.x, dir.z) / 6.2831853 + gB3.sky.y, acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265);
    float4 c = B3Around(b3SkyGradient, uv);
    c.rgb = B3SkyLinear(c.rgb) * gB3.sky.x * gB3.daylight.rgb;
    return float4(lerp(c.rgb, B3Luma(c.rgb) * gB3.sky_tint.rgb, gB3.sky_tint.w), c.a);
}
float3 B3SkyHaze(float3 dir) { return B3SkyBehind(dir).rgb; }

// The storm is not TC's: two layers of its cloud noise drift past each other and close the sky
float3 B3StormSky(float3 dir)
{
    B3_SRV(Texture2D<float4>, b3CloudShadow, 12)
    float up = max(dir.y, 0.0);
    float2 at = dir.xz / (up + 0.2);
    float t = gB3.on.y;
    float a = b3CloudShadow.SampleLevel(B3_WRAP, at * 0.11 + float2(0.0021, 0.0009) * t, 0).r;
    float b = b3CloudShadow.SampleLevel(B3_WRAP, at.yx * 0.27 + a * 0.12 + float2(-0.0012, 0.0034) * t, 0).r;
    float3 round = 0.0;
    for (int i = 0; i < 4; ++i) round += B3SkyHaze(float3((i & 1) * (2.0 - i), 0.1, (1 - (i & 1)) * (1.0 - i))) * 0.25;
    float3 deck = round * (0.28 + 0.85 * smoothstep(0.2, 0.75, a * 0.6 + b * 0.4));
    return lerp(deck, B3SkyHaze(dir), exp(-up * 8.0));
}

float3 B3Sky(float3 dir, float disc)
{
    B3_SRV(Texture2D<float4>, b3SkyPanorama, 10)
    B3_SRV(Texture2D<float4>, b3SkyMask, 24)
    float up = saturate(asin(clamp(dir.y, -1.0, 1.0)) / 1.5707963);
    float2 uv = float2((saturate((0.5 + atan2(dir.x, dir.z) / 6.2831853 - gB3.sky_range.x) * gB3.sky_range.y) + gB3.sky.y) * gB3.cloud_move.z,
                       1.0 - saturate((up - gB3.sky_range.z) * gB3.sky_range.w));
    float3 clouds = B3SkyLinear(B3Around(b3SkyPanorama, uv).rgb) * gB3.sky.x * gB3.daylight.rgb;
    float there = B3SkyLinear(B3Around(b3SkyMask, uv).rrr).r * (1.0 - saturate(gB3.daylight.w * 1.4));
    float3 c = lerp(B3SkyHaze(dir), clouds, there);
    if (gB3.cloud_move.w > 0.0) c = lerp(c, B3StormSky(dir), gB3.cloud_move.w);
    float g = gB3.sky.z, gg = g * g;
    float around = min((1.0 - gg) * (1.0 - gg) / (12.566371 * pow(max(1.0 + gg - 2.0 * g * dot(dir, gB3.sun_dir.xyz), 1e-6), 1.5)), 1.0);
    return c + gB3.sun_color.rgb * (gB3.sky.w * min(around, disc));
}
// Where the picture ends without having met anything. TC's meshes leave cracks of a few millimetres along the foot of walls:
// under a roof they show darkness instead of the sky below the horizon
float3 B3SkySeen(float3 dir)
{
    float3 c = B3Sky(dir, 1.0);
    [branch] if (dir.y < 0.0) c *= max(saturate(B3Field(gB3.cam.xyz, float3(0.0, 1.0, 0.0)).a * 4.0), saturate(1.0 + (dir.y + gB3.character_up.w) * 200.0));
    return c;
}

float3 B3FogSeen(float3 c, float3 pos, bool in_glass)
{
    float3 d = pos - gB3.cam.xyz;
    float len = length(d);
    d /= max(len, 1e-4);
    float4 range = gB3.fog, curve = gB3.fog_curve, tint_curve = gB3.fog_color_curve;
    float3 tint = gB3.fog_color.rgb;
    if (in_glass)
    {
        range = gB3.glass_fog;
        curve = gB3.glass_fog_curve;
        tint_curve = gB3.glass_fog_color_curve;
        tint = gB3.glass_fog_color.rgb;
    }
    // Towards the horizon and the sun TC's fog begins closer by (systems/sky/shaders/fogmain)
    float4 behind = B3SkyBehind(float3(d.x, lerp(d.y, min(d.y, 0.1), gB3.cloud_move.w), d.z));
    float away = len / max(behind.a, 0.01);
    float a = B3Curve(curve, saturate((away - range.x) * range.y));
    float b = B3Curve(tint_curve, saturate((away - range.z) * range.w));
    // The green veil takes the glow of people away with the distance. Over everything else it hides more than it helps
    if (in_glass && !(c.r > c.g * 2.0 && c.b > c.g * 2.0)) b *= 0.2;
    a = max(a, gB3.daylight.w * (1.0 - exp(-len * 0.006)));
    return lerp(lerp(c, tint, b), behind.rgb, a);
}
float3 B3Fog(float3 c, float3 pos) { return B3FogSeen(c, pos, B3InGlass(pos)); }

// What is mirrored in direction R: the shape of the level's reflection cubes, the colour and brightness of the light here
float3 B3Mirror(float3 pos, float3 N, float3 R, float rough)
{
    B3_SRV(TextureCube<float4>, b3CubeOutsideA, 13)
    B3_SRV(TextureCube<float4>, b3CubeOutsideB, 14)
    B3_SRV(TextureCube<float4>, b3CubeInside, 15)
    float4 here = B3Field(pos, R);
    float3 local = B3Ambient(here, R, pos);
    float mip = sqrt(saturate(rough)) * 6.5;
    float3 dir = float3(-R.x, R.y, R.z);
    float3 a = b3CubeOutsideA.SampleLevel(B3_CLAMP, dir, mip).rgb;
    float3 b = b3CubeOutsideB.SampleLevel(B3_CLAMP, dir, mip).rgb;
    float3 i = b3CubeInside.SampleLevel(B3_CLAMP, dir, mip).rgb;
    float3 outside = lerp(a * a / gB3.cube_mean.x, b * b / gB3.cube_mean.y, gB3.cube_mean.w);
    float inside = B3Luma(i * i) / gB3.cube_mean.z;
    float open_air = saturate(here.a * 3.0);
    // Outside the sky itself is in the mirror, not only what the ground throws back
    float3 sky = B3SkyHaze(R) * open_air * saturate(R.y * 2.0 + 0.4) * 0.55;
    // The lamps in those pictures are out where somebody has cut the current
    float most = 6.0;
    [branch] if (gB3.power_on.x > 0.0) most = lerp(1.2, 6.0, saturate(B3Power(pos).y));
    float3 c = lerp(local * min(inside, most), local * min(outside, most) * 0.8 + sky, open_air);
    // Away from houses puddles and lakes show the sky as it is
    float lies = saturate(N.y * 5.0 - 4.0) * smoothstep(0.26, 0.42, here.a - 0.15 * R.y) * saturate(R.y * 4.0) * saturate(2.0 - mip);
    return lies > 0.0 ? lerp(c, B3Sky(R, 0.0), lies) : c;
}

float3 B3SpecEnv(float3 F0, float rough, float NV)
{
    float4 r = rough * float4(-1.0, -0.0275, -0.572, 0.022) + float4(1.0, 0.0425, 1.04, -0.04);
    float a004 = min(r.x * r.x, exp2(-9.28 * NV)) * r.x + r.y;
    float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return max(F0 * ab.x + ab.y, 0.0);
}

// Highlight of one light with unit strength (its diffuse part is albedo * N.L)
float3 B3Highlight(float3 N, float3 V, float3 L, float NV, float NL, float3 F0, float rough)
{
    float a = max(rough * rough, 0.004);
    float a2 = a * a;
    float3 H = normalize(V + L);
    float NH = saturate(dot(N, H));
    float d = NH * NH * (a2 - 1.0) + 1.0;
    float vis = 0.5 / max(NL * (NV * (1.0 - a) + a) + NV * (NL * (1.0 - a) + a), 1e-3);
    float f = 1.0 - saturate(dot(V, H));
    float f2 = f * f;
    return (F0 + (1.0 - F0) * (f2 * f2 * f)) * min(a2 / (d * d) * vis, 60.0) * NL;
}

// Reflectance of a surface. Materials read from TC bring their own, which already grows towards flat angles: metallic is
// then B3Dull + reflectance, or B3Dull - reflectance where the mirror image takes the colour of the surface. A mark that is
// blended over a surface in the G-buffer takes from either by going towards B3Dull
static const float B3Dull = -1.75;
float3 B3F0(float3 albedo, float metallic)
{
    if (metallic > -0.5) return lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float r = metallic - B3Dull;
    return r < 0.0 ? albedo * -r : float3(r, r, r);
}
float B3Matte(float metallic) { return metallic > -0.5 ? 1.0 - metallic : 1.0; }

// Sunlight goes this far into a tree or hedge before leaves of the same plant count as shade
static const float B3LeafDepth = 0.7;

struct B3Surface
{
    float3 pos;
    float3 N;
    float3 V;
    float3 albedo;
    float metallic;
    float rough;
    float ao;
    float sun;      // how much of the sun reaches it
    float4 baked;
    uint kind;      // 0 = level, 1 = person, 2 = held weapon, 3 = leaves
    float warm;     // of a person: skin 1, cloth about a half, gear and the dead less
};

// Highlight of one light with unit strength
float3 B3Gloss(B3Surface s, float3 L, float NV, float NL, float3 F0, float rough)
{
    if (s.metallic > -0.5) return B3Highlight(s.N, s.V, L, NV, NL, F0, rough);
    float r2 = rough * rough, power = max(2.0 / (r2 * r2) - 2.0, 1.0);
    return F0 * ((power + 8.0) * 0.125 * pow(max(dot(s.N, normalize(s.V + L)), 1e-4), power) * NL);
}

// TC takes the mip (1 - smoothness) * 10 of its cubes, power = 2^(10 smoothness + 1)
float B3MirrorRough(B3Surface s)
{
    if (s.metallic > -0.5) return s.rough;
    float r2 = s.rough * s.rough;
    float mip = clamp(11.0 - log2(max(2.0 / (r2 * r2) - 2.0, 2.0)), 0.0, 6.5) / 6.5;
    return mip * mip;
}

uint2 B3LampRange(float3 pos)
{
    B3_SRV(StructuredBuffer<uint>, b3LampCells, 8)
    int3 c = int3(floor((pos - gB3.grid_min.xyz) * gB3.grid_min.w));
    int3 dim = int3(gB3.grid_dim.xyz);
    if (any(c < 0) || any(c >= dim)) return uint2(0u, 0u);
    uint v = b3LampCells[(uint)(c.x + dim.x * (c.y + dim.y * c.z))];
    return uint2(v & 0xFFFFFFu, v >> 24);
}

// Light of one lamp at a point (without N.L); L points to it
float3 B3LampLight(B3Lamp l, float3 pos, out float3 L)
{
    float3 d = l.pos - pos;
    uint slice = l.flags >> 8;
    if (slice == 0u && l.half_width > 0.0) d += l.axis * clamp(-dot(d, l.axis), -l.half_width, l.half_width);
    float d2 = dot(d, d);
    L = d * rsqrt(max(d2, 1e-6));
    float k = max(1.0 / (d2 + l.falloff) - l.inv_radius_term, 0.0);
    float3 color = l.color;
    if (slice > 0u)
    {
        // Throws a picture
        B3_SRV(Texture2DArray<float4>, b3LampPictures, 23)
        float3 u = normalize(cross(l.axis, abs(l.axis.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0))), v = cross(u, l.axis);
        float3 right = u * cos(l.half_width) + v * sin(l.half_width);
        float ahead = -dot(d, l.axis);
        float2 at = float2(-dot(d, right) / l.cone_cos, dot(d, cross(l.axis, right)) / l.cone_scale) / max(ahead, 1e-4);
        float3 through = b3LampPictures.SampleLevel(B3_CLAMP, float3(at * 0.5 + 0.5, slice - 1u), 0).rgb;
        color *= through * through * (ahead > 0.0 && max(abs(at.x), abs(at.y)) < 1.0 ? 1.0 : 0.0);
    }
    else if (l.cone_cos > -1.5)
    {
        float cone = saturate((dot(-L, l.axis) - l.cone_cos) * l.cone_scale);
        k *= cone * cone;
    }
    return color * k;
}

void B3AddLamps(B3Surface s, float3 F0, float3 diffuse, float NV, inout float3 result, out float3 strongest, out float3 strongest_dir)
{
    B3_SRV(StructuredBuffer<B3Lamp>, b3Lamps, 7)
    B3_SRV(StructuredBuffer<uint>, b3LampIndices, 9)
    strongest = float3(0.0, 0.0, 0.0);
    strongest_dir = float3(0.0, 1.0, 0.0);
    float best = 0.0;
    uint2 range = B3LampRange(s.pos);
    [loop]
    for (uint i = 0u; i < range.y; ++i)
    {
        B3Lamp l = b3Lamps[b3LampIndices[range.x + i]];
        float3 L;
        float3 e = B3LampLight(l, s.pos, L);
        float NL = dot(s.N, L);
        if (s.kind == 3u) NL = NL * 0.6 + 0.4;
        float m = max(e.r, max(e.g, e.b));
        if (NL <= 0.0 || m <= 1e-5) continue;
        float3 add = e * diffuse * NL;
        if ((l.flags & 1u) != 0u) add += e * B3Gloss(s, L, NV, saturate(dot(s.N, L)), F0, max(s.rough, 0.12));
        result += add;
        if (m * NL > best) { best = m * NL; strongest = add; strongest_dir = L; }
    }
}

float3 B3SunLight(B3Surface s, float3 F0, float3 diffuse, float NV, bool in_glass)
{
    if (gB3.sun_color.w < 0.5 || s.sun <= 0.001) return float3(0.0, 0.0, 0.0);
    float sun = s.sun;
    [branch] if (s.pos.y < gB3.field_texel.w) sun *= B3UnderSky(s.pos, s.N); // along the edges of a ceiling the shadow has cracks
    float3 L = gB3.sun_dir.xyz;
    float NL = dot(s.N, L);
    float3 r = float3(0.0, 0.0, 0.0);
    if (s.kind == 3u)
    {
        // The leaves of a crown shade each other, which the flat cards do not show
        float through = saturate(-NL * 0.7 + 0.3) * (0.18 + 0.32 * pow(saturate(dot(-s.V, L)), 3.0));
        r = diffuse * (saturate(NL * 0.75 + 0.25) * 0.55 + through * float3(0.95, 1.15, 0.45));
    }
    else r = diffuse * saturate(NL);
    if (NL > 0.0) r += B3Gloss(s, L, NV, NL, F0, max(s.rough, 0.08)) * min(gB3.sun_dir.w, 5.0) * (s.kind == 3u ? 0.03 : 0.3);
    return r * (in_glass ? gB3.glass_sun.rgb : gB3.sun_color.rgb) * sun;
}
)HLSL" R"HLSL(
// All light on an opaque surface except reflections, fog and what it gives off itself
float3 B3Light(B3Surface s)
{
    // TC paints what is warm magenta in the picture of an infrared sight, which its colour cube turns into orange, and
    // lights people by nothing but a lamp at the camera
    bool in_glass = s.kind != 2u && B3InGlass(s.pos);
    if (in_glass && s.kind == 1u && gB3.glass_top.w > 0.0 && s.warm > 0.0)
        return float3(s.warm, 0.0, s.warm) * lerp(gB3.glass_bottom.rgb, gB3.glass_top.rgb, dot(s.N, normalize(gB3.glass_up.xyz)) * 0.5 + 0.5) * s.ao;
    float3 F0 = B3F0(s.albedo, s.metallic);
    float3 diffuse = s.albedo * B3Matte(s.metallic);
    float NV = max(dot(s.N, s.V), 1e-3);
    float3 amb = B3Ambient(s.baked, s.N, s.pos);
    if (in_glass) amb += s.baked.a * lerp(gB3.glass_ground.rgb - gB3.ground_light.rgb, gB3.glass_sky.rgb - gB3.sky_light.rgb, s.N.y * 0.5 + 0.5);
    else if (s.kind == 1u) amb += B3Person(s.N) * B3Power(s.pos).z;
    float3 r = diffuse * max(amb, 0.0) * s.ao;
    r += B3SunLight(s, F0, diffuse, NV, in_glass);
    float3 strongest, dir;
    B3AddLamps(s, F0, diffuse, NV, r, strongest, dir);
    if (s.kind == 1u && gB3.character_top.w + gB3.character_bottom.w > 0.0)
    {
        // A night sight shows people by a light of its own, and by their warmth
        r = lerp(r, diffuse * B3Person(s.N) * s.ao, gB3.character_top.w);
        r += gB3.character_bottom.w * (0.25 + 0.75 * NV);
    }
    return r;
}

float3 B3Reflect(B3Surface s, float3 mirror)
{
    if (s.kind == 1u && s.warm > 0.0 && gB3.glass_top.w > 0.0 && B3InGlass(s.pos)) return float3(0.0, 0.0, 0.0);
    float3 F0 = B3F0(s.albedo, s.metallic);
    float NV = max(dot(s.N, s.V), 1e-3);
    float ao = saturate(s.ao * s.ao);
    float3 share = F0;
    if (s.metallic > -0.5) share = B3SpecEnv(F0, s.rough, NV);
    return mirror * share * ao * (s.kind == 3u ? 0.25 : 1.0);
}

float3 B3Shade(B3Surface s)
{
    return B3Light(s) + B3Reflect(s, B3Mirror(s.pos, s.N, reflect(-s.V, s.N), B3MirrorRough(s)));
}

// Light on smoke, dust and other things without a real surface
float3 B3VolumeLight(float3 pos, float3 n, float sun)
{
    B3_SRV(StructuredBuffer<B3Lamp>, b3Lamps, 7)
    B3_SRV(StructuredBuffer<uint>, b3LampIndices, 9)
    float3 r = B3Ambient(B3Field(pos, n), n, pos);
    r += gB3.sun_color.rgb * sun * (dot(n, gB3.sun_dir.xyz) * 0.25 + 0.35);
    uint2 range = B3LampRange(pos);
    uint count = min(range.y, 24u);
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        float3 L;
        float3 e = B3LampLight(b3Lamps[b3LampIndices[range.x + i]], pos, L);
        r += e * (dot(n, L) * 0.3 + 0.35);
    }
    return r;
}
)HLSL";

} // namespace turncoat::render::tchlsl
