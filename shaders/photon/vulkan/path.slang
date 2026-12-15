#include "utils/atmosphericSky.slang"
#include "photon/global_volume.slang"
#include "utils/foliage.slang"

static const uint PHOTON_FEATURE_DIRECT_LIGHTING = 1u << 0;
static const uint PHOTON_FEATURE_SHADOWS = 1u << 1;
static const uint PHOTON_FEATURE_ENVIRONMENT_LIGHTING = 1u << 2;
static const uint PHOTON_FEATURE_EMISSIVE_LIGHTING = 1u << 3;
static const uint PHOTON_FEATURE_INDIRECT_LIGHTING = 1u << 4;
static const uint PHOTON_FEATURE_TRANSMISSION = 1u << 5;
static const uint PHOTON_FEATURE_DISPERSION = 1u << 6;
static const uint PHOTON_FEATURE_IRIDESCENCE = 1u << 7;
static const uint PHOTON_FEATURE_CAUSTICS = 1u << 8;
static const uint PHOTON_FEATURE_VOLUMES = 1u << 9;
static const uint PHOTON_FEATURE_SUBSURFACE = 1u << 10;
static const uint PHOTON_FEATURE_NORMAL_MAPS = 1u << 11;
static const uint PHOTON_FEATURE_MATERIAL_TEXTURES = 1u << 12;
static const uint PHOTON_FEATURE_ALPHA_TRANSPARENCY = 1u << 13;
static const uint CAUSTIC_BUCKET_COUNT = 1u << 17;
static const uint CAUSTIC_BUCKET_SAMPLES = 32u;
static const uint CAUSTIC_BUCKET_WORDS = 34u;
static const uint CAUSTIC_INVALID_BUCKET = 0xffffffffu;

struct CameraUniforms {
    column_major float4x4 invViewProj;
    column_major float4x4 prevViewProj;
    float3 camPos;
    float _pad0;
    column_major float4x4 view;
    float4 upscale;
};

struct Material {
    float4 albedo;
    float metallic;
    float roughness;
    float ao;
    float emissiveIntensity;
    float3 emissiveColor;
    float _pad0;
    int albedoTextureIndex;
    int normalTextureIndex;
    int metallicTextureIndex;
    int roughnessTextureIndex;
    int aoTextureIndex;
    int opacityTextureIndex;
    float abbeNumber;
    int useNormalMap;
    float transmittance;
    float ior;
    float reflectivity;
    float isDecal;
    float2 textureScale;
    float2 textureOffset;
    float3 attenuationColor;
    float attenuationDistance;
    int isVolume;
    float volumeDensity;
    float3 volumeAbsorptionColor;
    float volumeAbsorptionStrength;
    float3 volumeScatteringColor;
    float volumeScatteringStrength;
    float volumeAnisotropy;
    float3 volumeEmissionColor;
    float volumeEmissionStrength;
    float _pad3;
    float iridescenceFactor;
    float iridescenceIor;
    float iridescenceThickness;
    float iridescenceAbbeNumber;
    float subsurfaceWeight;
    float subsurfaceScale;
    float subsurfaceAnisotropy;
    float _pad4;
    float3 subsurfaceColor;
    float _pad5;
    float3 subsurfaceRadius;
    float leafTransmission;
};

struct VertexData {
    float3 position;
    float3 normal;
    float2 uv;
    float3 tangent;
    float3 bitangent;
    float4 normalAndPbrUvOffset;
    float2 aoUvOffset;
};

struct InstanceData {
    float4x4 model;
    float4 normalCol0;
    float4 normalCol1;
    float4 normalCol2;
};

struct DirectionalLightData {
    float3 direction;
    float intensity;
    float3 color;
    float _pad0;
};

struct PointLight {
    float3 position;
    float intensity;
    float3 color;
    float range;
};

struct SpotLight {
    float3 position;
    float intensity;
    float3 direction;
    float innerCos;
    float3 color;
    float outerCos;
    float range;
    float3 _pad0;
};

struct AreaLight {
    float3 position;
    float intensity;
    float3 right;
    float halfWidth;
    float3 up;
    float halfHeight;
    float3 color;
    float twoSided;
    float emissionCos;
    float3 _pad;
};

struct EmissiveTriangle {
    float4 p0;
    float4 p1;
    float4 p2;
    float4 normal;
    float3 emission;
    float area;
    float cdf;
    float selectionPdf;
    float2 _pad;
};

struct SceneData {
    uint numDirectionalLights;
    uint numPointLights;
    uint numSpotLights;
    uint numAreaLights;
    uint frameIndex;
    uint raysPerPixel;
    uint maxBounces;
    float indirectStrength;
    float ambientIntensity;
    uint materialTextureCount;
    uint atmosphereEnabled;
    float atmosphereSunSize;
    float3 atmosphereSunDirection;
    float atmosphereSunIntensity;
    float3 atmosphereSunColor;
    uint pixelStride;
    float3 ambientColor;
    uint environmentEnabled;
    float fireflyClamp;
    uint numEmissiveTriangles;
    float bloomThreshold;
    uint causticsEnabled;
    uint atmosphereSkyEnabled;
    uint featureFlags;
    float4 cloudSettings;
    float4 cloudLighting;
    uint cloudsEnabled;
    uint cinematicMode;
    uint accumulatedSamples;
    uint beamSegmentLimit;
};

struct CausticPhoton {
    float4 positionWavelength;
    float4 normalPower;
    float4 incomingObject;
};

struct CausticSettings {
    float4 bounds;
    float radius;
    uint seed;
    float launchDistance;
};

struct DirectLightSample {
    uint type;
    uint index;
    float2 uv;
};

struct DirectReservoir {
    DirectLightSample sample;
    float target;
    float weightSum;
    float sampleCount;
    float age;
};

struct SurfaceHit {
    bool valid;
    bool frontFace;
    float distance;
    float3 position;
    float3 normal;
    float3 geometricNormal;
    float2 uv;
    uint primitive;
    uint objectId;
    Material material;
};

[[vk::binding(0, 3)]]
RaytracingAccelerationStructure sceneAS;
[[vk::binding(1, 0)]]
ConstantBuffer<CameraUniforms> cam;
[[vk::binding(7, 0)]]
ConstantBuffer<DirectionalLightData> dirLight;
[[vk::binding(8, 0)]]
ConstantBuffer<SceneData> sceneData;
[[vk::binding(18, 0)]]
ConstantBuffer<AtmosphericSkyParameters> atmosphericSky;
[[vk::binding(19, 0)]]
ConstantBuffer<GlobalCloudParameters> globalClouds;
[[vk::binding(20, 0)]]
ConstantBuffer<PhotonVolumeParameters> photonVolume;
[[vk::binding(17, 0)]]
ConstantBuffer<CausticSettings> caustics;
[[vk::binding(2, 1)]]
StructuredBuffer<Material> materials;
[[vk::binding(3, 1)]]
StructuredBuffer<uint> primitiveObjects;
[[vk::binding(4, 1)]]
StructuredBuffer<VertexData> vertices;
[[vk::binding(5, 1)]]
StructuredBuffer<uint> indices;
[[vk::binding(6, 1)]]
StructuredBuffer<InstanceData> instanceData;
[[vk::binding(9, 1)]]
StructuredBuffer<PointLight> pointLights;
[[vk::binding(10, 1)]]
StructuredBuffer<SpotLight> spotLights;
[[vk::binding(11, 1)]]
StructuredBuffer<AreaLight> areaLights;
[[vk::binding(13, 1)]]
StructuredBuffer<uint> blasPrimitiveOffsets;
[[vk::binding(14, 1)]]
StructuredBuffer<EmissiveTriangle> emissiveTriangles;
[[vk::binding(15, 1)]]
RWStructuredBuffer<CausticPhoton> photons;
[[vk::binding(16, 1)]]
RWStructuredBuffer<uint> photonSlots;
[[vk::binding(12, 1)]]
Sampler2D materialTextures[256];
[[vk::binding(0, 2)]]
RWTexture2D<float4> outTex;
[[vk::binding(1, 2)]]
Texture2D<float4> historyTex;
[[vk::binding(2, 2)]]
RWTexture2D<float4> brightTex;
[[vk::binding(3, 2)]]
RWTexture2D<float4> albedoRoughnessTex;
[[vk::binding(4, 2)]]
RWTexture2D<float4> normalDepthTex;
[[vk::binding(5, 2)]]
RWTexture2D<float4> motionObjectTex;
[[vk::binding(6, 2)]]
Texture2D<float4> historyMomentsTex;
[[vk::binding(7, 2)]]
Texture2D<float4> historyGuideTex;
[[vk::binding(8, 2)]]
RWTexture2D<float4> historyOutTex;
[[vk::binding(9, 2)]]
RWTexture2D<float4> historyGuideOutTex;
[[vk::binding(10, 2)]]
RWTexture2D<float4> historyMomentsOutTex;
[[vk::binding(57, 2)]]
RWTexture2D<float4> specularGuide;
[[vk::binding(58, 2)]]
RWTexture2D<float4> normalGuide;
[[vk::binding(59, 2)]]
RWTexture2D<float> upscaleDepth;
[[vk::binding(61, 2)]]
Texture2D<float4> directReservoirSampleTex;
[[vk::binding(62, 2)]]
Texture2D<float4> directReservoirStatsTex;
[[vk::binding(63, 2)]]
RWTexture2D<float4> directReservoirSampleOutTex;
[[vk::binding(64, 2)]]
RWTexture2D<float4> directReservoirStatsOutTex;
[[vk::binding(60, 2)]]
SamplerCube skybox;

