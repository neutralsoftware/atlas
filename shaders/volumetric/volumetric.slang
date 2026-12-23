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
    float3 shadowTile;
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
    uint width, height;
    sunShadow.GetDimensions(width, height);
    float2 halfTexel = 0.5 / float2(width, height);
    uv = clamp(uv * volume.shadowTile.z + volume.shadowTile.xy,
               volume.shadowTile.xy + halfTexel, volume.shadowTile.xy + volume.shadowTile.z - halfTexel);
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
    float mieGlow = pow(saturate(dot(direction, volume.lightDirection)), 6.0);
    float3 fogRadiance = volume.fogColor + volume.lightColor * (mieGlow * 0.045);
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
    float integrationLength = shaftLength > 0.0 ? shaftLength : fogLength;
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
            float3 source = fogDepth * fogRadiance;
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

    if (fogLength > integrationLength)
    {
        float tail = volume.fogDensity * heightFogIntegral(origin.y + direction.y * integrationLength,
            direction.y, fogLength - integrationLength, volume.baseHeight, volume.heightFalloff);
        float tailT = exp(-tail);
        scattered += transmittance * (1.0 - tailT) * fogRadiance;
        transmittance *= tailT;
    }
    return float4(scattered, 1.0 - transmittance);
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
    float2 interval = globalClouds.enabled != 0 ? cloudInterval(origin, direction, rayLength, globalClouds) : float2(0.0);
    if (interval.y > interval.x)
    {
        float4 cloud = marchClouds(origin, direction, interval, globalClouds,
                                   volume.lightDirection, volume.lightColor, volume.cloudAmbient, jitter);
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
