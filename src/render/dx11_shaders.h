#pragma once

namespace turncoat::render::shaders {

// ============================================================================
// Common HLSL 5.0 header shared across all 3D world shaders.
// Uses row_major float4x4 with DirectX row-vector convention: mul(v, M).
// Sprint 4: 3-Cascade CSM (2048x2048x3), Cotangent-Frame Normal Mapping,
//           Multi-Layer Photorealistic Terrain, Swaying Undergrowth, Scorch Decals.
// ============================================================================
inline constexpr const char* kCommonHeader = R"HLSL(
cbuffer FrameCB : register(b0)
{
    row_major float4x4 gView;
    row_major float4x4 gProj;
    row_major float4x4 gViewProj;
    row_major float4x4 gInvViewProj;
    row_major float4x4 gInvProj;
    row_major float4x4 gLightViewProj[3];

    float4 gCascadeSplits;   // x = 45, y = 200, z = 850, w = shadowMapTexelSize (1/2048)
    float4 gCamPosTime;      // xyz = camera world pos, w = time_sec
    float4 gCamFwdWater;     // xyz = camera forward, w = water_height
    float4 gSunDirIntensity; // xyz = normalized direction TOWARD sun, w = sun intensity
    float4 gSunColor;        // rgb = sun linear color, w = exposure
    float4 gSkyTop;          // rgb = zenith sky color, w = shadowsEnabled (1.0 or 0.0)
    float4 gSkyHorizon;      // rgb = horizon sky color, w = terrainWorldSizeX
    float4 gFogColorStart;   // rgb = fog color, w = fog_start
    float4 gFogParams;       // x = fog_end, y = terrainWorldSizeZ, z = terrainHeightScale, w = aspect
    float4 gScreenSize;      // xy = width, height, zw = 1/width, 1/height
    float4 gAmbientWeather;  // rgb = explicit weather ambient color (linear), w = blend weight [0..1]
    float4 gThermalParams;   // x = flirMode (0=Off, 1=WhiteHot, 2=BlackHot), y = tvMissileCam (0/1), z = weatherId, w = unused
    float4 gCloudParams;     // x = cloudBottom (water_height+185), y = cloudTop (water_height+385), z = coverage [0..1], w = densityScale
    float4 gCloudStyle;      // rgb = cloudTint (linear), w = frameIndex (for temporal IGN dithering)
};

cbuffer ObjectCB : register(b1)
{
    row_major float4x4 gWorld;
    float4 gColorTint;   // rgba tint
    float4 gMatParams;   // x = roughness / atlasCols, y = metallic / atlasRows, z = alphaCutoff, w = flags
    float4 gMatPbrExtra; // x = materialClass (0..8), y = roughnessScale, z = metallicScale, w = normalMode (0=none, 1=3ch_gloss, 2=BC5, 3=BC1_noAlpha)
    float4 gMatTexFlags; // x = hasSpecTex (0/1), y = specIsBC4 (0/1), z = hasNormalTex (0/1), w = normalUsesUv1 (0/1)
    float4 gMatExtra2;   // x = hasDetailTex (0/1), y = cutoutUsesDetailAlpha (0/1), z = skinMode (0/1/2), w = soldierMetaBase
    uint4  gSkinParams;  // x = palette_offset (32-bit), y = bone_count, z = unused, w = 1: LoadedMesh::sways
};

cbuffer ShadowCB : register(b2)
{
    row_major float4x4 gShadowViewProj;
    float4 gShadowCascadeInfo; // x = cascadeIdx, y = texelSize, z = biasScale, w = unused
};

static const uint kMaxDynamicLights = 32u;

cbuffer DynamicLightsCB : register(b4)
{
    float4 gLightPosRad[32]; // xyz = world pos, w = invRadius
    float4 gLightColInt[32]; // rgb = linear color, w = intensity
    uint   gLightCount;
    float3 gLightPad;
};

static const float2 kPoisson9[9] =
{
    float2( 0.0000,  0.0000),
    float2( 0.2450,  0.5120),
    float2(-0.5620,  0.2980),
    float2( 0.6840, -0.1850),
    float2(-0.2150, -0.6420),
    float2( 0.4210,  0.8320),
    float2(-0.8450, -0.3510),
    float2( 0.8720,  0.3410),
    float2(-0.3410,  0.8610)
};

float Hash12(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float ValueNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = Hash12(i + float2(0.0, 0.0));
    float b = Hash12(i + float2(1.0, 0.0));
    float c = Hash12(i + float2(0.0, 1.0));
    float d = Hash12(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float Fbm4(float2 p)
{
    float v = 0.0;
    float a = 0.5;
    float2x2 rot = float2x2(0.8, 0.6, -0.6, 0.8);
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        v += a * ValueNoise2D(p);
        p = mul(p, rot) * 2.03 + float2(17.1, 31.7);
        a *= 0.5;
    }
    return v;
}

float Hash13(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float ValueNoise3D(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * (3.0 - 2.0 * f);

    float n000 = Hash13(i + float3(0.0, 0.0, 0.0));
    float n100 = Hash13(i + float3(1.0, 0.0, 0.0));
    float n010 = Hash13(i + float3(0.0, 1.0, 0.0));
    float n110 = Hash13(i + float3(1.0, 1.0, 0.0));
    float n001 = Hash13(i + float3(0.0, 0.0, 1.0));
    float n101 = Hash13(i + float3(1.0, 0.0, 1.0));
    float n011 = Hash13(i + float3(0.0, 1.0, 1.0));
    float n111 = Hash13(i + float3(1.0, 1.0, 1.0));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);

    float nxy0 = lerp(nx00, nx10, u.y);
    float nxy1 = lerp(nx01, nx11, u.y);
    return lerp(nxy0, nxy1, u.z);
}

float3 ReconstructWorldPosFromDepth(float2 uv, float depth)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 wp = mul(float4(ndc, depth, 1.0), gInvViewProj);
    return wp.xyz / max(abs(wp.w), 1e-5);
}

// ============================================================================
// Sprint 15: 3D Volumetric Cumulus Density & Fast Rolling 3D Cloud Shadows
//   Cloud slab is strictly anchored to water_height:
//     cloudBottom = water_height + 185m, cloudTop = water_height + 385m
// ============================================================================
float SampleCloudDensity(float3 worldPos, float timeSec, bool withDetail)
{
    float cBot = gCloudParams.x;
    float cTop = gCloudParams.y;
    float h = saturate((worldPos.y - cBot) / max(cTop - cBot, 1.0));
    float hProf = smoothstep(0.0, 0.16, h) * (1.0 - smoothstep(0.56, 1.0, h));
    if (hProf <= 0.001) return 0.0;

    // Gentle anvil spread near cloud top + steady wind drift (gTime * 5.0)
    float3 wp = worldPos + float3(timeSec * 5.0, 0.0, timeSec * 2.2);
    float anvilScale = lerp(1.0, 0.86, smoothstep(0.55, 1.0, h));

    float macro = ValueNoise2D(wp.xz * 0.00085 + float2(7.3, 11.1));
    float n0 = ValueNoise3D(wp * float3(0.0025 * anvilScale, 0.0052, 0.0025 * anvilScale));
    float n1 = ValueNoise3D(wp * float3(0.0062, 0.0110, 0.0062) + float3(19.1, 7.3, 31.7));
    float base = n0 * 0.56 + n1 * 0.26 + macro * 0.18;

    float thresh = lerp(0.62, 0.36, saturate(gCloudParams.z));
    float d = saturate((base - thresh) / max(1.0 - thresh, 0.12));
    d *= hProf;

    if (withDetail && d > 0.003)
    {
        float e1 = ValueNoise3D(wp * float3(0.0115, 0.0165, 0.0115) + float3(41.2, 13.5, 9.7));
        float e2 = ValueNoise3D(wp * float3(0.0260, 0.0340, 0.0260) + float3(73.4, 29.1, 51.3));
        float billow = (1.0 - abs(e1 * 2.0 - 1.0)) * 0.65 + (1.0 - abs(e2 * 2.0 - 1.0)) * 0.35;
        d = saturate(d * 1.58 - (1.0 - billow) * 0.36 * (1.0 - d * 0.55));
    }
    return d * gCloudParams.w;
}

float EvaluateCloudShadow(float3 worldPos, float3 sunDir, float timeSec)
{
    if (B3On() || gThermalParams.x > 0.5 || gCloudParams.z <= 0.01) return 1.0;

    float cBot = gCloudParams.x;
    float cTop = gCloudParams.y;
    float aboveFade = 1.0 - smoothstep(cBot, cTop, worldPos.y);
    if (aboveFade <= 0.005) return 1.0;

    float cloudMidY = lerp(cBot, cTop, 0.35);
    float dy = max(sunDir.y, 0.18);
    float t = max(0.0, (cloudMidY - worldPos.y) / dy);
    float2 shadowXZ = worldPos.xz + sunDir.xz * t + float2(timeSec * 5.0, timeSec * 2.2);

    // Fast 2-octave rolling cloud shadow projection matching the 3D cumulus field
    float c0 = ValueNoise2D(shadowXZ * 0.0025);
    float c1 = ValueNoise2D(shadowXZ * 0.00085 + float2(7.3, 11.1));
    float base = c0 * 0.68 + c1 * 0.32;
    float thresh = lerp(0.62, 0.36, saturate(gCloudParams.z));
    float occ = saturate((base - thresh) / max(1.0 - thresh, 0.15));

    float shadowMin = lerp(0.54, 0.38, saturate(gCloudParams.z));
    float cloudSh = lerp(1.0, shadowMin, smoothstep(0.04, 0.68, occ));
    return lerp(1.0, cloudSh, aboveFade);
}
)HLSL" R"HLSL(
// Screen-space cotangent-frame tangent-space normal mapping (branch-free, gradient-safe!)
// normalMode: 0=none/legacy, 1=RGBA/BC3 with gloss in .a, 2=BC5 2-ch XY (nm.a==1 ignored), 3=BC1 opaque (nm.a==1 ignored)
float4 SampleNormalAndGlossEx(
    float3 N,
    float3 worldPos,
    float2 uv,
    Texture2D<float4> normTex,
    SamplerState samp,
    float strength,
    float hasNormalTex,
    float normalMode)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float4 nm = normTex.Sample(samp, uv);
    float3 mapN = nm.xyz * 2.0 - 1.0;

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float maxLenSq = max(dot(T, T), dot(B, B));
    float invmax = rsqrt(max(maxLenSq, 1e-18));
    float3x3 TBN = float3x3(T * invmax, B * invmax, N);

    float isBc5 = step(1.5, normalMode) * (1.0 - step(2.5, normalMode));
    float isOpaque3Ch = step(2.5, normalMode);
    float isFlatXY = step(abs(mapN.x), 0.015) * step(abs(mapN.y), 0.015);
    float isFlat = isFlatXY * lerp(step(0.90, mapN.z), 1.0, isBc5);
    float validUv = step(1e-16, maxLenSq);
    float hasData = lerp(step(0.08, dot(mapN, mapN)), 1.0 - isFlatXY, isBc5);
    float validMap = hasData * (1.0 - isFlat) * validUv * step(0.001, strength) * step(0.5, hasNormalTex);

    float2 xy = mapN.xy * (strength * validMap);
    float z = sqrt(saturate(1.0 - dot(xy, xy)));
    float3 tanNorm = mul(float3(xy, z), TBN);
    float tanLenSq = dot(tanNorm, tanNorm);
    float safePerturb = validMap * step(1e-12, tanLenSq);
    float3 perturbed = tanNorm * rsqrt(max(tanLenSq, 1e-12));
    float3 finalN = normalize(lerp(N, perturbed, safePerturb));
    float hasAlphaGloss = 1.0 - saturate(isBc5 + isOpaque3Ch);
    float outGloss = lerp(0.5, lerp(0.5, nm.a, validMap), hasAlphaGloss);
    return float4(finalN, outGloss);
}

float4 SampleNormalAndGloss(
    float3 N,
    float3 worldPos,
    float2 uv,
    Texture2D<float4> normTex,
    SamplerState samp,
    float strength)
{
    return SampleNormalAndGlossEx(N, worldPos, uv, normTex, samp, strength, 1.0, 1.0);
}

float SampleSingleCascadePCF(
    row_major float4x4 lightVP,
    float cascadeSlice,
    float normalBiasScale,
    float depthBiasBase,
    float pcfRadiusTexels,
    float3 worldPos,
    float3 worldNormal,
    float ndotl,
    Texture2DArray<float> shadowMap,
    SamplerComparisonState shadowSamp)
{
    float normalBias = normalBiasScale * lerp(1.35, 0.35, ndotl);
    float4 lp = mul(float4(worldPos + worldNormal * normalBias, 1.0), lightVP);
    if (abs(lp.w) < 1e-5) return 1.0;

    float3 ndc = lp.xyz / lp.w;
    float2 uv = float2(ndc.x * 0.5 + 0.5, -ndc.y * 0.5 + 0.5);
    if (uv.x < 0.003 || uv.x > 0.997 || uv.y < 0.003 || uv.y > 0.997 || ndc.z <= 0.0 || ndc.z >= 1.0)
        return 1.0;

    float depthBias = depthBiasBase * max(0.35, 1.15 - ndotl);
    float cmpZ = ndc.z - depthBias;
    float texel = gCascadeSplits.w * pcfRadiusTexels;

    float angle = Hash12(worldPos.xz * 7.13 + worldPos.y * 3.71) * 6.2831853;
    float s = sin(angle);
    float c = cos(angle);
    float2x2 rot = float2x2(c, -s, s, c);

    float sum = 0.0;
    [unroll]
    for (int i = 0; i < 9; ++i)
    {
        float2 ofs = mul(kPoisson9[i], rot) * texel;
        sum += shadowMap.SampleCmpLevelZero(shadowSamp, float3(uv + ofs, cascadeSlice), cmpZ);
    }
    return sum / 9.0;
}

float B3SunShadow(float3 pos, float3 n, Texture2DArray<float> maps, SamplerComparisonState samp); // dx11_tc_hlsl.h

float SampleShadowCSM(
    float3 worldPos,
    float3 worldNormal,
    Texture2DArray<float> shadowMap,
    SamplerComparisonState shadowSamp)
{
    if (gSkyTop.w < 0.5) return 1.0;
    [branch]
    if (B3On()) return B3SunShadow(worldPos, worldNormal, shadowMap, shadowSamp);

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float ndotl = saturate(dot(worldNormal, sunDir));
    float camDist = length(worldPos - gCamPosTime.xyz);

    float s0 = gCascadeSplits.x; // ~45m
    float s1 = gCascadeSplits.y; // ~200m
    float s2 = gCascadeSplits.z; // ~850m

    if (camDist < s0)
    {
        float sh0 = SampleSingleCascadePCF(gLightViewProj[0], 0.0, 0.055, 0.00028, 1.45, worldPos, worldNormal, ndotl, shadowMap, shadowSamp);
        float blend0 = smoothstep(s0 * 0.80, s0, camDist);
        if (blend0 > 0.001)
        {
            float sh1 = SampleSingleCascadePCF(gLightViewProj[1], 1.0, 0.16, 0.00055, 1.65, worldPos, worldNormal, ndotl, shadowMap, shadowSamp);
            return lerp(sh0, sh1, blend0);
        }
        return sh0;
    }
    else if (camDist < s1)
    {
        float sh1 = SampleSingleCascadePCF(gLightViewProj[1], 1.0, 0.16, 0.00055, 1.65, worldPos, worldNormal, ndotl, shadowMap, shadowSamp);
        float blend1 = smoothstep(s1 * 0.82, s1, camDist);
        if (blend1 > 0.001)
        {
            float sh2 = SampleSingleCascadePCF(gLightViewProj[2], 2.0, 0.45, 0.00105, 1.85, worldPos, worldNormal, ndotl, shadowMap, shadowSamp);
            return lerp(sh1, sh2, blend1);
        }
        return sh1;
    }
    else if (camDist < s2)
    {
        float sh2 = SampleSingleCascadePCF(gLightViewProj[2], 2.0, 0.45, 0.00105, 1.85, worldPos, worldNormal, ndotl, shadowMap, shadowSamp);
        float fadeOut = smoothstep(s2 * 0.85, s2, camDist);
        return lerp(sh2, 1.0, fadeOut);
    }
    return 1.0;
}

float3 SrgbToLinear(float3 c)
{
    return pow(max(c, 0.0), 2.2);
}

// ============================================================================
// Sprint 33: Animated Dual-Layer Domain-Warped Voronoi Underwater Caustics
//   Produces crisp dancing turquoise-gold sunlight refraction webs on sandy
//   seabeds (shared between TerrainPS and WaterPS so shoreline transitions are
//   100% seamless!).
// ============================================================================
float CausticVoronoiLayer(float2 p, float t)
{
    float2 n = floor(p);
    float2 f = frac(p);
    float f1 = 8.0;
    float f2 = 8.0;
    [unroll]
    for (int j = -1; j <= 1; ++j)
    {
        [unroll]
        for (int k = -1; k <= 1; ++k)
        {
            float2 g = float2(float(k), float(j));
            float2 cell = n + g;
            float h1 = Hash12(cell + float2(1.7, 9.2));
            float h2 = Hash12(cell + float2(8.3, 2.8));
            float2 o = 0.5 + 0.42 * sin(t + 6.2831853 * float2(h1, h2));
            float2 r = g + o - f;
            float d = dot(r, r);
            if (d < f1)
            {
                f2 = f1;
                f1 = d;
            }
            else if (d < f2)
            {
                f2 = d;
            }
        }
    }
    float edge = sqrt(max(f2, 0.0)) - sqrt(max(f1, 0.0));
    return exp(-edge * 7.2);
}

float EvaluateUnderwaterCaustics(float2 xz, float t)
{
    float2 warp = float2(
        sin(xz.y * 0.45 + t * 1.15) * 0.28,
        cos(xz.x * 0.45 - t * 0.95) * 0.28);
    float c1 = CausticVoronoiLayer(xz * 0.42 + warp + float2( t * 0.14,  t * 0.10), t * 1.25);
    float c2 = CausticVoronoiLayer(xz * 0.71 - warp * 0.8 + float2(-t * 0.18,  t * 0.15) + float2(7.3, 13.1), t * 1.65);
    float web = saturate(c1 * 0.60 + c2 * 0.50 + (c1 * c2) * 1.35);
    return pow(web, 1.35);
}
)HLSL" R"HLSL(
float3 ComputeSkyGradient(float3 dir)
{
    float3 d = normalize(dir);
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 topLin = SrgbToLinear(gSkyTop.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);

    float elev = saturate(d.y);
    float horizonPow = pow(max(1.0 - elev, 0.0), 3.2);
    float3 sky = lerp(topLin, horLin, horizonPow);

    if (d.y < 0.0)
    {
        float3 deepSea = horLin * float3(0.32, 0.44, 0.56);
        sky = lerp(horLin, deepSea, saturate(-d.y * 5.0));
    }

    float isSunset = (gThermalParams.z > 0.5 && gThermalParams.z < 1.5) ? 1.0 : 0.0;
    float sunCos = saturate(dot(d, sunDir));
    float mieBroad = pow(sunCos, 7.0) * 0.28 * lerp(1.0, 0.45, isSunset);
    float mieTight = pow(sunCos, 72.0) * 1.10 * lerp(1.0, 0.55, isSunset);
    sky += sunLin * (mieBroad + mieTight) * max(0.30, gSunDirIntensity.w * 0.42);
    return sky;
}

float3 ApplyAtmosphericFog(float3 color, float3 worldPos)
{
    if (B3On()) return color; // TC levels have their own fog, see B3Fog
    float3 toFrag = worldPos - gCamPosTime.xyz;
    float dist = length(toFrag);
    float3 viewDir = toFrag / max(dist, 1e-4);

    float fogStart = max(25.0, gFogColorStart.w);
    float fogEnd = max(fogStart + 120.0, gFogParams.x);
    float linFog = saturate((dist - fogStart) / (fogEnd - fogStart));
    float expFog = 1.0 - exp(-max(0.0, dist - fogStart * 0.5) * (1.25 / fogEnd));
    float denseBoost = saturate((80.0 - fogStart) / 35.0);
    float maxFog = lerp(0.76, 0.90, denseBoost);
    float fogAmt = saturate(lerp(linFog * linFog, expFog, 0.55) * maxFog);

    float heightAboveSea = max(0.0, worldPos.y - gCamFwdWater.w);
    float heightFactor = exp(-heightAboveSea * 0.0025);
    fogAmt *= lerp(0.50, 1.0, heightFactor);

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float sunCos = saturate(dot(viewDir, sunDir));
    float isSunset = (gThermalParams.z > 0.5 && gThermalParams.z < 1.5) ? 1.0 : 0.0;
    float isDay = saturate((gSunDirIntensity.w - 0.25) / 0.75);

    // Sprint 33: Soft coastal Rayleigh aerial perspective (keeps <90m crisp, adds Pacific depth to distant ridges & USS Essex!)
    float3 fogLin = SrgbToLinear(gFogColorStart.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float coastalMist = smoothstep(95.0, 520.0, dist) * exp(-heightAboveSea * 0.009) * (1.0 - denseBoost) * isDay;
    float3 coastalTint = lerp(horLin * float3(0.78, 0.92, 1.08), fogLin, 0.45);
    float3 baseFogCol = lerp(fogLin, coastalTint, coastalMist * 0.42);

    // Sprint 35: Restrained dusk Mie forward-scattering so terrain, armor & soldiers facing sunset stay razor-sharp!
    float mieBroad = pow(sunCos, 6.0);
    float mieTight = pow(sunCos, 24.0);
    float mieBoost = lerp(0.36, 0.22, denseBoost) * lerp(1.0, 0.58, isSunset);
    float3 fogCol = lerp(baseFogCol, sunLin * (1.18 + 0.35 * mieTight), saturate((mieBroad * 0.75 + mieTight * 0.45) * mieBoost));

    // Gentle distant coastal aerial haze lift (zero screen-space dirt/noise!)
    float effFogAmt = saturate(fogAmt + coastalMist * 0.14 * (1.0 - fogAmt));
    return lerp(color, fogCol, effFogAmt);
}

float3 ComputeHemisphereAmbient(float3 N)
{
    float up = N.y * 0.5 + 0.5;
    float3 topLin = SrgbToLinear(gSkyTop.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);
    float3 groundBounce = horLin * float3(0.32, 0.28, 0.22);
    float3 skyAmb = lerp(horLin * 0.58, topLin * 0.85, saturate(N.y));
    float3 baseAmb = lerp(groundBounce, skyAmb, up) * 0.54;
    // Sprint 9: Weather preset explicit ambient modulation (GoldenSunset / OvercastStorm / NightNvgOps)
    float3 weatherAmb = gAmbientWeather.rgb * lerp(0.55, 1.25, up);
    baseAmb = lerp(baseAmb, weatherAmb, saturate(gAmbientWeather.w));
    // Sprint 6: Moody dark slate-teal ambient lift in Zombie Horde dense-mist mode (fogStart < 75m)
    float hordeMix = saturate((75.0 - gFogColorStart.w) / 30.0);
    float3 hordeAmbient = float3(0.10, 0.14, 0.16) * lerp(0.38, 0.62, up);
    return baseAmb + hordeAmbient * hordeMix;
}

// ============================================================================
// Sprint 9: High-Frequency Procedural PBR Micro-Detail Normal & Roughness
//   Smoothly distance-faded from 1.0 at 0..25m down to 0.0 at 95m (zero shimmer!)
//   Returns float4(perturbedWorldNormal.xyz, roughnessDelta).
// ============================================================================
float MicroDetailHeight2D(float2 p)
{
    return ValueNoise2D(p) * 0.62 + ValueNoise2D(p * 2.41 + float2(13.7, 29.3)) * 0.38;
}

float4 ComputeMicroDetailNormal(float3 worldPos, float3 N, float scale, float strength)
{
    float dist = length(worldPos - gCamPosTime.xyz);
    float distFade = 1.0 - smoothstep(25.0, 95.0, dist);
    if (distFade <= 0.002 || strength <= 0.001)
    {
        return float4(N, 0.0);
    }

    float3 triW = pow(abs(N), 4.0);
    triW /= max(triW.x + triW.y + triW.z, 1e-4);

    float3 p = worldPos * scale;
    float eps = 0.035;

    float hX0 = MicroDetailHeight2D(p.zy);
    float hXu = MicroDetailHeight2D(p.zy + float2(eps, 0.0));
    float hXv = MicroDetailHeight2D(p.zy + float2(0.0, eps));
    float3 gX = float3(0.0, hX0 - hXv, hX0 - hXu);

    float hY0 = MicroDetailHeight2D(p.xz + float2(19.7, 5.1));
    float hYu = MicroDetailHeight2D(p.xz + float2(19.7 + eps, 5.1));
    float hYv = MicroDetailHeight2D(p.xz + float2(19.7, 5.1 + eps));
    float3 gY = float3(hY0 - hYu, 0.0, hY0 - hYv);

    float hZ0 = MicroDetailHeight2D(p.xy + float2(31.4, 14.2));
    float hZu = MicroDetailHeight2D(p.xy + float2(31.4 + eps, 14.2));
    float hZv = MicroDetailHeight2D(p.xy + float2(31.4, 14.2 + eps));
    float3 gZ = float3(hZ0 - hZu, hZ0 - hZv, 0.0);

    float3 grad = (gX * triW.x + gY * triW.y + gZ * triW.z) / eps;
    grad -= N * dot(grad, N);

    float microH = hX0 * triW.x + hY0 * triW.y + hZ0 * triW.z;
    float3 outN = normalize(N + grad * (strength * 0.085 * distFade));
    float roughDelta = (microH - 0.5) * 0.28 * distFade;
    return float4(outN, roughDelta);
}

// Gradient-safe UV-space micro-detail (brushed metal on moving vehicles/weapons & fabric weave on soldiers)
// Must be called outside varying control flow; returns float4(perturbedN.xyz, roughDelta).
float4 ComputeUvMicroDetail(
    float3 N,
    float3 worldPos,
    float2 uv,
    float2 uvScale,
    float strength,
    float weaveMix)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float dist = length(worldPos - gCamPosTime.xyz);
    float distFade = 1.0 - smoothstep(25.0, 95.0, dist);

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float maxLenSq = max(dot(T, T), dot(B, B));
    float invmax = rsqrt(max(maxLenSq, 1e-18));
    float validUv = step(1e-16, maxLenSq);
    float3x3 TBN = float3x3(T * invmax, B * invmax, N);

    float2 p = uv * uvScale;
    float eps = 0.04;
    float n0 = MicroDetailHeight2D(p);
    float nu = MicroDetailHeight2D(p + float2(eps, 0.0));
    float nv = MicroDetailHeight2D(p + float2(0.0, eps));

    // Fine tactical fabric cross-weave pattern when weaveMix > 0
    float w0 = (sin(p.x * 6.2831853) * sin(p.y * 6.2831853)) * 0.5 + 0.5;
    float wu = (sin((p.x + eps) * 6.2831853) * sin(p.y * 6.2831853)) * 0.5 + 0.5;
    float wv = (sin(p.x * 6.2831853) * sin((p.y + eps) * 6.2831853)) * 0.5 + 0.5;

    float h0 = lerp(n0, w0 * 0.55 + n0 * 0.45, weaveMix);
    float hu = lerp(nu, wu * 0.55 + nu * 0.45, weaveMix);
    float hv = lerp(nv, wv * 0.55 + nv * 0.45, weaveMix);

    float2 xy = float2((h0 - hu) / eps, (h0 - hv) / eps) * (strength * 0.08 * distFade * validUv);
    xy = clamp(xy, -0.45, 0.45);
    float z = sqrt(saturate(1.0 - dot(xy, xy)));
    float3 perturbed = normalize(mul(float3(xy, z), TBN));
    float3 outN = normalize(lerp(N, perturbed, validUv * step(0.002, distFade * strength)));
    float roughDelta = (h0 - 0.5) * 0.24 * distFade * validUv;
    return float4(outN, roughDelta);
}
)HLSL" R"HLSL(
// ============================================================================
// Sprint 32: RTX 4090 HD PBR Primitives (Trowbridge-Reitz GGX + Gradient-Safe
//            Sobel Albedo-to-Normal Synthesis for 2005 TC2 Textures!)
// ============================================================================
float D_GGX(float ndoth, float rough)
{
    float a = max(rough * rough, 0.0025);
    float a2 = a * a;
    float d = (ndoth * ndoth) * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-5);
}

float G_SmithGGX(float ndotv, float ndotl, float rough)
{
    float r = rough + 1.0;
    float k = (r * r) * 0.125;
    float gv = ndotv / max(ndotv * (1.0 - k) + k, 1e-4);
    float gl = ndotl / max(ndotl * (1.0 - k) + k, 1e-4);
    return gv * gl;
}

float3 F_Schlick(float cosTheta, float3 F0)
{
    float m = saturate(1.0 - cosTheta);
    float m2 = m * m;
    return F0 + (1.0 - F0) * (m2 * m2 * m);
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
    float3 zenith = SrgbToLinear(gSkyTop.rgb);
    float3 horiz  = SrgbToLinear(gSkyHorizon.rgb);
    float3 ground = horiz * float3(0.32, 0.34, 0.32);
    float3 skyEnv = (dir.y >= 0.0)
        ? lerp(horiz, zenith, pow(up, lerp(0.58, 0.95, roughness)))
        : lerp(horiz, ground, saturate(-dir.y * 3.0));
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float cosTheta = max(dot(dir, sunDir), 0.0);
    float specExp = lerp(128.0, 4.0, saturate(roughness * 1.15));
    float lobe = pow(cosTheta, specExp) * lerp(1.35, 0.18, roughness);
    skyEnv += SrgbToLinear(gSunColor.rgb) * lobe * saturate(sunDir.y * 4.0 + 0.35);
    return skyEnv;
}

// Gradient-safe 4-tap sub-texel Sobel Albedo-to-Normal Synthesis (uses SampleGrad so it is
// 100% legal inside varying control flow with zero HLSL warnings and zero distant shimmering!)
float3 SynthesizeAlbedoMicroNormal(
    float3 N,
    float3 dp1,
    float3 dp2,
    float2 duv1,
    float2 duv2,
    float2 uv,
    Texture2D<float4> diffTex,
    SamplerState samp,
    float centerLuma,
    float strength,
    float fade,
    out float outMicroAo)
{
    outMicroAo = 1.0;
    if (fade <= 0.002 || strength <= 0.001) return N;

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float maxLenSq = max(dot(T, T), dot(B, B));
    if (maxLenSq < 1e-7) return N;

    float invmax = rsqrt(maxLenSq);
    float3 tDir = T * invmax;
    float3 bDir = B * invmax;

    float2 uvFoot = abs(duv1) + abs(duv2);
    float2 stepUV = clamp(uvFoot * 0.70, float2(0.0008, 0.0008), float2(0.0042, 0.0042));

    float3 lumaW = float3(0.299, 0.587, 0.114);
    float lL = dot(diffTex.SampleGrad(samp, uv - float2(stepUV.x, 0.0), duv1, duv2).rgb, lumaW);
    float lR = dot(diffTex.SampleGrad(samp, uv + float2(stepUV.x, 0.0), duv1, duv2).rgb, lumaW);
    float lD = dot(diffTex.SampleGrad(samp, uv - float2(0.0, stepUV.y), duv1, duv2).rgb, lumaW);
    float lU = dot(diffTex.SampleGrad(samp, uv + float2(0.0, stepUV.y), duv1, duv2).rgb, lumaW);

    float2 grad = float2(lL - lR, lD - lU) * (strength * fade);
    grad = clamp(grad, -0.58, 0.58);
    float lap = centerLuma - 0.25 * (lL + lR + lD + lU);
    outMicroAo = clamp(1.0 + lap * (0.95 * fade), 0.72, 1.08);

    float3 deltaN = tDir * grad.x + bDir * grad.y;
    deltaN -= N * dot(deltaN, N);
    return normalize(N + deltaN);
}

// ============================================================================
// Sprint 9 + Sprint 34: 32 Live Dynamic GPU Point Lights (Smooth Quadratic Falloff)
//   Early squared-distance reject before sqrt keeps 32 simultaneous lights ultra-fast!
// ============================================================================
float3 EvaluateDynamicPointLights(
    float3 worldPos,
    float3 N,
    float3 V,
    float3 albedo,
    float roughness,
    float metallic)
{
    if (gLightCount == 0u) return float3(0.0, 0.0, 0.0);

    float3 accum = float3(0.0, 0.0, 0.0);
    float specPow = lerp(140.0, 12.0, saturate(roughness));
    float specScale = lerp(0.18, 1.05, saturate(metallic));
    uint count = min(gLightCount, kMaxDynamicLights);

    [loop]
    for (uint li = 0u; li < count; ++li)
    {
        float3 Lvec = gLightPosRad[li].xyz - worldPos;
        float invR = gLightPosRad[li].w;
        float distSq = dot(Lvec, Lvec);
        float normDSq = distSq * (invR * invR);
        if (normDSq >= 1.0) continue;

        float invDist = rsqrt(max(distSq, 1e-6));
        float normD = (distSq * invDist) * invR;
        float att = saturate(1.0 - normD);
        att = att * att; // Smooth physically-inspired quadratic falloff

        float3 L = Lvec * invDist;
        float rawNdotL = dot(N, L);
        float diff = saturate((rawNdotL + 0.14) / 1.14);
        if (diff <= 0.001) continue;

        float3 litTerm = albedo * ((1.0 - metallic * 0.42) * diff);
        if (rawNdotL > 0.001)
        {
            float3 H = normalize(L + V);
            float spec = pow(saturate(dot(N, H)), specPow) * specScale * rawNdotL;
            litTerm += lerp(float3(1.0, 1.0, 1.0), albedo, metallic) * spec;
        }

        float3 lightCol = gLightColInt[li].rgb * max(gLightColInt[li].w, 0.0);
        accum += lightCol * (att * litTerm);
    }
    return accum;
}

// ============================================================================
// Sprint 15: Fast 2-Sample Sky + 3D Volumetric Cloud Reflection Fallback
//   Used on WaterPS SSR miss so rolling 3D clouds reflect across the ocean!
// ============================================================================
float3 EvaluateSkyCloudReflection(float3 origin, float3 reflDir, float timeSec)
{
    float3 d = normalize(reflDir);
    float3 sky = ComputeSkyGradient(d);
    if (gThermalParams.x > 0.5 || gCloudParams.z <= 0.01 || d.y <= 0.02)
        return sky;

    float cBot = gCloudParams.x;
    float cTop = gCloudParams.y;
    float t1 = max(0.0, (lerp(cBot, cTop, 0.28) - origin.y) / max(d.y, 0.04));
    float t2 = max(0.0, (lerp(cBot, cTop, 0.62) - origin.y) / max(d.y, 0.04));
    if (t1 > 3400.0) return sky;

    float d1 = SampleCloudDensity(origin + d * min(t1, 3200.0), timeSec, false);
    float d2 = SampleCloudDensity(origin + d * min(t2, 3400.0), timeSec, false);
    float cloudAmt = saturate((d1 * 0.65 + d2 * 0.55) * 1.45);
    float horizonFade = smoothstep(0.02, 0.20, d.y) * (1.0 - smoothstep(1800.0, 3400.0, t1));
    cloudAmt *= horizonFade;

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 topLin = SrgbToLinear(gSkyTop.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);
    float sunCos = saturate(dot(d, sunDir));
    float silver = pow(sunCos, 8.0) * 0.95;

    float3 cloudDark = lerp(horLin * 0.40, topLin * 0.55, 0.5);
    float3 cloudBright = sunLin * gSunDirIntensity.w * (0.68 + silver * 0.55) + horLin * 0.32;
    float lit = saturate(0.75 - d2 * 0.55 + d1 * 0.25);
    float3 cloudCol = lerp(cloudDark, cloudBright, lit) * gCloudStyle.rgb;
    return lerp(sky, cloudCol, cloudAmt * 0.88);
}
)HLSL";

// ============================================================================
// 1. Atmospheric Sky Dome (Rayleigh + Mie + HDR Sun Disc + Animated Clouds)
// ============================================================================
inline constexpr const char* kSkyBody = R"HLSL(
struct SkyVSOut
{
    float4 pos : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

SkyVSOut SkyVS(uint vid : SV_VertexID)
{
    SkyVSOut o;
    float2 pos = float2((vid == 2) ? 3.0 : -1.0, (vid == 1) ? -3.0 : 1.0);
    o.pos = float4(pos, 0.999999, 1.0);
    o.ndc = pos;
    return o;
}

float4 SkyPS(SkyVSOut i) : SV_TARGET
{
    float4 worldNear = mul(float4(i.ndc, 0.0, 1.0), gInvViewProj);
    float4 worldFar  = mul(float4(i.ndc, 1.0, 1.0), gInvViewProj);
    float3 dir = normalize(worldFar.xyz / worldFar.w - worldNear.xyz / worldNear.w);

    if (B3On()) return float4(B3SkySeen(dir), 1.0);
    float3 sky = ComputeSkyGradient(dir);
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float sunCos = dot(dir, sunDir);

    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 topLin = SrgbToLinear(gSkyTop.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);

    float isSunset = (gThermalParams.z > 0.5 && gThermalParams.z < 1.5) ? 1.0 : 0.0;
    float sunDisc = smoothstep(0.99935, 0.99975, sunCos);
    float sunCorona = pow(saturate(sunCos), 240.0) * lerp(2.2, 0.85, isSunset);
    sky += sunLin * (sunDisc * lerp(9.0, 4.5, isSunset) + sunCorona);

    // Subtle high-altitude wispy cirrus streaks above the raymarched 3D cumulus deck
    if (dir.y > 0.025)
    {
        float cloudT = 1.0 / (dir.y + 0.10);
        float2 cloudUV = dir.xz * cloudT * 0.55 + float2(gCamPosTime.w * 0.0035, gCamPosTime.w * 0.0015);
        float n1 = Fbm4(cloudUV * 1.6);
        float n2 = Fbm4(cloudUV * 3.4 - float2(gCamPosTime.w * 0.002, 0.0));
        float density = smoothstep(0.56, 0.86, n1 * 0.70 + n2 * 0.30);
        float horizonFade = smoothstep(0.025, 0.24, dir.y);
        density *= horizonFade * 0.22;

        float silverLining = pow(saturate(sunCos), 10.0) * 0.85;
        float3 cloudDark = lerp(topLin * 0.60, horLin * 0.78, 0.5);
        float3 cloudBright = sunLin * (1.15 + silverLining) + horLin * 0.35;
        float3 cloudCol = lerp(cloudDark, cloudBright, 0.72) * gCloudStyle.rgb;
        sky = lerp(sky, cloudCol, density);
    }

    if (gThermalParams.x > 0.5)
    {
        // Cold sky background in thermal IR so hot aircraft, soldiers & hilltop silhouettes pop!
        float skyBase = lerp(0.14, 0.06, saturate(dir.y * 1.4));
        float cloudCool = saturate(dot(sky, float3(0.2126, 0.7152, 0.0722)) * 0.08);
        float sunIr = sunDisc * 0.65 + pow(saturate(sunCos), 120.0) * 0.22;
        float tSky = saturate(skyBase + cloudCool * 0.05) + sunIr;
        return float4(tSky, tSky, tSky, 1.0);
    }

    return float4(sky, 1.0);
}
)HLSL";

// ============================================================================
// 2. Photorealistic Multi-Layer TC2 Terrain (Colormap + DetailTex + Triplanar
//    Rock Strata + Sand Ripples + Asphalt Grain + Micro-Normals + 3-CSM)
// ============================================================================
inline constexpr const char* kTerrainBody = R"HLSL(
Texture2D<float4>     gTerrainColorMap : register(t0);
Texture2D<float4>     gTerrainDetail   : register(t1);
Texture2DArray<float> gShadowMap       : register(t2);
SamplerState           gAnisoWrap  : register(s0);
SamplerState           gAnisoClamp : register(s1);
SamplerComparisonState gShadowSamp : register(s2);

struct TerrainVSIn
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct TerrainVSOut
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normal   : TEXCOORD1;
    float2 uv       : TEXCOORD2;
};

TerrainVSOut TerrainVS(TerrainVSIn v)
{
    TerrainVSOut o;
    o.worldPos = v.pos;
    o.normal = normalize(v.normal);
    o.uv = v.uv;
    o.pos = mul(float4(v.pos, 1.0), gViewProj);
    return o;
}

float4 TerrainShadowVS(TerrainVSIn v) : SV_POSITION
{
    return mul(float4(v.pos, 1.0), gShadowViewProj);
}

// Procedural surface micro-height for analytical normal perturbation
float SampleTerrainMicroHeight(float2 wp, float3 wpos, float3 N, float sandW, float grassW, float rockW, float roadW)
{
    // Wind-blown coastal sand ripples + fine coral grain
    float warp = ValueNoise2D(wp * 0.22) * 3.5;
    float sandRipple = sin(wp.x * 2.8 + wp.y * 1.45 + warp) * 0.5 + 0.5;
    float sandGrain  = ValueNoise2D(wp * 4.8) * 0.55 + ValueNoise2D(wp * 11.5) * 0.45;
    float hSand = sandRipple * 0.60 + sandGrain * 0.40;

    // Rich tropical turf / grass clumps + dark soil micro-crevices
    float gClump = ValueNoise2D(wp * 2.2) * 0.50 + ValueNoise2D(wp * 6.8) * 0.34 + ValueNoise2D(wp * 15.5) * 0.16;
    float hGrass = gClump;

    // Sprint 33: Crisp layered sedimentary triplanar rock strata & fracture crevices (zero vertical stretching!)
    float3 triW = pow(max(abs(N), 0.0), 4.0);
    triW /= max(triW.x + triW.y + triW.z, 1e-4);
    float bedWarpX = ValueNoise2D(float2(wpos.z * 0.16, wpos.y * 0.32)) * 2.4;
    float bedWarpZ = ValueNoise2D(float2(wpos.x * 0.16, wpos.y * 0.32)) * 2.4;
    float layerZY  = sin(wpos.y * 3.1 + bedWarpX) * 0.5 + 0.5;
    float layerXY  = sin(wpos.y * 3.1 + bedWarpZ) * 0.5 + 0.5;
    float crackZY  = 1.0 - abs(ValueNoise2D(wpos.zy * 1.45 + float2(4.1, 9.7)) * 2.0 - 1.0);
    float crackXY  = 1.0 - abs(ValueNoise2D(wpos.xy * 1.45 + float2(11.3, 2.9)) * 2.0 - 1.0);
    float strataZY = layerZY * 0.48 + ValueNoise2D(float2(wpos.z * 0.42, wpos.y * 2.10)) * 0.32 + crackZY * 0.20;
    float strataXY = layerXY * 0.48 + ValueNoise2D(float2(wpos.x * 0.42, wpos.y * 2.10)) * 0.32 + crackXY * 0.20;
    float strataXZ = ValueNoise2D(wpos.xz * 0.95) * 0.55 + ValueNoise2D(wpos.xz * 3.2) * 0.45;
    float hRock = strataZY * triW.x + strataXZ * triW.y + strataXY * triW.z;

    // Asphalt / concrete aggregate grain
    float hRoad = ValueNoise2D(wp * 5.5) * 0.55 + ValueNoise2D(wp * 15.0) * 0.45;

    float totalW = max(sandW + grassW + rockW + roadW, 1e-4);
    return (hSand * sandW + hGrass * grassW + hRock * rockW + hRoad * roadW) / totalW;
}

float4 TerrainPS(TerrainVSOut i) : SV_TARGET
{
    float3 N = normalize(i.normal);
    float3 baseSrgb = gTerrainColorMap.Sample(gAnisoClamp, i.uv).rgb;
    float3 albedo = SrgbToLinear(baseSrgb);

    float2 wp = i.worldPos.xz;
    float dist = length(i.worldPos - gCamPosTime.xyz);
    float nearFade = saturate(1.0 - (dist - 12.0) / 210.0);
    float midFade  = saturate(1.0 - (dist - 40.0) / 520.0);

    // Dual-scale real terrain detail texture (t1) to kill low-res colormap blur
    float4 detNear = gTerrainDetail.Sample(gAnisoWrap, wp * 0.32);
    float4 detMid  = gTerrainDetail.Sample(gAnisoWrap, wp * 0.068 + float2(0.37, 0.61));
    float detLumaNear = dot(detNear.rgb, float3(0.30, 0.59, 0.11));
    float detLumaMid  = dot(detMid.rgb,  float3(0.30, 0.59, 0.11));
    float detFactor   = lerp(detLumaMid, detLumaNear, 0.60);

    // Biome & material classification from slope, elevation & colormap hue
    float slope = 1.0 - saturate(N.y);
    float heightAboveWater = i.worldPos.y - gCamFwdWater.w;

    float maxC = max(baseSrgb.r, max(baseSrgb.g, baseSrgb.b));
    float minC = min(baseSrgb.r, min(baseSrgb.g, baseSrgb.b));
    float sat  = (maxC - minC) / max(maxC, 0.05);

    // Sprint 33: Crisp triplanar rock strata on steep hills, cliffs & crater walls (geomN.y < 0.78 -> slope > 0.22)
    float rockW  = smoothstep(0.14, 0.34, slope);
    float roadW  = saturate((1.0 - smoothstep(0.06, 0.22, sat)) * (1.0 - rockW) * smoothstep(1.2, 3.0, heightAboveWater));
    float grassW = saturate(smoothstep(-0.02, 0.09, baseSrgb.g - baseSrgb.r * 0.92) * (1.0 - rockW) * (1.0 - roadW * 0.8) * smoothstep(1.0, 3.6, heightAboveWater));
    float sandW  = saturate(1.0 - max(rockW, max(roadW, grassW)));

    // Crisp multi-frequency material albedo modulation (breaks up smooth plastic look!)
    float closeFade = 1.0 - smoothstep(4.0, 44.0, dist);
    float macroVar = Fbm4(wp * 0.045) - 0.5;
    float fineGrain = ValueNoise2D(wp * 3.6) - 0.5;
    float microGrit = (ValueNoise2D(wp * 11.5) * 0.55 + ValueNoise2D(wp * 27.0) * 0.45) - 0.5;
    float microSpark = ValueNoise2D(wp * 13.5);

    // Sand: warm coral granules + crisp wind-blown ripple crest highlight
    float warp = ValueNoise2D(wp * 0.22) * 3.5;
    float ripple = sin(wp.x * 2.8 + wp.y * 1.45 + warp) * 0.5 + 0.5;
    float3 sandMod = albedo * (0.84 + ripple * 0.22 + fineGrain * 0.28 + microGrit * 0.22 * closeFade) * lerp(0.74, 1.26, detFactor);
    sandMod += float3(0.032, 0.029, 0.021) * smoothstep(0.84, 0.98, microSpark) * nearFade;

    // Rich tropical turf & soil micro-relief: lush emerald-olive patches + dark soil crevices between clumps
    float soilCrevice = smoothstep(0.28, 0.62, ValueNoise2D(wp * 2.6 + float2(5.1, 8.7)));
    float3 soilDark  = albedo * float3(0.48, 0.44, 0.34);
    float3 turfDark  = albedo * float3(0.60, 0.78, 0.48);
    float3 turfLight = albedo * float3(1.16, 1.26, 0.86);
    float3 grassMod  = lerp(turfDark, turfLight, saturate(detFactor * 0.78 + macroVar * 0.72 + 0.34));
    grassMod = lerp(soilDark, grassMod, lerp(0.62, 1.0, soilCrevice));
    grassMod *= (1.0 + fineGrain * 0.32 * nearFade + microGrit * 0.20 * closeFade);

    // Sprint 33: Layered sedimentary triplanar cliff rock striations & dark fracture crevices
    float3 rockTriW = pow(max(abs(N), 0.0), 4.0);
    rockTriW /= max(rockTriW.x + rockTriW.y + rockTriW.z, 1e-4);
    float strataWarp = ValueNoise2D(wp * 0.16) * 2.8 + ValueNoise2D(wp * 0.52) * 0.65;
    float strataBand1 = sin(i.worldPos.y * 2.9 + strataWarp) * 0.5 + 0.5;
    float strataBand2 = sin(i.worldPos.y * 7.4 + strataWarp * 1.65) * 0.5 + 0.5;
    float strataVal = saturate(strataBand1 * 0.68 + strataBand2 * 0.32);
    float creviceZY = pow(saturate(1.0 - abs(ValueNoise2D(i.worldPos.zy * 1.35 + float2(3.7, 8.1)) * 2.0 - 1.0)), 3.2);
    float creviceXY = pow(saturate(1.0 - abs(ValueNoise2D(i.worldPos.xy * 1.35 + float2(9.2, 4.4)) * 2.0 - 1.0)), 3.2);
    float creviceXZ = pow(saturate(1.0 - abs(ValueNoise2D(i.worldPos.xz * 1.10) * 2.0 - 1.0)), 3.2);
    float rockCrevice = saturate(creviceZY * rockTriW.x + creviceXZ * rockTriW.y + creviceXY * rockTriW.z);
    float3 rockWarm = lerp(albedo * 0.78, float3(0.24, 0.20, 0.16), 0.45);
    float3 rockCool = lerp(albedo * 0.56, float3(0.13, 0.14, 0.15), 0.55);
    float3 rockBase = lerp(rockCool, rockWarm, strataVal);
    float3 rockMod  = rockBase * (0.64 + strataVal * 0.48) * lerp(0.70, 1.34, detFactor);
    rockMod *= lerp(1.0, 0.52, rockCrevice * 0.78);

    // Asphalt / Concrete streets & runways (Karkand + Wake Airfield)
    float3 roadMod = albedo * lerp(0.74, 1.26, detLumaNear) * (1.0 + fineGrain * 0.28 + macroVar * 0.18 + microGrit * 0.28 * closeFade);

    float wSum = max(sandW + grassW + rockW + roadW, 1e-4);
    float3 detailedAlbedo = (sandMod * sandW + grassMod * grassW + rockMod * rockW + roadMod * roadW) / wSum;
    albedo = lerp(albedo * (1.0 + (detLumaMid - 0.5) * 0.32 * midFade), detailedAlbedo, saturate(midFade * 0.90 + nearFade * 0.10));

    // Analytical micro-normal perturbation (crisp tactile relief right at player boots!)
    float eps = 0.085;
    float h0 = SampleTerrainMicroHeight(wp, i.worldPos, N, sandW, grassW, rockW, roadW);
    float hx = SampleTerrainMicroHeight(wp + float2(eps, 0.0), i.worldPos + float3(eps, 0.0, 0.0), N, sandW, grassW, rockW, roadW);
    float hz = SampleTerrainMicroHeight(wp + float2(0.0, eps), i.worldPos + float3(0.0, 0.0, eps), N, sandW, grassW, rockW, roadW);

    float bumpAmp = lerp(1.18, 2.35, rockW) * nearFade + 0.55 * closeFade + lerp(0.26, 0.48, rockW) * midFade;
    float3 detailGrad = float3((h0 - hx) * 1.75 + (detNear.r - 0.5) * 0.42, 0.0, (h0 - hz) * 1.75 + (detNear.g - 0.5) * 0.42);
    float3 dN = normalize(N + detailGrad * bumpAmp);

    // Sprint 33: Glistening Wet Shoreline Swash Zone (heightAboveWater in [-0.2 .. +1.15m])
    //   Receding wave-wash edge darkens sand naturally (~0.58x rich wet saturation) and drops
    //   roughness to 0.12-0.18 so beaches glisten with mirror-like sun & sky specular reflections!
    float washFbm = ValueNoise2D(wp * 0.22 + float2(3.1, 7.4)) * 0.65 + ValueNoise2D(wp * 0.68) * 0.35;
    float waveWash = sin(gCamPosTime.w * 1.4 + washFbm * 4.2 + wp.x * 0.06 + wp.y * 0.05) * 0.24;
    float swashTop = 1.15 + waveWash + (washFbm - 0.5) * 0.30;
    float wetBand = 1.0 - smoothstep(0.04, swashTop, heightAboveWater);
    float wetMask = saturate(wetBand * smoothstep(-0.35, -0.05, heightAboveWater));
    float submergedMask = 1.0 - smoothstep(-0.20, 0.04, heightAboveWater);
    float totalWet = saturate(max(wetMask, submergedMask));

    float3 wetSandCol = pow(max(albedo, 0.0), 1.14) * 0.54;
    albedo = lerp(albedo, wetSandCol, totalWet);
    // Thin glistening water film smooths dry coral sand grain for sharp specular sheen
    dN = normalize(lerp(dN, N, wetMask * 0.62));

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);
    float3 H = normalize(sunDir + V);

    float ndotl = saturate(dot(dN, sunDir));
    float ndotv = saturate(dot(dN, V));
    float ndoth = saturate(dot(dN, H));
    float shadow = SampleShadowCSM(i.worldPos, N, gShadowMap, gShadowSamp);
    shadow *= EvaluateCloudShadow(i.worldPos, sunDir, gCamPosTime.w);

    // Physically based GGX specular: crisp wet swash roughness 0.12..0.18 vs dry sand/grass/rock!
    float wetRough = lerp(0.18, 0.12, smoothstep(0.35, 0.95, wetMask));
    float dryRough = lerp(lerp(0.88, 0.58, roadW), 0.78, rockW);
    float terrainRough = lerp(dryRough, wetRough, wetMask);

    float D_t = D_GGX(ndoth, terrainRough);
    float G_t = G_SmithGGX(max(ndotv, 0.001), max(ndotl, 0.001), terrainRough);
    float3 F0_t = lerp(float3(0.030, 0.030, 0.030), float3(0.055, 0.055, 0.055), wetMask);
    float3 F_t = F_Schlick(saturate(dot(H, V)), F0_t);
    float3 ggxSpec = min((D_t * G_t * F_t) / max(4.0 * max(ndotv, 0.001) * max(ndotl, 0.001), 0.001), float3(5.0, 5.0, 5.0));
    float3 specCol = ggxSpec * ndotl * shadow * lerp(0.30, 1.45, wetMask);

    // Physical Fresnel sky & volumetric cloud mirror reflection on darkened glistening wet beach sand!
    float fresnel = F_Schlick(ndotv, float3(0.04, 0.04, 0.04)).r;
    float3 wetRefl = EvaluateSkyCloudReflection(i.worldPos, reflect(-V, dN), gCamPosTime.w)
                   * (wetMask * (0.05 + 0.88 * fresnel) * (1.0 - submergedMask * 0.92) + roadW * 0.035 * fresnel);

    // Sprint 33: Matching gentle sunlit underwater caustics on shallow submerged sand (zero distant aliasing!)
    float3 subCaustics = float3(0.0, 0.0, 0.0);
    if (gThermalParams.x < 0.5 && heightAboveWater < 0.0 && heightAboveWater > -7.5 && dist < 130.0)
    {
        float subDepth = -heightAboveWater;
        float2 causticXZ = wp - sunDir.xz * (subDepth / max(sunDir.y, 0.25)) * 0.55;
        float cVal = EvaluateUnderwaterCaustics(causticXZ, gCamPosTime.w);
        float cEnv = smoothstep(0.05, 0.32, subDepth) * (1.0 - smoothstep(4.2, 7.5, subDepth))
                   * (1.0 - smoothstep(42.0, 125.0, dist)) * smoothstep(0.06, 0.30, ndotv);
        float3 cTint = lerp(float3(0.36, 0.96, 0.92), float3(1.06, 1.02, 0.78), saturate(cVal * 0.75));
        subCaustics = sunLin * gSunDirIntensity.w * cTint * (cVal * cEnv * shadow * saturate(sunDir.y * 2.5) * 0.34);
    }

    float3 direct = sunLin * gSunDirIntensity.w * (albedo * ndotl * shadow + specCol) + subCaustics;
    float3 ambient = albedo * ComputeHemisphereAmbient(dN);
    float3 dynLights = EvaluateDynamicPointLights(i.worldPos, dN, V, albedo, terrainRough, 0.04);

    if (B3On()) return float4(B3Fog(B3Lit(i.worldPos, dN, V, albedo, 0.0, max(terrainRough, 0.6), 1.0, shadow, B3Ground(i.worldPos, dN), 0u), i.worldPos), 1.0);
    float3 finalCol = direct + ambient + wetRefl + dynLights;
    if (gThermalParams.x > 0.5)
    {
        // Cool, readable low-contrast thermal terrain (0.14..0.36) so hot soldiers/vehicles blaze above it!
        float albLuma = dot(albedo, float3(0.299, 0.587, 0.114));
        float solarWarm = ndotl * shadow * 0.09 + roadW * 0.06 - totalWet * 0.05;
        float tTerr = clamp(0.14 + albLuma * 0.16 + solarWarm + (h0 - 0.5) * 0.04, 0.11, 0.38);
        tTerr += saturate(dot(dynLights, float3(0.30, 0.59, 0.11))) * 0.45;
        float irFog = saturate((dist - 180.0) / 1600.0) * 0.35;
        tTerr = lerp(tTerr, 0.17, irFog);
        return float4(tTerr, tTerr, tTerr, 1.0);
    }
    finalCol = ApplyAtmosphericFog(finalCol, i.worldPos);
    return float4(finalCol, 1.0);
}
)HLSL";

// ============================================================================
// 3. Animated Ocean Water (Multi-Octave Waves + 14-Step SSR + Cloud Shadows + Foam + 3-CSM)
// ============================================================================
inline constexpr const char* kWaterBody = R"HLSL(
Texture2D<float>      gHeightMap      : register(t0);
Texture2D<float4>     gOpaqueColorTex : register(t1);
Texture2DArray<float> gShadowMap      : register(t2);
Texture2D<float>      gOpaqueDepthTex : register(t3);
SamplerState           gLinearClamp : register(s1);
SamplerComparisonState gShadowSamp  : register(s2);
SamplerState           gPointClamp  : register(s3);

struct WaterVSIn
{
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
};

struct WaterVSOut
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float2 terrainUV: TEXCOORD1;
};

float SampleWaveHeight(float2 p, float t)
{
    float w1 = sin(dot(p, float2(0.11, 0.07)) + t * 0.92) * 0.18;
    float w2 = sin(dot(p, float2(-0.08, 0.14)) + t * 0.74) * 0.14;
    float w3 = sin(dot(p, float2(0.23, -0.19)) + t * 1.32) * 0.06;
    return w1 + w2 + w3;
}

WaterVSOut WaterVS(WaterVSIn v)
{
    WaterVSOut o;
    float t = gCamPosTime.w;
    float3 wp = v.pos;
    float dist = length(wp.xz - gCamPosTime.xz);
    float waveFade = saturate(1.0 - dist / 1400.0);
    // Sprint 23: Calm coarse vertex wave displacement right beside a swimming waterline camera so
    // wave crests never slice across the camera near plane (WaterPS keeps full sparkling capillary waves!).
    float nearCamFade = smoothstep(4.0, 28.0, dist);
    float lowCamMask = 1.0 - smoothstep(0.8, 3.2, abs(gCamPosTime.y - gCamFwdWater.w));
    float waveAmp = lerp(1.0, lerp(0.12, 1.0, nearCamFade), lowCamMask);
    wp.y = gCamFwdWater.w + SampleWaveHeight(wp.xz, t) * waveFade * waveAmp;
    o.worldPos = wp;
    o.terrainUV = v.uv;
    o.pos = mul(float4(wp, 1.0), gViewProj);
    return o;
}

float4 WaterPS(WaterVSOut i) : SV_TARGET
{
    float t = gCamPosTime.w;
    float2 wp = i.worldPos.xz;
    float3 toCam = gCamPosTime.xyz - i.worldPos;
    float dist = length(toCam);
    float3 V = toCam / max(dist, 1e-4);

    float seabedH = -30.0;
    if (i.terrainUV.x >= 0.0 && i.terrainUV.x <= 1.0 && i.terrainUV.y >= 0.0 && i.terrainUV.y <= 1.0)
    {
        seabedH = gHeightMap.SampleLevel(gLinearClamp, i.terrainUV, 0);
    }
    // True physical water depth (rises & falls naturally with shoreline swells!)
    float waterDepth = max(0.0, i.worldPos.y - seabedH);

    float detailFade = saturate(1.0 - dist / 1100.0);
    float microFade  = 1.0 - smoothstep(25.0, 95.0, dist);
    float ultraFade  = 1.0 - smoothstep(14.0, 58.0, dist);
    float isStormW   = (gThermalParams.z > 1.5 && gThermalParams.z < 2.5) ? 1.0 : 0.0;

    // Layer 1: Analytical directional sin/cos swell waves scrolling with time
    float ph1 = dot(wp, float2(0.13, 0.08)) + t * 0.96;
    float ph2 = dot(wp, float2(-0.09, 0.16)) + t * 0.76;
    float ph3 = dot(wp, float2(0.27, -0.21)) + t * 1.38;
    float ph4 = dot(wp, float2(-0.34, -0.18)) + t * 1.58;
    float2 swellGrad = float2(
        cos(ph1) * 0.13 * 0.24 + cos(ph2) * (-0.09) * 0.18 + cos(ph3) * 0.27 * 0.09 + cos(ph4) * (-0.34) * 0.06,
        cos(ph1) * 0.08 * 0.24 + cos(ph2) * 0.16 * 0.18 + cos(ph3) * (-0.21) * 0.09 + cos(ph4) * (-0.18) * 0.06
    );

    // Layer 2: Multi-octave scrolling hash FBM capillary wave normals (dual-layer cross-drift)
    float2 p1 = wp * 0.15 + float2( t * 0.22,  t * 0.14);
    float2 p2 = wp * 0.33 + float2(-t * 0.27,  t * 0.20);
    float2 p3 = wp * 0.78 + float2( t * 0.42, -t * 0.33);
    float2 p4 = wp * 1.75 + float2(-t * 0.56, -t * 0.48);

    float eps = 0.22;
    float midOctFade = 1.0 - smoothstep(55.0, 190.0, dist);
    float w3 = 0.16 * midOctFade;
    float w4 = 0.10 * microFade;
    float h0 = ValueNoise2D(p1) * 0.46 + ValueNoise2D(p2) * 0.28 + ValueNoise2D(p3) * w3 + ValueNoise2D(p4) * w4;
    float hx = ValueNoise2D(p1 + float2(eps * 0.15, 0)) * 0.46 + ValueNoise2D(p2 + float2(eps * 0.33, 0)) * 0.28
             + ValueNoise2D(p3 + float2(eps * 0.78, 0)) * w3 + ValueNoise2D(p4 + float2(eps * 1.75, 0)) * w4;
    float hz = ValueNoise2D(p1 + float2(0, eps * 0.15)) * 0.46 + ValueNoise2D(p2 + float2(0, eps * 0.33)) * 0.28
             + ValueNoise2D(p3 + float2(0, eps * 0.78)) * w3 + ValueNoise2D(p4 + float2(0, eps * 1.75)) * w4;

    // Layer 3: Crisp close-range multi-octave capillary sparkle ripples (zero distant shimmer!)
    float2 capA = wp * 3.4 + float2( t * 1.35, -t * 0.95);
    float2 capB = wp * 4.8 + float2(-t * 1.15,  t * 1.40);
    float2 capC = wp * 8.4 + float2( t * 1.85,  t * 1.30);
    float c0 = ValueNoise2D(capA) * 0.48 + ValueNoise2D(capB) * 0.34 + ValueNoise2D(capC) * 0.18;
    float cx = ValueNoise2D(capA + float2(0.08, 0)) * 0.48 + ValueNoise2D(capB + float2(0.08, 0)) * 0.34
             + ValueNoise2D(capC + float2(0.06, 0)) * 0.18;
    float cz = ValueNoise2D(capA + float2(0, 0.08)) * 0.48 + ValueNoise2D(capB + float2(0, 0.08)) * 0.34
             + ValueNoise2D(capC + float2(0, 0.06)) * 0.18;

    float stormChop = lerp(1.0, 1.35, isStormW);
    float bumpStrength = lerp(0.20, 0.94, detailFade) * stormChop;
    float2 fbmGrad = float2(h0 - hx, h0 - hz) * (bumpStrength * 8.5);
    float2 capGrad = float2(c0 - cx, c0 - cz) * ((2.65 * microFade + 1.15 * ultraFade) * stormChop);
    float2 totalGrad = swellGrad * (1.25 * detailFade + 0.35) * stormChop + fbmGrad + capGrad;
    float3 N = normalize(float3(totalGrad.x, 1.0, totalGrad.y));

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);

    float shadow = SampleShadowCSM(i.worldPos, float3(0, 1, 0), gShadowMap, gShadowSamp);
    shadow *= EvaluateCloudShadow(i.worldPos, sunDir, t);

    // Sprint 33: Physical Beer-Lambert Depth Absorption + Refracted Sandy Seabed + Underwater Caustics!
    float hordeWater = saturate((75.0 - gFogColorStart.w) / 30.0);
    float3 beerTrans = exp(-waterDepth * float3(0.42, 0.14, 0.08));
    // Rich tropical emerald-turquoise shallows -> deep Pacific sapphire-navy open ocean!
    float3 shallowCol = lerp(float3(0.014, 0.36, 0.42), float3(0.035, 0.085, 0.105), hordeWater);
    float3 deepCol    = lerp(float3(0.005, 0.032, 0.102), float3(0.008, 0.016, 0.028), hordeWater);
    float depthBlend  = saturate(1.0 - exp(-waterDepth * 0.26));
    float3 waterBody  = lerp(shallowCol, deepCol, depthBlend);

    // Turquoise-emerald wave-crest subsurface sun scatter
    float sss = pow(saturate(dot(V, -sunDir + N * 0.45)), 4.0) * (1.0 - depthBlend * 0.42);
    waterBody += float3(0.025, 0.30, 0.30) * sunLin * sss * gSunDirIntensity.w * (0.45 + 0.55 * shadow);

    // Physically modulate volumetric water body by active sun + sky hemisphere ambient
    float3 waterLight = sunLin * gSunDirIntensity.w * (0.34 * shadow + 0.05) + ComputeHemisphereAmbient(float3(0, 1, 0)) * 1.15;
    float3 volumeCol  = waterBody * waterLight;

    float ndotv = saturate(dot(N, V));
    float fresnel = 0.02 + 0.98 * pow(max(1.0 - ndotv, 0.0), 5.0);

    // Crystal-clear shallow lagoon seabed refraction & dancing underwater caustics!
    float3 underwaterCol = volumeCol;
    if (gThermalParams.x < 0.5 && waterDepth < 9.5 && dist < 380.0)
    {
        float2 screenUV = i.pos.xy * gScreenSize.zw;
        float refrAmp = saturate(waterDepth * 0.48) * 0.016 / max(dist * 0.055 + 0.75, 0.75);
        float2 refrUV = clamp(screenUV + N.xz * refrAmp, float2(0.002, 0.002), float2(0.998, 0.998));

        // Strictly reject refraction samples that hit foreground above-water geometry (boat hulls, palms, piers!)
        float refrDepth = gOpaqueDepthTex.SampleLevel(gPointClamp, refrUV, 0);
        if (refrDepth <= i.pos.z + 1e-5)
        {
            refrUV = screenUV;
            refrDepth = gOpaqueDepthTex.SampleLevel(gPointClamp, refrUV, 0);
        }

        if (refrDepth > i.pos.z + 1e-6 && refrDepth < 0.99985)
        {
            // Slightly compress seabed exposure under water surface so turquoise Beer-Lambert absorption & caustics stay rich and jewel-like!
            float3 seabedCol = gOpaqueColorTex.SampleLevel(gLinearClamp, refrUV, 0).rgb * lerp(0.92, 0.68, saturate(waterDepth * 0.65));

            // Dual-layer animated turquoise-gold sun caustics refracted onto the shallow sandy seabed (anti-aliased at range!)
            if (waterDepth > 0.08 && waterDepth < 7.5 && dist < 130.0)
            {
                float2 causticXZ = wp - sunDir.xz * (waterDepth / max(sunDir.y, 0.25)) * 0.55 + N.xz * (waterDepth * 0.14);
                float cVal = EvaluateUnderwaterCaustics(causticXZ, t);
                float cDepthEnv = smoothstep(0.08, 0.36, waterDepth) * (1.0 - smoothstep(4.2, 7.5, waterDepth));
                float cDistEnv  = (1.0 - smoothstep(42.0, 125.0, dist)) * smoothstep(0.08, 0.34, ndotv);
                float cSunEnv   = shadow * saturate(sunDir.y * 2.6) * gSunDirIntensity.w * (1.0 - hordeWater * 0.85);
                float3 cTint    = lerp(float3(0.28, 0.96, 0.94), float3(1.04, 1.02, 0.78), saturate(cVal * 0.75));
                seabedCol += sunLin * cTint * (cVal * cDepthEnv * cDistEnv * cSunEnv * 0.64);
            }

            // Apply true Beer-Lambert exponential absorption (glowing tropical emerald-turquoise shallows -> deep Pacific sapphire!)
            float3 transmitted = seabedCol * beerTrans + shallowCol * waterLight * (1.0 - beerTrans.r) * 0.55;
            float seabedVis = exp(-waterDepth * 0.28) * (1.0 - smoothstep(220.0, 380.0, dist));
            underwaterCol = lerp(volumeCol, transmitted, saturate(seabedVis));
        }
    }

    float3 reflDir = reflect(-V, N);
)HLSL" R"HLSL(    float3 ssrN = normalize(lerp(float3(0.0, 1.0, 0.0), N, 0.52));
    float3 ssrRefl = reflect(-V, ssrN);
    float3 ssrRayDir = normalize(float3(ssrRefl.x, max(ssrRefl.y, 0.015), ssrRefl.z));
    float3 skyReflDir = normalize(float3(reflDir.x, abs(reflDir.y) * 0.85 + 0.05, reflDir.z));
    float3 skyCloudRefl = EvaluateSkyCloudReflection(i.worldPos, skyReflDir, t);

    // Sprint 15: Crisp 14-Step Screen-Space Reflections (SSR) along reflect(-V, N)
    // Reflects Wake cliffs, palms, Patrol Boats, Karkand smokestacks/docks, aircraft carrier & low-flying jets!
    float3 finalRefl = skyCloudRefl;
    if (gThermalParams.x < 0.5 && dist < 1150.0)
    {
        float distScale = clamp(dist * 0.026, 0.65, 9.5);
        float jitter = Hash12(i.pos.xy + float2(gCloudStyle.w * 11.3, t * 7.1));
        float3 prevWorld = i.worldPos;
        float ssrConf = 0.0;
        float3 ssrCol = skyCloudRefl;

        [loop]
        for (int s = 0; s < 14; ++s)
        {
            float sf = float(s);
            float rayT = distScale * (sf + 0.35 + jitter * 0.65) * (1.0 + sf * 0.28);
            float3 sampleWorld = i.worldPos + ssrRayDir * rayT;
            float4 clip = mul(float4(sampleWorld, 1.0), gViewProj);
            if (clip.w <= 0.15) break;

            float3 ndc = clip.xyz / clip.w;
            float2 suv = float2(ndc.x * 0.5 + 0.5, -ndc.y * 0.5 + 0.5);
            if (suv.x < 0.002 || suv.x > 0.998 || suv.y < 0.002 || suv.y > 0.998) break;

            float sceneDepth = gOpaqueDepthTex.SampleLevel(gPointClamp, suv, 0);
            if (sceneDepth < 0.99985)
            {
                float3 hitWorld = ReconstructWorldPosFromDepth(suv, sceneDepth);
                float rayCamDist = length(sampleWorld - gCamPosTime.xyz);
                float sceneCamDist = length(hitWorld - gCamPosTime.xyz);
                float stepDelta = distScale * (1.0 + sf * 0.56);
                float maxThickness = max(4.0, stepDelta * 2.4);
                float depthDiff = rayCamDist - sceneCamDist;

                if (depthDiff > 0.0 && depthDiff < maxThickness && hitWorld.y >= gCamFwdWater.w - 0.35)
                {
                    // 1-step midpoint refinement for razor-sharp shoreline, boat hull, cliff & jet silhouettes
                    float3 midWorld = lerp(prevWorld, sampleWorld, 0.5);
                    float4 midClip = mul(float4(midWorld, 1.0), gViewProj);
                    float2 refineUV = suv;
                    if (midClip.w > 0.15)
                    {
                        float2 midUV = float2((midClip.x / midClip.w) * 0.5 + 0.5, -(midClip.y / midClip.w) * 0.5 + 0.5);
                        if (midUV.x >= 0.002 && midUV.x <= 0.998 && midUV.y >= 0.002 && midUV.y <= 0.998)
                        {
                            float midDepth = gOpaqueDepthTex.SampleLevel(gPointClamp, midUV, 0);
                            if (midDepth < 0.99985)
                            {
                                float3 midHit = ReconstructWorldPosFromDepth(midUV, midDepth);
                                if (length(midWorld - gCamPosTime.xyz) >= length(midHit - gCamPosTime.xyz) && midHit.y >= gCamFwdWater.w - 0.35)
                                {
                                    refineUV = midUV;
                                }
                            }
                        }
                    }

                    ssrCol = gOpaqueColorTex.SampleLevel(gLinearClamp, refineUV, 0).rgb;
                    float2 edgeDist = min(refineUV, 1.0 - refineUV);
                    float edgeFade = smoothstep(0.0, 0.12, min(edgeDist.x, edgeDist.y));
                    float facingFade = saturate(1.0 - max(0.0, dot(ssrRayDir, V) - 0.52) * 2.4);
                    float thickFade = saturate(1.0 - depthDiff / maxThickness);
                    float distFadeSsr = 1.0 - smoothstep(700.0, 1150.0, dist);
                    ssrConf = edgeFade * facingFade * thickFade * distFadeSsr;
                    break;
                }
            }
            prevWorld = sampleWorld;
        }
        finalRefl = lerp(skyCloudRefl, ssrCol, saturate(ssrConf));
    }

    // Crisp sun sparkle glitter path across multi-octave capillary ripples
    float3 H = normalize(sunDir + V);
    float ndoth = saturate(dot(N, H));
    float glitterMask = smoothstep(0.42, 0.92, c0);
    float specSparkle = pow(ndoth, 640.0) * (6.4 + 3.6 * glitterMask);
    float specMid     = pow(ndoth, 112.0) * 0.72;
    float specBroad   = pow(ndoth, 28.0) * 0.24;
    float3 sunGlint   = sunLin * gSunDirIntensity.w * (specSparkle + specMid + specBroad) * shadow;

    // Sprint 9: Dynamic point lights (explosions, flares, afterburners reflecting off waves!)
    float3 dynWater = EvaluateDynamicPointLights(i.worldPos, N, V, waterBody * 0.55 + float3(0.06, 0.08, 0.10), 0.10, 0.18);

    // Grazing Fresnel blends refracted turquoise seabed+caustics into crisp SSR + sky/cloud reflection!
    float3 col = lerp(underwaterCol, finalRefl, saturate(fresnel * 0.94)) + sunGlint + dynWater;

    // Sprint 33: Multi-band animated lacy white shoreline surf foam & lapping waves (waterDepth < 1.35m)
    //   Soft organic lacy sea-foam filaments (NEVER a hard flat white stripe!) + open-ocean whitecap crests!
    float fbmShore = Fbm4(wp * 0.34 + float2(t * 0.22, -t * 0.18));
    float foamLace1 = ValueNoise2D(wp * 1.85 + float2(-t * 0.44, t * 0.34));
    float foamLace2 = ValueNoise2D(wp * 4.80 + float2( t * 0.62, t * 0.48));
    float laceWeb   = smoothstep(0.30, 0.78, fbmShore * 0.40 + foamLace1 * 0.35 + foamLace2 * 0.32);

    float surfPhase1 = waterDepth * 9.5 - t * 2.6 + fbmShore * 4.0;
    float surfPhase2 = waterDepth * 14.5 - t * 3.4 + foamLace1 * 3.2;
    float surfCrest1 = smoothstep(0.46, 0.94, sin(surfPhase1) * 0.5 + 0.5);
    float surfCrest2 = smoothstep(0.56, 0.96, sin(surfPhase2) * 0.5 + 0.5);
    float shoreEnv   = smoothstep(0.02, 0.10, waterDepth) * (1.0 - smoothstep(0.45, 1.35, waterDepth));
    float swashLip   = smoothstep(0.01, 0.06, waterDepth) * (1.0 - smoothstep(0.05, 0.28 + fbmShore * 0.16, waterDepth));
    float surfWaves  = saturate(surfCrest1 * 0.85 + surfCrest2 * 0.42) * shoreEnv;
    float shoreFoam  = saturate((surfWaves + swashLip * 0.88) * laceWeb * lerp(0.75, 1.35, foamLace2));

    float crestThresh = lerp(0.72, 0.60, isStormW);
    float crestFoam = smoothstep(crestThresh, crestThresh + 0.17, h0) * laceWeb * (0.26 + 0.24 * isStormW) * detailFade;
    float foam = saturate(shoreFoam * 0.96 + crestFoam);
    float3 foamCol = (sunLin * gSunDirIntensity.w * (0.64 * shadow) + ComputeHemisphereAmbient(float3(0, 1, 0)) * 0.98 + dynWater * 0.55)
                   * float3(0.96, 0.98, 1.0);
    col = lerp(col, foamCol, foam);

    col = ApplyAtmosphericFog(col, i.worldPos);

    float alpha = saturate(smoothstep(0.0, 0.22, waterDepth) + foam * 0.82);
    if (gThermalParams.x > 0.5)
    {
        // Cold ocean water body (0.08..0.18) with crisp shoreline foam contrast
        float tWater = lerp(0.09, 0.16, saturate(fresnel * 0.45 + foam * 0.65 + (1.0 - depthBlend) * 0.25));
        tWater += saturate(dot(dynWater, float3(0.30, 0.59, 0.11))) * 0.35;
        return float4(tWater, tWater, tWater, alpha);
    }
    return float4(col, alpha);
}
)HLSL";

// ============================================================================
// 4. GPU-Instanced Static Meshes, Vehicles (StealthHeli/INTERCEPTOR), 1P Weapons +
//    Tangent-Space Normal Mapping (*_b.dds) + Translucent StealthHeli Rotor Disc!
//    gMatParams.w flags:
//      0 = standard opaque/alpha-test normal-mapped PBR (buildings/props/cockpit)
//      1 = HDR emissive (muzzle flash / grenade glint)
//      2 = StealthHeli / Helicopter translucent spinning rotor blur disc
//      3 = Translucent alpha-blended glass / canopy
//      4 = Dynamic active vehicle opaque PBR (warm-hot ~1.65x FLIR hull/engine thermal glow!)
//      5 = Burning wreck / afterburner vehicle opaque PBR (scorching ~2.35x FLIR thermal glow!)
//      6 = 1P Cockpit translucent canopy glass (crystal-clear view out to live 3D turncoat!)
//      7 = Sprint 23: PBR Gunmetal 1P/3P Weapons (per-texel gloss from tex.a + anodized steel/polymer + crevice AO!)
//      8 = Sprint 23: See-Through AR-Coated Optical Scope Glass (Fresnel 0.14..0.34 alpha + emerald/cyan AR tint + glint + reticle!)
//      9 = Sprint 29: Tapered Fiery Amber-Orange 1P Muzzle Flash Burst
//     10 = Sprint 31: GPU-Instanced 3D Rigid Tumbling Rubble & Flaming Shrapnel (rough concrete/brick/metal + hot orange embers!)
// ============================================================================
inline constexpr const char* kStaticBody = R"HLSL(
Texture2D<float4>     gDiffuseTex : register(t0);
Texture2D<float4>     gNormalTex  : register(t1);
Texture2DArray<float> gShadowMap  : register(t2);
Texture2D<float4>     gDetailTex  : register(t3);
Texture2D<float4>     gSpecTex    : register(t4);
struct BoneMatStatic { float4 r0; float4 r1; float4 r2; float4 r3; };
StructuredBuffer<BoneMatStatic> gBonePalette : register(t5);
SamplerState           gAnisoWrap  : register(s0);
SamplerComparisonState gShadowSamp : register(s2);
SamplerState           gLinearWrap : register(s3);

struct StaticVSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 tangent : TANGENT;

    float4 m0      : INSTANCE_M0;
    float4 m1      : INSTANCE_M1;
    float4 m2      : INSTANCE_M2;
    float4 m3      : INSTANCE_M3;
    float4 tint    : INSTANCE_TINT; // rgb = tint, w = metallic override (if >=0)

    uint4  boneIndices : BONEINDICES;
    float4 boneWeights : BONEWEIGHTS;
};

void ApplyGpuSkinning4BoneStatic(
    uint palOfs,
    uint boneCnt,
    uint4 boneIdx,
    float4 boneW,
    inout float3 pos,
    inout float3 nrm,
    inout float3 tanXyz)
{
    if (boneCnt == 0u || palOfs == 0xFFFFFFFFu) return;
    float wSum = boneW.x + boneW.y + boneW.z + boneW.w;
    if (wSum <= 1e-5) return;
    float4 w = boneW / wSum;

    BoneMatStatic b0 = gBonePalette[palOfs + min(boneIdx.x, boneCnt - 1u)];
    BoneMatStatic b1 = gBonePalette[palOfs + min(boneIdx.y, boneCnt - 1u)];
    BoneMatStatic b2 = gBonePalette[palOfs + min(boneIdx.z, boneCnt - 1u)];
    BoneMatStatic b3 = gBonePalette[palOfs + min(boneIdx.w, boneCnt - 1u)];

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
    float snLen2 = dot(sn, sn);
    nrm = (snLen2 > 1e-8) ? (sn * rsqrt(snLen2)) : nrm;

    float3 st = float3(
        tanXyz.x * r0.x + tanXyz.y * r1.x + tanXyz.z * r2.x,
        tanXyz.x * r0.y + tanXyz.y * r1.y + tanXyz.z * r2.y,
        tanXyz.x * r0.z + tanXyz.y * r1.z + tanXyz.z * r2.z);
    float stLen2 = dot(st, st);
    tanXyz = (stLen2 > 1e-8) ? (st * rsqrt(stLen2)) : tanXyz;
}

struct StaticVSOut
{
    float4 pos        : SV_POSITION;
    float3 worldPos   : TEXCOORD0;
    float3 normal     : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float4 tint       : TEXCOORD3;
    float3 localPos   : TEXCOORD4;
    float4 detailInfo : TEXCOORD5; // xy = UV1 detail UV, z = hasDetail, w = normalUsesUv1
    nointerpolation float light : TEXCOORD6; // TC levels: 1 + index of the baked light of this instance, 0 = none
    float3 lightUv    : TEXCOORD7; // uv of the baked light, z = 1 where the mesh has one
};

// Baked light on a piece of a TC level: from its light texture where it has one, else from the light field
float4 B3BakedOn(StaticVSOut i, float3 n)
{
    float4 baked = float4(0.0, 0.0, 0.0, -1.0);
    if (i.light > 0.5 && i.lightUv.z > 0.5) baked = B3Lightmap((uint)(i.light + 0.5) - 1u, i.lightUv.xy, n);
    if (baked.a < 0.0) baked = B3Field(i.worldPos, n);
    return baked;
}

struct StaticShadowVSOut
{
    float4 pos        : SV_POSITION;
    float2 uv         : TEXCOORD0;
    float4 detailInfo : TEXCOORD1;
};

// Sprint 33: Real-Time Weather-Synced Palm & Foliage Wind Sway (StaticVS + StaticShadowVS)
//   Strictly gated to alpha-tested foliage/palm fronds (gMatParams.z > 0.05 && gMatParams.w < 0.15)
//   so solid building walls, concrete pillars, vehicles, weapons & metal fences NEVER sway!
void ApplyFoliageWindSway(inout float4 wp, float3 localPos, float3 instOrigin)
{
    if (gSkinParams.w != 0u)
    {
        // Trees and bushes of TC levels, stem and leaves alike: the same as LeanInWind, which moves them on DX12
        float phase = gCamPosTime.w * 1.05 + instOrigin.x * 0.07 + instOrigin.z * 0.09;
        wp.xz += float2(sin(phase), 0.75 * cos(phase * 0.85)) * (0.0132 * localPos.y);
    }
    else if (gMatParams.z > 0.05 && gMatParams.w < 0.1)
    {
        float isStorm = (gThermalParams.z > 1.5 && gThermalParams.z < 2.5) ? 1.0 : 0.0;
        float isNight = (gThermalParams.z > 2.5) ? 1.0 : 0.0;
        float windAmp = lerp(lerp(1.0, 0.78, isNight), 2.30, isStorm);
        float windSpeed = lerp(1.0, 1.75, isStorm);

        // Height-squared bending keeps roots/trunks planted solidly while high palm crowns sway gracefully
        float hNorm = saturate(max(0.0, localPos.y) / 7.5);
        float hWeight = hNorm * hNorm;
        float lowBush = saturate(max(0.0, localPos.y - 0.15) / 2.2);
        float bendW = max(hWeight, lowBush * lowBush * 0.28);

        float t = gCamPosTime.w * windSpeed;
        float treePhase = instOrigin.x * 0.13 + instOrigin.z * 0.09;
        float gustWave = 0.65 + 0.35 * sin(t * 0.55 + instOrigin.x * 0.028 + instOrigin.z * 0.022);
        float primarySway = sin(t * 1.45 + treePhase) * 0.72 + sin(t * 2.65 + treePhase * 1.7) * 0.28;
        float crossSway   = cos(t * 1.15 + treePhase * 1.3) * 0.45;

        // Faster radial frond-tip & leaf-tip flutter (zero flutter at ground level!)
        float tipW = saturate(length(localPos.xz) / 2.2) * saturate(max(0.0, localPos.y) * 0.85);
        float leafPhase = wp.x * 1.7 + wp.z * 1.3 + localPos.y * 0.9;
        float flutterX = sin(t * 5.2 + leafPhase) * 0.065 * tipW * windAmp;
        float flutterY = cos(t * 6.4 + leafPhase * 1.3) * 0.085 * tipW * windAmp;
        float flutterZ = sin(t * 4.7 - leafPhase * 0.8) * 0.055 * tipW * windAmp;

        float2 windDir = float2(0.84, 0.54);
        float2 windPerp = float2(-0.54, 0.84);
        float macroAmt = primarySway * gustWave * 0.34 * bendW * windAmp;
        float sideAmt  = crossSway   * gustWave * 0.15 * bendW * windAmp;
        float2 horizOfs = windDir * macroAmt + windPerp * sideAmt + float2(flutterX, flutterZ);

        wp.xz += horizOfs;
        wp.y  += flutterY - length(horizOfs) * 0.12 * bendW;
    }
}

// TC objects break piece by piece: a vertex knows its piece (tangent.w), an instance the pieces it has lost (22 bits
// each in the unused fourth column of its matrix, whose last entry is 1 + the number of its baked light).
bool StaticPieceGone(StaticVSIn v)
{
    uint piece = (v.tangent.w < -1.5) ? (uint)(-v.tangent.w - 1.5) : 63u;
    uint3 words = (uint3)float3(v.m0.w, v.m1.w, v.m2.w);
    return ((words[piece / 22u] >> (piece % 22u)) & 1u) != 0u;
}

StaticVSOut StaticVS(StaticVSIn v)
{
    row_major float4x4 instWorld = float4x4(float4(v.m0.xyz, 0.0), float4(v.m1.xyz, 0.0), float4(v.m2.xyz, 0.0), float4(v.m3.xyz, 1.0));
    float3 localPos = v.pos;
    float3 localNrm = v.normal;
    float3 localTan = v.tangent.xyz;
    if (gMatExtra2.z > 0.5)
    {
        ApplyGpuSkinning4BoneStatic(gSkinParams.x, max(gSkinParams.y, 1u), v.boneIndices, v.boneWeights, localPos, localNrm, localTan);
        BoneMatStatic first = gBonePalette[gSkinParams.x + min(v.boneIndices.x, max(gSkinParams.y, 1u) - 1u)];
        v.uv += float2(first.r1.w, first.r2.w); // the picture of a track runs along its links (VehicleRigs)
    }
    float4 wp = mul(float4(localPos, 1.0), instWorld);
    ApplyFoliageWindSway(wp, localPos, v.m3.xyz);
    float3 wn = normalize(mul(float4(localNrm, 0.0), instWorld).xyz);

    StaticVSOut o;
    o.worldPos = wp.xyz;
    o.normal = wn;
    o.uv = v.uv;
    o.tint = v.tint;
    o.localPos = localPos;
    float hasDetail = (v.tangent.z > 1.5) ? 1.0 : 0.0;
    float normUv1   = (v.tangent.w > 1.5 || (v.tangent.w < -1.5 && frac(-v.tangent.w) > 0.1)) ? 1.0 : 0.0; // a piece and a quarter: CutTc2Houses
    float2 detUv    = (hasDetail > 0.5 || normUv1 > 0.5) ? v.tangent.xy : (v.uv * 4.0);
    o.detailInfo    = float4(detUv, hasDetail, normUv1);
    o.light = v.m3.w - 1.0;
    o.lightUv = float3(v.tangent.xy, v.tangent.z < -2.5 ? 1.0 : 0.0);
    if (gMatExtra2.z < -0.5)
    {
        // Materials of TC levels: second uv set and colour, which come in place of bones (GraphVertexData)
        bool own = gMatExtra2.z < -1.5;
        o.detailInfo = float4(own ? f16tof32(v.boneIndices.xz | (v.boneIndices.yw << 8)) : v.uv, own ? v.boneWeights.w : 1.0, 0.0);
        o.localPos = own ? v.boneWeights.xyz : float3(1.0, 1.0, 1.0);
    }
    o.pos = StaticPieceGone(v) ? float4(2.0, 2.0, 2.0, 1.0) : mul(wp, gViewProj);
    return o;
}

StaticShadowVSOut StaticShadowVS(StaticVSIn v)
{
    row_major float4x4 instWorld = float4x4(float4(v.m0.xyz, 0.0), float4(v.m1.xyz, 0.0), float4(v.m2.xyz, 0.0), float4(v.m3.xyz, 1.0));
    float3 localPos = v.pos;
    float3 localNrm = v.normal;
    float3 localTan = v.tangent.xyz;
    if (gMatExtra2.z > 0.5)
    {
        ApplyGpuSkinning4BoneStatic(gSkinParams.x, max(gSkinParams.y, 1u), v.boneIndices, v.boneWeights, localPos, localNrm, localTan);
    }
    float4 wp = mul(float4(localPos, 1.0), instWorld);
    ApplyFoliageWindSway(wp, localPos, v.m3.xyz);
    StaticShadowVSOut o;
    o.pos = StaticPieceGone(v) ? float4(2.0, 2.0, 2.0, 1.0) : mul(wp, gShadowViewProj);
    o.uv = v.uv;
    float hasDetail = (v.tangent.z > 1.5) ? 1.0 : 0.0;
    float normUv1   = (v.tangent.w > 1.5 || (v.tangent.w < -1.5 && frac(-v.tangent.w) > 0.1)) ? 1.0 : 0.0; // a piece and a quarter: CutTc2Houses
    float2 detUv    = (hasDetail > 0.5 || normUv1 > 0.5) ? v.tangent.xy : (v.uv * 4.0);
    o.detailInfo    = float4(detUv, hasDetail, normUv1);
    return o;
}

void StaticShadowPS(StaticShadowVSOut i)
{
    if (gMatParams.z > 0.01)
    {
        bool hasDetailTex = (gMatExtra2.x > 0.5);
        bool cutoutUsesDetailAlpha = (gMatExtra2.y > 0.5);
        float a = gDiffuseTex.Sample(gAnisoWrap, i.uv).a;
        if (cutoutUsesDetailAlpha && hasDetailTex)
        {
            uint dw = 1u, dh = 1u;
            gDetailTex.GetDimensions(dw, dh);
            float2 uvScale = float2((float)dw, (float)dh);
            float detTexelsPerPx = max(length(ddx(i.detailInfo.xy) * uvScale), length(ddy(i.detailInfo.xy) * uvScale));
            if (detTexelsPerPx > 1.5)
            {
                float mipBias = saturate((detTexelsPerPx - 1.5) * 0.40) * 1.25;
                a = gDetailTex.SampleBias(gLinearWrap, i.detailInfo.xy, mipBias).a;
            }
            else
            {
                a = gDetailTex.Sample(gAnisoWrap, i.detailInfo.xy).a;
            }
        }
        clip(a - gMatParams.z);
    }
}
)HLSL" R"HLSL(

// Sprint 31: Crisp angular 2D Voronoi fracture edge distance (F2 - F1) for authentic concrete cracks (zero curvy loops!)
float2 VoronoiCrack2D(float2 p)
{
    float2 n = floor(p);
    float2 f = frac(p);
    float f1 = 8.0;
    float f2 = 8.0;
    [unroll]
    for (int j = -1; j <= 1; ++j)
    {
        [unroll]
        for (int k = -1; k <= 1; ++k)
        {
            float2 g = float2(float(k), float(j));
            float2 cell = n + g;
            float2 o = float2(Hash12(cell + float2(1.7, 9.2)), Hash12(cell + float2(8.3, 2.8)));
            float2 r = g + o - f;
            float d = dot(r, r);
            if (d < f1)
            {
                f2 = f1;
                f1 = d;
            }
            else if (d < f2)
            {
                f2 = d;
            }
        }
    }
    return float2(sqrt(f1), sqrt(f2) - sqrt(f1));
}

float4 StaticPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float flags = gMatParams.w;
    bool isEmissive       = (flags > 0.5 && flags < 1.5);
    bool isRotorBlur      = (flags > 1.5 && flags < 2.5);
    bool isWorldGlass     = (flags > 2.5 && flags < 3.5);
    bool isHotVehicle     = (flags > 3.5 && flags < 5.5);
    bool isBurningVeh     = (flags > 4.5 && flags < 5.5);
    bool isCockpitGlass   = (flags > 5.5 && flags < 6.5);
    bool isGunmetalWeapon = (flags > 6.5 && flags < 7.5);
    bool isRealLens       = (flags > 12.5 && flags < 13.5); // glass of a sight that has a reticle of its own
    bool isOpticGlass     = (flags > 7.5 && flags < 8.5) || isRealLens;
    bool isMuzzleFlash    = (flags > 8.5 && flags < 9.5);
    bool isDebrisChunk    = (flags > 9.5 && flags < 10.5);
    bool isTcArms        = (flags > 10.5 && flags < 11.5);
    bool isSightMark      = (flags > 11.5 && flags < 12.5);
    bool isOpaquePbr      = (!isEmissive && !isRotorBlur && !isWorldGlass && !isCockpitGlass && !isOpticGlass && !isMuzzleFlash);
    bool allowDetailTex   = (!isGunmetalWeapon && !isHotVehicle && !isTcArms);

    // Always compute texture + specular + cotangent normal + derivatives outside varying branches (gradient-safe!)
    float4 tex = gDiffuseTex.Sample(gAnisoWrap, i.uv);
    float4 specRaw = float4(0.5, 1.0, 0.35, 1.0);
    if (!isDebrisChunk)
    {
        // Uniform cbuffer branch (gMatParams.w < 9.5): skip gSpecTex Aniso16x sample on 1,024 debris chunks!
        specRaw = gSpecTex.Sample(gAnisoWrap, i.uv);
    }
    bool hasDetailTex = (gMatExtra2.x > 0.5);
    bool cutoutUsesDetailAlpha = (gMatExtra2.y > 0.5);
    float4 detTex = float4(0.8, 0.8, 0.8, 1.0);
    float2 duv1Det = ddx(i.detailInfo.xy);
    float2 duv2Det = ddy(i.detailInfo.xy);
    float detTexelsPerPx = 0.0;
    bool useBaseDetail = false;
    bool useNormUv1    = false;
    float2 normUv      = i.uv;
    if (allowDetailTex && (flags < 0.5 || cutoutUsesDetailAlpha || hasDetailTex))
    {
        // Uniform cbuffer branch (StaticMesh / detail cutouts only; zero cost on debris/vehicles/weapons!)
        if (cutoutUsesDetailAlpha && gMatParams.z > 0.01)
        {
            uint dw = 1u, dh = 1u;
            gDetailTex.GetDimensions(dw, dh);
            float2 detUvScale = float2((float)dw, (float)dh);
            detTexelsPerPx = max(length(duv1Det * detUvScale), length(duv2Det * detUvScale));
        }
        if (cutoutUsesDetailAlpha && gMatParams.z > 0.01 && detTexelsPerPx > 1.5)
        {
            float mipBias = saturate((detTexelsPerPx - 1.5) * 0.40) * 1.25;
            detTex = gDetailTex.SampleBias(gLinearWrap, i.detailInfo.xy, mipBias);
        }
        else
        {
            detTex = gDetailTex.Sample(gAnisoWrap, i.detailInfo.xy);
        }
        useBaseDetail = hasDetailTex;
        useNormUv1    = (i.detailInfo.w > 0.5);
        normUv        = useNormUv1 ? i.detailInfo.xy : i.uv;
    }
    if (isHotVehicle && i.detailInfo.w > 0.5) normUv = i.detailInfo.xy; // TC's vehicles: the relief lies elsewhere in its picture than the paint
    float3 rawN = normalize(i.normal);
    float3 geomN = isFrontFace ? rawN : -rawN;
    float3 dp1Pos = ddx(i.worldPos);
    float3 dp2Pos = ddy(i.worldPos);
    float2 duv1Tex = ddx(i.uv);
    float2 duv2Tex = ddy(i.uv);
    float geomCurv = length(fwidth(geomN));
    float centerTexLuma = dot(tex.rgb, float3(0.299, 0.587, 0.114));
    float centerDetLuma = dot(detTex.rgb, float3(0.299, 0.587, 0.114));
    float4 ng = float4(geomN, 0.25);
    float4 uvMetalMicro = float4(geomN, 0.0);
    if (!isDebrisChunk)
    {
        // Uniform cbuffer branch (flags < 9.5): skip normal map & brushed-metal micro ALU on 1,024 procedural debris chunks!
        float normStrength = isGunmetalWeapon ? 1.18 : (useNormUv1 ? 1.32 : (isOpaquePbr ? 1.05 : 0.0));
        float hasNormTex = (gMatPbrExtra.w > 0.5) ? gMatTexFlags.z : 1.0;
        float normMode   = (gMatPbrExtra.w > 0.5) ? gMatPbrExtra.w : 1.0;
        ng = SampleNormalAndGlossEx(geomN, i.worldPos, normUv, gNormalTex, gAnisoWrap, normStrength, hasNormTex, normMode);
        uvMetalMicro = ComputeUvMicroDetail(ng.xyz, i.worldPos, i.uv, isGunmetalWeapon ? float2(52.0, 22.0) : float2(38.0, 14.0), isGunmetalWeapon ? 0.78 : (isOpaquePbr ? 0.65 : 0.0), 0.0);
    }
    float2 opticLensUV = i.uv * 2.0 - 1.0;
    float2 opticDuv = fwidth(opticLensUV);

    // Mode 1: Blazing HDR emissive (grenade danger glint)
    if (isEmissive)
    {
        if (gThermalParams.x > 0.5)
        {
            return float4(3.8, 3.8, 3.8, 1.0);
        }
        return float4(gColorTint.rgb * i.tint.rgb * B3EmitScale(), 1.0);
    }

    // Mode 12: reticles, glowing dots and the black surround of TC's sights; the texture, if any, says where the lines are
    if (isSightMark)
    {
        if (gColorTint.a > 1.5)
        {
            // Our own sights: a ring and a dot, or a dot alone, which hang in the distance where the shot goes, in the middle of the picture.
            // One sees them through the glass alone, and only while one looks along the gun
            const bool bare = gColorTint.a > 2.5;
            float3 to = normalize(i.worldPos - gCamPosTime.xyz), ahead = normalize(gCamFwdWater.xyz);
            float3 side = normalize(cross(float3(0.0, 1.0, 0.0), ahead)), over = cross(ahead, side);
            float2 at = float2(dot(to, side), dot(to, over)) / max(dot(to, ahead), 0.1);
            float r = length(at), fine = max(fwidth(r), 1e-5), thick = max(0.00085, fine * 0.75);
            float2 far = abs(at);
            float ring = 1.0 - smoothstep(thick, thick + fine, abs(r - 0.0185));
            float tick = (1.0 - smoothstep(thick, thick + fine, min(far.x, far.y))) * step(0.0185, r) * (1.0 - smoothstep(0.0255, 0.0255 + fine, r));
            float big = max(bare ? 0.0019 : 0.0012, fine), spot = 1.0 - smoothstep(big, big + fine, r);
            float glow = exp(-abs(r - 0.0185) * 420.0) * 0.10 + exp(-r * 520.0) * 0.16;
            if (bare) { ring = 0.0; tick = 0.0; glow = exp(-r * 360.0) * 0.22; }
            float along = smoothstep(0.9890, 0.9965, abs(dot(normalize(i.normal), ahead)));
            float3 red = float3(1.0, 0.045, 0.020);
            float seen = saturate(max(max(ring, tick), spot) + glow) * along;
            return float4(red * 1.9, seen);
        }
        // Finer than the pixels ask for: on long guns the reticle is so small that its lines would fade away
        float3 fine = gDiffuseTex.SampleGrad(gAnisoWrap, i.uv, duv1Tex * 0.3, duv2Tex * 0.3).rgb;
        float mark = max(centerTexLuma, dot(fine, float3(0.299, 0.587, 0.114))) * 1.15;
        if (i.uv.x < -8.5) mark = i.uv.x + 10.0; // the shadow at the edge of a scope, whose corners say how dark it is
        return float4(SrgbToLinear(gColorTint.rgb) * 2.6, saturate(mark * gColorTint.a));
    }

    // Mode 9: Sprint 29 Tapered Fiery Amber-Orange 1P Muzzle Flash Burst (ZERO blocky white cross!)
    if (isMuzzleFlash)
    {
        float mask = 0.0;
        float coreHeat = 0.0;
        float shot = round(i.tint.a); // every shot has a flash of its own
        float flick = ValueNoise2D(i.uv * 6.5 + float2(shot * 3.7, shot * 1.9));
        if (i.uv.x > 1.5)
        {
            // Flames that shoot out sideways, across the barrel
            float2 fl = MuzzleFlash(float2(i.uv.x - 2.0, i.uv.y) * 2.0 - 1.0, shot);
            mask = fl.x;
            coreHeat = fl.y;
        }
        else
        {
            // Axial tapered forward flame jet (u=0.5 centerline, v=0 bore base -> v=1 pointed flame tip)
            float uDist = abs(i.uv.x - 0.5) * 2.0;
            float v = saturate(i.uv.y / lerp(0.45, 1.0, FlashDie(shot, 60.0)));
            float taper = (1.0 - v) * (0.48 + 0.52 * sin(saturate(v * 1.15) * 3.14159));
            float across = saturate(1.0 - uDist / max(taper + 0.06, 0.06));
            float axial = smoothstep(0.0, 0.10, v) * pow(saturate(1.0 - v), 1.35);
            float edgeGuard = (1.0 - smoothstep(0.75, 0.98, uDist)) * (1.0 - smoothstep(0.86, 0.99, v));
            mask = pow(across, 1.55) * axial * edgeGuard * (0.76 + 0.24 * flick);
            coreHeat = exp(-uDist * uDist * 9.0) * pow(saturate(1.0 - v), 2.1);
        }
        clip(mask - 0.02);

        if (gThermalParams.x > 0.5)
        {
            float tMf = 2.8 * mask;
            return float4(tMf, tMf, tMf, mask);
        }

        // Fiery warm amber-gold core -> deep fiery orange tips (never pure flat white!)
        float3 tipCol  = float3(1.80, 0.55, 0.08);
        float3 coreCol = float3(2.40, 1.05, 0.25);
        float3 flameCol = lerp(tipCol, coreCol, saturate(coreHeat * 1.35)) * i.tint.rgb * gColorTint.rgb;
        return float4(flameCol * B3EmitScale(), saturate(mask * 0.92));
    }

    // Mode 2: Sleek Translucent StealthHeli / Helicopter Spinning Rotor Disc!
    if (isRotorBlur)
    {
        float3 V = normalize(gCamPosTime.xyz - i.worldPos);
        float3 sunDir = normalize(gSunDirIntensity.xyz);
        float3 sunLin = SrgbToLinear(gSunColor.rgb);

        // Soft radial falloff from hub to blade tip + motion-blur streaks (supports Y-spin main & X-spin tail rotors)
        float radialLocal = max(length(i.localPos.xz), length(i.localPos.yz));
        float2 uvCenter = i.uv * 2.0 - 1.0;
        float uvRad = length(uvCenter);
        float radialNorm = (radialLocal > 0.05) ? saturate(radialLocal / 6.2) : saturate(uvRad);

        float ang = atan2(i.localPos.z, i.localPos.x);
        float bladeStreaks = 0.68 + 0.32 * sin(ang * 4.0 + gCamPosTime.w * 28.0);
        float innerMask = smoothstep(0.04, 0.20, radialNorm);
        float outerMask = 1.0 - smoothstep(0.74, 1.02, radialNorm);
        float radialDisc = saturate(innerMask * outerMask);

        // Respect texture alpha if present, otherwise use sleek radial disc envelope
        float hasTexAlpha = step(tex.a, 0.96);
        float alphaFromTex = tex.a * 0.52;
        float alphaFromDisc = (0.14 + 0.24 * radialDisc) * bladeStreaks;
        float alpha = saturate(lerp(alphaFromDisc, alphaFromTex * (0.70 + 0.30 * bladeStreaks), hasTexAlpha));
        bool isMask = hasTexAlpha < 0.5 && gColorTint.a < 0.9; // TC's picture of turning blades: how much of the sky they hide
        if (isMask) alpha = saturate(tex.r * 1.1) * gColorTint.a;
        // Subtle grazing-angle fade so rotor edge looks crisp from side & top
        alpha *= lerp(0.55, 1.0, abs(dot(geomN, V)) * 0.6 + 0.4);
        clip(alpha - 0.02);

        // Neutralize TC2's harsh blue rotor blur tint into sleek carbon-gunmetal sheen
        float luma = isMask ? 0.30 : dot(tex.rgb, float3(0.299, 0.587, 0.114));
        if (isMask) tex.rgb = luma;
        float3 rotorRgb = lerp(float3(luma, luma, luma), tex.rgb, 0.22) * float3(0.24, 0.26, 0.30);
        float3 albedo = SrgbToLinear(rotorRgb);

        float3 H = normalize(sunDir + V);
        float spec = pow(saturate(dot(geomN, H)), 64.0) * 0.65 * bladeStreaks;
        float fresnel = pow(max(1.0 - abs(dot(geomN, V)), 0.0), 3.0);
        float3 envRefl = ComputeSkyGradient(reflect(-V, geomN)) * (0.18 + 0.28 * fresnel);
        float3 col = albedo * (ComputeHemisphereAmbient(geomN) + sunLin * gSunDirIntensity.w * 0.45)
                   + sunLin * gSunDirIntensity.w * spec + envRefl;
        col = ApplyAtmosphericFog(col, i.worldPos);
        if (gThermalParams.x > 0.5)
        {
            float tRot = lerp(0.32, 0.62, 1.0 - radialNorm) * bladeStreaks;
            return float4(tRot, tRot, tRot, alpha);
        }
        return float4(col * B3EmitScale(), alpha);
    }

    // Mode 8: Sprint 26 Pinpoint 1-3 px Optical Red Dot & Crystal-Clear AR-Coated Scope Lens!
)HLSL" R"HLSL(    // Ultra-clear center glass (baseAlpha ~ 0.04..0.06) with subtle emerald-teal AR rim tint,
    // exact fwidth()-sized 1.5-2.2 screen-pixel pinpoint non-blooming ruby LED dot, and ultra-fine
    // 1.0-pixel outer hairline ticks far outside the center so targets stay 100% unobstructed!
    if (isOpticGlass)
    {
        float3 V = normalize(gCamPosTime.xyz - i.worldPos);
        float3 sunDir = normalize(gSunDirIntensity.xyz);
        float3 sunLin = SrgbToLinear(gSunColor.rgb);

        float eyeFacing = dot(rawN, V); // > 0 on eye-facing ocular/reflex lens; < 0 on front objective lens
        float ndotv = abs(eyeFacing);
        float fresnel = pow(max(1.0 - ndotv, 0.0), 3.4);

        float2 lensUV = opticLensUV;
        float lensR = isRealLens ? 0.0 : length(lensUV);
        float rimBevel = smoothstep(0.80, 0.99, lensR);
        float rimFactor = saturate(fresnel * 1.05 + rimBevel * 0.55);

        // Multi-layer AR optical lens coating shifts emerald-teal -> sapphire-cyan near rim & grazing angles
        float3 arTint = lerp(float3(0.04, 0.34, 0.29), float3(0.08, 0.42, 0.66), fresnel);
        float3 reflDir = reflect(-V, geomN);
        float3 skyRefl = ComputeSkyGradient(reflDir) * (0.03 + 0.40 * rimFactor);

        float3 H = normalize(sunDir + V);
        float ndoth = saturate(abs(dot(geomN, H)));
        // Crisp curved-bevel sun glint without fogging the central sight picture
        float domeSpec = pow(saturate(ndoth - lensR * 0.045), 420.0) * (0.45 + 1.60 * rimBevel);
        float broadSpec = pow(ndoth, 64.0) * (0.03 + 0.16 * rimFactor);
        float3 sunGlint = sunLin * gSunDirIntensity.w * (domeSpec + broadSpec);

        // Exact screen-space derivative sizing (fwidth) for a razor-sharp 1-3 screen-pixel pinpoint LED red dot!
        float2 duv = opticDuv;
        float pxUV = max(length(duv) * 0.7071, 0.00035);
        float dotRadius = min(pxUV * 1.45, 0.055);
        float centerDot = 1.0 - smoothstep(dotRadius * 0.50, dotRadius * 1.15, lensR);

        // Ultra-fine 1.0-pixel hairline open tick marks far outside center (lensR 0.22..0.42, width <= pxUV * 0.95)
        float tickHalfW = pxUV * 0.55;
        float tickSpanH = smoothstep(0.22, 0.24, abs(lensUV.x)) * (1.0 - smoothstep(0.40, 0.42, abs(lensUV.x)));
        float tickSpanV = smoothstep(0.22, 0.24, abs(lensUV.y)) * (1.0 - smoothstep(0.40, 0.42, abs(lensUV.y)));
        float tickH = (1.0 - smoothstep(tickHalfW * 0.45, tickHalfW * 1.35, abs(lensUV.y))) * tickSpanH;
        float tickV = (1.0 - smoothstep(tickHalfW * 0.45, tickHalfW * 1.35, abs(lensUV.x))) * tickSpanV;

        // Project holographic reticle ONLY onto eye-facing ocular/reflex lens (eliminates front-objective double-dot!)
        float sightVis = isRealLens ? 0.0 : smoothstep(0.24, 0.68, eyeFacing);
        float dotMask = centerDot * sightVis;
        float tickMask = saturate(tickH + tickV) * sightVis;

        // Crisp, vivid, non-blooming tactical LED ruby red (luma ~ 0.27, well below HDR bloom threshold!)
        float3 dotCol = float3(1.10, 0.05, 0.03);
        float3 tickCol = float3(0.85, 0.06, 0.04);

        float3 envTint = lerp(float3(0.42, 0.96, 0.84), float3(0.76, 0.92, 1.0), fresnel);
        float3 glassSurface = arTint * (0.04 + 0.09 * gSunDirIntensity.w) * (0.25 + 0.75 * rimFactor)
                            + skyRefl * envTint
                            + sunGlint
                            + arTint * (rimBevel * 0.18);

        float baseAlpha = 0.04 + fresnel * 0.10 + rimBevel * 0.06;
        float glassAlpha = clamp(baseAlpha + saturate(domeSpec * 0.12), 0.04, 0.38);

        float tickAlpha = tickMask * 0.24;
        float dotAlpha = dotMask * 0.95;

        float3 glassCol = lerp(glassSurface, tickCol, smoothstep(0.0, 0.35, tickMask));
        glassCol = lerp(glassCol, dotCol, smoothstep(0.0, 0.35, dotMask));
        float outAlpha = max(glassAlpha, max(tickAlpha, dotAlpha));

        if (gThermalParams.x > 0.5)
        {
            return float4(0.14, 0.14, 0.14, 0.12);
        }
        return float4(glassCol * B3EmitScale(), outAlpha);
    }

    // Standard alpha-test cutout (palm fronds, fences, foliage) - NEVER alpha-discard opaque gunmetal!
    if (!isGunmetalWeapon && gMatParams.z > 0.01)
    {
        float cutAlpha = (cutoutUsesDetailAlpha && hasDetailTex) ? detTex.a : tex.a;
        clip(cutAlpha - gMatParams.z);
    }

    float3 N = ng.xyz;
    float glossMask = ng.w;
    bool hasSpecTex = (gMatTexFlags.x > 0.5);
    bool specIsBc4 = (gMatTexFlags.y > 0.5);
    float3 sp = specIsBc4 ? float3(specRaw.r, 1.0, specRaw.r) : specRaw.rgb;
    uint matClass = (uint)(gMatPbrExtra.x + 0.5);
    float roughScale = (gMatPbrExtra.y > 0.01) ? gMatPbrExtra.y : 1.0;
    float metalScale = saturate(gMatPbrExtra.z);

    float3 baseRgb = tex.rgb * i.tint.rgb * gColorTint.rgb;
    float3 rawRgb = useBaseDetail ? saturate(baseRgb * (detTex.rgb * 1.25)) : baseRgb;
    float3 albedo = SrgbToLinear(baseRgb);
    if (useBaseDetail)
    {
        // Sprint 46 + R2.3: Authentic TC2 StaticMesh BaseDetail (*_c.dds x *_de.dds on UV1) + steel wire albedo floor
        float3 detLin = SrgbToLinear(saturate(detTex.rgb * 1.25));
        if (cutoutUsesDetailAlpha && gMatParams.z > 0.01 && detTexelsPerPx > 1.5)
        {
            float distFade = saturate((detTexelsPerPx - 1.5) * 0.35);
            detLin = lerp(detLin, max(detLin, float3(0.45, 0.45, 0.45)), distFade);
        }
        albedo = saturate(albedo * detLin);
        if (cutoutUsesDetailAlpha && gMatParams.z > 0.01 && detTexelsPerPx > 1.5)
        {
            float distFade = saturate((detTexelsPerPx - 1.5) * 0.35);
            albedo = lerp(albedo, max(albedo, float3(0.22, 0.21, 0.20)), distFade * 0.78);
        }
    }
    float metallic = (!isDebrisChunk && i.tint.w >= 0.0) ? i.tint.w : gMatParams.y;
    float roughness = saturate(gMatParams.x * lerp(1.18, 0.72, glossMask));
    if (useBaseDetail)
    {
        roughness = saturate(roughness * lerp(1.08, 0.84, detTex.a));
    }
    float cavityAo = 1.0;
    if (hasSpecTex && !isDebrisChunk)
    {
        cavityAo *= lerp(0.58, 1.10, sp.g);
        glossMask = sp.b;
    }
    float vehDamage = isHotVehicle ? saturate(gColorTint.a) : 0.0;
    float vehClearcoat = 0.0;
    float debrisHeat = 0.0;
    float camDist = length(i.worldPos - gCamPosTime.xyz);

    // Sprint 32: Vehicle material class hint encoded in fractional flags (4.0/5.0=CARC, 4.2/5.2=Clearcoat, 4.4/5.4=Aviation)
    float vehSub = frac(flags);
    bool isOwnPictures   = matClass == 11u && hasSpecTex;
    bool isPainted       = matClass == 10u || isOwnPictures; // TC's vehicles: wear, dirt and seams are in their pictures
    bool isAutoClearcoat = isHotVehicle && !isPainted && ((matClass == 3u) || (vehSub > 0.12 && vehSub < 0.32) || (vehSub < 0.08 && gMatParams.x < 0.20 && gMatParams.y > 0.75));
    bool isAviation      = isHotVehicle && !isPainted && (matClass != 3u) && (matClass != 1u) && (vehSub >= 0.32 && vehSub < 0.55);
    bool isCarcArmor     = isHotVehicle && !isPainted && !isAutoClearcoat && !isAviation;
    if (!isHotVehicle && matClass == 3u)
    {
        vehClearcoat = 0.85;
    }

    // Sprint 32: HD Buildings & Architecture (Mode 0, !isFoliage):
    //   1) Real-Time 4-Tap Sobel Albedo-to-Normal Synthesis directly from 2005 TC2 concrete/brick/wood/shingle textures
    //   2) Multi-Frequency World-Space Concrete Aggregate (0..45m), Vertical Tropical Rainwater Streaks & Base Dirt Grime!
    if (flags < 0.5 && gMatParams.z <= 0.05)
    {
        float sobelFade = 1.0 - smoothstep(18.0, 68.0, camDist);
        float sobelAo = 1.0;
        if (useBaseDetail)
        {
            N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Det, duv2Det, i.detailInfo.xy, gDetailTex, gAnisoWrap, centerDetLuma, 2.45, sobelFade, sobelAo);
        }
        else
        {
            N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Tex, duv2Tex, i.uv, gDiffuseTex, gAnisoWrap, centerTexLuma, 2.85, sobelFade, sobelAo);
        }
        cavityAo *= sobelAo;

        float archFade = 1.0 - smoothstep(14.0, 45.0, camDist);
        float isWall = 1.0 - smoothstep(0.32, 0.52, abs(geomN.y));
        float wallHoriz = (abs(geomN.x) > abs(geomN.z)) ? i.worldPos.z : i.worldPos.x;

        // Concrete aggregate & mortar micro-grain (distance-faded 0..45m, zero distant shimmer!)
        float aggCoarse = ValueNoise3D(i.worldPos * 4.8 + float3(3.1, 7.4, 11.2));
        float aggFine   = ValueNoise3D(i.worldPos * 16.5 + float3(19.3, 5.7, 2.9));
        float agg = aggCoarse * 0.60 + aggFine * 0.40;
        albedo *= lerp(1.0, lerp(0.93, 1.07, agg), archFade * 0.82);
        roughness = saturate(roughness + (agg - 0.5) * 0.16 * archFade);

        // Vertical rainwater / tropic weathering streaks trickling down walls under eaves (abs(geomN.y) < 0.45)
        float streakWarp = (ValueNoise2D(float2(wallHoriz * 0.85, i.worldPos.y * 0.35)) - 0.5) * 0.35;
        float sBand1 = ValueNoise2D(float2((wallHoriz + streakWarp) * 2.3, i.worldPos.y * 0.24 + 4.1));
        float sBand2 = ValueNoise2D(float2((wallHoriz + streakWarp) * 5.9, i.worldPos.y * 0.54 + 13.7));
        float streakPat = smoothstep(0.55, 0.87, sBand1 * 0.62 + sBand2 * 0.38);
        float streakMask = streakPat * isWall * (1.0 - smoothstep(28.0, 78.0, camDist));
        albedo = lerp(albedo, albedo * float3(0.70, 0.73, 0.68), streakMask * 0.50);
        roughness = lerp(roughness, max(0.38, roughness - 0.14), streakMask * 0.42);

        // Ground-contact dampness & dirt grime near wall bases & architectural corners
        float baseH = max(0.0, i.localPos.y);
        float splashNoise = ValueNoise2D(float2(wallHoriz * 1.5, i.worldPos.y * 2.4 + 2.7));
        float baseDirt = (1.0 - smoothstep(0.08, 1.55 + (splashNoise - 0.5) * 0.55, baseH)) * isWall;
        float cornerGrime = smoothstep(0.10, 0.34, geomCurv) * (0.45 + 0.55 * aggCoarse) * archFade;
        float grimeTotal = saturate(baseDirt * 0.84 + cornerGrime * 0.36);
        albedo = lerp(albedo, albedo * float3(0.56, 0.53, 0.47), grimeTotal * 0.68);
        cavityAo *= lerp(1.0, 0.76, baseDirt * 0.74 + cornerGrime * 0.40);
        roughness = lerp(roughness, 0.90, baseDirt * 0.50);
    }

    // Sprint 31: GPU-Instanced 3D Rigid Tumbling Rubble & Flaming Shrapnel (Mode 10)
)HLSL" R"HLSL(    //   tint.w packs ember_glow (>=0), plus +10.0 offset when chunk is a bent scorched-metal shrapnel shard!
    if (isDebrisChunk)
    {
        bool debrisMetal = (i.tint.w >= 5.0);
        float emberRaw = debrisMetal ? max(0.0, i.tint.w - 10.0) : max(0.0, i.tint.w);
        float3 pD = i.localPos;

        // Object-space chipped concrete / broken brick / scorched metal grit (locked cleanly to tumbling chunk!)
        float dNoise1 = ValueNoise3D(pD * 5.8 + float3(2.7, 9.1, 4.3));
        float dNoise2 = ValueNoise3D(pD * 14.5 + float3(11.4, 3.8, 17.2));
        float grit = dNoise1 * 0.60 + dNoise2 * 0.40;
        float ridgeD = 1.0 - abs(dNoise2 * 2.0 - 1.0);
        float chipLine = pow(saturate(ridgeD), 4.0);

        float3 chipCol = lerp(albedo * 0.56, albedo * 1.24, grit);
        chipCol = lerp(chipCol, albedo * 0.34, chipLine * 0.55);
        albedo = chipCol;

        // Analytical faceted micro-bump perturbation along chunk surface
        float epsD = 0.045;
        float dgX = ValueNoise3D((pD + float3(epsD, 0.0, 0.0)) * 9.0) - ValueNoise3D((pD - float3(epsD, 0.0, 0.0)) * 9.0);
        float dgY = ValueNoise3D((pD + float3(0.0, epsD, 0.0)) * 9.0) - ValueNoise3D((pD - float3(0.0, epsD, 0.0)) * 9.0);
        float dgZ = ValueNoise3D((pD + float3(0.0, 0.0, epsD)) * 9.0) - ValueNoise3D((pD - float3(0.0, 0.0, epsD)) * 9.0);
        float3 dGrad = float3(dgX, dgY, dgZ);
        dGrad -= N * dot(dGrad, N);
        N = normalize(N + dGrad * (debrisMetal ? 0.28 : 0.62));

        metallic  = debrisMetal ? 0.34 : 0.04;
        roughness = debrisMetal ? lerp(0.58, 0.78, grit) : lerp(0.84, 0.96, grit);
        cavityAo  = lerp(0.74, 1.05, grit);
        if (debrisMetal)
        {
            // Dark scorched oxidized iron/steel shrapnel (never baby-blue chrome!)
            albedo = lerp(float3(0.032, 0.030, 0.032), float3(0.11, 0.085, 0.068), grit);
        }

        // Fresh out of the fire: black with soot, and hot in the infrared picture only
        if (emberRaw > 0.01)
        {
            debrisHeat = saturate(emberRaw * 0.6);
            albedo = lerp(albedo, float3(0.024, 0.022, 0.021), saturate(emberRaw * 0.72));
        }
    }

    // Sprint 31: Progressive Building Facade Cracking & Stucco Flaking (StaticPS Mode 0)
    //   ApplyStaticDamageUpdates encodes damage_01 into tint.w as [-1.0 - damage_01] (keeping tint.w < 0!)
    float bldgDamage = (flags < 0.5 && i.tint.w < -1.001 && gMatParams.z <= 0.05) ? saturate(-(i.tint.w + 1.0)) : 0.0;
    if (bldgDamage > 0.12)
    {
        float dmgDrive = saturate((bldgDamage - 0.12) / 0.73); // ramps smoothly from 0.12 -> 0.85+
        float3 pB = i.localPos;

        // Object-space dominant wall plane coordinates (stays locked onto collapsing/tilting buildings!)
        float3 absGN = abs(geomN);
        float2 wallXY = (absGN.y > 0.75) ? pB.xz : ((absGN.x > absGN.z) ? float2(pB.z, pB.y) : float2(pB.x, pB.y));

        // 1. Sharp angular Voronoi structural fracture cracks (Y-junctions & jagged hairline fissures, ZERO spaghetti loops!)
        float2 microJag = float2(
            ValueNoise2D(wallXY * 3.8 + float2(4.1, 9.7)) - 0.5,
            ValueNoise2D(wallXY * 3.8 + float2(17.3, 2.9)) - 0.5) * 0.095
          + float2(
            ValueNoise2D(wallXY * 11.5 + float2(8.2, 13.4)) - 0.5,
            ValueNoise2D(wallXY * 11.5 + float2(29.1, 6.3)) - 0.5) * 0.028;

        float2 vor1 = VoronoiCrack2D(wallXY * 0.42 + microJag);
        float2 vor2 = VoronoiCrack2D(wallXY * 1.05 + microJag * 1.45 + float2(13.7, 7.1));

        // Crisp hairline-to-structural fissure width widening smoothly as damage_frac -> 0.85
        float w1 = lerp(0.012, 0.044, dmgDrive);
        float w2 = lerp(0.008, 0.030, smoothstep(0.18, 1.0, dmgDrive));
        float crackPrimary = 1.0 - smoothstep(w1 * 0.28, w1, vor1.y);
        float crackBranch  = (1.0 - smoothstep(w2 * 0.28, w2, vor2.y)) * smoothstep(0.15, 0.85, dmgDrive);
        // Subtle chipped plaster bevel right along fracture lips
        float crackLip = smoothstep(w1 * 0.85, w1 * 1.35, vor1.y) * (1.0 - smoothstep(w1 * 1.35, w1 * 2.60, vor1.y));

        float stressZone = smoothstep(0.66 - dmgDrive * 0.58, 0.92 - dmgDrive * 0.36,
                                      ValueNoise2D(wallXY * 0.24 + float2(4.1, 8.3)));
        float crackMask = saturate(max(crackPrimary, crackBranch * 0.78) * lerp(0.38, 1.0, stressZone));

        // 2. Jagged shattered stucco/plaster flaking patches exposing raw darker brick & cinderblock underneath!
        float fPatch = ValueNoise2D(wallXY * 0.46 + float2(11.3, 2.9)) * 0.52
                     + ValueNoise2D(wallXY * 1.45 + float2(23.1, 15.2)) * 0.30
                     + (1.0 - saturate(vor1.x * 1.35)) * 0.18;
        float flakeThresh = lerp(0.84, 0.48, dmgDrive);
        float flakeMask = smoothstep(flakeThresh, flakeThresh + 0.065, fPatch + crackPrimary * 0.12) * smoothstep(0.08, 0.38, dmgDrive);
        float flakeLip  = smoothstep(0.08, 0.38, flakeMask) * (1.0 - smoothstep(0.45, 0.82, flakeMask));

        // Horizontal raw brick & mortar courses inside exposed stucco patches
        float wallU = wallXY.x;
        float wallV = wallXY.y;
        float brickRow = floor(wallV * 4.8);
        float brickCol = wallU * 2.2 + frac(brickRow * 0.5);
        float2 brickFrac = frac(float2(brickCol, wallV * 4.8));
        float mortarH = 1.0 - smoothstep(0.06, 0.14, brickFrac.y) * (1.0 - smoothstep(0.86, 0.94, brickFrac.y));
        float mortarV = 1.0 - smoothstep(0.04, 0.10, brickFrac.x) * (1.0 - smoothstep(0.90, 0.96, brickFrac.x));
        float mortarMask = saturate(max(mortarH, mortarV));
        float brickVar = Hash12(float2(floor(brickCol), brickRow));
        float3 brickColRgb = lerp(float3(0.15, 0.072, 0.050), float3(0.24, 0.125, 0.082), brickVar);
        float3 mortarColRgb = float3(0.095, 0.090, 0.085);
        float3 rawMasonry = lerp(brickColRgb, mortarColRgb, mortarMask * 0.86);

        // Apply flaking stucco -> exposed darker raw brick + crisp chipped plaster lip + deep sharp fissures!
        albedo = lerp(albedo, rawMasonry, flakeMask * 0.90);
        albedo = lerp(albedo, albedo * 1.24 + float3(0.045, 0.042, 0.036), saturate(flakeLip * 0.52 + crackLip * stressZone * 0.32));
        albedo = lerp(albedo, float3(0.012, 0.011, 0.012), crackMask * 0.94);

        // 3. Branch-safe 2D wall-plane finite-difference normal relief along crack edges & flaking stucco rims
        float epsW = 0.04;
        float v1X = VoronoiCrack2D((wallXY + float2(epsW, 0.0)) * 0.42 + microJag).y;
        float v1Y = VoronoiCrack2D((wallXY + float2(0.0, epsW)) * 0.42 + microJag).y;
        float cX = 1.0 - smoothstep(w1 * 0.28, w1, v1X);
        float cY = 1.0 - smoothstep(w1 * 0.28, w1, v1Y);
        float fX = ValueNoise2D((wallXY + float2(epsW, 0.0)) * 0.46 + float2(11.3, 2.9));
        float fY = ValueNoise2D((wallXY + float2(0.0, epsW)) * 0.46 + float2(11.3, 2.9));
        float dU = (cX - crackPrimary) * 1.35 + (fX - fPatch) * 0.55;
        float dV = (cY - crackPrimary) * 1.35 + (fY - fPatch) * 0.55;
        float3 axisU = (absGN.y > 0.75) ? float3(1, 0, 0) : ((absGN.x > absGN.z) ? float3(0, 0, 1) : float3(1, 0, 0));
        float3 axisV = (absGN.y > 0.75) ? float3(0, 0, 1) : float3(0, 1, 0);
        float3 dmgGrad = axisU * dU + axisV * dV;
        dmgGrad -= N * dot(dmgGrad, N);
        N = normalize(N + dmgGrad * (1.40 * dmgDrive));

        roughness = lerp(roughness, 0.96, saturate(max(crackMask, flakeMask) * 0.90));
        metallic  = lerp(metallic, 0.02, saturate(max(crackMask, flakeMask) * 0.90));
        cavityAo *= lerp(1.0, 0.24, saturate(crackMask * 0.92 + flakeMask * mortarMask * 0.22));
    }
)HLSL" R"HLSL(
    // Sprint 32: HD Vehicle Material Elevation (GGX Automotive Clearcoat, Matte CARC Armor Edge-Wear & Aerospace Sheen)
    // Evaluated BEFORE Sprint 30 damage charring so progressive charring & molten embers seamlessly override scorched hull!
    if (isPainted)
    {
        roughness = clamp((hasSpecTex ? lerp(0.95, 0.35, sp.b) : 0.95) * roughScale, 0.30, 0.97);
        metallic  = hasSpecTex ? sp.r * metalScale : metalScale;
        if (!B3On()) albedo = saturate(albedo * 1.6); // TC2's sun and sky are made for its own coats, which are that much brighter
    }
    else if (isHotVehicle)
    {
        float vehMicroFade = 1.0 - smoothstep(14.0, 48.0, camDist);
        if (isAutoClearcoat)
        {
            // Automotive Clearcoat (K.I.T.T. & glossy painted metal): ultra-smooth lacquered finish + dual-lobe clearcoat!
            vehClearcoat = 1.0;
            roughness = saturate(lerp(0.13, 0.24, 1.0 - glossMask));
            metallic = max(metallic, 0.72);
        }
        else if (isCarcArmor)
        {
            // Military CARC Armor (Abrams, Humvee, Mobile AA, A-Team Van):
            // 1) Matte rolled-homogeneous-armor micro-grain + bolted-panel relief
            float rha1 = ValueNoise3D(i.localPos * 9.5 + float3(1.9, 4.3, 7.1));
            float rha2 = ValueNoise3D(i.localPos * 26.0 + float3(11.3, 2.7, 5.9));
            float rha = rha1 * 0.58 + rha2 * 0.42;
            roughness = saturate(lerp(0.60, 0.78, rha * 0.65 + (1.0 - glossMask) * 0.35));
            albedo *= lerp(1.0, lerp(0.93, 1.06, rha), vehMicroFade * 0.75);

            // Subtle bolted-panel seams & rivets
            float3 panP = abs(frac(i.localPos * 1.15 + 0.5) - 0.5);
            float seamMin = min(panP.x, min(panP.y, panP.z));
            float seamLine = (1.0 - smoothstep(0.010, 0.028, seamMin)) * vehMicroFade;
            float2 boltUV = float2((abs(geomN.x) > abs(geomN.z)) ? i.localPos.z : i.localPos.x, i.localPos.y) * 5.2;
            float2 boltCell = frac(boltUV) - 0.5;
            float boltMask = (1.0 - smoothstep(0.07, 0.14, length(boltCell))) * smoothstep(0.03, 0.10, seamMin) * vehMicroFade;
            cavityAo *= lerp(1.0, 0.78, seamLine * 0.65);
            // Subtle normal relief on RHA grain + rivets
            float vehSobelAo = 1.0;
            N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Tex, duv2Tex, i.uv, gDiffuseTex, gAnisoWrap, centerTexLuma, 1.65, vehMicroFade, vehSobelAo);
            cavityAo *= lerp(1.0, vehSobelAo, 0.75);
            if (boltMask > 0.01)
            {
                float3 bAxisU = (abs(geomN.x) > abs(geomN.z)) ? float3(0, 0, 1) : float3(1, 0, 0);
                float3 bGrad = (bAxisU * boltCell.x + float3(0, 1, 0) * boltCell.y) * (boltMask * 1.6);
                bGrad -= N * dot(bGrad, N);
                N = normalize(N + bGrad);
            }

            // 2) Subtle metallic edge-wear chipping along high-curvature armor bevels (length(fwidth(geomN)))
            float chipNoise = ValueNoise3D(i.localPos * 13.5 + float3(6.2, 14.1, 3.8));
            float edgeWear = smoothstep(0.075, 0.26, geomCurv) * smoothstep(0.42, 0.78, chipNoise) * vehMicroFade;
            albedo    = lerp(albedo, float3(0.30, 0.32, 0.35), edgeWear * 0.68);
            metallic  = lerp(metallic, 0.84, edgeWear * 0.88);
            roughness = lerp(roughness, 0.24, edgeWear * 0.85);

            // 3) Lower-hull road dust & mud grime near bottom of fenders/treads
            float dustNoise = ValueNoise3D(i.localPos * 3.6 + float3(5.3, 1.9, 8.7)) * 0.65 + rha1 * 0.35;
            float lowHull = 1.0 - smoothstep(-0.15, 0.88 + (dustNoise - 0.5) * 0.35, i.localPos.y);
            float dustMask = lowHull * (1.0 - smoothstep(0.68, 0.94, geomN.y)) * (0.45 + 0.55 * dustNoise);
            albedo    = lerp(albedo, float3(0.24, 0.20, 0.14), dustMask * 0.42);
            roughness = lerp(roughness, 0.92, dustMask * 0.65);
            metallic  = lerp(metallic, 0.04, dustMask * 0.65);
        }
        else
        {
            // Aerospace Aviation (F/A-18, A-10, Su-47, MiG-29, Apache, Hind, Black Hawk, StealthHeli):
            // Brushed aerospace aluminum / matte stealth-composite anisotropy + crisp riveted panel-line sheen!
            float brush = ValueNoise3D(float3(i.localPos.x * 18.0, i.localPos.y * 18.0, i.localPos.z * 2.4));
            float3 panA = abs(frac(i.localPos * 0.92 + 0.5) - 0.5);
            float panelLine = (1.0 - smoothstep(0.008, 0.022, min(panA.x, panA.z))) * vehMicroFade;
            albedo *= lerp(1.0, lerp(0.95, 1.06, brush), vehMicroFade * 0.75);
            cavityAo *= lerp(1.0, 0.74, panelLine * 0.72);
            roughness = saturate(roughness + (brush - 0.5) * 0.14 * vehMicroFade + panelLine * 0.18);
            float airSobelAo = 1.0;
            N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Tex, duv2Tex, i.uv, gDiffuseTex, gAnisoWrap, centerTexLuma, 1.35, vehMicroFade, airSobelAo);
            cavityAo *= lerp(1.0, airSobelAo, 0.65);
        }
    }

    if (isHotVehicle && vehDamage > 0.01)
    {
        // In the vehicle's own space, so the soot stays where it is when the vehicle moves
        float soot = VehicleSoot(i.localPos, vehDamage);
        albedo = lerp(albedo, VehicleSootColor(i.localPos), soot);
        roughness = lerp(roughness, 0.94, soot * 0.9);
        metallic  = lerp(metallic, 0.05, soot);
        glossMask = lerp(glossMask, 0.06, soot);
        vehClearcoat *= 1.0 - soot;
    }

    if (isOwnPictures)
    {
        // Our own guns: everything about them is in their pictures
        cavityAo = sp.r;
        roughness = clamp(sp.g, 0.07, 0.98);
        metallic = sp.b;
        N = SampleNormalAndGlossEx(geomN, i.worldPos, i.uv, gNormalTex, gAnisoWrap, 1.0, gMatTexFlags.z, 1.0).xyz;
        // Where many small edges share a pixel, their glints are spread out instead of flickering
        float3 bend = fwidth(N);
        roughness = saturate(sqrt(roughness * roughness + min(dot(bend, bend) * 0.25, 0.18)));
        glossMask = 1.0 - roughness;
    }
    else if (isGunmetalWeapon)
    {
        // Sprint 23 + 64 + M2: AAA Turncoat / TC Parkerized Gunmetal & Polymer PBR driven by *_s when bound!
        float texLuma = dot(rawRgb, float3(0.299, 0.587, 0.114));
        float gunMetalMask = 0.30;
        if (hasSpecTex)
        {
            glossMask = sp.b;
            gunMetalMask = smoothstep(0.22, 0.76, sp.r);
            metallic = clamp(lerp(0.05, 0.78, gunMetalMask), 0.04, 0.82);
            roughness = clamp(lerp(0.84, 0.24, smoothstep(0.10, 0.86, sp.b)), 0.22, 0.86);
        }
        else
        {
            float hasDiffGloss = step(tex.a, 0.985) * step(0.015, tex.a);
            float synthGloss = saturate(0.28 + texLuma * 0.54);
            float diffGloss = lerp(synthGloss, saturate(tex.a), hasDiffGloss);
            glossMask = saturate(lerp(diffGloss, glossMask, 0.26));

            float maxRgb = max(rawRgb.r, max(rawRgb.g, rawRgb.b));
            float minRgb = min(rawRgb.r, min(rawRgb.g, rawRgb.b));
            float chroma = (maxRgb - minRgb) / max(maxRgb, 0.05);
            gunMetalMask = saturate(smoothstep(0.18, 0.76, glossMask) * (1.0 - chroma * 0.72));
            metallic = lerp(0.08, 0.84, gunMetalMask);
            roughness = saturate(lerp(0.76, 0.24, glossMask));
        }
        float railEdgeCurv = saturate(geomCurv * 2.6) * gunMetalMask;
        roughness = saturate(roughness - railEdgeCurv * 0.08);

        // Crisp Sobel micro-normal relief on 1P weapon diffuse (screws, knurling, Picatinny ribs, stamped roll-marks!)
        float gunSobelAo = 1.0;
        N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Tex, duv2Tex, i.uv, gDiffuseTex, gAnisoWrap, centerTexLuma, 2.35, 1.0, gunSobelAo);

        // Sprint 46 + 64: Deep mechanical cavity AO + cool parkerized dark gunmetal + brushed-steel bevel edge-wear!
        float specCav = hasSpecTex ? lerp(0.58, 1.12, sp.g) : lerp(0.46, 1.06, smoothstep(0.05, 0.58, texLuma));
        cavityAo = specCav * lerp(0.72, 1.04, N.y * 0.5 + 0.5) * gunSobelAo;
        float3 neutralGun = dot(albedo, float3(0.299, 0.587, 0.114)) * float3(0.88, 0.94, 1.05);
        albedo = lerp(albedo, neutralGun, gunMetalMask * 0.38);
        albedo = pow(max(albedo, 0.0), 1.06) * lerp(0.82, 1.06, glossMask);
        albedo += float3(0.042, 0.046, 0.054) * (railEdgeCurv + (hasSpecTex ? smoothstep(0.56, 0.90, sp.r) * 0.45 : 0.0));
    }
)HLSL" R"HLSL(    else if (!isDebrisChunk && isOpaquePbr && !isPainted)
    {
        // M2 MaterialClass & *_s Specular/Gloss calibration across vehicles, props, buildings & foliage
        if (matClass == 1u)
        {
            roughness = clamp((hasSpecTex ? lerp(0.92, 0.56, sp.b) : 0.84) * roughScale, 0.54, 0.96);
            metallic  = hasSpecTex ? clamp(max(metalScale, sp.r * 0.16), 0.0, 0.22) : clamp(metalScale, 0.0, 0.22);
        }
        else if (matClass == 2u)
        {
            roughness = clamp((hasSpecTex ? lerp(0.72, 0.20, sp.b) : 0.36) * roughScale, 0.16, 0.78);
            metallic  = hasSpecTex ? clamp(lerp(0.18, 0.88, smoothstep(0.22, 0.78, sp.r)) * max(metalScale, 0.55), 0.12, 0.92)
                                   : clamp(max(metalScale, 0.72), 0.35, 0.92);
        }
        else if (matClass == 3u)
        {
            roughness = clamp((hasSpecTex ? lerp(0.42, 0.10, sp.b) : 0.18) * roughScale, 0.08, 0.46);
            metallic  = hasSpecTex ? clamp(lerp(0.10, 0.55, sp.r) * max(metalScale, 0.45), 0.06, 0.75)
                                   : clamp(max(metalScale, 0.30), 0.10, 0.78);
        }
        else if (matClass == 4u)
        {
            roughness = clamp((hasSpecTex ? lerp(0.88, 0.60, sp.b) : 0.76) * roughScale, 0.52, 0.94);
            metallic  = 0.02;
        }
        else if (matClass == 7u || matClass == 8u)
        {
            roughness = clamp((hasSpecTex ? lerp(0.95, 0.62, sp.b) : 0.86) * roughScale, 0.58, 0.96);
            metallic  = hasSpecTex ? clamp(sp.r * 0.05, 0.0, 0.06) : 0.02;
        }
        else if (hasSpecTex)
        {
            roughness = clamp(gMatParams.x * lerp(1.15, 0.32, sp.b) * roughScale, 0.14, 0.96);
            metallic  = clamp(max(metallic, metalScale) * lerp(0.45, 1.25, sp.r), 0.0, 0.92);
        }
    }

    // Sprint 9 + 32 + 33: High-frequency procedural PBR micro-detail (masonry/concrete world-space triplanar
    //   for buildings/walls/roads; UV-locked brushed metal for vehicles/aircraft/weapons; leaf-vein micro-detail for palms!)
    bool isFoliageLeaf = (!isGunmetalWeapon && gMatParams.z > 0.05 && flags < 0.15 && !cutoutUsesDetailAlpha);
    float isFoliage = isFoliageLeaf ? 1.0 : 0.0;
    float isMetalSurf = isGunmetalWeapon ? 1.0 : (isDebrisChunk ? 0.0 : (smoothstep(0.20, 0.35, metallic) * (1.0 - isFoliage)));
    float4 worldMicro = ComputeMicroDetailNormal(i.worldPos, N, 7.2, lerp(1.05, 0.22, isFoliage));
    if (isFoliageLeaf)
    {
        // Sprint 33: Crisp palm frond leaf-vein micro-detail + waxy tropical sheen roughness!
        float folFade = 1.0 - smoothstep(14.0, 58.0, camDist);
        float folAo = 1.0;
        N = SynthesizeAlbedoMicroNormal(N, dp1Pos, dp2Pos, duv1Tex, duv2Tex, i.uv, gDiffuseTex, gAnisoWrap, centerTexLuma, 2.15, folFade, folAo);
        cavityAo *= lerp(1.0, folAo, 0.80);
        float veinRib = sin(i.uv.x * 52.0 + i.uv.y * 16.0) * 0.5 + 0.5;
        roughness = saturate(lerp(0.42, 0.56, veinRib) + worldMicro.w * 0.35);
        metallic = 0.02;
        // Subtle organic frond height/tip vibrancy (sunlit crown tips pop cleanly against Pacific sky!)
        float crownLift = saturate(max(0.0, i.localPos.y) / 9.0);
        albedo *= lerp(float3(0.92, 0.96, 0.90), float3(1.08, 1.12, 0.96), crownLift * 0.65 + veinRib * 0.35 * folFade);
    }
    else if (isTcArms)
    {
        // Sleeves and gloves have their weave in their own picture
        roughness = clamp(roughScale, 0.55, 0.96);
        metallic = 0.0;
        glossMask = 0.1;
    }
    else if (!isAutoClearcoat && !isPainted)
    {
        N = normalize(lerp(worldMicro.xyz, uvMetalMicro.xyz, isMetalSurf));
        float microRoughDelta = lerp(worldMicro.w, uvMetalMicro.w, isMetalSurf);
        roughness = saturate(roughness + microRoughDelta * lerp(0.95, 0.52, isMetalSurf));
    }
    else if (!isPainted)
    {
        // Keep automotive clearcoat mirror-smooth with ultra-subtle metallic flake beneath the lacquer
        N = normalize(lerp(N, uvMetalMicro.xyz, 0.14));
    }

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);
    float3 H = normalize(sunDir + V);

    float ndotl = saturate(dot(N, sunDir));
    float shadow = SampleShadowCSM(i.worldPos, geomN, gShadowMap, gShadowSamp);
    shadow *= EvaluateCloudShadow(i.worldPos, sunDir, gCamPosTime.w);

    float wrapDiffuse = saturate((dot(N, sunDir) + 0.22) / 1.22);
    float diffuseTerm = lerp(ndotl, wrapDiffuse, isFoliageLeaf ? 0.62 : ((!isGunmetalWeapon && gMatParams.z > 0.05) ? 0.45 : 0.10));

    float ndoth = saturate(dot(N, H));
    float ndotv = saturate(dot(N, V));
    float fresnel = pow(max(1.0 - ndotv, 0.0), 4.0);
    float3 reflDir = reflect(-V, N);
    float3 skyEnv = ComputeSkyGradient(reflDir);

    // Sprint 33: Lush Emerald-Gold Subsurface Sun Translucency & Sky-Ambient Bounce on Sunlit Palms & Foliage!
    float3 foliageSss = float3(0.0, 0.0, 0.0);
    if (isFoliageLeaf)
    {
        float backTrans = pow(saturate(dot(-V, sunDir)), 2.8);
        float sideTrans = saturate(dot(-N, sunDir) * 0.65 + 0.35) * 0.32;
        float greenBias = saturate((rawRgb.g - min(rawRgb.r, rawRgb.b)) * 2.2 + 0.30);
        float3 sssLeafTint = lerp(float3(1.12, 0.88, 0.38), float3(0.86, 1.18, 0.34), greenBias);
        float sssMask = (backTrans * 0.92 + sideTrans * 0.28) * (0.24 + 0.76 * shadow);
        foliageSss = albedo * sssLeafTint * sunLin * gSunDirIntensity.w * sssMask;
        // Soft sky-ambient upward canopy bounce so shaded undersides stay rich lush emerald
        foliageSss += albedo * ComputeHemisphereAmbient(lerp(N, float3(0.0, 1.0, 0.0), 0.50)) * (0.18 * cavityAo);
    }

    float3 direct;
)HLSL" R"HLSL(    float3 envRefl;
    if (isHotVehicle)
    {
        // Sprint 32: True Trowbridge-Reitz GGX Microfacet Specular + Dual-Lobe Automotive Clearcoat!
        // Ground-aware reflection hemisphere: upper reflects sky gradient, lower reflects dark earth/asphalt (NEVER baby-blue undersides!)
        float3 groundEnv = SrgbToLinear(gSkyHorizon.rgb) * float3(0.08, 0.075, 0.062) * (0.45 + 0.55 * shadow);
        float3 vehSkyEnv = lerp(groundEnv, skyEnv * 0.72, smoothstep(-0.04, 0.22, reflDir.y));

        float3 vehF0 = isAutoClearcoat
            ? lerp(float3(0.04, 0.04, 0.04), albedo, metallic)
            : lerp(float3(0.04, 0.04, 0.04), max(albedo, float3(0.05, 0.052, 0.056)), metallic);
        float D = D_GGX(ndoth, roughness);
        float G = G_SmithGGX(max(ndotv, 0.001), max(ndotl, 0.001), roughness);
        float3 F = F_Schlick(saturate(dot(H, V)), vehF0);
        float3 ggxSpec = min((D * G * F) / max(4.0 * max(ndotv, 0.001) * max(ndotl, 0.001), 0.001), float3(6.5, 6.5, 6.5));
        float3 specContrib = ggxSpec * ndotl * shadow;

        // Dual-lobe dielectric lacquer clearcoat for K.I.T.T. & glossy painted automotive metal:
        // Keeps base jet-black paint deep & rich while catching crisp sky/horizon contours & razor-sharp sun highlights!
        float3 coatSpecContrib = float3(0.0, 0.0, 0.0);
        float3 coatEnvContrib  = float3(0.0, 0.0, 0.0);
        if (vehClearcoat > 0.01)
        {
            float3 coatN = normalize(lerp(N, geomN, 0.82));
            float coatNdoth = saturate(dot(coatN, H));
            float coatNdotv = saturate(dot(coatN, V));
            float coatNdotl = saturate(dot(coatN, sunDir));
            float Dc = D_GGX(coatNdoth, 0.055);
            float Gc = G_SmithGGX(max(coatNdotv, 0.001), max(coatNdotl, 0.001), 0.055);
            float Fc = F_Schlick(saturate(dot(H, V)), float3(0.04, 0.04, 0.04)).r;
            float coatBrdf = min((Dc * Gc * Fc) / max(4.0 * max(coatNdotv, 0.001) * max(coatNdotl, 0.001), 0.001), 10.0);
            coatSpecContrib = float3(1.0, 1.0, 1.0) * (coatBrdf * vehClearcoat * coatNdotl * shadow);

            float3 coatReflDir = reflect(-V, coatN);
            float3 coatGround = float3(0.018, 0.020, 0.024) * (0.45 + 0.55 * shadow);
            float3 coatSkyRaw = ComputeSkyGradient(coatReflDir) * 0.44;
            float3 coatEnv = lerp(coatGround, coatSkyRaw, smoothstep(-0.04, 0.18, coatReflDir.y));
            float horizonBand = exp(-abs(coatReflDir.y - 0.04) * 20.0) * (0.30 + 0.45 * shadow);
            coatEnv += SrgbToLinear(gSkyHorizon.rgb) * (horizonBand * 0.34);
            float coatEnvF = clamp(F_Schlick(coatNdotv, float3(0.04, 0.04, 0.04)).r, 0.04, 0.42);
            coatEnvContrib = coatEnv * (coatEnvF * vehClearcoat) * lerp(0.55, 1.0, cavityAo);
        }

        // Physically weighted IBL sky/ground hemisphere reflection (matte CARC stays grounded; bare-steel edge-wear & aviation gleam!)
        float3 skySpec = EvaluateSkyIBL(reflDir, N, roughness) * 0.65;
        float3 vehIbl = lerp(vehSkyEnv, skySpec, smoothstep(-0.04, 0.22, reflDir.y) * 0.65);
        float3 envBrdf = EnvBRDFApprox(vehF0, roughness, ndotv);
        float envGain = isAviation ? 0.92 : (isAutoClearcoat ? 0.42 : 0.62);
        envRefl = vehIbl * envBrdf * envGain * cavityAo + coatEnvContrib;

        float3 kD = (1.0 - F) * (1.0 - metallic * 0.72);
        direct = sunLin * gSunDirIntensity.w * (albedo * kD * diffuseTerm * shadow * cavityAo + specContrib + coatSpecContrib);
    }
    else if (isOwnPictures)
    {
        float3 ownF0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
        float3 ownF = F_Schlick(saturate(dot(H, V)), ownF0);
        float3 glint = min(D_GGX(ndoth, roughness) * G_SmithGGX(max(ndotv, 0.001), max(ndotl, 0.001), roughness) * ownF
                           / max(4.0 * max(ndotv, 0.001) * max(ndotl, 0.001), 0.001), float3(6.0, 6.0, 6.0));
        direct = sunLin * gSunDirIntensity.w * ndotl * shadow * (albedo * (1.0 - ownF) * (1.0 - metallic) * lerp(0.5, 1.0, cavityAo) + glint * 2.0 * cavityAo);
        envRefl = EvaluateSkyIBL(reflDir, N, roughness) * EnvBRDFApprox(ownF0, roughness, ndotv) * 0.62 * cavityAo;
    }
    else
    {
        float microRoughDelta = lerp(worldMicro.w, uvMetalMicro.w, isMetalSurf);
        float specPower = lerp(isGunmetalWeapon ? 260.0 : 240.0, 14.0, roughness);
        float specScale = lerp(0.18, isGunmetalWeapon ? 1.65 : 1.42, metallic) * lerp(0.68, 1.38, glossMask) * saturate(1.0 - microRoughDelta * 1.15);
        if (isTcArms) specScale *= 0.22; // cloth
        float spec = pow(ndoth, specPower) * specScale * ndotl * shadow;
        if (isGunmetalWeapon)
        {
            // Secondary machined-steel satin sheen lobe along barrels, rails & receivers
            float satinPower = lerp(38.0, 10.0, roughness);
            spec += pow(ndoth, satinPower) * (0.24 * metallic + 0.09 * glossMask) * ndotl * shadow;
        }

        float clearcoatSpec = pow(ndoth, 320.0) * (isGunmetalWeapon ? 0.52 : 0.45) * isMetalSurf * ndotl * shadow;
        float3 propF0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
        float3 skySpecIbl = EvaluateSkyIBL(reflDir, N, roughness) * 0.65;
        if (isGunmetalWeapon)
        {
            // Physically tinted F0 reflection so dark blued steel & olive-drab keep rich dark gunmetal tone (never baby-blue chrome!)
            float3 gunF0 = lerp(float3(0.04, 0.04, 0.04), max(albedo, float3(0.055, 0.060, 0.070)), metallic);
            float3 gunBrdf = EnvBRDFApprox(gunF0, roughness, ndotv);
            envRefl = skySpecIbl * gunBrdf * 0.68 * cavityAo;
            // Subtle cool sky-hemisphere machined-edge grazing rim
            float steelRim = pow(max(1.0 - ndotv, 0.0), 3.6) * (0.35 + 0.65 * glossMask) * (1.0 - roughness * 0.48);
            envRefl += lerp(albedo, SrgbToLinear(gSkyHorizon.rgb), 0.42) * (0.13 * steelRim) * cavityAo;
        }
        else if (isDebrisChunk)
        {
            // Physically tinted dark oxidized reflection so scorched shrapnel never reflects bright baby-blue sky!
            float3 debF0 = lerp(float3(0.03, 0.03, 0.03), max(albedo, float3(0.04, 0.04, 0.045)), metallic);
            envRefl = skySpecIbl * EnvBRDFApprox(debF0, roughness, ndotv) * 0.45 * cavityAo;
        }
        else
        {
            float3 propBrdf = EnvBRDFApprox(propF0, roughness, ndotv);
            float reflGain = isFoliageLeaf ? 0.08 : isTcArms ? 0.25
                           : (matClass == 3u ? 1.12
                           : (matClass == 2u ? 1.05
                           : (matClass == 1u ? 0.42 : 0.72)));
            envRefl = skySpecIbl * propBrdf * reflGain * cavityAo;
            if (matClass == 3u)
            {
                float coatF = 0.04 + 0.96 * pow(max(1.0 - ndotv, 0.0), 5.0);
                envRefl += skySpecIbl * (coatF * 0.45) * cavityAo;
            }
        }

        if (!isGunmetalWeapon && !isDebrisChunk && (matClass == 2u || matClass == 3u))
        {
            float Dp = D_GGX(ndoth, roughness);
            float Gp = G_SmithGGX(max(ndotv, 0.001), max(ndotl, 0.001), roughness);
            float3 Fp = F_Schlick(saturate(dot(H, V)), propF0);
            float3 ggxProp = min((Dp * Gp * Fp) / max(4.0 * max(ndotv, 0.001) * max(ndotl, 0.001), 0.001), float3(6.0, 6.0, 6.0));
            float3 kDp = (1.0 - Fp) * (1.0 - metallic * 0.72);
            float3 coatSpecP = float3(0.0, 0.0, 0.0);
            if (matClass == 3u)
            {
                float Dcp = D_GGX(ndoth, 0.08);
                float Gcp = G_SmithGGX(max(ndotv, 0.001), max(ndotl, 0.001), 0.08);
                float Fcp = F_Schlick(saturate(dot(H, V)), float3(0.04, 0.04, 0.04)).r;
                coatSpecP = float3(1.0, 1.0, 1.0) * min((Dcp * Gcp * Fcp) / max(4.0 * max(ndotv, 0.001) * max(ndotl, 0.001), 0.001), 8.0) * ndotl * shadow;
            }
            direct = sunLin * gSunDirIntensity.w * (albedo * kDp * diffuseTerm * shadow * cavityAo + ggxProp * ndotl * shadow + coatSpecP);
        }
        else
        {
            float diffMetalDamp = isGunmetalWeapon ? (1.0 - metallic * 0.24) : (1.0 - metallic * 0.45);
            float3 specTint = isGunmetalWeapon ? lerp(float3(0.95, 0.96, 1.0), max(albedo, float3(0.24, 0.26, 0.30)), metallic * 0.65)
                                               : lerp(float3(1,1,1), albedo, metallic);
            direct = sunLin * gSunDirIntensity.w * (albedo * diffMetalDamp * diffuseTerm * shadow * cavityAo
                   + specTint * spec + float3(1,1,1) * clearcoatSpec);
        }
    }
    float3 ambient = albedo * ComputeHemisphereAmbient(N) * cavityAo * (isOwnPictures ? 1.0 - metallic : 1.0);
    float3 dynLights = EvaluateDynamicPointLights(i.worldPos, N, V, albedo, roughness, metallic) * (isGunmetalWeapon ? 1.35 : 1.0);

    if (B3On())
    {
        float4 baked = B3BakedOn(i, N);
        if (isWorldGlass || isCockpitGlass)
        {
            // Glass: the dirt on it is lit like paint, the rest only mirrors
            B3Surface g = B3MakeSurface(i.worldPos, N, V, albedo, 0.0, 0.08, 1.0, shadow, baked, 0u);
            float dirt = isCockpitGlass ? min(tex.a * 0.28, 0.16) : saturate(tex.a) * 0.35;
            float back = 0.04 + 0.96 * pow(max(1.0 - ndotv, 0.0), 5.0);
            float3 seen = B3Mirror(i.worldPos, N, reflDir, 0.06) * back;
            float cover = saturate(dirt + back * 0.6);
            return float4(B3Fog(((B3Light(g) + B3Flashes(g)) * dirt + seen) / max(cover, 0.02), i.worldPos), cover);
        }
        uint kind = isFoliageLeaf ? 3u : ((isGunmetalWeapon || isTcArms) ? 2u : 0u);
        float3 lit = B3Lit(i.worldPos, N, V, albedo, metallic, roughness, cavityAo, shadow, baked, kind);
        return float4(B3Fog(lit, i.worldPos), 1.0);
    }
    float3 finalCol = direct + ambient + envRefl + dynLights + foliageSss;
    // Mode 3: Translucent world glass / canopy; Mode 6: Crystal-clear 1P cockpit canopy glass
    float outAlpha = 1.0;
    if (isCockpitGlass)
    {
        outAlpha = saturate(min(tex.a * 0.28, 0.16) + fresnel * 0.15);
    }
    else if (isWorldGlass)
    {
        outAlpha = saturate(max(tex.a, 0.25 + fresnel * 0.55));
    }

    if (gThermalParams.x > 0.5)
    {
        float shade = 0.55 + 0.45 * saturate(dot(N, V));
        float albLuma = dot(albedo, float3(0.299, 0.587, 0.114));
        float irDist = length(i.worldPos - gCamPosTime.xyz);
        if (isHotVehicle)
        {
            // Active vehicle hull & hot engine compartment (~1.65x), or scorching burning wreck/afterburner (~2.35x)
            float baseHeat = isBurningVeh
                ? (2.05 + 0.55 * shade)
                : (1.38 + 0.48 * shade + 0.22 * metallic + vehDamage * 0.45);
            float irAtten = lerp(1.0, 0.84, saturate((irDist - 250.0) / 1400.0));
            float tVeh = baseHeat * irAtten;
            return float4(tVeh, tVeh, tVeh, outAlpha);
        }
        if (isCockpitGlass || isWorldGlass)
        {
            float tGlass = 0.14 + 0.08 * fresnel;
            return float4(tGlass, tGlass, tGlass, outAlpha);
        }
        if (isGunmetalWeapon)
        {
            // Through the infrared sight of a gun the gun itself is as cold as its surroundings
            float tGun = gThermalParams.x > 2.5 ? 0.02 + 0.10 * albLuma : clamp(0.68 + 0.25 * shade + 0.12 * metallic, 0.45, 1.15);
            return float4(tGun, tGun, tGun, 1.0);
        }
        if (isDebrisChunk)
        {
            float tDebris = clamp(0.16 + albLuma * 0.14 + ndotl * shadow * 0.08 + debrisHeat * 2.45, 0.13, 3.20);
            return float4(tDebris, tDebris, tDebris, 1.0);
        }
        // Cold concrete buildings, foliage & 1P cockpit interior frame stay cool low-contrast charcoal (0.14..0.38)
        float tCold = clamp(0.14 + albLuma * 0.15 + ndotl * shadow * 0.08 + saturate(dot(dynLights, float3(0.30, 0.59, 0.11))) * 0.42, 0.12, 0.38);
        float irFog = saturate((irDist - 180.0) / 1600.0) * 0.32;
        tCold = lerp(tCold, 0.17, irFog);
        // An infrared sight shows the surroundings in more contrast than the camera of an aircraft
        if (gThermalParams.x > 2.5) tCold = (0.16 + 0.75 * albLuma) * shade;
        return float4(tCold, tCold, tCold, outAlpha);
    }

    finalCol = ApplyAtmosphericFog(finalCol, i.worldPos);
    return float4(finalCol, outAlpha);
}
)HLSL" R"HLSL(
// R2.3: Dedicated matte alpha-blended decal overlay shader (dirt/crack/road decals without mirror-glass Fresnel!)
float4 MeshDecalPS(StaticVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    bool hasDetailTex = (gMatExtra2.x > 0.5);
    bool cutoutUsesDetailAlpha = (gMatExtra2.y > 0.5);
    float4 tex = gDiffuseTex.Sample(gAnisoWrap, i.uv);
    if (hasDetailTex || i.detailInfo.z > 0.5)
    {
        float4 det = gDetailTex.Sample(gAnisoWrap, i.detailInfo.xy);
        tex.rgb = saturate(tex.rgb * (det.rgb * 1.25));
        if (cutoutUsesDetailAlpha)
        {
            tex.a = det.a;
        }
    }

    float alpha = saturate(tex.a * gColorTint.a);
    clip(alpha - 0.015);

    float3 rawN = normalize(i.normal);
    float3 N = isFrontFace ? rawN : -rawN;
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunRad = SrgbToLinear(gSunColor.rgb) * gSunDirIntensity.w;
    float  ndotl = saturate(dot(N, sunDir));
    float  shadow = SampleShadowCSM(i.worldPos, N, gShadowMap, gShadowSamp);
    float3 skyAmb = ComputeHemisphereAmbient(N) * 0.85;

    float3 albedo = SrgbToLinear(tex.rgb * i.tint.rgb * gColorTint.rgb);
    if (B3On())
    {
        B3Surface s = B3MakeSurface(i.worldPos, N, normalize(gCamPosTime.xyz - i.worldPos), albedo, 0.0, 0.85, 1.0, shadow, B3BakedOn(i, N), 0u);
        return float4(B3Fog(B3Light(s) + B3Flashes(s), i.worldPos), alpha);
    }
    float3 lit = albedo * (sunRad * ndotl * shadow * 0.65 + skyAmb);

    if (gThermalParams.x > 0.5)
    {
        float albLuma = dot(albedo, float3(0.299, 0.587, 0.114));
        float tDecal = clamp(0.14 + albLuma * 0.14 + ndotl * shadow * 0.08, 0.12, 0.36);
        return float4(tDecal, tDecal, tDecal, alpha);
    }

    lit = ApplyAtmosphericFog(lit, i.worldPos);
    return float4(lit, alpha);
}
)HLSL";

// ============================================================================
// 5. GPU-Instanced 4,000-10,000 Animated 3D Soldiers + Real Normal Mapping + 3-CSM
// ============================================================================
inline constexpr const char* kSoldierBody = R"HLSL(
Texture2D<float4>      gSoldierTex       : register(t0);
Texture2D<float4>      gSoldierNormal    : register(t1);
Texture2DArray<float>  gShadowMap        : register(t2);
Texture2D<float4>      gSoldierSpec      : register(t3);
Texture2D<float4>      gSoldierMask      : register(t8);
Texture2DArray<float4> gSoldierCamoArray : register(t9);
struct BoneMatSoldier { float4 r0; float4 r1; float4 r2; float4 r3; };
StructuredBuffer<BoneMatSoldier> gBonePalette : register(t5);
StructuredBuffer<uint4> gSoldierSkinMeta : register(t6);
SamplerState           gAnisoWrap  : register(s0);
SamplerComparisonState gShadowSamp : register(s2);
SamplerState           gLinearWrap : register(s3);

struct SoldierVSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 tangent : TANGENT;

    float4 instPosYaw  : INST_POS_YAW;
    uint   instFlags   : INST_FLAGS;
    float  instPhase   : INST_PHASE;
    float  instPitch   : INST_PITCH;
    float  instHpFrac  : INST_HP;

    uint4  boneIndices : BONEINDICES;
    float4 boneWeights : BONEWEIGHTS;
};

void ApplyGpuSkinning4BoneSoldier(
    uint palOfs,
    uint boneCnt,
    uint4 boneIdx,
    float4 boneW,
    inout float3 pos,
    inout float3 nrm)
{
    if (boneCnt == 0u || palOfs == 0xFFFFFFFFu) return;
    float wSum = boneW.x + boneW.y + boneW.z + boneW.w;
    if (wSum <= 1e-5) return;
    float4 w = boneW / wSum;

    BoneMatSoldier b0 = gBonePalette[palOfs + min(boneIdx.x, boneCnt - 1u)];
    BoneMatSoldier b1 = gBonePalette[palOfs + min(boneIdx.y, boneCnt - 1u)];
    BoneMatSoldier b2 = gBonePalette[palOfs + min(boneIdx.z, boneCnt - 1u)];
    BoneMatSoldier b3 = gBonePalette[palOfs + min(boneIdx.w, boneCnt - 1u)];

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
    float snLen2 = dot(sn, sn);
    nrm = (snLen2 > 1e-8) ? (sn * rsqrt(snLen2)) : nrm;
}

struct SoldierVSOut
{
    float4 pos       : SV_POSITION;
    float3 worldPos  : TEXCOORD0;
    float3 normal    : TEXCOORD1;
    float2 uv        : TEXCOORD2;
    float4 info      : TEXCOORD3; // x = partId, y = team, z = muzzleFlash, w = hitFlash
    float4 yawLocal  : TEXCOORD4; // x = instYaw, y = posedLocalY, z = restLocalY, w = restLocalXZRad
    nointerpolation uint camoMeta : TEXCOORD5; // (slice + 1) into gSoldierCamoArray, 0 = none; highest bit = dead
    float2 uv1       : TEXCOORD6; // people of TC maps, see PackCornerColor
    float3 corner    : TEXCOORD7;
};

void UnpackSoldierFlags(
    uint flags,
    out float team,
    out float firing,
    out float hitFlash,
    out float deadFlag,
    out float crouched,
    out float swimming,
    out float deathFall,
    out float moveAmp,
    out float isProne,
    out float isAiming,
    out float strafeNorm,
    out float aimBlend)
{
    team      = float(flags & 3u);
    firing    = ((flags & 16u) != 0u) ? 1.0 : 0.0;
    hitFlash  = ((flags & 32u) != 0u) ? 1.0 : 0.0;
    deadFlag  = ((flags & 64u) != 0u) ? 1.0 : 0.0;
    crouched  = ((flags & 128u) != 0u) ? 1.0 : 0.0;
    swimming  = ((flags & 32768u) != 0u) ? 1.0 : 0.0;
    moveAmp   = float((flags >> 24) & 255u) / 255.0;
    if (deadFlag > 0.5)
    {
        deathFall  = float((flags >> 16) & 255u) / 255.0;
        if (deathFall < 0.05) deathFall = 1.0;
        isProne    = 0.0;
        isAiming   = 0.0;
        strafeNorm = 0.0;
        aimBlend   = 0.0;
    }
    else
    {
        deathFall  = 0.0;
        isProne    = ((flags & 65536u) != 0u) ? 1.0 : 0.0;
        isAiming   = ((flags & 131072u) != 0u) ? 1.0 : 0.0;
        strafeNorm = clamp((float((flags >> 18) & 7u) - 3.0) / 3.0, -1.0, 1.0);
        aimBlend   = float((flags >> 21) & 7u) / 7.0;
    }
}

float3 SoldierRotX(float3 v, float rad)
{
    float c = cos(rad);
    float s = sin(rad);
    return float3(v.x, v.y * c - v.z * s, v.y * s + v.z * c);
}

float3 SoldierRotY(float3 v, float rad)
{
    float c = cos(rad);
    float s = sin(rad);
    return float3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

void AnimateSoldierVertex(
    inout float3 p,
    inout float3 n,
    float2 uv,
    float partId,
    float4 instPosYaw,
    uint instFlags,
    float phase,
    float pitchOrMuzzle,
    bool isRealMesh,
    bool hasGpuSkinning,
    out float outTeam,
    out float outMuzzle,
    out float outHit)
{
    float firing, deadFlag, crouched, swimming, deathFall, moveAmp;
    float isProne, isAiming, strafeNorm, aimBlend;
    UnpackSoldierFlags(
        instFlags, outTeam, firing, outHit, deadFlag, crouched, swimming,
        deathFall, moveAmp, isProne, isAiming, strafeNorm, aimBlend);

    float isSwim = (swimming > 0.5 && deadFlag < 0.5) ? 1.0 : 0.0;
    if (isSwim > 0.5)
    {
        crouched = 0.0;
        isProne  = 0.0;
        isAiming = 0.0;
        aimBlend = 0.0;
    }
    if (isProne > 0.5)
    {
        crouched = 0.0;
    }

    // pitchOrMuzzle is the flash only while firing; otherwise it is the aim pitch
    float muzzle = (firing < 0.5 || deadFlag > 0.5 || isSwim > 0.5) ? 0.0 : saturate(max(firing, pitchOrMuzzle));
    outMuzzle = muzzle * (1.0 - deathFall);

    if (!hasGpuSkinning)
    {
    // Effective aim blend: respects smooth 3-bit aimBlend (0=High-Ready UP .. 1=Level Aim)
    // and elevates gently if actively aiming/firing.
    float effAim = saturate(max(aimBlend, max(isAiming * 0.25, outMuzzle * 0.85)));

    uint kitId = (instFlags >> 12) & 7u;
    bool isAT = (kitId == 2u);
    float aliveLand = (deadFlag < 0.5 && deathFall < 0.1 && isSwim < 0.5) ? 1.0 : 0.0;
    float kneelMask = aliveLand * crouched * (1.0 - isProne);
    float proneMask = aliveLand * isProne;
    float standOrKneel = aliveLand * (1.0 - isProne);

    // Preserve rest-pose coordinates for smooth, tear-free anatomical blending across all stages
    float3 p0 = p;

    // ------------------------------------------------------------------------
    // Stage 0: Legacy baked weapon suppression & stance-synced muzzle flash star
    // ------------------------------------------------------------------------
    bool isMuzzleStar = (isRealMesh && partId > 6.5) || (!isRealMesh && partId > 5.5 && partId < 6.5);
    if ((isRealMesh && partId > 5.5 && partId < 6.5) || (!isRealMesh && partId > 4.5 && partId < 5.5 && uv.x > 0.5))
    {
        p = float3(0.0, 1.25, 0.0);
    }
    else if (isMuzzleStar)
    {
        float3 origPivot = isRealMesh ? float3(0.14, 1.31, 0.80) : float3(0.14, 1.33, 0.78);
        float3 muzzlePivot = isAT ? float3(0.19, 1.42, 0.74) : float3(0.13, 1.30, 0.84);
        if (kneelMask > 0.5)
        {
            muzzlePivot = isAT ? float3(0.19, 1.06, 0.80) : float3(0.13, 0.94, 0.90);
        }
        else if (proneMask > 0.5)
        {
            muzzlePivot = isAT ? float3(0.14, 0.30, 0.86) : float3(0.09, 0.26, 0.94);
        }

        // Sprint 24: Draw compact, crisp muzzle flash ONLY when firing while aimed down-range & not swimming!
        if (outMuzzle < 0.05 || aimBlend < 0.55 || deathFall > 0.25 || deadFlag > 0.5 || isSwim > 0.5)
        {
            p = muzzlePivot;
        }
        else
        {
            float3 rel = p - origPivot;
            float s = 0.36 + outMuzzle * 0.42;
            float spin = phase * 23.0 + instPosYaw.x * 3.7 + instPosYaw.z * 2.1;
            float cs = cos(spin), sn = sin(spin);
            float2 rxy = float2(rel.x * cs - rel.y * sn, rel.x * sn + rel.y * cs);
            p = muzzlePivot + float3(rxy, rel.z) * s;
        }

        float mYaw = instPosYaw.w;
        float mCy = cos(mYaw);
        float mSy = sin(mYaw);
        p = float3(p.x * mCy + p.z * mSy, p.y, -p.x * mSy + p.z * mCy) + instPosYaw.xyz;
        n = normalize(float3(n.x * mCy + n.z * mSy, n.y, -n.x * mSy + n.z * mCy));
        return;
    }

    // ------------------------------------------------------------------------
    // Stage 1: Humanistic Arms (High-Ready Port-Arms Carry <-> Shouldered Aim)
    //   Real TC2 .skinnedmesh vertices are cleanly pre-tagged in v.tangent.w (4=L arm, 5=R arm)
    //   and pre-folded into a forward two-handed combat rifle hold by normalize_and_pose_tc2_soldier.
    //   Strictly key off partId ONLY (never match torso/leg partIds 0/2/3!) and apply clean
    //   relative pitch/offset deltas so zero thigh/hip polygons ever tear or over-rotate!
    // ------------------------------------------------------------------------
    float isLeftArm  = (partId > 3.5 && partId < 4.5) ? 1.0 : 0.0;
    float isRightArm = (partId > 4.5 && partId < 5.5) ? 1.0 : 0.0;
    float isArmAny   = max(isLeftArm, isRightArm);
    float sprintMask = smoothstep(0.55, 0.92, moveAmp) * (1.0 - kneelMask) * (1.0 - proneMask) * aliveLand;
    float sprintCarry = sprintMask * (1.0 - effAim * 0.85);

    if (isRealMesh)
    {
        if (isArmAny > 0.5 && standOrKneel > 0.5)
        {
            float side = (isRightArm > 0.5) ? 1.0 : -1.0;
            float3 sh = float3(side * 0.20, 1.40, 0.04);
            float3 rel = p - sh;
            float armDist = length(rel);
            float jointW = smoothstep(0.03, 0.15, armDist);
            float foreW  = smoothstep(0.16, 0.42, armDist);

            // Relative deltas from the loader's pre-posed forward combat rifle hold:
            //   aimPitch   (effAim=1): level combat aim (0.0 rifle, -0.18 AT shoulder launcher)
            //   carryPitch (effAim=0): high-ready port arms, blending into crisp TC cross-chest sprint carry!
            float carryPitch = (side > 0.0) ? (isAT ? -0.05 : 0.16) : (isAT ? -0.22 : -0.34);
            float sprintPitch = (side > 0.0) ? (isAT ? -0.04 : 0.22) : (isAT ? -0.18 : -0.20);
            float baseCarryP = lerp(carryPitch, sprintPitch, sprintCarry);
            float aimPitch   = isAT ? -0.18 : 0.0;
            float pitchRad   = lerp(baseCarryP, aimPitch, effAim);
            float pump       = sin(phase) * (0.06 + 0.12 * sprintCarry) * moveAmp * (1.0 - effAim * 0.80);
            pitchRad        += pump * ((side > 0.0) ? 0.85 : -0.85) - outMuzzle * 0.06 * effAim;

            float crossChestYaw = (side > 0.0 ? -0.32 : -0.24) * sprintCarry - strafeNorm * 0.07 * effAim;
            float3 rotRel = SoldierRotY(SoldierRotX(rel, pitchRad), crossChestYaw);
            float3 rotN   = SoldierRotY(SoldierRotX(n,   pitchRad), crossChestYaw);

            float3 carryHandOfs = (side > 0.0)
                ? (isAT ? float3( 0.02,  0.02, -0.02) : float3( 0.02, -0.04, -0.03))
                : (isAT ? float3( 0.03,  0.04, -0.02) : float3( 0.04,  0.05, -0.03));
            float3 aimHandOfs = (side > 0.0)
                ? (isAT ? float3( 0.03,  0.05, -0.03) : float3( 0.00,  0.00,  0.00))
                : (isAT ? float3( 0.04,  0.05, -0.01) : float3( 0.00,  0.00,  0.00));

            rotRel += lerp(carryHandOfs, aimHandOfs, effAim) * foreW;

            p = sh + lerp(rel, rotRel, jointW);
            n = normalize(lerp(n, rotN, jointW));
            p.z -= outMuzzle * 0.045 * effAim * jointW;
        }
        else if (isArmAny > 0.5 && isSwim > 0.5)
        {
            float3 sh = float3(0.0, 1.36, 0.05);
            float armAng = sin(phase * 1.15 + ((isRightArm > 0.5) ? 3.14159 : 0.0)) * 0.36 - 0.18;
            p = sh + SoldierRotX(p - sh, armAng);
            n = normalize(SoldierRotX(n, armAng));
        }
    }
    else
    {
        // Procedural fallback articulated soldier arms
        if (isArmAny > 0.5 && deadFlag < 0.5 && deathFall < 0.15 && proneMask < 0.5)
        {
            float3 sh = float3(0.0, 1.38, 0.04);
            float armAng = 0.0;
            if (isSwim > 0.5)
            {
                armAng = sin(phase * 1.15 + ((isRightArm > 0.5) ? 3.14159 : 0.0)) * 0.36 - 0.18;
            }
            else
            {
                float carryAng = (isRightArm > 0.5) ? 0.24 : -0.14;
                armAng = lerp(carryAng, 0.0, effAim) + sin(phase) * 0.09 * moveAmp * (1.0 - effAim * 0.8) - outMuzzle * 0.09 * effAim;
            }
            p = sh + SoldierRotX(p - sh, armAng);
            n = normalize(SoldierRotX(n, armAng));
            if (isSwim < 0.5)
            {
                p.z -= outMuzzle * 0.045 * effAim;
            }
        }
    }

    // ------------------------------------------------------------------------
    // Stage 2: Upper-Body Bladed Stance, Breathing, Head Sight Lean & Hit Flinch
    // ------------------------------------------------------------------------
)HLSL" R"HLSL(
    float upperW = max(smoothstep(0.86, 1.12, p0.y), isArmAny);
    // Gate headW strictly to partId == 1 (head/helmet) so shoulders/arms are never lifted!
    float headW  = (partId > 0.5 && partId < 1.5) ? 1.0 : 0.0;

    if (standOrKneel > 0.5)
    {
        // Subtle idle chest breathing when stationary
        float breath = sin(gCamPosTime.w * 1.9 + instPosYaw.x * 1.7 + instPosYaw.z * 1.3) * 0.008 * (1.0 - moveAmp * 0.7);
        p.y += breath * smoothstep(1.00, 1.38, p0.y);

        // Bladed shooting torso (~11 deg right shoulder back when aiming) + rhythmic sprint shoulder counter-twist
        float torsoOnlyW = upperW * (1.0 - headW) * (1.0 - max(isLeftArm, isRightArm) * 0.65);
        float torsoYaw = (0.19 * effAim + sin(phase) * (0.055 + 0.085 * sprintMask) * moveAmp * (1.0 - effAim * 0.72) - strafeNorm * 0.14 * effAim) * torsoOnlyW;
        if (abs(torsoYaw) > 0.001)
        {
            p = SoldierRotY(p, torsoYaw);
            n = normalize(SoldierRotY(n, torsoYaw));
        }

        // Subtle head cheek-weld lean toward sights when aiming + sprint forward gaze compensation
        if (headW > 0.01)
        {
            if (sprintMask > 0.01)
            {
                float3 neckSprint = float3(0.0, 1.50, 0.0);
                p = neckSprint + SoldierRotX(p - neckSprint, -0.13 * sprintMask * headW);
                n = normalize(SoldierRotX(n, -0.13 * sprintMask * headW));
            }
            if (effAim > 0.01)
            {
                p.x += 0.022 * effAim * headW;
                p.z += 0.025 * effAim * headW;
                p.y -= 0.015 * effAim * headW;
            }
        }

        // Physical upper-body hit flinch (replaces legacy neon-red spirit glow!) + athletic tactical sprint lean + strafe shoulder-tuck
        float flinchPitch = -0.11 * outHit;
        float runLean = (0.09 * moveAmp + 0.17 * sprintMask) * (1.0 - kneelMask * 0.5);
        float upperPitch = (flinchPitch + runLean) * upperW;
        float strafeBank = -strafeNorm * 0.055 * upperW * (1.0 - sprintMask * 0.5);
        if (abs(upperPitch) > 0.001 || abs(strafeBank) > 0.001)
        {
            float3 waistPivot = float3(0.0, 0.94, 0.0);
            float3 relW = SoldierRotX(p - waistPivot, upperPitch);
            float3 nW   = SoldierRotX(n, upperPitch);
            float cb = cos(strafeBank), sb = sin(strafeBank);
            p = waistPivot + float3(relW.x * cb - relW.y * sb, relW.x * sb + relW.y * cb, relW.z);
            n = normalize(float3(nW.x * cb - nW.y * sb, nW.x * sb + nW.y * cb, nW.z));
        }
    }

    // ------------------------------------------------------------------------
    // Stage 3: Legs — True One-Knee Tactical Kneel OR Natural Stride + Upper/Lower Split Strafe
    // ------------------------------------------------------------------------
    bool isLeftLeg  = (partId > 1.5 && partId < 2.5) && (isArmAny < 0.5);
    bool isRightLeg = (partId > 2.5 && partId < 3.5) && (isArmAny < 0.5);
    float legMask = (1.0 - smoothstep(0.68, 0.92, p0.y)) * (1.0 - isArmAny);
    float hipDrop = 0.0;

    if (kneelMask > 0.5)
    {
        // True One-Knee Tactical Kneel (ZERO vertical pancake squashing, seamless pelvis-to-thigh weld!)
        // Upper torso & ALL arms/hands keep 1:1 proportions, dropped cleanly -0.36m with ~8 deg forward tactical lean.
        float crouchStride = sin(phase) * 0.16 * moveAmp;
        if ((p0.y >= 0.88 && !isLeftLeg && !isRightLeg) || isArmAny > 0.5)
        {
            p.y -= 0.36;
            p.z += 0.02;
            float3 kHip = float3(0.0, 0.52, 0.02);
            p = kHip + SoldierRotX(p - kHip, 0.14);
            n = normalize(SoldierRotX(n, 0.14));
        }
        else if (isLeftLeg || (p0.y < 0.88 && p0.x < 0.0))
        {
            // Left thigh steps forward (+Z), knee bent ~90 deg, left boot planted flat on ground!
            float tThigh = saturate((p0.y - 0.46) / 0.42);
            if (p0.y >= 0.46)
            {
                float3 kneePos = float3(-0.12, 0.46, 0.36 + crouchStride * 0.35);
                float3 hipPos  = float3(-0.11, 0.52, 0.02);
                float3 origCenter = float3(-0.11, p0.y, 0.0);
                float3 localOfs = p - origCenter;
                float bendAng = -1.35 * smoothstep(0.88, 0.56, p0.y);
                float3 rotOfs = SoldierRotX(localOfs, bendAng);
                p = lerp(kneePos, hipPos, tThigh) + rotOfs;
                n = normalize(SoldierRotX(n, bendAng));
            }
            else
            {
                // Vertical left shin & planted foot directly beneath forward left knee
                p.x -= 0.01;
                p.z += 0.36 + crouchStride * 0.35;
            }
        }
        else if (isRightLeg || (p0.y < 0.88 && p0.x >= 0.0))
        {
            // Right thigh drops vertically to ground-resting right knee (y ~ 0.09m),
            // right shin/boot tucks cleanly backward along -Z!
            float3 rKnee = float3(0.12, 0.09, -0.02 - crouchStride * 0.25);
            if (p0.y >= 0.46)
            {
                float tThigh = saturate((p0.y - 0.46) / 0.42);
                p.y = lerp(rKnee.y, 0.52, tThigh);
                p.z += lerp(-0.02, 0.02, tThigh) - crouchStride * 0.25 * (1.0 - tThigh);
            }
            else
            {
                float3 origKnee = float3(0.11, 0.46, 0.0);
                float3 rel = p - origKnee;
                p = rKnee + SoldierRotX(rel, 1.48);
                n = normalize(SoldierRotX(n, 1.48));
            }
        }
    }
    else if (proneMask < 0.5)
    {
        // Narrow TC2 bind-pose A-frame leg spread slightly on standing/walking real soldiers for natural athletic gait
        if (isRealMesh && aliveLand > 0.5 && crouched < 0.5 && isArmAny < 0.5)
        {
            p.x *= lerp(1.0, 0.74, smoothstep(0.86, 0.10, p0.y));
        }

        // Standing / Walking / Sprinting / Swimming 2-segment articulated leg stride (hip swing + trailing knee flexion!)
        float rawStride = (isSwim > 0.5)
            ? (sin(phase * 1.45) * 0.38 * (1.0 - deathFall))
            : (sin(phase) * ((isRealMesh ? 0.56 : 0.62) + 0.26 * sprintMask) * moveAmp * (1.0 - deathFall));
        float stride = isRealMesh ? (rawStride * legMask) : rawStride;
        float kneeWRun = smoothstep(0.54, 0.34, p0.y) * (1.0 - deathFall);
        float kneeFlexL = (isSwim > 0.5) ? 0.0 : (max(0.0, cos(phase)) * (0.48 + 0.38 * sprintMask) * moveAmp * kneeWRun);
        float kneeFlexR = (isSwim > 0.5) ? 0.0 : (max(0.0, -cos(phase)) * (0.48 + 0.38 * sprintMask) * moveAmp * kneeWRun);
        hipDrop = (isSwim > 0.5) ? 0.0 : (0.88 * (1.0 - cos(rawStride * 0.85)));

        if (isLeftLeg)
        {
            float3 kneeP = float3(-0.11, 0.48, 0.0);
            p = kneeP + SoldierRotX(p - kneeP, kneeFlexL);
            n = normalize(SoldierRotX(n, kneeFlexL));
            float3 hip = float3(-0.11, 0.88, 0.0);
            p = hip + SoldierRotX(p - hip, stride);
            n = normalize(SoldierRotX(n, stride));
        }
        else if (isRightLeg)
        {
            float3 kneeP = float3(0.11, 0.48, 0.0);
            p = kneeP + SoldierRotX(p - kneeP, kneeFlexR);
            n = normalize(SoldierRotX(n, kneeFlexR));
            float3 hip = float3(0.11, 0.88, 0.0);
            p = hip + SoldierRotX(p - hip, -stride);
            n = normalize(SoldierRotX(n, -stride));
        }

        float bob = (isSwim > 0.5)
            ? (sin(phase * 0.65) * 0.04)
            : (abs(cos(phase)) * (0.024 + 0.014 * sprintMask) * moveAmp * (1.0 - deathFall) * upperW);
        p.y += bob - hipDrop;
    }

    // Stage 3b: True Upper/Lower-Body Split Strafe-Shooting!
    // Rotates ONLY pelvis & legs (y < 0.95m, smooth waist blend 0.84..1.08m, strictly excluding arms/hands!)
    // along travel yaw while upper torso, head, arms & 3P weapon stay locked straight onto instPosYaw.w!
    if (standOrKneel > 0.5 && abs(strafeNorm) > 0.05)
    {
        float lowerYaw = clamp(strafeNorm * 0.85, -0.82, 0.82);
        float lowerBodyW = (1.0 - smoothstep(0.84, 1.08, p0.y)) * (1.0 - isArmAny);
        float splitAng = lowerYaw * lowerBodyW;
        if (abs(splitAng) > 0.001)
        {
            p = SoldierRotY(p, splitAng);
            n = normalize(SoldierRotY(n, splitAng));
        }
    }

    // ------------------------------------------------------------------------
    // Stage 4: True Full Prone Sniping / LMG / Cover (isProne == 1 && !isSwim)
    // ------------------------------------------------------------------------
    if (proneMask > 0.5)
    {
        float3 hipOrig = float3(0.0, 0.88, 0.0);
        float3 hipProne = float3(0.0, 0.13, -0.22);

        if (isArmAny > 0.5)
        {
            // Direct prone arm pose anchored at the prone shoulder:
            // Elbows prop down cleanly onto the ground (y ~ 0.10..0.18m) while hands reach forward
            // toward (+/-0.10, 0.24, +0.55) gripping the prone M95/M249 rifle! NEVER sticks upward!
            float side = (isRightArm > 0.5) ? 1.0 : -1.0;
            float3 sh0 = float3(side * 0.20, 1.40, 0.04);
            float3 shProne = hipProne + SoldierRotX(sh0 - hipOrig, 1.32);
            float3 seamP = hipProne + SoldierRotX(p0 - hipOrig, 1.32);
            float3 seamN = normalize(SoldierRotX(n, 1.32));

            float3 rel = p0 - sh0;
            float armDist = length(rel);
            float jointW = smoothstep(0.02, 0.14, armDist);
            float foreW  = smoothstep(0.16, 0.44, armDist);

            // Swing arm forward along +Z (matching Sprint 23 horizontal aim calibration, tilted slightly down toward elbows)
            float swingAng = isRealMesh ? -1.06 : 0.0;
            float3 armFwd = SoldierRotX(rel, swingAng);
            float3 armN   = normalize(SoldierRotX(n, swingAng));

            // Guide elbows down & hands cleanly inward to grip the prone rifle receiver/handguard
            if (side > 0.0)
            {
                armFwd += float3(-0.08, -0.02, -0.10) * foreW;
            }
            else
            {
                armFwd += float3(0.24, -0.01, -0.02) * foreW;
            }
            armFwd.z -= outMuzzle * 0.032 * jointW;

            float3 posedP = shProne + armFwd;
            posedP.y = clamp(posedP.y, 0.06, 0.29);
            p = lerp(seamP, posedP, jointW);
            n = normalize(lerp(seamN, armN, jointW));
        }
        else
        {
            float3 rel = p - hipOrig;

            // Smooth angle transition: legs lie flat backward (+1.50 rad), chest props up slightly (+1.32 rad)
            float bodyTilt = lerp(1.50, 1.32, smoothstep(0.75, 1.05, p0.y));
            float3 rp = SoldierRotX(rel, bodyTilt);
            float3 rn = SoldierRotX(n, bodyTilt);
            p = hipProne + rp;
            n = normalize(rn);

            // Natural slight V-splay of extended prone legs so boots rest realistically on ground
            if (p0.y < 0.85)
            {
                float legFrac = smoothstep(0.85, 0.05, p0.y);
                float legSide = (p0.x >= 0.0) ? 1.0 : -1.0;
                float crawlShift = sin(phase * 0.9 + legSide * 1.57) * 0.05 * moveAmp * legFrac;
                p.x += legSide * 0.11 * legFrac;
                p.z += crawlShift;
                p.y = max(p.y, 0.05);
            }

            // Lift head/helmet cleanly UP around neck pivot so prone soldier sights straight down-range (+Z)!
            if (headW > 0.01)
            {
                float3 neckProne = hipProne + SoldierRotX(float3(0.0, 0.62, 0.0), 1.32);
                float liftAng = -1.16 * headW;
                p = neckProne + SoldierRotX(p - neckProne, liftAng);
                n = normalize(SoldierRotX(n, liftAng));
                p.y -= 0.02 * headW;
            }
        }
    }

    // Ground contact bias (omitted when prone or dead so prone soldiers never sink underground)
    p.y -= 0.04 * (1.0 - deathFall) * (1.0 - proneMask);

    // Sprint 56+57: True Multi-Joint Articulated Havok/TC Ragdoll (Flailing Arms, Buckling/Splayed Knees,
)HLSL" R"HLSL(
    // Arching Spine, Lolling Head & Unique Sprawled Settle — ZERO stiff statue planks!)
    if (deadFlag > 0.5)
    {
        uint  deathMode = (instFlags >> 8) & 7u;
        float sideSign  = ((instFlags & 2048u) != 0u) ? -1.0 : 1.0;
        float d = smoothstep(0.0, 1.0, deathFall);
        float dSnap = pow(max(deathFall, 0.0001), 0.50);
        bool isBlast = (deathMode == 7u || abs(pitchOrMuzzle) > 0.08 || abs(phase) > 0.08);

        float seed1 = sin(instPosYaw.w * 17.31 + float(deathMode) * 4.73);
        float seed2 = cos(instPosYaw.w * 29.17 - sideSign * 2.81);
        float seed3 = sin(instPosYaw.w * 43.73 + float(deathMode) * 1.97 + sideSign * 3.14);
        float flailKick = sin(saturate(deathFall / 0.72) * 3.14159);
        float gndBounce = sin(saturate((deathFall - 0.62) / 0.38) * 3.14159);
        float limp = isBlast ? 1.0 : smoothstep(0.0, 0.78, deathFall);
        float tumbleZ = (abs(phase) > 0.01) ? phase : (pitchOrMuzzle * 0.65);
        float airPhase = pitchOrMuzzle * 1.35 + tumbleZ * 1.15;
        float blastMotion = isBlast ? saturate((abs(pitchOrMuzzle) + abs(tumbleZ)) * 0.45) : 0.0;

        float isLLeg = (partId > 1.5 && partId < 2.5) ? 1.0 : 0.0;
        float isRLeg = (partId > 2.5 && partId < 3.5) ? 1.0 : 0.0;

        // Stage A: Articulated 2-Segment Legs (Knee Buckle + Hip Splay & Outward Boot/Ankle Flop!)
        if (isLLeg > 0.5 || isRLeg > 0.5)
        {
            float legSide = (isRLeg > 0.5) ? 1.0 : -1.0;
            float legSeed = (isRLeg > 0.5) ? seed1 : -seed2;
            float hipW   = smoothstep(0.90, 0.68, p0.y);
            float kneeW  = smoothstep(0.54, 0.32, p0.y);
            float ankleW = smoothstep(0.24, 0.06, p0.y);
            float3 hipP   = float3(legSide * 0.10, 0.90, 0.0);
            float3 kneeP  = float3(legSide * 0.10, 0.48, 0.0);
            float3 ankleP = float3(legSide * 0.10, 0.14, 0.0);

            float bootRoll = legSide * (0.34 + 0.28 * abs(seed3)) * limp * ankleW;
            p = ankleP + SoldierRotY(p - ankleP, bootRoll);
            n = normalize(SoldierRotY(n, bootRoll));

            float baseKnee = (deathMode == 4u) ? (1.10 + 0.30 * legSeed)
                           : ((deathMode == 6u && legSide * sideSign < 0.0) ? (1.02 + 0.26 * abs(seed2))
                           : ((legSide * seed1 > 0.0) ? (0.90 + 0.34 * abs(seed2)) : (0.28 + 0.32 * abs(seed3))));
            float blastKnee = 0.65 + 0.65 * sin(airPhase * 1.38 + legSide * 1.92 + seed1);
            float kneeAng = lerp(baseKnee * limp + 0.44 * flailKick + 0.14 * gndBounce, blastKnee, blastMotion) * kneeW;
            p = kneeP + SoldierRotX(p - kneeP, kneeAng);
            n = normalize(SoldierRotX(n, kneeAng));

            float hipPitch = lerp((-0.28 + 0.50 * legSeed) * limp - 0.36 * flailKick * (legSide * sideSign > 0.0 ? 1.0 : 0.22),
                                  0.72 * sin(airPhase * 1.18 + legSide * 2.4), blastMotion) * hipW;
            float hipSplay = legSide * (0.22 + 0.26 * abs(legSeed) + 0.20 * flailKick + 0.24 * blastMotion) * limp * hipW;
            float hipTwist = legSide * (0.20 + 0.28 * abs(seed2)) * limp * hipW;
            float3 hRel = SoldierRotX(SoldierRotY(p - hipP, hipTwist), hipPitch);
            float3 hN   = SoldierRotX(SoldierRotY(n, hipTwist), hipPitch);
            float cs = cos(hipSplay), ss = sin(hipSplay);
            p = hipP + float3(hRel.x * cs - hRel.y * ss, hRel.x * ss + hRel.y * cs, hRel.z);
            n = normalize(float3(hN.x * cs - hN.y * ss, hN.x * ss + hN.y * cs, hN.z));
        }

        // Stage B: Articulated 3-Zone Arms (Shoulder Flail + Crooked Elbows + Limp Wrist Drape!)
        if (isLeftArm > 0.5 || isRightArm > 0.5)
        {
            float armSide = (isRightArm > 0.5) ? 1.0 : -1.0;
            float armSeed = (isRightArm > 0.5) ? seed2 : seed3;
            float3 shP = float3(armSide * 0.19, 1.43, -0.01);
            float3 rel = p - shP;
            float armDist = length(rel);
            float shW = smoothstep(0.04, 0.18, armDist);
            float elW = smoothstep(0.20, 0.36, armDist);
            float wrW = smoothstep(0.36, 0.50, armDist);

            float unposeYaw = armSide * (-0.94 - 0.38 * abs(armSeed)) * limp;
            float armAbduct = armSide * (0.72 + 0.60 * (0.5 + 0.5 * armSeed) + 0.48 * flailKick + 0.20 * gndBounce) * limp;
            float armPitch  = (-0.56 + 0.98 * armSeed - 0.58 * flailKick + 0.18 * gndBounce) * limp;
            if (deathMode == 6u && armSide * sideSign < 0.0)
            {
                armAbduct = armSide * (0.28 + 0.42 * flailKick) * limp;
                armPitch  = (-0.82 - 0.35 * flailKick) * limp;
            }
            if (isBlast)
            {
                unposeYaw = armSide * (-1.08 + 0.48 * cos(airPhase * 1.42 + armSide * 1.7));
                armAbduct = armSide * (1.08 + 0.68 * sin(airPhase * 1.68 + armSide * 2.1 + seed1));
                armPitch  = 0.98 * cos(airPhase * 1.58 - armSide * 1.3 + seed2);
            }
            float3 tA = SoldierRotX(SoldierRotY(rel, unposeYaw), armPitch);
            float3 tN = SoldierRotX(SoldierRotY(n,   unposeYaw), armPitch);
            float ca = cos(armAbduct), sa = sin(armAbduct);
            float3 posedA = float3(tA.x * ca - tA.y * sa, tA.x * sa + tA.y * ca, tA.z);
            float3 posedN = float3(tN.x * ca - tN.y * sa, tN.x * sa + tN.y * ca, tN.z);

            float elbowAng = (0.56 + 0.54 * abs(armSeed) + 0.40 * flailKick + 0.16 * gndBounce) * limp * elW;
            if (isBlast) elbowAng = (0.64 + 0.58 * sin(airPhase * 1.95 + armSide * 2.7)) * elW;
            float3 elPivot = normalize(posedA + float3(armSide * 0.01, -0.01, 0.01)) * 0.24;
            float3 elRel = posedA - elPivot;
            float ce = cos(-armSide * elbowAng * 0.55), se = sin(-armSide * elbowAng * 0.55);
            elRel = SoldierRotX(float3(elRel.x * ce - elRel.y * se, elRel.x * se + elRel.y * ce, elRel.z), elbowAng);
            posedN = SoldierRotX(float3(posedN.x * ce - posedN.y * se, posedN.x * se + posedN.y * ce, posedN.z), elbowAng);
            posedA = elPivot + elRel;

            float wristAng = (0.35 + 0.30 * seed1 + 0.25 * gndBounce) * limp * wrW;
            float3 wrPivot = normalize(posedA + float3(0.0, -0.01, 0.01)) * 0.42;
            posedA = wrPivot + SoldierRotX(posedA - wrPivot, wristAng);
            posedN = SoldierRotX(posedN, wristAng);

            p = shP + lerp(rel, posedA, shW);
            n = normalize(lerp(n, posedN, shW));
        }

        // Stage C: Articulated Spine Arch/Twist & Loose Head/Neck Loll
        if (p0.y > 0.92)
        {
            float spineW = smoothstep(0.92, 1.34, p0.y);
            float3 waistP = float3(0.0, 0.96, 0.0);
            float spineArch = (deathMode == 1u ? 0.28 : -0.26) * flailKick;
            if (isBlast) spineArch = 0.36 * sin(airPhase * 1.2 + seed1);
            float spineTwist = (seed2 * 0.24 + sideSign * 0.14) * limp * spineW;
            p = waistP + SoldierRotY(SoldierRotX(p - waistP, spineArch * spineW), spineTwist);
            n = normalize(SoldierRotY(SoldierRotX(n, spineArch * spineW), spineTwist));
        }
        if (headW > 0.01)
        {
            float3 neckP = float3(0.0, 1.52, 0.0);
            float headSnapX = (deathMode == 4u ? -0.72 : -0.44) * dSnap * (1.0 - 0.35 * d) + 0.18 * gndBounce;
            if (isBlast) headSnapX = 0.58 * sin(airPhase * 1.8 + seed3);
            float headLollZ = (sideSign * 0.26 + seed1 * 0.38) * limp * headW;
            float headTurnY = (seed2 * 0.48) * limp * headW;
            float3 hR = SoldierRotY(SoldierRotX(p - neckP, headSnapX * headW), headTurnY);
            float3 hN = SoldierRotY(SoldierRotX(n, headSnapX * headW), headTurnY);
            float ch = cos(headLollZ), sh = sin(headLollZ);
            p = neckP + float3(hR.x * ch - hR.y * sh, hR.x * sh + hR.y * ch, hR.z);
            n = normalize(float3(hN.x * ch - hN.y * sh, hN.x * sh + hN.y * ch, hN.z));
        }

        // Stage D: Whole-Body Directional Collapse / Prone Flip-Back / 3D Blast Tumble
)HLSL" R"HLSL(
        if (isBlast)
        {
            float3 pivot = float3(0.0, 0.88, 0.0);
            float3 rel = p - pivot;
            float3 rp = SoldierRotX(rel, pitchOrMuzzle);
            float3 rn = SoldierRotX(n, pitchOrMuzzle);
            float cr = cos(tumbleZ), sr = sin(tumbleZ);
            p = pivot + float3(rp.x * cr - rp.y * sr, rp.x * sr + rp.y * cr, rp.z);
            p.y = max(p.y, 0.09);
            n = normalize(float3(rn.x * cr - rn.y * sr, rn.x * sr + rn.y * cr, rn.z));
        }
        else if (deathMode == 5u)
        {
            float3 hipOrig  = float3(0.0, 0.92, 0.0);
            float3 hipProne = float3(0.0, 0.20, -0.25);
            p = hipProne + SoldierRotX(p - hipOrig, 1.46);
            n = normalize(SoldierRotX(n, 1.46));

            float3 flipPivot = float3(0.0, 0.23, -0.20);
            float limbLag = (isLeftArm > 0.5 || isRightArm > 0.5 || isLLeg > 0.5 || isRLeg > 0.5) ? 0.14 : 0.0;
            float dFlip = smoothstep(limbLag, 1.0, deathFall);
            float flipRoll = sideSign * dFlip * 3.08;
            float hopArc = sin(d * 3.14159);
            float3 rel = SoldierRotX(p - flipPivot, -0.38 * hopArc);
            float3 rn  = SoldierRotX(n, -0.38 * hopArc);
            float cr = cos(flipRoll), sr = sin(flipRoll);
            p = flipPivot + float3(rel.x * cr - rel.y * sr, rel.x * sr + rel.y * cr, rel.z);
            n = normalize(float3(rn.x * cr - rn.y * sr, rn.x * sr + rn.y * cr, rn.z));
            p.y = max(p.y + 0.26 * hopArc, 0.085);
            p.z -= 0.24 * d;
        }
        else if (deathMode == 6u)
        {
            float3 hipOrig  = float3(0.0, 0.92, 0.0);
            float3 hipProne = float3(0.0, 0.20, -0.25);
            p = hipProne + SoldierRotX(p - hipOrig, 1.46);
            n = normalize(SoldierRotX(n, 1.46));

            float3 rollPivot = float3(0.0, 0.22, -0.20);
            float limbLag = (isLeftArm > 0.5 || isRightArm > 0.5) ? 0.12 : 0.0;
            float dRoll = smoothstep(limbLag, 1.0, deathFall);
            float rollAng = sideSign * dRoll * 2.32;
            float hopArc = sin(d * 3.14159);
            float3 rel = p - rollPivot;
            float cr = cos(rollAng), sr = sin(rollAng);
            p = rollPivot + float3(rel.x * cr - rel.y * sr, rel.x * sr + rel.y * cr, rel.z);
            n = normalize(float3(n.x * cr - n.y * sr, n.x * sr + n.y * cr, n.z));
            p.x += sideSign * 0.34 * d;
            p.y = max(p.y + 0.18 * hopArc, 0.085);
        }
        else if (deathMode == 1u)
        {
            float ang = d * 1.52;
            p = SoldierRotX(p, ang);
            n = normalize(SoldierRotX(n, ang));
            p.y = max(p.y + 0.11 * d, 0.08);
            p.z += 0.14 * d;
        }
        else if (deathMode == 2u || deathMode == 3u)
        {
            float dirS = (deathMode == 2u) ? 1.0 : -1.0;
            float angZ = dirS * d * 1.50;
            float twistY = -dirS * d * 0.38;
            float3 tp = SoldierRotY(p, twistY);
            float3 tn = SoldierRotY(n, twistY);
            float cz = cos(angZ), sz = sin(angZ);
            p = float3(tp.x * cz - tp.y * sz, tp.x * sz + tp.y * cz, tp.z);
            n = normalize(float3(tn.x * cz - tn.y * sz, tn.x * sz + tn.y * cz, tn.z));
            p.y = max(p.y + 0.12 * d, 0.08);
        }
        else if (deathMode == 4u)
        {
            float kneeDrop = smoothstep(0.0, 0.40, deathFall);
            p.y *= lerp(1.0, 0.68, kneeDrop * (1.0 - d * 0.45));
            float ang = -d * 1.52;
            p = SoldierRotX(p, ang);
            n = normalize(SoldierRotX(n, ang));
            p.y = max(p.y + 0.12 * d, 0.08);
        }
        else
        {
            float ang = -d * 1.52;
            p = SoldierRotX(p, ang);
            n = normalize(SoldierRotX(n, ang));
            p.y = max(p.y + 0.12 * d, 0.08);
            p.z -= 0.18 * d;
        }

        if (!isBlast && deathFall > 0.62)
        {
            float settleW = smoothstep(0.62, 1.0, deathFall);
            if (isLeftArm > 0.5 || isRightArm > 0.5 || headW > 0.01)
            {
                p.y = lerp(p.y, clamp(p.y, 0.08, 0.23), settleW * 0.68);
            }
            p.y = max(p.y, 0.075);
        }
    }
    } // end if (!hasGpuSkinning)

    float yaw = instPosYaw.w;
    float cy = cos(yaw);
    float sy = sin(yaw);
    float3 wp = float3(p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy) + instPosYaw.xyz;
    float3 wn = normalize(float3(n.x * cy + n.z * sy, n.y, -n.x * sy + n.z * cy));

    p = wp;
    n = wn;
}

SoldierVSOut SoldierVS(SoldierVSIn v, uint instId : SV_InstanceID)
)HLSL" R"HLSL({
    float3 p = v.pos;
    float3 n = normalize(v.normal);
    float restLocalY = v.pos.y;
    float restLocalR = length(v.pos.xz);
    bool isRealMesh = (gMatParams.w > 0.5);
    float partId = v.tangent.w;
    bool hasGpuSkinning = false;
    uint camoMeta = 0u;
    if (gMatExtra2.z > 1.5 || gSkinParams.z != 0u)
    {
        uint4 meta = gSoldierSkinMeta[asuint(gMatExtra2.w) + instId];
        camoMeta = meta.w >> 8;
        if (gMatExtra2.z > 1.5 && meta.x != 0xFFFFFFFFu && meta.z > 0u)
        {
            hasGpuSkinning = true;
            ApplyGpuSkinning4BoneSoldier(meta.x, meta.z, v.boneIndices, v.boneWeights, p, n);
        }
    }
    else if (gMatExtra2.z > 0.5)
    {
        hasGpuSkinning = true;
        ApplyGpuSkinning4BoneSoldier(gSkinParams.x, max(gSkinParams.y, 1u), v.boneIndices, v.boneWeights, p, n);
    }
    float team, muzzle, hit;
    AnimateSoldierVertex(p, n, v.uv, partId, v.instPosYaw, v.instFlags, v.instPhase, v.instPitch, isRealMesh, hasGpuSkinning, team, muzzle, hit);

    SoldierVSOut o;
    o.worldPos = p;
    o.normal = n;
    o.uv = v.uv;
    o.info = float4(partId, team, muzzle, hit);
    o.yawLocal = float4(v.instPosYaw.w, p.y - v.instPosYaw.y, restLocalY, restLocalR);
    o.camoMeta = camoMeta | ((v.instFlags & 64u) << 25);
    uint corner = (uint)max(v.tangent.z, 0.0);
    o.uv1 = v.tangent.xy;
    o.corner = float3(corner & 255u, (corner >> 8) & 255u, corner >> 16) / 255.0;
    o.pos = mul(float4(p, 1.0), gViewProj);
    return o;
}

float4 SoldierShadowVS(SoldierVSIn v, uint instId : SV_InstanceID) : SV_POSITION
{
    float3 p = v.pos;
    float3 n = normalize(v.normal);
    bool isRealMesh = (gMatParams.w > 0.5);
    float partId = v.tangent.w;
    if ((isRealMesh && partId > 5.5) || (!isRealMesh && partId > 5.5 && partId < 6.5))
    {
        return float4(0, 0, -10, 1);
    }
    bool hasGpuSkinning = false;
    if (gMatExtra2.z > 1.5)
    {
        uint4 meta = gSoldierSkinMeta[asuint(gMatExtra2.w) + instId];
        if (meta.x != 0xFFFFFFFFu && meta.z > 0u)
        {
            hasGpuSkinning = true;
            ApplyGpuSkinning4BoneSoldier(meta.x, meta.z, v.boneIndices, v.boneWeights, p, n);
        }
    }
    else if (gMatExtra2.z > 0.5)
    {
        hasGpuSkinning = true;
        ApplyGpuSkinning4BoneSoldier(gSkinParams.x, max(gSkinParams.y, 1u), v.boneIndices, v.boneWeights, p, n);
    }
    float team, muzzle, hit;
    AnimateSoldierVertex(p, n, v.uv, partId, v.instPosYaw, v.instFlags, v.instPhase, v.instPitch, isRealMesh, hasGpuSkinning, team, muzzle, hit);
    return mul(float4(p, 1.0), gShadowViewProj);
}
)HLSL" R"HLSL(
float4 SoldierPS(SoldierVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float partId  = i.info.x;
    float team    = i.info.y;
    float muzzle  = i.info.z;
    float hit     = i.info.w;
    float instYaw = i.yawLocal.x;
    float posedY  = i.yawLocal.y;
    float restY   = i.yawLocal.z;
    bool isRealMesh = (gMatParams.w > 0.5);

    // Gradient-safe texture, specular, mask, camo array, derivatives, normal map & tactical fabric weave micro-detail before varying returns
    float4 tex = gSoldierTex.Sample(gAnisoWrap, i.uv);
    float4 solMaskRaw = gSoldierMask.Sample(gAnisoWrap, i.uv);
    float camoTileScale = (gMatExtra2.x > 0.1) ? gMatExtra2.x : 14.0;
    uint camoSlicePlus1 = i.camoMeta & 0xFFFFu;
    float4 solCamoSample = gSoldierCamoArray.Sample(gAnisoWrap, float3(i.uv * camoTileScale, float(max(camoSlicePlus1, 1u) - 1u)));
    float4 solSpecRaw = gSoldierSpec.Sample(gAnisoWrap, i.uv);
    float3 solSp = (gMatTexFlags.y > 0.5) ? float3(solSpecRaw.r, 1.0, solSpecRaw.r) : solSpecRaw.rgb;
    bool hasSolSpec = (gMatTexFlags.x > 0.5);
    float3 dp1Sol = ddx(i.worldPos);
    float3 dp2Sol = ddy(i.worldPos);
    float2 duv1Sol = ddx(i.uv);
    float2 duv2Sol = ddy(i.uv);
    float texLumaSol = dot(tex.rgb, float3(0.299, 0.587, 0.114));
    float3 geomN = normalize(i.normal);
    if (!isFrontFace) geomN = -geomN;
    bool isObjSpaceNormal = (gMatParams.y > 0.5);
    float hasSolNorm = (gMatPbrExtra.w > 0.5) ? gMatTexFlags.z : 1.0;
    float solNormMode = (gMatPbrExtra.w > 0.5) ? gMatPbrExtra.w : 1.0;
    float4 ngTS = SampleNormalAndGlossEx(geomN, i.worldPos, i.uv, gSoldierNormal, gAnisoWrap, (isRealMesh && !isObjSpaceNormal) ? 0.95 : 0.0, hasSolNorm, solNormMode);
    float4 nmRaw = gSoldierNormal.Sample(gAnisoWrap, i.uv);
    float4 fabricMicro = ComputeUvMicroDetail(geomN, i.worldPos, i.uv, float2(72.0, 72.0), 0.56, 0.78);

    if ((isRealMesh && partId > 6.5) || (!isRealMesh && partId > 5.5 && partId < 6.5))
    {
        if (muzzle < 0.05 || B3On()) // TC levels have their own flashes
        {
            clip(-1.0);
        }
        if (gThermalParams.x > 0.5)
        {
            return float4(4.8, 4.8, 4.8, 1.0);
        }
        // Sprint 24: Crisp, compact realistic barrel-tip muzzle flash (not a blinding sun!)
        return float4(3.6, 2.2, 0.7, 1.0);
    }

    float3 N = ngTS.xyz;
    float glossMask = hasSolSpec ? solSp.b : ngTS.w;
    if (isRealMesh && isObjSpaceNormal)
    {
        // TC2 *_b_os.dds object-space normal map: transform by instance yaw & blend safely with animated geomN
        float3 osN = nmRaw.xyz * 2.0 - 1.0;
        float lenSq = dot(osN, osN);
        if (lenSq > 0.08)
        {
            osN = normalize(osN);
            float cy = cos(instYaw);
            float sy = sin(instYaw);
            float3 wOsN = normalize(float3(osN.x * cy + osN.z * sy, osN.y, -osN.x * sy + osN.z * cy));
            // Align hemisphere safely in case of model-space Z flip, preserving crisp cloth fold relief
            float align = dot(wOsN, geomN);
            float3 safeOsN = (align < -0.15) ? normalize(float3(-wOsN.x, wOsN.y, -wOsN.z)) : wOsN;
            float blendW = smoothstep(-0.1, 0.35, dot(safeOsN, geomN)) * 0.62;
            N = normalize(lerp(geomN, safeOsN, blendW));
            if (!hasSolSpec) glossMask = nmRaw.a;
        }
    }
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float camDistSol = length(i.worldPos - gCamPosTime.xyz);

    bool isTeam1 = (team < 1.5);
    bool isRealRifle = (isRealMesh && partId > 5.5 && partId < 6.5);
    float3 accentCol = isTeam1 ? float3(0.18, 0.68, 0.98) : float3(0.95, 0.24, 0.16);
    float3 albedoSrgb = float3(0.5, 0.5, 0.5);

    if (isRealMesh)
    {
        if (gMatParams.z > 0.01)
        {
            clip(tex.a - gMatParams.z);
        }
        albedoSrgb = tex.rgb * gColorTint.rgb;
        if (!isRealRifle)
        {
            if (camoSlicePlus1 > 0u)
            {
                if (gMatExtra2.x > 0.1)
                {
                    float mAlpha = 0.0;
                    if (gMatExtra2.y > 0.5)
                    {
                        mAlpha = solMaskRaw.a;
                    }
                    else
                    {
                        float cMax = max(albedoSrgb.r, max(albedoSrgb.g, albedoSrgb.b));
                        float cMin = min(albedoSrgb.r, min(albedoSrgb.g, albedoSrgb.b));
                        float sat  = (cMax - cMin) / max(cMax, 0.001);
                        mAlpha = (1.0 - smoothstep(0.08, 0.22, sat)) * smoothstep(0.10, 0.26, cMax) * 0.70;
                    }
                    if (mAlpha > 0.02)
                    {
                        float lum = dot(albedoSrgb, float3(0.299, 0.587, 0.114));
                        float3 camoLit = saturate(solCamoSample.rgb * lerp(0.55, 1.45, lum));
                        albedoSrgb = lerp(albedoSrgb, camoLit, saturate(mAlpha));
                    }
                }
            }
            else
            {
                float cMax = max(albedoSrgb.r, max(albedoSrgb.g, albedoSrgb.b));
                float cMin = min(albedoSrgb.r, min(albedoSrgb.g, albedoSrgb.b));
                float sat  = (cMax - cMin) / max(cMax, 0.001);
                float clothMask = (1.0 - smoothstep(0.08, 0.22, sat)) * smoothstep(0.10, 0.26, cMax);
                float3 camoTint = isTeam1 ? float3(1.16, 1.01, 0.74) : float3(0.76, 0.88, 0.67);
                albedoSrgb = saturate(albedoSrgb * lerp(float3(1.0, 1.0, 1.0), camoTint, clothMask * 0.92));
            }
        }
    }
    else
    {
        float3 uniformCol = isTeam1 ? float3(0.54, 0.44, 0.32) : float3(0.22, 0.30, 0.24);
        float3 gearCol    = isTeam1 ? float3(0.28, 0.23, 0.18) : float3(0.14, 0.17, 0.20);
        float3 skinCol    = float3(0.60, 0.44, 0.33);
        float3 gunCol     = float3(0.10, 0.11, 0.12);

        albedoSrgb = uniformCol;
        if (partId > 6.5)
        {
            albedoSrgb = accentCol * 0.72;
        }
        else if (partId > 0.5 && partId < 1.5)
        {
            albedoSrgb = (i.uv.y > 0.45) ? gearCol : skinCol;
        }
        else if (partId > 4.5 && partId < 5.5)
        {
            albedoSrgb = (i.uv.x > 0.5) ? gunCol : uniformCol;
        }
        else if (partId < 0.5)
        {
            albedoSrgb = (i.uv.y > 0.35) ? gearCol : uniformCol;
        }
    }

    float3 albedo = SrgbToLinear(albedoSrgb);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);

    // Sprint 32: HD Zero-Aura Soldier PBR!
    //   1) Albedo-Gradient Micro-Normal Synthesis (stitching, pockets, MOLLE webbing, helmet strap & boot treads!)
    //   2) Material Differentiation: matte ripstop cloth vs subtle warm skin SSS vs Kevlar helmet / goggles / leather boots!
    //   3) Height-Based Ground Contact AO around boots/ankles & under vest/arms!
    float solSobelFade = 1.0 - smoothstep(8.0, 34.0, camDistSol);
    float solMicroAo = 1.0;
    N = SynthesizeAlbedoMicroNormal(N, dp1Sol, dp2Sol, duv1Sol, duv2Sol, i.uv, gSoldierTex, gAnisoWrap, texLumaSol, isRealMesh ? 2.60 : 0.90, solSobelFade, solMicroAo);

    bool isHeadPart = (partId > 0.5 && partId < 1.5);
    bool isArmPart  = (partId > 3.5 && partId < 5.5);
    bool isLegPart  = (partId > 1.5 && partId < 3.5);

    // Natural warm skin-chroma detection on face & hands (never glowing!)
    float warmChroma = smoothstep(0.03, 0.10, albedoSrgb.r - albedoSrgb.g)
                     * smoothstep(0.02, 0.08, albedoSrgb.g - albedoSrgb.b)
                     * smoothstep(0.22, 0.36, albedoSrgb.r)
                     * (1.0 - smoothstep(0.84, 0.96, albedoSrgb.r));
    float skinMask = 0.0;
    if (isRealMesh)
    {
        if (isHeadPart && restY < 1.62 && restY > 1.36) skinMask = warmChroma;
        else if (isArmPart) skinMask = warmChroma * 0.85;
    }
    else
    {
        if (isHeadPart && i.uv.y <= 0.45) skinMask = 1.0;
    }

    float colLumaSrgb = dot(albedoSrgb, float3(0.299, 0.587, 0.114));
    bool isHelmet  = isHeadPart && (isRealMesh ? (restY >= 1.57) : (i.uv.y > 0.45));
    bool isGoggles = isRealMesh && isHeadPart && (restY >= 1.48 && restY <= 1.63) && (colLumaSrgb < 0.22) && (skinMask < 0.25);
    bool isBoot    = isLegPart && (isRealMesh ? (restY < 0.25) : (i.uv.x > 0.5 && i.uv.y > 0.45));
    bool specHardGear = hasSolSpec ? (solSp.r > 0.65 && solSp.b > 0.55 && skinMask < 0.30) : (glossMask > 0.72 && skinMask < 0.30);
    bool isHardGear = isRealRifle || isBoot || isHelmet || isGoggles ||
                      (!isRealMesh && partId > 4.5 && partId < 5.5 && i.uv.x > 0.5) ||
                      (isRealMesh && specHardGear);

    // Subtle trail dust near boot soles for grounded contact
    if (isBoot)
    {
        float soleDust = 1.0 - smoothstep(0.01, 0.11, max(0.0, restY));
        albedo = lerp(albedo, float3(0.22, 0.18, 0.13), soleDust * 0.30);
    }

    float3 fabricDelta = fabricMicro.xyz - geomN;
    float fabricStrength = (skinMask > 0.35) ? 0.10 : (isHardGear ? 0.22 : 0.88);
    N = normalize(N + fabricDelta * fabricStrength);

    float ndotl = saturate(dot(N, sunDir));
    float shadow = SampleShadowCSM(i.worldPos, geomN, gShadowMap, gShadowSamp);
    shadow *= EvaluateCloudShadow(i.worldPos, sunDir, gCamPosTime.w);

    // Height-based ground contact AO (ankles/boots) + subtle under-vest/under-arm crevice occlusion
    float bootGroundAo = lerp(0.68, 1.0, smoothstep(0.0, 0.32, max(0.0, posedY)));
    float underVestAo  = lerp(1.0, 0.82, saturate(-N.y * 1.15) * smoothstep(0.68, 1.38, restY));
    float specCavAo    = (isRealMesh && hasSolSpec) ? lerp(0.62, 1.08, solSp.g) : 1.0;
    float soldierAo    = bootGroundAo * underVestAo * solMicroAo * specCavAo;

    // Soft cloth wrap diffuse for ripstop fatigues + warm subsurface skin terminator scatter (ZERO glow!)
    float clothWrap = saturate((dot(N, sunDir) + 0.12) / 1.12);
    float diffTerm  = isHardGear ? ndotl : lerp(ndotl, clothWrap, (skinMask > 0.35) ? 0.45 : 0.28);
    float sssWrap   = max(0.0, saturate((dot(N, sunDir) + 0.36) / 1.36) - ndotl);
    float3 skinSss  = albedo * float3(0.55, 0.18, 0.09) * (sssWrap * (0.45 + 0.55 * shadow) * skinMask);

    float3 H = normalize(sunDir + V);
    float ndoth = saturate(dot(N, H));
    float roughness = isGoggles ? 0.18
                    : (isBoot ? 0.44
                    : (isHelmet ? 0.52
                    : (isHardGear ? lerp(0.54, 0.36, glossMask)
                    : lerp(lerp(0.94, 0.88, glossMask), 0.58, skinMask))));
    float specPow = isGoggles ? 140.0
                  : (isBoot ? 54.0
                  : (isHelmet ? 42.0
                  : (isHardGear ? 46.0 : lerp(12.0, 26.0, skinMask))));
    float clothSpecAmp = min(0.032, 0.030 * lerp(0.70, 1.08, glossMask)) * saturate(1.0 - fabricMicro.w * 0.85);
    float specAmp = isGoggles ? 0.36
                  : (isBoot ? 0.22
                  : (isHelmet ? 0.18
                  : (isHardGear ? (0.24 * lerp(0.70, 1.15, glossMask)) : lerp(clothSpecAmp, 0.075, skinMask))));
    float spec = pow(ndoth, specPow) * specAmp * ndotl * shadow;

    // Crisp subtle polycarbonate sky reflection ONLY on dark tactical goggles/visor (never glowing!)
    float3 gearEnvRefl = float3(0.0, 0.0, 0.0);
    if (isGoggles)
    {
        float gFresnel = pow(max(1.0 - saturate(dot(N, V)), 0.0), 3.5);
        gearEnvRefl = ComputeSkyGradient(reflect(-V, N)) * (0.06 + 0.18 * gFresnel) * soldierAo;
    }

    // Subtle grounded front-facing warm muzzle bounce ONLY on surfaces facing the barrel (ZERO full-body emissive glow!)
    float3 solFwd = float3(sin(instYaw), 0.0, cos(instYaw));
    float frontMask = saturate(dot(N, solFwd) * 0.85 + 0.15);
    float3 muzzleBounce = (muzzle > 0.01)
        ? (albedo * float3(0.32, 0.16, 0.05) * muzzle * frontMask)
        : float3(0.0, 0.0, 0.0);

    // Cloth micro-fiber diffuse absorption (~0.84) keeps daylight cotton grounded and rich
    float clothDiffScale = isHardGear ? 0.94 : lerp(0.84, 0.91, skinMask);
    // Ultra-subtle shadow-gated sun-rim keeping cloth strictly zero-aura under Tropical Noon + gunfire!
    float solNdotV = saturate(dot(N, V));
    float sunRimGrazing = pow(1.0 - solNdotV, 4.2) * saturate(dot(N, sunDir) * 0.55 + 0.45) * (0.20 + 0.80 * shadow);
    float3 tacticalSunRim = sunLin * gSunDirIntensity.w * (sunRimGrazing * (isHardGear ? 0.035 : 0.015)) * soldierAo;

    float3 direct = sunLin * gSunDirIntensity.w * ((albedo * diffTerm * shadow * clothDiffScale + skinSss) * soldierAo + spec) + tacticalSunRim;
    float3 ambient = albedo * ComputeHemisphereAmbient(N) * (0.86 * soldierAo);
    float3 dynLights = EvaluateDynamicPointLights(i.worldPos, N, V, albedo, roughness, isHardGear ? 0.20 : 0.02) * soldierAo;

    if (gThermalParams.x > 0.5)
    {
        // Sprint 13/24: Keep FLIR Thermal 100% crisp & incandescent!
        float bodyCore = 0.72 + 0.28 * saturate(dot(N, V));
        float heat = (2.25 + 0.45 * bodyCore + muzzle * 1.45 + hit * 0.90);
        heat *= isHardGear ? 0.86 : 1.08;
        float irDist = length(i.worldPos - gCamPosTime.xyz);
        float irAtten = lerp(1.0, 0.84, saturate((irDist - 250.0) / 1400.0));
        float tSol = heat * irAtten;
        return float4(tSol, tSol, tSol, 1.0);
    }

    if (B3On())
    {
        // For infrared sights: TC gives skin 1, cloth a half and gear next to nothing; the dead have cooled down
        bool cold = (i.camoMeta >> 31) != 0u;
        b3Warm = cold ? 0.0 : lerp(gMatExtra2.y > 0.5 ? 0.0775 + 0.5 * solMaskRaw.a : 0.45, 1.0, skinMask);
        float3 b3Lit = B3Lit(i.worldPos, N, V, albedo * clothDiffScale, isHardGear ? 0.10 : 0.0, roughness, soldierAo, shadow, B3Field(i.worldPos, N), 1u);
        return float4(B3Fog(b3Lit + muzzleBounce * B3LightScale(), i.worldPos), 1.0);
    }

    // Soft-compress fabric radiance safely below bloom threshold (~0.82..0.90 max linear) so HDR Bloom NEVER
    // wraps matte tactical uniforms in a glowing ghost/spirit halo under bright sun or gunfire!
    float3 finalCol = direct + ambient + gearEnvRefl + dynLights + muzzleBounce;
    float maxRad = max(finalCol.r, max(finalCol.g, finalCol.b));
    if (maxRad > 0.68)
    {
        float capRad = isHardGear ? 0.90 : 0.82;
        float compressed = 0.68 + (capRad - 0.68) * (1.0 - exp(-(maxRad - 0.68) * 2.4));
        finalCol *= (compressed / maxRad);
    }

    finalCol = ApplyAtmosphericFog(finalCol, i.worldPos);
    return float4(finalCol, 1.0);
}
)HLSL";

// ============================================================================
// 6. GPU-Instanced Swaying Grass & Tropical Undergrowth (1 Draw Call!)
//    Zero-Copy 32B UndergrowthInstance: { pos, scale, yaw, color_tint, atlas_tile, pad }
// ============================================================================
inline constexpr const char* kUndergrowthBody = R"HLSL(
Texture2D<float4>     gUndergrowthAtlas : register(t0);
Texture2D<float4>     gTerrainColorMap  : register(t1);
Texture2DArray<float> gShadowMap        : register(t2);
SamplerState           gAnisoWrap  : register(s0);
SamplerState           gAnisoClamp : register(s1);
SamplerComparisonState gShadowSamp : register(s2);

struct UndergrowthVSIn
{
    float3 pos        : POSITION;
    float3 normal     : NORMAL;
    float2 uv         : TEXCOORD0;

    float4 instPosSc  : INST_POS_SCALE; // xyz = worldPos, w = scale
    float  instYaw    : INST_YAW;
    float  instTint   : INST_TINT;
    uint   instTile   : INST_TILE;
    float  instPad    : INST_PAD;
};

struct UndergrowthVSOut
{
    float4 pos       : SV_POSITION;
    float3 worldPos  : TEXCOORD0;
    float3 normal    : TEXCOORD1;
    float2 uv        : TEXCOORD2;
    float4 extra     : TEXCOORD3; // x = topWeight, y = distFade, z = colorTint, w = terrainUV.x
    float2 terrainUV : TEXCOORD4;
};

struct UndergrowthShadowVSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float2 ComputeUndergrowthTileUV(float2 localUV, uint tile)
{
    float cols = max(1.0, gMatParams.x);
    float rows = max(1.0, gMatParams.y);
    uint totalTiles = max(1u, uint(cols * rows));
    uint tIdx = tile % totalTiles;
    uint col = tIdx % uint(cols);
    uint row = tIdx / uint(cols);
    float2 insetUV = float2(lerp(0.012, 0.988, localUV.x), lerp(0.006, 0.994, localUV.y));
    return (insetUV + float2(float(col), float(row))) / float2(cols, rows);
}

void ComputeUndergrowthWorldPos(
    UndergrowthVSIn v,
    float fadeStart,
    float fadeEnd,
    out float3 outWorldPos,
    out float3 outNormal,
    out float2 outAtlasUV,
    out float outTopWeight,
    out float outFade,
    out float outGust)
{
    float3 basePos = v.instPosSc.xyz;
    float scale = max(0.25, v.instPosSc.w);
    float dist = length(basePos - gCamPosTime.xyz);
    outFade = 1.0 - smoothstep(fadeStart, fadeEnd, dist);
    outTopWeight = saturate(1.0 - v.uv.y); // v.uv.y = 1 at roots, 0 at blade tips
    outAtlasUV = ComputeUndergrowthTileUV(v.uv, v.instTile);
    outGust = 0.5;

    if (outFade < 0.01)
    {
        outWorldPos = basePos;
        outNormal = float3(0, 1, 0);
        return;
    }

    float cy = cos(v.instYaw);
    float sy = sin(v.instYaw);
    float3 lp = v.pos * (scale * lerp(0.35, 1.0, outFade));
    float3 wp = float3(lp.x * cy + lp.z * sy, lp.y - 0.05, -lp.x * sy + lp.z * cy) + basePos;

    // Sprint 33: Weather-synced rolling wind wave ripples sweeping across beach grass & tropical ferns!
    float isStorm = (gThermalParams.z > 1.5 && gThermalParams.z < 2.5) ? 1.0 : 0.0;
    float windSpeed = lerp(1.0, 1.65, isStorm);
    float windAmp   = lerp(1.0, 2.05, isStorm);
    float t = gCamPosTime.w * windSpeed;

    float rollingField = sin(t * 1.45 + dot(basePos.xz, float2(0.095, 0.062))) * 0.5 + 0.5;
    float wave1 = sin(t * 2.25 + basePos.x * 0.16 + basePos.z * 0.12);
    float wave2 = sin(t * 4.30 + basePos.x * 0.41 - basePos.z * 0.31) * 0.44;
    float tipFlutter = sin(t * 6.8 + wp.x * 1.9 + wp.z * 1.5) * 0.18;
    float gust  = lerp(0.62, 1.28, rollingField);
    float top2  = outTopWeight * outTopWeight;
    float bend  = ((wave1 + wave2) * gust * 0.23 + tipFlutter * 0.14) * top2 * scale * windAmp;

    wp.x += bend * 0.92;
    wp.z += bend * 0.68;
    wp.y -= abs(bend) * 0.20;
    outGust = rollingField;

    float3 ln = v.normal;
    outNormal = normalize(float3(ln.x * cy + ln.z * sy, ln.y, -ln.x * sy + ln.z * cy));
    outWorldPos = wp;
}

UndergrowthVSOut UndergrowthVS(UndergrowthVSIn v)
{
    float3 wp, wn;
    float2 atlasUV;
    float topW, fade, gustW;
    ComputeUndergrowthWorldPos(v, 120.0, 220.0, wp, wn, atlasUV, topW, fade, gustW);

    UndergrowthVSOut o;
    o.worldPos = wp;
    o.normal = wn;
    o.uv = atlasUV;
    o.terrainUV = float2(v.instPosSc.x / max(64.0, gSkyHorizon.w) + 0.5,
                         v.instPosSc.z / max(64.0, gFogParams.y) + 0.5);
    o.extra = float4(topW, fade, v.instTint, gustW);
    o.pos = (fade < 0.01) ? float4(0, 0, -10, 1) : mul(float4(wp, 1.0), gViewProj);
    return o;
}

UndergrowthShadowVSOut UndergrowthShadowVS(UndergrowthVSIn v)
{
    float3 wp, wn;
    float2 atlasUV;
    float topW, fade, gustW;
    // Cast crisp shadows ONLY within near cascade range (< 45m)
    ComputeUndergrowthWorldPos(v, 36.0, 48.0, wp, wn, atlasUV, topW, fade, gustW);

    UndergrowthShadowVSOut o;
    o.uv = atlasUV;
    o.pos = (fade < 0.05) ? float4(0, 0, -10, 1) : mul(float4(wp, 1.0), gShadowViewProj);
    return o;
}

void UndergrowthShadowPS(UndergrowthShadowVSOut i)
{
    float a = gUndergrowthAtlas.Sample(gAnisoClamp, i.uv).a;
    clip(a - 0.42);
}

float4 UndergrowthPS(UndergrowthVSOut i, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float4 tex = gUndergrowthAtlas.Sample(gAnisoClamp, i.uv);
    float topW = i.extra.x;
    float fade = i.extra.y;
    float tint = i.extra.z;
    float gust = i.extra.w;

    clip(tex.a * fade - 0.36);

    // Sprint 33: Richer multi-tone coastal dune grass tips + deep lush emerald fern roots!
    float3 groundCol = SrgbToLinear(gTerrainColorMap.Sample(gAnisoClamp, saturate(i.terrainUV)).rgb);
    float3 bladeCol  = SrgbToLinear(tex.rgb) * lerp(0.76, 1.20, tint);

    float patchNoise = ValueNoise2D(i.worldPos.xz * 0.085 + float2(4.7, 9.1));
    float heightAboveWater = i.worldPos.y - gCamFwdWater.w;
    float coastalZone = 1.0 - smoothstep(1.2, 6.2, heightAboveWater);

    // Deep lush green roots -> vibrant emerald mid-blades -> sun-bleached coastal dune / golden-lime tips!
    float3 rootTone = lerp(float3(0.54, 0.78, 0.44), float3(0.62, 0.76, 0.46), patchNoise);
    float3 tipTone  = lerp(float3(0.96, 1.18, 0.64), float3(1.22, 1.14, 0.70), saturate(coastalZone * 0.72 + patchNoise * 0.38));
    bladeCol *= lerp(rootTone, tipTone, smoothstep(0.18, 0.92, topW));
    // Subtle sunlit shimmer ripple as coastal wind gusts bend grass blades
    bladeCol *= (0.94 + 0.12 * gust * topW);

    float3 albedo = lerp(groundCol * 0.80, bladeCol, lerp(0.46, 0.94, topW));

    // Soft upward-biased foliage normal + dark root ambient occlusion
    float3 N = normalize(lerp(isFrontFace ? i.normal : -i.normal, float3(0, 1, 0), 0.56));
    float rootAO = lerp(0.38, 1.0, sqrt(max(topW, 0.0)));

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);

    float shadow = SampleShadowCSM(i.worldPos, float3(0, 1, 0), gShadowMap, gShadowSamp);
    shadow *= EvaluateCloudShadow(i.worldPos, sunDir, gCamPosTime.w);
    float wrapNdotL = saturate((dot(N, sunDir) + 0.36) / 1.36);

    // Sun translucency / emerald-gold subsurface backlighting + waxy blade-tip sun sheen!
    float backLight = pow(saturate(dot(-V, sunDir)), 2.8) * topW * (0.28 + 0.72 * shadow);
    float3 sssCol = albedo * float3(1.22, 1.56, 0.46) * backLight * 0.86;
    float3 H = normalize(sunDir + V);
    float bladeSheen = pow(saturate(dot(N, H)), 26.0) * topW * shadow * 0.22;

    float3 direct = sunLin * gSunDirIntensity.w * (albedo * wrapNdotL * shadow + sssCol + float3(0.92, 0.98, 0.72) * bladeSheen);
    float3 ambient = albedo * ComputeHemisphereAmbient(N);
    float3 dynLights = EvaluateDynamicPointLights(i.worldPos, N, V, albedo, 0.82, 0.0);

    if (B3On()) return float4(B3Fog(B3Lit(i.worldPos, N, V, albedo, 0.0, 0.82, rootAO, shadow, B3Field(i.worldPos, N), 3u), i.worldPos), 1.0);
    float3 finalCol = (direct + ambient + dynLights) * rootAO;
    if (gThermalParams.x > 0.5)
    {
        float tGrass = clamp((0.13 + 0.08 * topW) * rootAO + saturate(dot(dynLights, float3(0.30, 0.59, 0.11))) * 0.35, 0.10, 0.28);
        return float4(tGrass, tGrass, tGrass, 1.0);
    }
    finalCol = ApplyAtmosphericFog(finalCol, i.worldPos);
    return float4(finalCol, 1.0);
}
)HLSL";

// ============================================================================
// 7. Terrain-Hugging Ground Explosion Scorch Decals (Zero-Copy 32B ScorchDecal!)
// ============================================================================
inline constexpr const char* kScorchBody = R"HLSL(
Texture2D<float>      gHeightMap : register(t0);
Texture2DArray<float> gShadowMap : register(t2);
SamplerState           gLinearClamp : register(s1);
SamplerComparisonState gShadowSamp  : register(s2);

struct ScorchVSIn
{
    float2 localXZ      : POSITION;     // [-1, 1] x [-1, 1] subdivided 7x7 decal grid
    float4 instPosRad   : INST_POS_RAD; // xyz = center world pos, w = radius
    float4 instAgeParam : INST_AGE;     // x = age, y = max_age, zw = pad
};

struct ScorchVSOut
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float2 localUV  : TEXCOORD1; // [-1, 1]^2
    float4 info     : TEXCOORD2; // x = ageFrac, y = rawAge, z = seed, w = radius
};

ScorchVSOut ScorchVS(ScorchVSIn v)
{
    float radius = max(0.5, v.instPosRad.w);
    float2 worldXZ = v.instPosRad.xz + v.localXZ * radius;
    float2 terrainUV = float2(worldXZ.x / max(64.0, gSkyHorizon.w) + 0.5,
                              worldXZ.y / max(64.0, gFogParams.y) + 0.5);

    float terrainH = v.instPosRad.y;
    if (terrainUV.x >= 0.0 && terrainUV.x <= 1.0 && terrainUV.y >= 0.0 && terrainUV.y <= 1.0)
    {
        terrainH = gHeightMap.SampleLevel(gLinearClamp, terrainUV, 0);
    }

    // Conform flush to slopes/hills with slight lift + rasterizer depth bias (zero z-fighting!)
    float3 wp = float3(worldXZ.x, terrainH + 0.055, worldXZ.y);
    float maxAge = max(1.0, v.instAgeParam.y);
    float ageFrac = saturate(v.instAgeParam.x / maxAge);
    float seed = Hash12(v.instPosRad.xz * 0.73);

    ScorchVSOut o;
    o.worldPos = wp;
    o.localUV = v.localXZ;
    o.info = float4(ageFrac, v.instAgeParam.x, seed, radius);
    o.pos = mul(float4(wp, 1.0), gViewProj);
    return o;
}

float4 ScorchPS(ScorchVSOut i) : SV_TARGET
{
    float r = length(i.localUV);
    if (r > 1.0) discard;

    float ageFrac = i.info.x;
    float rawAge  = i.info.y;
    float seed    = i.info.z;

    float ang = atan2(i.localUV.y, i.localUV.x);
    float radialRays = ValueNoise2D(float2(ang * 3.5 + seed * 19.0, r * 3.0 + seed * 7.0));
    float blotch = Fbm4(i.localUV * 3.8 + float2(seed * 23.1, seed * 41.7));

    float jaggedR = r + (blotch - 0.5) * 0.28 + (radialRays - 0.5) * 0.16 * r;
    float outerFade = 1.0 - smoothstep(0.32, 0.96, jaggedR);
    float coreMask  = 1.0 - smoothstep(0.05, 0.48, jaggedR);
    float lifeFade  = 1.0 - smoothstep(0.75, 1.0, ageFrac);

    float alpha = saturate(outerFade * 0.90 * lifeFade);
    clip(alpha - 0.02);

    float shadow = SampleShadowCSM(i.worldPos, float3(0, 1, 0), gShadowMap, gShadowSamp);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);

    // Deep charred soot core + dusty ash blast ring
    float3 sootCol = lerp(float3(0.055, 0.045, 0.038), float3(0.014, 0.012, 0.011), coreMask);
    float3 V = normalize(gCamPosTime.xyz - i.worldPos);
    float3 lit = sootCol * (ComputeHemisphereAmbient(float3(0, 1, 0)) + sunLin * gSunDirIntensity.w * 0.35 * shadow);
    lit += EvaluateDynamicPointLights(i.worldPos, float3(0, 1, 0), V, sootCol, 0.92, 0.0);

    if (B3On())
    {
        float3 up = float3(0.0, 1.0, 0.0);
        lit = B3Fog(B3Lit(i.worldPos, up, V, sootCol, 0.0, 0.92, 1.0, shadow, B3Ground(i.worldPos, up), 0u), i.worldPos);
    }

    // Hot glowing embers right after detonation (first ~3.5 seconds!)
    float emberHeat = saturate(1.0 - rawAge / 3.5);
    float emberSparks = smoothstep(0.62, 0.88, blotch) * coreMask * emberHeat;
    lit += float3(3.4, 0.85, 0.12) * emberSparks * B3EmitScale();

    if (gThermalParams.x > 0.5)
    {
        float tCrater = 0.18 + emberHeat * coreMask * 2.2 + emberSparks * 2.8;
        return float4(tCrater, tCrater, tCrater, alpha);
    }

    lit = ApplyAtmosphericFog(lit, i.worldPos);
    return float4(lit, alpha);
}
)HLSL";

// ============================================================================
// 7b. Sprint 29 + Sprint 31: GPU-Instanced 3D Oriented Parallax Bullet Holes &
//     Exposed-Rebar Heavy Wall Breaches (48B BulletDecalInstance)
//     kind 0 = ConcreteWall (3D parallax recessed pit + spall ring)
//     kind 1 = VehicleMetal (3D parallax sheared puncture + scraped-steel rim)
//     kind 2 = GroundDirt (disturbed soil pockmark)
//     kind 3 = HeavyWallBreach (4-step POM blasted concrete crater + flaking stucco
//              revealing raw brick + 2-3 bent rusted steel rebar rods with sun glint!)
// ============================================================================
inline constexpr const char* kBulletDecalBody = R"HLSL(
Texture2DArray<float>  gShadowMap  : register(t2);
SamplerComparisonState gShadowSamp : register(s2);

struct BulletDecalVSIn
{
    float2 corner      : POSITION;      // [-1, 1]^2 unit quad
    float4 instPosSize : INST_POS_SIZE; // xyz = world pos, w = radius
    float4 instNormAge : INST_NORM_AGE; // xyz = surface normal, w = age_frac [0..1]
    uint   instKind    : INST_KIND;     // 0=ConcreteWall, 1=VehicleMetal, 2=GroundDirt, 3=HeavyWallBreach
    float  instSeed    : INST_SEED;
};

struct BulletDecalVSOut
{
    float4 pos      : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normal   : TEXCOORD1;
    float2 localUV  : TEXCOORD2; // [-1, 1]^2
    float4 info     : TEXCOORD3; // x = ageFrac, y = kind, z = seed, w = radius
    float3 tanT     : TEXCOORD4;
    float3 bitanB   : TEXCOORD5;
};

BulletDecalVSOut BulletDecalVS(BulletDecalVSIn v)
{
    float3 rawN = v.instNormAge.xyz;
    float nLenSq = dot(rawN, rawN);
    float3 N = (nLenSq > 1e-6) ? (rawN * rsqrt(nLenSq)) : float3(0.0, 1.0, 0.0);

    // Orthonormal tangent basis (T, B) oriented flush to the 3D wall/hull/ground normal
    float3 refUp = (abs(N.y) < 0.92) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 T0 = normalize(cross(refUp, N));
    float3 B0 = cross(N, T0);

    // Keep HeavyWallBreach (kind=3) brick courses & rebar rods plausibly wall-aligned (+/-7 deg organic tilt);
    // give bullet/dirt decals full 360-deg deterministic rotation!
    float rotAng = (v.instKind == 3u)
        ? ((frac(v.instSeed * 7.31) - 0.5) * 0.24)
        : (v.instSeed * 6.2831853);
    float cs = cos(rotAng);
    float sn = sin(rotAng);
    float3 T = T0 * cs + B0 * sn;
    float3 B = -T0 * sn + B0 * cs;

    float radius = max(0.04, v.instPosSize.w);
    float lift = (v.instKind == 3u) ? 0.022 : 0.018;
    float3 wp = v.instPosSize.xyz + N * lift + (T * v.corner.x + B * v.corner.y) * radius;

    BulletDecalVSOut o;
    o.worldPos = wp;
    o.normal   = N;
    o.localUV  = v.corner;
    o.info     = float4(saturate(v.instNormAge.w), float(v.instKind), v.instSeed, radius);
    o.tanT     = T;
    o.bitanB   = B;
    o.pos      = mul(float4(wp, 1.0), gViewProj);
    return o;
}

float4 BulletDecalPS(BulletDecalVSOut i) : SV_TARGET
{
    float r = length(i.localUV);
    if (r > 1.0) discard;

    float ageFrac = i.info.x;
    float kind    = i.info.y;
    float seed    = i.info.z;

    float ang        = atan2(i.localUV.y, i.localUV.x);
    float angNoise   = ValueNoise2D(float2(ang * 4.5 + seed * 17.3, r * 3.8 + seed * 9.1));
    float crackNoise = ValueNoise2D(float2(ang * 9.5 - seed * 29.7, r * 6.2 + seed * 13.7));
    float grain      = Fbm4(i.localUV * 5.2 + float2(seed * 31.3, seed * 19.7));

    float3 N      = normalize(i.normal);
    float3 T      = normalize(i.tanT);
    float3 B      = normalize(i.bitanB);
    float3 V      = normalize(gCamPosTime.xyz - i.worldPos);
    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float  sunInt = max(gSunDirIntensity.w, 0.25);
    float  shadow = SampleShadowCSM(i.worldPos, N, gShadowMap, gShadowSamp);

    // Tangent-space view ray for physically accurate parallax recess depth
    float3 viewTS = float3(dot(V, T), dot(V, B), dot(V, N));
    float2 parallaxDir = viewTS.xy / max(abs(viewTS.z), 0.35);

    float3 shadeN     = N;
    float3 baseAlbedo = float3(0.05, 0.05, 0.05);
    float  alpha      = 0.0;
    float  roughness  = 0.85;
    float  metallic   = 0.0;
    float  specBoost  = 0.0;
    float  specPow    = 52.0;

    if (kind < 0.5)
    {
        // Kind 0: Concrete / Building Wall — Parallax 3D recessed dark bullet pit (r < 0.42)
        // with crisp radial fracture cracks + chipped concrete spall rim!
        float rPit   = r + (angNoise - 0.5) * 0.16 + (grain - 0.5) * 0.08;
        float rSpall = r + (angNoise - 0.5) * 0.22 + (crackNoise - 0.5) * 0.16;

        float2 uvDeep = i.localUV - parallaxDir * 0.12;
        float rDeep = length(uvDeep);
        float angDeep = atan2(uvDeep.y, uvDeep.x);
        float anDeep = ValueNoise2D(float2(angDeep * 4.5 + seed * 17.3, rDeep * 3.8 + seed * 9.1));
        float rPitDeep = rDeep + (anDeep - 0.5) * 0.16 + (grain - 0.5) * 0.08;

        float pitOpening = 1.0 - smoothstep(0.32, 0.44, rPit);
        float pitFloor   = 1.0 - smoothstep(0.28, 0.39, rPitDeep);
        float pitWall    = saturate(pitOpening * (1.0 - pitFloor));
        float innerRim   = smoothstep(0.30, 0.43, rPit) * (1.0 - smoothstep(0.48, 0.64, rPit));
        float spallMask  = (1.0 - smoothstep(0.56, 0.86, rSpall)) * (1.0 - smoothstep(0.84, 0.99, r));
        float radCracks  = smoothstep(0.64, 0.88, crackNoise) * smoothstep(0.30, 0.46, r) * (1.0 - smoothstep(0.66, 0.92, r));

        float3 pitCol   = float3(0.008, 0.008, 0.010);
        float3 wallCol  = lerp(float3(0.048, 0.045, 0.042), float3(0.095, 0.090, 0.084), grain);
        float3 rimCol   = float3(0.042, 0.040, 0.042);
        float3 spallCol = lerp(float3(0.14, 0.135, 0.128), float3(0.24, 0.23, 0.21), grain);
        spallCol        = lerp(spallCol, float3(0.032, 0.030, 0.032), radCracks * 0.88);

        float2 dir2 = i.localUV / max(r, 0.05);
        float3 inwardN = normalize(N * 0.38 - (T * dir2.x + B * dir2.y) * 0.92);
        shadeN = normalize(lerp(N, inwardN, pitWall * 0.85));

        baseAlbedo = lerp(spallCol, rimCol, innerRim * 0.88);
        baseAlbedo = lerp(baseAlbedo, wallCol, pitWall * 0.95);
        baseAlbedo = lerp(baseAlbedo, pitCol, pitOpening * pitFloor);
        alpha      = max(pitOpening * 0.98, max(innerRim * 0.92, max(spallMask * 0.72, radCracks * 0.78)));
        roughness  = 0.94;
        metallic   = 0.02;
    }
    else if (kind < 1.5)
    {
        // Kind 1: Vehicle Armor / Metal — Parallax 3D deep charred puncture crater (r < 0.42)
        // with sheared inner metal lip + dark gunmetal scraped-steel rim (0.40..0.58) + smoky soot halo!
        float rHole = r + (angNoise - 0.5) * 0.11 + (grain - 0.5) * 0.05;
        float2 uvDeepM = i.localUV - parallaxDir * 0.11;
        float rDeepM = length(uvDeepM);
        float angDeepM = atan2(uvDeepM.y, uvDeepM.x);
        float anDeepM = ValueNoise2D(float2(angDeepM * 4.5 + seed * 17.3, rDeepM * 3.8 + seed * 9.1));
        float rHoleDeep = rDeepM + (anDeepM - 0.5) * 0.11 + (grain - 0.5) * 0.05;

        float holeOpening = 1.0 - smoothstep(0.32, 0.43, rHole);
        float holeFloor   = 1.0 - smoothstep(0.28, 0.39, rHoleDeep);
        float holeWall    = saturate(holeOpening * (1.0 - holeFloor));
        float rimBand     = smoothstep(0.36, 0.45, rHole) * (1.0 - smoothstep(0.52, 0.62, rHole));
        float sootMask    = (1.0 - smoothstep(0.56, 0.92, r + (grain - 0.5) * 0.18)) * (1.0 - smoothstep(0.84, 0.99, r));

        float3 craterCol = float3(0.006, 0.006, 0.008);
        float3 shearCol  = lerp(float3(0.08, 0.09, 0.105), float3(0.20, 0.22, 0.25), crackNoise);
        float3 steelCol  = lerp(float3(0.14, 0.155, 0.175), float3(0.28, 0.30, 0.33), crackNoise);
        float3 sootCol   = float3(0.022, 0.021, 0.020);

        float2 dir2 = i.localUV / max(r, 0.05);
        float3 inwardN = normalize(N * 0.42 - (T * dir2.x + B * dir2.y) * 0.90);
        shadeN = normalize(lerp(N, inwardN, holeWall * 0.90));

        baseAlbedo = lerp(sootCol, steelCol, rimBand);
        baseAlbedo = lerp(baseAlbedo, shearCol, holeWall * 0.95);
        baseAlbedo = lerp(baseAlbedo, craterCol, holeOpening * holeFloor);
        alpha      = max(holeOpening * 0.98, max(rimBand * 0.92, sootMask * 0.76));
        roughness  = lerp(0.86, 0.22, max(rimBand, holeWall * 0.75));
        metallic   = lerp(0.15, 0.88, max(rimBand, holeWall * 0.80));
        specBoost  = max(rimBand * 0.65, holeWall * 0.52);
    }
    else if (kind < 2.5)
    {
        // Kind 2: Ground / Dirt — dark disturbed soil pockmark
        float rDirt     = r + (grain - 0.5) * 0.24 + (angNoise - 0.5) * 0.16;
        float coreDirt  = 1.0 - smoothstep(0.18, 0.44, rDirt);
        float outerDirt = (1.0 - smoothstep(0.44, 0.92, rDirt)) * (1.0 - smoothstep(0.82, 0.99, r));

        float3 soilDark  = float3(0.026, 0.020, 0.014);
        float3 soilOuter = lerp(float3(0.075, 0.058, 0.040), float3(0.120, 0.094, 0.066), grain);

        baseAlbedo = lerp(soilOuter, soilDark, coreDirt);
        alpha      = max(coreDirt * 0.94, outerDirt * 0.76);
        roughness  = 0.95;
        metallic   = 0.0;
    }
)HLSL" R"HLSL(    else
    {
        // Kind 3 (Sprint 31): HeavyWallBreach — Chipped Shell Crater + Flaking Stucco + Exposed Brick + Bent Steel Rebar!
        // Seamless 360-degree directional circle noise (ZERO atan2 wrap seam!) shaping irregular jagged cavity (r < 0.78)
        float2 dirCirc = i.localUV / max(r, 0.001);
        float fLow  = ValueNoise2D(dirCirc * 1.9 + float2(seed * 13.1, seed * 7.3));
        float fMid  = ValueNoise2D(dirCirc * 4.4 + i.localUV * 1.5 - float2(seed * 23.7, seed * 11.9));
        float fHigh = ValueNoise2D(dirCirc * 9.2 + i.localUV * 3.2 + float2(seed * 41.3, seed * 19.1));
        float jag   = (fLow - 0.5) * 0.24 + (fMid - 0.5) * 0.14 + (fHigh - 0.5) * 0.07;
        float rJag  = r + jag;

        float cavityMask = (1.0 - smoothstep(0.55, 0.63, rJag)) * (1.0 - smoothstep(0.76, 0.84, r));
        float lipRing    = smoothstep(0.53, 0.61, rJag) * (1.0 - smoothstep(0.66, 0.80, rJag));
        float flakeZone  = smoothstep(0.54, 0.64, rJag) * (1.0 - smoothstep(0.76, 0.93, rJag)) * (1.0 - smoothstep(0.88, 0.99, r));
        float radNoise   = ValueNoise2D(dirCirc * 6.5 + i.localUV * 3.5 + float2(seed * 29.7, seed * 13.7));
        float radBlast   = smoothstep(0.62, 0.86, radNoise) * smoothstep(0.48, 0.62, rJag) * (1.0 - smoothstep(0.78, 0.96, r));
        float sootRay    = ValueNoise2D(dirCirc * 3.6 + i.localUV * 1.4 + float2(seed * 9.7, seed * 5.3));
        float sootHalo   = (1.0 - smoothstep(0.58, 0.95, r + (sootRay - 0.5) * 0.24)) * (1.0 - smoothstep(0.84, 0.99, r));

        // 4-step tangent-space parallax-occluded interior depth cavity (depth = 0.24!)
        float maxDepth = 0.24;
        float2 stepUV  = -parallaxDir * (maxDepth * 0.25);
        float2 curUV   = i.localUV;
        float  hitDepth = maxDepth;
        float2 hitUV    = i.localUV - parallaxDir * maxDepth;
        float  sidewallW = 0.0;

        [unroll]
        for (int st = 1; st <= 4; ++st)
        {
            curUV += stepUV;
            float dStep = maxDepth * (float(st) * 0.25);
            float sr = length(curUV);
            float2 sDir = curUV / max(sr, 0.001);
            float sj = (ValueNoise2D(sDir * 1.9 + float2(seed * 13.1, seed * 7.3)) - 0.5) * 0.24
                     + (ValueNoise2D(sDir * 4.4 + curUV * 1.5 - float2(seed * 23.7, seed * 11.9)) - 0.5) * 0.14;
            float sEdge = sr + sj;
            float surfDepth = smoothstep(0.63, 0.44, sEdge) * maxDepth;
            if (dStep >= surfDepth)
            {
                hitDepth = dStep;
                hitUV = curUV;
                sidewallW = smoothstep(0.43, 0.59, sEdge);
                break;
            }
        }

        // Exposed raw brick & cinderblock mortar courses (both under flaking outer stucco & inside deep cavity!)
        float2 brickP = hitUV * float2(4.2, 7.2) + float2(seed * 5.0, seed * 3.0);
        float bRow = floor(brickP.y);
        float bCol = brickP.x + frac(bRow * 0.5);
        float2 bF = frac(float2(bCol, brickP.y));
        float bMortar = 1.0 - (smoothstep(0.05, 0.13, bF.x) * (1.0 - smoothstep(0.87, 0.95, bF.x))
                             * smoothstep(0.08, 0.17, bF.y) * (1.0 - smoothstep(0.83, 0.92, bF.y)));
        float bRnd = Hash12(float2(floor(bCol), bRow));
        float3 brickRgb = lerp(float3(0.20, 0.088, 0.058), float3(0.32, 0.145, 0.088), bRnd);
        float3 cinderRgb = lerp(float3(0.13, 0.125, 0.118), float3(0.20, 0.19, 0.18), grain);
        float3 rawMasonry = lerp(lerp(brickRgb, cinderRgb, smoothstep(0.35, 0.72, bRnd)), float3(0.095, 0.090, 0.085), bMortar * 0.85);

        // Outer chipped concrete / flaking stucco lip (0.56..0.92)
        float2 outBrickP = i.localUV * float2(4.2, 7.2) + float2(seed * 5.0, seed * 3.0);
        float obRow = floor(outBrickP.y);
        float obCol = outBrickP.x + frac(obRow * 0.5);
        float2 obF = frac(float2(obCol, outBrickP.y));
        float obMortar = 1.0 - (smoothstep(0.05, 0.13, obF.x) * (1.0 - smoothstep(0.87, 0.95, obF.x))
                              * smoothstep(0.08, 0.17, obF.y) * (1.0 - smoothstep(0.83, 0.92, obF.y)));
        float obRnd = Hash12(float2(floor(obCol), obRow));
        float3 outBrick = lerp(lerp(float3(0.22, 0.10, 0.068), float3(0.30, 0.14, 0.092), obRnd), float3(0.11, 0.105, 0.098), obMortar * 0.82);

        float3 paleStuccoLip = lerp(float3(0.38, 0.36, 0.33), float3(0.54, 0.51, 0.46), grain);
        float3 sootStreakCol = float3(0.026, 0.024, 0.022);
        float3 outerCol = lerp(sootStreakCol, outBrick, saturate(flakeZone * 0.88));
        outerCol = lerp(outerCol, paleStuccoLip, saturate(lipRing * 0.88));
        outerCol = lerp(outerCol, float3(0.018, 0.017, 0.018), saturate(radBlast * 0.92));

        // Deep recessed masonry cavity + stepped concrete sidewall shading
        float cavAO = lerp(0.82, 0.18, saturate(hitDepth / maxDepth));
        float3 backwallCol = rawMasonry * cavAO * lerp(0.75, 1.15, ValueNoise2D(hitUV * 8.5 + seed * 17.0));
        float3 sideConcrete = lerp(float3(0.17, 0.16, 0.15), float3(0.30, 0.28, 0.25), grain) * lerp(0.45, 0.92, 1.0 - hitDepth / maxDepth);
        float3 cavityCol = lerp(backwallCol, sideConcrete, sidewallW * 0.86);

        float2 hitDir2 = hitUV / max(length(hitUV), 0.05);
        float3 cavityN = normalize(lerp(N, normalize(N * 0.34 - (T * hitDir2.x + B * hitDir2.y) * 0.94), sidewallW * 0.88));

        // 2-3 Realistic Dark Rusted Horizontal & Vertical Bent Steel Rebar Rods suspended at mid-depth (0.11)!
        float2 rebarUV = i.localUV - parallaxDir * 0.11;
        float barW = 0.036;
        float hY0 = -0.22 + sin(rebarUV.x * 3.6 + seed * 11.0) * 0.045 + (seed - 0.5) * 0.06;
        float hY1 =  0.21 + cos(rebarUV.x * 3.1 - seed * 7.0)  * 0.052 - (seed - 0.5) * 0.05;
        float vX0 = -0.21 + sin(rebarUV.y * 3.4 - seed * 13.0) * 0.048;
        float vX1 =  0.23 + cos(rebarUV.y * 2.9 + seed * 19.0) * 0.055;

        // Snapped-bar realism: let one rebar end jaggedly mid-cavity based on seed while 3 span cleanly across!
        float snapGapV1 = smoothstep(0.06, 0.14, rebarUV.y + (frac(seed * 5.7) - 0.5) * 0.28);

        float dH0 = rebarUV.y - hY0;
        float dH1 = rebarUV.y - hY1;
        float dV0 = rebarUV.x - vX0;
        float dV1 = rebarUV.x - vX1;

        float mH0 = 1.0 - smoothstep(barW * 0.72, barW, abs(dH0));
        float mH1 = 1.0 - smoothstep(barW * 0.72, barW, abs(dH1));
        float mV0 = 1.0 - smoothstep(barW * 0.72, barW, abs(dV0));
        float mV1 = (1.0 - smoothstep(barW * 0.72, barW, abs(dV1))) * snapGapV1;

        float mHoriz = max(mH0, mH1);
        float mVert  = max(mV0, mV1);
        float rebarMask = saturate(max(mHoriz, mVert)) * cavityMask * (1.0 - sidewallW * 0.55);

        // Subtle rebar drop-shadow onto the deep masonry backwall behind it!
        float2 sunTS = float2(dot(sunDir, T), dot(sunDir, B));
        float2 shUV = hitUV - sunTS * 0.11;
        float shH0 = 1.0 - smoothstep(barW * 0.85, barW * 1.45, abs(shUV.y - (-0.22 + sin(shUV.x * 3.6 + seed * 11.0) * 0.045 + (seed - 0.5) * 0.06)));
        float shH1 = 1.0 - smoothstep(barW * 0.85, barW * 1.45, abs(shUV.y - ( 0.21 + cos(shUV.x * 3.1 - seed * 7.0)  * 0.052 - (seed - 0.5) * 0.05)));
        float shV0 = 1.0 - smoothstep(barW * 0.85, barW * 1.45, abs(shUV.x - (-0.21 + sin(shUV.y * 3.4 - seed * 13.0) * 0.048)));
        float rebarDropSh = saturate(max(max(shH0, shH1), shV0)) * (1.0 - rebarMask);
        cavityCol *= lerp(1.0, 0.42, rebarDropSh * 0.85);

        // Cylindrical rebar cross-section normal + ribbed deformed-steel ridges + oxidized rust/steel color
        float signedD = (mHoriz >= mVert) ? ((mH0 >= mH1) ? dH0 : dH1) : ((mV0 >= mV1) ? dV0 : dV1);
        float alongCoord = (mHoriz >= mVert) ? rebarUV.x : rebarUV.y;
        float tubeT = clamp(signedD / max(barW, 0.005), -1.0, 1.0);
        float tubeZ = sqrt(saturate(1.0 - tubeT * tubeT));
        float3 perpAxis = (mHoriz >= mVert) ? B : T;
        float3 rebarN = normalize(N * tubeZ + perpAxis * tubeT);

        float rebarRib = 0.78 + 0.22 * sin(alongCoord * 68.0 + seed * 15.0);
        float rustNoise = ValueNoise2D(rebarUV * 16.0 + seed * 21.0);
        float3 rustCol  = float3(0.11, 0.044, 0.022);
        float3 steelBar = float3(0.20, 0.21, 0.23);
        float3 rebarCol = lerp(rustCol, steelBar, smoothstep(0.32, 0.78, rustNoise)) * rebarRib;

        float3 innerFinal = lerp(cavityCol, rebarCol, rebarMask);
        float3 innerN     = normalize(lerp(cavityN, rebarN, rebarMask));

        baseAlbedo = lerp(outerCol, innerFinal, cavityMask);
        shadeN     = normalize(lerp(N, innerN, cavityMask));
        alpha      = max(cavityMask * 0.99, max(lipRing * 0.95, max(flakeZone * 0.86, max(radBlast * 0.82, sootHalo * 0.74))));
        roughness  = lerp(0.92, 0.34, rebarMask);
        metallic   = lerp(0.02, 0.82, rebarMask);
        specBoost  = rebarMask * 1.15;
        specPow    = 72.0;
    }

    float lifeFade = 1.0 - smoothstep(0.82, 1.0, ageFrac);
    alpha = saturate(alpha * lifeFade);
    clip(alpha - 0.015);

    if (gThermalParams.x > 0.5)
    {
        float hotImpact = (1.0 - smoothstep(0.0, 0.22, ageFrac)) * (1.0 - smoothstep(0.15, 0.72, r));
        float tDecal = 0.22 + hotImpact * ((kind > 2.5) ? 2.15 : 1.45);
        return float4(tDecal, tDecal, tDecal, alpha);
    }

    if (B3On()) return float4(B3Fog(B3Lit(i.worldPos, shadeN, V, baseAlbedo, metallic, roughness, 1.0, shadow, B3Field(i.worldPos, N), 0u), i.worldPos), alpha);
    float ndotl = saturate(dot(shadeN, sunDir));
    float3 amb = ComputeHemisphereAmbient(shadeN);
    float3 lit = baseAlbedo * (amb + sunLin * sunInt * (ndotl * shadow * 0.85));

    // Metallic sun specular glint on scraped vehicle armor rim & bent rusted steel rebar rods
    if (specBoost > 0.01)
    {
        float3 H = normalize(sunDir + V);
        float spec = pow(saturate(dot(shadeN, H)), specPow) * specBoost * (0.45 + 0.55 * shadow);
        lit += sunLin * sunInt * spec * 0.75 + amb * specBoost * 0.16;
    }

    lit += EvaluateDynamicPointLights(i.worldPos, shadeN, V, baseAlbedo, roughness, metallic);
    lit = ApplyAtmosphericFog(lit, i.worldPos);
    return float4(lit, alpha);
}
)HLSL";

// ============================================================================
// 8. GPU-Instanced Glowing Tracers (Zero-Copy 48B TracerInstance!)
// ============================================================================
inline constexpr const char* kTracerBody = R"HLSL(
struct TracerVSIn
{
    float2 corner     : POSITION;
    float4 startThick : INST_START_THICK;
    float4 endInt     : INST_END_INT;
    float4 color      : INST_COLOR;
};

struct TracerVSOut
{
    float4 pos    : SV_POSITION;
    float2 uv     : TEXCOORD0;
    float4 color  : TEXCOORD1;
    float4 params : TEXCOORD2; // x = intensity, y = tier (0=rifle, 1=sniper, 2=heavy), z = endOnGlint [0..1], w = thickness
};

TracerVSOut TracerVS(TracerVSIn v)
{
    float3 pStart = v.startThick.xyz;
    float3 pEnd   = v.endInt.xyz;
    float  thick  = max(v.startThick.w, 0.001);

    float3 seg    = pEnd - pStart;
    float  segLen = max(length(seg), 1e-4);
    float3 dir    = seg / segLen;

    // Project both endpoints to compute exact world-units-per-screen-pixel (accounts for 10x sniper scope zoom!)
    float4 clip0 = mul(float4(pStart, 1.0), gViewProj);
    float4 clip1 = mul(float4(pEnd,   1.0), gViewProj);

    float3 worldBase = lerp(pStart, pEnd, v.corner.x);
    float4 clipBase  = lerp(clip0,  clip1, v.corner.x);

    bool   isLaser = (v.endInt.w < 0.0);
    float  projY   = max(abs(gProj._22), 0.1);
    float  screenH = max(gScreenSize.y, 360.0);
    float  minW    = isLaser ? 0.05 : 0.15;
    float  clipW   = max(clipBase.w, minW);
    float  clipW1  = max(clip1.w,    minW);
    float  worldPerPx    = (2.0 * clipW)  / (projY * screenH);
    float  worldPerPxEnd = (2.0 * clipW1) / (projY * screenH);

    float3 toCam   = gCamPosTime.xyz - worldBase;
    float  dist    = max(length(toCam), 0.1);
    float3 viewDir = toCam / dist;

    float3 camRight = float3(gView._11, gView._21, gView._31);
    float3 camUp    = float3(gView._12, gView._22, gView._32);

    float3 side    = cross(dir, viewDir);
    float  sideLen = length(side);
    side = (sideLen > 1e-4) ? (side / sideLen) : camRight;

    // Tier classification by ballistic thickness (or continuous PEQ-15 laser when isLaser == true):
    float tier = 0.0;
    float width = thick;
    if (isLaser)
    {
        tier = 0.0;
        float laserPx = clamp(thick / max(worldPerPx, 1e-5), 1.85, 5.20);
        width = laserPx * worldPerPx;
    }
    else if (thick < 0.0185)
    {
        tier = 0.0;
        float rifleMinPx = lerp(1.75, 1.35, saturate(dist / 260.0));
        float riflePx    = clamp(max(thick / max(worldPerPx, 1e-5), rifleMinPx), 1.35, 1.80);
        width = riflePx * worldPerPx;
    }
    else if (thick <= 0.055)
    {
        tier = 1.0;
        float sniperMinPx = lerp(2.25, 1.78, saturate(dist / 420.0));
        float sniperPx    = clamp(max(thick / max(worldPerPx, 1e-5), sniperMinPx), 1.75, 2.30);
        width = sniperPx * worldPerPx;
    }
    else if (thick < 0.12)
    {
        tier = 2.0;
        float medPx = clamp(max(thick / max(worldPerPx, 1e-5), 1.55), 1.45, 3.60);
        width = medPx * worldPerPx;
    }
    else
    {
        tier = 2.0;
        width = max(thick, 2.0 * worldPerPx);
    }

    // End-on scope-axis ballistic glint: when firing straight down a 10x sniper scope (foreshortened
    // segPx < 6.0), expand a crisp ~2.65 px screen-aligned glint billboard around the bullet tip;
    // whenever segPx >= 6.0, preserve a sleek ballistic streak using exact 2D screen-space perpendicular!
    float endOn = 0.0;
    if (!isLaser && tier < 1.5 && clip1.w > 0.15)
    {
        float segPx = 100.0;
        if (clip0.w > 0.15)
        {
            float2 ndc0 = clip0.xy / clip0.w;
            float2 ndc1 = clip1.xy / clip1.w;
            float2 dPx  = (ndc1 - ndc0) * 0.5 * gScreenSize.xy;
            segPx = length(dPx);
            if (segPx >= 4.0)
            {
                float2 seg2d  = dPx / segPx;
                float2 perp2d = float2(-seg2d.y, seg2d.x);
                side = normalize(camRight * perp2d.x + camUp * perp2d.y);
            }
        }
        float shortGate  = 1.0 - smoothstep(4.2, 6.2, segPx);
        float endOnAngle = (1.0 - smoothstep(0.02, 0.085, sideLen)) * shortGate;
        float endOnAxis  = (1.0 - smoothstep(0.004, 0.02, sideLen)) * shortGate;
        float endOnShort = 1.0 - smoothstep(2.2, 5.8, segPx);
        endOn = saturate(max(endOnAngle, max(endOnAxis, endOnShort)));
    }

    float3 wpStreak = worldBase + side * (v.corner.y * width);
    float  glintPx  = (tier > 0.5) ? 2.65 : 1.85;
    float2 glintOff = float2(v.corner.x * 2.0 - 1.0, v.corner.y);
    float3 wpGlint  = pEnd + (camRight * glintOff.x + camUp * glintOff.y) * (glintPx * worldPerPxEnd);
    float3 wp       = lerp(wpStreak, wpGlint, endOn);

    TracerVSOut o;
    o.pos    = mul(float4(wp, 1.0), gViewProj);
    o.uv     = float2(v.corner.x, v.corner.y * 0.5 + 0.5);
    o.color  = v.color;
    o.params = float4(isLaser ? v.endInt.w : max(v.endInt.w, 0.5), tier, endOn, thick);
    return o;
}

#pragma warning(disable : 4000) // the compiler loses track of the many returns
float4 TracerColor(TracerVSOut i)
{
    // Rendered with premultiplied hybrid blend (SrcBlend = ONE, DestBlend = INV_SRC_ALPHA):
    //   dst.rgb = out.rgb + dst.rgb * (1.0 - out.a)
    // This gives razor-thin small-arms & M95 sniper traces crisp chroma & supersonic-vapor contrast
    // even against glaring Tropical Noon sunlit concrete, sand & white clouds — with ZERO bloom blowout —
    // while keeping rockets, shells, commander beacons & FLIR predominantly additive HDR!
    float rawInt = i.params.x;
    float tier   = i.params.y;
    float endOn  = i.params.z;

    if (rawInt < 0.0)
    {
        float absInt    = abs(rawInt);
        float acrossL   = abs(i.uv.y - 0.5) * 2.0;
        float edge      = saturate(1.0 - acrossL);
        float beamShape = pow(edge, 1.15);
        float core      = pow(edge, 2.00);
        float alpha     = saturate(max(i.color.a, 0.95) * smoothstep(0.02, 0.62, edge));
        if (gThermalParams.x > 0.5)
        {
            float tLas = (1.60 + core * 1.40) * alpha;
            return float4(tLas, tLas, tLas, 0.0);
        }
        float3 deepRed = float3(i.color.r, i.color.g * 0.12, i.color.b * 0.10);
        float3 hotCore = float3(i.color.r, i.color.g * 0.24, i.color.b * 0.18);
        float3 lasRgb  = lerp(deepRed, hotCore, core);
        float3 lasCol  = lasRgb * (1.85 + absInt * 0.34 * core);
        return float4(lasCol * beamShape, alpha);
    }

    float cappedInt = (tier < 1.5) ? clamp(rawInt, 0.75, 2.2) : clamp(rawInt, 0.85, 4.5);

    float across = abs(i.uv.y - 0.5) * 2.0;
    float gaussW = (tier < 1.5) ? exp(-across * across * 3.8) : exp(-across * across * 5.2);
    float coreW  = (tier < 1.5) ? exp(-across * across * 11.5) : exp(-across * across * 14.5);

    float tailFadeSmall = smoothstep(0.0, 0.08, i.uv.x)
                        * lerp(0.36, 1.0, smoothstep(0.0, 0.78, i.uv.x))
                        * (1.0 - smoothstep(0.96, 1.0, i.uv.x));
    float tailFadeHeavy = smoothstep(0.0, 0.14, i.uv.x) * (1.0 - smoothstep(0.90, 1.0, i.uv.x));
    float tailFade      = (tier < 1.5) ? tailFadeSmall : tailFadeHeavy;
    float tipHot        = pow(saturate(i.uv.x), 2.0);

    float streakMask = gaussW * tailFade;
    float streakCore = coreW * lerp(0.45, 1.0, tipHot) * tailFade;

    // End-on sniper/bullet radial glint (compact ~2.5-3 px visible ballistic bead straight down the scope)
    float2 dGlint    = (i.uv - 0.5) * 2.0;
    float  r2        = dot(dGlint, dGlint);
    float  glintMask = exp(-r2 * 3.4);
    float  glintCore = exp(-r2 * 10.0);

    float shapeMask = lerp(streakMask, glintMask, endOn);
    float coreMask  = lerp(streakCore, glintCore, endOn);

    if (gThermalParams.x > 0.5)
    {
        // Pure additive hot thermal heat signature on tracers & bullets in FLIR!
        float tBase = (tier < 1.5) ? 2.10 : 2.95;
        float tTr   = (tBase + coreMask * 1.95) * shapeMask * i.color.a;
        return float4(tTr, tTr, tTr, 0.0);
    }

    if (tier < 0.5)
    {
        // Tier 0: Thin Infantry Rifle / MG (~2.0 px TAA-crisp needle):
        // Rich warm amber-copper core (honoring weapon/team color) replaces glaring sunlit background cleanly without bloom!
        float occAlpha = saturate(shapeMask * clamp(i.color.a * 1.45, 0.75, 0.96));
        float3 satTint = pow(saturate(i.color.rgb), 1.80);
        float3 phosphorBody = satTint * float3(1.75, 0.88, 0.34) * lerp(0.88, 1.15, saturate(cappedInt * 0.55));
        float3 phosphorTip  = lerp(satTint, float3(1.0, 0.92, 0.62), 0.52) * (2.22 * lerp(0.90, 1.12, saturate(cappedInt * 0.55)));
        // Subtle warm-smoke outer fringe gives crisp definition against glaring white clouds/runway
        float3 outerSleeve  = satTint * 0.26 + float3(0.09, 0.06, 0.03);
        float  innerBlend   = smoothstep(0.16, 0.54, shapeMask);
        float3 col = lerp(outerSleeve, lerp(phosphorBody, phosphorTip, saturate(coreMask * 1.45)), innerBlend);
        return float4(col * occAlpha, occAlpha);
    }
    else if (tier < 1.5)
    {
        // Tier 1: M95 .50 Sniper / Heavy Ballistic Trace (~2.5-3 px crisp brass-ivory bullet + subtle supersonic vapor rim):
        // Outer 1 px smoky-bronze vapor sleeve guarantees instant readability on glaring sand/sky;
        // Inner 2 px hot brass-ivory bullet core reads cleanly on dark bunkers/foliage — ZERO sun-bloom!
        float occAlpha = saturate(shapeMask * clamp(i.color.a * 1.25, 0.78, 0.97));
        float3 vaporRim   = float3(0.22, 0.18, 0.13);
        float3 traceBody  = float3(1.68, 1.08, 0.38) * lerp(0.88, 1.12, saturate(cappedInt * 0.55));
        float3 bulletCore = float3(2.25, 1.82, 0.96) * lerp(0.90, 1.10, saturate(cappedInt * 0.55));
        float  bodyBlend  = smoothstep(0.18, 0.52, shapeMask);
        float3 col = lerp(vaporRim, lerp(traceBody, bulletCore, saturate(coreMask * 1.50)), bodyBlend);
        return float4(col * occAlpha, occAlpha);
    }
    else
    {
        // Tier 2: Rockets, Tank Shells, Autocannons & Tactical Beacons (predominantly additive HDR glow!)
        float alpha = saturate(shapeMask * i.color.a);
        float3 tipTint = float3(1.0, 0.96, 0.86);
        float3 col = lerp(i.color.rgb * (cappedInt * 0.92), tipTint * (cappedInt * 1.30), saturate(coreMask));
        return float4(col * (alpha * shapeMask), alpha * 0.16);
    }
}

float4 TracerPS(TracerVSOut i) : SV_TARGET
{
    float4 c = TracerColor(i);
    return float4(c.rgb * B3EmitScale(), c.a);
}
)HLSL";

// ============================================================================
// 9. GPU-Instanced Explosions, Fireballs, Smoke & Impact Plumes (48B ParticleInstance)
// ============================================================================
inline constexpr const char* kParticleBody = R"HLSL(
struct ParticleVSIn
{
    float2 corner   : POSITION;
    float4 posSize  : INST_POS_SIZE;
    float4 color    : INST_COLOR;
    float  ageFrac  : INST_AGE;
    uint   type     : INST_TYPE;
    float  rotation : INST_ROT;
    float  emissive : INST_EMISSIVE;
};

struct ParticleVSOut
{
    float4 pos      : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : TEXCOORD1;
    float4 extra    : TEXCOORD2;
    float4 worldRad : TEXCOORD3; // xyz = world pos, w = billboard radius
    float2 billUV   : TEXCOORD4; // camera-aligned [-1, 1] for world-accurate sun lighting
};

ParticleVSOut ParticleVS(ParticleVSIn v)
{
    float3 camRight = float3(gView._11, gView._21, gView._31);
    float3 camUp    = float3(gView._12, gView._22, gView._32);

    if (v.type == 6u) { // a flame out of a muzzle
        ParticleVSOut f = (ParticleVSOut)0;
        float reach;
        float3 at = FlameCorner(v.posSize.xyz, v.color.xyz, v.posSize.w, v.corner, gCamPosTime.xyz, camRight, f.uv, reach);
        f.pos = mul(float4(at, 1.0), gViewProj);
        f.color = float4(reach, v.rotation, v.emissive, v.color.w);
        f.extra = float4(6.0, v.ageFrac, v.rotation, v.emissive);
        f.worldRad = float4(at, v.posSize.w);
        return f;
    }

    // Keep hot shrapnel sparks aligned straight along their velocity/rotation axis; swirl fire & smoke gently
    float spinRate = (v.type == 4u && v.emissive > 1.85) ? 0.0 : ((v.type == 0u) ? 0.25 : 0.95);
    bool gunFlash = v.type == 0u && v.rotation > 90.0; // stands still, its shape comes from its number
    float rot = gunFlash ? 0.0 : v.rotation + v.ageFrac * spinRate;
    float c = cos(rot), s = sin(rot);
    float2 rc = float2(v.corner.x * c - v.corner.y * s, v.corner.x * s + v.corner.y * c);

    float3 wp = v.posSize.xyz + (camRight * rc.x + camUp * rc.y) * v.posSize.w * (gunFlash ? 0.6 : 1.0);

    ParticleVSOut o;
    o.pos      = mul(float4(wp, 1.0), gViewProj);
    o.uv       = v.corner;
    o.color    = v.color;
    o.extra    = float4(float(v.type), v.ageFrac, v.rotation, v.emissive);
    o.worldRad = float4(wp, max(v.posSize.w, 0.05));
    o.billUV   = rc;
    return o;
}

float3 ParticleBlackbodyFire(float temp)
{
    // Authentic Turncoat / TC physical blackbody fire temperature ramp:
    //   0.00..0.28 -> dark charcoal soot / cooling crimson-charcoal embers
    //   0.28..0.68 -> jagged incandescent amber-orange flame tongues
    //   0.68..1.00 -> hot golden-white plasma core (rich fiery chroma, never flat white-out!)
    float3 charcoal = float3(0.018, 0.013, 0.011);
    float3 crimson  = float3(0.76, 0.048, 0.004);
    float3 amber    = float3(1.85, 0.34, 0.018);
    float3 gold     = float3(2.55, 1.02, 0.10);
    float3 plasma   = float3(3.15, 2.35, 1.15);

    float3 c = lerp(charcoal, crimson, smoothstep(0.08, 0.30, temp));
    c = lerp(c, amber,  smoothstep(0.28, 0.56, temp));
    c = lerp(c, gold,   smoothstep(0.54, 0.80, temp));
    c = lerp(c, plasma, smoothstep(0.78, 0.99, temp));
    return c;
}

#pragma warning(disable : 4000) // the compiler loses track of the many returns
float4 ParticleColor(ParticleVSOut i)
{
    if (i.extra.x > 5.5) { // a flame out of a muzzle
        float2 fl = GunFlame(i.uv, i.color.x, i.color.y, i.color.z, saturate(i.extra.y));
        float much = fl.x * i.color.w;
        if (much < 0.0004) discard;
        if (gThermalParams.x > 0.5) { float warm = (3.0 + fl.y * 2.5) * much; return float4(warm, warm, warm, much * 0.35); }
        return float4(FlameColour(fl.y, i.color.y, i.color.z) * much, much * 0.25);
    }
    float r = length(i.uv);
    if (r > 1.0) discard;

    float type     = i.extra.x;
    float age01    = saturate(i.extra.y);
    float seed     = i.extra.z;
    float emissive = i.extra.w;
    float t        = gCamPosTime.w;

    float2 seedOff = float2(seed * 7.31, seed * 4.17);
    float  n1 = ValueNoise2D(i.uv * 2.5 + float2(seedOff.x, age01 * 2.1));
    float  n2 = ValueNoise2D(i.uv * 5.4 - float2(seedOff.y, age01 * 3.4));
    float  fbm = n1 * 0.66 + n2 * 0.34;
    // Strict circular edge fade before r = 1.0 prevents any harsh billboard square corners!
    float  edgeGuard = 1.0 - smoothstep(0.75, 0.99, r);

    float3 camRight = float3(gView._11, gView._21, gView._31);
    float3 camUp    = float3(gView._12, gView._22, gView._32);
    float3 toCam    = normalize(gCamPosTime.xyz - i.worldRad.xyz);
    float3 sunDir   = normalize(gSunDirIntensity.xyz);
    float3 sunLin   = SrgbToLinear(gSunColor.rgb);
    float  sunInt   = max(gSunDirIntensity.w, 0.28);

    // ------------------------------------------------------------------------
    // 1. SparkBlood (type == 4): Hot Shrapnel Spark Streaks OR Crimson Blood!
    // ------------------------------------------------------------------------
    if (type > 3.5 && type < 4.5)
    {
        bool isHotSpark = (emissive > 1.85) || (i.color.g > 0.22);
        if (isHotSpark)
        {
            // Elongated rotation-aligned blazing incandescent shrapnel spark & ember streak!
            float along = i.uv.x;
            float perp  = i.uv.y * 5.2;
            float taper = lerp(0.55, 1.55, saturate(along * 0.5 + 0.5));
            float streakD = sqrt(along * along * 0.95 + (perp * taper) * (perp * taper));
            float lifeFade = 1.0 - smoothstep(0.68, 1.0, age01);
            float streakMask = (1.0 - smoothstep(0.08, 0.90, streakD)) * edgeGuard * lifeFade;
            if (streakMask < 0.008) discard;

            float headHot = smoothstep(-0.35, 0.58, along) * (1.0 - smoothstep(0.0, 0.45, abs(perp)));
            float coolMix = saturate(1.0 - age01 * 0.65);
            float3 tailCol = lerp(float3(0.75, 0.08, 0.01), float3(2.8, 0.64, 0.06), coolMix);
            float3 headCol = lerp(float3(2.4, 0.65, 0.08), float3(6.0, 4.8, 2.5), coolMix);
            float3 sparkCol = lerp(tailCol, headCol, headHot) * clamp(emissive * 0.30, 0.75, 2.2);
            float  alpha = saturate(streakMask * i.color.a);

            if (gThermalParams.x > 0.5)
            {
                float tSpark = lerp(3.0, 1.1, age01) * alpha;
                return float4(tSpark, tSpark, tSpark, alpha * 0.35);
            }
            return float4(sparkCol * alpha, alpha * 0.25);
        }

        // Sprint 29: Authentic Deep Arterial Crimson Blood Splatters & Multi-Droplet Hit Mist!
        // Preserved intact for blood hits (emissive <= 1.85 && color.g <= 0.22).
        float spread = lerp(0.74, 1.04, age01);
        float rCore  = r + (fbm - 0.5) * 0.36;
        float mistMask = (1.0 - smoothstep(0.16, 0.76, rCore)) * edgeGuard;

        float droplets = 0.0;
        [unroll]
        for (int di = 0; di < 7; ++di)
        {
            float fi = float(di);
            float aD = Hash12(float2(seed * 13.7 + fi * 5.1, fi * 11.3 + 1.7)) * 6.2831853;
            float radD = lerp(0.22, 0.74, Hash12(float2(fi * 7.9 + 2.3, seed * 19.1 + fi * 3.7))) * spread;
            float2 dirD = float2(cos(aD), sin(aD));
            float2 cenD = dirD * radD;
            float2 delta = i.uv - cenD;
            float along = dot(delta, dirD) * 0.62;
            float perp  = dot(delta, float2(-dirD.y, dirD.x)) * 1.48;
            float szD = lerp(0.085, 0.165, Hash12(float2(seed * 3.1 + fi * 9.7, fi * 4.3)));
            float dMask = 1.0 - smoothstep(szD * 0.42, szD, sqrt(along * along + perp * perp));
            droplets = max(droplets, dMask);
        }

        float lifeFade = 1.0 - smoothstep(0.70, 1.0, age01);
        float splatMask = saturate(max(mistMask * 0.72, droplets * 0.98)) * edgeGuard;
        float alpha = saturate(splatMask * max(i.color.a, 0.85) * lifeFade);
        if (alpha < 0.008) discard;

        float  nz    = sqrt(saturate(1.0 - dot(i.billUV, i.billUV)));
        float3 puffN = normalize(camRight * (i.billUV.x + (n1 - 0.5) * 0.35)
                               + camUp    * (i.billUV.y + (n2 - 0.5) * 0.35)
                               + toCam    * max(nz, 0.28));

        float  sunWrap     = saturate(dot(puffN, sunDir) * 0.65 + 0.35);
        float3 deepCrimson = float3(0.18, 0.004, 0.004);
        float3 richSunRed  = float3(0.42, 0.012, 0.012);
        float  coreMix     = saturate(droplets * 0.75 + (1.0 - fbm) * 0.35);
        float3 bloodAlbedo = lerp(richSunRed, deepCrimson, coreMix);

        float3 lighting = sunLin * sunInt * (0.58 * sunWrap + 0.16)
                        + ComputeHemisphereAmbient(puffN) * 0.75;
        float3 H = normalize(sunDir + toCam);
        float  wetSpec = pow(saturate(dot(puffN, H)), 24.0) * droplets * 0.28;
        float3 col = bloodAlbedo * lighting + float3(0.55, 0.06, 0.05) * wetSpec;
        col = ApplyAtmosphericFog(col, i.worldRad.xyz);

        if (gThermalParams.x > 0.5)
        {
            float tBlood = lerp(1.35, 0.55, age01);
            return float4(tBlood * alpha, tBlood * alpha, tBlood * alpha, alpha * 0.72);
        }
        return float4(col * alpha, alpha);
    }

    // ------------------------------------------------------------------------
    // 2. MuzzleFlash (type == 0): Crisp Star-Shaped Tactical Flash & Laser/C4 Red Dot
    // ------------------------------------------------------------------------
    if (type < 0.5)
    {
        if (i.color.g < 0.25 && i.color.b < 0.20 && i.worldRad.w < 0.12)
        {
            float coreD = exp(-r * r * 5.0);
            float dotMask = saturate(max(coreD, 1.0 - smoothstep(0.28, 0.92, r)) * edgeGuard);
            if (dotMask < 0.01) discard;
            float3 laserCol = SrgbToLinear(i.color.rgb) * (1.8 + coreD * 3.2);
            float dotAlpha = saturate(dotMask * i.color.a * 0.94);
            if (gThermalParams.x > 0.5)
            {
                return float4(2.4 * dotMask, 2.4 * dotMask, 2.4 * dotMask, dotAlpha * 0.5);
            }
            return float4(laserCol * dotAlpha, dotAlpha);
        }
        float camDistM = length(i.worldRad.xyz - gCamPosTime.xyz);
        float nearCamFadeM = (i.worldRad.w > 1.8) ? smoothstep(1.2, 6.2, camDistM) : 1.0;
        if (seed > 90.0)
        {
            // A gun: every shot has a flash of its own
            float shot = 1.0 + round((seed - 100.530965) / 6.2831853 * 255.0);
            float2 fl = MuzzleFlash(i.uv, shot);
            float much = fl.x * i.color.a * (1.0 - age01 * 0.45) * nearCamFadeM;
            if (much < 0.0004) discard;
            if (gThermalParams.x > 0.5)
            {
                float tGun = (3.0 + fl.y * 2.5) * much;
                return float4(tGun, tGun, tGun, much * 0.35);
            }
            return float4(FlashColour(i.color.rgb, emissive, fl.y, shot) * much, much * 0.25);
        }
        float ang = atan2(i.uv.y, i.uv.x);
        float star6 = 0.50 + 0.50 * cos(ang * 6.0 + seed * 3.0);
        float star3 = 0.50 + 0.50 * cos(ang * 3.0 - seed * 5.0);
        float rays  = pow(star6, 2.6) * 0.68 + pow(star3, 3.2) * 0.32;
        float starR = r / max(0.30 + rays * 0.68, 0.14);
        float flashMask = (1.0 - smoothstep(0.16, 0.96, starR)) * edgeGuard;
        float core = exp(-r * r * 14.0);
        float emMult = clamp(emissive, 0.8, 2.6);
        float3 flashCol = lerp(SrgbToLinear(i.color.rgb) * (emMult * 1.9), float3(4.2, 3.2, 1.4), core * 0.78);
        float intensity = saturate(max(flashMask, core)) * i.color.a * (1.0 - age01 * 0.45) * nearCamFadeM;
        if (intensity < 0.005) discard;

        if (gThermalParams.x > 0.5)
        {
            float tFlash = (3.0 + core * 2.5) * intensity;
            return float4(tFlash, tFlash, tFlash, intensity * 0.35);
        }
        return float4(flashCol * intensity, intensity * 0.25);
    }

    // ------------------------------------------------------------------------
    // 3. ExplosionFire (type == 1): Turncoat / TC Domain-Warped Turbulent Fireball!
    // ------------------------------------------------------------------------
)HLSL" R"HLSL(
    if (type < 1.5 || emissive > 0.35)
    {
        float camDistP = length(i.worldRad.xyz - gCamPosTime.xyz);
        float nearCamFade = (i.worldRad.w > 1.8) ? smoothstep(1.2, 6.2, camDistP) : 1.0;

        // Preserve cyan StealthHeli Mach turbo exhaust plumes
        if (i.color.b > i.color.r * 1.25)
        {
            float2 pC = i.uv * 2.8 + float2(seed * 5.1, -age01 * 3.2);
            float  fC = Fbm4(pC);
            float  mC = smoothstep(0.95, 0.14, r + (fC - 0.5) * 0.52) * edgeGuard * nearCamFade;
            if (mC < 0.005) discard;
            float3 cCol = lerp(SrgbToLinear(i.color.rgb) * 2.8, float3(2.8, 4.4, 5.5), exp(-r * r * 6.0));
            return float4(cCol * mC * i.color.a, mC * i.color.a * 0.35);
        }

        // Animated 2-stage domain-warped 4-octave FBM + ridged flame tongues
        float2 baseP = i.uv * 2.75 + float2(seed * 9.13, seed * 5.71 - age01 * 2.4 - t * 0.65);
        float2 warp = float2(
            Fbm4(baseP * 0.85 + float2(3.7, 11.2)) - 0.5,
            Fbm4(baseP * 0.85 + float2(17.9, 5.3)) - 0.5
        );
        float2 pW = baseP + warp * 1.48;
        float  fbmMain = Fbm4(pW);
        float  fbmFine = ValueNoise2D(pW * 3.1 + float2(0.0, -t * 1.4));
        float  ridge   = 1.0 - abs(fbmFine * 2.0 - 1.0);
        float  turb    = fbmMain * 0.64 + fbmFine * 0.22 + ridge * 0.14;

        // Irregular ragged flame silhouette eroded by animated FBM as age01 progresses (ZERO circular halo!)
        float billowDist = r + (0.50 - turb) * 0.96 + age01 * 0.22;
        float silhouette = (1.0 - smoothstep(0.26, 0.84, billowDist)) * edgeGuard * nearCamFade;
        if (silhouette < 0.006) discard;

        // 3D volumetric normal (top-side directional sun + dark underbelly self-shadowing!)
        float  nz = sqrt(saturate(1.0 - dot(i.billUV, i.billUV)));
        float  gx = ValueNoise2D(pW + float2(0.16, 0.0)) - ValueNoise2D(pW - float2(0.16, 0.0));
        float  gy = ValueNoise2D(pW + float2(0.0, 0.16)) - ValueNoise2D(pW - float2(0.0, 0.16));
        float3 volN = normalize(camRight * (i.billUV.x * 0.72 + gx * 1.55)
                              + camUp    * (i.billUV.y * 0.72 + gy * 1.55)
                              + toCam    * max(nz, 0.25));

        // Authentic physical blackbody temperature evolution across age01:
        //   0.00..0.18 -> blinding white-yellow plasma core
        //   0.18..0.55 -> jagged incandescent amber-orange flame tongues
        //   0.45..1.00 -> cooling deep crimson-charcoal embers & dense dark soot-black smoke shell
        float flashPulse = 1.0 - smoothstep(0.0, 0.18, age01);
        float coolingEnv = 1.0 - smoothstep(0.16, 0.88, age01);
        float coreShape  = saturate(1.0 - r * 1.24);
        float emDrive    = saturate((emissive - 1.2) / 6.0);

        float tempRaw = coreShape * lerp(0.42, 1.08, coolingEnv)
                      + flashPulse * 0.62 * saturate(1.0 - r * 1.35)
                      + (turb - 0.48) * 1.04
                      + ridge * 0.26 * coolingEnv
                      + emDrive * 0.24 * coolingEnv
                      - smoothstep(0.26, 0.92, age01) * 0.58;
        float temp = saturate(tempRaw);

        // Directional sun-lit billowing charcoal soot shell wrapping around the fire
        float  sunWrap   = saturate(dot(volN, sunDir) * 0.62 + 0.38);
        float  underAO   = lerp(0.40, 1.08, saturate(volN.y * 0.55 + 0.52));
        float  creviceAO = lerp(0.42, 1.16, fbmMain);
        float3 sootCol   = float3(0.020, 0.018, 0.016)
                         * (sunLin * sunInt * (0.64 * sunWrap + 0.12) + ComputeHemisphereAmbient(volN) * 0.84 * underAO)
                         * creviceAO;
        sootCol = ApplyAtmosphericFog(sootCol, i.worldRad.xyz);

        // HDR blackbody incandescent fire + glowing crimson ember cracks in outer soot
        float3 fireCol    = ParticleBlackbodyFire(temp) * (0.60 + emDrive * 0.52);
        float  fireMask   = smoothstep(0.24, 0.62, temp);
        float  emberCrack = smoothstep(0.16, 0.34, temp) * (1.0 - fireMask) * (1.0 - age01 * 0.45);

        // Premultiplied alpha composite: dense dark soot occludes sky/terrain while hot plasma emits HDR glow!
        float  lifeEnv    = 1.0 - smoothstep(0.76, 1.0, age01);
        float  sootAlpha  = saturate(silhouette * lerp(0.55, 0.92, smoothstep(0.12, 0.55, age01)) * saturate(i.color.a * 1.25 + 0.15) * lifeEnv);
        float  fireWeight = silhouette * fireMask * saturate(i.color.a * 1.25 + 0.10) * lifeEnv;
        float3 finalRgb   = sootCol * sootAlpha * (1.0 - fireMask * 0.68)
                          + fireCol * fireWeight
                          + float3(0.72, 0.08, 0.01) * (emberCrack * silhouette * lifeEnv);
        float  outAlpha   = saturate(max(sootAlpha, fireWeight * 0.62));

        if (gThermalParams.x > 0.5)
        {
            float tFire = (1.4 + temp * 4.2) * silhouette * lifeEnv;
            return float4(tFire, tFire, tFire, outAlpha * 0.55);
        }
        return float4(finalRgb, outAlpha);
    }

    // ------------------------------------------------------------------------
    // 4. Smoke (type == 2), Grainy DirtPuff (type == 3), Frothy WaterSplash (type == 5)
    // ------------------------------------------------------------------------
    float rad = i.worldRad.w;
    float camDistP = length(i.worldRad.xyz - gCamPosTime.xyz);
    float nearCamFade = (rad > 1.8) ? smoothstep(1.2, 6.2, camDistP) : 1.0;
    bool  isDirt   = (type > 2.5 && type < 3.5);
    bool  isSplash = (type > 4.5);

    // Multi-octave domain-warped billowing cloud (zero flat circular disc!)
    float2 cloudP = i.uv * (isDirt ? 3.2 : 2.6) + float2(seed * 6.73, seed * 3.91 - age01 * 1.65);
    float2 cloudW = float2(
        Fbm4(cloudP * 0.82 + float2(5.1, 9.7)) - 0.5,
        Fbm4(cloudP * 0.82 + float2(14.3, 2.8)) - 0.5
    );
    float2 pCW   = cloudP + cloudW * (isDirt ? 0.95 : 1.32);
    float  billow = Fbm4(pCW);
    float  grit   = ValueNoise2D(pCW * 3.2 + float2(7.3, 13.1));
    float  grain  = ValueNoise2D(pCW * 7.6 + float2(19.2, 4.7));

    float  turbC = isDirt ? (billow * 0.50 + grit * 0.30 + grain * 0.20)
                          : (billow * 0.72 + grit * 0.28);
    float  dissolve = smoothstep(0.55, 1.0, age01) * 0.28;
    float  erodeDist = r + (0.48 - turbC) * (isDirt ? 0.86 : 0.78) + dissolve;
    float  cloudMask = (1.0 - smoothstep(0.26, 0.88, erodeDist)) * edgeGuard;

    if (isDirt)
    {
        // Chunky earth clods & rubble speckles inside kicked-up dirt spray!
        float clods = smoothstep(0.66, 0.82, grain) * (1.0 - smoothstep(0.32, 0.92, r));
        cloudMask = saturate(cloudMask + clods * 0.45);
    }
    else if (isSplash)
    {
        float spray = smoothstep(0.56, 0.80, grit) * (1.0 - smoothstep(0.28, 0.94, r));
        cloudMask = saturate(cloudMask * 0.86 + spray * 0.48);
    }

    float smallPuffGain = lerp(0.94, 0.82, smoothstep(0.35, 1.15, rad));
    float density = isSplash ? 0.88 : smallPuffGain;
    float alpha = saturate(cloudMask * i.color.a * density * nearCamFade);
    if (alpha < 0.004) discard;

    // 3D volumetric normal perturbed by FBM gradient for top-side sun + underbelly self-shadowing!
    float  nz  = sqrt(saturate(1.0 - dot(i.billUV, i.billUV)));
    float  gx  = ValueNoise2D(pCW + float2(0.16, 0.0)) - ValueNoise2D(pCW - float2(0.16, 0.0));
    float  gy  = ValueNoise2D(pCW + float2(0.0, 0.16)) - ValueNoise2D(pCW - float2(0.0, 0.16));
    float3 puffN = normalize(camRight * (i.billUV.x * 0.78 + gx * 1.65)
                           + camUp    * (i.billUV.y * 0.78 + gy * 1.65)
                           + toCam    * max(nz, 0.22));

    float  sunWrap = saturate(dot(puffN, sunDir) * 0.62 + 0.38);
    float  sunRim  = pow(saturate(1.0 - nz), 2.0) * saturate(dot(puffN, sunDir) * 0.55 + 0.45);
    float  underAO = lerp(0.44, 1.08, saturate(puffN.y * 0.55 + 0.50));

    float3 albedo = SrgbToLinear(i.color.rgb);
    if (isDirt)
    {
        float clodDark = smoothstep(0.65, 0.81, grain);
        albedo = lerp(albedo * lerp(0.75, 1.16, grit), albedo * 0.32, clodDark * 0.65);
    }

    float  dirGain = isSplash ? 0.72 : 0.64;
    float  rimGain = isSplash ? 0.42 : 0.32;
    float3 lighting = sunLin * sunInt * (dirGain * sunWrap + rimGain * sunRim)
                    + ComputeHemisphereAmbient(puffN) * (1.06 * underAO);
    float  puffContrast = lerp(0.56, 1.20, billow);
    float3 col = albedo * lighting * puffContrast;
    col = ApplyAtmosphericFog(col, i.worldRad.xyz);

    if (gThermalParams.x > 0.5)
    {
        float tSmoke = lerp(0.55, 0.24, age01) * saturate(sunWrap * 0.5 + 0.5);
        return float4(tSmoke * alpha, tSmoke * alpha, tSmoke * alpha, alpha * 0.65);
    }
    return float4(col * alpha, alpha);
}

float4 ParticlePS(ParticleVSOut i) : SV_TARGET
{
    float4 c = ParticleColor(i);
    return float4(c.rgb * B3EmitScale(), c.a);
}
)HLSL";

// ============================================================================
// 10. Fast Half-Res Screen-Space Ambient Occlusion (8-Tap Hemisphere + Bilateral Blur)
// ============================================================================
inline constexpr const char* kSsaoShader = R"HLSL(
cbuffer SsaoCB : register(b0)
{
    row_major float4x4 gSsaoProj;
    row_major float4x4 gSsaoInvProj;
    float4 gSsaoParams0; // xy = texelSize (1/w, 1/h), z = radius (1.45m), w = bias (0.045m)
    float4 gSsaoParams1; // x = intensity, y = maxDist, zw = blurDir
    float4 gSunViewDir;  // xyz = normalized view-space sun dir (toward sun), w = sscsStrength [0..1]
    float4 gSscsParams;  // x = maxRayDist (0.68m), y = thickness (0.12m), z = maxCamDist (48m), w = frameIndex
};

Texture2D<float> gDepthTex : register(t0);
Texture2D<float> gSsaoTex  : register(t1);
SamplerState     gPointClamp  : register(s0);
SamplerState     gLinearClamp : register(s1);

struct SsaoVSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

static const float3 kHemisphere8[8] =
{
    float3( 0.25,  0.18, 0.14),
    float3(-0.32,  0.24, 0.22),
    float3( 0.18, -0.42, 0.28),
    float3(-0.46, -0.28, 0.35),
    float3( 0.58,  0.12, 0.42),
    float3(-0.18,  0.64, 0.48),
    float3( 0.42, -0.58, 0.58),
    float3(-0.68,  0.34, 0.64)
};

float SsaoHash(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float3 ReconstructViewPos(float2 uv, float depth)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float4 vp = mul(float4(ndc, depth, 1.0), gSsaoInvProj);
    return vp.xyz / max(abs(vp.w), 1e-5);
}

float4 SsaoPS(SsaoVSOut i) : SV_TARGET
{
    float depth = gDepthTex.SampleLevel(gPointClamp, i.uv, 0);
    if (depth >= 0.99985) return float4(1.0, 1.0, 1.0, 1.0);

    float3 viewPos = ReconstructViewPos(i.uv, depth);
    float distFade = 1.0 - smoothstep(gSsaoParams1.y * 0.55, gSsaoParams1.y, viewPos.z);
    if (distFade <= 0.005) return float4(1.0, 1.0, 1.0, 1.0);

    // Reconstruct crisp view-space normal from adjacent depth samples (avoids half-res quad blocks!)
    float2 tx = gSsaoParams0.xy;
    float dR = gDepthTex.SampleLevel(gPointClamp, i.uv + float2(tx.x, 0.0), 0);
    float dL = gDepthTex.SampleLevel(gPointClamp, i.uv - float2(tx.x, 0.0), 0);
    float dD = gDepthTex.SampleLevel(gPointClamp, i.uv + float2(0.0, tx.y), 0);
    float dU = gDepthTex.SampleLevel(gPointClamp, i.uv - float2(0.0, tx.y), 0);

    float3 pR = ReconstructViewPos(i.uv + float2(tx.x, 0.0), dR);
    float3 pL = ReconstructViewPos(i.uv - float2(tx.x, 0.0), dL);
    float3 pD = ReconstructViewPos(i.uv + float2(0.0, tx.y), dD);
    float3 pU = ReconstructViewPos(i.uv - float2(0.0, tx.y), dU);

    float3 dX = (abs(pR.z - viewPos.z) < abs(viewPos.z - pL.z)) ? (pR - viewPos) : (viewPos - pL);
    float3 dY = (abs(pD.z - viewPos.z) < abs(viewPos.z - pU.z)) ? (pD - viewPos) : (viewPos - pU);
    // In D3D LH view space: +X right, +Y up, +Z forward; dX is +X, dY is -Y => cross(dX, dY) points -Z (toward camera)
    float3 viewN = normalize(cross(dX, dY));
    if (viewN.z > 0.0) viewN = -viewN;

    float angle = SsaoHash(i.pos.xy) * 6.2831853;
    float3 randVec = float3(cos(angle), sin(angle), 0.0);
    float3 tangent = normalize(randVec - viewN * dot(randVec, viewN));
    float3 bitangent = cross(viewN, tangent);
    float3x3 TBN = float3x3(tangent, bitangent, viewN);

    float radius = gSsaoParams0.z * clamp(viewPos.z * 0.045, 0.45, 2.2);
    float bias   = gSsaoParams0.w * clamp(viewPos.z * 0.04, 0.5, 4.0);
    float occ = 0.0;

    [unroll]
    for (int k = 0; k < 8; ++k)
    {
        float3 sampleDir = mul(kHemisphere8[k], TBN);
        float3 samplePos = viewPos + sampleDir * radius;

        float4 proj = mul(float4(samplePos, 1.0), gSsaoProj);
        if (proj.w <= 1e-4) continue;
        float2 suv = float2(proj.x / proj.w * 0.5 + 0.5, -proj.y / proj.w * 0.5 + 0.5);
        if (suv.x < 0.001 || suv.x > 0.999 || suv.y < 0.001 || suv.y > 0.999) continue;

        float sDepth = gDepthTex.SampleLevel(gPointClamp, suv, 0);
        float3 occPos = ReconstructViewPos(suv, sDepth);

        float dz = samplePos.z - occPos.z;
        float rangeCheck = smoothstep(0.0, 1.0, radius / max(abs(viewPos.z - occPos.z), 1e-4));
        occ += step(bias, dz) * rangeCheck;
    }

    float ao = 1.0 - (occ / 8.0) * gSsaoParams1.x * distFade;
    ao = saturate(ao);
    return float4(ao, ao, ao, 1.0);
}

float4 SsaoBlurPS(SsaoVSOut i) : SV_TARGET
{
    static const float w[4] = { 0.34, 0.26, 0.16, 0.07 };
    float centerDepth = gDepthTex.SampleLevel(gPointClamp, i.uv, 0);
    float centerPosZ  = ReconstructViewPos(i.uv, centerDepth).z;
    float centerAO    = gSsaoTex.SampleLevel(gLinearClamp, i.uv, 0);

    if (centerDepth >= 0.99985) return float4(1.0, 1.0, 1.0, 1.0);

    float sum = centerAO * w[0];
    float wSum = w[0];
    float2 stepUV = gSsaoParams0.xy * gSsaoParams1.zw * 1.5;

    [unroll]
    for (int k = 1; k < 4; ++k)
    {
        float2 uvP = i.uv + stepUV * float(k);
        float2 uvN = i.uv - stepUV * float(k);

        float zP = ReconstructViewPos(uvP, gDepthTex.SampleLevel(gPointClamp, uvP, 0)).z;
        float zN = ReconstructViewPos(uvN, gDepthTex.SampleLevel(gPointClamp, uvN, 0)).z;

        float edgeP = exp(-abs(zP - centerPosZ) * 1.35);
        float edgeN = exp(-abs(zN - centerPosZ) * 1.35);

        float wpP = w[k] * edgeP;
        float wpN = w[k] * edgeN;

        sum += gSsaoTex.SampleLevel(gLinearClamp, uvP, 0) * wpP;
        sum += gSsaoTex.SampleLevel(gLinearClamp, uvN, 0) * wpN;
        wSum += wpP + wpN;
    }

    float ao = saturate(sum / max(wSum, 1e-4));
    return float4(ao, ao, ao, 1.0);
}

float4 SsaoApplyPS(SsaoVSOut i) : SV_TARGET
{
    float depth = gDepthTex.SampleLevel(gPointClamp, i.uv, 0);
    if (depth >= 0.99985) return float4(1.0, 1.0, 1.0, 1.0);

    float ao = gSsaoTex.SampleLevel(gLinearClamp, i.uv, 0);
    // Slightly cool-tinted ambient occlusion (grounds buildings, walls, INTERCEPTOR, StealthHeli & boots!)
    float3 aoTint = lerp(float3(0.46, 0.48, 0.53), float3(1.0, 1.0, 1.0), ao);

    // Sprint 32: Ultra-Fast Full-Res 6-Step Screen-Space Sun Contact Shadows (SSCS)
    // Casts razor-sharp grounding micro-shadows under every vehicle tire, soldier boot,
    // building windowsill/doorframe & 3D rubble chunk (< 0.14 ms on RTX 4090!).
    // Strictly gated to daytime sun visibility and cleanly disabled in FLIR / TV-CRT / Night!
    float sscsStrength = gSunViewDir.w;
    if (sscsStrength > 0.005)
    {
        float3 viewPos = ReconstructViewPos(i.uv, depth);
        float maxCamDist = max(gSscsParams.z, 12.0);
        float camFade = 1.0 - smoothstep(maxCamDist * 0.62, maxCamDist, viewPos.z);
        if (camFade > 0.005 && viewPos.z > 0.15)
        {
            // Full-res 4-tap view-space normal prevents self-shadowing on grazing slopes
            float2 tx = gSsaoParams0.xy;
            float dR = gDepthTex.SampleLevel(gPointClamp, i.uv + float2(tx.x, 0.0), 0);
            float dL = gDepthTex.SampleLevel(gPointClamp, i.uv - float2(tx.x, 0.0), 0);
            float dD = gDepthTex.SampleLevel(gPointClamp, i.uv + float2(0.0, tx.y), 0);
            float dU = gDepthTex.SampleLevel(gPointClamp, i.uv - float2(0.0, tx.y), 0);

            float3 pR = ReconstructViewPos(i.uv + float2(tx.x, 0.0), dR);
            float3 pL = ReconstructViewPos(i.uv - float2(tx.x, 0.0), dL);
            float3 pD = ReconstructViewPos(i.uv + float2(0.0, tx.y), dD);
            float3 pU = ReconstructViewPos(i.uv - float2(0.0, tx.y), dU);

            float3 dX = (abs(pR.z - viewPos.z) < abs(viewPos.z - pL.z)) ? (pR - viewPos) : (viewPos - pL);
            float3 dY = (abs(pD.z - viewPos.z) < abs(viewPos.z - pU.z)) ? (pD - viewPos) : (viewPos - pU);
            float3 viewN = normalize(cross(dX, dY));
            if (viewN.z > 0.0) viewN = -viewN;

            float3 sunV = normalize(gSunViewDir.xyz);
            float facingMask = smoothstep(0.03, 0.24, dot(viewN, sunV));
            if (facingMask > 0.005)
            {
                // Interleaved Gradient Noise dither for razor-sharp, noise-free 6-step contact shadows
                float ign = frac(52.9829189 * frac(dot(i.pos.xy + float2(gSscsParams.w * 5.588238, gSscsParams.w * 5.588238), float2(0.06711056, 0.00583715))));
                float rayLen = gSscsParams.x * clamp(viewPos.z * 0.075, 0.55, 1.85);
                float minBias = max(0.015, viewPos.z * 0.0020);
                float thickness = gSscsParams.y * clamp(viewPos.z * 0.075, 0.65, 2.25);
                float3 rayOrigin = viewPos + viewN * (minBias * 0.85);

                float contactOcc = 0.0;
                [unroll]
                for (int s = 0; s < 6; ++s)
                {
                    float sf = (float(s) + 0.35 + ign * 0.55) / 6.0;
                    float3 sampleVP = rayOrigin + sunV * (sf * rayLen);
                    float4 proj = mul(float4(sampleVP, 1.0), gSsaoProj);
                    if (proj.w <= 0.08) break;
                    float2 suv = float2(proj.x / proj.w * 0.5 + 0.5, -proj.y / proj.w * 0.5 + 0.5);
                    if (suv.x < 0.002 || suv.x > 0.998 || suv.y < 0.002 || suv.y > 0.998) break;

                    float sDepth = gDepthTex.SampleLevel(gPointClamp, suv, 0);
                    if (sDepth < 0.99985)
                    {
                        float occZ = ReconstructViewPos(suv, sDepth).z;
                        float dz = sampleVP.z - occZ;
                        if (dz > minBias && dz < thickness)
                        {
                            float hit = smoothstep(minBias, minBias * 2.2, dz)
                                      * (1.0 - smoothstep(thickness * 0.55, thickness, dz));
                            float distW = lerp(1.0, 0.58, sf);
                            contactOcc = max(contactOcc, hit * distW);
                        }
                    }
                }

                float sscsDark = saturate(contactOcc * sscsStrength * camFade * facingMask * 0.78);
                float3 sscsTint = lerp(float3(1.0, 1.0, 1.0), float3(0.40, 0.43, 0.50), sscsDark);
                aoTint *= sscsTint;
            }
        }
    }

    return float4(aoTint, 1.0);
}
)HLSL";

// ============================================================================
// 11. HDR Post-Processing (Bloom Extract + Separable Blur + ACES Filmic Tonemap)
// ============================================================================
inline constexpr const char* kPostProcessShader = R"HLSL(
cbuffer PostCB : register(b0)
{
    float4 gPostParams0;     // x = texelSizeX, y = texelSizeY, z = bloomThreshold, w = bloomIntensity
    float4 gPostParams1;     // x = exposure, y = vignetteStrength, z = dirX, w = dirY
    float4 gSunScreenPos;    // xy = sun UV [0..1], z = sun_visible_dot (>0 in front), w = shaft_strength
    float4 gSunShaftCol;     // rgb = linear sun shaft tint color, w = time_sec (animated FLIR/TV CRT static)
    float4 gSensorParams;    // x = flirMode (0=Off, 1=WhiteHot, 2=BlackHot), y = tvMissileCam (0/1), z = screenH, w = heatHazeStrength [0..1]
    float4 gInjuryParams;    // x = injury_pink_amount [0..1], y = injury_grey_desat [0..1], z = player_alive (0/1), w = adsActive (0/1)
    float4 gShockwaveParams; // xy = shockwave_screen_uv [0..1], z = shockwave_radius [0..1.4], w = shockwave_intensity [0..1]
    float4 gCinemaParams;    // x = sunAnamorphicStrength [0..1], y = goldenHourWarmth [0..1], z = aspect, w = unused
    float4 gSensorColors[8]; // flirMode 3: infrared sight of a gun, from cold to hot
    float4 gScreenParams;    // x = exponent of the finished picture, 0 = none (BRIGHTNESS of the options)
};

float3 InfraredColor(float heat)
{
    float x = saturate(heat) * 7.0;
    uint k = min((uint)x, 6u);
    return lerp(gSensorColors[k].rgb, gSensorColors[k + 1u].rgb, x - (float)k);
}

Texture2D<float4> gSceneTex : register(t0);
Texture2D<float4> gBloomTex : register(t1);
SamplerState      gLinearClamp : register(s0);

struct FullscreenOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

FullscreenOut FullscreenVS(uint vid : SV_VertexID)
{
    FullscreenOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

float4 BloomExtractPS(FullscreenOut i) : SV_TARGET
{
    float2 t = gPostParams0.xy;
    float3 c0 = gSceneTex.Sample(gLinearClamp, i.uv + float2(-t.x, -t.y)).rgb;
    float3 c1 = gSceneTex.Sample(gLinearClamp, i.uv + float2( t.x, -t.y)).rgb;
    float3 c2 = gSceneTex.Sample(gLinearClamp, i.uv + float2(-t.x,  t.y)).rgb;
    float3 c3 = gSceneTex.Sample(gLinearClamp, i.uv + float2( t.x,  t.y)).rgb;

    float w0 = 1.0 / (1.0 + max(c0.r, max(c0.g, c0.b)));
    float w1 = 1.0 / (1.0 + max(c1.r, max(c1.g, c1.b)));
    float w2 = 1.0 / (1.0 + max(c2.r, max(c2.g, c2.b)));
    float w3 = 1.0 / (1.0 + max(c3.r, max(c3.g, c3.b)));
    float3 avg = (c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3) / max(w0 + w1 + w2 + w3, 1e-4);

    float luma = dot(avg, float3(0.2126, 0.7152, 0.0722));
    float threshold = gPostParams0.z;
    float knee = 0.5;
    float soft = clamp(luma - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-4);
    float contrib = max(soft, luma - threshold) / max(luma, 1e-4);
    return float4(avg * max(0.0, contrib), 1.0);
}

float4 BloomBlurPS(FullscreenOut i) : SV_TARGET
{
    static const float w[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
    float2 stepUV = gPostParams0.xy * gPostParams1.zw * 1.45;

    float3 sum = gSceneTex.Sample(gLinearClamp, i.uv).rgb * w[0];
    [unroll]
    for (int k = 1; k < 5; ++k)
    {
        sum += gSceneTex.Sample(gLinearClamp, i.uv + stepUV * k).rgb * w[k];
        sum += gSceneTex.Sample(gLinearClamp, i.uv - stepUV * k).rgb * w[k];
    }
    return float4(sum, 1.0);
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
)HLSL" R"HLSL(
float4 Brightened(float3 c) { return float4(gScreenParams.x > 0.0 ? pow(saturate(c), gScreenParams.x) : c, 1.0); }

float4 CompositePS(FullscreenOut i) : SV_TARGET
{
    float3 hdr   = gSceneTex.Sample(gLinearClamp, i.uv).rgb;
    float3 bloom = gBloomTex.Sample(gLinearClamp, i.uv).rgb;

    float flirMode = gSensorParams.x;
    float tvCam    = gSensorParams.y;
    float screenH  = max(gSensorParams.z, 360.0);
    float t        = gSunShaftCol.w;

    // Sprint 13: Real GPU FLIR Thermal Imaging (White-Hot / Black-Hot) & TC2 TV-Missile CRT Feed!
    if (tvCam > 0.5)
    {
        float luma = 0.0;
        if (flirMode > 0.5)
        {
            float rad = dot(hdr + bloom * 0.22, float3(0.299, 0.587, 0.114));
            float thermal = saturate((1.0 - exp(-max(rad, 0.0) * 1.15) - 0.04) * 1.08);
            luma = (flirMode >= 1.5) ? (1.0 - thermal) : thermal;
        }
        else
        {
            float3 tm = ACESFilm((hdr + bloom * gPostParams0.w) * gPostParams1.x);
            float3 srgb = pow(max(tm, 0.0), 1.0 / 2.2);
            luma = saturate((dot(srgb, float3(0.299, 0.587, 0.114)) - 0.05) * 1.16);
        }

        // Authentic TC2 monochrome phosphor green-gray TV video feed
        float3 crtDark  = float3(0.025, 0.045, 0.032);
        float3 crtMid   = float3(0.36, 0.50, 0.40);
        float3 crtLight = float3(0.84, 0.96, 0.87);
        float3 crtCol = (luma < 0.5)
            ? lerp(crtDark, crtMid, luma * 2.0)
            : lerp(crtMid, crtLight, (luma - 0.5) * 2.0);

        // Animated RF static noise, rolling horizontal sync bar, crisp CRT scanlines & dark corner vignette
        float rfNoise = (frac(sin(dot(i.pos.xy + float2(t * 173.7, t * 91.3), float2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.105;
        float rfBand  = smoothstep(0.92, 1.0, sin(i.uv.y * 16.0 - t * 6.2) * 0.5 + 0.5) * 0.045;
        float scan    = 0.89 + 0.11 * sin(i.uv.y * screenH * 3.14159265);
        float2 centered = i.uv * 2.0 - 1.0;
        float crtVig  = saturate(1.0 - dot(centered, centered) * 0.44);

        crtCol = saturate(crtCol * scan + rfNoise + rfBand) * crtVig;
        return Brightened(crtCol);
    }

    if (flirMode > 0.5)
    {
        float rad = dot(hdr + bloom * 0.22, float3(0.299, 0.587, 0.114));
        float thermal = saturate((1.0 - exp(-max(rad, 0.0) * 1.15) - 0.04) * 1.08);

        float scan  = 0.955 + 0.045 * sin(i.uv.y * screenH * 3.14159265);
        float grain = (frac(sin(dot(i.pos.xy + float2(t * 97.3, t * 53.1), float2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.036;
        float2 centered = i.uv * 2.0 - 1.0;
        float flirVig = saturate(1.0 - dot(centered, centered) * 0.20);

        float3 flirCol;
        if (flirMode > 2.5)
        {
            // Mode 3: infrared sight, TC's colours; no scan lines, coarser grain, darker towards the edge
            flirCol = InfraredColor(thermal + grain * 1.6) * (1.0 - 0.4 * saturate(dot(centered, centered) * 0.5));
        }
        else if (flirMode < 1.5)
        {
            // Mode 1: WHITE-HOT military FLIR (cool dark slate-charcoal -> crisp incandescent white)
            float3 coldCol = float3(0.035, 0.045, 0.056);
            float3 midCol  = float3(0.30, 0.34, 0.38);
            float3 hotCol  = float3(0.98, 1.00, 0.99);
            flirCol = (thermal < 0.5)
                ? lerp(coldCol, midCol, thermal * 2.0)
                : lerp(midCol, hotCol, (thermal - 0.5) * 2.0);
            flirCol = saturate(flirCol * scan + grain) * flirVig;
        }
        else
        {
            // Mode 2: BLACK-HOT military FLIR (bright cool sky/terrain -> razor-dark jet-black hot targets!)
            float invT = 1.0 - thermal;
            float3 bhDark  = float3(0.015, 0.018, 0.022);
            float3 bhMid   = float3(0.54, 0.58, 0.62);
            float3 bhLight = float3(0.90, 0.93, 0.95);
            flirCol = (invT < 0.5)
                ? lerp(bhDark, bhMid, invT * 2.0)
                : lerp(bhMid, bhLight, (invT - 0.5) * 2.0);
            flirCol = saturate(flirCol * scan + grain) * lerp(0.86, 1.0, flirVig);
        }
        return Brightened(flirCol);
    }

    // Sprint 34: Speed-of-Sound Radial Explosion Shockwave Distortion & Subtle Fire Heat-Haze
    // Strictly disabled in FLIR / TV-CRT (both returned earlier above), and strictly ZERO
    // extra texture fetches / ZERO UV offset when shockwave_intensity <= 0.005 && heat_haze <= 0.005!
    float2 baseUV = i.uv;
    float shockInt = gShockwaveParams.w;
    float heatHaze = gSensorParams.w;
    float adsActive = gInjuryParams.w;
    float aspect = max(gCinemaParams.z, gPostParams0.y / max(gPostParams0.x, 1e-6));
    float3 shockGlint = float3(0.0, 0.0, 0.0);

    if (shockInt > 0.005 || heatHaze > 0.005)
    {
        float2 uvOffset = float2(0.0, 0.0);
        float2 chromaOffset = float2(0.0, 0.0);

        if (shockInt > 0.005)
        {
            float2 delta = i.uv - gShockwaveParams.xy;
            float2 aspectDelta = float2(delta.x * aspect, delta.y);
            float d = length(aspectDelta);
            float ringWidth = 0.055;
            float ringDist = (d - gShockwaveParams.z) / ringWidth;
            float ringEnv = exp(-ringDist * ringDist * 1.45);

            float2 dirAspect = (d > 1e-4) ? (aspectDelta / d) : float2(0.0, 0.0);
            float2 radDirUV = float2(dirAspect.x / aspect, dirAspect.y);

            // Physical air-pressure compression lens (<= 0.0035 UV shift) + subtle radial R/G/B split (<= 0.0014)
            float waveProfile = 0.72 + 0.28 * cos(clamp(ringDist * 1.6, -3.14159, 3.14159));
            float dispMag = clamp(saturate(shockInt) * ringEnv * waveProfile * 0.0034, 0.0, 0.0035);
            uvOffset -= radDirUV * dispMag;

            float chromaMag = clamp(saturate(shockInt) * ringEnv * 0.00135, 0.0, 0.0014);
            chromaOffset = radDirUV * chromaMag;

            // Faint warm air-compression glint on the blast wave crest
            float glintMask = saturate(shockInt) * ringEnv * ringEnv;
            shockGlint = float3(1.06, 0.84, 0.56) * (glintMask * 0.058);
        }

        if (heatHaze > 0.005)
        {
            // Ultra-subtle rising thermal air shimmer (<= 0.0009 UV) weighted toward lower/mid fire zone
            float zoneWeight = smoothstep(0.12, 0.44, i.uv.y) * (1.0 - smoothstep(0.92, 1.0, i.uv.y));
            if (adsActive > 0.5)
            {
                float2 ctrD = (i.uv - 0.5) * float2(aspect, 1.0);
                zoneWeight *= smoothstep(0.15, 0.30, length(ctrD));
            }
            float w1 = sin(i.uv.y * 44.0 + t * 7.8 + sin(i.uv.x * 19.0 + t * 2.3) * 1.35);
            float w2 = cos(i.uv.x * 36.0 - t * 4.5 + i.uv.y * 28.0 + t * 6.4);
            float2 heatShift = float2(w1 * 0.72 + w2 * 0.28, w2 * 0.45) * (0.00085 * saturate(heatHaze) * zoneWeight);
            uvOffset += clamp(heatShift, float2(-0.0009, -0.0009), float2(0.0009, 0.0009));
        }

        baseUV = saturate(i.uv + uvOffset);
        if (shockInt > 0.005 && (abs(chromaOffset.x) + abs(chromaOffset.y)) > 1e-6)
        {
            hdr.r = gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + chromaOffset), 0).r;
            hdr.g = gSceneTex.SampleLevel(gLinearClamp, baseUV, 0).g;
            hdr.b = gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV - chromaOffset), 0).b;
        }
        else
        {
            hdr = gSceneTex.SampleLevel(gLinearClamp, baseUV, 0).rgb;
        }
        bloom = gBloomTex.SampleLevel(gLinearClamp, baseUV, 0).rgb;
    }

    // Sprint 9: Ultra-fast 12-tap Radial Screen-Space Volumetric Sun God-Rays!
    float3 godRays = float3(0.0, 0.0, 0.0);
    if (gSunScreenPos.z > 0.001 && gSunScreenPos.w > 0.01)
    {
        float2 toSun = gSunScreenPos.xy - baseUV;
        float2 deltaUV = toSun * (0.90 / 12.0);
        // Subtle per-pixel dither eliminates radial stepping at only 12 taps!
        float jitter = frac(sin(dot(i.pos.xy, float2(12.9898, 78.233))) * 43758.5453);
        float2 sampleUV = baseUV + deltaUV * jitter;

        float decay = 0.89;
        float illumDecay = 1.0;
        float3 raySum = float3(0.0, 0.0, 0.0);

        [unroll]
        for (int s = 0; s < 12; ++s)
        {
            sampleUV += deltaUV;
            float inBounds = step(0.0, sampleUV.x) * step(sampleUV.x, 1.0)
                           * step(0.0, sampleUV.y) * step(sampleUV.y, 1.0);
            float2 clampedUV = saturate(sampleUV);
            float3 bTap = gBloomTex.SampleLevel(gLinearClamp, clampedUV, 0).rgb;
            float3 sTap = gSceneTex.SampleLevel(gLinearClamp, clampedUV, 0).rgb;
            float sLuma = dot(sTap, float3(0.2126, 0.7152, 0.0722));
            float skyMask = smoothstep(0.55, 1.45, sLuma);
            float3 tapLight = bTap * 0.72 + sTap * (skyMask * 0.28);
            raySum += tapLight * (illumDecay * inBounds);
            illumDecay *= decay;
        }

        float2 aspectDelta = float2(toSun.x * aspect, toSun.y);
        float radialFalloff = exp(-length(aspectDelta) * 1.15);
        float3 shaftTint = lerp(float3(1.0, 1.0, 1.0), gSunShaftCol.rgb, 0.55);
        godRays = (raySum / 12.0) * shaftTint * (gSunScreenPos.z * gSunScreenPos.w * (0.42 + 0.88 * radialFalloff));
    }

    // Sprint 34: Subtle Directional Warm Sun Anamorphic Glint (ONLY when looking near unoccluded sun,
    // dot(camFwd, sunDir) > 0.85, disabled in FLIR/TV-CRT/ADS/Night/Overcast!)
    float3 anamGlint = float3(0.0, 0.0, 0.0);
    float anamStrength = gCinemaParams.x;
    if (anamStrength > 0.005 && adsActive < 0.5)
    {
        float2 sunUV = saturate(gSunScreenPos.xy);
        float3 sunScene = gSceneTex.SampleLevel(gLinearClamp, sunUV, 0).rgb;
        float3 sunBloom = gBloomTex.SampleLevel(gLinearClamp, sunUV, 0).rgb;
        float sunLuma = dot(sunScene + sunBloom * 0.65, float3(0.2126, 0.7152, 0.0722));
        float unoccluded = smoothstep(0.68, 1.85, sunLuma);
        if (unoccluded > 0.005)
        {
            float2 sunD = baseUV - gSunScreenPos.xy;
            float wideStreak = exp(-abs(sunD.y) * 56.0) * exp(-abs(sunD.x) * 3.6);
            float coreStreak = exp(-abs(sunD.y) * 140.0) * exp(-abs(sunD.x) * 7.2);
            float sunsetMix = smoothstep(0.14, 0.34, saturate(gCinemaParams.y));
            float3 tcCyanFlare = float3(0.76, 0.96, 1.24);
            float3 warmSunsetFlare = lerp(float3(1.08, 0.88, 0.60), gSunShaftCol.rgb * 1.20, 0.55);
            float3 anamTint = lerp(tcCyanFlare, warmSunsetFlare, sunsetMix);
            anamGlint = anamTint * ((wideStreak * 0.14 + coreStreak * 0.24) * anamStrength * unoccluded);
        }
    }
)HLSL" R"HLSL(
    float3 addLight = bloom * gPostParams0.w + godRays + shockGlint + anamGlint;
    float expScale = gPostParams1.x;
    float2 centered = i.uv * 2.0 - 1.0;
    float vig = saturate(1.0 - dot(centered, centered) * gPostParams1.y);

    // Sprint 15 + Sprint 34 + Sprint 46: 5-tap AMD-style Contrast Adaptive Sharpening (CAS)
    // Skipped for TV-Missile CRT and FLIR modes (both returned earlier above).
    float2 tx = gPostParams0.xy;
    float3 e = pow(max(ACESFilm((hdr + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
    float3 b = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2( 0.0, -tx.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
    float3 d = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2(-tx.x,  0.0)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
    float3 f = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2( tx.x,  0.0)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
    float3 h = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2( 0.0,  tx.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);

    float3 mnRGB = min(e, min(min(b, h), min(d, f)));
    float3 mxRGB = max(e, max(max(b, h), max(d, f)));
    float3 rcpMRGB = 1.0 / max(mxRGB, float3(1e-4, 1e-4, 1e-4));
    float3 ampRGB = sqrt(saturate(min(mnRGB, 1.0 - mxRGB) * rcpMRGB));
    float lumaMin = dot(mnRGB, float3(0.2126, 0.7152, 0.0722));
    float lumaMax = dot(mxRGB, float3(0.2126, 0.7152, 0.0722));
    float casDamp = 1.0 - smoothstep(0.18, 0.75, lumaMax - lumaMin);
    float casStrength = ((adsActive > 0.5) ? 0.46 : 0.58) * casDamp;
    float peak = -1.0 / lerp(8.0, 5.0, casStrength);
    float3 wRGB = ampRGB * peak;
    float3 rcpW = 1.0 / max(1.0 + 4.0 * wRGB, float3(0.25, 0.25, 0.25));
    float3 col = saturate((e + (b + d + f + h) * wRGB) * rcpW);

    // Sprint 46: Authentic TC Turncoat Peripheral Suppression Blur & Vignette (gCinemaParams.w)
    float suppression = saturate(gCinemaParams.w);
    if (suppression > 0.01)
    {
        float suppRad = smoothstep(0.28, 0.92, length(centered * float2(1.15, 1.0)));
        float blurW = suppRad * suppression;
        if (blurW > 0.005)
        {
            float2 sOff = tx * lerp(2.0, 7.5, blurW);
            float3 s1 = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2( sOff.x,  sOff.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
            float3 s2 = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2(-sOff.x,  sOff.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
            float3 s3 = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2( sOff.x, -sOff.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
            float3 s4 = pow(max(ACESFilm((gSceneTex.SampleLevel(gLinearClamp, saturate(baseUV + float2(-sOff.x, -sOff.y)), 0).rgb + addLight) * expScale) * vig, 0.0), 1.0 / 2.2);
            float3 suppBlur = (s1 + s2 + s3 + s4) * 0.25;
            col = lerp(col, suppBlur, saturate(blurW * 0.85));
            col *= (1.0 - blurW * 0.34);
        }
    }

    // Sprint 34 + Sprint 46: Iconic TC Turncoat Split-Tone Filmic Grading
    // (Cool steel-cyan shadows + crisp sunlit highlights in Daylight/Storm; warm golden dusk in Sunset!)
    {
        float goldenWarmth = saturate(gCinemaParams.y);
        float sunsetWeight = smoothstep(0.14, 0.36, goldenWarmth);
        float cLuma = dot(col, float3(0.2126, 0.7152, 0.0722));
        float shW = (1.0 - smoothstep(0.02, 0.38, cLuma)) * smoothstep(0.0, 0.032, cLuma);
        float hiW = smoothstep(0.56, 0.94, cLuma);
        float midW = saturate(1.0 - shW - hiW);

        // Punchy Turncoat filmic S-curve micro-contrast + silky highlight roll-off above 0.86 (prevents blown highlights!)
        float3 contrasted = col + col * (1.0 - col) * (col - 0.34) * 0.18;
        float3 rolled = lerp(contrasted, 0.86 + (contrasted - 0.86) * 0.72, smoothstep(0.86, 1.0, contrasted));
        col = saturate(rolled);

        // Split-tone balance: authentic TC cool steel-cyan shadows in Day/Storm; rich warm amber in Golden Sunset
        float3 shTint  = lerp(float3(0.935, 0.985, 1.055), float3(0.962, 0.975, 1.032), sunsetWeight);
        float3 midTint = lerp(float3(0.988, 1.000, 1.016), float3(1.032, 1.002, 0.962), sunsetWeight);
        float3 hiTint  = lerp(float3(1.022, 1.008, 0.982), float3(1.056, 0.994, 0.930), sunsetWeight);
        float3 gradeTint = shTint * shW + midTint * midW + hiTint * hiW
                         + float3(1.0, 1.0, 1.0) * saturate(1.0 - shW - midW - hiW);
        col = saturate(col * gradeTint);

        // Restrained cinema vibrance + subtle tactile 35mm micro-grain (kills 8-bit sky gradient banding)
        float maxC = max(col.r, max(col.g, col.b));
        float minC = min(col.r, min(col.g, col.b));
        float sat = maxC - minC;
        float vibGain = lerp(0.06, 0.09, sunsetWeight) * (1.0 - saturate(sat * 1.45));
        float gLuma = dot(col, float3(0.2126, 0.7152, 0.0722));
        col = saturate(lerp(float3(gLuma, gLuma, gLuma), col, 1.0 + vibGain));
        float grain = (frac(sin(dot(i.pos.xy + float2(t * 17.1, t * 31.7), float2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.0045;
        col = saturate(col + grain);
    }

    // Sprint 27: TC Low-Health Pink -> Desaturated Greyscale GPU Post-Process
    // (Automatically skipped during TV-Missile CRT and FLIR thermal imaging, which return earlier above.)
    float injuryPink = saturate(gInjuryParams.x);
    float injuryGrey = saturate(gInjuryParams.y);
    if (injuryGrey > 0.001 || injuryPink > 0.001)
    {
        // 1. Progressive TC Cool-Slate Monochrome Greyscale Desaturation (55 HP -> 0 HP / Death)
        float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
        float3 greyWash = luma * float3(0.95, 0.98, 1.04); // Iconic TC cool cinematic desat!
        col = lerp(col, greyWash, saturate(injuryGrey * 0.92));

        // 2. Soft Pink / Crimson Arterial Peripheral Injury Tint
        float injVig = smoothstep(0.26, 0.94, length((i.uv - 0.5) * float2(1.48, 1.06)));
        float pulse = 0.90 + 0.10 * sin(t * lerp(4.8, 7.6, injuryGrey));
        float3 rosePink = float3(0.96, 0.22, 0.36);
        float3 arterialCrimson = float3(0.76, 0.09, 0.19);
        float3 tintCol = lerp(rosePink, arterialCrimson, saturate(injuryGrey * 0.55));

        float edgeBlend = saturate(injVig * injuryPink * 0.86 * pulse);
        float subtleCore = saturate(injuryPink * (1.0 - injuryGrey * 0.55) * 0.12 * pulse);
        float3 tintedEdge = lerp(
            col * lerp(float3(1.0, 1.0, 1.0), float3(1.18, 0.48, 0.60), injuryPink * 0.75),
            tintCol * (0.42 + 0.58 * luma),
            0.66);
        col = lerp(col, tintedEdge, edgeBlend);
        col = lerp(col, col * float3(1.08, 0.88, 0.93) + tintCol * 0.14, subtleCore);
        col *= lerp(1.0, 1.0 - injVig * 0.18 * injuryGrey, injuryGrey);
        col = saturate(col);
    }

    return Brightened(col);
}
)HLSL";

// ============================================================================
// 11b. Sprint 15: Half-Res Raymarched Fly-Through 3D Volumetric Clouds + Composite
//   Concatenated with kCommonHeader (uses FrameCB, SampleCloudDensity, etc.)
// ============================================================================
inline constexpr const char* kVolumetricCloudsBody = R"HLSL(
Texture2D<float>  gCloudDepthTex : register(t0);
Texture2D<float4> gCloudHalfTex  : register(t1);
SamplerState      gCloudPoint    : register(s0);
SamplerState      gCloudLinear   : register(s1);

struct CloudVSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float InterleavedGradientNoise(float2 pixelPos, float frameIdx)
{
    float2 p = pixelPos + float2(frameIdx * 5.588238, frameIdx * 5.588238);
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

float HenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 0.001);
    return (1.0 - g2) / (12.5663706 * pow(denom, 1.5));
}

float4 VolumetricCloudsPS(CloudVSOut i) : SV_TARGET
{
    // Skip clouds cleanly during FLIR thermal imaging
    if (gThermalParams.x > 0.5 || gCloudParams.z <= 0.01)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    float2 ndc = float2(i.uv.x * 2.0 - 1.0, 1.0 - i.uv.y * 2.0);
    float4 wNear = mul(float4(ndc, 0.0, 1.0), gInvViewProj);
    float4 wFar  = mul(float4(ndc, 1.0, 1.0), gInvViewProj);
    float3 ro = gCamPosTime.xyz;
    float3 rd = normalize(wFar.xyz / max(abs(wFar.w), 1e-5) - wNear.xyz / max(abs(wNear.w), 1e-5));

    float depth = gCloudDepthTex.SampleLevel(gCloudPoint, i.uv, 0);
    float sceneDist = 6000.0;
    if (depth < 0.9999)
    {
        float3 sceneWp = ReconstructWorldPosFromDepth(i.uv, depth);
        sceneDist = length(sceneWp - ro);
    }

    float cBot = gCloudParams.x;
    float cTop = gCloudParams.y;
    float maxCloudDist = 3600.0;

    float tEnter = 0.0;
    float tExit = 0.0;
    if (ro.y < cBot)
    {
        if (rd.y <= 0.003) return float4(0.0, 0.0, 0.0, 1.0);
        tEnter = (cBot - ro.y) / rd.y;
        tExit  = (cTop - ro.y) / rd.y;
    }
    else if (ro.y > cTop)
    {
        if (rd.y >= -0.003) return float4(0.0, 0.0, 0.0, 1.0);
        tEnter = (cTop - ro.y) / rd.y;
        tExit  = (cBot - ro.y) / rd.y;
    }
    else
    {
        // Camera is flying INSIDE the 3D volumetric cloud deck!
        tEnter = 0.5;
        if (abs(rd.y) < 0.003)
        {
            tExit = 2600.0;
        }
        else if (rd.y > 0.0)
        {
            tExit = (cTop - ro.y) / rd.y;
        }
        else
        {
            tExit = (cBot - ro.y) / rd.y;
        }
    }

    tEnter = max(tEnter, 0.5);
    tExit  = min(tExit, min(sceneDist, maxCloudDist));
    if (tExit <= tEnter + 0.25)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    float marchDist = min(tExit - tEnter, 2400.0);
    static const int kSteps = 40;
    float stepSize = marchDist / float(kSteps);
    float ign = InterleavedGradientNoise(i.pos.xy, gCloudStyle.w);

    float3 sunDir = normalize(gSunDirIntensity.xyz);
    float3 sunLin = SrgbToLinear(gSunColor.rgb);
    float3 topLin = SrgbToLinear(gSkyTop.rgb);
    float3 horLin = SrgbToLinear(gSkyHorizon.rgb);
    float timeSec = gCamPosTime.w;

    // Dual-lobe Henyey-Greenstein phase for dramatic backlit silver-lining scattering
    float cosTheta = dot(rd, sunDir);
    float hgForward = HenyeyGreenstein(cosTheta, 0.74);
    float hgBack    = HenyeyGreenstein(cosTheta, -0.25);
    float phase = 0.42 + lerp(hgForward, hgBack, 0.30) * 3.3;

    float3 accumLight = float3(0.0, 0.0, 0.0);
    float transmittance = 1.0;
    float t = tEnter + stepSize * ign;
    float weightedDist = 0.0;
    float weightSum = 0.0;

    [loop]
    for (int s = 0; s < kSteps; ++s)
    {
        float3 p = ro + rd * t;
        float dens = SampleCloudDensity(p, timeSec, true);

        if (dens > 0.004)
        {
            // 3 short sun-direction density taps for Beer-Powder dark-edge self-shadowing
            float dS1 = SampleCloudDensity(p + sunDir * 24.0,  timeSec, false);
            float dS2 = SampleCloudDensity(p + sunDir * 64.0,  timeSec, false);
            float dS3 = SampleCloudDensity(p + sunDir * 128.0, timeSec, false);
            float sunOD = (dS1 * 24.0 + dS2 * 40.0 + dS3 * 64.0) * 0.025;

            float beer = exp(-sunOD);
            float beerMulti = max(beer, exp(-sunOD * 0.25) * 0.48);
            float powder = 1.0 - exp(-sunOD * 2.2);
            float lightEnergy = beerMulti * lerp(1.0, 0.42 + 1.25 * powder, 0.62) * phase;

            float hFrac = saturate((p.y - cBot) / max(cTop - cBot, 1.0));
            float3 ambLight = lerp(horLin * 0.28, topLin * 0.65 + horLin * 0.35, hFrac) * lerp(0.50, 1.18, hFrac);
            float3 sunLight = sunLin * gSunDirIntensity.w * (lightEnergy * 1.22);
            float3 stepCol = (sunLight + ambLight) * gCloudStyle.rgb;

            float sigmaT = dens * 0.032;
            float stepTrans = exp(-sigmaT * stepSize);
            float contrib = transmittance * (1.0 - stepTrans);
            accumLight += stepCol * contrib;
            weightedDist += t * contrib;
            weightSum += contrib;
            transmittance *= stepTrans;

            if (transmittance < 0.015)
            {
                transmittance = 0.0;
                break;
            }
        }
        t += stepSize;
    }

    // Subtle aerial perspective fade into horizon sky so far cloud edges melt seamlessly
    if (weightSum > 0.001)
    {
        float avgDist = weightedDist / weightSum;
        float aerial = smoothstep(1500.0, 3500.0, avgDist) * 0.72;
        float3 skyFog = ComputeSkyGradient(rd);
        accumLight = lerp(accumLight, skyFog * (1.0 - transmittance), aerial);
    }

    return float4(max(accumLight, 0.0), saturate(transmittance));
}

float4 VolumetricCloudsCompositePS(CloudVSOut i) : SV_TARGET
{
    if (gThermalParams.x > 0.5 || gCloudParams.z <= 0.01)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    // Pixel-exact foreground rejection when camera is below the cloud slab:
    // prevents ANY half-res cloud bleed over cliffs, palms, buildings, soldiers & low aircraft!
    if (gCamPosTime.y < gCloudParams.x)
    {
        float fullDepth = gCloudDepthTex.SampleLevel(gCloudPoint, i.uv, 0);
        if (fullDepth < 0.9999)
        {
            float3 wp = ReconstructWorldPosFromDepth(i.uv, fullDepth);
            if (wp.y < gCloudParams.x - 1.5)
            {
                return float4(0.0, 0.0, 0.0, 1.0);
            }
        }
    }

    // Sprint 46: Smooth 5-tap half-res cross filter removes temporal IGN vertical banding completely!
    float2 halfStep = gScreenSize.zw * 2.0;
    float4 c0 = gCloudHalfTex.SampleLevel(gCloudLinear, i.uv, 0);
    float4 cL = gCloudHalfTex.SampleLevel(gCloudLinear, saturate(i.uv + float2(-halfStep.x, 0.0)), 0);
    float4 cR = gCloudHalfTex.SampleLevel(gCloudLinear, saturate(i.uv + float2( halfStep.x, 0.0)), 0);
    float4 cU = gCloudHalfTex.SampleLevel(gCloudLinear, saturate(i.uv + float2(0.0, -halfStep.y)), 0);
    float4 cD = gCloudHalfTex.SampleLevel(gCloudLinear, saturate(i.uv + float2(0.0,  halfStep.y)), 0);
    float4 cloud = c0 * 0.44 + (cL + cR + cU + cD) * 0.14;
    return float4(clamp(cloud.rgb, 0.0, 64.0), saturate(cloud.a));
}
)HLSL";

// ============================================================================
// 11c. Sprint 15: Wet Storm Surface Screen-Space Reflections (OvercastStorm Only)
//   Concatenated with kCommonHeader
// ============================================================================
inline constexpr const char* kWetStormSsrBody = R"HLSL(
Texture2D<float4> gWetColorTex : register(t0);
Texture2D<float>  gWetDepthTex : register(t1);
SamplerState      gWetLinear   : register(s0);
SamplerState      gWetPoint    : register(s1);

struct WetVSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 WetStormSsrPS(WetVSOut i) : SV_TARGET
{
    if (gThermalParams.x > 0.5) return float4(0.0, 0.0, 0.0, 0.0);

    float depth = gWetDepthTex.SampleLevel(gWetPoint, i.uv, 0);
    if (depth >= 0.99985) return float4(0.0, 0.0, 0.0, 0.0);

    float3 wp = ReconstructWorldPosFromDepth(i.uv, depth);
    if (wp.y <= gCamFwdWater.w + 0.35) return float4(0.0, 0.0, 0.0, 0.0);

    float3 toCam = gCamPosTime.xyz - wp;
    float dist = length(toCam);
    if (dist > 220.0) return float4(0.0, 0.0, 0.0, 0.0);
    float3 V = toCam / max(dist, 1e-4);

    // Reconstruct world normal from adjacent depth samples
    float2 tx = gScreenSize.zw;
    float dR = gWetDepthTex.SampleLevel(gWetPoint, i.uv + float2(tx.x, 0.0), 0);
    float dU = gWetDepthTex.SampleLevel(gWetPoint, i.uv - float2(0.0, tx.y), 0);
    float3 pR = ReconstructWorldPosFromDepth(i.uv + float2(tx.x, 0.0), dR);
    float3 pU = ReconstructWorldPosFromDepth(i.uv - float2(0.0, tx.y), dU);
    float3 N = normalize(cross(pU - wp, pR - wp));
    if (N.y < 0.0) N = -N;

    float flatMask = smoothstep(0.86, 0.96, N.y);
    if (flatMask <= 0.01) return float4(0.0, 0.0, 0.0, 0.0);

    // Rain-slicked puddle distribution across storm ground, streets & runways
    float puddleNoise = ValueNoise2D(wp.xz * 0.14) * 0.65 + ValueNoise2D(wp.xz * 0.42) * 0.35;
    float puddle = smoothstep(0.46, 0.72, puddleNoise) * flatMask * (1.0 - smoothstep(140.0, 220.0, dist));
    if (puddle <= 0.01) return float4(0.0, 0.0, 0.0, 0.0);

    float3 R = normalize(reflect(-V, float3(0.0, 1.0, 0.0)));
    float3 reflCol = ComputeSkyGradient(R);
    float ssrHit = 0.0;
    float distScale = clamp(dist * 0.03, 0.55, 4.5);

    [loop]
    for (int s = 0; s < 10; ++s)
    {
        float sf = float(s);
        float rayT = distScale * (sf + 0.5) * (1.0 + sf * 0.25);
        float3 sw = wp + R * rayT;
        float4 clip = mul(float4(sw, 1.0), gViewProj);
        if (clip.w <= 0.15) break;
        float2 suv = float2((clip.x / clip.w) * 0.5 + 0.5, -(clip.y / clip.w) * 0.5 + 0.5);
        if (suv.x < 0.004 || suv.x > 0.996 || suv.y < 0.004 || suv.y > 0.996) break;

        float sd = gWetDepthTex.SampleLevel(gWetPoint, suv, 0);
        if (sd < 0.99985)
        {
            float3 hw = ReconstructWorldPosFromDepth(suv, sd);
            float diff = length(sw - gCamPosTime.xyz) - length(hw - gCamPosTime.xyz);
            float maxThick = max(2.5, distScale * (1.0 + sf * 0.5) * 2.2);
            if (diff > 0.0 && diff < maxThick && hw.y > wp.y + 0.15)
            {
                float2 ed = min(suv, 1.0 - suv);
                float ef = smoothstep(0.0, 0.12, min(ed.x, ed.y));
                reflCol = gWetColorTex.SampleLevel(gWetLinear, suv, 0).rgb;
                ssrHit = ef;
                break;
            }
        }
    }

    float fresnel = 0.04 + 0.96 * pow(max(1.0 - saturate(V.y), 0.0), 4.0);
    float alpha = saturate(puddle * lerp(0.18, 0.46, fresnel) * lerp(0.55, 1.0, ssrHit));
    return float4(max(reflCol, 0.0), alpha);
}
)HLSL";

// ============================================================================
// 11d. Sprint 15: Temporal Anti-Aliasing (TAA) Resolve Pass
//   Karis Tone-Weighted HDR + 3x3 YCoCg Variance/Min-Max Clamping (ZERO Ghosting!)
// ============================================================================
inline constexpr const char* kTaaShader = R"HLSL(
cbuffer TaaCB : register(b0)
{
    row_major float4x4 gInvViewProjUnjittered;
    row_major float4x4 gPrevViewProj;
    float4 gTaaParams0; // xy = texelSize (1/W, 1/H), z = resetFlag (1=cut/reset), w = maxHistWeight (0.86)
    float4 gTaaParams1; // xy = screenSize (W, H), z = minHistWeight (0.25), w = 1 if gMovedTex is there, 2 = only the picture's alpha counts
};

Texture2D<float4> gCurrTex  : register(t0);
Texture2D<float4> gHistTex  : register(t1);
Texture2D<float>  gDepthTex : register(t2);
Texture2D<float4> gMovedTex : register(t3); // see Dx11TcFx::DrawMotion
SamplerState      gLinearClamp : register(s0);
SamplerState      gPointClamp  : register(s1);

struct TaaVSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float3 KarisForward(float3 c)
{
    float3 safeC = max(c, 0.0);
    float luma = dot(safeC, float3(0.2126, 0.7152, 0.0722));
    return safeC / (1.0 + luma);
}

float3 KarisInverse(float3 c)
{
    float3 safeC = max(c, 0.0);
    float luma = dot(safeC, float3(0.2126, 0.7152, 0.0722));
    return safeC / max(1.0 - luma, 0.002);
}

float3 RgbToYCoCg(float3 c)
{
    return float3(
         0.25 * c.r + 0.50 * c.g + 0.25 * c.b,
         0.50 * c.r              - 0.50 * c.b,
        -0.25 * c.r + 0.50 * c.g - 0.25 * c.b);
}

float3 YCoCgToRgb(float3 ycc)
{
    float tmp = ycc.x - ycc.z;
    return float3(tmp + ycc.y, ycc.x + ycc.z, tmp - ycc.y);
}

float4 TaaResolvePS(TaaVSOut i) : SV_TARGET
{
    float3 rawCenter = clamp(gCurrTex.SampleLevel(gPointClamp, i.uv, 0).rgb, 0.0, 64.0);

    // Camera cut, first frame, or disabled TAA -> pass current frame cleanly
    if (gTaaParams0.z > 0.5)
    {
        return float4(rawCenter, 1.0);
    }

    // Reproject world position via unjittered InvViewProj -> PrevViewProj
    float depth = gDepthTex.SampleLevel(gPointClamp, i.uv, 0);
    float safeDepth = min(depth, 0.9999);
    float2 ndc = float2(i.uv.x * 2.0 - 1.0, 1.0 - i.uv.y * 2.0);
    float4 worldH = mul(float4(ndc, safeDepth, 1.0), gInvViewProjUnjittered);
    float3 worldPos = worldH.xyz / max(abs(worldH.w), 1e-5);

    float4 prevClip = mul(float4(worldPos, 1.0), gPrevViewProj);
    if (prevClip.w <= 1e-4)
    {
        return float4(rawCenter, 1.0);
    }
    float2 prevNdc = prevClip.xy / prevClip.w;
    float2 prevUV = float2(prevNdc.x * 0.5 + 0.5, -prevNdc.y * 0.5 + 0.5);

    // Things that move on their own bring their own way; the outline of a thing belongs to the thing
    float mostHistory = gTaaParams0.w;
    [branch]
    if (gTaaParams1.w > 0.5 && gTaaParams1.w < 1.5)
    {
        int2 px = int2(i.pos.xy), at = px;
        float nearest = depth;
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            int2 q = px + (k == 0 ? int2(1, 1) : k == 1 ? int2(-1, 1) : k == 2 ? int2(1, -1) : int2(-1, -1));
            float dq = gDepthTex.Load(int3(q, 0));
            if (dq > 0.0 && dq < nearest) { nearest = dq; at = q; }
        }
        float4 moved = gMovedTex.Load(int3(at, 0));
        if (moved.z > 0.5)
        {
            float2 uv = (float2(at) + 0.5) * gTaaParams0.xy;
            float4 w = mul(float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, min(nearest, 0.9999), 1.0), gInvViewProjUnjittered);
            float4 p = mul(float4(w.xyz / max(abs(w.w), 1e-5), 1.0), gPrevViewProj);
            if (p.w > 1e-4) prevUV = i.uv + float2(p.x / p.w * 0.5 + 0.5, -p.y / p.w * 0.5 + 0.5) - uv + moved.xy;
            mostHistory = moved.w > 0.5 ? 0.74 : 0.30;
        }
    }

    if (prevUV.x < 0.001 || prevUV.x > 0.999 || prevUV.y < 0.001 || prevUV.y > 0.999)
    {
        return float4(rawCenter, 1.0);
    }

    // 3x3 Karis-weighted YCoCg variance + min-max neighborhood clamping (zero ghosting!)
    float2 tx = gTaaParams0.xy;
    float3 centerK = KarisForward(rawCenter);
    float3 centerYcc = RgbToYCoCg(centerK);

    float3 m1 = float3(0.0, 0.0, 0.0);
    float3 m2 = float3(0.0, 0.0, 0.0);
    float3 cMin = centerYcc;
    float3 cMax = centerYcc;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            float2 suv = clamp(i.uv + float2(float(dx), float(dy)) * tx, float2(0.0, 0.0), float2(1.0, 1.0));
            float3 sRaw = max(gCurrTex.SampleLevel(gPointClamp, suv, 0).rgb, 0.0);
            float3 sYcc = RgbToYCoCg(KarisForward(sRaw));
            m1 += sYcc;
            m2 += sYcc * sYcc;
            cMin = min(cMin, sYcc);
            cMax = max(cMax, sYcc);
        }
    }

    float3 mu = m1 / 9.0;
    float3 sigma = sqrt(max(m2 / 9.0 - mu * mu, 0.0));
    float3 aabbMin = min(centerYcc, max(cMin, mu - 1.25 * sigma));
    float3 aabbMax = max(centerYcc, min(cMax, mu + 1.25 * sigma));

    float3 rawHist = clamp(gHistTex.SampleLevel(gLinearClamp, prevUV, 0).rgb, 0.0, 64.0);
    float3 histYcc = RgbToYCoCg(KarisForward(rawHist));
    float3 clampedHistYcc = clamp(histYcc, aabbMin, aabbMax);

    // Adaptive temporal blend: 0.86 static -> 0.25 disoccluded/fast-moving, damped clamp penalty for micro-pan stability
    float2 velPx = (prevUV - i.uv) * gTaaParams1.xy;
    float motionFactor = saturate(length(velPx) * 0.055);
    float clampFactor  = saturate(length(histYcc - clampedHistYcc) * 4.0);
    float clampPenalty = clampFactor * lerp(0.18, 0.85, motionFactor);
    float histWeight = min(mostHistory, lerp(gTaaParams0.w, gTaaParams1.z, saturate(max(motionFactor, clampPenalty))));
    // Particles of TC's effects, see FxQuadPS
    if (gTaaParams1.w > 0.5) histWeight = min(histWeight, lerp(gTaaParams0.w, 0.12, saturate(gCurrTex.Load(int3(i.pos.xy, 0)).a)));

    float3 blendedYcc = lerp(centerYcc, clampedHistYcc, histWeight);
    float3 resolved = clamp(KarisInverse(YCoCgToRgb(blendedYcc)), 0.0, 64.0);
    return float4(resolved, 1.0);
}
)HLSL";

// ============================================================================
// 12. Crisp 2D HUD & Live 4,000-Dot Tactical Minimap Shader
// ============================================================================
inline constexpr const char* kHudShader = R"HLSL(
cbuffer HudCB : register(b0)
{
    float4 gInvScreenSize; // xy = 1/width, 1/height
};

Texture2D<float4> gHudTex : register(t0);
SamplerState      gHudSamp : register(s0);

struct HudVSIn
{
    float2 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct HudVSOut
{
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

HudVSOut HudVS(HudVSIn v)
{
    HudVSOut o;
    float2 ndc = float2(v.pos.x * gInvScreenSize.x * 2.0 - 1.0,
                        1.0 - v.pos.y * gInvScreenSize.y * 2.0);
    o.pos = float4(ndc, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

float4 HudPS(HudVSOut i) : SV_TARGET
{
    float4 tex = gHudTex.Sample(gHudSamp, i.uv);
    return tex * i.color;
}
)HLSL";

} // namespace turncoat::render::shaders
