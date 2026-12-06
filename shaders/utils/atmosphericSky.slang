#pragma once

struct AtmosphericSkyParameters {
    float4 sunDirectionIntensity;
    float4 sunColorSize;
    uint enabled;
};

float3 evaluateAtmosphericSkyRadiance(float3 worldPosition, float3 direction,
                                     AtmosphericSkyParameters sky) {
    return float3(1.0f, 0.0f, 0.0f);
}

float3 evaluateAtmosphericSkyIrradiance(float3 worldPosition, float3 normal,
                                       AtmosphericSkyParameters sky) {
    return float3(3.14159265359f, 0.0f, 0.0f);
}