uint hashValue(uint value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    return value ^ (value >> 16);
}

float2 cameraSample(uint index, uint pixelHash) {
    uint2 offset = uint2(pixelHash, hashValue(pixelHash ^ 0x9e3779b9u));
    uint2 sequence = offset + index * uint2(0xc13fa9a9u, 0x91e10da5u);
    return float2(sequence >> 8u) * (1.0 / 16777216.0);
}

float randomValue(inout uint state) {
    state = hashValue(state);
    return float(state) * (1.0 / 4294967296.0);
}

float3 safeNormal(float3 value, float3 fallback) {
    float magnitude = dot(value, value);
    return magnitude > 1e-10 ? value * rsqrt(magnitude) : fallback;
}

float pow5(float value) {
    float squared = value * value;
    return squared * squared * value;
}

float luminance(float3 value) {
    return dot(value, float3(0.2126, 0.7152, 0.0722));
}

float2 encodeNormal(float3 normal) {
    normal /= max(abs(normal.x) + abs(normal.y) + abs(normal.z), 1e-6);
    float2 encoded = normal.xy;
    if (normal.z < 0.0) {
        encoded = (1.0 - abs(encoded.yx)) *
                  select(bool2(encoded.x >= 0.0, encoded.y >= 0.0), float2(1.0),
                         float2(-1.0));
    }
    return encoded * 0.5 + 0.5;
}

float distributionGGX(float normalHalf, float roughness) {
    float alpha = max(roughness * roughness, 1e-4);
    float alphaSquared = alpha * alpha;
    float denominator = normalHalf * normalHalf * (alphaSquared - 1.0) + 1.0;
    return alphaSquared / max(3.14159265359 * denominator * denominator, 1e-7);
}

float geometrySmith(float normalView, float normalLight, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float view = normalView / max(normalView * (1.0 - k) + k, 1e-6);
    float light = normalLight / max(normalLight * (1.0 - k) + k, 1e-6);
    return view * light;
}

float3 fresnelSchlick(float cosine, float3 baseReflectance) {
    return baseReflectance +
           (1.0 - baseReflectance) * pow5(1.0 - saturate(cosine));
}

float3 thinFilmReflectance(float cosine, float3 baseReflectance, float factor,
                           float filmIor, float thickness) {
    float filmCosine = sqrt(
        max(1.0 - (1.0 - cosine * cosine) / max(filmIor * filmIor, 1e-4), 0.0));
    float phase = 4.0 * 3.14159265359 * filmIor * thickness * filmCosine;
    float3 wavelengths = float3(650.0, 510.0, 440.0);
    float3 interference = 0.5 + 0.5 * cos(phase / wavelengths * 6.28318530718);
    float3 filmReflectance =
        saturate(baseReflectance * 0.35 + interference * 0.65);
    return lerp(baseReflectance, filmReflectance, saturate(factor));
}

float3 volumeExtinction(Material material) {
    float3 absorption = -log(clamp(material.volumeAbsorptionColor, 1e-4, 1.0)) *
                        max(material.volumeAbsorptionStrength, 0.0);
    float3 scattering = max(material.volumeScatteringColor, 0.0) *
                        max(material.volumeScatteringStrength, 0.0);
    return (absorption + scattering) * max(material.volumeDensity, 0.0);
}

float3 volumeTransmittance(Material material, float distance) {
    return exp(-volumeExtinction(material) * max(distance, 0.0));
}

float spotlightCone(float cosine, float innerCos, float outerCos) {
    float inner = max(innerCos, outerCos);
    float outer = min(innerCos, outerCos);
    return inner - outer > 1e-6 ? smoothstep(outer, inner, cosine)
                                : step(outer, cosine);
}

float dispersionIor(float baseIor, float abbeNumber, uint channel) {
    if ((sceneData.featureFlags & PHOTON_FEATURE_DISPERSION) == 0 ||
        abbeNumber <= 1.0) {
        return max(baseIor, 1.0001);
    }
    float offset = channel == 0 ? -0.5 : channel == 2 ? 0.5 : 0.0;
    return max(baseIor + offset * max(baseIor - 1.0, 0.0) / abbeNumber, 1.0001);
}

bool isTranslucentLeaf(SurfaceHit hit) {
    return hit.material.leafTransmission > .5 &&
           (sceneData.featureFlags & PHOTON_FEATURE_SUBSURFACE) != 0;
}

float3 evaluateBRDF(SurfaceHit hit, float3 view, float3 light, float3 radiance,
                    float intensity) {
    float3 normal = hit.normal;
    float3 albedo = saturate(hit.material.albedo.xyz);
    bool leaf = isTranslucentLeaf(hit);
    float3 through = leaf ? leafBacklight(albedo, normal, view, light) * radiance * intensity
                          : float3(0.0);
    if (dot(hit.geometricNormal, light) <= 0.0) {
        return through;
    }
    float roughness = clamp(hit.material.roughness, 0.045, 1.0);
    float metallic = saturate(hit.material.metallic);
    float transmission = saturate(hit.material.transmittance);
    float ior = max(hit.material.ior, 1.0001);
    float dielectricF0 = pow((ior - 1.0) / (ior + 1.0), 2.0);
    float3 f0 = lerp(float3(max(hit.material.reflectivity, dielectricF0)),
                     albedo, metallic);
    float3 halfVector = safeNormal(view + light, normal);
    float normalLight = max(dot(normal, light), 0.0);
    float normalView = max(dot(normal, view), 1e-4);
    float normalHalf = max(dot(normal, halfVector), 0.0);
    float viewHalf = max(dot(view, halfVector), 0.0);
    float3 fresnel = fresnelSchlick(viewHalf, f0);
    if ((sceneData.featureFlags & PHOTON_FEATURE_IRIDESCENCE) != 0 &&
        hit.material.iridescenceFactor > 0.0) {
        fresnel = thinFilmReflectance(
            viewHalf, fresnel, hit.material.iridescenceFactor,
            max(hit.material.iridescenceIor, 1.01),
            max(hit.material.iridescenceThickness, 0.0));
    }
    float distribution = distributionGGX(normalHalf, roughness);
    float geometry = geometrySmith(normalView, normalLight, roughness);
    float3 specular = distribution * geometry * fresnel /
                      max(4.0 * normalView * normalLight, 1e-5);
    float3 diffuse = (1.0 - fresnel) * (1.0 - metallic) * (1.0 - transmission) *
                     albedo / 3.14159265359;
    if ((sceneData.featureFlags & PHOTON_FEATURE_SUBSURFACE) != 0 &&
        hit.material.subsurfaceWeight > 0.0) {
        float wrap = saturate((dot(-view, light) + 0.35) / 1.35);
        float radius = max(
            dot(hit.material.subsurfaceRadius, float3(0.2126, 0.7152, 0.0722)) *
                max(hit.material.subsurfaceScale, 0.0),
            1e-4);
        float falloff = exp(-1.0 / radius);
        float3 subsurface = saturate(hit.material.subsurfaceColor) * albedo *
                            wrap * falloff / 3.14159265359;
        diffuse =
            lerp(diffuse, subsurface, saturate(hit.material.subsurfaceWeight));
    }
    float3 result = (diffuse + specular) * radiance * intensity * normalLight;
    if (transmission > 0.0) {
        float backLight = max(dot(normal, -light), 0.0);
        float forward =
            pow(max(dot(-view, light), 0.0), lerp(96.0, 2.0, sqrt(roughness)));
        result += (1.0 - fresnel) * albedo * radiance * intensity *
                  transmission * backLight * forward;
    }
    return leaf ? .82 * result + through : result;
}

float4 sampleMaterialTexture(int index, float2 uv) {
    if (index < 0 || uint(index) >= sceneData.materialTextureCount) {
        return 1.0;
    }

    return materialTextures[NonUniformResourceIndex(index)].SampleLevel(
        frac(uv), 0.0);
}

float3 cosineDirection(float3 normal, inout uint state) {
    float2 sample = float2(randomValue(state), randomValue(state));
    float radius = sqrt(sample.x);
    float angle = 6.28318530718 * sample.y;
    float3 tangent =
        safeNormal(abs(normal.x) > 0.1 ? cross(float3(0.0, 1.0, 0.0), normal)
                                       : cross(float3(1.0, 0.0, 0.0), normal),
                   float3(1.0, 0.0, 0.0));
    float3 bitangent = cross(normal, tangent);
    return safeNormal(tangent * (radius * cos(angle)) +
                          bitangent * (radius * sin(angle)) +
                          normal * sqrt(max(0.0, 1.0 - sample.x)),
                      normal);
}

