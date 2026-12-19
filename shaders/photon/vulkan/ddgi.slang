#include "utils/atmosphericSky.slang"

struct ProbeSpace {
    float3 origin;
    float _pad0;
    float3 spacing;
    float _pad1;
    float3 probeCount;
    float _pad2;
    float4 debugColor;
    float4 atlasParams;
};

struct RaytracingSettings {
    uint raysPerProbe;
    float maxRayDistance;
    float normalBias;
    float hysteresis;
    uint frameIndex;
    uint probeUpdateOffset;
    uint probeUpdateStride;
    uint probeUpdateCount;
    float3 skyColor;
    uint useSkybox;
    float3 probeScroll;
    column_major float4x4 sunClip;
    float2 sunParams;
};

struct Material {
    int materialID;
    int albedoTextureIndex;
    int normalTextureIndex;
    int metallicTextureIndex;
    int roughnessTextureIndex;
    int aoTextureIndex;
    float metallic;
    float roughness;
    float ao;
    float emissiveIntensity;
    float3 albedo;
    float _pad0;
    float3 emissiveColor;
    float _pad1;
    float4 optical;
    float4 attenuation;
    float4 volume;
    float4 volumeAbsorption;
    float4 volumeScattering;
    float4 volumeEmission;
};

struct Triangle {
    float4 v0;
    float4 v1;
    float4 v2;
    float4 n0;
    float4 n1;
    float4 n2;
    float4 uv0;
    float4 uv1;
    float4 uv2;
    float4 t0;
    float4 t1;
    float4 t2;
    float4 b0;
    float4 b1;
    float4 b2;
    int materialID;
    int padding[3];
};

struct SceneCounts {
    uint triCount;
    uint materialCount;
    uint directionalLightCount;
    uint pointLightCount;
    uint spotLightCount;
    uint areaLightCount;
    uint textureCount;
    uint _pad0;
};

struct DirectionalLight {
    float3 direction;
    float _pad1;
    float3 diffuse;
    float _pad2;
    float3 specular;
    float intensity;
};

struct PointLight {
    float3 position;
    float _pad1;
    float3 diffuse;
    float _pad2;
    float3 specular;
    float intensity;
    float constant0;
    float linear;
    float quadratic;
    float radius;
    float _pad3;
};

struct SpotLight {
    float3 position;
    float _pad1;
    float3 direction;
    float cutOff;
    float outerCutOff;
    float intensity;
    float range;
    float _pad4;
    float3 diffuse;
    float _pad5;
    float3 specular;
    float _pad6;
};

struct AreaLight {
    float3 position;
    float _pad1;
    float3 right;
    float _pad2;
    float3 up;
    float _pad3;
    float2 size;
    float2 _pad4;
    float3 diffuse;
    float _pad6;
    float3 specular;
    float angle;
    int castsBothSides;
    float intensity;
    float range;
    float _pad9;
};

[[vk::binding(10, 3)]]
RaytracingAccelerationStructure sceneAS;
[[vk::binding(0, 1)]]
RWStructuredBuffer<float4> probeRadianceOut;
[[vk::binding(1, 1)]]
StructuredBuffer<Triangle> tris;
[[vk::binding(2, 1)]]
StructuredBuffer<Material> materials;
[[vk::binding(6, 1)]]
StructuredBuffer<DirectionalLight> directionalLights;
[[vk::binding(7, 1)]]
StructuredBuffer<PointLight> pointLights;
[[vk::binding(8, 1)]]
StructuredBuffer<SpotLight> spotLights;
[[vk::binding(9, 1)]]
StructuredBuffer<AreaLight> areaLights;
[[vk::binding(3, 0)]]
ConstantBuffer<SceneCounts> sc;
[[vk::binding(4, 0)]]
ConstantBuffer<ProbeSpace> ps;
[[vk::binding(5, 0)]]
ConstantBuffer<RaytracingSettings> rt;
[[vk::binding(6, 0)]]
ConstantBuffer<AtmosphericSkyParameters> atmosphericSky;
[[vk::binding(10, 2)]]
Sampler2D materialTextures[48];
[[vk::binding(58, 2)]]
Texture2D<float4> sunDepth;
[[vk::binding(60, 2)]]
SamplerCube skybox;
[[vk::binding(61, 2)]]
Texture2D<float4> previousIrradiance;
[[vk::binding(62, 2)]]
Texture2D<float4> previousDistance;

