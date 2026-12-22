#include "atlas/object.h"
#include "atlas/window.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace {

bool validLodDistances(float medium, float low, float maximum) {
    return std::isfinite(medium) && std::isfinite(low) && std::isfinite(maximum) &&
           medium > 0.0f && low > medium && (maximum == 0.0f || maximum > low);
}

struct TriangleHash {
    size_t operator()(const std::array<Index, 3> &triangle) const {
        size_t hash = triangle[0];
        for (size_t i = 1; i < triangle.size(); ++i)
            hash ^= triangle[i] + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        return hash;
    }
};

std::vector<Index> clusterTriangles(const std::vector<CoreVertex> &vertices,
    const std::vector<Index> &indices, glm::vec3 minimum, glm::vec3 maximum,
    unsigned int resolution) {
    const auto size = glm::max(maximum - minimum, glm::vec3(0.000001f));
    struct Cluster {
        Index representative;
        float error;
    };
    std::unordered_map<uint32_t, Cluster> clusters;
    clusters.reserve(vertices.size());
    std::vector<uint32_t> membership(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto coordinate = (vertices[i].position.toGlm() - minimum) / size *
                                static_cast<float>(resolution);
        const auto cell = glm::uvec3(glm::clamp(coordinate, glm::vec3(0.0f),
            glm::vec3(static_cast<float>(resolution - 1))));
        const auto normal = vertices[i].normal.toGlm();
        const auto orientation = (normal.x < -0.1f ? 1u : 0u) |
            (normal.y < -0.1f ? 2u : 0u) | (normal.z < -0.1f ? 4u : 0u);
        const auto key = cell.x | (cell.y << 8) | (cell.z << 16) | (orientation << 24);
        const auto offset = coordinate - glm::vec3(cell) - glm::vec3(0.5f);
        const auto error = glm::dot(offset, offset);
        membership[i] = key;
        const auto [it, inserted] = clusters.try_emplace(key, Cluster{static_cast<Index>(i), error});
        if (!inserted && error < it->second.error)
            it->second = {static_cast<Index>(i), error};
    }
    for (auto &entry : membership)
        entry = clusters.at(entry).representative;

    std::unordered_set<std::array<Index, 3>, TriangleHash> emitted;
    std::vector<Index> simplified;
    const auto indexCount = indices.empty() ? vertices.size() : indices.size();
    for (size_t i = 0; i + 2 < indexCount; i += 3) {
        std::array<Index, 3> triangle;
        for (size_t corner = 0; corner < 3; ++corner)
            triangle[corner] = membership[indices.empty() ? i + corner : indices[i + corner]];
        if (triangle[0] == triangle[1] || triangle[1] == triangle[2] ||
            triangle[2] == triangle[0])
            continue;
        std::ranges::rotate(triangle, std::ranges::min_element(triangle));
        if (emitted.insert(triangle).second)
            simplified.insert(simplified.end(), triangle.begin(), triangle.end());
    }
    return simplified;
}

uint32_t mixBits(uint32_t value) {
    value = (value ^ (value >> 16)) * 0x7feb352du;
    value = (value ^ (value >> 15)) * 0x846ca68bu;
    return value ^ (value >> 16);
}

