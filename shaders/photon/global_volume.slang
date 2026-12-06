#pragma once

#include "../utils/global_clouds.slang"
#include "../utils/height_fog.slang"

#if defined(__METAL_VERSION__)
typedef primitive_acceleration_structure VolumeAccelerationStructure;
#else
typedef RaytracingAccelerationStructure VolumeAccelerationStructure;
#endif

struct PhotonVolumeParameters
{
    float4 fogColorDensity;
    float4 fogRangeHeight;
    float4 shaft;
    float4 lightDirection;
    float4 lightColor;
    float4 cloudAmbient;
};

float photonVolumeVisibility(VolumeAccelerationStructure scene, float3 position, float3 direction)
{
#if defined(__METAL_VERSION__)
    intersector<triangle_data> shadow;
    shadow.assume_geometry_type(geometry_type::triangle);
    shadow.set_triangle_cull_mode(triangle_cull_mode::none);
    ray shadowRay;
    shadowRay.origin = position;
    shadowRay.direction = direction;
    shadowRay.min_distance = 0.002;
    shadowRay.max_distance = 1.0e6;
    return shadow.intersect(shadowRay, scene, 0xFF).type == intersection_type::none ? 1.0 : 0.0;
#else
    RayDesc shadowRay;
    shadowRay.Origin = position;
    shadowRay.Direction = direction;
    shadowRay.TMin = 0.002;
    shadowRay.TMax = 1.0e6;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> shadow;
    shadow.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, shadowRay);
    while (shadow.Proceed()) {}
    return shadow.CommittedStatus() == COMMITTED_NOTHING ? 1.0 : 0.0;
#endif
}

float4 photonMediumSegment(VolumeAccelerationStructure scene, float3 origin, float3 direction,
                           float start, float end, float jitter, bool traceShadows,
                           PhotonVolumeParameters volume, GlobalCloudParameters clouds)
{
    float shaftEnd = min(end, volume.shaft.x);
    float fogEnd = min(end, volume.fogRangeHeight.x);
    float shaftLength = max(shaftEnd - start, 0.0);
    float3 scattered = float3(0.0);
    float transmittance = 1.0;
    float baseHeight = volume.fogRangeHeight.y;
    float falloff = volume.fogRangeHeight.z;
    if (shaftLength > 0.0 && volume.shaft.y > 0.0)
    {
        float3 toLight = volume.lightDirection.xyz;
        float phase = cloudPhase(dot(direction, toLight), volume.shaft.w);
        float3 light = volume.lightColor.xyz * (phase * volume.shaft.z);
        light *= globalCloudShadow(origin + direction * (start + shaftLength * 0.5), toLight, clouds);
        int steps = traceShadows ? clamp(int(ceil(12.0 * shaftLength / volume.shaft.x)), 2, 12) : 1;
        for (int step = 0; step < steps; ++step)
        {
            float t0 = float(step) / float(steps);
            float t1 = float(step + 1) / float(steps);
            float a = start + shaftLength * t0 * t0;
            float b = start + shaftLength * t1 * t1;
            float h = origin.y + direction.y * a;
            float shaftDepth = volume.shaft.y * heightFogIntegral(h, direction.y, b - a, baseHeight, falloff);
            float fogLength = clamp(fogEnd - a, 0.0, b - a);
            float fogDepth = volume.fogColorDensity.w * heightFogIntegral(h, direction.y, fogLength, baseHeight, falloff);
            float opticalDepth = shaftDepth + fogDepth;
            if (opticalDepth <= 1e-6)
                continue;
            float visibility = 1.0;
            if (traceShadows && shaftDepth > 1e-6)
                visibility = photonVolumeVisibility(scene, origin + direction * (a + (b - a) * jitter), toLight);
            float segmentT = exp(-opticalDepth);
            float3 source = shaftDepth * light * visibility + fogDepth * volume.fogColorDensity.xyz;
            scattered += transmittance * (1.0 - segmentT) * source / opticalDepth;
            transmittance *= segmentT;
            if (transmittance < 0.002)
                return float4(scattered, 1.0 - transmittance);
        }
        start = shaftEnd;
    }
    if (fogEnd > start)
    {
        float fogDepth = volume.fogColorDensity.w * heightFogIntegral(
            origin.y + direction.y * start, direction.y, fogEnd - start, baseHeight, falloff);
        float segmentT = exp(-fogDepth);
        scattered += transmittance * (1.0 - segmentT) * volume.fogColorDensity.xyz;
        transmittance *= segmentT;
    }
    return float4(scattered, 1.0 - transmittance);
}

float4 photonGlobalVolume(VolumeAccelerationStructure scene, float3 origin, float3 direction,
                          float surfaceDistance, float jitter, bool traceShadows,
                          PhotonVolumeParameters volume, GlobalCloudParameters clouds)
{
    float rayLength = max(max(volume.shaft.x, volume.fogRangeHeight.x),
                          clouds.enabled != 0 ? clouds.layer.w : 0.0);
    if (surfaceDistance > 0.0)
        rayLength = min(rayLength, surfaceDistance);
    if (rayLength <= 0.0)
        return float4(0.0);
    float2 interval = clouds.enabled != 0 ? cloudInterval(origin, direction, rayLength, clouds) : float2(0.0);
    if (interval.y <= interval.x)
        return photonMediumSegment(scene, origin, direction, 0.0, rayLength, jitter, traceShadows, volume, clouds);
    float4 cloud = marchClouds(origin, direction, interval, jitter, clouds,
                               volume.lightDirection.xyz, volume.lightColor.xyz, volume.cloudAmbient.xyz);
    float split = interval.x + (interval.y - interval.x) * 0.3;
    float4 front = photonMediumSegment(scene, origin, direction, 0.0, split, jitter, traceShadows, volume, clouds);
    float4 back = photonMediumSegment(scene, origin, direction, split, rayLength, jitter, traceShadows, volume, clouds);
    return volumeOver(front, volumeOver(cloud, back));
}

float4 photonReflectedClouds(float3 origin, float3 direction, float jitter,
                             PhotonVolumeParameters volume, GlobalCloudParameters clouds)
{
    if (clouds.enabled == 0)
        return float4(0.0);
    float2 interval = cloudInterval(origin, direction, clouds.layer.w, clouds);
    if (interval.y <= interval.x)
        return float4(0.0);
    return marchClouds(origin, direction, interval, jitter, clouds, volume.lightDirection.xyz,
                       volume.lightColor.xyz, volume.cloudAmbient.xyz);
}

float2 volumeLuminanceMoments(float2 moments, float4 volume)
{
    float t = 1.0 - volume.w;
    float l = dot(volume.xyz, float3(0.2126, 0.7152, 0.0722));
    return float2(t * moments.x + l, t * t * moments.y + 2.0 * t * l * moments.x + l * l);
}
