#pragma once

namespace turncoat::render::dx12::shaders {

// ============================================================================
// DirectX 12 Ultimate — Shader Model 6.6 + Bindless + DXR 1.1 RayQuery HLSL
// Compiled at runtime with dxcompiler.dll (-HV 2021 -O3 -WX, zero warnings!)
// ============================================================================

inline constexpr const char* kDx12CommonHLSL = R"HLSL(
struct FrameCBData
{
    row_major float4x4 gView;
    row_major float4x4 gProj;
    row_major float4x4 gViewProj;
    row_major float4x4 gInvViewProj;
    row_major float4x4 gPrevViewProj;
    row_major float4x4 gInvProj;
    row_major float4x4 gViewProjUnjittered;
    row_major float4x4 gInvViewProjUnjittered;
    row_major float4x4 gPrevViewProjUnjittered;

    float4 gCamPosTime;      // xyz = camera world pos, w = time_sec
    float4 gCamFwdWater;     // xyz = camera forward, w = water_height
    float4 gSunDirIntensity; // xyz = normalized dir TOWARD sun, w = sun intensity
    float4 gSunColor;        // rgb = sun linear color, w = exposure
    float4 gSkyTop;          // rgb = zenith sky color, w = rt_enabled (1.0/0.0)
    float4 gSkyHorizon;      // rgb = horizon sky color, w = terrain_world_x
    float4 gFogColorStart;   // rgb = fog color, w = fog_start
    float4 gFogParams;       // x = fog_end, y = terrain_world_z, z = dust_intensity, w = aspect
    float4 gScreenSize;      // xy = width, height, zw = 1/width, 1/height
    float4 gAmbientWeather;  // rgb = explicit weather ambient (linear), w = blend weight
    float4 gThermalParams;   // x = flir_mode (0/1/2), y = tv_missile_cam (0/1), z = weather_id, w = frame_index
    float4 gCloudParams;     // x = cloud_bottom, y = cloud_top, z = coverage, w = density_scale
    float4 gCloudStyle;      // rgb = cloud_tint, w = taa_reset (1.0 = reset history)
    float4 gInjuryParams;    // x = injury_pink, y = injury_grey, z = player_alive, w = suppression
    float4 gCinemaParams;    // x = shockwave_uv.x, y = shockwave_uv.y, z = shockwave_rad, w = shockwave_int
    float4 gFxParams;        // x = heat_haze_str, y = 1 when the picture's alpha tells how new a pixel is (TC's particles), z = golden_warmth, w = bloom_int
    float4 gJitterParams;    // xy = cur_jitter_uv, zw = prev_jitter_uv

    // Bindless descriptor heap indices for shared G-Buffer / RT / Post textures!
    uint4 gBindlessA;        // x = albedo_srv, y = normal_srv, z = emissive_srv, w = depth_srv
    uint4 gBindlessB;        // x = rt_raw_srv, y = rt_raw_uav, z = rt_denoise_srv, w = rt_denoise_uav
    uint4 gBindlessC;        // x = rt_hist_srv, y = rt_refl_srv, z = rt_refl_uav, w = hdr_srv
    uint4 gBindlessD;        // x = hdr_uav, y = taa_hist_srv, z = taa_out_uav, w = ldr_uav
    uint4 gBindlessE;        // x = terrain_height_srv, y = terrain_color_srv, z = soldier_buf_srv, w = dust_buf_srv
    uint4 gBindlessF;        // x = terrain_detail_srv, y = rt_mat_lut_srv, z = gbuf_velocity_srv, w = prev_soldier_srv
    uint4 gBindlessG;        // x = rt_mat_lut_count, y = bone_palette_srv, z = prev_bone_palette_srv, w = soldier_skin_meta_srv
    float4 gSensorColors[8]; // flir_mode 3: infrared sight of a gun, from cold to hot
    float4 gOptions;         // x = exponent of the finished picture, 0 = none (BRIGHTNESS), y = 1: no ambient occlusion is wanted
};

ConstantBuffer<FrameCBData> gFrame : register(b0);

struct DynamicLightsCBData
{
    float4 gLightPosRad[32]; // xyz = world pos, w = inv_radius
    float4 gLightColInt[32]; // rgb = linear color, w = intensity
    uint   gLightCount;
    uint   gDustCount;
    float2 gPad;
};
ConstantBuffer<DynamicLightsCBData> gLights : register(b1);

// 16 DWORD (64-byte) root constants pushed per draw/dispatch!
struct DrawPushData
{
    uint   p0;
    uint   p1;
    uint   p2;
    uint   p3;
    float4 f0;
    float4 f1;
    float4 f2;
};
ConstantBuffer<DrawPushData> gPush : register(b2);

RaytracingAccelerationStructure gSceneTLAS : register(t0);

SamplerState SampLinearWrap()   { return SamplerDescriptorHeap[0]; }
SamplerState SampLinearClamp()  { return SamplerDescriptorHeap[1]; }
SamplerState SampPointClamp()   { return SamplerDescriptorHeap[2]; }
SamplerState SampAniso16xWrap() { return SamplerDescriptorHeap[3]; }
SamplerState SampAniso16xClamp(){ return SamplerDescriptorHeap[5]; }

static const float kPi = 3.14159265359;
static const float kTwoPi = 6.28318530718;

static const uint kMatDefault      = 0u;
static const uint kMatCarcMatte    = 1u;
static const uint kMatBareMetal    = 2u;
static const uint kMatClearcoat    = 3u;
static const uint kMatFoliage      = 4u;
static const uint kMatSoldierCloth = 5u;
static const uint kMatOpticGlass   = 6u;
static const uint kMatWood         = 7u;
static const uint kMatConcrete     = 8u;

float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float InterleavedGradientNoise(float2 pixel, float frame_idx)
{
    float2 p = pixel + float2(5.588238, 5.588238) * frac(frame_idx * 0.61803398875);
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

float ValueNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = Hash12(i + float2(0.0, 0.0));
    float b = Hash12(i + float2(1.0, 0.0));
    float c = Hash12(i + float2(0.0, 1.0));
    float d = Hash12(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float Fbm2D(float2 p)
{
    float sum = 0.0;
    float amp = 0.5;
    float2x2 rot = float2x2(0.80, -0.60, 0.60, 0.80);
    [unroll]
    for (int i = 0; i < 4; ++i) {
        sum += amp * ValueNoise2D(p);
        p = mul(p, rot) * 2.03 + float2(13.7, 29.3);
        amp *= 0.5;
    }
    return sum;
}

float3 ReconstructWorldPos(float2 uv, float depth)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 wp = mul(float4(ndc, depth, 1.0), gFrame.gInvViewProj);
    return wp.xyz / max(abs(wp.w), 1e-6);
}

// Do two neighbouring pixels lie on one surface, so that they can share their rays? (SHADOW QUALITY LOW and MEDIUM)
bool OnOneSurface(uint2 a, uint2 b)
{
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> nrmTex = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> emsTex = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    float da = depthTex.Load(int3(a, 0)), db = depthTex.Load(int3(b, 0));
    if (da >= 0.99999 || db >= 0.99999) return da >= 0.99999 && db >= 0.99999;
    if (abs(emsTex.Load(int3(a, 0)).w - emsTex.Load(int3(b, 0)).w) > 0.02) return false;
    float3 na = normalize(nrmTex.Load(int3(a, 0)).xyz * 2.0 - 1.0), nb = normalize(nrmTex.Load(int3(b, 0)).xyz * 2.0 - 1.0);
    float3 pa = ReconstructWorldPos((float2(a) + 0.5) * gFrame.gScreenSize.zw, da), pb = ReconstructWorldPos((float2(b) + 0.5) * gFrame.gScreenSize.zw, db);
    return dot(na, nb) > 0.7 && abs(dot(pb - pa, na)) < 0.01 + 0.003 * length(pa - gFrame.gCamPosTime.xyz);
}

float3 EvaluateSky(float3 dir)
{
    float3 d = normalize(dir);
    float up = saturate(d.y);
    float3 sky = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, pow(up, 0.58));

    // Rayleigh / Mie solar glow + crisp sun disc
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float cosTheta = max(dot(d, sunDir), 0.0);
    float mie = pow(cosTheta, 10.0) * 0.36 + pow(cosTheta, 128.0) * 1.45;
    float disc = smoothstep(0.99945, 0.99985, cosTheta) * 9.0;
    sky += gFrame.gSunColor.rgb * (mie + disc) * saturate(sunDir.y * 4.0 + 0.35);

    // Subtle below-horizon ocean/ground bounce
    if (d.y < 0.0) {
        float3 oceanRefl = gFrame.gSkyHorizon.rgb * float3(0.42, 0.54, 0.60);
        sky = lerp(gFrame.gSkyHorizon.rgb, oceanRefl, saturate(-d.y * 4.0));
    }
    return sky;
}

// Turncoat / Cook-Torrance GGX PBR BRDF
float3 EvalDirectPBR(float3 N, float3 V, float3 L, float3 albedo, float metallic, float roughness, float3 radiance)
{
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 1e-4) return float3(0.0, 0.0, 0.0);

    float3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float a = max(roughness * roughness, 0.002);
    float a2 = a * a;
    float denom = (NdotH * NdotH * (a2 - 1.0) + 1.0);
    float D = a2 / max(kPi * denom * denom, 1e-6);

    float k = (roughness + 1.0);
    k = (k * k) * 0.125;
    float gV = NdotV / (NdotV * (1.0 - k) + k);
    float gL = NdotL / (NdotL * (1.0 - k) + k);
    float G = gV * gL;

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 F = F0 + (1.0 - F0) * pow(1.0 - HdotV, 5.0);

    float3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metallic);
    return (kD * albedo / kPi + spec) * radiance * NdotL;
}

float EvalClearcoatGGX(float3 N, float3 V, float3 L, float rough)
{
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 1e-4) return 0.0;
    float3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);
    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float denom = (NdotH * NdotH * (a2 - 1.0) + 1.0);
    float D = a2 / max(kPi * denom * denom, 1e-6);
    float k = (rough + 1.0);
    k = (k * k) * 0.125;
    float G = (NdotV / (NdotV * (1.0 - k) + k)) * (NdotL / (NdotL * (1.0 - k) + k));
    float F = 0.04 + 0.96 * pow(1.0 - HdotV, 5.0);
    return min((D * G * F) / max(4.0 * NdotV * NdotL, 1e-4), 8.0) * NdotL;
}

float3 ACESFilm(float3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 LinearToSRGB(float3 c)
{
    c = max(c, 0.0);
    return pow(c, 1.0 / 2.2);
}

void BuildOrthonormalBasis(float3 n, out float3 t, out float3 b)
{
    float3 up = (abs(n.y) < 0.98) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

float2 OctEncode(float3 n)
{
    float l1 = abs(n.x) + abs(n.y) + abs(n.z);
    n = (l1 > 1e-6) ? (n / l1) : float3(0.0, 1.0, 0.0);
    if (n.z < 0.0) {
        float2 s = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * s;
    }
    return n.xy;
}

float3 OctDecode(float2 f)
{
    float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.x += (n.x >= 0.0) ? -t : t;
    n.y += (n.y >= 0.0) ? -t : t;
    return normalize(n);
}

float3 EnvBRDFApprox(float3 F0, float roughness, float NdotV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4( 1.0,  0.0425,  1.04, -0.04);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    return max(F0 * AB.x + AB.y, 0.0);
}

float3 EvaluateSkyIBL(float3 R, float3 N, float roughness)
{
    float3 dir = normalize(lerp(R, N, roughness * roughness * 0.65));
    float up = saturate(dir.y);
    float3 zenith = gFrame.gSkyTop.rgb;
    float3 horiz = gFrame.gSkyHorizon.rgb;
    float3 ground = horiz * float3(0.32, 0.34, 0.32);
    float3 skyEnv = (dir.y >= 0.0)
        ? lerp(horiz, zenith, pow(up, lerp(0.58, 0.95, roughness)))
        : lerp(horiz, ground, saturate(-dir.y * 3.0));
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float cosTheta = max(dot(dir, sunDir), 0.0);
    float specExp = lerp(128.0, 4.0, saturate(roughness * 1.15));
    float lobe = pow(cosTheta, specExp) * lerp(1.35, 0.18, roughness);
    skyEnv += gFrame.gSunColor.rgb * lobe * saturate(sunDir.y * 4.0 + 0.35);
    return skyEnv;
}

struct RtMaterialLutEntry
{
    float4 albedo_rough;   // rgb = linear average albedo, a = roughness
    float4 emissive_flags; // rgb = emissive radiance, a = metallic
};

float3 DecodeHitBounceAlbedo(uint inst_id, uint geom_idx, float3 hit_wpos)
{
    if (inst_id == 0x00FFFFFFu) {
        if (gFrame.gBindlessE.y != 0u && gFrame.gBindlessE.y != 0xFFFFFFFFu) {
            float worldX = max(gFrame.gSkyHorizon.w, 64.0);
            float worldZ = max(gFrame.gFogParams.y, 64.0);
            float2 tuv = saturate(float2(hit_wpos.x / worldX + 0.5, 0.5 + hit_wpos.z / worldZ));
            Texture2D<float4> cmap = ResourceDescriptorHeap[gFrame.gBindlessE.y];
            float3 col = cmap.SampleLevel(SampLinearClamp(), tuv, 0).rgb;
            return pow(max(col, 0.001), 2.2);
        }
        return float3(0.58, 0.52, 0.39);
    }
    uint lutCount = gFrame.gBindlessG.x;
    if (gFrame.gBindlessF.y != 0u && gFrame.gBindlessF.y != 0xFFFFFFFFu && lutCount > 0u) {
        StructuredBuffer<RtMaterialLutEntry> lut = ResourceDescriptorHeap[gFrame.gBindlessF.y];
        uint idx = min(inst_id + geom_idx, lutCount - 1u);
        return max(lut[idx].albedo_rough.rgb, 0.01);
    }
    uint cls = inst_id & 0x7u;
    if (cls == 0u) return float3(0.58, 0.52, 0.39);
    if (cls == 1u) return float3(0.62, 0.53, 0.42);
    if (cls == 2u) return float3(0.36, 0.38, 0.36);
    if (cls == 3u) return float3(0.24, 0.38, 0.18);
    return float3(0.48, 0.46, 0.42);
}

float3 DecodeHitEmissive(uint inst_id, uint geom_idx)
{
    if (inst_id == 0x00FFFFFFu) return float3(0.0, 0.0, 0.0);
    uint lutCount = gFrame.gBindlessG.x;
    if (gFrame.gBindlessF.y != 0u && gFrame.gBindlessF.y != 0xFFFFFFFFu && lutCount > 0u) {
        StructuredBuffer<RtMaterialLutEntry> lut = ResourceDescriptorHeap[gFrame.gBindlessF.y];
        uint idx = min(inst_id + geom_idx, lutCount - 1u);
        return lut[idx].emissive_flags.rgb;
    }
    return float3(0.0, 0.0, 0.0);
}
)HLSL";

// ============================================================================
// G-Buffer World Geometry Shaders (Terrain, Bindless StaticMesh/Vehicle, Soldiers)
// ============================================================================
inline constexpr const char* kDx12GeometryHLSL = R"HLSL(
struct GBufferOut
{
    float4 albedo_metallic  : SV_Target0;
    float4 normal_roughness : SV_Target1;
    float4 emissive_flags   : SV_Target2;
    float4 velocity_geomN   : SV_Target3; // rg = prevUV - curUV, ba = OctEncode(geomN)
};

float2 ComputeMotionVel(float4 curUnjit, float4 prevUnjit)
{
    if (curUnjit.w <= 0.02 || prevUnjit.w <= 0.02) return float2(0.0, 0.0);
    float2 curNdc  = curUnjit.xy / curUnjit.w;
    float2 prevNdc = prevUnjit.xy / prevUnjit.w;
    float2 curUV   = float2(curNdc.x * 0.5 + 0.5, 0.5 - curNdc.y * 0.5);
    float2 prevUV  = float2(prevNdc.x * 0.5 + 0.5, 0.5 - prevNdc.y * 0.5);
    return prevUV - curUV;
}

// --- 1. Terrain Heightfield (with TC2 colormap + detail_tex + biome strata + wet shoreline) ---
struct TerrainVSIn
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct TerrainPSIn
{
    float4 sv_pos     : SV_Position;
    float3 wpos       : TEXCOORD0;
    float3 wnrm       : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float4 cur_unjit  : TEXCOORD3;
    float4 prev_unjit : TEXCOORD4;
};

TerrainPSIn TerrainVS(TerrainVSIn inp)
{
    TerrainPSIn o;
    o.wpos = inp.pos;
    o.wnrm = normalize(inp.normal);
    o.uv = inp.uv;
    float4 wp = float4(inp.pos, 1.0);
    o.sv_pos     = mul(wp, gFrame.gViewProj);
    o.cur_unjit  = mul(wp, gFrame.gViewProjUnjittered);
    o.prev_unjit = mul(wp, gFrame.gPrevViewProjUnjittered);
    return o;
}

float SampleTerrainMicroHeightDx12(float2 wp, float3 wpos, float3 N, float sandW, float grassW, float rockW, float roadW)
{
    float2x2 rot1 = float2x2(0.80, -0.60, 0.60, 0.80);
    float2x2 rot2 = float2x2(0.54,  0.84, -0.84, 0.54);
    float2 wp1 = mul(wp, rot1);
    float2 wp2 = mul(wp, rot2);
    float hSand = sin(wp.x * 2.8 + wp.y * 1.45 + ValueNoise2D(wp1 * 0.22) * 3.5) * 0.52
                + ValueNoise2D(wp1 * 3.8) * 0.28 + ValueNoise2D(wp2 * 9.5) * 0.20;
    float hGrass = ValueNoise2D(wp1 * 2.8) * 0.45 + ValueNoise2D(wp2 * 7.8) * 0.35 + ValueNoise2D(wp1 * 19.0) * 0.20;
    float3 triW = pow(max(abs(N), 0.0), 4.0);
    triW /= max(triW.x + triW.y + triW.z, 1e-4);
    float strataZY = sin(wpos.y * 3.1 + ValueNoise2D(wpos.zy * 0.35) * 2.4) * 0.35 + ValueNoise2D(float2(wpos.z * 0.42, wpos.y * 2.1)) * 0.40;
    float strataXY = sin(wpos.y * 3.1 + ValueNoise2D(wpos.xy * 0.35) * 2.4) * 0.35 + ValueNoise2D(float2(wpos.x * 0.42, wpos.y * 2.1)) * 0.40;
    float strataXZ = ValueNoise2D(wpos.xz * 0.95) * 0.55 + ValueNoise2D(wpos.xz * 3.2) * 0.45;
    float hRock = strataZY * triW.x + strataXZ * triW.y + strataXY * triW.z;
    float hRoad = ValueNoise2D(wp1 * 5.5) * 0.55 + ValueNoise2D(wp2 * 15.0) * 0.45;
    float totalW = max(sandW + grassW + rockW + roadW, 1e-4);
    return (hSand * sandW + hGrass * grassW + hRock * rockW + hRoad * roadW) / totalW;
}

GBufferOut TerrainPS(TerrainPSIn inp)
{
    GBufferOut o;
    float3 geomN = normalize(inp.wnrm);
    float3 N = geomN;
    float waterH = gFrame.gCamFwdWater.w;

    float3 baseSrgb = float3(0.66, 0.64, 0.56);
    if (gFrame.gBindlessE.y != 0u && gFrame.gBindlessE.y != 0xFFFFFFFFu) {
        Texture2D<float4> cmap = ResourceDescriptorHeap[gFrame.gBindlessE.y];
        baseSrgb = cmap.Sample(SampAniso16xClamp(), inp.uv).rgb;
    }
    float3 albedo = pow(max(baseSrgb, 0.001), 2.2);

    float2 wp = inp.wpos.xz;
    float dist = length(inp.wpos - gFrame.gCamPosTime.xyz);
    float nearFade = saturate(1.0 - (dist - 12.0) / 210.0);
    float midFade  = saturate(1.0 - (dist - 40.0) / 520.0);
    float closeFade = 1.0 - smoothstep(4.0, 44.0, dist);

    // Dual-scale real TC2 terrain detail_tex (kills low-res colormap blur!)
    float4 detNear = float4(0.5, 0.5, 0.5, 1.0);
    float4 detMid  = float4(0.5, 0.5, 0.5, 1.0);
    if (gFrame.gBindlessF.x != 0u && gFrame.gBindlessF.x != 0xFFFFFFFFu) {
        Texture2D<float4> dtex = ResourceDescriptorHeap[gFrame.gBindlessF.x];
        detNear = dtex.Sample(SampAniso16xWrap(), wp * 0.32);
        detMid  = dtex.Sample(SampAniso16xWrap(), wp * 0.068 + float2(0.37, 0.61));
    }
    float detLumaNear = dot(detNear.rgb, float3(0.30, 0.59, 0.11));
    float detLumaMid  = dot(detMid.rgb,  float3(0.30, 0.59, 0.11));
    float detFactor   = lerp(detLumaMid, detLumaNear, 0.60);

    // Biome & material classification from slope, elevation & colormap hue
    float slope = 1.0 - saturate(N.y);
    float aboveWater = inp.wpos.y - waterH;
    float maxC = max(baseSrgb.r, max(baseSrgb.g, baseSrgb.b));
    float minC = min(baseSrgb.r, min(baseSrgb.g, baseSrgb.b));
    float sat  = (maxC - minC) / max(maxC, 0.05);

    float rockW  = smoothstep(0.14, 0.34, slope);
    float roadW  = saturate((1.0 - smoothstep(0.06, 0.22, sat)) * (1.0 - rockW) * smoothstep(1.2, 3.0, aboveWater));
    float grassW = saturate(smoothstep(-0.02, 0.09, baseSrgb.g - baseSrgb.r * 0.92) * (1.0 - rockW) * (1.0 - roadW * 0.8) * smoothstep(1.0, 3.6, aboveWater));
    float sandW  = saturate(1.0 - max(rockW, max(roadW, grassW)));

    float2x2 rot1 = float2x2(0.80, -0.60, 0.60, 0.80);
    float2x2 rot2 = float2x2(0.54,  0.84, -0.84, 0.54);
    float2 wp1 = mul(wp, rot1);
    float2 wp2 = mul(wp, rot2);
    float macroVar  = Fbm2D(wp * 0.045) - 0.5;
    float fineGrain = ValueNoise2D(wp1 * 3.6) - 0.5;
    float microGrit = (ValueNoise2D(wp2 * 11.5) * 0.55 + ValueNoise2D(wp1 * 27.0) * 0.45) - 0.5;

    // Sand
    float warp = ValueNoise2D(wp1 * 0.22) * 3.5;
    float ripple = sin(wp.x * 2.8 + wp.y * 1.45 + warp) * 0.5 + 0.5;
    float3 sandMod = albedo * (0.84 + ripple * 0.22 + fineGrain * 0.28 + microGrit * 0.22 * closeFade) * lerp(0.74, 1.26, detFactor);
    // Grass / Turf
    float soilCrevice = smoothstep(0.28, 0.62, ValueNoise2D(wp * 2.6 + float2(5.1, 8.7)));
    float3 soilDark  = albedo * float3(0.48, 0.44, 0.34);
    float3 turfDark  = albedo * float3(0.60, 0.78, 0.48);
    float3 turfLight = albedo * float3(1.16, 1.26, 0.86);
    float3 grassMod  = lerp(turfDark, turfLight, saturate(detFactor * 0.78 + macroVar * 0.72 + 0.34));
    grassMod = lerp(soilDark, grassMod, lerp(0.62, 1.0, soilCrevice));
    grassMod *= (1.0 + fineGrain * 0.32 * nearFade + microGrit * 0.20 * closeFade);
    // Stratified rock cliffs
    float3 rockTriW = pow(max(abs(N), 0.0), 4.0);
    rockTriW /= max(rockTriW.x + rockTriW.y + rockTriW.z, 1e-4);
    float strataWarp = ValueNoise2D(wp * 0.16) * 2.8 + ValueNoise2D(wp * 0.52) * 0.65;
    float strataVal = saturate(sin(inp.wpos.y * 2.9 + strataWarp) * 0.34 + sin(inp.wpos.y * 7.4 + strataWarp * 1.65) * 0.16 + 0.5);
    float creviceZY = pow(saturate(1.0 - abs(ValueNoise2D(inp.wpos.zy * 1.35 + float2(3.7, 8.1)) * 2.0 - 1.0)), 3.2);
    float creviceXY = pow(saturate(1.0 - abs(ValueNoise2D(inp.wpos.xy * 1.35 + float2(9.2, 4.4)) * 2.0 - 1.0)), 3.2);
    float creviceXZ = pow(saturate(1.0 - abs(ValueNoise2D(inp.wpos.xz * 1.10) * 2.0 - 1.0)), 3.2);
    float rockCrevice = saturate(creviceZY * rockTriW.x + creviceXZ * rockTriW.y + creviceXY * rockTriW.z);
    float3 rockWarm = lerp(albedo * 0.78, float3(0.24, 0.20, 0.16), 0.45);
    float3 rockCool = lerp(albedo * 0.56, float3(0.13, 0.14, 0.15), 0.55);
    float3 rockMod  = lerp(rockCool, rockWarm, strataVal) * (0.64 + strataVal * 0.48) * lerp(0.70, 1.34, detFactor);
    rockMod *= lerp(1.0, 0.52, rockCrevice * 0.78);
    // Road / asphalt
    float3 roadMod = albedo * lerp(0.74, 1.26, detLumaNear) * (1.0 + fineGrain * 0.28 + macroVar * 0.18 + microGrit * 0.28 * closeFade);

    float wSum = max(sandW + grassW + rockW + roadW, 1e-4);
    float3 detailedAlbedo = (sandMod * sandW + grassMod * grassW + rockMod * rockW + roadMod * roadW) / wSum;
    albedo = lerp(albedo * (1.0 + (detLumaMid - 0.5) * 0.32 * midFade), detailedAlbedo, saturate(midFade * 0.90 + nearFade * 0.10));

    // Detail normal gradients + analytical micro-height
    float eps = 0.085;
    float h0 = SampleTerrainMicroHeightDx12(wp, inp.wpos, N, sandW, grassW, rockW, roadW);
    float hx = SampleTerrainMicroHeightDx12(wp + float2(eps, 0.0), inp.wpos + float3(eps, 0.0, 0.0), N, sandW, grassW, rockW, roadW);
    float hz = SampleTerrainMicroHeightDx12(wp + float2(0.0, eps), inp.wpos + float3(0.0, 0.0, eps), N, sandW, grassW, rockW, roadW);
    float bumpAmp = lerp(0.68, 2.05, rockW) * nearFade + 0.30 * closeFade + lerp(0.18, 0.44, rockW) * midFade;
    float gradScale = lerp(0.85, 1.45, rockW);
    float3 detailGrad = float3((h0 - hx) * gradScale + (detNear.r - 0.5) * 0.40, 0.0, (h0 - hz) * gradScale + (detNear.g - 0.5) * 0.40);
    N = normalize(N + detailGrad * bumpAmp);

    // Glistening wet shoreline swash zone (roughness 0.12..0.18)
    float washFbm = ValueNoise2D(wp * 0.22 + float2(3.1, 7.4)) * 0.65 + ValueNoise2D(wp * 0.68) * 0.35;
    float waveWash = sin(gFrame.gCamPosTime.w * 1.4 + washFbm * 4.2 + wp.x * 0.06 + wp.y * 0.05) * 0.24;
    float swashTop = 1.15 + waveWash + (washFbm - 0.5) * 0.30;
    float wetBand = 1.0 - smoothstep(0.04, swashTop, aboveWater);
    float wetMask = saturate(wetBand * smoothstep(-0.35, -0.05, aboveWater));
    float submergedMask = 1.0 - smoothstep(-0.20, 0.04, aboveWater);
    float totalWet = saturate(max(wetMask, submergedMask));

    albedo = lerp(albedo, pow(max(albedo, 0.0), 1.14) * 0.54, totalWet);
    N = normalize(lerp(N, geomN, wetMask * 0.62));

    float wetRough = lerp(0.18, 0.12, smoothstep(0.35, 0.95, wetMask));
    float dryRough = lerp(lerp(0.88, 0.58, roadW), 0.78, rockW);
    float roughness = lerp(dryRough, wetRough, wetMask);

    o.albedo_metallic  = float4(saturate(albedo), 0.0);
    o.normal_roughness = float4(N * 0.5 + 0.5, roughness);
    o.emissive_flags   = float4(0.0, 0.0, 0.0, 0.0);
    if (B3On()) o.emissive_flags.rgb = -saturate(albedo) * B3Ambient(B3Ground(inp.wpos, N), N, inp.wpos) - 1e-5;
    o.velocity_geomN   = float4(ComputeMotionVel(inp.cur_unjit, inp.prev_unjit), OctEncode(geomN));
    return o;
}
)HLSL" R"HLSL(
// --- 2. Bindless StaticMesh / Vehicle / 1P Viewmodel & Cockpit ---
struct GpuObjectDraw
{
    row_major float4x4 world;
    row_major float4x4 prev_world;
    float4 color_tint;   // rgb = tint, a = alpha / damage_frac
    float4 mat_params;   // x = roughness, y = metallic, z = alpha_cutoff, w = flags
    uint4  tex_indices;  // x = albedo_srv, y = detail_srv, z = detail_normal_srv, w = extra
    uint4  skin_data;    // x = palette_offset, y = prev_palette_offset, z = bone_count, w = 1 for skinned; for the level 1 + number of its baked light, top bit: x,y = lost pieces
};

struct MeshVertexGpu
{
    float3 pos;
    float3 normal;
    float2 uv;
    float4 tangent;
};

struct BoneMatGpu
{
    float4 r0;
    float4 r1;
    float4 r2;
    float4 r3;
};

void ApplySkinningLBS(
    uint paletteSrvIdx,
    uint palOffset,
    uint boneCount,
    uint4 boneIdx,
    float4 boneW,
    inout float3 pos,
    inout float3 nrm,
    inout float3 tanXyz)
{
    if (boneCount == 0u || palOffset == 0xFFFFFFFFu || paletteSrvIdx == 0u || paletteSrvIdx == 0xFFFFFFFFu) {
        return;
    }
    float wSum = boneW.x + boneW.y + boneW.z + boneW.w;
    if (wSum <= 1e-5) {
        return;
    }
    float4 w = boneW / wSum;
    StructuredBuffer<BoneMatGpu> pal = ResourceDescriptorHeap[paletteSrvIdx];
    BoneMatGpu b0 = pal[palOffset + min(boneIdx.x, boneCount - 1u)];
    BoneMatGpu b1 = pal[palOffset + min(boneIdx.y, boneCount - 1u)];
    BoneMatGpu b2 = pal[palOffset + min(boneIdx.z, boneCount - 1u)];
    BoneMatGpu b3 = pal[palOffset + min(boneIdx.w, boneCount - 1u)];
    float4 r0 = b0.r0 * w.x + b1.r0 * w.y + b2.r0 * w.z + b3.r0 * w.w;
    float4 r1 = b0.r1 * w.x + b1.r1 * w.y + b2.r1 * w.z + b3.r1 * w.w;
    float4 r2 = b0.r2 * w.x + b1.r2 * w.y + b2.r2 * w.z + b3.r2 * w.w;
    float4 r3 = b0.r3 * w.x + b1.r3 * w.y + b2.r3 * w.z + b3.r3 * w.w;
    pos = float3(
        pos.x * r0.x + pos.y * r1.x + pos.z * r2.x + r3.x,
        pos.x * r0.y + pos.y * r1.y + pos.z * r2.y + r3.y,
        pos.x * r0.z + pos.y * r1.z + pos.z * r2.z + r3.z);
    float3 sn = float3(
        nrm.x * r0.x + nrm.y * r1.x + nrm.z * r2.x,
        nrm.x * r0.y + nrm.y * r1.y + nrm.z * r2.y,
        nrm.x * r0.z + nrm.y * r1.z + nrm.z * r2.z);
    float sn2 = dot(sn, sn);
    nrm = (sn2 > 1e-8) ? (sn * rsqrt(sn2)) : nrm;
    float3 st = float3(
        tanXyz.x * r0.x + tanXyz.y * r1.x + tanXyz.z * r2.x,
        tanXyz.x * r0.y + tanXyz.y * r1.y + tanXyz.z * r2.y,
        tanXyz.x * r0.z + tanXyz.y * r1.z + tanXyz.z * r2.z);
    float st2 = dot(st, st);
    tanXyz = (st2 > 1e-8) ? (st * rsqrt(st2)) : tanXyz;
}

// The picture of a track runs along its links: how far stands in the last column of its bones (VehicleRigs)
float2 TrackSlide(uint paletteSrvIdx, uint palOffset, uint boneCount, uint bone)
{
    StructuredBuffer<BoneMatGpu> pal = ResourceDescriptorHeap[paletteSrvIdx];
    BoneMatGpu b = pal[palOffset + min(bone, boneCount - 1u)];
    return float2(b.r1.w, b.r2.w);
}

struct MeshVSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 tangent : TANGENT; // xy = uv1 detail coords, z = normal_flag / uv_scale, w = valid_uv1 (>1.5)
#ifdef SKINNED
    uint4  boneIndices : BONEINDICES;
    float4 boneWeights : BONEWEIGHTS;
#endif
};