std::vector<std::vector<Index>> foliageComponents(size_t vertexCount,
                                                  const std::vector<Index> &indices) {
    std::vector<Index> parent(vertexCount);
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Index vertex) {
        while (parent[vertex] != vertex) {
            parent[vertex] = parent[parent[vertex]];
            vertex = parent[vertex];
        }
        return vertex;
    };
    const auto indexAt = [&](size_t i) { return indices.empty() ? static_cast<Index>(i) : indices[i]; };
    const auto count = indices.empty() ? vertexCount : indices.size();
    for (size_t i = 0; i < count; i += 3) {
        const auto first = root(indexAt(i));
        parent[root(indexAt(i + 1))] = first;
        parent[root(indexAt(i + 2))] = first;
    }

    std::unordered_map<Index, std::vector<Index>> groups;
    for (size_t i = 0; i < count; i += 3) {
        auto &component = groups[root(indexAt(i))];
        component.insert(component.end(), {indexAt(i), indexAt(i + 1), indexAt(i + 2)});
    }
    std::vector<std::vector<Index>> result;
    result.reserve(groups.size());
    for (auto &[key, component] : groups)
        result.push_back(std::move(component));
    std::ranges::sort(result, {}, [](const auto &component) { return mixBits(component.front()); });
    const auto largest = std::ranges::max_element(result, {}, &std::vector<Index>::size);
    if (largest != result.end())
        std::ranges::rotate(result, largest);
    return result;
}

}

void Model::setLodDistances(float medium, float low, float maximum) {
    if (!validLodDistances(medium, low, maximum))
        throw std::invalid_argument("Model LOD distances must be finite and increasing");
    lodDistances = std::array{medium, low, maximum};
    for (const auto &mesh : objects) {
        if (mesh)
            mesh->setLodDistances(medium, low, maximum);
    }
}

void CoreObject::setLodDistances(float medium, float low, float maximum) {
    if (!validLodDistances(medium, low, maximum))
        throw std::invalid_argument("Mesh LOD distances must be finite and increasing");
    const auto distances = std::array{medium, low, maximum};
    if (lodDistances != distances) {
        lodDistances = distances;
        instancePasses = {};
        ++instanceRevision;
    }
}

void CoreObject::invalidateMeshDraws() {
    lodGeometry = {};
    lodGeometryReady = false;
    localMeshBounds.reset();
    meshBoundsReady = false;
    if (terrainInstancesCurrent.has_value())
        terrainInstancesCurrent = false;
    savedInstances.clear();
    instanceBounds.clear();
    instanceOrder.clear();
    instanceNodes.clear();
    instancePasses = {};
    instanceFrame.reset();
    ++instanceRevision;
}

