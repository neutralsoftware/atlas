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
#include <limits>

namespace {
const std::vector<opal::VertexAttribute> &terrainAttributes() {
    static const std::vector<opal::VertexAttribute> attributes = {
        {.name = "position",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, position),
         .location = 0,
         .size = 3,
         .stride = sizeof(TerrainVertex)},
        {.name = "normal",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, normal),
         .location = 1,
         .size = 3,
         .stride = sizeof(TerrainVertex)},
        {.name = "uv",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, uv),
         .location = 2,
         .size = 2,
         .stride = sizeof(TerrainVertex)},
        {.name = "morphTarget",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, morphTarget),
         .location = 3,
         .size = 3,
         .stride = sizeof(TerrainVertex)},
        {.name = "morphNormal",
         .type = opal::VertexAttributeType::Float,
         .offset = offsetof(TerrainVertex, morphNormal),
         .location = 4,
         .size = 3,
         .stride = sizeof(TerrainVertex)},
    };
    return attributes;
}

bool chunkInFrustum(const glm::mat4 &rows, const glm::vec3 &center,
                    const glm::vec3 &extent) {
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : {-1.0f, 1.0f}) {
            glm::vec4 plane = rows[3] + sign * rows[axis];
#ifdef GLM_FORCE_DEPTH_ZERO_TO_ONE
            if (axis == 2 && sign > 0.0f)
                plane = rows[2];
#endif
            if (glm::dot(plane, glm::vec4(center, 1.0f)) +
                    glm::dot(glm::abs(glm::vec3(plane)), extent) < 0.0f)
                return false;
        }
    }
    return true;
}
}

std::shared_ptr<TerrainData> Terrain::generateData() const {
    if (createdWithMap)
        return TerrainData::fromHeightmap(heightmap, 0.0f, maxPeak, sampleSpacing);
    if (width < 2 || height < 2)
        throw std::invalid_argument("Terrain dimensions must be at least 2");

    const TerrainDataDescriptor descriptor{
        .width = static_cast<uint32_t>(width),
        .height = static_cast<uint32_t>(height),
        .spacing = sampleSpacing,
    };
    return generator ? TerrainData::fromGenerator(descriptor, *generator, maxPeak)
                     : std::make_shared<TerrainData>(descriptor);
}

void Terrain::prepareData() {
    if (!data)
        data = generateData();
}

void Terrain::resetChunks() {
    collision.clear();
    rayTracingGeometry = {};
    drawnHeightRevision = std::numeric_limits<uint64_t>::max();
    chunks.clear();
    chunkIndexBuffers.clear();
    renderTick = 0;
    const auto columns = data->getChunkColumns();
    const auto rows = data->getChunkRows();
    chunks.reserve(static_cast<size_t>(columns) * rows);
    for (uint32_t row = 0; row < rows; ++row) {
        for (uint32_t column = 0; column < columns; ++column) {
            const auto region = data->getChunkRegion(column, row);
            chunks.push_back({
                .region = region,
                .minimum = data->getSamplePosition(region.x, region.z).toGlm(),
                .maximum = data->getSamplePosition(region.endX, region.endZ).toGlm(),
            });
        }
    }
}

void Terrain::replaceData(std::shared_ptr<TerrainData> replacement) {
    if (!replacement)
        throw std::invalid_argument("Terrain requires valid terrain data");
    data = std::move(replacement);
    resetChunks();
}

