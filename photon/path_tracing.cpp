/*
 path_tracing.cpp
 As part of the Atlas project
 Created by Max Van den Eynde in 2026
 --------------------------------------------------
 Description: Path Tracing implementation for Atlas
 Copyright (c) 2026 Max Van den Eynde
*/

#include "atlas/window.h"
#include "aurora/terrain.h"
#include "atlas/core/atmospheric_sky.h"
#include "atlas/core/shader.h"
#include "atlas/core/workers.h"
#include "atlas/object.h"
#include "atlas/tracer/log.h"
#include "photon/illuminate.h"
#include "opal/opal.h"
#include "opal/ray_denoise.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#if defined(METAL) || defined(VULKAN)

namespace {
constexpr int kPathTracerMaxMaterialTextures = 256;
constexpr int kPathTracerSkyboxTextureUnit = 60;
constexpr size_t kPathTracerMaxPrimitivesPerGeometry = 250000;
constexpr size_t kCausticPhotonCount = size_t{1} << 19;
constexpr size_t kCausticBucketCount = size_t{1} << 17;
constexpr size_t kCausticBucketSamples = 32;
constexpr size_t kCausticBucketWords = 2 + kCausticBucketSamples;
#ifdef VULKAN
constexpr size_t kPathTracerVectorAlignment = 16;
#else
constexpr size_t kPathTracerVectorAlignment = alignof(float);
#endif

std::shared_ptr<opal::Texture> createFallbackSkyboxTexture() {
    auto texture = opal::Texture::create(
        opal::TextureType::TextureCubeMap, opal::TextureFormat::Rgba8, 1, 1,
        opal::TextureDataFormat::Rgba, nullptr, 1);
    texture->setFilterMode(opal::TextureFilterMode::Linear,
                           opal::TextureFilterMode::Linear);
    texture->setWrapMode(opal::TextureAxis::S,
                         opal::TextureWrapMode::ClampToEdge);
    texture->setWrapMode(opal::TextureAxis::T,
                         opal::TextureWrapMode::ClampToEdge);
    texture->setWrapMode(opal::TextureAxis::R,
                         opal::TextureWrapMode::ClampToEdge);
    constexpr unsigned char black[4] = {0, 0, 0, 255};
    for (int face = 0; face < 6; ++face) {
        texture->updateFace(face, black, 1, 1, opal::TextureDataFormat::Rgba);
    }
    return texture;
}

std::shared_ptr<opal::Texture> createFallbackMaterialTexture() {
    constexpr unsigned char white[4] = {255, 255, 255, 255};
    auto texture = opal::Texture::create(
        opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, 1, 1,
        opal::TextureDataFormat::Rgba, white, 1);
    texture->setFilterMode(opal::TextureFilterMode::Linear,
                           opal::TextureFilterMode::Linear);
    texture->setWrapMode(opal::TextureAxis::S, opal::TextureWrapMode::Repeat);
    texture->setWrapMode(opal::TextureAxis::T, opal::TextureWrapMode::Repeat);
    return texture;
}

bool mat4ApproximatelyEqual(const glm::mat4 &a, const glm::mat4 &b,
                            float epsilon) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::fabs(a[c][r] - b[c][r]) > epsilon) {
                return false;
            }
        }
    }
    return true;
}

uint64_t pathTracingObjectStateHash(CoreObject *object,
                                    const glm::mat4 &model) {
    uint64_t hash = 1469598103934665603ULL;
    auto append = [&hash](const void *data, size_t size) {
        const auto *bytes = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < size; ++i) {
            hash ^= bytes[i];
            hash *= 1099511628211ULL;
        }
    };
    const auto &material = object->material;
    append(&material.albedo, sizeof(material.albedo));
    append(&material.metallic, sizeof(material.metallic));
    append(&material.roughness, sizeof(material.roughness));
    append(&material.ao, sizeof(material.ao));
    append(&material.reflectivity, sizeof(material.reflectivity));
    append(&material.emissiveColor, sizeof(material.emissiveColor));
    append(&material.emissiveIntensity, sizeof(material.emissiveIntensity));
    append(&material.normalMapStrength, sizeof(material.normalMapStrength));
    append(&material.useNormalMap, sizeof(material.useNormalMap));
    append(&material.textureScale, sizeof(material.textureScale));
    append(&material.textureOffset, sizeof(material.textureOffset));
    append(&material.transmittance, sizeof(material.transmittance));
    append(&material.ior, sizeof(material.ior));
    append(&material.abbeNumber, sizeof(material.abbeNumber));
    append(&material.attenuationColor, sizeof(material.attenuationColor));
    append(&material.attenuationDistance, sizeof(material.attenuationDistance));
    append(&material.isVolume, sizeof(material.isVolume));
    append(&material.volumeDensity, sizeof(material.volumeDensity));
    append(&material.volumeAbsorptionColor,
           sizeof(material.volumeAbsorptionColor));
    append(&material.volumeAbsorptionStrength,
           sizeof(material.volumeAbsorptionStrength));
    append(&material.volumeScatteringColor,
           sizeof(material.volumeScatteringColor));
    append(&material.volumeScatteringStrength,
           sizeof(material.volumeScatteringStrength));
    append(&material.volumeAnisotropy, sizeof(material.volumeAnisotropy));
    append(&material.volumeEmissionColor, sizeof(material.volumeEmissionColor));
    append(&material.volumeEmissionStrength,
           sizeof(material.volumeEmissionStrength));
    append(&material.iridescenceFactor, sizeof(material.iridescenceFactor));
    append(&material.iridescenceIor, sizeof(material.iridescenceIor));
    append(&material.iridescenceThickness,
           sizeof(material.iridescenceThickness));
    append(&material.iridescenceAbbeNumber,
           sizeof(material.iridescenceAbbeNumber));
    append(&material.subsurfaceWeight, sizeof(material.subsurfaceWeight));
    append(&material.subsurfaceScale, sizeof(material.subsurfaceScale));
    append(&material.subsurfaceAnisotropy,
           sizeof(material.subsurfaceAnisotropy));
    append(&material.subsurfaceColor, sizeof(material.subsurfaceColor));
    append(&material.subsurfaceRadius, sizeof(material.subsurfaceRadius));
    append(&model, sizeof(model));
    const auto id = object->getId();
    append(&id, sizeof(id));
    const bool decal = object->isDecal();
    const float decalOffset = object->getDecalOffset();
    append(&decal, sizeof(decal));
    append(&decalOffset, sizeof(decalOffset));
    if (const auto *mesh = dynamic_cast<const ModelMesh *>(object)) {
        const auto &joints = mesh->getJointMatrices();
        append(joints.data(), joints.size() * sizeof(glm::mat4));
    }
    const size_t vertexCount = object->vertices.size();
    const size_t indexCount = object->indices.size();
    append(&vertexCount, sizeof(vertexCount));
    append(&indexCount, sizeof(indexCount));
    for (const auto &texture : object->textures) {
        const uintptr_t textureAddress =
            reinterpret_cast<uintptr_t>(texture.texture.get());
        append(&textureAddress, sizeof(textureAddress));
        append(&texture.type, sizeof(texture.type));
    }
    return hash;
}

int registerMaterialTextureSlot(
    const Texture &texture,
    std::vector<std::shared_ptr<opal::Texture>> &materialTextures,
    std::unordered_map<uint64_t, int> &slotByTexture) {
    if (texture.texture == nullptr) {
        return -1;
    }
    uint64_t key = static_cast<uint64_t>(
        reinterpret_cast<uintptr_t>(texture.texture.get()));
    auto it = slotByTexture.find(key);
    if (it != slotByTexture.end()) {
        return it->second;
    }
    if (materialTextures.size() >=
        static_cast<size_t>(kPathTracerMaxMaterialTextures)) {
        return -1;
    }
    int slot = static_cast<int>(materialTextures.size());
    materialTextures.push_back(texture.texture);
    slotByTexture[key] = slot;
    return slot;
}

int findTextureSlotForType(
    const std::vector<Texture> &textures, TextureType type,
    std::vector<std::shared_ptr<opal::Texture>> &materialTextures,
    std::unordered_map<uint64_t, int> &slotByTexture) {
    for (const auto &texture : textures) {
        if (texture.type == type) {
            return registerMaterialTextureSlot(texture, materialTextures,
                                               slotByTexture);
        }
    }
    return -1;
}

void collectPathTracingObject(Renderable *renderable,
                              std::unordered_set<CoreObject *> &seen,
                              std::vector<CoreObject *> &objects) {
    if (renderable == nullptr || renderable->editorOnly) {
        return;
    }
    if (auto *terrain = dynamic_cast<Terrain *>(renderable)) {
        for (const auto &mesh : terrain->getRayTracingMeshes()) {
            if (seen.insert(mesh.get()).second)
                objects.push_back(mesh.get());
        }
        if (terrain->rayTracingEnabled && std::ranges::any_of(terrain->getVegetation(),
                [](const auto &layer) { return layer.pathTracingDistance > 0.f; })) {
            for (const auto &mesh : terrain->prepareVegetation(Window::mainWindow->getCamera()->position))
                if (seen.insert(mesh.get()).second)
                    objects.push_back(mesh.get());
        }
        return;
    }
    if (auto *object = dynamic_cast<CoreObject *>(renderable)) {
        if (!object->isVisible ||
            (!object->canUseDeferredRendering() && !object->isDecal())) {
            return;
        }
        if (seen.insert(object).second) {
            objects.push_back(object);
        }
        return;
    }
    if (auto *compound = dynamic_cast<CompoundObject *>(renderable)) {
        for (auto *child : compound->objects) {
            collectPathTracingObject(child, seen, objects);
        }
        return;
    }
    if (auto *model = dynamic_cast<Model *>(renderable)) {
        const auto &meshes = static_cast<const Model *>(model)->getObjects();
        for (const auto &mesh : meshes) {
            CoreObject *object = mesh.get();
            if (object == nullptr || object->editorOnly || !object->isVisible ||
                (!model->canUseDeferredRendering() && !object->isDecal())) {
                continue;
            }
            object->material.useNormalMap = model->material.useNormalMap;
            object->material.normalMapStrength =
                model->material.normalMapStrength;
            object->useDeferredRendering = model->useDeferredRendering;
            if (seen.insert(object).second) {
                objects.push_back(object);
            }
        }
    }
}

void collectPathTracingObjectsFromQueue(
    const std::vector<Renderable *> &renderables,
    std::unordered_set<CoreObject *> &seen,
    std::vector<CoreObject *> &objects) {
    for (auto *renderable : renderables) {
        collectPathTracingObject(renderable, seen, objects);
    }
}

} // namespace