void CoreObject::prepareLodGeometry() {
    if (lodDistances[0] == 0.0f || lodGeometryReady || !vbo)
        return;
    lodGeometryReady = true;
    const auto indexCount = indices.empty() ? vertices.size() : indices.size();
    if (indexCount < 24 || indexCount % 3 != 0 ||
        std::ranges::any_of(indices, [&](Index index) { return index >= vertices.size(); }))
        return;

    const auto upload = [&](size_t level, const std::vector<Index> &candidate,
                            const std::vector<CoreVertex> *expanded = nullptr) {
        auto buffer = opal::Buffer::create(opal::BufferUsage::IndexArray,
            candidate.size() * sizeof(Index), candidate.data(), opal::MemoryUsageType::GPUOnly, id);
        std::shared_ptr<opal::Buffer> vertexBuffer;
        if (expanded)
            vertexBuffer = opal::Buffer::create(opal::BufferUsage::VertexBuffer,
                expanded->size() * sizeof(CoreVertex), expanded->data(),
                opal::MemoryUsageType::GPUOnly, id);
        lodGeometry[level] = {createMeshDrawingState(buffer, {}, vertexBuffer),
                              static_cast<uint32_t>(candidate.size()), vertexBuffer};
    };
    const bool cards = material.alphaCutoff >= 0.0f;
    const std::array<size_t, 2> targets = cards
        ? std::array<size_t, 2>{indexCount * 11 / 20, indexCount * 6 / 25}
        : std::array<size_t, 2>{indexCount / 2, indexCount / 5};
    if (cards || preserveLodComponents) {
        const auto components = foliageComponents(vertices.size(), indices);
        const auto area = [&](const std::vector<Index> &component) {
            double total = 0.0;
            for (size_t i = 0; i + 2 < component.size(); i += 3) {
                const auto a = vertices[component[i]].position.toGlm();
                const auto b = vertices[component[i + 1]].position.toGlm();
                const auto c = vertices[component[i + 2]].position.toGlm();
                total += glm::length(glm::cross(b - a, c - a)) * 0.5;
            }
            return total;
        };
        double totalArea = 0.0;
        std::vector<double> areas;
        if (cards) {
            areas.reserve(components.size());
            for (const auto &component : components)
                totalArea += areas.emplace_back(area(component));
        }
        size_t previous = indexCount;
        for (size_t level = 0; level < targets.size(); ++level) {
            std::vector<Index> candidate;
            double keptArea = 0.0;
            size_t kept = 0;
            for (const auto &component : components) {
                if (!candidate.empty() && candidate.size() + component.size() > targets[level])
                    break;
                candidate.insert(candidate.end(), component.begin(), component.end());
                if (cards)
                    keptArea += areas[kept];
                ++kept;
            }
            if (candidate.empty() || candidate.size() >= previous)
                continue;
            if (!cards || totalArea <= 0.0 || keptArea <= 0.0) {
                upload(level, candidate);
                previous = candidate.size();
                continue;
            }
            const float growth = static_cast<float>(
                std::clamp(std::sqrt(totalArea / keptArea) * 0.8, 1.0, 1.45));
            auto expanded = vertices;
            std::vector<bool> moved(vertices.size(), false);
            for (size_t c = 0; c < kept; ++c) {
                const auto &component = components[c];
                if (areas[c] > totalArea * 0.2)
                    continue;
                glm::vec3 centroid(0.0f);
                for (const auto index : component)
                    centroid += vertices[index].position.toGlm();
                centroid /= static_cast<float>(component.size());
                for (const auto index : component) {
                    if (moved[index])
                        continue;
                    moved[index] = true;
                    const auto point = vertices[index].position.toGlm();
                    expanded[index].position = Position3d::fromGlm(centroid + (point - centroid) * growth);
                }
            }
            upload(level, candidate, &expanded);
            previous = candidate.size();
        }
        return;
    }

    auto minimum = vertices.front().position.toGlm();
    auto maximum = minimum;
    for (const auto &vertex : vertices) {
        const auto position = vertex.position.toGlm();
        if (glm::any(glm::isnan(position)) || glm::any(glm::isinf(position)))
            return;
        minimum = glm::min(minimum, position);
        maximum = glm::max(maximum, position);
    }

    size_t level = 0;
    size_t previous = indexCount;
    for (const unsigned int resolution : {32u, 16u, 8u, 4u, 2u, 1u}) {
        const auto candidate = clusterTriangles(vertices, indices, minimum, maximum, resolution);
        if (candidate.empty() || candidate.size() >= previous ||
            (candidate.size() > targets[level] && resolution != 1))
            continue;
        upload(level, candidate);
        previous = candidate.size();
        if (++level == lodGeometry.size())
            break;
    }
}

size_t CoreObject::selectLod(float distanceSquared) const {
    if (lodGeometry[1].state && distanceSquared >= lodDistances[1] * lodDistances[1])
        return 2;
    if (lodGeometry[0].state && distanceSquared >= lodDistances[0] * lodDistances[0])
        return 1;
    return 0;
}

std::pair<CoreObject::RenderBounds, bool> CoreObject::instanceMeshBounds() {
    if (!meshBoundsReady) {
        meshBoundsReady = true;
        localMeshBounds = importedRenderBounds;
        if (!localMeshBounds && !vertices.empty()) {
            const auto first = vertices.front().position.toGlm();
            RenderBounds bounds{first, first};
            for (const auto &vertex : vertices) {
                const auto point = vertex.position.toGlm();
                bounds.minimum = glm::min(bounds.minimum, point);
                bounds.maximum = glm::max(bounds.maximum, point);
            }
            localMeshBounds = bounds;
        }
    }
    const auto *mesh = dynamic_cast<const ModelMesh *>(this);
    return {localMeshBounds.value_or(RenderBounds{glm::vec3(0), glm::vec3(0)}),
            !mesh || mesh->getSkin().joints.empty()};
}

