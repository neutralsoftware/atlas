//
// Created by maxvdec on 7/12/2026.
//

#include "aurora/terrain.h"

#include "stb/stb_image.h"
#include "terrain_workers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <numeric>
#include <stdexcept>

TerrainData::TerrainData(const TerrainDataDescriptor &descriptor)
    : width(descriptor.width), height(descriptor.height),
      spacing(descriptor.spacing) {
    if (width < 2 || height < 2) {
        throw std::invalid_argument(
            "TerrainData must have a width and height of at least 2");
    }

    if (!std::isfinite(spacing.x) || !std::isfinite(spacing.y) ||
        spacing.x <= 0.0f || spacing.y <= 0.0f ||
        !std::isfinite((width - 1) * spacing.x) ||
        !std::isfinite((height - 1) * spacing.y)) {
        throw std::invalid_argument(
            "Spacing must be finite and greater than zero");
    }

    if (!std::isfinite(descriptor.initialHeight)) {
        throw std::invalid_argument("Initial height must be finite");
    }

    if (width > elevations.max_size() / height) {
        throw std::length_error("Terrain is too large");
    }

    elevations.resize(static_cast<size_t>(width) * height,
                      descriptor.initialHeight);
    const auto chunkCount = static_cast<size_t>(getChunkColumns()) * getChunkRows();
    heightRevisions.resize(chunkCount);
    paintRevisions.resize(chunkCount);
    elevationRange = elevationEnvelope = glm::vec2(descriptor.initialHeight);
}

size_t TerrainData::getIndex(uint32_t x, uint32_t z) const {
    if (x >= width || z >= height) {
        throw std::out_of_range("Coordinates are out of bounds");
    }

    return (static_cast<size_t>(z) * width) + x;
}

float TerrainData::getElevation(uint32_t x, uint32_t z) const {
    return elevations[getIndex(x, z)];
}

void TerrainData::setElevation(uint32_t x, uint32_t z, float elevation) {
    std::unique_lock lock(*streamingMutex);
    writeElevation(x, z, elevation);
    sculptSamples.erase(getIndex(x, z));
}

float TerrainData::getHeightOffset(uint32_t x, uint32_t z) const {
    const auto found = sculptSamples.find(getIndex(x, z));
    return found == sculptSamples.end() ? 0.0f : found->second.offset;
}

void TerrainData::setHeightOffset(uint32_t x, uint32_t z, float offset) {
    std::unique_lock lock(*streamingMutex);
    const auto index = getIndex(x, z);
    const auto previous = sculptSamples.find(index);
    const float base = previous == sculptSamples.end() ? elevations[index] :
                                                         previous->second.base;
    writeElevation(x, z, base + offset);
    if (offset == 0.0f)
        sculptSamples.erase(index);
    else
        sculptSamples.insert_or_assign(index, SculptSample{base, offset});
}

glm::vec2 TerrainData::getElevationRange() const {
    if (elevationRangeRevision != revision) {
        const auto [low, high] = std::ranges::minmax_element(elevations);
        elevationRange = {*low, *high};
        elevationRangeRevision = revision;
    }
    return elevationRange;
}

void TerrainData::writeElevation(uint32_t x, uint32_t z, float elevation) {
    if (!std::isfinite(elevation)) {
        throw std::invalid_argument("Elevation must be finite");
    }

    float &sample = elevations[getIndex(x, z)];
    if (sample == elevation)
        return;

    sample = elevation;
    elevationEnvelope.x = std::min(elevationEnvelope.x, elevation);
    elevationEnvelope.y = std::max(elevationEnvelope.y, elevation);
    ++revision;
    const auto firstChunk = [](uint32_t coordinate) {
        return coordinate > 1 ? (coordinate - 2) / chunkCells : 0u;
    };
    const auto lastColumn = std::min((x + 1) / chunkCells, getChunkColumns() - 1);
    const auto lastRow = std::min((z + 1) / chunkCells, getChunkRows() - 1);
    for (uint32_t row = firstChunk(z); row <= lastRow; ++row) {
        for (uint32_t column = firstChunk(x); column <= lastColumn; ++column)
            heightRevisions[static_cast<size_t>(row) * getChunkColumns() + column] =
                revision;
    }
}