void photon::PathTracing::init() {
    if (Window::mainWindow == nullptr ||
        Window::mainWindow->device == nullptr ||
        !Window::mainWindow->device->supportsRayTracing()) {
        throw std::runtime_error(
            "Path tracing is unavailable on this graphics device");
    }
    materialTextures.clear();
    materialTextureBindings.clear();
    sceneBLAS.reset();
    sceneTLAS.reset();
    blasPrimitiveOffsets.reset();
    cachedBLASPrimitiveOffsets.clear();
    cachedObjects.clear();
    cachedSceneObjects.clear();
    cachedSceneObjectStateHashes.clear();
    cachedInstanceTransforms.clear();
    emissiveTriangles.reset();
    emissiveTriangleCount = 0;
    accelerationBuildFailed = false;
    lastError.clear();
    causticMapDirty = true;
    causticGeometryPresent = false;
    sceneHasVolumes = false;

    ComputeShader pathTracerShader =
        ComputeShader::fromDefaultShader(AtlasComputeShader::PathTracer);
    pathTracerShader.compile();
    computePathTracer = std::make_shared<ShaderProgram>();
    computePathTracer->computeShader = pathTracerShader;
    computePathTracer->compile();

    pathTracingPipeline = opal::Pipeline::create();
    pathTracingPipeline->setShaderProgram(computePathTracer->shader);
    pathTracingPipeline->setComputeThreadgroupSize(8, 8, 1);
    pathTracingPipeline->build();

#ifdef VULKAN
    auto createCausticPipeline = [&](const char *entry, const char *source) {
        auto shader = opal::Shader::createFromSource(
            source, opal::ShaderType::Compute, entry);
#else
    auto createCausticPipeline = [&](const char *entry) {
        auto shader = pathTracerShader.shader->forFunction(
            entry, opal::ShaderType::Compute);
#endif
        shader->compile();
        auto program = opal::ShaderProgram::create();
        program->attachShader(shader);
        program->link();
        auto pipeline = opal::Pipeline::create();
        pipeline->setShaderProgram(program);
        pipeline->setComputeThreadgroupSize(64, 1, 1);
        pipeline->build();
        return pipeline;
    };
#ifdef VULKAN
    causticClearPipeline =
        createCausticPipeline("clearCaustics", PATH_CAUSTIC_CLEAR);
    causticEmitPipeline =
        createCausticPipeline("emitCaustics", PATH_CAUSTIC_EMIT);
    lightBeamPipeline = createCausticPipeline("traceLightBeams", PATH_LIGHT_BEAMS);
#else
    causticClearPipeline = createCausticPipeline("clearCaustics");
    causticEmitPipeline = createCausticPipeline("emitCaustics");
#endif
    causticPhotons = opal::Buffer::create(opal::BufferUsage::ShaderReadWrite,
                                          kCausticPhotonCount * 48);
    causticSlots = opal::Buffer::create(
        opal::BufferUsage::ShaderReadWrite,
        kCausticBucketCount * kCausticBucketWords * sizeof(uint32_t));

    ComputeShader pathDenoiserShader =
        ComputeShader::fromDefaultShader(AtlasComputeShader::PathDenoiser);
    pathDenoiserShader.compile();
    computePathDenoiser = std::make_shared<ShaderProgram>();
    computePathDenoiser->computeShader = pathDenoiserShader;
    computePathDenoiser->compile();
    pathDenoisePipeline = opal::Pipeline::create();
    pathDenoisePipeline->setShaderProgram(computePathDenoiser->shader);
    pathDenoisePipeline->setComputeThreadgroupSize(8, 8, 1);
    pathDenoisePipeline->build();

    outputWidth = std::max(1, Window::mainWindow->viewportWidth);
    outputHeight = std::max(1, Window::mainWindow->viewportHeight);

    for (auto &texture : pathTracingHistoryTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba32F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingHistoryGuides) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingHistoryMoments) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba32F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : directReservoirSamples) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : directReservoirStats) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : denoiseTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingAovTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    historyReadIndex = 0;
    temporalReady = false;
    frameIndex = 0;
    interactiveFramesRemaining = 4;
    interactive = true;
}

void photon::PathTracing::resizeOutput(int width, int height) {
    const int newWidth = std::max(1, width);
    const int newHeight = std::max(1, height);
    if (newWidth == outputWidth && newHeight == outputHeight &&
        pathTracingHistoryTextures[0] != nullptr &&
        pathTracingHistoryTextures[1] != nullptr) {
        return;
    }

    outputWidth = newWidth;
    outputHeight = newHeight;
    for (auto &texture : pathTracingHistoryTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba32F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingHistoryGuides) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingHistoryMoments) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba32F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : directReservoirSamples) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : directReservoirStats) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : denoiseTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    for (auto &texture : pathTracingAovTextures) {
        texture = std::make_shared<Texture>(Texture::create(
            outputWidth, outputHeight, opal::TextureFormat::Rgba16F,
            opal::TextureDataFormat::Rgba, TextureType::Color));
    }
    historyReadIndex = 0;
    temporalReady = false;
    frameIndex = 0;
    interactiveFramesRemaining = 4;
    interactive = true;
}

void photon::PathTracing::configure(int samplesPerPixel, int bounceLimit,
                                    bool useDenoising, int historyFrames,
                                    uint32_t enabledFeatures, bool cinematic) {
    const int newSamples = std::clamp(samplesPerPixel, 1, cinematic ? 1048576 : 256);
    const int newBounces = std::clamp(bounceLimit, 1, cinematic ? 1024 : 16);
    const int newHistoryFrames = std::clamp(historyFrames, 1, 2048);
    if (cinematicMode == cinematic && raysPerPixel == newSamples && maxBounces == newBounces &&
        denoisingEnabled == useDenoising &&
        accumulationFrames == newHistoryFrames &&
        featureFlags == enabledFeatures) {
        return;
    }
    if (featureFlags != enabledFeatures || maxBounces != newBounces) {
        causticMapDirty = true;
    }
    cinematicMode = cinematic;
    raysPerPixel = newSamples;
    maxBounces = newBounces;
    denoisingEnabled = useDenoising;
    accumulationFrames = newHistoryFrames;
    featureFlags = enabledFeatures;
    resetAccumulation();
}

void photon::PathTracing::resetAccumulation() {
    accumulatedSamples = 0;
    temporalReady = false;
    frameIndex = 0;
    historyReadIndex = 0;
    interactiveFramesRemaining = 2;
    interactive = true;
}

bool photon::PathTracing::buildAccelerationStructure(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    struct alignas(kPathTracerVectorAlignment) MaterialData {
        float albedo[4];
        float metallic;
        float roughness;
        float ao;
        float emissiveIntensity;
        float emissiveColor[3];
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
        float textureScale[2];
        float textureOffset[2];

        float attenuationColor[3];
        float attenuationDistance;
        int isVolume;
        float volumeDensity;
        alignas(kPathTracerVectorAlignment) float volumeAbsorptionColor[3];
        float volumeAbsorptionStrength;
        alignas(kPathTracerVectorAlignment) float volumeScatteringColor[3];
        float volumeScatteringStrength;
        float volumeAnisotropy;
        alignas(kPathTracerVectorAlignment) float volumeEmissionColor[3];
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
        alignas(kPathTracerVectorAlignment) float subsurfaceColor[3];
        float _pad5;
        alignas(kPathTracerVectorAlignment) float subsurfaceRadius[3];
        float leafTransmission;
    };

    struct VertexData {
        alignas(kPathTracerVectorAlignment) float position[3];
        alignas(kPathTracerVectorAlignment) float normal[3];
        alignas(kPathTracerVectorAlignment) float uv[2];
        alignas(kPathTracerVectorAlignment) float tangent[3];
        alignas(kPathTracerVectorAlignment) float bitangent[3];
        alignas(kPathTracerVectorAlignment) float normalAndPbrUvOffset[4];
        alignas(kPathTracerVectorAlignment) float aoUvOffset[2];
    };

    struct EmissiveTriangleData {
        float p0[4];
        float p1[4];
        float p2[4];
        float normal[4];
        float emission[3];
        float area;
        float cdf;
        float selectionPdf;
        float _pad[2];
    };

    struct InstanceData {
        float model[16];
        float normalCol0[4];
        float normalCol1[4];
        float normalCol2[4];
    };

    static_assert(offsetof(MaterialData, isVolume) == 128);
#ifdef VULKAN
    static_assert(sizeof(MaterialData) == 288);
    static_assert(offsetof(MaterialData, volumeAbsorptionColor) == 144);
    static_assert(offsetof(MaterialData, volumeEmissionStrength) == 204);
    static_assert(offsetof(MaterialData, iridescenceFactor) == 212);
    static_assert(offsetof(MaterialData, subsurfaceWeight) == 228);
    static_assert(offsetof(MaterialData, subsurfaceColor) == 256);
    static_assert(offsetof(MaterialData, subsurfaceRadius) == 272);
    static_assert(sizeof(VertexData) == 112);
    static_assert(offsetof(VertexData, normalAndPbrUvOffset) == 80);
    static_assert(offsetof(VertexData, aoUvOffset) == 96);
    static_assert(offsetof(VertexData, normal) == 16);
    static_assert(offsetof(VertexData, uv) == 32);
    static_assert(offsetof(VertexData, tangent) == 48);
    static_assert(offsetof(VertexData, bitangent) == 64);
#else
    static_assert(sizeof(MaterialData) == 256);
    static_assert(offsetof(MaterialData, volumeAbsorptionColor) == 136);
    static_assert(offsetof(MaterialData, volumeEmissionStrength) == 184);
    static_assert(offsetof(MaterialData, iridescenceFactor) == 192);
    static_assert(offsetof(MaterialData, iridescenceIor) == 196);
    static_assert(offsetof(MaterialData, iridescenceThickness) == 200);
    static_assert(offsetof(MaterialData, iridescenceAbbeNumber) == 204);
    static_assert(offsetof(MaterialData, subsurfaceWeight) == 208);
    static_assert(offsetof(MaterialData, subsurfaceColor) == 224);
    static_assert(offsetof(MaterialData, subsurfaceRadius) == 240);
    static_assert(sizeof(VertexData) == 80);
    static_assert(offsetof(VertexData, normalAndPbrUvOffset) == 56);
    static_assert(offsetof(VertexData, aoUvOffset) == 72);
#endif
    static_assert(sizeof(EmissiveTriangleData) == 96);
    static_assert(sizeof(InstanceData) == 112);

    std::vector<CoreObject *> pathTracingObjects;
    std::unordered_set<CoreObject *> seenPathObjects;
    if (Window::mainWindow != nullptr) {
        collectPathTracingObjectsFromQueue(Window::mainWindow->renderables,
                                           seenPathObjects, pathTracingObjects);
        collectPathTracingObjectsFromQueue(Window::mainWindow->firstRenderables,
                                           seenPathObjects, pathTracingObjects);
    }
    std::vector<uint64_t> sceneObjectStateHashes;
    sceneObjectStateHashes.reserve(pathTracingObjects.size());
    const auto cameraPosition = Window::mainWindow->getCamera()->position.toGlm();
    const glm::vec2 anchor = glm::round(glm::vec2(cameraPosition.x, cameraPosition.z) / 4.f) * 4.f;
    for (auto *object : pathTracingObjects) {
        auto key = object->model;
        uint64_t revision = 0;
        if (object->terrainInstancesCurrent.has_value()) {
            key[3] = glm::vec4(anchor, object->instancePathDistance, 1.f);
            if (object->instancePathDistance > 0.f)
                revision = object->getInstanceRevision();
        }
        sceneObjectStateHashes.push_back(pathTracingObjectStateHash(object, key) ^ revision);
    }

    bool needsRebuild = cachedSceneObjects != pathTracingObjects ||
                        cachedSceneObjectStateHashes != sceneObjectStateHashes;
    if (!needsRebuild && accelerationBuildFailed) {
        return false;
    }
    if (needsRebuild) {
        accelerationBuildFailed = false;
    }
    if (needsRebuild) {
        cachedObjects.clear();
        cachedObjects.reserve(pathTracingObjects.size());
        cachedInstanceTransforms.clear();
        for (auto *object : pathTracingObjects) {
            if (object == nullptr ||
                (!object->canUseDeferredRendering() && !object->isDecal()) ||
                object->vertices.size() < 3 || object->indices.size() < 3) {
                continue;
            }
            if (object->indices.size() % 3 != 0 ||
                std::ranges::any_of(object->indices, [&](uint32_t index) {
                    return index >= object->vertices.size();
                })) {
                continue;
            }
            if (object->terrainInstancesCurrent.has_value()) {
                const float range = object->instancePathDistance;
                if (range <= 0.f)
                    continue;
                for (const auto &instance : object->instances) {
                    const glm::vec2 offset = glm::vec2(instance.position.x, instance.position.z) - anchor;
                    if (glm::dot(offset, offset) > range * range)
                        continue;
                    cachedObjects.push_back(object);
                    cachedInstanceTransforms.push_back(instance.getModelMatrix());
                }
            } else {
                cachedObjects.push_back(object);
                cachedInstanceTransforms.push_back(object->model);
            }
        }
        cachedSceneObjects = pathTracingObjects;
        cachedSceneObjectStateHashes = std::move(sceneObjectStateHashes);
    }
    const auto &traceableObjects = cachedObjects;
    if (traceableObjects.empty()) {
#ifdef VULKAN
        if (pathTracingObjects.empty()) {
            if (!needsRebuild && sceneTLAS != nullptr && sceneTLAS->isBuilt) {
                lastError.clear();
                return true;
            }
            const MaterialData emptyMaterial{};
            const VertexData emptyVertex{};
            const EmissiveTriangleData emptyEmission{};
            const uint32_t emptyIndex = 0;
            const InstanceData emptyInstance{};
            materialBuffer = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyMaterial), &emptyMaterial);
            globalVertices = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyVertex), &emptyVertex);
            globalIndices = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyIndex), &emptyIndex);
            meshInfo = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyIndex), &emptyIndex);
            blasPrimitiveOffsets = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyIndex), &emptyIndex);
            instanceDataBuffer = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyInstance), &emptyInstance);
            emissiveTriangles = opal::Buffer::create(opal::BufferUsage::ShaderRead,
                sizeof(emptyEmission), &emptyEmission);
            sceneBLAS.reset();
            sceneTLAS = commandBuffer->buildAccelerationStructures({}, {});
            cachedInstanceTransforms.clear();
            cachedBLASPrimitiveOffsets.clear();
            materialTextures.clear();
            materialTextureBindings.clear();
            emissiveTriangleCount = 0;
            causticGeometryPresent = false;
            sceneHasVolumes = false;
            causticMapDirty = true;
            temporalReady = false;
            frameIndex = 0;
            accelerationBuildFailed = false;
            lastError.clear();
            return true;
        }