void CoreObject::buildInstanceNodes(std::vector<InstanceNode> &nodes, std::vector<uint32_t> &order,
                                    const std::vector<RenderBounds> &bounds) {
    nodes.clear();
    const auto spanBounds = [&](size_t first, size_t end) {
        auto span = bounds[order[first]];
        for (size_t i = first + 1; i < end; ++i) {
            const auto &item = bounds[order[i]];
            span.minimum = glm::min(span.minimum, item.minimum);
            span.maximum = glm::max(span.maximum, item.maximum);
        }
        return span;
    };
    const auto split = [&](auto &&splitNode, size_t first, size_t end) -> size_t {
        auto span = spanBounds(first, end);
        const auto node = nodes.size();
        nodes.push_back({span, first, end});
        if (end - first > 32) {
            auto size = span.maximum - span.minimum;
            int axis = size.x >= size.y ? 0 : 1;
            if (size.z > size[axis])
                axis = 2;
            const auto middle = first + (end - first) / 2;
            std::nth_element(order.begin() + first, order.begin() + middle,
                order.begin() + end, [&](uint32_t a, uint32_t b) {
                    const auto &left = bounds[a];
                    const auto &right = bounds[b];
                    return left.minimum[axis] + left.maximum[axis] <
                           right.minimum[axis] + right.maximum[axis];
                });
            splitNode(splitNode, first, middle);
            nodes[node].right = splitNode(splitNode, middle, end);
        }
        return node;
    };
    if (!order.empty())
        split(split, 0, order.size());
}

CoreObject::InstanceLayout CoreObject::layoutInstances(std::vector<Instance> instances,
    const RenderBounds &local, bool hierarchy) {
    InstanceLayout layout;
    const auto count = instances.size();
    const auto center = (local.minimum + local.maximum) * 0.5f;
    const auto extent = (local.maximum - local.minimum) * 0.5f;
    bool finiteBounds = true;
    layout.bounds.resize(count);
    for (size_t i = 0; i < count; ++i) {
        auto &instance = instances[i];
        instance.updateModelMatrix();
        const auto transform = instance.getModelMatrix();
        const auto worldCenter = glm::vec3(transform * glm::vec4(center, 1.0f));
        const auto worldExtent = glm::mat3(glm::abs(glm::vec3(transform[0])),
            glm::abs(glm::vec3(transform[1])), glm::abs(glm::vec3(transform[2]))) * extent;
        layout.bounds[i] = {worldCenter - worldExtent, worldCenter + worldExtent};
        finiteBounds &= glm::all(glm::lessThan(glm::abs(worldCenter) + worldExtent,
                                               glm::vec3(std::numeric_limits<float>::max())));
    }
    layout.order.resize(count);
    std::iota(layout.order.begin(), layout.order.end(), 0u);
    if (count > 0 && finiteBounds && hierarchy)
        buildInstanceNodes(layout.nodes, layout.order, layout.bounds);
    layout.saved = instances;
    layout.instances = std::move(instances);
    return layout;
}

void CoreObject::resetInstancePasses() {
    for (auto &pass : instancePasses) {
        pass.lastUsed = 0;
        for (auto &batch : pass.batches) {
            batch.indices.clear();
            batch.fades.clear();
            batch.state.reset();
        }
    }
}

void CoreObject::adoptInstances(InstanceLayout layout) {
    instances = std::move(layout.instances);
    savedInstances = std::move(layout.saved);
    instanceBounds = std::move(layout.bounds);
    instanceOrder = std::move(layout.order);
    instanceNodes = std::move(layout.nodes);
    resetInstancePasses();
    terrainInstancesCurrent = true;
    auto *window = Window::mainWindow;
    instanceFrame = window && window->device
        ? std::optional<long>(window->device->frameCount) : std::nullopt;
    ++instanceRevision;
}