TerrainPaint TerrainData::getPaint(uint32_t x, uint32_t z) const {
    const auto found = paintSamples.find(getIndex(x, z));
    return found == paintSamples.end() ? TerrainPaint{} : found->second;
}

void TerrainData::setPaint(uint32_t x, uint32_t z, const TerrainPaint &weights) {
    std::unique_lock lock(*streamingMutex);
    const int coverage = std::accumulate(weights.begin(), weights.end(), 0);
    if (coverage > 255)
        throw std::invalid_argument("Terrain paint weights exceed full coverage");
    const auto index = getIndex(x, z);
    if (getPaint(x, z) == weights)
        return;
    if (coverage == 0)
        paintSamples.erase(index);
    else
        paintSamples.insert_or_assign(index, weights);

    ++paintRevision;
    const auto firstColumn = x == 0 ? 0u : (x - 1) / chunkCells;
    const auto firstRow = z == 0 ? 0u : (z - 1) / chunkCells;
    const auto lastColumn = std::min(x / chunkCells, getChunkColumns() - 1);
    const auto lastRow = std::min(z / chunkCells, getChunkRows() - 1);
    for (uint32_t row = firstRow; row <= lastRow; ++row) {
        for (uint32_t column = firstColumn; column <= lastColumn; ++column)
            paintRevisions[static_cast<size_t>(row) * getChunkColumns() + column] =
                paintRevision;
    }
}

uint64_t TerrainData::getPaintRevision(uint32_t column, uint32_t row) const {
    getChunkRegion(column, row);
    return paintRevisions[static_cast<size_t>(row) * getChunkColumns() + column];
}

std::shared_ptr<TerrainData>
TerrainData::fromHeightmap(const Resource &resource, float minElevation,
                           float maxElevation, Magnitude2d spacing) {
    if (resource.type != ResourceType::Heightmap &&
        resource.type != ResourceType::Image) {
        throw std::invalid_argument(
            "TerrainData requires a heightmap or image resource");
    }

    if (!std::isfinite(maxElevation) || !std::isfinite(minElevation) ||
        minElevation >= maxElevation) {
        throw std::invalid_argument(
            "Invalid elevation range: minElevation must be less than "
            "maxElevation and both must be finite");
    }

#ifdef _WIN32
    auto *input = _wfopen(resource.path.c_str(), L"rb");
#else
    auto *input = std::fopen(resource.path.c_str(), "rb");
#endif
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(input, std::fclose);
    if (!file)
        throw std::runtime_error("Could not open terrain heightmap: " +
                                 resource.path.string());

    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_set_flip_vertically_on_load(false);
    const auto import = [&](auto *decoded, float maxSample) {
        using Sample = std::remove_pointer_t<decltype(decoded)>;
        std::unique_ptr<Sample, decltype(&stbi_image_free)> pixels(decoded, stbi_image_free);
        if (!pixels)
            throw std::runtime_error("Could not decode terrain heightmap: " +
                                     resource.path.string());
        if (width < 2 || height < 2)
            throw std::invalid_argument("Invalid heightmap dimensions");

        auto result = std::make_shared<TerrainData>(TerrainDataDescriptor{
            .width = static_cast<uint32_t>(width),
            .height = static_cast<uint32_t>(height),
            .spacing = spacing,
        });
        aurora::TerrainWorkers::get().forRanges(result->elevations.size(), 65536,
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i) {
                    const auto normalized = static_cast<float>(pixels.get()[i]) / maxSample;
                    result->elevations[i] = std::lerp(minElevation, maxElevation, normalized);
                }
            });
        result->finishSourceImport();
        return result;
    };

    if (stbi_is_16_bit_from_file(file.get())) {
        auto *pixels = stbi_load_from_file_16(file.get(), &width, &height,
                                              &channels, STBI_grey);
        return import(pixels, 65535.0f);
    }

    auto *pixels = stbi_load_from_file(file.get(), &width, &height, &channels, STBI_grey);
    return import(pixels, 255.0f);
}

