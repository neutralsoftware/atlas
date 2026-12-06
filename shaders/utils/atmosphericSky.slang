#pragma once

static const float ATM_PI = 3.14159265359f;

struct AtmosphericSkyParameters
{
    float4 sunDirectionIntensity;
    float4 sunColorSize;

    float4 planetParameters;
    float4 densityParameters;

    float4 rayleighScattering;
    float4 mieScattering;
    float4 mieAbsorption;
    float4 ozoneAbsorption;

    float4 groundAlbedo;

    uint enabled;
};

float3 evaluateAtmosphericSkyRadiance(float3 worldPosition, float3 direction,
    AtmosphericSkyParameters sky)
{
    return float3(1.0f, 0.0f, 0.0f);
}

float3 evaluateAtmosphericSkyIrradiance(float3 worldPosition, float3 normal,
    AtmosphericSkyParameters sky)
{
    return float3(3.14159265359f, 0.0f, 0.0f);
}