uint64_t CoreObject::getInstanceRevision() {
    if (terrainInstancesCurrent.value_or(false) && instances.size() == savedInstances.size())
        return instanceRevision;
    if (instances.empty() && savedInstances.empty())
        return instanceRevision;
    auto *window = Window::mainWindow;
    const std::optional<long> frame = window && window->device
        ? std::optional<long>(window->device->frameCount) : std::nullopt;
    if (frame && frame == instanceFrame && instances.size() == savedInstances.size())
        return instanceRevision;
    instanceFrame = frame;
    if (terrainInstancesCurrent.has_value())
        terrainInstancesCurrent = true;
    if (instances == savedInstances)
        return instanceRevision;

    const auto count = instances.size();
    const auto [local, hierarchy] = instanceMeshBounds();
    if (count != instanceOrder.size() || instanceNodes.empty()) {
        const auto terrain = terrainInstancesCurrent;
        adoptInstances(layoutInstances(std::move(instances), local, hierarchy));
        terrainInstancesCurrent = terrain;
        instanceFrame = frame;
        return instanceRevision;
    }
    resetInstancePasses();
    const auto center = (local.minimum + local.maximum) * 0.5f;
    const auto extent = (local.maximum - local.minimum) * 0.5f;
    bool finiteBounds = true;
    for (size_t i = 0; i < count; ++i) {
        auto &instance = instances[i];
        instance.updateModelMatrix();
        const auto transform = instance.getModelMatrix();
        const auto worldCenter = glm::vec3(transform * glm::vec4(center, 1.0f));
        const auto worldExtent = glm::mat3(glm::abs(glm::vec3(transform[0])),
            glm::abs(glm::vec3(transform[1])), glm::abs(glm::vec3(transform[2]))) * extent;
        instanceBounds[i] = {worldCenter - worldExtent, worldCenter + worldExtent};
        finiteBounds &= glm::all(glm::lessThan(glm::abs(worldCenter) + worldExtent,
                                               glm::vec3(std::numeric_limits<float>::max())));
    }
    savedInstances = instances;
    if (!finiteBounds || !hierarchy) {
        instanceNodes.clear();
        return ++instanceRevision;
    }
    for (size_t i = instanceNodes.size(); i-- > 0;) {
        auto &node = instanceNodes[i];
        if (node.right != 0) {
            const auto &left = instanceNodes[i + 1].bounds;
            const auto &right = instanceNodes[node.right].bounds;
            node.bounds = {glm::min(left.minimum, right.minimum),
                           glm::max(left.maximum, right.maximum)};
        } else {
            auto span = instanceBounds[instanceOrder[node.first]];
            for (size_t k = node.first + 1; k < node.end; ++k) {
                const auto &item = instanceBounds[instanceOrder[k]];
                span.minimum = glm::min(span.minimum, item.minimum);
                span.maximum = glm::max(span.maximum, item.maximum);
            }
            node.bounds = span;
        }
    }
    return ++instanceRevision;
}

