#include "aurora/terrain.h"

#include "atlas/window.h"
#include "bezel/bezel.h"
#include <algorithm>
#include <cmath>

#ifndef BEZEL_NATIVE
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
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
    complete = false;
}

void Terrain::onRemovedFromWorld() { collision.clear(); }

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

    const auto revision = data->getRevision();
    if (collision.complete && collision.transform == model &&
        collision.revision == revision)
        return;

    const auto columns = data->getChunkColumns();
    const auto rows = data->getChunkRows();
    collision.chunks.resize(static_cast<size_t>(columns) * rows);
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
    bool complete = true;
    for (uint32_t row = 0; row < rows; ++row) {
        for (uint32_t column = 0; column < columns; ++column) {
            auto &chunk = collision.chunks[static_cast<size_t>(row) * columns + column];
            const auto heightRevision = data->getHeightRevision(column, row);
            const bool exists = chunk.body &&
                                chunk.body->id.joltId != bezel::INVALID_JOLT_ID;
            const bool rebuild = !exists || scaleChanged || chunk.revision != heightRevision;
            if (!rebuild && !transformChanged)
                continue;

            const auto region = data->getChunkRegion(column, row);
            auto origin = data->getSamplePosition(region.x, region.z).toGlm();
            origin.y = 0.0f;
            const auto position = glm::vec3(model * glm::vec4(origin, 1.0f));
            const JPH::RVec3 translation(position.x, position.y, position.z);

            JPH::RefConst<JPH::Shape> shape;
            if (rebuild) {
                auto mesh = data->generateChunkMesh(region, 0);
                std::vector<Position3d> vertices;
                vertices.reserve(mesh.vertices.size());
                for (const auto &vertex : mesh.vertices) {
                    const auto scaled = (vertex.position.toGlm() - origin) * scaleVector;
                    vertices.emplace_back(scaled.x, scaled.y, scaled.z);
                }
                if (scaleVector.x * scaleVector.y * scaleVector.z < 0.0f) {
                    for (size_t i = 0; i < mesh.indices.size(); i += 3)
                        std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
                }
                shape = bezel::MeshCollider(vertices, mesh.indices).getJoltShape();
                if (shape.GetPtr() == nullptr) {
                    complete = false;
                    continue;
                }
            }

            if (exists) {
                const JPH::BodyID bodyId(chunk.body->id.joltId);
                wake(bodies.GetTransformedShape(bodyId).GetWorldSpaceBounds());
                if (rebuild)
                    bodies.SetShape(bodyId, shape.GetPtr(), false, JPH::EActivation::DontActivate);
                if (transformChanged)
                    bodies.SetPositionAndRotationWhenChanged(
                        bodyId, translation, bodyRotation, JPH::EActivation::DontActivate);
            } else {
                auto body = std::make_shared<bezel::Rigidbody>();
                const JPH::BodyCreationSettings settings(
                    shape.GetPtr(), translation, bodyRotation, JPH::EMotionType::Static, staticLayer);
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
                bodies.AddBody(bodyId, JPH::EActivation::DontActivate);
                chunk.body = std::move(body);
            }

            chunk.body->position = {position.x, position.y, position.z};
            chunk.body->rotationQuat = orientation;
            chunk.revision = heightRevision;
            wake(bodies.GetTransformedShape(JPH::BodyID(chunk.body->id.joltId))
                     .GetWorldSpaceBounds());
        }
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