struct MeshPSIn
{
    float4 sv_pos     : SV_Position;
    float3 wpos       : TEXCOORD0;
    float3 wnrm       : TEXCOORD1;
    float2 uv0        : TEXCOORD2;
    float4 uv1_meta   : TEXCOORD3;
    nointerpolation uint obj_idx : TEXCOORD4;
    float4 cur_unjit  : TEXCOORD5;
    float4 prev_unjit : TEXCOORD6;
#ifdef WEARS
    float3 corner     : TEXCOORD7;
#endif
};

// People of TC maps have a colour at every corner, see PackCornerColor
float3 CornerColor(float packed)
{
    uint c = (uint)packed;
    return float3(c & 255u, (c >> 8) & 255u, c >> 16) / 255.0;
}

MeshPSIn StaticMeshVS(MeshVSIn inp, uint inst_id : SV_InstanceID)
{
    // gPush.p0 = object_buf_srv, gPush.p1 = base_obj_offset
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    uint oi = gPush.p1 + inst_id;
    GpuObjectDraw obj = objs[oi];

    float3 localPos = inp.pos;
    float3 localNrm = inp.normal;
    float4 uv1Meta  = inp.tangent;
    float3 prevLocalPos = inp.pos;
#ifdef SKINNED
    if (obj.skin_data.z > 0u && obj.skin_data.x != 0xFFFFFFFFu && gFrame.gBindlessG.y != 0u && gFrame.gBindlessG.y != 0xFFFFFFFFu) {
        float3 localTan = uv1Meta.xyz;
        ApplySkinningLBS(gFrame.gBindlessG.y, obj.skin_data.x, obj.skin_data.z, inp.boneIndices, inp.boneWeights, localPos, localNrm, localTan);
        inp.uv += TrackSlide(gFrame.gBindlessG.y, obj.skin_data.x, obj.skin_data.z, inp.boneIndices.x);
#ifndef WEARS
        uv1Meta.xyz = localTan;
#endif
        bool usePrevPal = (obj.skin_data.y != 0xFFFFFFFFu && gFrame.gBindlessG.z != 0u && gFrame.gBindlessG.z != 0xFFFFFFFFu && gFrame.gCloudStyle.w < 0.5);
        uint prevPalSrv = usePrevPal ? gFrame.gBindlessG.z : gFrame.gBindlessG.y;
        uint prevPalOfs = usePrevPal ? obj.skin_data.y : obj.skin_data.x;
        float3 prevNrm = inp.normal;
        float3 prevTan = inp.tangent.xyz;
        ApplySkinningLBS(prevPalSrv, prevPalOfs, obj.skin_data.z, inp.boneIndices, inp.boneWeights, prevLocalPos, prevNrm, prevTan);
    }
#endif
    float flags = obj.mat_params.w;

    // Gentle tropical wind sway for palms/foliage. 1.25 = on a TC level, where the matrix of a tree leans (LeanInWind)
    if (flags > 0.5 && flags < 1.2 && localPos.y > 0.4) {
        float t = gFrame.gCamPosTime.w;
        float tPrev = t - (1.0 / 60.0);
        float swayAmp = saturate((localPos.y - 0.4) * 0.06) * 0.22;
        float phase = t * 1.05 + obj.world[3][0] * 0.07 + obj.world[3][2] * 0.09;
        float phasePrev = tPrev * 1.05 + obj.prev_world[3][0] * 0.07 + obj.prev_world[3][2] * 0.09;
        localPos.x += sin(phase) * swayAmp;
        localPos.z += cos(phase * 0.85) * swayAmp * 0.75;
        prevLocalPos.x += sin(phasePrev) * swayAmp;
        prevLocalPos.z += cos(phasePrev * 0.85) * swayAmp * 0.75;
    }

    float4 wp = mul(float4(localPos, 1.0), obj.world);
    float4 prev_wp = mul(float4(prevLocalPos, 1.0), obj.prev_world);
    float3 wn = normalize(mul(float4(localNrm, 0.0), obj.world).xyz);

    MeshPSIn o;
    o.wpos = wp.xyz;
    o.wnrm = wn;
    o.uv0 = inp.uv;
    if (uv1Meta.w < -1.5 && frac(-uv1Meta.w) > 0.1) uv1Meta.w = 2.0; // a piece and a quarter: see CutTc2Houses
    o.uv1_meta = uv1Meta;
#ifdef WEARS
    o.corner = CornerColor(uv1Meta.z);
#endif
    o.obj_idx = oi;
    o.sv_pos     = mul(wp, gFrame.gViewProj);
    o.cur_unjit  = mul(wp, gFrame.gViewProjUnjittered);
    o.prev_unjit = mul(prev_wp, gFrame.gPrevViewProjUnjittered);
    // TC objects break piece by piece: a vertex knows its piece (tangent.w), skin_data.xy holds the pieces that are gone
    if (obj.skin_data.z == 0u && (obj.skin_data.w & 0x80000000u) != 0u) {
        uint piece = (inp.tangent.w < -1.5) ? (uint)(-inp.tangent.w - 1.5) : 63u;
        uint gone = (piece < 32u) ? obj.skin_data.x : obj.skin_data.y;
        if (((gone >> (piece & 31u)) & 1u) != 0u) o.sv_pos = float4(2.0, 2.0, 2.0, 1.0);
    }
    return o;
}

)HLSL" R"HLSL(
// MaterialClass constants in kDx12GeometryHLSL for G-Buffer tag routing:
// CarcMatte, BareMetal, Clearcoat, Foliage, SoldierCloth, OpticGlass, Wood, Concrete
static const uint kGeomMatDefault      = 0u;
static const uint kGeomMatCarcMatte    = 1u;
static const uint kGeomMatBareMetal    = 2u;
static const uint kGeomMatClearcoat    = 3u;
static const uint kGeomMatFoliage      = 4u;
static const uint kGeomMatSoldierCloth = 5u;
static const uint kGeomMatOpticGlass   = 6u;
static const uint kGeomMatWood         = 7u;
static const uint kGeomMatConcrete     = 8u;
static const uint kGeomMatPainted      = 10u; // TC's vehicles
static const float kPaintOnTc2         = 1.6; // TC2's sun and sky are made for its own coats, which are that much brighter

float EncodeMatClassSurfTag(uint matClass, float flags)
{
    if (flags >= 3.5 && flags < 5.5) return 0.95; // 1P weapon/cockpit overlay (must stay > 0.90)
    if (matClass == kGeomMatPainted)      return 0.18; // treated like CarcMatte, but for its light from all around
    if (matClass == kGeomMatCarcMatte)    return 0.20;
    if (matClass == kGeomMatBareMetal)    return 0.30;
    if (matClass == kGeomMatClearcoat)    return 0.40;
    if (matClass == kGeomMatFoliage)      return 0.50;
    if (matClass == kGeomMatSoldierCloth) return 0.60;
    if (matClass == kGeomMatWood)         return 0.70;
    if (matClass == kGeomMatConcrete)     return 0.80;
    if (flags >= 1.5 && flags < 2.5)      return 0.20; // Vehicle default -> CarcMatte
    if (flags > 0.5 && flags < 1.5)       return 0.50; // Foliage static placement
    return 0.10;
}

// Baked light on a piece of a TC level: from its light texture where it has one, else from the light field
float4 B3BakedOn(GpuObjectDraw obj, float4 uv1_meta, float3 pos, float3 n)
{
    uint light = obj.skin_data.z == 0u ? (obj.skin_data.w & 0x7FFFFFFFu) : 0u;
    if (light != 0u && uv1_meta.z < -2.5) {
        float4 baked = B3Lightmap(light - 1u, uv1_meta.xy, n);
        if (baked.a >= 0.0) return baked;
    }
    return B3Field(pos, n);
}

GBufferOut StaticMeshPS(MeshPSIn inp, bool isFrontFace : SV_IsFrontFace)
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    GpuObjectDraw obj = objs[inp.obj_idx];

    // Per-submesh bindless textures & PBR overrides pushed in gPush (supports multi-material TC2/TC meshes!)
    uint matFlags = asuint(gPush.f2.y);
    bool perSubmeshPush = (matFlags & 0x10000u) != 0u;
    uint albedoSrv = (gPush.p2 != 0u || perSubmeshPush) ? gPush.p2 : obj.tex_indices.x;
    uint detailSrv = (gPush.p3 != 0u || perSubmeshPush) ? gPush.p3 : obj.tex_indices.y;
    uint detailNrmSrv = asuint(gPush.f0.w);
    if (detailNrmSrv == 0u && !perSubmeshPush) detailNrmSrv = obj.tex_indices.z;
    uint specSrv = asuint(gPush.f2.x);
    if (specSrv == 0u && !perSubmeshPush) specSrv = obj.tex_indices.w;
    uint matClass = (matFlags & 0xFFu);
    bool isBc5 = (matFlags & 0x100u) != 0u;
    bool useNormUv1 = (matFlags & 0x200u) != 0u;
    bool specIsBc4 = (matFlags & 0x4000u) != 0u;
    float roughScale = (gPush.f2.z > 0.01) ? gPush.f2.z : 1.0;
    float metalScale = saturate(gPush.f2.w);

    float3 albedo = obj.color_tint.rgb * gPush.f1.rgb;
    float alpha = 1.0;
    float alphaCut = max(gPush.f0.z, obj.mat_params.z);
    float flags = obj.mat_params.w;
    bool isTcWeapon = (flags >= 4.5);
    bool isOwnCloth = (flags > 5.1 && flags < 5.4); // the player's own sleeves and gloves
    bool isTcVehicle = (flags >= 1.5 && flags < 2.5);
    bool cutoutUsesDetailAlpha = (matFlags & 0x20000u) != 0u;

    float3 geomN = normalize(isFrontFace ? inp.wnrm : -inp.wnrm);
    float3 N = geomN;
    float roughness = clamp(gPush.f0.x > 0.001 ? gPush.f0.x : obj.mat_params.x, 0.05, 0.98);
    float metallic = clamp(gPush.f0.y >= 0.0 ? gPush.f0.y : obj.mat_params.y, 0.0, 1.0);
    float3 emissive = float3(0.0, 0.0, 0.0);

    bool hasDetailUV = (inp.uv1_meta.z > 1.5 || inp.uv1_meta.w > 1.5);
    float2 uv1 = hasDetailUV ? inp.uv1_meta.xy : (inp.uv0 * 4.0);
    float2 duv1Dx = ddx(uv1);
    float2 duv1Dy = ddy(uv1);
    float4 detSamplePre = float4(1.0, 1.0, 1.0, 1.0);
    float detTexelsPerPx = 0.0;
    bool hasDetTex = (!isTcWeapon && !isTcVehicle && detailSrv != 0u && detailSrv != 0xFFFFFFFFu);
    if (hasDetTex) {
        Texture2D<float4> detTexPre = ResourceDescriptorHeap[detailSrv];
        uint dw = 1u, dh = 1u;
        detTexPre.GetDimensions(dw, dh);
        float2 uvScale = float2((float)dw, (float)dh);
        detTexelsPerPx = max(length(duv1Dx * uvScale), length(duv1Dy * uvScale));
        if (cutoutUsesDetailAlpha && alphaCut > 0.01 && detTexelsPerPx > 1.5) {
            float mipBias = saturate((detTexelsPerPx - 1.5) * 0.40) * 1.25;
            detSamplePre = detTexPre.SampleBias(SampLinearWrap(), uv1, mipBias);
        } else {
            detSamplePre = detTexPre.Sample(SampAniso16xWrap(), uv1);
        }
    }

    if (albedoSrv != 0u && albedoSrv != 0xFFFFFFFFu) {
        Texture2D<float4> baseTex = ResourceDescriptorHeap[albedoSrv];
        float4 s = baseTex.Sample(SampAniso16xWrap(), inp.uv0);
        alpha = (cutoutUsesDetailAlpha && hasDetTex) ? detSamplePre.a : s.a;
        if (alphaCut > 0.01 && alpha < alphaCut) {
            discard;
        }
        if (isTcWeapon) {
            float3 lifted = (isOwnCloth || matClass == 11u) ? pow(max(s.rgb, 0.001), 2.2) : pow(max(s.rgb, 0.002), 1.80) * 1.22;
            albedo *= lifted;
        } else {
            albedo *= pow(max(s.rgb, 0.001), 2.2);
        }
    } else if (cutoutUsesDetailAlpha && hasDetTex) {
        alpha = detSamplePre.a;
        if (alphaCut > 0.01 && alpha < alphaCut) {
            discard;
        }
    }

    if (isTcWeapon && matClass == 11u && specSrv != 0u && specSrv != 0xFFFFFFFFu) {
        // Our own guns (MaterialClass::OwnPictures): everything about them is in their pictures
        Texture2D<float4> sayTex = ResourceDescriptorHeap[specSrv];
        float3 say = sayTex.Sample(SampAniso16xWrap(), inp.uv0).rgb; // open to the light, rough, bare metal
        albedo *= lerp(0.12, 1.0, say.r);
        roughness = clamp(lerp(0.96, say.g, smoothstep(0.05, 0.55, say.r)), 0.07, 0.98);
        metallic = say.b;
        float3 dp1O = ddx(inp.wpos), dp2O = ddy(inp.wpos);
        float2 duv1O = ddx(inp.uv0), duv2O = ddy(inp.uv0);
        float3 dp2perpO = cross(dp2O, N), dp1perpO = cross(N, dp1O);
        float3 To = dp2perpO * duv1O.x + dp1perpO * duv2O.x, Bo = dp2perpO * duv1O.y + dp1perpO * duv2O.y;
        float maxLenSqO = max(dot(To, To), dot(Bo, Bo));
        if (maxLenSqO > 1e-16 && detailNrmSrv != 0u && detailNrmSrv != 0xFFFFFFFFu) {
            Texture2D<float4> oNrmTex = ResourceDescriptorHeap[detailNrmSrv];
            float3 nO = oNrmTex.Sample(SampAniso16xWrap(), inp.uv0).xyz * 2.0 - 1.0;
            float inO = rsqrt(maxLenSqO);
            N = normalize(N * max(nO.z, 0.05) + To * (inO * nO.x) + Bo * (inO * nO.y));
        }
        // Where many small edges share a pixel, their glints are spread out instead of flickering
        float3 bendO = fwidth(N);
        roughness = saturate(sqrt(roughness * roughness + min(dot(bendO, bendO) * 0.25, 0.18)));
    } else if (isTcWeapon) {
        // Real Turncoat *_s Specular / Cavity-AO / Gloss texture bound in specSrv or detailSrv at 1:1 UV0!
        uint effSpecSrv = (specSrv != 0u && specSrv != 0xFFFFFFFFu) ? specSrv : detailSrv;
        float3 sp = float3(0.42, 0.74, 0.38);
        bool hasSpecTex = (effSpecSrv != 0u && effSpecSrv != 0xFFFFFFFFu);
        if (hasSpecTex) {
            Texture2D<float4> specTex = ResourceDescriptorHeap[effSpecSrv];
            float4 sRaw = specTex.Sample(SampAniso16xWrap(), inp.uv0);
            sp = specIsBc4 ? float3(sRaw.r, 1.0, sRaw.r) : sRaw.rgb;
            float steelMask = smoothstep(0.22, 0.76, sp.r);
            float edgeWear  = smoothstep(0.56, 0.90, sp.r);
            metallic  = clamp(lerp(0.05, 0.78, steelMask), 0.04, 0.82);
            roughness = clamp(lerp(0.84, 0.24, smoothstep(0.10, 0.86, sp.b)), 0.22, 0.86);
            albedo *= lerp(0.58, 1.12, sp.g);
            albedo += float3(0.042, 0.045, 0.052) * edgeWear * lerp(0.45, 1.0, sp.g);
        } else if (isOwnCloth) {
            sp.r = 0.0;
            roughness = clamp(gPush.f2.z, 0.55, 0.96);
            metallic = 0.0;
        } else {
            roughness = 0.48;
            metallic = 0.32;
        }

        // Cotangent frame computed once for weapon *_n normal map + Sobel micro-normal detail
        float3 dp1W = ddx(inp.wpos);
        float3 dp2W = ddy(inp.wpos);
        float2 duv1W = ddx(inp.uv0);
        float2 duv2W = ddy(inp.uv0);
        float3 dp2perpW = cross(dp2W, N);
        float3 dp1perpW = cross(N, dp1W);
        float3 Tw = dp2perpW * duv1W.x + dp1perpW * duv2W.x;
        float3 Bw = dp2perpW * duv1W.y + dp1perpW * duv2W.y;
        float maxLenSqW = max(dot(Tw, Tw), dot(Bw, Bw));
        if (maxLenSqW > 1e-16) {
            float invmaxW = rsqrt(maxLenSqW);
            Tw *= invmaxW;
            Bw *= invmaxW;
            if (detailNrmSrv != 0u && detailNrmSrv != 0xFFFFFFFFu) {
                Texture2D<float4> wNrmTex = ResourceDescriptorHeap[detailNrmSrv];
                float4 nW = wNrmTex.SampleGrad(SampAniso16xWrap(), inp.uv0, duv1W, duv2W);
                float2 xyW = nW.xy * 2.0 - 1.0;
                float nzW = isBc5 ? sqrt(saturate(1.0 - dot(xyW, xyW))) : (nW.z * 2.0 - 1.0);
                if (!isBc5 && nzW <= 0.001) nzW = sqrt(saturate(1.0 - dot(xyW, xyW)));
                if (dot(xyW, xyW) > 1e-4) {
                    N = normalize(N * max(nzW, 0.25) + Tw * (xyW.x * 0.80) + Bw * (xyW.y * 0.80));
                }
            }
            if (albedoSrv != 0u && albedoSrv != 0xFFFFFFFFu && !isOwnCloth) { // what is printed on cloth does not stand out from it
                Texture2D<float4> baseTex = ResourceDescriptorHeap[albedoSrv];
                float eps = 1.0 / 2048.0;
                float hL = dot(baseTex.SampleLevel(SampAniso16xWrap(), inp.uv0 - float2(eps, 0.0), 0).rgb, float3(0.33, 0.34, 0.33));
                float hR = dot(baseTex.SampleLevel(SampAniso16xWrap(), inp.uv0 + float2(eps, 0.0), 0).rgb, float3(0.33, 0.34, 0.33));
                float hD = dot(baseTex.SampleLevel(SampAniso16xWrap(), inp.uv0 - float2(0.0, eps), 0).rgb, float3(0.33, 0.34, 0.33));
                float hU = dot(baseTex.SampleLevel(SampAniso16xWrap(), inp.uv0 + float2(0.0, eps), 0).rgb, float3(0.33, 0.34, 0.33));
                if (hasSpecTex) {
                    Texture2D<float4> specTex = ResourceDescriptorHeap[effSpecSrv];
                    hL = hL * 0.58 + specTex.SampleLevel(SampAniso16xWrap(), inp.uv0 - float2(eps, 0.0), 0).r * 0.42;
                    hR = hR * 0.58 + specTex.SampleLevel(SampAniso16xWrap(), inp.uv0 + float2(eps, 0.0), 0).r * 0.42;
                    hD = hD * 0.58 + specTex.SampleLevel(SampAniso16xWrap(), inp.uv0 - float2(0.0, eps), 0).r * 0.42;
                    hU = hU * 0.58 + specTex.SampleLevel(SampAniso16xWrap(), inp.uv0 + float2(0.0, eps), 0).r * 0.42;
                }
                float bumpScale = 2.4;
                N = normalize(N + (Tw * (hL - hR) + Bw * (hD - hU)) * bumpScale);
            }
        }

        float3 Vw = normalize(gFrame.gCamPosTime.xyz - inp.wpos);
        float  ndotvW = saturate(dot(N, Vw));
        float  fresEdge = pow(1.0 - ndotvW, 3.4);
        float  curvW = saturate(length(fwidth(inp.wnrm)) * 2.4);
        float  railSheen = fresEdge * (0.35 + 0.65 * curvW) * smoothstep(0.28, 0.82, sp.r) * (1.0 - roughness * 0.62) * sp.g;
        albedo = saturate(albedo + float3(0.065, 0.072, 0.084) * railSheen);
        roughness = clamp(roughness - curvW * smoothstep(0.45, 0.85, sp.r) * 0.10, 0.18, 0.88);

        if (gPush.f1.r > 1.15) {
            emissive += float3(1.85, 0.24, 0.06);
            roughness = 0.18;
            metallic = 0.04;
        }
    } )HLSL" R"HLSL( else {
        // Non-weapon path: TC2 BaseDetail (uv1) + Cotangent-frame Normal Mapping (BC5 XY Z-recon or 3-ch) + TC *_s Specular!
        float2 normUv = (useNormUv1 && hasDetailUV) ? uv1 : inp.uv0;

        float3 dp1 = ddx(inp.wpos);
        float3 dp2 = ddy(inp.wpos);
        float2 duv1 = ddx(normUv);
        float2 duv2 = ddy(normUv);

        if (hasDetTex) {
            float3 det = pow(max(detSamplePre.rgb * 1.25, 0.001), 2.2);
            if (cutoutUsesDetailAlpha && alphaCut > 0.01 && detTexelsPerPx > 1.5) {
                float distFade = saturate((detTexelsPerPx - 1.5) * 0.35);
                det = lerp(det, max(det, float3(0.45, 0.45, 0.45)), distFade);
            }
            albedo = saturate(albedo * det);
            if (cutoutUsesDetailAlpha && alphaCut > 0.01 && detTexelsPerPx > 1.5) {
                float distFade = saturate((detTexelsPerPx - 1.5) * 0.35);
                albedo = lerp(albedo, max(albedo, float3(0.22, 0.21, 0.20)), distFade * 0.78);
            }
        }

        if (detailNrmSrv != 0u && detailNrmSrv != 0xFFFFFFFFu) {
            Texture2D<float4> dnTex = ResourceDescriptorHeap[detailNrmSrv];
            float4 nSample = dnTex.SampleGrad(SampAniso16xWrap(), normUv, duv1, duv2);
            float2 xy = nSample.xy * 2.0 - 1.0;
            float nz = isBc5 ? sqrt(saturate(1.0 - dot(xy, xy))) : (nSample.z * 2.0 - 1.0);
            if (!isBc5 && nz <= 0.001) nz = sqrt(saturate(1.0 - dot(xy, xy)));
            bool validNrm = isBc5
                ? (dot(xy, xy) > 1e-4)
                : (dot(float3(xy, nz), float3(xy, nz)) > 0.05 && !(abs(xy.x) < 0.015 && abs(xy.y) < 0.015 && nz > 0.90));
            if (validNrm) {
                float3 dp2perp = cross(dp2, N);
                float3 dp1perp = cross(N, dp1);
                float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
                float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
                float maxLenSq = max(dot(T, T), dot(B, B));
                if (maxLenSq > 1e-16) {
                    float invmax = rsqrt(maxLenSq);
                    T *= invmax;
                    B *= invmax;
                    float nStrength = useNormUv1 ? 0.72 : 0.92;
                    N = normalize(N * max(nz, 0.22) + T * (xy.x * nStrength) + B * (xy.y * nStrength));
                }
            }
        }

        if (specSrv != 0u && specSrv != 0xFFFFFFFFu) {
            Texture2D<float4> specTex = ResourceDescriptorHeap[specSrv];
            float4 specRaw = specTex.Sample(SampAniso16xWrap(), inp.uv0);
            float3 sp = specIsBc4 ? float3(specRaw.r, 1.0, specRaw.r) : specRaw.rgb;
            albedo = saturate(albedo * lerp(0.65, 1.08, sp.g));
            if (matClass == kGeomMatPainted) {
                roughness = clamp(lerp(0.95, 0.35, sp.b) * roughScale, 0.30, 0.97);
                metallic = sp.r * metalScale;
            } else if (matClass == kGeomMatCarcMatte) {
                roughness = clamp(lerp(0.92, 0.56, sp.b) * roughScale, 0.54, 0.96);
                metallic = clamp(max(metalScale, sp.r * 0.16), 0.0, 0.22);
            } else if (matClass == kGeomMatBareMetal) {
                roughness = clamp(lerp(0.72, 0.20, sp.b) * roughScale, 0.16, 0.78);
                metallic = clamp(lerp(0.18, 0.88, smoothstep(0.22, 0.78, sp.r)) * max(metalScale, 0.55), 0.12, 0.92);
            } else if (matClass == kGeomMatClearcoat) {
                roughness = clamp(lerp(0.42, 0.10, sp.b) * roughScale, 0.08, 0.48);
                metallic = clamp(lerp(0.10, 0.55, sp.r) * max(metalScale, 0.45), 0.06, 0.65);
            } else if (matClass == kGeomMatFoliage) {
                roughness = clamp(lerp(0.88, 0.60, sp.b) * roughScale, 0.55, 0.94);
                metallic = 0.02;
            } else if (matClass == kGeomMatWood || matClass == kGeomMatConcrete) {
                roughness = clamp(lerp(0.95, 0.62, sp.b) * roughScale, 0.58, 0.96);
                metallic = clamp(sp.r * 0.05, 0.0, 0.06);
            } else {
                roughness = clamp(lerp(0.90, 0.32, sp.b) * roughScale, 0.20, 0.94);
                metallic = clamp(max(metallic, metalScale) * lerp(0.45, 1.25, sp.r), 0.0, 0.85);
            }
        } else if (matClass != kGeomMatDefault) {
            if (matClass == kGeomMatPainted)        { roughness = clamp(0.95 * roughScale, 0.30, 0.97); metallic = metalScale; }
            else if (matClass == kGeomMatCarcMatte) { roughness = clamp(0.84 * roughScale, 0.54, 0.96); metallic = clamp(metalScale, 0.0, 0.22); }
            else if (matClass == kGeomMatBareMetal) { roughness = clamp(0.36 * roughScale, 0.18, 0.72); metallic = clamp(max(metalScale, 0.68), 0.35, 0.92); }
            else if (matClass == kGeomMatClearcoat) { roughness = clamp(0.18 * roughScale, 0.08, 0.42); metallic = clamp(max(metalScale, 0.28), 0.10, 0.78); }
            else if (matClass == kGeomMatFoliage)   { roughness = clamp(0.76 * roughScale, 0.55, 0.92); metallic = 0.02; }
            else if (matClass == kGeomMatWood || matClass == kGeomMatConcrete) { roughness = clamp(0.86 * roughScale, 0.58, 0.96); metallic = 0.02; }
        }
    }

    if (matClass == kGeomMatPainted && !B3On()) albedo = saturate(albedo * kPaintOnTc2);

    // Soot on a damaged vehicle (flags 2; color_tint.a = damage), in its own space so that it moves with the vehicle
    if (flags >= 1.5 && flags < 2.5) {
        float dmg = saturate(obj.color_tint.a);
        if (dmg > 0.01) {
            float3 d = inp.wpos - obj.world[3].xyz;
            float3 at = float3(dot(d, obj.world[0].xyz), dot(d, obj.world[1].xyz), dot(d, obj.world[2].xyz)) /
                        max(dot(obj.world[0].xyz, obj.world[0].xyz), 1e-6);
            float soot = VehicleSoot(at, dmg);
            albedo = lerp(albedo, VehicleSootColor(at), soot);
            roughness = lerp(roughness, 0.94, soot * 0.9);
            metallic = lerp(metallic, 0.05, soot);
        }
    }
    // Progressive Building Scorching & Facade Cracks (flags >= 2.5 && < 3.5; color_tint.a = dmgFrac)
    else if (flags >= 2.5 && flags < 3.5) {
        float dmg = saturate(obj.color_tint.a);
        if (dmg > 0.10) {
            float soot = Fbm2D(inp.wpos.xz * 0.38 + inp.wpos.yy * 0.45);
            albedo = lerp(albedo, float3(0.05, 0.048, 0.045), saturate(dmg * soot * 1.25));
            roughness = lerp(roughness, 0.95, dmg * 0.7);
        }
    }

    if (flags < -0.5) {
        emissive += max(obj.color_tint.rgb * gPush.f1.rgb, float3(0.0, 0.0, 0.0));
        albedo *= 0.25;
        roughness = 0.18;
        metallic = 0.05;
    }

    uint effMatClass = matClass;
    if (effMatClass == kGeomMatDefault && (flags > 0.5 && flags < 1.5) && alphaCut > 0.01 && !cutoutUsesDetailAlpha &&
        (albedo.g >= albedo.r * 0.85 && albedo.g >= albedo.b * 0.85)) {
        effMatClass = kGeomMatFoliage;
    }
    float surfTag = EncodeMatClassSurfTag(effMatClass, flags);
    float2 vel = (surfTag > 0.90) ? float2(0.0, 0.0) : ComputeMotionVel(inp.cur_unjit, inp.prev_unjit);
    GBufferOut o;
    o.albedo_metallic  = float4(saturate(albedo), metallic);
    o.normal_roughness = float4(N * 0.5 + 0.5, roughness);
    o.emissive_flags   = float4(emissive, surfTag);
    if (B3On() && surfTag < 0.90 && obj.skin_data.z == 0u) {
        // Level geometry of TC maps carries its baked light and glow to the lighting pass as a negative emission
        float glow = (float)((matFlags >> 20) & 0xFFu) * (1.0 / 16.0);
        uint light = obj.skin_data.w & 0x7FFFFFFFu;
        if (glow > 0.0 || (light != 0u && inp.uv1_meta.z < -2.5)) {
            float3 shine = float3(0.0, 0.0, 0.0);
            if (glow > 0.0) {
                float bright = max(albedo.r, max(albedo.g, albedo.b));
                shine = albedo * smoothstep(0.10, 0.45, bright) * glow * (light != 0u && B3LampLit(light - 1u) ? B3LampGlow(light - 1u) : B3Power(inp.wpos).yyy);
            }
            float3 lit = saturate(albedo) * (1.0 - metallic) * B3Ambient(B3BakedOn(obj, inp.uv1_meta, inp.wpos, N), N, inp.wpos);
            o.emissive_flags.rgb = -(lit + shine + max(emissive, 0.0)) - 1e-5;
        }
    }
    o.velocity_geomN   = float4(vel, OctEncode(geomN));
    return o;
}

)HLSL" R"HLSL(
// R2.3: Dedicated matte alpha-blended decal overlay shader (dirt/crack/road decals without mirror-glass Fresnel!)
float4 MeshDecalPS(MeshPSIn inp, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    GpuObjectDraw obj = objs[inp.obj_idx];

    uint matFlags = asuint(gPush.f2.y);
    bool perSubmeshPush = (matFlags & 0x10000u) != 0u;
    bool cutoutUsesDetailAlpha = (matFlags & 0x20000u) != 0u;
    uint albedoSrv = (gPush.p2 != 0u || perSubmeshPush) ? gPush.p2 : obj.tex_indices.x;
    uint detailSrv = (gPush.p3 != 0u || perSubmeshPush) ? gPush.p3 : obj.tex_indices.y;

    float4 tex = float4(1.0, 1.0, 1.0, 0.0);
    if (albedoSrv != 0u && albedoSrv != 0xFFFFFFFFu) {
        Texture2D<float4> baseTex = ResourceDescriptorHeap[albedoSrv];
        tex = baseTex.Sample(SampAniso16xWrap(), inp.uv0);
    }
    bool hasDetailUV = (inp.uv1_meta.z > 1.5 || inp.uv1_meta.w > 1.5);
    float2 uv1 = hasDetailUV ? inp.uv1_meta.xy : (inp.uv0 * 4.0);
    if (detailSrv != 0u && detailSrv != 0xFFFFFFFFu) {
        Texture2D<float4> detTex = ResourceDescriptorHeap[detailSrv];
        float4 det = detTex.Sample(SampAniso16xWrap(), uv1);
        tex.rgb *= det.rgb * 1.25;
        if (albedoSrv == 0u || albedoSrv == 0xFFFFFFFFu || cutoutUsesDetailAlpha) tex.a = det.a;
    }

    float alpha = saturate(tex.a * gPush.f1.a);
    if (alpha < 0.015) discard;

    float3 N = normalize(isFrontFace ? inp.wnrm : -inp.wnrm);
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float3 sunRad = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w;
    float  ndotl = saturate(dot(N, sunDir));
    float3 skyAmb = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, saturate(N.y * 0.5 + 0.5)) * 0.45;

    float3 albedo = pow(max(tex.rgb, 0.001), 2.2) * obj.color_tint.rgb * gPush.f1.rgb;
    if (B3On()) {
        B3Surface s;
        s.pos = inp.wpos;
        s.N = N;
        s.V = normalize(gFrame.gCamPosTime.xyz - inp.wpos);
        s.albedo = saturate(albedo);
        s.metallic = 0.0;
        s.rough = 0.85;
        Texture2D<float4> rtTex = ResourceDescriptorHeap[gFrame.gBindlessB.z];
        float4 rt = rtTex.Load(int3(inp.sv_pos.xy, 0));
        s.ao = rt.r;
        s.sun = rt.a * B3CloudShadow(inp.wpos);
        s.baked = B3BakedOn(obj, inp.uv1_meta, inp.wpos, N);
        s.kind = 0u;
        s.warm = 0.0;
        return float4(B3Fog(B3Light(s), inp.wpos), alpha);
    }
    float3 lit = albedo * (sunRad * ndotl * 0.65 + skyAmb);

    float dist = length(gFrame.gCamPosTime.xyz - inp.wpos);
    float fogStart = gFrame.gFogColorStart.w;
    float fogEnd = max(gFrame.gFogParams.x, fogStart + 10.0);
    float fogAmt = saturate((dist - fogStart) / (fogEnd - fogStart));
    fogAmt = fogAmt * fogAmt * (3.0 - 2.0 * fogAmt);
    lit = lerp(lit, gFrame.gFogColorStart.rgb, fogAmt * 0.72);
    return float4(lit, alpha);
}

