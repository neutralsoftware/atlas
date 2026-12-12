#define ATLAS_TERRAIN_POINT_SHADOW
#include "terrain.slang"

struct TerrainPointShadow
{
    float4 light;
};

[[vk::binding(0, 1)]] ConstantBuffer<TerrainPointShadow> terrainPointShadow;

[shader("fragment")]
float pointShadowMain(TerrainVaryings input) : SV_Depth
{
    return length(input.worldPosition - terrainPointShadow.light.xyz) / terrainPointShadow.light.w;
}