const CoreObject::InstancePass &CoreObject::prepareInstanceDraws(
    const glm::mat4 &clip, const glm::vec3 &camera, bool allowLod, bool shadow) {
    const bool limitedShadow = shadow && instanceShadowDistance > 0.f;
    const float range = limitedShadow ? std::min(instanceShadowDistance, lodDistances[2]) : lodDistances[2];
    getInstanceRevision();
    if (instancePasses.empty())
        instancePasses.resize(8);
    const bool preserveOrder = !useDeferredRendering || renderLateForward || isDecal();
    const bool terrainBatch = terrainInstancesCurrent.value_or(false) && !preserveOrder;
    const float reuseDistance = 0.39f + 0.15f * float(mixBits(std::bit_cast<uint32_t>(range)) & 255u) / 255.f;
    const float padding = terrainBatch ? 0.65f + range * 0.024f : 0.f;
    const auto frustum = [](const glm::mat4 &matrix) {
        const auto rows = glm::transpose(matrix);
        glm::vec4 nearPlane = rows[3] + rows[2];
#ifdef GLM_FORCE_DEPTH_ZERO_TO_ONE
        nearPlane = rows[2];
#endif
        return std::array{rows[3] + rows[0], rows[3] - rows[0],
            rows[3] + rows[1], rows[3] - rows[1], nearPlane, rows[3] - rows[2]};
    };
    const auto planes = frustum(clip);
    const auto cached = std::ranges::find_if(instancePasses, [&](const auto &pass) {
        if (!pass.lastUsed || pass.shadow != limitedShadow || pass.lod != allowLod ||
            pass.preserveOrder != preserveOrder || pass.cameraPass != terrainBatch)
            return false;
        if (pass.clip == clip && pass.camera == camera)
            return true;
        if (!terrainBatch || glm::distance(pass.camera, camera) > reuseDistance)
            return false;
        const auto previous = frustum(pass.clip);
        for (size_t i = 0; i < planes.size(); ++i) {
            const float size = glm::length(glm::vec3(planes[i]));
            const float oldSize = glm::length(glm::vec3(previous[i]));
            if (size < 1e-8f || oldSize < 1e-8f)
                return false;
            if (i == 5 && !instanceNodes.empty()) {
                const auto &bounds = instanceNodes.front().bounds;
                const auto containsBatch = [&](glm::vec4 plane) {
                    const auto closest = glm::mix(bounds.maximum, bounds.minimum,
                        glm::greaterThan(glm::vec3(plane), glm::vec3(0.f)));
                    return glm::dot(plane, glm::vec4(closest, 1.f)) >= 0.f;
                };
                if (containsBatch(previous[i]) && containsBatch(planes[i]))
                    continue;
            }
            const auto delta = previous[i] / oldSize - planes[i] / size;
            if (std::abs(glm::dot(delta, glm::vec4(camera, 1.f))) +
                glm::length(glm::vec3(delta)) * (range + 32.f) > padding)
                return false;
        }
        return true;
    });
    if (cached != instancePasses.end()) {
        cached->lastUsed = ++instancePassTick;
        return *cached;
    }
    std::array<float, planes.size()> margin{};
    if (terrainBatch)
        for (size_t i = 0; i < planes.size(); ++i)
            margin[i] = padding * glm::length(glm::vec3(planes[i]));
    std::array<glm::vec3, planes.size()> absoluteNormals;
    std::ranges::transform(planes, absoluteNormals.begin(),
        [](const glm::vec4 &plane) { return glm::abs(glm::vec3(plane)); });
    const auto testFrustum = [&](const RenderBounds &bounds, bool &inside) {
        const auto center = (bounds.minimum + bounds.maximum) * 0.5f;
        const auto extent = (bounds.maximum - bounds.minimum) * 0.5f;
        inside = true;
        for (size_t i = 0; i < planes.size(); ++i) {
            const auto distance = glm::dot(glm::vec3(planes[i]), center) + planes[i].w;
            const auto radius = glm::dot(absoluteNormals[i], extent);
            if (distance + radius < -0.0001f - margin[i])
                return false;
            inside &= distance - radius >= 0.0f;
        }
        return true;
    };
    const auto withinRange = [&](const RenderBounds &bounds) {
        if (range == 0.0f)
            return true;
        const auto offset = camera - glm::clamp(camera, bounds.minimum, bounds.maximum);
        return glm::dot(offset, offset) <= range * range;
    };
    std::array<std::vector<std::pair<uint32_t, uint8_t>>, 3> selected;
    const auto encode = [](float amount, bool incoming) {
        const float value = std::clamp(amount, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(value * 127.0f) + (incoming ? 128 : 0));
    };
    const auto append = [&](uint32_t index) {
        const auto &bounds = instanceBounds[index];
        const auto offset = (bounds.minimum + bounds.maximum) * 0.5f - camera;
        float bias = 1.0f;
        if (instanceLodSpread > 0.0f) {
            const auto &position = savedInstances[index].position;
            const auto hashX = mixBits(std::bit_cast<uint32_t>(static_cast<float>(position.x)));
            const auto hash = mixBits(hashX ^ std::bit_cast<uint32_t>(static_cast<float>(position.z)));
            bias += instanceLodSpread * static_cast<float>(hash >> 8) / 16777216.0f;
        }
        const float distance = std::sqrt(glm::dot(offset, offset)) * bias;
        float arrival = 1.0f;
        if (instanceHandoffDistance > 0.0f) {
            const float end = instanceHandoffDistance;
            const float start = end - std::max(end * 0.2f, 4.0f);
            if (distance <= start)
                return;
            arrival = glm::smoothstep(start, end, distance);
        }
        float fade = 0.0f;
        if (range > 0.0f) {
            const float band = std::max(range * 0.2f, 4.0f);
            if (distance >= range)
                return;
            fade = glm::smoothstep(range - band, range, distance);
        }
        if (arrival < 1.0f) {
            size_t near = 0;
            for (size_t i = 0; i < lodGeometry.size(); ++i)
                if (lodGeometry[i].state && distance >= lodDistances[i] && allowLod)
                    near = i + 1;
            selected[near].emplace_back(index, encode(arrival, true));
            return;
        }
        if (!allowLod) {
            selected[0].emplace_back(index, encode(fade, false));
            return;
        }
        size_t level = 0;
        for (size_t i = 0; i < lodGeometry.size(); ++i)
            if (lodGeometry[i].state && distance >= lodDistances[i])
                level = i + 1;
        {
            for (size_t i = 0; i < lodGeometry.size(); ++i) {
                if (!lodGeometry[i].state)
                    continue;
                const float boundary = lodDistances[i];
                float width = std::max(boundary * 0.26f, 3.0f);
                if (lodGeometry[1 - i].state)
                    width = std::min(width, 0.5f * std::abs(lodDistances[1] - lodDistances[0]));
                if (width <= 0.0f)
                    continue;
                const float t = (distance - boundary + width) / (2.0f * width);
                if (t <= 0.0f || t >= 1.0f)
                    continue;
                size_t lower = 0;
                for (size_t j = 0; j < i; ++j)
                    if (lodGeometry[j].state)
                        lower = j + 1;
                const float blend = glm::smoothstep(0.0f, 1.0f, t);
                selected[lower].emplace_back(index, encode(1.0f - (1.0f - blend) * (1.0f - fade), false));
                selected[i + 1].emplace_back(index, encode(blend * (1.0f - fade), true));
                return;
            }
        }
        selected[level].emplace_back(index, encode(fade, false));
    };
    const auto visit = [&](auto &&visitNode, size_t index, bool inside) -> void {
        const auto &node = instanceNodes[index];
        if (!withinRange(node.bounds) || (!inside && !testFrustum(node.bounds, inside)))
            return;
        if (node.right != 0) {
            visitNode(visitNode, index + 1, inside);
            visitNode(visitNode, node.right, inside);
            return;
        }
        for (size_t i = node.first; i < node.end; ++i) {
            const auto item = instanceOrder[i];
            bool insideLeaf = false;
            if (withinRange(instanceBounds[item]) &&
                (inside || testFrustum(instanceBounds[item], insideLeaf)))
                append(item);
        }
    };
    if (instanceNodes.empty()) {
        for (const auto i : instanceOrder)
            append(i);
    } else {
        visit(visit, 0, false);
    }
    if (preserveOrder) {
        for (auto &selection : selected)
            std::ranges::sort(selection);
    }
    std::array<std::vector<uint32_t>, 3> chosen;
    std::array<std::vector<uint8_t>, 3> fades;
    for (size_t level = 0; level < selected.size(); ++level) {
        chosen[level].reserve(selected[level].size());
        fades[level].reserve(selected[level].size());
        for (const auto &[index, fade] : selected[level]) {
            chosen[level].push_back(index);
            fades[level].push_back(fade);
        }
    }

    const auto sameBatches = std::ranges::find_if(instancePasses, [&](const auto &pass) {
        if (pass.lastUsed == 0)
            return false;
        for (size_t level = 0; level < chosen.size(); ++level)
            if (pass.batches[level].indices != chosen[level] || pass.batches[level].fades != fades[level])
                return false;
        return true;
    });
    auto &pass = sameBatches != instancePasses.end() ? *sameBatches
        : *std::ranges::min_element(instancePasses, {}, &InstancePass::lastUsed);
    pass.clip = clip;
    pass.camera = camera;
    pass.lod = allowLod;
    pass.shadow = limitedShadow;
    pass.cameraPass = terrainBatch;
    pass.preserveOrder = preserveOrder;
    pass.lastUsed = 0;
    for (size_t level = 0; level < chosen.size(); ++level) {
        auto &batch = pass.batches[level];
        auto &indices = chosen[level];
        if (batch.indices == indices && batch.fades == fades[level])
            continue;
        std::shared_ptr<opal::DrawingState> state;
        if (!indices.empty()) {
            std::vector<glm::mat4> transforms;
            transforms.reserve(indices.size());
            for (size_t i = 0; i < indices.size(); ++i) {
                auto &transform = transforms.emplace_back(savedInstances[indices[i]].getModelMatrix());
                const auto code = fades[level][i];
                transform[0][3] = code == 0 ? 0.0f
                    : static_cast<float>(code & 127u) / 127.0f + (code & 128u ? 1.0f : 0.0f);
            }
            batch.slot = (batch.slot + 1) % batch.ring.size();
            auto &buffer = batch.ring[batch.slot];
            const auto bytes = transforms.size() * sizeof(glm::mat4);
            if (!buffer || batch.capacity[batch.slot] < bytes) {
                batch.capacity[batch.slot] = std::max(bytes + bytes / 2, sizeof(glm::mat4) * 64);
                std::vector<glm::mat4> padded(batch.capacity[batch.slot] / sizeof(glm::mat4));
                std::ranges::copy(transforms, padded.begin());
                buffer = opal::Buffer::create(opal::BufferUsage::GeneralPurpose,
                    padded.size() * sizeof(glm::mat4), padded.data(), opal::MemoryUsageType::CPUToGPU, id);
            } else {
                buffer->updateData(0, bytes, transforms.data());
            }
            const auto &indexBuffer = level == 0 ? ebo : lodGeometry[level - 1].state->indexBuffer;
            state = createMeshDrawingState(indexBuffer, buffer,
                level == 0 ? nullptr : lodGeometry[level - 1].vertexBuffer);
        }
        batch.state = std::move(state);
        batch.indices = std::move(indices);
        batch.fades = std::move(fades[level]);
    }
    pass.lastUsed = ++instancePassTick;
    return pass;
}

void CoreObject::drawInstanceBatches(const std::shared_ptr<opal::CommandBuffer> &commands,
                                    const InstancePass &pass) const {
    for (size_t level = 0; level < pass.batches.size(); ++level) {
        const auto &batch = pass.batches[level];
        if (!batch.state)
            continue;
        const auto count = static_cast<uint32_t>(batch.indices.size());
        commands->bindDrawingState(batch.state);
        const auto indexCount = level == 0 ? indices.size() : lodGeometry[level - 1].indexCount;
        if (indexCount != 0)
            commands->drawIndexed(indexCount, count, 0, 0, 0, id);
        else
            commands->draw(vertices.size(), count, 0, 0, id);
    }
}
