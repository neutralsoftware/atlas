struct TerrainVaryings
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 localPosition : TEXCOORD1;
    [[vk::location(2)]] float3 localNormal : TEXCOORD2;
    [[vk::location(3)]] float3 normal : TEXCOORD3;
    [[vk::location(4)]] float3 worldPosition : TEXCOORD4;
};

#if defined(ATLAS_VERTEX)
struct TerrainVertexInput
{
    [[vk::location(0)]] float3 position : TEXCOORD0;
    [[vk::location(1)]] float3 normal : TEXCOORD1;
    [[vk::location(2)]] float2 uv : TEXCOORD2;
    [[vk::location(4)]] float3 morphNormal : TEXCOORD4;
    [[vk::location(3)]] float3 morphTarget : TEXCOORD3;
};

struct TerrainTransform
{
    row_major float4x4 model;
    row_major float4x4 view;
    row_major float4x4 projection;
    row_major float4x4 normalTransform;
    float2 inverseExtent;
    float morph;
};

[[vk::binding(0, 0)]] ConstantBuffer<TerrainTransform> terrainTransform;

[shader("vertex")]
TerrainVaryings vertexMain(TerrainVertexInput input)
{
    TerrainVaryings output;
    float3 position = lerp(input.position, input.morphTarget, terrainTransform.morph);
    float4 worldPosition = mul(float4(position, 1.0), terrainTransform.model);
    float4 viewPosition = mul(worldPosition, terrainTransform.view);
    output.position = mul(viewPosition, terrainTransform.projection);
    output.uv = input.uv + (position.xz - input.position.xz) * terrainTransform.inverseExtent;
    output.localPosition = position;
    output.worldPosition = worldPosition.xyz;
    output.localNormal = lerp(input.normal, input.morphNormal, terrainTransform.morph);
    output.normal = mul(float4(output.localNormal, 0.0), terrainTransform.normalTransform).xyz;
    return output;
}
#endif

#if defined(ATLAS_FRAGMENT) && !defined(ATLAS_TERRAIN_POINT_SHADOW)
#include "../utils/terrain.slang"

[[vk::binding(0, 1)]] ConstantBuffer<TerrainParameters> terrain;
[[vk::binding(0, 2)]] Sampler2D terrainLayer0;
[[vk::binding(1, 2)]] Sampler2D terrainLayer1;
[[vk::binding(2, 2)]] Sampler2D terrainLayer2;
[[vk::binding(3, 2)]] Sampler2D terrainLayer3;
[[vk::binding(4, 2)]] Sampler2D terrainPaint;
[[vk::binding(5, 2)]] Sampler2D terrainMoisture;
[[vk::binding(6, 2)]] Sampler2D terrainTemperature;

float3 terrainSurface(TerrainVaryings input, out float ring)
{
    float3 normal = normalize(input.localNormal);
    float slope = 1.0 - abs(normal.y);
    float height = input.localPosition.y;
    float2 climate = float2(0.5, 0.5);
    if (terrain.climateMaps.x > 0.0)
        climate.x = terrainMoisture.Sample(input.uv).r;
    if (terrain.climateMaps.y > 0.0)
        climate.y = terrainTemperature.Sample(input.uv).r;

    float4 automatic = float4(1.0, 0.0, 0.0, 0.0);
    automatic = lerp(automatic, float4(0.0, 1.0, 0.0, 0.0),
                     terrainCoverage(terrain.layer1, height, slope, climate));
    automatic = lerp(automatic, float4(0.0, 0.0, 1.0, 0.0),
                     terrainCoverage(terrain.layer2, height, slope, climate));
    automatic = lerp(automatic, float4(0.0, 0.0, 0.0, 1.0),
                     terrainCoverage(terrain.layer3, height, slope, climate));
    float4 paint = terrainPaint.Sample(input.uv * terrain.paintUV.xy + terrain.paintUV.zw);
    paint *= float4(terrain.layer0.tint.a, terrain.layer1.tint.a,
                    terrain.layer2.tint.a, terrain.layer3.tint.a);
    float coverage = dot(paint, float4(1.0));
    float4 weights = automatic * saturate(1.0 - coverage) + paint / max(1.0, coverage);
    float3 triplanar = pow(abs(normal), float3(4.0));
    triplanar /= dot(triplanar, float3(1.0));

    float3 positionDx = ddx(input.localPosition);
    float3 positionDy = ddy(input.localPosition);
    float3 albedo = float3(0.0);
    if (weights.x > 0.0)
        albedo += weights.x * terrainAlbedo(terrain.layer0, terrainLayer0, input.localPosition, triplanar, positionDx, positionDy);
    if (weights.y > 0.0)
        albedo += weights.y * terrainAlbedo(terrain.layer1, terrainLayer1, input.localPosition, triplanar, positionDx, positionDy);
    if (weights.z > 0.0)
        albedo += weights.z * terrainAlbedo(terrain.layer2, terrainLayer2, input.localPosition, triplanar, positionDx, positionDy);
    if (weights.w > 0.0)
        albedo += weights.w * terrainAlbedo(terrain.layer3, terrainLayer3, input.localPosition, triplanar, positionDx, positionDy);

    ring = 0.0;
    if (terrain.brush.w > 0.0)
    {
        float distanceFromCenter = length((input.localPosition.xz - terrain.brush.xy) * terrain.brushScale);
        float edge = abs(distanceFromCenter - terrain.brush.z);
        float thickness = max(fwidth(distanceFromCenter), 0.01);
        ring = 1.0 - smoothstep(thickness, 2.0 * thickness, edge);
    }
    return albedo;
}

[shader("fragment")]
float4 fragmentMain(TerrainVaryings input) : SV_Target0
{
    float ring;
    float3 albedo = terrainSurface(input, ring);
    float lighting = saturate(dot(normalize(input.normal), terrain.lightDirection));
    float3 shaded = albedo * (terrain.ambient + terrain.directColor * lighting);
    return float4(lerp(shaded, float3(1.0, 0.68, 0.12), ring * 0.85), 1.0);
}

struct TerrainGBuffer
{
    float4 position : SV_Target0;
    float4 normal : SV_Target1;
    float4 albedo : SV_Target2;
    float4 material : SV_Target3;
    float4 optical : SV_Target4;
    float4 medium : SV_Target5;
    float4 emission : SV_Target6;
};

[shader("fragment")]
TerrainGBuffer deferredMain(TerrainVaryings input)
{
    float ring;
    float3 albedo = terrainSurface(input, ring);
    TerrainGBuffer result;
    result.position = float4(input.worldPosition, input.position.z);
    result.normal = float4(normalize(input.normal), 1.0);
    result.albedo = float4(lerp(albedo, float3(1.0, 0.68, 0.12), ring * 0.85), 1.0);
    result.material = float4(0.0, 0.85, 1.0, 0.0);
    result.optical = float4(0.0, 1.5, 0.0, 1.0);
    result.medium = float4(1.0, 1.0, 1.0, 0.0);
    result.emission = float4(0.0, 0.0, 0.0, 1.0);
    return result;
}
#endif