uint causticCellKey(int3 cell) {
    uint3 value = asuint(cell);
    uint key = hashValue(value.x * 73856093u ^ value.y * 19349663u ^
                         value.z * 83492791u);
    return key == 0u ? 1u : key;
}

uint findCausticCell(int3 cell) {
    uint key = causticCellKey(cell);
    uint initial = hashValue(key ^ 0x9e3779b9u) & (CAUSTIC_BUCKET_COUNT - 1u);
    for (uint probe = 0u; probe < 128u; ++probe) {
        uint bucket = (initial + probe) & (CAUSTIC_BUCKET_COUNT - 1u);
        uint stored = photonSlots[bucket * CAUSTIC_BUCKET_WORDS];
        if (stored == 0u) {
            return CAUSTIC_INVALID_BUCKET;
        }
        if (stored == key) {
            return bucket;
        }
    }
    return CAUSTIC_INVALID_BUCKET;
}

bool insertCausticPhoton(int3 cell, uint photonId, inout uint state) {
    uint key = causticCellKey(cell);
    uint initial = hashValue(key ^ 0x9e3779b9u) & (CAUSTIC_BUCKET_COUNT - 1u);
    for (uint probe = 0u; probe < 128u; ++probe) {
        uint bucket = (initial + probe) & (CAUSTIC_BUCKET_COUNT - 1u);
        uint base = bucket * CAUSTIC_BUCKET_WORDS;
        uint stored = photonSlots[base];
        if (stored != key) {
            uint original;
            InterlockedCompareExchange(photonSlots[base], 0u, key, original);
            if (original != 0u && original != key) {
                continue;
            }
        }
        uint oldCount;
        InterlockedAdd(photonSlots[base + 1u], 1u, oldCount);
        uint slot = oldCount;
        if (slot >= CAUSTIC_BUCKET_SAMPLES) {
            uint candidate = hashValue(state ^ oldCount) % (oldCount + 1u);
            if (candidate >= CAUSTIC_BUCKET_SAMPLES) {
                return true;
            }
            slot = candidate;
        }
        photonSlots[base + 2u + slot] = photonId;
        return true;
    }
    return false;
}

float3 gatherCaustics(SurfaceHit hit) {
    if (sceneData.causticsEnabled == 0 || caustics.radius <= 0.0) {
        return 0.0;
    }
    float3 result = 0.0;
    float radiusSquared = caustics.radius * caustics.radius;
    int3 center = int3(floor(hit.position / caustics.radius));
    for (int z = -1; z <= 1; ++z) {
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                int3 cell = center + int3(x, y, z);
                uint bucket = findCausticCell(cell);
                if (bucket == CAUSTIC_INVALID_BUCKET) {
                    continue;
                }
                uint base = bucket * CAUSTIC_BUCKET_WORDS;
                uint total = photonSlots[base + 1u];
                uint stored = min(total, CAUSTIC_BUCKET_SAMPLES);
                float reservoirWeight =
                    stored > 0u ? float(total) / float(stored) : 0.0;
                for (uint slot = 0u; slot < stored; ++slot) {
                    uint photonId = photonSlots[base + 2u + slot];
                    if (photonId == CAUSTIC_INVALID_BUCKET) {
                        continue;
                    }
                    CausticPhoton photon = photons[photonId];
                    if (uint(photon.incomingObject.w) != hit.objectId) {
                        continue;
                    }
                    float3 delta = photon.positionWavelength.xyz - hit.position;
                    float distanceSquared = dot(delta, delta);
                    float cosine = dot(hit.normal, photon.incomingObject.xyz);
                    if (distanceSquared >= radiusSquared || cosine <= 0.0 ||
                        dot(hit.normal, photon.normalPower.xyz) < 0.9) {
                        continue;
                    }
                    float kernel = 2.0 *
                                   (1.0 - distanceSquared / radiusSquared) /
                                   (3.14159265359 * radiusSquared);
                    uint channel = uint(photon.positionWavelength.w);
                    float3 spectral = channel == 0u   ? float3(3.0, 0.0, 0.0)
                                      : channel == 1u ? float3(0.0, 3.0, 0.0)
                                                      : float3(0.0, 0.0, 3.0);
                    result += spectral * photon.normalPower.w *
                              reservoirWeight * kernel * cosine *
                              hit.material.albedo.xyz / 3.14159265359;
                }
            }
        }
    }
    return result;
}

float traceVisibility(float3 origin, float3 direction, float maximumDistance) {
    float visibility = 1.0;
    if (maximumDistance <= 0.001) {
        return visibility;
    }
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.001;
    ray.TMax = maximumDistance;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_NON_OPAQUE> query;
    query.TraceRayInline(sceneAS,
                         RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
                             RAY_FLAG_FORCE_NON_OPAQUE,
                         0xFF, ray);
    while (query.Proceed()) {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE) {
            uint primitive = blasPrimitiveOffsets[query.CandidateGeometryIndex()] +
                             query.CandidatePrimitiveIndex();
            Material material = materials[primitiveObjects[primitive]];
            if (material.isVolume != 0 || material.isDecal != 0.0)
                continue;
            float alpha = 1.0;
            if ((sceneData.featureFlags & PHOTON_FEATURE_ALPHA_TRANSPARENCY) != 0) {
                alpha = saturate(material.albedo.w);
                if ((sceneData.featureFlags & PHOTON_FEATURE_MATERIAL_TEXTURES) != 0 &&
                    (material.albedoTextureIndex >= 0 || material.opacityTextureIndex >= 0)) {
                    float2 bary = query.CandidateTriangleBarycentrics();
                    uint base = primitive * 3;
                    float2 uv = vertices[indices[base]].uv * (1.0 - bary.x - bary.y) +
                                vertices[indices[base + 1]].uv * bary.x +
                                vertices[indices[base + 2]].uv * bary.y;
                    uv = uv * material.textureScale + material.textureOffset;
                    alpha *= sampleMaterialTexture(material.albedoTextureIndex, uv).w;
                    if (material.opacityTextureIndex >= 0 &&
                        material.opacityTextureIndex != material.albedoTextureIndex)
                        alpha *= sampleMaterialTexture(material.opacityTextureIndex, uv).x;
                }
            }
            float transmit = (sceneData.featureFlags & PHOTON_FEATURE_TRANSMISSION) != 0
                ? saturate(material.transmittance) : 0.0;
            visibility *= 1.0 - alpha * (1.0 - transmit);
            if (visibility < 0.001)
                query.CommitNonOpaqueTriangleHit();
        }
    }
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0 : visibility;
}

bool traceVolumeBoundary(float3 origin, float3 direction, uint objectId,
                         out float distance, out bool frontFace) {
    distance = 0.0;
    frontFace = true;
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.001;
    ray.TMax = 1e30;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> query;
    query.TraceRayInline(sceneAS, RAY_FLAG_FORCE_NON_OPAQUE, 0xFF, ray);
    while (query.Proceed()) {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE) {
            uint primitive = blasPrimitiveOffsets[query.CandidateGeometryIndex()] +
                             query.CandidatePrimitiveIndex();
            if (primitiveObjects[primitive] == objectId) {
                query.CommitNonOpaqueTriangleHit();
            }
        }
    }
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT) {
        return false;
    }
    uint primitive = blasPrimitiveOffsets[query.CommittedGeometryIndex()] +
                     query.CommittedPrimitiveIndex();
    float2 bary = query.CommittedTriangleBarycentrics();
    uint base = primitive * 3;
    float3 normal = vertices[indices[base]].normal * (1.0 - bary.x - bary.y) +
                    vertices[indices[base + 1]].normal * bary.x +
                    vertices[indices[base + 2]].normal * bary.y;
    InstanceData transform = instanceData[objectId];
    float3x3 normalMatrix = float3x3(transform.normalCol0.xyz,
                                     transform.normalCol1.xyz,
                                     transform.normalCol2.xyz);
    distance = query.CommittedRayT();
    frontFace = dot(mul(normal, normalMatrix), direction) < 0.0;
    return true;
}

bool findContainingMedium(float3 origin, out uint objectId,
                          out Material material) {
    objectId = 0xffffffffu;
    material = {};
    if ((sceneData.featureFlags & PHOTON_FEATURE_VOLUMES) == 0) {
        return false;
    }
    uint count, stride;
    materials.GetDimensions(count, stride);
    float nearest = 1e30;
    float3 probe = normalize(float3(0.743, 0.421, 0.519));
    for (uint index = 0; index < count; ++index) {
        if (materials[index].isVolume == 0) {
            continue;
        }
        float distance;
        bool frontFace;
        if (traceVolumeBoundary(origin, probe, index, distance, frontFace) &&
            !frontFace && distance < nearest) {
            nearest = distance;
            objectId = index;
            material = materials[index];
        }
    }
    return objectId != 0xffffffffu;
}

