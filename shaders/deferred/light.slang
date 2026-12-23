#if defined(ATLAS_VERTEX)
#include "utils/fullscreen.slang"
#endif

#if defined(ATLAS_FRAGMENT)
#include "utils/matrix.slang"
#include "utils/image.slang"
#include "utils/atmosphericSky.slang"
#include "utils/global_clouds.slang"
#include "utils/environment_reflection.slang"

struct ShadowParameters {
    row_major float4x4 lightView;
    row_major float4x4 lightProjection;
    float bias0;
    int textureIndex;
    float farPlane;
    int lightIndex;
    float3 lightPos;
    int lightType;
    float4 atlasRect;
    float4 cascadeRange;
};

struct DirectionalLight {
    float3 direction;
    float _pad1;
    float3 diffuse;
    float _pad2;
    float3 specular;
    float intensity;
};

struct PointLight {
    float3 position;
    float _pad1;
    float3 diffuse;
    float _pad2;
    float3 specular;
    float intensity;
    float constant0;
    float linear;
    float quadratic;
    float radius;
    float _pad3;
};

struct SpotLight {
    float3 position;
    float _pad1;
    float3 direction;
    float cutOff;
    float outerCutOff;
    float intensity;
    float range;
    float _pad4;
    float3 diffuse;
    float _pad5;
    float3 specular;
    float _pad6;
};

struct UBO {
    float3 cameraPosition;
    uint useIBL;
    int useContactOcclusion;
    int useRayTracedShadows;
    int useAutomaticAtmosphericAmbient;
    row_major float4x4 worldFromClip;
    float3 cameraForward;
    float diffuseBounce;
    float sunShadowSoftness;
    row_major float4x4 clipFromWorld;
};

struct Environment {
    float rimLightIntensity;
    float3 rimLightColor;
    float bloomThreshold;
};

struct PushConstants {
    int directionalLightCount;
    int pointLightCount;
    int spotlightCount;
    int areaLightCount;
    int shadowParamCount;
    uint featureFlags;
};

static const uint FEATURE_DIRECT_LIGHTING = 1u << 0;
static const uint FEATURE_SHADOWS = 1u << 1;
static const uint FEATURE_ENVIRONMENT_LIGHTING = 1u << 2;
static const uint FEATURE_INDIRECT_LIGHTING = 1u << 4;
static const uint FEATURE_TRANSMISSION = 1u << 5;
static const float INV_PI = 0.318309886f;
static const uint FEATURE_DISPERSION = 1u << 6;
static const uint FEATURE_EMISSION = 1u << 3;
static const uint FEATURE_VOLUMES = 1u << 9;

struct AreaLight {
    float3 position;
    float _pad1;
    float3 right;
    float _pad2;
    float3 up;
    float _pad3;
    float2 size;
    float _pad4;
    float _pad5;
    float3 diffuse;
    float _pad6;
    float3 specular;
    float angle;
    int castsBothSides;
    float intensity;
    float range;
    float _pad9;
};

struct AmbientLight {
    float4 color;
    float intensity;
    float3 _pad0;
};

struct ProbeSpace {
    float3 origin;
    float _pad0;

    float3 spacing;
    float _pad1;

    float3 probeCount;
    float _pad2;

    float4 debugColor;

    float4 atlasParams;

};

static const float2 _660[12] = {float2(-0.326000005, -0.405999988),
     float2(-0.839999974, -0.074000001),
     float2(-0.69599998, 0.456999987),
     float2(-0.202999994, 0.620999992),
     float2(0.962000012, -0.194999993),
     float2(0.47299999, -0.479999989),
     float2(0.518999994, 0.76700002),
     float2(0.185000002, -0.893000007),
     float2(0.507000029, 0.064000003),
     float2(0.896000028, 0.412),
     float2(-0.321999997, -0.933000028),
     float2(-0.791999996, -0.59799999)};
static const float3 _861[20] = {float3(0.538100004, 0.185599998,
            -0.431899995),
     float3(0.137899995, 0.248600006,
            0.442999989),
     float3(0.337099999, 0.567900002,
            -0.0057000001),
     float3(-0.699899971, -0.0450999998,
            -0.00190000003),
     float3(0.0688999966, -0.159799993,
            -0.854700029),
     float3(0.0560000017, 0.00689999992,
            -0.184300005),
     float3(-0.0146000003, 0.140200004,
            0.0762000009),
     float3(0.00999999978, -0.192399994,
            -0.0344000012),
     float3(-0.35769999, -0.530099988,
            -0.435799986),
     float3(-0.316900015, 0.106299996,
            0.0157999992),
     float3(0.0103000002, -0.586899996,
            0.0046000001),
     float3(-0.0896999985, -0.493999988,
            0.328700006),
     float3(0.711899996, -0.0153999999,
            -0.0917999968),
     float3(-0.0533000007, 0.0595999993,
            -0.541100025),
     float3(0.0351999998, -0.0631000027,
            0.546000004),
     float3(-0.477600008, 0.284700006,
            -0.0271000005),
     float3(-0.112000003, 0.123400003,
            -0.744599998),
     float3(-0.213, -0.0781999975,
            -0.137899995),
     float3(0.294400007, -0.311199993,
            -0.264499992),
     float3(-0.456400007, 0.417499989,
            -0.184300005)};