// Sprint 59 + 64: Translucent Multi-Coated Anti-Reflective TC Optic Glass Lens Shader (Forward HDR pass)
float4 OpticGlassPS(MeshPSIn inp) : SV_Target0
{
    float3 N = normalize(inp.wnrm);
    float3 V = normalize(gFrame.gCamPosTime.xyz - inp.wpos);
    float  ndotv = abs(dot(N, V));
    float  fres = pow(1.0 - saturate(ndotv), 3.4);
    float2 lensUV = inp.uv0 * 2.0 - 1.0;
    float  lensR = gPush.f2.x > 0.5 ? 0.0 : saturate(length(lensUV));
    float  rimBevel = smoothstep(0.76, 0.99, lensR);

    // Multi-coated emerald-teal -> sapphire-cyan Turncoat AR lens glare + tight bevel sun-glint
    // Keeps central sight picture crystal clear (alpha ~ 0.045 in ADS) while gleaming crisply in hip view!
    if (B3On()) {
        float3 seen = B3Mirror(gFrame.gCamPosTime.xyz, N, reflect(-V, N), 0.08);
        float3 coat = lerp(float3(0.25, 0.85, 0.70), float3(0.45, 0.75, 1.0), fres);
        return float4(seen * coat * (0.35 + 2.2 * fres + 0.6 * rimBevel), clamp(0.045 + 0.20 * fres + 0.08 * rimBevel, 0.045, 0.34));
    }
    float3 L = normalize(gFrame.gSunDirIntensity.xyz);
    float3 H = normalize(L + V);
    float  ndoth = saturate(abs(dot(N, H)));
    float  tightGlint = pow(saturate(ndoth - lensR * 0.04), 280.0) * (0.45 + 1.35 * rimBevel);
    float  softGlint  = pow(ndoth, 48.0) * (0.04 + 0.16 * fres);
    float3 coatShift  = lerp(float3(0.05, 0.34, 0.28), float3(0.09, 0.44, 0.66), fres);
    float3 skySheen   = EvaluateSky(reflect(-V, N)) * (0.04 + 0.34 * saturate(fres + rimBevel * 0.45));
    float3 arCol      = coatShift * (0.14 + 0.42 * saturate(fres + rimBevel * 0.5))
                      + skySheen * lerp(float3(0.45, 0.96, 0.85), float3(0.75, 0.92, 1.0), fres)
                      + gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w * (tightGlint + softGlint);
    float  alpha      = clamp(0.045 + 0.18 * fres + 0.08 * rimBevel + saturate(tightGlint * 0.14), 0.045, 0.36);
    return float4(arCol, alpha);
}

