#pragma once

#if defined(__METAL_VERSION__)
#define ATLAS_CLOUD_MIX mix
#else
#define ATLAS_CLOUD_MIX lerp
#endif

struct GlobalCloudParameters
{
    float4 layer;
    float4 weather;
    float3 windOffset;
    int enabled;
};

float cloudHash(int3 p)
{
    uint3 v = uint3(p) * uint3(1597334677u, 3812015801u, 2798796415u);
    uint h = (v.x ^ v.y ^ v.z) * 2246822519u;
    return float((h ^ (h >> 16)) & 65535u) / 65535.0;
}

float cloudNoise(float3 p)
{
    int3 i = int3(floor(p));
    float3 f = (p - floor(p));
    f = f * f * (3.0 - 2.0 * f);
    float4 taps0 = float4(cloudHash(i), cloudHash(i + int3(1, 0, 0)),
                          cloudHash(i + int3(0, 1, 0)), cloudHash(i + int3(1, 1, 0)));
    float4 taps1 = float4(cloudHash(i + int3(0, 0, 1)), cloudHash(i + int3(1, 0, 1)),
                          cloudHash(i + int3(0, 1, 1)), cloudHash(i + int3(1, 1, 1)));
    float4 taps = ATLAS_CLOUD_MIX(taps0, taps1, f.z);
    return ATLAS_CLOUD_MIX(ATLAS_CLOUD_MIX(taps.x, taps.y, f.x), ATLAS_CLOUD_MIX(taps.z, taps.w, f.x), f.y);
}

float cloudCoverage(float2 position, GlobalCloudParameters clouds)
{
    float3 uv = float3((position - clouds.windOffset.xz) / (clouds.layer.y * 4.5), 0.0);
    float weather = cloudNoise(uv) * 0.58 + cloudNoise(uv * 2.27 + 17.0) * 0.28 + cloudNoise(uv * 4.83 - 9.1) * 0.14;
    float threshold = ATLAS_CLOUD_MIX(1.0, 0.05, clouds.weather.x);
    return smoothstep(threshold - 0.08, threshold + 0.19, weather);
}

float3 cloudFilteredSkyLight(float3 radiance, float3 position, float3 direction,
                            GlobalCloudParameters clouds)
{
    if (clouds.enabled == 0 || position.y >= clouds.layer.x + clouds.layer.y)
        return radiance;

    float layerHeight = clouds.layer.x + 0.45 * clouds.layer.y;
    float distance = max(layerHeight - position.y, 0.0) / max(direction.y, 0.25);
    float cover = cloudCoverage(position.xz + direction.xz * distance, clouds);
    float opacity = cover * (1.0 - exp(-clouds.layer.z * 2.4));
    opacity *= 1.0 - smoothstep(clouds.layer.x, clouds.layer.x + clouds.layer.y, position.y);
    float luminance = dot(radiance, float3(0.2126, 0.7152, 0.0722));
    return ATLAS_CLOUD_MIX(radiance, float3(luminance), opacity);
}

float globalCloudDensity(float3 position, GlobalCloudParameters clouds, float footprint)
{
    float h = (position.y - clouds.layer.x) / clouds.layer.y;
    if (h <= 0.0 || h >= 1.0)
        return 0.0;
    float cover = cloudCoverage(position.xz, clouds);
    float baseProfile = smoothstep(0.0, 0.11, h);
    float topHeight = ATLAS_CLOUD_MIX(0.46, 0.90, cover);
    float profile = baseProfile * (1.0 - smoothstep(topHeight * 0.72, topHeight, h));
    if (cover <= 0.0 || profile <= 0.0)
        return 0.0;
    float3 p = (position - clouds.windOffset) / clouds.layer.y;
    float baseWeight = 1.0 - smoothstep(0.14, 0.36, footprint);
    float billows = 0.5;
    if (baseWeight > 0.0)
    {
        float b0 = cloudNoise(p * 2.3);
        float b1 = cloudNoise(p * 4.9 + 7.3);
        float b2 = cloudNoise(p * 9.7 - 3.4);
        billows = ATLAS_CLOUD_MIX(0.5, b0 * 0.54 + b1 * 0.30 + b2 * 0.16, baseWeight);
    }
    float detailWeight = 1.0 - smoothstep(0.03, 0.14, footprint);
    float erosion = 0.09;
    if (detailWeight > 0.0)
    {
        float wisp = (0.5 - cloudNoise(p * 15.3 + 11.0)) * 0.18;
        erosion += wisp * detailWeight * ATLAS_CLOUD_MIX(0.55, 1.35, h);
    }
    return clamp((cover * 0.92 + billows * 0.58 - 0.48 - erosion) * 2.3, 0.0, 1.0) *
           profile * clouds.layer.z;
}

