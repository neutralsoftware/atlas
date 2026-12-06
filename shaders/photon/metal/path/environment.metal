#pragma once

#include <metal_stdlib>
using namespace metal;

#include "types.metal"
#include "spectral.metal"
#include "../../../utils/atmosphericSky.slang"

constexpr sampler skyboxSampler(coord::normalized, address::clamp_to_edge,
                                filter::linear, mip_filter::linear);

float4 skyColor(float3 origin, float3 dir, texturecube<float> skybox,
                constant SceneData &sceneData,
                thread const SpectralPath &path) {
    float3 sampleDir = dir;
    float len2 = dot(sampleDir, sampleDir);

    if (len2 > 1e-10) {
        sampleDir *= rsqrt(len2);
    } else {
        sampleDir = float3(0.0, 1.0, 0.0);
    }

    float3 skyRGB;
    if (sceneData.atmosphereSkyEnabled != 0) {
        AtmosphericSkyParameters sky = {
            float4(sceneData.atmosphereSunDirection, sceneData.atmosphereSunIntensity),
            float4(sceneData.atmosphereSunColor, sceneData.atmosphereSunSize),
            sceneData.atmosphereSkyEnabled
        };
        skyRGB = evaluateAtmosphericSkyRadiance(origin, sampleDir, sky);
    } else {
        skyRGB = skybox.sample(skyboxSampler, sampleDir).xyz +
                 sceneData.ambientColor * max(sceneData.ambientIntensity, 0.0f);
    }

    float4 result = float4(0.0);
    for (uint i = 0; i < PHOTON_SPECTRAL_LANE_COUNT; ++i) {
        result[i] = rgbToEmissionAtWavelength(skyRGB, path.wavelengthNm[i]);
    }
    return result;
}
