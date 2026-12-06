#if defined(ATLAS_VERTEX)
#include "utils/fullscreen.slang"
#endif

#if defined(ATLAS_FRAGMENT)
#include "utils/height_fog.slang"
#include "utils/global_clouds.slang"

struct VolumeParameters
{
    row_major float4x4 worldFromClip;
    row_major float4x4 lightFromWorld;
    float3 cameraPosition;
    float density;
    float3 lightDirection;
    float scattering;
    float3 lightColor;
    float anisotropy;
    float maxDistance;
    float baseHeight;
    float heightFalloff;
    float shadowBias;
    int hasShadow;
    int orthographic;
    float fogDensity;
    float fogMaxDistance;
    float3 fogColor;
    float3 cloudAmbient;
};

struct FragmentInput
{
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

struct VolumeOutput
{
    float4 radianceOpacity : SV_Target0;
    float4 depthGuide : SV_Target1;
};

[[vk::binding(0, 1)]] ConstantBuffer<VolumeParameters> volume;
[[vk::binding(1, 1)]] ConstantBuffer<GlobalCloudParameters> globalClouds;
[[vk::binding(0, 2)]] Sampler2D sceneDepth;
[[vk::binding(1, 2)]] Sampler2D sunShadow;

float sunVisibility(float3 position)
{
    if (volume.hasShadow == 0)
        return 1.0;

    float4 clip = mul(float4(position, 1.0), volume.lightFromWorld);
    float3 projected = clip.xyz / clip.w;
    float2 uv = projected.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || projected.z < 0.0 || projected.z > 1.0)
        return 1.0;
    return float(projected.z - volume.shadowBias <= sunShadow.SampleLevel(uv, 0).x);
}

float4 integrateMedium(float3 origin, float3 direction, float jitter,
                       float rayStart, float rayEnd, int shadowSteps)
{
    float shaftLength = clamp(volume.maxDistance - rayStart, 0.0, rayEnd - rayStart);
    float fogLength = clamp(volume.fogMaxDistance - rayStart, 0.0, rayEnd - rayStart);
    if (max(shaftLength, fogLength) <= 0.0)
        return float4(0.0);
    origin += direction * rayStart;

    float3 sunlight = float3(0.0);
    if (volume.density > 0.0)
    {
        float g = volume.anisotropy;
        float mu = dot(direction, volume.lightDirection);
        float phase = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * mu, 0.001), 1.5);
        float3 midpoint = origin + direction * (0.5 * shaftLength);
        sunlight = volume.lightColor * (phase * volume.scattering) *
                   globalCloudShadow(midpoint, volume.lightDirection, globalClouds);
    }

    float transmittance = 1.0;
    float3 scattered = float3(0.0);
    int steps = volume.hasShadow != 0 && shaftLength > 0.0 ? shadowSteps : 1;
    if (volume.fogDensity > 0.0 && volume.density > 0.0 && fogLength != shaftLength)
        steps = max(steps, 8);
    float integrationLength = max(shaftLength, fogLength);
    for (int step = 0; step < steps; ++step)
    {
        float t0 = float(step) / float(steps);
        float t1 = float(step + 1) / float(steps);
        float start = integrationLength * t0 * t0;
        float end = integrationLength * t1 * t1;
        float shaftSegment = clamp(shaftLength - start, 0.0, end - start);
        float fogSegment = clamp(fogLength - start, 0.0, end - start);
        float h = origin.y + direction.y * start;
        float shaftDepth = volume.density * heightFogIntegral(
            h, direction.y, shaftSegment, volume.baseHeight, volume.heightFalloff);
        float fogDepth = volume.fogDensity * heightFogIntegral(
            h, direction.y, fogSegment, volume.baseHeight, volume.heightFalloff);
        float opticalDepth = shaftDepth + fogDepth;
        float segmentT = exp(-opticalDepth);
        if (opticalDepth > 1e-6)
        {
            float3 source = fogDepth * volume.fogColor;
            if (shaftDepth > 1e-6)
            {
                float3 samplePosition = origin + direction * (start + shaftSegment * jitter);
                source += shaftDepth * sunlight * sunVisibility(samplePosition);
            }
            scattered += transmittance * (1.0 - segmentT) * source / opticalDepth;
        }
        transmittance *= segmentT;
        if (transmittance < 0.002)
            break;
    }

    return float4(scattered, 1.0 - transmittance);
}

