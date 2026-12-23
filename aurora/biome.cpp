//
// biome.cpp
// As part of the Atlas project
// Created by Max Van den Eynde in 2025
// --------------------------------------------------
// Description: Biome generation functions
// Copyright (c) 2025 Max Van den Eynde
//

#include "aurora/terrain.h"

#include "atlas/scene.h"
#include "atlas/window.h"
#include "terrain_workers.h"
#include <algorithm>
#include <cmath>

float aurora::computeSlope(const uint8_t *heightMap, int width, int height,
                           int x, int y) {
    int xm = std::max(x - 1, 0);
    int xp = std::min(x + 1, width - 1);
    int ym = std::max(y - 1, 0);
    int yp = std::min(y + 1, height - 1);

    float dzdx =
        float(heightMap[xp + (y * width)]) - float(heightMap[xm + (y * width)]);
    float dzdy =
        float(heightMap[x + (yp * width)]) - float(heightMap[x + (ym * width)]);

    return std::sqrt((dzdx * dzdx) + (dzdy * dzdy)) / 255.0f;
}

const std::array<Biome, Terrain::maxBiomeLayers> &Terrain::defaultBiomes() {
    static const std::array<Biome, maxBiomeLayers> layers = [] {
        std::array<Biome, maxBiomeLayers> result = {
            Biome("Grass", Color{0.25f, 0.38f, 0.14f, 1.0f}),
            Biome("Rock", Color{0.36f, 0.33f, 0.29f, 1.0f}),
            Biome("Snow", Color{0.86f, 0.9f, 0.94f, 1.0f}),
            Biome("Dirt", Color{0.37f, 0.23f, 0.12f, 1.0f}),
        };
        result[1].minSlope = 0.35f;
        result[2].minHeight = 26.0f;
        result[2].maxSlope = 0.40f;
        return result;
    }();
    return layers;
}

void Terrain::updateChunkPaint(std::span<Chunk *const> chunksToPaint) {
    if (chunksToPaint.empty())
        return;

    std::vector<std::vector<TerrainPaint>> pixels(chunksToPaint.size());
    aurora::TerrainWorkers::get().forRanges(chunksToPaint.size(), 2,
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                const auto &region = chunksToPaint[i]->region;
                auto &regionPixels = pixels[i];
                regionPixels.reserve((region.endX - region.x + 1) *
                                     (region.endZ - region.z + 1));
                bool painted = false;
                for (uint32_t z = region.z; z <= region.endZ; ++z) {
                    for (uint32_t x = region.x; x <= region.endX; ++x) {
                        const auto weights = data->getPaint(x, z);
                        painted |= weights != TerrainPaint{};
                        regionPixels.push_back(weights);
                    }
                }
                if (!painted)
                    regionPixels.clear();
            }
        });

    std::vector<opal::Texture::Upload2D> uploads;
    for (size_t i = 0; i < chunksToPaint.size(); ++i) {
        if (!pixels[i].empty()) {
            const auto &region = chunksToPaint[i]->region;
            uploads.push_back({opal::TextureFormat::Rgba8,
                static_cast<int>(region.endX - region.x + 1),
                static_cast<int>(region.endZ - region.z + 1),
                opal::TextureDataFormat::Rgba, pixels[i].data(), 1});
        }
    }
    auto textures = uploads.empty() ? std::vector<std::shared_ptr<opal::Texture>>{}
                                    : opal::Texture::create2DBatch(uploads);
    auto next = textures.begin();
    for (size_t i = 0; i < chunksToPaint.size(); ++i) {
        auto &chunk = *chunksToPaint[i];
        chunk.paintTexture.reset();
        if (!pixels[i].empty()) {
            auto texture = std::move(*next++);
            texture->setWrapMode(opal::TextureAxis::S, opal::TextureWrapMode::ClampToEdge);
            texture->setWrapMode(opal::TextureAxis::T, opal::TextureWrapMode::ClampToEdge);
            texture->setFilterMode(opal::TextureFilterMode::Linear,
                                   opal::TextureFilterMode::Linear);
            chunk.paintTexture = std::move(texture);
        }
        chunk.paintRevision = data->getPaintRevision(
            chunk.region.x / TerrainData::chunkCells, chunk.region.z / TerrainData::chunkCells);
    }
}