std::shared_ptr<TerrainData>
TerrainData::fromGenerator(const TerrainDataDescriptor &descriptor,
                           TerrainGenerator &generator, float maxElevation) {
    auto result = std::make_shared<TerrainData>(descriptor);
    auto sample = result->elevations.begin();
    for (uint32_t z = 0; z < descriptor.height; ++z) {
        for (uint32_t x = 0; x < descriptor.width; ++x) {
            const float elevation = std::clamp(generator.generateHeight(x, z), 0.0f, 1.0f) *
                                    maxElevation;
            if (!std::isfinite(elevation))
                throw std::invalid_argument("Elevation must be finite");
            *sample++ = elevation;
        }
    }
    result->finishSourceImport();
    return result;
}

void TerrainData::finishSourceImport() {
    ++revision;
    elevationEnvelope = getElevationRange();
}

Position3d TerrainData::getSamplePosition(uint32_t x, uint32_t z) const {
    Size2d extent = getExtent();

    return {(x * spacing.x) - (extent.width * 0.5f), getElevation(x, z),
            (z * spacing.y) - (extent.height * 0.5f)};
}

Normal3d TerrainData::getSampleNormal(uint32_t x, uint32_t z) const {
    getIndex(x, z);

    uint32_t left = x > 0 ? x - 1 : x;
    uint32_t right = x < width - 1 ? x + 1 : x;

    uint32_t down = z > 0 ? z - 1 : z;
    uint32_t up = z < height - 1 ? z + 1 : z;

    float dx = getElevation(right, z) - getElevation(left, z);
    float dz = getElevation(x, up) - getElevation(x, down);

    dx /= (right - left) * spacing.x;
    dz /= (up - down) * spacing.y;

    return Normal3d(-dx, 1.0f, -dz).normalized();
}

TerrainMeshData TerrainData::generateMesh() const {
    TerrainMeshData mesh;

    const size_t sampleCount = static_cast<size_t>(width) * height;

    const size_t cellCount = static_cast<size_t>(width - 1) * (height - 1);
    if (sampleCount > std::numeric_limits<uint32_t>::max() ||
        cellCount > std::numeric_limits<uint32_t>::max() / 6) {
        throw std::overflow_error("Terrain is too large to generate mesh");
    }

    mesh.vertices.reserve(sampleCount);

    mesh.indices.reserve(cellCount * 6);

    for (uint32_t z = 0; z < height; z++) {
        for (uint32_t x = 0; x < width; x++) {
            mesh.vertices.push_back({
                .position = getSamplePosition(x, z),
                .normal = getSampleNormal(x, z),
                .uv =
                    {
                        .x = static_cast<float>(x) / (width - 1),
                        .y = static_cast<float>(z) / (height - 1),
                    },
            });
        }
    }

    for (uint32_t z = 0; z < height - 1; z++) {
        for (uint32_t x = 0; x < width - 1; x++) {
            uint32_t a = (z * width) + x;
            uint32_t b = a + 1;
            uint32_t c = a + width;
            uint32_t d = c + 1;

            mesh.indices.insert(mesh.indices.end(), {a, c, b, b, c, d});
        }
    }

    return mesh;
}


TerrainChunkRegion TerrainData::getChunkRegion(uint32_t column, uint32_t row) const {
    if (column >= getChunkColumns() || row >= getChunkRows())
        throw std::out_of_range("Terrain chunk coordinates are out of bounds");

    const uint32_t x = column * chunkCells;
    const uint32_t z = row * chunkCells;
    return {x, z, x + std::min(chunkCells, width - 1 - x),
            z + std::min(chunkCells, height - 1 - z)};
}

