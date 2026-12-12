#pragma once

float3 environmentReflectionFresnel(float cosTheta, float3 f0, float roughness,
                                    float metallic, float reflectivity, float transmission)
{
    float dielectricWeight = saturate(reflectivity / 0.04 + transmission);
    float weight = lerp(dielectricWeight, 1.0, metallic);
    float3 grazing = max(float3(1.0 - roughness), f0);
    return weight * lerp(f0, grazing, pow(1.0 - saturate(cosTheta), 5.0));
}
