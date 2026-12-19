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
#include "terrain_workers.h"
#include <algorithm>
#include <array>
#include <chrono>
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
    vegetationCache = {};
    rayTracingGeometry = {};
#ifdef VULKAN
    paintAtlas.reset();
    atlasPaintRevision = 0;
#endif
    drawnHeightRevision = std::numeric_limits<uint64_t>::max();
    chunks.clear();
    chunkIndexBuffers.clear();
    uploadPages = {};
    meshStreaming = {};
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

Terrain::ChunkLod Terrain::uploadChunk(const Chunk &chunk, uint32_t level,
                                      const TerrainMeshData &mesh) {
#ifdef VULKAN
    auto page = uploadPages[level].lock();
    if (!page || page->nextSlot == chunksPerDrawPage) {
        const auto step = 1u << level;
        const auto interior = (TerrainData::chunkCells - 1 + step - 1) / step;
        const auto boundary = 4 * TerrainData::chunkCells;
        const auto vertexStride = boundary + interior * interior;
        const auto indexStride = 3 * (2 * vertexStride - boundary - 2);
        auto vertices = opal::Buffer::create(opal::BufferUsage::VertexBuffer,
            chunksPerDrawPage * vertexStride * sizeof(TerrainVertex), nullptr,
            opal::MemoryUsageType::CPUToGPU, id);
        auto indices = opal::Buffer::create(opal::BufferUsage::IndexArray,
            chunksPerDrawPage * indexStride * sizeof(uint32_t), nullptr,
            opal::MemoryUsageType::CPUToGPU, id);
        auto state = opal::DrawingState::create(vertices, indices);
        std::vector<opal::VertexAttributeBinding> bindings;
        for (const auto &attribute : terrainAttributes())
            bindings.push_back({attribute, vertices});
        state->configureAttributes(bindings);
        page = std::make_shared<ChunkDrawPage>(ChunkDrawPage{
            std::move(state), vertexStride, indexStride});
        uploadPages[level] = page;
    }

    const auto firstVertex = page->nextSlot * page->vertexStride;
    const auto firstIndex = page->nextSlot * page->indexStride;
    std::array<uint32_t, 6 * TerrainData::chunkCells * TerrainData::chunkCells> indices;
    std::ranges::transform(mesh.indices, indices.begin(),
        [firstVertex](uint32_t index) { return index + firstVertex; });
    page->state->vertexBuffer->updateData(firstVertex * sizeof(TerrainVertex),
        mesh.vertices.size() * sizeof(TerrainVertex), mesh.vertices.data());
    page->state->indexBuffer->updateData(firstIndex * sizeof(uint32_t),
        mesh.indices.size() * sizeof(uint32_t), indices.data());
    ++page->nextSlot;
    return {page->state, static_cast<uint32_t>(mesh.vertices.size()),
            static_cast<uint32_t>(mesh.indices.size()), chunk.boundsRevision,
            renderTick, page, firstIndex};
#else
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
#endif
}