struct FragmentOutput {
    float4 FragColor : SV_Target0;
    float4 BrightColor : SV_Target1;
};

struct FragmentInput {
    [[vk::location(0)]] float2 TexCoord : TEXCOORD0;
};

#include "utils/deferred_lighting.slang"
#include "utils/ddgi.slang"
#include "utils/foliage.slang"

[[vk::binding(0, 1)]] ConstantBuffer<UBO> uniforms;
[[vk::binding(1, 1)]] ConstantBuffer<Environment> environment;
[[vk::push_constant]] ConstantBuffer<PushConstants> parameters;
[[vk::binding(0, 5)]] StructuredBuffer<ShadowParameters> ShadowParams;
[[vk::binding(0, 4)]] StructuredBuffer<DirectionalLight> DirectionalLights;
[[vk::binding(1, 4)]] StructuredBuffer<PointLight> PointLights;
[[vk::binding(2, 4)]] StructuredBuffer<SpotLight> SpotLights;
[[vk::binding(3, 4)]] StructuredBuffer<AreaLight> AreaLights;
[[vk::binding(2, 1)]] ConstantBuffer<AmbientLight> ambientLight;
[[vk::binding(9, 1)]] ConstantBuffer<ProbeSpace> ps;
[[vk::binding(10, 1)]] ConstantBuffer<AtmosphericSkyParameters> atmosphericSky;
[[vk::binding(11, 1)]] ConstantBuffer<GlobalCloudParameters> globalClouds;
[[vk::binding(5, 2)]] Sampler2D texture1;
[[vk::binding(6, 2)]] Sampler2D texture2;
[[vk::binding(7, 2)]] Sampler2D texture3;
[[vk::binding(8, 2)]] Sampler2D texture4;
[[vk::binding(9, 2)]] Sampler2D texture5;
[[vk::binding(0, 3)]] SamplerCube cubeMap1;
[[vk::binding(1, 3)]] SamplerCube cubeMap2;
[[vk::binding(2, 3)]] SamplerCube cubeMap3;
[[vk::binding(3, 3)]] SamplerCube cubeMap4;
[[vk::binding(4, 3)]] SamplerCube cubeMap5;
[[vk::binding(5, 3)]] SamplerCube skybox;
[[vk::binding(0, 2)]] Texture2D<float4> gPosition;
[[vk::binding(1, 2)]] Texture2D<float4> gNormal;
[[vk::binding(2, 2)]] Texture2D<float4> gAlbedoSpec;
[[vk::binding(3, 2)]] Texture2D<float4> gMaterial;
[[vk::binding(4, 2)]] Sampler2D ssao;
[[vk::binding(18, 2)]] Texture2D<float4> gOptical;
[[vk::binding(19, 2)]] Texture2D<float4> gMedium;
[[vk::binding(20, 2)]] Texture2D<float4> gEmission;
[[vk::binding(16, 6)]] Texture2D<float4> irradianceMap;
[[vk::binding(17, 6)]] Texture2D<float4> ddgiDistanceMap;
[[vk::binding(21, 2)]] Texture2D<float4> rayShadowMap;
float3 sampleSkyLighting(float3 position, float3 direction) {
    if (atmosphericSky.enabled != 0) {
        return evaluateAtmosphericSkyLighting(position, direction, atmosphericSky);
    }
    return sampleEnvironmentRadiance(direction, skybox);
}

