#include "aurora/terrain.h"
#include "terrain_workers.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <future>
#include <iterator>

namespace {

bool finite(glm::vec2 value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

void validate(const Vegetation &layer) {
    if (!std::isfinite(layer.pathTracingDistance) || layer.pathTracingDistance < 0.f ||
        !std::isfinite(layer.widthVariation) || layer.widthVariation < 0.f || layer.widthVariation >= 1.f ||
        !std::isfinite(layer.shadowDistance) || layer.shadowDistance < 0.f ||
        !std::isfinite(layer.handoffDistance) || layer.handoffDistance < 0.f ||
        !finite(layer.wind) || layer.model.path.empty() || !std::isfinite(layer.density) || layer.density < 0.0f ||
        !std::isfinite(layer.renderDistance) || layer.renderDistance <= 0.0f ||
        !finite(layer.scaleRange) || layer.scaleRange.x <= 0.0f ||
        layer.scaleRange.y < layer.scaleRange.x || !finite(layer.elevationRange) ||
        layer.elevationRange.y < layer.elevationRange.x ||
        !std::isfinite(layer.maximumSlope) || layer.maximumSlope < 0.0f ||
        layer.maximumSlope > 90.0f || !std::isfinite(layer.heightOffset) ||
        layer.maxInstances == 0 || layer.maxInstances > std::numeric_limits<uint32_t>::max())
        throw std::invalid_argument("Invalid terrain vegetation settings");
    if (layer.lodDistances && (!finite(*layer.lodDistances) || layer.lodDistances->x <= 0.0f ||
        layer.lodDistances->y <= layer.lodDistances->x || layer.lodDistances->y >= layer.renderDistance))
        throw std::invalid_argument("Vegetation LOD distances must increase within the render distance");
    for (const auto &zone : layer.zones) {
        if (!finite(zone.minimum) || !finite(zone.maximum) ||
            glm::any(glm::greaterThanEqual(zone.minimum, zone.maximum)) ||
            !std::isfinite(zone.densityMultiplier) || zone.densityMultiplier < 0.0f)
            throw std::invalid_argument("Invalid terrain vegetation zone");
    }
}

uint64_t mixBits(uint64_t value) {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    return value ^ (value >> 31);
}

float randomUnit(uint64_t seed) {
    return static_cast<float>(mixBits(seed) >> 40) / 16777216.0f;
}

glm::vec2 distancesFor(const Vegetation &layer) {
    return layer.lodDistances.value_or(glm::vec2(0.2f, 0.45f) * layer.renderDistance);
}

struct Surface {
    float height;
    glm::vec3 normal;
};

Surface sampleSurface(const TerrainData &data, glm::vec2 position) {
    const auto extent = data.getExtent();
    const auto spacing = data.getSpacing();
    const auto sample = (position + glm::vec2(extent.width, extent.height) * 0.5f) /
                        glm::vec2(spacing.x, spacing.y);
    const auto cell = glm::uvec2(glm::clamp(sample, glm::vec2(0.0f),
                                           glm::vec2(data.getWidth() - 2, data.getHeight() - 2)));
    const auto fraction = glm::clamp(sample - glm::vec2(cell), glm::vec2(0), glm::vec2(1));
    const float u = fraction.x;
    const float v = fraction.y;
    const float b = data.getElevation(cell.x + 1, cell.y);
    const float c = data.getElevation(cell.x, cell.y + 1);
    if (u + v <= 1.0f) {
        const float a = data.getElevation(cell.x, cell.y);
        return {a * (1.0f - u - v) + b * u + c * v,
                glm::vec3((a - b) / spacing.x, 1.0f, (a - c) / spacing.y)};
    }
    const float d = data.getElevation(cell.x + 1, cell.y + 1);
    return {d * (u + v - 1.0f) + b * (1.0f - v) + c * (1.0f - u),
            glm::vec3((c - d) / spacing.x, 1.0f, (b - d) / spacing.y)};
}

std::vector<Instance> scatter(const TerrainData &data, const Vegetation &layer,
                              const glm::mat4 &model, const glm::mat4 &inverse,
                              glm::vec2 anchor, glm::vec2 radius) {
    const auto extent = data.getExtent();
    const glm::dvec2 halfExtent(extent.width * 0.5, extent.height * 0.5);
    const auto windowMinimum = glm::max(-halfExtent, glm::dvec2(anchor) - glm::dvec2(radius));
    const auto windowMaximum = glm::min(halfExtent, glm::dvec2(anchor) + glm::dvec2(radius));
    if (glm::any(glm::greaterThanEqual(windowMinimum, windowMaximum)))
        return {};

    double multiplier = layer.zones.empty() ? 1.0 : 0.0;
    for (const auto &zone : layer.zones)
        multiplier = std::max(multiplier, static_cast<double>(zone.densityMultiplier));
    const auto density = layer.density * multiplier;
    if (density == 0.0)
        return {};

    const auto windowSize = glm::min(halfExtent * 2.0, glm::dvec2(radius) * 2.0);
    const auto gridSide = std::max(1.0, std::floor(std::sqrt(static_cast<double>(layer.maxInstances))) - 2.0);
    const double interval = std::max({1.0 / std::sqrt(density), std::max(windowSize.x, windowSize.y) / gridSide,
                                    std::max(halfExtent.x, halfExtent.y) / 1e12});
    const auto first = glm::vec<2, uint64_t>(glm::floor((windowMinimum + halfExtent) / interval));
    const auto end = glm::vec<2, uint64_t>(glm::ceil((windowMaximum + halfExtent) / interval));
    const auto normalMatrix = glm::transpose(glm::mat3(inverse));
    const auto minimumUp = std::cos(glm::radians(layer.maximumSlope));
    const glm::vec3 up(0, 1, 0);
    std::vector<std::vector<Instance>> rows(end.y - first.y);
    aurora::TerrainWorkers::get().forRanges(rows.size(), 8, [&](size_t begin, size_t finish) {
        for (size_t row = begin; row < finish; ++row) {
            const auto z = first.y + row;
            auto &placements = rows[row];
            placements.reserve(end.x - first.x);
            for (auto x = first.x; x < end.x; ++x) {
                const auto seed = mixBits(x + 0x9e3779b97f4a7c15ull) ^
                                  mixBits(z + 0x6a09e667f3bcc909ull) ^ mixBits(layer.seed);
                const auto local = (glm::dvec2(x, z) +
                    glm::dvec2(randomUnit(seed), randomUnit(seed + 1))) * interval - halfExtent;
                if (glm::any(glm::lessThan(local, windowMinimum)) ||
                    glm::any(glm::greaterThanEqual(local, windowMaximum)))
                    continue;

                float zoneDensity = layer.zones.empty() ? 1.0f : 0.0f;
                for (auto i = layer.zones.rbegin(); i != layer.zones.rend(); ++i) {
                    if (glm::all(glm::greaterThanEqual(local, glm::dvec2(i->minimum))) &&
                        glm::all(glm::lessThan(local, glm::dvec2(i->maximum)))) {
                        zoneDensity = i->densityMultiplier;
                        break;
                    }
                }
                if (layer.densityMap) {
                    const auto &map = *layer.densityMap;
                    const auto uv = (local + halfExtent) / (halfExtent * 2.0);
                    const auto maskExtent = map.getExtent();
                    const auto point = (uv - 0.5) * glm::dvec2(maskExtent.width, maskExtent.height);
                    zoneDensity *= std::clamp(sampleSurface(map, glm::vec2(point)).height, 0.f, 1.f);
                }
                if (layer.densityMask)
                    zoneDensity *= std::clamp(layer.densityMask(glm::vec2(local)), 0.0f, 1.0f);
                if (randomUnit(seed + 2) >= zoneDensity / multiplier)
                    continue;
                const auto surface = sampleSurface(data, glm::vec2(local));
                if (surface.height < layer.elevationRange.x || surface.height > layer.elevationRange.y)
                    continue;
                const auto normal = glm::normalize(normalMatrix * surface.normal);
                if (!std::isfinite(normal.y) || normal.y < minimumUp)
                    continue;

                const auto position = glm::vec3(model * glm::vec4(local.x, surface.height, local.y, 1.0f));
                const float size = std::lerp(layer.scaleRange.x, layer.scaleRange.y, randomUnit(seed + 3));
                const float yaw = layer.randomYaw ? randomUnit(seed + 4) * 360.0f : 0.0f;
                auto &instance = placements.emplace_back();
                instance.position = {position.x, position.y + layer.heightOffset, position.z};
                const auto width = [&](unsigned salt) {
                    return size * (1.f + layer.widthVariation * (2.f * randomUnit(seed + salt) - 1.f));
                };
                instance.scale = {width(5), size, width(6)};
                instance.rotation.yaw = yaw;
                if (layer.alignToSlope) {
                    const auto alignment = glm::normalize(glm::quat(1.0f + normal.y, glm::cross(up, normal)));
                    instance.rotation = Rotation3d::fromGlmQuat(
                        alignment * glm::angleAxis(glm::radians(yaw), up));
                }
            }
        }
    });

    std::vector<Instance> result;
    size_t count = 0;
    for (const auto &row : rows)
        count += row.size();
    result.reserve(std::min(count, layer.maxInstances));
    for (auto &row : rows) {
        const auto count = std::min(row.size(), layer.maxInstances - result.size());
        result.insert(result.end(), std::make_move_iterator(row.begin()),
                      std::make_move_iterator(row.begin() + count));
    }
    return result;
}

}

size_t Terrain::addVegetation(Vegetation layer) {
    validate(layer);
    vegetation.push_back(std::move(layer));
    return vegetation.size() - 1;
}

void Terrain::setVegetation(size_t layer, Vegetation replacement) {
    validate(replacement);
    auto &previous = vegetation.at(layer);
    if (layer < vegetationCache.layers.size()) {
        auto &runtime = vegetationCache.layers[layer];
        if (previous.model.path != replacement.model.path ||
            previous.preserveLodComponents != replacement.preserveLodComponents) {
            runtime = {};
        } else {
            runtime.populated = false;
            const auto lod = distancesFor(replacement);
            for (const auto &mesh : runtime.meshes) {
                mesh->instanceWind = replacement.wind;
                mesh->varyFoliageColor = replacement.varyFoliageColor;
                mesh->castsShadows = replacement.castsShadows;
                mesh->instanceShadowDistance = replacement.shadowDistance;
                mesh->instancePathDistance = replacement.pathTracingDistance;
                mesh->instanceHandoffDistance = replacement.handoffDistance;
                mesh->instancePasses.clear();
                mesh->setLodDistances(lod.x, lod.y, replacement.renderDistance);
            }
        }
    }
    previous = std::move(replacement);
}

void Terrain::waitForVegetation() {
    for (auto &layer : vegetationCache.layers) {
        if (layer.pending.valid())
            layer.pending.wait();
    }
}

void Terrain::replaceVegetation(std::vector<Vegetation> layers) {
    for (const auto &layer : layers)
        validate(layer);
    vegetation = std::move(layers);
    vegetationCache = {};
}

void Terrain::clearVegetation() {
    vegetation.clear();
    vegetationCache = {};
}

std::span<const std::shared_ptr<CoreObject>> Terrain::prepareVegetation(const Position3d &camera) {
    if (!isVisible || vegetation.empty() || !data)
        return {};
    updateModelMatrix();
    const auto determinant = glm::determinant(glm::mat3(model));
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return {};

    auto &cache = vegetationCache;
    cache.layers.resize(vegetation.size());
    if (cache.transform != model || cache.revision != data->getRevision()) {
        for (auto &layer : cache.layers)
            layer.populated = false;
        cache.transform = model;
        cache.revision = data->getRevision();
    }

    const auto inverse = glm::inverse(model);
    const auto eye = inverse * glm::vec4(camera.toGlm(), 1.0f);
    const auto rows = glm::transpose(glm::mat3(inverse));
    const auto worldToLocal = glm::vec2(glm::length(rows[0]), glm::length(rows[2]));
    if (!finite(glm::vec2(eye.x, eye.z)) || !finite(worldToLocal))
        return {};
    bool changed = false;
    for (size_t i = 0; i < vegetation.size(); ++i) {
        const auto &layer = vegetation[i];
        auto &runtime = cache.layers[i];
        const auto interval = worldToLocal * (layer.renderDistance * 0.25f);
        const auto radius = worldToLocal * layer.renderDistance + interval * 0.5f;
        if (!finite(radius) || glm::any(glm::lessThanEqual(interval, glm::vec2(0.0f))))
            return {};
        const glm::vec2 focus(eye.x, eye.z);
        const bool ready = runtime.pending.valid() &&
            runtime.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        if (runtime.pending.valid() && !ready)
            continue;
        if (ready) {
            auto layouts = runtime.pending.get();
            const bool stale = !runtime.populated || runtime.pendingRevision != cache.revision ||
                               layouts.size() != runtime.meshes.size();
            runtime.pending = {};
            if (stale)
                continue;
            for (size_t j = 0; j < layouts.size(); ++j)
                runtime.meshes[j]->adoptInstances(std::move(layouts[j]));
            runtime.anchor = runtime.pendingAnchor;
            changed = true;
            continue;
        }
        if (runtime.populated && glm::all(glm::lessThanEqual(
                glm::abs(runtime.anchor - focus), interval * 0.5f)))
            continue;
        const auto step = interval * 0.85f;
        const auto anchor = glm::round(focus / step) * step;
        if (runtime.populated && !runtime.meshes.empty()) {
            std::vector<std::pair<CoreObject::RenderBounds, bool>> shapes;
            shapes.reserve(runtime.meshes.size());
            for (const auto &mesh : runtime.meshes)
                shapes.push_back(mesh->instanceMeshBounds());
            runtime.pendingAnchor = anchor;
            runtime.pendingRevision = cache.revision;
            runtime.pending = std::async(std::launch::async,
                [source = data, layer, model = model, inverse, anchor, radius, shapes = std::move(shapes)] {
                    auto instances = scatter(*source, layer, model, inverse, anchor, radius);
                    std::vector<CoreObject::InstanceLayout> layouts;
                    layouts.reserve(shapes.size());
                    for (size_t j = 0; j < shapes.size(); ++j)
                        layouts.push_back(CoreObject::layoutInstances(
                            j + 1 == shapes.size() ? std::move(instances) : instances,
                            shapes[j].first, shapes[j].second));
                    return layouts;
                });
            continue;
        }
        auto instances = scatter(*data, layer, model, inverse, anchor, radius);
        if (runtime.meshes.empty() && !instances.empty()) {
            Model asset;
            asset.loadModel(layer.model, {}, false, false, &cache.textures);
            const auto lod = distancesFor(layer);
            asset.setLodDistances(lod.x, lod.y, layer.renderDistance);
            auto meshes = std::move(asset.getObjects());
            for (const auto &mesh : meshes) {
                mesh->instanceWind = layer.wind;
                mesh->varyFoliageColor = layer.varyFoliageColor;
                mesh->castsShadows = layer.castsShadows;
                mesh->instanceShadowDistance = layer.shadowDistance;
                mesh->instancePathDistance = layer.pathTracingDistance;
                mesh->instanceHandoffDistance = layer.handoffDistance;
                mesh->instanceLodSpread = 0.25f;
                mesh->preserveLodComponents = layer.preserveLodComponents;
                mesh->initialize();
            }
            runtime.meshes = std::move(meshes);
        }
        for (size_t j = 0; j < runtime.meshes.size(); ++j) {
            auto &mesh = *runtime.meshes[j];
            mesh.terrainInstancesCurrent = false;
            mesh.instanceFrame.reset();
            auto &target = mesh.instances;
            if (j + 1 == runtime.meshes.size())
                target = std::move(instances);
            else
                target = instances;
        }
        runtime.anchor = anchor;
        runtime.populated = true;
        changed = true;
    }
    if (changed) {
        cache.activeMeshes.clear();
        for (const auto &layer : cache.layers) {
            for (const auto &mesh : layer.meshes) {
                if (!mesh->instances.empty())
                    cache.activeMeshes.push_back(mesh);
            }
        }
    }
    return cache.activeMeshes;
}