bool Terrain::streamChunk(Chunk &chunk, uint32_t level,
                          MeshStreaming::PassBudget &budget) {
    using Clock = std::chrono::steady_clock;
    auto &lod = chunk.lods[level];
    if (lod.state && lod.revision == chunk.boundsRevision)
        return true;

    const auto index = static_cast<size_t>(&chunk - chunks.data());
    const auto key = index * TerrainData::lodCount + level;
    auto &jobs = meshStreaming.jobs;
    const auto keepUntil = renderTick + (budget.shadow ? 120 : 4);
    auto job = jobs.find(key);
    if (job != jobs.end() && job->second.request->revision != chunk.boundsRevision) {
        jobs.erase(job);
        job = jobs.end();
    }
    if (job != jobs.end()) {
        job->second.keepUntil = std::max(job->second.keepUntil, keepUntil);
        if (budget.uploads == 0 || budget.uploadTime >= std::chrono::milliseconds(2) ||
            job->second.mesh.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return false;
        auto completed = std::move(job->second.mesh);
        jobs.erase(job);
        if (auto mesh = completed.get()) {
            const auto start = Clock::now();
            lod = uploadChunk(chunk, level, *mesh);
            budget.uploadTime += Clock::now() - start;
            --budget.uploads;
            return true;
        }
    }

    const auto pendingLimit = budget.shadow ? 96u : 192u;
    if (budget.requests == 0 || jobs.size() >= pendingLimit)
        return false;
    auto request = std::make_shared<const MeshStreaming::Request>(
        data, chunk.region, level, chunk.boundsRevision);
    jobs.emplace(key, MeshStreaming::Job{
        aurora::TerrainWorkers::get().submit(
            [pending = std::weak_ptr(request)]() -> std::optional<TerrainMeshData> {
                const auto request = pending.lock();
                if (!request)
                    return std::nullopt;
                const auto &[source, region, level, revision] = *request;
                std::shared_lock lock(*source->streamingMutex);
                if (source->getHeightRevision(region.x / TerrainData::chunkCells,
                                              region.z / TerrainData::chunkCells) != revision)
                    return std::nullopt;
                return source->generateChunkMesh(region, level);
            }),
        std::move(request),
        keepUntil,
    });
    --budget.requests;
    return false;
}

void Terrain::render(float dt, std::shared_ptr<opal::CommandBuffer> commandBuffer,
                     bool updatePipeline) {
    renderChunks(commandBuffer, terrainPipeline, false);
    if (vegetation.empty())
        return;
    const auto eye = glm::vec3(glm::inverse(view)[3]);
    for (const auto &mesh : prepareVegetation({eye.x, eye.y, eye.z})) {
        mesh->setViewMatrix(view);
        mesh->setProjectionMatrix(projection);
        const auto pipeline = mesh->getPipeline();
        mesh->render(dt, commandBuffer, updatePipeline || !pipeline ||
                     (*pipeline)->shaderProgram != mesh->shaderProgram.shader);
    }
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
    auto *window = Window::mainWindow;
    const auto frame = window && window->device
        ? window->device->frameCount : meshStreaming.frame.value_or(0) + !shadow;
    if (meshStreaming.frame != frame) {
        meshStreaming.frame = frame;
        meshStreaming.budgets = {{{96, 48, false}, {48, 32, true}}};
        ++renderTick;
        std::erase_if(meshStreaming.jobs, [&](const auto &entry) {
            return renderTick > entry.second.keepUntil;
        });
        for (auto &chunk : chunks) {
            for (auto &lod : chunk.lods) {
                if (lod.state && renderTick - lod.lastUsed > 90)
                    lod = {};
            }
            if (chunk.paintTexture &&
                std::ranges::none_of(chunk.lods, [](const auto &lod) { return lod.state != nullptr; })) {
                chunk.paintTexture.reset();
                chunk.paintRevision = 0;
            }
        }
    }
    updateModelMatrix();
    if (selectionModel != model) {
        selectionModel = model;
        for (auto &chunk : chunks)
            chunk.movingBodiesTick = 0;
    }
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
        Chunk *chunk = nullptr;
        float distance = std::numeric_limits<float>::infinity();
        uint32_t level = 0;
        float morph = 0.0f;
        ChunkLod *draw = nullptr;
    };
    const bool showBrush = !shadow && window && window->getSelectedEditorObject() == this;
    const float threshold = std::isfinite(lodDistance) ? std::max(lodDistance, 1.0f) : 96.0f;
    const auto selectChunk = [&](size_t i) -> VisibleChunk {
        auto &chunk = chunks[i];
        const auto revision = data->getHeightRevision(
            static_cast<uint32_t>(i % gridColumns),
            static_cast<uint32_t>(i / gridColumns));
        if (!chunk.boundsReady || chunk.boundsRevision != revision) {
            auto minimum = chunk.minimum;
            auto maximum = chunk.maximum;
            minimum.y = conservativeHeights.x;
            maximum.y = conservativeHeights.y;
            if (!std::isfinite(visibleDistance(minimum, maximum)))
                return {};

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
            chunk.movingBodiesTick = 0;
        }

        const float distance = visibleDistance(chunk.minimum, chunk.maximum);
        if (!std::isfinite(distance))
            return {};
        const glm::vec2 brushOffset = glm::max(
            glm::max(glm::vec2(chunk.minimum.x, chunk.minimum.z) - glm::vec2(brushPreview),
                     glm::vec2(brushPreview) - glm::vec2(chunk.maximum.x, chunk.maximum.z)),
            glm::vec2(0.0f)) * glm::abs(glm::vec2(scale.x, scale.z));
        const bool brushing = showBrush && brushPreview.w > 0.0f &&
                              glm::length(brushOffset) <= brushPreview.z;
        // A constant height field is represented exactly at every level.
        // Chunk borders retain all samples, including beside sculpted terrain.
        if (!brushing && conservativeHeights.x == conservativeHeights.y)
            return {&chunk, distance, TerrainData::lodCount - 1, 0.0f};
        const bool checkPhysics = collisionEnabled && !brushing && distance > threshold;
        if (checkPhysics && chunk.movingBodiesTick != renderTick) {
            const auto localCenter = (chunk.minimum + chunk.maximum) * 0.5f;
            const auto localExtent = (chunk.maximum - chunk.minimum) * 0.5f;
            chunk.nearMovingBodies = hasNearbyMovingBodies(
                glm::vec3(model * glm::vec4(localCenter, 1.0f)), absoluteModel * localExtent);
            chunk.movingBodiesTick = renderTick;
        }
        const bool nearPhysics = checkPhysics && chunk.nearMovingBodies;
        const float continuousLod = brushing || nearPhysics ? 0.0f :
            std::log2(std::max(distance / threshold, 1.0f));
        const auto level = static_cast<uint32_t>(
            std::min(continuousLod, static_cast<float>(TerrainData::lodCount - 1)));
        return {&chunk, distance, level,
                glm::smoothstep(0.0f, 1.0f, continuousLod - static_cast<float>(level))};
    };
    std::vector<VisibleChunk> visible(chunks.size());
    aurora::TerrainWorkers::get().forRanges(chunks.size(), 256, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
            visible[i] = selectChunk(i);
    });
    std::erase_if(visible, [](const auto &item) { return item.chunk == nullptr; });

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

    auto &budget = meshStreaming.budgets[shadow];
    bool shadowNeedsRefresh = false;
    for (auto &[chunk, distance, level, morph, draw] : visible) {
        const auto revision = chunk->boundsRevision;
        uint32_t best = TerrainData::lodCount;
        for (uint32_t i = 0; i < TerrainData::lodCount; ++i) {
            auto &lod = chunk->lods[i];
            if (!lod.state || lod.revision != revision)
                continue;
            const auto difference = i > level ? i - level : level - i;
            if (difference < best) {
                draw = &lod;
                best = difference;
            }
        }
        if (best == 0)
            continue;

        if (!draw || distance <= threshold) {
            const auto coverageLevel = distance <= threshold ? level : TerrainData::lodCount - 1;
            if (streamChunk(*chunk, coverageLevel, budget)) {
                draw = &chunk->lods[coverageLevel];
                shadowNeedsRefresh |= !shadow;
            }
        }
    }

    bool sharedPaint = false;