void Terrain::initialize() {
    atlas_log("Initializing terrain");
    prepareData();
    resetChunks();

    const auto createPipeline = [](AtlasFragmentShader fragment) {
        auto program = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Terrain, fragment);
        auto pipeline = opal::Pipeline::create();
        pipeline->setShaderProgram(program.shader);
        pipeline->setVertexAttributes(
            terrainAttributes(), {sizeof(TerrainVertex), opal::VertexBindingInputRate::Vertex});
        pipeline->setPrimitiveStyle(opal::PrimitiveStyle::Triangles);
        pipeline->enableDepthTest(true);
        pipeline->setDepthCompareOp(opal::CompareOp::Less);
        pipeline->enableDepthWrite(true);
        const bool shadow = fragment == AtlasFragmentShader::Empty ||
                            fragment == AtlasFragmentShader::TerrainPointShadow;
        pipeline->setCullMode(shadow ? opal::CullMode::None : opal::CullMode::Back);
        if (shadow) {
            pipeline->enablePolygonOffset(true);
            pipeline->setPolygonOffset(1.0f, 1.0f);
        }
        pipeline->setFrontFace(opal::FrontFace::CounterClockwise);
        pipeline->build();
        return pipeline;
    };
    terrainPipeline = createPipeline(AtlasFragmentShader::Terrain);
    deferredTerrainPipeline = createPipeline(AtlasFragmentShader::TerrainDeferred);
    shadowTerrainPipeline = createPipeline(AtlasFragmentShader::Empty);
    pointShadowTerrainPipeline = createPipeline(AtlasFragmentShader::TerrainPointShadow);

    const auto solidTexture = [](const std::array<uint8_t, 4> &pixel) {
        return opal::Texture::create(
            opal::TextureType::Texture2D, opal::TextureFormat::Rgba8, 1, 1,
            opal::TextureDataFormat::Rgba, pixel.data(), 1);
    };
    whiteTexture = solidTexture({255, 255, 255, 255});
    emptyPaintTexture = solidTexture({0, 0, 0, 0});

    for (auto &biome : biomes) {
        biome.condition(biome);
    }

    updateModelMatrix();
}

Terrain::ChunkLod Terrain::uploadChunk(const Chunk &chunk, uint32_t level) {
    auto mesh = data->generateChunkMesh(chunk.region, level);
    auto vertices = opal::Buffer::create(
        opal::BufferUsage::VertexBuffer,
        mesh.vertices.size() * sizeof(TerrainVertex), mesh.vertices.data(),
        opal::MemoryUsageType::GPUOnly, id);
    const auto &region = chunk.region;
    const auto columnCount = region.endX - region.x;
    const auto rowCount = region.endZ - region.z;
    const auto layout = ((columnCount - 1) * TerrainData::chunkCells + rowCount - 1) *
                        TerrainData::lodCount + level;
    auto indices = chunkIndexBuffers.find(layout);
    if (indices == chunkIndexBuffers.end()) {
        auto buffer = opal::Buffer::create(
            opal::BufferUsage::IndexArray, mesh.indices.size() * sizeof(uint32_t),
            mesh.indices.data(), opal::MemoryUsageType::GPUOnly, id);
        indices = chunkIndexBuffers.emplace(layout, std::move(buffer)).first;
    }
    auto state = opal::DrawingState::create(vertices, indices->second);
    std::vector<opal::VertexAttributeBinding> bindings;
    for (const auto &attribute : terrainAttributes())
        bindings.push_back({attribute, vertices});
    state->configureAttributes(bindings);
    return {std::move(state), static_cast<uint32_t>(mesh.vertices.size()),
            static_cast<uint32_t>(mesh.indices.size()), chunk.boundsRevision,
            renderTick};
}

void Terrain::render(float, std::shared_ptr<opal::CommandBuffer> commandBuffer,
                     bool) {
    renderChunks(commandBuffer, terrainPipeline, false);
}

void Terrain::renderDeferred(const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    renderChunks(commandBuffer, deferredTerrainPipeline, true);
}