// --- 3. 10,000 GPU-Instanced Articulated TC Soldiers (Real 2048x2048 BC1 + Directional Deaths & Ragdolls) ---
)HLSL" R"HLSL(
struct SoldierGpuInst
{
    float3 pos;
    float  yaw;
    uint   team_and_flags;
    float  anim_phase;      // Alive: gait phase | Dead: live ragdoll roll radians!
    float  pitch_or_muzzle; // Alive: aim/muzzle | Dead: live ragdoll pitch radians!
    float  hp_frac;
};

struct SoldierVSIn
{
    float3 pos   : POSITION;
    float3 nrm   : NORMAL;
    float2 uv    : TEXCOORD0;
    float4 bone  : TANGENT; // w = part_id (0=torso,1=head/helmet,2=Lleg,3=Rleg,4=Larm,5=Rarm,7=muzzle_star)
#ifdef SKINNED
    uint4  boneIndices : BONEINDICES;
    float4 boneWeights : BONEWEIGHTS;
#endif
};

struct SoldierPSIn
{
    float4 sv_pos       : SV_Position;
    float3 wpos         : TEXCOORD0;
    float3 wnrm         : TEXCOORD1;
    float2 uv           : TEXCOORD2;
    float4 info         : TEXCOORD3; // x = part_id, y = team, z = hit_flash, w = is_muzzle
    float3 fallback_col : TEXCOORD4;
    float2 yaw_pad      : TEXCOORD5; // x = instYaw, y = 1 = alive
    float4 cur_unjit    : TEXCOORD6;
    float4 prev_unjit   : TEXCOORD7;
    nointerpolation uint camoSrv : TEXCOORD8; // on TC maps the uniform (SoldierCamoId)
    float2 uv1          : TEXCOORD9;
    float3 corner       : TEXCOORD10;
};

float3 Dx12SolRotX(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(v.x, v.y * c - v.z * s, v.y * s + v.z * c);
}

float3 Dx12SolRotY(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

float3 Dx12SolRotZ(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(v.x * c - v.y * s, v.x * s + v.y * c, v.z);
}

void EvalSoldierWorldPos(
    SoldierVSIn inp,
    SoldierGpuInst s,
    bool is_real,
    float time_sec,
    out float3 out_wp,
    out float3 out_wn,
    out float3 out_fallback_col,
    out float4 out_info)
{
    uint flags = s.team_and_flags;
    uint team = flags & 0x3u;
    bool firing = ((flags & (1u << 4)) != 0u);
    bool hit_flash = ((flags & (1u << 5)) != 0u);
    bool dead = ((flags & (1u << 6)) != 0u);
    bool bit7 = ((flags & (1u << 7)) != 0u);
    bool crouched = (!dead) && bit7;
    bool swimming = ((flags & (1u << 15)) != 0u);
    bool prone = (!dead) && ((flags & (1u << 16)) != 0u);
    float speed_norm = float((flags >> 24) & 0xFFu) / 255.0;
    float aim_blend = (!dead) ? (float((flags >> 21) & 0x7u) / 7.0) : 0.0;
    float strafe_norm = (!dead) ? clamp((float(int((flags >> 18) & 0x7u) - 3)) / 3.0, -1.0, 1.0) : 0.0;

    float3 lp = inp.pos;
    float3 p0 = inp.pos;
    float3 ln = normalize(inp.nrm);
    float part = inp.bone.w;
    bool is_muzzle = is_real ? (part > 6.5) : (part > 5.5 && part < 6.5);

    // Collapse muzzle flash star to zero unless actively firing!
    if (is_muzzle && (!firing || dead)) {
        lp = float3(0.0, -10.0, 0.0);
    }

    float headW = (part > 0.5 && part < 1.5) ? 1.0 : 0.0;
    float lLegW = (part > 1.5 && part < 2.5) ? 1.0 : 0.0;
    float rLegW = (part > 2.5 && part < 3.5) ? 1.0 : 0.0;
    float lArmW = (part > 3.5 && part < 4.5) ? 1.0 : 0.0;
    float rArmW = (part > 4.5 && part < 5.5) ? 1.0 : 0.0;

    if (!dead && !is_muzzle) {
        float phase = s.anim_phase;
        float moveAmp = speed_norm;
        float sprintMask = smoothstep(0.55, 0.95, moveAmp) * (crouched ? 0.0 : 1.0) * (prone ? 0.0 : 1.0);
        float carryBlend = 1.0 - (firing ? max(aim_blend, 0.85) : aim_blend);

        if (swimming) {
            // Chest-deep TC breaststroke swim
            float stroke = sin(phase * 1.4);
            float kick = sin(phase * 2.4);
            float3 pivot = float3(0.0, 0.95, 0.0);
            lp = pivot + Dx12SolRotX(lp - pivot, 1.15);
            ln = normalize(Dx12SolRotX(ln, 1.15));
            lp.y -= 0.42;
            if (lArmW > 0.5) { lp.x -= 0.14 * max(0.0, stroke); lp.z += 0.16 * stroke; }
            if (rArmW > 0.5) { lp.x += 0.14 * max(0.0, stroke); lp.z += 0.16 * stroke; }
            if (lLegW > 0.5) { lp.y += 0.08 * kick; }
            if (rLegW > 0.5) { lp.y -= 0.08 * kick; }
            if (headW > 0.5) {
                float3 np = float3(0.0, 0.68, 0.45);
                lp = np + Dx12SolRotX(lp - np, -0.95);
                ln = normalize(Dx12SolRotX(ln, -0.95));
            }
        } else if (prone) {
            // Authentic TC Belly-Down Prone with Grounded Bipod Bracing & Subtle Breathing!
            float3 hipOrig = float3(0.0, 0.92, 0.0);
            float3 hipProne = float3(0.0, 0.18, -0.32);
            float bipodLift = aim_blend * 0.05;
            float bodyTilt = lerp(1.50, 1.32 - bipodLift, smoothstep(0.75, 1.05, p0.y));
            lp = hipProne + Dx12SolRotX(lp - hipOrig, bodyTilt);
            ln = normalize(Dx12SolRotX(ln, bodyTilt));
            // Subtle prone chest breathing when stationary
            float pBreath = sin(time_sec * 2.0 + s.pos.x * 1.3 + s.pos.z * 1.7) * 0.008 * (1.0 - moveAmp * 0.8);
            lp.y += pBreath * smoothstep(0.95, 1.38, p0.y);
            if (p0.y < 0.85) {
                float legFrac = smoothstep(0.85, 0.05, p0.y);
                float legSide = (p0.x >= 0.0) ? 1.0 : -1.0;
                float crawlShift = sin(phase * 0.95 + legSide * 1.57) * 0.06 * moveAmp * legFrac;
                float crawlBend  = max(0.0, sin(phase * 0.95 + legSide * 1.57)) * 0.05 * moveAmp * legFrac;
                lp.x += legSide * (0.11 + 0.03 * crawlBend) * legFrac;
                lp.z += crawlShift;
                lp.y = max(lp.y, 0.055);
            }
            if (lArmW > 0.5 || rArmW > 0.5) {
                // Grounded bipod-braced elbows tucked cleanly under rifle receiver
                float armFrac = smoothstep(0.16, 0.42, abs(p0.x));
                lp.y = lerp(lp.y, max(lp.y, 0.13 + bipodLift * 0.35), armFrac);
                lp.z += (0.13 + 0.03 * aim_blend) * armFrac;
                lp.x *= lerp(1.0, 0.84, armFrac * aim_blend);
            }
            if (headW > 0.5) {
                float3 neckProne = hipProne + Dx12SolRotX(float3(0.0, 0.62, 0.0), 1.32 - bipodLift);
                lp = neckProne + Dx12SolRotX(lp - neckProne, -1.16 + bipodLift * 0.5);
                ln = normalize(Dx12SolRotX(ln, -1.16 + bipodLift * 0.5));
                lp.y -= 0.02;
            }
        } else {
            // Standing / Tactical Sprint / True One-Knee Tactical Crouch + Upper/Lower Split Strafe!
            float strideMag = (0.58 + 0.30 * sprintMask) * moveAmp * (crouched ? 0.48 : 1.0);
            float strideAng = sin(phase) * strideMag;
            float kneeSwingL = max(0.0, cos(phase)) * (0.52 + 0.38 * sprintMask) * moveAmp * (crouched ? 0.35 : 1.0);
            float kneeSwingR = max(0.0, -cos(phase)) * (0.52 + 0.38 * sprintMask) * moveAmp * (crouched ? 0.35 : 1.0);
            float kneeLiftL = max(0.0, sin(phase)) * (0.09 + 0.05 * sprintMask) * moveAmp * (crouched ? 0.4 : 1.0);
            float kneeLiftR = max(0.0, -sin(phase)) * (0.09 + 0.05 * sprintMask) * moveAmp * (crouched ? 0.4 : 1.0);
            float crouchStride = sin(phase) * 0.14 * moveAmp;
            float hipDrop = crouched ? 0.0 : (0.86 * (1.0 - cos(strideAng * 0.85)));

            if (crouched) {
                if (lLegW > 0.5) {
                    // Continuous C1 one-knee crouch (front left thigh angled forward, shin vertical, boot flat on ground!)
                    float3 kneeP = float3(-0.11, 0.46, 0.0);
                    float3 hipP  = float3(-0.11, 0.88, 0.0);
                    float  shinW = smoothstep(0.55, 0.35, p0.y);
                    float  hipW  = smoothstep(0.92, 0.72, p0.y);
                    float  bendA = 1.32 + crouchStride * 0.25;
                    lp = kneeP + Dx12SolRotX(lp - kneeP,  bendA * shinW);
                    ln = normalize(Dx12SolRotX(ln,        bendA * shinW));
                    lp = hipP  + Dx12SolRotX(lp - hipP,  -bendA * hipW);
                    ln = normalize(Dx12SolRotX(ln,       -bendA * hipW));
                    lp.y = max(lp.y - 0.34, 0.01);
                } else if (rLegW > 0.5) {
                    // Continuous C1 trailing kneeling right leg (zero knee tear: shin smoothly tucks backward!)
                    float3 kneeP = float3(0.11, 0.46, 0.0);
                    float  shinW = smoothstep(0.56, 0.34, p0.y);
                    float  kneeAng = 1.38 * shinW;
                    lp = kneeP + Dx12SolRotX(lp - kneeP, kneeAng);
                    ln = normalize(Dx12SolRotX(ln,       kneeAng));
                    lp.y = max(lp.y - 0.34, 0.035);
                    lp.z -= 0.02 + crouchStride * 0.20 * smoothstep(0.90, 0.48, p0.y);
                }
            } else {
                // Articulated 2-segment athletic run/sprint stride (hip swing + trailing knee flexion!)
                if (lLegW > 0.5) {
                    float3 kneeP = float3(-0.10, 0.48, 0.0);
                    float  kW = smoothstep(0.54, 0.34, p0.y);
                    lp = kneeP + Dx12SolRotX(lp - kneeP, kneeSwingL * kW);
                    ln = normalize(Dx12SolRotX(ln, kneeSwingL * kW));
                    float3 hip = float3(-0.10, 0.90, 0.0);
                    float  legW = smoothstep(0.90, 0.62, p0.y);
                    lp = hip + Dx12SolRotX(lp - hip, strideAng * legW);
                    ln = normalize(Dx12SolRotX(ln, strideAng * legW));
                    lp.y += kneeLiftL * legW - hipDrop;
                } else if (rLegW > 0.5) {
                    float3 kneeP = float3(0.10, 0.48, 0.0);
                    float  kW = smoothstep(0.54, 0.34, p0.y);
                    lp = kneeP + Dx12SolRotX(lp - kneeP, kneeSwingR * kW);
                    ln = normalize(Dx12SolRotX(ln, kneeSwingR * kW));
                    float3 hip = float3(0.10, 0.90, 0.0);
                    float  legW = smoothstep(0.90, 0.62, p0.y);
                    lp = hip + Dx12SolRotX(lp - hip, -strideAng * legW);
                    ln = normalize(Dx12SolRotX(ln, -strideAng * legW));
                    lp.y += kneeLiftR * legW - hipDrop;
                }
            }

            // Smooth lower-body strafe angle (pelvis & legs turn into strafe while upper body stays aimed down-range!)
            if (abs(strafe_norm) > 0.04) {
                float lowerW = (1.0 - smoothstep(0.84, 1.08, p0.y)) * (1.0 - max(lArmW, rArmW));
                float splitY = clamp(strafe_norm * 0.72, -0.72, 0.72) * lowerW;
                lp = Dx12SolRotY(lp, splitY);
                ln = normalize(Dx12SolRotY(ln, splitY));
            }

            // Upper-body tactical crouch drop, athletic sprint lean, breathing idle, bladed aim & strafe shoulder-tuck
            if (p0.y > 0.85 || lArmW > 0.5 || rArmW > 0.5) {
                float uW = max(smoothstep(0.85, 1.12, p0.y), max(lArmW, rArmW));
                float breath = sin(time_sec * 2.0 + s.pos.x * 1.7 + s.pos.z * 1.3) * 0.009 * (1.0 - moveAmp * 0.75);
                lp.y += breath * smoothstep(1.00, 1.38, p0.y) - hipDrop * (1.0 - max(lLegW, rLegW));

                if (crouched) {
                    lp.y -= 0.35 * uW;
                    float3 waist = float3(0.0, 0.54, 0.02);
                    lp = waist + Dx12SolRotX(lp - waist, 0.16 * uW);
                    ln = normalize(Dx12SolRotX(ln, 0.16 * uW));
                }

                // Athletic forward sprint lean + dynamic hit flinch + subtle strafe bank
                float fwdLean = (0.11 * moveAmp + 0.20 * sprintMask) * uW;
                float flinchBack = hit_flash ? (-0.18 * uW) : 0.0;
                float strafeRoll = -strafe_norm * 0.065 * uW * (1.0 - sprintMask * 0.5);
                float3 waistP = float3(0.0, crouched ? 0.58 : 0.94, 0.0);
                lp = waistP + Dx12SolRotZ(Dx12SolRotX(lp - waistP, fwdLean + flinchBack), strafeRoll);
                ln = normalize(Dx12SolRotZ(Dx12SolRotX(ln, fwdLean + flinchBack), strafeRoll));

                // Upper-body bladed stance + rhythmic sprint shoulder counter-swing + strafe counter-twist
                float shoulderCounter = sin(phase) * (0.05 + 0.09 * sprintMask) * moveAmp * (0.20 + 0.80 * carryBlend);
                float upperYaw = (0.17 * aim_blend - strafe_norm * 0.24 + shoulderCounter) * uW * (1.0 - headW * 0.65);
                lp = waistP + Dx12SolRotY(lp - waistP, upperYaw);
                ln = normalize(Dx12SolRotY(ln, upperYaw));

                // Head cheek-weld toward optics when aiming, and subtle chin-up gaze compensation during sprint lean
                if (headW > 0.5) {
                    float3 neckP = float3(0.0, crouched ? 1.16 : 1.50, 0.0);
                    float headPitch = -0.14 * sprintMask + 0.05 * aim_blend;
                    lp = neckP + Dx12SolRotX(lp - neckP, headPitch);
                    ln = normalize(Dx12SolRotX(ln, headPitch));
                    lp.x += 0.022 * aim_blend;
                    lp.z += 0.024 * aim_blend;
                    lp.y -= 0.014 * aim_blend;
                }

                // Natural athletic vertical stride bounce
                lp.y += abs(cos(phase)) * (0.022 + 0.014 * sprintMask) * moveAmp * uW;
            }

            // Crisp TC Arm Articulation: Cross-Chest Tactical Sprint Carry <-> High-Ready <-> Shouldered Combat Aim!
            if (lArmW > 0.5 || rArmW > 0.5) {
                float armSide = (rArmW > 0.5) ? 1.0 : -1.0;
                float3 sh = float3(armSide * 0.19, crouched ? 1.08 : 1.42, 0.0);
                float sprintCarry = sprintMask * carryBlend;
                float pump = sin(phase) * (0.06 + 0.14 * sprintCarry) * moveAmp * (0.20 + 0.80 * carryBlend);
                // Cross-chest sprint tuck: right trigger arm angles in/down, left handguard arm swings across chest!
                float hrPitch = lerp(-0.32 * carryBlend, (armSide > 0.0 ? 0.18 : -0.22), sprintCarry)
                              - (firing ? 0.065 : 0.0) + pump * (armSide > 0.0 ? 0.75 : -0.75);
                float hrYaw   = lerp(-0.14 * carryBlend, (armSide > 0.0 ? -0.34 : -0.26), sprintCarry)
                              - strafe_norm * 0.08 * aim_blend;
                float tuckZ   = armSide * (-0.12 * sprintCarry - 0.06 * aim_blend);
                lp = sh + Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(lp - sh, hrPitch), hrYaw), tuckZ);
                ln = normalize(Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(ln, hrPitch), hrYaw), tuckZ));
                lp.z -= (firing ? 0.04 : 0.0) * aim_blend;
            }
        }
    }
)HLSL" R"HLSL(
    else if (dead && !is_muzzle) {
        // Sprint 56+57+64: True Multi-Joint Articulated Havok/TC Ragdoll (Flailing Arms, Wrist Drape,
        // Buckling/Splayed Knees, Outward Boot Flop, Arching Spine, Lolling Head & Ground-Impact Settle!)
        float deathProg = saturate(float((flags >> 16) & 0xFFu) / 255.0);
        uint  deathMode = (flags >> 8) & 0x07u;
        float sideSign  = ((flags & (1u << 11)) != 0u) ? -1.0 : 1.0;
        float d = smoothstep(0.0, 1.0, deathProg);
        float dSnap = pow(max(deathProg, 0.0001), 0.50);
        bool isBlast = (deathMode == 7u || abs(s.pitch_or_muzzle) > 0.08 || abs(s.anim_phase) > 0.08);

        // Deterministic per-corpse seed (temporally coherent across movement/flight — zero jitter!)
        float seed1 = sin(s.yaw * 17.31 + float(deathMode) * 4.73);
        float seed2 = cos(s.yaw * 29.17 - sideSign * 2.81);
        float seed3 = sin(s.yaw * 43.73 + float(deathMode) * 1.97 + sideSign * 3.14);
        float flailKick = sin(saturate(deathProg / 0.70) * 3.14159);
        float gndBounce = sin(saturate((deathProg - 0.58) / 0.30) * 3.14159) * (1.0 - smoothstep(0.86, 1.0, deathProg));
        float limp = isBlast ? 1.0 : smoothstep(0.0, 0.76, deathProg);
        float airPhase = s.pitch_or_muzzle * 1.35 + s.anim_phase * 1.15;
        float blastMotion = isBlast ? saturate((abs(s.pitch_or_muzzle) + abs(s.anim_phase)) * 0.45) : 0.0;

        // --- Stage A: Articulated 2-Segment Legs (Knee Buckle/Kick + Hip Splay & Outward Boot/Ankle Flop!) ---
        if (lLegW > 0.5 || rLegW > 0.5) {
            float legSide = (rLegW > 0.5) ? 1.0 : -1.0;
            float legSeed = (rLegW > 0.5) ? seed1 : -seed2;
            float hipW   = smoothstep(0.90, 0.68, p0.y);
            float kneeW  = smoothstep(0.54, 0.32, p0.y);
            float ankleW = smoothstep(0.24, 0.06, p0.y);
            float3 hipP   = float3(legSide * 0.10, 0.90, 0.0);
            float3 kneeP  = float3(legSide * 0.10, 0.48, 0.0);
            float3 ankleP = float3(legSide * 0.10, 0.14, 0.0);

            // 1) Asymmetric Ankle / Boot Outward Flop (boots splay naturally onto their sides!)
            float bootRoll = legSide * (0.34 + 0.28 * abs(seed3)) * limp * ankleW;
            lp = ankleP + Dx12SolRotY(lp - ankleP, bootRoll);
            ln = normalize(Dx12SolRotY(ln, bootRoll));

            // 2) Knee Bend (buckles deeply on headshot/bullet hit, kicks wildly out-of-phase in blast flight!)
            float baseKnee = (deathMode == 4u) ? (1.10 + 0.30 * legSeed)
                           : ((deathMode == 6u && legSide * sideSign < 0.0) ? (1.02 + 0.26 * abs(seed2))
                           : ((legSide * seed1 > 0.0) ? (0.90 + 0.34 * abs(seed2)) : (0.28 + 0.32 * abs(seed3))));
            float blastKnee = 0.65 + 0.65 * sin(airPhase * 1.38 + legSide * 1.92 + seed1);
            float kneeAng = lerp(baseKnee * limp + 0.44 * flailKick + 0.14 * gndBounce, blastKnee, blastMotion) * kneeW;
            lp = kneeP + Dx12SolRotX(lp - kneeP, kneeAng);
            ln = normalize(Dx12SolRotX(ln, kneeAng));

            // 3) Hip Swing, Outward V-Splay & Natural Leg Roll
            float hipPitch = lerp((-0.28 + 0.50 * legSeed) * limp - 0.36 * flailKick * (legSide * sideSign > 0.0 ? 1.0 : 0.22),
                                  0.72 * sin(airPhase * 1.18 + legSide * 2.4), blastMotion) * hipW;
            float hipSplay = legSide * (0.22 + 0.26 * abs(legSeed) + 0.20 * flailKick + 0.24 * blastMotion) * limp * hipW;
            float hipTwist = legSide * (0.20 + 0.28 * abs(seed2)) * limp * hipW;
            float3 hRel = lp - hipP;
            hRel = Dx12SolRotZ(Dx12SolRotX(Dx12SolRotY(hRel, hipTwist), hipPitch), hipSplay);
            lp = hipP + hRel;
            ln = normalize(Dx12SolRotZ(Dx12SolRotX(Dx12SolRotY(ln, hipTwist), hipPitch), hipSplay));
        }

        // --- Stage B: Articulated 3-Zone Arms (Shoulder Flail + Crooked Elbows + Limp Wrist/Hand Drape!) ---
        if (lArmW > 0.5 || rArmW > 0.5) {
            float armSide = (rArmW > 0.5) ? 1.0 : -1.0;
            float armSeed = (rArmW > 0.5) ? seed2 : seed3;
            float3 shP = float3(armSide * 0.19, 1.43, -0.01);
            float3 rel = lp - shP;
            float armDist = length(rel);
            float shW = smoothstep(0.04, 0.18, armDist);
            float elW = smoothstep(0.20, 0.36, armDist);
            float wrW = smoothstep(0.36, 0.50, armDist);

            // 1) Break forward rifle grip by swinging shoulders WIDE OUTWARD & flinging arms with momentum!
            float unposeYaw = armSide * (-0.94 - 0.38 * abs(armSeed)) * limp;
            float armAbduct = armSide * (0.72 + 0.60 * (0.5 + 0.5 * armSeed) + 0.48 * flailKick + 0.20 * gndBounce) * limp;
            float armPitch  = (-0.56 + 0.98 * armSeed - 0.58 * flailKick + 0.18 * gndBounce) * limp;
            if (deathMode == 6u && armSide * sideSign < 0.0) {
                // Top arm throws organically across body during prone flank side-roll
                armAbduct = armSide * (0.28 + 0.42 * flailKick) * limp;
                armPitch  = (-0.82 - 0.35 * flailKick) * limp;
            }
            if (isBlast) {
                unposeYaw = armSide * (-1.08 + 0.48 * cos(airPhase * 1.42 + armSide * 1.7));
                armAbduct = armSide * (1.08 + 0.68 * sin(airPhase * 1.68 + armSide * 2.1 + seed1));
                armPitch  = 0.98 * cos(airPhase * 1.58 - armSide * 1.3 + seed2);
            }
            float3 posedA = Dx12SolRotZ(Dx12SolRotX(Dx12SolRotY(rel, unposeYaw), armPitch), armAbduct);
            float3 posedN = Dx12SolRotZ(Dx12SolRotX(Dx12SolRotY(ln,  unposeYaw), armPitch), armAbduct);

            // 2) Loose Forearm/Elbow Bend + Limp Wrist Drape so hands flop weightily onto terrain!
            float elbowAng = (0.56 + 0.54 * abs(armSeed) + 0.40 * flailKick + 0.16 * gndBounce) * limp * elW;
            if (isBlast) elbowAng = (0.64 + 0.58 * sin(airPhase * 1.95 + armSide * 2.7)) * elW;
            float3 elPivot = normalize(posedA + float3(armSide * 0.01, -0.01, 0.01)) * 0.24;
            float3 elRel = posedA - elPivot;
            elRel = Dx12SolRotX(Dx12SolRotZ(elRel, -armSide * elbowAng * 0.55), elbowAng);
            posedA = elPivot + elRel;
            posedN = Dx12SolRotX(Dx12SolRotZ(posedN, -armSide * elbowAng * 0.55), elbowAng);

            // Subtle distal wrist/hand droop follow-through
            float wristAng = (0.35 + 0.30 * seed1 + 0.25 * gndBounce) * limp * wrW;
            float3 wrPivot = normalize(posedA + float3(0.0, -0.01, 0.01)) * 0.42;
            posedA = wrPivot + Dx12SolRotX(posedA - wrPivot, wristAng);
            posedN = Dx12SolRotX(posedN, wristAng);

            lp = shP + lerp(rel, posedA, shW);
            ln = normalize(lerp(ln, posedN, shW));
        }

        // --- Stage C: Articulated Spine Arch/Twist & Loose Head/Neck Loll ---
        if (p0.y > 0.92) {
            float spineW = smoothstep(0.92, 1.34, p0.y);
            float3 waistP = float3(0.0, 0.96, 0.0);
            float spineArch = (deathMode == 1u ? 0.30 : -0.28) * flailKick + 0.08 * gndBounce;
            if (isBlast) spineArch = 0.38 * sin(airPhase * 1.24 + seed1);
            float spineTwist = (seed2 * 0.26 + sideSign * 0.16) * limp * spineW;
            float spineBendZ = (seed3 * 0.20) * limp * spineW;
            lp = waistP + Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(lp - waistP, spineArch * spineW), spineTwist), spineBendZ);
            ln = normalize(Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(ln, spineArch * spineW), spineTwist), spineBendZ));
        }
        if (headW > 0.5) {
            float3 neckP = float3(0.0, 1.52, 0.0);
            float headSnapX = (deathMode == 4u ? -0.76 : -0.46) * dSnap * (1.0 - 0.32 * d) + 0.22 * gndBounce;
            if (isBlast) headSnapX = 0.62 * sin(airPhase * 1.85 + seed3);
            float headLollZ = (sideSign * 0.30 + seed1 * 0.40) * limp;
            float headTurnY = (seed2 * 0.52) * limp;
            lp = neckP + Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(lp - neckP, headSnapX), headTurnY), headLollZ);
            ln = normalize(Dx12SolRotZ(Dx12SolRotY(Dx12SolRotX(ln, headSnapX), headTurnY), headLollZ));
        }

        // --- Stage D: Whole-Body Directional Collapse / Prone Flip-Back / 3D Blast Tumble ---
        if (isBlast) {
            float3 pivot = float3(0.0, 0.88, 0.0);
            float3 rel = lp - pivot;
            float3 rp = Dx12SolRotZ(Dx12SolRotX(rel, s.pitch_or_muzzle), s.anim_phase);
            float3 rn = Dx12SolRotZ(Dx12SolRotX(ln,  s.pitch_or_muzzle), s.anim_phase);
            lp = pivot + rp;
            lp.y = max(lp.y, 0.09);
            ln = normalize(rn);
        } else if (deathMode == 5u) {
            // Killed while PRONE from front/above -> Organic TC 180-deg Prone Flip-Back with Limb Lag!
            float3 hipOrig = float3(0.0, 0.92, 0.0);
            float3 hipProne = float3(0.0, 0.20, -0.25);
            lp = hipProne + Dx12SolRotX(lp - hipOrig, 1.46);
            ln = normalize(Dx12SolRotX(ln, 1.46));
            float3 flipPivot = float3(0.0, 0.23, -0.20);
            // Limbs lag torso slightly during flip for weighty follow-through, then settle splayed on back
            float limbLag = (lArmW > 0.5 || rArmW > 0.5 || lLegW > 0.5 || rLegW > 0.5) ? 0.14 : 0.0;
            float dFlip = smoothstep(limbLag, 1.0, deathProg);
            float flipRoll = sideSign * dFlip * 3.08;
            float hopArc = sin(d * 3.14159);
            float flipKickX = -0.38 * hopArc;
            lp = flipPivot + Dx12SolRotZ(Dx12SolRotX(lp - flipPivot, flipKickX), flipRoll);
            ln = normalize(Dx12SolRotZ(Dx12SolRotX(ln, flipKickX), flipRoll));
            lp.y = max(lp.y + 0.26 * hopArc, 0.085);
            lp.z -= 0.24 * d;
        } else if (deathMode == 6u) {
            // Killed while PRONE from flank -> Weighty TC Prone Side-Roll with Asymmetric Limbs!
            float3 hipOrig = float3(0.0, 0.92, 0.0);
            float3 hipProne = float3(0.0, 0.20, -0.25);
            lp = hipProne + Dx12SolRotX(lp - hipOrig, 1.46);
            ln = normalize(Dx12SolRotX(ln, 1.46));
            float3 rollPivot = float3(0.0, 0.22, -0.20);
            float limbLag = (lArmW > 0.5 || rArmW > 0.5) ? 0.12 : 0.0;
            float dRoll = smoothstep(limbLag, 1.0, deathProg);
            float rollAng = sideSign * dRoll * 2.32;
            float hopArc = sin(d * 3.14159);
            lp = rollPivot + Dx12SolRotZ(lp - rollPivot, rollAng);
            ln = normalize(Dx12SolRotZ(ln, rollAng));
            lp.x += sideSign * 0.34 * d;
            lp.y = max(lp.y + 0.18 * hopArc, 0.085);
        } else if (deathMode == 1u) {
            // Shot from BEHIND -> TC Pitch Forward Face-Down with sprawled limbs!
            float ang = d * 1.52;
            lp = Dx12SolRotX(lp, ang);
            ln = normalize(Dx12SolRotX(ln, ang));
            lp.y = max(lp.y + 0.11 * d, 0.08);
            lp.z += 0.15 * d;
        } else if (deathMode == 2u || deathMode == 3u) {
            // Shot from RIGHT (2 -> crumple left) or LEFT (3 -> crumple right) Flank!
            float dirS = (deathMode == 2u) ? 1.0 : -1.0;
            float angZ = dirS * d * 1.50;
            float twistY = -dirS * d * 0.40;
            lp = Dx12SolRotZ(Dx12SolRotY(lp, twistY), angZ);
            ln = normalize(Dx12SolRotZ(Dx12SolRotY(ln, twistY), angZ));
            lp.y = max(lp.y + 0.12 * d, 0.08);
        } else if (deathMode == 4u) {
            // Headshot -> Instant TC Neck-Snap + Deep Knee-Buckle Crumple Backwards!
            float kneeDrop = smoothstep(0.0, 0.40, deathProg);
            lp.y *= lerp(1.0, 0.66, kneeDrop * (1.0 - d * 0.45));
            float ang = -d * 1.52;
            lp = Dx12SolRotX(lp, ang);
            ln = normalize(Dx12SolRotX(ln, ang));
            lp.y = max(lp.y + 0.12 * d, 0.08);
        } else {
            // Mode 0: Shot from FRONT -> TC Snap-Back & Flail Backwards onto Back!
            float ang = -d * 1.52;
            lp = Dx12SolRotX(lp, ang);
            ln = normalize(Dx12SolRotX(ln, ang));
            lp.y = max(lp.y + 0.12 * d, 0.08);
            lp.z -= 0.18 * d;
        }

        // Smooth ground-settling gravity droop for limbs once body lies flat (zero terrain clipping!)
        if (!isBlast && deathProg > 0.62) {
            float settleW = smoothstep(0.62, 1.0, deathProg);
            if (lArmW > 0.5 || rArmW > 0.5 || headW > 0.5) {
                lp.y = lerp(lp.y, clamp(lp.y, 0.08, 0.23), settleW * 0.68);
            }
            lp.y = max(lp.y, 0.075);
        }
    } else if (is_muzzle && firing && !dead) {
        // Align muzzle flash star to stance height
        if (prone) { lp.y = 0.28; lp.z += 0.18; }
        else if (crouched) { lp.y -= 0.34; }
    }

    float cy = cos(s.yaw), sy = sin(s.yaw);
    out_wp = s.pos + float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy);
    out_wn = normalize(float3(ln.x * cy + ln.z * sy, ln.y, -ln.x * sy + ln.z * cy));

    out_fallback_col = (team == 1u)
        ? float3(0.24, 0.27, 0.21)
        : float3(0.32, 0.26, 0.18);
    if (!is_real && headW > 0.5) {
        out_fallback_col = (p0.y > 1.56) ? float3(0.18, 0.19, 0.15) : float3(0.42, 0.30, 0.22);
    }
    out_info = float4(part, float(team), hit_flash ? 1.0 : 0.0, is_muzzle ? 1.0 : 0.0);
}
)HLSL" R"HLSL(
SoldierPSIn SoldierVS(SoldierVSIn inp, uint inst_id : SV_InstanceID)
{
    uint sidx = gPush.p0 + inst_id;
    StructuredBuffer<SoldierGpuInst> soldiers = ResourceDescriptorHeap[gFrame.gBindlessE.z];
    SoldierGpuInst s = soldiers[sidx];
    bool is_real = (gPush.p2 != 0u);

    float3 wp, wn, fallbackCol;
    float4 info;
    float3 prev_wp;
    bool used_skel = false;
    uint camoSrv = 0u;
    if (gFrame.gBindlessG.w != 0u && gFrame.gBindlessG.w != 0xFFFFFFFFu) {
        StructuredBuffer<uint4> sMeta = ResourceDescriptorHeap[gFrame.gBindlessG.w];
        uint4 smeta = sMeta[sidx];
        camoSrv = smeta.w >> 8;
#ifdef SKINNED
        if (gFrame.gBindlessG.y != 0u && gFrame.gBindlessG.y != 0xFFFFFFFFu &&
            smeta.x != 0xFFFFFFFFu && smeta.z > 0u) {
            used_skel = true;
            float3 lp = inp.pos;
            float3 ln = normalize(inp.nrm);
            float3 lt = inp.bone.xyz;
            uint flags = s.team_and_flags;
            uint team = flags & 0x3u;
            bool firing = ((flags & (1u << 4)) != 0u);
            bool hit_flash = ((flags & (1u << 5)) != 0u);
            bool dead = ((flags & (1u << 6)) != 0u);
            bool is_muzzle = is_real ? (inp.bone.w > 6.5) : (inp.bone.w > 5.5 && inp.bone.w < 6.5);
            if (is_muzzle && (!firing || dead)) {
                lp = float3(0.0, -10.0, 0.0);
            } else {
                ApplySkinningLBS(gFrame.gBindlessG.y, smeta.x, smeta.z, inp.boneIndices, inp.boneWeights, lp, ln, lt);
            }
            float cy = cos(s.yaw), sy = sin(s.yaw);
            wp = s.pos + float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy);
            wn = normalize(float3(ln.x * cy + ln.z * sy, ln.y, -ln.x * sy + ln.z * cy));
            fallbackCol = (team == 1u) ? float3(0.24, 0.27, 0.21) : float3(0.32, 0.26, 0.18);
            info = float4(inp.bone.w, float(team), hit_flash ? 1.0 : 0.0, (is_muzzle && firing && !dead) ? 1.0 : 0.0);

            prev_wp = wp;
            if (gFrame.gBindlessF.w != 0u && gFrame.gBindlessF.w != 0xFFFFFFFFu && gFrame.gCloudStyle.w < 0.5) {
                StructuredBuffer<SoldierGpuInst> prevSoldiers = ResourceDescriptorHeap[gFrame.gBindlessF.w];
                SoldierGpuInst ps = prevSoldiers[sidx];
                float3 plp = inp.pos;
                float3 pln = normalize(inp.nrm);
                float3 plt = inp.bone.xyz;
                uint pflags = ps.team_and_flags;
                bool pfiring = ((pflags & (1u << 4)) != 0u);
                bool pdead   = ((pflags & (1u << 6)) != 0u);
                if (is_muzzle && (!pfiring || pdead)) {
                    plp = float3(0.0, -10.0, 0.0);
                } else {
                    bool usePrevPal = (smeta.y != 0xFFFFFFFFu && gFrame.gBindlessG.z != 0u && gFrame.gBindlessG.z != 0xFFFFFFFFu);
                    uint prevPalSrv = usePrevPal ? gFrame.gBindlessG.z : gFrame.gBindlessG.y;
                    uint prevPalOfs = usePrevPal ? smeta.y : smeta.x;
                    ApplySkinningLBS(prevPalSrv, prevPalOfs, smeta.z, inp.boneIndices, inp.boneWeights, plp, pln, plt);
                }
                float pcy = cos(ps.yaw), psy = sin(ps.yaw);
                prev_wp = ps.pos + float3(plp.x * pcy + plp.z * psy, plp.y, -plp.x * psy + plp.z * pcy);
            }
        }
#endif
    }
    if (!used_skel) {
        EvalSoldierWorldPos(inp, s, is_real, gFrame.gCamPosTime.w, wp, wn, fallbackCol, info);

        prev_wp = wp;
        if (gFrame.gBindlessF.w != 0u && gFrame.gBindlessF.w != 0xFFFFFFFFu && gFrame.gCloudStyle.w < 0.5) {
            StructuredBuffer<SoldierGpuInst> prevSoldiers = ResourceDescriptorHeap[gFrame.gBindlessF.w];
            SoldierGpuInst ps = prevSoldiers[sidx];
            float3 pwn, pfb;
            float4 pinfo;
            EvalSoldierWorldPos(inp, ps, is_real, gFrame.gCamPosTime.w - (1.0 / 60.0), prev_wp, pwn, pfb, pinfo);
        }
    }

    SoldierPSIn o;
    o.wpos = wp;
    o.wnrm = wn;
    o.uv = inp.uv;
    o.info = info;
    o.fallback_col = fallbackCol;
    o.yaw_pad = float2(s.yaw, (s.team_and_flags & (1u << 6)) != 0u ? 0.0 : 1.0);
    o.camoSrv = camoSrv;
    o.uv1 = inp.bone.xy;
    o.corner = CornerColor(inp.bone.z);
    o.sv_pos     = mul(float4(wp, 1.0), gFrame.gViewProj);
    o.cur_unjit  = mul(float4(wp, 1.0), gFrame.gViewProjUnjittered);
    o.prev_unjit = mul(float4(prev_wp, 1.0), gFrame.gPrevViewProjUnjittered);
    return o;
}

)HLSL" R"HLSL(
GBufferOut SoldierPS(SoldierPSIn inp)
{
    // Compute screen-space derivatives unconditionally before branches for gradient-safe Sobel cloth micro-normals!
    float3 dp1 = ddx(inp.wpos);
    float3 dp2 = ddy(inp.wpos);
    float2 duv1 = ddx(inp.uv);
    float2 duv2 = ddy(inp.uv);

    bool is_muzzle = (inp.info.w > 0.5);
    bool is_real   = (gPush.p2 != 0u);
    float partId   = inp.info.x;
    float3 geomN   = normalize(inp.wnrm);
    float3 N       = geomN;
    float3 col     = inp.fallback_col;
    float  rough   = 0.88;
    float  metal   = 0.02;
    float  warm    = 0.45;   // for infrared sights: TC gives skin 1, cloth a half and gear next to nothing
    float3 emis    = float3(0.0, 0.0, 0.0);

    if (is_muzzle) {
        if (B3On()) discard; // TC levels have their own flashes
        col = float3(1.0, 0.85, 0.35);
        emis = float3(5.5, 3.2, 0.85);
        rough = 0.20;
    } else if (is_real && gPush.p1 != 0u) {
        uint matFlags = asuint(gPush.f2.y);
        Texture2D<float4> albedoTex = ResourceDescriptorHeap[gPush.p1];
        float4 texel = albedoTex.SampleGrad(SampAniso16xWrap(), inp.uv, duv1, duv2);
        if ((matFlags & (1u << 18)) != 0u) {
            clip(texel.a - 0.35);
        }

        // M3 F6: Authentic TC CamoTile/ColorSwatch composited via BC3 _m* Mask.a (or fallback cloth saturation tint)
        uint maskSrv = asuint(gPush.f0.w);
        uint camoSrv = inp.camoSrv;
        float camoScale = gPush.f1.w;
        float2 duvCamo1 = duv1 * camoScale;
        float2 duvCamo2 = duv2 * camoScale;
        float cMax = max(texel.r, max(texel.g, texel.b));
        float cMin = min(texel.r, min(texel.g, texel.b));
        float sat  = (cMax - cMin) / max(cMax, 0.001);
        float3 graded = texel.rgb;
        if (camoSrv != 0u && camoSrv != 0xFFFFFFFFu) {
            if (camoScale > 0.1) {
                float mAlpha = 0.0;
                if (maskSrv != 0u && maskSrv != 0xFFFFFFFFu) {
                    Texture2D<float4> maskTex = ResourceDescriptorHeap[NonUniformResourceIndex(maskSrv)];
                    mAlpha = maskTex.SampleGrad(SampAniso16xWrap(), inp.uv, duv1, duv2).a;
                    warm = 0.0775 + 0.5 * mAlpha;
                } else {
                    mAlpha = (1.0 - smoothstep(0.08, 0.22, sat)) * smoothstep(0.10, 0.26, cMax) * 0.70;
                }
                if (mAlpha > 0.02) {
                    Texture2D<float4> camoTex = ResourceDescriptorHeap[NonUniformResourceIndex(camoSrv)];
                    float3 camoSample = camoTex.SampleGrad(SampAniso16xWrap(), inp.uv * camoScale, duvCamo1, duvCamo2).rgb;
                    float lum = dot(texel.rgb, float3(0.299, 0.587, 0.114));
                    float3 camoLit = saturate(camoSample * lerp(0.55, 1.45, lum));
                    graded = lerp(texel.rgb, camoLit, saturate(mAlpha));
                }
            }
        } else {
            float clothMask = (1.0 - smoothstep(0.08, 0.22, sat)) * smoothstep(0.10, 0.26, cMax);
            bool  isTeam1 = (inp.info.y < 1.5);
            float3 camoTint = isTeam1
                ? float3(1.16, 1.01, 0.74)
                : float3(0.76, 0.88, 0.67);
            graded = saturate(texel.rgb * lerp(float3(1.0, 1.0, 1.0), camoTint, clothMask * 0.92));
        }
        col = pow(max(graded, 0.0001), 2.2) * gPush.f1.rgb;

        // Real TC/TC2 Normal Map (BC5 XY Z-recon, 3-ch RGB, or object-space *_b_os) + UV-seam-safe Cotangent Sobel micro-detail
        uint nrmSrv = gPush.p3;
        uint specSrv = asuint(gPush.f2.x);
        bool isBc5 = (matFlags & 0x100u) != 0u;
        bool isObjSpaceNrm = (matFlags & 0x400u) != 0u;
        bool specIsBc4 = (matFlags & 0x4000u) != 0u;

        float3 dp2perp = cross(dp2, N);
        float3 dp1perp = cross(N, dp1);
        float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
        float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
        float maxLenSq = max(dot(T, T), dot(B, B));

        if (nrmSrv != 0u && nrmSrv != 0xFFFFFFFFu) {
            Texture2D<float4> nrmTex = ResourceDescriptorHeap[nrmSrv];
            float4 nSample = nrmTex.SampleGrad(SampAniso16xWrap(), inp.uv, duv1, duv2);
            if (isObjSpaceNrm) {
                float3 osN = nSample.xyz * 2.0 - 1.0;
                if (dot(osN, osN) > 0.08) {
                    osN = normalize(osN);
                    float cy = cos(inp.yaw_pad.x);
                    float sy = sin(inp.yaw_pad.x);
                    float3 wOsN = normalize(float3(osN.x * cy + osN.z * sy, osN.y, -osN.x * sy + osN.z * cy));
                    if (dot(wOsN, geomN) < -0.15) wOsN = normalize(float3(-wOsN.x, wOsN.y, -wOsN.z));
                    float blendW = smoothstep(-0.1, 0.35, dot(wOsN, geomN)) * 0.62;
                    N = normalize(lerp(geomN, wOsN, blendW));
                }
            } else if (maxLenSq > 1e-16) {
                float2 xy = nSample.xy * 2.0 - 1.0;
                float nz = isBc5 ? sqrt(saturate(1.0 - dot(xy, xy))) : (nSample.z * 2.0 - 1.0);
                if (!isBc5 && nz <= 0.001) nz = sqrt(saturate(1.0 - dot(xy, xy)));
                bool validNrm = isBc5
                    ? (dot(xy, xy) > 1e-4)
                    : (dot(float3(xy, nz), float3(xy, nz)) > 0.05 && !(abs(xy.x) < 0.015 && abs(xy.y) < 0.015 && nz > 0.90));
                if (validNrm) {
                    float invmax = rsqrt(maxLenSq);
                    float3 Tn = T * invmax;
                    float3 Bn = B * invmax;
                    N = normalize(geomN * max(nz, 0.22) + Tn * (xy.x * 0.92) + Bn * (xy.y * 0.92));
                }
            }
        }

        float camDist = length(inp.wpos - gFrame.gCamPosTime.xyz);
        float sobelFade = 1.0 - smoothstep(6.0, 28.0, camDist);
        if (sobelFade > 0.02 && maxLenSq > 1e-16 && maxLenSq < 36.0) {
            float eps = 1.0 / 2048.0;
            float hL = dot(albedoTex.SampleLevel(SampLinearWrap(), inp.uv - float2(eps, 0.0), 0).rgb, float3(0.30, 0.59, 0.11));
            float hR = dot(albedoTex.SampleLevel(SampLinearWrap(), inp.uv + float2(eps, 0.0), 0).rgb, float3(0.30, 0.59, 0.11));
            float hD = dot(albedoTex.SampleLevel(SampLinearWrap(), inp.uv - float2(0.0, eps), 0).rgb, float3(0.30, 0.59, 0.11));
            float hU = dot(albedoTex.SampleLevel(SampLinearWrap(), inp.uv + float2(0.0, eps), 0).rgb, float3(0.30, 0.59, 0.11));
            float invmax = rsqrt(maxLenSq);
            float3 Ts = T * invmax;
            float3 Bs = B * invmax;
            float dHdu = clamp(hL - hR, -0.18, 0.18);
            float dHdv = clamp(hD - hU, -0.18, 0.18);
            float microScale = (nrmSrv != 0u && nrmSrv != 0xFFFFFFFFu) ? 0.28 : 0.55;
            N = normalize(N + (Ts * dHdu + Bs * dHdv) * (microScale * sobelFade));
        }

        // Sample real TC *_s Specular/Cavity/Gloss texture when bound
        bool hasSpecTex = (specSrv != 0u && specSrv != 0xFFFFFFFFu);
        float3 sp = float3(0.18, 0.85, 0.25);
        if (hasSpecTex) {
            Texture2D<float4> specTex = ResourceDescriptorHeap[specSrv];
            float4 sRaw = specTex.Sample(SampAniso16xWrap(), inp.uv);
            sp = specIsBc4 ? float3(sRaw.r, 1.0, sRaw.r) : sRaw.rgb;
            col *= lerp(0.66, 1.06, sp.g);
        }

        // Authentic Matte TC Cloth / Kevlar / Leather / Skin PBR + Hardware Buckles
        float srgbLum = dot(graded, float3(0.299, 0.587, 0.114));
        bool  isHead  = (partId > 0.5 && partId < 1.5);
        bool  isLeg   = (partId > 1.5 && partId < 3.5);
        float warmSkin = smoothstep(0.03, 0.10, graded.r - graded.g)
                       * smoothstep(0.02, 0.08, graded.g - graded.b)
                       * smoothstep(0.22, 0.36, graded.r)
                       * (1.0 - smoothstep(0.84, 0.96, graded.r));
        float skinW   = isHead ? warmSkin : ((partId > 3.5 && partId < 5.5) ? warmSkin * 0.75 : 0.0);
        warm = lerp(warm, 1.0, skinW);
        bool  isGoggle = isHead && (srgbLum < 0.20) && (skinW < 0.25);
        bool  isDarkGear = (srgbLum < 0.18 && sat < 0.20 && skinW < 0.20);
        bool  isMetalBuckle = hasSpecTex && (sp.r > 0.65 && sp.b > 0.55 && skinW < 0.25);

        if (isGoggle) {
            rough = hasSpecTex ? lerp(0.42, 0.20, sp.b) : 0.36;
            metal = 0.12;
        } else if (isMetalBuckle) {
            rough = lerp(0.58, 0.28, sp.b);
            metal = lerp(0.18, 0.55, sp.r);
        } else if (isHead && skinW < 0.35) {
            rough = hasSpecTex ? lerp(0.84, 0.56, sp.b) : lerp(0.68, 0.78, srgbLum);
            metal = hasSpecTex ? clamp(sp.r * 0.14, 0.02, 0.14) : 0.05;
        } else if (isLeg && isDarkGear) {
            rough = hasSpecTex ? lerp(0.72, 0.44, sp.b) : 0.62;
            metal = 0.04;
        } else if (isDarkGear) {
            rough = hasSpecTex ? lerp(0.86, 0.62, sp.b) : 0.72;
            metal = hasSpecTex ? clamp(sp.r * 0.10, 0.0, 0.10) : 0.04;
        } else if (skinW > 0.35) {
            rough = 0.74;
            metal = 0.0;
        } else {
            float weave = ValueNoise2D(inp.uv * 110.0);
            float baseR = hasSpecTex ? clamp(lerp(0.95, 0.68, sp.b), 0.68, 0.96) : 0.89;
            rough = clamp(baseR + (weave - 0.5) * 0.06, 0.66, 0.96);
            metal = 0.0;
        }
    }

    // Ultra-subtle physically-grounded sun-rim light (zero pale halo!)
    if (!is_muzzle) {
        float3 V = normalize(gFrame.gCamPosTime.xyz - inp.wpos);
        float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
        float  ndotv = saturate(dot(N, V));
        float  sunSide = saturate(dot(N, sunDir) * 0.55 + 0.45) * saturate(sunDir.y * 2.2 + 0.20);
        float  rim = pow(1.0 - ndotv, 4.2) * sunSide;
        emis += gFrame.gSunColor.rgb * (rim * 0.015 * saturate(gFrame.gSunDirIntensity.w * 0.60));
    }

    if (inp.info.z > 0.5 && !is_muzzle && !B3On()) {
        col = lerp(col, float3(0.45, 0.04, 0.04), 0.45);
    }

    GBufferOut o;
    o.albedo_metallic  = float4(col, metal);
    o.normal_roughness = float4(N * 0.5 + 0.5, rough);
    // MaterialClass::SoldierCloth is 0.6; how warm it is goes along for the infrared sights
    o.emissive_flags   = float4(emis, B3On() ? 0.56 + 0.08 * warm * inp.yaw_pad.y : 0.60);
    o.velocity_geomN   = float4(ComputeMotionVel(inp.cur_unjit, inp.prev_unjit), OctEncode(geomN));
    return o;
}
)HLSL" R"HLSL(
// --- 4. GPU-Instanced Swaying Grass & Tropical Undergrowth (G-Buffer Foliage) ---
struct UndergrowthInstanceGpu
{
    float3 pos;
    float  scale;
    float  yaw;
    float  color_tint;
    uint   atlas_tile;
    float  pad;
};

struct UndergrowthPSIn
{
    float4 sv_pos     : SV_Position;
    float3 wpos       : TEXCOORD0;
    float3 wnrm       : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float4 extra      : TEXCOORD3; // x = topW, y = fade, z = color_tint, w = gust
    float2 terrain_uv : TEXCOORD4;
    float4 cur_unjit  : TEXCOORD5;
    float4 prev_unjit : TEXCOORD6;
};

UndergrowthPSIn UndergrowthVS(TerrainVSIn inp, uint inst_id : SV_InstanceID)
{
    StructuredBuffer<UndergrowthInstanceGpu> insts = ResourceDescriptorHeap[gPush.p0];
    UndergrowthInstanceGpu inst = insts[inst_id];

    float3 basePos = inst.pos;
    float scale = max(0.25, inst.scale);
    float dist = length(basePos - gFrame.gCamPosTime.xyz);
    float fade = 1.0 - smoothstep(120.0, 220.0, dist);
    float topW = saturate(1.0 - inp.uv.y);

    float cols = max(1.0, gPush.f0.x);
    float rows = max(1.0, gPush.f0.y);
    uint totalTiles = max(1u, uint(cols * rows));
    uint tIdx = inst.atlas_tile % totalTiles;
    uint col = tIdx % uint(cols);
    uint row = tIdx / uint(cols);
    float2 insetUV = float2(lerp(0.012, 0.988, inp.uv.x), lerp(0.006, 0.994, inp.uv.y));
    float2 atlasUV = (insetUV + float2(float(col), float(row))) / float2(cols, rows);

    UndergrowthPSIn o;
    o.uv = atlasUV;
    o.terrain_uv = float2(basePos.x / max(64.0, gFrame.gSkyHorizon.w) + 0.5,
                          0.5 + basePos.z / max(64.0, gFrame.gFogParams.y));

    if (fade < 0.01) {
        o.wpos = basePos;
        o.wnrm = float3(0.0, 1.0, 0.0);
        o.extra = float4(topW, 0.0, inst.color_tint, 0.5);
        o.sv_pos     = float4(0.0, 0.0, -10.0, 1.0);
        o.cur_unjit  = float4(0.0, 0.0, 1.0, 1.0);
        o.prev_unjit = float4(0.0, 0.0, 1.0, 1.0);
        return o;
    }

    float cy = cos(inst.yaw);
    float sy = sin(inst.yaw);
    float3 lp = inp.pos * (scale * lerp(0.35, 1.0, fade));
    float3 wp = float3(lp.x * cy + lp.z * sy, lp.y - 0.05, -lp.x * sy + lp.z * cy) + basePos;

    float isStorm = (gFrame.gThermalParams.z > 1.5 && gFrame.gThermalParams.z < 2.5) ? 1.0 : 0.0;
    float windSpeed = lerp(1.0, 1.65, isStorm);
    float windAmp = lerp(1.0, 2.05, isStorm);
    float t = gFrame.gCamPosTime.w * windSpeed;

    float rollingField = sin(t * 1.45 + dot(basePos.xz, float2(0.095, 0.062))) * 0.5 + 0.5;
    float wave1 = sin(t * 2.25 + basePos.x * 0.16 + basePos.z * 0.12);
    float wave2 = sin(t * 4.30 + basePos.x * 0.41 - basePos.z * 0.31) * 0.44;
    float tipFlutter = sin(t * 6.8 + wp.x * 1.9 + wp.z * 1.5) * 0.18;
    float gust = lerp(0.62, 1.28, rollingField);
    float bend = ((wave1 + wave2) * gust * 0.23 + tipFlutter * 0.14) * (topW * topW) * scale * windAmp;

    wp.x += bend * 0.92;
    wp.z += bend * 0.68;
    wp.y -= abs(bend) * 0.20;

    float3 ln = inp.normal;
    o.wpos = wp;
    o.wnrm = normalize(float3(ln.x * cy + ln.z * sy, ln.y, -ln.x * sy + ln.z * cy));
    o.extra = float4(topW, fade, inst.color_tint, rollingField);
    o.sv_pos     = mul(float4(wp, 1.0), gFrame.gViewProj);
    o.cur_unjit  = mul(float4(wp, 1.0), gFrame.gViewProjUnjittered);
    o.prev_unjit = mul(float4(wp, 1.0), gFrame.gPrevViewProjUnjittered);
    return o;
}

GBufferOut UndergrowthPS(UndergrowthPSIn inp, bool isFrontFace : SV_IsFrontFace)
{
    Texture2D<float4> atlasTex = ResourceDescriptorHeap[gPush.p1];
    float4 tex = atlasTex.Sample(SampAniso16xClamp(), inp.uv);
    float topW = inp.extra.x;
    float fade = inp.extra.y;
    float tint = inp.extra.z;
    float gust = inp.extra.w;
    float cut = (gPush.f0.z > 0.01) ? gPush.f0.z : 0.36;
    clip(tex.a * fade - cut);

    float3 groundCol = float3(0.32, 0.34, 0.22);
    if (gFrame.gBindlessE.y != 0u && gFrame.gBindlessE.y != 0xFFFFFFFFu) {
        Texture2D<float4> cmap = ResourceDescriptorHeap[gFrame.gBindlessE.y];
        groundCol = pow(max(cmap.Sample(SampAniso16xClamp(), saturate(inp.terrain_uv)).rgb, 0.001), 2.2);
    }

    float3 bladeCol = pow(max(tex.rgb, 0.001), 2.2) * lerp(0.76, 1.20, tint);
    float patchNoise = ValueNoise2D(inp.wpos.xz * 0.085 + float2(4.7, 9.1));
    float coastalZone = 1.0 - smoothstep(1.2, 6.2, inp.wpos.y - gFrame.gCamFwdWater.w);
    float3 rootTone = lerp(float3(0.54, 0.78, 0.44), float3(0.62, 0.76, 0.46), patchNoise);
    float3 tipTone  = lerp(float3(0.96, 1.18, 0.64), float3(1.22, 1.14, 0.70), saturate(coastalZone * 0.72 + patchNoise * 0.38));
    bladeCol *= lerp(rootTone, tipTone, smoothstep(0.18, 0.92, topW));
    bladeCol *= (0.94 + 0.12 * gust * topW);

    float3 albedo = lerp(groundCol * 0.80, bladeCol, lerp(0.46, 0.94, topW));
    float rootAO = lerp(0.42, 1.0, sqrt(max(topW, 0.0)));
    albedo *= rootAO;

    float3 geomN = normalize(isFrontFace ? inp.wnrm : -inp.wnrm);
    float3 N = normalize(lerp(geomN, float3(0.0, 1.0, 0.0), 0.56));
    GBufferOut o;
    o.albedo_metallic  = float4(saturate(albedo), 0.0);
    o.normal_roughness = float4(N * 0.5 + 0.5, 0.78);
    o.emissive_flags   = float4(0.0, 0.0, 0.0, 0.50); // MaterialClass::Foliage
    o.velocity_geomN   = float4(ComputeMotionVel(inp.cur_unjit, inp.prev_unjit), OctEncode(geomN));
    return o;
}

// --- 5. Translucent Vehicle Glass & Spinning Rotor Blur Forward HDR Pass ---
float4 TranslucentMeshPS(MeshPSIn inp, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    StructuredBuffer<GpuObjectDraw> objs = ResourceDescriptorHeap[gPush.p0];
    GpuObjectDraw obj = objs[inp.obj_idx];

    uint matFlags = asuint(gPush.f2.y);
    bool perSubmeshPush = (matFlags & 0x10000u) != 0u;
    uint albedoSrv = (gPush.p2 != 0u || perSubmeshPush) ? gPush.p2 : obj.tex_indices.x;
    bool isRotorBlur = (matFlags & 0x800u) != 0u;
    bool is1pCockpit = (obj.mat_params.w >= 3.5 && obj.mat_params.w < 5.5);

    float4 tex = float4(1.0, 1.0, 1.0, 0.45);
    if (albedoSrv != 0u && albedoSrv != 0xFFFFFFFFu) {
        Texture2D<float4> baseTex = ResourceDescriptorHeap[albedoSrv];
        tex = baseTex.Sample(SampAniso16xWrap(), inp.uv0);
    }

    // MaterialClass::SightMark: reticles, glowing dots and the black surround of TC's sights; the texture, if any,
    // says where the lines are
    if ((matFlags & 0xFFu) == 9u) {
        if (gPush.f1.a > 1.5)
        {
            // Our own sights: a ring and a dot, or a dot alone, which hang in the distance where the shot goes, in the middle of the picture.
            // One sees them through the glass alone, and only while one looks along the gun
            const bool bare = gPush.f1.a > 2.5;
            float3 to = normalize(inp.wpos - gFrame.gCamPosTime.xyz), ahead = normalize(gFrame.gCamFwdWater.xyz);
            float3 side = normalize(cross(float3(0.0, 1.0, 0.0), ahead)), over = cross(ahead, side);
            float2 at = float2(dot(to, side), dot(to, over)) / max(dot(to, ahead), 0.1);
            float r = length(at), fine = max(fwidth(r), 1e-5), thick = max(0.00085, fine * 0.75);
            float2 far = abs(at);
            float ring = 1.0 - smoothstep(thick, thick + fine, abs(r - 0.0185));
            float tick = (1.0 - smoothstep(thick, thick + fine, min(far.x, far.y))) * step(0.0185, r) * (1.0 - smoothstep(0.0255, 0.0255 + fine, r));
            float big = max(bare ? 0.0019 : 0.0012, fine), spot = 1.0 - smoothstep(big, big + fine, r);
            float glow = exp(-abs(r - 0.0185) * 420.0) * 0.10 + exp(-r * 520.0) * 0.16;
            if (bare) { ring = 0.0; tick = 0.0; glow = exp(-r * 360.0) * 0.22; }
            float along = smoothstep(0.9890, 0.9965, abs(dot(normalize(inp.wnrm), ahead)));
            float3 red = float3(1.0, 0.045, 0.020);
            float seen = saturate(max(max(ring, tick), spot) + glow) * along;
            return float4(red * 1.9, seen);
        }
        float mark = 1.0;
        if (albedoSrv != 0u && albedoSrv != 0xFFFFFFFFu) {
            // Finer than the pixels ask for: on long guns the reticle is so small that its lines would fade away
            Texture2D<float4> markTex = ResourceDescriptorHeap[albedoSrv];
            float3 fine = markTex.SampleGrad(SampAniso16xWrap(), inp.uv0, ddx(inp.uv0) * 0.3, ddy(inp.uv0) * 0.3).rgb;
            mark = max(dot(tex.rgb, float3(0.299, 0.587, 0.114)), dot(fine, float3(0.299, 0.587, 0.114))) * 1.15;
        }
        if (inp.uv0.x < -8.5) mark = inp.uv0.x + 10.0; // the shadow at the edge of a scope, whose corners say how dark it is
        return float4(pow(max(gPush.f1.rgb, 0.0), 2.2) * 2.6, saturate(mark * gPush.f1.a));
    }

    float3 N = normalize(inp.wnrm);
    if (!isFrontFace) N = -N;
    float3 V = normalize(gFrame.gCamPosTime.xyz - inp.wpos);
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float3 sunRad = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w;
    float3 H = normalize(sunDir + V);
    float ndotv = abs(dot(N, V));
    float fresnel = pow(saturate(1.0 - ndotv), 3.4);

    if (isRotorBlur) {
        float2 uvC = inp.uv0 * 2.0 - 1.0;
        float uvRad = saturate(length(uvC));
        float ang = atan2(uvC.y, uvC.x);
        float streaks = 0.68 + 0.32 * sin(ang * 4.0 + gFrame.gCamPosTime.w * 28.0);
        float disc = saturate(smoothstep(0.04, 0.20, uvRad) * (1.0 - smoothstep(0.74, 1.02, uvRad)));
        float hasTexA = step(tex.a, 0.96);
        float alpha = saturate(lerp((0.14 + 0.24 * disc) * streaks, tex.a * 0.52 * (0.70 + 0.30 * streaks), hasTexA));
        bool isMask = hasTexA < 0.5 && gPush.f1.a < 0.9; // TC's picture of turning blades: how much of the sky they hide
        if (isMask) alpha = saturate(tex.r * 1.1) * gPush.f1.a;
        alpha *= lerp(0.55, 1.0, ndotv * 0.6 + 0.4);
        if (alpha < 0.02) discard;

        float luma = isMask ? 0.30 : dot(tex.rgb, float3(0.299, 0.587, 0.114));
        if (isMask) tex.rgb = luma;
        float3 rotorAlb = pow(max(lerp(float3(luma, luma, luma), tex.rgb, 0.22) * float3(0.24, 0.26, 0.30), 0.001), 2.2);
        float spec = pow(saturate(dot(N, H)), 64.0) * 0.65 * streaks;
        float3 col = rotorAlb * (gFrame.gSkyHorizon.rgb * 0.35 + sunRad * 0.45) + sunRad * spec + EvaluateSky(reflect(-V, N)) * (0.16 + 0.26 * fresnel);
        return float4(col, alpha);
    }

    float3 tint = obj.color_tint.rgb * gPush.f1.rgb;
    float3 baseCol = pow(max(tex.rgb * tint, 0.001), 2.2);
    if (B3On()) {
        // Glass: the dirt on it is lit like paint, the rest only mirrors
        B3Surface s;
        s.pos = inp.wpos;
        s.N = N;
        s.V = V;
        s.albedo = saturate(baseCol);
        s.metallic = 0.0;
        s.rough = 0.08;
        s.ao = 1.0;
        s.baked = B3BakedOn(obj, inp.uv1_meta, inp.wpos, N);
        s.sun = saturate(s.baked.a * 4.0);
        s.kind = 0u;
        s.warm = 0.0;
        float dirt = is1pCockpit ? min(tex.a * 0.28, 0.16) : saturate(tex.a) * 0.35;
        float back = 0.04 + 0.96 * pow(1.0 - saturate(ndotv), 5.0);
        float3 lit = B3Light(s) * dirt;
        float3 seen = B3Mirror(inp.wpos, N, reflect(-V, N), 0.06) * back;
        float cover = saturate(dirt + back * 0.6);
        return float4(B3Fog((lit + seen) / max(cover, 0.02), inp.wpos), cover);
    }
    float spec = pow(saturate(dot(N, H)), 140.0) * (0.45 + 0.85 * fresnel);
    float3 env = EvaluateSky(reflect(-V, N)) * (0.14 + 0.62 * fresnel);
    float3 col = baseCol * (gFrame.gSkyHorizon.rgb * 0.25 + sunRad * 0.35) + env + sunRad * spec;
    float alpha = is1pCockpit ? saturate(min(tex.a * 0.28, 0.16) + fresnel * 0.15) : saturate(max(tex.a, 0.24 + fresnel * 0.55));
    if (gFrame.gThermalParams.x > 0.5) {
        float tGlass = 0.14 + 0.08 * fresnel;
        return float4(tGlass, tGlass, tGlass, alpha);
    }
    float dist = length(gFrame.gCamPosTime.xyz - inp.wpos);
    float fogStart = gFrame.gFogColorStart.w;
    float fogEnd = max(gFrame.gFogParams.x, fogStart + 10.0);
    float fogAmt = saturate((dist - fogStart) / (fogEnd - fogStart));
    fogAmt = fogAmt * fogAmt * (3.0 - 2.0 * fogAmt);
    col = lerp(col, gFrame.gFogColorStart.rgb, fogAmt * 0.72);
    return float4(col, alpha);
}

// --- 4. Compute Skinning (4-Bone LBS into Dynamic BLAS Vertex Buffer) ---
[numthreads(64, 1, 1)]
void SkinMeshCS(uint3 dtid : SV_DispatchThreadID)
{
    uint vid = dtid.x;
    if (vid >= gPush.p3) return;

    StructuredBuffer<MeshVertexGpu> srcVb = ResourceDescriptorHeap[gPush.p0];
    StructuredBuffer<uint2> skinVb = ResourceDescriptorHeap[gPush.p1];
    RWStructuredBuffer<MeshVertexGpu> dstVb = ResourceDescriptorHeap[gPush.p2];

    MeshVertexGpu v = srcVb[vid];
    uint palOfs = asuint(gPush.f0.x);
    uint boneCnt = asuint(gPush.f0.y);
    if (boneCnt > 0u && palOfs != 0xFFFFFFFFu && gFrame.gBindlessG.y != 0u && gFrame.gBindlessG.y != 0xFFFFFFFFu) {
        uint2 sraw = skinVb[vid];
        uint4 bi = uint4(
            (sraw.x >>  0) & 0xFFu,
            (sraw.x >>  8) & 0xFFu,
            (sraw.x >> 16) & 0xFFu,
            (sraw.x >> 24) & 0xFFu);
        float4 bw = float4(
            float((sraw.y >>  0) & 0xFFu),
            float((sraw.y >>  8) & 0xFFu),
            float((sraw.y >> 16) & 0xFFu),
            float((sraw.y >> 24) & 0xFFu)) * (1.0 / 255.0);
        float3 sp = v.pos;
        float3 sn = v.normal;
        float3 st = v.tangent.xyz;
        ApplySkinningLBS(gFrame.gBindlessG.y, palOfs, boneCnt, bi, bw, sp, sn, st);
        v.pos = sp;
        v.normal = sn;
        v.tangent.xyz = st;
    }
    dstVb[vid] = v;
}
)HLSL";