float shadowVisibilityForLight(int lightType, int lightIndex, float3 position, float3 normal, float2 rayShadowUV, float2 pixelCoord) {
    if ((parameters.featureFlags & FEATURE_SHADOWS) == 0u) return 1.0;
    if (uniforms.useRayTracedShadows != 0) {
        int slot = lightType == 0 && lightIndex < 2 ? lightIndex :
                   lightType == 3 && lightIndex < 4 ? 2 + lightIndex :
                   lightType == 1 && lightIndex < 2 ? 6 + lightIndex :
                   lightType == 2 && lightIndex < 2 ? 8 + lightIndex : -1;
        if (slot >= 0) {
            uint width, height;
            rayShadowMap.GetDimensions(width, height);
            uint tileHeight = height / 3;
            float2 pixelUv = rayShadowUV;
            uint2 pixel = min(uint2(pixelUv * float2(width, tileHeight)), uint2(width-1, tileHeight-1));
            return rayShadowMap.Load(int3(pixel.x, pixel.y + (slot / 4) * tileHeight, 0))[slot % 4];
        }
    }
    float shadow = 0.0;
    float cameraDepth = dot(position - uniforms.cameraPosition, uniforms.cameraForward);
    for (int index = 0; index < parameters.shadowParamCount; ++index) {
        ShadowParameters data = ShadowParams[index];
        if (data.lightType != lightType || data.lightIndex != lightIndex) continue;
        float cascadeWeight = 1.0;
        if (data.cascadeRange.w > 0.0) {
            float4 range = data.cascadeRange;
            if (cameraDepth < range.x || cameraDepth > range.w) continue;
            if (range.x < range.y)
                cascadeWeight *= smoothstep(range.x, range.y, cameraDepth);
            if (range.z < range.w)
                cascadeWeight *= 1.0 - smoothstep(range.z, range.w, cameraDepth);
        }
        float value = lightType == 3
            ? calculatePointShadow(data, position, texture1, texture2, texture3,
                                   texture4, texture5, cubeMap1, cubeMap2, cubeMap3, cubeMap4, cubeMap5)
            : calculateShadow(data, position, normal, texture1, texture2, texture3,
                              texture4, texture5, uniforms,
                              lightType == 2 ? AreaLights[lightIndex].size : float2(0.0), pixelCoord);
        shadow += value * cascadeWeight;
        if (cascadeWeight >= 0.999)
            break;
    }
    return 1.0 - saturate(shadow);
}

int3 gbufferPixel(float2 uv, uint2 extent) {
    return int3(min(uint2(saturate(uv) * float2(extent)), extent - 1), 0);
}

float3 diffuseInterreflection(float2 uv, float3 position, float3 normal, uint2 extent,
                             float viewDistance) {
    DirectionalLight sun = DirectionalLights[0];
    float3 toSun = normalize(-sun.direction);
    float3 incoming = 0.0;
    float radius = clamp(float(extent.y) * 0.72 / max(viewDistance, 1.0), 6.0, 48.0);
    float angleOffset = 6.2831853 * frac(52.9829189 * frac(dot(floor(uv * float2(extent)), float2(0.06711056, 0.00583715))));
    for (int i = 0; i < 4; ++i) {
        float angle = float(i) * 2.39996323 + angleOffset;
        float2 tap = uv + float2(cos(angle), sin(angle)) * ((i + 1.0) * radius / 4.0) / float2(extent);
        if (any(tap < 0.0) || any(tap > 1.0))
            continue;
        int3 pixel = gbufferPixel(tap, extent);
        float4 hit = gPosition.Load(pixel);
        float3 delta = hit.xyz - position;
        float d2 = dot(delta, delta);
        if (hit.w >= 1.0 || d2 < 0.0001 || d2 > 12.0)
            continue;
        float3 ray = delta * rsqrt(d2);
        float3 n = gNormal.Load(pixel).xyz;
        float coupling = saturate(dot(normal, ray)) * saturate(dot(n, -ray));
        if (coupling <= 0.0)
            continue;
        float visible = 1.0;
        if (parameters.shadowParamCount > 0 && ShadowParams[0].lightType == 0 &&
            ShadowParams[0].lightIndex == 0) {
            ShadowParameters s = ShadowParams[0];
            float4 clip = mul(mul(float4(hit.xyz, 1.0), s.lightView), s.lightProjection);
            float3 p = clip.xyz / clip.w;
            float2 st = p.xy * float2(0.5, -0.5) + 0.5;
            if (all(st >= 0.0) && all(st <= 1.0)) {
                float stored = texture1.SampleLevel(st * s.atlasRect.zw + s.atlasRect.xy, 0).x;
                visible = float(p.z <= stored + s.bias0);
            }
        }
        float3 diffuse = gAlbedoSpec.Load(pixel).rgb;
        float3 irradiance = sun.diffuse * (sun.intensity * visible * saturate(dot(n, toSun)));
        float3 sky = ambientLight.color.xyz * ambientLight.intensity * saturate(0.5 + 0.5 * n.y);
        incoming += diffuse * (irradiance + sky) * coupling / (1.0 + d2);
    }
    return incoming * (2.0 * INV_PI / 4.0);
}

