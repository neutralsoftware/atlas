/*
 render_target.cpp
 As part of the Atlas project
 Created by Max Van den Eynde in 2025
 --------------------------------------------------
 Description: Functions and definitions for render targets
 Copyright (c) 2025 maxvdec
*/

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <vector>
#include "atlas/camera.h"
#include "atlas/core/shader.h"
#include "atlas/effect.h" // IWYU pragma: keep
#include "atlas/object.h"
#include "atlas/texture.h"
#include "atlas/tracer/data.h"
#include "atlas/tracer/log.h"
#include "atlas/units.h"
#include "atlas/window.h"
#include "opal/opal.h"

RenderTarget::RenderTarget(Window &window, RenderTargetType type,
                           int resolution, Size2d pixelSize) {
    creationResolution = resolution;
    atlas_log("Creating render target (type: " +
              std::to_string(static_cast<int>(type)) + ")");
    Size2d drawableSize = window.getSize();
    int fbWidth = static_cast<int>(drawableSize.width);
    int fbHeight = static_cast<int>(drawableSize.height);
    if (fbWidth <= 1 || fbHeight <= 1) {
        fbWidth = std::max(1, window.width);
        fbHeight = std::max(1, window.height);
    }

    float targetScale = window.getRenderScale();
    if (type == RenderTargetType::SSAO || type == RenderTargetType::SSAOBlur) {
        targetScale = window.getSSAORenderScale();
    } else if (type == RenderTargetType::SSR) {
        static constexpr float ssrScales[] = {0.67f, 0.85f, 1.0f};
        targetScale *= ssrScales[std::clamp(resolution, 0, 2)];
    }
    targetScale = std::clamp(targetScale, 0.1f, 1.0f);

    int scaledWidth = std::max(1, static_cast<int>(fbWidth * targetScale));
    int scaledHeight = std::max(1, static_cast<int>(fbHeight * targetScale));
    if (pixelSize.width > 0 && pixelSize.height > 0) {
        scaledWidth = std::max(1, static_cast<int>(pixelSize.width));
        scaledHeight = std::max(1, static_cast<int>(pixelSize.height));
    }
    const auto width = scaledWidth;
    const auto height = scaledHeight;
    int samples = 4;
#ifdef VULKAN
    if (type == RenderTargetType::Multisampled) {
        samples = opal::Texture::getSupportedSampleCount(
            {opal::TextureFormat::Rgba16F,
             opal::TextureFormat::DepthComponent24},
            samples);
        if (samples == 1) {
            type = RenderTargetType::Scene;
            atlas_warning("Viewport MSAA is unavailable for this GPU; using "
                          "single-sample rendering");
        }
    }
#endif
    this->type = type;

    if (type == RenderTargetType::Scene || type == RenderTargetType::SSR) {
        fb = opal::Framebuffer::create(width, height);
        std::vector<std::shared_ptr<opal::Texture>> colorTextures;
        for (unsigned int i = 0; i < 2; i++) {
            auto createdTexture = opal::Texture::create(
                opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F,
                width, height, opal::TextureDataFormat::Rgba, nullptr, 1);
            createdTexture->setFilterMode(opal::TextureFilterMode::Linear,
                                          opal::TextureFilterMode::Linear);
            createdTexture->setWrapMode(opal::TextureAxis::S,
                                        opal::TextureWrapMode::ClampToEdge);
            createdTexture->setWrapMode(opal::TextureAxis::T,
                                        opal::TextureWrapMode::ClampToEdge);
            opal::Attachment attachment;
            attachment.texture = createdTexture;
            attachment.type = opal::Attachment::Type::Color;
            colorTextures.push_back(createdTexture);
            fb->addAttachment(attachment);
        }

        auto newDepthTexture = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::DepthComponent24,
            width, height, opal::TextureDataFormat::DepthComponent, nullptr, 1);
        opal::Attachment depthAttachment;
        depthAttachment.texture = newDepthTexture;
        depthAttachment.type = opal::Attachment::Type::Depth;
        fb->addAttachment(depthAttachment);

        this->depthTexture.texture = newDepthTexture;
        this->depthTexture.id = newDepthTexture->textureID;
        this->depthTexture.creationData.width = scaledWidth;
        this->depthTexture.creationData.height = scaledHeight;
        this->depthTexture.type = TextureType::Depth;

        if (!fb->getStatus()) {
            atlas_error("Framebuffer is not complete for Scene render target");
            std::cerr << "Error: Framebuffer is not complete!" << std::endl;
        }

        texture.creationData.width = scaledWidth;
        texture.creationData.height = scaledHeight;
        texture.type = TextureType::Color;
        texture.texture = colorTextures[0];
        texture.id = colorTextures[0]->textureID;

        brightTexture.creationData.width = scaledWidth;
        brightTexture.creationData.height = scaledHeight;
        brightTexture.type = TextureType::Color;
        brightTexture.texture = colorTextures[1];
        brightTexture.id = colorTextures[1]->textureID;

        fb->unbind();
    } else if (type == RenderTargetType::Multisampled) {
        fb = opal::Framebuffer::create(width, height);

        auto msColor0 = opal::Texture::createMultisampled(
            opal::TextureFormat::Rgba16F, width, height, samples);
        auto msColor1 = opal::Texture::createMultisampled(
            opal::TextureFormat::Rgba16F, width, height, samples);

        opal::Attachment colorAttachment0;
        colorAttachment0.texture = msColor0;
        colorAttachment0.type = opal::Attachment::Type::Color;
        fb->addAttachment(colorAttachment0);

        opal::Attachment colorAttachment1;
        colorAttachment1.texture = msColor1;
        colorAttachment1.type = opal::Attachment::Type::Color;
        fb->addAttachment(colorAttachment1);

        auto msDepth = opal::Texture::createMultisampled(
            opal::TextureFormat::DepthComponent24, width, height, samples);

        opal::Attachment depthAttachment;
        depthAttachment.texture = msDepth;
        depthAttachment.type = opal::Attachment::Type::Depth;
        fb->addAttachment(depthAttachment);

        if (!fb->getStatus()) {
            std::cerr << "Error: Multisampled framebuffer is not complete!"
                      << std::endl;
        }

        this->msTexture.texture = msColor0;
        this->msTexture.id = msColor0->textureID;
        this->msTexture.creationData.width = scaledWidth;
        this->msTexture.creationData.height = scaledHeight;
        this->msTexture.type = TextureType::Color;

        this->msBrightTexture.texture = msColor1;
        this->msBrightTexture.id = msColor1->textureID;
        this->msBrightTexture.creationData.width = scaledWidth;
        this->msBrightTexture.creationData.height = scaledHeight;
        this->msBrightTexture.type = TextureType::Color;

        this->msDepthTexture.texture = msDepth;
        this->msDepthTexture.id = msDepth->textureID;
        this->msDepthTexture.creationData.width = scaledWidth;
        this->msDepthTexture.creationData.height = scaledHeight;
        this->msDepthTexture.type = TextureType::Depth;

        resolveFb = opal::Framebuffer::create(width, height);

        auto resolvedColor0 = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        resolvedColor0->setFilterMode(opal::TextureFilterMode::Linear,
                                      opal::TextureFilterMode::Linear);
        resolvedColor0->setWrapMode(opal::TextureAxis::S,
                                    opal::TextureWrapMode::ClampToEdge);
        resolvedColor0->setWrapMode(opal::TextureAxis::T,
                                    opal::TextureWrapMode::ClampToEdge);

        auto resolvedColor1 = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        resolvedColor1->setFilterMode(opal::TextureFilterMode::Linear,
                                      opal::TextureFilterMode::Linear);
        resolvedColor1->setWrapMode(opal::TextureAxis::S,
                                    opal::TextureWrapMode::ClampToEdge);
        resolvedColor1->setWrapMode(opal::TextureAxis::T,
                                    opal::TextureWrapMode::ClampToEdge);

        opal::Attachment resolveColorAttachment0;
        resolveColorAttachment0.texture = resolvedColor0;
        resolveColorAttachment0.type = opal::Attachment::Type::Color;
        resolveFb->addAttachment(resolveColorAttachment0);

        opal::Attachment resolveColorAttachment1;
        resolveColorAttachment1.texture = resolvedColor1;
        resolveColorAttachment1.type = opal::Attachment::Type::Color;
        resolveFb->addAttachment(resolveColorAttachment1);

        auto resolvedDepth = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::DepthComponent24,
            width, height, opal::TextureDataFormat::DepthComponent, nullptr, 1);
        resolvedDepth->setFilterMode(opal::TextureFilterMode::Linear,
                                     opal::TextureFilterMode::Linear);

        opal::Attachment resolveDepthAttachment;
        resolveDepthAttachment.texture = resolvedDepth;
        resolveDepthAttachment.type = opal::Attachment::Type::Depth;
        resolveFb->addAttachment(resolveDepthAttachment);

        if (!resolveFb->getStatus()) {
            std::cerr << "Error: Resolve framebuffer is not complete!"
                      << std::endl;
        }

        texture.texture = resolvedColor0;
        texture.id = resolvedColor0->textureID;
        texture.creationData.width = scaledWidth;
        texture.creationData.height = scaledHeight;
        texture.type = TextureType::Color;

        brightTexture.texture = resolvedColor1;
        brightTexture.id = resolvedColor1->textureID;
        brightTexture.creationData.width = scaledWidth;
        brightTexture.creationData.height = scaledHeight;
        brightTexture.type = TextureType::Color;

        this->depthTexture.texture = resolvedDepth;
        this->depthTexture.id = resolvedDepth->textureID;
        this->depthTexture.creationData.width = scaledWidth;
        this->depthTexture.creationData.height = scaledHeight;
        this->depthTexture.type = TextureType::Depth;

        resolveFb->unbind();
    } else if (this->type == RenderTargetType::Shadow) {
        int SHADOW_WIDTH = resolution, SHADOW_HEIGHT = resolution;

        fb = opal::Framebuffer::create(SHADOW_WIDTH, SHADOW_HEIGHT);

        auto depthMap = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::DepthComponent24,
            SHADOW_WIDTH, SHADOW_HEIGHT,
            opal::TextureDataFormat::DepthComponent, nullptr, 1);
        depthMap->setFilterMode(opal::TextureFilterMode::Nearest,
                                opal::TextureFilterMode::Nearest);
        depthMap->setWrapMode(opal::TextureAxis::S,
                              opal::TextureWrapMode::ClampToEdge);
        depthMap->setWrapMode(opal::TextureAxis::T,
                              opal::TextureWrapMode::ClampToEdge);

        opal::Attachment depthAttachment;
        depthAttachment.texture = depthMap;
        depthAttachment.type = opal::Attachment::Type::Depth;
        fb->addAttachment(depthAttachment);
        fb->disableColorBuffer();

        if (!fb->getStatus()) {
            std::cerr << "Error: Shadow framebuffer is not complete!"
                      << std::endl;
        }

        texture.texture = depthMap;
        texture.id = depthMap->textureID;
        texture.creationData = {
            .width = SHADOW_WIDTH, .height = SHADOW_HEIGHT, .channels = 1};
        texture.type = TextureType::Depth;

        fb->unbind();
    } else if (this->type == RenderTargetType::CubeShadow) {
        int SHADOW_WIDTH = resolution, SHADOW_HEIGHT = resolution;

        fb = opal::Framebuffer::create(SHADOW_WIDTH, SHADOW_HEIGHT);

        auto depthCubemap = opal::Texture::createDepthCubemap(
            opal::TextureFormat::DepthComponent24, SHADOW_WIDTH);

        fb->attachCubemap(depthCubemap, opal::Attachment::Type::Depth);
        fb->disableColorBuffer();

        if (!fb->getStatus()) {
            std::cerr << "Error: CubeShadow framebuffer is not complete!"
                      << std::endl;
        }

        texture.texture = depthCubemap;
        texture.id = depthCubemap->textureID;
        texture.creationData = {
            .width = SHADOW_WIDTH, .height = SHADOW_HEIGHT, .channels = 1};
        texture.type = TextureType::DepthCube;

        fb->unbind();
    } else if (this->type == RenderTargetType::GBuffer) {
        fb = opal::Framebuffer::create(width, height);

        auto positionTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba32F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        positionTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                   opal::TextureFilterMode::Nearest);
        positionTex->setWrapMode(opal::TextureAxis::S,
                                 opal::TextureWrapMode::ClampToEdge);
        positionTex->setWrapMode(opal::TextureAxis::T,
                                 opal::TextureWrapMode::ClampToEdge);

        opal::Attachment positionAttachment;
        positionAttachment.texture = positionTex;
        positionAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(positionAttachment);

        gPosition.texture = positionTex;
        gPosition.id = positionTex->textureID;
        gPosition.creationData.width = scaledWidth;
        gPosition.creationData.height = scaledHeight;
        gPosition.type = TextureType::Color;

        auto normalTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        normalTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                 opal::TextureFilterMode::Nearest);
        normalTex->setWrapMode(opal::TextureAxis::S,
                               opal::TextureWrapMode::ClampToEdge);
        normalTex->setWrapMode(opal::TextureAxis::T,
                               opal::TextureWrapMode::ClampToEdge);

        opal::Attachment normalAttachment;
        normalAttachment.texture = normalTex;
        normalAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(normalAttachment);

        gNormal.texture = normalTex;
        gNormal.id = normalTex->textureID;
        gNormal.creationData.width = scaledWidth;
        gNormal.creationData.height = scaledHeight;
        gNormal.type = TextureType::Color;

        auto albedoTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        albedoTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                 opal::TextureFilterMode::Nearest);
        albedoTex->setWrapMode(opal::TextureAxis::S,
                               opal::TextureWrapMode::ClampToEdge);
        albedoTex->setWrapMode(opal::TextureAxis::T,
                               opal::TextureWrapMode::ClampToEdge);

        opal::Attachment albedoAttachment;
        albedoAttachment.texture = albedoTex;
        albedoAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(albedoAttachment);

        gAlbedoSpec.texture = albedoTex;
        gAlbedoSpec.id = albedoTex->textureID;
        gAlbedoSpec.creationData.width = scaledWidth;
        gAlbedoSpec.creationData.height = scaledHeight;
        gAlbedoSpec.type = TextureType::Color;

        auto materialTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        materialTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                   opal::TextureFilterMode::Nearest);
        materialTex->setWrapMode(opal::TextureAxis::S,
                                 opal::TextureWrapMode::ClampToEdge);
        materialTex->setWrapMode(opal::TextureAxis::T,
                                 opal::TextureWrapMode::ClampToEdge);

        opal::Attachment materialAttachment;
        materialAttachment.texture = materialTex;
        materialAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(materialAttachment);

        gMaterial.texture = materialTex;
        gMaterial.id = materialTex->textureID;
        gMaterial.creationData.width = scaledWidth;
        gMaterial.creationData.height = scaledHeight;
        gMaterial.type = TextureType::Color;

        auto opticalTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        opticalTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                  opal::TextureFilterMode::Nearest);
        opticalTex->setWrapMode(opal::TextureAxis::S,
                                opal::TextureWrapMode::ClampToEdge);
        opticalTex->setWrapMode(opal::TextureAxis::T,
                                opal::TextureWrapMode::ClampToEdge);

        opal::Attachment opticalAttachment;
        opticalAttachment.texture = opticalTex;
        opticalAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(opticalAttachment);

        gOptical.texture = opticalTex;
        gOptical.id = opticalTex->textureID;
        gOptical.creationData.width = scaledWidth;
        gOptical.creationData.height = scaledHeight;
        gOptical.type = TextureType::Color;

        auto mediumTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        mediumTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                 opal::TextureFilterMode::Nearest);
        mediumTex->setWrapMode(opal::TextureAxis::S,
                               opal::TextureWrapMode::ClampToEdge);
        mediumTex->setWrapMode(opal::TextureAxis::T,
                               opal::TextureWrapMode::ClampToEdge);

        opal::Attachment mediumAttachment;
        mediumAttachment.texture = mediumTex;
        mediumAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(mediumAttachment);

        gMedium.texture = mediumTex;
        gMedium.id = mediumTex->textureID;
        gMedium.creationData.width = scaledWidth;
        gMedium.creationData.height = scaledHeight;
        gMedium.type = TextureType::Color;

        auto emissionTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, width,
            height, opal::TextureDataFormat::Rgba, nullptr, 1);
        emissionTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                   opal::TextureFilterMode::Nearest);
        emissionTex->setWrapMode(opal::TextureAxis::S, opal::TextureWrapMode::ClampToEdge);
        emissionTex->setWrapMode(opal::TextureAxis::T, opal::TextureWrapMode::ClampToEdge);
        opal::Attachment emissionAttachment;
        emissionAttachment.texture = emissionTex;
        emissionAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(emissionAttachment);
        gEmission.texture = emissionTex;
        gEmission.id = emissionTex->textureID;
        gEmission.creationData.width = scaledWidth;
        gEmission.creationData.height = scaledHeight;
        gEmission.type = TextureType::Color;