#endif
        lastError = pathTracingObjects.empty()
                        ? "No renderable scene geometry was found"
                        : "Scene geometry is not valid for path tracing";
        sceneBLAS.reset();
        accelerationBuildFailed = true;
        return false;
    }
    std::vector<MaterialData> materialData;

    std::vector<uint32_t> allIndices;
    std::vector<uint32_t> primitiveObjects;
    std::vector<EmissiveTriangleData> emissiveTriangleData;

    int objectID = 0;
    if (needsRebuild) {
        causticMapDirty = true;
        causticGeometryPresent = false;
        sceneHasVolumes = false;
        glm::vec3 causticMinimum(1e30f);
        glm::vec3 causticMaximum(-1e30f);
        glm::vec3 sceneMinimum(1e30f);
        glm::vec3 sceneMaximum(-1e30f);
        sceneBLAS.reset();
        cachedBLASPrimitiveOffsets.clear();
        materialTextures.clear();
        std::unordered_map<uint64_t, int> textureSlots;
        struct ObjectOffsets {
            size_t vertex;
            size_t index;
        };
        struct GeometryBounds {
            glm::vec3 minimum{1e30f};
            glm::vec3 maximum{-1e30f};
            glm::vec3 causticMinimum{1e30f};
            glm::vec3 causticMaximum{-1e30f};
            bool hasCaustics = false;
        };
        std::vector<ObjectOffsets> offsets;
        offsets.reserve(traceableObjects.size() + 1);
        std::vector<size_t> chunkStarts{0};
        size_t totalVertexCount = 0;
        size_t totalIndexCount = 0;
        size_t chunkIndexStart = 0;
        for (size_t i = 0; i < traceableObjects.size(); ++i) {
            const auto &object = *traceableObjects[i];
            const size_t chunkIndexCount = totalIndexCount - chunkIndexStart;
            if (chunkIndexCount != 0 &&
                (chunkIndexCount + object.indices.size()) / 3 >
                    kPathTracerMaxPrimitivesPerGeometry) {
                chunkStarts.push_back(i);
                chunkIndexStart = totalIndexCount;
            }
            offsets.push_back({totalVertexCount, totalIndexCount});
            totalVertexCount += object.vertices.size();
            totalIndexCount += object.indices.size();
        }
        offsets.push_back({totalVertexCount, totalIndexCount});
        if (totalVertexCount > UINT32_MAX || totalIndexCount > UINT32_MAX) {
            lastError = "Path tracing geometry exceeds the 32-bit index range";
            accelerationBuildFailed = true;
            return false;
        }
        chunkStarts.push_back(traceableObjects.size());

        const size_t chunkCount = chunkStarts.size() - 1;
        auto allVertices =
            std::make_unique_for_overwrite<VertexData[]>(totalVertexCount);
        allIndices.resize(totalIndexCount);
        primitiveObjects.resize(totalIndexCount / 3);
        materialData.reserve(traceableObjects.size());
        std::vector<std::vector<float>> accelerationPositionChunks(chunkCount);
        std::vector<std::vector<uint32_t>> accelerationIndexChunks(chunkCount);
        cachedBLASPrimitiveOffsets.resize(chunkCount);
        auto &workers = atlas::detail::Workers::shared();
        workers.parallelFor(chunkCount, 1, [&](size_t chunk) {
            const auto start = offsets[chunkStarts[chunk]];
            const auto end = offsets[chunkStarts[chunk + 1]];
            accelerationPositionChunks[chunk].resize((end.vertex - start.vertex) * 3);
            accelerationIndexChunks[chunk].resize(end.index - start.index);
            cachedBLASPrimitiveOffsets[chunk] = static_cast<uint32_t>(start.index / 3);
        });

        struct GeometryTask {
            size_t chunk;
            size_t object;
            size_t firstVertex;
            size_t firstIndex;
        };
        constexpr size_t verticesPerTask = 65536;
        constexpr size_t indicesPerTask = 65536 * 3;
        std::vector<GeometryTask> tasks;
        for (size_t chunk = 0; chunk < chunkCount; ++chunk) {
            for (size_t object = chunkStarts[chunk]; object < chunkStarts[chunk + 1];
                 ++object) {
                const auto &geometry = *traceableObjects[object];
                for (size_t vertex = 0, index = 0;
                     vertex < geometry.vertices.size() || index < geometry.indices.size();
                     vertex += verticesPerTask, index += indicesPerTask) {
                    tasks.push_back({chunk, object, vertex, index});
                }
            }
        }
        std::vector<GeometryBounds> taskBounds(tasks.size());
        workers.parallelFor(tasks.size(), 1, [&](size_t taskIndex) {
            const auto &task = tasks[taskIndex];
            const auto objectIndex = task.object;
            const auto start = offsets[chunkStarts[task.chunk]];
            auto &positions = accelerationPositionChunks[task.chunk];
            auto &indices = accelerationIndexChunks[task.chunk];
            auto &bounds = taskBounds[taskIndex];
            const auto *object = traceableObjects[objectIndex];
            const auto &objectVertices = object->vertices;
            const auto &objectIndices = object->indices;
            const auto offset = offsets[objectIndex];
            const auto chunkVertex = offset.vertex - start.vertex;
            const auto chunkIndex = offset.index - start.index;
            const auto *mesh = dynamic_cast<const ModelMesh *>(object);
            const bool skinned =
                mesh != nullptr && !mesh->getJointMatrices().empty();
            const auto &material = object->material;
            const float decalOffset = object->isDecal() ? object->getDecalOffset() : 0.0f;
            glm::mat3 decalNormalTransform(0.0f);
            if (decalOffset > 0.0f) {
                const glm::mat3 linear(cachedInstanceTransforms[objectIndex]);
                if (std::abs(glm::determinant(linear)) > 1e-8f)
                    decalNormalTransform = glm::transpose(glm::inverse(linear));
            }
            const bool canCastCaustics =
                !object->isDecal() && material.roughness < 0.25f &&
                (material.transmittance > 0.001f || material.metallic > 0.001f);
            bounds.hasCaustics = canCastCaustics && task.firstVertex < objectVertices.size();

            const size_t vertexEnd = std::min(task.firstVertex + verticesPerTask,
                                              objectVertices.size());
            for (size_t vertex = task.firstVertex; vertex < vertexEnd; ++vertex) {
                const auto &v = objectVertices[vertex];
                glm::vec4 localPosition(v.position.toGlm(), 1.0f);
                glm::vec3 normal = v.normal.toGlm();
                glm::vec3 tangent = v.tangent.toGlm();
                glm::vec3 bitangent = v.bitangent.toGlm();
                if (skinned) {
                    const glm::mat4 pose = mesh->posedTransform(v);
                    const glm::mat3 linear(pose);
                    localPosition = pose * localPosition;
                    tangent = linear * tangent;
                    bitangent = linear * bitangent;
                    const float determinant = glm::determinant(linear);
                    if (std::abs(determinant) > 1e-8f)
                        normal = glm::transpose(glm::inverse(linear)) * normal;
                }
                glm::vec3 worldPosition(cachedInstanceTransforms[objectIndex] * localPosition);
                if (decalOffset > 0.0f) {
                    const glm::vec3 decalNormal = decalNormalTransform * normal;
                    const float length = glm::length(decalNormal);
                    if (length > 1e-5f && std::isfinite(length))
                        worldPosition += decalNormal * (decalOffset / length);
                }
                bounds.minimum = glm::min(bounds.minimum, worldPosition);
                bounds.maximum = glm::max(bounds.maximum, worldPosition);
                if (canCastCaustics) {
                    bounds.causticMinimum =
                        glm::min(bounds.causticMinimum, worldPosition);
                    bounds.causticMaximum =
                        glm::max(bounds.causticMaximum, worldPosition);
                }
                const size_t positionOffset = 3 * (chunkVertex + vertex);
                positions[positionOffset] = worldPosition.x;
                positions[positionOffset + 1] = worldPosition.y;
                positions[positionOffset + 2] = worldPosition.z;

                VertexData vd{};
                vd.position[0] = worldPosition.x;
                vd.position[1] = worldPosition.y;
                vd.position[2] = worldPosition.z;
                vd.normal[0] = normal.x;
                vd.normal[1] = normal.y;
                vd.normal[2] = normal.z;
                vd.uv[0] = v.textureCoordinate[0];
                vd.uv[1] = v.textureCoordinate[1];
                vd.tangent[0] = tangent.x;
                vd.tangent[1] = tangent.y;
                vd.tangent[2] = tangent.z;
                vd.bitangent[0] = bitangent.x;
                vd.bitangent[1] = bitangent.y;
                vd.bitangent[2] = bitangent.z;
                std::memcpy(vd.normalAndPbrUvOffset,
                            glm::value_ptr(v.normalAndPbrUvOffset),
                            sizeof(vd.normalAndPbrUvOffset));
                std::memcpy(vd.aoUvOffset, glm::value_ptr(v.aoUvOffset),
                            sizeof(vd.aoUvOffset));
                allVertices[offset.vertex + vertex] = vd;
            }
            const size_t indexEnd = std::min(task.firstIndex + indicesPerTask,
                                             objectIndices.size());
            for (size_t i = task.firstIndex; i < indexEnd; ++i) {
                const auto index = objectIndices[i];
                allIndices[offset.index + i] =
                    static_cast<uint32_t>(offset.vertex + index);
                indices[chunkIndex + i] =
                    static_cast<uint32_t>(chunkVertex + index);
            }
            if (task.firstIndex < indexEnd) {
                std::fill_n(primitiveObjects.begin() +
                                (offset.index + task.firstIndex) / 3,
                            (indexEnd - task.firstIndex) / 3,
                            static_cast<uint32_t>(objectIndex));
            }
        });

        for (const auto &bounds : taskBounds) {
            sceneMinimum = glm::min(sceneMinimum, bounds.minimum);
            sceneMaximum = glm::max(sceneMaximum, bounds.maximum);
            if (bounds.hasCaustics) {
                causticGeometryPresent = true;
                causticMinimum = glm::min(causticMinimum, bounds.causticMinimum);
                causticMaximum = glm::max(causticMaximum, bounds.causticMaximum);
            }
        }

        for (auto *object : traceableObjects) {
            const auto &objectIndices = object->indices;
            const size_t objectPrimitiveCount = objectIndices.size() / 3;
            const auto vertexOffset = static_cast<uint32_t>(offsets[objectID].vertex);

            MaterialData data{};
            data.albedo[0] = object->material.albedo.r;
            data.albedo[1] = object->material.albedo.g;
            data.albedo[2] = object->material.albedo.b;
            data.albedo[3] = object->material.albedo.a;
            data.metallic = object->material.metallic;
            data.roughness = object->material.roughness;
            data.ao = object->material.ao;
            data.emissiveIntensity = object->material.emissiveIntensity;
            data.emissiveColor[0] = object->material.emissiveColor.r;
            data.emissiveColor[1] = object->material.emissiveColor.g;
            data.emissiveColor[2] = object->material.emissiveColor.b;
            data.ior = object->material.ior;
            data.transmittance = object->material.transmittance;
            data.reflectivity = object->material.reflectivity;
            data.isDecal = object->isDecal() ? 1.0f : 0.0f;
            data.textureScale[0] = object->material.textureScale[0];
            data.textureScale[1] = object->material.textureScale[1];
            data.textureOffset[0] = object->material.textureOffset[0];
            data.textureOffset[1] = object->material.textureOffset[1];
            const bool useNormalMap =
                object->material.useNormalMap && sampleNormalMaps;
            const float normalStrength = std::max(
                0.0f, object->material.normalMapStrength * normalMapStrength);
            data._pad0 = normalStrength;
            data.albedoTextureIndex =
                findTextureSlotForType(object->textures, TextureType::Color,
                                       materialTextures, textureSlots);
            int normalTextureIndex = -1;
            if (useNormalMap && normalStrength > 0.0f) {
                normalTextureIndex = findTextureSlotForType(
                    object->textures, TextureType::Normal, materialTextures,
                    textureSlots);
            }
            data.normalTextureIndex = normalTextureIndex;
            const int pbrPackTextureIndex =
                findTextureSlotForType(object->textures, TextureType::PBRPack,
                                       materialTextures, textureSlots);
            data.metallicTextureIndex =
                pbrPackTextureIndex >= 0
                    ? pbrPackTextureIndex
                    : findTextureSlotForType(object->textures,
                                             TextureType::Metallic,
                                             materialTextures, textureSlots);
            data.roughnessTextureIndex =
                pbrPackTextureIndex >= 0
                    ? pbrPackTextureIndex
                    : findTextureSlotForType(object->textures,
                                             TextureType::Roughness,
                                             materialTextures, textureSlots);
            data.aoTextureIndex =
                findTextureSlotForType(object->textures, TextureType::AO,
                                       materialTextures, textureSlots);
            if (data.aoTextureIndex < 0) {
                data.aoTextureIndex = pbrPackTextureIndex;
            }
            data.opacityTextureIndex =
                findTextureSlotForType(object->textures, TextureType::Opacity,
                                       materialTextures, textureSlots);
            data.useNormalMap = useNormalMap ? 1 : 0;
            data.abbeNumber = object->material.ior > 0.0f
                                  ? object->material.abbeNumber
                                  : 0.0f;
            data.attenuationColor[0] = object->material.attenuationColor.r;
            data.attenuationColor[1] = object->material.attenuationColor.g;
            data.attenuationColor[2] = object->material.attenuationColor.b;
            data.attenuationDistance = object->material.attenuationDistance;
            data.isVolume = object->material.isVolume ? 1 : 0;
            data.volumeDensity = object->material.volumeDensity;
            data.volumeAbsorptionColor[0] =
                object->material.volumeAbsorptionColor.r;
            data.volumeAbsorptionColor[1] =
                object->material.volumeAbsorptionColor.g;
            data.volumeAbsorptionColor[2] =
                object->material.volumeAbsorptionColor.b;
            data.volumeAbsorptionStrength =
                object->material.volumeAbsorptionStrength;
            data.volumeScatteringColor[0] =
                object->material.volumeScatteringColor.r;
            data.volumeScatteringColor[1] =
                object->material.volumeScatteringColor.g;
            data.volumeScatteringColor[2] =
                object->material.volumeScatteringColor.b;
            data.volumeScatteringStrength =
                object->material.volumeScatteringStrength;
            data.volumeAnisotropy = object->material.volumeAnisotropy;
            data.volumeEmissionColor[0] =
                object->material.volumeEmissionColor.r;
            data.volumeEmissionColor[1] =
                object->material.volumeEmissionColor.g;
            data.volumeEmissionColor[2] =
                object->material.volumeEmissionColor.b;
            data.volumeEmissionStrength =
                object->material.volumeEmissionStrength;
            data._pad3 = 0.0f;
            data.iridescenceFactor = object->material.iridescenceFactor;
            data.iridescenceIor = object->material.iridescenceIor;
            data.iridescenceThickness = object->material.iridescenceThickness;
            data.iridescenceAbbeNumber = object->material.iridescenceAbbeNumber;
            data.subsurfaceWeight = object->material.subsurfaceWeight;
            data.subsurfaceScale = object->material.subsurfaceScale;
            data.subsurfaceAnisotropy = object->material.subsurfaceAnisotropy;
            data._pad4 = 0.0f;
            data.subsurfaceColor[0] = object->material.subsurfaceColor.r;
            data.subsurfaceColor[1] = object->material.subsurfaceColor.g;
            data.subsurfaceColor[2] = object->material.subsurfaceColor.b;
            data._pad5 = 0.0f;
            data.subsurfaceRadius[0] = object->material.subsurfaceRadius.r;
            data.subsurfaceRadius[1] = object->material.subsurfaceRadius.g;
            data.subsurfaceRadius[2] = object->material.subsurfaceRadius.b;
            data.leafTransmission = object->terrainInstancesCurrent.has_value() &&
                                            object->varyFoliageColor &&
                                            object->material.alphaCutoff >= 0.0f
                                        ? 1.0f
                                        : 0.0f;
            materialData.push_back(data);
            sceneHasVolumes |= data.isVolume != 0;

#ifdef METAL
            const glm::vec3 emission =
                glm::vec3(data.emissiveColor[0], data.emissiveColor[1],
                          data.emissiveColor[2]) *
                std::max(data.emissiveIntensity, 0.0f);
            const float emissionLuminance =
                glm::dot(emission, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            if (!object->isDecal() && emissionLuminance > 0.0001f) {
                for (size_t primitive = 0; primitive < objectPrimitiveCount;
                     ++primitive) {
                    const uint32_t i0 =
                        vertexOffset + objectIndices[primitive * 3 + 0];
                    const uint32_t i1 =
                        vertexOffset + objectIndices[primitive * 3 + 1];
                    const uint32_t i2 =
                        vertexOffset + objectIndices[primitive * 3 + 2];
                    const glm::vec3 p0(allVertices[i0].position[0],
                                       allVertices[i0].position[1],
                                       allVertices[i0].position[2]);
                    const glm::vec3 p1(allVertices[i1].position[0],
                                       allVertices[i1].position[1],
                                       allVertices[i1].position[2]);
                    const glm::vec3 p2(allVertices[i2].position[0],
                                       allVertices[i2].position[1],
                                       allVertices[i2].position[2]);
                    const glm::vec3 crossValue = glm::cross(p1 - p0, p2 - p0);
                    const float twiceArea = glm::length(crossValue);
                    if (twiceArea <= 0.000001f) {
                        continue;
                    }
                    EmissiveTriangleData triangle{};
                    const glm::vec3 normal = crossValue / twiceArea;
                    for (int axis = 0; axis < 3; ++axis) {
                        triangle.p0[axis] = p0[axis];
                        triangle.p1[axis] = p1[axis];
                        triangle.p2[axis] = p2[axis];
                        triangle.normal[axis] = normal[axis];
                        triangle.emission[axis] = emission[axis];
                    }
                    triangle.p0[3] = 1.0f;
                    triangle.p1[3] = 1.0f;
                    triangle.p2[3] = 1.0f;
                    triangle.area = twiceArea * 0.5f;
                    triangle.selectionPdf = triangle.area * emissionLuminance;
                    emissiveTriangleData.push_back(triangle);
                }
            }
#endif

            objectID++;
        }

        if (causticGeometryPresent) {
            causticBounds = glm::vec4(
                (causticMinimum + causticMaximum) * 0.5f,
                std::max(glm::length(causticMaximum - causticMinimum) * 0.505f,
                         0.01f));
            causticRadius = std::clamp(causticBounds.w * 0.04f, 0.02f, 0.2f);
            causticLaunchDistance =
                glm::length(sceneMaximum - sceneMinimum) + 0.01f;
        }

        float totalEmissiveWeight = 0.0f;
        for (const auto &triangle : emissiveTriangleData) {
            totalEmissiveWeight += triangle.selectionPdf;
        }
        float cumulativeWeight = 0.0f;
        if (totalEmissiveWeight > 0.0f) {
            for (auto &triangle : emissiveTriangleData) {
                triangle.selectionPdf /= totalEmissiveWeight;
                cumulativeWeight += triangle.selectionPdf;
                triangle.cdf = cumulativeWeight;
            }
            emissiveTriangleData.back().cdf = 1.0f;
        }
        emissiveTriangleCount = static_cast<int>(emissiveTriangleData.size());
        if (emissiveTriangleData.empty()) {
            emissiveTriangleData.push_back({});
        }

        if (primitiveObjects.empty() ||
            primitiveObjects.size() != allIndices.size() / 3) {
            lastError = "Path tracing triangle metadata is inconsistent";
            sceneBLAS.reset();
            accelerationBuildFailed = true;
            return false;
        }
        if (accelerationPositionChunks.empty() ||
            cachedBLASPrimitiveOffsets.size() !=
                accelerationPositionChunks.size()) {
            lastError = "Path tracing acceleration chunks are inconsistent";
            sceneBLAS.reset();
            accelerationBuildFailed = true;
            return false;
        }
        sceneBLAS = opal::PrimitiveAccelerationStructure::create(
            accelerationPositionChunks, accelerationIndexChunks);
        if (sceneBLAS == nullptr) {
            lastError = "Failed to allocate the scene acceleration structure";
            accelerationBuildFailed = true;
            return false;
        }

        materialBuffer = opal::Buffer::create(
            opal::BufferUsage::ShaderRead,
            materialData.size() * sizeof(MaterialData), materialData.data());

        globalVertices = opal::Buffer::create(
            opal::BufferUsage::ShaderRead,
            totalVertexCount * sizeof(VertexData), allVertices.get());

        globalIndices = opal::Buffer::create(
            opal::BufferUsage::ShaderRead, allIndices.size() * sizeof(uint32_t),
            allIndices.data());

        meshInfo =
            opal::Buffer::create(opal::BufferUsage::ShaderRead,
                                 primitiveObjects.size() * sizeof(uint32_t),
                                 primitiveObjects.data());
        blasPrimitiveOffsets = opal::Buffer::create(
            opal::BufferUsage::ShaderRead,
            cachedBLASPrimitiveOffsets.size() * sizeof(uint32_t),
            cachedBLASPrimitiveOffsets.data());
        emissiveTriangles = opal::Buffer::create(
            opal::BufferUsage::ShaderRead,
            emissiveTriangleData.size() * sizeof(EmissiveTriangleData),
            emissiveTriangleData.data());
        if (materialBuffer == nullptr || globalVertices == nullptr ||
            globalIndices == nullptr || meshInfo == nullptr ||
            blasPrimitiveOffsets == nullptr || emissiveTriangles == nullptr) {
            lastError = "Failed to allocate path tracing scene buffers";
            sceneBLAS.reset();
            accelerationBuildFailed = true;
            return false;
        }
        if (fallbackMaterialTexture == nullptr) {
            fallbackMaterialTexture = createFallbackMaterialTexture();
        }
        materialTextureBindings = materialTextures;
        materialTextureBindings.resize(kPathTracerMaxMaterialTextures,
                                       fallbackMaterialTexture);
        temporalReady = false;
        frameIndex = 0;
    }

    if (!needsRebuild) {
        if (sceneBLAS != nullptr && sceneBLAS->isBuilt) {
            accelerationBuildFailed = false;
            return true;
        }
        lastError = "The scene acceleration structure is unavailable";
        accelerationBuildFailed = true;
        return false;
    }

    std::vector<InstanceData> instanceData(traceableObjects.size());

    for (size_t objectIndex = 0; objectIndex < traceableObjects.size();
         ++objectIndex) {
        InstanceData d{};
        const glm::mat4 &m = cachedInstanceTransforms[objectIndex];
        memcpy(d.model, &m[0][0], sizeof(float) * 16);
        glm::mat3 linear = glm::mat3(m);
        glm::mat3 normalMatrix(1.0f);
        float det = glm::determinant(linear);
        if (std::fabs(det) > 0.000001f) {
            normalMatrix = glm::transpose(glm::inverse(linear));
        }
        d.normalCol0[0] = normalMatrix[0][0];
        d.normalCol0[1] = normalMatrix[0][1];
        d.normalCol0[2] = normalMatrix[0][2];
        d.normalCol0[3] = 0.0f;
        d.normalCol1[0] = normalMatrix[1][0];
        d.normalCol1[1] = normalMatrix[1][1];
        d.normalCol1[2] = normalMatrix[1][2];
        d.normalCol1[3] = 0.0f;
        d.normalCol2[0] = normalMatrix[2][0];
        d.normalCol2[1] = normalMatrix[2][1];
        d.normalCol2[2] = normalMatrix[2][2];
        d.normalCol2[3] = 0.0f;
        instanceData[objectIndex] = d;
    }

    instanceDataBuffer = opal::Buffer::create(
        opal::BufferUsage::ShaderRead,
        instanceData.size() * sizeof(InstanceData), instanceData.data());
    if (instanceDataBuffer == nullptr || sceneBLAS == nullptr) {
        sceneBLAS.reset();
        lastError = "Failed to allocate the scene acceleration structure";
        accelerationBuildFailed = true;
        return false;
    }
#ifdef VULKAN
    opal::AccelerationStructureInstance accelerationInstance{};
    accelerationInstance.blas = sceneBLAS;
    accelerationInstance.transform = glm::mat4(1.0f);
    accelerationInstance.instanceId = 0;
    accelerationInstance.mask = 0xFF;
    accelerationInstance.cullDisable = true;
    sceneTLAS = commandBuffer->buildAccelerationStructures(
        {sceneBLAS}, {accelerationInstance});
#else
    commandBuffer->buildPrimitiveAccelerationStructure(sceneBLAS);
#endif
    temporalReady = false;
    frameIndex = 0;
    if (!sceneBLAS->isBuilt
#ifdef VULKAN
        || sceneTLAS == nullptr || !sceneTLAS->isBuilt
#endif
    ) {
        lastError = "The scene acceleration structure is unavailable";
        accelerationBuildFailed = true;
        return false;
    }
    accelerationBuildFailed = false;
    return true;
}

