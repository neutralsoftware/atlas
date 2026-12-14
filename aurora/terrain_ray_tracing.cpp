#include "aurora/terrain.h"
#include "terrain_workers.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace {
float layerRange(float value, float minimum, float maximum, float feather) {
    const float lower = minimum == -1.0f ? 1.0f
        : glm::smoothstep(minimum - feather, minimum + feather, value);
    const float upper = maximum == -1.0f ? 1.0f
        : 1.0f - glm::smoothstep(maximum - feather, maximum + feather, value);
    return lower * upper;
}

float layerCoverage(const Biome &layer, float elevation, float slope) {
    if (layer.minHeight == -1.0f && layer.maxHeight == -1.0f &&
        layer.minSlope == -1.0f && layer.maxSlope == -1.0f &&
        layer.minMoisture == -1.0f && layer.maxMoisture == -1.0f &&
        layer.minTemperature == -1.0f && layer.maxTemperature == -1.0f)
        return 0.0f;
    return layerRange(elevation, layer.minHeight, layer.maxHeight, std::max(layer.heightBlend, 0.0001f))
         * layerRange(slope, layer.minSlope, layer.maxSlope, std::max(layer.slopeBlend, 0.0001f))
         * layerRange(0.5f, layer.minMoisture, layer.maxMoisture, 0.1f)
         * layerRange(0.5f, layer.minTemperature, layer.maxTemperature, 0.1f);
}
}