float contactOcclusion(float2 uv, float3 position, float3 normal, uint2 extent) {
    float2 texelSize = 1.0 / float2(extent);
    float occlusion = 0.0;
    float radius = 0.75;
    for (int i = 0; i < 16; ++i) {
        float angle = float(i % 8) * 0.785398163;
        float2 direction = float2(cos(angle), sin(angle));
        float2 sampleUV = uv + direction * texelSize * (i < 8 ? 3.0 : 9.0);
        if (any(sampleUV < float2(0.0)) || any(sampleUV > float2(1.0))) {
            continue;
        }
        int3 samplePixel = gbufferPixel(sampleUV, extent);
        float3 sampleNormal = gNormal.Load(samplePixel).xyz;
        float3 samplePosition = gPosition.Load(samplePixel).xyz;
        if (!all(isfinite(sampleNormal)) || !all(isfinite(samplePosition)) ||
            dot(sampleNormal, sampleNormal) < 0.0001) {
            continue;
        }
        float3 delta = samplePosition - position;
        float distanceSquared = dot(delta, delta);
        if (distanceSquared < 0.000001 || distanceSquared >= radius * radius) {
            continue;
        }
        float distance = sqrt(distanceSquared);
        float horizon = max(dot(normal, delta) / distance - 0.05, 0.0);
        occlusion += horizon * (1.0 - smoothstep(0.0, radius, distance));
    }
    return saturate(1.0 - occlusion * (2.0 / 16.0));
}