void Terrain::bindTerrainMaterials(const std::shared_ptr<opal::Pipeline> &pipeline,
                                   bool deferred) {
#ifdef VULKAN
    auto scalarSampler = whiteTexture;
#endif
    const auto bindTexture = [&](const std::string &name, const Texture &texture, int slot) {
        pipeline->bindTexture(name, texture.texture ? texture.texture : whiteTexture,
                                     slot, id);
    };
    const auto setColor = [&](const std::string &name, Color color) {
        pipeline->setUniform3f(name, color.r, color.g, color.b);
    };

    for (size_t i = 0; i < maxBiomeLayers; ++i) {
        const auto suffix = std::to_string(i);
        const auto name = "terrain.layer" + suffix;
        const Biome *layer = biomes.empty() ? &defaultBiomes()[i] :
                            i < biomes.size() ? &biomes[i] : nullptr;
        const bool textured = layer && layer->useTexture && layer->texture.texture;
        pipeline->bindTexture("terrainLayer" + suffix,
                                     textured ? layer->texture.texture : whiteTexture,
                                     static_cast<int>(i), id);
        bindTexture("terrainPbr" + suffix, layer ? layer->pbrPackTexture : Texture{},
                    7 + static_cast<int>(i));
        bindTexture("terrainNormal" + suffix, layer ? layer->normalTexture : Texture{},
                    11 + static_cast<int>(i));
        bindTexture("terrainMetallic" + suffix, layer ? layer->metallicTexture : Texture{},
                    15 + static_cast<int>(i));
        bindTexture("terrainRoughness" + suffix, layer ? layer->roughnessTexture : Texture{},
                    19 + static_cast<int>(i));
        bindTexture("terrainAO" + suffix, layer ? layer->aoTexture : Texture{},
                    23 + static_cast<int>(i));
        bindTexture("terrainDisplacement" + suffix, layer ? layer->displacementTexture : Texture{},
                    27 + static_cast<int>(i));
        if (!layer) {
            pipeline->setUniform4f(name + ".tint", 0.0f, 0.0f, 0.0f, 0.0f);
            continue;
        }
#ifdef VULKAN
        for (const auto *map : {&layer->metallicTexture, &layer->roughnessTexture,
                                &layer->aoTexture, &layer->displacementTexture}) {
            if (map->texture && map->texture->mipLevels > scalarSampler->mipLevels)
                scalarSampler = map->texture;
        }
#endif
        pipeline->setUniform4f(name + ".tint",
                                     layer->color.r * layer->material.albedo.r,
                                     layer->color.g * layer->material.albedo.g,
                                     layer->color.b * layer->material.albedo.b, 1.0f);
        const auto &material = layer->material;
        pipeline->setUniform1f(name + ".variation", std::clamp(layer->textureVariation, 0.f, 1.f));
        pipeline->setUniform1f(name + ".hasPackedPBR", layer->pbrPackTexture.texture ? 1.0f : 0.0f);
        pipeline->setUniform4f(name + ".pbr", material.metallic, material.roughness,
                               material.ao, material.reflectivity);
        const auto emissive = material.emissiveColor * std::max(material.emissiveIntensity, 0.0f);
        pipeline->setUniform4f(name + ".emissionNormal", emissive.r, emissive.g, emissive.b,
                               layer->normalTexture.texture && material.useNormalMap
                                   ? std::max(material.normalMapStrength, 0.0f) : 0.0f);
        pipeline->setUniform4f(name + ".detailMaps",
                               layer->aoTexture.texture ? 1.0f : 0.0f,
                               layer->roughnessTexture.texture && !layer->pbrPackTexture.texture ? 1.0f : 0.0f,
                               layer->metallicTexture.texture && !layer->pbrPackTexture.texture ? 1.0f : 0.0f,
                               layer->displacementTexture.texture && std::isfinite(layer->displacementStrength)
                                   ? std::max(layer->displacementStrength, 0.0f) : 0.0f);
        pipeline->setUniform4f(name + ".heightSlope", layer->minHeight,
                                     layer->maxHeight, layer->minSlope, layer->maxSlope);
        pipeline->setUniform4f(name + ".climate", layer->minMoisture,
                                     layer->maxMoisture, layer->minTemperature,
                                     layer->maxTemperature);
        pipeline->setUniform4f(name + ".mapping",
                                     1.0f / std::max(layer->textureSize, 0.01f),
                                     std::max(layer->heightBlend, 0.0001f),
                                     std::max(layer->slopeBlend, 0.0001f),
                                     textured ? 1.0f : 0.0f);
    }

#ifdef VULKAN
    pipeline->bindTexture("terrainScalarSampler", scalarSampler, 31, id);
#endif
    bindTexture("terrainMoisture", moistureTexture, 5);
    bindTexture("terrainTemperature", temperatureTexture, 6);
    pipeline->setUniform2f("terrain.climateMaps", moistureTexture.texture ? 1.0f : 0.0f,
                                  temperatureTexture.texture ? 1.0f : 0.0f);
    auto *waterWindow = Window::mainWindow;
    auto *waterScene = waterWindow ? waterWindow->getCurrentScene() : nullptr;
    const bool hasWater = waterScene && waterScene->getEnvironment().waterLevel.has_value();
    const float waterLevel = hasWater ? *waterScene->getEnvironment().waterLevel : 0.0f;
    pipeline->setUniform2f("terrain.waterParams", waterLevel, hasWater ? 1.0f : 0.0f);

    if (deferred)
        return;

    Color ambient{0.35f, 0.35f, 0.35f, 1.0f};
    Color direct{0.0f, 0.0f, 0.0f, 1.0f};
    glm::vec3 lightDirection(0.0f, 1.0f, 0.0f);
    auto *window = Window::mainWindow;
    if (auto *scene = window ? window->getCurrentScene() : nullptr) {
        ambient = scene->isAutomaticAmbientEnabled()
            ? scene->getAutomaticAmbientColor() * scene->getAutomaticAmbientIntensity()
            : scene->getAmbientColor() * scene->getAmbientIntensity();
        const auto &lights = scene->getDirectionalLights();
        if (const auto found = std::ranges::find_if(lights, [](const auto *light) {
                return light && light->intensity > 0.0f;
            }); found != lights.end()) {
            direct = (*found)->color * (*found)->intensity;
            lightDirection = -(*found)->direction.toGlm();
        }
    }
    setColor("terrain.ambient", ambient);
    setColor("terrain.directColor", direct);
    pipeline->setUniform3f("terrain.lightDirection", lightDirection.x,
                                  lightDirection.y, lightDirection.z);
}