#include "utils/ddgi.slang"

#include "ddgi_sampling.slang"

float3 probePosition(uint index) {
    uint3 counts = max(uint3(ps.probeCount), uint3(1));
    uint x = index % counts.x;
    uint y = (index / counts.x) % counts.y;
    uint z = index / (counts.x * counts.y);
    return ps.origin + float3(x, y, z) * ps.spacing;
}

float3 skyRadiance(float3 origin, float3 direction) {
    if (atmosphericSky.enabled != 0) {
        return evaluateAtmosphericSkyLighting(origin, direction, atmosphericSky);
    }
    if (rt.useSkybox != 0) {
        return max(skybox.SampleLevel(direction, 0.0).xyz, 0.0);
    }
    return lerp(rt.skyColor * 0.08, rt.skyColor,
                saturate(direction.y * 0.5 + 0.5));
}

float4 sampleMaterialTexture(int index, float2 uv) {
    if (index < 0 || uint(index) >= sc.textureCount) {
        return 1.0;
    }
    return materialTextures[NonUniformResourceIndex(index)].SampleLevel(
        frac(uv), 0.0);
}

float lightVisibility(float3 position, float3 normal, float3 direction, float distance) {
    float bias = max(rt.normalBias, 0.0001);
    if (distance <= 2.0 * bias) return 1.0;
    RayDesc ray;
    ray.Origin = position + normal * bias;
    ray.Direction = direction;
    ray.TMin = 0.0001;
    ray.TMax = distance - bias;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(sceneAS, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, 0xFF, ray);
    while (query.Proceed()) {}
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0 : 1.0;
}