std::span<const std::shared_ptr<CoreObject>> Terrain::getRayTracingMeshes() {
    if (!isVisible || editorOnly || !rayTracingEnabled || !data)
        return {};
    updateModelMatrix();
    const float determinant = glm::determinant(glm::mat3(model));
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return {};

    const std::span<const Biome> layers = biomes.empty()
        ? std::span<const Biome>{defaultBiomes()}
        : std::span<const Biome>{biomes}.first(std::min(biomes.size(), maxBiomeLayers));
    decltype(rayTracingGeometry.layerSettings) settings{};
    for (size_t i = 0; i < layers.size(); ++i) {
        const auto &layer = layers[i];
        settings[i] = {layer.minHeight, layer.maxHeight, layer.minSlope, layer.maxSlope,
                       layer.minMoisture, layer.maxMoisture, layer.minTemperature,
                       layer.maxTemperature, layer.heightBlend, layer.slopeBlend,
                       layer.textureSize, 1.0f};
    }
    const auto lod = std::min(rayTracingLod, TerrainData::lodCount - 1);
    if (rayTracingGeometry.owner != this || rayTracingGeometry.lod != lod ||
        rayTracingGeometry.heightRevision != data->getRevision() ||
        rayTracingGeometry.paintRevision != data->getPaintRevision() ||
        rayTracingGeometry.layerSettings != settings) {
        constexpr size_t axisCount = 3;
        constexpr size_t groupCount = maxBiomeLayers * axisCount;
        constexpr size_t chunksPerBatch = 16;
        constexpr auto unassigned = std::numeric_limits<Index>::max();
        struct Geometry {
            std::vector<CoreVertex> vertices;
            std::vector<Index> indices;
        };
        std::vector<std::array<Geometry, groupCount>> batches(
            (chunks.size() + chunksPerBatch - 1) / chunksPerBatch);
        const glm::vec2 lastSample(data->getWidth() - 1, data->getHeight() - 1);
        const auto appendChunk = [&](const Chunk &chunk, auto &groups) {
            const auto mesh = data->generateChunkMesh(chunk.region, lod);
            std::array<std::vector<Index>, groupCount> remaps;
            for (size_t triangle = 0; triangle < mesh.indices.size(); triangle += 3) {
                const auto &a = mesh.vertices[mesh.indices[triangle]];
                const auto &b = mesh.vertices[mesh.indices[triangle + 1]];
                const auto &c = mesh.vertices[mesh.indices[triangle + 2]];
                const auto normal = glm::abs(glm::normalize(a.normal.toGlm() + b.normal.toGlm() +
                                                            c.normal.toGlm()));
                const float elevation = (a.position.y + b.position.y + c.position.y) / 3.0f;
                const auto sample = (a.uv.toGlm() + b.uv.toGlm() + c.uv.toGlm()) * lastSample / 3.0f;
                const auto low = glm::uvec2(glm::clamp(sample, glm::vec2(0.0f), lastSample));
                const auto high = glm::min(low + glm::uvec2(1), glm::uvec2(lastSample));
                const auto loadPaint = [&](uint32_t x, uint32_t z) {
                    const auto paint = data->getPaint(x, z);
                    return glm::vec4(paint[0], paint[1], paint[2], paint[3]) / 255.0f;
                };
                const auto fraction = glm::fract(sample);
                const auto paint = glm::mix(
                    glm::mix(loadPaint(low.x, low.y), loadPaint(high.x, low.y), fraction.x),
                    glm::mix(loadPaint(low.x, high.y), loadPaint(high.x, high.y), fraction.x),
                    fraction.y);

                glm::vec4 weights(1.0f, 0.0f, 0.0f, 0.0f);
                float paintTotal = paint[0];
                for (size_t layer = 1; layer < layers.size(); ++layer) {
                    const float weight = layerCoverage(layers[layer], elevation, 1.0f - normal.y);
                    weights *= 1.0f - weight;
                    weights[layer] += weight;
                    paintTotal += paint[layer];
                }
                size_t layerId = 0;
                float highestWeight = -1.0f;
                for (size_t layer = 0; layer < layers.size(); ++layer) {
                    const float weight = weights[layer] * std::max(1.0f - paintTotal, 0.0f) +
                                         paint[layer] / std::max(paintTotal, 1.0f);
                    if (weight > highestWeight) {
                        highestWeight = weight;
                        layerId = layer;
                    }
                }
                const size_t axis = normal.y >= normal.x && normal.y >= normal.z
                    ? 1 : normal.x >= normal.z ? 0 : 2;
                const size_t group = layerId * axisCount + axis;
                auto &destination = groups[group];
                auto &remap = remaps[group];
                if (remap.empty())
                    remap.resize(mesh.vertices.size(), unassigned);
                const float tiling = 1.0f / std::max(layers[layerId].textureSize, 0.01f);
                const Normal3d tangent = axis == 0 ? Normal3d{0.0f, 0.0f, 1.0f}
                                                  : Normal3d{1.0f, 0.0f, 0.0f};
                const Normal3d bitangent = axis == 1 ? Normal3d{0.0f, 0.0f, 1.0f}
                                                    : Normal3d{0.0f, 1.0f, 0.0f};
                for (size_t corner = 0; corner < 3; ++corner) {
                    const Index source = mesh.indices[triangle + corner];
                    auto &mapped = remap[source];
                    if (mapped == unassigned) {
                        const auto &v = mesh.vertices[source];
                        const TextureCoordinate uv{(axis == 0 ? v.position.z : v.position.x) * tiling,
                                                   (axis == 1 ? v.position.z : v.position.y) * tiling};
                        mapped = static_cast<Index>(destination.vertices.size());
                        destination.vertices.emplace_back(v.position, Color::white(), uv, v.normal,
                                                          tangent, bitangent);
                    }
                    destination.indices.push_back(mapped);
                }
            }
        };
        aurora::TerrainWorkers::get().forRanges(batches.size(), 1, [&](size_t begin, size_t end) {
            for (size_t batch = begin; batch < end; ++batch) {
                const auto firstChunk = batch * chunksPerBatch;
                const auto endChunk = std::min(firstChunk + chunksPerBatch, chunks.size());
                for (size_t i = firstChunk; i < endChunk; ++i)
                    appendChunk(chunks[i], batches[batch]);
            }
        });

        std::array<Geometry, groupCount> groupedMeshes;
        aurora::TerrainWorkers::get().forRanges(groupCount, 1, [&](size_t begin, size_t end) {
            for (size_t group = begin; group < end; ++group) {
                auto &destination = groupedMeshes[group];
                size_t vertexCount = 0;
                size_t indexCount = 0;
                for (const auto &batch : batches) {
                    vertexCount += batch[group].vertices.size();
                    indexCount += batch[group].indices.size();
                }
                if (!batches.empty())
                    destination = std::move(batches.front()[group]);
                destination.vertices.reserve(vertexCount);
                destination.indices.reserve(indexCount);
                for (size_t batch = 1; batch < batches.size(); ++batch) {
                    auto &source = batches[batch][group];
                    const auto offset = static_cast<Index>(destination.vertices.size());
                    destination.vertices.insert(destination.vertices.end(),
                        std::make_move_iterator(source.vertices.begin()),
                        std::make_move_iterator(source.vertices.end()));
                    for (auto index : source.indices)
                        destination.indices.push_back(index + offset);
                    source = {};
                }
            }
        });

        RayTracingGeometry replacement;
        replacement.owner = this;
        replacement.heightRevision = data->getRevision();
        replacement.paintRevision = data->getPaintRevision();
        replacement.lod = lod;
        replacement.layerSettings = settings;
        for (size_t group = 0; group < groupedMeshes.size(); ++group) {
            if (!groupedMeshes[group].indices.empty()) {
                auto mesh = std::make_shared<CoreObject>();
                atlas::gameObjects.erase(static_cast<int>(mesh->getId()));
                mesh->vertices = std::move(groupedMeshes[group].vertices);
                mesh->indices = std::move(groupedMeshes[group].indices);
                replacement.meshes.push_back(std::move(mesh));
                replacement.materialLayers.push_back(group / axisCount);
            }
        }
        rayTracingGeometry = std::move(replacement);
    }

    for (size_t i = 0; i < rayTracingGeometry.meshes.size(); ++i) {
        auto &mesh = *rayTracingGeometry.meshes[i];
        const auto &layer = layers[rayTracingGeometry.materialLayers[i]];
        mesh.setPosition(position);
        mesh.setRotation(rotation);
        mesh.setScale(scale);
        mesh.model = model;
        mesh.material = layer.material;
        mesh.material.albedo = layer.color * layer.material.albedo;
        mesh.material.albedo.a = 1.0f;
        mesh.material.textureScale = {1.0f, 1.0f};
        mesh.material.textureOffset = {0.0f, 0.0f};
        mesh.textures.clear();
        const auto attachMap = [&](const Texture &texture, TextureType type) {
            if (texture.texture) {
                mesh.textures.push_back(texture);
                mesh.textures.back().type = type;
            }
        };
        if (layer.useTexture)
            attachMap(layer.texture, TextureType::Color);
        attachMap(layer.normalTexture, TextureType::Normal);
        attachMap(layer.pbrPackTexture, TextureType::PBRPack);
        attachMap(layer.metallicTexture, TextureType::Metallic);
        attachMap(layer.roughnessTexture, TextureType::Roughness);
        attachMap(layer.aoTexture, TextureType::AO);
    }
    return rayTracingGeometry.meshes;
}