// ============================================================================
// DXR 1.1 Hardware Ray Tracing Compute Passes (Part A: Shadows, GI, SVGF, Reflections)
// ============================================================================
inline constexpr const char* kDx12RtPassesHLSL = R"HLSL(
// AMBIENT OCCLUSION OFF: what the rays below find in a usual street, for all alike. The more a surface looks up, the
// more of the sky it sees; the rest is ground in the sun, in the colour it has here
float3 UsualIndirectLight(float3 N, float3 wpos)
{
    float up = saturate(N.y * 0.5 + 0.5), hit = 0.95 - 0.6 * up;
    float3 sun = gFrame.gSunColor.rgb * saturate(normalize(gFrame.gSunDirIntensity.xyz).y * 2.2 + 0.15) * gFrame.gSunDirIntensity.w * 0.25;
    float3 ground = DecodeHitBounceAlbedo(0x00FFFFFFu, 0u, wpos) * (sun + gFrame.gSkyHorizon.rgb * 0.14);
    float3 sky = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, up) * 0.62;
    return lerp(sky, ground, hit) * (1.0 - 0.55 * hit);
}

// --- Pass 2A: DXR 1.1 Hardware Ray-Traced Soft Sun Shadows + RTAO + 1-Bounce Sky/Sun GI ---
float4 RtShadowsGi(uint2 tid)
{
    Texture2D<float>  depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> nrmTex   = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> emsTex   = ResourceDescriptorHeap[gFrame.gBindlessA.z];

    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999) return float4(1.0, 1.0, 1.0, 1.0); // Sky pixel: unshadowed, full AO
    // 1P Weapon Viewmodel / Cockpit uses compressed [0..0.04] depth: trace shadow from camera position instead of distorted depth!
    float surfFlag = emsTex.Load(int3(tid.xy, 0)).w;
    bool is1pOverlay = (surfFlag > 0.90);
    bool isFoliageSurf = (surfFlag >= 0.45 && surfFlag < 0.55);
    // People stand in the scene as rigid parts that do not follow their cloth exactly (mask 16)
    bool isPerson = (surfFlag >= 0.55 && surfFlag < 0.65);
    uint seenByRays = isPerson ? 0xEFu : 0xFFu;

    float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;
    float3 wpos = is1pOverlay ? (gFrame.gCamPosTime.xyz + gFrame.gCamFwdWater.xyz * 0.45) : ReconstructWorldPos(uv, depth);
    float3 N = normalize(nrmTex.Load(int3(tid.xy, 0)).xyz * 2.0 - 1.0);
    float3 geomN = N;
    if (gFrame.gBindlessF.z != 0u && gFrame.gBindlessF.z != 0xFFFFFFFFu) {
        Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
        geomN = OctDecode(velTex.Load(int3(tid.xy, 0)).ba);
    }
    float sceneDist = is1pOverlay ? 0.45 : length(wpos - gFrame.gCamPosTime.xyz);
    float rayBias = max(0.04, sceneDist * 0.00045);

    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float frameIdx = gFrame.gThermalParams.w;

    // Blue-noise-like temporal rotation per pixel
    float ign0 = InterleavedGradientNoise(float2(tid.xy), frameIdx);
    float ign1 = InterleavedGradientNoise(float2(tid.xy) + float2(37.0, 17.0), frameIdx + 1.0);

    float shadowVis = 1.0;
    float3 giBounce = float3(0.0, 0.0, 0.0);
    float aoVis = 1.0;

    if (gFrame.gSkyTop.w > 0.5) {
        // 1. Soft Sun-Disc Ray-Traced Shadow (0.53 deg angular sun radius!)
        float3 sT, sB;
        BuildOrthonormalBasis(sunDir, sT, sB);
        float r = sqrt(ign0) * 0.011;
        float phi = ign1 * kTwoPi;
        float3 jitterSun = normalize(sunDir + (sT * cos(phi) + sB * sin(phi)) * r);

        if (dot(geomN, sunDir) > 0.005 || isFoliageSurf) {
            RayDesc sRay;
            sRay.Origin = wpos + geomN * rayBias + sunDir * 0.03;
            sRay.Direction = jitterSun;
            sRay.TMin = 0.05;
            sRay.TMax = 1800.0;

            RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> sq;
            sq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, seenByRays, sRay);
            while (sq.Proceed()) {}
            if (sq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
                shadowVis = 0.0;
            } else if (isPerson) {
                sRay.TMin = 0.10;
                sRay.TMax = 40.0;
                RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> pq;
                pq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0x10, sRay);
                while (pq.Proceed()) {}
                if (pq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) shadowVis = 0.0;
            }
        } else {
            shadowVis = 0.0;
        }

        // 2. 2-Ray Cosine-Weighted Hemisphere RTAO + 1-Bounce Sky & Material-LUT GI!
        if (gFrame.gOptions.y > 0.5) return float4(UsualIndirectLight(N, wpos), shadowVis);
        float3 nT, nB;
        BuildOrthonormalBasis(N, nT, nB);
        float3 skySum = float3(0.0, 0.0, 0.0);
        float aoSum = 0.0;

        [unroll]
        for (int b = 0; b < 2; ++b) {
            float u1 = frac(ign0 + 0.5 * float(b) + 0.21);
            float u2 = frac(ign1 + 0.37 * float(b) + 0.63);
            float cosT = sqrt(u1);
            float sinT = sqrt(max(0.0, 1.0 - u1));
            float az = u2 * kTwoPi;
            float3 hemiDir = normalize(nT * (cos(az) * sinT) + nB * (sin(az) * sinT) + N * cosT);
            float hDotG = dot(hemiDir, geomN);
            if (hDotG < 0.05) {
                hemiDir = normalize(hemiDir + geomN * (0.12 - hDotG));
            }

            RayDesc giRay;
            giRay.Origin = wpos + geomN * rayBias;
            giRay.Direction = hemiDir;
            giRay.TMin = 0.06;
            giRay.TMax = 28.0; // Local AO + 1-bounce building/ground GI radius

            RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> gq;
            gq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, seenByRays, giRay);
            while (gq.Proceed()) {}

            if (gq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
                float hitT = gq.CommittedRayT();
                float occ = saturate(hitT / 14.0);
                aoSum += lerp(0.18, 1.0, occ);

                // 1-Bounce indirect sunlit surface bounce from per-submesh Material LUT / Terrain Colormap!
                float3 hitWpos = giRay.Origin + hemiDir * hitT;
                uint hitInstId = gq.CommittedInstanceID();
                uint hitGeomIdx = gq.CommittedGeometryIndex();
                float3 bounceCol = DecodeHitBounceAlbedo(hitInstId, hitGeomIdx, hitWpos);
                float3 bounceEmit = DecodeHitEmissive(hitInstId, hitGeomIdx);
                float sunFactor = saturate(sunDir.y * 2.2 + 0.15) * gFrame.gSunDirIntensity.w * 0.42;
                skySum += bounceCol * gFrame.gSunColor.rgb * sunFactor * (0.35 + 0.65 * occ);
                skySum += bounceCol * gFrame.gSkyHorizon.rgb * 0.14 + bounceEmit * 0.65;
            } else {
                aoSum += 1.0;
                skySum += EvaluateSky(hemiDir) * 0.62;
            }
        }
        aoVis = aoSum * 0.5;
        giBounce = skySum * 0.5;
    } else {
        aoVis = 1.0;
        giBounce = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, saturate(N.y * 0.5 + 0.5)) * 0.55;
    }

    // What the rays have hit is in giBounce already. Counted once more it makes the shaded side of a dark hull black
    if (surfFlag > 0.165 && surfFlag < 0.19) aoVis = lerp(aoVis, 1.0, 0.8);

    // Pack: rgb = 1-bounce GI + Sky Irradiance * AO, a = Soft RT Sun Shadow [0..1]
    return float4(giBounce * aoVis, shadowVis);
}