#ifdef VULKAN
        const unsigned int depthMipLevels = 1;
#else
        const unsigned int depthMipLevels =
            static_cast<unsigned int>(std::floor(std::log2(std::max(width, height)))) +
            1;
#endif
        auto gbufferDepth = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::DepthComponent24,
            width, height, opal::TextureDataFormat::DepthComponent, nullptr,
            depthMipLevels);
        gbufferDepth->setFilterMode(
            opal::TextureFilterMode::NearestMipmapNearest,
            opal::TextureFilterMode::Nearest);
        gbufferDepth->setWrapMode(opal::TextureAxis::S,
                                  opal::TextureWrapMode::ClampToEdge);
        gbufferDepth->setWrapMode(opal::TextureAxis::T,
                                  opal::TextureWrapMode::ClampToEdge);

        opal::Attachment gbufferDepthAttachment;
        gbufferDepthAttachment.texture = gbufferDepth;
        gbufferDepthAttachment.type = opal::Attachment::Type::Depth;
        fb->addAttachment(gbufferDepthAttachment);

        depthTexture.texture = gbufferDepth;
        depthTexture.id = gbufferDepth->textureID;
        depthTexture.creationData.width = scaledWidth;
        depthTexture.creationData.height = scaledHeight;
        depthTexture.type = TextureType::Depth;

        if (!fb->getStatus()) {
            std::cerr << "Error: GBuffer Framebuffer is not complete!"
                      << std::endl;
        }

        fb->unbind();
    } else if (this->type == RenderTargetType::SSAO) {
        fb = opal::Framebuffer::create(width, height);

        auto ssaoTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Red8, width,
            height, opal::TextureDataFormat::Red, nullptr, 1);
        ssaoTex->setFilterMode(opal::TextureFilterMode::Nearest,
                               opal::TextureFilterMode::Nearest);
        ssaoTex->setWrapMode(opal::TextureAxis::S,
                             opal::TextureWrapMode::ClampToEdge);
        ssaoTex->setWrapMode(opal::TextureAxis::T,
                             opal::TextureWrapMode::ClampToEdge);

        opal::Attachment ssaoAttachment;
        ssaoAttachment.texture = ssaoTex;
        ssaoAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(ssaoAttachment);

        if (!fb->getStatus()) {
            std::cerr << "Error: SSAO Framebuffer is not complete!"
                      << std::endl;
        }

        texture.texture = ssaoTex;
        texture.id = ssaoTex->textureID;
        texture.creationData.width = scaledWidth;
        texture.creationData.height = scaledHeight;
        texture.type = TextureType::SSAO;

        fb->unbind();
    } else if (this->type == RenderTargetType::SSAOBlur) {
        fb = opal::Framebuffer::create(width, height);

        auto ssaoBlurTex = opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Red8, width,
            height, opal::TextureDataFormat::Red, nullptr, 1);
        ssaoBlurTex->setFilterMode(opal::TextureFilterMode::Nearest,
                                   opal::TextureFilterMode::Nearest);
        ssaoBlurTex->setWrapMode(opal::TextureAxis::S,
                                 opal::TextureWrapMode::ClampToEdge);
        ssaoBlurTex->setWrapMode(opal::TextureAxis::T,
                                 opal::TextureWrapMode::ClampToEdge);

        opal::Attachment ssaoBlurAttachment;
        ssaoBlurAttachment.texture = ssaoBlurTex;
        ssaoBlurAttachment.type = opal::Attachment::Type::Color;
        fb->addAttachment(ssaoBlurAttachment);

        if (!fb->getStatus()) {
            std::cerr << "Error: SSAO Blur Framebuffer is not complete!"
                      << std::endl;
        }

        texture.texture = ssaoBlurTex;
        texture.id = ssaoBlurTex->textureID;
        texture.creationData.width = scaledWidth;
        texture.creationData.height = scaledHeight;
        texture.type = TextureType::SSAO;

        fb->unbind();
    } else {
        atlas_warning("Unknown render target type");
        return;
    }

    AllocationPacket packet;
    packet.description =
        "RenderTarget Type " + std::to_string(static_cast<int>(type));
    ;
    packet.sizeMb = (static_cast<float>(width) * static_cast<float>(height) *
                     4.0f /* bytes per pixel */) /
                    (1024.0f * 1024.0f);
    packet.kind = DebugResourceKind::RenderTarget;
    packet.frameNumber =
        window.device != nullptr ? window.device->frameCount : 0;
    packet.send();
}

