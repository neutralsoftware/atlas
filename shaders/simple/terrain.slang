struct TerrainVaryings
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float3 localPosition : TEXCOORD1;
    [[vk::location(2)]] float3 localNormal : TEXCOORD2;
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
#if defined(ATLAS_BACKEND_VULKAN)
    uint vertexIndex : SV_VulkanVertexID;
#endif
};

struct TerrainTransform
{
    row_major float4x4 model;
    row_major float4x4 view;
    row_major float4x4 projection;
    float2 inverseExtent;
    float morph;
#if defined(ATLAS_BACKEND_VULKAN)
    int verticesPerChunk;
#endif
};

[[vk::binding(0, 0)]] ConstantBuffer<TerrainTransform> terrainTransform;
#if defined(ATLAS_BACKEND_VULKAN)
struct TerrainMorphs
{
    float4 values[8];
};
[[vk::binding(1, 0)]] ConstantBuffer<TerrainMorphs> terrainMorphs;
#endif

[shader("vertex")]
TerrainVaryings vertexMain(TerrainVertexInput input)
{
    TerrainVaryings output;
    float morph = terrainTransform.morph;
#if defined(ATLAS_BACKEND_VULKAN)
    if (terrainTransform.verticesPerChunk > 0) {
        uint slot = input.vertexIndex / uint(terrainTransform.verticesPerChunk);
        morph = terrainMorphs.values[slot / 4][slot % 4];
    }
#endif
    float3 position = lerp(input.position, input.morphTarget, morph);
    float4 worldPosition = mul(float4(position, 1.0), terrainTransform.model);
    float4 viewPosition = mul(worldPosition, terrainTransform.view);
    output.position = mul(viewPosition, terrainTransform.projection);
    output.uv = input.uv + (position.xz - input.position.xz) * terrainTransform.inverseExtent;
    output.localPosition = position;
    output.worldPosition = worldPosition.xyz;
    output.localNormal = lerp(input.normal, input.morphNormal, morph);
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

[[vk::binding(7, 2)]] Sampler2D terrainPbr0;
[[vk::binding(8, 2)]] Sampler2D terrainPbr1;
[[vk::binding(9, 2)]] Sampler2D terrainPbr2;
[[vk::binding(10, 2)]] Sampler2D terrainPbr3;
[[vk::binding(11, 2)]] Sampler2D terrainNormal0;
[[vk::binding(12, 2)]] Sampler2D terrainNormal1;
[[vk::binding(13, 2)]] Sampler2D terrainNormal2;
[[vk::binding(14, 2)]] Sampler2D terrainNormal3;

[[vk::binding(15, 2)]] TerrainScalarMap terrainMetallic0;
[[vk::binding(16, 2)]] TerrainScalarMap terrainMetallic1;
[[vk::binding(17, 2)]] TerrainScalarMap terrainMetallic2;
[[vk::binding(18, 2)]] TerrainScalarMap terrainMetallic3;
[[vk::binding(19, 2)]] TerrainScalarMap terrainRoughness0;
[[vk::binding(20, 2)]] TerrainScalarMap terrainRoughness1;
[[vk::binding(21, 2)]] TerrainScalarMap terrainRoughness2;
[[vk::binding(22, 2)]] TerrainScalarMap terrainRoughness3;
[[vk::binding(23, 2)]] TerrainScalarMap terrainAO0;
[[vk::binding(24, 2)]] TerrainScalarMap terrainAO1;
[[vk::binding(25, 2)]] TerrainScalarMap terrainAO2;
[[vk::binding(26, 2)]] TerrainScalarMap terrainAO3;
[[vk::binding(27, 2)]] TerrainScalarMap terrainDisplacement0;
[[vk::binding(28, 2)]] TerrainScalarMap terrainDisplacement1;
[[vk::binding(29, 2)]] TerrainScalarMap terrainDisplacement2;
[[vk::binding(30, 2)]] TerrainScalarMap terrainDisplacement3;

TerrainSurface terrainSurface(TerrainVaryings input, out float ring, out float3 worldNormal)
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
    float4 paint = float4(0.0);
    if (terrain.hasPaint > 0.0)
        paint = terrainPaint.Sample(input.uv * terrain.paintUV.xy + terrain.paintUV.zw);
    paint *= float4(terrain.layer0.tint.a, terrain.layer1.tint.a,
                    terrain.layer2.tint.a, terrain.layer3.tint.a);
    float coverage = dot(paint, float4(1.0));
    float4 weights = automatic * saturate(1.0 - coverage) + paint / max(1.0, coverage);
    float breakup = terrainFbm(input.worldPosition.xz * 0.065);
    float4 edgeShift = weights * (1.0 - weights) * breakup * 0.42;
    weights = max(weights + float4(-edgeShift.y - edgeShift.z - edgeShift.w, edgeShift.y, edgeShift.z, edgeShift.w), 0.0);
    weights /= max(dot(weights, float4(1.0)), 1e-5);
    float3 triplanar = pow(abs(normal), float3(4.0));
    triplanar = max(triplanar - 0.003, 0.0);
    triplanar /= dot(triplanar, float3(1.0));

    float3 positionDx = ddx(input.localPosition);
    float3 positionDy = ddy(input.localPosition);
    float3 toCamera = terrain.localViewDirection.w > 0.0
        ? terrain.localViewDirection.xyz : terrain.localCamera - input.localPosition;
    float3 viewDirection = toCamera * rsqrt(max(dot(toCamera, toCamera), 1e-8));
    TerrainSurface surface = {};
    addTerrainLayer(surface, terrain.layer0, terrainLayer0, terrainPbr0, terrainNormal0,
                    terrainMetallic0, terrainRoughness0, terrainAO0, terrainDisplacement0,
                    weights.x, triplanar, normal, viewDirection, input.localPosition, positionDx, positionDy);
    addTerrainLayer(surface, terrain.layer1, terrainLayer1, terrainPbr1, terrainNormal1,
                    terrainMetallic1, terrainRoughness1, terrainAO1, terrainDisplacement1,
                    weights.y, triplanar, normal, viewDirection, input.localPosition, positionDx, positionDy);
    addTerrainLayer(surface, terrain.layer2, terrainLayer2, terrainPbr2, terrainNormal2,
                    terrainMetallic2, terrainRoughness2, terrainAO2, terrainDisplacement2,
                    weights.z, triplanar, normal, viewDirection, input.localPosition, positionDx, positionDy);
    addTerrainLayer(surface, terrain.layer3, terrainLayer3, terrainPbr3, terrainNormal3,
                    terrainMetallic3, terrainRoughness3, terrainAO3, terrainDisplacement3,
                    weights.w, triplanar, normal, viewDirection, input.localPosition, positionDx, positionDy);
    if (terrain.waterParams.y > 0.5) {
        float waterOffset = input.worldPosition.y - terrain.waterParams.x;
        float dryness = smoothstep(-0.5, 0.42, waterOffset);
        surface.albedo *= lerp(0.42, 1.0, dryness);
        surface.pbr.y = lerp(0.16, surface.pbr.y, dryness);
    }
    normal += surface.perturbation - normal * dot(normal, surface.perturbation);
    worldNormal = normalize(mul(float4(normal, 0.0), terrain.normalTransform).xyz);

    ring = 0.0;
    if (terrain.brush.w > 0.0)
    {
        float distanceFromCenter = length((input.localPosition.xz - terrain.brush.xy) * terrain.brushScale);
        float edge = abs(distanceFromCenter - terrain.brush.z);
        float thickness = max(fwidth(distanceFromCenter), 0.01);
        ring = 1.0 - smoothstep(thickness, 2.0 * thickness, edge);
    }
    return surface;
}

[shader("fragment")]
float4 fragmentMain(TerrainVaryings input) : SV_Target0
{
    float ring;
    float3 normal;
    TerrainSurface surface = terrainSurface(input, ring, normal);
    float lighting = saturate(dot(normal, terrain.lightDirection));
    float3 shaded = surface.albedo * (terrain.ambient * saturate(surface.pbr.z) +
                                       terrain.directColor * lighting) + surface.emission;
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
    float3 normal;
    TerrainSurface surface = terrainSurface(input, ring, normal);
    TerrainGBuffer result;
    result.position = float4(input.worldPosition, input.position.z);
    result.normal = float4(normal, 1.0);
    result.albedo = float4(saturate(lerp(surface.albedo, float3(1.0, 0.68, 0.12), ring * 0.85)), saturate(surface.pbr.z));
    result.material = saturate(surface.pbr);
    result.optical = float4(0.0, 1.5, 0.0, 1.0);
    result.medium = float4(1.0, 1.0, 1.0, 0.0);
    result.emission = float4(max(surface.emission, 0.0), 1.0);
    return result;
}
#endif