float3 evaluateLights(float3 position, float3 normal, uint seed) {
    float3 radiance = 0.0;
    for (uint index = 0; index < sc.directionalLightCount; ++index) {
        float3 direction = normalize(-directionalLights[index].direction);
        float canopy = 1.0;
        if (index == 0 && rt.sunParams.x > 0.0) {
            float4 clip = mul(rt.sunClip, float4(position + normal * rt.normalBias, 1.0));
            float3 p = clip.xyz / clip.w;
            float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
            if (all(uv >= 0.0) && all(uv < 1.0) && p.z > 0.0 && p.z < 1.0) {
                uint w, h;
                sunDepth.GetDimensions(w, h);
                float stored = sunDepth.Load(int3(uv * float2(w, h) * rt.sunParams.x, 0)).r;
                float edge = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
                canopy = lerp(1.0, float(p.z <= stored + rt.sunParams.y), smoothstep(0.0, 0.08, edge));
            }
        }
        radiance += canopy * directionalLights[index].diffuse *
                    max(directionalLights[index].intensity, 0.0) *
                    max(dot(normal, direction), 0.0) *
                    lightVisibility(position, normal, direction, rt.maxRayDistance);
    }
    for (uint index = 0; index < sc.pointLightCount; ++index) {
        PointLight light = pointLights[index];
        float3 delta = light.position - position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        float3 direction = delta / distance;
        float fade = 1.0 - smoothstep(light.radius * 0.75, max(light.radius, 0.001), distance);
        float attenuation = 1.0 / max(light.constant0 + light.linear * distance +
                                      light.quadratic * distanceSquared, 1e-4);
        radiance += light.diffuse * max(light.intensity, 0.0) * fade * attenuation *
                    max(dot(normal, direction), 0.0) *
                    lightVisibility(position, normal, direction, distance);
    }
    for (uint index = 0; index < sc.spotLightCount; ++index) {
        SpotLight light = spotLights[index];
        float3 delta = light.position - position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        float3 direction = delta / distance;
        float cone = saturate((dot(-direction, normalize(light.direction)) - light.outerCutOff) /
                              max(light.cutOff - light.outerCutOff, 1e-4));
        float range = max(light.range, 0.001);
        float fade = 1.0 - smoothstep(range * 0.75, range, distance);
        radiance += light.diffuse * max(light.intensity, 0.0) * cone * fade /
                    distanceSquared * max(dot(normal, direction), 0.0) *
                    lightVisibility(position, normal, direction, distance);
    }
    for (uint index = 0; index < sc.areaLightCount; ++index) {
        AreaLight light = areaLights[index];
        uint state = hashValue(seed ^ (index * 747796405u));
        float2 sample = float2(float(state & 65535u), float(hashValue(state) & 65535u)) / 65536.0 - 0.5;
        float3 right = normalize(light.right);
        float3 up = normalize(light.up);
        float3 delta = light.position + right * sample.x * light.size.x +
                       up * sample.y * light.size.y - position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        float3 direction = delta / distance;
        float cosine = dot(normalize(cross(right, up)), -direction);
        cosine = light.castsBothSides != 0 ? abs(cosine) : max(cosine, 0.0);
        if (cosine < cos(light.angle * 0.01745329252)) continue;
        float area = max(light.size.x * light.size.y, 0.0);
        radiance += light.diffuse * max(light.intensity, 0.0) * cosine * area /
                    distanceSquared * max(dot(normal, direction), 0.0) *
                    lightVisibility(position, normal, direction, distance);
    }
    return radiance;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 dispatchThreadID: SV_DispatchThreadID) {
    uint rayIndex = dispatchThreadID.x;
    uint raysPerProbe = max(rt.raysPerProbe, 1u);
    uint activeProbe = rayIndex / raysPerProbe;
    if (activeProbe >= rt.probeUpdateCount) {
        return;
    }
    uint stride = max(rt.probeUpdateStride, 1u);
    uint probeIndex = (rt.probeUpdateOffset % stride) + activeProbe * stride;
    uint totalProbes = uint(max(ps.atlasParams.w, 0.0));
    if (probeIndex >= totalProbes) {
        return;
    }
    uint localRay = rayIndex % raysPerProbe;
    float3 origin = probePosition(probeIndex);
    float3 direction =
        sphericalFibonacci(localRay, raysPerProbe, rt.frameIndex);
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = max(rt.normalBias, 0.0001);
    ray.TMax = max(rt.maxRayDistance, ray.TMin);
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(sceneAS, RAY_FLAG_FORCE_OPAQUE, 0xFF, ray);
    while (query.Proceed()) {
    }
    float3 radiance = float3(0.0f);
    bool shaded = false;
    float distance = rt.maxRayDistance;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
        uint primitive = query.CommittedPrimitiveIndex();
        if (primitive < sc.triCount) {
            float2 bary = query.CommittedTriangleBarycentrics();
            float3 weights = float3(1.0 - bary.x - bary.y, bary.x, bary.y);
            Triangle triangle = tris[primitive];
            float3 normal = normalize(triangle.n0.xyz * weights.x +
                                      triangle.n1.xyz * weights.y +
                                      triangle.n2.xyz * weights.z);
            float3 position = origin + direction * query.CommittedRayT();
            float3 geometric = cross(triangle.v1.xyz - triangle.v0.xyz,
                                     triangle.v2.xyz - triangle.v0.xyz);
            geometric = dot(geometric, normal) < 0.0 ? -geometric : geometric;
            if (dot(geometric, direction) >= 0.0) {
                probeRadianceOut[probeIndex * raysPerProbe + localRay] =
                    float4(0.0, 0.0, 0.0, -query.CommittedRayT());
                return;
            }
            uint materialIndex = uint(max(triangle.materialID, 0));
            if (materialIndex < sc.materialCount) {
                Material material = materials[materialIndex];
                float2 uv = triangle.uv0.xy * weights.x +
                            triangle.uv1.xy * weights.y +
                            triangle.uv2.xy * weights.z;
                float3 albedo = material.albedo;
                if (material.albedoTextureIndex >= 0) {
                    albedo *=
                        sampleMaterialTexture(material.albedoTextureIndex, uv)
                            .xyz;
                }
                normal = dot(normal, direction) > 0.0 ? -normal : normal;
                ProbeSpace historySpace = ps;
                historySpace.origin -= rt.probeScroll * ps.spacing;
                float3 previous = rt.frameIndex >= max(rt.probeUpdateStride, 1u)
                    ? sampleDDGIIrradiance(previousIrradiance, previousDistance, historySpace,
                                          position, normal)
                    : float3(0.0);
                float metallic = saturate(material.metallic);
                if (material.metallicTextureIndex >= 0)
                    metallic *= sampleMaterialTexture(material.metallicTextureIndex, uv).x;
                float3 diffuse = clamp(albedo, 0.0, 0.99) * (1.0 - metallic) *
                                 (1.0 - saturate(material.optical.y)) / 3.14159265359;
                shaded = true;
                radiance = material.emissiveColor * material.emissiveIntensity +
                           diffuse * (evaluateLights(position, normal,
                               hashValue(rayIndex)) + previous);
            }
            distance = query.CommittedRayT();
        }
    }
    if (!shaded) {
        radiance = skyRadiance(origin, direction);
    }
    probeRadianceOut[probeIndex * raysPerProbe + localRay] =
        float4(max(radiance, 0.0), distance);
}