float3 volumeShadowTransmittance(float3 origin, float3 direction,
                                 float maximumDistance) {
    if ((sceneData.featureFlags & PHOTON_FEATURE_VOLUMES) == 0) {
        return 1.0;
    }
    uint count, stride;
    materials.GetDimensions(count, stride);
    float3 transmittance = 1.0;
    for (uint index = 0; index < count; ++index) {
        if (materials[index].isVolume == 0) {
            continue;
        }
        float traveled = 0.0;
        float3 segmentOrigin = origin;
        for (uint boundary = 0; boundary < 32 && traveled < maximumDistance; ++boundary) {
            float distance;
            bool frontFace;
            if (!traceVolumeBoundary(segmentOrigin, direction, index, distance, frontFace)) {
                break;
            }
            if (!frontFace) {
                transmittance *= volumeTransmittance(
                    materials[index], min(distance, maximumDistance - traveled));
            }
            traveled += distance + 0.002;
            segmentOrigin = origin + direction * traveled;
        }
    }
    return transmittance;
}

float3 lightVisibility(float3 origin, float3 direction, float maximumDistance) {
    float visible = (sceneData.featureFlags & PHOTON_FEATURE_SHADOWS) != 0
        ? traceVisibility(origin, direction, maximumDistance) : 1.0;
    if (visible == 0.0)
        return 0.0;
    return visible * volumeShadowTransmittance(origin, direction, maximumDistance);
}

SurfaceHit traceSurface(float3 origin, float3 direction, float minimumDistance = 0.001) {
    SurfaceHit hit = {};
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = minimumDistance;
    ray.TMax = 1.0e30;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(sceneAS, RAY_FLAG_FORCE_OPAQUE, 0xFF, ray);
    while (query.Proceed()) {
    }
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT) {
        return hit;
    }
    uint geometry = query.CommittedGeometryIndex();
    uint primitive =
        blasPrimitiveOffsets[geometry] + query.CommittedPrimitiveIndex();
    uint indexBase = primitive * 3;
    uint i0 = indices[indexBase];
    uint i1 = indices[indexBase + 1];
    uint i2 = indices[indexBase + 2];
    float2 bary = query.CommittedTriangleBarycentrics();
    float3 weights = float3(1.0 - bary.x - bary.y, bary.x, bary.y);
    uint objectId = primitiveObjects[primitive];
    InstanceData transform = instanceData[objectId];
    float3 localNormal = vertices[i0].normal * weights.x +
                         vertices[i1].normal * weights.y +
                         vertices[i2].normal * weights.z;
    float3x3 normalMatrix =
        float3x3(transform.normalCol0.xyz, transform.normalCol1.xyz,
                 transform.normalCol2.xyz);
    hit.valid = true;
    hit.distance = query.CommittedRayT();
    hit.position = origin + direction * hit.distance;
    float3 shadingNormal =
        safeNormal(mul(localNormal, normalMatrix), float3(0.0, 1.0, 0.0));
    float3 geometricNormal = safeNormal(
        cross(vertices[i1].position - vertices[i0].position,
              vertices[i2].position - vertices[i0].position),
        shadingNormal);
    if (dot(geometricNormal, shadingNormal) < 0.0) {
        geometricNormal = -geometricNormal;
    }
    hit.frontFace = dot(geometricNormal, direction) <= 0.0;
    hit.geometricNormal = hit.frontFace ? geometricNormal : -geometricNormal;
    hit.normal = hit.frontFace ? shadingNormal : -shadingNormal;
    hit.uv = vertices[i0].uv * weights.x + vertices[i1].uv * weights.y +
             vertices[i2].uv * weights.z;
    hit.primitive = primitive;
    hit.objectId = objectId;
    hit.material = materials[objectId];
    float2 materialUv =
        hit.uv * hit.material.textureScale + hit.material.textureOffset;
    float4 textureUvOffsets =
        vertices[i0].normalAndPbrUvOffset * weights.x +
        vertices[i1].normalAndPbrUvOffset * weights.y +
        vertices[i2].normalAndPbrUvOffset * weights.z;
    float2 pbrUv =
        materialUv + textureUvOffsets.zw * hit.material.textureScale;
    if ((sceneData.featureFlags & PHOTON_FEATURE_MATERIAL_TEXTURES) != 0) {
        float2 aoUvOffset = vertices[i0].aoUvOffset * weights.x +
                            vertices[i1].aoUvOffset * weights.y +
                            vertices[i2].aoUvOffset * weights.z;
        float2 aoUv =
            hit.material.aoTextureIndex == hit.material.metallicTextureIndex
                ? pbrUv
                : materialUv + aoUvOffset * hit.material.textureScale;
        hit.material.albedo *=
            sampleMaterialTexture(hit.material.albedoTextureIndex, materialUv);
        float4 metallicSample = sampleMaterialTexture(
            hit.material.metallicTextureIndex, pbrUv);
        float4 roughnessSample = sampleMaterialTexture(
            hit.material.roughnessTextureIndex, pbrUv);
        float4 aoSample =
            sampleMaterialTexture(hit.material.aoTextureIndex, aoUv);
        if (hit.material.metallicTextureIndex >= 0) {
            hit.material.metallic *= hit.material.metallicTextureIndex ==
                                             hit.material.roughnessTextureIndex
                                         ? metallicSample.z
                                         : metallicSample.x;
        }
        if (hit.material.roughnessTextureIndex >= 0) {
            hit.material.roughness *= hit.material.roughnessTextureIndex ==
                                              hit.material.metallicTextureIndex
                                          ? roughnessSample.y
                                          : roughnessSample.x;
        }
        if (hit.material.aoTextureIndex >= 0) {
            hit.material.ao *= aoSample.x;
        }
        if (hit.material.opacityTextureIndex >= 0 &&
            hit.material.opacityTextureIndex != hit.material.albedoTextureIndex) {
            hit.material.albedo.w *=
                sampleMaterialTexture(hit.material.opacityTextureIndex, materialUv).x;
        }
    }
    if ((sceneData.featureFlags & PHOTON_FEATURE_NORMAL_MAPS) != 0 &&
        hit.material.useNormalMap != 0.0 &&
        hit.material.normalTextureIndex >= 0) {
        float3x3 model = (float3x3)transform.model;
        float3 tangent = mul(vertices[i0].tangent * weights.x +
                                 vertices[i1].tangent * weights.y +
                                 vertices[i2].tangent * weights.z,
                             model);
        float3 sourceBitangent = mul(vertices[i0].bitangent * weights.x +
                                         vertices[i1].bitangent * weights.y +
                                         vertices[i2].bitangent * weights.z,
                                     model);
        tangent = safeNormal(tangent - hit.normal * dot(hit.normal, tangent),
                             float3(1.0, 0.0, 0.0));
        float3 bitangent =
            safeNormal(cross(hit.normal, tangent), float3(0.0, 0.0, 1.0));
        if (dot(bitangent, sourceBitangent) < 0.0) {
            bitangent = -bitangent;
        }
        float2 normalUv =
            materialUv + textureUvOffsets.xy * hit.material.textureScale;
        float3 tangentNormal =
            sampleMaterialTexture(hit.material.normalTextureIndex, normalUv)
                    .xyz *
                2.0 -
            1.0;
        tangentNormal = safeNormal(tangentNormal, float3(0.0, 0.0, 1.0));
        hit.normal =
            safeNormal(tangent * tangentNormal.x + bitangent * tangentNormal.y +
                           hit.normal * tangentNormal.z,
                       hit.normal);
    }
    if (dot(hit.normal, hit.geometricNormal) <= 0.0 ||
        dot(hit.normal, direction) >= 0.0) {
        hit.normal = hit.geometricNormal;
    }
    return hit;
}

SurfaceHit traceNonVolumeSurface(float3 origin, float3 direction) {
    float traveled = 0.0;
    for (uint boundary = 0; boundary < 64; ++boundary) {
        SurfaceHit hit = traceSurface(origin + direction * traveled, direction);
        if (!hit.valid) {
            return hit;
        }
        if (hit.material.isVolume == 0 && hit.material.isDecal == 0.0) {
            hit.distance += traveled;
            return hit;
        }
        traveled += hit.distance + 0.002;
    }
    SurfaceHit hit = {};
    return hit;
}

float3 environmentColor(float3 origin, float3 direction, bool primaryRay) {
    if (atmosphericSky.enabled != 0) {
        return primaryRay
            ? evaluateAtmosphericSkyRadiance(origin, direction, atmosphericSky)
            : evaluateAtmosphericSkyLighting(origin, direction, atmosphericSky);
    }
    if (sceneData.environmentEnabled != 0) {
        float3 sampled = skybox.SampleLevel(direction, 0.0).xyz;
        if (dot(sampled, sampled) > 1e-8) {
            return sampled * max(sceneData.ambientIntensity, 1.0);
        }
    }
    float skyAmount = saturate(direction.y * 0.5 + 0.5);
    float3 horizon = sceneData.ambientColor * sceneData.ambientIntensity;
    float3 zenith = max(sceneData.atmosphereSunColor *
                            sceneData.atmosphereSunIntensity * 0.025,
                        horizon);
    float3 sky = lerp(horizon, zenith, skyAmount);
    if (sceneData.cloudsEnabled != 0 && direction.y > -0.1) {
        float2 cloudUv = direction.xz / max(direction.y + 0.35, 0.1);
        float2 cell = floor(cloudUv * sceneData.cloudSettings.x);
        float2 local = frac(cloudUv * sceneData.cloudSettings.x);
        float cloud = 0.0;
        float amplitude = 0.5;
        for (uint octave = 0; octave < 4; ++octave) {
            float2 lattice = cell + local;
            float2 hashInput = lattice + float(octave) * 17.0;
            float value =
                frac(sin(dot(hashInput, float2(127.1, 311.7))) * 43758.5453);
            cloud += value * amplitude;
            amplitude *= 0.5;
            cell *= 2.03;
            local = frac(local * 2.03);
        }
        cloud = smoothstep(sceneData.cloudSettings.y, sceneData.cloudSettings.z,
                           cloud);
        sky = lerp(sky, sceneData.cloudLighting.xyz,
                   cloud * sceneData.cloudLighting.w);
    }
    return sky;
}