uint64_t TerrainData::getHeightRevision(uint32_t column, uint32_t row) const {
    getChunkRegion(column, row);
    return heightRevisions[static_cast<size_t>(row) * getChunkColumns() + column];
}

TerrainMeshData TerrainData::generateChunkMesh(TerrainChunkRegion region,
                                               uint32_t lod) const {
    if (region.endX >= width || region.endZ >= height ||
        region.endX <= region.x || region.endZ <= region.z ||
        region.endX - region.x > chunkCells || region.endZ - region.z > chunkCells)
        throw std::out_of_range("Invalid terrain chunk region");

    TerrainMeshData mesh;
    const auto columns = region.endX - region.x + 1;
    const auto rows = region.endZ - region.z + 1;
    const uint32_t step = 1u << std::min(lod, lodCount - 1);
    const uint32_t nextStep = std::min(step * 2, chunkCells);
    const auto interiorColumns = (columns - 2 + step - 1) / step;
    const auto interiorRows = (rows - 2 + step - 1) / step;
    const auto boundaryVertices = 2 * (columns + rows - 2);
    const auto vertexCapacity = boundaryVertices + interiorColumns * interiorRows;
    mesh.vertices.reserve(vertexCapacity);
    mesh.indices.reserve(3 * (2 * vertexCapacity - boundaryVertices - 2));
    const auto collapse = [&](uint32_t x, uint32_t z, uint32_t stride) {
        if (x != 0 && z != 0 && x + 1 != columns && z + 1 != rows) {
            x = 1 + (x - 1) / stride * stride;
            z = 1 + (z - 1) / stride * stride;
        }
        return z * columns + x;
    };

    std::array<uint32_t, (chunkCells + 1) * (chunkCells + 1)> indices;
    indices.fill(std::numeric_limits<uint32_t>::max());
    const auto vertexIndex = [&](uint32_t sample) {
        uint32_t &index = indices[sample];
        if (index != std::numeric_limits<uint32_t>::max())
            return index;

        const auto x = sample % columns + region.x;
        const auto z = sample / columns + region.z;
        const auto target = collapse(sample % columns, sample / columns, nextStep);
        const auto position = getSamplePosition(x, z);
        const auto normal = getSampleNormal(x, z);
        index = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({
            .position = position,
            .normal = normal,
            .uv = {static_cast<float>(x) / (width - 1),
                   static_cast<float>(z) / (height - 1)},
            .morphTarget = target == sample ? position :
                getSamplePosition(target % columns + region.x, target / columns + region.z),
            .morphNormal = target == sample ? normal :
                getSampleNormal(target % columns + region.x, target / columns + region.z),
        });
        return index;
    };
    const auto addTriangle = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (a == b || a == c || b == c)
            return;
        mesh.indices.insert(mesh.indices.end(),
                            {vertexIndex(a), vertexIndex(b), vertexIndex(c)});
    };

    const auto addCell = [&](uint32_t x, uint32_t z) {
        const auto a = collapse(x, z, step);
        const auto b = collapse(x + 1, z, step);
        const auto c = collapse(x, z + 1, step);
        const auto d = collapse(x + 1, z + 1, step);
        addTriangle(a, c, b);
        addTriangle(b, c, d);
    };
    for (uint32_t z = 0; z + 1 < rows; ++z) {
        if (z == 0 || z + 2 == rows) {
            for (uint32_t x = 0; x + 1 < columns; ++x)
                addCell(x, z);
            continue;
        }
        addCell(0, z);
        if (z % step == 0) {
            for (uint32_t x = step; x + 2 < columns; x += step)
                addCell(x, z);
        }
        if (columns > 2)
            addCell(columns - 2, z);
    }

    return mesh;
}