float2 cloudInterval(float3 origin, float3 direction, float rayLength)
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

float4 marchClouds(float3 origin, float3 direction, float2 interval, float jitter)
{
    float thickness = globalClouds.layer.y;
    float distance = interval.y - interval.x;
    int steps = clamp(int(ceil(distance / (thickness / 14.0))), 4, 16);
    float stepLength = distance / float(steps);
    float3 toSun = volume.lightDirection;
    float mu = dot(direction, toSun);
    float phase = 0.56 + cloudPhase(mu, 0.68) * 0.065 + cloudPhase(mu, -0.22) * 0.12;
    float transmittance = 1.0;
    float3 scattered = float3(0.0);
    for (int step = 0; step < steps; ++step)
    {
        float t = interval.x + (float(step) + jitter) * stepLength;
        float3 position = origin + direction * t;
        float density = globalCloudDensity(position, globalClouds, true);
        density *= 1.0 - smoothstep(globalClouds.layer.w * 0.72, globalClouds.layer.w, t);
        if (density < 0.001)
            continue;
        float3 sun = float3(0.0);
        if (toSun.y > 0.0)
        {
            float nearDensity = globalCloudDensity(position + toSun * (thickness * 0.12), globalClouds, false);
            float farDensity = globalCloudDensity(position + toSun * (thickness * 0.46), globalClouds, false);
            float opticalDepth = nearDensity * 1.1 + farDensity * 2.8;
            float visibility = 0.76 * exp(-opticalDepth) + 0.24 * exp(-opticalDepth * 0.28);
            sun = volume.lightColor * (phase * visibility);
        }
        float h = saturate((position.y - globalClouds.layer.x) / thickness);
        float3 ambient = volume.cloudAmbient * lerp(0.46, 1.0, h);
        float segmentT = exp(-density * stepLength * (4.5 / thickness));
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

[shader("fragment")]
VolumeOutput fragmentMain(FragmentInput input, float4 pixel : SV_Position)
{
    float2 ndc = input.uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float depth = sceneDepth.SampleLevel(input.uv, 0).x;
    float4 endpoint = mul(float4(ndc, depth, 1.0), volume.worldFromClip);
    float4 nearPoint = mul(float4(ndc, 0.0, 1.0), volume.worldFromClip);
    float3 origin = volume.orthographic != 0 ? nearPoint.xyz / nearPoint.w : volume.cameraPosition;
    float3 ray = endpoint.xyz - origin * endpoint.w;
    float rayLength = length(ray) / max(endpoint.w, 1e-6);
    float3 direction = rayLength > 1e-5 ? normalize(ray) : float3(0.0, 0.0, 1.0);
    if (depth >= 1.0)
        rayLength = max(max(volume.maxDistance, volume.fogMaxDistance),
                        globalClouds.enabled != 0 ? globalClouds.layer.w : 0.0);
    float jitter = frac(52.9829189 * frac(dot(floor(pixel.xy), float2(0.06711056, 0.00583715))));
    float4 result;
    float2 interval = globalClouds.enabled != 0 ? cloudInterval(origin, direction, rayLength) : float2(0.0);
    if (interval.y > interval.x)
    {
        float4 cloud = marchClouds(origin, direction, interval, jitter);
        float split = lerp(interval.x, interval.y, 0.3);
        float4 front = integrateMedium(origin, direction, jitter, 0.0, split, 14);
        float4 back = integrateMedium(origin, direction, jitter, split, rayLength, 6);
        result = volumeOver(front, volumeOver(cloud, back));
    }
    else
    {
        result = integrateMedium(origin, direction, jitter, 0.0, rayLength, 20);
    }
    VolumeOutput output;
    output.radianceOpacity = result;
    output.depthGuide = float4(log2(1.0 + rayLength), float(depth < 1.0), 0.0, 0.0);
    return output;
}
#endif
