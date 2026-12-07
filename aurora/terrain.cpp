//
// terrain.cpp
// As part of the Atlas project
// Created by Max Van den Eynde in 2025
// --------------------------------------------------
// Description: Terrain functions implementation
// Copyright (c) 2025 Max Van den Eynde
//
#include "aurora/terrain.h"

#include "atlas/tracer/data.h"
#include "atlas/tracer/log.h"
#include "atlas/window.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

void Terrain::initialize() {
    atlas_log("Initializing terrain");

    if (!data) {
        if (createdWithMap) {
            data = TerrainData::fromHeightmap(heightmap, 0.0f, maxPeak);
        } else {
            if (width < 2 || height < 2) {
                throw std::invalid_argument(
                    "Terrain dimensions must be at least 2");
            }
            auto generated = std::make_shared<TerrainData>(TerrainDataDescriptor{
                .width = static_cast<uint32_t>(width),
                .height = static_cast<uint32_t>(height),
            });
            if (generator) {
                for (uint32_t z = 0; z < generated->getHeight(); ++z) {
                    for (uint32_t x = 0; x < generated->getWidth(); ++x) {
                        const float elevation = std::clamp(
                            generator->generateHeight(x, z), 0.0f, 1.0f);
                        generated->setElevation(x, z, elevation * maxPeak);
                    }
                }
            }
            data = std::move(generated);
        }
    }

    auto mesh = data->generateMesh();
    auto vertices = opal::Buffer::create(
        opal::BufferUsage::VertexBuffer,
        mesh.vertices.size() * sizeof(TerrainVertex), mesh.vertices.data(),
        opal::MemoryUsageType::GPUOnly, id);
    auto indices = opal::Buffer::create(
        opal::BufferUsage::IndexArray, mesh.indices.size() * sizeof(uint32_t),
        mesh.indices.data(), opal::MemoryUsageType::GPUOnly, id);

    const std::vector<opal::VertexAttribute> attributes = {
        {.name = "position",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, position),
         .location = 0,
         .size = 3,
         .stride = sizeof(TerrainVertex)},
        {.name = "uv",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, uv),
         .location = 2,
         .size = 2,
         .stride = sizeof(TerrainVertex)},
    };
    auto state = opal::DrawingState::create(vertices, indices);
    state->configureAttributes({{attributes[0], vertices},
                                {attributes[1], vertices}});

    auto program = ShaderProgram::fromDefaultShaders(
        AtlasVertexShader::Terrain, AtlasFragmentShader::Terrain);
    auto pipeline = opal::Pipeline::create();
    pipeline->setShaderProgram(program.shader);
    pipeline->setVertexAttributes(
        attributes, {sizeof(TerrainVertex), opal::VertexBindingInputRate::Vertex});
    pipeline->setPrimitiveStyle(opal::PrimitiveStyle::Triangles);
    pipeline->enableDepthTest(true);
    pipeline->setDepthCompareOp(opal::CompareOp::Less);
    pipeline->enableDepthWrite(true);
    pipeline->setCullMode(opal::CullMode::Back);
    pipeline->setFrontFace(opal::FrontFace::CounterClockwise);
    pipeline->build();

    constexpr std::array<uint8_t, 16> checkerPixels = {
        210, 210, 210, 255, 65, 65, 65, 255,
        65, 65, 65, 255, 210, 210, 210, 255,
    };
    auto checker = opal::Texture::create(
        opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, 2, 2,
        opal::TextureDataFormat::Rgba, checkerPixels.data(), 1);
    checker->setWrapMode(opal::TextureAxis::S, opal::TextureWrapMode::Repeat);
    checker->setWrapMode(opal::TextureAxis::T, opal::TextureWrapMode::Repeat);
    checker->setFilterMode(opal::TextureFilterMode::Nearest,
                           opal::TextureFilterMode::Nearest);

    for (auto &biome : biomes) {
        biome.condition(biome);
    }

    drawingState = std::move(state);
    terrainPipeline = std::move(pipeline);
    checkerTexture = std::move(checker);
    vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    indexCount = static_cast<uint32_t>(mesh.indices.size());
    updateModelMatrix();
}

void Terrain::render(float, std::shared_ptr<opal::CommandBuffer> commandBuffer,
                     bool) {
    if (!isVisible || !drawingState) {
        return;
    }
    updateModelMatrix();

    commandBuffer->bindPipeline(terrainPipeline);
    terrainPipeline->setUniformMat4f("terrainTransform.model", model);
    terrainPipeline->setUniformMat4f("terrainTransform.view", view);
    terrainPipeline->setUniformMat4f("terrainTransform.projection", projection);

    const Size2d extent = data->getExtent();
    terrainPipeline->setUniform2f("terrain.textureRepeat",
                                  std::max(extent.width / 8.0f, 1.0f),
                                  std::max(extent.height / 8.0f, 1.0f));
    auto surface = checkerTexture;
    if (!biomes.empty() && biomes.front().useTexture &&
        biomes.front().texture.texture) {
        surface = biomes.front().texture.texture;
    }
    terrainPipeline->bindTexture("terrainSurface", surface, 0, id);

    commandBuffer->bindDrawingState(drawingState);
    commandBuffer->drawIndexed(indexCount, 1, 0, 0, 0, id);
    commandBuffer->unbindDrawingState();

    if (TracerServices::getInstance().isOk()) {
        DebugObjectPacket debugPacket{};
        debugPacket.drawCallsForObject = 1;
        debugPacket.frameCount = Window::mainWindow->device->frameCount;
        debugPacket.triangleCount = indexCount / 3;
        debugPacket.vertexBufferSizeMb =
            static_cast<float>(vertexCount * sizeof(TerrainVertex)) /
            (1024.0f * 1024.0f);
        debugPacket.indexBufferSizeMb =
            static_cast<float>(indexCount * sizeof(uint32_t)) /
            (1024.0f * 1024.0f);
        debugPacket.textureCount = 1;
        debugPacket.materialCount = 0;
        debugPacket.objectType = DebugObjectType::Terrain;
        debugPacket.objectId = id;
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