float globalCloudShadow(float3 position, float3 direction, GlobalCloudParameters clouds)
{
    if (clouds.enabled == 0 || clouds.weather.y <= 0.0 || direction.y <= 0.015 ||
        position.y >= clouds.layer.x + clouds.layer.y)
        return 1.0;
    float t = max(clouds.layer.x + clouds.layer.y * 0.45 - position.y, 0.0) / direction.y;
    float3 samplePos = position + direction * t;
    float cover = cloudCoverage(samplePos.xz, clouds);
    float billow = cloudNoise((samplePos - clouds.windOffset) / clouds.layer.y * 2.3);
    float density = clamp((cover * 0.92 + billow * 0.58 - 0.54) * 2.1, 0.0, 1.0) * clouds.layer.z;
    float fade = 1.0 - smoothstep(clouds.layer.w * 0.65, clouds.layer.w, t);
    return 1.0 - clouds.weather.y * fade * (1.0 - exp(-density * 2.4));
}

float2 cloudInterval(float3 origin, float3 direction, float rayLength, GlobalCloudParameters globalClouds)
{
    float maxDistance = globalClouds.layer.w;
    float low = globalClouds.layer.x;
    float high = low + globalClouds.layer.y;
    if (abs(direction.y) < 0.00001)
        return origin.y > low && origin.y < high ? float2(0.0, min(rayLength, maxDistance))
                                                 : float2(0.0);
    float2 t = (float2(low, high) - origin.y) / direction.y;
    return float2(max(min(t.x, t.y), 0.0), min(max(t.x, t.y), min(rayLength, maxDistance)));
}

float cloudPhase(float mu, float g)
{
    return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * mu, 0.001), 1.5);
}

float viewCloudDensity(float3 origin, float3 direction, float t,
                       GlobalCloudParameters clouds, float footprint)
{
    float density = globalCloudDensity(origin + direction * t, clouds, footprint);
    return density * (1.0 - smoothstep(clouds.layer.w * 0.72, clouds.layer.w, t));
}

float4 marchClouds(float3 origin, float3 direction, float2 interval,
                   GlobalCloudParameters globalClouds, float3 toSun,
                   float3 lightColor, float3 ambientColor, float jitter = 0.0)
{
    float thickness = globalClouds.layer.y;
    float distance = interval.y - interval.x;
    const int maxSteps = 44;
    float stepLength = max(thickness / 16.0, distance / float(maxSteps));
    float footprint = stepLength / thickness;
    float mu = dot(direction, toSun);
    float phase = 0.62 + cloudPhase(mu, 0.68) * 0.075 + cloudPhase(mu, -0.22) * 0.14;
    float transmittance = 1.0;
    float3 scattered = float3(0.0);
    float start = min(interval.x + jitter * stepLength * 0.85, interval.y);
    float startDensity = viewCloudDensity(origin, direction, start, globalClouds, footprint);
    for (int step = 0; step < maxSteps && start < interval.y; ++step)
    {
        float end = step + 1 == maxSteps ? interval.y
                                        : min(interval.x + float(step + 1) * stepLength + jitter * stepLength * 0.85, interval.y);
        float segmentLength = end - start;
        if (segmentLength <= 0.0)
            break;
        float endDensity = viewCloudDensity(origin, direction, end, globalClouds, footprint);
        float density = 0.5 * (startDensity + endDensity);
        float sampleOffset = (2.0 * startDensity + endDensity) / max(6.0 * density, 1e-6);
        start = end;
        startDensity = endDensity;
        if (density <= 1e-6)
            continue;
        float3 position = origin + direction * (end - sampleOffset * segmentLength);
        float3 sun = float3(0.0);
        if (toSun.y > 0.0)
        {
            float nearDensity = globalCloudDensity(position + toSun * (thickness * 0.18), globalClouds, 0.28);
            float opticalDepth = nearDensity * 3.2;
            float visibility = ATLAS_CLOUD_MIX(exp(-opticalDepth), exp(-opticalDepth * 0.25) * 0.72, 0.45) *
                               (0.45 + 0.55 * (1.0 - exp(-opticalDepth * 2.2)));
            sun = lightColor * (phase * visibility * 1.42);
        }
        float h = clamp((position.y - globalClouds.layer.x) / thickness, 0.0, 1.0);
        float3 ambient = ambientColor * ATLAS_CLOUD_MIX(0.54, 1.08, h);
        float segmentT = exp(-density * segmentLength * (4.5 / thickness));
        scattered += transmittance * (1.0 - segmentT) * (ambient + sun);
        transmittance *= segmentT;
        if (transmittance < 0.015)
            break;
    }
    return float4(scattered, 1.0 - transmittance);
}

float4 volumeOver(float4 front, float4 back)
{
    return front + (1.0 - front.w) * back;
}

#undef ATLAS_CLOUD_MIX