bool photon::PathTracing::createLightBuffers() {
    struct PointLightData {
        float position[3];
        float intensity;
        float color[3];
        float range;
    };

    struct alignas(kPathTracerVectorAlignment) SpotLightData {
        float position[3];
        float intensity;

        float direction[3];
        float innerCos;

        float color[3];
        float outerCos;

        float range;
        float _pad0[kPathTracerVectorAlignment == 16 ? 7 : 3];
    };

    struct alignas(kPathTracerVectorAlignment) AreaLightData {
        float position[3];
        float intensity;

        float right[3];
        float halfWidth;

        float up[3];
        float halfHeight;

        float color[3];
        float twoSided;
        float emissionCos;
        float _pad[kPathTracerVectorAlignment == 16 ? 7 : 3];
    };

    static_assert(sizeof(PointLightData) == 32);
#ifdef VULKAN
    static_assert(sizeof(SpotLightData) == 80);
    static_assert(sizeof(AreaLightData) == 96);
#else
    static_assert(sizeof(SpotLightData) == 64);
    static_assert(sizeof(AreaLightData) == 80);
#endif

    std::vector<PointLightData> pointLightData;
    std::vector<SpotLightData> spotLightData;
    std::vector<AreaLightData> areaLightData;

    Scene *scene = (Window::mainWindow != nullptr)
                       ? Window::mainWindow->getCurrentScene()
                       : nullptr;

    if (scene != nullptr) {
        for (auto *light : scene->getPointLights()) {
            if (light == nullptr) {
                continue;
            }
            PointLightData data{};
            data.position[0] = light->position.x;
            data.position[1] = light->position.y;
            data.position[2] = light->position.z;
            data.intensity = light->intensity;
            data.color[0] = light->color.r;
            data.color[1] = light->color.g;
            data.color[2] = light->color.b;
            data.range = light->distance;
            pointLightData.push_back(data);
        }

        for (auto *light : scene->getSpotlights()) {
            if (light == nullptr) {
                continue;
            }
            SpotLightData data{};
            data.position[0] = light->position.x;
            data.position[1] = light->position.y;
            data.position[2] = light->position.z;
            data.intensity = light->intensity;
            data.direction[0] = light->direction.x;
            data.direction[1] = light->direction.y;
            data.direction[2] = light->direction.z;
            data.innerCos = std::clamp(light->cutOff, -1.0f, 1.0f);
            data.color[0] = light->color.r;
            data.color[1] = light->color.g;
            data.color[2] = light->color.b;
            data.outerCos =
                std::clamp(light->outerCutoff, -1.0f, data.innerCos);
            data.range = light->range;
            spotLightData.push_back(data);
        }

        for (auto *light : scene->getAreaLights()) {
            if (light == nullptr) {
                continue;
            }
            AreaLightData data{};
            data.position[0] = light->position.x;
            data.position[1] = light->position.y;
            data.position[2] = light->position.z;
            data.intensity = light->intensity;
            data.right[0] = light->right.x;
            data.right[1] = light->right.y;
            data.right[2] = light->right.z;
            data.halfWidth = light->size.width * 0.5f;
            data.up[0] = light->up.x;
            data.up[1] = light->up.y;
            data.up[2] = light->up.z;
            data.halfHeight = light->size.height * 0.5f;
            data.color[0] = light->color.r;
            data.color[1] = light->color.g;
            data.color[2] = light->color.b;
            data.twoSided = light->castsBothSides ? 1.0f : 0.0f;
            data.emissionCos =
                std::cos(glm::radians(std::clamp(light->angle, 0.1f, 90.0f)));
            areaLightData.push_back(data);
        }
    }

    if (pointLightData.empty()) {
        pointLightData.push_back(PointLightData{});
    }
    if (spotLightData.empty()) {
        spotLightData.push_back(SpotLightData{});
    }
    if (areaLightData.empty()) {
        areaLightData.push_back(AreaLightData{});
    }
    uint64_t lightHash = 1469598103934665603ULL;
    auto hashBytes = [&lightHash](const void *data, size_t size) {
        const auto *bytes = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < size; ++i) {
            lightHash ^= bytes[i];
            lightHash *= 1099511628211ULL;
        }
    };
    hashBytes(pointLightData.data(),
              pointLightData.size() * sizeof(PointLightData));
    hashBytes(spotLightData.data(),
              spotLightData.size() * sizeof(SpotLightData));
    hashBytes(areaLightData.data(),
              areaLightData.size() * sizeof(AreaLightData));
    if (cachedLightHash == lightHash && pointLights != nullptr &&
        spotLights != nullptr && areaLights != nullptr) {
        return false;
    }
    cachedLightHash = lightHash;
    this->pointLights = opal::Buffer::create(
        opal::BufferUsage::ShaderRead,
        pointLightData.size() * sizeof(PointLightData), pointLightData.data());
    this->spotLights = opal::Buffer::create(
        opal::BufferUsage::ShaderRead,
        spotLightData.size() * sizeof(SpotLightData), spotLightData.data());
    this->areaLights = opal::Buffer::create(
        opal::BufferUsage::ShaderRead,
        areaLightData.size() * sizeof(AreaLightData), areaLightData.data());
    return true;
}