void RenderTarget::resize(Window &window) {
    if (type == RenderTargetType::Shadow ||
        type == RenderTargetType::CubeShadow) {
        return;
    }
    auto displayedObject = object;
    auto savedEffects = std::move(effects);
    const RenderTargetType savedType = type;
    RenderTarget replacement(window, savedType, creationResolution);
    replacement.object = std::move(displayedObject);
    replacement.effects = std::move(savedEffects);
    *this = std::move(replacement);
    if (object != nullptr) {
        object->textures.clear();
        object->attachTexture(texture);
    }
}

void RenderTarget::display(Window &window, float zindex) {
    if (object == nullptr) {
        CoreObject obj;
        std::vector<CoreVertex> vertices = {
#if defined(METAL) || defined(VULKAN)
            {{1.0f, 1.0f, zindex}, Color::white(), {1.0f, 0.0f}},
            {{-1.0f, 1.0f, zindex}, Color::white(), {0.0f, 0.0f}},
            {{1.0f, -1.0f, zindex}, Color::white(), {1.0f, 1.0f}},
            {{1.0f, -1.0f, zindex}, Color::white(), {1.0f, 1.0f}},
            {{-1.0f, 1.0f, zindex}, Color::white(), {0.0f, 0.0f}},
            {{-1.0f, -1.0f, zindex}, Color::white(), {0.0f, 1.0f}}
#else
            {{1.0f, 1.0f, zindex}, Color::white(), {1.0f, 1.0f}},
            {{1.0f, -1.0f, zindex}, Color::white(), {1.0f, 0.0f}},
            {{-1.0f, 1.0f, zindex}, Color::white(), {0.0f, 1.0f}},
            {{1.0f, -1.0f, zindex}, Color::white(), {1.0f, 0.0f}},
            {{-1.0f, -1.0f, zindex}, Color::white(), {0.0f, 0.0f}},
            {{-1.0f, 1.0f, zindex}, Color::white(), {0.0f, 1.0f}}
#endif
        };
        VertexShader vertexShader =
            VertexShader::fromDefaultShader(AtlasVertexShader::Fullscreen);
        FragmentShader fragmentShader =
            FragmentShader::fromDefaultShader(AtlasFragmentShader::Fullscreen);
        vertexShader.fromDefaultShaderType = std::nullopt;
        fragmentShader.fromDefaultShaderType = std::nullopt;

        obj.createAndAttachProgram(vertexShader, fragmentShader);

        obj.attachTexture(this->texture);
        obj.attachVertices(vertices);
        obj.renderOnlyTexture();
        obj.show();
        obj.initialize();
        this->object = std::make_shared<CoreObject>(obj);
        window.addPreferencedObject(this);
    } else {
        this->object->show();
    }
}