#ifdef VULKAN
    sharedPaint = data->getWidth() <= 16384 && data->getHeight() <= 16384 && !showBrush;
    if (sharedPaint && !shadow && atlasPaintRevision != data->getPaintRevision()) {
        const int width = data->getWidth(), height = data->getHeight();
        std::vector<TerrainPaint> pixels;
        uint64_t revision;
        {
            std::shared_lock lock(*data->streamingMutex);
            revision = data->getPaintRevision();
            if (!data->paintSamples.empty()) {
                pixels.resize(size_t(width) * height);
                for (const auto &[index, weights] : data->paintSamples)
                    pixels[index] = weights;
            }
        }
        paintAtlas.reset();
        if (!pixels.empty()) {
            paintAtlas = opal::Texture::create(opal::TextureType::Texture2D,
                opal::TextureFormat::Rgba8, width, height,
                opal::TextureDataFormat::Rgba, pixels.data(), 1);
            paintAtlas->setParameters(opal::TextureWrapMode::ClampToEdge,
                opal::TextureWrapMode::ClampToEdge, opal::TextureFilterMode::Linear,
                opal::TextureFilterMode::Linear);
        }
        atlasPaintRevision = revision;
    }
#endif
    std::vector<Chunk *> chunksToPaint;
    for (auto &[chunk, distance, level, morph, draw] : visible) {
        auto &requested = chunk->lods[level];
        if (draw && draw != &requested && distance > threshold &&
            streamChunk(*chunk, level, budget)) {
            draw = &requested;
            shadowNeedsRefresh |= !shadow;
        }
        shadowNeedsRefresh |= shadow && draw != &requested;
        if (!draw) {
            if (requested.state) {
                draw = &requested;
            } else {
                const auto previous = std::ranges::find_if(
                    chunk->lods, [](const auto &lod) { return lod.state != nullptr; });
                if (previous != chunk->lods.end())
                    draw = &*previous;
            }
        }
        if (draw && !shadow && !sharedPaint && chunksToPaint.size() < 16) {
            const auto &region = chunk->region;
            if (chunk->paintRevision != data->getPaintRevision(
                    region.x / TerrainData::chunkCells, region.z / TerrainData::chunkCells))
                chunksToPaint.push_back(chunk);
        }
    }
    if (window && shadowNeedsRefresh)
        window->shadowMapsDirty = true;

    updateChunkPaint(chunksToPaint);
    uint32_t drawCount = 0;
    uint64_t vertexCount = 0;
    uint64_t indexCount = 0;