[[vk::binding(63, 2)]] Texture2D<float4> shadowPositions;
[[vk::binding(64, 2)]] Texture2D<float4> shadowNormals;
[[vk::binding(65, 2)]] RWTexture2D<float4> shadowOutput;

[shader("compute")]
[numthreads(8, 8, 1)]
void shadowMain(uint3 gid : SV_DispatchThreadID) {
    uint width, height;
    shadowPositions.GetDimensions(width, height);
    if (gid.x >= width || gid.y >= height) return;
    float3 position = shadowPositions.Load(int3(gid.xy, 0)).xyz;
    float3 normal = shadowNormals.Load(int3(gid.xy, 0)).xyz;
    float visibility[12];
    for (uint i = 0; i < 12; ++i) visibility[i] = 1.0;
    if (dot(normal, normal) > 0.25) {
        normal = normalize(normal);
        for (uint i = 0; i < min(sc.directionalLightCount, 2u); ++i)
            visibility[i] = lightVisibility(position, normal, normalize(-directionalLights[i].direction), rt.maxRayDistance);
        for (uint i = 0; i < min(sc.pointLightCount, 4u); ++i) {
            float3 delta = pointLights[i].position - position;
            visibility[2+i] = lightVisibility(position, normal, normalize(delta), length(delta));
        }
        for (uint i = 0; i < min(sc.spotLightCount, 2u); ++i) {
            float3 delta = spotLights[i].position - position;
            visibility[6+i] = lightVisibility(position, normal, normalize(delta), length(delta));
        }
        for (uint i = 0; i < min(sc.areaLightCount, 2u); ++i) {
            AreaLight light = areaLights[i];
            float sum = 0.0;
            float weight = 0.0;
            for (uint y = 0; y < 8; ++y) {
                for (uint x = 0; x < 8; ++x) {
                    float2 uv = (float2(x,y) + 0.5) / 8.0 - 0.5;
                    float3 delta = light.position + normalize(light.right) * uv.x * light.size.x +
                                   normalize(light.up) * uv.y * light.size.y - position;
                    float distanceSquared = max(dot(delta,delta), 1e-6);
                    float3 direction = delta * rsqrt(distanceSquared);
                    float cosine = dot(normalize(cross(light.right,light.up)), -direction);
                    cosine = light.castsBothSides != 0 ? abs(cosine) : max(cosine,0.0);
                    float w = cosine >= cos(light.angle * 0.01745329252)
                        ? max(dot(normal,direction),0.0) * cosine / distanceSquared : 0.0;
                    sum += w * lightVisibility(position, normal, direction, sqrt(distanceSquared));
                    weight += w;
                }
            }
            visibility[8+i] = weight > 1e-8 ? sum / weight : 1.0;
        }
    }
    for (uint tile = 0; tile < 3; ++tile)
        shadowOutput[uint2(gid.x, gid.y + tile * height)] = float4(
            visibility[tile*4],visibility[tile*4+1],visibility[tile*4+2],visibility[tile*4+3]);
}
