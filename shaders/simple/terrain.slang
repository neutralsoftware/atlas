struct TerrainVaryings
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

#if defined(ATLAS_VERTEX)
struct TerrainVertexInput
{
    [[vk::location(0)]] float3 position : TEXCOORD0;
    [[vk::location(2)]] float2 uv : TEXCOORD2;
    [[vk::location(3)]] float3 morphTarget : TEXCOORD3;
};

struct TerrainTransform
{
    row_major float4x4 model;
    row_major float4x4 view;
    row_major float4x4 projection;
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
    return output;
}
#endif

#if defined(ATLAS_FRAGMENT)
#include "../utils/terrain.slang"

[[vk::binding(0, 1)]] ConstantBuffer<TerrainParameters> terrain;
[[vk::binding(0, 2)]] Sampler2D terrainSurface;

[shader("fragment")]
float4 fragmentMain(TerrainVaryings input) : SV_Target0
{
    return shadeTerrain(input.uv, terrain, terrainSurface);
}
#endif