void Terrain::renderShadow(const std::shared_ptr<opal::CommandBuffer> &commandBuffer,
                           const glm::mat4 &lightView, const glm::mat4 &lightProjection,
                           int x, int y, int width, int height, const glm::vec4 &pointLight) {
    const auto &pipeline = pointLight.w > 0.0f ? pointShadowTerrainPipeline : shadowTerrainPipeline;
    if (!pipeline)
        return;

    const auto previousView = view;
    const auto previousProjection = projection;
    view = lightView;
    projection = lightProjection;
    pipeline->setViewport(x, y, width, height);
    if (pointLight.w > 0.0f)
        pipeline->setUniform4f("terrainPointShadow.light", pointLight.x, pointLight.y,
                               pointLight.z, pointLight.w);
    renderChunks(commandBuffer, pipeline, false, true);
    view = previousView;
    projection = previousProjection;
}

void Terrain::renderChunks(const std::shared_ptr<opal::CommandBuffer> &commandBuffer,
                           const std::shared_ptr<opal::Pipeline> &pipeline, bool deferred,
                           bool shadow) {
    if (!pipeline || !isVisible) {
        return;
    }
    if (!shadow)
        ++renderTick;
    updateModelMatrix();
    auto *window = Window::mainWindow;
    if (const auto revision = data->getRevision(); drawnHeightRevision != revision) {
        drawnHeightRevision = revision;
        if (window) {
            window->shadowMapsDirty = true;
            window->ssaoMapsDirty = true;
        }
    }
    const auto determinant = glm::determinant(glm::mat3(model));
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return;

    const auto camera = shadow && window && window->camera
        ? window->camera->position.toGlm() : glm::vec3(glm::inverse(view)[3]);
    const auto clipRows = glm::transpose(projection * view * model);
    const auto absoluteModel = glm::mat3(glm::abs(glm::vec3(model[0])),
                                        glm::abs(glm::vec3(model[1])),
                                        glm::abs(glm::vec3(model[2])));
    const auto conservativeHeights = data->getConservativeElevationRange();
    const auto visibleDistance = [&](const glm::vec3 &minimum, const glm::vec3 &maximum) {
        const auto center = minimum * 0.5f + maximum * 0.5f;
        const auto extent = maximum * 0.5f - minimum * 0.5f;
        if (!chunkInFrustum(clipRows, center, extent))
            return std::numeric_limits<float>::infinity();

        const auto worldCenter = glm::vec3(model * glm::vec4(center, 1.0f));
        const auto cameraOffset = glm::max(
            glm::abs(camera - worldCenter) - absoluteModel * extent, glm::vec3(0));
        const float distance = glm::length(cameraOffset);
        return (shadow || renderDistance <= 0.0f || distance <= renderDistance)
            ? distance : std::numeric_limits<float>::infinity();
    };
    const auto gridColumns = data->getChunkColumns();
    struct VisibleChunk {
        Chunk *chunk;
        float distance;
    };
    std::vector<VisibleChunk> visible;
    for (size_t i = 0; i < chunks.size(); ++i) {
        auto &chunk = chunks[i];
        for (auto &lod : chunk.lods) {
            if (lod.state && renderTick - lod.lastUsed > 90)
                lod = {};
        }
        if (std::ranges::none_of(chunk.lods, [](const auto &lod) { return lod.state != nullptr; })) {
            chunk.paintTexture.reset();
            chunk.paintRevision = 0;
        }
        if (!isVisible)
            continue;

        const auto revision = data->getHeightRevision(
            static_cast<uint32_t>(i % gridColumns),
            static_cast<uint32_t>(i / gridColumns));
        if (!chunk.boundsReady || chunk.boundsRevision != revision) {
            auto minimum = chunk.minimum;
            auto maximum = chunk.maximum;
            minimum.y = conservativeHeights.x;
            maximum.y = conservativeHeights.y;
            if (!std::isfinite(visibleDistance(minimum, maximum)))
                continue;

            const auto &region = chunk.region;
            if (minimum.y != maximum.y) {
                minimum.y = maximum.y = data->getElevation(region.x, region.z);
                const auto samples = data->getSamples();
                const auto width = data->getWidth();
                for (uint32_t z = region.z; z <= region.endZ; ++z) {
                    const auto row = samples.subspan(static_cast<size_t>(z) * width + region.x,
                                                     region.endX - region.x + 1);
                    const auto [low, high] = std::ranges::minmax_element(row);
                    minimum.y = std::min(minimum.y, *low);
                    maximum.y = std::max(maximum.y, *high);
                }
            }
            chunk.minimum = minimum;
            chunk.maximum = maximum;
            chunk.boundsRevision = revision;
            chunk.boundsReady = true;
        }

        const float distance = visibleDistance(chunk.minimum, chunk.maximum);
        if (std::isfinite(distance))
            visible.push_back({&chunk, distance});
    }

    if (visible.empty())
        return;

    std::ranges::sort(visible, {}, &VisibleChunk::distance);
    pipeline->setFrontFace(determinant < 0.0f
        ? opal::FrontFace::Clockwise : opal::FrontFace::CounterClockwise);
    commandBuffer->bindPipeline(pipeline);
    pipeline->setUniformMat4f("terrainTransform.model", model);
    pipeline->setUniformMat4f("terrainTransform.view", view);
    pipeline->setUniformMat4f("terrainTransform.projection", projection);

    const Size2d extent = data->getExtent();
    pipeline->setUniform2f("terrainTransform.inverseExtent",
                                  1.0f / extent.width, 1.0f / extent.height);
    const bool showBrush = !shadow && window && window->getSelectedEditorObject() == this;
    if (!shadow) {
        const glm::mat4 normalTransform(glm::transpose(glm::inverse(glm::mat3(model))));
        pipeline->setUniformMat4f("terrain.normalTransform", normalTransform);
        const auto inverseModel = glm::inverse(model);
        const glm::vec3 localCamera(inverseModel * glm::vec4(camera, 1.0f));
        pipeline->setUniform3f("terrain.localCamera", localCamera.x, localCamera.y, localCamera.z);
        const glm::vec3 viewDirection = glm::mat3(glm::inverse(view))[2];
        const glm::vec3 localViewDirection = glm::mat3(inverseModel) * viewDirection;
        const bool orthographic = window && window->camera && window->camera->useOrthographic;
        pipeline->setUniform4f("terrain.localViewDirection", localViewDirection.x,
                               localViewDirection.y, localViewDirection.z,
                               orthographic ? 1.0f : 0.0f);
        bindTerrainMaterials(pipeline, deferred);
        pipeline->setUniform4f("terrain.brush", brushPreview.x, brushPreview.y,
                               brushPreview.z, showBrush ? brushPreview.w : 0.0f);
        pipeline->setUniform2f("terrain.brushScale", std::abs(scale.x), std::abs(scale.z));
    }

    uint32_t detailUploadsRemaining = 8;
    uint32_t coverageUploadsRemaining = 64;
    uint32_t drawCount = 0;
    uint64_t vertexCount = 0;
    uint64_t indexCount = 0;
    const float threshold = std::isfinite(lodDistance) ? std::max(lodDistance, 1.0f) : 96.0f;
    for (const auto &[chunk, distance] : visible) {
        const glm::vec2 brushOffset = glm::max(
            glm::max(glm::vec2(chunk->minimum.x, chunk->minimum.z) - glm::vec2(brushPreview),
                     glm::vec2(brushPreview) - glm::vec2(chunk->maximum.x, chunk->maximum.z)),
            glm::vec2(0.0f)) * glm::abs(glm::vec2(scale.x, scale.z));
        const bool brushing = showBrush && brushPreview.w > 0.0f &&
                              glm::length(brushOffset) <= brushPreview.z;
        const auto localCenter = (chunk->minimum + chunk->maximum) * 0.5f;
        const auto localExtent = (chunk->maximum - chunk->minimum) * 0.5f;
        const bool nearPhysics = distance > threshold && hasNearbyMovingBodies(
            glm::vec3(model * glm::vec4(localCenter, 1.0f)), absoluteModel * localExtent);
        const float continuousLod = brushing || nearPhysics ? 0.0f :
            std::log2(std::max(distance / threshold, 1.0f));
        const auto level = static_cast<uint32_t>(
            std::min(continuousLod, static_cast<float>(TerrainData::lodCount - 1)));
        const float morph =
            glm::smoothstep(0.0f, 1.0f, continuousLod - static_cast<float>(level));
        if (shadow) {
            auto &depth = chunk->lods[level];
            if (!depth.state || depth.revision != chunk->boundsRevision)
                depth = uploadChunk(*chunk, level);
            depth.lastUsed = renderTick;
            pipeline->setUniform1f("terrainTransform.morph", morph);
            commandBuffer->bindDrawingState(depth.state);
            commandBuffer->drawIndexed(depth.indexCount, 1, 0, 0, 0, id);
            continue;
        }
        auto &requested = chunk->lods[level];
        auto *draw = &requested;
        if (!requested.state || requested.revision != chunk->boundsRevision) {
            for (auto &alternative : chunk->lods) {
                if (alternative.state && alternative.revision == chunk->boundsRevision) {
                    draw = &alternative;
                    break;
                }
            }
            if (!draw->state && distance > threshold && coverageUploadsRemaining > 0) {
                draw = &chunk->lods.back();
                *draw = uploadChunk(*chunk, TerrainData::lodCount - 1);
                --coverageUploadsRemaining;
            } else if (detailUploadsRemaining > 0) {
                requested = uploadChunk(*chunk, level);
                draw = &requested;
                --detailUploadsRemaining;
            }
        }
        if (!draw->state)
            continue;

        const auto &region = chunk->region;
        const auto paintRevision = data->getPaintRevision(region.x / TerrainData::chunkCells,
                                                         region.z / TerrainData::chunkCells);
        if (chunk->paintRevision != paintRevision) {
            updateChunkPaint(*chunk);
            chunk->paintRevision = paintRevision;
        }
        const float paintWidth = static_cast<float>(region.endX - region.x + 1);
        const float paintHeight = static_cast<float>(region.endZ - region.z + 1);
        pipeline->setUniform4f(
            "terrain.paintUV", (data->getWidth() - 1) / paintWidth,
            (data->getHeight() - 1) / paintHeight,
            (0.5f - region.x) / paintWidth, (0.5f - region.z) / paintHeight);
        pipeline->bindTexture("terrainPaint",
            chunk->paintTexture ? chunk->paintTexture : emptyPaintTexture, 4, id);

        const float blend = draw == &requested ? morph : 0.0f;
        pipeline->setUniform1f("terrainTransform.morph", blend);
        commandBuffer->bindDrawingState(draw->state);
        commandBuffer->drawIndexed(draw->indexCount, 1, 0, 0, 0, id);
        draw->lastUsed = renderTick;
        vertexCount += draw->vertexCount;
        indexCount += draw->indexCount;
        ++drawCount;
    }
    commandBuffer->unbindDrawingState();

    if (!shadow && TracerServices::getInstance().isOk()) {
        DebugObjectPacket debugPacket{};
        debugPacket.drawCallsForObject = drawCount;
        debugPacket.frameCount = Window::mainWindow->device->frameCount;
        debugPacket.triangleCount = static_cast<uint32_t>(indexCount / 3);
        debugPacket.vertexBufferSizeMb =
            static_cast<float>(vertexCount * sizeof(TerrainVertex)) /
            (1024.0f * 1024.0f);
        debugPacket.indexBufferSizeMb =
            static_cast<float>(indexCount * sizeof(uint32_t)) /
            (1024.0f * 1024.0f);
        debugPacket.textureCount = static_cast<uint32_t>(
            std::ranges::count_if(biomes, [](const Biome &b) { return b.useTexture; }));
        debugPacket.materialCount = static_cast<uint32_t>(
            biomes.empty() ? maxBiomeLayers : std::min(biomes.size(), maxBiomeLayers));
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