[numthreads(8, 8, 1)]
void RtShadowsGiCS(uint3 tid : SV_DispatchThreadID)
{
    RWTexture2D<float4> outRt = ResourceDescriptorHeap[gFrame.gBindlessB.y];
    if (all(tid.xy < uint2(gFrame.gScreenSize.xy))) outRt[tid.xy] = RtShadowsGi(tid.xy);
}

// One run for two neighbours
[numthreads(8, 8, 1)]
void RtShadowsGiPairsCS(uint3 tid : SV_DispatchThreadID)
{
    RWTexture2D<float4> outRt = ResourceDescriptorHeap[gFrame.gBindlessB.y];
    uint2 dim = uint2(gFrame.gScreenSize.xy), at = uint2(tid.x * 2u, tid.y), last = uint2(min(at.x + 1u, dim.x - 1u), at.y);
    if (any(at >= dim)) return;
    [loop]
    for (uint k = 0u; k < 2u; ++k)
    {
        float4 lit = RtShadowsGi(at);
        outRt[at] = lit;
        if (at.x == last.x) break;
        if (OnOneSurface(at, last)) { outRt[last] = lit; break; }
        at = last;
    }
}

// --- Pass 2B: Spatio-Temporal Edge-Aware SVGF Denoiser for RT Shadows + GI ---
[numthreads(8, 8, 1)]
void RtDenoiseCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;

    Texture2D<float>  depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> nrmTex   = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> rawRt    = ResourceDescriptorHeap[gFrame.gBindlessB.x];
    Texture2D<float4> histRt   = ResourceDescriptorHeap[gFrame.gBindlessC.x];
    RWTexture2D<float4> outRt  = ResourceDescriptorHeap[gFrame.gBindlessB.w];

    float cDepth = depthTex.Load(int3(tid.xy, 0));
    if (cDepth >= 0.99999) {
        outRt[tid.xy] = float4(1.0, 1.0, 1.0, 1.0);
        return;
    }
    float3 cNrm = normalize(nrmTex.Load(int3(tid.xy, 0)).xyz * 2.0 - 1.0);

    // 3x3 Bilateral Edge-Aware Spatial Filter (preserves crisp shadow edges & corner creases!)
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float4 least = float4(1e6, 1e6, 1e6, 1e6), most = -least;
    float wSum = 0.0;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 sp = clamp(int2(tid.xy) + int2(dx, dy), int2(0, 0), int2(dim) - int2(1, 1));
            float sDepth = depthTex.Load(int3(sp, 0));
            float3 sNrm = normalize(nrmTex.Load(int3(sp, 0)).xyz * 2.0 - 1.0);
            float wD = exp(-abs(sDepth - cDepth) * 420.0);
            float wN = pow(max(dot(cNrm, sNrm), 0.0), 16.0);
            float wK = ((dx == 0 && dy == 0) ? 2.0 : ((dx == 0 || dy == 0) ? 1.0 : 0.65));
            float w = wD * wN * wK;
            float4 seen = rawRt.Load(int3(sp, 0));
            sum += seen * w;
            wSum += w;
            if (wD * wN > 0.2) {
                least = min(least, seen);
                most = max(most, seen);
            }
        }
    }
    float4 filtered = (wSum > 1e-4) ? (sum / wSum) : rawRt.Load(int3(tid.xy, 0));

    // Temporal Reprojection using dynamic-object motion vectors!
    if (gFrame.gCloudStyle.w < 0.5) {
        float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;
        float2 prevUV = uv;
        bool validPrev = false;
        if (gFrame.gBindlessF.z != 0u && gFrame.gBindlessF.z != 0xFFFFFFFFu) {
            Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
            prevUV = uv + velTex.Load(int3(tid.xy, 0)).rg;
            validPrev = true;
        } else {
            float3 wpos = ReconstructWorldPos(uv, cDepth);
            float4 prevClip = mul(float4(wpos, 1.0), gFrame.gPrevViewProjUnjittered);
            if (prevClip.w > 0.05) {
                float2 prevNdc = prevClip.xy / prevClip.w;
                prevUV = float2(prevNdc.x * 0.5 + 0.5, 0.5 - prevNdc.y * 0.5);
                validPrev = true;
            }
        }
        if (validPrev && all(prevUV >= 0.002) && all(prevUV <= 0.998)) {
            float4 prevVal = histRt.SampleLevel(SampLinearClamp(), prevUV, 0);
            float4 clampedHist = clamp(prevVal, filtered * 0.55 - 0.12, filtered * 1.45 + 0.12);
            // The rays of this picture bound the past: no dark trail behind somebody who ran by, no shadow that lags behind him
            clampedHist.a = clamp(clampedHist.a, least.a - 0.04, most.a + 0.04);
            filtered = lerp(filtered, clampedHist, 0.78);
        }
    }

    outRt[tid.xy] = filtered;
}

// --- Pass 2C: DXR 1.1 Hardware Ray-Traced Glossy, Metallic & Water Reflections ---
[numthreads(8, 8, 1)]
void RtReflectionsCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;

    Texture2D<float>  depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> nrmTex   = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> emsTex   = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    RWTexture2D<float4> outRef = ResourceDescriptorHeap[gFrame.gBindlessC.z];

    float depth = depthTex.Load(int3(tid.xy, 0));
    if (depth >= 0.99999) {
        outRef[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float4 nrmRough = nrmTex.Load(int3(tid.xy, 0));
    float rough = nrmRough.a;
    float surfTag = emsTex.Load(int3(tid.xy, 0)).a;
    bool isGlossyClass = (surfTag > 0.25 && surfTag < 0.45) || (surfTag > 0.90);
    bool isCarcClass = (surfTag >= 0.15 && surfTag < 0.25);
    float maxRough = (surfTag < 0.05) ? 0.36 : (isGlossyClass ? 0.78 : (isCarcClass ? 0.52 : 0.30));
    if (rough > maxRough) {
        outRef[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;
    float3 wpos = ReconstructWorldPos(uv, depth);
    float3 N = normalize(nrmRough.xyz * 2.0 - 1.0);
    float3 geomN = N;
    if (gFrame.gBindlessF.z != 0u && gFrame.gBindlessF.z != 0xFFFFFFFFu) {
        Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
        geomN = OctDecode(velTex.Load(int3(tid.xy, 0)).ba);
    }
    float sceneDist = length(wpos - gFrame.gCamPosTime.xyz);
    float rayBias = max(0.04, sceneDist * 0.00045);

    float3 V = normalize(gFrame.gCamPosTime.xyz - wpos);
    float3 R = reflect(-V, N);

    float3 reflCol = EvaluateSkyIBL(R, N, rough);
    float hitMask = 0.0;

    if (gFrame.gSkyTop.w > 0.5) {
        float ign0 = InterleavedGradientNoise(float2(tid.xy), gFrame.gThermalParams.w);
        float ign1 = InterleavedGradientNoise(float2(tid.xy) + float2(29.0, 41.0), gFrame.gThermalParams.w + 1.0);
        float3 rT, rB;
        BuildOrthonormalBasis(R, rT, rB);
        if (surfTag > 0.90) {
            // What the player holds is looked at from half a metre away. One thrown ray for each pixel covers its metal with dots; several
            // spread over the whole shine of a rough surface make it soft, as it is
            const uint kRays = 6u;
            float3 sum = float3(0.0, 0.0, 0.0);
            float wide = min(rough * rough * 0.9, 0.42);
            for (uint k = 0u; k < kRays; ++k) {
                float a = (float(k) + ign0) * 2.3999632, far = sqrt((float(k) + 0.5) / float(kRays)) * wide;
                RayDesc gRay;
                gRay.Origin = wpos + geomN * rayBias;
                gRay.Direction = normalize(R + (rT * cos(a) + rB * sin(a)) * far);
                gRay.TMin = 0.06;
                gRay.TMax = 450.0;
                RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> gq;
                gq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, gRay);
                while (gq.Proceed()) {}
                if (gq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
                    float3 at = gRay.Origin + gRay.Direction * gq.CommittedRayT();
                    float3 seen = DecodeHitBounceAlbedo(gq.CommittedInstanceID(), gq.CommittedGeometryIndex(), at);
                    float high = saturate(normalize(gFrame.gSunDirIntensity.xyz).y * 2.5 + 0.25) * gFrame.gSunDirIntensity.w;
                    sum += seen * (gFrame.gSunColor.rgb * high * 0.65 + gFrame.gSkyHorizon.rgb * 0.35) + DecodeHitEmissive(gq.CommittedInstanceID(), gq.CommittedGeometryIndex());
                } else {
                    sum += reflCol * 0.70; // as much as the light pass gives the bare sky
                }
            }
            outRef[tid.xy] = float4(sum / float(kRays), 1.0);
            return;
        }
        float coneSpread = rough * rough * 0.24;
        float3 traceR = normalize(R + (rT * (ign0 - 0.5) + rB * (ign1 - 0.5)) * coneSpread);
        if (dot(traceR, geomN) < 0.02) traceR = normalize(lerp(traceR, R, 0.75));

        RayDesc rRay;
        rRay.Origin = wpos + geomN * rayBias;
        rRay.Direction = traceR;
        rRay.TMin = 0.06;
        rRay.TMax = 450.0;

        RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
        rq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, rRay);
        while (rq.Proceed()) {}
        if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
            float3 hitWpos = rRay.Origin + rRay.Direction * rq.CommittedRayT();
            uint hitInstId = rq.CommittedInstanceID();
            uint hitGeomIdx = rq.CommittedGeometryIndex();
            float3 bounce = DecodeHitBounceAlbedo(hitInstId, hitGeomIdx, hitWpos);
            float3 bounceEmit = DecodeHitEmissive(hitInstId, hitGeomIdx);
            float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
            float sunAmt = saturate(sunDir.y * 2.5 + 0.25) * gFrame.gSunDirIntensity.w;
            reflCol = bounce * (gFrame.gSunColor.rgb * sunAmt * 0.65 + gFrame.gSkyHorizon.rgb * 0.35) + bounceEmit;
            hitMask = 1.0;
        }
    }

    outRef[tid.xy] = float4(reflCol, hitMask);
}
)HLSL";

// ============================================================================
// Deferred PBR + Volumetric Clouds + Ray-Traced Volumetric Sun Shafts & Dust Fog + TAA/TC Post (Part B)
// ============================================================================
inline constexpr const char* kDx12DeferredPostHLSL = R"HLSL(
// --- Pass 3: Deferred PBR + Volumetric Clouds + Ray-Traced Volumetric Sun Shafts & Dust Fog ---
struct DustVolumeGpu
{
    float4 pos_radius; // xyz = world pos, w = radius
    float4 col_alpha;  // rgb = dust linear color, w = density [0..1]
};

float SampleVolumetricCloud(float3 p)
{
    float cb = gFrame.gCloudParams.x;
    float ct = gFrame.gCloudParams.y;
    if (p.y < cb || p.y > ct) return 0.0;
    float h = saturate((p.y - cb) / max(ct - cb, 1.0));
    float heightMask = smoothstep(0.0, 0.22, h) * (1.0 - smoothstep(0.68, 1.0, h));
    float2 wind = float2(gFrame.gCamPosTime.w * 7.5, gFrame.gCamPosTime.w * 3.8);
    float n = Fbm2D((p.xz + wind) * 0.00145);
    float cov = lerp(0.58, 0.34, saturate(gFrame.gCloudParams.z));
    return saturate((n - cov) / max(1.0 - cov, 0.05)) * heightMask * gFrame.gCloudParams.w;
}

