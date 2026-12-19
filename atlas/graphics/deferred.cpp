#include "aurora/terrain.h"
//
// deferred.cpp
// As part of the Atlas project
// Created by Max Van den Eynde in 2025
// --------------------------------------------------
// Description: Deferred rendering pipeline implementation
// Copyright (c) 2025 Max Van den Eynde
//

#include "atlas/core/atmospheric_sky.h"
#include "atlas/light.h"
#include "atlas/window.h"
#include "opal/opal.h"
#include <cstddef>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
std::shared_ptr<opal::Texture> createFallbackSSAOTexture() {
    const unsigned char white = 255;
    auto texture = opal::Texture::create(
        opal::TextureType::Texture2D, opal::TextureFormat::Red8, 1, 1,
        opal::TextureDataFormat::Red, &white, 1);
    texture->setFilterMode(opal::TextureFilterMode::Nearest,
                           opal::TextureFilterMode::Nearest);
    texture->setWrapMode(opal::TextureAxis::S,
                         opal::TextureWrapMode::ClampToEdge);
    texture->setWrapMode(opal::TextureAxis::T,
                         opal::TextureWrapMode::ClampToEdge);
    return texture;
}

std::shared_ptr<opal::Texture> createFallbackIrradianceTexture() {
    const unsigned char black[4] = {0, 0, 0, 255};
    auto texture = opal::Texture::create(
        opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, 1, 1,
        opal::TextureDataFormat::Rgba, black, 1);
    texture->setFilterMode(opal::TextureFilterMode::Nearest,
                           opal::TextureFilterMode::Nearest);
    texture->setWrapMode(opal::TextureAxis::S,
                         opal::TextureWrapMode::ClampToEdge);
    texture->setWrapMode(opal::TextureAxis::T,
                         opal::TextureWrapMode::ClampToEdge);
    return texture;
}

std::shared_ptr<opal::Texture> createFallbackSkyboxTexture() {
    constexpr unsigned char horizon[4] = {0, 0, 0, 255};
    constexpr unsigned char zenith[4] = {0, 0, 0, 255};
    constexpr unsigned char nadir[4] = {0, 0, 0, 255};
    const unsigned char *faceColors[6] = {horizon, horizon, zenith,
                                          nadir,   horizon, horizon};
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
    for (int face = 0; face < 6; face++) {
        texture->updateFace(face, faceColors[face], 1, 1,
                            opal::TextureDataFormat::Rgba);
    }
    return texture;
}

std::shared_ptr<opal::Texture> createFallbackShadowCubemapTexture() {
    const unsigned char white[4] = {255, 255, 255, 255};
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
    for (int face = 0; face < 6; face++) {
        texture->updateFace(face, white, 1, 1, opal::TextureDataFormat::Rgba);
    }
    return texture;
}

