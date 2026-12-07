#pragma once

struct TerrainLayer
{
    float4 tint;
    float4 heightSlope;
    float4 climate;
    float4 mapping;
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

float3 terrainAlbedo(TerrainLayer layer, Sampler2D surface, float3 position,
                     float3 triplanar, float3 positionDx, float3 positionDy)
{
    if (layer.mapping.w == 0.0)
        return layer.tint.rgb;

    float3 uv = position * layer.mapping.x;
    float3 dx = positionDx * layer.mapping.x;
    float3 dy = positionDy * layer.mapping.x;
    return layer.tint.rgb * (
        surface.SampleGrad(uv.zy, dx.zy, dy.zy).rgb * triplanar.x +
        surface.SampleGrad(uv.xz, dx.xz, dy.xz).rgb * triplanar.y +
        surface.SampleGrad(uv.xy, dx.xy, dy.xy).rgb * triplanar.z);
}