void RenderTarget::resolve() {
    if (type == RenderTargetType::Multisampled && fb && resolveFb) {
        auto cb = Window::mainWindow->activeCommandBuffer;
        if (cb == nullptr) {
            cb = Window::mainWindow->device->acquireCommandBuffer();
        }
        for (int i = 0; i < 2; i++) {
            auto resolveAction =
                opal::ResolveAction::createForColorAttachment(fb, resolveFb, i);
            cb->performResolve(resolveAction);
        }

        auto depthResolveAction =
            opal::ResolveAction::createForDepth(fb, resolveFb);
        cb->performResolve(depthResolveAction);
    }

    if (type != RenderTargetType::Scene &&
        type != RenderTargetType::Multisampled) {
        return;
    }

    if (this->texture.texture != nullptr) {
#ifdef METAL
        this->texture.texture->setFilterMode(opal::TextureFilterMode::Linear,
                                             opal::TextureFilterMode::Linear);
#else
        this->texture.texture->automaticallyGenerateMipmaps();
        this->texture.texture->setFilterMode(
            opal::TextureFilterMode::LinearMipmapLinear,
            opal::TextureFilterMode::Linear);
#endif
    }
}

void RenderTarget::bind() {
    if (fb) {
        fb->bind();
        fb->setViewport();
    } else {
        auto defaultFb =
            Window::mainWindow->getDevice()->getDefaultFramebuffer();
        defaultFb->bind();
        defaultFb->setViewport(0, 0, texture.creationData.width,
                               texture.creationData.height);
    }
}