bool photon::PathTracing::render(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer,
    const std::shared_ptr<opal::Texture> &output,
    const std::shared_ptr<opal::Texture> &brightOutput) {

    auto fail = [&](const std::string &message) {
        if (lastError != message) {
            atlas_error("Path tracing: " + message);
        }
        lastError = message;
        temporalReady = false;
        frameIndex = 0;
        return false;
    };

    if (commandBuffer == nullptr || output == nullptr ||
        brightOutput == nullptr) {
        return fail("The render target or command buffer is unavailable");
    }
    if (Window::mainWindow == nullptr ||
        Window::mainWindow->getCamera() == nullptr) {
        return fail("The active window or camera is unavailable");
    }

    if (cachedOutput.lock() != output ||
        cachedBrightOutput.lock() != brightOutput) {
        resetAccumulation();
        cachedOutput = output;
        cachedBrightOutput = brightOutput;
    }

    auto view = Window::mainWindow->getCamera()->calculateViewMatrix();
    auto proj = Window::mainWindow->calculateProjectionMatrix();

    auto invViewProj = glm::inverse(proj * view);
    auto viewProj = proj * view;

    bool cameraChanged = false;
    if (frameIndex == 0) {
        cachedInvViewProj = invViewProj;
        previousViewProj = viewProj;
    } else if (!mat4ApproximatelyEqual(cachedInvViewProj, invViewProj,
                                       0.00001f)) {
        cameraChanged = true;
        frameIndex = 0;
        cachedInvViewProj = invViewProj;
    }

    if (cameraChanged) {
        interactiveFramesRemaining = 4;
    } else if (interactiveFramesRemaining > 0) {
        interactiveFramesRemaining--;
    }
    const bool nextInteractive = !Window::mainWindow->isOfflineRendering() &&
                                 (cameraChanged || interactiveFramesRemaining > 0);
    if (interactive != nextInteractive) {
        interactive = nextInteractive;
        frameIndex = 0;
    }

    pathTracingPipeline->setUniformMat4f("cam.invViewProj", invViewProj);
    pathTracingPipeline->setUniformMat4f("cam.prevViewProj", previousViewProj);
    pathTracingPipeline->setUniform3f(
        "cam.camPos", Window::mainWindow->getCamera()->position.x,
        Window::mainWindow->getCamera()->position.y,
        Window::mainWindow->getCamera()->position.z);

    int directionalLightCount = 0;
    int pointLightCount = 0;
    int spotLightCount = 0;
    int areaLightCount = 0;
    glm::vec3 directionalLightDirection(0.0f, -1.0f, 0.0f);
    glm::vec3 directionalLightColor(1.0f, 1.0f, 1.0f);
    float directionalLightIntensity = 0.0f;
    float ambientIntensity = 0.0f;
    glm::vec3 ambientColor(1.0f);
    glm::vec3 atmosphereSunDirection(0.0f, 1.0f, 0.0f);
    glm::vec3 atmosphereSunColor(1.0f, 0.95f, 0.8f);
    float atmosphereSunIntensity = 0.0f;
    float atmosphereSunSize = 1.0f;
    int atmosphereEnabled = 0;
    int atmosphereSkyEnabled = 0;
    glm::vec4 cloudSettings(0.0f);
    glm::vec4 cloudLighting(0.0f);
    int cloudsEnabled = 0;

    Scene *scene = (Window::mainWindow != nullptr)
                       ? Window::mainWindow->getCurrentScene()
                       : nullptr;

    if (scene != nullptr) {
        atmosphereSkyEnabled = scene->isUsingAtmosphereSkybox() ? 1 : 0;
        if (scene->atmosphere.isEnabled()) {
            atmosphereEnabled = 1;
            atmosphereSunDirection = scene->atmosphere.getSunAngle().toGlm();
            Color sunColor = scene->atmosphere.sunColor;
            atmosphereSunColor = glm::vec3(sunColor.r, sunColor.g, sunColor.b);
            atmosphereSunIntensity = scene->atmosphere.getLightIntensity();
            atmosphereSunSize = scene->atmosphere.sunSize;
            if (scene->atmosphere.clouds != nullptr) {
                const auto &clouds = *scene->atmosphere.clouds;
                cloudsEnabled = 1;
                cloudSettings =
                    glm::vec4(clouds.scale, clouds.density,
                              clouds.densityMultiplier, clouds.absorption);
                cloudLighting = glm::vec4(clouds.scattering, clouds.phase,
                                          static_cast<float>(clouds.offset.x),
                                          static_cast<float>(clouds.offset.z));
            }
        }
        ambientIntensity = scene->getAmbientIntensity();
        if (scene->isAutomaticAmbientEnabled()) {
            ambientIntensity = atmosphereSkyEnabled != 0
                                   ? 0.0f
                                   : scene->getAutomaticAmbientIntensity();
        }
        Color sceneAmbientColor = scene->isAutomaticAmbientEnabled()
                                      ? scene->getAutomaticAmbientColor()
                                      : scene->getAmbientColor();
        ambientColor = glm::vec3(sceneAmbientColor.r, sceneAmbientColor.g,
                                 sceneAmbientColor.b);
        const auto &directionalLights = scene->getDirectionalLights();
        for (auto *light : directionalLights) {
            if (light == nullptr) {
                continue;
            }
            glm::vec3 sceneDirection = light->direction.toGlm();
            if (glm::length(sceneDirection) > 0.0001f) {
                directionalLightDirection = glm::normalize(sceneDirection);
            }
            directionalLightColor =
                glm::vec3(light->color.r, light->color.g, light->color.b);
            directionalLightIntensity = light->intensity;
            directionalLightCount = 1;
            break;
        }

        if (directionalLightCount == 0 && scene->atmosphere.isEnabled() &&
            scene->isAtmosphereGlobalLightEnabled()) {
            const auto light = scene->atmosphere.getDirectionalLight();
            directionalLightDirection = light.direction.toGlm();
            directionalLightColor = glm::vec3(light.color.r, light.color.g, light.color.b);
            directionalLightIntensity = light.intensity;
            directionalLightCount = 1;
        }

        for (auto *light : scene->getPointLights()) {
            if (light != nullptr) {
                pointLightCount++;
            }
        }
        for (auto *light : scene->getSpotlights()) {
            if (light != nullptr) {
                spotLightCount++;
            }
        }
        for (auto *light : scene->getAreaLights()) {
            if (light != nullptr) {
                areaLightCount++;
            }
        }
    }

    pathTracingPipeline->setUniform1i("sceneData.numDirectionalLights",
                                      directionalLightCount);
    pathTracingPipeline->setUniform3f(
        "dirLight.direction", directionalLightDirection.x,
        directionalLightDirection.y, directionalLightDirection.z);
    pathTracingPipeline->setUniform3f("dirLight.color", directionalLightColor.x,
                                      directionalLightColor.y,
                                      directionalLightColor.z);
    pathTracingPipeline->setUniform1f("dirLight.intensity",
                                      directionalLightIntensity);
    pathTracingPipeline->setUniform1f("sceneData.ambientIntensity",
                                      ambientIntensity);
    pathTracingPipeline->setUniform3f("sceneData.ambientColor", ambientColor.x,
                                      ambientColor.y, ambientColor.z);
    pathTracingPipeline->setUniform1i("sceneData.atmosphereEnabled",
                                      atmosphereEnabled);
    pathTracingPipeline->setUniform1i("sceneData.atmosphereSkyEnabled",
                                      atmosphereSkyEnabled);
    pathTracingPipeline->setUniform4f("sceneData.cloudSettings",
                                      cloudSettings.x, cloudSettings.y,
                                      cloudSettings.z, cloudSettings.w);
    pathTracingPipeline->setUniform4f("sceneData.cloudLighting",
                                      cloudLighting.x, cloudLighting.y,
                                      cloudLighting.z, cloudLighting.w);
    pathTracingPipeline->setUniform1i("sceneData.cloudsEnabled", cloudsEnabled);
    pathTracingPipeline->setUniform1f("sceneData.atmosphereSunSize",
                                      atmosphereSunSize);
    pathTracingPipeline->setUniform3f(
        "sceneData.atmosphereSunDirection", atmosphereSunDirection.x,
        atmosphereSunDirection.y, atmosphereSunDirection.z);
    pathTracingPipeline->setUniform1f("sceneData.atmosphereSunIntensity",
                                      atmosphereSunIntensity);
    pathTracingPipeline->setUniform3f(
        "sceneData.atmosphereSunColor", atmosphereSunColor.x,
        atmosphereSunColor.y, atmosphereSunColor.z);
    pathTracingPipeline->setUniform1i("sceneData.numPointLights",
                                      pointLightCount);
    pathTracingPipeline->setUniform1i("sceneData.numSpotLights",
                                      spotLightCount);
    pathTracingPipeline->setUniform1i("sceneData.numAreaLights",
                                      areaLightCount);
    pathTracingPipeline->setUniform1f(
        "sceneData.indirectStrength",
        (featureFlags & IndirectLighting) != 0 ? this->indirectStrength : 0.0f);
    const std::string previousError = lastError;
    try {
        if (!this->buildAccelerationStructure(commandBuffer)) {
            if (previousError != lastError) {
                atlas_error("Path tracing: " + lastError);
            }
            temporalReady = false;
            frameIndex = 0;
            return false;
        }
    } catch (const std::exception &error) {
        accelerationBuildFailed = true;
        return fail(std::string("Acceleration structure build failed: ") +
                    error.what());
    }
    if (instanceDataBuffer == nullptr || materialBuffer == nullptr ||
        meshInfo == nullptr || globalVertices == nullptr ||
        globalIndices == nullptr || emissiveTriangles == nullptr) {
        return fail("Required scene buffers are unavailable");
    }
    const auto activeFeatures =
        sceneHasVolumes ? featureFlags : featureFlags & ~Volumes;
    pathTracingPipeline->setUniform1i("sceneData.featureFlags",
                                      static_cast<int>(activeFeatures));
    try {
        if (this->createLightBuffers()) {
            causticMapDirty = true;
            temporalReady = false;
            frameIndex = 0;
        }
    } catch (const std::exception &error) {
        return fail(std::string("Light buffer creation failed: ") +
                    error.what());
    }
    if (pointLights == nullptr || spotLights == nullptr ||
        areaLights == nullptr) {
        return fail("Required light buffers are unavailable");
    }
    commandBuffer->bindPipeline(this->pathTracingPipeline);
    pathTracingPipeline->bindTexture("outTex", output, 0);
    const int historyWriteIndex = 1 - historyReadIndex;
    pathTracingPipeline->bindTexture(
        "historyTex", pathTracingHistoryTextures[historyReadIndex]->texture, 1);
    pathTracingPipeline->bindTexture("brightTex", brightOutput, 2);
    pathTracingPipeline->bindTexture("albedoRoughnessTex",
                                     pathTracingAovTextures[0]->texture, 3);
    pathTracingPipeline->bindTexture("normalDepthTex",
                                     pathTracingAovTextures[1]->texture, 4);
    pathTracingPipeline->bindTexture("motionObjectTex",
                                     pathTracingAovTextures[2]->texture, 5);
    pathTracingPipeline->bindTexture(
        "historyMomentsTex",
        pathTracingHistoryMoments[historyReadIndex]->texture, 6);
    pathTracingPipeline->bindTexture(
        "historyGuideTex", pathTracingHistoryGuides[historyReadIndex]->texture,
        7);
    pathTracingPipeline->bindTexture(
        "historyOutTex", pathTracingHistoryTextures[historyWriteIndex]->texture,
        8);
    pathTracingPipeline->bindTexture(
        "historyGuideOutTex",
        pathTracingHistoryGuides[historyWriteIndex]->texture, 9);
    pathTracingPipeline->bindTexture(
        "historyMomentsOutTex",
        pathTracingHistoryMoments[historyWriteIndex]->texture, 10);
    pathTracingPipeline->bindTexture(
        "directReservoirSampleTex",
        directReservoirSamples[historyReadIndex]->texture, 61);
    pathTracingPipeline->bindTexture(
        "directReservoirStatsTex",
        directReservoirStats[historyReadIndex]->texture, 62);
    pathTracingPipeline->bindTexture(
        "directReservoirSampleOutTex",
        directReservoirSamples[historyWriteIndex]->texture, 63);
    pathTracingPipeline->bindTexture(
        "directReservoirStatsOutTex",
        directReservoirStats[historyWriteIndex]->texture, 64);

    if (fallbackSkyboxTexture == nullptr) {
        fallbackSkyboxTexture = createFallbackSkyboxTexture();
    }
    std::shared_ptr<opal::Texture> skyboxTexture = fallbackSkyboxTexture;
    if (scene != nullptr) {
        auto skybox = scene->getSkybox();
        if (skybox != nullptr && skybox->cubemap.texture != nullptr) {
            skyboxTexture = skybox->cubemap.texture;
        }
    }
    pathTracingPipeline->setUniform1i(
        "sceneData.environmentEnabled",
        (featureFlags & EnvironmentLighting) != 0 &&
                (skyboxTexture != fallbackSkyboxTexture ||
                 atmosphereSkyEnabled != 0 || ambientIntensity > 0.0f)
            ? 1
            : 0);
    pathTracingPipeline->bindTexture("skybox", skyboxTexture,
                                     kPathTracerSkyboxTextureUnit);
    auto skyboxTextureId = skyboxTexture->textureID;
    const auto atmosphericSkySignature = bindAtmosphericSky(*pathTracingPipeline, scene);
    bool lightChanged =
        cachedDirectionalLightCount != directionalLightCount ||
        glm::length(cachedDirectionalLightDirection -
                    directionalLightDirection) > 0.0001f ||
        glm::length(cachedDirectionalLightColor - directionalLightColor) >
            0.0001f ||
        std::fabs(cachedDirectionalLightIntensity - directionalLightIntensity) >
            0.0001f ||
        glm::length(cachedAmbientColor - ambientColor) > 0.0001f ||
        std::fabs(cachedAmbientIntensity - ambientIntensity) > 0.0001f ||
        cachedAtmosphereEnabled != atmosphereEnabled ||
        cachedAtmosphereSkyEnabled != atmosphereSkyEnabled ||
        glm::length(cachedAtmosphereSunDirection - atmosphereSunDirection) >
            0.0001f ||
        glm::length(cachedAtmosphereSunColor - atmosphereSunColor) > 0.0001f ||
        std::fabs(cachedAtmosphereSunIntensity - atmosphereSunIntensity) >
            0.0001f ||
        std::fabs(cachedAtmosphereSunSize - atmosphereSunSize) > 0.0001f ||
        glm::length(cachedCloudSettings - cloudSettings) > 0.0001f ||
        glm::length(cachedCloudLighting - cloudLighting) > 0.0001f ||
        cachedCloudsEnabled != cloudsEnabled;
    bool skyChanged = cachedSkyboxTextureId != skyboxTextureId ||
                      cachedAtmosphericSkySignature != atmosphericSkySignature;
    if (lightChanged || skyChanged) {
        causticMapDirty = true;
        temporalReady = false;
        frameIndex = 0;
    }
    cachedDirectionalLightCount = directionalLightCount;
    cachedDirectionalLightDirection = directionalLightDirection;
    cachedDirectionalLightColor = directionalLightColor;
    cachedDirectionalLightIntensity = directionalLightIntensity;
    cachedAmbientColor = ambientColor;
    cachedAmbientIntensity = ambientIntensity;
    cachedSkyboxTextureId = skyboxTextureId;
    cachedAtmosphericSkySignature = atmosphericSkySignature;
    cachedAtmosphereEnabled = atmosphereEnabled;
    cachedAtmosphereSkyEnabled = atmosphereSkyEnabled;
    cachedAtmosphereSunDirection = atmosphereSunDirection;
    cachedAtmosphereSunColor = atmosphereSunColor;
    cachedAtmosphereSunIntensity = atmosphereSunIntensity;
    cachedAtmosphereSunSize = atmosphereSunSize;
    cachedCloudSettings = cloudSettings;
    cachedCloudLighting = cloudLighting;
    cachedCloudsEnabled = cloudsEnabled;

    const float bloomThreshold =
        scene != nullptr
            ? std::max(scene->getEnvironment().lightBloom.threshold, 0.0f)
            : 1.0f;
    const float sampleClamp = std::max(fireflyClamp, 1.0f);
    if (cachedBloomThreshold != bloomThreshold ||
        cachedFireflyClamp != sampleClamp ||
        cachedIndirectStrength != indirectStrength) {
        temporalReady = false;
        frameIndex = 0;
        cachedBloomThreshold = bloomThreshold;
        cachedFireflyClamp = sampleClamp;
        cachedIndirectStrength = indirectStrength;
    }
    const Environment defaultEnvironment;
    const auto &environment = scene ? scene->getEnvironment() : defaultEnvironment;
    const auto &clouds = environment.globalClouds;
    const auto &fog = environment.fog;
    const auto &shafts = environment.volumetricLighting;
    const bool volumesEnabled = (featureFlags & Volumes) != 0;
    const bool useClouds = volumesEnabled && clouds.enabled && clouds.coverage > 0.0f &&
                           clouds.thickness > 0.0f && clouds.density > 0.0f &&
                           clouds.maxDistance > 0.0f;
    glm::vec3 volumeLightDirection = -directionalLightDirection;
    glm::vec3 volumeLightColor = directionalLightColor * std::max(directionalLightIntensity, 0.0f);
    if (directionalLightCount == 0 && scene && atmosphereSkyEnabled) {
        const auto sun = scene->atmosphere.getDirectionalLight();
        volumeLightDirection = -sun.direction.toGlm();
        volumeLightColor = glm::vec3(sun.color.r, sun.color.g, sun.color.b) * std::max(sun.intensity, 0.0f);
    }
    const bool useShafts = volumesEnabled && shafts.enabled && shafts.density > 0.0f &&
                           shafts.weight > 0.0f && shafts.exposure > 0.0f &&
                           glm::dot(volumeLightColor, volumeLightColor) > 0.0f;
    const bool useFog = volumesEnabled && fog.intensity > 0.0f && fog.maxDistance > 0.0f;
    const float daylight = scene && atmosphereSkyEnabled
        ? std::clamp(static_cast<float>(scene->atmosphere.getSunAngle().y) * 5.0f + 0.22f, 0.0f, 1.0f)
        : 1.0f;
    const auto cloudAmbient = glm::mix(glm::vec3(0.012f, 0.019f, 0.035f),
                                      glm::vec3(0.48f, 0.57f, 0.71f), daylight);

    std::size_t volumeSignature = useClouds ? 1u : 0u;
    auto bindVolume = [&](const char *name, const glm::vec4 &value) {
        pathTracingPipeline->setUniform4f(name, value.x, value.y, value.z, value.w);
        for (const float v : {value.x, value.y, value.z, value.w}) {
            volumeSignature ^= std::hash<float>{}(v) + 0x9e3779b9u +
                               (volumeSignature << 6) + (volumeSignature >> 2);
        }
    };
    pathTracingPipeline->setUniform1i("globalClouds.enabled", useClouds);
    bindVolume("globalClouds.layer", useClouds
        ? glm::vec4(clouds.baseHeight, clouds.thickness, clouds.density, clouds.maxDistance) : glm::vec4(0.0f));
    bindVolume("globalClouds.weather", useClouds
        ? glm::vec4(std::clamp(clouds.coverage, 0.0f, 1.0f), std::clamp(clouds.shadowStrength, 0.0f, 1.0f),
                    0.0f, 0.0f) : glm::vec4(0.0f));
    bindVolume("photonVolume.fogColorDensity", useFog
        ? glm::vec4(fog.color.r, fog.color.g, fog.color.b, fog.intensity) : glm::vec4(0.0f));
    bindVolume("photonVolume.fogRangeHeight", glm::vec4(useFog ? fog.maxDistance : 0.0f,
        fog.baseHeight, std::max(fog.heightFalloff, 0.0f), 0.0f));
    bindVolume("photonVolume.shaft", useShafts
        ? glm::vec4(std::max(shafts.maxDistance, 1.0f), shafts.density * 0.01f,
                    shafts.weight * shafts.exposure * 16.0f, std::clamp(shafts.decay * 0.65f, 0.0f, 0.88f))
        : glm::vec4(0.0f));
    bindVolume("photonVolume.lightDirection", glm::vec4(volumeLightDirection, 0.0f));
    bindVolume("photonVolume.lightColor", glm::vec4(volumeLightColor, 0.0f));
    bindVolume("photonVolume.cloudAmbient", glm::vec4(cloudAmbient, 0.0f));
    const auto cloudWind = useClouds ? clouds.wind.toGlm() : glm::vec3(0.0f);
    for (const float speed : {cloudWind.x, cloudWind.y, cloudWind.z}) {
        volumeSignature ^= std::hash<float>{}(speed) + 0x9e3779b9u +
                           (volumeSignature << 6) + (volumeSignature >> 2);
    }
    if (cachedGlobalVolumeSignature != volumeSignature) {
        cachedGlobalVolumeSignature = volumeSignature;
        temporalReady = false;
        frameIndex = 0;
    }
    if (frameIndex == 0) {
        globalCloudTime = Window::mainWindow->getTime();
    }
    const auto cloudOffset = cloudWind * globalCloudTime;
    pathTracingPipeline->setUniform3f("globalClouds.windOffset", cloudOffset.x, cloudOffset.y, cloudOffset.z);

    if (frameIndex == 0) {
        accumulatedSamples = 0;
    }

    const int samplesPerFrame = std::max(raysPerPixel, 1);
    const int sampleBudget = cinematicMode
                                 ? samplesPerFrame
                                 : std::max(accumulationFrames, 1) * samplesPerFrame;
    auto &window = *Window::mainWindow;
    generatedReady = false;
    const bool realtime = reconstructed && !cinematicMode && window.dlssEnabled;
    const bool rr = realtime && window.dlssRayRequested;
    const bool fg = realtime && window.dlssFrameRequested;
    const bool raw = rr && superResolution.rayReconstructionActive();
    if (raw) accumulatedSamples = 0;
    if (!interactive && accumulatedSamples >= sampleBudget) {
        return true;
    }
    const int refinementFrame = std::max(frameIndex, 0);
    const int pixelStride = interactive && !reconstructed ? 2 : 1;
#ifdef VULKAN
    const int depthWidth = reconstructed ? outputWidth : 1;
    const int depthHeight = reconstructed ? outputHeight : 1;
    if (!reconstructionDepth || reconstructionDepth->width != depthWidth ||
        reconstructionDepth->height != depthHeight)
        reconstructionDepth = opal::Texture::create(opal::TextureType::Texture2D,
            opal::TextureFormat::Red16F, depthWidth, depthHeight, opal::TextureDataFormat::Red, nullptr, 1);
    auto *camera = Window::mainWindow->getCamera();
    jitterIndex = jitterIndex % 128 + 1;
    const float jx = opal::SuperResolution::jitter(jitterIndex, 2);
    const float jy = opal::SuperResolution::jitter(jitterIndex, 3);
    auto ensureTexture = [](auto &tex, int w, int h) {
        if (!tex || tex->width != w || tex->height != h)
            tex = opal::Texture::create(opal::TextureType::Texture2D,
                opal::TextureFormat::Rgba16F, w, h, opal::TextureDataFormat::Rgba, nullptr, 1);
    };
    ensureTexture(normalGuide, depthWidth, depthHeight);
    ensureTexture(specularGuide, depthWidth, depthHeight);
    if (fg) ensureTexture(generatedFrame, reconstructed->width, reconstructed->height);
    pathTracingPipeline->bindTexture("specularGuide", specularGuide, 57);
    pathTracingPipeline->bindTexture("normalGuide", normalGuide, 58);
    pathTracingPipeline->bindTexture("upscaleDepth", reconstructionDepth, 59);
    pathTracingPipeline->setUniformMat4f("cam.view", view);
    pathTracingPipeline->setUniform4f("cam.upscale", jx, jy,
        reconstructed ? camera->nearClip : 0.f, camera->farClip);
#endif
    const int motionSamples = cinematicMode
                                  ? 1
                                  : std::clamp(minimumMotionSamples, 1, 64);
    const int effectiveSamples =
        interactive ? motionSamples
                    : std::min(cinematicMode ? 8 : samplesPerFrame,
                               sampleBudget - accumulatedSamples);
    const int effectiveBounces = interactive ? std::min(maxBounces, 4) : maxBounces;
    pathTracingPipeline->setUniform1i("sceneData.cinematicMode", cinematicMode ? 1 : 0);
    pathTracingPipeline->setUniform1i("sceneData.accumulatedSamples", accumulatedSamples);
    pathTracingPipeline->setUniform1i("sceneData.beamSegmentLimit", maxBounces);
    pathTracingPipeline->setUniform1i("sceneData.frameIndex", raw ? int(jitterIndex) : frameIndex);
    pathTracingPipeline->setUniform1i("sceneData.raysPerPixel",
                                      effectiveSamples);
    pathTracingPipeline->setUniform1i("sceneData.maxBounces", effectiveBounces);
    pathTracingPipeline->setUniform1i("sceneData.pixelStride", pixelStride);
    pathTracingPipeline->setUniform1f("sceneData.fireflyClamp", sampleClamp);
    pathTracingPipeline->setUniform1f("sceneData.bloomThreshold", bloomThreshold);
    pathTracingPipeline->setUniform1i(
        "sceneData.numEmissiveTriangles",
        (featureFlags & EmissiveLighting) != 0 ? emissiveTriangleCount : 0);

#ifdef VULKAN
    commandBuffer->bindInstanceAccelerationStructure(this->sceneTLAS, 0);
#else
    commandBuffer->bindPrimitiveAccelerationStructure(this->sceneBLAS, 0);
#endif

    pathTracingPipeline->bindBuffer("materials", materialBuffer, 2);
    pathTracingPipeline->bindBuffer("primitiveObjects", meshInfo, 3);
    pathTracingPipeline->bindBuffer("vertices", globalVertices, 4);
    pathTracingPipeline->bindBuffer("indices", globalIndices, 5);
    pathTracingPipeline->bindBuffer("instanceData", instanceDataBuffer, 6);
    pathTracingPipeline->bindBuffer("pointLights", pointLights, 9);
    pathTracingPipeline->bindBuffer("spotLights", spotLights, 10);
    pathTracingPipeline->bindBuffer("areaLights", areaLights, 11);
    pathTracingPipeline->bindBuffer("blasPrimitiveOffsets",
                                    blasPrimitiveOffsets, 13);
    pathTracingPipeline->bindBuffer("emissiveTriangles", emissiveTriangles, 14);
    pathTracingPipeline->setUniform1i(
        "sceneData.materialTextureCount",
        (featureFlags & MaterialTextures) != 0
            ? std::min<int>(static_cast<int>(materialTextures.size()),
                            kPathTracerMaxMaterialTextures)
            : 0);

    if (materialTextureBindings.size() != kPathTracerMaxMaterialTextures) {
        if (fallbackMaterialTexture == nullptr) {
            fallbackMaterialTexture = createFallbackMaterialTexture();
        }
        materialTextureBindings = materialTextures;
        materialTextureBindings.resize(kPathTracerMaxMaterialTextures,
                                       fallbackMaterialTexture);
    }
    pathTracingPipeline->bindTextureArray(materialTextureBindings, 12);

    const bool causticsEnabled =
        (featureFlags & Caustics) != 0 && causticGeometryPresent &&
        directionalLightCount + pointLightCount + spotLightCount +
                areaLightCount +
                ((featureFlags & EmissiveLighting) != 0 ? emissiveTriangleCount
                                                        : 0) >
            0;
    if (causticPhotons == nullptr || causticSlots == nullptr) {
        return fail("Caustic photon buffers are unavailable");
    }
    pathTracingPipeline->setUniform1i("sceneData.causticsEnabled",
                                      causticsEnabled && !causticMapDirty ? 1 : 0);
    pathTracingPipeline->setUniform1f("caustics.radius", causticRadius);
    pathTracingPipeline->bindBuffer("photons", causticPhotons, 15);
    pathTracingPipeline->bindBuffer("photonSlots", causticSlots, 16);
    const bool refineCaustics = causticsEnabled && !interactive &&
                                refinementFrame > 0 &&
                                refinementFrame % 16 == 0;
    if (causticsEnabled && !interactive &&
        (causticMapDirty || refineCaustics)) {
        commandBuffer->bindPipeline(causticClearPipeline);
        causticClearPipeline->bindBuffer("photonSlots", causticSlots, 16);
        commandBuffer->dispatch(kCausticBucketCount, 1, 1);
        commandBuffer->computeBarrier();
        commandBuffer->bindPipeline(causticEmitPipeline);
        auto &pipeline = causticEmitPipeline;
        pipeline->setUniform1i("sceneData.numDirectionalLights",
                               directionalLightCount);
        pipeline->setUniform1i("sceneData.numPointLights", pointLightCount);
        pipeline->setUniform1i("sceneData.numSpotLights", spotLightCount);
        pipeline->setUniform1i("sceneData.numAreaLights", areaLightCount);
        pipeline->setUniform1i(
            "sceneData.numEmissiveTriangles",
            (featureFlags & EmissiveLighting) != 0 ? emissiveTriangleCount : 0);
        pipeline->setUniform1i(
            "sceneData.materialTextureCount",
            (featureFlags & MaterialTextures) != 0
                ? std::min<int>(materialTextures.size(),
                                kPathTracerMaxMaterialTextures)
                : 0);
        pipeline->setUniform1i("sceneData.maxBounces", maxBounces);
        pipeline->setUniform1i("sceneData.featureFlags",
                               static_cast<int>(activeFeatures));
        pipeline->setUniform3f(
            "dirLight.direction", directionalLightDirection.x,
            directionalLightDirection.y, directionalLightDirection.z);
        pipeline->setUniform3f("dirLight.color", directionalLightColor.x,
                               directionalLightColor.y,
                               directionalLightColor.z);
        pipeline->setUniform1f("dirLight.intensity", directionalLightIntensity);
        pipeline->setUniform4f("caustics.bounds", causticBounds.x,
                               causticBounds.y, causticBounds.z,
                               causticBounds.w);
        pipeline->setUniform1f("caustics.radius", causticRadius);
        pipeline->setUniform1f("caustics.launchDistance",
                               causticLaunchDistance);
        pipeline->setUniform1i("caustics.seed", causticSeed++);
        pipeline->bindBuffer("materials", materialBuffer, 2);
        pipeline->bindBuffer("primitiveObjects", meshInfo, 3);
        pipeline->bindBuffer("vertices", globalVertices, 4);
        pipeline->bindBuffer("indices", globalIndices, 5);
        pipeline->bindBuffer("instanceData", instanceDataBuffer, 6);
        pipeline->bindBuffer("pointLights", pointLights, 9);
        pipeline->bindBuffer("spotLights", spotLights, 10);
        pipeline->bindBuffer("areaLights", areaLights, 11);
        pipeline->bindBuffer("blasPrimitiveOffsets", blasPrimitiveOffsets, 13);
        pipeline->bindBuffer("emissiveTriangles", emissiveTriangles, 14);
        pipeline->bindBuffer("photons", causticPhotons, 15);
        pipeline->bindBuffer("photonSlots", causticSlots, 16);
        pipeline->bindTextureArray(materialTextureBindings, 12);
#ifdef VULKAN
        commandBuffer->bindInstanceAccelerationStructure(sceneTLAS, 0);
#else
        commandBuffer->bindPrimitiveAccelerationStructure(sceneBLAS, 0);
#endif
        commandBuffer->dispatch(kCausticPhotonCount, 1, 1);
        commandBuffer->computeBarrier();
        causticMapDirty = false;
        pathTracingPipeline->setUniform1i("sceneData.causticsEnabled", 1);
        commandBuffer->bindPipeline(pathTracingPipeline);
#ifdef VULKAN
        commandBuffer->bindInstanceAccelerationStructure(sceneTLAS, 0);
#else
        commandBuffer->bindPrimitiveAccelerationStructure(sceneBLAS, 0);
#endif
    }

#ifdef VULKAN
    if (beamLightCount != spotLightCount || beamBounceLimit != maxBounces || photonBeams == nullptr) {
        photonBeams = opal::Buffer::create(opal::BufferUsage::ShaderReadWrite,
            static_cast<size_t>(std::max(spotLightCount, 1)) * 6 * maxBounces * 64);
        beamLightCount = spotLightCount;
        beamBounceLimit = maxBounces;
    }
    pathTracingPipeline->bindBuffer("photonBeams", photonBeams, 18);
    if (spotLightCount > 0 && (featureFlags & Caustics) != 0 &&
        (activeFeatures & Volumes) != 0 && lightBeamPipeline != nullptr) {
        auto &pipeline = lightBeamPipeline;
        pipeline->setUniform1i("sceneData.numSpotLights", spotLightCount);
        pipeline->setUniform1i("sceneData.beamSegmentLimit", maxBounces);
        pipeline->setUniform1i("sceneData.maxBounces", maxBounces);
        pipeline->setUniform1i("sceneData.featureFlags", static_cast<int>(activeFeatures));
        pipeline->setUniform1i("sceneData.materialTextureCount",
            (featureFlags & MaterialTextures) != 0
                ? std::min<int>(materialTextures.size(), kPathTracerMaxMaterialTextures) : 0);
        pipeline->bindBuffer("materials", materialBuffer, 2);
        pipeline->bindBuffer("primitiveObjects", meshInfo, 3);
        pipeline->bindBuffer("vertices", globalVertices, 4);
        pipeline->bindBuffer("indices", globalIndices, 5);
        pipeline->bindBuffer("instanceData", instanceDataBuffer, 6);
        pipeline->bindBuffer("spotLights", this->spotLights, 10);
        pipeline->bindBuffer("blasPrimitiveOffsets", blasPrimitiveOffsets, 13);
        pipeline->bindBuffer("photonBeams", photonBeams, 18);
        pipeline->bindTextureArray(materialTextureBindings, 12);
        commandBuffer->bindPipeline(pipeline);
        commandBuffer->bindInstanceAccelerationStructure(sceneTLAS, 0);
        commandBuffer->dispatch(spotLightCount * 6, 1, 1);
        commandBuffer->computeBarrier();
        commandBuffer->bindPipeline(pathTracingPipeline);
        commandBuffer->bindInstanceAccelerationStructure(sceneTLAS, 0);
    }
#endif

    commandBuffer->dispatch((outputWidth + pixelStride - 1) / pixelStride,
                            (outputHeight + pixelStride - 1) / pixelStride, 1);

    commandBuffer->computeBarrier();
    historyReadIndex = historyWriteIndex;

    nativeTemporal = false;
    if (!raw && denoisingEnabled && pathDenoisePipeline != nullptr &&
        denoiseTextures[0] != nullptr && denoiseTextures[1] != nullptr) {
        const opal::RayDenoiseFrame frame{
            output, brightOutput, pathTracingAovTextures[1]->texture,
            pathTracingAovTextures[0]->texture,
            pathTracingHistoryMoments[historyReadIndex]->texture,
            pathTracingHistoryTextures[historyReadIndex]->texture,
            pathTracingAovTextures[2]->texture,
            pathTracingHistoryGuides[historyReadIndex]->texture,
            pathTracingHistoryGuides[1 - historyReadIndex]->texture,
            {denoiseTextures[0]->texture, denoiseTextures[1]->texture},
            bloomThreshold, cinematicMode, temporalReady};
        nativeTemporal = cinematicMode && temporalDenoiser.dispatch(*commandBuffer, frame);
        opal::denoiseRays(*commandBuffer, pathDenoisePipeline, frame, nativeTemporal);
    }

    backend = opal::Reconstruction::None;
#ifdef VULKAN
    if (reconstructed) {
        backend = superResolution.dispatch(*commandBuffer, {
            output.get(), reconstructionDepth.get(), pathTracingAovTextures[2]->texture.get(),
            reconstructed.get(), jx, jy, camera->nearClip, camera->farClip,
            glm::radians(camera->fov), Window::mainWindow->getDeltaTime() * 1000.f,
            !temporalReady, window.dlssEnabled,
            rr ? pathTracingAovTextures[0]->texture.get() : nullptr,
            rr ? specularGuide.get() : nullptr, rr ? normalGuide.get() : nullptr,
            fg ? generatedFrame.get() : nullptr, view, proj, previousViewProj});
        generatedReady = superResolution.frameGenerated();
        commandBuffer->computeBarrier();
    }
#endif
    temporalReady = true;
    previousViewProj = viewProj;
    accumulatedSamples += effectiveSamples;
    frameIndex++;
    lastError.clear();
    return true;
}

#endif