float screenContactShadow(float2 uv, float3 position, float3 normal, float3 toSun,
                          uint2 extent, float viewDistance, float2 pixelCoord) {
    float distanceFade = 1.0 - smoothstep(12.0, 22.0, viewDistance);
    float facing = smoothstep(0.05, 0.25, dot(normal, toSun));
    if (distanceFade <= 0.0 || facing <= 0.0)
        return 1.0;
    float jitter = frac(52.9829189 * frac(dot(floor(pixelCoord), float2(0.06711056, 0.00583715))));
    float maxDist = 0.50;
    float occluder = 0.0;
    for (int i = 0; i < 4; ++i) {
        float t = ((float(i) + 0.35 + 0.65 * jitter) / 4.0) * maxDist;
        float3 sampleWorld = position + normal * 0.015 + toSun * t;
        float4 clip = mul(float4(sampleWorld, 1.0), uniforms.clipFromWorld);
        if (clip.w <= 0.0)
            continue;
        float3 ndc = clip.xyz / clip.w;
        float2 st = ndc.xy * 0.5 + 0.5;
#if defined(ATLAS_BACKEND_METAL) || defined(ATLAS_BACKEND_VULKAN)
        st.y = 1.0 - st.y;
#endif
        if (any(st <= 0.0) || any(st >= 1.0) || ndc.z <= 0.0 || ndc.z >= 1.0)
            continue;
        float4 hit = gPosition.Load(gbufferPixel(st, extent));
        if (hit.w >= 1.0)
            continue;
        float sampleViewZ = dot(sampleWorld - uniforms.cameraPosition, uniforms.cameraForward);
        float hitViewZ = dot(hit.xyz - uniforms.cameraPosition, uniforms.cameraForward);
        float behind = sampleViewZ - hitViewZ;
        if (behind > 0.025 && behind < 0.22 + 0.36 * t) {
            occluder = max(occluder, 1.0 - float(i) / 4.0);
        }
    }
    return 1.0 - occluder * distanceFade * facing;
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input, float4 gl_FragCoord : SV_Position) {
    FragmentOutput output = {};
    uint2 geometryExtent = textureSize(gPosition);
    int3 pixel = gbufferPixel(input.TexCoord, geometryExtent);
    float4 gPositionSample = gPosition.Load(pixel);
    float3 FragPos = gPositionSample.xyz;
    if (!all(isfinite(FragPos))) {
        FragPos = float3(0.0);
    }
    float depthSample = gPositionSample.w;
    float4 normalSample = gNormal.Load(pixel);
    bool leaf = abs(normalSample.w - 0.5) < 0.001;
    float3 sampledNormal = normalSample.xyz;
    float normalLength = length(sampledNormal);
    bool hasNormal = all(isfinite(sampledNormal)) &&
                     normalLength > 9.99999975e-06;
    bool hasDepth =
        isfinite(depthSample) && depthSample < 0.999989986;
    bool hasGeometry = hasNormal || hasDepth;
    if (!hasGeometry) {
        float2 ndc = input.TexCoord * 2.0f - 1.0f;
        float3 backgroundDir = normalize(float3(ndc.x, -ndc.y, 1.0f));
        if (atmosphericSky.enabled != 0) {
            ndc.y = -ndc.y;
            float4 nearPoint = mul(float4(ndc, 0.0f, 1.0f), uniforms.worldFromClip);
            float4 farPoint = mul(float4(ndc, 1.0f, 1.0f), uniforms.worldFromClip);
            backgroundDir = normalize(farPoint.xyz * nearPoint.w -
                                      nearPoint.xyz * farPoint.w);
        }
        float3 backgroundColor = atmosphericSky.enabled != 0
            ? evaluateAtmosphericSkyRadiance(uniforms.cameraPosition, backgroundDir, atmosphericSky)
            : sampleEnvironmentRadiance(backgroundDir, skybox);
        output.FragColor = float4(backgroundColor, 1.0);
        output.BrightColor = float4(0.0, 0.0, 0.0, 1.0);
        return output;
    }
    float3 N = float3(0.0, 1.0, 0.0);
    if (hasNormal) {
        N = sampledNormal / float3(normalLength);
    } else {
        float3 geomN = cross(ddx(FragPos), ddy(FragPos));
        float geomNLen = length(geomN);
        if (all(isfinite(geomN)) &&
            geomNLen > 9.99999975e-06) {
            N = geomN / float3(geomNLen);
        }
    }
    float3 geomNormal = cross(ddx(FragPos), ddy(FragPos));
    float geomNormalLen = length(geomNormal);
    bool hasGeomNormal = all(isfinite(geomNormal)) &&
                         geomNormalLen > 9.99999975e-06;
    if (leaf && dot(N, float3(uniforms.cameraPosition) - FragPos) < 0.0)
        N = -N;
    float3 shadowNormal = N;
    float3 ddgiNormal = N;
    if (hasGeomNormal && !hasNormal) {
        geomNormal /= float3(geomNormalLen);
        if (dot(N, geomNormal) < 0.0) {
            geomNormal = -geomNormal;
        }
        shadowNormal = geomNormal;
        ddgiNormal = geomNormal;
    }
    float4 albedoAo = gAlbedoSpec.Load(pixel);
    float3 albedo = clamp(albedoAo.xyz, float3(0.0), float3(1.0));
    if (!all(isfinite(albedo))) {
        albedo = float3(0.0);
    }
    float4 matData = gMaterial.Load(pixel);
    float metallic = clamp(matData.x, 0.0, 1.0);
    float roughness = clamp(matData.y, 0.0, 1.0);
    if (leaf)
        roughness = max(roughness, 0.30);
    float ao = clamp(matData.z, 0.0, 1.0);
    float reflectivity = clamp(matData.w, 0.0, 1.0);
    bool transmissionEnabled =
        (parameters.featureFlags & FEATURE_TRANSMISSION) != 0u;
    bool dispersionEnabled =
        (parameters.featureFlags & FEATURE_DISPERSION) != 0u;
    bool volumesEnabled = (parameters.featureFlags & FEATURE_VOLUMES) != 0u;
    bool environmentEnabled =
        (parameters.featureFlags & FEATURE_ENVIRONMENT_LIGHTING) != 0u &&
        uniforms.useIBL != 0u;
    bool indirectEnabled =
        (parameters.featureFlags & FEATURE_INDIRECT_LIGHTING) != 0u;
    float4 opticalData = float4(0.0, 1.5, 0.0, 1.0);
    float4 mediumData = float4(1.0, 1.0, 1.0, 0.0);
    if (transmissionEnabled) {
        uint opticalWidth;
        uint opticalHeight;
        gOptical.GetDimensions(opticalWidth, opticalHeight);
        uint2 opticalCoordinate = min(
            uint2(input.TexCoord * float2(opticalWidth, opticalHeight)),
            uint2(opticalWidth - 1, opticalHeight - 1));
        opticalData = gOptical.Load(int3(opticalCoordinate, 0));
        if (opticalData.x > 0.0001) {
            mediumData = gMedium.Load(int3(opticalCoordinate, 0));
        }
    }
    float transmission = transmissionEnabled
                             ? clamp(opticalData.x, 0.0, 1.0)
                             : 0.0;
    float materialIor = opticalData.y > 1.001 ? opticalData.y : 1.5;
    float abbeNumber = dispersionEnabled ? max(opticalData.z, 0.0) : 0.0;
    float attenuationDistance = max(opticalData.w, 0.0001);
    float3 attenuationColor = clamp(mediumData.xyz, float3(0.0001),
                                    float3(1.0));
    float mediumExtinction =
        volumesEnabled ? max(mediumData.w, 0.0) : 0.0;

    float viewDistance =
        max(length(float3(uniforms.cameraPosition) - FragPos),
                  9.99999997e-07);
    float3 V = (float3(uniforms.cameraPosition) - FragPos) / float3(viewDistance);
    float dielectricF0 = powr((materialIor - 1.0) / (materialIor + 1.0), 2.0);
    dielectricF0 = max(dielectricF0, reflectivity);
    float3 F0 = lerp(float3(dielectricF0), albedo, float3(metallic));
    float ssaoFactor =
        uniforms.useContactOcclusion != 0
            ? contactOcclusion(input.TexCoord, FragPos, N, geometryExtent)
            : clamp(ssao.SampleLevel(input.TexCoord, 0.0).x, 0.0, 1.0);

    float ssaoContrast =
        clamp(powr(ssaoFactor, 1.10000002), 0.0, 1.0);
    float occlusion =
        clamp(ao * (0.0500000007 +
                          (0.949999988 * ssaoContrast)),
                    0.0, 1.0);
    bool directLightingEnabled =
        (parameters.featureFlags & FEATURE_DIRECT_LIGHTING) != 0u;
    float3 directionalResult = 0.0;
    float3 pointResult = 0.0;
    float3 spotResult = 0.0;
    float3 areaResult = 0.0;
    if (directLightingEnabled) {
        for (int i = 0; i < parameters.directionalLightCount; ++i) {
            float cloudVisibility = i == 0 && globalClouds.enabled != 0
                ? globalCloudShadow(FragPos, normalize(-DirectionalLights[i].direction), globalClouds)
                : 1.0;
            float3 direct = calcDirectionalLight(DirectionalLights[i], N, V, F0,
                albedo, metallic, roughness, transmission);
            if (leaf) {
                float3 L = normalize(-DirectionalLights[i].direction);
                float backlightFade = lerp(1.0, 0.25, smoothstep(45.0, 140.0, viewDistance));
                direct = .82 * direct + DirectionalLights[i].diffuse *
                         DirectionalLights[i].intensity * leafBacklight(albedo, N, V, L) * backlightFade;
                direct *= lerp(lerp(0.38, 1.0, ao), ao * ao, smoothstep(16.0, 62.0, viewDistance));
            }
            float visibility = shadowVisibilityForLight(0, i, FragPos, shadowNormal, input.TexCoord, gl_FragCoord.xy) * cloudVisibility;
            if (i == 0 && !leaf && visibility > 0.05) {
                float3 sunDir = normalize(-DirectionalLights[i].direction);
                float contactVis = screenContactShadow(input.TexCoord, FragPos, N, sunDir, geometryExtent, viewDistance, gl_FragCoord.xy);
                visibility *= lerp(0.28, 1.0, contactVis);
            }
            directionalResult += direct * visibility;
        }
        for (int i = 0; i < parameters.pointLightCount; ++i)
            pointResult += calcPointLight(PointLights[i], FragPos, N, V, F0,
                albedo, metallic, roughness, transmission) *
                shadowVisibilityForLight(3, i, FragPos, shadowNormal, input.TexCoord, gl_FragCoord.xy);
        for (int i = 0; i < parameters.spotlightCount; ++i)
            spotResult += calcSpotLight(SpotLights[i], FragPos, N, V, F0,
                albedo, metallic, roughness, transmission) *
                shadowVisibilityForLight(1, i, FragPos, shadowNormal, input.TexCoord, gl_FragCoord.xy);
        for (int i = 0; i < parameters.areaLightCount; ++i) {
            AreaLight light = AreaLights[i];
            float3 right = normalize(light.right);
            float3 up = normalize(light.up);
            float3 lightNormal = normalize(cross(right, up));
            float3 contribution = 0.0;
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    float2 sample = (float2(x, y) + 0.5) / 4.0 - 0.5;
                    float3 delta = light.position + right * sample.x * light.size.x +
                                   up * sample.y * light.size.y - FragPos;
                    float distanceSquared = max(dot(delta, delta), 1e-4);
                    float3 direction = delta * rsqrt(distanceSquared);
                    float cosine = dot(lightNormal, -direction);
                    cosine = light.castsBothSides != 0 ? abs(cosine) : max(cosine, 0.0);
                    if (cosine < cos(radians(light.angle))) continue;
                    float3 radiance = light.diffuse * max(light.intensity, 0.0) * cosine *
                                      max(light.size.x * light.size.y, 0.0) / (distanceSquared * 16.0);
                    contribution += evaluateBRDF(direction, radiance, N, V, F0, albedo,
                                                 metallic, roughness, transmission);
                }
            }
            areaResult += contribution * shadowVisibilityForLight(2, i, FragPos, shadowNormal, input.TexCoord, gl_FragCoord.xy);
        }
    }
    float3 param_36 = FragPos;
    float3 param_37 = N;
    float3 param_38 = V;
    float3 param_39 = F0;
    float3 param_40 = albedo;
    float param_41 = metallic;
    float param_42 = roughness;
    float3 _1714 = getRimLight(param_36, param_37, param_38, param_39, param_40,
                               param_41, param_42, uniforms, environment);
    float3 rimResult = _1714;
    float3 lighting =
        ((((directionalResult + pointResult) + spotResult) + areaResult) +
         rimResult);
    float3 ambientColor = ambientLight.color.xyz;
    if (uniforms.useAutomaticAtmosphericAmbient != 0) {
        ambientColor = environmentEnabled
            ? float3(0.0f)
            : cloudFilteredSkyLight(evaluateAtmosphericSkyIrradiance(FragPos, N, atmosphericSky) * INV_PI,
                                    FragPos, float3(0.0, 1.0, 0.0), globalClouds);
    }
    float3 ambientBase =
        ((ambientColor * ambientLight.intensity) * albedo) *
        occlusion * (1.0 - metallic) * (1.0 - transmission) *
        (0.58 + 0.42 * saturate(N.y * 0.5 + 0.5));
    bool ddgiEnabled = ps.atlasParams.w > 0.0f && indirectEnabled;
    float ddgiCoverage = 0.0f;
    float3 ddgiIrradiance = float3(0.0f);
    if (ddgiEnabled) {
        ddgiIrradiance = sampleDDGIIrradiance(
            irradianceMap, ddgiDistanceMap, ps, FragPos, ddgiNormal, ddgiCoverage);
        if (uniforms.diffuseBounce > 0.0)
            ddgiCoverage *= 0.9;
    }
    float3 ambient = ambientBase * (1.0f - ddgiCoverage);
    if (!all(isfinite(ddgiIrradiance))) {
        ddgiIrradiance = float3(0.0f);
        ddgiCoverage = 0.0;
        ambient = ambientBase;
    }
    ddgiIrradiance = max(ddgiIrradiance, float3(0.0f));

    float ddgiDebugMode = ps.debugColor.w;
    float3 ddgiGain = max(ps.debugColor.xyz, float3(0.0f));
    if (ddgiGain.x < 1e-4f && ddgiGain.y < 1e-4f && ddgiGain.z < 1e-4f) {
        ddgiGain = float3(1.0f);
    }

    float3 ddgiDiffuse = ddgiIrradiance * albedo * INV_PI *
                         (1.0f - metallic) * (1.0f - transmission) *
                         occlusion * ddgiGain * ddgiCoverage;
    if (leaf && ddgiCoverage > 0.0 && viewDistance < 16.0) {
        float backCoverage = 0.0;
        float3 back = sampleDDGIIrradiance(
            irradianceMap, ddgiDistanceMap, ps, FragPos, -ddgiNormal, backCoverage);
        if (all(isfinite(back))) {
            float weight = (1.0 - smoothstep(9.0, 16.0, viewDistance)) * backCoverage;
            float3 transmitted = max(back, float3(0.0)) * leafTransmittance(albedo) *
                                 INV_PI * occlusion * ddgiGain;
            ddgiDiffuse += weight * (transmitted - .18 * ddgiDiffuse);
        }
    }
    ambient += ddgiDiffuse;
    if (indirectEnabled && uniforms.diffuseBounce > 0.0 && parameters.directionalLightCount > 0 &&
        viewDistance < 24.0) {
        float3 bounce = diffuseInterreflection(input.TexCoord, FragPos, N, geometryExtent, viewDistance);
        ambient += bounce * albedo * uniforms.diffuseBounce * (1.0 - 0.55 * ddgiCoverage) *
                   (1.0 - metallic) * (1.0 - transmission) * (1.0 - smoothstep(12.0, 24.0, viewDistance));
    }

    float3 viewFresnel = fresnelSchlick(max(dot(N, V), 0.0), F0);

    float3 iblContribution = float3(0.0);
    if (environmentEnabled) {
        float3 irradiance = float3(0.0);
        float3 cloudRatio = float3(1.0);
        if (atmosphericSky.enabled != 0) {
            float3 rawIrr = evaluateAtmosphericSkyIrradiance(FragPos, N, atmosphericSky) * INV_PI;
            irradiance = cloudFilteredSkyLight(rawIrr, FragPos, float3(0.0, 1.0, 0.0), globalClouds);
            if (dot(rawIrr, float3(1.0)) > 0.0003)
                cloudRatio = clamp(irradiance / max(rawIrr, float3(0.0001)), float3(0.0), float3(2.0));
        } else {
            irradiance = sampleEnvironmentRadiance(N, skybox);
        }
        float3 diffuseIBL = irradiance * albedo;
        float3 reflection = reflect(-V, N);
        float3 specularEnv;
        if (atmosphericSky.enabled != 0) {
            float3 rawSpec = evaluateAtmosphericSkyReflection(FragPos, reflection, N, roughness, atmosphericSky);
            specularEnv = roughness >= 0.30
                ? rawSpec * cloudRatio
                : cloudFilteredSkyLight(rawSpec, FragPos, reflection, globalClouds);
        } else {
            specularEnv = sampleEnvironmentRadiance(reflection, skybox);
        }
        float specularLuminance =
            dot(specularEnv, float3(0.2126, 0.7152, 0.0722));
        float3 ambientSpecular = ambientLight.color.xyz *
                                 ambientLight.intensity;
        specularEnv = atmosphericSky.enabled != 0 || specularLuminance > 0.0001
                          ? specularEnv
                          : ambientSpecular;
        float3 kS = environmentReflectionFresnel(dot(N, V), F0, roughness, metallic,
                                                   reflectivity, transmission);
        if (leaf)
            kS *= 0.85 * lerp(0.35, 1.0, ao);
        float3 kD = (float3(1.0) - kS) * (1.0 - metallic) *
                    (1.0 - transmission);
        float roughnessAttenuation = lerp(1.0, 0.150000006,
                                         clamp(roughness, 0.0, 1.0));
        float3 specularIBL = specularEnv * roughnessAttenuation;
        iblContribution =
            ((1.0f - ddgiCoverage) * kD * diffuseIBL + kS * specularIBL) *
            occlusion;
    }
    float3 finalColor = ambient + lighting + iblContribution;

    if (transmission > 0.0001 && metallic < 0.999) {
        float dispersionSpread = abbeNumber > 0.0
                                     ? max(materialIor - 1.0, 0.0) /
                                           max(abbeNumber, 1.0)
                                     : 0.0;
        float3 iorRgb = max(float3(materialIor - dispersionSpread * 0.5,
                                   materialIor,
                                   materialIor + dispersionSpread * 0.5),
                            float3(1.0001));
        float3 redDirection = refract(-V, N, 1.0 / iorRgb.x);
        float3 greenDirection = refract(-V, N, 1.0 / iorRgb.y);
        float3 blueDirection = refract(-V, N, 1.0 / iorRgb.z);
        if (dot(greenDirection, greenDirection) > 0.000001) {
            redDirection = dot(redDirection, redDirection) > 0.000001
                               ? normalize(redDirection)
                               : normalize(greenDirection);
            greenDirection = normalize(greenDirection);
            blueDirection = dot(blueDirection, blueDirection) > 0.000001
                                ? normalize(blueDirection)
                                : greenDirection;
            float3 probeTransmission = ddgiEnabled
                                           ? ddgiIrradiance * ddgiCoverage
                                           : float3(0.0f);
            float3 environmentTransmission = environmentEnabled
                ? float3(sampleSkyLighting(FragPos, redDirection).x,
                         sampleSkyLighting(FragPos, greenDirection).y,
                         sampleSkyLighting(FragPos, blueDirection).z)
                : float3(0.0f);
            float probeEnergy = dot(probeTransmission,
                                    float3(0.2126, 0.7152, 0.0722));
            float3 transmittedRadiance =
                probeEnergy > 0.0001
                    ? lerp(probeTransmission, environmentTransmission,
                           dispersionEnabled ? 0.3 : 0.12)
                    : environmentTransmission;
            float probeSpacing =
                max(max(ps.spacing.x, max(ps.spacing.y, ps.spacing.z)),
                    0.05);
            float opticalThickness =
                min(max(probeSpacing * 0.35, 0.05), attenuationDistance);
            float3 absorption = powr(
                attenuationColor,
                float3(opticalThickness / attenuationDistance));
            float volumeTransmission =
                exp(-mediumExtinction * opticalThickness);
            float3 mediumScatter =
                ddgiIrradiance * ddgiCoverage * attenuationColor *
                (1.0 - volumeTransmission) * INV_PI;
            transmittedRadiance = transmittedRadiance * absorption *
                                      volumeTransmission +
                                  mediumScatter;
            finalColor += transmittedRadiance *
                          (float3(1.0) - viewFresnel) * transmission;
        }
    }

    if (ddgiDebugMode >= 9.5f && ddgiDebugMode < 19.5f) {
        finalColor = float3(ssaoFactor);
    } else if (ddgiDebugMode >= 39.5f) {
        finalColor =
            max(ddgiDiffuse * 3.0f, float3(0.0f));
    } else if (ddgiDebugMode >= 29.5f) {
        finalColor = ddgiIrradiance * ddgiGain * ddgiCoverage * 4.0f;
    } else if (ddgiDebugMode >= 19.5f) {
        finalColor = ddgiDiffuse * 3.0f;
    }
    if ((parameters.featureFlags & FEATURE_EMISSION) != 0u)
        finalColor += max(gEmission.Load(pixel).xyz, 0.0);
    output.FragColor = float4(finalColor, 1.0);
    float brightness =
        dot(output.FragColor.xyz,
            float3(0.212599993, 0.715200007,
                   0.0722000003));
    float bloomContribution =
        max(brightness - environment.bloomThreshold, 0.0) /
        max(brightness, 0.00001);
    output.BrightColor =
        float4(finalColor * bloomContribution, 1.0);
    return output;
}
#endif
