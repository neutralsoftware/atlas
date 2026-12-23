#include "aurora/terrain.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/intersect.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

bool Terrain::getWorldBounds(glm::vec3 &minimum, glm::vec3 &maximum) const {
    if (!data)
        return false;

    const auto extent = data->getExtent();
    const auto elevations = data->getElevationRange();
    const glm::vec3 localCenter(0.0f, elevations.x * 0.5f + elevations.y * 0.5f, 0.0f);
    const glm::vec3 localExtent(extent.width * 0.5f,
                               elevations.y * 0.5f - elevations.x * 0.5f,
                               extent.height * 0.5f);
    const auto center = glm::vec3(model * glm::vec4(localCenter, 1.0f));
    const auto bounds = glm::mat3(glm::abs(glm::vec3(model[0])),
                                 glm::abs(glm::vec3(model[1])),
                                 glm::abs(glm::vec3(model[2]))) * localExtent;
    minimum = center - bounds;
    maximum = center + bounds;
    return true;
}

std::optional<glm::vec3> Terrain::intersectSurface(const glm::vec3 &start,
                                                    const glm::vec3 &end) const {
    if (!data || !isVisible || !std::isfinite(glm::determinant(model)) ||
        std::abs(glm::determinant(model)) <= 1e-12f)
        return std::nullopt;

    const auto inverse = glm::inverse(model);
    const auto origin = glm::vec3(inverse * glm::vec4(start, 1.0f));
    const auto direction = glm::vec3(inverse * glm::vec4(end - start, 0.0f));
    const auto terrainOrigin = data->getSamplePosition(0, 0);
    const auto spacing = data->getSpacing();
    const glm::vec2 sampleSize(spacing.x, spacing.y);
    const glm::vec2 gridOrigin = (glm::vec2(origin.x, origin.z) -
                                  glm::vec2(terrainOrigin.x, terrainOrigin.z)) / sampleSize;
    const auto gridDirection = glm::vec2(direction.x, direction.z) / sampleSize;
    const glm::ivec2 cells(data->getWidth() - 1, data->getHeight() - 1);

    float entry = 0.0f;
    float exit = 1.0f;
    for (int axis = 0; axis < 2; ++axis) {
        if (gridDirection[axis] == 0.0f) {
            if (gridOrigin[axis] < 0.0f || gridOrigin[axis] > cells[axis])
                return std::nullopt;
            continue;
        }
        const float a = -gridOrigin[axis] / gridDirection[axis];
        const float b = (cells[axis] - gridOrigin[axis]) / gridDirection[axis];
        entry = std::max(entry, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
    }
    if (entry > exit || !std::isfinite(entry))
        return std::nullopt;

    const auto first = glm::floor(gridOrigin + gridDirection * entry);
    auto cell = glm::ivec2(glm::clamp(first, glm::vec2(0), glm::vec2(cells - 1)));
    const glm::ivec2 step(gridDirection.x > 0.0f ? 1 : -1,
                         gridDirection.y > 0.0f ? 1 : -1);
    const auto sample = [&](int x, int z) {
        return data->getSamplePosition(static_cast<uint32_t>(x),
                                       static_cast<uint32_t>(z)).toGlm();
    };
    const auto crossAt = [&](int axis) {
        if (gridDirection[axis] == 0.0f)
            return std::numeric_limits<float>::infinity();
        return (cell[axis] + (step[axis] > 0 ? 1 : 0) - gridOrigin[axis]) /
               gridDirection[axis];
    };
    while (cell.x >= 0 && cell.y >= 0 && cell.x < cells.x && cell.y < cells.y) {
        const auto a = sample(cell.x, cell.y);
        const auto b = sample(cell.x + 1, cell.y);
        const auto c = sample(cell.x, cell.y + 1);
        const auto d = sample(cell.x + 1, cell.y + 1);
        glm::vec2 barycentric;
        float hit = 0.0f;
        float nearest = std::numeric_limits<float>::infinity();
        if (glm::intersectRayTriangle(origin, direction, a, c, b, barycentric, hit) &&
            hit >= 0.0f && hit <= 1.0f)
            nearest = hit;
        if (glm::intersectRayTriangle(origin, direction, b, c, d, barycentric, hit) &&
            hit >= 0.0f && hit <= 1.0f)
            nearest = std::min(nearest, hit);
        if (std::isfinite(nearest))
            return origin + direction * nearest;

        const auto nextX = crossAt(0);
        const auto nextZ = crossAt(1);
        if (std::min(nextX, nextZ) > exit)
            break;
        if (nextX <= nextZ)
            cell.x += step.x;
        if (nextZ <= nextX)
            cell.y += step.y;
    }

    return std::nullopt;
}

void Terrain::setBrushPreview(std::optional<glm::vec3> localHit, float radius) {
    brushPreview = localHit ? glm::vec4(localHit->x, localHit->z, radius, 1.0f)
                            : glm::vec4(0.0f);
}

std::vector<TerrainSampleEdit> Terrain::applyBrush(glm::vec3 localHit,
                                                     const TerrainBrush &brush) {
    std::vector<TerrainSampleEdit> changes;
    if (!data || !std::isfinite(brush.radius) || brush.radius <= 0.0f ||
        !std::isfinite(brush.strength) || brush.strength <= 0.0f ||
        !std::isfinite(localHit.x) || !std::isfinite(localHit.y) ||
        !std::isfinite(localHit.z))
        return changes;

    waitForVegetation();
    const bool paint = brush.mode == TerrainBrushMode::Paint;
    const bool erase = brush.mode == TerrainBrushMode::Erase;
    const auto layerCount = biomes.empty() ? maxBiomeLayers :
                                            std::min(biomes.size(), maxBiomeLayers);
    if (paint && brush.layer >= layerCount)
        return changes;

    const glm::vec2 horizontalScale = glm::abs(glm::vec2(scale.x, scale.z));
    if (glm::any(glm::lessThanEqual(horizontalScale, glm::vec2(0.00001f))))
        return changes;
    const auto corner = data->getSamplePosition(0, 0);
    const auto spacing = data->getSpacing();
    const glm::vec2 gridSpacing(spacing.x, spacing.y);
    const glm::vec2 center(localHit.x, localHit.z);
    const auto sampleCenter = (center - glm::vec2(corner.x, corner.z)) / gridSpacing;
    const auto sampleRadius = glm::vec2(brush.radius) / (gridSpacing * horizontalScale);
    const glm::vec2 maximum(data->getWidth() - 1, data->getHeight() - 1);
    const auto first = glm::uvec2(glm::clamp(glm::ceil(sampleCenter - sampleRadius),
                                            glm::vec2(0), maximum));
    const auto last = glm::uvec2(glm::clamp(glm::floor(sampleCenter + sampleRadius),
                                           glm::vec2(0), maximum));

    for (uint32_t z = first.y; z <= last.y; ++z) {
        for (uint32_t x = first.x; x <= last.x; ++x) {
            const auto displacement = (glm::vec2(x, z) - sampleCenter) *
                                       gridSpacing * horizontalScale;
            const float distance = glm::length(displacement) / brush.radius;
            if (distance >= 1.0f)
                continue;

            const float intensity = (1.0f - glm::smoothstep(0.0f, 1.0f, distance)) *
                                    brush.strength;
            const float amount = std::clamp(intensity, 0.0f, 1.0f);
            const auto originalPaint = data->getPaint(x, z);
            const float originalOffset = data->getHeightOffset(x, z);
            auto edit = TerrainSampleEdit{x, z, originalOffset, originalPaint};
            if (paint || erase) {
                for (uint32_t layer = 0; layer < edit.paint.size(); ++layer) {
                    const bool selected = paint && layer == brush.layer;
                    const float blended = std::lerp(
                        static_cast<float>(originalPaint[layer]), selected ? 255.0f : 0.0f, amount);
                    edit.paint[layer] = static_cast<uint8_t>(
                        selected ? std::ceil(blended) : std::floor(blended));
                }
            } else if (brush.mode == TerrainBrushMode::Smooth) {
                const auto left = x == 0 ? x : x - 1;
                const auto right = std::min(x + 1, data->getWidth() - 1);
                const auto lower = z == 0 ? z : z - 1;
                const auto upper = std::min(z + 1, data->getHeight() - 1);
                const float average = 0.25f *
                    (data->getElevation(left, z) + data->getElevation(right, z) +
                     data->getElevation(x, lower) + data->getElevation(x, upper));
                edit.heightOffset += (average - data->getElevation(x, z)) * amount;
            } else if (brush.mode == TerrainBrushMode::Flatten) {
                const float target = brush.flattenHeight.value_or(localHit.y);
                edit.heightOffset += (target - data->getElevation(x, z)) * amount;
            } else {
                const float direction = brush.mode == TerrainBrushMode::Lower ? -1.0f : 1.0f;
                edit.heightOffset += direction * intensity;
            }
            if (std::isfinite(edit.heightOffset) &&
                (edit.heightOffset != originalOffset || edit.paint != originalPaint))
                changes.push_back(edit);
        }
    }

    for (const auto &change : changes) {
        data->setHeightOffset(change.x, change.z, change.heightOffset);
        data->setPaint(change.x, change.z, change.paint);
    }
    return changes;
}