#ifdef VULKAN
    struct PageDraw {
        ChunkDrawPage *page;
        std::array<float, chunksPerDrawPage> morphs{};
        std::array<opal::IndexedDrawRange, chunksPerDrawPage> ranges{};
        size_t rangeCount = 0;
    };
    std::vector<PageDraw> pageDraws;
    std::unordered_map<ChunkDrawPage *, size_t> pageIndices;
#endif
    for (const auto &[chunk, distance, level, morph, draw] : visible) {
        if (!draw)
            continue;
        draw->lastUsed = renderTick;
        const auto blend = draw == &chunk->lods[level] ? morph : 0.0f;
        if (!shadow) {
            vertexCount += draw->vertexCount;
            indexCount += draw->indexCount;
        }
#ifdef VULKAN
        if (shadow || sharedPaint || !chunk->paintTexture) {
            auto *page = draw->page.get();
            const auto [it, inserted] = pageIndices.try_emplace(page, pageDraws.size());
            if (inserted)
                pageDraws.push_back({page});
            auto &batch = pageDraws[it->second];
            batch.morphs[draw->firstIndex / page->indexStride] = blend;
            batch.ranges[batch.rangeCount++] = {draw->firstIndex, draw->indexCount};
            continue;
        }
        pipeline->setUniform1i("terrainTransform.verticesPerChunk", 0);
        const auto firstIndex = draw->firstIndex;
#else
        constexpr uint32_t firstIndex = 0;
#endif
        pipeline->setUniform1f("terrainTransform.morph", blend);

        if (!shadow) {
            pipeline->setUniform1f("terrain.hasPaint", chunk->paintTexture ? 1.0f : 0.0f);
            const auto &region = chunk->region;
            const float paintWidth = static_cast<float>(region.endX - region.x + 1);
            const float paintHeight = static_cast<float>(region.endZ - region.z + 1);
            pipeline->setUniform4f(
                "terrain.paintUV", (data->getWidth() - 1) / paintWidth,
                (data->getHeight() - 1) / paintHeight,
                (0.5f - region.x) / paintWidth, (0.5f - region.z) / paintHeight);
            pipeline->bindTexture("terrainPaint",
                chunk->paintTexture ? chunk->paintTexture : emptyPaintTexture, 4, id);
        }

        commandBuffer->bindDrawingState(draw->state);
        commandBuffer->drawIndexed(draw->indexCount, 1, firstIndex, 0, 0, id);
        ++drawCount;
    }
#ifdef VULKAN
    if (!shadow && !pageDraws.empty()) {
        const bool painted = sharedPaint && paintAtlas;
        const float u = 1.f / data->getWidth(), v = 1.f / data->getHeight();
        pipeline->setUniform1f("terrain.hasPaint", painted ? 1.f : 0.f);
        pipeline->setUniform4f("terrain.paintUV", 1.f - u, 1.f - v, .5f * u, .5f * v);
        pipeline->bindTexture("terrainPaint", painted ? paintAtlas : emptyPaintTexture, 4, id);
    }
    for (auto &batch : pageDraws) {
        auto ranges = std::span(batch.ranges).first(batch.rangeCount);
        std::ranges::sort(ranges, {}, &opal::IndexedDrawRange::firstIndex);
        size_t drawRanges = 0;
        for (const auto range : ranges) {
            if (drawRanges > 0) {
                auto &previous = ranges[drawRanges - 1];
                if (previous.firstIndex + previous.indexCount == range.firstIndex) {
                    previous.indexCount += range.indexCount;
                    continue;
                }
            }
            ranges[drawRanges++] = range;
        }
        pipeline->setUniform1i("terrainTransform.verticesPerChunk",
                               static_cast<int>(batch.page->vertexStride));
        pipeline->bindBufferData("terrainMorphs", batch.morphs.data(), sizeof(batch.morphs));
        commandBuffer->bindDrawingState(batch.page->state);
        commandBuffer->drawIndexedRanges(ranges.first(drawRanges), id);
        drawCount += static_cast<uint32_t>(drawRanges);
    }
#endif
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
