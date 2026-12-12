#pragma once

struct TerrainLayer
{
    float4 tint;
    float4 heightSlope;
    float4 climate;
    float4 mapping;
    float4 pbr;
    float4 emissionNormal;
};

struct TerrainParameters
{
    TerrainLayer layer0;
    TerrainLayer layer1;
    TerrainLayer layer2;
    TerrainLayer layer3;
    float4 paintUV;
    float3 ambient;
    float3 directColor;
    float3 lightDirection;
    float2 climateMaps;
    float4 brush;
    float2 brushScale;
    row_major float4x4 normalTransform;
};

float terrainRange(float value, float minimum, float maximum, float feather)
{
    float lower = minimum == -1.0 ? 1.0 : smoothstep(minimum - feather, minimum + feather, value);
    float upper = maximum == -1.0 ? 1.0 : 1.0 - smoothstep(maximum - feather, maximum + feather, value);
    return lower * upper;
}

float terrainCoverage(TerrainLayer layer, float height, float slope, float2 climate)
{
    if (layer.tint.a == 0.0 ||
        (all(layer.heightSlope == -1.0) && all(layer.climate == -1.0)))
        return 0.0;
    return terrainRange(height, layer.heightSlope.x, layer.heightSlope.y, layer.mapping.y)
         * terrainRange(slope, layer.heightSlope.z, layer.heightSlope.w, layer.mapping.z)
         * terrainRange(climate.x, layer.climate.x, layer.climate.y, 0.1)
         * terrainRange(climate.y, layer.climate.z, layer.climate.w, 0.1);
}

struct TerrainSurface
{
    float3 albedo;
    float4 pbr;
    float3 emission;
    float3 perturbation;
};

void addTerrainLayer(inout TerrainSurface surface, TerrainLayer layer,
                     Sampler2D albedoMap, Sampler2D pbrMap, Sampler2D normalMap,
                     float weight, float3 triplanar, float3 position,
                     float3 positionDx, float3 positionDy)
{
    if (weight <= 0.0)
        return;

    float3 uv = position * layer.mapping.x;
    float3 dx = positionDx * layer.mapping.x;
    float3 dy = positionDy * layer.mapping.x;
    float3 albedo = float3(1.0);
    if (layer.mapping.w > 0.0) {
        albedo = albedoMap.SampleGrad(uv.zy, dx.zy, dy.zy).rgb * triplanar.x +
                 albedoMap.SampleGrad(uv.xz, dx.xz, dy.xz).rgb * triplanar.y +
                 albedoMap.SampleGrad(uv.xy, dx.xy, dy.xy).rgb * triplanar.z;
    }
    float3 orm = pbrMap.SampleGrad(uv.zy, dx.zy, dy.zy).rgb * triplanar.x +
                 pbrMap.SampleGrad(uv.xz, dx.xz, dy.xz).rgb * triplanar.y +
                 pbrMap.SampleGrad(uv.xy, dx.xy, dy.xy).rgb * triplanar.z;
    surface.albedo += weight * albedo * layer.tint.rgb;
    surface.pbr += weight * layer.pbr * float4(orm.zyx, 1.0);
    surface.emission += weight * layer.emissionNormal.rgb;
    if (layer.emissionNormal.a > 0.0) {
        float2 x = normalMap.SampleGrad(uv.zy, dx.zy, dy.zy).xy * 2.0 - 1.0;
        float2 y = normalMap.SampleGrad(uv.xz, dx.xz, dy.xz).xy * 2.0 - 1.0;
        float2 z = normalMap.SampleGrad(uv.xy, dx.xy, dy.xy).xy * 2.0 - 1.0;
        float3 perturbation = float3(0.0, x.y, x.x) * triplanar.x +
                              float3(y.x, 0.0, y.y) * triplanar.y +
                              float3(z.x, z.y, 0.0) * triplanar.z;
        surface.perturbation += weight * layer.emissionNormal.a * perturbation;
    }
}