void RenderTarget::bindCubemapFace(int face) {
    if (fb && texture.texture != nullptr) {
        fb->attachCubemapFace(texture.texture, face,
                              opal::Attachment::Type::Depth);
        fb->bind();
        fb->setViewport();
    }
}

void RenderTarget::unbind() {
    if (fb) {
        fb->unbind();
    }
}

const std::shared_ptr<opal::Framebuffer> &RenderTarget::getFramebuffer() const {
    return fb;
}

const std::shared_ptr<opal::Framebuffer> &
RenderTarget::getResolveFramebuffer() const {
    return resolveFb;
}

int RenderTarget::getWidth() const {
    switch (type) {
    case RenderTargetType::Multisampled:
        return std::max(1, msTexture.creationData.width != 0
                               ? msTexture.creationData.width
                               : texture.creationData.width);
    case RenderTargetType::GBuffer:
        return std::max(1, gPosition.creationData.width);
    default:
        if (texture.creationData.width > 0) {
            return texture.creationData.width;
        }
        if (type == RenderTargetType::Scene &&
            brightTexture.creationData.width > 0) {
            return brightTexture.creationData.width;
        }
        if (type == RenderTargetType::Scene &&
            gMaterial.creationData.width > 0) {
            return gMaterial.creationData.width;
        }
        return 1;
    }
}

