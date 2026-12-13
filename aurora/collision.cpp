#include "aurora/terrain.h"

#include "atlas/window.h"
#include "bezel/bezel.h"
#include "terrain_workers.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#ifndef BEZEL_NATIVE
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#endif

#ifndef BEZEL_NATIVE
namespace {
JPH::RefConst<JPH::Shape> cookTerrainChunk(const TerrainData &data,
                                           TerrainChunkRegion region,
                                           glm::vec3 origin, glm::vec3 scale) {
    const auto columns = region.endX - region.x + 1;
    const auto rows = region.endZ - region.z + 1;
    JPH::VertexList vertices;
    vertices.reserve(columns * rows);
    for (uint32_t z = region.z; z <= region.endZ; ++z) {
        for (uint32_t x = region.x; x <= region.endX; ++x) {
            const auto point = (data.getSamplePosition(x, z).toGlm() - origin) * scale;
            vertices.emplace_back(point.x, point.y, point.z);
        }
    }

    JPH::IndexedTriangleList triangles;
    triangles.reserve((columns - 1) * (rows - 1) * 2);
    const bool mirrored = scale.x * scale.y * scale.z < 0.0f;
    const auto addTriangle = [&](uint32_t a, uint32_t b, uint32_t c) {
        triangles.emplace_back(a, mirrored ? c : b, mirrored ? b : c, 0);
    };
    for (uint32_t z = 0; z + 1 < rows; ++z) {
        for (uint32_t x = 0; x + 1 < columns; ++x) {
            const auto a = z * columns + x;
            const auto b = a + 1;
            const auto c = a + columns;
            const auto d = c + 1;
            addTriangle(a, c, b);
            addTriangle(b, c, d);
        }
    }

    JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    const auto shape = settings.Create();
    return shape.IsValid() ? shape.Get() : JPH::RefConst<JPH::Shape>{};
}
}
#endif

Terrain::CollisionState &Terrain::CollisionState::operator=(
    const CollisionState &other) {
    if (this != &other)
        clear();
    return *this;
}

Terrain::CollisionState::~CollisionState() { clear(); }

void Terrain::CollisionState::clear() {
#ifndef BEZEL_NATIVE
    auto activeWorld = world.lock();
    for (const auto &chunk : chunks) {
        if (!chunk.body || chunk.body->id.joltId == bezel::INVALID_JOLT_ID)
            continue;
        if (activeWorld) {
            chunk.body->destroy(activeWorld);
        } else {
            auto &registry = bezel_jolt::bodyIdToRigidbodyMap;
            const auto entry = registry.find(JPH::BodyID(chunk.body->id.joltId));
            if (entry != registry.end() && entry->second == chunk.body.get())
                registry.erase(entry);
        }
    }
#endif
    chunks.clear();
    world.reset();
    range = {};
    complete = false;
}

void Terrain::onRemovedFromWorld() { collision.clear(); }

