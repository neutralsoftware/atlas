//
// terrain.cpp
// As part of the Atlas project
// Created by Max Van den Eynde in 2025
// --------------------------------------------------
// Description: Terrain functions implementation
// Copyright (c) 2025 Max Van den Eynde
//
#include <cstddef>
#include <cstdint>
#include <cmath>
#include "atlas/tracer/data.h"
#include "opal/opal.h"
#include "atlas/camera.h"
#include "atlas/core/shader.h"
#include "atlas/light.h"
#include "atlas/tracer/log.h"
#include "atlas/window.h"
#include "atlas/workspace.h"
#include <aurora/terrain.h>
#include <iostream>
#include <vector>
#include "stb/stb_image.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/string_cast.hpp>

void Terrain::initialize() {
    atlas_log("Initializing terrain");
    VertexShader vertexShader =
        VertexShader::fromDefaultShader(AtlasVertexShader::Terrain);
    FragmentShader fragmentShader =
        FragmentShader::fromDefaultShader(AtlasFragmentShader::Terrain);
    vertexShader.compile();
    fragmentShader.compile();
    terrainShader = ShaderProgram(vertexShader, fragmentShader);
    terrainShader.compile();

    mesh = data->generateMesh();

    int nChannels = 4;

    vertexBuffer = opal::Buffer::create(
        opal::BufferUsage::VertexBuffer,
        mesh.vertices.size() * sizeof(TerrainVertex), mesh.vertices.data(),
        opal::MemoryUsageType::GPUOnly, id);

    drawingState = opal::DrawingState::create(vertexBuffer, nullptr);

    std::vector<opal::VertexAttributeBinding> attributeBindings = {
        {opal::VertexAttribute{.name = "position",
                               .type = opal::VertexAttributeType::Float,
                               .offset = 0,
                               .location = 0,
                               .normalized = false,
                               .size = 3,
                               .stride = 5 * sizeof(float)},
         vertexBuffer},
        {opal::VertexAttribute{.name = "normal",
                               .type = opal::VertexAttributeType::Float,
                               .offset = 3 * sizeof(float),
                               .location = 1,
                               .normalized = false,
                               .size = 3,
                               .stride = 5 * sizeof(float)},
         vertexBuffer},
        {
            opal::VertexAttribute{.name = "texCoord",
                                  .type = opal::VertexAttributeType::Float,
                                  .offset = 6 * sizeof(float),
                                  .location = 2,
                                  .normalized = false,
                                  .size = 2,
                                  .stride = 8 * sizeof(float)},
        }};
    drawingState->configureAttributes(attributeBindings);

    patch_count = 4;
    updateModelMatrix();
}

