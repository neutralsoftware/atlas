#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace raytracing;

#include "path/types.metal"
#include "path/sampling.metal"
#include "path/spectral.metal"
#include "path/environment.metal"
#include "path/geometry.metal"
#include "path/materials.metal"
#include "path/visibility.metal"
#include "path/brdf.metal"
#include "path/lighting.metal"
#include "path/caustics.metal"
#include "path/integrator.metal"
kernel void main0(texture2d<float, access::write> outTex [[texture(0)]],
                  texture2d<float, access::read> historyTex [[texture(1)]],
                  texture2d<float, access::write> brightTex [[texture(2)]],
                  texture2d<float, access::write> albedoRoughnessTex [[texture(3)]],
                  texture2d<float, access::write> normalDepthTex [[texture(4)]],
                  texture2d<float, access::write> motionObjectTex [[texture(5)]],
                  texture2d<float, access::read> historyMomentsTex [[texture(6)]],
                  texture2d<float, access::read> historyGuideTex [[texture(7)]],
                  texture2d<float, access::write> historyOutTex [[texture(8)]],
                  texture2d<float, access::write> historyGuideOutTex [[texture(9)]],
                  texture2d<float, access::write> historyMomentsOutTex [[texture(10)]],
                  primitive_acceleration_structure sceneAS [[buffer(0)]],
                  constant CameraUniforms &cam [[buffer(1)]],
                  constant Material *materials [[buffer(2)]],
                  constant uint *primitiveObjects [[buffer(3)]],
                  constant VertexData *vertices [[buffer(4)]],
                  constant uint *indices [[buffer(5)]],
                  constant InstanceData *instanceData [[buffer(6)]],
                  constant DirectionalLightData &dirLight [[buffer(7)]],
                  constant SceneData &sceneData [[buffer(8)]],
                  constant PointLight *pointLights [[buffer(9)]],
                  constant SpotLight *spotLights [[buffer(10)]],
                  constant AreaLight *areaLights [[buffer(11)]],
                  constant EmissiveTriangle *emissiveTriangles [[buffer(14)]],
                  device const CausticPhoton *photons [[buffer(15)]],
                  device const uint *photonSlots [[buffer(16)]],
                  constant CausticSettings &caustics [[buffer(17)]],
                  constant AtmosphericSkyParameters &atmosphericSky [[buffer(18)]],
                  constant GlobalCloudParameters &globalClouds [[buffer(19)]],
                  constant PhotonVolumeParameters &photonVolume [[buffer(20)]],
                  PT_MATERIAL_TEXTURE_BINDINGS,
                  constant uint *blasPrimitiveOffsets [[buffer(13)]],
                  texturecube<float> skybox [[texture(60)]],
                  texture2d<float, access::read> directReservoirSampleTex [[texture(61)]],
                  texture2d<float, access::read> directReservoirStatsTex [[texture(62)]],
                  texture2d<float, access::write> directReservoirSampleOutTex [[texture(63)]],
                  texture2d<float, access::write> directReservoirStatsOutTex [[texture(64)]],
                  uint2 gid [[thread_position_in_grid]]) {
    uint w = outTex.get_width();
    uint h = outTex.get_height();
    uint pixelStride = max(sceneData.pixelStride, 1u);
    gid *= pixelStride;
    if (gid.x >= w || gid.y >= h)
        return;

    float2 uv = (float2(gid) + 0.5) / float2(w, h);
    float3 ro = cam.camPos;

    intersector<triangle_data> isect;
    isect.assume_geometry_type(geometry_type::triangle);
    isect.set_triangle_cull_mode(triangle_cull_mode::none);

    float3 color = float3(0.0);
    float2 sampleMoments = float2(0.0);
    float3 primaryAlbedo = float3(0.0);
    float3 primaryNormal = float3(0.0);
    float3 primaryPosition = float3(0.0);
    float3 primaryDirection = float3(0.0, 0.0, 1.0);
    float primaryDepth = 0.0;
    float primaryRoughness = 1.0;
    float primaryHitDistance = 0.0;
    uint primaryObjectId = 0xFFFFFFFFu;
    DirectReservoir directReservoir = emptyDirectReservoir();

    AtmosphericSkyParameters sky = copyAtmosphericSky(atmosphericSky);
    GlobalCloudParameters clouds = {globalClouds.layer, globalClouds.weather,
                                    globalClouds.windOffset, globalClouds.enabled};
    PhotonVolumeParameters medium = {photonVolume.fogColorDensity, photonVolume.fogRangeHeight,
                                     photonVolume.shaft, photonVolume.lightDirection,
                                     photonVolume.lightColor, photonVolume.cloudAmbient};
    uint spp = max(sceneData.raysPerPixel, 1u);
    uint iterations = spp + 1u;
    uint2 jitterOffset = uint2(seedBase(gid, w, 0u, 0xc13fa9a9u),
                               seedBase(gid, w, 0u, 0x91e10da5u));
    for (uint s = 0; s < iterations; ++s) {
        uint sampleIndex = sceneData.accumulatedSamples + max(s, 1u) - 1u;
        uint2 jitterSequence = jitterOffset + sampleIndex * uint2(0xc13fa9a9u, 0x91e10da5u);
        float2 pixelJitter = s == 0 ? float2(0.0)
                                   : float2(jitterSequence >> 8u) * (1.0 / 16777216.0) - 0.5;
        float2 sampleUv = (float2(gid) + 0.5 + pixelJitter) / float2(w, h);
        float2 sampleNdc = sampleUv * 2.0 - 1.0;
        sampleNdc.y = -sampleNdc.y;
        float4 sampleClip = float4(sampleNdc, 1.0, 1.0);
        float4 sampleWorldH = cam.invViewProj * sampleClip;
        float3 sampleWorldP = sampleWorldH.xyz / sampleWorldH.w;

        ray primaryRay;
        primaryRay.origin = ro;
        primaryRay.direction = normalize(sampleWorldP - ro);
        primaryRay.min_distance = 0.001;
        primaryRay.max_distance = 1.0e30;

        float3 sampleAlbedo = float3(0.0);
        float3 sampleNormal = float3(0.0);
        float3 samplePosition = float3(0.0);
        float sampleDepth = 0.0;
        float sampleRoughness = 1.0;
        float sampleHitDistance = 0.0;
        uint sampleObjectId = 0xFFFFFFFFu;

        float3 sample = sampleRadiance(
            gid, s, w, isect, sceneAS, primaryRay, materials, primitiveObjects,
            blasPrimitiveOffsets, vertices, indices, instanceData, dirLight,
            sceneData, pointLights, spotLights, areaLights,
            emissiveTriangles, photons, photonSlots, caustics,
            PT_MATERIAL_TEXTURE_ARGS, skybox, sky, medium, clouds, directReservoir,
            directReservoirSampleTex, directReservoirStatsTex,
            historyGuideTex, sampleAlbedo,
            sampleNormal, samplePosition, sampleDepth, sampleRoughness,
            sampleHitDistance, sampleObjectId);
        if (s > 0) {
            sample = all(isfinite(sample)) ? max(sample, float3(0.0)) : float3(0.0);
            sample = clampLuminance(sample, sceneData.fireflyClamp);
            float moment = min(luminance(sample), 255.0);
            sampleMoments += float2(moment, moment * moment);
            color += sample;
        }
        if (s == 0) {
            primaryAlbedo = sampleAlbedo;
            primaryNormal = sampleNormal;
            primaryPosition = samplePosition;
            primaryDirection = primaryRay.direction;
            primaryDepth = sampleDepth;
            primaryRoughness = sampleRoughness;
            primaryHitDistance = sampleHitDistance;
            primaryObjectId = sampleObjectId;
        }
    }


    float objectIdValue = primaryObjectId == 0xFFFFFFFFu
                              ? -1.0
                              : float(primaryObjectId);
    float2 encodedNormal = encodeNormal(primaryNormal);
    float4 currentGuide =
        float4(encodedNormal, primaryDepth, objectIdValue);
    float4 previousClip = cam.prevViewProj * float4(primaryPosition, 1.0);
    float2 previousNdc = previousClip.xy / max(abs(previousClip.w), 0.0001);
    float2 previousUv = float2(previousNdc.x * 0.5 + 0.5,
                               0.5 - previousNdc.y * 0.5);
    bool previousUvValid = previousClip.w > 0.0 &&
                           all(previousUv >= float2(0.0)) &&
                           all(previousUv <= float2(1.0));
    float totalWeight = float(sceneData.accumulatedSamples + spp);
    float3 accum = color / float(spp);
    float2 moments = sampleMoments / float(spp);
    if (globalClouds.enabled != 0 || photonVolume.fogRangeHeight.x > 0.0 || photonVolume.shaft.x > 0.0) {
        uint jitterBits = (jitterOffset.x ^ 0xa62b39f1u) + sceneData.accumulatedSamples * 0xc13fa9a9u;
        float jitter = float(jitterBits >> 8u) * (1.0 / 16777216.0);
        float4 volume = photonGlobalVolume(sceneAS, ro, primaryDirection,
            primaryObjectId != 0xFFFFFFFFu ? length(primaryPosition - ro) : 0.0, jitter,
            (sceneData.featureFlags & PHOTON_FEATURE_SHADOWS) != 0, medium, clouds);
        accum = volume.xyz + (1.0 - volume.w) * accum;
        moments = volumeLuminanceMoments(moments, volume);
    }
    if (sceneData.accumulatedSamples > 0) {
        float blend = float(spp) / totalWeight;
        accum = mix(historyTex.read(gid).xyz, accum, blend);
        moments = mix(historyMomentsTex.read(gid).xy, moments, blend);
    }
    float variance = max(moments.y - moments.x * moments.x, 0.0);

    constexpr float bloomKnee = 0.35;

    float3 presentColor = max(accum, float3(0.0));
    float brightness = max(luminance(accum), 0.0);
    float soft = clamp(brightness - sceneData.bloomThreshold + bloomKnee, 0.0,
                       bloomKnee * 2.0);
    soft = soft * soft / max(bloomKnee * 4.0, 0.00001);
    float contribution = max(brightness - sceneData.bloomThreshold, soft) /
                         max(brightness, 0.00001);
    float3 brightColor = presentColor * contribution;
    float2 motion = previousUvValid ? (uv - previousUv) * float2(w, h) : float2(0.0);
    bool directReservoirValid =
        directReservoir.sample.type != 0xFFFFFFFFu &&
        directReservoir.target > 1e-8f &&
        directReservoir.weightSum > 1e-8f &&
        directReservoir.sampleCount > 0.0f;
    float4 packedDirectSample =
        directReservoirValid
            ? float4(float(directReservoir.sample.type),
                     float(directReservoir.sample.index),
                     directReservoir.sample.uv)
            : float4(0.0f);
    float4 packedDirectStats =
        directReservoirValid
            ? float4(directReservoir.target, directReservoir.weightSum,
                     directReservoir.sampleCount, directReservoir.age)
            : float4(0.0f);

    for (uint y = 0; y < pixelStride; ++y) {
        for (uint x = 0; x < pixelStride; ++x) {
            uint2 pixel = gid + uint2(x, y);
            if (pixel.x >= w || pixel.y >= h) {
                continue;
            }
            historyOutTex.write(float4(accum, totalWeight), pixel);
            historyGuideOutTex.write(currentGuide, pixel);
            albedoRoughnessTex.write(float4(primaryAlbedo, primaryRoughness),
                                     pixel);
            normalDepthTex.write(float4(primaryNormal, primaryDepth), pixel);
            motionObjectTex.write(float4(motion, objectIdValue, previousUvValid ? 1.0 : 0.0), pixel);
            historyMomentsOutTex.write(
                float4(moments, variance,
                       primaryHitDistance),
                pixel);
            directReservoirSampleOutTex.write(packedDirectSample, pixel);
            directReservoirStatsOutTex.write(packedDirectStats, pixel);
            outTex.write(float4(presentColor, 1.0), pixel);
            brightTex.write(float4(brightColor, 1.0), pixel);
        }
    }
}