void Terrain::setCollisionFocus(std::optional<Position3d> center, float radius) {
    if (!center) {
        collisionFocus.reset();
        return;
    }
    const auto point = center->toGlm();
    if (!std::isfinite(radius) || radius <= 0.0f ||
        !std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
        throw std::invalid_argument("Terrain collision focus requires a finite center and positive radius");
    collisionFocus = CollisionFocus{point, radius};
}

void Terrain::beforePhysics() {
    GameObject::beforePhysics();
#ifndef BEZEL_NATIVE
    auto *window = Window::mainWindow;
    if (!data || !window || !window->physicsWorld)
        return;

    updateModelMatrix();
    const glm::vec3 scaleVector = scale.toGlm();
    if (!collisionEnabled || rigidbody != nullptr ||
        !std::isfinite(glm::determinant(model)) ||
        !std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(position.z) ||
        glm::any(glm::lessThan(glm::abs(scaleVector), glm::vec3(0.00001f)))) {
        if (!collision.chunks.empty())
            collision.clear();
        return;
    }

    auto world = window->physicsWorld;
    if (collision.world.lock() != world) {
        collision.clear();
        collision.world = world;
    }

    const auto columns = data->getChunkColumns();
    const auto rows = data->getChunkRows();
    CollisionState::Range active{0, 0, columns, rows};
    if (collisionFocus) {
        const auto inverse = glm::inverse(model);
        const auto local = glm::vec3(inverse * glm::vec4(collisionFocus->center, 1.0f));
        const auto extent = data->getExtent();
        const auto spacing = data->getSpacing();
        const auto row = glm::transpose(glm::mat3(inverse));
        const auto radiusX = glm::length(row[0]) * collisionFocus->radius;
        const auto radiusZ = glm::length(row[2]) * collisionFocus->radius;
        const auto chunkCoordinate = [](float offset, float step, uint32_t count) {
            return static_cast<uint32_t>(std::clamp(std::floor(offset / step),
                                                     0.0f, static_cast<float>(count)));
        };
        const auto x = local.x + extent.width * 0.5f;
        const auto z = local.z + extent.height * 0.5f;
        const auto spanX = spacing.x * TerrainData::chunkCells;
        const auto spanZ = spacing.y * TerrainData::chunkCells;
        active = {
            chunkCoordinate(x - radiusX, spanX, columns),
            chunkCoordinate(z - radiusZ, spanZ, rows),
            chunkCoordinate(x + radiusX + spanX, spanX, columns),
            chunkCoordinate(z + radiusZ + spanZ, spanZ, rows),
        };
    }

    const auto revision = data->getRevision();
    if (collision.complete && collision.transform == model &&
        collision.revision == revision && collision.range == active)
        return;

    collision.chunks.resize(static_cast<size_t>(columns) * rows);
    const auto getChunk = [&](uint32_t column, uint32_t row) -> CollisionState::ChunkBody & {
        return collision.chunks[static_cast<size_t>(row) * columns + column];
    };
    if (collision.range != active) {
        const auto previous = collision.range;
        for (uint32_t row = previous.firstRow; row < previous.endRow; ++row) {
            for (uint32_t column = previous.firstColumn; column < previous.endColumn; ++column) {
                if (active.contains(column, row))
                    continue;
                auto &chunk = getChunk(column, row);
                if (chunk.body)
                    chunk.body->destroy(world);
                chunk = {};
            }
        }
        collision.range = active;
    }
    const bool transformChanged = collision.transform != model;
    const bool scaleChanged = collision.scale != scaleVector;
    const glm::mat3 basis(glm::vec3(model[0]) / scaleVector.x,
                          glm::vec3(model[1]) / scaleVector.y,
                          glm::vec3(model[2]) / scaleVector.z);
    const auto orientation = glm::normalize(glm::quat_cast(basis));
    const JPH::Quat bodyRotation(orientation.x, orientation.y, orientation.z,
                                 orientation.w);
    auto &physics = world->physicsSystem;
    auto &bodies = physics.GetBodyInterface();
    constexpr auto staticLayer = bezel::jolt::layers::NON_MOVING;
    const auto wake = [&](JPH::AABox bounds) {
        bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
        bodies.ActivateBodiesInAABox(bounds,
            physics.GetDefaultBroadPhaseLayerFilter(staticLayer),
            physics.GetDefaultLayerFilter(staticLayer));
    };
    struct CollisionUpdate {
        CollisionState::ChunkBody *chunk;
        TerrainChunkRegion region;
        glm::vec3 origin;
        uint64_t revision;
        bool exists;
        bool rebuild;
        JPH::RefConst<JPH::Shape> shape;
    };
    std::vector<CollisionUpdate> updates;
    for (uint32_t row = active.firstRow; row < active.endRow; ++row) {
        for (uint32_t column = active.firstColumn; column < active.endColumn; ++column) {
            auto &chunk = getChunk(column, row);
            const auto heightRevision = data->getHeightRevision(column, row);
            const bool exists = chunk.body &&
                                chunk.body->id.joltId != bezel::INVALID_JOLT_ID;
            const bool rebuild = !exists || scaleChanged || chunk.revision != heightRevision;
            if (!rebuild && !transformChanged)
                continue;

            const auto region = data->getChunkRegion(column, row);
            auto origin = data->getSamplePosition(region.x, region.z).toGlm();
            origin.y = 0.0f;
            updates.push_back({&chunk, region, origin, heightRevision, exists, rebuild, {}});
        }
    }

    aurora::TerrainWorkers::get().forRanges(updates.size(), 2, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            auto &update = updates[i];
            if (update.rebuild)
                update.shape = cookTerrainChunk(*data, update.region, update.origin, scaleVector);
        }
    });

    bool complete = true;
    JPH::BodyIDVector newBodies;
    JPH::AABox newBounds;
    for (const auto &update : updates) {
        auto &chunk = *update.chunk;
        const auto position = glm::vec3(model * glm::vec4(update.origin, 1.0f));
        const JPH::RVec3 translation(position.x, position.y, position.z);

        if (update.rebuild && update.shape.GetPtr() == nullptr) {
            complete = false;
            continue;
        }

        if (update.exists) {
            const JPH::BodyID bodyId(chunk.body->id.joltId);
            auto affectedBounds = bodies.GetTransformedShape(bodyId).GetWorldSpaceBounds();
            if (update.rebuild)
                bodies.SetShape(bodyId, update.shape.GetPtr(), false, JPH::EActivation::DontActivate);
            if (transformChanged)
                bodies.SetPositionAndRotationWhenChanged(
                    bodyId, translation, bodyRotation, JPH::EActivation::DontActivate);
            affectedBounds.Encapsulate(bodies.GetTransformedShape(bodyId).GetWorldSpaceBounds());
            wake(affectedBounds);
        } else {
            auto body = std::make_shared<bezel::Rigidbody>();
            const JPH::BodyCreationSettings settings(update.shape.GetPtr(), translation,
                bodyRotation, JPH::EMotionType::Static, staticLayer);
            auto *nativeBody = bodies.CreateBody(settings);
            if (!nativeBody) {
                complete = false;
                continue;
            }
            const auto bodyId = nativeBody->GetID();
            body->id = {.joltId = bodyId.GetIndexAndSequenceNumber(),
                        .atlasId = static_cast<unsigned int>(id)};
            body->motionType = bezel::MotionType::Static;
            bezel_jolt::bodyIdToRigidbodyMap[bodyId] = body.get();
            newBodies.push_back(bodyId);
            newBounds.Encapsulate(nativeBody->GetWorldSpaceBounds());
            chunk.body = std::move(body);
        }

        chunk.body->position = {position.x, position.y, position.z};
        chunk.body->rotationQuat = orientation;
        chunk.revision = update.revision;
    }
    if (!newBodies.empty()) {
        const auto count = static_cast<int>(newBodies.size());
        const auto batch = bodies.AddBodiesPrepare(newBodies.data(), count);
        bodies.AddBodiesFinalize(newBodies.data(), count, batch, JPH::EActivation::DontActivate);
        wake(newBounds);
    }
    if (complete) {
        collision.scale = scaleVector;
        collision.transform = model;
        collision.revision = revision;
    }
    collision.complete = complete;
#endif
}


bool Terrain::hasNearbyMovingBodies(glm::vec3 center, glm::vec3 extent) const {
#ifndef BEZEL_NATIVE
    if (!collisionEnabled)
        return false;
    auto world = collision.world.lock();
    if (!world)
        return false;

    const auto minimum = center - extent - glm::vec3(3.0f);
    const auto maximum = center + extent + glm::vec3(3.0f);
    const JPH::AABox bounds(JPH::Vec3(minimum.x, minimum.y, minimum.z),
                            JPH::Vec3(maximum.x, maximum.y, maximum.z));
    JPH::AnyHitCollisionCollector<JPH::CollideShapeBodyCollector> collector;
    world->physicsSystem.GetBroadPhaseQuery().CollideAABox(
        bounds, collector,
        JPH::SpecifiedBroadPhaseLayerFilter(bezel::jolt::broad_phase_layers::MOVING),
        JPH::SpecifiedObjectLayerFilter(bezel::jolt::layers::MOVING));
    return collector.HadHit();
#else
    (void)center;
    (void)extent;
    return false;
#endif
}
