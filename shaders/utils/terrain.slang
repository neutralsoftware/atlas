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
    float2 waterParams;
};

float terrainHash(int2 p)
{
    uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) / 4294967295.0;
}

float terrainNoise(float2 p)
{
    int2 cell = int2(floor(p));
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = terrainHash(cell);
    float b = terrainHash(cell + int2(1, 0));
    float c = terrainHash(cell + int2(0, 1));
    float d = terrainHash(cell + int2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y) * 2.0 - 1.0;
}

float terrainFbm(float2 p)
{
    float value = 0.0;
    float amplitude = 0.5;
    float norm = 0.0;
    float2 q = p;
    for (int i = 0; i < 3; ++i) {
        value += amplitude * terrainNoise(q);
        norm += amplitude;
        q = float2(1.81 * q.x - 1.13 * q.y, 1.13 * q.x + 1.81 * q.y) + 19.7;
        amplitude *= 0.5;
    }
    return value / norm;
}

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
            float blend = 0.14 + 0.36 * smoothstep(0.008, 0.052, max(length(dx), length(dy)));
            albedo = lerp(albedo, broad, layer.variation * triplanar.y * blend);
        }
    }
    float macroMod = 0.0;
    if (layer.variation > 0.0) {
        float fineMottle = terrainNoise(position.xz * 0.42);
        float mediumPatch = terrainNoise(position.xz * 0.085 + 7.3) * 0.65 + terrainNoise(position.xz * 0.19 - 4.2) * 0.35;
        float broadShift = terrainNoise(position.xz * 0.011 - 13.1);
        macroMod = (0.26 * fineMottle + 0.38 * mediumPatch + 0.36 * broadShift) * layer.variation;
        float3 lush = lerp(float3(0.84, 0.90, 0.78), float3(1.12, 1.07, 0.87), saturate(macroMod * 0.58 + 0.5));
        albedo *= lerp(float3(1.0), lush, layer.variation * 0.68);
        if (triplanar.y > 0.5 && layer.tint.g >= layer.tint.r && layer.tint.g > layer.tint.b * 1.05) {
            float grazing = pow(1.0 - saturate(abs(dot(normal, viewDirection))), 2.5);
            albedo *= 1.0 + grazing * 0.20 * layer.variation;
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
    if (layer.variation > 0.0)
        orm.y = clamp(orm.y + macroMod * 0.14, 0.18, 0.98);
    surface.albedo += weight * albedo * layer.tint.rgb;
    surface.pbr += weight * layer.pbr * float4(orm.zyx, 1.0);
    surface.emission += weight * layer.emissionNormal.rgb;
    if (layer.emissionNormal.a > 0.0) {
        float2 x = float2(0.0);
        if (triplanar.x > 0.0)
            x = normalMap.SampleGrad(uv.zy, dx.zy, dy.zy).xy * 2.0 - 1.0;
        float2 y = float2(0.0);
        if (triplanar.y > 0.0) {
            y = normalMap.SampleGrad(uv.xz, dx.xz, dy.xz).xy * 2.0 - 1.0;
            if (layer.variation > 0.0) {
                float2 macroNUV = float2(uv.z * 0.8 - uv.x * 0.6, uv.x * 0.8 + uv.z * 0.6) * 0.21;
                float2 macroNDx = float2(dx.z * 0.8 - dx.x * 0.6, dx.x * 0.8 + dx.z * 0.6) * 0.21;
                float2 macroNDy = float2(dy.z * 0.8 - dy.x * 0.6, dy.x * 0.8 + dy.z * 0.6) * 0.21;
                float2 macroN = normalMap.SampleGrad(macroNUV, macroNDx, macroNDy).xy * 2.0 - 1.0;
                float2 rotatedMacro = float2(macroN.y * 0.8 + macroN.x * 0.6, -macroN.x * 0.8 + macroN.y * 0.6);
                float macroWeight = 0.28 + 0.42 * smoothstep(0.012, 0.08, max(length(dx), length(dy)));
                y = lerp(y, y * 0.55 + rotatedMacro * 0.85, layer.variation * macroWeight);
                float r0 = terrainNoise(position.xz * 0.24 + 3.1);
                float2 reliefGrad = float2(r0 - terrainNoise(position.xz * 0.24 + float2(3.35, 3.1)),
                                           r0 - terrainNoise(position.xz * 0.24 + float2(3.1, 3.35)));
                float f0 = terrainNoise(position.xz * 0.72 - 1.7);
                float2 fineGrad = float2(f0 - terrainNoise(position.xz * 0.72 + float2(-1.45, -1.7)),
                                         f0 - terrainNoise(position.xz * 0.72 + float2(-1.7, -1.45)));
                y += reliefGrad * (0.50 * layer.variation) + fineGrad * (0.34 * layer.variation);
            }
        }
        float2 z = float2(0.0);
        if (triplanar.z > 0.0)
            z = normalMap.SampleGrad(uv.xy, dx.xy, dy.xy).xy * 2.0 - 1.0;
        float3 perturbation = float3(0.0, x.y, x.x) * triplanar.x +
                              float3(y.x, 0.0, y.y) * triplanar.y +
                              float3(z.x, z.y, 0.0) * triplanar.z;
        surface.perturbation += weight * layer.emissionNormal.a * perturbation;
    }
}