float rayOffsetDistance(float3 position) {
    float3 magnitude = abs(position);
    return max(0.0002, max(magnitude.x, max(magnitude.y, magnitude.z)) * 0.000002);
}

float3 offsetRayOrigin(SurfaceHit hit, float3 direction) {
    float side = dot(direction, hit.geometricNormal) >= 0.0 ? 1.0 : -1.0;
    return hit.position + hit.geometricNormal * (rayOffsetDistance(hit.position) * side);
}

float3 directLighting(SurfaceHit hit, float3 view) {
    if ((sceneData.featureFlags & PHOTON_FEATURE_DIRECT_LIGHTING) == 0) {
        return 0.0;
    }
    float3 result = 0.0;
    float bias = rayOffsetDistance(hit.position);
    if (sceneData.numDirectionalLights > 0) {
        float3 lightDirection =
            safeNormal(-dirLight.direction, float3(0.0, 1.0, 0.0));
        float3 visibility = lightVisibility(
            offsetRayOrigin(hit, lightDirection), lightDirection, 1.0e20);
        result += evaluateBRDF(hit, view, lightDirection, dirLight.color,
                               dirLight.intensity) *
                  visibility;
    }
    for (uint index = 0; index < sceneData.numPointLights; ++index) {
        float3 delta = pointLights[index].position - hit.position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        if (pointLights[index].range > 0.0 &&
            distance > pointLights[index].range) {
            continue;
        }
        float3 lightDirection = delta / distance;
        float3 visibility = lightVisibility(
            offsetRayOrigin(hit, lightDirection), lightDirection, distance - 2.0 * bias);
        float range = max(pointLights[index].range, 1e-4);
        float rangeFade = 1.0 - smoothstep(range * 0.75, range, distance);
        float intensity =
            pointLights[index].intensity * rangeFade / distanceSquared;
        result += evaluateBRDF(hit, view, lightDirection,
                               pointLights[index].color, intensity) *
                  visibility;
    }
    for (uint index = 0; index < sceneData.numSpotLights; ++index) {
        float3 delta = spotLights[index].position - hit.position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        if (spotLights[index].range > 0.0 &&
            distance > spotLights[index].range) {
            continue;
        }
        float3 lightDirection = delta / distance;
        float cone = spotlightCone(
            dot(-lightDirection, safeNormal(spotLights[index].direction,
                                            float3(0.0, -1.0, 0.0))),
            spotLights[index].innerCos, spotLights[index].outerCos);
        float range = max(spotLights[index].range, 1e-4);
        float rangeFade = 1.0 - smoothstep(range * 0.75, range, distance);
        float intensity =
            spotLights[index].intensity * cone * rangeFade / distanceSquared;
        float3 visibility = lightVisibility(
            offsetRayOrigin(hit, lightDirection), lightDirection, distance - 2.0 * bias);
        result += evaluateBRDF(hit, view, lightDirection,
                               spotLights[index].color, intensity) *
                  visibility;
    }
    for (uint index = 0; index < sceneData.numAreaLights; ++index) {
        AreaLight light = areaLights[index];
        uint lightState = hashValue(
            asuint(hit.position.x) ^ (asuint(hit.position.y) << 7) ^
            (asuint(hit.position.z) >> 5) ^ sceneData.frameIndex ^ index);
        float2 sample =
            float2(randomValue(lightState), randomValue(lightState)) * 2.0 -
            1.0;
        float3 position = light.position +
                          light.right * sample.x * light.halfWidth +
                          light.up * sample.y * light.halfHeight;
        float3 delta = position - hit.position;
        float distanceSquared = max(dot(delta, delta), 1e-4);
        float distance = sqrt(distanceSquared);
        float3 lightDirection = delta / distance;
        float3 lightNormal =
            safeNormal(cross(light.right, light.up), float3(0.0, 1.0, 0.0));
        float lightCosine = light.twoSided > 0.5
                                ? abs(dot(lightNormal, -lightDirection))
                                : max(dot(lightNormal, -lightDirection), 0.0);
        if (lightCosine < light.emissionCos) {
            continue;
        }
        float area = max(4.0 * light.halfWidth * light.halfHeight, 1e-4);
        float intensity =
            light.intensity * lightCosine * area / distanceSquared;
        float3 visibility = lightVisibility(
            offsetRayOrigin(hit, lightDirection), lightDirection, distance - 2.0 * bias);
        result +=
            evaluateBRDF(hit, view, lightDirection, light.color, intensity) *
            visibility;
    }
    return result;
}

float volumePhase(float cosine, float anisotropy) {
    float g = clamp(anisotropy, -0.99, 0.99);
    float denominator = max(1.0 + g * g - 2.0 * g * cosine, 1e-6);
    return (1.0 - g * g) /
           (12.56637061436 * denominator * sqrt(denominator));
}

bool clipSpotlightSegment(float3 origin, float3 direction, SpotLight light,
                           inout float begin, inout float end) {
    float3 offset = origin - light.position;
    if (light.range > 0.0) {
        float projection = dot(offset, direction);
        float discriminant = projection * projection - dot(offset, offset) +
                             light.range * light.range;
        if (discriminant < 0.0) {
            return false;
        }
        float root = sqrt(discriminant);
        begin = max(begin, -projection - root);
        end = min(end, -projection + root);
    }
    float3 axis = safeNormal(light.direction, float3(0.0, -1.0, 0.0));
    float axialOrigin = dot(offset, axis);
    float axialDirection = dot(direction, axis);
    if (abs(axialDirection) < 1e-7) {
        if (axialOrigin <= 0.0) {
            return false;
        }
    } else if (axialDirection > 0.0) {
        begin = max(begin, -axialOrigin / axialDirection);
    } else {
        end = min(end, -axialOrigin / axialDirection);
    }
    float cosine = clamp(min(light.innerCos, light.outerCos), 1e-4, 1.0);
    float tangentSquared = max(1.0 - cosine * cosine, 0.0) /
                           (cosine * cosine);
    float3 perpendicularOrigin = offset - axis * axialOrigin;
    float3 perpendicularDirection = direction - axis * axialDirection;
    float a = axialDirection * axialDirection * tangentSquared -
              dot(perpendicularDirection, perpendicularDirection);
    float b = 2.0 * (axialOrigin * axialDirection * tangentSquared -
                     dot(perpendicularOrigin, perpendicularDirection));
    float c = axialOrigin * axialOrigin * tangentSquared -
              dot(perpendicularOrigin, perpendicularOrigin);
    if (abs(a) < 1e-8) {
        if (abs(b) < 1e-8) {
            return c >= 0.0 && end > begin;
        }
        if (b > 0.0) {
            begin = max(begin, -c / b);
        } else {
            end = min(end, -c / b);
        }
    } else {
        float discriminant = b * b - 4.0 * a * c;
        if (discriminant < 0.0) {
            return a > 0.0 && end > begin;
        }
        float root = sqrt(max(discriminant, 0.0));
        float r0 = (-b - root) / (2.0 * a);
        float r1 = (-b + root) / (2.0 * a);
        float lower = min(r0, r1);
        float upper = max(r0, r1);
        if (a < 0.0) {
            begin = max(begin, lower);
            end = min(end, upper);
        } else if (begin < lower) {
            end = min(end, lower);
        } else {
            begin = max(begin, upper);
        }
    }
    return end > begin;
}

float3 volumeLightSample(Material material, float3 origin, float3 direction,
                          float distance, float3 lightDirection,
                          float lightDistance, float3 incident) {
    float3 position = origin + direction * distance;
    float3 scattering = max(material.volumeScatteringColor, 0.0) *
                        max(material.volumeScatteringStrength, 0.0) *
                        max(material.volumeDensity, 0.0);
    return volumeTransmittance(material, distance) * scattering * incident *
           volumePhase(dot(direction, lightDirection), material.volumeAnisotropy) *
           lightVisibility(position, lightDirection, lightDistance);
}

#include "beams.slang"