std::vector<GPUDirectionalLight>
buildGPUDirectionalLights(const std::vector<DirectionalLight *> &lights,
                          int maxCount) {
    std::vector<GPUDirectionalLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        DirectionalLight *light = lights.at(i);
        GPUDirectionalLight gpu{};
        gpu.direction = glm::vec3(light->direction.x, light->direction.y,
                                  light->direction.z);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu.intensity = light->intensity;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUPointLight>
buildGPUPointLights(const std::vector<Light *> &lights, int maxCount) {
    std::vector<GPUPointLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        Light *light = lights.at(i);
        PointLightConstants plc = light->calculateConstants();
        GPUPointLight gpu{};
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu.intensity = light->intensity;
        gpu.constant = plc.constant;
        gpu.linear = plc.linear;
        gpu.quadratic = plc.quadratic;
        gpu.radius = plc.radius;
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu._pad3 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUSpotLight>
buildGPUSpotLights(const std::vector<Spotlight *> &lights, int maxCount) {
    std::vector<GPUSpotLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        Spotlight *light = lights.at(i);
        GPUSpotLight gpu{};
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.direction = glm::vec3(light->direction.x, light->direction.y,
                                  light->direction.z);
        gpu.cutOff = light->cutOff;
        gpu.outerCutOff = light->outerCutoff;
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu._pad1 = 0.0f;
        gpu.intensity = light->intensity;
        gpu.range = light->range;
        gpu._pad4 = 0.0f;
        gpu._pad5 = 0.0f;
        gpu._pad6 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUAreaLight>
buildGPUAreaLights(const std::vector<AreaLight *> &lights, int maxCount) {
    std::vector<GPUAreaLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        AreaLight *light = lights.at(i);
        GPUAreaLight gpu{};
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.right = glm::vec3(light->right.x, light->right.y, light->right.z);
        gpu.up = glm::vec3(light->up.x, light->up.y, light->up.z);
        gpu.size = glm::vec2(light->size.width, light->size.height);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu.angle = light->angle;
        gpu.castsBothSides = light->castsBothSides ? 1 : 0;
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu._pad3 = 0.0f;
        gpu._pad4 = 0.0f;
        gpu._pad5 = 0.0f;
        gpu._pad6 = 0.0f;
        gpu.intensity = light->intensity;
        gpu.range = light->range;
        gpu._pad9 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}
} // anonymous namespace

void Window::enableGlobalIllumination() {
    if (device == nullptr || !device->supportsRayTracing()) {
        usesGlobalIllumination = false;
        ddgiSystem.reset();
        return;
    }
    usesGlobalIllumination = true;
    realtimePBRFeatureFlags |= photon::IndirectLighting;
    ddgiSystem = std::make_shared<photon::GlobalIllumination>();
    ddgiSystem->sampleNormalMaps = false;
    ddgiSystem->init();
}

void Window::deferredRendering(
    RenderTarget *target, std::shared_ptr<opal::CommandBuffer> commandBuffer) {
    if (target == nullptr) {
        return;
    }
    if (commandBuffer == nullptr) {
        commandBuffer = this->activeCommandBuffer;
    }
    if (commandBuffer == nullptr) {
        return;
    }
    auto outputFramebuffer = target->getFramebuffer();
    if (target->type == RenderTargetType::Multisampled &&
        target->getResolveFramebuffer() != nullptr) {
        outputFramebuffer = target->getResolveFramebuffer();
    }
    if (outputFramebuffer == nullptr) {
        return;
    }

    const int targetWidth = std::max(1, target->getWidth());
    const int targetHeight = std::max(1, target->getHeight());
    if (this->gBuffer == nullptr || this->gBuffer->getWidth() != targetWidth ||
        this->gBuffer->getHeight() != targetHeight) {
        this->gBuffer = std::make_shared<RenderTarget>(
            RenderTarget(*this, RenderTargetType::GBuffer, 1024,
                         Size2d{static_cast<float>(targetWidth),
                                static_cast<float>(targetHeight)}));
        this->ssaoMapsDirty = true;
    }
    const auto drawableSize = getSize();
    const int ssaoWidth = std::max(
        1, static_cast<int>(drawableSize.width * getSSAORenderScale()));
    const int ssaoHeight = std::max(
        1, static_cast<int>(drawableSize.height * getSSAORenderScale()));
    if (!this->ssaoCompatibilityFallback &&
        (this->ssaoBuffer == nullptr || this->ssaoBlurBuffer == nullptr ||
         this->ssaoBuffer->getWidth() != ssaoWidth ||
         this->ssaoBuffer->getHeight() != ssaoHeight ||
         this->ssaoBlurBuffer->getWidth() != ssaoWidth ||
         this->ssaoBlurBuffer->getHeight() != ssaoHeight)) {
        if (noiseTexture.texture == nullptr)
            setupSSAO();
        else {
            this->ssaoBuffer = std::make_shared<RenderTarget>(
                RenderTarget(*this, RenderTargetType::SSAO));
            this->ssaoBlurBuffer = std::make_shared<RenderTarget>(
                RenderTarget(*this, RenderTargetType::SSAOBlur));
        }
        this->ssaoMapsDirty = true;
    }

    struct DeferredPipelineCacheEntry {
        opal::CullMode culling = opal::CullMode::Back;
        std::shared_ptr<opal::Pipeline> pipeline;
        int width = 0;
        int height = 0;
        opal::RasterizerMode rasterizerMode = opal::RasterizerMode::Fill;
    };
    static std::unordered_map<Renderable *, ShaderProgram> deferredPrograms;
    static std::unordered_map<Renderable *, DeferredPipelineCacheEntry>
        deferredPipelines;
    static std::weak_ptr<opal::Device> deferredDevice;
    if (deferredDevice.lock() != this->device) {
        deferredPrograms.clear();
        deferredPipelines.clear();
        deferredDevice = this->device;
    }

    auto gBufferRenderPass = opal::RenderPass::create();

    gBufferRenderPass->setFramebuffer(this->gBuffer->getFramebuffer());
    const auto features = this->realtimePBRFeatureFlags;
#ifdef VULKAN
    const int attachments = (features & photon::EmissiveLighting) != 0 ? 7 : 6;
#else
    const int attachments = (features & photon::EmissiveLighting) != 0 ? 7
        : (features & photon::Transmission) != 0 ? 6 : 4;
#endif
    this->gBuffer->getFramebuffer()->setDrawBuffers(attachments);

    std::unordered_set<Renderable *> activeDeferredRenderables;
    std::vector<Renderable *> orderedDeferredRenderables;
    activeDeferredRenderables.reserve(this->renderables.size() +
                                      this->firstRenderables.size());
    orderedDeferredRenderables.reserve(this->renderables.size() +
                                       this->firstRenderables.size());

    auto collectDeferredRenderable = [&](auto &&collect, Renderable *obj) -> void {
        if (obj == nullptr || obj->editorOnly) {
            return;
        }
        if (auto *model = dynamic_cast<Model *>(obj)) {
            const auto &meshes =
                static_cast<const Model *>(model)->getObjects();
            for (const auto &mesh : meshes) {
                CoreObject *meshRenderable = mesh.get();
                if (meshRenderable == nullptr || meshRenderable->editorOnly) {
                    continue;
                }
                meshRenderable->material.useNormalMap =
                    model->material.useNormalMap;
                meshRenderable->material.normalMapStrength =
                    model->material.normalMapStrength;
                meshRenderable->material.textureScale =
                    model->material.textureScale;
                meshRenderable->material.textureOffset =
                    model->material.textureOffset;
                meshRenderable->material.detailNormalOffset = model->material.detailNormalOffset;
                meshRenderable->material.detailNormalScale = model->material.detailNormalScale;
                meshRenderable->useDeferredRendering =
                    model->useDeferredRendering;
                if (!meshRenderable->canUseDeferredRendering()) {
                    continue;
                }
                if (activeDeferredRenderables.insert(meshRenderable).second) {
                    orderedDeferredRenderables.push_back(meshRenderable);
                }
            }
            return;
        }
        if (!obj->canUseDeferredRendering()) {
            return;
        }
        if (activeDeferredRenderables.insert(obj).second) {
            orderedDeferredRenderables.push_back(obj);
            if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
                for (const auto &mesh : terrain->prepareVegetation(camera->position))
                    collect(collect, mesh.get());
            }
        }
    };

    for (auto *obj : this->firstRenderables) {
        collectDeferredRenderable(collectDeferredRenderable, obj);
    }
    for (auto *obj : this->renderables) {
        collectDeferredRenderable(collectDeferredRenderable, obj);
    }

    for (auto it = deferredPrograms.begin(); it != deferredPrograms.end();) {
        if (!activeDeferredRenderables.contains(it->first)) {
            it = deferredPrograms.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = deferredPipelines.begin(); it != deferredPipelines.end();) {
        if (!activeDeferredRenderables.contains(it->first)) {
            it = deferredPipelines.erase(it);
        } else {
            ++it;
        }
    }

    commandBuffer->beginPass(gBufferRenderPass);
    this->gBuffer->bind();
    this->gBuffer->getFramebuffer()->setViewport(
        0, 0, this->gBuffer->getWidth(), this->gBuffer->getHeight());
    commandBuffer->clear(0.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    const glm::mat4 deferredView = this->camera->calculateViewMatrix();
    const glm::mat4 deferredProjection = calculateProjectionMatrix();
    const glm::mat4 clipFromWorld = deferredProjection * deferredView;
    auto renderDeferredRenderable = [&](Renderable *obj) {
        if (obj == nullptr || !obj->canUseDeferredRendering()) {
            return;
        }

        if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
            terrain->setViewMatrix(deferredView);
            terrain->setProjectionMatrix(deferredProjection);
            terrain->renderDeferred(commandBuffer);
            return;
        }

        auto *coreObject = dynamic_cast<CoreObject *>(obj);
        if (coreObject != nullptr &&
            (!coreObject->isVisible || coreObject->isDecal() ||
             !coreObject->intersectsRenderFrustum(clipFromWorld)))
            return;

        auto programIt = deferredPrograms.find(obj);
        if (programIt == deferredPrograms.end()) {
            ShaderProgram renderableProgram = this->deferredProgram;
            renderableProgram.pipelines.clear();
            renderableProgram.currentPipeline = nullptr;
            programIt =
                deferredPrograms.emplace(obj, std::move(renderableProgram))
                    .first;
        }

        auto &pipelineEntry = deferredPipelines[obj];
        const auto culling = coreObject && coreObject->material.doubleSided
            ? opal::CullMode::None : this->cullMode;
        const int gbufferWidth = this->gBuffer->getWidth();
        const int gbufferHeight = this->gBuffer->getHeight();
        if (pipelineEntry.pipeline == nullptr ||
            pipelineEntry.culling != culling ||
            pipelineEntry.width != gbufferWidth ||
            pipelineEntry.height != gbufferHeight ||
            pipelineEntry.rasterizerMode != this->rasterizerMode) {
            auto deferredPipeline = opal::Pipeline::create();
            deferredPipeline->setViewport(0, 0, gbufferWidth, gbufferHeight);
            deferredPipeline->setCullMode(culling);
            pipelineEntry.culling = culling;
            deferredPipeline->setRasterizerMode(this->rasterizerMode);
            deferredPipeline->setFrontFace(this->deferredFrontFace);
            deferredPipeline->enableDepthTest(true);
            deferredPipeline->setDepthCompareOp(opal::CompareOp::Less);
            deferredPipeline->enableDepthWrite(true);
            pipelineEntry.pipeline =
                programIt->second.requestPipeline(deferredPipeline);
            pipelineEntry.width = gbufferWidth;
            pipelineEntry.height = gbufferHeight;
            pipelineEntry.rasterizerMode = this->rasterizerMode;
        }

        obj->setViewMatrix(deferredView);
        obj->setProjectionMatrix(deferredProjection);
        obj->setPipeline(pipelineEntry.pipeline);
        if (coreObject != nullptr &&
            (typeid(*coreObject) == typeid(CoreObject) ||
             typeid(*coreObject) == typeid(ModelMesh))) {
            coreObject->renderUsingProgram(getDeltaTime(), commandBuffer, false,
                                            programIt->second);
        } else if (coreObject != nullptr) {
            ShaderProgram originalProgram = coreObject->shaderProgram;
            coreObject->shaderProgram = programIt->second;
            coreObject->render(getDeltaTime(), commandBuffer, false);
            coreObject->shaderProgram = std::move(originalProgram);
        } else {
            obj->render(getDeltaTime(), commandBuffer, false);
        }
    };

    for (auto *obj : orderedDeferredRenderables) {
        renderDeferredRenderable(obj);
    }

    this->gBuffer->resolve();

    commandBuffer->endPass();
    this->gBuffer->unbind();
    renderMeshDecals(commandBuffer, deferredView, deferredProjection,
                     gBuffer->getWidth(), gBuffer->getHeight(), true);

    if (usesGlobalIllumination) {
        if (this->ddgiSystem == nullptr) {
            this->ddgiSystem = std::make_shared<photon::GlobalIllumination>();
            ddgiSystem->init();
        }

        static int ddgiLayoutCountdown = 0;
        static int ddgiRenderCountdown = 0;
        const int ddgiLayoutInterval = 4;
        const int ddgiRenderInterval = 1;

        bool needImmediateLayout = ddgiSystem->refreshLayout || ddgiSystem->probeRadianceBuffer == nullptr ||
                                   ddgiSystem->probeSpace == nullptr;
        if (needImmediateLayout || ddgiLayoutCountdown <= 0) {
            ddgiSystem->updateProbeLayout();
            ddgiSystem->refreshLayout = false;
            ddgiLayoutCountdown = ddgiLayoutInterval - 1;
        } else {
            ddgiLayoutCountdown--;
        }

        if (ddgiRenderCountdown <= 0) {
#ifdef VULKAN
            ddgiSystem->sunShadowAtlas.reset();
            auto *sun = currentScene->directionalLights.empty()
                ? (currentScene->isAtmosphereGlobalLightEnabled()
                       ? currentScene->atmosphere.getGlobalLight() : nullptr)
                : currentScene->directionalLights.front();
            if (sun && sun->doesCastShadows && sun->shadowRenderTarget &&
                !ddgiSystem->traceDirectShadows) {
                const auto &params = sun->shadowAtlasReady
                    ? sun->shadowCascades.front().params : sun->lastShadowParams;
                ddgiSystem->sunShadowAtlas = sun->shadowRenderTarget->texture.texture;
                ddgiSystem->sunShadowClip = params.lightProjection * params.lightView;
                ddgiSystem->sunShadowScale = sun->shadowAtlasReady ? .5f : 1.f;
                ddgiSystem->sunShadowBias = params.bias;
            }
#endif
            ddgiSystem->render(commandBuffer);
            ddgiRenderCountdown = ddgiRenderInterval - 1;
        } else {
            ddgiRenderCountdown--;
        }
    }

    this->renderSSAO(commandBuffer);

    auto targetRenderPass = opal::RenderPass::create();
    targetRenderPass->setFramebuffer(outputFramebuffer);
    outputFramebuffer->setDrawBuffers(2);
    commandBuffer->beginPass(targetRenderPass);

    outputFramebuffer->bind();
    outputFramebuffer->setViewport(0, 0, target->getWidth(),
                                   target->getHeight());
    commandBuffer->clearColor(0.0f, 0.0f, 0.0f, 1.0f);

    if (quadState == nullptr) {
        CoreVertex quadVertices[] = {
#if defined(METAL) || defined(VULKAN)
            {{-1.0f, 1.0f, 0.0f}, Color::white(), {0.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}, Color::white(), {0.0f, 1.0f}},
            {{1.0f, -1.0f, 0.0f}, Color::white(), {1.0f, 1.0f}},
            {{-1.0f, 1.0f, 0.0f}, Color::white(), {0.0f, 0.0f}},
            {{1.0f, -1.0f, 0.0f}, Color::white(), {1.0f, 1.0f}},
            {{1.0f, 1.0f, 0.0f}, Color::white(), {1.0f, 0.0f}}
#else
            {{-1.0f, 1.0f, 0.0f}, Color::white(), {0.0f, 1.0f}},
            {{-1.0f, -1.0f, 0.0f}, Color::white(), {0.0f, 0.0f}},
            {{1.0f, -1.0f, 0.0f}, Color::white(), {1.0f, 0.0f}},
            {{-1.0f, 1.0f, 0.0f}, Color::white(), {0.0f, 1.0f}},
            {{1.0f, -1.0f, 0.0f}, Color::white(), {1.0f, 0.0f}},
            {{1.0f, 1.0f, 0.0f}, Color::white(), {1.0f, 1.0f}}
#endif
        };

        quadBuffer = opal::Buffer::create(opal::BufferUsage::VertexBuffer,
                                          sizeof(quadVertices), quadVertices);
        quadState = opal::DrawingState::create(quadBuffer);
        quadState->setBuffers(quadBuffer, nullptr);

        opal::VertexAttribute positionAttr{
            .name = "deferredPosition",
            .type = opal::VertexAttributeType::Float,
            .offset = static_cast<unsigned int>(offsetof(CoreVertex, position)),
            .location = 0,
            .normalized = false,
            .size = 3,
            .stride = static_cast<unsigned int>(sizeof(CoreVertex)),
            .inputRate = opal::VertexBindingInputRate::Vertex,
            .divisor = 0};
        opal::VertexAttribute uvAttr{
            .name = "deferredUV",
            .type = opal::VertexAttributeType::Float,
            .offset = static_cast<unsigned int>(
                offsetof(CoreVertex, textureCoordinate)),
            .location = 2,
            .normalized = false,
            .size = 2,
            .stride = static_cast<unsigned int>(sizeof(CoreVertex)),
            .inputRate = opal::VertexBindingInputRate::Vertex,
            .divisor = 0};

        std::vector<opal::VertexAttributeBinding> bindings = {
            {.attribute = positionAttr, .sourceBuffer = quadBuffer},
            {.attribute = uvAttr, .sourceBuffer = quadBuffer}};
        quadState->configureAttributes(bindings);
    }

    if (lightPipeline == nullptr) {
        lightPipeline = opal::Pipeline::create();
    }
    lightPipeline = this->lightProgram.requestPipeline(lightPipeline);
    lightPipeline->setCullMode(opal::CullMode::None);
    lightPipeline->enableDepthTest(false);
    lightPipeline->enableDepthWrite(false);
    lightPipeline->enableBlending(false);
    lightPipeline->setViewport(0, 0, target->getWidth(), target->getHeight());
    lightPipeline->bind();

    lightPipeline->bindTexture2D("gPosition", this->gBuffer->gPosition.id, 0);
    lightPipeline->bindTexture2D("gNormal", this->gBuffer->gNormal.id, 1);
    lightPipeline->bindTexture2D("gAlbedoSpec", this->gBuffer->gAlbedoSpec.id,
                                 2);
    lightPipeline->bindTexture2D("gMaterial", this->gBuffer->gMaterial.id, 3);
    lightPipeline->bindTexture2D("gOptical", this->gBuffer->gOptical.id, 18);
    lightPipeline->bindTexture2D("gMedium", this->gBuffer->gMedium.id, 19);
    lightPipeline->bindTexture2D("gEmission", this->gBuffer->gEmission.id, 20);
    bool rayShadowsReady = usesGlobalIllumination && ddgiSystem &&
                           ddgiSystem->shadowVisibilityReady && ddgiSystem->shadowVisibility;
    lightPipeline->setUniform1i("uniforms.useRayTracedShadows", rayShadowsReady ? 1 : 0);
    lightPipeline->bindTexture("rayShadowMap", rayShadowsReady
        ? ddgiSystem->shadowVisibility->texture : this->gBuffer->gEmission.texture, 21);

    int boundTextures = 4;

    if (fallbackSSAOTexture == nullptr) {
        fallbackSSAOTexture = createFallbackSSAOTexture();
    }
    if (fallbackShadowCubemapTexture == nullptr) {
        fallbackShadowCubemapTexture = createFallbackShadowCubemapTexture();
    }
    if (fallbackIrradianceTexture == nullptr) {
        fallbackIrradianceTexture = createFallbackIrradianceTexture();
    }
    if (!this->ssaoCompatibilityFallback && this->ssaoBlurBuffer != nullptr &&
        this->ssaoBlurBuffer->texture.id != 0) {
        lightPipeline->bindTexture2D("ssao", this->ssaoBlurBuffer->texture.id,
                                     4);
    } else {
        lightPipeline->bindTexture2D("ssao", fallbackSSAOTexture->textureID, 4);
    }
    boundTextures++;
    for (int i = 0; i < 5; i++) {
        lightPipeline->bindTexture2D("texture" + std::to_string(i + 1),
                                     fallbackSSAOTexture->textureID,
                                     boundTextures + i);
        lightPipeline->bindTextureCubemap(
            "cubeMap" + std::to_string(i + 1),
            fallbackShadowCubemapTexture->textureID, 10 + i);
    }

    if (usesGlobalIllumination && ddgiSystem != nullptr &&
        ddgiSystem->probeSpace != nullptr &&
        ddgiSystem->irradianceMap != nullptr &&
        ddgiSystem->irradianceMap->texture != nullptr &&
        ddgiSystem->distanceMap != nullptr &&
        ddgiSystem->distanceMap->texture != nullptr) {
        lightPipeline->setUniform3f("ps.origin",
                                    ddgiSystem->probeSpace->originWorldSpace.x,
                                    ddgiSystem->probeSpace->originWorldSpace.y,
                                    ddgiSystem->probeSpace->originWorldSpace.z);
        lightPipeline->setUniform3f("ps.spacing",
                                    ddgiSystem->probeSpace->spacing.x,
                                    ddgiSystem->probeSpace->spacing.y,
                                    ddgiSystem->probeSpace->spacing.z);
        lightPipeline->setUniform3f("ps.probeCount",
                                    ddgiSystem->probeSpace->probeCount.x,
                                    ddgiSystem->probeSpace->probeCount.y,
                                    ddgiSystem->probeSpace->probeCount.z);
        lightPipeline->setUniform4f("ps.debugColor",
                                    ddgiSystem->probeSpace->debugColor.r,
                                    ddgiSystem->probeSpace->debugColor.g,
                                    ddgiSystem->probeSpace->debugColor.b,
                                    ddgiSystem->probeSpace->debugColor.a);
        lightPipeline->setUniform4f(
            "ps.atlasParams", (float)ddgiSystem->probeSpace->textureBorderSize,
            (float)ddgiSystem->probeSpace->probeResolution,
            (float)ddgiSystem->probeSpace->probesPerRow,
            (float)ddgiSystem->probeSpace->totalProbes());

        std::shared_ptr<opal::Texture> ddgiIrradianceTexture =
            ddgiSystem->irradianceMap->texture;
        std::shared_ptr<opal::Texture> ddgiDistanceTexture =
            ddgiSystem->distanceMap->texture;
        lightPipeline->bindTexture("irradianceMap", ddgiIrradianceTexture, 16);
        lightPipeline->bindTexture("ddgiDistanceMap", ddgiDistanceTexture, 17);
    } else {
        lightPipeline->setUniform3f("ps.origin", 0.0f, 0.0f, 0.0f);
        lightPipeline->setUniform3f("ps.spacing", 1.0f, 1.0f, 1.0f);
        lightPipeline->setUniform3f("ps.probeCount", 0.0f, 0.0f, 0.0f);
        lightPipeline->setUniform4f("ps.debugColor", 0.0f, 0.0f, 0.0f, 0.0f);
        lightPipeline->setUniform4f("ps.atlasParams", 0.0f, 0.0f, 0.0f, 0.0f);
        lightPipeline->bindTexture2D("irradianceMap",
                                     fallbackIrradianceTexture->textureID, 16);
        lightPipeline->bindTexture2D("ddgiDistanceMap",
                                     fallbackIrradianceTexture->textureID, 17);
    }

    lightPipeline->setUniform1i("useContactOcclusion",
                                this->ssaoCompatibilityFallback ? 1 : 0);

    int boundCubemaps = 0;

    Scene *scene = this->currentScene;
    const bool useAtmosphericSky = scene->isUsingAtmosphereSkybox();
    bindAtmosphericSky(*lightPipeline, scene);
    const glm::vec3 cameraForward(-deferredView[0][2], -deferredView[1][2], -deferredView[2][2]);
    lightPipeline->setUniform1f("uniforms.diffuseBounce", scene->environment.diffuseBounce);
    lightPipeline->setUniform1f("uniforms.sunShadowSoftness", scene->environment.sunShadowSoftness);
    lightPipeline->setUniform3f("uniforms.cameraForward", cameraForward.x,
                                cameraForward.y, cameraForward.z);
    lightPipeline->setUniformMat4f("uniforms.worldFromClip",
                                   glm::inverse(clipFromWorld));
    lightPipeline->setUniform1i("uniforms.useAutomaticAtmosphericAmbient",
                                useAtmosphericSky &&
                                    scene->isAutomaticAmbientEnabled());


    lightPipeline->setUniform3f("cameraPosition", getCamera()->position.x,
                                getCamera()->position.y,
                                getCamera()->position.z);

    // Set ambient light
    Color ambientColor = scene->getAmbientColor();
    float ambientIntensity = scene->getAmbientIntensity();
    if (scene->isAutomaticAmbientEnabled()) {
        ambientColor = scene->getAutomaticAmbientColor();
        ambientIntensity = scene->getAutomaticAmbientIntensity();
    }
    lightPipeline->setUniform4f("ambientLight.color", ambientColor.r,
                                ambientColor.g, ambientColor.b, 1.0f);
    lightPipeline->setUniform1f("ambientLight.intensity", ambientIntensity);

    // Set camera position
    lightPipeline->setUniform3f("cameraPosition", getCamera()->position.x,
                                getCamera()->position.y,
                                getCamera()->position.z);

    // Send directional lights using buffer binding
    auto directionalLights = scene->directionalLights;
    if (directionalLights.empty() && scene->atmosphere.isEnabled() &&
        scene->isAtmosphereGlobalLightEnabled()) {
        if (auto *sun = scene->atmosphere.getGlobalLight()) {
            directionalLights.push_back(sun);
        }
    }
    int dirLightCount = std::min((int)directionalLights.size(), 256);
    std::vector<GPUDirectionalLight> gpuDirLights;
    if (dirLightCount > 0) {
        gpuDirLights =
            buildGPUDirectionalLights(directionalLights, dirLightCount);
    } else if (scene->atmosphere.isEnabled() &&
               scene->isAtmosphereGlobalLightEnabled()) {
        const auto light = scene->atmosphere.getDirectionalLight();
        GPUDirectionalLight gpu{};
        gpu.direction = light.direction.toGlm();
        gpu.diffuse = glm::vec3(light.color.r, light.color.g, light.color.b);
        gpu.specular = gpu.diffuse;
        gpu.intensity = light.intensity;
        gpuDirLights.push_back(gpu);
        dirLightCount = 1;
    }
    const auto &clouds = scene->environment.globalClouds;
    const bool useGlobalClouds = clouds.enabled && clouds.coverage > 0.0f &&
                                 clouds.thickness > 0.0f && clouds.density > 0.0f &&
                                 clouds.maxDistance > 0.0f;
    const float cloudTime = getTime();
    auto bindGlobalClouds = [&](opal::Pipeline &pipeline) {
        pipeline.setUniform1i("globalClouds.enabled", useGlobalClouds);
        if (!useGlobalClouds) {
            return;
        }
        pipeline.setUniform4f("globalClouds.layer", clouds.baseHeight, clouds.thickness,
                              clouds.density, clouds.maxDistance);
        pipeline.setUniform4f("globalClouds.weather", std::clamp(clouds.coverage, 0.0f, 1.0f),
                              std::clamp(clouds.shadowStrength, 0.0f, 1.0f), 0.0f, 0.0f);
        pipeline.setUniform3f("globalClouds.windOffset", clouds.wind.x * cloudTime,
                              clouds.wind.y * cloudTime, clouds.wind.z * cloudTime);
    };
    bindGlobalClouds(*lightPipeline);
    lightPipeline->setUniform1i("directionalLightCount", dirLightCount);

    if (!gpuDirLights.empty()) {
        lightPipeline->bindBuffer("DirectionalLights", gpuDirLights);
    }

    // Send point lights using buffer binding
    int pointLightCount = std::min((int)scene->pointLights.size(), 256);
    lightPipeline->setUniform1i("pointLightCount", pointLightCount);

    if (pointLightCount > 0) {
        auto gpuPointLights =
            buildGPUPointLights(scene->pointLights, pointLightCount);
        lightPipeline->bindBuffer("PointLights", gpuPointLights);
    }

    // Send spotlights using buffer binding
    int spotlightCount = std::min((int)scene->spotlights.size(), 256);
    lightPipeline->setUniform1i("spotlightCount", spotlightCount);

    if (spotlightCount > 0) {
        auto gpuSpotLights =
            buildGPUSpotLights(scene->spotlights, spotlightCount);
        lightPipeline->bindBuffer("SpotLights", gpuSpotLights);
    }

    // Send area lights using buffer binding
    int areaLightCount = std::min((int)scene->areaLights.size(), 256);
    lightPipeline->setUniform1i("areaLightCount", areaLightCount);

    if (areaLightCount > 0) {
        auto gpuAreaLights =
            buildGPUAreaLights(scene->areaLights, areaLightCount);
        lightPipeline->bindBuffer("AreaLights", gpuAreaLights);
    }

    for (int i = 0; i < 5; i++) {
        std::string uniformName = "cubeMap" + std::to_string(i + 1);
        lightPipeline->setUniform1i(uniformName, i + 10);
    }

    int shadow2DSamplerIndex = 0;
    int boundParameters = 0;
    std::vector<GPUShadowParams> gpuShadowParams;
    gpuShadowParams.reserve(10);

    // Cycle though directional lights
    for (size_t lightIndex = 0; lightIndex < directionalLights.size();
         ++lightIndex) {
        auto *light = directionalLights[lightIndex];
        if (!light || !light->doesCastShadows) {
            continue;
        }
        if (light->shadowRenderTarget == nullptr) {
            continue;
        }
        if (boundTextures >= 16) {
            break;
        }

        if (shadow2DSamplerIndex >= 5) {
            break;
        }
        lightPipeline->bindTexture2D(
            "texture" + std::to_string(shadow2DSamplerIndex + 1),
            light->shadowRenderTarget->texture.id, boundTextures);
        const auto appendShadow = [&](const ShadowParams &params, glm::vec4 rect,
                                      glm::vec4 range) {
            GPUShadowParams shadow{};
            shadow.lightView = params.lightView;
            shadow.lightProjection = params.lightProjection;
            shadow.bias = params.bias;
            shadow.textureIndex = shadow2DSamplerIndex;
            shadow.lightIndex = static_cast<int>(lightIndex);
            shadow.lightType = 0;
            shadow.atlasRect = rect;
            shadow.cascadeRange = range;
            gpuShadowParams.push_back(shadow);
            ++boundParameters;
        };
        if (light->shadowAtlasReady) {
            const float scale = static_cast<float>(light->shadowRenderTarget->getWidth() / 2) /
                                light->shadowRenderTarget->getWidth();
            for (size_t i = 0; i < light->shadowCascades.size(); ++i) {
                const auto &cascade = light->shadowCascades[i];
                appendShadow(cascade.params, glm::vec4((i % 2) * scale, (i / 2) * scale,
                                                       scale, scale), cascade.range);
            }
        } else {
            appendShadow(light->lastShadowParams, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f), glm::vec4(0.0f));
        }

        shadow2DSamplerIndex++;
        boundTextures++;
    }

    // Cycle though spotlights
    for (size_t lightIndex = 0; lightIndex < scene->spotlights.size();
         ++lightIndex) {
        auto *light = scene->spotlights[lightIndex];
        if (!light->doesCastShadows) {
            continue;
        }
        if (light->shadowRenderTarget == nullptr) {
            continue;
        }
        if (boundTextures >= 16) {
            break;
        }

        if (shadow2DSamplerIndex >= 5) {
            break;
        }
        lightPipeline->bindTexture2D(
            "texture" + std::to_string(shadow2DSamplerIndex + 1),
            light->shadowRenderTarget->texture.id, boundTextures);
        ShadowParams shadowParams = light->lastShadowParams;
        GPUShadowParams gpuShadow{};
        gpuShadow.lightView = shadowParams.lightView;
        gpuShadow.lightProjection = shadowParams.lightProjection;
        gpuShadow.bias = shadowParams.bias;
        gpuShadow.textureIndex = shadow2DSamplerIndex;
        gpuShadow.farPlane = 0.0f;
        gpuShadow.lightIndex = static_cast<int>(lightIndex);
        gpuShadow.lightPos = glm::vec3(0.0f);
        gpuShadow.lightType = 1;
        gpuShadowParams.push_back(gpuShadow);

        boundParameters++;
        shadow2DSamplerIndex++;
        boundTextures++;
    }

    for (size_t lightIndex = 0; lightIndex < scene->areaLights.size();
         ++lightIndex) {
        auto *light = scene->areaLights[lightIndex];
        if (!light->doesCastShadows) {
            continue;
        }
        if (light->shadowRenderTarget == nullptr) {
            continue;
        }
        if (boundTextures >= 16) {
            break;
        }
        if (shadow2DSamplerIndex >= 5) {
            break;
        }

        lightPipeline->bindTexture2D(
            "texture" + std::to_string(shadow2DSamplerIndex + 1),
            light->shadowRenderTarget->texture.id, boundTextures);
        ShadowParams shadowParams = light->lastShadowParams;
        GPUShadowParams gpuShadow{};
        gpuShadow.lightView = shadowParams.lightView;
        gpuShadow.lightProjection = shadowParams.lightProjection;
        gpuShadow.bias = shadowParams.bias;
        gpuShadow.textureIndex = shadow2DSamplerIndex;
        gpuShadow.farPlane = 0.0f;
        gpuShadow.lightIndex = static_cast<int>(lightIndex);
        gpuShadow.lightPos = glm::vec3(0.0f);
        gpuShadow.lightType = 2;
        gpuShadowParams.push_back(gpuShadow);

        boundParameters++;
        shadow2DSamplerIndex++;
        boundTextures++;
    }

    for (size_t lightIndex = 0; lightIndex < scene->pointLights.size();
         ++lightIndex) {
        auto *light = scene->pointLights[lightIndex];
        if (!light->doesCastShadows) {
            continue;
        }
        if (light->shadowRenderTarget == nullptr) {
            continue;
        }
        if (boundCubemaps >= 5) {
            break;
        }

        lightPipeline->bindTextureCubemap(
            "cubeMap" + std::to_string(boundCubemaps + 1),
            light->shadowRenderTarget->texture.id, 10 + boundCubemaps);
        GPUShadowParams gpuShadow{};
        gpuShadow.lightView = glm::mat4(1.0f);
        gpuShadow.lightProjection = glm::mat4(1.0f);
        gpuShadow.bias = 0.0f;
        gpuShadow.textureIndex = boundCubemaps;
        gpuShadow.farPlane = light->distance;
        gpuShadow.lightIndex = static_cast<int>(lightIndex);
        gpuShadow.lightPos = glm::vec3(static_cast<float>(light->position.x),
                                       static_cast<float>(light->position.y),
                                       static_cast<float>(light->position.z));
        gpuShadow.lightType = 3;
        gpuShadowParams.push_back(gpuShadow);

        boundParameters++;
        boundCubemaps++;
    }

    lightPipeline->setUniform1i("shadowParamCount", boundParameters);
    lightPipeline->setUniform1i(
        "featureFlags", static_cast<int>(this->realtimePBRFeatureFlags));
    if (!gpuShadowParams.empty()) {
        lightPipeline->bindBuffer("ShadowParams", gpuShadowParams);
    }

    // Set texture units array using pipeline
    for (int i = 0; i < boundTextures && i < 16; i++) {
        std::string uniformName = "textures[" + std::to_string(i) + "]";
        lightPipeline->setUniform1i(uniformName, i);
    }

    // Bind skybox
    if (fallbackSkyboxTexture == nullptr) {
        fallbackSkyboxTexture = createFallbackSkyboxTexture();
    }
    if (scene->skybox != nullptr && scene->skybox->cubemap.id != 0) {
        lightPipeline->bindTextureCubemap("skybox", scene->skybox->cubemap.id,
                                          boundTextures);
        lightPipeline->setUniform1i("useIBL", 1);
    } else {
        lightPipeline->bindTextureCubemap(
            "skybox", fallbackSkyboxTexture->textureID, boundTextures);
        lightPipeline->setUniform1i("useIBL", useAtmosphericSky ? 1 : 0);
    }
    boundTextures++;

    lightPipeline->setUniform1f(
        "environment.rimLightIntensity",
        Window::mainWindow->currentScene->environment.rimLight.intensity);
    lightPipeline->setUniform3f(
        "environment.rimLightColor",
        Window::mainWindow->currentScene->environment.rimLight.color.r,
        Window::mainWindow->currentScene->environment.rimLight.color.g,
        Window::mainWindow->currentScene->environment.rimLight.color.b);
    lightPipeline->setUniform1f(
        "environment.bloomThreshold",
        Window::mainWindow->currentScene->environment.lightBloom.threshold);

    commandBuffer->bindDrawingState(quadState);
    commandBuffer->bindPipeline(lightPipeline);
    commandBuffer->draw(6, 1, 0, 0);
    commandBuffer->unbindDrawingState();

    bool targetPassActive = true;
    bool hasVolumetricTexture = false;
    bool hasSSRTexture = false;
    const auto &volumetricSettings = scene->environment.volumetricLighting;
    const auto &fog = scene->environment.fog;
    const bool useLightShafts = dirLightCount > 0 && volumetricSettings.enabled &&
                                volumetricSettings.density > 0.0f &&
                                volumetricSettings.weight > 0.0f &&
                                volumetricSettings.exposure > 0.0f;

    if (useGlobalClouds || useLightShafts || (fog.intensity > 0.0f && fog.maxDistance > 0.0f)) {
        if (volumetricProgram.shader == nullptr)
            volumetricProgram = ShaderProgram::fromDefaultShaders(
                AtlasVertexShader::Volumetric, AtlasFragmentShader::Volumetric);
        const int volumeWidth = useGlobalClouds ? (targetWidth + 1) / 2 : targetWidth;
        const int volumeHeight = useGlobalClouds ? (targetHeight + 1) / 2 : targetHeight;
        if (!volumetricBuffer || volumetricBuffer->getWidth() != volumeWidth ||
            volumetricBuffer->getHeight() != volumeHeight) {
            volumetricBuffer = std::make_shared<RenderTarget>(
                *this, RenderTargetType::Scene, 1024,
                Size2d{static_cast<float>(volumeWidth), static_cast<float>(volumeHeight)});
        }

        if (targetPassActive) {
            commandBuffer->endPass();
            targetPassActive = false;
        }
        auto volumetricRenderPass = opal::RenderPass::create();
        volumetricRenderPass->setFramebuffer(
            volumetricBuffer->getFramebuffer());
        volumetricBuffer->getFramebuffer()->setDrawBuffers(2);
        commandBuffer->beginPass(volumetricRenderPass);

        volumetricBuffer->bind();
        volumetricBuffer->getFramebuffer()->setViewport(
            0, 0, volumetricBuffer->getWidth(), volumetricBuffer->getHeight());
        commandBuffer->clearColor(0.0f, 0.0f, 0.0f, 0.0f);

        if (volumetricPipeline == nullptr) {
            volumetricPipeline = opal::Pipeline::create();
        }
        volumetricPipeline =
            this->volumetricProgram.requestPipeline(volumetricPipeline);
        volumetricPipeline->setCullMode(opal::CullMode::None);
        volumetricPipeline->enableDepthTest(false);
        volumetricPipeline->enableDepthWrite(false);
        volumetricPipeline->enableBlending(false);
        volumetricPipeline->bind();

        bindGlobalClouds(*volumetricPipeline);
        GPUDirectionalLight dirLight{};
        if (!gpuDirLights.empty()) {
            dirLight = gpuDirLights.front();
        } else if (useAtmosphericSky) {
            const auto sunLight = scene->atmosphere.getDirectionalLight();
            dirLight.direction = sunLight.direction.toGlm();
            dirLight.diffuse = glm::vec3(sunLight.color.r, sunLight.color.g, sunLight.color.b);
            dirLight.intensity = sunLight.intensity;
        }
        volumetricPipeline->setUniform1i("volume.orthographic", camera->useOrthographic);
        volumetricPipeline->setUniform1f("volume.fogDensity", std::max(fog.intensity, 0.0f));
        volumetricPipeline->setUniform1f("volume.fogMaxDistance", fog.intensity > 0.0f ? std::max(fog.maxDistance, 0.0f) : 0.0f);
        volumetricPipeline->setUniform3f("volume.fogColor", fog.color.r, fog.color.g, fog.color.b);
        const auto *sun = directionalLights.empty() ? nullptr : directionalLights.front();
        const bool hasShadow = useLightShafts && sun && sun->doesCastShadows &&
                               sun->shadowRenderTarget &&
                               sun->shadowRenderTarget->texture.id != 0;
        volumetricPipeline->bindTexture2D("sceneDepth", gBuffer->depthTexture.id, 0);
        volumetricPipeline->bindTexture2D(
            "sunShadow", hasShadow ? sun->shadowRenderTarget->texture.id
                                   : gBuffer->depthTexture.id, 1);
        volumetricPipeline->setUniformMat4f("volume.worldFromClip", glm::inverse(clipFromWorld));
        const bool nearShafts = hasShadow && sun->shadowAtlasReady &&
            volumetricSettings.maxDistance <= sun->shadowCascades.front().range.z;
        const auto *shadow = !hasShadow ? nullptr : nearShafts ?
            &sun->shadowCascades.front().params : &sun->lastShadowParams;
        volumetricPipeline->setUniformMat4f(
            "volume.lightFromWorld", shadow ? shadow->lightProjection * shadow->lightView
                                            : glm::mat4(1.0f));
        const float atlasScale = hasShadow && sun->shadowAtlasReady
            ? static_cast<float>(sun->shadowRenderTarget->getWidth() / 2) /
              sun->shadowRenderTarget->getWidth() : 1.0f;
        const float atlasOffset = !nearShafts && atlasScale < 1.0f ? atlasScale : 0.0f;
        volumetricPipeline->setUniform3f("volume.shadowTile", atlasOffset, atlasOffset, atlasScale);
        volumetricPipeline->setUniform1i("volume.hasShadow", hasShadow);
        volumetricPipeline->setUniform1f("volume.shadowBias",
                                         shadow ? shadow->bias : 0.0f);
        volumetricPipeline->setUniform3f("volume.cameraPosition", camera->position.x,
                                         camera->position.y, camera->position.z);
        const glm::vec3 direction = glm::dot(dirLight.direction, dirLight.direction) > 1e-8f
                                        ? -glm::normalize(dirLight.direction)
                                        : glm::vec3(0.0f, 1.0f, 0.0f);
        volumetricPipeline->setUniform3f("volume.lightDirection", direction.x,
                                         direction.y, direction.z);
        const glm::vec3 color = dirLight.diffuse * std::max(dirLight.intensity, 0.0f);
        volumetricPipeline->setUniform3f("volume.lightColor", color.r, color.g, color.b);
        const float sunElevation = static_cast<float>(scene->atmosphere.getSunAngle().y);
        const float daylight = useAtmosphericSky
                                   ? std::clamp(sunElevation * 5.0f + 0.22f, 0.0f, 1.0f)
                                   : 1.0f;
        const glm::vec3 cloudAmbient = glm::mix(glm::vec3(0.012f, 0.019f, 0.035f),
                                               glm::vec3(0.48f, 0.57f, 0.71f), daylight);
        volumetricPipeline->setUniform3f("volume.cloudAmbient", cloudAmbient.r,
                                         cloudAmbient.g, cloudAmbient.b);
        volumetricPipeline->setUniform1f("volume.density", useLightShafts ? volumetricSettings.density * 0.01f : 0.0f);
        volumetricPipeline->setUniform1f("volume.scattering",
                                         volumetricSettings.weight * volumetricSettings.exposure * 16.0f);
        volumetricPipeline->setUniform1f("volume.anisotropy",
                                         std::clamp(volumetricSettings.decay * 0.65f, 0.0f, 0.88f));
        volumetricPipeline->setUniform1f("volume.maxDistance", useLightShafts ? std::max(volumetricSettings.maxDistance, 1.0f) : 0.0f);
        volumetricPipeline->setUniform1f("volume.baseHeight", fog.baseHeight);
        volumetricPipeline->setUniform1f("volume.heightFalloff", std::max(fog.heightFalloff, 0.0f));
        commandBuffer->bindDrawingState(quadState);
        commandBuffer->bindPipeline(volumetricPipeline);
        commandBuffer->draw(6, 1, 0, 0);
        commandBuffer->unbindDrawingState();
        hasVolumetricTexture = true;
        commandBuffer->endPass();
    }

    const bool useRealtimeTransmission =
        (this->realtimePBRFeatureFlags & photon::Transmission) != 0;
    if (useSSR || useRealtimeTransmission || scene->environment.waterLevel) {
        const int quality = std::clamp(this->ssrQuality, 0, 2);
        if (!ssrFramebuffer || ssrFramebuffer->getWidth() != targetWidth ||
            ssrFramebuffer->getHeight() != targetHeight) {
            ssrFramebuffer = std::make_shared<RenderTarget>(
                *this, RenderTargetType::SSR, quality,
                Size2d{static_cast<float>(targetWidth), static_cast<float>(targetHeight)});
        }
        if (ssrProgram.shader == nullptr)
            ssrProgram = ShaderProgram::fromDefaultShaders(
                AtlasVertexShader::Light, AtlasFragmentShader::SSR);
        if (targetPassActive) {
            commandBuffer->endPass();
            targetPassActive = false;
        }
        auto ssrRenderPass = opal::RenderPass::create();
        ssrRenderPass->setFramebuffer(ssrFramebuffer->getFramebuffer());
        ssrFramebuffer->getFramebuffer()->setDrawBuffers(1);
        commandBuffer->beginPass(ssrRenderPass);

        ssrFramebuffer->bind();
        ssrFramebuffer->getFramebuffer()->setViewport(
            0, 0, ssrFramebuffer->getWidth(), ssrFramebuffer->getHeight());
        commandBuffer->clearColor(0.0f, 0.0f, 0.0f, 0.0f);

        if (ssrPipeline == nullptr) {
            ssrPipeline = opal::Pipeline::create();
        }
        ssrPipeline = this->ssrProgram.requestPipeline(ssrPipeline);
        ssrPipeline->setCullMode(opal::CullMode::None);
        ssrPipeline->enableDepthTest(false);
        ssrPipeline->enableDepthWrite(false);
        ssrPipeline->enableBlending(false);
        ssrPipeline->bind();

        ssrPipeline->bindTexture2D("gPosition", gBuffer->gPosition.id, 0);
        ssrPipeline->bindTexture2D("gNormal", gBuffer->gNormal.id, 1);
        ssrPipeline->bindTexture2D("gAlbedoSpec", gBuffer->gAlbedoSpec.id, 2);
        ssrPipeline->bindTexture2D("gMaterial", gBuffer->gMaterial.id, 3);
        ssrPipeline->bindTexture2D("sceneColor", target->texture.id, 4);
        const bool hasSSAO = !this->ssaoCompatibilityFallback && this->ssaoBlurBuffer &&
                             this->ssaoBlurBuffer->texture.id != 0;
        ssrPipeline->bindTexture2D("ssao", hasSSAO ? this->ssaoBlurBuffer->texture.id
                                                  : fallbackSSAOTexture->textureID, 5);
        ssrPipeline->bindTexture2D("gOptical", gBuffer->gOptical.id, 8);
        ssrPipeline->bindTexture2D("gMedium", gBuffer->gMedium.id, 9);
        if (scene->skybox != nullptr && scene->skybox->cubemap.id != 0) {
            ssrPipeline->bindTextureCubemap("skybox", scene->skybox->cubemap.id,
                                            6);
        } else {
            ssrPipeline->bindTextureCubemap(
                "skybox", fallbackSkyboxTexture->textureID, 6);
        }

        bindAtmosphericSky(*ssrPipeline, scene);
        bindGlobalClouds(*ssrPipeline);

        ssrPipeline->setUniformMat4f("projection", deferredProjection);
        ssrPipeline->setUniformMat4f("view", deferredView);
        ssrPipeline->setUniform3f("cameraPosition", camera->position.x,
                                  camera->position.y, camera->position.z);
        ssrPipeline->setUniform1f("nearPlane", camera->nearClip);
        ssrPipeline->setUniform1i("orthographic", camera->useOrthographic);
        ssrPipeline->setUniform3f("ambientSpecular", ambientColor.r * ambientIntensity,
                                  ambientColor.g * ambientIntensity, ambientColor.b * ambientIntensity);
        const bool useEnvironment = (realtimePBRFeatureFlags & photon::EnvironmentLighting) != 0 &&
                                    (useAtmosphericSky || (scene->skybox && scene->skybox->cubemap.id != 0));
        ssrPipeline->setUniform1i("environmentEnabled", useEnvironment);
        ssrPipeline->setUniform1i("ssaoEnabled", hasSSAO);
        ssrPipeline->setUniform1i("waterEnabled", scene->environment.waterLevel.has_value());
        ssrPipeline->setUniform1f("waterLevel", scene->environment.waterLevel.value_or(0.f));
        ssrPipeline->setUniform1f("waterTime", cloudTime);
        const auto *sun = directionalLights.empty() ? nullptr : directionalLights.front();
        const bool waterShadows = scene->environment.waterLevel && sun && sun->doesCastShadows &&
                                  sun->shadowRenderTarget && sun->shadowRenderTarget->texture.id != 0;
        const auto *shadow = !waterShadows ? nullptr : sun->shadowAtlasReady ?
            &sun->shadowCascades.front().params : &sun->lastShadowParams;
        ssrPipeline->bindTexture2D("waterShadow", shadow ? sun->shadowRenderTarget->texture.id
                                                         : gBuffer->depthTexture.id, 7);
        ssrPipeline->setUniform1f("waterShadowScale", shadow ? (sun->shadowAtlasReady ? .5f : 1.f) : 0.f);
        ssrPipeline->setUniform1f("waterShadowBias", shadow ? shadow->bias : 0.f);
        ssrPipeline->setUniformMat4f("waterShadowMatrix", shadow ? shadow->lightProjection * shadow->lightView
                                                               : glm::mat4(1.f));
        static constexpr float maxDistances[] = {20.0f, 35.0f, 60.0f};
        static constexpr int stepCounts[] = {18, 32, 56};
        static constexpr int binaryStepCounts[] = {4, 5, 6};
        static constexpr float roughnessLimits[] = {0.28f, 0.43f, 0.58f};
        ssrPipeline->setUniform1f("maxDistance", maxDistances[quality]);
        ssrPipeline->setUniform1i("steps", stepCounts[quality]);
        ssrPipeline->setUniform1i("binarySteps", binaryStepCounts[quality]);
        ssrPipeline->setUniform1f("maxRoughness", roughnessLimits[quality]);
        ssrPipeline->setUniform1i("debugMode", this->ssrDebugMode ? 1 : 0);
        ssrPipeline->setUniform1i("reflectionsEnabled", useSSR ? 1 : 0);
        ssrPipeline->setUniform1i("transmissionEnabled",
                                  useRealtimeTransmission ? 1 : 0);
        ssrPipeline->setUniform1i(
            "dispersionEnabled",
            (this->realtimePBRFeatureFlags & photon::Dispersion) != 0 ? 1 : 0);
        ssrPipeline->setUniform1i(
            "volumesEnabled",
            (this->realtimePBRFeatureFlags & photon::Volumes) != 0 ? 1 : 0);

        commandBuffer->bindDrawingState(quadState);
        commandBuffer->bindPipeline(ssrPipeline);
        commandBuffer->draw(6, 1, 0, 0);
        commandBuffer->unbindDrawingState();
        commandBuffer->endPass();
        hasSSRTexture = true;
    }

    target->volumetricLightTexture = Texture();
    target->volumetricDepthTexture = Texture();
    target->ssrTexture = Texture();
    if (hasVolumetricTexture && volumetricBuffer != nullptr) {
        target->volumetricLightTexture = volumetricBuffer->texture;
        if (useGlobalClouds) {
            target->volumetricDepthTexture = volumetricBuffer->brightTexture;
        }
    }
    if (hasSSRTexture && ssrFramebuffer != nullptr) {
        target->ssrTexture = ssrFramebuffer->texture;
    }
    target->gPosition = gBuffer->gPosition;

    if (targetPassActive) {
        commandBuffer->endPass();
    }
}