[numthreads(8, 8, 1)]
void DeferredLightingCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;

    Texture2D<float4> albTex   = ResourceDescriptorHeap[gFrame.gBindlessA.x];
    Texture2D<float4> nrmTex   = ResourceDescriptorHeap[gFrame.gBindlessA.y];
    Texture2D<float4> emsTex   = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    Texture2D<float>  depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> rtTex    = ResourceDescriptorHeap[gFrame.gBindlessB.z];
    Texture2D<float4> reflTex  = ResourceDescriptorHeap[gFrame.gBindlessC.y];
    RWTexture2D<float4> outHdr = ResourceDescriptorHeap[gFrame.gBindlessD.x];

    float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;
    float depth = depthTex.Load(int3(tid.xy, 0));
    float3 camPos = gFrame.gCamPosTime.xyz;
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float3 sunRad = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w;

    float3 farPos = ReconstructWorldPos(uv, 1.0);
    float3 rayDir = normalize(farPos - camPos);

    float3 hdr = float3(0.0, 0.0, 0.0);
    float sceneDist = 2400.0;

    if (depth >= 0.99999) {
        // Sky + Volumetric Cumulus Cloud Deck
        hdr = EvaluateSky(rayDir);
        if (rayDir.y > 0.015) {
            float t0 = (gFrame.gCloudParams.x - camPos.y) / rayDir.y;
            float t1 = (gFrame.gCloudParams.y - camPos.y) / rayDir.y;
            if (t1 > 0.0) {
                t0 = max(t0, 0.0);
                t1 = min(t1, 4200.0);
                float dt = (t1 - t0) / 24.0;
                float jitter = InterleavedGradientNoise(float2(tid.xy), gFrame.gThermalParams.w);
                float trans = 1.0;
                float3 cloudLight = float3(0.0, 0.0, 0.0);
                float cosA = dot(rayDir, sunDir);
                float hg = 0.45 + 0.55 * pow(saturate(cosA), 4.0);
                [loop]
                for (int s = 0; s < 24 && trans > 0.03; ++s) {
                    float t = t0 + (float(s) + jitter) * dt;
                    float3 p = camPos + rayDir * t;
                    float d = SampleVolumetricCloud(p);
                    if (d > 0.004) {
                        float dSun = SampleVolumetricCloud(p + sunDir * 42.0);
                        float beer = exp(-dSun * 2.4);
                        float3 lit = gFrame.gCloudStyle.rgb * (sunRad * beer * hg * 0.72 + gFrame.gSkyTop.rgb * 0.34);
                        float alpha = 1.0 - exp(-d * dt * 0.014);
                        cloudLight += trans * lit * alpha;
                        trans *= (1.0 - alpha);
                    }
                }
                hdr = hdr * trans + cloudLight;
            }
        }
    } else {
        float4 albMet = albTex.Load(int3(tid.xy, 0));
        float4 nrmRgh = nrmTex.Load(int3(tid.xy, 0));
        float4 emsFlg = emsTex.Load(int3(tid.xy, 0));
        float4 rtData = rtTex.Load(int3(tid.xy, 0));

        bool is1pOverlay = (emsFlg.w > 0.90);
        float3 wpos = is1pOverlay ? (camPos + rayDir * 0.45) : ReconstructWorldPos(uv, depth);
        sceneDist = is1pOverlay ? 0.45 : length(wpos - camPos);
        float3 V = normalize(camPos - wpos);

        float3 albedo = albMet.rgb;
        float metallic = albMet.a;
        float3 N = normalize(nrmRgh.xyz * 2.0 - 1.0);
        float roughness = clamp(nrmRgh.a, 0.04, 1.0);

        float sunVis = saturate(rtData.a);
        float3 giIrradiance = rtData.rgb;
        float matTag = emsFlg.w;
        bool isCarcMatte    = (!is1pOverlay && matTag >= 0.15 && matTag < 0.25);
        bool isBareMetal    = (!is1pOverlay && matTag >= 0.25 && matTag < 0.35);
        bool isClearcoat    = (!is1pOverlay && matTag >= 0.35 && matTag < 0.45);
        bool isFoliageMat   = (!is1pOverlay && matTag >= 0.45 && matTag < 0.55);
        bool isSoldierCloth = (!is1pOverlay && matTag >= 0.55 && matTag < 0.65);

        // Short-range Screen-Space Contact Shading for boots, tires, tracks & grounded props
        if (!is1pOverlay && sunVis > 0.05 && dot(N, sunDir) > 0.05 && sceneDist < 78.0) {
            float contactOcc = 0.0;
            float rayStep = clamp(sceneDist * 0.012, 0.08, 0.35);
            [unroll]
            for (int cs = 1; cs <= 4; ++cs) {
                float3 sp = wpos + N * 0.04 + sunDir * (rayStep * float(cs));
                float4 sc = mul(float4(sp, 1.0), gFrame.gViewProj);
                if (sc.w > 0.05) {
                    float2 suv = float2(sc.x / sc.w * 0.5 + 0.5, 0.5 - sc.y / sc.w * 0.5);
                    if (all(suv >= 0.002) && all(suv <= 0.998)) {
                        float sd = depthTex.SampleLevel(SampPointClamp(), suv, 0);
                        if (sd < 0.99999) {
                            float rayDepth = sc.z / sc.w;
                            float dz = rayDepth - sd;
                            if (dz > 0.00015 && dz < 0.0045) {
                                contactOcc = max(contactOcc, 1.0 - float(cs - 1) * 0.22);
                            }
                        }
                    }
                }
            }
            sunVis *= lerp(1.0, 0.38, contactOcc * (1.0 - smoothstep(45.0, 78.0, sceneDist)));
        }

        // Direct Sun PBR shaded by DXR 1.1 Soft Ray-Traced Sun Shadows + MaterialClass differentiation!
        if (isFoliageMat) {
            float wrapNdotL = saturate((dot(N, sunDir) + 0.34) / 1.34);
            float3 sssLeaf = albedo * float3(1.12, 1.38, 0.42) * pow(saturate(dot(-V, sunDir)), 3.0) * (0.25 + 0.75 * sunVis) * 0.48;
            hdr += (albedo / kPi * wrapNdotL * sunVis + sssLeaf) * sunRad;
        } else {
            float effMetal = isCarcMatte ? min(metallic, 0.22) : (isSoldierCloth ? min(metallic, 0.15) : metallic);
            hdr += EvalDirectPBR(N, V, sunDir, albedo, effMetal, roughness, sunRad * sunVis);
            if (isClearcoat) {
                hdr += EvalClearcoatGGX(N, V, sunDir, 0.08) * sunRad * sunVis;
            }
        }

        // Indirect Diffuse (1-Bounce RT Sky & Sandstone/Sand GI + Weather Ambient)
        float3 envAmb = lerp(giIrradiance, gFrame.gAmbientWeather.rgb, gFrame.gAmbientWeather.w * 0.35);
        if (isFoliageMat) {
            float ambLuma = dot(envAmb, float3(0.299, 0.587, 0.114));
            envAmb = lerp(envAmb, float3(0.76, 1.02, 0.54) * max(ambLuma, 0.12), 0.68);
        }
        float3 F0 = isCarcMatte ? lerp(float3(0.025, 0.025, 0.025), albedo, min(metallic, 0.22))
                                : lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
        float NdotV = max(dot(N, V), 0.0);
        hdr += albedo * (1.0 - metallic) * envAmb * (isSoldierCloth ? 0.84 : 0.92);

        if (isSoldierCloth) {
            // Charlie-like grazing cloth sheen (subtle micro-fiber scatter, zero sky-mirror plastic!)
            float clothSheen = pow(1.0 - NdotV, 4.0) * 0.14 * (0.35 + 0.65 * sunVis);
            hdr += albedo * clothSheen * sunRad * 0.22;
        }

        // Indirect Specular / DXR 1.1 Glossy Reflections + Specular IBL Probe Fallback
        float4 rtRefl = reflTex.Load(int3(tid.xy, 0));
        float3 R = reflect(-V, N);
        float3 skySpec = EvaluateSkyIBL(R, N, roughness) * 0.65;
        float3 envBrdf = EnvBRDFApprox(F0, roughness, NdotV);
        bool isGlossyClass = isBareMetal || isClearcoat || is1pOverlay;
        float reflCutoff = (matTag < 0.05) ? 0.38 : (isGlossyClass ? 0.78 : (isCarcMatte ? 0.52 : 0.36));
        float reflBlend = 1.0 - smoothstep(0.14, reflCutoff, roughness);
        float3 specEnv = lerp(skySpec, lerp(skySpec, rtRefl.rgb, saturate(rtRefl.a * 0.85 + 0.15)), reflBlend);
        float reflGain = isFoliageMat ? 0.06
                       : (isSoldierCloth ? 0.12
                       : (isCarcMatte ? 0.42
                       : (isClearcoat ? 1.15
                       : (isBareMetal ? 1.08
                       : ((matTag >= 0.65 && !is1pOverlay) ? 0.22 : 0.78)))));
        hdr += specEnv * envBrdf * reflGain;
        if (isClearcoat) {
            float coatF = 0.04 + 0.96 * pow(1.0 - NdotV, 5.0);
            hdr += specEnv * (coatF * 0.55);
        }

        // 32 Dynamic Fire / Muzzle / Explosion Point Lights (safe near-origin falloff floor prevents rubble white-out!)
        uint lc = min(gLights.gLightCount, 32u);
        [loop]
        for (uint li = 0u; li < lc; ++li) {
            float3 lpos = gLights.gLightPosRad[li].xyz;
            float invRad = gLights.gLightPosRad[li].w;
            float3 toL = lpos - wpos;
            float d2 = dot(toL, toL);
            float d = sqrt(max(d2, 1e-4));
            float att = saturate(1.0 - d * invRad);
            att = att * att / (1.50 + d2 * 0.045);
            if (att > 0.002) {
                float3 L = toL / d;
                float3 lrad = min(gLights.gLightColInt[li].rgb * max(gLights.gLightColInt[li].w, 0.0) * att, float3(2.6, 2.2, 1.8));
                hdr += EvalDirectPBR(N, V, L, albedo, metallic, roughness, lrad);
            }
        }

        // Emissive (embers, muzzle flashes, gauges, cockpit)
        hdr += emsFlg.rgb;

        // Heat cameras: living bodies shine; the infrared sight of a gun shows the rest by its brightness alone
        if (gFrame.gThermalParams.x > 0.5) {
            float facing = 0.55 + 0.45 * saturate(NdotV);
            if (isSoldierCloth) hdr = float3(2.4, 2.4, 2.4) * facing;
            else if (gFrame.gThermalParams.x > 2.5 && !is1pOverlay) hdr = (0.16 + 0.75 * dot(albedo, float3(0.299, 0.587, 0.114))) * facing;
        }

        // Exponential Atmospheric Distance Fog (clean tropical/desert clarity without milky washout)
        float fogStart = gFrame.gFogColorStart.w;
        float fogEnd = max(gFrame.gFogParams.x, fogStart + 10.0);
        float fogAmt = saturate((sceneDist - fogStart) / (fogEnd - fogStart));
        fogAmt = fogAmt * fogAmt * (3.0 - 2.0 * fogAmt);
        float3 fogCol = lerp(gFrame.gFogColorStart.rgb, gFrame.gSunColor.rgb * 0.85,
                             pow(max(dot(rayDir, sunDir), 0.0), 6.0) * 0.35);
        hdr = lerp(hdr, fogCol, fogAmt * 0.72);
    }

    // --- Volumetric Fog Sun-Shafts + Fire-Lit Lingering Turncoat Destruction Dust Scattering! ---
    {
        float maxVolDist = min(sceneDist, 220.0);
        float jitter = InterleavedGradientNoise(float2(tid.xy) + float2(11.0, 71.0), gFrame.gThermalParams.w);
        float stepLen = maxVolDist / 8.0;
        float cosSun = dot(rayDir, sunDir);
        float phase = 0.25 + 0.75 * pow(saturate(cosSun), 5.0);
        float baseDensity = 0.00038 + gFrame.gFogParams.z * 0.00095;
        float3 volScatter = float3(0.0, 0.0, 0.0);
        float volTrans = 1.0;

        bool hasDust = (gLights.gDustCount > 0u && gFrame.gBindlessE.w != 0u && gFrame.gBindlessE.w != 0xFFFFFFFFu);
        uint volLights = min(gLights.gLightCount, 12u);

        [loop]
        for (int vi = 0; vi < 8; ++vi) {
            float t = (float(vi) + jitter) * stepLen;
            if (t < 1.5) continue;
            float3 sp = camPos + rayDir * t;

            // Height fog density + lingering destruction dust/smoke volumes!
            float hFalloff = exp(-max(sp.y - gFrame.gCamFwdWater.w, 0.0) * 0.024);
            float dens = baseDensity * hFalloff;
            float3 dustTint = gFrame.gFogColorStart.rgb;

            if (hasDust) {
                StructuredBuffer<DustVolumeGpu> dusts = ResourceDescriptorHeap[gFrame.gBindlessE.w];
                uint dc = min(gLights.gDustCount, 24u);
                for (uint di = 0u; di < dc; ++di) {
                    float3 dp = sp - dusts[di].pos_radius.xyz;
                    float rad = max(dusts[di].pos_radius.w, 1.0);
                    float d2 = dot(dp, dp) / (rad * rad);
                    if (d2 < 1.0) {
                        float fall = (1.0 - d2) * (1.0 - d2);
                        float addD = fall * dusts[di].col_alpha.w * 0.030;
                        dens += addD;
                        dustTint = lerp(dustTint, dusts[di].col_alpha.rgb, saturate(addD * 30.0));
                    }
                }
            }

            if (dens > 1e-5) {
                float sunLit = 1.0;
                if (gFrame.gSkyTop.w > 0.5) {
                    RayDesc vRay;
                    vRay.Origin = sp;
                    vRay.Direction = sunDir;
                    vRay.TMin = 0.5;
                    vRay.TMax = 450.0;
                    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> vq;
                    vq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, vRay);
                    while (vq.Proceed()) {}
                    if (vq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) sunLit = 0.08;
                }
                float3 localFire = float3(0.0, 0.0, 0.0);
                if (volLights > 0u && dens > 0.0012) {
                    for (uint li = 0u; li < volLights; ++li) {
                        float3 lpos = gLights.gLightPosRad[li].xyz;
                        float invRad = gLights.gLightPosRad[li].w;
                        float ld = length(lpos - sp);
                        float la = saturate(1.0 - ld * invRad);
                        localFire += gLights.gLightColInt[li].rgb * (max(gLights.gLightColInt[li].w, 0.0) * la * la * 0.22);
                    }
                }
                float3 inScatter = dustTint * (sunRad * sunLit * phase * 0.30 + gFrame.gSkyHorizon.rgb * 0.12 + localFire);
                float segExt = 1.0 - exp(-dens * stepLen);
                volScatter += volTrans * inScatter * segExt;
                volTrans *= (1.0 - segExt);
            }
        }
        hdr = hdr * volTrans + volScatter;
    }

    outHdr[tid.xy] = float4(max(hdr, 0.0), 1.0);
}

)HLSL" R"HLSL(
// --- Pass 5: Motion-Vector TAA + CAS + TC Split-Tone ACES + FLIR/TV CRT + Injury/Suppression ---
[numthreads(8, 8, 1)]
void TaaPostCS(uint3 tid : SV_DispatchThreadID)
{
    uint2 dim = uint2(gFrame.gScreenSize.xy);
    if (tid.x >= dim.x || tid.y >= dim.y) return;

    Texture2D<float4> hdrTex   = ResourceDescriptorHeap[gFrame.gBindlessC.w];
    Texture2D<float4> emsTex   = ResourceDescriptorHeap[gFrame.gBindlessA.z];
    Texture2D<float>  depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    Texture2D<float4> taaHist  = ResourceDescriptorHeap[gFrame.gBindlessD.y];
    RWTexture2D<float4> taaOut = ResourceDescriptorHeap[gFrame.gBindlessD.z];
    RWTexture2D<float4> ldrOut = ResourceDescriptorHeap[gFrame.gBindlessD.w];

    float2 uv = (float2(tid.xy) + 0.5) * gFrame.gScreenSize.zw;

    // Subtle near-field heat shimmer only (vertical screen-space radar circles removed — replaced by real 3D horizontal <=20m blast rings!)
    float2 sampleUV = uv;
    float swInt = gFrame.gCinemaParams.w;
    if (swInt > 0.005) {
        float2 d = uv - gFrame.gCinemaParams.xy;
        d.x *= gFrame.gFogParams.w;
        float dist = length(d);
        float ring = exp(-pow((dist - gFrame.gCinemaParams.z) / 0.055, 2.0));
        float2 dir = (dist > 1e-4) ? (d / dist) : float2(0.0, 0.0);
        dir.x /= max(gFrame.gFogParams.w, 0.5);
        sampleUV += dir * (ring * swInt * 0.0022);
    }

    float3 cur = hdrTex.SampleLevel(SampLinearClamp(), sampleUV, 0).rgb;

    // 3x3 Neighborhood Min/Max Clamping for Ghost-Free Motion-Vector TAA
    float3 nbMin = cur;
    float3 nbMax = cur;
    float3 nbSum = float3(0.0, 0.0, 0.0);
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 p = clamp(int2(tid.xy) + int2(dx, dy), int2(0, 0), int2(dim) - int2(1, 1));
            float3 c = hdrTex.Load(int3(p, 0)).rgb;
            nbMin = min(nbMin, c);
            nbMax = max(nbMax, c);
            nbSum += c;
        }
    }

    float3 resolved = cur;
    float depth = depthTex.Load(int3(tid.xy, 0));
    float surfFlag = emsTex.Load(int3(tid.xy, 0)).w;
    // Skip stale world reprojection for 1P weapon viewmodel/cockpit (surfFlag > 0.90) -> razor sharp, zero ghosting!
    if (gFrame.gCloudStyle.w < 0.5 && depth < 0.99999 && surfFlag < 0.90) {
        float2 prevUV = uv;
        bool validPrev = false;
        if (gFrame.gBindlessF.z != 0u && gFrame.gBindlessF.z != 0xFFFFFFFFu) {
            Texture2D<float4> velTex = ResourceDescriptorHeap[gFrame.gBindlessF.z];
            prevUV = uv + velTex.Load(int3(tid.xy, 0)).rg;
            validPrev = true;
        } else {
            float3 wpos = ReconstructWorldPos(uv, depth);
            float4 prevClip = mul(float4(wpos, 1.0), gFrame.gPrevViewProjUnjittered);
            if (prevClip.w > 0.05) {
                float2 prevNdc = prevClip.xy / prevClip.w;
                prevUV = float2(prevNdc.x * 0.5 + 0.5, 0.5 - prevNdc.y * 0.5);
                validPrev = true;
            }
        }
        if (validPrev && all(prevUV >= 0.002) && all(prevUV <= 0.998)) {
            float3 hist = clamp(taaHist.SampleLevel(SampLinearClamp(), prevUV, 0).rgb, nbMin, nbMax);
            float keep = gFrame.gFxParams.y > 0.5 ? lerp(0.80, 0.12, saturate(hdrTex.Load(int3(tid.xy, 0)).a)) : 0.80;
            resolved = lerp(cur, hist, keep);
        }
    }
    taaOut[tid.xy] = float4(resolved, 1.0);

    // Contrast-Adaptive CAS Local Contrast Sharpening + Physical Highlight Bloom
    float3 blurAvg = nbSum / 9.0;
    float lumaMin = dot(nbMin, float3(0.2126, 0.7152, 0.0722));
    float lumaMax = dot(nbMax, float3(0.2126, 0.7152, 0.0722));
    float casDamp = 1.0 - smoothstep(0.18, 0.75, lumaMax - lumaMin);
    float3 sharp = max(resolved + (resolved - blurAvg) * (0.24 * casDamp), 0.0);
    float3 bloom = max(blurAvg - float3(1.15, 1.15, 1.15), 0.0) * gFrame.gFxParams.w;
    float3 hdrFinal = sharp + bloom;

    // FLIR White-Hot / Black-Hot or TV-Missile Monochrome CRT Override
    float flirMode = gFrame.gThermalParams.x;
    float tvMode = gFrame.gThermalParams.y;
    float3 ldr = float3(0.0, 0.0, 0.0);

    if (flirMode > 2.5) {
        // Infrared sight of a gun, TC's colours
        float heat = saturate((1.0 - exp(-max(dot(hdrFinal, float3(0.299, 0.587, 0.114)), 0.0) * 1.15) - 0.04) * 1.08);
        float grain = (frac(sin(dot(float2(tid.xy) + gFrame.gThermalParams.w * float2(7.3, 3.1), float2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.058;
        float x = saturate(heat + grain) * 7.0;
        uint k = min((uint)x, 6u);
        float2 fromMid = uv * 2.0 - 1.0;
        ldr = lerp(gFrame.gSensorColors[k].rgb, gFrame.gSensorColors[k + 1u].rgb, x - (float)k) * (1.0 - 0.4 * saturate(dot(fromMid, fromMid) * 0.5));
    } else if (flirMode > 0.5) {
        float lum = saturate(dot(hdrFinal, float3(0.299, 0.587, 0.114)) * 0.65);
        float v = (flirMode > 1.5) ? (1.0 - lum) : lum;
        float scan = 0.96 + 0.04 * sin(uv.y * gFrame.gScreenSize.y * 1.5);
        ldr = float3(v, v, v) * scan;
    } else if (tvMode > 0.5) {
        float lum = saturate(dot(ACESFilm(hdrFinal * gFrame.gSunColor.w), float3(0.299, 0.587, 0.114)));
        float scan = 0.92 + 0.08 * sin(uv.y * gFrame.gScreenSize.y * 2.0);
        ldr = float3(0.76, 0.96, 0.84) * lum * scan;
    } else {
        // Exposure + ACES Filmic + TC Turncoat Steel-Cyan Shadow / Golden-Hour Split-Tone Grading!
        float3 col = ACESFilm(hdrFinal * gFrame.gSunColor.w);
        float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
        float shadowW = saturate(1.0 - luma * 2.0);
        float hiW = saturate((luma - 0.40) * 1.8);
        float warmSunset = saturate(gFrame.gFxParams.z);
        float3 tcTint = lerp(float3(0.92, 0.98, 1.06), float3(1.12, 0.96, 0.84), warmSunset);
        float3 hiTint  = lerp(float3(1.03, 1.01, 0.98), float3(1.14, 0.97, 0.80), warmSunset);
        col *= lerp(float3(1.0, 1.0, 1.0), tcTint, shadowW * 0.45);
        col *= lerp(float3(1.0, 1.0, 1.0), hiTint, hiW * (0.25 + 0.35 * warmSunset));

        // TC Injury Desaturation + Crimson Peripheral Vignette + Suppression Darkening
        float2 vc = uv * 2.0 - 1.0;
        float edgeDist = length(vc);
        float vig = saturate(1.0 - dot(vc, vc) * (0.14 + gFrame.gInjuryParams.w * 0.28));
        col *= vig;

        float greyAmt = saturate(gFrame.gInjuryParams.y);
        float pinkAmt = saturate(gFrame.gInjuryParams.x);
        float gLuma = dot(col, float3(0.299, 0.587, 0.114));
        col = lerp(col, float3(gLuma, gLuma, gLuma), greyAmt * 0.78);
        float bloodEdge = smoothstep(0.45, 1.18, edgeDist) * pinkAmt;
        col = lerp(col, float3(0.55, 0.04, 0.05), bloodEdge * 0.65);

        ldr = LinearToSRGB(saturate(col));
    }

    if (gFrame.gOptions.x > 0.0) ldr = pow(saturate(ldr), gFrame.gOptions.x);
    ldrOut[tid.xy] = float4(ldr, 1.0);
}
)HLSL";

// ============================================================================
// Forward Ocean Water (with Live DXR 1.1 RT Reflections!) + Tracers + Particles + HUD
// ============================================================================
inline constexpr const char* kDx12ForwardVfxHudHLSL = R"HLSL(
// --- Ocean Water (Gerstner Waves + Turquoise Absorption + Shore Foam + Live DXR 1.1 Reflections!) ---
struct WaterVSIn
{
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

struct WaterPSIn
{
    float4 sv_pos : SV_Position;
    float3 wpos   : TEXCOORD0;
};

WaterPSIn WaterVS(WaterVSIn inp)
{
    float t = gFrame.gCamPosTime.w;
    float3 p = inp.pos;
    p.y += sin(p.x * 0.08 + t * 0.92) * 0.16 + cos(p.z * 0.095 - t * 0.78) * 0.14;
    WaterPSIn o;
    o.wpos = p;
    o.sv_pos = mul(float4(p, 1.0), gFrame.gViewProj);
    return o;
}

float4 WaterPS(WaterPSIn inp) : SV_Target0
{
    float t = gFrame.gCamPosTime.w;
    float3 camPos = gFrame.gCamPosTime.xyz;
    float3 V = normalize(camPos - inp.wpos);
    float dist = length(camPos - inp.wpos);

    // Multi-octave animated ocean surface normal
    float2 p1 = inp.wpos.xz * 0.22 + float2(t * 0.24, t * 0.15);
    float2 p2 = inp.wpos.xz * 0.58 - float2(t * 0.18, t * 0.30);
    float nx = (ValueNoise2D(p1 + float2(0.15, 0.0)) - ValueNoise2D(p1 - float2(0.15, 0.0))) * 0.45 +
               (ValueNoise2D(p2 + float2(0.15, 0.0)) - ValueNoise2D(p2 - float2(0.15, 0.0))) * 0.30;
    float nz = (ValueNoise2D(p1 + float2(0.0, 0.15)) - ValueNoise2D(p1 - float2(0.0, 0.15))) * 0.45 +
               (ValueNoise2D(p2 + float2(0.0, 0.15)) - ValueNoise2D(p2 - float2(0.0, 0.15))) * 0.30;
    float3 N = normalize(float3(nx, 1.0, nz));

    // Sample underlying terrain height for shallow turquoise lagoon vs deep Pacific blue + shore surf foam!
    float worldX = max(gFrame.gSkyHorizon.w, 64.0);
    float worldZ = max(gFrame.gFogParams.y, 64.0);
    float2 huv = float2(inp.wpos.x / worldX + 0.5, 0.5 - inp.wpos.z / worldZ);
    float groundY = gFrame.gCamFwdWater.w - 12.0;
    if (gFrame.gBindlessE.x != 0u && gFrame.gBindlessE.x != 0xFFFFFFFFu && all(huv >= 0.0) && all(huv <= 1.0)) {
        Texture2D<float> htex = ResourceDescriptorHeap[gFrame.gBindlessE.x];
        groundY = htex.SampleLevel(SampLinearClamp(), huv, 0);
    }
    float waterDepth = max(inp.wpos.y - groundY, 0.0);

    // Physical Beer-Lambert depth absorption: shallow crystal turquoise ONLY in <2.5m shoals, deep Pacific cobalt-navy offshore!
    float3 shallowCol = float3(0.025, 0.195, 0.225);
    float3 deepCol = float3(0.006, 0.032, 0.078);
    float depthBlend = 1.0 - exp(-waterDepth * 0.65);
    float3 waterBody = lerp(shallowCol, deepCol, saturate(depthBlend));
    // Warm sunset ambient tint on water scatter during golden hour
    float warmSun = saturate(gFrame.gFxParams.z);
    waterBody = lerp(waterBody, waterBody * float3(1.35, 0.92, 0.72), warmSun * 0.55);

    // Live DXR 1.1 Hardware Ray-Traced Reflection on Ocean Surface!
    float3 R = reflect(-V, N);
    R.y = max(R.y, 0.02);
    float3 reflCol = EvaluateSky(R);
    if (gFrame.gSkyTop.w > 0.5 && dist < 520.0) {
        RayDesc wRay;
        wRay.Origin = inp.wpos + float3(0.0, 0.25, 0.0);
        wRay.Direction = normalize(R);
        wRay.TMin = 0.25;
        wRay.TMax = 450.0;
        RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> wq;
        wq.TraceRayInline(gSceneTLAS, RAY_FLAG_NONE, 0xFF, wRay);
        while (wq.Proceed()) {}
        if (wq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
            float3 hitWpos = wRay.Origin + wRay.Direction * wq.CommittedRayT();
            uint hitInstId = wq.CommittedInstanceID();
            uint hitGeomIdx = wq.CommittedGeometryIndex();
            float3 hitAlb = DecodeHitBounceAlbedo(hitInstId, hitGeomIdx, hitWpos);
            float3 hitEmit = DecodeHitEmissive(hitInstId, hitGeomIdx);
            float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
            reflCol = hitAlb * (gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w * saturate(sunDir.y * 2.4 + 0.2) * 0.55 + gFrame.gSkyHorizon.rgb * 0.35) + hitEmit;
        }
    }

    float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(N, V), 0.0), 4.2);
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float3 H = normalize(V + sunDir);
    float ndh = max(dot(N, H), 0.0);
    float specSharp = pow(ndh, 380.0) * 8.0;
    float specGlint = pow(ndh, 24.0) * (0.28 + 0.55 * warmSun);
    float3 sunSpec = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w * (specSharp + specGlint);

    // Tight physical shoreline surf foam band ONLY right along beach (< 0.78m depth) + sparse open-ocean whitecaps!
    float foamNoise = Fbm2D(inp.wpos.xz * 0.52 + float2(t * 0.16, -t * 0.12));
    float surfWave = sin(waterDepth * 9.5 - t * 1.85) * 0.28;
    float shoreFoam = (1.0 - smoothstep(0.05, 0.78, waterDepth)) * smoothstep(0.36, 0.70, foamNoise + surfWave);
    float whiteCap = smoothstep(0.79, 0.90, Fbm2D(inp.wpos.xz * 0.32 + float2(-t * 0.14, t * 0.11))) * smoothstep(2.0, 6.0, waterDepth) * 0.28;
    float totalFoam = saturate(shoreFoam + whiteCap);
    float3 foamCol = lerp(float3(0.84, 0.90, 0.94), float3(0.95, 0.76, 0.58), warmSun * 0.65);

    float3 col = lerp(waterBody, reflCol, fresnel * 0.88) + sunSpec;
    col = lerp(col, foamCol, totalFoam * 0.75);

    // Distance atmospheric fog blend
    float fogAmt = saturate((dist - gFrame.gFogColorStart.w) / max(gFrame.gFogParams.x - gFrame.gFogColorStart.w, 10.0));
    col = lerp(col, gFrame.gFogColorStart.rgb, fogAmt * fogAmt * 0.72);

    float alpha = saturate(0.52 + waterDepth * 0.55 + totalFoam * 0.45);
    return float4(col, alpha);
}

// --- Thin Screen-Space Ballistic Tracers, Turbulent FBM Explosions/Smoke & World Decals ---
struct VfxVertex
{
    float3 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
    float  emis  : TEXCOORD1;
};

struct VfxPSIn
{
    float4 sv_pos : SV_Position;
    float2 uv     : TEXCOORD0;
    float4 color  : COLOR0;
    float  emis   : TEXCOORD1;
    float3 wpos   : TEXCOORD2;
};

VfxPSIn VfxVS(VfxVertex inp)
{
    VfxPSIn o;
    o.sv_pos = mul(float4(inp.pos, 1.0), gFrame.gViewProj);
    o.uv = inp.uv;
    o.color = inp.color;
    o.emis = inp.emis;
    o.wpos = inp.pos;
    return o;
}

float VfxHash13(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float VfxNoise3D(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * (3.0 - 2.0 * f);

    float n000 = VfxHash13(i + float3(0.0, 0.0, 0.0));
    float n100 = VfxHash13(i + float3(1.0, 0.0, 0.0));
    float n010 = VfxHash13(i + float3(0.0, 1.0, 0.0));
    float n110 = VfxHash13(i + float3(1.0, 1.0, 0.0));
    float n001 = VfxHash13(i + float3(0.0, 0.0, 1.0));
    float n101 = VfxHash13(i + float3(1.0, 0.0, 1.0));
    float n011 = VfxHash13(i + float3(0.0, 1.0, 1.0));
    float n111 = VfxHash13(i + float3(1.0, 1.0, 1.0));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);
    return lerp(lerp(nx00, nx10, u.y), lerp(nx01, nx11, u.y), u.z);
}

float VfxFbm3D(float3 p)
{
    float sum = 0.0;
    float amp = 0.50;
    [unroll]
    for (int k = 0; k < 4; ++k) {
        sum += amp * VfxNoise3D(p);
        p = p * 2.04 + float3(13.7, 29.3, 19.1);
        amp *= 0.50;
    }
    return sum;
}

float3 VfxBlackbodyFire(float temp)
{
    // Physical Turncoat / TC blackbody emission curve:
    //   0.00..0.28 -> dark charcoal soot / cooling crimson-charcoal embers
    //   0.28..0.68 -> jagged incandescent amber-orange flame tongues
    //   0.68..1.00 -> searing white-yellow plasma core
    float3 charcoal = float3(0.018, 0.012, 0.010);
    float3 crimson  = float3(0.82, 0.055, 0.005);
    float3 amber    = float3(2.45, 0.44, 0.025);
    float3 gold     = float3(3.65, 1.55, 0.20);
    float3 plasma   = float3(4.65, 3.85, 2.20);

    float3 c = lerp(charcoal, crimson, smoothstep(0.08, 0.30, temp));
    c = lerp(c, amber,  smoothstep(0.28, 0.54, temp));
    c = lerp(c, gold,   smoothstep(0.52, 0.78, temp));
    c = lerp(c, plasma, smoothstep(0.76, 0.98, temp));
    return c;
}
)HLSL" R"HLSL(
float4 ParticleColor(VfxPSIn inp)
{
    // Compute screen-space billboard Jacobian UNCONDITIONALLY before any discard/branch!
    // Gives exact per-particle world-space radius & camera basis with zero extra vertex attributes!
    float3 dPdx = ddx(inp.wpos);
    float3 dPdy = ddy(inp.wpos);
    float2 dUdx = ddx(inp.uv);
    float2 dUdy = ddy(inp.uv);
    float  detUV = dUdx.x * dUdy.y - dUdx.y * dUdy.x;
    float  invDet = (abs(detUV) > 1e-8) ? (1.0 / detUV) : 0.0;
    float3 dPdU = (dPdx * dUdy.y - dPdy * dUdx.y) * invDet;
    float3 dPdV = (dPdy * dUdx.x - dPdx * dUdy.x) * invDet;
    float  quadSize = max(length(dPdU), 0.05);
    float3 camRight = normalize(dPdU + float3(1e-5, 0.0, 0.0));
    float3 camUp    = normalize(-dPdV + float3(0.0, 1e-5, 0.0));
    float3 toCam    = normalize(gFrame.gCamPosTime.xyz - inp.wpos);

    float shot = inp.emis < -0.5 ? 0.0 : floor(inp.uv.x * 0.25 + 0.125); // the flash of a gun has the number of its shape in here (append_billboard)
    inp.uv.x -= shot * 4.0;
    bool  flame = inp.emis < -0.5; // out of a muzzle: append_flame
    float2 d = inp.uv * 2.0 - 1.0;
    float  r2 = dot(d, d);
    if (r2 >= 1.0 && !flame) discard;
    float  r = sqrt(r2);

    // Soft depth-feathering against scene G-Buffer depth so smoke & fireballs never hard-clip into walls/roofs!
    Texture2D<float> depthTex = ResourceDescriptorHeap[gFrame.gBindlessA.w];
    int2  pix = clamp(int2(inp.sv_pos.xy), int2(0, 0), int2(gFrame.gScreenSize.xy) - int2(1, 1));
    float sceneDepth = depthTex.Load(int3(pix, 0));
    float softDepth = 1.0;
    if (sceneDepth < 0.99999) {
        float2 suv = (float2(pix) + 0.5) * gFrame.gScreenSize.zw;
        float3 sceneW = ReconstructWorldPos(suv, sceneDepth);
        float  zDiff = length(sceneW - gFrame.gCamPosTime.xyz) - length(inp.wpos - gFrame.gCamPosTime.xyz);
        softDepth = saturate(zDiff * 0.55 + 0.25);
    }

    float  t = gFrame.gCamPosTime.w;
    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float  sunElev = saturate(sunDir.y * 2.2 + 0.25);
    float  edgeGuard = 1.0 - smoothstep(0.76, 0.99, r);

    // What comes out of a gun adds to what is behind it and hides little of it. This one mixes, so four times as much of a quarter
    if (flame) {
        float2 fl = GunFlame(inp.uv, inp.color.x, inp.color.y, inp.color.z, saturate(-1.0 - inp.emis));
        float  much = saturate(inp.color.w * fl.x * softDepth);
        if (much <= 0.0004) discard;
        return float4(FlameColour(fl.y, inp.color.y, inp.color.z) * 4.0, much * 0.25);
    }
    // Every shot has a flash of its own
    if (shot > 0.5) {
        float2 fl = MuzzleFlash(float2(d.x, -d.y), shot);
        float  much = saturate(inp.color.a * fl.x * softDepth);
        if (much <= 0.0004) discard;
        return float4(FlashColour(inp.color.rgb, inp.emis, fl.y, shot) * 4.0, much * 0.25);
    }

    // Classify particle family cleanly from (emis, color, quadSize) with zero VfxVertex layout changes:
    bool isCrimsonBlood = (inp.color.r > 0.22 && inp.color.g < 0.16 && inp.color.b < 0.16 && inp.emis <= 1.85);
    bool isMuzzleFlash  = (!isCrimsonBlood && inp.emis > 0.35 && inp.emis <= 2.35 && quadSize <= 0.68 && inp.color.g >= 0.32);
    bool isHotSpark     = (!isCrimsonBlood && !isMuzzleFlash && inp.emis > 2.35 && quadSize <= 0.78);
    bool isCyanPlume    = (inp.emis > 0.35 && inp.color.b > inp.color.r * 1.25);

    // ------------------------------------------------------------------------
    // 1. Tactical Star-Shaped Muzzle Flash (preserves Sprint 53 ADS safety!)
    // ------------------------------------------------------------------------
    if (isMuzzleFlash) {
        float ang = atan2(d.y, d.x);
        float star6 = 0.50 + 0.50 * cos(ang * 6.0 + t * 24.0);
        float star3 = 0.50 + 0.50 * cos(ang * 3.0 - t * 17.0);
        float rays = pow(star6, 2.6) * 0.68 + pow(star3, 3.2) * 0.32;
        float starR = r / max(0.32 + rays * 0.66, 0.15);
        float flashMask = (1.0 - smoothstep(0.18, 0.96, starR)) * edgeGuard;
        float core = exp(-r2 * 14.0);
        float alpha = saturate(inp.color.a * max(flashMask, core * 0.95) * softDepth);
        if (alpha <= 0.008) discard;
        float3 col = lerp(inp.color.rgb * (1.2 + inp.emis * 0.55), float3(3.4, 2.9, 1.8), core * 0.72);
        return float4(col, alpha);
    }

    // ------------------------------------------------------------------------
    // 2. Elongated Incandescent Shrapnel Spark & Ember Streaks (zero round dots!)
    // ------------------------------------------------------------------------
    if (isHotSpark) {
        float3 quadCenter = inp.wpos - dPdU * (inp.uv.x - 0.5) - dPdV * (inp.uv.y - 0.5);
        float  sAng = VfxNoise3D(quadCenter * 0.45 + float3(3.1, 7.7, 5.3)) * kTwoPi;
        float  cs = cos(sAng);
        float  sn = sin(sAng);
        float2 sd = float2(d.x * cs - d.y * sn, d.x * sn + d.y * cs);
        // Razor-sharp elongated streak: 5.2x longer along flight axis than across!
        float  along = sd.x;
        float  perp  = sd.y * 5.2;
        float  taper = lerp(0.55, 1.55, saturate(along * 0.5 + 0.5));
        float  streakD = sqrt(along * along * 0.95 + (perp * taper) * (perp * taper));
        float  streakMask = (1.0 - smoothstep(0.10, 0.92, streakD)) * edgeGuard;
        if (streakMask <= 0.01) discard;
        float  headHot = smoothstep(-0.35, 0.55, along) * (1.0 - smoothstep(0.0, 0.45, abs(perp)));
        float3 sparkCol = lerp(float3(2.8, 0.62, 0.06), float3(6.2, 5.0, 2.8), headHot);
        float  alpha = saturate(inp.color.a * streakMask * softDepth);
        return float4(sparkCol * (0.75 + saturate(inp.emis * 0.14)), alpha);
    }

    // ------------------------------------------------------------------------
    // 3. Deep Arterial Crimson Blood Splatter & Multi-Droplet Mist
    // ------------------------------------------------------------------------
    if (isCrimsonBlood) {
        float3 p3 = inp.wpos * 4.2 + float3(0.0, -t * 0.4, 0.0);
        float  nB = VfxFbm3D(p3);
        float  splat = (1.0 - smoothstep(0.14, 0.78, r + (nB - 0.5) * 0.52)) * edgeGuard;
        float  droplets = smoothstep(0.62, 0.80, VfxNoise3D(p3 * 2.8)) * (1.0 - smoothstep(0.55, 0.96, r));
        float  mask = saturate(max(splat * 0.82, droplets)) * edgeGuard;
        float  alpha = saturate(inp.color.a * mask * softDepth);
        if (alpha <= 0.01) discard;
        float  topLit = saturate(0.50 - d.y * 0.45 + (nB - 0.5) * 0.40);
        float3 bloodCol = lerp(float3(0.14, 0.004, 0.004), float3(0.42, 0.014, 0.014), topLit);
        return float4(bloodCol * (0.55 + gFrame.gSunColor.rgb * 0.65 * sunElev), alpha);
    }

    // ------------------------------------------------------------------------
    // 4. Photorealistic Turncoat / TC Turbulent Fireball (ExplosionFire)
    // ------------------------------------------------------------------------
    if (inp.emis > 0.35) {
        if (isCyanPlume) {
            float3 pC = (inp.wpos - float3(0.0, t * 2.0, 0.0)) / max(quadSize * 0.42, 0.22);
            float  fC = VfxFbm3D(pC);
            float  mC = smoothstep(0.06, 0.55, (1.0 - r) * 1.15 + (fC - 0.45) * 0.65) * edgeGuard;
            if (mC <= 0.01) discard;
            float3 cCol = lerp(inp.color.rgb * 1.4, float3(2.8, 4.2, 5.2), saturate((1.0 - r) * 1.2 + (fC - 0.4) * 0.5));
            return float4(cCol, saturate(inp.color.a * mC * softDepth));
        }

        // Smooth 3D world-space domain-warped FBM (zero 2m grid seams, zero temporal flicker!)
        float  invScale = 1.0 / max(quadSize * 0.36, 0.28);
        float3 p3 = (inp.wpos - float3(0.0, t * 2.15, 0.0)) * invScale;
        // Stage 1: Curl / billow domain warp so flame tongues lick & erupt irregularly
        float3 warpVec = float3(
            VfxFbm3D(p3 * 0.85 + float3(4.1, 1.7, 9.3)) - 0.5,
            VfxFbm3D(p3 * 0.85 + float3(17.3, 6.2, 2.9)) - 0.5,
            VfxFbm3D(p3 * 0.85 + float3(8.9, 21.4, 11.7)) - 0.5
        );
        float3 pWarped = p3 + warpVec * 1.65;
        float  fbmMain = VfxFbm3D(pWarped);
        float  fbmFine = VfxNoise3D(pWarped * 2.65 + float3(0.0, -t * 1.8, 0.0));
        float  ridge   = 1.0 - abs(fbmFine * 2.0 - 1.0);
        float  turb    = fbmMain * 0.66 + fbmFine * 0.22 + ridge * 0.12;

        // Infer lifetime stage cleanly from fading alpha & emissive:
        //   ageProxy ~ 0.0 at bright ignition -> ~ 0.85 when cooling into dense soot smoke
        float ageProxy = saturate(1.0 - inp.color.a * 1.04);
        float heatBoost = saturate((inp.emis - 1.2) / 5.5);

        // Ragged billowing silhouette eroded strongly by warped FBM (ZERO circular halo!)
        float billowDist = r + (0.52 - turb) * 1.02 + ageProxy * 0.18;
        float silhouette = (1.0 - smoothstep(0.28, 0.84, billowDist)) * edgeGuard;
        if (silhouette <= 0.01) discard;

        // 3D volumetric normal reconstructed from billboard sphere + warped FBM slope
        float  nz = sqrt(saturate(1.0 - r2));
        float  gx = (VfxNoise3D(pWarped + float3(0.18, 0.0, 0.0)) - VfxNoise3D(pWarped - float3(0.18, 0.0, 0.0)));
        float  gy = (VfxNoise3D(pWarped + float3(0.0, 0.18, 0.0)) - VfxNoise3D(pWarped - float3(0.0, 0.18, 0.0)));
        float3 volN = normalize(camRight * (d.x * 0.72 + gx * 1.45)
                              + camUp    * (-d.y * 0.72 + gy * 1.45)
                              + toCam    * max(nz, 0.25));

        // Physical blackbody temperature field:
        //   Hot plasma in turbulent inner core pockets, jagged flame tongues mid-radius,
        //   cooling deep crimson embers & thick dark soot shell wrapping edges and late age!
        float coreShape = saturate(1.0 - r * 1.08);
        float tempRaw = coreShape * lerp(1.38, 0.62, ageProxy)
                      + (turb - 0.44) * 1.15
                      + ridge * 0.30 * (1.0 - ageProxy * 0.65)
                      + heatBoost * 0.26 * (1.0 - ageProxy * 0.75)
                      - ageProxy * 0.56;
        float temp = saturate(tempRaw);

        // Directional top-side sunlight + dark under-belly self-shadowing on the dense outer soot shell!
        float  ndotl = saturate(dot(volN, sunDir) * 0.62 + 0.38);
        float  underBelly = saturate(volN.y * 0.55 + 0.52);
        float  creviceAO = lerp(0.34, 1.08, fbmMain);
        float3 sootAlbedo = float3(0.018, 0.016, 0.015);
        float3 sootLit = sootAlbedo * (gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w * ndotl * 0.78 * sunElev
                                     + gFrame.gSkyHorizon.rgb * 0.22 * underBelly) * creviceAO;

        // Internal fire glow scattering through smoke cracks
        float3 fireEmit = VfxBlackbodyFire(temp) * (0.72 + heatBoost * 0.68);
        float  fireMask = smoothstep(0.24, 0.62, temp);
        float  emberCrack = smoothstep(0.16, 0.34, temp) * (1.0 - fireMask) * (1.0 - ageProxy * 0.5);
        float3 col = lerp(sootLit, fireEmit, fireMask) + float3(0.68, 0.09, 0.01) * emberCrack;

        // Dense billowing opacity on soot & flame body, dissolving smoothly to 0 at end of life!
        float fadeOut = smoothstep(0.0, 0.20, inp.color.a) * saturate(inp.color.a * 1.45 + 0.22);
        float alpha = saturate(silhouette * lerp(0.88, 0.96, fireMask) * fadeOut * softDepth);
        return float4(col, alpha);
    }

    // ------------------------------------------------------------------------
    // 5. Volumetric Sunlit Smoke (type==2), Grainy DirtPuff (type==3), WaterSplash (type==5)
    // ------------------------------------------------------------------------
)HLSL" R"HLSL(
    bool isWaterSplash = (inp.color.b >= inp.color.r * 0.96 && inp.color.b > 0.52);
    bool isDirtPuff    = (!isWaterSplash && inp.color.r > inp.color.b * 1.14 && inp.color.r > 0.26);

    float  invS = 1.0 / max(quadSize * 0.42, 0.26);
    float3 pS = (inp.wpos - float3(0.0, t * (isDirtPuff ? 0.55 : 0.85), 0.0)) * invS;
    float3 wS = float3(
        VfxNoise3D(pS * 0.90 + float3(2.3, 8.1, 5.7)) - 0.5,
        VfxNoise3D(pS * 0.90 + float3(11.7, 3.4, 14.2)) - 0.5,
        VfxNoise3D(pS * 0.90 + float3(6.5, 19.3, 1.8)) - 0.5
    );
    float3 pSW = pS + wS * (isDirtPuff ? 1.05 : 1.35);
    float  billow = VfxFbm3D(pSW);
    float  grit   = VfxNoise3D(pSW * 3.4 + float3(7.1, 3.3, 12.9));
    float  fine   = VfxNoise3D(pSW * 7.2 + float3(19.4, 5.1, 2.7));

    float  turbCloud = isDirtPuff ? (billow * 0.54 + grit * 0.30 + fine * 0.16)
                                  : (billow * 0.72 + grit * 0.28);
    float  erodeDist = r + (0.48 - turbCloud) * (isDirtPuff ? 0.88 : 0.78);
    float  cloudMask = (1.0 - smoothstep(0.28, 0.88, erodeDist)) * edgeGuard;

    if (isDirtPuff) {
        // Chunky clods & rubble speckles inside kicked-up earth/concrete dust cloud!
        float clods = smoothstep(0.68, 0.84, fine) * (1.0 - smoothstep(0.35, 0.92, r));
        cloudMask = saturate(cloudMask + clods * 0.42);
    } else if (isWaterSplash) {
        float spray = smoothstep(0.58, 0.82, grit) * (1.0 - smoothstep(0.30, 0.94, r));
        cloudMask = saturate(cloudMask * 0.86 + spray * 0.48);
    }
    if (cloudMask <= 0.01) discard;

    // 3D volumetric normal with FBM billow ridges for true top-side sun + underbelly self-shadowing!
    float  nzS = sqrt(saturate(1.0 - r2));
    float  gxS = (VfxNoise3D(pSW + float3(0.20, 0.0, 0.0)) - VfxNoise3D(pSW - float3(0.20, 0.0, 0.0)));
    float  gyS = (VfxNoise3D(pSW + float3(0.0, 0.20, 0.0)) - VfxNoise3D(pSW - float3(0.0, 0.20, 0.0)));
    float3 puffN = normalize(camRight * (d.x * 0.78 + gxS * 1.65)
                           + camUp    * (-d.y * 0.78 + gyS * 1.65)
                           + toCam    * max(nzS, 0.22));

    float  sunWrap = saturate(dot(puffN, sunDir) * 0.62 + 0.38);
    float  sunRim  = pow(saturate(1.0 - nzS), 2.1) * saturate(dot(puffN, sunDir) * 0.55 + 0.45);
    float  underAO = lerp(0.42, 1.08, saturate(puffN.y * 0.55 + 0.50));
    float  crevice = lerp(0.52, 1.18, billow);

    // Convert sRGB particle albedo -> physical linear radiance so dark charcoal soot & rich earth render deep & dramatic!
    float3 baseAlb = pow(max(inp.color.rgb, 0.001), 2.2);
    if (isDirtPuff) {
        // Dark soil clod speckles & grainy earth variation
        float clodDark = smoothstep(0.66, 0.82, fine);
        baseAlb = lerp(baseAlb * lerp(0.74, 1.14, grit), baseAlb * 0.30, clodDark * 0.68);
    }
    float3 directSun = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w * (sunWrap * (isWaterSplash ? 0.88 : 0.72) + sunRim * (isWaterSplash ? 0.82 : 0.34)) * sunElev;
    float3 skyAmb    = gFrame.gSkyHorizon.rgb * (isWaterSplash ? 0.55 : 0.28) * underAO;
    float3 col       = baseAlb * (directSun + skyAmb) * crevice;

    float  alpha = saturate(inp.color.a * cloudMask * softDepth);
    return float4(col, alpha);
}

float4 ParticlePS(VfxPSIn inp) : SV_Target0
{
    float4 c = ParticleColor(inp);
    return float4(c.rgb * B3EmitScale(), c.a);
}

float4 DecalColor(VfxPSIn inp)
{
    // inp.emis: 0 = ground explosion scorch crater, 1 = bullet hole / concrete chip,
    //           2 = parallax rebar wall breach, 3 = horizontal ground-plane <=20m blast dust wave ring!
    float2 d = inp.uv * 2.0 - 1.0;
    float r = length(d);
    if (r >= 1.0) discard;
    float n = Fbm2D(inp.uv * 6.5 + inp.wpos.xz * 0.35);

    if (inp.emis > 2.5) {
        // Organic FBM-warped ground blast dust gusts (zero geometric oval ring!)
        float n1 = Fbm2D(inp.wpos.xz * 0.38 + float2(gFrame.gCamPosTime.w * 0.35, 0.0));
        float n2 = Fbm2D(inp.wpos.xz * 0.92 - float2(0.0, gFrame.gCamPosTime.w * 0.25));
        float rWarp = r + (n1 - 0.5) * 0.36 + (n2 - 0.5) * 0.16;
        float band = exp(-pow((rWarp - 0.76) / 0.16, 2.0));
        float patchy = smoothstep(0.34, 0.74, n1 * 0.65 + n2 * 0.35);
        float mask = band * patchy * smoothstep(0.98, 0.76, r);
        if (mask < 0.01) discard;
        float3 dustCrest = lerp(float3(0.20, 0.16, 0.11), float3(0.34, 0.28, 0.20) * gFrame.gSunColor.rgb, 0.45);
        return float4(dustCrest, inp.color.a * mask * 0.28);
    } else if (inp.emis > 1.5) {
        // Dark concrete blast-spall & charred rubble crater with faint recessed broken rebar deep inside
        float fineSpall = Fbm2D(inp.uv * 17.0 + inp.wpos.xy * 1.7 + float2(3.1, 7.4));
        float jagged = r + (n - 0.5) * 0.24 + (fineSpall - 0.5) * 0.08;
        float radialFade = smoothstep(0.85, 0.52, r);
        float spallAlpha = smoothstep(0.84, 0.38, jagged) * radialFade;
        if (spallAlpha < 0.01) discard;
        float hole = 1.0 - smoothstep(0.28, 0.68, jagged);
        float3 spallCol = lerp(float3(0.062, 0.062, 0.065), float3(0.026, 0.026, 0.028), fineSpall);
        float3 coreCol = float3(0.012, 0.012, 0.013);
        float3 col = lerp(spallCol, coreCol, hole);
        float deepMask = smoothstep(0.55, 0.78, hole);
        float barWarp = (n - 0.5) * 0.14;
        float barX = smoothstep(0.94, 0.985, abs(sin((inp.uv.x + barWarp) * 15.7 + 0.8))) * smoothstep(0.42, 0.72, fineSpall);
        float barY = smoothstep(0.95, 0.99, abs(sin((inp.uv.y - barWarp) * 13.1 + 2.1))) * smoothstep(0.45, 0.75, n);
        float recessedRebar = saturate(barX + barY) * deepMask * 0.35;
        col = lerp(col, float3(0.036, 0.030, 0.026), recessedRebar);
        return float4(col, inp.color.a * spallAlpha * 0.88);
    } else if (inp.emis > 0.5) {
        // Crisp bullet impact crater & soot ring
        float jagged = r + (n - 0.5) * 0.22;
        if (jagged > 0.95) discard;
        float core = 1.0 - smoothstep(0.18, 0.52, jagged);
        float3 col = lerp(inp.color.rgb * 0.45, float3(0.02, 0.02, 0.02), core);
        return float4(col, inp.color.a * smoothstep(0.95, 0.45, jagged));
    } else {
        // Persistent charred blast scorch ring on terrain/roads
        float jagged = r + (n - 0.5) * 0.32;
        float mask = smoothstep(0.98, 0.20, jagged);
        float3 col = lerp(float3(0.06, 0.055, 0.05), float3(0.015, 0.013, 0.012), smoothstep(0.75, 0.15, jagged));
        return float4(col, inp.color.a * mask * 0.82);
    }
}

float4 DecalPS(VfxPSIn inp) : SV_Target0
{
    float4 c = DecalColor(inp);
    // These colours were made for daylight: bring them to the light that is there
    if (B3On()) c.rgb *= B3Luma(B3Ambient(B3Field(inp.wpos, float3(0.0, 1.0, 0.0)), float3(0.0, 1.0, 0.0), inp.wpos)) * 2.0;
    return c;
}

// --- R2.5: Terrain-Conforming 7x7 Subdivided Scorch Crater Grid (DX12 Z-flipped heightmap UV!) ---
struct ScorchVSIn
{
    float2 localXZ      : POSITION;
    float4 instPosRad   : INST_POS_RAD; // xyz = center world pos, w = radius
    float4 instAgeParam : INST_AGE;     // x = age, y = max_age, zw = pad
};

struct ScorchPSIn
{
    float4 sv_pos   : SV_Position;
    float3 worldPos : TEXCOORD0;
    float2 localUV  : TEXCOORD1;
    float4 info     : TEXCOORD2; // x = ageFrac, y = rawAge, z = seed, w = radius
};

ScorchPSIn ScorchVS(ScorchVSIn v)
{
    float radius = max(0.5, v.instPosRad.w);
    float2 worldXZ = v.instPosRad.xz + v.localXZ * radius;
    float worldX = max(gFrame.gSkyHorizon.w, 64.0);
    float worldZ = max(gFrame.gFogParams.y, 64.0);
    // CRITICAL: DX12 terrain_heightmap row 0 is +world_size_z/2 -> v = 0.5 - wz / worldZ
    float2 terrainUV = float2(worldXZ.x / worldX + 0.5, 0.5 - worldXZ.y / worldZ);

    float terrainH = v.instPosRad.y;
    if (gFrame.gBindlessE.x != 0u && gFrame.gBindlessE.x != 0xFFFFFFFFu &&
        all(terrainUV >= 0.0) && all(terrainUV <= 1.0)) {
        Texture2D<float> htex = ResourceDescriptorHeap[gFrame.gBindlessE.x];
        terrainH = htex.SampleLevel(SampLinearClamp(), terrainUV, 0);
    }

    float3 wp = float3(worldXZ.x, terrainH + 0.055, worldXZ.y);
    float maxAge = max(1.0, v.instAgeParam.y);
    float ageFrac = saturate(v.instAgeParam.x / maxAge);
    float seed = Hash12(v.instPosRad.xz * 0.73);

    ScorchPSIn o;
    o.worldPos = wp;
    o.localUV = v.localXZ;
    o.info = float4(ageFrac, v.instAgeParam.x, seed, radius);
    o.sv_pos = mul(float4(wp, 1.0), gFrame.gViewProj);
    return o;
}

float4 ScorchPS(ScorchPSIn i) : SV_Target0
{
    float r = length(i.localUV);
    if (r > 1.0) discard;

    float ageFrac = i.info.x;
    float rawAge  = i.info.y;
    float seed    = i.info.z;

    float ang = atan2(i.localUV.y, i.localUV.x);
    float radialRays = ValueNoise2D(float2(ang * 3.5 + seed * 19.0, r * 3.0 + seed * 7.0));
    float blotch = Fbm2D(i.localUV * 3.8 + float2(seed * 23.1, seed * 41.7));

    float jaggedR = r + (blotch - 0.5) * 0.28 + (radialRays - 0.5) * 0.16 * r;
    float outerFade = 1.0 - smoothstep(0.32, 0.96, jaggedR);
    float coreMask  = 1.0 - smoothstep(0.05, 0.48, jaggedR);
    float lifeFade  = 1.0 - smoothstep(0.75, 1.0, ageFrac);

    float alpha = saturate(outerFade * 0.90 * lifeFade);
    clip(alpha - 0.02);

    float3 sunDir = normalize(gFrame.gSunDirIntensity.xyz);
    float3 sunRad = gFrame.gSunColor.rgb * gFrame.gSunDirIntensity.w;
    float3 skyAmb = lerp(gFrame.gSkyHorizon.rgb, gFrame.gSkyTop.rgb, 0.65) * 0.35;

    float3 sootCol = lerp(float3(0.055, 0.045, 0.038), float3(0.014, 0.012, 0.011), coreMask);
    float3 lit = sootCol * (skyAmb + sunRad * saturate(sunDir.y) * 0.35);

    uint lc = min(gLights.gLightCount, 12u);
    float3 V = normalize(gFrame.gCamPosTime.xyz - i.worldPos);
    for (uint li = 0u; li < lc; ++li) {
        float3 toL = gLights.gLightPosRad[li].xyz - i.worldPos;
        float d2 = dot(toL, toL);
        float d = sqrt(max(d2, 1e-4));
        float att = saturate(1.0 - d * gLights.gLightPosRad[li].w);
        att = att * att / (1.5 + d2 * 0.045);
        if (att > 0.004) {
            lit += EvalDirectPBR(float3(0.0, 1.0, 0.0), V, toL / d, sootCol, 0.0, 0.92,
                                 gLights.gLightColInt[li].rgb * (max(gLights.gLightColInt[li].w, 0.0) * att));
        }
    }

    float emberHeat = saturate(1.0 - rawAge / 3.5);
    float emberSparks = smoothstep(0.62, 0.88, blotch) * coreMask * emberHeat;
    lit += float3(3.4, 0.85, 0.12) * emberSparks;

    if (B3On()) return float4(lit * B3EmitScale(), alpha);
    if (gFrame.gThermalParams.x > 0.5) {
        float tCrater = 0.18 + emberHeat * coreMask * 2.2 + emberSparks * 2.8;
        return float4(tCrater, tCrater, tCrater, alpha);
    }

    float dist = length(gFrame.gCamPosTime.xyz - i.worldPos);
    float fogStart = gFrame.gFogColorStart.w;
    float fogEnd = max(gFrame.gFogParams.x, fogStart + 10.0);
    float fogAmt = saturate((dist - fogStart) / (fogEnd - fogStart));
    lit = lerp(lit, gFrame.gFogColorStart.rgb, fogAmt * fogAmt * 0.72);
    return float4(lit, alpha);
}

float4 TracerPS(VfxPSIn inp) : SV_Target0
{
    float edge = 1.0 - abs(inp.uv.y * 2.0 - 1.0);
    float core = pow(saturate(edge), 1.8);
    float tail = (inp.uv.x < 0.0) ? lerp(1.0, 0.75, saturate(-inp.uv.x - 1.0)) : saturate(inp.uv.x);
    return float4(inp.color.rgb * (1.0 + inp.emis) * B3EmitScale(), inp.color.a * core * tail);
}

// --- Shared 2D TC2/TC HUD & UI Pass (consumes HudRenderer::BuildFrameGeometry directly!) ---
struct HudVSIn
{
    float2 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct HudPSIn
{
    float4 sv_pos : SV_Position;
    float2 uv     : TEXCOORD0;
    float4 color  : COLOR0;
};

HudPSIn HudVS(HudVSIn inp)
{
    // gPush.f0.xy = inv_w, inv_h
    HudPSIn o;
    float ndcX = inp.pos.x * gPush.f0.x * 2.0 - 1.0;
    float ndcY = 1.0 - inp.pos.y * gPush.f0.y * 2.0;
    o.sv_pos = float4(ndcX, ndcY, 0.0, 1.0);
    o.uv = inp.uv;
    o.color = inp.color;
    return o;
}

float4 HudPS(HudPSIn inp) : SV_Target0
{
    // gPush.p0 = hud texture SRV index, gPush.p1 = sampler slot (2=PointClamp for font, 1=LinearClamp for minimap)
    Texture2D<float4> tex = ResourceDescriptorHeap[gPush.p0];
    SamplerState smp = SamplerDescriptorHeap[gPush.p1];
    return tex.Sample(smp, inp.uv) * inp.color;
}
)HLSL";

} // namespace turncoat::render::dx12::shaders