float3 volumeRadiance(Material material, float3 origin, float3 direction,
                       float distance) {
    float3 extinction = volumeExtinction(material);
    float3 integral = select(extinction > 1e-6,
        (1.0 - exp(-extinction * distance)) / max(extinction, 1e-6),
        float3(distance));
    float3 result = max(material.volumeEmissionColor, 0.0) *
                    max(material.volumeEmissionStrength, 0.0) *
                    max(material.volumeDensity, 0.0) * integral;
    if ((sceneData.featureFlags & PHOTON_FEATURE_DIRECT_LIGHTING) == 0 ||
        material.volumeScatteringStrength <= 0.0 || material.volumeDensity <= 0.0) {
        return result;
    }
    result += scatteredPhotonBeams(material, origin, direction, distance);
    const uint steps = 8;
    float stepLength = distance / float(steps);
    if (sceneData.numDirectionalLights > 0) {
        float3 lightDirection = safeNormal(-dirLight.direction, float3(0.0, 1.0, 0.0));
        for (uint sample = 0; sample < steps; ++sample) {
            float t = (float(sample) + 0.5) * stepLength;
            result += volumeLightSample(material, origin, direction, t,
                lightDirection, 1e20, dirLight.color * max(dirLight.intensity, 0.0)) *
                stepLength;
        }
    }
    for (uint index = 0; index < sceneData.numPointLights; ++index) {
        PointLight light = pointLights[index];
        for (uint sample = 0; sample < steps; ++sample) {
            float t = (float(sample) + 0.5) * stepLength;
            float3 delta = light.position - (origin + direction * t);
            float squared = max(dot(delta, delta), 1e-4);
            float lightDistance = sqrt(squared);
            float range = max(light.range, 1e-4);
            float fade = 1.0 - smoothstep(range * 0.75, range, lightDistance);
            if (fade <= 0.0) {
                continue;
            }
            result += volumeLightSample(material, origin, direction, t,
                delta / lightDistance, max(lightDistance - 0.002, 0.001),
                light.color * max(light.intensity, 0.0) * fade / squared) * stepLength;
        }
    }
    for (uint index = 0; index < sceneData.numSpotLights; ++index) {
        SpotLight light = spotLights[index];
        float begin = 0.0;
        float end = distance;
        if (!clipSpotlightSegment(origin, direction, light, begin, end)) {
            continue;
        }
        float segmentStep = (end - begin) / float(steps);
        for (uint sample = 0; sample < steps; ++sample) {
            float t = begin + (float(sample) + 0.5) * segmentStep;
            float3 delta = light.position - (origin + direction * t);
            float squared = max(dot(delta, delta), 1e-4);
            float lightDistance = sqrt(squared);
            float3 lightDirection = delta / lightDistance;
            float cone = spotlightCone(dot(-lightDirection,
                safeNormal(light.direction, float3(0.0, -1.0, 0.0))),
                light.innerCos, light.outerCos);
            float range = max(light.range, 1e-4);
            float fade = 1.0 - smoothstep(range * 0.75, range, lightDistance);
            if (cone * fade <= 0.0) {
                continue;
            }
            result += volumeLightSample(material, origin, direction, t,
                lightDirection, max(lightDistance - 0.002, 0.001),
                light.color * max(light.intensity, 0.0) * cone * fade / squared) *
                segmentStep;
        }
    }
    for (uint index = 0; index < sceneData.numAreaLights; ++index) {
        AreaLight light = areaLights[index];
        float3 lightNormal = safeNormal(cross(light.right, light.up), float3(0.0, 1.0, 0.0));
        float area = max(4.0 * light.halfWidth * light.halfHeight, 1e-4);
        for (uint sample = 0; sample < steps; ++sample) {
            float t = (float(sample) + 0.5) * stepLength;
            float3 delta = light.position - (origin + direction * t);
            float squared = max(dot(delta, delta), 1e-4);
            float lightDistance = sqrt(squared);
            float3 lightDirection = delta / lightDistance;
            float cosine = light.twoSided > 0.5 ? abs(dot(lightNormal, -lightDirection))
                                                : max(dot(lightNormal, -lightDirection), 0.0);
            if (cosine < light.emissionCos) {
                continue;
            }
            result += volumeLightSample(material, origin, direction, t,
                lightDirection, max(lightDistance - 0.002, 0.001),
                light.color * max(light.intensity, 0.0) * cosine * area / squared) * stepLength;
        }
    }
    return result;
}

float3 primaryAtmosphere(float3 origin, float3 direction, float3 centerDirection,
                         inout float3 cachedSky, inout bool skyCached) {
    float3 planetPosition = atmosphericPlanetPosition(origin, atmosphericSky);
    float3 up = normalize(planetPosition);
    float elevation = dot(direction, up);
    float centerElevation = dot(centerDirection, up);
    if (min(elevation, centerElevation) < 0.035 || abs(elevation - centerElevation) > 0.005 ||
        length(planetPosition) >= atmosphericSky.planetParameters.x + atmosphericSky.planetParameters.y) {
        return evaluateAtmosphericSkyRadiance(origin, direction, atmosphericSky);
    }

    if (!skyCached) {
        cachedSky = atmosphericRadiance(origin, centerDirection, atmosphericSky,
            atmosphericViewSampleCount(centerDirection, atmosphericSky), false);
        skyCached = true;
    }
    float3 disc = atmosphericCelestialRadiance(direction, elevation, atmosphericSky);
    if (any(disc > 0.0)) {
        return cachedSky + disc * atmosphericTransmittance(planetPosition, direction, atmosphericSky);
    }
    return cachedSky;
}