int RenderTarget::getHeight() const {
    switch (type) {
    case RenderTargetType::Multisampled:
        return std::max(1, msTexture.creationData.height != 0
                               ? msTexture.creationData.height
                               : texture.creationData.height);
    case RenderTargetType::GBuffer:
        return std::max(1, gPosition.creationData.height);
    default:
        if (texture.creationData.height > 0) {
            return texture.creationData.height;
        }
        if (type == RenderTargetType::Scene &&
            brightTexture.creationData.height > 0) {
            return brightTexture.creationData.height;
        }
        if (type == RenderTargetType::Scene &&
            gMaterial.creationData.height > 0) {
            return gMaterial.creationData.height;
        }
        return 1;
    }
}

void RenderTarget::hide() const {
    if (object != nullptr) {
        object->hide();
    } else {
        atlas_error("Render target object is null");
    }
}

void RenderTarget::show() const {
    if (object != nullptr) {
        object->show();
    } else {
        atlas_error("Render target object is null");
    }
}

void RenderTarget::render(float dt,
                          std::shared_ptr<opal::CommandBuffer> commandBuffer,
                          bool updatePipeline) {
    (void)updatePipeline;
    if (!object || !object->isVisible) {
        return;
    }
    if (commandBuffer == nullptr) {
        atlas_error("RenderTarget::render requires a valid command buffer");
        return;
    }

#ifdef METAL
    Scene *scene = Window::mainWindow != nullptr
                       ? Window::mainWindow->getCurrentScene()
                       : nullptr;
    bool supportsFastSpatialPath = effects.empty() && blurredTexture.id == 0 &&
                                   volumetricLightTexture.id == 0 &&
                                   ssrTexture.id == 0 && LUT.id == 0;
    if (scene != nullptr) {
        supportsFastSpatialPath =
            supportsFastSpatialPath && scene->environment.fog.intensity <= 0.0f;
    }
    if (Window::mainWindow != nullptr &&
        Window::mainWindow->isMetalUpscalingEnabled() &&
        supportsFastSpatialPath &&
        (type == RenderTargetType::Scene ||
         type == RenderTargetType::Multisampled) &&
        texture.texture != nullptr && texture.id != 0 &&
        commandBuffer->performSpatialUpscale(texture.texture)) {
        return;
    }
#endif

    CoreObject *obj = this->object.get();

    if (renderTargetPipeline == nullptr) {
        renderTargetPipeline = opal::Pipeline::create();
    }
    renderTargetPipeline =
        obj->shaderProgram.requestPipeline(renderTargetPipeline);
    int viewportX = 0;
    int viewportY = 0;
    int viewportWidth;
    if (Window::mainWindow)
        viewportWidth = Window::mainWindow->viewportWidth;
    else
        viewportWidth = 0;
    int viewportHeight;
    if (Window::mainWindow)
        viewportHeight = Window::mainWindow->viewportHeight;
    else
        viewportHeight = 0;
    if (Window::mainWindow != nullptr &&
        (viewportWidth <= 0 || viewportHeight <= 0)) {
        int fbWidth = 0;
        int fbHeight = 0;
        atlasGetWindowSizeInPixels(Window::mainWindow->windowRef, &fbWidth,
                                   &fbHeight);
        viewportWidth = fbWidth;
        viewportHeight = fbHeight;
    }
    if (Window::mainWindow != nullptr) {
        viewportX = Window::mainWindow->viewportX;
        viewportY = Window::mainWindow->viewportY;
    }
    if (viewportWidth <= 0 || viewportHeight <= 0) {
        viewportWidth = std::max(1, getWidth());
        viewportHeight = std::max(1, getHeight());
    }
    renderTargetPipeline->setViewport(viewportX, viewportY, viewportWidth,
                                      viewportHeight);
    renderTargetPipeline->setCullMode(opal::CullMode::None);
    renderTargetPipeline->enableDepthTest(false);
    renderTargetPipeline->enableDepthWrite(false);
    renderTargetPipeline->enableBlending(false);
    renderTargetPipeline->bind();

    Camera *camera = Window::mainWindow->camera;

    if (texture.type == TextureType::DepthCube) {
        renderTargetPipeline->bindTextureCubemap("cubeMap", texture.id, 10,
                                                 obj->id);
        renderTargetPipeline->setUniform1i("isCubeMap", 1);
    } else {
        if (texture.id == 0) {
            renderTargetPipeline->bindTexture2D("Texture", gMaterial.id, 0,
                                                obj->id);
            renderTargetPipeline->setUniform1i("isCubeMap", 0);
        } else {
            const auto colorId = presentationColor ? presentationColor->textureID : texture.id;
            renderTargetPipeline->bindTexture2D("Texture", colorId, 0,
                                                obj->id);
            renderTargetPipeline->setUniform1i("isCubeMap", 0);
        }

        renderTargetPipeline->bindTexture2D("BrightTexture", blurredTexture.id,
                                            1, obj->id);
        renderTargetPipeline->setUniform1i("hasBrightTexture",
                                           blurredTexture.id != 0 ? 1 : 0);

        bool pathTracingDepth = false;
        const bool usingPathTracing =
            Window::mainWindow != nullptr &&
            Window::mainWindow->usePathTracing;
#ifdef METAL
        pathTracingDepth =
            usingPathTracing &&
            Window::mainWindow->pathTracer != nullptr &&
            Window::mainWindow->pathTracer->getNormalDepthTexture() != nullptr &&
            Window::mainWindow->pathTracer->getNormalDepthTexture()->id != 0;
#endif
        const bool hasDepth =
            pathTracingDepth || (!usingPathTracing && depthTexture.id != 0);
        unsigned int depthTextureId = depthTexture.id;
#ifdef METAL
        if (pathTracingDepth) {
            depthTextureId =
                Window::mainWindow->pathTracer->getNormalDepthTexture()->id;
        }
#endif
        renderTargetPipeline->bindTexture2D("DepthTexture", depthTextureId, 2,
                                            obj->id);
        renderTargetPipeline->setUniform1i("hasDepthTexture", hasDepth ? 1 : 0);
        renderTargetPipeline->setUniform1i("depthIsLinear",
                                           pathTracingDepth ? 1 : 0);

        renderTargetPipeline->bindTexture2D(
            "VolumetricLightTexture", volumetricLightTexture.id, 3, obj->id);
        renderTargetPipeline->setUniform1i("hasVolumetricLightTexture",
                                           volumetricLightTexture.id != 0 ? 1
                                                                          : 0);

        renderTargetPipeline->bindTexture2D(
            "VolumetricDepthTexture",
            volumetricDepthTexture.id != 0 ? volumetricDepthTexture.id : texture.id, 7, obj->id);
        renderTargetPipeline->setUniform1i("hasVolumetricDepthTexture",
                                           volumetricDepthTexture.id != 0 ? 1 : 0);
        renderTargetPipeline->bindTexture2D("PositionTexture", gPosition.id, 4,
                                            obj->id);
        renderTargetPipeline->setUniform1i("hasPositionTexture",
                                           gPosition.id != 0 ? 1 : 0);

        renderTargetPipeline->bindTexture2D("SSRTexture", ssrTexture.id, 5,
                                            obj->id);
        renderTargetPipeline->setUniform1i("hasSSRTexture",
                                           ssrTexture.id != 0 ? 1 : 0);

        renderTargetPipeline->bindTexture2D("LUTTexture", LUT.id, 6, obj->id);
        renderTargetPipeline->setUniform1i("hasLUTTexture",
                                           LUT.id != 0 ? 1 : 0);

        const glm::mat4 projectionMatrix =
            Window::mainWindow->calculateProjectionMatrix();
        const glm::mat4 viewMatrix =
            Window::mainWindow->getCamera()->calculateViewMatrix();

        renderTargetPipeline->setUniformMat4f("projectionMatrix",
                                              projectionMatrix);
        renderTargetPipeline->setUniformMat4f("invProjectionMatrix",
                                              glm::inverse(projectionMatrix));

        renderTargetPipeline->setUniformMat4f("viewMatrix", viewMatrix);
        renderTargetPipeline->setUniformMat4f("invViewMatrix",
                                              glm::inverse(viewMatrix));
        renderTargetPipeline->setUniformMat4f(
            "lastViewMatrix", Window::mainWindow->lastViewMatrix);
        renderTargetPipeline->setUniform3f("cameraPosition", camera->position.x,
                                           camera->position.y,
                                           camera->position.z);

        renderTargetPipeline->setUniform1f("nearPlane", camera->nearClip);
        renderTargetPipeline->setUniform1f("farPlane", camera->farClip);
        renderTargetPipeline->setUniform1f("focusDepth", camera->focusDepth);
        renderTargetPipeline->setUniform1f("focusRange", camera->focusRange);

        renderTargetPipeline->setUniform1f("deltaTime", dt);
        renderTargetPipeline->setUniform1f("time",
                                           Window::mainWindow->getTime());

        int maxMipLevels = (int)std::floor(
            std::log2(std::max(Window::mainWindow->getSize().width,
                               Window::mainWindow->getSize().height)));
#ifdef METAL
        maxMipLevels = 0;
#endif

        renderTargetPipeline->setUniform1i("maxMipLevel", maxMipLevels);

        Scene *scene = Window::mainWindow->getCurrentScene();
        renderTargetPipeline->setUniform1i("environment.orthographic", camera->useOrthographic);
        renderTargetPipeline->setUniform1f("environment.fogBaseHeight",
                                           scene->environment.fog.baseHeight);
        renderTargetPipeline->setUniform1f("environment.fogHeightFalloff",
                                           scene->environment.fog.heightFalloff);
        renderTargetPipeline->setUniform1f("environment.fogMaxDistance",
                                           scene->environment.fog.maxDistance);
        renderTargetPipeline->setUniform1f("environment.fogIntensity",
                                           usingPathTracing ? 0.0f : scene->environment.fog.intensity);
        renderTargetPipeline->setUniform3f(
            "environment.fogColor", scene->environment.fog.color.r,
            scene->environment.fog.color.g, scene->environment.fog.color.b);
        renderTargetPipeline->setUniform4f(
            "environment.look", scene->environment.look.punch,
            scene->environment.look.saturation, scene->environment.look.lift,
            scene->environment.look.sharpness);
    }

    renderTargetPipeline->setUniform1i("TextureType",
                                       static_cast<int>(texture.type));
    const size_t effectCount = std::min(effects.size(), size_t{64});
    renderTargetPipeline->setUniform1i("EffectCount", effectCount);

    for (size_t i = 0; i < effectCount; i++) {
        std::string uniformName = "Effects[" + std::to_string(i) + "]";
        renderTargetPipeline->setUniform1i(uniformName,
                                           static_cast<int>(effects[i]->type));
        effects[i]->applyToProgram(obj->shaderProgram, i);
    }

    commandBuffer->bindDrawingState(obj->vao);
    commandBuffer->bindPipeline(renderTargetPipeline);
    commandBuffer->draw(static_cast<unsigned int>(obj->vertices.size()), 1, 0,
                        0, obj->id);
    commandBuffer->unbindDrawingState();

    renderTargetPipeline->enableDepthTest(true);
    renderTargetPipeline->bind();

    if (TracerServices::getInstance().isOk()) {
        DebugObjectPacket debugPacket;
        debugPacket.drawCallsForObject = 1;
        debugPacket.frameCount = Window::mainWindow != nullptr &&
                                         Window::mainWindow->device != nullptr
                                     ? Window::mainWindow->device->frameCount
                                     : 0;
        debugPacket.triangleCount = 2;
        debugPacket.vertexBufferSizeMb =
            static_cast<float>(sizeof(CoreVertex) * 6) / (1024.0f * 1024.0f);
        debugPacket.indexBufferSizeMb = 0.0f;
        debugPacket.textureCount =
            1 + (brightTexture.id != 0 ? 1 : 0) +
            (depthTexture.id != 0 ? 1 : 0) + (gPosition.id != 0 ? 1 : 0) +
            (ssrTexture.id != 0 ? 1 : 0) + (LUT.id != 0 ? 1 : 0);
        debugPacket.materialCount = 0;
        debugPacket.objectType = DebugObjectType::Other;
        debugPacket.objectId = obj->id;
        debugPacket.send();
    }
}
