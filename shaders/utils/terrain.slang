#pragma once

struct TerrainLayer
{
    float4 tint;
    float4 heightSlope;
    float4 climate;
    float4 mapping;
    float4 pbr;
    float4 emissionNormal;
    float4 detailMaps;
    float hasPackedPBR;
    float variation;
};

struct TerrainParameters
{
    TerrainLayer layer0;
    TerrainLayer layer1;
    TerrainLayer layer2;
    TerrainLayer layer3;
    float4 paintUV;
    float hasPaint;
    float3 ambient;
    float3 directColor;
    float3 lightDirection;
    float2 climateMaps;
    float4 brush;
    float2 brushScale;
    row_major float4x4 normalTransform;
    float3 localCamera;
    float4 localViewDirection;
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

typedef Texture2D<float4> TerrainScalarMap;

#if defined(ATLAS_BACKEND_VULKAN)
[[vk::binding(31, 2)]] SamplerState terrainScalarSampler;

float sampleTerrainScalar(TerrainScalarMap map, float2 uv, float2 dx, float2 dy)
{
    return map.SampleGrad(terrainScalarSampler, uv, dx, dy).r;
}
#else
float sampleTerrainScalar(TerrainScalarMap map, float2 uv, float2 dx, float2 dy)
{
    uint width, height, levels;
    map.GetDimensions(0, width, height, levels);
    float2 size = float2(width, height);
    float footprint = max(length(dx * size), length(dy * size));
    uint mip = uint(clamp(log2(max(footprint, 1.0)) + 0.5, 0.0, float(levels - 1)));
    map.GetDimensions(mip, width, height, levels);

    int2 extent = int2(width, height);
    float2 pixel = frac(uv) * float2(extent) - 0.5;
    int2 lower = (int2(floor(pixel)) + extent) % extent;
    int2 upper = (lower + 1) % extent;
    float2 blend = frac(pixel);
    float low = lerp(map.Load(int3(lower, mip)).r,
                     map.Load(int3(upper.x, lower.y, mip)).r, blend.x);
    float high = lerp(map.Load(int3(lower.x, upper.y, mip)).r,
                      map.Load(int3(upper, mip)).r, blend.x);
    return lerp(low, high, blend.y);
}
#endif

float sampleTerrainScalarTriplanar(TerrainScalarMap map, float3 uv,
                                   float3 dx, float3 dy, float3 weights)
{
    float value = 0.0;
    if (weights.x > 0.0)
        value += weights.x * sampleTerrainScalar(map, uv.zy, dx.zy, dy.zy);
    if (weights.y > 0.0)
        value += weights.y * sampleTerrainScalar(map, uv.xz, dx.xz, dy.xz);
    if (weights.z > 0.0)
        value += weights.z * sampleTerrainScalar(map, uv.xy, dx.xy, dy.xy);
    return value;
}

void addTerrainLayer(inout TerrainSurface surface, TerrainLayer layer,
                     Sampler2D albedoMap, Sampler2D pbrMap, Sampler2D normalMap,
                     TerrainScalarMap metallicMap, TerrainScalarMap roughnessMap,
                     TerrainScalarMap aoMap, TerrainScalarMap displacementMap,
                     float weight, float3 triplanar, float3 normal, float3 viewDirection,
                     float3 position,
                     float3 positionDx, float3 positionDy)
{
    if (weight <= 0.0)
        return;

    float3 uv = position * layer.mapping.x;
    float3 dx = positionDx * layer.mapping.x;
    float3 dy = positionDy * layer.mapping.x;
    if (layer.variation > 0.0) {
        float3 phase = uv.zxy * 1.27 + uv.yzx * 0.76;
        float3 gradient = 0.17 * layer.variation * cos(phase);
        uv += 0.17 * layer.variation * sin(phase);
        dx += gradient * (dx.zxy * 1.27 + dx.yzx * 0.76);
        dy += gradient * (dy.zxy * 1.27 + dy.yzx * 0.76);
    }
    if (layer.detailMaps.w > 0.0) {
        float fade = 1.0 - smoothstep(0.05, 0.20, max(length(dx), length(dy)));
        if (fade > 0.0) {
            float facing = dot(viewDirection, normal);
            float3 tangentView = viewDirection - normal * facing;
            float3 offset = tangentView * (layer.detailMaps.w * fade / max(facing, 0.25));
            float height = sampleTerrainScalarTriplanar(displacementMap, uv, dx, dy, triplanar);
            uv += offset * (height - 1.0);
        }
    }
    float3 albedo = float3(1.0);
    if (layer.mapping.w > 0.0) {
        albedo = float3(0.0);
        if (triplanar.x > 0.0)
            albedo += albedoMap.SampleGrad(uv.zy, dx.zy, dy.zy).rgb * triplanar.x;
        if (triplanar.y > 0.0)
            albedo += albedoMap.SampleGrad(uv.xz, dx.xz, dy.xz).rgb * triplanar.y;
        if (triplanar.z > 0.0)
            albedo += albedoMap.SampleGrad(uv.xy, dx.xy, dy.xy).rgb * triplanar.z;
        if (layer.variation > 0.0 && triplanar.y > 0.0) {
            float2 macroUV = float2(uv.z, -uv.x) * 0.137;
            float3 broad = albedoMap.SampleGrad(macroUV, float2(dx.z, -dx.x) * 0.137,
                                                float2(dy.z, -dy.x) * 0.137).rgb;
            float blend = 0.12 + 0.30 * smoothstep(0.008, 0.052, max(length(dx), length(dy)));
            albedo = lerp(albedo, broad, layer.variation * triplanar.y * blend);
        }
    }
    float3 orm = float3(1.0);
    if (layer.hasPackedPBR > 0.0) {
        orm = float3(0.0);
        if (triplanar.x > 0.0)
            orm += pbrMap.SampleGrad(uv.zy, dx.zy, dy.zy).rgb * triplanar.x;
        if (triplanar.y > 0.0)
            orm += pbrMap.SampleGrad(uv.xz, dx.xz, dy.xz).rgb * triplanar.y;
        if (triplanar.z > 0.0)
            orm += pbrMap.SampleGrad(uv.xy, dx.xy, dy.xy).rgb * triplanar.z;
    }
    if (layer.detailMaps.x > 0.0)
        orm.x = sampleTerrainScalarTriplanar(aoMap, uv, dx, dy, triplanar);
    if (layer.detailMaps.y > 0.0)
        orm.y = sampleTerrainScalarTriplanar(roughnessMap, uv, dx, dy, triplanar);
    if (layer.detailMaps.z > 0.0)
        orm.z = sampleTerrainScalarTriplanar(metallicMap, uv, dx, dy, triplanar);
    surface.albedo += weight * albedo * layer.tint.rgb;
    surface.pbr += weight * layer.pbr * float4(orm.zyx, 1.0);
    surface.emission += weight * layer.emissionNormal.rgb;
    if (layer.emissionNormal.a > 0.0) {
        float2 x = float2(0.0);
        if (triplanar.x > 0.0)
            x = normalMap.SampleGrad(uv.zy, dx.zy, dy.zy).xy * 2.0 - 1.0;
        float2 y = float2(0.0);
        if (triplanar.y > 0.0)
            y = normalMap.SampleGrad(uv.xz, dx.xz, dy.xz).xy * 2.0 - 1.0;
        float2 z = float2(0.0);
        if (triplanar.z > 0.0)
            z = normalMap.SampleGrad(uv.xy, dx.xy, dy.xy).xy * 2.0 - 1.0;
        float3 perturbation = float3(0.0, x.y, x.x) * triplanar.x +
                              float3(y.x, 0.0, y.y) * triplanar.y +
                              float3(z.x, z.y, 0.0) * triplanar.z;
        surface.perturbation += weight * layer.emissionNormal.a * perturbation;
    }
}