float3 samplePath(float3 origin, float3 direction, inout uint state,
                  bool guideRay, float3 centerDirection, inout float3 cachedSky,
                  inout bool skyCached, out SurfaceHit primaryHit) {
    float3 radiance = 0.0;
    float3 throughput = 1.0;
    primaryHit = {};
    bool insideMedium = false;
    uint mediumObjectId = 0xffffffffu;
    Material mediumMaterial = {};
    bool insideDielectric = false;
    uint dielectricObjectId = 0xffffffffu;
    float3 dielectricSigmaA = 0.0;
    uint spectralChannel = min(uint(randomValue(state) * 3.0), 2u);
    bool spectralChannelSelected = false;
    bool reflectClouds = false;
    insideMedium = findContainingMedium(origin, mediumObjectId, mediumMaterial);
    float primaryTravel = 0.0;
    float minimumDistance = 0.001;
    uint bounceCount = max(sceneData.maxBounces, 1u);
    for (uint step = 0, bounce = 0; step < bounceCount + 64 && bounce < bounceCount; ++step) {
        SurfaceHit hit = traceSurface(origin, direction, minimumDistance);
        minimumDistance = 0.001;
        if (!hit.valid) {
            if (!guideRay && (sceneData.featureFlags & PHOTON_FEATURE_ENVIRONMENT_LIGHTING) != 0) {
                float3 sky = atmosphericSky.enabled != 0 && bounce == 0 && primaryTravel == 0.0
                    ? primaryAtmosphere(origin, direction, centerDirection, cachedSky, skyCached)
                    : environmentColor(origin, direction, bounce == 0);
                if (reflectClouds && globalClouds.enabled != 0) {
                    float4 cloud = photonReflectedClouds(origin, direction,
                                                          photonVolume, globalClouds);
                    sky = cloud.xyz + (1.0 - cloud.w) * sky;
                }
                radiance += throughput * sky;
            }
            break;
        }
        if (insideDielectric) {
            throughput *= exp(-dielectricSigmaA * max(hit.distance, 0.0));
        }
        if (!guideRay && insideMedium && !insideDielectric &&
            (sceneData.featureFlags & PHOTON_FEATURE_VOLUMES) != 0) {
            float3 transmittance =
                volumeTransmittance(mediumMaterial, hit.distance);
            radiance += throughput * volumeRadiance(
                mediumMaterial, origin, direction, hit.distance);
            throughput *= transmittance;
        }
        if (hit.material.isVolume != 0) {
            if (bounce == 0) {
                primaryTravel += hit.distance + 0.002;
            }
            origin = hit.position + direction * 0.002;
            insideMedium = findContainingMedium(origin, mediumObjectId, mediumMaterial);
            continue;
        }
        bool decal = hit.material.isDecal != 0.0;
        float alpha = saturate(hit.material.albedo.w);
        bool alphaTest = decal ||
            (sceneData.featureFlags & PHOTON_FEATURE_ALPHA_TRANSPARENCY) != 0;
        bool rejected = decal && !hit.frontFace;
        if (alphaTest && (guideRay ? alpha < 0.5
                                   : (alpha < 1.0 && randomValue(state) >= alpha)))
            rejected = true;
        if (rejected) {
            float advance = decal ? 0.00001 : 0.002;
            if (bounce == 0)
                primaryTravel += hit.distance + advance;
            origin = hit.position + direction * advance;
            minimumDistance = decal ? 0.00001 : 0.001;
            continue;
        }
        if (bounce == 0) {
            primaryHit = hit;
            primaryHit.distance += primaryTravel;
            if (guideRay) {
                break;
            }
        }
        float3 albedo = max(hit.material.albedo.xyz, 0.0);
        if ((sceneData.featureFlags & PHOTON_FEATURE_EMISSIVE_LIGHTING) != 0) {
            radiance += throughput * hit.material.emissiveColor *
                        max(hit.material.emissiveIntensity, 0.0);
        }
        float3 view = safeNormal(-direction, hit.normal);
        radiance += throughput * directLighting(hit, view);
        if ((sceneData.featureFlags & PHOTON_FEATURE_CAUSTICS) != 0 &&
            hit.material.transmittance < 0.001 &&
            hit.material.metallic < 0.001) {
            radiance += throughput * gatherCaustics(hit);
        }
        if ((sceneData.featureFlags & PHOTON_FEATURE_INDIRECT_LIGHTING) == 0) {
            break;
        }
        float transmission =
            (sceneData.featureFlags & PHOTON_FEATURE_TRANSMISSION) != 0
                ? saturate(hit.material.transmittance)
                : 0.0;
        if (transmission > 0.0 && randomValue(state) < transmission) {
            uint channel = spectralChannel;
            float ior = dispersionIor(hit.material.ior, hit.material.abbeNumber,
                                      channel);
            bool entering = hit.frontFace;
            float eta = entering ? 1.0 / ior : ior;
            float3 refracted = refract(direction, hit.normal, eta);
            float ratio = (ior - 1.0) / (ior + 1.0);
            float reflectance = ratio * ratio;
            float fresnel = reflectance + (1.0 - reflectance) *
                            pow5(1.0 - saturate(dot(-direction, hit.normal)));
            if (dot(refracted, refracted) <= 1e-8 || randomValue(state) < fresnel) {
                direction = reflect(direction, hit.normal);
            } else {
                direction = safeNormal(refracted, direction);
                if ((sceneData.featureFlags & PHOTON_FEATURE_DISPERSION) != 0 &&
                    hit.material.abbeNumber > 1.0 && !spectralChannelSelected) {
                    spectralChannelSelected = true;
                    throughput *= channel == 0   ? float3(3.0, 0.0, 0.0)
                                  : channel == 1 ? float3(0.0, 3.0, 0.0)
                                                 : float3(0.0, 0.0, 3.0);
                }
                if (entering) {
                    insideDielectric = true;
                    dielectricObjectId = hit.objectId;
                    dielectricSigmaA = hit.material.attenuationDistance > 0.001
                        ? -log(clamp(hit.material.attenuationColor, 0.001, 1.0)) /
                            max(hit.material.attenuationDistance, 1e-4)
                        : float3(0.0);
                } else if (!entering && dielectricObjectId == hit.objectId) {
                    insideDielectric = false;
                    dielectricObjectId = 0xffffffffu;
                    dielectricSigmaA = 0.0;
                }
            }
            reflectClouds = hit.material.roughness <= 0.25;
            origin = offsetRayOrigin(hit, direction);
            ++bounce;
            continue;
        }
        float metallic = saturate(hit.material.metallic);
        float ior = max(hit.material.ior, 1.0001);
        float relativeIor = (ior - 1.0) / (ior + 1.0);
        float3 f0 = lerp(float3(max(saturate(hit.material.reflectivity), relativeIor * relativeIor)),
                         saturate(albedo), metallic);
        float3 specular = fresnelSchlick(saturate(dot(view, hit.normal)), f0);
        float3 diffuse = saturate(albedo) * (1.0 - specular) * (1.0 - metallic);
        float3 transmitted = float3(0.0);
        if (isTranslucentLeaf(hit)) {
            diffuse *= .82;
            transmitted = leafTransmittance(albedo);
        }
        float specularEnergy = luminance(specular);
        float diffuseEnergy = luminance(diffuse + transmitted);
        if (max(specularEnergy, diffuseEnergy) <= 1e-6) {
            break;
        }
        float specularProbability = specularEnergy / (specularEnergy + diffuseEnergy);
        reflectClouds = false;
        bool throughLeaf = false;
        if (randomValue(state) < specularProbability) {
            float3 reflectedDirection = reflect(direction, hit.normal);
            float roughness = saturate(hit.material.roughness);
            reflectClouds = roughness <= 0.25;
            if (roughness > 0.005) {
                float3 spread = cosineDirection(hit.normal, state);
                reflectedDirection = safeNormal(lerp(reflectedDirection, spread, roughness * roughness),
                                                reflectedDirection);
            }
            direction = reflectedDirection;
            throughput *= specular / max(specularProbability, 1e-6);
        } else {
            float probability = saturate(luminance(transmitted) / max(diffuseEnergy, 1e-6));
            if (probability > 0.0)
                throughLeaf = randomValue(state) < probability;
            direction = cosineDirection(throughLeaf ? -hit.normal : hit.normal, state);
            float3 weight = throughLeaf ? transmitted / max(probability, 1e-6)
                                        : diffuse / max(1.0 - probability, 1e-6);
            throughput *= weight / max(1.0 - specularProbability, 1e-6);
        }
        throughput *= bounce == 0 ? 1.0 : sceneData.indirectStrength;
        if (dot(direction, hit.geometricNormal) * (throughLeaf ? -1.0 : 1.0) <= 0.0) {
            break;
        }
        origin = offsetRayOrigin(hit, direction);
        if (bounce >= 2) {
            float survival =
                saturate(max(throughput.x, max(throughput.y, throughput.z)));
            if (randomValue(state) > survival) {
                break;
            }
            throughput /= max(survival, 0.05);
        }
        ++bounce;
    }
    return radiance;
}

[shader("compute")][numthreads(8, 8, 1)] void
computeMain(uint3 dispatchThreadID
            : SV_DispatchThreadID) {
    uint2 gid = dispatchThreadID.xy * max(sceneData.pixelStride, 1u);
    uint width, height;
    outTex.GetDimensions(width, height);
    if (gid.x >= width || gid.y >= height) {
        return;
    }
    uint pixelHash = hashValue(gid.x + gid.y * width);
    uint state = hashValue(pixelHash + sceneData.frameIndex * 1664525u);
    float3 cachedSky = float3(0.0);
    bool skyCached = false;
    float3 color = 0.0;
    float2 sampleMoments = 0.0;
    SurfaceHit primaryHit = {};
    float2 primaryUv = (float2(gid) + 0.5) / float2(width, height);
    float3 primaryDirection = float3(0.0, 0.0, 1.0);
    uint samples = max(sceneData.raysPerPixel, 1u);
    uint iterations = samples + 1u;
    for (uint sampleIndex = 0; sampleIndex < iterations; ++sampleIndex) {
        float2 jitter =
            sampleIndex == 0
                ? 0.0
                : cameraSample(sceneData.accumulatedSamples + sampleIndex - 1u, pixelHash) - 0.5;
        if (cam.upscale.z > 0.0 && sampleIndex > 0)
            jitter = cam.upscale.xy;
        float2 uv = (float2(gid) + 0.5 + jitter) / float2(width, height);
        float2 ndc = uv * 2.0 - 1.0;
        ndc.y = -ndc.y;
        float4 world = mul(cam.invViewProj, float4(ndc, 1.0, 1.0));
        float3 direction =
            safeNormal(world.xyz / world.w - cam.camPos, float3(0.0, 0.0, 1.0));
        SurfaceHit sampleHit;
        float3 radiance =
            samplePath(cam.camPos, direction, state, sampleIndex == 0, primaryDirection,
                       cachedSky, skyCached, sampleHit);
        if (sampleIndex > 0) {
            radiance = all(isfinite(radiance)) ? max(radiance, 0.0) : 0.0;
            float brightness = luminance(radiance);
            radiance *= min(1.0, sceneData.fireflyClamp / max(brightness, 1e-5));
            float moment = min(luminance(radiance), 255.0);
            sampleMoments += float2(moment, moment * moment);
            color += radiance;
        }
        if (sampleIndex == 0) {
            primaryHit = sampleHit;
            primaryUv = uv;
            primaryDirection = direction;
        }
    }
    float totalWeight = float(sceneData.accumulatedSamples + samples);
    float3 accumulated = color / float(samples);
    float2 moments = sampleMoments / float(samples);
    if (globalClouds.enabled != 0 || photonVolume.fogRangeHeight.x > 0.0 || photonVolume.shaft.x > 0.0) {
        float jitter = cameraSample(sceneData.accumulatedSamples, pixelHash ^ 0xa62b39f1u).x;
        float4 volume = photonGlobalVolume(sceneAS, cam.camPos, primaryDirection,
            primaryHit.valid ? primaryHit.distance : 0.0, jitter,
            (sceneData.featureFlags & PHOTON_FEATURE_SHADOWS) != 0, photonVolume, globalClouds);
        accumulated = volume.xyz + (1.0 - volume.w) * accumulated;
        moments = volumeLuminanceMoments(moments, volume);
    }
    if (sceneData.accumulatedSamples > 0) {
        float blend = float(samples) / totalWeight;
        accumulated = lerp(historyTex.Load(int3(gid, 0)).xyz, accumulated, blend);
        moments = lerp(historyMomentsTex.Load(int3(gid, 0)).xy, moments, blend);
    }
    float objectId = primaryHit.valid ? float(primaryHit.objectId) : -1.0;
    float3 normal = primaryHit.valid ? primaryHit.normal : 0.0;
    float depth = primaryHit.valid ? primaryHit.distance : 0.0;
    float4 currentGuide = float4(encodeNormal(normal), depth, objectId);
    float luminance = dot(accumulated, float3(0.2126, 0.7152, 0.0722));
    float bloom =
        max(luminance - sceneData.bloomThreshold, 0.0) / max(luminance, 1e-5);
    float3 albedo = primaryHit.valid ? primaryHit.material.albedo.xyz : 0.0;
    float roughness = primaryHit.valid ? primaryHit.material.roughness : 1.0;
    float4 previousClip =
        mul(cam.prevViewProj,
            float4(primaryHit.valid
                       ? cam.camPos + primaryDirection * primaryHit.distance
                       : cam.camPos,
                   1.0));
    float2 previousNdc = previousClip.xy / max(abs(previousClip.w), 1e-5);
    float2 previousUv =
        float2(previousNdc.x * 0.5 + 0.5, 0.5 - previousNdc.y * 0.5);
    bool previousUvValid = previousClip.w > 0.0 && all(previousUv >= 0.0) &&
                           all(previousUv <= 1.0);
    uint stride = max(sceneData.pixelStride, 1u);
    for (uint y = 0; y < stride; ++y) {
        for (uint x = 0; x < stride; ++x) {
            uint2 pixel = gid + uint2(x, y);
            if (pixel.x >= width || pixel.y >= height) {
                continue;
            }
            outTex[pixel] = float4(accumulated, 1.0);
            brightTex[pixel] = float4(accumulated * bloom, 1.0);
            historyOutTex[pixel] = float4(accumulated, totalWeight);
            historyGuideOutTex[pixel] = currentGuide;
            historyMomentsOutTex[pixel] = float4(
                moments, max(moments.y - moments.x * moments.x, 0.0), depth);
            albedoRoughnessTex[pixel] = float4(albedo, roughness);
            if (cam.upscale.z > 0.0) {
                float metal = primaryHit.valid ? saturate(primaryHit.material.metallic) : 0.0;
                specularGuide[pixel] = float4(lerp(float3(0.04), albedo, metal), 1.0);
                normalGuide[pixel] = float4(normal, roughness);
                float z = max(-mul(cam.view, float4(primaryDirection, 0.0)).z * depth, cam.upscale.z);
                upscaleDepth[pixel] = primaryHit.valid
                    ? saturate(cam.upscale.z * (cam.upscale.w / z - 1.0) / (cam.upscale.w - cam.upscale.z))
                    : 0.0;
            }
            normalDepthTex[pixel] = float4(normal, depth);
            motionObjectTex[pixel] =
                float4(previousUvValid ? (primaryUv - previousUv) * float2(width, height) : float2(0.0),
                       objectId, previousUvValid ? 1.0 : 0.0);
            directReservoirSampleOutTex[pixel] = 0.0;
            directReservoirStatsOutTex[pixel] = 0.0;
        }
    }
}

    [shader("compute")][numthreads(64, 1, 1)] void clearCaustics(
        uint3 dispatchThreadID
        : SV_DispatchThreadID) {
    uint bucket = dispatchThreadID.x;
    if (bucket < CAUSTIC_BUCKET_COUNT) {
        uint base = bucket * CAUSTIC_BUCKET_WORDS;
        photonSlots[base] = 0u;
        photonSlots[base + 1u] = 0u;
        for (uint slot = 0u; slot < CAUSTIC_BUCKET_SAMPLES; ++slot) {
            photonSlots[base + 2u + slot] = CAUSTIC_INVALID_BUCKET;
        }
    }
}