void Terrain::render(float, std::shared_ptr<opal::CommandBuffer> commandBuffer,
                     bool updatePipeline) {
    (void)updatePipeline;
    if (!isVisible) {
        return;
    }
    updateModelMatrix();

    static std::shared_ptr<opal::Pipeline> terrainPipeline = nullptr;
    if (terrainPipeline == nullptr) {
        terrainPipeline = opal::Pipeline::create();
    }
    terrainPipeline = terrainShader.requestPipeline(terrainPipeline);

    terrainPipeline->enableDepthTest(true);
    terrainPipeline->setDepthCompareOp(opal::CompareOp::Less);
    terrainPipeline->enableDepthWrite(true);
    terrainPipeline->setCullMode(opal::CullMode::Back);
    terrainPipeline->setFrontFace(opal::FrontFace::Clockwise);
    terrainPipeline->setPrimitiveStyle(opal::PrimitiveStyle::Patches);
    terrainPipeline->setPatchVertices(patch_count);
    terrainPipeline->bind();

    commandBuffer->bindDrawingState(drawingState);

    terrainPipeline->setUniformMat4f("model", model);
    terrainPipeline->setUniformMat4f("view", view);
    terrainPipeline->setUniformMat4f("projection", projection);

    terrainPipeline->setUniform1f("maxPeak", maxPeak);
    terrainPipeline->setUniform1f("seaLevel", seaLevel);
    terrainPipeline->setUniform1i("isFromMap", createdWithMap ? 1 : 0);

    terrainPipeline->bindTexture2D("heightMap", terrainTexture.id, 0, id);
    terrainPipeline->bindTexture2D("moistureMap", moistureMapTexture.id, 1, id);
    terrainPipeline->bindTexture2D("temperatureMap", temperatureMapTexture.id,
                                   2, id);

    for (int i = 0; i < 12; i++) {
        terrainPipeline->setUniform1i("texture" + std::to_string(i), i + 4);
    }

    for (size_t i = 0; i < biomes.size(); i++) {
        Biome &biome = biomes[i];
        if (biome.useTexture) {
            terrainPipeline->setUniform1i(
                "biomes[" + std::to_string(i) + "].useTexture", 1);
            terrainPipeline->setUniform1i(
                "biomes[" + std::to_string(i) + "].textureId", i + 4);
            terrainPipeline->bindTexture2D("biomeTexture" + std::to_string(i),
                                           biome.texture.id, 3 + i, id);
        } else {
            terrainPipeline->setUniform1i(
                "biomes[" + std::to_string(i) + "].useTexture", 0);
        }
        std::string baseName = "biomes[" + std::to_string(i) + "]";
        terrainPipeline->setUniform1i(baseName + ".id", i);
        terrainPipeline->setUniform4f(baseName + ".tintColor",
                                      biomes[i].color.r, biomes[i].color.g,
                                      biomes[i].color.b, biomes[i].color.a);
        terrainPipeline->setUniform1f(baseName + ".minHeight",
                                      biomes[i].minHeight);
        terrainPipeline->setUniform1f(baseName + ".maxHeight",
                                      biomes[i].maxHeight);
        terrainPipeline->setUniform1f(baseName + ".minMoisture",
                                      biomes[i].minMoisture);
        terrainPipeline->setUniform1f(baseName + ".maxMoisture",
                                      biomes[i].maxMoisture);
        terrainPipeline->setUniform1f(baseName + ".minTemperature",
                                      biomes[i].minTemperature);
        terrainPipeline->setUniform1f(baseName + ".maxTemperature",
                                      biomes[i].maxTemperature);
    }
    terrainPipeline->setUniform1i("biomesCount", biomes.size());
    bool hasShadow = false;
    Window *mainWindow = Window::mainWindow;
    for (auto *dirLight : mainWindow->getCurrentScene()->directionalLights) {
        terrainPipeline->setUniform3f("lightDir", dirLight->direction.x,
                                      dirLight->direction.y,
                                      dirLight->direction.z);
        terrainPipeline->setUniform4f("directionalColor", dirLight->color.r,
                                      dirLight->color.g, dirLight->color.b,
                                      dirLight->color.a);
        terrainPipeline->setUniform1f("directionalIntensity",
                                      dirLight->color.a);
        if (!dirLight->doesCastShadows)
            continue;
        hasShadow = true;
        terrainPipeline->bindTexture2D(
            "shadowMap", dirLight->shadowRenderTarget->texture.id, 3, id);
        ShadowParams shadowParams =
            dirLight->calculateLightSpaceMatrix(mainWindow->renderables);
        terrainPipeline->setUniformMat4f("lightViewProj",
                                         shadowParams.lightProjection *
                                             shadowParams.lightView);
        terrainPipeline->setUniform1f("shadowBias", shadowParams.bias);
    }

    if (mainWindow->getCurrentScene()->directionalLights.size() > 0) {
        terrainPipeline->setUniform1i("hasLight", 1);
    } else {
        terrainPipeline->setUniform1i("hasLight", 0);
    }

    if (!hasShadow) {
        terrainPipeline->setUniform1i("useShadowMap", 0);
    } else {
        terrainPipeline->setUniform1i("useShadowMap", 1);
    }

    Camera *camera = mainWindow->getCamera();
    terrainPipeline->setUniform3f("viewDir", camera->getFrontVector().x,
                                  camera->getFrontVector().y,
                                  camera->getFrontVector().z);
    AmbientLight ambient = mainWindow->getCurrentScene()->ambientLight;
    terrainPipeline->setUniform1f("ambientStrength", ambient.intensity * 4.0);

    commandBuffer->drawPatches(patch_count * rez * rez, 0, id);
    commandBuffer->unbindDrawingState();

    terrainPipeline->setCullMode(opal::CullMode::Back);
    terrainPipeline->setFrontFace(opal::FrontFace::CounterClockwise);
    terrainPipeline->bind();

    if (TracerServices::getInstance().isOk()) {
        DebugObjectPacket debugPacket{};
        debugPacket.drawCallsForObject = 1;
        debugPacket.frameCount = Window::mainWindow->device->frameCount;
        debugPacket.triangleCount =
            static_cast<uint32_t>(patch_count * rez * rez) * 2;
        debugPacket.vertexBufferSizeMb =
            static_cast<float>(vertices.size() * sizeof(float)) /
            (1024.0f * 1024.0f);
        debugPacket.indexBufferSizeMb = 0.0f;
        debugPacket.textureCount = 3 + static_cast<uint32_t>(biomes.size());
        debugPacket.materialCount = 0;
        debugPacket.objectType = DebugObjectType::Terrain;
        debugPacket.objectId = this->id;
        debugPacket.send();
    }
}

void Terrain::lookAt(const Position3d &target, const Normal3d &up) {
    glm::vec3 pos = position.toGlm();
    glm::vec3 targetPos = target.toGlm();
    glm::vec3 upVec = up.toGlm();

    glm::vec3 forward = glm::normalize(targetPos - pos);
    glm::vec3 right = glm::normalize(glm::cross(forward, upVec));
    glm::vec3 realUp = glm::cross(right, forward);

    glm::mat3 rotMatrix;
    rotMatrix[0] = right;
    rotMatrix[1] = realUp;
    rotMatrix[2] = -forward;

    float pitch = glm::degrees(asin(glm::clamp(rotMatrix[2][1], -1.0f, 1.0f)));
    float yaw = 0.0f;
    float roll = 0.0f;

    if (abs(cos(glm::radians(pitch))) > 0.00001f) {
        yaw = glm::degrees(atan2(-rotMatrix[2][0], rotMatrix[2][2]));
        roll = glm::degrees(atan2(-rotMatrix[0][1], rotMatrix[1][1]));
    } else {
        yaw = glm::degrees(atan2(rotMatrix[1][0], rotMatrix[0][0]));
    }

    rotation = Rotation3d{pitch, yaw, roll};
    updateModelMatrix();
}

void Terrain::updateModelMatrix() {
    glm::mat4 scale_matrix = glm::scale(glm::mat4(1.0f), scale.toGlm());

    glm::mat4 rotation_matrix = glm::mat4(1.0f);
    rotation_matrix = glm::rotate(rotation_matrix, glm::radians(rotation.roll),
                                  glm::vec3(0, 0, 1));
    rotation_matrix = glm::rotate(rotation_matrix, glm::radians(rotation.pitch),
                                  glm::vec3(1, 0, 0));
    rotation_matrix = glm::rotate(rotation_matrix, glm::radians(rotation.yaw),
                                  glm::vec3(0, 1, 0));

    glm::mat4 translation_matrix =
        glm::translate(glm::mat4(1.0f), position.toGlm());

    this->model = translation_matrix * rotation_matrix * scale_matrix;
}