[shader("compute")][numthreads(64, 1, 1)] void
emitCaustics(uint3 dispatchThreadID
             : SV_DispatchThreadID) {
    uint index = dispatchThreadID.x;
    if (index >= (1u << 19)) {
        return;
    }
    uint state = hashValue(index + caustics.seed * 9781u);
    CausticPhoton photon = {};
    uint lightCount = sceneData.numDirectionalLights +
                      sceneData.numPointLights + sceneData.numSpotLights +
                      sceneData.numAreaLights;
    if (lightCount == 0u) {
        photons[index] = photon;
        return;
    }
    uint light =
        min(uint(randomValue(state) * float(lightCount)), lightCount - 1u);
    float3 origin;
    float3 direction;
    float3 power;
    if (light < sceneData.numDirectionalLights) {
        direction = safeNormal(-dirLight.direction, float3(0.0, -1.0, 0.0));
        float2 disk = float2(randomValue(state), randomValue(state));
        float radius = sqrt(disk.x) * caustics.bounds.w;
        float angle = disk.y * 6.28318530718;
        float3 tangent = safeNormal(cross(direction, float3(0.0, 1.0, 0.0)),
                                    float3(1.0, 0.0, 0.0));
        float3 bitangent = cross(direction, tangent);
        origin = caustics.bounds.xyz - direction * caustics.launchDistance +
                 radius * (cos(angle) * tangent + sin(angle) * bitangent);
        power = dirLight.color * max(dirLight.intensity, 0.0);
    } else if ((light -= sceneData.numDirectionalLights) <
               sceneData.numPointLights) {
        origin = pointLights[light].position;
        direction = safeNormal(caustics.bounds.xyz - origin +
                                   float3(randomValue(state) - 0.5,
                                          randomValue(state) - 0.5,
                                          randomValue(state) - 0.5) *
                                       caustics.bounds.w,
                               float3(0.0, -1.0, 0.0));
        power =
            pointLights[light].color * max(pointLights[light].intensity, 0.0);
    } else if ((light -= sceneData.numPointLights) < sceneData.numSpotLights) {
        origin = spotLights[light].position;
        float3 axis = safeNormal(spotLights[light].direction, float3(0.0, -1.0, 0.0));
        float outerCos = min(spotLights[light].innerCos, spotLights[light].outerCos);
        float cosine = lerp(outerCos, 1.0, randomValue(state));
        float sine = sqrt(max(1.0 - cosine * cosine, 0.0));
        float phi = 6.28318530718 * randomValue(state);
        float3 tangent = safeNormal(cross(axis, abs(axis.y) < 0.9
            ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)), float3(1.0, 0.0, 0.0));
        direction = safeNormal(axis * cosine + sine *
            (tangent * cos(phi) + cross(axis, tangent) * sin(phi)), axis);
        power = spotLights[light].color * max(spotLights[light].intensity, 0.0) *
            (6.28318530718 * max(1.0 - outerCos, 0.0)) * float(lightCount);
    } else {
        light -= sceneData.numSpotLights;
        AreaLight source = areaLights[light];
        float2 uv = float2(randomValue(state), randomValue(state)) * 2.0 - 1.0;
        origin = source.position + source.right * uv.x * source.halfWidth +
                 source.up * uv.y * source.halfHeight;
        float3 normal =
            safeNormal(cross(source.right, source.up), float3(0.0, -1.0, 0.0));
        direction = cosineDirection(normal, state);
        power = source.color * max(source.intensity, 0.0);
    }
    uint channel = min(index % 3u, 2u);
    bool specularPath = false;
    bool insideGlass = false;
    float3 absorption = 0.0;
    for (uint bounce = 0; bounce < min(sceneData.maxBounces, 64u); ++bounce) {
        SurfaceHit hit = traceNonVolumeSurface(origin, direction);
        if (!hit.valid) {
            break;
        }
        power *= insideGlass ? exp(-absorption * hit.distance)
                             : volumeShadowTransmittance(origin, direction, hit.distance);
        float transmission = (sceneData.featureFlags & PHOTON_FEATURE_TRANSMISSION) != 0
            ? saturate(hit.material.transmittance) : 0.0;
        if (transmission < 0.001 && hit.material.metallic < 0.001) {
            if (specularPath) {
                float channelPower = channel == 0u ? power.x : channel == 1u ? power.y : power.z;
                photon.positionWavelength = float4(hit.position, float(channel));
                photon.normalPower = float4(hit.normal, channelPower / float(1u << 19));
                photon.incomingObject = float4(-direction, float(hit.objectId));
                photons[index] = photon;
                insertCausticPhoton(int3(floor(hit.position / caustics.radius)), index, state);
                return;
            }
            break;
        }
        if (hit.material.roughness >= 0.25) {
            break;
        }
        specularPath = true;
        float ior = dispersionIor(hit.material.ior, hit.material.abbeNumber, channel);
        float3 refracted = refract(direction, hit.normal, hit.frontFace ? 1.0 / ior : ior);
        float f0 = pow((ior - 1.0) / (ior + 1.0), 2.0);
        float fresnel = f0 + (1.0 - f0) * pow5(1.0 - saturate(dot(-direction, hit.normal)));
        if (transmission < 0.001) {
            direction = reflect(direction, hit.normal);
            power *= hit.material.albedo.xyz;
        } else if (dot(refracted, refracted) <= 1e-8 || randomValue(state) < fresnel) {
            direction = reflect(direction, hit.normal);
        } else {
            direction = safeNormal(refracted, direction);
            power *= transmission;
            insideGlass = hit.frontFace;
            absorption = hit.material.attenuationDistance > 0.001
                ? -log(clamp(hit.material.attenuationColor, 0.001, 1.0)) /
                    hit.material.attenuationDistance : float3(0.0);
        }
        origin = hit.position + direction * 0.002;
    }
    photons[index] = photon;
}
