/*
 window.cpp
 As part of the Atlas project
 Created by Max Van den Eynde in 2025
 --------------------------------------------------
 Description: Window implementation
 Copyright (c) 2025 maxvdec
*/

#include "atlas/core/shader.h"
#include "atlas/input.h"
#include "atlas/light.h"
#include "atlas/network/pipe.h"
#include "atlas/object.h"
#include "atlas/physics.h"
#include "atlas/scene.h"
#include "atlas/texture.h"
#include "atlas/effect.h"
#include "atlas/tracer/data.h"
#include "atlas/tracer/log.h"
#include "atlas/units.h"
#include "hydra/fluid.h"
#include "bezel/bezel.h"
#include "photon/illuminate.h"
#ifndef BEZEL_NATIVE
#include "bezel/jolt/world.h"
#endif
#include "finewave/audio.h"
#include "graphite/text.h"
#include <atlas/window.h>
#include "aurora/terrain.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_set>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "atlas/core/native_window.h"
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif
#include <utility>
#include <vector>
#if defined(METAL) && defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/string_cast.hpp>
#include <tuple>

#define EDITOR_ZOOM_SENSITIVITY 0.07f
#include <opal/opal.h>

Window *Window::mainWindow = nullptr;

namespace {
struct ProcessUsage {
    double cpuSeconds = 0.0;
    float peakMemoryMb = 0.0f;
};

ProcessUsage queryProcessUsage() {
#ifdef _WIN32
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    PROCESS_MEMORY_COUNTERS memory{};
    ProcessUsage result;
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel,
                        &user)) {
        ULARGE_INTEGER kernelValue{};
        ULARGE_INTEGER userValue{};
        kernelValue.LowPart = kernel.dwLowDateTime;
        kernelValue.HighPart = kernel.dwHighDateTime;
        userValue.LowPart = user.dwLowDateTime;
        userValue.HighPart = user.dwHighDateTime;
        result.cpuSeconds =
            static_cast<double>(kernelValue.QuadPart + userValue.QuadPart) /
            10000000.0;
    }
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        result.peakMemoryMb =
            static_cast<float>(memory.PeakWorkingSetSize) / (1024.0f * 1024.0f);
    }
    return result;
#else
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    ProcessUsage result;
    result.cpuSeconds = usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1e6 +
                        usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1e6;
#ifdef __APPLE__
    result.peakMemoryMb =
        static_cast<float>(usage.ru_maxrss) / (1024.0f * 1024.0f);
#else
    result.peakMemoryMb = static_cast<float>(usage.ru_maxrss) / 1024.0f;
#endif
    return result;
#endif
}

DebugResourceType atlasResourceType(opal::ResourceType type) {
    switch (type) {
    case opal::ResourceType::Texture:
        return DebugResourceType::Texture;
    case opal::ResourceType::Buffer:
        return DebugResourceType::Buffer;
    case opal::ResourceType::Shader:
        return DebugResourceType::Shader;
    case opal::ResourceType::Mesh:
        return DebugResourceType::Mesh;
    }
    return DebugResourceType::Mesh;
}

DebugResourceOperation
atlasResourceOperation(opal::ResourceOperation operation) {
    switch (operation) {
    case opal::ResourceOperation::Created:
        return DebugResourceOperation::Created;
    case opal::ResourceOperation::Loaded:
        return DebugResourceOperation::Loaded;
    case opal::ResourceOperation::Unloaded:
        return DebugResourceOperation::Unloaded;
    }
    return DebugResourceOperation::Loaded;
}

DrawCallType atlasDrawType(opal::DrawType type) {
    switch (type) {
    case opal::DrawType::Draw:
        return DrawCallType::Draw;
    case opal::DrawType::Indexed:
        return DrawCallType::Indexed;
    case opal::DrawType::Patch:
        return DrawCallType::Patch;
    }
    return DrawCallType::Draw;
}

void receiveOpalLog(opal::LogLevel level, const char *message) {
    const std::string value = message != nullptr ? message : "";
    switch (level) {
    case opal::LogLevel::Info:
        Logger::getInstance().log(value, __FILE__, __LINE__);
        break;
    case opal::LogLevel::Warning:
        Logger::getInstance().warning(value, __FILE__, __LINE__);
        break;
    case opal::LogLevel::Error:
        Logger::getInstance().error(value, __FILE__, __LINE__);
        break;
    }
}

void receiveOpalResource(const opal::ResourceEvent &event) {
    if (!TracerServices::getInstance().isOk()) {
        return;
    }
    ResourceEventInfo info;
    info.callerObject = event.callerObject;
    info.resourceType = atlasResourceType(event.type);
    info.operation = atlasResourceOperation(event.operation);
    info.frameNumber = event.frameNumber;
    info.sizeMb = event.sizeMb;
    info.send();
}

void receiveOpalDraw(const opal::DrawEvent &event) {
    if (!TracerServices::getInstance().isOk()) {
        return;
    }
    DrawCallInfo info;
    info.callerObject = event.callerObject;
    info.type = atlasDrawType(event.type);
    info.frameNumber = event.frameNumber;
    info.send();
}

void installOpalDiagnostics() {
    static const bool installed = [] {
        opal::setLogCallback(receiveOpalLog);
        opal::setResourceCallback(receiveOpalResource);
        opal::setDrawCallback(receiveOpalDraw);
        return true;
    }();
    (void)installed;
}

enum EditorCameraKey {
    EditorCameraKeyForward = 0,
    EditorCameraKeyBackward = 1,
    EditorCameraKeyLeft = 2,
    EditorCameraKeyRight = 3,
    EditorCameraKeyUp = 4,
    EditorCameraKeyDown = 5,
};

template <typename T> void hashCombine(std::size_t &seed, const T &value) {
    seed ^= std::hash<T>{}(value) + 0x9e3779b97f4a7c15ULL + (seed << 6) +
            (seed >> 2);
}

CoreVertex editorVertex(const glm::vec3 &position, const Color &color) {
    return CoreVertex(Position3d::fromGlm(position), color);
}

glm::mat4 objectTransform(GameObject *object) {
    if (object == nullptr) {
        return glm::mat4(1.0f);
    }
    glm::mat4 transform =
        glm::translate(glm::mat4(1.0f), object->getPosition().toGlm());
    transform *= glm::mat4_cast(object->getRotation().toGlmQuat());
    transform = glm::scale(transform, object->getScale().toGlm());
    return transform;
}

bool objectBounds(GameObject *object, glm::vec3 &boundsMin,
                  glm::vec3 &boundsMax) {
    if (object == nullptr) {
        return false;
    }

    if (auto *terrain = dynamic_cast<Terrain *>(object))
        return terrain->getWorldBounds(boundsMin, boundsMax);

    if (auto *compound = dynamic_cast<CompoundObject *>(object);
        compound != nullptr && !compound->objects.empty()) {
        bool any = false;
        boundsMin = glm::vec3(std::numeric_limits<float>::max());
        boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
        for (GameObject *child : compound->objects) {
            glm::vec3 childMin;
            glm::vec3 childMax;
            if (!objectBounds(child, childMin, childMax)) {
                continue;
            }
            boundsMin = any ? glm::min(boundsMin, childMin) : childMin;
            boundsMax = any ? glm::max(boundsMax, childMax) : childMax;
            any = true;
        }
        return any;
    }

    std::vector<CoreVertex> vertices = object->getVertices();
    if (vertices.empty()) {
        glm::vec3 center = object->getPosition().toGlm();
        glm::vec3 radius =
            glm::max(object->getScale().toGlm() * 0.25f, glm::vec3(0.25f));
        boundsMin = center - radius;
        boundsMax = center + radius;
        return true;
    }

    glm::mat4 transform = objectTransform(object);
    boundsMin = glm::vec3(std::numeric_limits<float>::max());
    boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const auto &vertex : vertices) {
        glm::vec3 p =
            glm::vec3(transform * glm::vec4(vertex.position.toGlm(), 1.0f));
        boundsMin = glm::min(boundsMin, p);
        boundsMax = glm::max(boundsMax, p);
    }
    return true;
}

bool objectLocalBounds(GameObject *object, glm::vec3 &boundsMin,
                       glm::vec3 &boundsMax) {
    if (object == nullptr) {
        return false;
    }

    std::vector<CoreVertex> vertices = object->getVertices();
    if (vertices.empty()) {
        return false;
    }

    boundsMin = glm::vec3(std::numeric_limits<float>::max());
    boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const auto &vertex : vertices) {
        glm::vec3 p = vertex.position.toGlm();
        boundsMin = glm::min(boundsMin, p);
        boundsMax = glm::max(boundsMax, p);
    }
    return true;
}

std::array<glm::vec3, 8> boundsCorners(const glm::vec3 &boundsMin,
                                       const glm::vec3 &boundsMax) {
    return {
        glm::vec3(boundsMin.x, boundsMin.y, boundsMin.z),
        glm::vec3(boundsMin.x, boundsMin.y, boundsMax.z),
        glm::vec3(boundsMin.x, boundsMax.y, boundsMin.z),
        glm::vec3(boundsMin.x, boundsMax.y, boundsMax.z),
        glm::vec3(boundsMax.x, boundsMin.y, boundsMin.z),
        glm::vec3(boundsMax.x, boundsMin.y, boundsMax.z),
        glm::vec3(boundsMax.x, boundsMax.y, boundsMin.z),
        glm::vec3(boundsMax.x, boundsMax.y, boundsMax.z),
    };
}

std::array<glm::vec3, 8>
transformBoundsCorners(const std::array<glm::vec3, 8> &corners,
                       const glm::mat4 &transform) {
    std::array<glm::vec3, 8> transformed{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        transformed[i] = glm::vec3(transform * glm::vec4(corners[i], 1.0f));
    }
    return transformed;
}

void boundsFromCorners(const std::array<glm::vec3, 8> &corners,
                       glm::vec3 &boundsMin, glm::vec3 &boundsMax) {
    boundsMin = glm::vec3(std::numeric_limits<float>::max());
    boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const auto &corner : corners) {
        boundsMin = glm::min(boundsMin, corner);
        boundsMax = glm::max(boundsMax, corner);
    }
}

bool projectBoundsToScreen(const glm::vec3 &boundsMin,
                           const glm::vec3 &boundsMax,
                           const glm::mat4 &viewProjection, float viewWidth,
                           float viewHeight, glm::vec2 &screenMin,
                           glm::vec2 &screenMax, float &depth) {
    glm::vec3 corners[] = {
        {boundsMin.x, boundsMin.y, boundsMin.z},
        {boundsMax.x, boundsMin.y, boundsMin.z},
        {boundsMin.x, boundsMax.y, boundsMin.z},
        {boundsMax.x, boundsMax.y, boundsMin.z},
        {boundsMin.x, boundsMin.y, boundsMax.z},
        {boundsMax.x, boundsMin.y, boundsMax.z},
        {boundsMin.x, boundsMax.y, boundsMax.z},
        {boundsMax.x, boundsMax.y, boundsMax.z},
    };

    screenMin = glm::vec2(std::numeric_limits<float>::max());
    screenMax = glm::vec2(std::numeric_limits<float>::lowest());
    depth = std::numeric_limits<float>::max();
    bool any = false;

    for (const auto &corner : corners) {
        glm::vec4 clip = viewProjection * glm::vec4(corner, 1.0f);
        if (std::abs(clip.w) < 0.000001f || clip.w < 0.0f) {
            continue;
        }
        glm::vec3 ndc = glm::vec3(clip) / clip.w;
        glm::vec2 screen((ndc.x * 0.5f + 0.5f) * viewWidth,
                         (ndc.y * 0.5f + 0.5f) * viewHeight);
        screenMin = glm::min(screenMin, screen);
        screenMax = glm::max(screenMax, screen);
        depth = std::min(depth, ndc.z);
        any = true;
    }

    return any;
}

bool projectPointToScreen(const glm::vec3 &point,
                          const glm::mat4 &viewProjection, float viewWidth,
                          float viewHeight, glm::vec2 &screen, float &depth) {
    glm::vec4 clip = viewProjection * glm::vec4(point, 1.0f);
    if (std::abs(clip.w) < 0.000001f || clip.w < 0.0f) {
        return false;
    }
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    screen = glm::vec2((ndc.x * 0.5f + 0.5f) * viewWidth,
                       (ndc.y * 0.5f + 0.5f) * viewHeight);
    depth = ndc.z;
    return true;
}

float worldUnitsPerScreenPixel(Camera *camera, const glm::vec3 &point,
                               float viewHeight) {
    if (camera == nullptr) {
        return 0.001f;
    }

    float safeViewHeight = std::max(1.0f, viewHeight);
    if (camera->useOrthographic) {
        return std::max(0.000001f,
                        (camera->orthographicSize * 2.0f) / safeViewHeight);
    }

    glm::vec3 cameraPosition = camera->position.toGlm();
    glm::vec3 cameraDirection = camera->target.toGlm() - cameraPosition;
    float distance = glm::length(point - cameraPosition);
    if (glm::length(cameraDirection) > 0.000001f) {
        glm::vec3 forward = glm::normalize(cameraDirection);
        distance = std::abs(glm::dot(point - cameraPosition, forward));
    }
    distance = std::max(distance, camera->nearClip);
    float visibleHeight =
        2.0f * std::tan(glm::radians(camera->fov) * 0.5f) * distance;
    return std::max(0.000001f, visibleHeight / safeViewHeight);
}

float distanceToScreenSegment(const glm::vec2 &point, const glm::vec2 &from,
                              const glm::vec2 &to) {
    glm::vec2 segment = to - from;
    float lengthSquared = glm::dot(segment, segment);
    if (lengthSquared < 0.000001f) {
        return glm::length(point - from);
    }
    float t =
        glm::clamp(glm::dot(point - from, segment) / lengthSquared, 0.0f, 1.0f);
    return glm::length(point - (from + segment * t));
}

float distanceToScreenPoint(const glm::vec2 &point, const glm::vec2 &target) {
    return glm::length(point - target);
}

glm::vec3 editorAxisVector(int axis) {
    if (axis == 1) {
        return glm::vec3(1.0f, 0.0f, 0.0f);
    }
    if (axis == 2) {
        return glm::vec3(0.0f, 1.0f, 0.0f);
    }
    if (axis == 3) {
        return glm::vec3(0.0f, 0.0f, 1.0f);
    }
    return glm::vec3(0.0f);
}

glm::vec3 editorScaleAxisVector(GameObject *object, int axis) {
    const glm::vec3 localAxis = editorAxisVector(axis);
    if (object == nullptr || glm::length(localAxis) < 0.000001f)
        return localAxis;
    return glm::normalize(object->getRotation().toGlmQuat() * localAxis);
}

int editorScaleComponent(GameObject *object, int axis, bool localSpace) {
    if (object == nullptr || localSpace)
        return axis;
    const glm::vec3 worldAxis = editorAxisVector(axis);
    int component = axis;
    float bestAlignment = -1.0f;
    for (int localAxis = 1; localAxis <= 3; ++localAxis) {
        const float alignment = std::abs(
            glm::dot(editorScaleAxisVector(object, localAxis), worldAxis));
        if (alignment > bestAlignment) {
            bestAlignment = alignment;
            component = localAxis;
        }
    }
    return component;
}

float clampedEditorScale(float value) {
    if (!std::isfinite(value))
        return 1.0f;
    if (std::abs(value) >= 0.001f)
        return value;
    return std::signbit(value) ? -0.001f : 0.001f;
}

void ensureEditorLineObject(std::unique_ptr<CoreObject> &object,
                            bool &initialized,
                            const std::vector<CoreVertex> &vertices) {
    if (!object || object->vertices.size() != vertices.size()) {
        object = std::make_unique<CoreObject>();
        object->attachVertices(vertices);
        object->attachProgram(ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Color, AtlasFragmentShader::Color));
        object->renderOnlyColor();
        object->useDeferredRendering = false;
        object->castsShadows = false;
        object->renderLateForward = true;
        object->initialize();
        initialized = true;
        return;
    }

    object->vertices = vertices;
    if (initialized) {
        object->updateVertices();
    } else {
        object->initialize();
        initialized = true;
    }
}

void renderEditorLineObject(
    CoreObject *object, const glm::mat4 &view, const glm::mat4 &projection,
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    if (object == nullptr) {
        return;
    }
    object->setViewMatrix(view);
    object->setProjectionMatrix(projection);
    object->render(0.0f, commandBuffer, true);
}

void appendEditorLine(std::vector<CoreVertex> &vertices, const glm::vec3 &from,
                      const glm::vec3 &to, const Color &color) {
    vertices.push_back(editorVertex(from, color));
    vertices.push_back(editorVertex(to, color));
}

std::vector<CoreVertex> editorColliderLines(const bezel::Collider &collider) {
    std::vector<CoreVertex> vertices;
    const Color green{0.15f, 1.0f, 0.28f, 1.0f};
    const glm::vec3 x{1.0f, 0.0f, 0.0f};
    const glm::vec3 y{0.0f, 1.0f, 0.0f};
    const glm::vec3 z{0.0f, 0.0f, 1.0f};
    const auto line = [&](const glm::vec3 &a, const glm::vec3 &b) {
        appendEditorLine(vertices, a, b, green);
    };
    const auto arc = [&](const glm::vec3 &center, const glm::vec3 &u,
                         const glm::vec3 &v, float radius, float angle) {
        constexpr int segments = 32;
        glm::vec3 previous = center + radius * u;
        for (int i = 1; i <= segments; ++i) {
            const float t = angle * static_cast<float>(i) / segments;
            const glm::vec3 next =
                center + radius * (std::cos(t) * u + std::sin(t) * v);
            line(previous, next);
            previous = next;
        }
    };

    if (const auto *box = dynamic_cast<const bezel::BoxCollider *>(&collider)) {
        const glm::vec3 half = box->halfExtents.toGlm();
        std::array<glm::vec3, 8> corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            corners[i] = half * glm::vec3(i & 1 ? 1.0f : -1.0f,
                                         i & 2 ? 1.0f : -1.0f,
                                         i & 4 ? 1.0f : -1.0f);
        }
        for (std::size_t i = 0; i < corners.size(); ++i) {
            for (std::size_t axis : {1u, 2u, 4u}) {
                if ((i & axis) == 0)
                    line(corners[i], corners[i | axis]);
            }
        }
    } else if (const auto *sphere =
                   dynamic_cast<const bezel::SphereCollider *>(&collider)) {
        const glm::vec3 center{0.0f};
        arc(center, x, y, sphere->radius, glm::two_pi<float>());
        arc(center, x, z, sphere->radius, glm::two_pi<float>());
        arc(center, y, z, sphere->radius, glm::two_pi<float>());
    } else if (const auto *capsule =
                   dynamic_cast<const bezel::CapsuleCollider *>(&collider)) {
        const glm::vec3 top = y * (0.5f * capsule->height);
        const glm::vec3 bottom = -top;
        const float radius = capsule->radius;
        arc(top, x, z, radius, glm::two_pi<float>());
        arc(bottom, x, z, radius, glm::two_pi<float>());
        for (const glm::vec3 &axis : {x, z}) {
            arc(top, axis, y, radius, glm::pi<float>());
            arc(bottom, axis, -y, radius, glm::pi<float>());
            line(top + radius * axis, bottom + radius * axis);
            line(top - radius * axis, bottom - radius * axis);
        }
    } else if (const auto *mesh =
                   dynamic_cast<const bezel::MeshCollider *>(&collider)) {
        for (std::size_t i = 0; i + 2 < mesh->indices.size(); i += 3) {
            const auto a = mesh->indices[i];
            const auto b = mesh->indices[i + 1];
            const auto c = mesh->indices[i + 2];
            if (a >= mesh->vertices.size() || b >= mesh->vertices.size() ||
                c >= mesh->vertices.size())
                continue;
            const glm::vec3 p = mesh->vertices[a].toGlm();
            const glm::vec3 q = mesh->vertices[b].toGlm();
            const glm::vec3 r = mesh->vertices[c].toGlm();
            line(p, q);
            line(q, r);
            line(r, p);
        }
    }
    return vertices;
}

void linePlaneBasis(const glm::vec3 &axis, glm::vec3 &u, glm::vec3 &v) {
    glm::vec3 direction = axis;
    if (glm::length(direction) < 0.000001f) {
        direction = glm::vec3(0.0f, 1.0f, 0.0f);
    }
    direction = glm::normalize(direction);
    glm::vec3 seed = std::abs(direction.y) < 0.92f
                         ? glm::vec3(0.0f, 1.0f, 0.0f)
                         : glm::vec3(1.0f, 0.0f, 0.0f);
    u = glm::normalize(glm::cross(direction, seed));
    v = glm::normalize(glm::cross(direction, u));
}

void appendEditorTriangle(std::vector<CoreVertex> &vertices, const glm::vec3 &a,
                          const glm::vec3 &b, const glm::vec3 &c,
                          const Color &color) {
    vertices.push_back(editorVertex(a, color));
    vertices.push_back(editorVertex(b, color));
    vertices.push_back(editorVertex(c, color));
}

void appendEditorQuad(std::vector<CoreVertex> &vertices, const glm::vec3 &a,
                      const glm::vec3 &b, const glm::vec3 &c,
                      const glm::vec3 &d, const Color &color) {
    appendEditorTriangle(vertices, a, b, c, color);
    appendEditorTriangle(vertices, a, c, d, color);
}

void appendSolidCube(std::vector<CoreVertex> &vertices, const glm::vec3 &center,
                     float halfSize, const Color &color) {
    glm::vec3 p000 = center + glm::vec3(-halfSize, -halfSize, -halfSize);
    glm::vec3 p001 = center + glm::vec3(-halfSize, -halfSize, halfSize);
    glm::vec3 p010 = center + glm::vec3(-halfSize, halfSize, -halfSize);
    glm::vec3 p011 = center + glm::vec3(-halfSize, halfSize, halfSize);
    glm::vec3 p100 = center + glm::vec3(halfSize, -halfSize, -halfSize);
    glm::vec3 p101 = center + glm::vec3(halfSize, -halfSize, halfSize);
    glm::vec3 p110 = center + glm::vec3(halfSize, halfSize, -halfSize);
    glm::vec3 p111 = center + glm::vec3(halfSize, halfSize, halfSize);

    appendEditorQuad(vertices, p000, p100, p110, p010, color);
    appendEditorQuad(vertices, p001, p011, p111, p101, color);
    appendEditorQuad(vertices, p000, p001, p101, p100, color);
    appendEditorQuad(vertices, p010, p110, p111, p011, color);
    appendEditorQuad(vertices, p000, p010, p011, p001, color);
    appendEditorQuad(vertices, p100, p101, p111, p110, color);
}

void appendRibbonLine(std::vector<CoreVertex> &vertices, const glm::vec3 &from,
                      const glm::vec3 &to, float halfWidth,
                      const glm::vec3 &cameraPosition, const Color &color) {
    glm::vec3 axis = to - from;
    if (glm::length(axis) < 0.000001f) {
        return;
    }

    glm::vec3 viewDirection = cameraPosition - ((from + to) * 0.5f);
    if (glm::length(viewDirection) < 0.000001f) {
        viewDirection = glm::vec3(0.0f, 0.0f, 1.0f);
    }

    glm::vec3 side =
        glm::cross(glm::normalize(axis), glm::normalize(viewDirection));
    if (glm::length(side) < 0.000001f) {
        glm::vec3 u;
        glm::vec3 v;
        linePlaneBasis(axis, u, v);
        side = u;
    }

    side = glm::normalize(side) * halfWidth;
    appendEditorQuad(vertices, from - side, to - side, to + side, from + side,
                     color);
}

void axisPlaneBasis(const glm::vec3 &axis, glm::vec3 &u, glm::vec3 &v) {
    if (std::abs(axis.x) > 0.5f) {
        u = glm::vec3(0.0f, 1.0f, 0.0f);
        v = glm::vec3(0.0f, 0.0f, 1.0f);
    } else if (std::abs(axis.y) > 0.5f) {
        u = glm::vec3(1.0f, 0.0f, 0.0f);
        v = glm::vec3(0.0f, 0.0f, 1.0f);
    } else {
        u = glm::vec3(1.0f, 0.0f, 0.0f);
        v = glm::vec3(0.0f, 1.0f, 0.0f);
    }
}

void appendSolidCubeCap(std::vector<CoreVertex> &vertices,
                        const glm::vec3 &center, const glm::vec3 &axis,
                        float halfSize, const Color &color) {
    glm::vec3 u;
    glm::vec3 v;
    axisPlaneBasis(axis, u, v);
    glm::vec3 w = glm::normalize(axis);
    if (glm::length(w) < 0.000001f) {
        w = glm::vec3(1.0f, 0.0f, 0.0f);
    }

    glm::vec3 p000 = center + (-u - v - w) * halfSize;
    glm::vec3 p001 = center + (-u - v + w) * halfSize;
    glm::vec3 p010 = center + (-u + v - w) * halfSize;
    glm::vec3 p011 = center + (-u + v + w) * halfSize;
    glm::vec3 p100 = center + (u - v - w) * halfSize;
    glm::vec3 p101 = center + (u - v + w) * halfSize;
    glm::vec3 p110 = center + (u + v - w) * halfSize;
    glm::vec3 p111 = center + (u + v + w) * halfSize;

    appendEditorQuad(vertices, p000, p100, p110, p010, color);
    appendEditorQuad(vertices, p001, p011, p111, p101, color);
    appendEditorQuad(vertices, p000, p001, p101, p100, color);
    appendEditorQuad(vertices, p010, p110, p111, p011, color);
    appendEditorQuad(vertices, p000, p010, p011, p001, color);
    appendEditorQuad(vertices, p100, p101, p111, p110, color);
}

void appendArrowHead(std::vector<CoreVertex> &vertices, const glm::vec3 &tip,
                     const glm::vec3 &axis, float size, const Color &color) {
    glm::vec3 u;
    glm::vec3 v;
    axisPlaneBasis(axis, u, v);

    glm::vec3 baseCenter = tip - axis * (size * 1.8f);
    glm::vec3 p0 = baseCenter + u * size;
    glm::vec3 p1 = baseCenter - u * size;
    glm::vec3 p2 = baseCenter + v * size;
    glm::vec3 p3 = baseCenter - v * size;

    appendEditorTriangle(vertices, p0, p2, tip, color);
    appendEditorTriangle(vertices, p2, p1, tip, color);
    appendEditorTriangle(vertices, p1, p3, tip, color);
    appendEditorTriangle(vertices, p3, p0, tip, color);
    appendEditorQuad(vertices, p0, p3, p1, p2, color);
}

#if defined(METAL) && defined(__APPLE__)
using CocoaObj = void *;

inline CocoaObj sendObjCId(CocoaObj object, const char *selector) {
    return reinterpret_cast<CocoaObj (*)(CocoaObj, SEL)>(objc_msgSend)(
        object, sel_registerName(selector));
}

inline double sendObjCDouble(CocoaObj object, const char *selector) {
    return reinterpret_cast<double (*)(CocoaObj, SEL)>(objc_msgSend)(
        object, sel_registerName(selector));
}

struct CocoaPoint {
    double x;
    double y;
};

struct CocoaSize {
    double width;
    double height;
};

struct CocoaRect {
    CocoaPoint origin;
    CocoaSize size;
};

inline CocoaRect sendObjCRect(CocoaObj object, const char *selector) {
    return reinterpret_cast<CocoaRect (*)(CocoaObj, SEL)>(objc_msgSend)(
        object, sel_registerName(selector));
}
#endif

std::unordered_map<SDL_JoystickID, SDL_Gamepad *> &openGamepads() {
    static std::unordered_map<SDL_JoystickID, SDL_Gamepad *> handles;
    return handles;
}

std::unordered_map<SDL_JoystickID, SDL_Joystick *> &openJoysticks() {
    static std::unordered_map<SDL_JoystickID, SDL_Joystick *> handles;
    return handles;
}

std::vector<SDL_JoystickID> getConnectedJoystickIds() {
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    std::vector<SDL_JoystickID> result;
    result.reserve(std::max(count, 0));
    if (ids != nullptr) {
        for (int i = 0; i < count; ++i) {
            result.push_back(ids[i]);
        }
        SDL_free(ids);
    }
    return result;
}

void closeGamepadHandle(SDL_JoystickID id) {
    auto &handles = openGamepads();
    auto it = handles.find(id);
    if (it == handles.end()) {
        return;
    }
    SDL_CloseGamepad(it->second);
    handles.erase(it);
}

void closeJoystickHandle(SDL_JoystickID id) {
    auto &handles = openJoysticks();
    auto it = handles.find(id);
    if (it == handles.end()) {
        return;
    }
    SDL_CloseJoystick(it->second);
    handles.erase(it);
}

void closeAllInputDeviceHandles() {
    auto gamepadIds = std::vector<SDL_JoystickID>{};
    for (const auto &[id, _] : openGamepads()) {
        gamepadIds.push_back(id);
    }
    for (SDL_JoystickID id : gamepadIds) {
        closeGamepadHandle(id);
    }

    auto joystickIds = std::vector<SDL_JoystickID>{};
    for (const auto &[id, _] : openJoysticks()) {
        joystickIds.push_back(id);
    }
    for (SDL_JoystickID id : joystickIds) {
        closeJoystickHandle(id);
    }
}

SDL_Gamepad *getOpenGamepad(SDL_JoystickID id) {
    auto &handles = openGamepads();
    if (auto it = handles.find(id); it != handles.end()) {
        return it->second;
    }
    if (!SDL_IsGamepad(id)) {
        return nullptr;
    }
    SDL_Gamepad *gamepad = SDL_OpenGamepad(id);
    if (gamepad != nullptr) {
        handles[id] = gamepad;
    }
    return gamepad;
}

SDL_Joystick *getOpenJoystick(SDL_JoystickID id) {
    auto &handles = openJoysticks();
    if (auto it = handles.find(id); it != handles.end()) {
        return it->second;
    }
    if (SDL_IsGamepad(id)) {
        SDL_Gamepad *gamepad = getOpenGamepad(id);
        if (gamepad != nullptr) {
            return SDL_GetGamepadJoystick(gamepad);
        }
    }
    SDL_Joystick *joystick = SDL_OpenJoystick(id);
    if (joystick != nullptr) {
        handles[id] = joystick;
    }
    return joystick;
}

SDL_GamepadButton toSDLGamepadButton(int buttonIndex) {
    switch (buttonIndex) {
    case static_cast<int>(ControllerButton::A):
        return SDL_GAMEPAD_BUTTON_SOUTH;
    case static_cast<int>(ControllerButton::B):
        return SDL_GAMEPAD_BUTTON_EAST;
    case static_cast<int>(ControllerButton::X):
        return SDL_GAMEPAD_BUTTON_WEST;
    case static_cast<int>(ControllerButton::Y):
        return SDL_GAMEPAD_BUTTON_NORTH;
    case static_cast<int>(ControllerButton::LeftBumper):
        return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    case static_cast<int>(ControllerButton::RightBumper):
        return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    case static_cast<int>(ControllerButton::Back):
        return SDL_GAMEPAD_BUTTON_BACK;
    case static_cast<int>(ControllerButton::Start):
        return SDL_GAMEPAD_BUTTON_START;
    case static_cast<int>(ControllerButton::Guide):
        return SDL_GAMEPAD_BUTTON_GUIDE;
    case static_cast<int>(ControllerButton::LeftThumb):
        return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    case static_cast<int>(ControllerButton::RightThumb):
        return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    case static_cast<int>(ControllerButton::DPadUp):
        return SDL_GAMEPAD_BUTTON_DPAD_UP;
    case static_cast<int>(ControllerButton::DPadRight):
        return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    case static_cast<int>(ControllerButton::DPadDown):
        return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    case static_cast<int>(ControllerButton::DPadLeft):
        return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    default:
        return SDL_GAMEPAD_BUTTON_INVALID;
    }
}

float normalizeGamepadAxisValue(int axisIndex, Sint16 value) {
    float normalized = atlasNormalizeAxisValue(value);
    if (axisIndex == CONTROLLER_AXIS_LEFT_TRIGGER ||
        axisIndex == CONTROLLER_AXIS_RIGHT_TRIGGER) {
        return std::max(0.0f, normalized);
    }
    return normalized;
}

std::vector<float> getJoystickAxes(SDL_JoystickID joystickID) {
    std::vector<float> axes;
    SDL_Joystick *joystick = getOpenJoystick(joystickID);
    if (joystick == nullptr) {
        return axes;
    }

    const int axisCount = SDL_GetNumJoystickAxes(joystick);
    if (axisCount <= 0) {
        return axes;
    }

    axes.reserve(axisCount);
    for (int i = 0; i < axisCount; ++i) {
        axes.push_back(
            atlasNormalizeAxisValue(SDL_GetJoystickAxis(joystick, i)));
    }
    return axes;
}

float getControllerAxisValueForDevice(int controllerID, int axisIndex) {
    if (SDL_IsGamepad(controllerID)) {
        SDL_Gamepad *gamepad = getOpenGamepad(controllerID);
        const SDL_GamepadAxis axis = atlasToSDLGamepadAxis(axisIndex);
        if (gamepad != nullptr && axis != SDL_GAMEPAD_AXIS_INVALID) {
            return normalizeGamepadAxisValue(axisIndex,
                                             SDL_GetGamepadAxis(gamepad, axis));
        }
    }

    SDL_Joystick *joystick = getOpenJoystick(controllerID);
    if (joystick != nullptr) {
        const int axisCount = SDL_GetNumJoystickAxes(joystick);
        if (axisIndex >= 0 && axisIndex < axisCount) {
            return atlasNormalizeAxisValue(
                SDL_GetJoystickAxis(joystick, axisIndex));
        }
    }
    return 0.0f;
}

std::pair<float, float> getControllerAxisPairValueForDevice(int controllerID,
                                                            int axisIndexX,
                                                            int axisIndexY) {
    auto readStandardPair = [&](int joystickID) {
        return std::pair<float, float>{
            getControllerAxisValueForDevice(joystickID, axisIndexX),
            getControllerAxisValueForDevice(joystickID, axisIndexY)};
    };

    auto readJoystickPair = [&](int joystickID) {
        const std::vector<float> axes = getJoystickAxes(joystickID);
        if (axes.size() < 2) {
            return std::pair<float, float>{0.0f, 0.0f};
        }

        struct AxisPairCandidate {
            int x;
            int y;
            float magnitude;
        };

        std::vector<AxisPairCandidate> candidates;
        int limit = std::min(static_cast<int>(axes.size()), 8);
        for (int start = 0; start + 1 < limit; start += 2) {
            float x = axes.at(start);
            float y = axes.at(start + 1);
            candidates.push_back(
                {start, start + 1, std::sqrt((x * x) + (y * y))});
        }

        if (candidates.empty()) {
            return std::pair<float, float>{0.0f, 0.0f};
        }

        std::sort(
            candidates.begin(), candidates.end(),
            [](const AxisPairCandidate &left, const AxisPairCandidate &right) {
                return left.magnitude > right.magnitude;
            });

        bool hasPreferredPair = axisIndexX >= 0 && axisIndexY >= 0 &&
                                axisIndexX < static_cast<int>(axes.size()) &&
                                axisIndexY < static_cast<int>(axes.size());
        if (hasPreferredPair) {
            float preferredX = axes.at(axisIndexX);
            float preferredY = axes.at(axisIndexY);
            float preferredMagnitude = std::sqrt((preferredX * preferredX) +
                                                 (preferredY * preferredY));
            if (preferredMagnitude > 0.01f) {
                return std::pair<float, float>{preferredX, preferredY};
            }
        }

        int requestedPairIndex = axisIndexX >= 0 ? axisIndexX / 2 : 0;
        if (requestedPairIndex >= 0 &&
            requestedPairIndex < static_cast<int>(candidates.size()) &&
            candidates[requestedPairIndex].magnitude > 0.01f) {
            const auto &candidate = candidates[requestedPairIndex];
            return std::pair<float, float>{axes.at(candidate.x),
                                           axes.at(candidate.y)};
        }

        if (requestedPairIndex == 0 && candidates.front().magnitude > 0.01f) {
            const auto &candidate = candidates.front();
            return std::pair<float, float>{axes.at(candidate.x),
                                           axes.at(candidate.y)};
        }

        return std::pair<float, float>{0.0f, 0.0f};
    };

    auto readPair = [&](int joystickID) {
        if (!SDL_IsGamepad(joystickID)) {
            return readJoystickPair(joystickID);
        }
        return readStandardPair(joystickID);
    };

    if (controllerID != CONTROLLER_UNDEFINED) {
        return readPair(controllerID);
    }

    std::pair<float, float> selected{0.0f, 0.0f};
    float bestMagnitude = -1.0f;
    for (SDL_JoystickID joystickID : getConnectedJoystickIds()) {
        auto pair = readPair(joystickID);
        float magnitude =
            std::sqrt(pair.first * pair.first + pair.second * pair.second);
        if (magnitude > bestMagnitude) {
            selected = pair;
            bestMagnitude = magnitude;
        }
    }

    return selected;
}

void registerGamepadMappings() {
    static const char *const mappings[] = {
        "030000007e0500000920000011810000,Nintendo Switch Pro "
        "Controller,a:b0,b:b1,back:b9,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
        "dpup:h0.1,guide:b11,leftshoulder:b5,leftstick:b12,lefttrigger:b7,"
        "leftx:a0,lefty:a1,misc1:b4,rightshoulder:b6,rightstick:b13,"
        "righttrigger:b8,rightx:a2,righty:a3,start:b10,x:b3,y:b2,"
        "hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,",
        "050000004c69632050726f20436f6e00,Nintendo Switch Pro "
        "Controller,crc:15b7,a:b0,b:b1,back:b8,dpdown:h0.4,dpleft:h0.8,"
        "dpright:h0.2,dpup:h0.1,guide:b12,leftshoulder:b4,leftstick:b10,"
        "lefttrigger:b6,leftx:a0,lefty:a1,misc1:b13,rightshoulder:b5,"
        "rightstick:b11,righttrigger:b7,rightx:a2,righty:a3,start:b9,"
        "x:b2,y:b3,hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,",
        "050000007e0500000920000001000000,Nintendo Switch Pro "
        "Controller,a:b1,b:b0,back:b8,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
        "dpup:h0.1,guide:b12,leftshoulder:b4,leftstick:b10,lefttrigger:b6,"
        "leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b11,righttrigger:b7,"
        "rightx:a2,righty:a3,start:b9,x:b3,y:b2,"
        "hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,",
        "050000007e0500000920000001800000,Nintendo Switch Pro "
        "Controller,a:b0,b:b1,back:b9,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
        "dpup:h0.1,guide:b11,leftshoulder:b5,leftstick:b12,lefttrigger:b7,"
        "leftx:a0,lefty:a1,rightshoulder:b6,rightstick:b13,righttrigger:b8,"
        "rightx:a2,righty:a3,start:b10,x:b3,y:b2,"
        "hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,",
        "030000007e0500000920000000000000,Nintendo Switch Pro "
        "Controller,a:b0,b:b1,back:b8,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
        "dpup:h0.1,guide:b12,leftshoulder:b4,leftstick:b10,lefttrigger:b6,"
        "leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b11,righttrigger:b7,"
        "rightx:a2,righty:a3,start:b9,x:b2,y:b3,",
        "050000007e05000009200000ff070000,Nintendo Switch Pro "
        "Controller,a:b1,b:b0,back:b8,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
        "dpup:h0.1,guide:b9,leftshoulder:b4,leftstick:b6,lefttrigger:a2,"
        "leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b7,righttrigger:a5,"
        "rightx:a3,righty:a4,start:b10,x:b3,y:b2,"
        "hint:!SDL_GAMECONTROLLER_USE_BUTTON_LABELS:=1,",
    };

    for (const char *mapping : mappings) {
        SDL_AddGamepadMapping(mapping);
    }
}

void appendShadowCaster(Renderable *obj, std::unordered_set<Renderable *> &seen,
                        std::vector<Renderable *> &casters, const Camera *camera) {
    if (obj == nullptr) {
        return;
    }
    if (auto *model = dynamic_cast<Model *>(obj)) {
        const auto &meshes = static_cast<const Model *>(model)->getObjects();
        for (const auto &mesh : meshes) {
            Renderable *meshRenderable = mesh.get();
            if (meshRenderable == nullptr ||
                !meshRenderable->canCastShadows()) {
                continue;
            }
            if (seen.insert(meshRenderable).second) {
                casters.push_back(meshRenderable);
            }
        }
        return;
    }
    if (auto *compound = dynamic_cast<CompoundObject *>(obj)) {
        for (auto *child : compound->objects) {
            appendShadowCaster(child, seen, casters, camera);
        }
        return;
    }
    if (!obj->canCastShadows()) {
        return;
    }
    if (seen.insert(obj).second) {
        casters.push_back(obj);
        if (auto *terrain = dynamic_cast<Terrain *>(obj); terrain && camera) {
            for (const auto &mesh : terrain->prepareVegetation(camera->position))
                appendShadowCaster(mesh.get(), seen, casters, camera);
        }
    }
}

std::vector<Renderable *>
collectShadowCasters(const std::vector<Renderable *> &firstRenderables,
                     const std::vector<Renderable *> &renderables,
                     const std::vector<Renderable *> &lateForwardRenderables,
                     const Camera *camera) {
    std::vector<Renderable *> casters;
    casters.reserve(firstRenderables.size() + renderables.size() +
                    lateForwardRenderables.size());
    std::unordered_set<Renderable *> seen;
    seen.reserve(firstRenderables.size() + renderables.size() +
                 lateForwardRenderables.size());

    for (auto *obj : firstRenderables) {
        appendShadowCaster(obj, seen, casters, camera);
    }
    for (auto *obj : renderables) {
        if (obj != nullptr && obj->renderLateForward) {
            continue;
        }
        appendShadowCaster(obj, seen, casters, camera);
    }
    for (auto *obj : lateForwardRenderables) {
        appendShadowCaster(obj, seen, casters, camera);
    }

    return casters;
}

std::size_t
computeShadowCasterSignature(const std::vector<Renderable *> &shadowCasters) {
    std::size_t signature = 1469598103934665603ULL;

    for (auto *obj : shadowCasters) {
        if (obj == nullptr) {
            continue;
        }
        hashCombine(signature, reinterpret_cast<std::uintptr_t>(obj));

        if (auto *terrain = dynamic_cast<Terrain *>(obj))
            hashCombine(signature, terrain->getHeightRevision());
        if (auto *mesh = dynamic_cast<CoreObject *>(obj)) {
            hashCombine(signature, mesh->isVisible);
            if (mesh->isVisible)
                hashCombine(signature, mesh->getInstanceRevision());
        }

        const Position3d position = obj->getPosition();
        hashCombine(signature, position.x);
        hashCombine(signature, position.y);
        hashCombine(signature, position.z);

        const Size3d scale = obj->getScale();
        hashCombine(signature, scale.x);
        hashCombine(signature, scale.y);
        hashCombine(signature, scale.z);

        if (auto *gameObject = dynamic_cast<GameObject *>(obj);
            gameObject != nullptr) {
            const Rotation3d rotation = gameObject->getRotation();
            hashCombine(signature, rotation.pitch);
            hashCombine(signature, rotation.yaw);
            hashCombine(signature, rotation.roll);
        }
    }

    return signature;
}

class RenderingContextScope {
  public:
    explicit RenderingContextScope(Window &window)
        : previousWindow(Window::mainWindow),
          previousDevice(opal::Device::globalInstance) {
        window.activateRenderingContext();
    }

    ~RenderingContextScope() {
        if (previousWindow != nullptr) {
            previousWindow->activateRenderingContext();
            return;
        }
        Window::mainWindow = nullptr;
        opal::Device::globalInstance = previousDevice;
    }

  private:
    Window *previousWindow;
    opal::Device *previousDevice;
};
} // namespace

struct Window::AtlasHudState {
    static constexpr size_t historySize = 120;
    static constexpr float cardX = 16.0f;
    static constexpr float cardY = 16.0f;
    static constexpr float cardWidth = 620.0f;
    static constexpr float cardHeight = 376.0f;

    std::array<float, historySize> frameHistory{};
    std::array<float, historySize> cpuHistory{};
    std::array<float, historySize> renderHistory{};
    size_t historyCursor = 0;
    size_t historyCount = 0;
    float textRefresh = 0.0f;
    double lastCpuSeconds = 0.0;
    float cpuPercent = 0.0f;
    float peakMemoryMb = 0.0f;
    bool initialized = false;
    bool fontReady = false;
    Font font;
    std::unique_ptr<CoreObject> panel;
    std::unique_ptr<CoreObject> graph;
    std::array<Text, 10> labels;

    static CoreVertex vertex(float x, float y, const Color &color) {
        return CoreVertex{{x, y, 0.0f}, color};
    }

    static void appendQuad(std::vector<CoreVertex> &vertices, float x, float y,
                           float width, float height, const Color &color) {
        vertices.push_back(vertex(x, y, color));
        vertices.push_back(vertex(x + width, y, color));
        vertices.push_back(vertex(x + width, y + height, color));
        vertices.push_back(vertex(x, y, color));
        vertices.push_back(vertex(x + width, y + height, color));
        vertices.push_back(vertex(x, y + height, color));
    }

    static void appendLine(std::vector<CoreVertex> &vertices, float x0,
                           float y0, float x1, float y1, const Color &color) {
        vertices.push_back(vertex(x0, y0, color));
        vertices.push_back(vertex(x1, y1, color));
    }

    float historyValue(const std::array<float, historySize> &history,
                       size_t index) const {
        if (historyCount < historySize) {
            return history[index];
        }
        return history[(historyCursor + index) % historySize];
    }

    void initialize(Window &window) {
        if (initialized) {
            return;
        }

        std::vector<CoreVertex> panelVertices;
        panelVertices.reserve(24);
        appendQuad(panelVertices, cardX, cardY, cardWidth, cardHeight,
                   Color{0.018f, 0.022f, 0.032f, 0.9f});
        appendQuad(panelVertices, cardX, cardY, 3.0f, cardHeight,
                   Color{0.25f, 0.76f, 1.0f, 0.95f});
        appendQuad(panelVertices, 28.0f, 184.0f, 596.0f, 132.0f,
                   Color{0.006f, 0.009f, 0.015f, 0.72f});
        appendQuad(panelVertices, 28.0f, 329.0f, 596.0f, 1.0f,
                   Color{1.0f, 1.0f, 1.0f, 0.12f});

        panel = std::make_unique<CoreObject>();
        panel->attachVertices(panelVertices);
        panel->attachProgram(ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Color, AtlasFragmentShader::Color));
        panel->renderOnlyColor();
        panel->useDeferredRendering = false;
        panel->castsShadows = false;
        panel->initialize();

        std::vector<CoreVertex> graphVertices;
        graphVertices.resize((historySize - 1) * 6 + 8,
                             vertex(0.0f, 0.0f, Color::transparent()));
        graph = std::make_unique<CoreObject>();
        graph->attachVertices(graphVertices);
        graph->attachProgram(ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Color, AtlasFragmentShader::Color));
        graph->renderOnlyColor();
        graph->useDeferredRendering = false;
        graph->castsShadows = false;
        graph->initialize();

        const std::array<std::filesystem::path, 5> fontPaths = {
            "/System/Library/Fonts/SFNSMono.ttf",
            "/System/Library/Fonts/SFNS.ttf", "C:/Windows/Fonts/consola.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf"};
        for (const auto &path : fontPaths) {
            if (!std::filesystem::exists(path)) {
                continue;
            }
            Resource resource{
                .path = path, .name = "Atlas HUD", .type = ResourceType::Font};
            font = Font::fromResource("Atlas HUD", resource, 12);
            fontReady = font.texture != nullptr;
            break;
        }

        if (fontReady) {
            const std::array<Position2d, 10> positions = {
                Position2d{30.0f, 29.0f},   Position2d{30.0f, 61.0f},
                Position2d{326.0f, 61.0f},  Position2d{30.0f, 91.0f},
                Position2d{326.0f, 91.0f},  Position2d{30.0f, 121.0f},
                Position2d{326.0f, 121.0f}, Position2d{30.0f, 151.0f},
                Position2d{30.0f, 169.0f},  Position2d{30.0f, 346.0f}};
            for (size_t index = 0; index < labels.size(); ++index) {
                labels[index] = Text("", font, Color{0.82f, 0.87f, 0.94f, 1.0f},
                                     positions[index]);
                labels[index].fontSize = index == 0 ? 12.0f : 9.0f;
                labels[index].initialize();
            }
            labels[0].color = Color{0.92f, 0.97f, 1.0f, 1.0f};
            labels[8].color = Color{0.55f, 0.65f, 0.78f, 1.0f};
            labels[9].color = Color{0.55f, 0.65f, 0.78f, 1.0f};
        }

        lastCpuSeconds = queryProcessUsage().cpuSeconds;
        (void)window;
        initialized = true;
    }

    void update(Window &window, float cpuTimeMs, float renderTimeMs) {
        const float frameTimeMs = window.frameTime * 1000.0f;
        frameHistory[historyCursor] = frameTimeMs;
        cpuHistory[historyCursor] = cpuTimeMs;
        renderHistory[historyCursor] = renderTimeMs;
        historyCursor = (historyCursor + 1) % historySize;
        historyCount = std::min(historyCount + 1, historySize);

        const ProcessUsage usage = queryProcessUsage();
        const double cpuSeconds = usage.cpuSeconds;
        if (window.frameTime > 0.0f && lastCpuSeconds > 0.0) {
            cpuPercent = static_cast<float>(
                ((cpuSeconds - lastCpuSeconds) / window.frameTime) * 100.0);
        }
        lastCpuSeconds = cpuSeconds;
        peakMemoryMb = usage.peakMemoryMb;

        textRefresh += window.frameTime;
    }

    void updateText(Window &window, int drawCalls, float frameAllocMb) {
        if (!fontReady || (textRefresh < 0.15f && !labels[0].content.empty())) {
            return;
        }
        textRefresh = 0.0f;

        float averageFrameMs = 0.0f;
        std::vector<float> fpsSamples;
        fpsSamples.reserve(historyCount);
        for (size_t index = 0; index < historyCount; ++index) {
            const float sample = historyValue(frameHistory, index);
            if (sample <= 0.0f) {
                continue;
            }
            averageFrameMs += sample;
            fpsSamples.push_back(1000.0f / sample);
        }
        if (!fpsSamples.empty()) {
            averageFrameMs /= static_cast<float>(fpsSamples.size());
        }
        std::sort(fpsSamples.begin(), fpsSamples.end());
        const float onePercentLow =
            fpsSamples.empty() ? 0.0f
                               : fpsSamples[std::min(fpsSamples.size() - 1,
                                                     fpsSamples.size() / 100)];
        const float averageFps =
            averageFrameMs > 0.0f ? 1000.0f / averageFrameMs : 0.0f;

        std::ostringstream line;
        labels[0].content = "Atlas Performance";
        line << std::fixed << std::setprecision(1) << window.framesPerSecond
             << " fps  |  " << window.frameTime * 1000.0f << " ms frame";
        labels[1].content = line.str();

        line.str("");
        line.clear();
        line << std::fixed << std::setprecision(1) << averageFps
             << " fps avg  |  " << onePercentLow << " fps 1% low";
        labels[2].content = line.str();

        line.str("");
        line.clear();
        line << std::fixed << std::setprecision(2) << "Update  "
             << historyValue(cpuHistory, historyCount - 1) << " ms";
        labels[3].content = line.str();

        line.str("");
        line.clear();
        line << std::fixed << std::setprecision(2) << "Render CPU  "
             << historyValue(renderHistory, historyCount - 1) << " ms";
#ifdef VULKAN
        line << "  |  Fence " << window.frameFenceWaitMs << " ms";
        line << "  |  Acquire "
             << window.activeCommandBuffer->getSwapchainAcquireMs() << " ms";
        line << "  |  S/P prev " << window.frameSubmitMs << " ms";
#else
        line << "  |  CPU " << cpuPercent << "%";
#endif
        labels[4].content = line.str();

        line.str("");
        line.clear();
#ifdef METAL
        line << "METAL";
#elif defined(VULKAN)
        line << "VULKAN";
#else
        line << "OPENGL";
#endif
        line << (window.usePathTracing ? "  |  Photon" : "  |  Raster");
        if (window.usePathTracing && window.pathTracer != nullptr &&
            window.pathTracer->cinematicMode) {
            line << " Cinematic  |  " << window.pathTracer->accumulatedSamples
                 << "/" << window.pathTracer->raysPerPixel << " spp";
        }
        labels[5].content = line.str();

        line.str("");
        line.clear();
        line << window.viewportWidth << " x " << window.viewportHeight
             << "  |  Scale " << std::fixed << std::setprecision(2)
             << window.renderScale;
        labels[6].content = line.str();

        line.str("");
        line.clear();
        line << drawCalls << " draws  |  " << window.renderables.size()
             << " objects  |  " << window.uiRenderables.size() << " UI  |  #"
             << window.device->frameCount;
        labels[7].content = line.str();

        labels[8].content = "Frame time  /  Update  /  Render";

        line.str("");
        line.clear();
        line << std::fixed << std::setprecision(1) << peakMemoryMb
             << " MB peak  |  " << frameAllocMb << " MB tracked  |  "
             << historyCount << " samples";
        labels[9].content = line.str();
    }

    void updateGraph() {
        std::vector<CoreVertex> vertices;
        vertices.reserve((historySize - 1) * 6 + 8);
        const float x = 34.0f;
        const float y = 192.0f;
        const float width = 584.0f;
        const float height = 116.0f;
        float maximum = 33.333f;
        for (size_t index = 0; index < historyCount; ++index) {
            maximum = std::max(maximum, historyValue(frameHistory, index));
            maximum = std::max(maximum, historyValue(cpuHistory, index));
            maximum = std::max(maximum, historyValue(renderHistory, index));
        }
        maximum = std::min(maximum * 1.1f, 100.0f);

        const auto graphY = [&](float value) {
            return y + height -
                   std::clamp(value / maximum, 0.0f, 1.0f) * height;
        };
        appendLine(vertices, x, graphY(16.667f), x + width, graphY(16.667f),
                   Color{1.0f, 1.0f, 1.0f, 0.12f});
        appendLine(vertices, x, graphY(33.333f), x + width, graphY(33.333f),
                   Color{1.0f, 1.0f, 1.0f, 0.08f});
        appendLine(vertices, x, y, x, y + height,
                   Color{1.0f, 1.0f, 1.0f, 0.14f});
        appendLine(vertices, x, y + height, x + width, y + height,
                   Color{1.0f, 1.0f, 1.0f, 0.14f});

        const auto appendHistory = [&](const auto &history,
                                       const Color &color) {
            for (size_t index = 1; index < historySize; ++index) {
                const float x0 = x + width * static_cast<float>(index - 1) /
                                         static_cast<float>(historySize - 1);
                const float x1 = x + width * static_cast<float>(index) /
                                         static_cast<float>(historySize - 1);
                const float value0 = index - 1 < historyCount
                                         ? historyValue(history, index - 1)
                                         : 0.0f;
                const float value1 = index < historyCount
                                         ? historyValue(history, index)
                                         : value0;
                appendLine(vertices, x0, graphY(value0), x1, graphY(value1),
                           color);
            }
        };
        appendHistory(frameHistory, Color{0.25f, 0.76f, 1.0f, 0.95f});
        appendHistory(cpuHistory, Color{1.0f, 0.64f, 0.22f, 0.9f});
        appendHistory(renderHistory, Color{0.67f, 0.42f, 1.0f, 0.9f});

        graph->vertices = std::move(vertices);
        graph->updateVertices();
    }
};

Window::Window(const WindowConfiguration &config)
    : title(config.title), width(config.width), height(config.height) {
    installOpalDiagnostics();
    atlas_log("Initializing window: " + config.title);
#ifdef METAL
    this->externalMetalView = config.metalTargetView;
    this->renderToExternalMetalView = this->externalMetalView != nullptr;
    this->showHostWindow =
        config.showHostWindow && !this->renderToExternalMetalView;
#else
    (void)config.metalTargetView;
    this->externalMetalView = nullptr;
    this->renderToExternalMetalView = false;
#endif
    this->externalNativeWindow = config.nativeTargetWindow;
    this->externalNativeWindowType = config.nativeTargetWindowType;
    this->renderToExternalView = this->renderToExternalMetalView ||
                                 this->externalNativeWindow != nullptr;
    this->showHostWindow = config.showHostWindow && !this->renderToExternalView;

#ifdef VULKAN
    auto context = opal::Context::create({.useOpenGL = false, .createValidationLayers = config.validationLayers});
    atlas_log("Using Vulkan backend");
#elif defined(METAL)
    auto context = opal::Context::create({.useOpenGL = false,
                                          .applicationName = config.title,
                                          .applicationVersion = ""});
    atlas_log("Using Metal backend");
#else
    auto context = opal::Context::create({.useOpenGL = true,
                                          .majorVersion = 4,
                                          .minorVersion = 1,
                                          .profile = opal::OpenGLProfile::Core,
                                          .applicationName = config.title,
                                          .applicationVersion = "0.0"});
    atlas_log("Using OpenGL backend");
#endif

#ifdef VULKAN
    this->frontFace = opal::FrontFace::CounterClockwise;
    this->deferredFrontFace = opal::FrontFace::CounterClockwise;
#elif defined(METAL)
    frontFace = opal::FrontFace::
        CounterClockwise; // NOLINT(*-prefer-member-initializer)
    deferredFrontFace = opal::FrontFace::
        CounterClockwise; // NOLINT(*-prefer-member-initializer)
#else
    this->frontFace = opal::FrontFace::CounterClockwise;
    this->deferredFrontFace = opal::FrontFace::CounterClockwise;
#endif

    context->setDecorated(config.decorations);
    context->setResizable(config.resizable);
    context->setTransparent(config.transparent);
    context->setAlwaysOnTop(config.alwaysOnTop);
    context->setSamples(config.multisampling ? 4 : 0);
    context->setHighPixelDensity(true);
    context->setHidden(!this->showHostWindow);

#ifdef METAL
    if (this->renderToExternalMetalView) {
        context->setMetalTargetView(this->externalMetalView);
    }
#endif

    SDL_Window *window = nullptr;
    if (config.sdlInputWindow != nullptr) {
        context->adoptWindow(config.sdlInputWindow, false);
        window = config.sdlInputWindow;
    } else if (this->externalNativeWindow != nullptr) {
        window = context->makeWindowFromNative(
            this->externalNativeWindow, this->externalNativeWindowType,
            config.width, config.height, config.title.c_str());
    } else {
        window = context->makeWindow(config.width, config.height,
                                     config.title.c_str());
    }

    registerGamepadMappings();

    context->makeCurrent();

    device = opal::Device::acquire(context);
    this->windowRef = window;
    this->shouldClose = false;

    if (this->externalNativeWindow == nullptr &&
        config.sdlInputWindow == nullptr && config.opacity != 1.0f) {
        if (!SDL_SetWindowOpacity(window, config.opacity)) {
            atlas_warning(std::string("Could not set window opacity: ") +
                          SDL_GetError());
        }
    }
    if (config.mouseCaptured) {
        captureMouse();
    } else {
        releaseMouse();
    }

    int fbWidth = 0;
    int fbHeight = 0;
    this->queryDrawableSizeInPixels(&fbWidth, &fbHeight);
    device->getDefaultFramebuffer()->setViewport(0, 0, fbWidth, fbHeight);
    this->viewportWidth = fbWidth;
    this->viewportHeight = fbHeight;

    if (config.posX != WINDOW_CENTERED && config.posY != WINDOW_CENTERED) {
        SDL_SetWindowPosition(window, config.posX, config.posY);
    }

    if (config.aspectRatioX != DEFAULT_ASPECT_RATIO &&
        config.aspectRatioY != DEFAULT_ASPECT_RATIO) {
        float aspectRatio = static_cast<float>(config.aspectRatioX) /
                            static_cast<float>(config.aspectRatioY);
        SDL_SetWindowAspectRatio(window, aspectRatio, aspectRatio);
    }

    this->captureFrameRate = config.captureFrameRate;
    this->renderScale = std::clamp(config.renderScale, 0.25f, 1.0f);
    this->ssaoRenderScale = std::clamp(config.ssaoScale, 0.25f, 1.0f);
    this->useMultisampling = config.multisampling;
    this->setEditorControlsEnabled(config.editorControls);
    this->metalUpscalingRatio = this->renderScale;

    activateRenderingContext();

    float initialMouseX = 0.0f;
    float initialMouseY = 0.0f;
    SDL_GetMouseState(&initialMouseX, &initialMouseY);
    lastMouseX = initialMouseX;
    lastMouseY = initialMouseY;
    relativeMousePos = {0.0f, 0.0f};

#ifdef METAL
    this->shadowUpdateInterval = 1.0f / 6.0f;
    this->ssaoKernelSize = 16;
    this->bloomBlurPasses = 4;
#endif

    audioEngine = std::make_shared<AudioEngine>();
    bool result = audioEngine->initialize();
    if (!result) {
        atlas_error("Failed to initialize audio engine");
    }
    atlas_log("Audio engine initialized successfully");

    opal::DeviceInfo info = device->getDeviceInfo();

    std::cout << "\033[1m\033[36mAtlas Engine\033[0m" << std::endl;
    std::cout << "\033[1m\033[36mVersion " << ATLAS_VERSION << " \033[0m"
              << std::endl;
    std::cout << "\033[1m\033[31mUsing Opal Graphics Library - Version "
              << info.opalVersion << " \033[0m" << std::endl;
#ifdef OPENGL
    std::cout << "\033[1m\033[32mUsing OpenGL Backend\033[0m" << std::endl;
#elif defined(VULKAN)
    std::cout << "\033[1m\033[32mUsing Vulkan Backend\033[0m" << std::endl;
#elif defined(METAL)
    std::cout << "\033[1m\033[32mUsing Metal Backend\033[0m" << std::endl;
#else
    std::cout << "\033[1m\033[32mUsing Unknown Backend\033[0m" << std::endl;
#endif
#if defined(VULKAN) || defined(METAL)
    std::cout << "\033[1m\033[35m---------------\033[0m" << std::endl;
    std::cout << "\033[1m\033[35mUsing GPU: " << info.deviceName << "\033[0m"
              << std::endl;
    std::cout << "\033[1m\033[35mVendor ID: " << info.vendorName << "\033[0m"
              << std::endl;
    std::cout << "\033[1m\033[35mDriver Version: " << info.driverVersion
              << "\033[0m" << std::endl;
    std::cout << "\033[1m\033[35mAPI Version: " << info.renderingVersion
              << "\033[0m" << std::endl;
#endif

    if (this->waitForTracer) {
        TracerServices::getInstance().startTracing(TRACER_PORT);
        atlas_log("Atlas Tracer initialized.");
    }

    const char *hudEnvironment = std::getenv("ATLAS_HUD_ENABLED");
    if (hudEnvironment != nullptr && std::string(hudEnvironment) != "0" &&
        std::string(hudEnvironment) != "false") {
        this->atlasHud = std::make_unique<AtlasHudState>();
    }
}

std::tuple<int, int> Window::getCursorPosition() {
    float xpos = 0.0f;
    float ypos = 0.0f;
    SDL_GetMouseState(&xpos, &ypos);

    int windowWidth = 0;
    int windowHeight = 0;
    SDL_GetWindowSize(this->windowRef, &windowWidth, &windowHeight);

    int pixelWidth = 0;
    int pixelHeight = 0;
    this->queryDrawableSizeInPixels(&pixelWidth, &pixelHeight);

    const float scaleX = windowWidth > 0 ? static_cast<float>(pixelWidth) /
                                               static_cast<float>(windowWidth)
                                         : 1.0f;
    const float scaleY = windowHeight > 0 ? static_cast<float>(pixelHeight) /
                                                static_cast<float>(windowHeight)
                                          : 1.0f;

    return {static_cast<int>(std::lround(xpos * scaleX)),
            static_cast<int>(std::lround(ypos * scaleY))};
}

void Window::queryDrawableSizeInPixels(int *width, int *height) const {
    int pixelWidth = 0;
    int pixelHeight = 0;
    atlasGetWindowSizeInPixels(this->windowRef, &pixelWidth, &pixelHeight);

#if defined(METAL) && defined(__APPLE__)
    if (this->externalMetalView != nullptr) {
        CocoaObj targetView = this->externalMetalView;
        CocoaRect bounds = sendObjCRect(targetView, "bounds");
        double scale = 1.0;
        CocoaObj hostWindow = sendObjCId(targetView, "window");
        if (hostWindow != nullptr) {
            const double backingScale =
                sendObjCDouble(hostWindow, "backingScaleFactor");
            if (backingScale > 0.0) {
                scale = backingScale;
            }
        }

        if (bounds.size.width > 0.0 && bounds.size.height > 0.0) {
            pixelWidth = std::max(
                1, static_cast<int>(std::lround(bounds.size.width * scale)));
            pixelHeight = std::max(
                1, static_cast<int>(std::lround(bounds.size.height * scale)));
        }
    }
#endif
    if (this->externalNativeWindow != nullptr) {
        int nativeWidth = 0;
        int nativeHeight = 0;
        if (atlasQueryNativeWindowPixelSize(this->externalNativeWindow,
                                            &nativeWidth, &nativeHeight) &&
            nativeWidth > 0 && nativeHeight > 0) {
            pixelWidth = nativeWidth;
            pixelHeight = nativeHeight;
        }
    }

    if (width != nullptr) {
        *width = pixelWidth;
    }
    if (height != nullptr) {
        *height = pixelHeight;
    }
}

void Window::initializeRunLoop() {
    if (this->runLoopInitialized) {
        return;
    }

    if (this->camera == nullptr) {
        this->camera = new Camera();
    }
    this->physicsWorld = std::make_shared<bezel::PhysicsWorld>();
    this->physicsWorld->init();

    for (auto &obj : this->renderables) {
        obj->initialize();
    }
    for (auto &obj : this->preferenceRenderables) {
        obj->initialize();
    }
    for (auto &obj : this->firstRenderables) {
        obj->initialize();
    }
    for (auto &obj : this->lateForwardRenderables) {
        obj->initialize();
    }
    for (auto &obj : this->uiRenderables) {
        obj->initialize();
    }

    SDL_Window *window = this->windowRef;
    this->runLoopWindowID = SDL_GetWindowID(window);
    if (this->showHostWindow) {
        if (!SDL_ShowWindow(window)) {
            atlas_warning("Failed to show window");
        }
        if (!SDL_SyncWindow(window)) {
            atlas_warning("Failed to synchronize window state");
        }
        if (!SDL_RaiseWindow(window)) {
            atlas_warning("Failed to focus window");
        }
    } else if (this->externalNativeWindow == nullptr) {
        SDL_HideWindow(window);
    }

    this->activeCommandBuffer = device->acquireCommandBuffer();
    this->lastTime = atlasGetTimeSecondsPrecise();

    updatePipelineStateField(useMultisampling, this->useMultisampling);
    updatePipelineStateField(this->useDepth, true);
    updatePipelineStateField(this->useBlending, true);
    updatePipelineStateField(this->srcBlend, opal::BlendFunc::SrcAlpha);
    updatePipelineStateField(this->dstBlend, opal::BlendFunc::OneMinusSrcAlpha);

    this->framesPerSecond = 0.0f;
    auto defaultFramebuffer = device->getDefaultFramebuffer();
    this->runLoopRenderPass = opal::RenderPass::create();
    this->runLoopRenderPass->setFramebuffer(defaultFramebuffer);
    if (this->atlasHud != nullptr) {
        this->atlasHud->initialize(*this);
    }
    this->firstFrame = true;
    this->runLoopInitialized = true;
}

void Window::pollEvents() {
    if (this->renderToExternalView) {
        SDL_PumpEvents();
        return;
    }
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
            shouldClose = true;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (event.window.windowID == this->runLoopWindowID) {
                shouldClose = true;
            }
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            if (event.window.windowID == this->runLoopWindowID) {
                int resizedWidth = 0;
                int resizedHeight = 0;
                this->queryDrawableSizeInPixels(&resizedWidth, &resizedHeight);
                this->viewportWidth = resizedWidth;
                this->viewportHeight = resizedHeight;
                this->shadowMapsDirty = true;
                this->ssaoMapsDirty = true;
            }
            break;
        case SDL_EVENT_KEY_DOWN:
            if (event.key.windowID == this->runLoopWindowID) {
                const int scancode = static_cast<int>(event.key.scancode);
                if (scancode >= 0 &&
                    scancode <
                        static_cast<int>(this->keysPressedThisFrame.size())) {
                    this->keysPressedThisFrame[scancode] = true;
                }
                if (this->editorControlsEnabled) {
                    if (event.key.scancode == SDL_SCANCODE_UP) {
                        this->editorKeyEvent(EditorCameraKeyForward, true);
                    } else if (event.key.scancode == SDL_SCANCODE_DOWN) {
                        this->editorKeyEvent(EditorCameraKeyBackward, true);
                    } else if (event.key.scancode == SDL_SCANCODE_LEFT) {
                        this->editorKeyEvent(EditorCameraKeyLeft, true);
                    } else if (event.key.scancode == SDL_SCANCODE_RIGHT) {
                        this->editorKeyEvent(EditorCameraKeyRight, true);
                    }
                }
            }
            break;
        case SDL_EVENT_KEY_UP:
            if (event.key.windowID == this->runLoopWindowID &&
                this->editorControlsEnabled) {
                if (event.key.scancode == SDL_SCANCODE_UP) {
                    this->editorKeyEvent(EditorCameraKeyForward, false);
                } else if (event.key.scancode == SDL_SCANCODE_DOWN) {
                    this->editorKeyEvent(EditorCameraKeyBackward, false);
                } else if (event.key.scancode == SDL_SCANCODE_LEFT) {
                    this->editorKeyEvent(EditorCameraKeyLeft, false);
                } else if (event.key.scancode == SDL_SCANCODE_RIGHT) {
                    this->editorKeyEvent(EditorCameraKeyRight, false);
                }
            }
            break;
        case SDL_EVENT_TEXT_INPUT:
            if (event.text.windowID == this->runLoopWindowID &&
                event.text.text != nullptr) {
                this->textInputBuffer += event.text.text;
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (event.motion.windowID == this->runLoopWindowID) {
                Position2d movement = {.x = event.motion.xrel,
                                       .y = -event.motion.yrel};
                this->relativeMousePos.x += movement.x;
                this->relativeMousePos.y += movement.y;
                bool routeSceneInput = !this->editorControlsEnabled ||
                                       this->editorSimulationEnabled;
                if (routeSceneInput && this->currentScene != nullptr) {
                    this->currentScene->onMouseMove(*this, movement);
                }
                if (this->editorControlsEnabled) {
                    this->editorPointerEvent(1, event.motion.x,
                                             static_cast<float>(this->height) -
                                                 event.motion.y,
                                             1, 1.0f);
                }
                this->lastMouseX = event.motion.x;
                this->lastMouseY = event.motion.y;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event.button.windowID == this->runLoopWindowID) {
                const std::size_t button =
                    static_cast<std::size_t>(event.button.button);
                if (button < this->mouseButtonsPressedThisFrame.size()) {
                    this->mouseButtonsPressedThisFrame[button] = true;
                }
                if (this->editorControlsEnabled) {
                    this->editorPointerEvent(0, event.button.x,
                                             static_cast<float>(this->height) -
                                                 event.button.y,
                                             event.button.button, 1.0f);
                }
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.windowID == this->runLoopWindowID &&
                this->editorControlsEnabled) {
                this->editorPointerEvent(2, event.button.x,
                                         static_cast<float>(this->height) -
                                             event.button.y,
                                         event.button.button, 1.0f);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (this->editorControlsEnabled &&
                event.wheel.windowID == this->runLoopWindowID) {
                float offsetY = event.wheel.y;
                if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                    offsetY = -offsetY;
                }
                this->editorScrollEvent(offsetY, 1.0f);
                break;
            }
            if ((!this->editorControlsEnabled ||
                 this->editorSimulationEnabled) &&
                event.wheel.windowID == this->runLoopWindowID &&
                this->currentScene != nullptr) {
                float offsetX = event.wheel.x;
                float offsetY = event.wheel.y;
                if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                    offsetX = -offsetX;
                    offsetY = -offsetY;
                }
                Position2d offset = {.x = offsetX, .y = offsetY};
                this->currentScene->onMouseScroll(*this, offset);
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            closeGamepadHandle(event.gdevice.which);
            break;
        case SDL_EVENT_JOYSTICK_REMOVED:
            closeJoystickHandle(event.jdevice.which);
            break;
        default:
            break;
        }
    }
}

bool Window::stepFrame() {
    RenderingContextScope renderingContext(*this);

    if (isOfflineRendering()) {
        if (!currentScene || renderTargets.size() > 1)
            throw std::runtime_error("Offline rendering requires one scene and at most one render target");
        if (!usePathTracing || !pathTracer)
            enablePathTracing();
        if (!usePathTracing || !pathTracer)
            throw std::runtime_error(getPathTracingError());
        if (offlineLimit && offlineWritten >= offlineLimit)
            return false;
    }
    this->initializeRunLoop();
    if (this->shouldClose) {
        return false;
    }

    SDL_Window *window = this->windowRef;
    auto commandBuffer = this->activeCommandBuffer;
#ifdef VULKAN
    const double fenceStarted = atlasGetTimeSecondsPrecise();
    commandBuffer->waitForSubmittedWork();
    this->frameFenceWaitMs = (atlasGetTimeSecondsPrecise() - fenceStarted) * 1000.0;
#endif
    auto renderPass = this->runLoopRenderPass;
    constexpr float MAX_DELTA_TIME = 1.0f / 30.0f;

    currentFrame++;
    this->relativeMousePos = this->editorRuntimeRelativeMousePending;
    this->editorRuntimeRelativeMousePending = {.x = 0.0f, .y = 0.0f};
    this->keysPressedThisFrame = this->editorRuntimeKeysPressedPending;
    this->editorRuntimeKeysPressedPending.fill(false);
    this->mouseButtonsPressedThisFrame =
        this->editorRuntimeMouseButtonsPressedPending;
    this->editorRuntimeMouseButtonsPressedPending.fill(false);
    this->textInputBuffer.clear();
    this->pollEvents();

    if (this->hasPendingSceneChange) {
        this->applyScene(this->pendingScene);
        this->pendingScene = nullptr;
        this->hasPendingSceneChange = false;
    }

    const double currentTime = atlasGetTimeSecondsPrecise();
    const float rawDelta =
        static_cast<float>(std::max(currentTime - this->lastTime, 0.0));
    this->lastTime = currentTime;

    const bool isFirstFrame = this->firstFrame;
    if (isFirstFrame) {
        this->deltaTime = 0.0f;
        this->frameTime = 0.0f;
    } else {
        this->frameTime = rawDelta;
        this->deltaTime = captureFrameRate ? 1.f / captureFrameRate : std::min(rawDelta, MAX_DELTA_TIME);
    }

    if (this->frameTime > 0.0f) {
        this->framesPerSecond = 1.0f / this->frameTime;
    }

    bool runSimulation =
        !this->editorControlsEnabled || this->editorSimulationEnabled;
    float editorDeltaTime =
        this->deltaTime > 0.0f ? this->deltaTime : 1.0f / 60.0f;
    if (!runSimulation) {
        this->deltaTime = 0.0f;
    }
    if (this->editorControlsEnabled && !this->editorSimulationEnabled) {
        this->updateEditorCameraMovement(editorDeltaTime);
        this->updateEditorCameraInertia(editorDeltaTime);
    }

    device->frameCount++;

    if (!this->pendingRemovals.empty()) {
        const std::unordered_set<Renderable *> removals(
            this->pendingRemovals.begin(), this->pendingRemovals.end());
        const auto pendingRemoval = [&](Renderable *object) {
            return removals.contains(object);
        };
        std::erase_if(this->renderables, pendingRemoval);
        std::erase_if(this->lateForwardRenderables, pendingRemoval);
        std::erase_if(this->preferenceRenderables, pendingRemoval);
        std::erase_if(this->firstRenderables, pendingRemoval);
        std::erase_if(this->uiRenderables, pendingRemoval);
        this->pendingRemovals.clear();
    }

    const auto objectsToInitialize = this->pendingObjects;
    for (auto *obj : objectsToInitialize) {
        const auto pending = std::find(this->pendingObjects.begin(),
                                       this->pendingObjects.end(), obj);
        if (pending == this->pendingObjects.end()) {
            continue;
        }
        this->pendingObjects.erase(pending);
        this->renderables.push_back(obj);
        obj->initialize();
        if (obj->renderLateForward &&
            std::find(this->pendingRemovals.begin(),
                      this->pendingRemovals.end(),
                      obj) == this->pendingRemovals.end()) {
            this->addLateForwardObject(obj);
        }
    }

    for (auto *obj : this->pendingInitializedObjects) {
        this->renderables.push_back(obj);
        if (obj->renderLateForward) {
            this->addLateForwardObject(obj);
        }
    }
    this->pendingInitializedObjects.clear();

    DebugTimer cpuTimer("Cpu Data");
    DebugTimer mainTimer("Main Loop");

    if (runSimulation) {

        const auto physicsObjects = this->renderables;
        for (auto *obj : physicsObjects) {
            if (obj == nullptr ||
                std::find(this->renderables.begin(), this->renderables.end(),
                          obj) == this->renderables.end() ||
                std::find(this->pendingRemovals.begin(),
                          this->pendingRemovals.end(),
                          obj) != this->pendingRemovals.end()) {
                continue;
            }
            obj->beforePhysics();
        }

        this->physicsWorld->update(this->deltaTime);
    }

    if (this->hasPendingSceneChange) {
        this->applyScene(this->pendingScene);
        this->pendingScene = nullptr;
        this->hasPendingSceneChange = false;
        return !this->shouldClose;
    }

    if (this->currentScene == nullptr) {
        commandBuffer->start();
        commandBuffer->beginPass(renderPass);
        commandBuffer->clearColor(this->clearColor.r, this->clearColor.g,
                                  this->clearColor.b, this->clearColor.a);
        commandBuffer->clearDepth(1.0);
        commandBuffer->endPass();
        commandBuffer->commit();
#ifdef OPENGL
        SDL_GL_SwapWindow(window);
#endif
        return !this->shouldClose;
    }

    commandBuffer->start();

    bool shouldUpdateSceneEnvironment = runSimulation;
    if (!runSimulation) {
        constexpr int editorEnvironmentUpdateIntervalFrames = 15;
        bool missingSkybox = currentScene->getSkybox() == nullptr;
        bool periodicEditorEnvironmentTick =
            currentFrame % editorEnvironmentUpdateIntervalFrames == 0;
        shouldUpdateSceneEnvironment =
            missingSkybox || periodicEditorEnvironmentTick;
    }

    if (shouldUpdateSceneEnvironment) {
        float sceneDeltaTime = runSimulation ? this->deltaTime : 0.0f;
        currentScene->updateScene(sceneDeltaTime);
    }

    if (runSimulation) {

        const auto firstObjectsToUpdate = this->firstRenderables;
        for (auto *obj : firstObjectsToUpdate) {
            if (obj == nullptr ||
                std::find(this->firstRenderables.begin(),
                          this->firstRenderables.end(),
                          obj) == this->firstRenderables.end()) {
                continue;
            }
            obj->update(*this);
        }

        const auto objectsToUpdate = this->renderables;
        for (auto *obj : objectsToUpdate) {
            if (obj == nullptr ||
                std::find(this->renderables.begin(), this->renderables.end(),
                          obj) == this->renderables.end() ||
                std::find(this->pendingRemovals.begin(),
                          this->pendingRemovals.end(),
                          obj) != this->pendingRemovals.end()) {
                continue;
            }
            if (obj->renderLateForward) {
                continue;
            }
            obj->update(*this);
        }

        const auto lateObjectsToUpdate = this->lateForwardRenderables;
        for (auto *obj : lateObjectsToUpdate) {
            if (obj == nullptr ||
                std::find(this->lateForwardRenderables.begin(),
                          this->lateForwardRenderables.end(),
                          obj) == this->lateForwardRenderables.end()) {
                continue;
            }
            obj->update(*this);
        }

        currentScene->update(*this);
    }

    uint64_t cpuTime = cpuTimer.stop();

    DebugTimer gpuTimer("Gpu Data");

    if (!this->usePathTracing) {

        renderLightsToShadowMaps(commandBuffer);
    }

    std::vector<RenderTarget *> activeRenderTargets = this->renderTargets;
    bool usesModeScreenTarget = false;
    bool editorControlsRenderedInScenePass = false;
    if (activeRenderTargets.empty() &&
        (this->usePathTracing || this->usesDeferred)) {
        int modeTargetFbWidth = 0;
        int modeTargetFbHeight = 0;
        this->queryDrawableSizeInPixels(&modeTargetFbWidth,
                                        &modeTargetFbHeight);
        const int modeTargetWidth = std::max(
            1, static_cast<int>(modeTargetFbWidth * this->getRenderScale()));
        const int modeTargetHeight = std::max(
            1, static_cast<int>(modeTargetFbHeight * this->getRenderScale()));
        if (!this->modeScreenTarget ||
            this->modeScreenTarget->getWidth() != modeTargetWidth ||
            this->modeScreenTarget->getHeight() != modeTargetHeight) {
            if (this->modeScreenTarget) {
                auto *target = this->modeScreenTarget.get();
                this->preferenceRenderables.erase(
                    std::remove(this->preferenceRenderables.begin(),
                                this->preferenceRenderables.end(), target),
                    this->preferenceRenderables.end());
            }
            this->modeScreenTarget =
                std::make_unique<RenderTarget>(*this, RenderTargetType::Scene);
        }
        this->modeScreenTarget->display(*this, 0.0f);
        this->modeScreenTarget->show();
        activeRenderTargets.push_back(this->modeScreenTarget.get());
        usesModeScreenTarget = true;
    } else if (this->modeScreenTarget) {
        this->modeScreenTarget->hide();
    }

#ifdef VULKAN
    RenderTarget *screenTarget = activeRenderTargets.size() == 1 ? activeRenderTargets.front() : nullptr;
    if (screenTarget && std::find(preferenceRenderables.begin(), preferenceRenderables.end(),
                                  screenTarget) == preferenceRenderables.end())
        screenTarget = nullptr;
    const bool upscaleDeferred = screenTarget && usesDeferred && !usePathTracing &&
        !camera->useOrthographic && getRenderScale() <= 1.f && opal::SuperResolution::available();
    if (upscaleDeferred && deferredUpscaler != opal::Reconstruction::None) {
        auto &r = reconstruction;
        const auto current = calculateProjectionMatrix() * camera->calculateViewMatrix();
        const float strength = current == r.previous ? 0.f : 0.65f;
        r.jitterStrength = std::clamp(strength, r.jitterStrength - .08f, r.jitterStrength + .08f);
        const auto phases = unsigned(std::round(8.f / (getRenderScale() * getRenderScale())));
        r.frame = r.frame % std::max(1u, phases) + 1;
        r.jitter = {opal::SuperResolution::jitter(r.frame, 2), opal::SuperResolution::jitter(r.frame, 3)};
        r.jitter *= r.jitterStrength;
        r.projectionOffset = {2.f * r.jitter.x / screenTarget->getWidth(),
                              -2.f * r.jitter.y / screenTarget->getHeight()};
    } else {
        reconstruction.frame = 0;
        reconstruction.jitterStrength = 0.f;
        reconstruction.jitter = glm::vec2(0.f);
        reconstruction.projectionOffset = glm::vec2(0.f);
    }
    if (!upscaleDeferred)
        deferredUpscaler = opal::Reconstruction::None;
#endif
    for (auto &target : activeRenderTargets) {
        if (target == nullptr) {
            continue;
        }
        this->currentRenderTarget = target;
        if (!this->usesDeferred || this->usePathTracing) {
            target->volumetricLightTexture = Texture();
            target->volumetricDepthTexture = Texture();
            target->ssrTexture = Texture();
            target->gPosition = Texture();
        }
        const glm::mat4 targetView = this->camera->calculateViewMatrix();
        const glm::mat4 targetProjection = calculateProjectionMatrix();
        setViewportState(0, 0, target->getWidth(), target->getHeight());
        updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Less);
        updatePipelineStateField(this->writeDepth, true);
        updatePipelineStateField(this->cullMode, opal::CullMode::Back);

        auto newRenderPass = opal::RenderPass::create();
        newRenderPass->setFramebuffer(target->getFramebuffer());
        if (target->brightTexture.id != 0) {
            target->getFramebuffer()->setDrawBuffers(2);
        }

        target->presentationColor.reset();
        if (this->usePathTracing) {
            if (pathTracer == nullptr) {
                continue;
            }
            if (isOfflineRendering())
                return renderOfflineFrame(*target);
            pathTracer->resizeOutput(target->getWidth(), target->getHeight());
#ifdef VULKAN
            int displayWidth = 0, displayHeight = 0;
            if (target == screenTarget && getRenderScale() < 1.f && opal::SuperResolution::available())
                queryDrawableSizeInPixels(&displayWidth, &displayHeight);
            auto &resolved = pathTracer->reconstructed;
            if (displayWidth <= target->getWidth() || displayHeight <= target->getHeight()) {
                resolved.reset();
            } else if (!resolved || resolved->width != displayWidth ||
                       resolved->height != displayHeight) {
                resolved = opal::Texture::create(opal::TextureType::Texture2D,
                    opal::TextureFormat::Rgba16F, displayWidth, displayHeight,
                    opal::TextureDataFormat::Rgba, nullptr, 1);
                pathTracer->resetAccumulation();
            }
#endif
            if (!pathTracer->render(commandBuffer, target->texture.texture,
                                    target->brightTexture.texture)) {
                commandBuffer->beginPass(newRenderPass);
                commandBuffer->clearColor(0.08f, 0.01f, 0.01f, 1.0f);
                commandBuffer->clearDepth(1.0f);
                commandBuffer->endPass();
            } else if (pathTracer->backend != opal::Reconstruction::None) {
                target->presentationColor = pathTracer->reconstructed;
            }

            continue;
        }

        if (this->usesDeferred) {
            if (this->gBuffer == nullptr) {
                this->useDeferredRendering();
            }

            this->deferredRendering(target, commandBuffer);

            auto forwardFramebuffer = target->getFramebuffer();
            if (target->type == RenderTargetType::Multisampled &&
                target->getResolveFramebuffer() != nullptr) {
                forwardFramebuffer = target->getResolveFramebuffer();
            }
            auto resolveCommand = opal::ResolveAction::createForDepth(
                this->gBuffer->getFramebuffer(), forwardFramebuffer);
            commandBuffer->performResolve(resolveCommand);

            const auto needsForwardDraw = [](Renderable *object) {
                return object != nullptr && !object->editorOnly &&
                       !object->renderLateForward && !object->canUseDeferredRendering();
            };
            if (!editorControlsEnabled && lateForwardRenderables.empty() &&
                std::none_of(firstRenderables.begin(), firstRenderables.end(),
                             needsForwardDraw) &&
                std::none_of(renderables.begin(), renderables.end(),
                             needsForwardDraw)) {
                continue;
            }

            auto forwardRenderPass = opal::RenderPass::create();
            forwardRenderPass->setFramebuffer(forwardFramebuffer);
            forwardFramebuffer->setDrawBuffers(2);
            commandBuffer->beginPass(forwardRenderPass);
            forwardFramebuffer->setViewport(0, 0, target->getWidth(),
                                            target->getHeight());

            updatePipelineStateField(this->useDepth, true);
            updatePipelineStateField(this->depthCompareOp,
                                     opal::CompareOp::Less);
            updatePipelineStateField(this->writeDepth, true);
            updatePipelineStateField(this->cullMode, opal::CullMode::Back);
            renderEditorGrid(commandBuffer);

            auto renderForwardOnly = [&](Renderable *obj) {
                if (obj == nullptr) {
                    return;
                }
                if (auto *model = dynamic_cast<Model *>(obj)) {
                    const auto &meshes =
                        static_cast<const Model *>(model)->getObjects();
                    for (const auto &mesh : meshes) {
                        CoreObject *meshObject = mesh.get();
                        if (meshObject == nullptr) {
                            continue;
                        }
                        meshObject->material.useNormalMap =
                            model->material.useNormalMap;
                        meshObject->material.normalMapStrength =
                            model->material.normalMapStrength;
                        meshObject->material.textureScale =
                            model->material.textureScale;
                        meshObject->material.textureOffset =
                            model->material.textureOffset;
                        meshObject->useDeferredRendering =
                            model->useDeferredRendering;
                        if (meshObject->canUseDeferredRendering()) {
                            continue;
                        }
                        meshObject->setViewMatrix(targetView);
                        meshObject->setProjectionMatrix(targetProjection);
                        meshObject->render(getDeltaTime(), commandBuffer,
                                           shouldRefreshPipeline(meshObject));
                    }
                    return;
                }
                if (obj->canUseDeferredRendering()) {
                    return;
                }
                if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                    return;
                obj->setViewMatrix(targetView);
                obj->setProjectionMatrix(targetProjection);
                obj->render(getDeltaTime(), commandBuffer,
                            shouldRefreshPipeline(obj));
            };

            for (auto &obj : this->firstRenderables) {
                renderForwardOnly(obj);
            }

            for (auto &obj : this->renderables) {
                if (obj != nullptr && obj->renderLateForward) {
                    continue;
                }
                renderForwardOnly(obj);
            }

            for (auto &obj : this->lateForwardRenderables) {
                if (obj == nullptr || obj->editorOnly)
                    continue;
                obj->setViewMatrix(targetView);
                obj->setProjectionMatrix(targetProjection);
                obj->render(getDeltaTime(), commandBuffer,
                            shouldRefreshPipeline(obj));
            }

            renderMeshDecals(commandBuffer, targetView, targetProjection,
                             target->getWidth(), target->getHeight(), false);
            renderEditorOverlays(commandBuffer);
            editorControlsRenderedInScenePass = true;
            commandBuffer->endPass();
            continue;
        }
        commandBuffer->beginPass(newRenderPass);
        commandBuffer->clearColor(this->clearColor.r, this->clearColor.g,
                                  this->clearColor.b, this->clearColor.a);
        commandBuffer->clearDepth(1.0f);
        renderEditorGrid(commandBuffer);

        for (auto &obj : this->firstRenderables) {
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(targetView);
            obj->setProjectionMatrix(targetProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }

        for (auto &obj : this->renderables) {
            if (obj->renderLateForward) {
                continue;
            }
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(targetView);
            obj->setProjectionMatrix(targetProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
        updateFluidCaptures(commandBuffer);
        for (auto &obj : this->lateForwardRenderables) {
            if (obj == nullptr || obj->editorOnly)
                continue;
            obj->setViewMatrix(targetView);
            obj->setProjectionMatrix(targetProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
        renderMeshDecals(commandBuffer, targetView, targetProjection,
                         target->getWidth(), target->getHeight(), false);
        renderEditorOverlays(commandBuffer);
        editorControlsRenderedInScenePass = true;
        commandBuffer->endPass();
        target->resolve();
    }

#ifdef VULKAN
    reconstruction.projectionOffset = glm::vec2(0.f);
    if (upscaleDeferred)
        reconstructDeferred(*commandBuffer, *screenTarget);
#endif
    for (auto &obj : this->preferenceRenderables) {
        RenderTarget *target = dynamic_cast<RenderTarget *>(obj);
        if (target != nullptr && target->brightTexture.id != 0) {
            this->renderPhysicalBloom(target);
        }
    }

    if (!this->renderDefaultFramebuffer) {

        commandBuffer->commit();

        commandBuffer->getAndResetDrawCallCount();
        ResourceTracker::getInstance().createdResources = 0;
        ResourceTracker::getInstance().loadedResources = 0;
        ResourceTracker::getInstance().unloadedResources = 0;
        ResourceTracker::getInstance().totalMemoryMb = 0.0f;
        if (this->firstFrame) {
            this->firstFrame = false;
        }
        return !this->shouldClose;
    }

#ifdef VULKAN
    if (screenTarget && isDLSSFrameGenerationActive()) {
        auto real = screenTarget->presentationColor;
        screenTarget->presentationColor = pathTracer->generatedFrame;
        commandBuffer->beginPass(renderPass);
        int width, height;
        queryDrawableSizeInPixels(&width, &height);
        setViewportState(0, 0, width, height);
        screenTarget->render(getDeltaTime(), commandBuffer, true);
        commandBuffer->endPass();
        commandBuffer->commit();
        commandBuffer->waitForSubmittedWork();
        commandBuffer->start();
        screenTarget->presentationColor = real;
    }
#endif
    commandBuffer->beginPass(renderPass);
    int fbWidth, fbHeight;
    this->queryDrawableSizeInPixels(&fbWidth, &fbHeight);
    setViewportState(0, 0, fbWidth, fbHeight);
    commandBuffer->clearColor(this->clearColor.r, this->clearColor.g,
                              this->clearColor.b, this->clearColor.a);
    commandBuffer->clearDepth(1.0f);
    const glm::mat4 screenView = this->camera->calculateViewMatrix();
    const glm::mat4 screenProjection = calculateProjectionMatrix();

    if (this->renderTargets.empty() && !usesModeScreenTarget) {
        updateBackbufferTarget(fbWidth, fbHeight);
        this->currentRenderTarget = this->screenRenderTarget.get();
        renderEditorGrid(commandBuffer);
        for (auto &obj : this->firstRenderables) {
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(screenView);
            obj->setProjectionMatrix(screenProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }

        for (auto &obj : this->renderables) {
            if (obj->renderLateForward) {
                continue;
            }
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(screenView);
            obj->setProjectionMatrix(screenProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }

        updateFluidCaptures(commandBuffer);

        for (auto &obj : this->lateForwardRenderables) {
            if (obj == nullptr || obj->editorOnly)
                continue;
            obj->setViewMatrix(screenView);
            obj->setProjectionMatrix(screenProjection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
        renderMeshDecals(commandBuffer, screenView, screenProjection,
                         fbWidth, fbHeight, false);
        renderEditorOverlays(commandBuffer);
        editorControlsRenderedInScenePass = true;
    } else {
        this->currentRenderTarget = nullptr;
    }

    for (auto &obj : this->preferenceRenderables) {
        if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
            continue;
        obj->setViewMatrix(screenView);
        obj->setProjectionMatrix(screenProjection);
        obj->render(getDeltaTime(), commandBuffer, shouldRefreshPipeline(obj));
    }

    if (editorControlsEnabled) {
        const bool previousDepth = useDepth;
        const bool previousWriteDepth = writeDepth;
        const auto previousRasterizerMode = rasterizerMode;
        const auto previousPrimitiveStyle = primitiveStyle;
        updatePipelineStateField(this->useDepth, false);
        updatePipelineStateField(this->writeDepth, false);
        updatePipelineStateField(this->rasterizerMode,
                                 opal::RasterizerMode::Fill);
        updatePipelineStateField(this->primitiveStyle,
                                 opal::PrimitiveStyle::Triangles);
        for (auto *obj : this->lateForwardRenderables) {
            if (obj == nullptr || !obj->editorOnly)
                continue;
            obj->setViewMatrix(screenView);
            obj->setProjectionMatrix(screenProjection);
            obj->render(getDeltaTime(), commandBuffer, true);
        }
        updatePipelineStateField(this->useDepth, previousDepth);
        updatePipelineStateField(this->writeDepth, previousWriteDepth);
        updatePipelineStateField(this->rasterizerMode, previousRasterizerMode);
        updatePipelineStateField(this->primitiveStyle, previousPrimitiveStyle);
    }

    if (!editorControlsRenderedInScenePass) {
        renderEditorOverlays(commandBuffer);
    }

    updatePipelineStateField(this->useBlending, true);

    if (!editorControlsEnabled || editorCameraFocused) {
        for (auto &obj : this->uiRenderables) {
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
    }

    const int frameDrawCallCount = commandBuffer->getAndResetDrawCallCount();
    if (this->atlasHud != nullptr) {
        double renderCpuMs = static_cast<double>(gpuTimer.stop()) / 1000.0;
#ifdef VULKAN
        renderCpuMs = std::max(0.0, renderCpuMs - commandBuffer->getSwapchainAcquireMs());
#endif
        this->renderAtlasHud(commandBuffer, static_cast<float>(cpuTime) / 1000.0f,
                             static_cast<float>(renderCpuMs), frameDrawCallCount);
    }

    this->lastViewMatrix = screenView;

    commandBuffer->endPass();

#ifdef VULKAN
    const double submitStarted = atlasGetTimeSecondsPrecise();
#endif
    commandBuffer->commit();
#ifdef VULKAN
    this->frameSubmitMs = (atlasGetTimeSecondsPrecise() - submitStarted) * 1000.0;
#endif

#ifdef OPENGL
    SDL_GL_SwapWindow(window);
#endif

    uint64_t gpuTime = gpuTimer.stop();
    uint64_t mainTime = mainTimer.stop();

    if (TracerServices::getInstance().isOk()) {
        FrameDrawInfo frameInfo{};
        frameInfo.drawCallCount = frameDrawCallCount;
        frameInfo.frameTimeMs = this->frameTime * 1000.0f;
        frameInfo.frameNumber = device->frameCount;
        frameInfo.fps = this->framesPerSecond;
        frameInfo.send();

        FrameResourcesInfo frameResourcesInfo{};
        frameResourcesInfo.frameNumber = device->frameCount;
        frameResourcesInfo.resourcesCreated =
            ResourceTracker::getInstance().createdResources;
        frameResourcesInfo.resourcesUnloaded =
            ResourceTracker::getInstance().unloadedResources;
        frameResourcesInfo.resourcesLoaded =
            ResourceTracker::getInstance().loadedResources;
        frameResourcesInfo.totalMemoryMb =
            ResourceTracker::getInstance().totalMemoryMb;

        FrameMemoryPacket memoryPacket{};
        memoryPacket.frameNumber = device->frameCount;
        memoryPacket.allocationCount =
            ResourceTracker::getInstance().createdResources -
            ResourceTracker::getInstance().unloadedResources;
        memoryPacket.totalAllocatedMb =
            ResourceTracker::getInstance().totalMemoryMb;
        memoryPacket.totalCPUMb = ResourceTracker::getInstance().totalMemoryMb;
        memoryPacket.totalGPUMb = ResourceTracker::getInstance().totalMemoryMb;
        memoryPacket.deallocationCount =
            ResourceTracker::getInstance().unloadedResources;
        memoryPacket.send();

        const double normalCpuTime = queryProcessUsage().cpuSeconds;

        TimingEventPacket timingEvent;
        timingEvent.frameNumber = device->frameCount;
        timingEvent.durationMs = static_cast<float>(gpuTime) / 1'000'000.0f;
        timingEvent.name = "Main Loop";
        timingEvent.subsystem = TimingEventSubsystem::Rendering;
        timingEvent.send();

        FrameTimingPacket timingPacket{};
        timingPacket.frameNumber = device->frameCount;
        timingPacket.cpuFrameTimeMs =
            static_cast<float>(cpuTime) / 1'000'000.0f;
        timingPacket.gpuFrameTimeMs =
            static_cast<float>(gpuTime) / 1'000'000.0f;
        timingPacket.workerThreadTimeMs = 0.0f;
        timingPacket.mainThreadTimeMs =
            static_cast<float>(mainTime) / 1'000'000.0f;
        timingPacket.memoryMb = ResourceTracker::getInstance().totalMemoryMb;
        timingPacket.cpuUsagePercent =
            this->deltaTime > 0.0f
                ? static_cast<float>(normalCpuTime / this->deltaTime * 100.0)
                : 0.0f;
        timingPacket.gpuUsagePercent = 0.0f;
        timingPacket.send();

        frameResourcesInfo.send();
    }
    commandBuffer->getAndResetDrawCallCount();

    ResourceTracker::getInstance().createdResources = 0;
    ResourceTracker::getInstance().loadedResources = 0;
    ResourceTracker::getInstance().unloadedResources = 0;
    ResourceTracker::getInstance().totalMemoryMb = 0.0f;

    if (this->firstFrame) {
        this->firstFrame = false;
    }

    return !this->shouldClose;
}

void Window::activateRenderingContext() {
    if (device != nullptr && device->context != nullptr) {
        device->context->makeCurrent();
    }
    Window::mainWindow = this;
    opal::Device::globalInstance = device.get();
}

void Window::resize(int width, int height, float scale) {
    const int clampedWidth = std::max(1, width);
    const int clampedHeight = std::max(1, height);
    const float clampedScale = scale > 0.0f ? scale : 1.0f;
    const int pixelWidth =
        std::max(1, static_cast<int>(std::lround(clampedWidth * clampedScale)));
    const int pixelHeight = std::max(
        1, static_cast<int>(std::lround(clampedHeight * clampedScale)));
    if (this->width == clampedWidth && this->height == clampedHeight &&
        this->viewportWidth == pixelWidth &&
        this->viewportHeight == pixelHeight) {
        return;
    }

#ifdef VULKAN
    if (activeCommandBuffer != nullptr) {
        activeCommandBuffer->waitForSubmittedWork();
    }
#endif

    this->width = clampedWidth;
    this->height = clampedHeight;

    if (this->windowRef != nullptr &&
        (this->showHostWindow ||
         (this->externalNativeWindow != nullptr &&
          this->externalNativeWindowType == opal::NativeWindowType::Wayland))) {
        SDL_SetWindowSize(this->windowRef, clampedWidth, clampedHeight);
    }

    if (device == nullptr) {
        return;
    }

    device->getDefaultFramebuffer()->setViewport(0, 0, pixelWidth, pixelHeight);
    setViewportState(0, 0, pixelWidth, pixelHeight);
    const int targetWidth =
        std::max(1, static_cast<int>(pixelWidth * this->getRenderScale()));
    const int targetHeight =
        std::max(1, static_cast<int>(pixelHeight * this->getRenderScale()));
    for (RenderTarget *target : renderTargets) {
        if (target != nullptr &&
            (target->type == RenderTargetType::Scene ||
             target->type == RenderTargetType::Multisampled) &&
            (target->getWidth() != targetWidth ||
             target->getHeight() != targetHeight)) {
            target->resize(*this);
        }
    }
    const std::array<std::shared_ptr<RenderTarget> *, 6> internalTargets = {
        &gBuffer,     &ssaoBuffer,     &ssaoBlurBuffer,       &volumetricBuffer,
        &lightBuffer, &ssrFramebuffer};
    for (auto *target : internalTargets) {
        if (target != nullptr && *target != nullptr) {
            (*target)->resize(*this);
        }
    }
    if (bloomBuffer != nullptr) {
        bloomBuffer->destroy();
    }
    this->editorGridInitialized = false;
    this->shadowMapsDirty = true;
    this->ssaoMapsDirty = true;
}

void Window::setEditorControlsEnabled(bool enabled) {
    editorControlsEnabled = enabled;
    editorSimulationEnabled = !enabled;
    if (!enabled) {
        selectedEditorObject = nullptr;
        editorDragging = false;
        editorKeyboardTransform = false;
        editorActiveGizmoAxis = 0;
        editorCameraDragging = false;
        editorCameraPanning = false;
        editorOrbitVelocityX = 0.0f;
        editorOrbitVelocityY = 0.0f;
        editorZoomVelocity = 0.0f;
        editorCameraKeys.fill(false);
    }
}

void Window::setEditorSceneCamera(Camera *sceneCamera) {
    editorSceneCamera = sceneCamera;
    editorCameraFrustumInitialized = false;
}

void Window::setEditorCameraFocused(bool focused) {
    editorCameraFocused = focused;
    editorCameraDragging = false;
    editorCameraPanning = false;
    editorOrbitVelocityX = 0.0f;
    editorOrbitVelocityY = 0.0f;
    editorZoomVelocity = 0.0f;
    editorCameraKeys.fill(false);
}

void Window::setEditorSimulationEnabled(bool enabled) {
    editorSimulationEnabled = enabled;
    if (!enabled)
        clearEditorRuntimeInput();
    editorDragging = false;
    editorKeyboardTransform = false;
    editorActiveGizmoAxis = 0;
    editorCameraDragging = false;
    editorCameraPanning = false;
    editorOrbitVelocityX = 0.0f;
    editorOrbitVelocityY = 0.0f;
    editorZoomVelocity = 0.0f;
}

void Window::setEditorControlMode(EditorControlMode mode) {
    editorControlMode = mode;
    editorDragging = false;
    editorActiveGizmoAxis = 0;
}

bool Window::beginEditorKeyboardTransform(EditorControlMode mode, float x,
                                          float y, float scale) {
    if (!editorControlsEnabled || editorSimulationEnabled ||
        selectedEditorObject == nullptr || mode == EditorControlMode::None) {
        return false;
    }
    editorControlMode = mode;
    editorKeyboardTransform = true;
    editorKeyboardTransformAxes = 7;
    editorDragging = false;
    editorActiveGizmoAxis = 0;
    editorDragStartX = x;
    editorDragStartY = y;
    editorKeyboardLastX = x;
    editorKeyboardLastY = y;
    editorKeyboardAccumulatedX = 0.0f;
    editorKeyboardAccumulatedY = 0.0f;
    editorDragStartScale = scale > 0.0f ? scale : 1.0f;
    editorDragStartPosition = selectedEditorObject->getPosition();
    editorDragStartRotation = selectedEditorObject->getRotation();
    editorDragStartObjectScale = selectedEditorObject->getScale();
    return true;
}

bool Window::toggleEditorTransformSpace() {
    editorLocalTransformSpace = !editorLocalTransformSpace;
    return editorLocalTransformSpace;
}

bool Window::toggleEditorTransformSnapping() {
    editorTransformSnapping = !editorTransformSnapping;
    return editorTransformSnapping;
}

float Window::changeEditorTransformSnapIncrement(float factor) {
    if (factor > 0.0f) {
        editorTransformSnapIncrement =
            std::clamp(editorTransformSnapIncrement * factor, 0.001f, 1000.0f);
        if (std::abs(factor - 1.0f) > 0.000001f)
            editorTransformSnapping = true;
    }
    return editorTransformSnapIncrement;
}

void Window::setEditorKeyboardTransformAxes(int axes) {
    if (!editorKeyboardTransform)
        return;
    editorKeyboardTransformAxes = std::clamp(axes, 1, 7);
    editorActiveGizmoAxis = editorKeyboardTransformAxes == 1   ? 1
                            : editorKeyboardTransformAxes == 2 ? 2
                            : editorKeyboardTransformAxes == 4 ? 3
                                                               : 0;
}

void Window::finishEditorKeyboardTransform(bool commit) {
    if (!editorKeyboardTransform || selectedEditorObject == nullptr)
        return;
    if (!commit) {
        const Position3d childDelta =
            editorDragStartPosition - selectedEditorObject->getPosition();
        selectedEditorObject->setPosition(editorDragStartPosition);
        selectedEditorObject->setRotation(editorDragStartRotation);
        selectedEditorObject->setScale(editorDragStartObjectScale);
        moveEditorObjectChildren(selectedEditorObject, childDelta);
        shadowMapsDirty = true;
        ssaoMapsDirty = true;
    }
    editorKeyboardTransform = false;
    editorActiveGizmoAxis = 0;
}

void Window::setEditorShadingMode(EditorShadingMode mode) {
    editorShadingMode = mode;
    opal::RasterizerMode nextMode = opal::RasterizerMode::Fill;
    if (mode == EditorShadingMode::Wireframe) {
        nextMode = opal::RasterizerMode::Line;
    } else if (mode == EditorShadingMode::Points) {
        nextMode = opal::RasterizerMode::Point;
    }
    updatePipelineStateField(rasterizerMode, nextMode);
}

unsigned int Window::getSelectedEditorObjectId() const {
    return selectedEditorObject != nullptr ? selectedEditorObject->getId() : 0;
}

void Window::selectEditorObject(GameObject *object, bool focusCamera) {
    selectedEditorObject = object;
    editorDragging = false;
    editorActiveGizmoAxis = 0;
    if (!focusCamera || selectedEditorObject == nullptr || camera == nullptr) {
        return;
    }

    glm::vec3 boundsMin;
    glm::vec3 boundsMax;
    glm::vec3 center = selectedEditorObject->getPosition().toGlm();
    float radius = 1.0f;
    if (editorSelectionBounds(selectedEditorObject, boundsMin, boundsMax)) {
        center = (boundsMin + boundsMax) * 0.5f;
        radius = std::max(0.5f, glm::length(boundsMax - boundsMin) * 0.5f);
    }

    glm::vec3 offset = camera->position.toGlm() - camera->target.toGlm();
    if (glm::length(offset) < 0.000001f) {
        glm::vec3 front = camera->getFrontVector().toGlm();
        offset = glm::length(front) > 0.000001f ? -glm::normalize(front)
                                                : glm::vec3(0.0f, 0.0f, 1.0f);
    } else {
        offset = glm::normalize(offset);
    }

    float distance = std::max(3.0f, radius * 3.2f);
    camera->position = Position3d::fromGlm(center + offset * distance);
    camera->lookAt(Position3d::fromGlm(center));
    editorOrbitPivot = Position3d::fromGlm(center);
    editorOrbitDistance = distance;
    editorOrbitPivotInitialized = true;
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::focusEditorObjects(const std::vector<GameObject *> &objects) {
    if (camera == nullptr || objects.empty())
        return;
    bool found = false;
    glm::vec3 boundsMin(0.0f);
    glm::vec3 boundsMax(0.0f);
    for (GameObject *object : objects) {
        glm::vec3 objectMin;
        glm::vec3 objectMax;
        if (!editorSelectionBounds(object, objectMin, objectMax))
            continue;
        boundsMin = found ? glm::min(boundsMin, objectMin) : objectMin;
        boundsMax = found ? glm::max(boundsMax, objectMax) : objectMax;
        found = true;
    }
    if (!found)
        return;
    const glm::vec3 center = (boundsMin + boundsMax) * 0.5f;
    const float radius =
        std::max(0.5f, glm::length(boundsMax - boundsMin) * 0.5f);
    glm::vec3 offset = camera->position.toGlm() - camera->target.toGlm();
    if (glm::length(offset) < 0.000001f)
        offset = glm::vec3(0.0f, 0.0f, 1.0f);
    else
        offset = glm::normalize(offset);
    const float distance = std::max(3.0f, radius * 3.2f);
    camera->position = Position3d::fromGlm(center + offset * distance);
    camera->lookAt(Position3d::fromGlm(center));
    editorOrbitPivot = Position3d::fromGlm(center);
    editorOrbitDistance = distance;
    editorOrbitPivotInitialized = true;
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::setEditorObjectParent(GameObject *child, GameObject *parent) {
    if (child == nullptr || child == parent) {
        return;
    }

    auto previousParent = editorObjectParents.find(child);
    if (previousParent != editorObjectParents.end()) {
        auto childrenIt = editorObjectChildren.find(previousParent->second);
        if (childrenIt != editorObjectChildren.end()) {
            childrenIt->second.erase(std::remove(childrenIt->second.begin(),
                                                 childrenIt->second.end(),
                                                 child),
                                     childrenIt->second.end());
        }
        editorObjectParents.erase(previousParent);
    }

    if (parent == nullptr) {
        return;
    }

    GameObject *cursor = parent;
    while (cursor != nullptr) {
        if (cursor == child) {
            return;
        }
        auto cursorIt = editorObjectParents.find(cursor);
        cursor =
            cursorIt != editorObjectParents.end() ? cursorIt->second : nullptr;
    }

    editorObjectParents[child] = parent;
    auto &children = editorObjectChildren[parent];
    if (std::ranges::find(children, child) == children.end()) {
        children.push_back(child);
    }
}

std::optional<glm::vec3> Window::editorTerrainHit(const Terrain &terrain,
                                                  float x, float y, float *depth) {
    if (!editorControlsEnabled || editorSimulationEnabled || !camera ||
        width <= 0 || height <= 0)
        return std::nullopt;

    const auto viewProjection = calculateProjectionMatrix() * camera->calculateViewMatrix();
    const auto fromClip = glm::inverse(viewProjection);
    const glm::vec2 ndc(2.0f * x / width - 1.0f, 2.0f * y / height - 1.0f);
#ifdef GLM_FORCE_DEPTH_ZERO_TO_ONE
    constexpr float nearPlane = 0.0f;
#else
    constexpr float nearPlane = -1.0f;
#endif
    const auto nearPoint = fromClip * glm::vec4(ndc, nearPlane, 1.0f);
    const auto farPoint = fromClip * glm::vec4(ndc, 1.0f, 1.0f);
    if (nearPoint.w == 0.0f || farPoint.w == 0.0f)
        return std::nullopt;
    const auto hit = terrain.intersectSurface(glm::vec3(nearPoint) / nearPoint.w,
                                              glm::vec3(farPoint) / farPoint.w);
    if (depth && hit) {
        const auto clip = viewProjection * terrain.getModelMatrix() * glm::vec4(*hit, 1.0f);
        *depth = clip.z / clip.w;
    }
    return hit;
}

void Window::editorPointerEvent(int action, float x, float y, int button,
                                float scale) {
    if (!editorControlsEnabled) {
        return;
    }

    float effectiveScale = scale > 0.0f ? scale : 1.0f;
    if (action == 3) {
        editorScrollEvent(y, effectiveScale);
        return;
    }

    if (editorKeyboardTransform) {
        if (action == 1)
            updateEditorKeyboardTransform(x, y, effectiveScale);
        return;
    }

    if (button == 3) {
        if (editorCameraFocused)
            return;
        if (action == 0) {
            editorCameraPanning = true;
            editorCameraLastX = x;
            editorCameraLastY = y;
        } else if (action == 1 && editorCameraPanning) {
            updateEditorCameraPan(x, y, effectiveScale);
        } else if (action == 2) {
            editorCameraPanning = false;
        }
        return;
    }

    if (button == 2) {
        if (editorCameraFocused)
            return;
        if (action == 0) {
            editorCameraDragging = true;
            editorCameraLastX = x;
            editorCameraLastY = y;
            glm::vec3 position = camera->position.toGlm();
            glm::vec3 target = camera->target.toGlm();
            glm::vec3 front = target - position;
            float distance = glm::length(front);
            if (distance < 0.000001f) {
                front = camera->getFrontVector().toGlm();
                distance = std::max(editorOrbitDistance, 3.0f);
                target = position + glm::normalize(front) * distance;
            }
            editorOrbitPivot = Position3d::fromGlm(target);
            editorOrbitDistance = std::max(distance, 0.1f);
            editorOrbitPivotInitialized = true;
        } else if (action == 1 && editorCameraDragging) {
            updateEditorCameraDrag(x, y, effectiveScale);
        } else if (action == 2) {
            editorCameraDragging = false;
            if (usePathTracing) {
                editorOrbitVelocityX = 0.0f;
                editorOrbitVelocityY = 0.0f;
            } else {
                editorOrbitVelocityX *= 0.65f;
                editorOrbitVelocityY *= 0.65f;
            }
        }
        return;
    }

    if (action == 1 && !editorDragging && !editorCameraDragging) {
        if (selectedEditorObject != nullptr &&
            editorControlMode != EditorControlMode::None) {
            editorActiveGizmoAxis =
                hitTestEditorGizmoAxis(x, y, effectiveScale);
        } else {
            editorActiveGizmoAxis = 0;
        }
        return;
    }

    if (button != 1) {
        return;
    }

    if (action == 0) {
        if (selectedEditorObject != nullptr &&
            editorControlMode != EditorControlMode::None) {
            int axis = hitTestEditorGizmoAxis(x, y, effectiveScale);
            if (axis != 0) {
                editorActiveGizmoAxis = axis;
                editorDragging = true;
                editorDragStartX = x;
                editorDragStartY = y;
                editorDragStartScale = effectiveScale;
                editorDragStartPosition = selectedEditorObject->getPosition();
                editorDragStartRotation = selectedEditorObject->getRotation();
                editorDragStartObjectScale = selectedEditorObject->getScale();
                return;
            }
        }

        selectEditorObjectAt(x, y, effectiveScale);
        editorActiveGizmoAxis = 0;
        return;
    }

    if (action == 1 && editorDragging) {
        updateEditorDrag(x, y, effectiveScale);
        return;
    }

    if (action == 2) {
        editorDragging = false;
        editorActiveGizmoAxis = 0;
    }
}

void Window::editorScrollEvent(float delta, float scale) {
    if (!editorControlsEnabled || camera == nullptr || editorCameraFocused) {
        return;
    }

    float effectiveScale = scale > 0.0f ? scale : 1.0f;
    float scrollAmount = std::clamp(delta / effectiveScale, -20.0f, 20.0f);

    scrollAmount *= EDITOR_ZOOM_SENSITIVITY;

    if (std::abs(scrollAmount) < 0.0001f) {
        return;
    }

    applyEditorZoomDelta(scrollAmount);
    editorZoomVelocity = 0.0f;
}

void Window::editorKeyEvent(int key, bool pressed) {
    if (key < 0 || key >= static_cast<int>(editorCameraKeys.size())) {
        return;
    }
    if (editorCameraFocused) {
        editorCameraKeys.fill(false);
        return;
    }
    editorCameraKeys[static_cast<std::size_t>(key)] = pressed;
}

void Window::editorRuntimeKeyEvent(int key, bool pressed) {
    if (key < 0 || key >= static_cast<int>(editorRuntimeKeysActive.size()))
        return;
    const std::size_t index = static_cast<std::size_t>(key);
    if (pressed && !editorRuntimeKeysActive[index])
        editorRuntimeKeysPressedPending[index] = true;
    editorRuntimeKeysActive[index] = pressed;
}

void Window::editorRuntimeMouseMove(float x, float y, float deltaX,
                                    float deltaY) {
    editorRuntimeRelativeMousePending.x += deltaX;
    editorRuntimeRelativeMousePending.y += deltaY;
    lastMouseX = x;
    lastMouseY = y;
    if (editorSimulationEnabled && currentScene != nullptr)
        currentScene->onMouseMove(*this, {.x = deltaX, .y = deltaY});
}

void Window::editorRuntimeMouseButtonEvent(int action, int button) {
    if (button <= 0 ||
        button >= static_cast<int>(editorRuntimeMouseButtonsActive.size()))
        return;
    const std::size_t index = static_cast<std::size_t>(button);
    if (action == 0) {
        if (!editorRuntimeMouseButtonsActive[index])
            editorRuntimeMouseButtonsPressedPending[index] = true;
        editorRuntimeMouseButtonsActive[index] = true;
    } else if (action == 2) {
        editorRuntimeMouseButtonsActive[index] = false;
    }
}

void Window::editorRuntimeScrollEvent(float x, float y) {
    if (editorSimulationEnabled && currentScene != nullptr)
        currentScene->onMouseScroll(*this, {.x = x, .y = y});
}

void Window::clearEditorRuntimeInput() {
    editorRuntimeKeysActive.fill(false);
    editorRuntimeKeysPressedPending.fill(false);
    editorRuntimeMouseButtonsActive.fill(false);
    editorRuntimeMouseButtonsPressedPending.fill(false);
    editorRuntimeRelativeMousePending = {.x = 0.0f, .y = 0.0f};
}

void Window::selectEditorObjectAt(float x, float y, float scale) {
    if (camera == nullptr) {
        selectedEditorObject = nullptr;
        return;
    }

    float effectiveScale = scale > 0.0f ? scale : 1.0f;
    float viewWidth = std::max(1.0f, static_cast<float>(width));
    float viewHeight = std::max(1.0f, static_cast<float>(height));

    glm::mat4 view = camera->calculateViewMatrix();
    glm::mat4 projection = calculateProjectionMatrix();
    glm::mat4 viewProjection = projection * view;

    std::vector<Renderable *> candidates;
    candidates.reserve(firstRenderables.size() + renderables.size() +
                       lateForwardRenderables.size());
    candidates.insert(candidates.end(), firstRenderables.begin(),
                      firstRenderables.end());
    candidates.insert(candidates.end(), renderables.begin(), renderables.end());
    candidates.insert(candidates.end(), lateForwardRenderables.begin(),
                      lateForwardRenderables.end());

    GameObject *bestObject = nullptr;
    float bestDistance = std::numeric_limits<float>::max();
    float padding = std::max(6.0f, 8.0f / effectiveScale);
    std::unordered_set<GameObject *> seen;
    for (Renderable *renderable : candidates) {
        auto *object = dynamic_cast<GameObject *>(renderable);
        if (object == nullptr || seen.contains(object)) {
            continue;
        }
        seen.insert(object);

        if (auto *terrain = dynamic_cast<Terrain *>(object)) {
            float depth = 0.0f;
            if (editorTerrainHit(*terrain, x, y, &depth) && depth < bestDistance) {
                bestDistance = depth;
                bestObject = terrain;
            }
            continue;
        }
        glm::vec3 boundsMin;
        glm::vec3 boundsMax;
        if (!objectBounds(object, boundsMin, boundsMax)) {
            continue;
        }

        glm::vec2 screenMin;
        glm::vec2 screenMax;
        float distance = 0.0f;
        if (projectBoundsToScreen(boundsMin, boundsMax, viewProjection,
                                  viewWidth, viewHeight, screenMin, screenMax,
                                  distance) &&
            x >= screenMin.x - padding && x <= screenMax.x + padding &&
            y >= screenMin.y - padding && y <= screenMax.y + padding &&
            distance < bestDistance) {
            bestDistance = distance;
            bestObject = object;
        }
    }

    selectedEditorObject = bestObject;
}

int Window::hitTestEditorGizmoAxis(float x, float y, float scale) {
    if (selectedEditorObject == nullptr || camera == nullptr ||
        editorControlMode == EditorControlMode::None) {
        return 0;
    }

    glm::vec3 boundsMin;
    glm::vec3 boundsMax;
    if (!editorSelectionBounds(selectedEditorObject, boundsMin, boundsMax)) {
        return 0;
    }

    float effectiveScale = scale > 0.0f ? scale : 1.0f;
    float viewWidth = std::max(1.0f, static_cast<float>(width));
    float viewHeight = std::max(1.0f, static_cast<float>(height));
    glm::mat4 viewProjection =
        calculateProjectionMatrix() * camera->calculateViewMatrix();
    glm::vec2 pointer(x, y);
    glm::vec3 center = selectedEditorObject->getPosition().toGlm();
    float cameraDistance = glm::length(camera->position.toGlm() - center);
    float gizmoScale = std::max(1.2f, cameraDistance * 0.16f);
    float axisLength = gizmoScale * 1.35f;
    float hitPadding = std::max(10.0f, 16.0f / effectiveScale);
    int bestAxis = 0;
    float bestDistance = hitPadding;

    if (editorControlMode == EditorControlMode::Move ||
        editorControlMode == EditorControlMode::Scale) {
        for (int axis = 1; axis <= 3; ++axis) {
            glm::vec3 axisVector =
                editorLocalTransformSpace
                    ? editorScaleAxisVector(selectedEditorObject, axis)
                    : editorAxisVector(axis);
            glm::vec2 from;
            glm::vec2 to;
            float depth = 0.0f;
            if (!projectPointToScreen(center, viewProjection, viewWidth,
                                      viewHeight, from, depth) ||
                !projectPointToScreen(center + axisVector * axisLength,
                                      viewProjection, viewWidth, viewHeight, to,
                                      depth)) {
                continue;
            }
            const glm::vec2 segment = to - from;
            const float lengthSquared = glm::dot(segment, segment);
            if (lengthSquared < 0.000001f)
                continue;
            const float position = glm::clamp(
                glm::dot(pointer - from, segment) / lengthSquared, 0.0f, 1.0f);
            if (position < 0.14f)
                continue;
            float distance = distanceToScreenSegment(pointer, from, to);
            distance =
                std::min(distance, distanceToScreenPoint(pointer, to) * 0.72f);
            if (distance < bestDistance) {
                bestDistance = distance;
                bestAxis = axis;
            }
        }
        return bestAxis;
    }

    int segments = 128;
    float ringRadius = gizmoScale * 1.12f;
    for (int axis = 1; axis <= 3; ++axis) {
        for (int i = 0; i < segments; ++i) {
            float a0 =
                (static_cast<float>(i) / segments) * glm::two_pi<float>();
            float a1 =
                (static_cast<float>(i + 1) / segments) * glm::two_pi<float>();
            glm::vec3 p0;
            glm::vec3 p1;
            if (axis == 1) {
                p0 = center +
                     glm::vec3(0, std::cos(a0), std::sin(a0)) * ringRadius;
                p1 = center +
                     glm::vec3(0, std::cos(a1), std::sin(a1)) * ringRadius;
            } else if (axis == 2) {
                p0 = center +
                     glm::vec3(std::cos(a0), 0, std::sin(a0)) * ringRadius;
                p1 = center +
                     glm::vec3(std::cos(a1), 0, std::sin(a1)) * ringRadius;
            } else {
                p0 = center +
                     glm::vec3(std::cos(a0), std::sin(a0), 0) * ringRadius;
                p1 = center +
                     glm::vec3(std::cos(a1), std::sin(a1), 0) * ringRadius;
            }
            if (editorLocalTransformSpace) {
                const glm::quat rotation =
                    selectedEditorObject->getRotation().toGlmQuat();
                p0 = center + rotation * (p0 - center);
                p1 = center + rotation * (p1 - center);
            }

            glm::vec2 from;
            glm::vec2 to;
            float depth = 0.0f;
            if (!projectPointToScreen(p0, viewProjection, viewWidth, viewHeight,
                                      from, depth) ||
                !projectPointToScreen(p1, viewProjection, viewWidth, viewHeight,
                                      to, depth)) {
                continue;
            }
            float distance = distanceToScreenSegment(pointer, from, to);
            if (distance < bestDistance) {
                bestDistance = distance;
                bestAxis = axis;
            }
        }
    }

    return bestAxis;
}

bool Window::editorSelectionBounds(GameObject *object, glm::vec3 &boundsMin,
                                   glm::vec3 &boundsMax) {
    if (object == nullptr) {
        return false;
    }

    bool any = false;
    glm::vec3 objectMin;
    glm::vec3 objectMax;
    if (objectBounds(object, objectMin, objectMax)) {
        boundsMin = objectMin;
        boundsMax = objectMax;
        any = true;
    }

    auto childrenIt = editorObjectChildren.find(object);
    if (childrenIt != editorObjectChildren.end()) {
        for (GameObject *child : childrenIt->second) {
            glm::vec3 childMin;
            glm::vec3 childMax;
            if (!editorSelectionBounds(child, childMin, childMax)) {
                continue;
            }
            boundsMin = any ? glm::min(boundsMin, childMin) : childMin;
            boundsMax = any ? glm::max(boundsMax, childMax) : childMax;
            any = true;
        }
    }

    return any;
}

void Window::moveEditorObjectChildren(GameObject *object,
                                      const Position3d &deltaPosition) {
    if (dynamic_cast<CompoundObject *>(object) != nullptr) {
        return;
    }
    auto childrenIt = editorObjectChildren.find(object);
    if (childrenIt == editorObjectChildren.end()) {
        return;
    }

    for (GameObject *child : childrenIt->second) {
        if (child == nullptr) {
            continue;
        }
        child->move(deltaPosition);
        moveEditorObjectChildren(child, deltaPosition);
    }
}

void Window::updateEditorDrag(float x, float y, float scale) {
    if (selectedEditorObject == nullptr || camera == nullptr ||
        editorActiveGizmoAxis == 0) {
        return;
    }

    float effectiveScale = scale > 0.0f ? scale : editorDragStartScale;
    float dx = (x - editorDragStartX) / effectiveScale;
    float dy = (y - editorDragStartY) / effectiveScale;
    glm::vec3 axis =
        editorLocalTransformSpace
            ? editorScaleAxisVector(selectedEditorObject, editorActiveGizmoAxis)
            : editorAxisVector(editorActiveGizmoAxis);
    if (glm::length(axis) < 0.000001f) {
        return;
    }

    if (editorControlMode == EditorControlMode::Move) {
        float viewWidth = std::max(1.0f, static_cast<float>(width));
        float viewHeight = std::max(1.0f, static_cast<float>(height));
        glm::mat4 viewProjection =
            calculateProjectionMatrix() * camera->calculateViewMatrix();
        glm::vec3 center = editorDragStartPosition.toGlm();
        glm::vec2 centerScreen;
        glm::vec2 axisScreen;
        float depth = 0.0f;
        float worldDelta = 0.0f;
        if (projectPointToScreen(center, viewProjection, viewWidth, viewHeight,
                                 centerScreen, depth) &&
            projectPointToScreen(center + axis, viewProjection, viewWidth,
                                 viewHeight, axisScreen, depth)) {
            glm::vec2 projectedAxis = axisScreen - centerScreen;
            float pixelsPerWorld = glm::length(projectedAxis);
            if (pixelsPerWorld > 0.000001f) {
                glm::vec2 direction = projectedAxis / pixelsPerWorld;
                worldDelta =
                    glm::dot(glm::vec2(dx, dy), direction) / pixelsPerWorld;
            }
        }
        if (std::abs(worldDelta) < 0.000001f) {
            float distance = glm::length(editorDragStartPosition.toGlm() -
                                         camera->position.toGlm());
            worldDelta = (dx + dy) * std::max(0.01f, distance * 0.0025f);
        }
        glm::vec3 delta = axis * worldDelta;
        glm::vec3 nextVector = editorDragStartPosition.toGlm() + delta;
        if (editorTransformSnapping) {
            nextVector = glm::round(nextVector / editorTransformSnapIncrement) *
                         editorTransformSnapIncrement;
        }
        Position3d nextPosition = Position3d::fromGlm(nextVector);
        Position3d childDelta =
            nextPosition - selectedEditorObject->getPosition();
        selectedEditorObject->setPosition(nextPosition);
        moveEditorObjectChildren(selectedEditorObject, childDelta);
    } else if (editorControlMode == EditorControlMode::Rotate) {
        float viewWidth = std::max(1.0f, static_cast<float>(width));
        float viewHeight = std::max(1.0f, static_cast<float>(height));
        glm::mat4 viewProjection =
            calculateProjectionMatrix() * camera->calculateViewMatrix();
        glm::vec2 centerScreen;
        float depth = 0.0f;
        float angle = 0.0f;
        if (projectPointToScreen(editorDragStartPosition.toGlm(),
                                 viewProjection, viewWidth, viewHeight,
                                 centerScreen, depth)) {
            glm::vec2 startVector =
                glm::vec2(editorDragStartX, editorDragStartY) - centerScreen;
            glm::vec2 currentVector = glm::vec2(x, y) - centerScreen;
            if (glm::length(startVector) > 0.000001f &&
                glm::length(currentVector) > 0.000001f) {
                startVector = glm::normalize(startVector);
                currentVector = glm::normalize(currentVector);
                float cross = startVector.x * currentVector.y -
                              startVector.y * currentVector.x;
                float dot = glm::clamp(glm::dot(startVector, currentVector),
                                       -1.0f, 1.0f);
                angle = glm::degrees(std::atan2(cross, dot));
            }
        }
        if (std::abs(angle) < 0.000001f) {
            angle = (dx - dy) * 0.25f;
        }
        if (editorTransformSnapping)
            angle = std::round(angle / editorTransformSnapIncrement) *
                    editorTransformSnapIncrement;
        const glm::quat start =
            glm::normalize(editorDragStartRotation.toGlmQuat());
        const glm::vec3 rotationAxis = editorAxisVector(editorActiveGizmoAxis);
        const glm::quat delta =
            glm::angleAxis(glm::radians(angle), rotationAxis);
        const glm::quat next =
            editorLocalTransformSpace ? start * delta : delta * start;
        selectedEditorObject->setRotation(
            Rotation3d::fromGlmQuat(glm::normalize(next)));
    } else if (editorControlMode == EditorControlMode::Scale) {
        float viewWidth = std::max(1.0f, static_cast<float>(width));
        float viewHeight = std::max(1.0f, static_cast<float>(height));
        glm::mat4 viewProjection =
            calculateProjectionMatrix() * camera->calculateViewMatrix();
        glm::vec3 center = editorDragStartPosition.toGlm();
        glm::vec2 centerScreen;
        glm::vec2 axisScreen;
        float depth = 0.0f;
        float scaleDelta = 0.0f;
        if (projectPointToScreen(center, viewProjection, viewWidth, viewHeight,
                                 centerScreen, depth) &&
            projectPointToScreen(center + axis, viewProjection, viewWidth,
                                 viewHeight, axisScreen, depth)) {
            glm::vec2 projectedAxis = axisScreen - centerScreen;
            float pixelsPerWorld = glm::length(projectedAxis);
            if (pixelsPerWorld > 0.000001f) {
                glm::vec2 direction = projectedAxis / pixelsPerWorld;
                scaleDelta =
                    glm::dot(glm::vec2(dx, dy), direction) / pixelsPerWorld;
            }
        }
        if (std::abs(scaleDelta) < 0.000001f) {
            scaleDelta = (dx + dy) * 0.01f;
        }
        Scale3d nextScale = editorDragStartObjectScale;
        const int component =
            editorScaleComponent(selectedEditorObject, editorActiveGizmoAxis,
                                 editorLocalTransformSpace);
        if (component == 1)
            nextScale.x =
                clampedEditorScale(editorDragStartObjectScale.x + scaleDelta);
        else if (component == 2)
            nextScale.y =
                clampedEditorScale(editorDragStartObjectScale.y + scaleDelta);
        else if (component == 3)
            nextScale.z =
                clampedEditorScale(editorDragStartObjectScale.z + scaleDelta);
        if (editorTransformSnapping) {
            nextScale.x =
                std::round(nextScale.x / editorTransformSnapIncrement) *
                editorTransformSnapIncrement;
            nextScale.y =
                std::round(nextScale.y / editorTransformSnapIncrement) *
                editorTransformSnapIncrement;
            nextScale.z =
                std::round(nextScale.z / editorTransformSnapIncrement) *
                editorTransformSnapIncrement;
            nextScale.x = clampedEditorScale(nextScale.x);
            nextScale.y = clampedEditorScale(nextScale.y);
            nextScale.z = clampedEditorScale(nextScale.z);
        }
        selectedEditorObject->setScale(nextScale);
    }
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::updateEditorKeyboardTransform(float x, float y, float scale) {
    if (!editorKeyboardTransform || selectedEditorObject == nullptr ||
        camera == nullptr)
        return;

    const float effectiveScale = scale > 0.0f ? scale : editorDragStartScale;
    float stepX = x - editorKeyboardLastX;
    float stepY = y - editorKeyboardLastY;
    const float wrapWidth = std::max(1.0f, static_cast<float>(width));
    const float wrapHeight = std::max(1.0f, static_cast<float>(height));
    if (stepX > wrapWidth * 0.5f)
        stepX -= wrapWidth;
    else if (stepX < -wrapWidth * 0.5f)
        stepX += wrapWidth;
    if (stepY > wrapHeight * 0.5f)
        stepY -= wrapHeight;
    else if (stepY < -wrapHeight * 0.5f)
        stepY += wrapHeight;
    editorKeyboardAccumulatedX += stepX;
    editorKeyboardAccumulatedY += stepY;
    editorKeyboardLastX = x;
    editorKeyboardLastY = y;
    const float dx = editorKeyboardAccumulatedX / effectiveScale;
    const float dy = editorKeyboardAccumulatedY / effectiveScale;
    const int axes = editorKeyboardTransformAxes;
    const float distance =
        glm::length(editorDragStartPosition.toGlm() - camera->position.toGlm());

    if (editorControlMode == EditorControlMode::Move) {
        glm::vec3 delta(0.0f);
        if (axes == 7) {
            glm::vec3 front = glm::normalize(camera->target.toGlm() -
                                             camera->position.toGlm());
            glm::vec3 right = glm::cross(front, glm::vec3(0.0f, 1.0f, 0.0f));
            if (glm::length(right) < 0.000001f)
                right = glm::vec3(1.0f, 0.0f, 0.0f);
            else
                right = glm::normalize(right);
            const glm::vec3 up = glm::normalize(glm::cross(right, front));
            const float sensitivity = std::max(0.0025f, distance * 0.0025f);
            delta = (right * dx + up * dy) * sensitivity;
        } else {
            const float viewWidth = std::max(1.0f, static_cast<float>(width));
            const float viewHeight = std::max(1.0f, static_cast<float>(height));
            const glm::mat4 viewProjection =
                calculateProjectionMatrix() * camera->calculateViewMatrix();
            const glm::vec3 center = editorDragStartPosition.toGlm();
            for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
                if ((axes & (1 << axisIndex)) == 0)
                    continue;
                const glm::vec3 axis =
                    editorLocalTransformSpace
                        ? editorScaleAxisVector(selectedEditorObject,
                                                axisIndex + 1)
                        : editorAxisVector(axisIndex + 1);
                glm::vec2 centerScreen;
                glm::vec2 axisScreen;
                float depth = 0.0f;
                if (!projectPointToScreen(center, viewProjection, viewWidth,
                                          viewHeight, centerScreen, depth) ||
                    !projectPointToScreen(center + axis, viewProjection,
                                          viewWidth, viewHeight, axisScreen,
                                          depth)) {
                    continue;
                }
                const glm::vec2 projected = axisScreen - centerScreen;
                const float pixels = glm::length(projected);
                if (pixels > 0.000001f) {
                    const float amount =
                        glm::dot(glm::vec2(dx, dy), projected / pixels) /
                        pixels;
                    delta += axis * amount;
                }
            }
        }
        glm::vec3 nextVector = editorDragStartPosition.toGlm() + delta;
        if (editorTransformSnapping) {
            nextVector = glm::round(nextVector / editorTransformSnapIncrement) *
                         editorTransformSnapIncrement;
        }
        const Position3d next = Position3d::fromGlm(nextVector);
        const Position3d childDelta =
            next - selectedEditorObject->getPosition();
        selectedEditorObject->setPosition(next);
        moveEditorObjectChildren(selectedEditorObject, childDelta);
    } else if (editorControlMode == EditorControlMode::Scale) {
        const float amount = (dx - dy) * 0.01f;
        Scale3d next = editorDragStartObjectScale;
        std::array<bool, 3> components{};
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
            if ((axes & (1 << axisIndex)) == 0)
                continue;
            const int component = editorScaleComponent(
                selectedEditorObject, axisIndex + 1, editorLocalTransformSpace);
            components[static_cast<std::size_t>(component - 1)] = true;
        }
        if (components[0])
            next.x = clampedEditorScale(next.x + amount);
        if (components[1])
            next.y = clampedEditorScale(next.y + amount);
        if (components[2])
            next.z = clampedEditorScale(next.z + amount);
        if (editorTransformSnapping) {
            next.x = std::round(next.x / editorTransformSnapIncrement) *
                     editorTransformSnapIncrement;
            next.y = std::round(next.y / editorTransformSnapIncrement) *
                     editorTransformSnapIncrement;
            next.z = std::round(next.z / editorTransformSnapIncrement) *
                     editorTransformSnapIncrement;
            next.x = clampedEditorScale(next.x);
            next.y = clampedEditorScale(next.y);
            next.z = clampedEditorScale(next.z);
        }
        selectedEditorObject->setScale(next);
    } else if (editorControlMode == EditorControlMode::Rotate) {
        float angle = (dx - dy) * 0.25f;
        if (editorTransformSnapping)
            angle = std::round(angle / editorTransformSnapIncrement) *
                    editorTransformSnapIncrement;
        const glm::quat start =
            glm::normalize(editorDragStartRotation.toGlmQuat());
        glm::quat delta(1.0f, 0.0f, 0.0f, 0.0f);
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
            if ((axes & (1 << axisIndex)) == 0)
                continue;
            const glm::quat axisDelta = glm::angleAxis(
                glm::radians(angle), editorAxisVector(axisIndex + 1));
            delta = editorLocalTransformSpace ? delta * axisDelta
                                              : axisDelta * delta;
        }
        const glm::quat next =
            editorLocalTransformSpace ? start * delta : delta * start;
        selectedEditorObject->setRotation(
            Rotation3d::fromGlmQuat(glm::normalize(next)));
    }
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::updateEditorCameraDrag(float x, float y, float scale) {
    if (camera == nullptr) {
        return;
    }

    float effectiveScale = scale > 0.0f ? scale : 1.0f;
    float dx = (x - editorCameraLastX) / effectiveScale;
    float dy = (y - editorCameraLastY) / effectiveScale;
    editorCameraLastX = x;
    editorCameraLastY = y;

    float yawDelta = dx * 0.22f;
    float pitchDelta = -dy * 0.22f;
    applyEditorOrbitDelta(yawDelta, pitchDelta);
    if (usePathTracing) {
        editorOrbitVelocityX = 0.0f;
        editorOrbitVelocityY = 0.0f;
    } else {
        editorOrbitVelocityX = yawDelta * 45.0f;
        editorOrbitVelocityY = pitchDelta * 45.0f;
    }
}

void Window::updateEditorCameraPan(float x, float y, float scale) {
    if (camera == nullptr)
        return;
    const float effectiveScale = scale > 0.0f ? scale : 1.0f;
    const float dx = (x - editorCameraLastX) / effectiveScale;
    const float dy = (y - editorCameraLastY) / effectiveScale;
    editorCameraLastX = x;
    editorCameraLastY = y;
    glm::vec3 position = camera->position.toGlm();
    glm::vec3 target = camera->target.toGlm();
    glm::vec3 front = target - position;
    if (glm::length(front) < 0.000001f)
        front = camera->getFrontVector().toGlm();
    front = glm::normalize(front);
    glm::vec3 right = glm::cross(front, glm::vec3(0.0f, 1.0f, 0.0f));
    if (glm::length(right) < 0.000001f)
        right = glm::vec3(1.0f, 0.0f, 0.0f);
    else
        right = glm::normalize(right);
    const glm::vec3 up = glm::normalize(glm::cross(right, front));
    const float distance = std::max(0.1f, glm::length(target - position));
    const float sensitivity = distance * 0.0018f;
    const glm::vec3 movement =
        -right * dx * sensitivity - up * dy * sensitivity;
    camera->position = Position3d::fromGlm(position + movement);
    camera->target = Position3d::fromGlm(target + movement);
    if (editorOrbitPivotInitialized)
        editorOrbitPivot =
            Position3d::fromGlm(editorOrbitPivot.toGlm() + movement);
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::applyEditorOrbitDelta(float yawDelta, float pitchDelta) {
    if (camera == nullptr ||
        (std::abs(yawDelta) < 0.000001f && std::abs(pitchDelta) < 0.000001f)) {
        return;
    }

    glm::vec3 position = camera->position.toGlm();
    glm::vec3 pivot = editorOrbitPivotInitialized ? editorOrbitPivot.toGlm()
                                                  : camera->target.toGlm();
    glm::vec3 offset = position - pivot;
    float radius = glm::length(offset);
    if (radius < 0.000001f) {
        glm::vec3 front = camera->getFrontVector().toGlm();
        if (glm::length(front) < 0.000001f) {
            front = glm::vec3(0.0f, 0.0f, -1.0f);
        }
        radius = std::max(editorOrbitDistance, 3.0f);
        offset = -glm::normalize(front) * radius;
    }

    glm::vec3 direction = glm::normalize(offset);
    float yaw = glm::degrees(std::atan2(direction.z, direction.x));
    float pitch = glm::degrees(std::asin(glm::clamp(direction.y, -1.0f, 1.0f)));
    yaw += yawDelta;
    pitch += pitchDelta;
    pitch = std::clamp(pitch, -89.0f, 89.0f);

    glm::vec3 nextOffset;
    nextOffset.x = std::cos(glm::radians(yaw)) * std::cos(glm::radians(pitch));
    nextOffset.y = std::sin(glm::radians(pitch));
    nextOffset.z = std::sin(glm::radians(yaw)) * std::cos(glm::radians(pitch));
    nextOffset = glm::normalize(nextOffset) * radius;
    camera->position = Position3d::fromGlm(pivot + nextOffset);
    camera->lookAt(Position3d::fromGlm(pivot));
    editorOrbitPivot = Position3d::fromGlm(pivot);
    editorOrbitDistance = radius;
    editorOrbitPivotInitialized = true;
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::applyEditorZoomDelta(float scrollAmount) {
    if (camera == nullptr || std::abs(scrollAmount) < 0.000001f) {
        return;
    }

    glm::vec3 position = camera->position.toGlm();
    glm::vec3 target = camera->target.toGlm();
    glm::vec3 pivot =
        editorOrbitPivotInitialized ? editorOrbitPivot.toGlm() : target;
    glm::vec3 toPivot = pivot - position;
    float distance = glm::length(toPivot);
    if (distance < 0.000001f) {
        glm::vec3 front = camera->getFrontVector().toGlm();
        if (glm::length(front) < 0.000001f) {
            return;
        }
        toPivot = glm::normalize(front);
        distance = std::max(editorOrbitDistance, 3.0f);
        pivot = position + toPivot * distance;
    } else {
        toPivot = glm::normalize(toPivot);
    }

    const float fov = camera->fov;
    float zoomFactor = std::pow(0.9f, scrollAmount);
    float nextDistance = std::clamp(distance * zoomFactor, 0.2f, 1000.0f);
    camera->position = Position3d::fromGlm(pivot - toPivot * nextDistance);
    camera->lookAt(Position3d::fromGlm(pivot));
    camera->fov = fov;
    editorOrbitPivot = Position3d::fromGlm(pivot);
    editorOrbitDistance = nextDistance;
    editorOrbitPivotInitialized = true;
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::updateEditorCameraMovement(float deltaTime) {
    if (camera == nullptr || editorCameraFocused) {
        return;
    }

    glm::vec3 position = camera->position.toGlm();
    glm::vec3 target = camera->target.toGlm();
    glm::vec3 front = target - position;
    if (glm::length(front) < 0.000001f) {
        front = camera->getFrontVector().toGlm();
    }
    front = glm::normalize(front);
    glm::vec3 up(0.0f, 1.0f, 0.0f);
    glm::vec3 right = glm::normalize(glm::cross(front, up));

    glm::vec3 movement(0.0f);
    if (editorCameraKeys[EditorCameraKeyForward]) {
        movement += front;
    }
    if (editorCameraKeys[EditorCameraKeyBackward]) {
        movement -= front;
    }
    if (editorCameraKeys[EditorCameraKeyLeft]) {
        movement -= right;
    }
    if (editorCameraKeys[EditorCameraKeyRight]) {
        movement += right;
    }
    if (editorCameraKeys[EditorCameraKeyUp]) {
        movement += up;
    }
    if (editorCameraKeys[EditorCameraKeyDown]) {
        movement -= up;
    }

    if (glm::length(movement) < 0.000001f) {
        return;
    }

    movement = glm::normalize(movement) * camera->movementSpeed *
               std::max(deltaTime, 1.0f / 120.0f);
    camera->position = Position3d::fromGlm(position + movement);
    camera->target = Position3d::fromGlm(target + movement);
    if (editorOrbitPivotInitialized) {
        editorOrbitPivot =
            Position3d::fromGlm(editorOrbitPivot.toGlm() + movement);
    }
    shadowMapsDirty = true;
    ssaoMapsDirty = true;
}

void Window::updateEditorCameraInertia(float deltaTime) {
    if (camera == nullptr || editorCameraFocused) {
        return;
    }

    if (usePathTracing) {
        editorOrbitVelocityX = 0.0f;
        editorOrbitVelocityY = 0.0f;
        editorZoomVelocity = 0.0f;
        return;
    }

    float dt = std::clamp(deltaTime, 1.0f / 240.0f, 1.0f / 30.0f);
    if (!editorCameraDragging) {
        if (std::abs(editorOrbitVelocityX) > 0.0001f ||
            std::abs(editorOrbitVelocityY) > 0.0001f) {
            applyEditorOrbitDelta(editorOrbitVelocityX * dt,
                                  editorOrbitVelocityY * dt);
            float damping = std::pow(0.04f, dt);
            editorOrbitVelocityX *= damping;
            editorOrbitVelocityY *= damping;
            if (std::abs(editorOrbitVelocityX) < 0.001f) {
                editorOrbitVelocityX = 0.0f;
            }
            if (std::abs(editorOrbitVelocityY) < 0.001f) {
                editorOrbitVelocityY = 0.0f;
            }
        }
    }

    if (std::abs(editorZoomVelocity) > 0.0001f) {
        applyEditorZoomDelta(editorZoomVelocity * dt);
        float damping = std::pow(0.025f, dt);
        editorZoomVelocity *= damping;
        if (std::abs(editorZoomVelocity) < 0.001f) {
            editorZoomVelocity = 0.0f;
        }
    }
}

void Window::updateEditorControlGeometry() {
    if (!editorControlsEnabled || camera == nullptr) {
        return;
    }

    std::vector<CoreVertex> gridVertices;
    constexpr float step = 1.0f;
    int fbWidth = 1;
    int fbHeight = 1;
    queryDrawableSizeInPixels(&fbWidth, &fbHeight);
    fbWidth = std::max(1, fbWidth);
    fbHeight = std::max(1, fbHeight);

    float aspect = static_cast<float>(fbWidth) / static_cast<float>(fbHeight);
    float pitchFactor = 1.0f;
    glm::vec3 cameraDirection =
        camera->target.toGlm() - camera->position.toGlm();
    if (glm::length(cameraDirection) > 0.000001f) {
        glm::vec3 front = glm::normalize(cameraDirection);
        pitchFactor = std::clamp(1.0f - std::abs(front.y), 0.2f, 1.0f);
    }
    float baseDistance = std::max(
        6.0f,
        glm::length(camera->target.toGlm() - camera->position.toGlm()) * 1.1f);
    float frustumHalfHeight =
        std::tan(glm::radians(camera->fov) * 0.5f) * baseDistance;
    float frustumHalfWidth = frustumHalfHeight * aspect;
    float extent = std::max(250.0f, (frustumHalfWidth + frustumHalfHeight) *
                                        (10.0f + (1.0f - pitchFactor) * 4.0f));

    float minX = std::floor((camera->position.x - extent) / step) * step;
    float maxX = std::ceil((camera->position.x + extent) / step) * step;
    float minZ = std::floor((camera->position.z - extent) / step) * step;
    float maxZ = std::ceil((camera->position.z + extent) / step) * step;

    int xLineCount = std::clamp(
        static_cast<int>(std::round((maxX - minX) / step)) + 1, 300, 2400);
    int zLineCount = std::clamp(
        static_cast<int>(std::round((maxZ - minZ) / step)) + 1, 300, 2400);
    float clampedMaxX = minX + (xLineCount - 1) * step;
    float clampedMaxZ = minZ + (zLineCount - 1) * step;
    gridVertices.reserve(
        static_cast<std::size_t>((xLineCount + zLineCount) * 2));

    Color minor{0.16f, 0.22f, 0.28f, 0.42f};
    Color major{0.28f, 0.38f, 0.48f, 0.62f};
    Color axisX{0.95f, 0.2f, 0.18f, 0.7f};
    Color axisZ{0.2f, 0.46f, 1.0f, 0.7f};

    for (int i = 0; i < xLineCount; ++i) {
        float x = minX + static_cast<float>(i) * step;
        int xIndex = static_cast<int>(std::llround(x / step));
        Color xColor =
            std::abs(x) < 0.001f ? axisZ : (xIndex % 5 == 0 ? major : minor);
        appendEditorLine(gridVertices, glm::vec3(x, 0.0f, minZ),
                         glm::vec3(x, 0.0f, clampedMaxZ), xColor);
    }

    for (int i = 0; i < zLineCount; ++i) {
        float z = minZ + static_cast<float>(i) * step;
        int zIndex = static_cast<int>(std::llround(z / step));
        Color zColor =
            std::abs(z) < 0.001f ? axisX : (zIndex % 5 == 0 ? major : minor);
        appendEditorLine(gridVertices, glm::vec3(minX, 0.0f, z),
                         glm::vec3(clampedMaxX, 0.0f, z), zColor);
    }
    ensureEditorLineObject(editorGridObject, editorGridInitialized,
                           gridVertices);

    if (editorSceneCamera != nullptr && !editorCameraFocused) {
        const glm::vec3 scenePosition = editorSceneCamera->position.toGlm();
        glm::vec3 sceneForward =
            editorSceneCamera->target.toGlm() - scenePosition;
        if (glm::length(sceneForward) < 0.000001f)
            sceneForward = editorSceneCamera->getFrontVector().toGlm();
        sceneForward = glm::normalize(sceneForward);
        glm::vec3 sceneUp(0.0f, 1.0f, 0.0f);
        if (std::abs(glm::dot(sceneForward, sceneUp)) > 0.98f)
            sceneUp = glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 sceneRight =
            glm::normalize(glm::cross(sceneForward, sceneUp));
        sceneUp = glm::normalize(glm::cross(sceneRight, sceneForward));

        const float depth = std::clamp(editorSceneCamera->farClip, 1.5f, 4.0f);
        float halfHeight =
            editorSceneCamera->useOrthographic
                ? std::max(0.1f, editorSceneCamera->orthographicSize)
                : std::tan(glm::radians(editorSceneCamera->fov) * 0.5f) * depth;
        halfHeight = std::clamp(halfHeight, 0.15f, 6.0f);
        const float halfWidth = halfHeight * aspect;
        const glm::vec3 planeCenter = scenePosition + sceneForward * depth;
        const glm::vec3 bottomLeft =
            planeCenter - sceneRight * halfWidth - sceneUp * halfHeight;
        const glm::vec3 bottomRight =
            planeCenter + sceneRight * halfWidth - sceneUp * halfHeight;
        const glm::vec3 topRight =
            planeCenter + sceneRight * halfWidth + sceneUp * halfHeight;
        const glm::vec3 topLeft =
            planeCenter - sceneRight * halfWidth + sceneUp * halfHeight;
        const Color cameraColor{0.2f, 0.78f, 1.0f, 0.95f};
        const Color directionColor{1.0f, 0.72f, 0.2f, 1.0f};
        std::vector<CoreVertex> cameraVertices;
        cameraVertices.reserve(30);
        appendEditorLine(cameraVertices, bottomLeft, bottomRight, cameraColor);
        appendEditorLine(cameraVertices, bottomRight, topRight, cameraColor);
        appendEditorLine(cameraVertices, topRight, topLeft, cameraColor);
        appendEditorLine(cameraVertices, topLeft, bottomLeft, cameraColor);
        appendEditorLine(cameraVertices, scenePosition, bottomLeft,
                         cameraColor);
        appendEditorLine(cameraVertices, scenePosition, bottomRight,
                         cameraColor);
        appendEditorLine(cameraVertices, scenePosition, topRight, cameraColor);
        appendEditorLine(cameraVertices, scenePosition, topLeft, cameraColor);
        appendEditorLine(cameraVertices, scenePosition,
                         scenePosition + sceneForward * (depth * 1.18f),
                         directionColor);
        const glm::vec3 markerCenter =
            (topLeft + topRight) * 0.5f + sceneUp * (halfHeight * 0.18f);
        appendEditorLine(cameraVertices, topLeft, markerCenter, directionColor);
        appendEditorLine(cameraVertices, markerCenter, topRight,
                         directionColor);
        ensureEditorLineObject(editorCameraFrustumObject,
                               editorCameraFrustumInitialized, cameraVertices);
    }

    if (selectedEditorObject == nullptr) {
        return;
    }

    glm::vec3 boundsMin;
    glm::vec3 boundsMax;
    if (!editorSelectionBounds(selectedEditorObject, boundsMin, boundsMax)) {
        selectedEditorObject = nullptr;
        editorDragging = false;
        editorActiveGizmoAxis = 0;
        return;
    }

    glm::vec3 cameraPosition = camera->position.toGlm();
    Color outlineColor{0.0f, 0.95f, 1.0f, 1.0f};
    glm::vec3 boundsCenter = (boundsMin + boundsMax) * 0.5f;
    float outlinePixelSize = worldUnitsPerScreenPixel(
        camera, boundsCenter, static_cast<float>(fbHeight));
    float outlinePadding = outlinePixelSize * 5.0f;
    float outlineThickness = outlinePixelSize * 1.5f;
    glm::vec3 outlinePaddingVector(outlinePadding);
    std::array<glm::vec3, 8> outlineCorners = boundsCorners(
        boundsMin - outlinePaddingVector, boundsMax + outlinePaddingVector);
    const glm::vec3 &p000 = outlineCorners[0];
    const glm::vec3 &p001 = outlineCorners[1];
    const glm::vec3 &p010 = outlineCorners[2];
    const glm::vec3 &p011 = outlineCorners[3];
    const glm::vec3 &p100 = outlineCorners[4];
    const glm::vec3 &p101 = outlineCorners[5];
    const glm::vec3 &p110 = outlineCorners[6];
    const glm::vec3 &p111 = outlineCorners[7];
    std::vector<CoreVertex> outlineVertices;
    outlineVertices.reserve(360);
    appendRibbonLine(outlineVertices, p000, p100, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p100, p101, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p101, p001, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p001, p000, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p010, p110, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p110, p111, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p111, p011, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p011, p010, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p000, p010, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p100, p110, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p101, p111, outlineThickness,
                     cameraPosition, outlineColor);
    appendRibbonLine(outlineVertices, p001, p011, outlineThickness,
                     cameraPosition, outlineColor);
    float cornerHalfSize = outlineThickness * 0.95f;
    for (const auto &corner : outlineCorners) {
        appendSolidCube(outlineVertices, corner, cornerHalfSize, outlineColor);
    }
    ensureEditorLineObject(editorOutlineObject, editorOutlineInitialized,
                           outlineVertices);

    if (editorControlMode == EditorControlMode::None) {
        return;
    }

    std::vector<CoreVertex> gizmoVertices;
    gizmoVertices.reserve(4096);
    glm::vec3 center = selectedEditorObject->getPosition().toGlm();
    float cameraDistance = glm::length(cameraPosition - center);
    float gizmoScale = std::max(1.2f, cameraDistance * 0.16f);
    float axisLength = gizmoScale * 1.35f;
    float gizmoThickness = std::max(0.018f, gizmoScale * 0.018f);
    float squareHalfSize = std::max(0.08f, gizmoScale * 0.07f);
    float arrowSize = std::max(0.18f, gizmoScale * 0.17f);
    Color red{1.0f, 0.1f, 0.08f, 1.0f};
    Color green{0.25f, 1.0f, 0.35f, 1.0f};
    Color blue{0.2f, 0.48f, 1.0f, 1.0f};
    Color active{1.0f, 0.86f, 0.08f, 1.0f};

    if (editorControlMode == EditorControlMode::Move) {
        glm::vec3 xAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 1)
                              : editorAxisVector(1);
        glm::vec3 yAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 2)
                              : editorAxisVector(2);
        glm::vec3 zAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 3)
                              : editorAxisVector(3);
        glm::vec3 xTip = center + xAxis * axisLength;
        glm::vec3 yTip = center + yAxis * axisLength;
        glm::vec3 zTip = center + zAxis * axisLength;
        Color xColor = editorActiveGizmoAxis == 1 ? active : red;
        Color yColor = editorActiveGizmoAxis == 2 ? active : green;
        Color zColor = editorActiveGizmoAxis == 3 ? active : blue;

        appendRibbonLine(gizmoVertices, center, xTip, gizmoThickness,
                         cameraPosition, xColor);
        appendArrowHead(gizmoVertices, xTip, xAxis, arrowSize, xColor);

        appendRibbonLine(gizmoVertices, center, yTip, gizmoThickness,
                         cameraPosition, yColor);
        appendArrowHead(gizmoVertices, yTip, yAxis, arrowSize, yColor);

        appendRibbonLine(gizmoVertices, center, zTip, gizmoThickness,
                         cameraPosition, zColor);
        appendArrowHead(gizmoVertices, zTip, zAxis, arrowSize, zColor);
    } else if (editorControlMode == EditorControlMode::Scale) {
        glm::vec3 xAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 1)
                              : editorAxisVector(1);
        glm::vec3 yAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 2)
                              : editorAxisVector(2);
        glm::vec3 zAxis = editorLocalTransformSpace
                              ? editorScaleAxisVector(selectedEditorObject, 3)
                              : editorAxisVector(3);
        glm::vec3 xTip = center + xAxis * axisLength;
        glm::vec3 yTip = center + yAxis * axisLength;
        glm::vec3 zTip = center + zAxis * axisLength;
        Color xColor = editorActiveGizmoAxis == 1 ? active : red;
        Color yColor = editorActiveGizmoAxis == 2 ? active : green;
        Color zColor = editorActiveGizmoAxis == 3 ? active : blue;

        appendRibbonLine(gizmoVertices, center, xTip, gizmoThickness,
                         cameraPosition, xColor);
        appendSolidCubeCap(gizmoVertices, xTip, xAxis, squareHalfSize, xColor);

        appendRibbonLine(gizmoVertices, center, yTip, gizmoThickness,
                         cameraPosition, yColor);
        appendSolidCubeCap(gizmoVertices, yTip, yAxis, squareHalfSize, yColor);

        appendRibbonLine(gizmoVertices, center, zTip, gizmoThickness,
                         cameraPosition, zColor);
        appendSolidCubeCap(gizmoVertices, zTip, zAxis, squareHalfSize, zColor);
    } else if (editorControlMode == EditorControlMode::Rotate) {
        int segments = 128;
        float ringRadius = gizmoScale * 1.12f;
        for (int ring = 0; ring < 3; ++ring) {
            Color color = ring == 0 ? red : (ring == 1 ? green : blue);
            if (editorActiveGizmoAxis == ring + 1) {
                color = active;
            }
            for (int i = 0; i < segments; ++i) {
                float a0 =
                    (static_cast<float>(i) / segments) * glm::two_pi<float>();
                float a1 = (static_cast<float>(i + 1) / segments) *
                           glm::two_pi<float>();
                glm::vec3 p0;
                glm::vec3 p1;
                if (ring == 0) {
                    p0 = center +
                         glm::vec3(0, std::cos(a0), std::sin(a0)) * ringRadius;
                    p1 = center +
                         glm::vec3(0, std::cos(a1), std::sin(a1)) * ringRadius;
                } else if (ring == 1) {
                    p0 = center +
                         glm::vec3(std::cos(a0), 0, std::sin(a0)) * ringRadius;
                    p1 = center +
                         glm::vec3(std::cos(a1), 0, std::sin(a1)) * ringRadius;
                } else {
                    p0 = center +
                         glm::vec3(std::cos(a0), std::sin(a0), 0) * ringRadius;
                    p1 = center +
                         glm::vec3(std::cos(a1), std::sin(a1), 0) * ringRadius;
                }
                if (editorLocalTransformSpace) {
                    const glm::quat rotation =
                        selectedEditorObject->getRotation().toGlmQuat();
                    p0 = center + rotation * (p0 - center);
                    p1 = center + rotation * (p1 - center);
                }
                appendRibbonLine(gizmoVertices, p0, p1, gizmoThickness,
                                 cameraPosition, color);
            }
        }
    }

    ensureEditorLineObject(editorGizmoObject, editorGizmoInitialized,
                           gizmoVertices);
}

void Window::renderEditorGrid(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    if (!editorControlsEnabled || commandBuffer == nullptr ||
        camera == nullptr) {
        return;
    }

    updateEditorControlGeometry();

    opal::PrimitiveStyle previousPrimitiveStyle = primitiveStyle;
    opal::CullMode previousCullMode = cullMode;
    opal::CompareOp previousDepthCompare = depthCompareOp;
    bool previousDepth = useDepth;
    bool previousWriteDepth = writeDepth;
    bool previousBlending = useBlending;
    opal::BlendFunc previousSrcBlend = srcBlend;
    opal::BlendFunc previousDstBlend = dstBlend;
    float previousLineWidth = lineWidth;

    glm::mat4 view = camera->calculateViewMatrix();
    glm::mat4 projection = calculateProjectionMatrix();

    updatePipelineStateField(this->primitiveStyle, opal::PrimitiveStyle::Lines);
    updatePipelineStateField(this->cullMode, opal::CullMode::None);
    updatePipelineStateField(this->useBlending, true);
    updatePipelineStateField(this->srcBlend, opal::BlendFunc::SrcAlpha);
    updatePipelineStateField(this->dstBlend, opal::BlendFunc::OneMinusSrcAlpha);
    updatePipelineStateField(this->lineWidth, 1.8f);
    updatePipelineStateField(this->useDepth, true);
    updatePipelineStateField(this->writeDepth, false);
    updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Less);
    renderEditorLineObject(editorGridObject.get(), view, projection,
                           commandBuffer);

    updatePipelineStateField(this->primitiveStyle, previousPrimitiveStyle);
    updatePipelineStateField(this->cullMode, previousCullMode);
    updatePipelineStateField(this->depthCompareOp, previousDepthCompare);
    updatePipelineStateField(this->useDepth, previousDepth);
    updatePipelineStateField(this->writeDepth, previousWriteDepth);
    updatePipelineStateField(this->useBlending, previousBlending);
    updatePipelineStateField(this->srcBlend, previousSrcBlend);
    updatePipelineStateField(this->dstBlend, previousDstBlend);
    updatePipelineStateField(this->lineWidth, previousLineWidth);
}

void Window::renderEditorOverlays(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    if (!editorControlsEnabled || commandBuffer == nullptr ||
        camera == nullptr ||
        (selectedEditorObject == nullptr &&
         (editorSceneCamera == nullptr || editorCameraFocused))) {
        return;
    }

    updateEditorControlGeometry();

    opal::PrimitiveStyle previousPrimitiveStyle = primitiveStyle;
    opal::CullMode previousCullMode = cullMode;
    opal::CompareOp previousDepthCompare = depthCompareOp;
    bool previousDepth = useDepth;
    bool previousWriteDepth = writeDepth;
    bool previousBlending = useBlending;
    opal::BlendFunc previousSrcBlend = srcBlend;
    opal::BlendFunc previousDstBlend = dstBlend;
    float previousLineWidth = lineWidth;

    glm::mat4 view = camera->calculateViewMatrix();
    glm::mat4 projection = calculateProjectionMatrix();

    updatePipelineStateField(this->cullMode, opal::CullMode::None);
    updatePipelineStateField(this->useBlending, true);
    updatePipelineStateField(this->srcBlend, opal::BlendFunc::SrcAlpha);
    updatePipelineStateField(this->dstBlend, opal::BlendFunc::OneMinusSrcAlpha);
    updatePipelineStateField(this->writeDepth, false);

    if (editorSceneCamera != nullptr && !editorCameraFocused &&
        editorCameraFrustumObject != nullptr) {
        updatePipelineStateField(this->primitiveStyle,
                                 opal::PrimitiveStyle::Lines);
        updatePipelineStateField(this->useDepth, false);
        updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Always);
        updatePipelineStateField(this->lineWidth, 2.2f);
        renderEditorLineObject(editorCameraFrustumObject.get(), view,
                               projection, commandBuffer);
    }

    if (selectedEditorObject != nullptr) {
        updatePipelineStateField(this->primitiveStyle,
                                 opal::PrimitiveStyle::Triangles);
        updatePipelineStateField(this->useDepth, true);
        updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Less);
        renderEditorLineObject(editorOutlineObject.get(), view, projection,
                               commandBuffer);
        if (editorControlMode != EditorControlMode::None) {
            updatePipelineStateField(this->useDepth, false);
            updatePipelineStateField(this->depthCompareOp,
                                     opal::CompareOp::Always);
            renderEditorLineObject(editorGizmoObject.get(), view, projection,
                                   commandBuffer);
        }
        const auto *rigidbody = selectedEditorObject->rigidbody;
        if (rigidbody != nullptr && rigidbody->body &&
            rigidbody->body->collider) {
            const auto &collider = rigidbody->body->collider;
            if (editorColliderShape.lock() != collider) {
                const auto vertices = editorColliderLines(*collider);
                if (vertices.empty()) {
                    editorColliderObject.reset();
                    editorColliderInitialized = false;
                } else {
                    ensureEditorLineObject(editorColliderObject,
                                           editorColliderInitialized, vertices);
                }
                editorColliderShape = collider;
            }
            const glm::mat4 transform =
                glm::translate(glm::mat4(1.0f),
                               selectedEditorObject->getPosition().toGlm()) *
                glm::mat4_cast(selectedEditorObject->getRotation().toGlmQuat()) *
                glm::translate(glm::mat4(1.0f), collider->offset.toGlm());
            updatePipelineStateField(this->primitiveStyle,
                                     opal::PrimitiveStyle::Lines);
            updatePipelineStateField(this->useDepth, false);
            updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Always);
            updatePipelineStateField(this->lineWidth, 1.8f);
            renderEditorLineObject(editorColliderObject.get(), view * transform,
                                   projection, commandBuffer);
        }
    }

    updatePipelineStateField(this->primitiveStyle, previousPrimitiveStyle);
    updatePipelineStateField(this->cullMode, previousCullMode);
    updatePipelineStateField(this->depthCompareOp, previousDepthCompare);
    updatePipelineStateField(this->useDepth, previousDepth);
    updatePipelineStateField(this->writeDepth, previousWriteDepth);
    updatePipelineStateField(this->useBlending, previousBlending);
    updatePipelineStateField(this->srcBlend, previousSrcBlend);
    updatePipelineStateField(this->dstBlend, previousDstBlend);
    updatePipelineStateField(this->lineWidth, previousLineWidth);
}

void Window::renderEditorControls(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer) {
    renderEditorGrid(commandBuffer);
    renderEditorOverlays(commandBuffer);
}

void Window::renderAtlasHud(
    const std::shared_ptr<opal::CommandBuffer> &commandBuffer, float cpuTimeMs,
    float renderTimeMs, int drawCalls) {
    if (atlasHud == nullptr || commandBuffer == nullptr) {
        return;
    }
    atlasHud->initialize(*this);
    atlasHud->update(*this, cpuTimeMs, renderTimeMs);
    atlasHud->updateText(*this, drawCalls,
                         ResourceTracker::getInstance().totalMemoryMb);
    atlasHud->updateGraph();

    const opal::PrimitiveStyle previousPrimitiveStyle = primitiveStyle;
    const opal::CullMode previousCullMode = cullMode;
    const opal::CompareOp previousDepthCompare = depthCompareOp;
    const bool previousDepth = useDepth;
    const bool previousWriteDepth = writeDepth;
    const bool previousBlending = useBlending;
    const opal::BlendFunc previousSrcBlend = srcBlend;
    const opal::BlendFunc previousDstBlend = dstBlend;
    const float previousLineWidth = lineWidth;
    const int previousViewportX = viewportX;
    const int previousViewportY = viewportY;
    const int previousViewportWidth = viewportWidth;
    const int previousViewportHeight = viewportHeight;

    int framebufferWidth = 0;
    int framebufferHeight = 0;
    queryDrawableSizeInPixels(&framebufferWidth, &framebufferHeight);
    setViewportState(0, 0, framebufferWidth, framebufferHeight);
    updatePipelineStateField(cullMode, opal::CullMode::None);
    updatePipelineStateField(useDepth, false);
    updatePipelineStateField(writeDepth, false);
    updatePipelineStateField(depthCompareOp, opal::CompareOp::Always);
    updatePipelineStateField(useBlending, true);
    updatePipelineStateField(srcBlend, opal::BlendFunc::SrcAlpha);
    updatePipelineStateField(dstBlend, opal::BlendFunc::OneMinusSrcAlpha);

    const glm::mat4 identity(1.0f);
    const glm::mat4 projection =
        glm::ortho(0.0f, static_cast<float>(framebufferWidth),
                   static_cast<float>(framebufferHeight), 0.0f, -1.0f, 1.0f);

    updatePipelineStateField(primitiveStyle, opal::PrimitiveStyle::Triangles);
    atlasHud->panel->setViewMatrix(identity);
    atlasHud->panel->setProjectionMatrix(projection);
    atlasHud->panel->render(0.0f, commandBuffer, true);

    updatePipelineStateField(primitiveStyle, opal::PrimitiveStyle::Lines);
    updatePipelineStateField(lineWidth, 1.25f);
    atlasHud->graph->setViewMatrix(identity);
    atlasHud->graph->setProjectionMatrix(projection);
    atlasHud->graph->render(0.0f, commandBuffer, true);

    if (atlasHud->fontReady) {
        for (auto &label : atlasHud->labels) {
            label.render(0.0f, commandBuffer, false);
        }
    }

    updatePipelineStateField(primitiveStyle, previousPrimitiveStyle);
    updatePipelineStateField(cullMode, previousCullMode);
    updatePipelineStateField(depthCompareOp, previousDepthCompare);
    updatePipelineStateField(useDepth, previousDepth);
    updatePipelineStateField(writeDepth, previousWriteDepth);
    updatePipelineStateField(useBlending, previousBlending);
    updatePipelineStateField(srcBlend, previousSrcBlend);
    updatePipelineStateField(dstBlend, previousDstBlend);
    updatePipelineStateField(lineWidth, previousLineWidth);
    setViewportState(previousViewportX, previousViewportY,
                     previousViewportWidth, previousViewportHeight);
}

void Window::endRunLoop() {
    if (!this->runLoopInitialized) {
        return;
    }
    this->waitForRendering();
    this->activeCommandBuffer = nullptr;
    this->runLoopRenderPass = nullptr;
    if (this->modeScreenTarget) {
        auto *target = this->modeScreenTarget.get();
        if (this->currentRenderTarget == target) {
            this->currentRenderTarget = nullptr;
        }
        this->preferenceRenderables.erase(
            std::remove(this->preferenceRenderables.begin(),
                        this->preferenceRenderables.end(), target),
            this->preferenceRenderables.end());
        this->modeScreenTarget.reset();
    }
    this->runLoopWindowID = 0;
    this->runLoopInitialized = false;
}

void Window::enableOfflineRendering(const std::string &folder, unsigned fps,
                                    unsigned frameCount, unsigned samplesPerPixel) {
    if (runLoopInitialized || folder.empty() || !fps || !samplesPerPixel ||
        samplesPerPixel > 1048576)
        throw std::invalid_argument("Offline rendering requires a folder, positive FPS and 1-1048576 samples before run()");
#ifndef VULKAN
    throw std::runtime_error("Offline Photon export requires Vulkan");
#else
    std::filesystem::create_directories(folder);
    offlineFolder = folder;
    offlineSamples = samplesPerPixel;
    offlineLimit = frameCount;
    offlineWritten = 0;
    captureFrameRate = fps;
    showHostWindow = false;
#endif
}

bool Window::renderOfflineFrame(RenderTarget &target) {
#ifdef VULKAN
    auto &commands = activeCommandBuffer;
    auto image = target.texture.texture;
    if (!image || (image->format != opal::TextureFormat::Rgba16F &&
                   image->format != opal::TextureFormat::Rgba32F))
        throw std::runtime_error("Offline rendering needs an HDR scene target");
    auto number = std::to_string(offlineWritten);
    number.insert(0, 6 - std::min<size_t>(6, number.size()), '0');
    const auto file = std::filesystem::path(offlineFolder) / ("frame_" + number + ".bmp");
    if (std::filesystem::exists(file))
        throw std::runtime_error("Output already exists: " + file.string());
    const int w = image->width, h = image->height;
    pathTracer->resizeOutput(w, h);
    pathTracer->reconstructed.reset();
    pathTracer->configure(offlineSamples, pathTracer->maxBounces,
                          pathTracer->denoisingEnabled, 1, pathTracer->featureFlags, true);
    pathTracer->resetAccumulation();
    while (pathTracer->accumulatedSamples < int(offlineSamples)) {
        const int before = pathTracer->accumulatedSamples;
        if (!pathTracer->render(commands, image, target.brightTexture.texture))
            throw std::runtime_error("Photon export failed: " + getPathTracingError());
        commands->commit();
        commands->waitForSubmittedWork();
        if (pathTracer->accumulatedSamples <= before)
            throw std::runtime_error("Photon accumulation restarted during an offline frame");
        if (pathTracer->accumulatedSamples < int(offlineSamples))
            commands->start();
    }
    const size_t count = size_t(w) * h;
    std::vector<float> hdr(count * 4);
    image->readData(hdr.data());
    std::vector<unsigned char> rgb(count * 3);
    std::vector<ColorCorrectionParameters> grades;
    for (const auto &effect : target.effects) {
        if (const auto *grade = dynamic_cast<const ColorCorrection *>(effect.get())) {
            auto params = grade->params;
            params.exposure = std::exp2(params.exposure);
            grades.push_back(params);
        }
    }
    for (size_t i = 0; i < count; ++i) {
        glm::vec3 color(hdr[4*i], hdr[4*i+1], hdr[4*i+2]);
        for (int c = 0; c < 3; ++c)
            if (!std::isfinite(color[c]))
                color[c] = 0.f;
        for (const auto &grade : grades) {
            color = (color * grade.exposure - .5f) * grade.contrast + .5f;
            color += glm::vec3(grade.temperature, grade.tint, 0.f) * .05f;
            const float luminance = glm::dot(color, glm::vec3(.2126f, .7152f, .0722f));
            color = glm::max(glm::mix(glm::vec3(luminance), color, grade.saturation),
                             glm::vec3(0.f));
        }
        const glm::mat3 inset(.842479f, .042328f, .042376f,
                              .078434f, .878469f, .078434f,
                              .079224f, .079166f, .879143f);
        const glm::mat3 outset(1.196879f, -.052897f, -.052972f,
                               -.098021f, 1.151903f, -.098043f,
                               -.09903f, -.098961f, 1.151074f);
        color = inset * glm::max(color, glm::vec3(0.f));
        const auto x = glm::clamp((glm::log2(glm::max(color, glm::vec3(1e-10f))) +
                                   12.47393f) / 16.5f, 0.f, 1.f);
        const auto x2 = x * x;
        const auto x4 = x2 * x2;
        color = outset * (15.5f*x4*x2 - 40.14f*x4*x + 31.96f*x4 -
                          6.868f*x2*x + .4298f*x2 + .1191f*x - .00232f);
        for (int c = 0; c < 3; ++c)
            rgb[i * 3 + c] = std::lround(255.f * std::clamp(color[c], 0.f, 1.f));
    }
    auto surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB24, rgb.data(), w * 3);
    const bool saved = surface && SDL_SaveBMP(surface, file.string().c_str());
    SDL_DestroySurface(surface);
    if (!saved)
        throw std::runtime_error("Failed to save " + file.string() + ": " + SDL_GetError());
    ++offlineWritten;
    std::cout << "Photon frame " << offlineWritten;
    if (offlineLimit)
        std::cout << "/" << offlineLimit << " (" << 100.0 * offlineWritten / offlineLimit << "%)";
    std::cout << " at " << captureFrameRate << " FPS, " << offlineSamples << " spp" << std::endl;
    firstFrame = false;
    return !shouldClose && (!offlineLimit || offlineWritten < offlineLimit);
#else
    return false;
#endif
}

void Window::run() {
    if (!usePathTracing && !usesDeferred) {
        useDeferredRendering();
    }
    while (this->stepFrame()) {
    }
    this->endRunLoop();
}

void Window::addObject(Renderable *obj) {
    if (obj == nullptr) {
        return;
    }

    const bool inRenderables =
        std::ranges::find(this->renderables, obj) != this->renderables.end();
    const bool inPending = std::ranges::find(this->pendingObjects, obj) !=
                           this->pendingObjects.end();
    const bool inInitializedPending =
        std::ranges::find(this->pendingInitializedObjects, obj) !=
        this->pendingInitializedObjects.end();
    if (inRenderables || inPending || inInitializedPending) {
        return;
    }

    if (this->physicsWorld != nullptr) {
        this->pendingObjects.push_back(obj);
    } else {
        this->renderables.push_back(obj);
        if (obj->renderLateForward) {
            this->addLateForwardObject(obj);
        }
    }
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
}

void Window::addInitializedObject(Renderable *obj) {
    if (obj == nullptr) {
        return;
    }
    const bool inRenderables =
        std::ranges::find(this->renderables, obj) != this->renderables.end();
    const bool inPending = std::ranges::find(this->pendingObjects, obj) !=
                           this->pendingObjects.end();
    const bool inInitializedPending =
        std::ranges::find(this->pendingInitializedObjects, obj) !=
        this->pendingInitializedObjects.end();
    if (inRenderables || inPending || inInitializedPending) {
        return;
    }
    this->pendingRemovals.erase(std::remove(this->pendingRemovals.begin(),
                                            this->pendingRemovals.end(), obj),
                                this->pendingRemovals.end());
    if (this->physicsWorld != nullptr) {
        this->pendingInitializedObjects.push_back(obj);
    } else {
        this->renderables.push_back(obj);
        if (obj->renderLateForward) {
            this->addLateForwardObject(obj);
        }
    }
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
}

void Window::removeObject(Renderable *obj) { removeObjectInternal(obj, true); }

void Window::removeObjectFromRendering(Renderable *obj) {
    removeObjectInternal(obj, false);
}

void Window::removeObjectInternal(Renderable *obj, bool clearEditorState) {
    if (obj == nullptr) {
        return;
    }
    obj->onRemovedFromWorld();
    auto *gameObject = dynamic_cast<GameObject *>(obj);
    if (clearEditorState && gameObject != nullptr) {
        setEditorObjectParent(gameObject, nullptr);
        auto childrenIt = editorObjectChildren.find(gameObject);
        if (childrenIt != editorObjectChildren.end()) {
            for (GameObject *child : childrenIt->second) {
                editorObjectParents.erase(child);
            }
            editorObjectChildren.erase(childrenIt);
        }
    }
    if (clearEditorState && selectedEditorObject == gameObject) {
        selectedEditorObject = nullptr;
        editorDragging = false;
        editorActiveGizmoAxis = 0;
    }

    const auto pendingObject = std::find(this->pendingObjects.begin(),
                                         this->pendingObjects.end(), obj);
    const bool wasPending = pendingObject != this->pendingObjects.end();
    if (wasPending) {
        this->pendingObjects.erase(pendingObject);
    }
    const auto pendingInitializedObject =
        std::find(this->pendingInitializedObjects.begin(),
                  this->pendingInitializedObjects.end(), obj);
    const bool wasInitializedPending =
        pendingInitializedObject != this->pendingInitializedObjects.end();
    if (wasInitializedPending) {
        this->pendingInitializedObjects.erase(pendingInitializedObject);
    }

    this->lateForwardRenderables.erase(
        std::remove(this->lateForwardRenderables.begin(),
                    this->lateForwardRenderables.end(), obj),
        this->lateForwardRenderables.end());
    this->preferenceRenderables.erase(
        std::remove(this->preferenceRenderables.begin(),
                    this->preferenceRenderables.end(), obj),
        this->preferenceRenderables.end());
    this->firstRenderables.erase(std::remove(this->firstRenderables.begin(),
                                             this->firstRenderables.end(), obj),
                                 this->firstRenderables.end());
    this->uiRenderables.erase(std::remove(this->uiRenderables.begin(),
                                          this->uiRenderables.end(), obj),
                              this->uiRenderables.end());
    if (auto *fluid = dynamic_cast<Fluid *>(obj)) {
        this->lateFluids.erase(std::remove(this->lateFluids.begin(),
                                           this->lateFluids.end(), fluid),
                               this->lateFluids.end());
    }

    if (this->physicsWorld != nullptr && !wasPending &&
        !wasInitializedPending) {
        if (std::find(this->pendingRemovals.begin(),
                      this->pendingRemovals.end(),
                      obj) == this->pendingRemovals.end()) {
            this->pendingRemovals.push_back(obj);
        }
    } else {
        this->renderables.erase(std::remove(this->renderables.begin(),
                                            this->renderables.end(), obj),
                                this->renderables.end());
    }
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
}

void Window::addLateForwardObject(Renderable *object) {
    if (object == nullptr) {
        return;
    }

    this->pendingRemovals.erase(std::remove(this->pendingRemovals.begin(),
                                            this->pendingRemovals.end(),
                                            object),
                                this->pendingRemovals.end());

    if (std::ranges::find(lateForwardRenderables, object) ==
        lateForwardRenderables.end()) {
        lateForwardRenderables.push_back(object);
        const bool inRenderables =
            std::ranges::find(this->renderables, object) !=
            this->renderables.end();
        const bool inPending =
            std::ranges::find(this->pendingObjects, object) !=
            this->pendingObjects.end();
        if (this->physicsWorld != nullptr && !inRenderables && !inPending) {
            object->initialize();
        }
    }

    if (auto *fluid = dynamic_cast<Fluid *>(object)) {
        if (std::ranges::find(lateFluids, fluid) == lateFluids.end()) {
            lateFluids.push_back(fluid);
        }
    }
}

void Window::addPreferencedObject(Renderable *obj) {
    if (obj == nullptr) {
        return;
    }
    if (std::ranges::find(this->preferenceRenderables, obj) !=
        this->preferenceRenderables.end()) {
        return;
    }
    this->preferenceRenderables.push_back(obj);
    const bool inRenderables =
        std::ranges::find(this->renderables, obj) != this->renderables.end();
    const bool inPending = std::ranges::find(this->pendingObjects, obj) !=
                           this->pendingObjects.end();
    if (this->physicsWorld != nullptr && !inRenderables && !inPending) {
        obj->initialize();
    }
}

void Window::removePreferencedObject(Renderable *obj) {
    this->preferenceRenderables.erase(
        std::remove(this->preferenceRenderables.begin(),
                    this->preferenceRenderables.end(), obj),
        this->preferenceRenderables.end());
}

void Window::addPreludeObject(Renderable *obj) {
    if (obj == nullptr) {
        return;
    }
    if (std::ranges::find(this->firstRenderables, obj) !=
        this->firstRenderables.end()) {
        return;
    }
    this->firstRenderables.push_back(obj);
    const bool inRenderables =
        std::ranges::find(this->renderables, obj) != this->renderables.end();
    const bool inPending = std::ranges::find(this->pendingObjects, obj) !=
                           this->pendingObjects.end();
    if (this->physicsWorld != nullptr && !inRenderables && !inPending) {
        obj->initialize();
    }
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
}

void Window::removePreludeObject(Renderable *obj) {
    this->firstRenderables.erase(std::remove(this->firstRenderables.begin(),
                                             this->firstRenderables.end(), obj),
                                 this->firstRenderables.end());
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
}

void Window::addUIObject(Renderable *obj) {
    if (obj == nullptr) {
        return;
    }
    if (std::ranges::find(this->uiRenderables, obj) !=
        this->uiRenderables.end()) {
        return;
    }
    this->uiRenderables.push_back(obj);
    const bool inRenderables =
        std::ranges::find(this->renderables, obj) != this->renderables.end();
    const bool inPending = std::ranges::find(this->pendingObjects, obj) !=
                           this->pendingObjects.end();
    if (this->physicsWorld != nullptr && !inRenderables && !inPending) {
        obj->initialize();
    }
}

void Window::setLogOutput(bool showLogs, bool showWarnings, bool showErrors) {
    Logger::getInstance().setConsoleFilter(showLogs, showWarnings, showErrors);
}

void Window::close() { this->shouldClose = true; }

void Window::setCamera(Camera *newCamera) { this->camera = newCamera; }

void Window::waitForRendering() {
#ifdef VULKAN
    if (activeCommandBuffer != nullptr) {
        activeCommandBuffer->waitForSubmittedWork();
    }
#endif
}

void Window::applyScene(Scene *scene) {
    atlas_log("Setting active scene");
    this->pendingScene = nullptr;
    this->hasPendingSceneChange = false;

#ifndef BEZEL_NATIVE
    for (auto &[bodyId, body] : bezel_jolt::bodyIdToRigidbodyMap) {
        (void)bodyId;
        if (body != nullptr) {
            body->id.joltId = bezel::INVALID_JOLT_ID;
        }
    }
    bezel_jolt::bodyIdToRigidbodyMap.clear();
#endif

    if (this->physicsWorld != nullptr) {
        this->physicsWorld = std::make_shared<bezel::PhysicsWorld>();
        this->physicsWorld->init();
        this->physicsWorld->setGravity({0.0f, -this->gravity, 0.0f});
    }

    this->pendingRemovals.clear();
    this->renderables.clear();
    this->pendingObjects.clear();
    this->pendingInitializedObjects.clear();
    this->preferenceRenderables.clear();
    this->currentRenderTarget = nullptr;
    this->modeScreenTarget.reset();
    this->firstRenderables.clear();
    this->uiRenderables.clear();
    this->lateForwardRenderables.clear();
    this->lateFluids.clear();
    this->renderTargets.clear();
    this->screenRenderTarget.reset();
    this->gBuffer = nullptr;
    this->ssaoBuffer = nullptr;
    this->ssaoBlurBuffer = nullptr;
    this->volumetricBuffer = nullptr;
    this->lightBuffer = nullptr;
    this->ssrFramebuffer = nullptr;
    this->bloomBuffer = nullptr;
    this->currentScene = scene;
    this->firstFrame = true;
    this->deltaTime = 0.0f;
    this->frameTime = 0.0f;
    this->framesPerSecond = 0.0f;

    if (scene != nullptr) {
        scene->initialize(*this);
    }
    this->shadowMapsDirty = true;
    this->shadowUpdateCooldown = 0.0f;
    this->lastShadowCameraPosition.reset();
    this->lastShadowCameraDirection.reset();
    this->cachedDirectionalLightDirections.clear();
    this->cachedPointLightPositions.clear();
    this->cachedSpotlightPositions.clear();
    this->cachedSpotlightDirections.clear();
    this->cachedAreaLightPositions.clear();
    this->cachedAreaLightNormals.clear();
    this->cachedAreaLightProperties.clear();
    this->lastShadowCasterSignature = 0;
    this->hasShadowCasterSignature = false;
    this->ssaoMapsDirty = true;
    this->ssaoUpdateCooldown = 0.0f;
    this->lastSSAOCameraPosition.reset();
    this->lastSSAOCameraDirection.reset();
    this->selectedEditorObject = nullptr;
    this->editorDragging = false;
}

void Window::setScene(Scene *scene) {
    if (!this->hasPendingSceneChange && scene == this->currentScene) {
        return;
    }
    if (this->hasPendingSceneChange) {
        return;
    }
    if (this->physicsWorld != nullptr) {
        this->pendingScene = scene;
        this->hasPendingSceneChange = true;
        return;
    }
    this->applyScene(scene);
}

#ifdef VULKAN
void Window::reconstructDeferred(opal::CommandBuffer &commands, RenderTarget &target) {
    auto &r = reconstruction;
    const int w = target.getWidth(), h = target.getHeight();
    int dw = 0, dh = 0;
    queryDrawableSizeInPixels(&dw, &dh);
    if (dw < w || dh < h || !target.depthTexture.texture) {
        deferredUpscaler = opal::Reconstruction::None;
        return;
    }
    if (!r.pipeline) {
        r.program.computeShader = ComputeShader::fromDefaultShader(AtlasComputeShader::CameraReprojection);
        r.program.computeShader.compile();
        r.program.compile();
        r.pipeline = opal::Pipeline::create();
        r.pipeline->setShaderProgram(r.program.shader);
        r.pipeline->setComputeThreadgroupSize(8, 8, 1);
        r.pipeline->build();
    }
    if (!r.depth || r.depth->width != w || r.depth->height != h ||
        r.output->width != dw || r.output->height != dh) {
        r.depth = opal::Texture::create(opal::TextureType::Texture2D, opal::TextureFormat::Red16F,
                                        w, h, opal::TextureDataFormat::Red);
        r.motion = opal::Texture::create(opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, w, h);
        r.output = opal::Texture::create(opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F, dw, dh);
        deferredUpscaler = opal::Reconstruction::None;
    }
    const auto current = calculateProjectionMatrix() * camera->calculateViewMatrix();
    const bool reset = deferredUpscaler == opal::Reconstruction::None;
    const glm::mat4 transform = reset ? glm::mat4(1.f) : r.previous * glm::inverse(current);
    commands.bindPipeline(r.pipeline);
    r.pipeline->bindTexture("sceneDepth", target.depthTexture.texture, 0);
    r.pipeline->bindTexture("invertedDepth", r.depth, 1);
    r.pipeline->bindTexture("motion", r.motion, 2);
    r.pipeline->setUniformMat4f("camera.currentToPrevious", transform);
    r.pipeline->setUniform2f("camera.jitter", r.jitter.x, r.jitter.y);
    commands.dispatch(w, h, 1);
    commands.computeBarrier();
    deferredUpscaler = r.scaler.dispatch(commands, {
        target.texture.texture.get(), r.depth.get(), r.motion.get(), r.output.get(),
        r.jitter.x, r.jitter.y, camera->nearClip, camera->farClip,
        glm::radians(camera->fov), getDeltaTime() * 1000.f, reset, dlssEnabled});
    commands.computeBarrier();
    if (deferredUpscaler != opal::Reconstruction::None)
        target.presentationColor = r.output;
    r.previous = current;
}
#endif

glm::mat4 Window::calculateProjectionMatrix() {
    glm::mat4 projection;
    if (!this->camera->useOrthographic) {
        int fbWidth, fbHeight;
        this->queryDrawableSizeInPixels(&fbWidth, &fbHeight);

        float aspectRatio =
            static_cast<float>(fbWidth) / static_cast<float>(fbHeight);
        projection = glm::perspective(glm::radians(camera->fov), aspectRatio,
                                      camera->nearClip, camera->farClip);
#ifdef VULKAN
        projection[2][0] += reconstruction.projectionOffset.x;
        projection[2][1] += reconstruction.projectionOffset.y;
#endif
    } else {
        float orthoSize = this->camera->orthographicSize;
        int fbWidth, fbHeight;
        this->queryDrawableSizeInPixels(&fbWidth, &fbHeight);
        float aspectRatio =
            static_cast<float>(fbWidth) / static_cast<float>(fbHeight);
        projection = glm::ortho(-orthoSize * aspectRatio,
                                orthoSize * aspectRatio, -orthoSize, orthoSize,
                                camera->nearClip, camera->farClip);
    }

    return projection;
}

void Window::setFullscreen(bool enable) {
    atlas_log(enable ? "Switching to fullscreen mode"
                     : "Switching to windowed mode");
    SDL_Window *window = this->windowRef;
    if (enable) {
        SDL_DisplayID displayID = SDL_GetPrimaryDisplay();
        const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(displayID);
        if (mode != nullptr) {
            SDL_SetWindowFullscreenMode(window, mode);
        }
        SDL_SetWindowFullscreen(window, true);
    } else {
        SDL_SetWindowFullscreen(window, false);
        SDL_SetWindowSize(window, this->width, this->height);
        SDL_SetWindowPosition(window, 100, 100);
    }
}

void Window::setFullscreen(Monitor &monitor) {
    SDL_Window *window = this->windowRef;
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(monitor.monitorRef);
    auto [posX, posY] = monitor.getPosition();
    SDL_SetWindowPosition(window, posX, posY);
    if (mode != nullptr) {
        SDL_SetWindowFullscreenMode(window, mode);
    }
    SDL_SetWindowFullscreen(window, true);
}

void Window::setWindowed(const WindowConfiguration &config) {
    SDL_Window *window = this->windowRef;
    int windowWidth = config.width;
    int windowHeight = config.height;
    this->captureFrameRate = config.captureFrameRate;
    this->renderScale = std::clamp(config.renderScale, 0.25f, 1.0f);
    this->ssaoRenderScale = std::clamp(config.ssaoScale, 0.25f, 1.0f);
    this->useMultisampling = config.multisampling;
    this->setEditorControlsEnabled(config.editorControls);
    this->metalUpscalingRatio = this->renderScale;
    int posX = config.posX != WINDOW_CENTERED ? config.posX : 100;
    int posY = config.posY != WINDOW_CENTERED ? config.posY : 100;
    SDL_SetWindowFullscreen(window, false);
    SDL_SetWindowSize(window, windowWidth, windowHeight);
    SDL_SetWindowPosition(window, posX, posY);
    this->shadowMapsDirty = true;
    this->ssaoMapsDirty = true;
}

void Window::useMetalUpscaling(float ratio) {
    float clampedRatio = std::clamp(ratio, 0.25f, 1.0f);
#ifdef METAL
    this->metalUpscalingEnabled = clampedRatio < 1.0f;
    this->metalUpscalingRatio = clampedRatio;
    this->renderScale = clampedRatio;
#else
    this->metalUpscalingEnabled = false;
    this->metalUpscalingRatio = 1.0f;
    this->renderScale = std::clamp(clampedRatio, 0.5f, 1.0f);
#endif
    this->shadowMapsDirty = true;
    this->ssaoMapsDirty = true;
}

std::vector<Monitor> Window::enumerateMonitors() {
    int count = 0;
    SDL_DisplayID *monitors = SDL_GetDisplays(&count);
    std::vector<Monitor> monitorList;
    monitorList.reserve(std::max(count, 0));
    for (int i = 0; monitors != nullptr && i < count; ++i) {
        bool isPrimary = (monitors[i] == SDL_GetPrimaryDisplay());
        monitorList.emplace_back(monitors[i], i, isPrimary);
    }
    SDL_free(monitors);
    return monitorList;
}

Window::~Window() {
    ShaderProgram::releaseDeviceCaches(device.get());
    if (audioEngine != nullptr) {
        audioEngine->shutdown();
        audioEngine.reset();
    }
    this->pingpongFramebuffers.at(0) = nullptr;
    this->pingpongFramebuffers.at(1) = nullptr;
    this->pingpongTextures.at(1) = nullptr;
    this->pingpongTextures.at(1) = nullptr;
    this->pingpongWidth = 0;
    this->pingpongHeight = 0;
    closeAllInputDeviceHandles();
    if (Window::mainWindow == this) {
        Window::mainWindow = nullptr;
    }
}

Monitor::Monitor(CoreMonitorReference ref, int id, bool isPrimary)
    : monitorID(id), primary(isPrimary), monitorRef(ref) {}

std::vector<VideoMode> Monitor::queryVideoModes() const {
    int count = 0;
    SDL_DisplayMode **modes =
        SDL_GetFullscreenDisplayModes(this->monitorRef, &count);
    std::vector<VideoMode> videoModes;
    videoModes.reserve(std::max(count, 0));
    for (int i = 0; modes != nullptr && i < count; ++i) {
        videoModes.push_back({.width = modes[i]->w,
                              .height = modes[i]->h,
                              .refreshRate = static_cast<int>(
                                  std::lround(modes[i]->refresh_rate))});
    }
    SDL_free(modes);
    return videoModes;
}

VideoMode Monitor::getCurrentVideoMode() const {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(this->monitorRef);
    if (mode == nullptr) {
        return {};
    }
    return {.width = mode->w,
            .height = mode->h,
            .refreshRate = static_cast<int>(std::lround(mode->refresh_rate))};
}

std::tuple<int, int> Monitor::getPhysicalSize() const { return {0, 0}; }

std::tuple<int, int> Monitor::getPosition() const {
    SDL_Rect rect{};
    if (!SDL_GetDisplayBounds(this->monitorRef, &rect)) {
        return {0, 0};
    }
    return {rect.x, rect.y};
}

std::tuple<float, float> Monitor::getContentScale() const {
    float scale = SDL_GetDisplayContentScale(this->monitorRef);
    if (scale <= 0.0f) {
        scale = 1.0f;
    }
    return {scale, scale};
}

std::string Monitor::getName() const {
    const char *name = SDL_GetDisplayName(this->monitorRef);
    return name != nullptr ? std::string(name) : std::string();
}

float Window::getTime() {
    if (isOfflineRendering())
        return static_cast<float>(offlineWritten) / captureFrameRate;
    return captureFrameRate ? static_cast<float>(currentFrame) / captureFrameRate : atlasGetTimeSeconds();
}

bool Window::isKeyActive(Key key) {
    int keyCount = 0;
    const bool *state = SDL_GetKeyboardState(&keyCount);
    const int scancode = static_cast<int>(key);
    const bool editorActive =
        scancode >= 0 &&
        scancode < static_cast<int>(editorRuntimeKeysActive.size()) &&
        editorRuntimeKeysActive[static_cast<std::size_t>(scancode)];
    return editorActive || (state != nullptr && scancode >= 0 &&
                            scancode < keyCount && state[scancode]);
}

bool Window::isKeyPressed(Key key) {
    const int scancode = static_cast<int>(key);
    return scancode >= 0 &&
           scancode < static_cast<int>(this->keysPressedThisFrame.size()) &&
           this->keysPressedThisFrame[scancode];
}

bool Window::isMouseButtonActive(MouseButton button) {
    const SDL_MouseButtonFlags state = SDL_GetMouseState(nullptr, nullptr);
    const int index = static_cast<int>(button);
    const bool editorActive =
        index >= 0 &&
        index < static_cast<int>(editorRuntimeMouseButtonsActive.size()) &&
        editorRuntimeMouseButtonsActive[static_cast<std::size_t>(index)];
    return editorActive || (state & SDL_BUTTON_MASK(index)) != 0;
}

bool Window::isMouseButtonPressed(MouseButton button) {
    const int index = static_cast<int>(button);
    return index >= 0 &&
           index <
               static_cast<int>(this->mouseButtonsPressedThisFrame.size()) &&
           this->mouseButtonsPressedThisFrame[static_cast<std::size_t>(index)];
}

void Window::startTextInput() {
    if (SDL_StartTextInput(this->windowRef)) {
        this->textInputActive = true;
    } else {
        this->textInputActive = SDL_TextInputActive(this->windowRef);
    }
}

void Window::stopTextInput() {
    if (SDL_StopTextInput(this->windowRef)) {
        this->textInputActive = false;
    } else {
        this->textInputActive = SDL_TextInputActive(this->windowRef);
    }
}

void Window::releaseMouse() {
    SDL_SetWindowRelativeMouseMode(this->windowRef, false);
    SDL_SetWindowMouseGrab(this->windowRef, false);
    SDL_ShowCursor();
}

void Window::captureMouse() {
    SDL_SetWindowMouseGrab(this->windowRef, true);
    SDL_SetWindowRelativeMouseMode(this->windowRef, true);
    SDL_HideCursor();
}

void Window::addRenderTarget(RenderTarget *target) {
    if (target != nullptr &&
        std::find(this->renderTargets.begin(), this->renderTargets.end(),
                  target) == this->renderTargets.end()) {
        this->renderTargets.push_back(target);
    }
}

void Window::removeRenderTarget(RenderTarget *target) {
    this->renderTargets.erase(std::remove(this->renderTargets.begin(),
                                          this->renderTargets.end(), target),
                              this->renderTargets.end());
    if (this->currentRenderTarget == target) {
        this->currentRenderTarget = nullptr;
    }
}

void Window::setHostWindowVisible(bool visible) {
    this->showHostWindow = visible;
    if (this->windowRef == nullptr) {
        return;
    }
    if (visible) {
        SDL_ShowWindow(this->windowRef);
    } else {
        SDL_HideWindow(this->windowRef);
    }
}

void Window::setDefaultFramebufferRenderingEnabled(bool enabled) {
    this->renderDefaultFramebuffer = enabled;
}

void Window::renderLightsToShadowMaps(
    std::shared_ptr<opal::CommandBuffer> commandBuffer) {
    if (this->currentScene == nullptr || this->usePathTracing) {
        return;
    }

    if (commandBuffer == nullptr) {
        commandBuffer = this->activeCommandBuffer;
    }
    if (commandBuffer == nullptr) {
        return;
    }

    const auto renderCaster = [&](Renderable *caster) {
        if (auto *mesh = dynamic_cast<CoreObject *>(caster);
            mesh && (typeid(*mesh) == typeid(CoreObject) || typeid(*mesh) == typeid(ModelMesh)))
            mesh->renderUsingProgram(getDeltaTime(), commandBuffer, false, mesh->shaderProgram, true);
        else
            caster->render(getDeltaTime(), commandBuffer, false);
    };

    const auto hasShadows = [](const auto &lights) {
        return std::any_of(lights.begin(), lights.end(), [](const auto *light) {
            return light != nullptr && light->doesCastShadows &&
                   light->shadowRenderTarget != nullptr;
        });
    };
    auto directionalLights = currentScene->directionalLights;
    if (directionalLights.empty() && currentScene->atmosphere.isEnabled() &&
        currentScene->isAtmosphereGlobalLightEnabled()) {
        if (auto *sun = currentScene->atmosphere.getGlobalLight()) {
            directionalLights.push_back(sun);
        }
    }
    const bool needsDepth = hasShadows(directionalLights) ||
                            hasShadows(currentScene->spotlights) ||
                            hasShadows(currentScene->areaLights);
    const bool needsPointDepth = hasShadows(currentScene->pointLights);
    if (!needsDepth && !needsPointDepth)
        return;
    if (needsDepth && depthProgram.shader == nullptr)
        depthProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Depth, AtlasFragmentShader::Empty);
    if (needsPointDepth && pointDepthProgram.shader == nullptr)
        pointDepthProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::PointLightShadowNoGeom,
            AtlasFragmentShader::PointLightShadowNoGeom);

    this->shadowUpdateCooldown =
        std::max(0.0f, this->shadowUpdateCooldown - this->deltaTime);
    if (this->shadowUpdateCooldown > 0.0f) {
        return;
    }

    bool lightsChanged = false;
    const float positionThreshold = 0.1f;
    const float directionThreshold = 0.02f;

    if (this->cachedDirectionalLightDirections.size() !=
        directionalLights.size()) {
        lightsChanged = true;
    } else {
        for (size_t i = 0; i < directionalLights.size(); ++i) {
            if (directionalLights.at(i) == nullptr) {
                if (glm::length(this->cachedDirectionalLightDirections.at(i)) >
                    directionThreshold) {
                    lightsChanged = true;
                    break;
                }
                continue;
            }
            glm::vec3 dir = directionalLights.at(i)->direction.toGlm();
            if (glm::length(dir - this->cachedDirectionalLightDirections.at(
                                      i)) > directionThreshold) {
                lightsChanged = true;
                break;
            }
        }
    }

    const auto &pointLights = this->currentScene->pointLights;
    if (!lightsChanged) {
        if (this->cachedPointLightPositions.size() != pointLights.size()) {
            lightsChanged = true;
        } else {
            for (size_t i = 0; i < pointLights.size(); ++i) {
                if (pointLights.at(i) == nullptr) {
                    if (glm::length(this->cachedPointLightPositions.at(i)) >
                        positionThreshold) {
                        lightsChanged = true;
                        break;
                    }
                    continue;
                }
                glm::vec3 pos = pointLights.at(i)->position.toGlm();
                if (glm::length(pos - this->cachedPointLightPositions.at(i)) >
                    positionThreshold) {
                    lightsChanged = true;
                    break;
                }
            }
        }
    }

    const auto &spotLights = this->currentScene->spotlights;
    if (!lightsChanged) {
        if (this->cachedSpotlightPositions.size() != spotLights.size() ||
            this->cachedSpotlightDirections.size() != spotLights.size()) {
            lightsChanged = true;
        } else {
            for (size_t i = 0; i < spotLights.size(); ++i) {
                if (spotLights.at(i) == nullptr) {
                    bool cachedPosNonZero =
                        glm::length(this->cachedSpotlightPositions.at(i)) >
                        positionThreshold;
                    bool cachedDirNonZero =
                        glm::length(this->cachedSpotlightDirections.at(i)) >
                        directionThreshold;
                    if (cachedPosNonZero || cachedDirNonZero) {
                        lightsChanged = true;
                        break;
                    }
                    continue;
                }
                glm::vec3 pos = spotLights.at(i)->position.toGlm();
                glm::vec3 dir = spotLights.at(i)->direction.toGlm();
                if (glm::length(pos - this->cachedSpotlightPositions.at(i)) >
                        positionThreshold ||
                    glm::length(dir - this->cachedSpotlightDirections.at(i)) >
                        directionThreshold) {
                    lightsChanged = true;
                    break;
                }
            }
        }
    }

    const auto &areaLights = this->currentScene->areaLights;
    if (!lightsChanged) {
        if (this->cachedAreaLightPositions.size() != areaLights.size() ||
            this->cachedAreaLightNormals.size() != areaLights.size() ||
            this->cachedAreaLightProperties.size() != areaLights.size()) {
            lightsChanged = true;
        } else {
            for (size_t i = 0; i < areaLights.size(); ++i) {
                if (areaLights.at(i) == nullptr) {
                    bool cachedPosNonZero =
                        glm::length(this->cachedAreaLightPositions.at(i)) >
                        positionThreshold;
                    bool cachedNormalNonZero =
                        glm::length(this->cachedAreaLightNormals.at(i)) >
                        directionThreshold;
                    bool cachedPropsNonZero =
                        glm::length(this->cachedAreaLightProperties.at(i)) >
                        0.01f;
                    if (cachedPosNonZero || cachedNormalNonZero ||
                        cachedPropsNonZero) {
                        lightsChanged = true;
                        break;
                    }
                    continue;
                }

                glm::vec3 pos = areaLights.at(i)->position.toGlm();
                glm::vec3 normal = areaLights.at(i)->getNormal().toGlm();
                if (glm::length(normal) < 1e-6f) {
                    normal = glm::vec3(0.0f, 1.0f, 0.0f);
                } else {
                    normal = glm::normalize(normal);
                }
                glm::vec4 props(
                    static_cast<float>(areaLights.at(i)->size.width),
                    static_cast<float>(areaLights.at(i)->size.height),
                    areaLights.at(i)->range, areaLights.at(i)->angle);
                if (glm::length(pos - this->cachedAreaLightPositions.at(i)) >
                        positionThreshold ||
                    glm::length(normal - this->cachedAreaLightNormals.at(i)) >
                        directionThreshold ||
                    glm::length(props - this->cachedAreaLightProperties.at(i)) >
                        0.01f) {
                    lightsChanged = true;
                    break;
                }
            }
        }
    }

    const std::vector<Renderable *> shadowCasters =
        collectShadowCasters(this->firstRenderables, this->renderables,
                             this->lateForwardRenderables, camera);
    const std::size_t shadowCasterSignature =
        computeShadowCasterSignature(shadowCasters);
    const bool castersMoved =
        !this->hasShadowCasterSignature ||
        this->lastShadowCasterSignature != shadowCasterSignature;

    const bool cascaded = camera && hasShadows(directionalLights);
    auto cameraProjection = cascaded ? calculateProjectionMatrix() : glm::mat4(0.0f);
#ifdef VULKAN
    if (cascaded && !camera->useOrthographic) {
        cameraProjection[2][0] -= reconstruction.projectionOffset.x;
        cameraProjection[2][1] -= reconstruction.projectionOffset.y;
    }
#endif
    auto stableProjection = cameraProjection;
    stableProjection[2][0] = 0.0f;
    stableProjection[2][1] = 0.0f;
    const auto cameraDirection = camera
        ? Normal3d::fromGlm(glm::normalize(camera->target.toGlm() - camera->position.toGlm()))
        : Normal3d{};
    const bool shadowCameraChanged = cascaded &&
        (!lastShadowCameraPosition || !lastShadowCameraDirection ||
         glm::distance(lastShadowCameraPosition->toGlm(), camera->position.toGlm()) > 0.1f ||
         glm::distance(lastShadowCameraDirection->toGlm(), cameraDirection.toGlm()) > 0.005f ||
         lastDirectionalShadowProjection != stableProjection);
    if (lightsChanged || castersMoved || shadowCameraChanged) {
        this->shadowMapsDirty = true;
    }

    if (!this->shadowMapsDirty) {
        return;
    }

    this->shadowMapsDirty = false;
    this->shadowUpdateCooldown = this->shadowUpdateInterval;

    bool renderedShadows = false;

    std::vector<std::shared_ptr<opal::Pipeline>> originalPipelines;
    originalPipelines.reserve(shadowCasters.size());
    for (auto *obj : shadowCasters) {
        if (obj->getPipeline() != std::nullopt) {
            originalPipelines.push_back(obj->getPipeline().value());
        } else {
            originalPipelines.push_back(opal::Pipeline::create());
        }
    }

    const auto worldFromCameraClip = cascaded
        ? glm::inverse(stableProjection * camera->calculateViewMatrix()) : glm::mat4(1.0f);
    std::array<glm::vec3, 4> cameraNearCorners{}, cameraFarCorners{};
    if (cascaded) {
        for (int corner = 0; corner < 4; ++corner) {
            const float x = corner & 1 ? 1.0f : -1.0f;
            const float y = corner & 2 ? 1.0f : -1.0f;
#ifdef GLM_FORCE_DEPTH_ZERO_TO_ONE
            constexpr float nearZ = 0.0f;
#else
            constexpr float nearZ = -1.0f;
#endif
            const auto nearPoint = worldFromCameraClip * glm::vec4(x, y, nearZ, 1.0f);
            const auto farPoint = worldFromCameraClip * glm::vec4(x, y, 1.0f, 1.0f);
            cameraNearCorners[corner] = glm::vec3(nearPoint) / nearPoint.w;
            cameraFarCorners[corner] = glm::vec3(farPoint) / farPoint.w;
        }
    }

    for (auto *light : directionalLights) {
        if (!light || !light->doesCastShadows || !light->shadowRenderTarget ||
            !light->shadowRenderTarget->getFramebuffer())
            continue;

        renderedShadows = true;
        auto *target = light->shadowRenderTarget;
        const int atlasSize = target->getWidth();
        const int tileSize = cascaded ? atlasSize / 2 : atlasSize;
        const auto wholeScene = light->calculateLightSpaceMatrix(shadowCasters);
        light->lastShadowParams = wholeScene;
        light->shadowAtlasReady = cascaded;

        auto pass = opal::RenderPass::create();
        pass->setFramebuffer(target->getFramebuffer());
        commandBuffer->beginPass(pass);
        target->bind();
        commandBuffer->clearDepth(1.0f);

        const auto renderTile = [&](int tile, const ShadowParams &params, float minDepth) {
            const int x = (tile % 2) * tileSize;
            const int y = (tile / 2) * tileSize;
            const auto createDepthPipeline = [&](ShaderProgram &program) {
                auto p = opal::Pipeline::create();
                p->setCullMode(opal::CullMode::None);
                p->setFrontFace(frontFace);
                p->enableDepthTest(true);
                p->enableDepthWrite(true);
                p->setDepthCompareOp(opal::CompareOp::Less);
                p->enablePolygonOffset(true);
                p->setPolygonOffset(1.0f, 1.0f);
                p = program.requestPipeline(p);
                p->setViewport(x, y, tileSize, tileSize);
                return p;
            };
            auto pipeline = createDepthPipeline(depthProgram);
            std::shared_ptr<opal::Pipeline> masked;
            for (auto *obj : shadowCasters) {
                if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
                    terrain->renderShadow(commandBuffer, params.lightView, params.lightProjection,
                                          x, y, tileSize, tileSize);
                    continue;
                }
                auto *mesh = dynamic_cast<CoreObject *>(obj);
                if (mesh && mesh->instanceShadowDistance > 0.f &&
                    minDepth > 2.f * mesh->instanceShadowDistance)
                    continue;
                auto active = pipeline;
                if (mesh && mesh->useTexture &&
                    (mesh->material.alphaCutoff >= 0.f || mesh->terrainInstancesCurrent.has_value())) {
                    auto color = std::ranges::find(mesh->textures, TextureType::Color, &Texture::type);
                    if (color != mesh->textures.end() && color->texture) {
                        if (!maskedDepthProgram.shader)
                            maskedDepthProgram = ShaderProgram::fromDefaultShaders(
                                AtlasVertexShader::Depth, AtlasFragmentShader::MaskedDepth);
                        if (!masked)
                            masked = createDepthPipeline(maskedDepthProgram);
                        active = masked;
                        const auto &m = mesh->material;
                        active->bindTexture("shadowColor", color->texture, 0, mesh->getId());
                        active->setUniform2f("mask.scale", m.textureScale[0], m.textureScale[1]);
                        active->setUniform2f("mask.offset", m.textureOffset[0], m.textureOffset[1]);
                        active->setUniform1f("mask.cutoff", std::max(m.alphaCutoff, 0.f));
                        active->setUniform1f("mask.opacity", m.albedo.a);
                    }
                }
                obj->setPipeline(active);
                obj->setViewMatrix(params.lightView);
                obj->setProjectionMatrix(params.lightProjection);
                renderCaster(obj);
            }
        };

        if (cascaded) {
            constexpr std::array<float, 4> splits{0.0f, 0.04f, 0.20f, 1.0f};
            const float depthSpan = camera->farClip - camera->nearClip;
            for (size_t i = 0; i < light->shadowCascades.size(); ++i) {
                const float end = splits[i + 1];
                const float start = i == 0 ? 0.0f
                    : glm::mix(splits[i - 1], splits[i], 0.88f);
                std::array<glm::vec3, 8> corners;
                glm::vec3 center(0.0f);
                for (int j = 0; j < 4; ++j) {
                    corners[j] = glm::mix(cameraNearCorners[j], cameraFarCorners[j], start);
                    corners[j + 4] = glm::mix(cameraNearCorners[j], cameraFarCorners[j], end);
                    center += corners[j] + corners[j + 4];
                }
                center /= 8.0f;
                float radius = 1.0f;
                for (const auto &corner : corners)
                    radius = std::max(radius, glm::distance(corner, center));
                radius = std::ceil(radius * 1.04f);
                const float texel = 2.0f * radius / static_cast<float>(tileSize);
                const glm::vec2 lightCenter(wholeScene.lightView * glm::vec4(center, 1.0f));
                const auto snapped = glm::round(lightCenter / texel) * texel;
                auto params = wholeScene;
                params.lightProjection[0][0] = 1.0f / radius;
                params.lightProjection[1][1] = 1.0f / radius;
                params.lightProjection[3][0] = -snapped.x / radius;
                params.lightProjection[3][1] = -snapped.y / radius;
                params.bias = std::max(0.00002f, wholeScene.bias *
                    static_cast<float>(std::min(1.0f, radius / 256.0f)));
                const float fadeOut = i + 1 < light->shadowCascades.size()
                    ? glm::mix(splits[i], end, 0.88f) : end;
                const auto range = glm::vec4(start, splits[i], fadeOut, end) * depthSpan +
                                   glm::vec4(camera->nearClip);
                light->shadowCascades[i] = {params, range};
                renderTile(static_cast<int>(i), params, range.x);
            }
        }
        renderTile(cascaded ? 3 : 0, wholeScene, cascaded ? camera->farClip : 0.f);
        commandBuffer->endPass();
    }
    lastDirectionalShadowProjection = stableProjection;

    std::shared_ptr<opal::Pipeline> spotlightsPipeline =
        opal::Pipeline::create();

    for (auto &light : this->currentScene->spotlights) {
        if (!light->doesCastShadows) {
            continue;
        }
        RenderTarget *shadowRenderTarget = light->shadowRenderTarget;
        if (shadowRenderTarget == nullptr ||
            shadowRenderTarget->getFramebuffer() == nullptr) {
            continue;
        }
        renderedShadows = true;
        spotlightsPipeline->setCullMode(opal::CullMode::None);
        spotlightsPipeline->setFrontFace(this->frontFace);
        spotlightsPipeline->enableDepthTest(true);
        spotlightsPipeline->enableDepthWrite(true);
        spotlightsPipeline->setDepthCompareOp(opal::CompareOp::Less);
        spotlightsPipeline->enablePolygonOffset(true);
        spotlightsPipeline->setPolygonOffset(1.0f, 1.0f);
        spotlightsPipeline =
            this->depthProgram.requestPipeline(spotlightsPipeline);
        spotlightsPipeline->setViewport(
            0, 0, shadowRenderTarget->texture.creationData.width,
            shadowRenderTarget->texture.creationData.height);

        // Set up render pass for shadow framebuffer
        auto shadowRenderPass = opal::RenderPass::create();
        shadowRenderPass->setFramebuffer(shadowRenderTarget->getFramebuffer());
        commandBuffer->beginPass(shadowRenderPass);

        shadowRenderTarget->bind();
        commandBuffer->clearDepth(1.0f);
        std::tuple<glm::mat4, glm::mat4> lightSpace =
            light->calculateLightSpaceMatrix();
        glm::mat4 lightView = std::get<0>(lightSpace);
        glm::mat4 lightProjection = std::get<1>(lightSpace);
        ShadowParams cached;
        cached.lightView = lightView;
        cached.lightProjection = lightProjection;
        cached.bias = 0.001f;
        light->lastShadowParams = cached;
        for (auto *obj : shadowCasters) {
            if (!obj->canCastShadows()) {
                continue;
            }

            if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
                terrain->renderShadow(commandBuffer, lightView, lightProjection, 0, 0,
                                      shadowRenderTarget->getWidth(), shadowRenderTarget->getHeight());
                continue;
            }
            obj->setPipeline(spotlightsPipeline);

            obj->setProjectionMatrix(lightProjection);
            obj->setViewMatrix(lightView);
            renderCaster(obj);
        }

        commandBuffer->endPass();
    }

    std::shared_ptr<opal::Pipeline> areaLightsPipeline =
        opal::Pipeline::create();

    for (auto &light : this->currentScene->areaLights) {
        if (!light->doesCastShadows) {
            continue;
        }
        RenderTarget *shadowRenderTarget = light->shadowRenderTarget;
        if (shadowRenderTarget == nullptr ||
            shadowRenderTarget->getFramebuffer() == nullptr) {
            continue;
        }
        renderedShadows = true;
        areaLightsPipeline->setCullMode(opal::CullMode::None);
        areaLightsPipeline->setFrontFace(this->frontFace);
        areaLightsPipeline->enableDepthTest(true);
        areaLightsPipeline->enableDepthWrite(true);
        areaLightsPipeline->setDepthCompareOp(opal::CompareOp::Less);
        areaLightsPipeline->enablePolygonOffset(true);
        areaLightsPipeline->setPolygonOffset(1.0f, 1.0f);
        areaLightsPipeline =
            this->depthProgram.requestPipeline(areaLightsPipeline);
        areaLightsPipeline->setViewport(
            0, 0, shadowRenderTarget->texture.creationData.width,
            shadowRenderTarget->texture.creationData.height);

        auto shadowRenderPass = opal::RenderPass::create();
        shadowRenderPass->setFramebuffer(shadowRenderTarget->getFramebuffer());
        commandBuffer->beginPass(shadowRenderPass);

        shadowRenderTarget->bind();
        commandBuffer->clearDepth(1.0f);
        ShadowParams lightParams = light->calculateLightSpaceMatrix();
        glm::mat4 lightView = lightParams.lightView;
        glm::mat4 lightProjection = lightParams.lightProjection;
        light->lastShadowParams = lightParams;

        for (auto *obj : shadowCasters) {
            if (!obj->canCastShadows()) {
                continue;
            }

            if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
                terrain->renderShadow(commandBuffer, lightView, lightProjection, 0, 0,
                                      shadowRenderTarget->getWidth(), shadowRenderTarget->getHeight());
                continue;
            }
            obj->setPipeline(areaLightsPipeline);
            obj->setProjectionMatrix(lightProjection);
            obj->setViewMatrix(lightView);
            renderCaster(obj);
        }

        commandBuffer->endPass();
    }

    std::shared_ptr<opal::Pipeline> pointLightPipeline =
        opal::Pipeline::create();

    for (auto &light : this->currentScene->pointLights) {
        if (!light->doesCastShadows) {
            continue;
        }
        RenderTarget *shadowRenderTarget = light->shadowRenderTarget;
        if (shadowRenderTarget == nullptr ||
            shadowRenderTarget->getFramebuffer() == nullptr) {
            continue;
        }
        renderedShadows = true;
        pointLightPipeline->setCullMode(opal::CullMode::None);
        pointLightPipeline->setFrontFace(this->frontFace);
        pointLightPipeline->enableDepthTest(true);
        pointLightPipeline->enableDepthWrite(true);
        pointLightPipeline->setDepthCompareOp(opal::CompareOp::Less);
        pointLightPipeline->enablePolygonOffset(true);
        pointLightPipeline->setPolygonOffset(1.0f, 1.0f);
        pointLightPipeline =
            this->pointDepthProgram.requestPipeline(pointLightPipeline);
        pointLightPipeline->setViewport(
            0, 0, shadowRenderTarget->texture.creationData.width,
            shadowRenderTarget->texture.creationData.height);

        std::vector<glm::mat4> shadowTransforms =
            light->calculateShadowTransforms();

        pointLightPipeline->setUniform3f("lightPos", light->position.x,
                                         light->position.y, light->position.z);
        pointLightPipeline->setUniform1f("far_plane", light->distance);
        light->lastShadowParams.farPlane = light->distance;

        // Multi-pass rendering: render 6 times, once per cubemap face
        for (int face = 0; face < 6; ++face) {
            shadowRenderTarget->bindCubemapFace(face);

            // Set up render pass for this cubemap face
            auto shadowRenderPass = opal::RenderPass::create();
            shadowRenderPass->setFramebuffer(
                shadowRenderTarget->getFramebuffer());
            commandBuffer->beginPass(shadowRenderPass);

            commandBuffer->clearDepth(1.0f);

            // Set the shadow matrix for this face
            pointLightPipeline->setUniformMat4f("shadowMatrix",
                                                shadowTransforms.at(face));
            pointLightPipeline->setUniform1i("faceIndex", face);

            for (auto *obj : shadowCasters) {
                if (!obj->canCastShadows()) {
                    continue;
                }

                if (auto *terrain = dynamic_cast<Terrain *>(obj)) {
                    terrain->renderShadow(commandBuffer, glm::mat4(1.0f), shadowTransforms.at(face),
                                          0, 0, shadowRenderTarget->getWidth(), shadowRenderTarget->getHeight(),
                                          glm::vec4(light->position.toGlm(), light->distance));
                    continue;
                }
                obj->setProjectionMatrix(shadowTransforms.at(face));
                obj->setViewMatrix(glm::mat4(1.0));
                obj->setPipeline(pointLightPipeline);
                renderCaster(obj);
            }

            commandBuffer->endPass();
        }
    }

    if (this->camera != nullptr) {
        this->lastShadowCameraPosition = this->camera->position;
        this->lastShadowCameraDirection = cameraDirection;
    }

    this->cachedDirectionalLightDirections.clear();
    this->cachedDirectionalLightDirections.reserve(directionalLights.size());
    for (auto *light : directionalLights) {
        if (light == nullptr) {
            this->cachedDirectionalLightDirections.emplace_back(0.0f, 0.0f,
                                                                0.0f);
            continue;
        }
        this->cachedDirectionalLightDirections.push_back(
            light->direction.toGlm());
    }

    this->cachedPointLightPositions.clear();
    this->cachedPointLightPositions.reserve(pointLights.size());
    for (auto *light : pointLights) {
        if (light == nullptr) {
            this->cachedPointLightPositions.emplace_back(0.0f, 0.0f, 0.0f);
            continue;
        }
        this->cachedPointLightPositions.push_back(light->position.toGlm());
    }

    this->cachedSpotlightPositions.clear();
    this->cachedSpotlightDirections.clear();
    this->cachedSpotlightPositions.reserve(spotLights.size());
    this->cachedSpotlightDirections.reserve(spotLights.size());
    for (auto *light : spotLights) {
        if (light == nullptr) {
            this->cachedSpotlightPositions.emplace_back(0.0f, 0.0f, 0.0f);
            this->cachedSpotlightDirections.emplace_back(0.0f, 0.0f, 0.0f);
            continue;
        }
        this->cachedSpotlightPositions.push_back(light->position.toGlm());
        this->cachedSpotlightDirections.push_back(light->direction.toGlm());
    }

    this->cachedAreaLightPositions.clear();
    this->cachedAreaLightNormals.clear();
    this->cachedAreaLightProperties.clear();
    this->cachedAreaLightPositions.reserve(areaLights.size());
    this->cachedAreaLightNormals.reserve(areaLights.size());
    this->cachedAreaLightProperties.reserve(areaLights.size());
    for (auto *light : areaLights) {
        if (light == nullptr) {
            this->cachedAreaLightPositions.emplace_back(0.0f, 0.0f, 0.0f);
            this->cachedAreaLightNormals.emplace_back(0.0f, 0.0f, 0.0f);
            this->cachedAreaLightProperties.emplace_back(0.0f, 0.0f, 0.0f,
                                                         0.0f);
            continue;
        }
        glm::vec3 normal = light->getNormal().toGlm();
        if (glm::length(normal) < 1e-6f) {
            normal = glm::vec3(0.0f, 1.0f, 0.0f);
        } else {
            normal = glm::normalize(normal);
        }
        this->cachedAreaLightPositions.push_back(light->position.toGlm());
        this->cachedAreaLightNormals.push_back(normal);
        this->cachedAreaLightProperties.emplace_back(
            static_cast<float>(light->size.width),
            static_cast<float>(light->size.height), light->range, light->angle);
    }

    this->lastShadowCasterSignature = shadowCasterSignature;
    this->hasShadowCasterSignature = true;

    // Polygon offset is controlled per-pipeline, no need to disable globally
    if (!renderedShadows) {
        return;
    }

    for (size_t i = 0; i < shadowCasters.size() && i < originalPipelines.size();
         ++i) {
        shadowCasters[i]->setPipeline(originalPipelines[i]);
    }
}

void Window::renderPingpong(RenderTarget *target) {
    if (target->brightTexture.id == 0) {
        return;
    }

    if (!target->object || !target->object->isVisible) {
        return;
    }

    const int blurDownscaleFactor = 2;
    int blurWidth = std::max(1, target->brightTexture.creationData.width /
                                    blurDownscaleFactor);
    int blurHeight = std::max(1, target->brightTexture.creationData.height /
                                     blurDownscaleFactor);

    if (this->pingpongFramebuffers.at(0) == nullptr ||
        this->pingpongFramebuffers.at(1) == nullptr ||
        blurWidth != this->pingpongWidth ||
        blurHeight != this->pingpongHeight) {
        this->pingpongFramebuffers.at(0) = nullptr;
        this->pingpongFramebuffers.at(1) = nullptr;
        this->pingpongTextures.at(0) = nullptr;
        this->pingpongTextures.at(1) = nullptr;

        this->pingpongWidth = blurWidth;
        this->pingpongHeight = blurHeight;

        for (unsigned int i = 0; i < 2; i++) {
            auto texture = opal::Texture::create(
                opal::TextureType::Texture2D, opal::TextureFormat::Rgba16F,
                blurWidth, blurHeight, opal::TextureDataFormat::Rgba, nullptr,
                1);
            texture->setFilterMode(opal::TextureFilterMode::Linear,
                                   opal::TextureFilterMode::Linear);
            texture->setWrapMode(opal::TextureAxis::S,
                                 opal::TextureWrapMode::ClampToEdge);
            texture->setWrapMode(opal::TextureAxis::T,
                                 opal::TextureWrapMode::ClampToEdge);

            auto framebuffer = opal::Framebuffer::create(blurWidth, blurHeight);
            opal::Attachment colorAttachment;
            colorAttachment.texture = texture;
            colorAttachment.type = opal::Attachment::Type::Color;
            framebuffer->addAttachment(colorAttachment);

            if (!framebuffer->getStatus()) {
                std::cerr << "Pingpong Framebuffer not complete!" << std::endl;
            }

            this->pingpongFramebuffers.at(i) = framebuffer;
            this->pingpongTextures.at(i) = texture;
        }
    }

    device->getDefaultFramebuffer()->bind();
    device->frameCount++;

    bool horizontal = true;
    bool firstIteration = true;
    const unsigned int blurIterations = std::max(1u, this->bloomBlurPasses);

    auto originalPipeline = target->object->getPipeline();
    if (!originalPipeline.has_value()) {
        return;
    }

    auto targetProgram = originalPipeline.value();

    auto blurPipeline = opal::Pipeline::create();

    blurPipeline->setViewport(0, 0, blurWidth, blurHeight);
    blurPipeline->enableDepthTest(false);
    blurPipeline->enableBlending(false);

    if (bloomBlurProgram.shader == nullptr)
        bloomBlurProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Fullscreen, AtlasFragmentShader::GaussianBlur);
    blurPipeline = this->bloomBlurProgram.requestPipeline(blurPipeline);

    target->setPipeline(blurPipeline);

    blurPipeline->bind();
    blurPipeline->setUniform1f("radius", 2.5f);
    blurPipeline->setUniform1i("image", 0);

    target->object->vao->bind();
    if (target->object->ebo != nullptr) {
        target->object->ebo->bind();
    }

    for (unsigned int i = 0; i < blurIterations; ++i) {
        this->pingpongFramebuffers.at(horizontal)->bind();
        activeCommandBuffer->clearColor(0.0f, 0.0f, 0.0f, 1.0f);

        blurPipeline->setUniform1i("horizontal", horizontal ? 1 : 0);

        blurPipeline->bindTexture2D(
            "image",
            firstIteration ? target->brightTexture.id
                           : this->pingpongTextures.at(!horizontal)->textureID,
            0);

        activeCommandBuffer->bindPipeline(blurPipeline);
        if (!target->object->indices.empty()) {
            activeCommandBuffer->drawIndexed(
                static_cast<unsigned int>(target->object->indices.size()));
        } else {
            activeCommandBuffer->draw(
                static_cast<unsigned int>(target->object->vertices.size()));
        }

        horizontal = !horizontal;
        firstIteration = false;
    }

    target->object->vao->unbind();

    target->object->setPipeline(targetProgram);
    device->getDefaultFramebuffer()->bind();

    updatePipelineStateField(this->useDepth, true);

    int fbWidth, fbHeight;
    this->queryDrawableSizeInPixels(&fbWidth, &fbHeight);
    setViewportState(0, 0, fbWidth, fbHeight);

    target->blurredTexture = Texture();
    target->blurredTexture.creationData.width = this->pingpongWidth;
    target->blurredTexture.creationData.height = this->pingpongHeight;
    target->blurredTexture.type = TextureType::Color;
    target->blurredTexture.id =
        this->pingpongTextures.at(!horizontal)->textureID;
    target->blurredTexture.texture = this->pingpongTextures.at(!horizontal);
}

void Window::useDeferredRendering() {
    atlas_log("Enabling deferred rendering");
    this->usePathTracing = false;
    this->usesDeferred = true;
    if (deferredProgram.shader == nullptr)
        deferredProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Deferred, AtlasFragmentShader::Deferred);
    if (lightProgram.shader == nullptr)
        lightProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Light, AtlasFragmentShader::Light);
    if (ssaoBuffer == nullptr || ssaoBlurBuffer == nullptr)
        setupSSAO();
    auto target = std::make_shared<RenderTarget>(
        RenderTarget(*this, RenderTargetType::GBuffer));
    this->gBuffer = target;
    this->ssaoMapsDirty = true;
}

void Window::renderMeshDecals(
    const std::shared_ptr<opal::CommandBuffer> &commands,
    const glm::mat4 &view, const glm::mat4 &projection,
    int width, int height, bool albedoOnly) {
    std::vector<CoreObject *> decals;
    std::unordered_set<CoreObject *> seen;
    const auto collectCore = [&](CoreObject *mesh, bool usesGBuffer) {
        if (mesh != nullptr && mesh->isVisible && mesh->isDecal() &&
            (!mesh->editorOnly || editorControlsEnabled) &&
            (!usesDeferred || albedoOnly == usesGBuffer) &&
            seen.insert(mesh).second)
            decals.push_back(mesh);
    };
    const auto collect = [&](auto &&self, Renderable *object) -> void {
        if (object == nullptr || (object->editorOnly && !editorControlsEnabled))
            return;
        if (auto *model = dynamic_cast<Model *>(object)) {
            for (const auto &mesh : model->getObjects())
                collectCore(mesh.get(), model->useDeferredRendering);
        } else if (auto *mesh = dynamic_cast<CoreObject *>(object)) {
            collectCore(mesh, mesh->useDeferredRendering);
        } else if (auto *compound = dynamic_cast<CompoundObject *>(object)) {
            for (auto *child : compound->objects)
                self(self, child);
        }
    };
    for (const auto *queue : {&firstRenderables, &renderables, &lateForwardRenderables}) {
        for (auto *object : *queue)
            collect(collect, object);
    }
    if (decals.empty())
        return;

    if (decalProgram.shader == nullptr) {
        decalProgram = ShaderProgram::fromDefaultShaders(
            AtlasVertexShader::Decal, AtlasFragmentShader::Decal);
    }
    auto &pipeline = decalPipelines[albedoOnly ? 0 : 1];
    if (pipeline == nullptr) {
        auto descriptor = opal::Pipeline::create();
        descriptor->setCullMode(opal::CullMode::Back);
        descriptor->enableDepthTest(true);
        descriptor->enableDepthWrite(false);
        descriptor->setDepthCompareOp(opal::CompareOp::LessEqual);
        descriptor->enableBlending(true);
        descriptor->setBlendFunc(opal::BlendFunc::SrcAlpha,
                                 opal::BlendFunc::OneMinusSrcAlpha);
        descriptor->setColorWriteMask(true, true, true, false);
        pipeline = decalProgram.requestPipeline(descriptor);
    }
    pipeline->setFrontFace(albedoOnly ? deferredFrontFace : frontFace);
    pipeline->setViewport(0, 0, width, height);

    if (albedoOnly) {
        const auto &color = gBuffer->gAlbedoSpec.texture;
        const auto &depth = gBuffer->depthTexture.texture;
        if (color == nullptr || depth == nullptr)
            return;
        if (decalFramebuffer == nullptr ||
            decalFramebufferColor.lock() != color ||
            decalFramebufferDepth.lock() != depth) {
            decalFramebuffer = opal::Framebuffer::create(width, height);
            opal::Attachment colorAttachment;
            colorAttachment.texture = color;
            colorAttachment.type = opal::Attachment::Type::Color;
            decalFramebuffer->addAttachment(colorAttachment);
            opal::Attachment depthAttachment;
            depthAttachment.texture = depth;
            depthAttachment.type = opal::Attachment::Type::Depth;
            decalFramebuffer->addAttachment(depthAttachment);
            decalFramebuffer->setDrawBuffers(1);
            decalFramebufferColor = color;
            decalFramebufferDepth = depth;
        }
        auto pass = opal::RenderPass::create();
        pass->setFramebuffer(decalFramebuffer);
        commands->beginPass(pass);
    }

    for (auto *mesh : decals)
        mesh->drawDecal(pipeline, commands, view, projection);
    if (albedoOnly)
        commands->endPass();
}

void Window::renderPhysicalBloom(RenderTarget *target) {
    if (this->renderToExternalView) {
        if (target != nullptr) {
            target->blurredTexture = Texture();
        }
        return;
    }
    if (target == nullptr || target->brightTexture.id == 0 ||
        this->currentScene == nullptr ||
        this->currentScene->environment.lightBloom.radius <= 0.0f ||
        this->currentScene->environment.lightBloom.maxSamples <= 0) {
        return;
    }

    int sizeX = std::max(1, target->brightTexture.creationData.width);
    int sizeY = std::max(1, target->brightTexture.creationData.height);
    int chainLength =
        std::max(1, currentScene->environment.lightBloom.maxSamples);

    if (this->bloomBuffer == nullptr) {
        this->bloomBuffer =
            std::make_shared<BloomRenderTarget>(BloomRenderTarget());
    }

    bool needsRebuild =
        !this->bloomBuffer->initialized ||
        this->bloomBuffer->srcViewportSize.x != sizeX ||
        this->bloomBuffer->srcViewportSize.y != sizeY ||
        std::cmp_not_equal(this->bloomBuffer->elements.size(), chainLength);
    if (needsRebuild) {
        this->bloomBuffer->destroy();
        this->bloomBuffer->init(sizeX, sizeY, chainLength);
    }

    if (!this->bloomBuffer->initialized ||
        this->bloomBuffer->elements.empty()) {
        target->blurredTexture = target->brightTexture;
        return;
    }

    float filterRadius = currentScene->environment.lightBloom.radius *
                         static_cast<float>(std::min(sizeX, sizeY)) * 0.15f;
    filterRadius = std::clamp(filterRadius, 0.5f, 2.0f);
    this->bloomBuffer->renderBloomTexture(
        target->brightTexture.id, filterRadius, this->activeCommandBuffer);
    target->blurredTexture = Texture();
    target->blurredTexture.creationData.width =
        this->bloomBuffer->srcViewportSize.x;
    target->blurredTexture.creationData.height =
        this->bloomBuffer->srcViewportSize.y;
    target->blurredTexture.type = TextureType::Color;
    target->blurredTexture.id = this->bloomBuffer->getBloomTexture();
    target->blurredTexture.texture = this->bloomBuffer->elements.at(0).texture;
}

void Window::updateFluidCaptures(
    std::shared_ptr<opal::CommandBuffer> commandBuffer) {
    if (commandBuffer == nullptr) {
        commandBuffer = this->activeCommandBuffer;
    }
    if (commandBuffer == nullptr) {
        return;
    }
    for (auto *fluid : lateFluids) {
        if (fluid == nullptr) {
            continue;
        }
        if (fluid->captureDirty) {
            fluid->updateCapture(*this, commandBuffer);
        }
    }
}

void Window::captureFluidReflection(
    Fluid &fluid, std::shared_ptr<opal::CommandBuffer> commandBuffer) {
    if (!fluid.reflectionTarget) {
        return;
    }

    if (commandBuffer == nullptr) {
        commandBuffer = this->activeCommandBuffer;
    }
    if (commandBuffer == nullptr) {
        return;
    }

    RenderTarget &target = *fluid.reflectionTarget;

    Camera *originalCamera = this->camera;
    Camera reflectionCamera = *originalCamera;

    glm::vec3 planePoint = fluid.calculatePlanePoint();
    glm::vec3 planeNormal = fluid.calculatePlaneNormal();

    glm::vec3 cameraPos = originalCamera->position.toGlm();
    float distance = glm::dot(planeNormal, cameraPos - planePoint);
    glm::vec3 reflectedPos = cameraPos - 2.0f * distance * planeNormal;

    glm::vec3 front = originalCamera->getFrontVector().toGlm();
    glm::vec3 reflectedDir =
        front - 2.0f * glm::dot(front, planeNormal) * planeNormal;
    glm::vec3 reflectedTarget = reflectedPos + reflectedDir;

    reflectionCamera.setPosition(Position3d::fromGlm(reflectedPos));
    reflectionCamera.lookAt(Position3d::fromGlm(reflectedTarget));
    reflectionCamera.fov = originalCamera->fov * 1.2f;
    reflectionCamera.nearClip = originalCamera->nearClip;
    reflectionCamera.farClip = originalCamera->farClip;
    reflectionCamera.useOrthographic = originalCamera->useOrthographic;
    reflectionCamera.orthographicSize = originalCamera->orthographicSize;

    Camera *cameraBackup = this->camera;
    this->camera = originalCamera;

    glm::vec4 plane = fluid.calculateClipPlane();
    bool clipBackup = clipPlaneEnabled;
    glm::vec4 clipEquationBackup = clipPlaneEquation;
    clipPlaneEnabled = true;
    clipPlaneEquation = plane;

    RenderTarget *previousTarget = currentRenderTarget;
    const int previousViewportX = this->viewportX;
    const int previousViewportY = this->viewportY;
    const int previousViewportWidth = this->viewportWidth;
    const int previousViewportHeight = this->viewportHeight;

    target.bind();
    auto pipeline = opal::Pipeline::create();
    pipeline->enableClipDistance(0, true);

    target.getFramebuffer()->setViewport(0, 0, target.getWidth(),
                                         target.getHeight());
    setViewportState(0, 0, target.getWidth(), target.getHeight());
    target.getFramebuffer()->setDrawBuffers(2);

    const bool previousUseDepth = this->useDepth;
    const bool previousWriteDepth = this->writeDepth;
    const bool previousUseBlending = this->useBlending;
    const opal::CullMode previousCullMode = this->cullMode;
    const opal::CompareOp previousDepthCompare = this->depthCompareOp;

    pipeline->enableBlending(false);
    pipeline->enableDepthTest(true);
    pipeline->enableDepthWrite(true);
    pipeline->setCullMode(opal::CullMode::Front);
    pipeline->setDepthCompareOp(opal::CompareOp::Less);
    pipeline->bind();

    updatePipelineStateField(this->useBlending, false);
    updatePipelineStateField(this->useDepth, true);
    updatePipelineStateField(this->writeDepth, true);
    updatePipelineStateField(this->cullMode, opal::CullMode::Front);
    updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Less);

    commandBuffer->clear(fluid.color.r, fluid.color.g, fluid.color.b, 1.0f,
                         1.0f);

    currentRenderTarget = &target;

    glm::mat4 view = this->camera->calculateViewMatrix();
    glm::mat4 projection = calculateProjectionMatrix();

    auto renderQueue = [&](const std::vector<Renderable *> &queue,
                           bool skipLate) {
        for (auto *obj : queue) {
            if (obj == nullptr) {
                continue;
            }
            if (skipLate && obj->renderLateForward) {
                continue;
            }
            if (dynamic_cast<Fluid *>(obj) == &fluid) {
                continue;
            }
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(view);
            obj->setProjectionMatrix(projection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
    };

    renderQueue(firstRenderables, false);
    renderQueue(renderables, true);

    if (previousTarget && previousTarget->getFramebuffer()) {
        previousTarget->bind();
        previousTarget->getFramebuffer()->setViewport(
            previousViewportX, previousViewportY, previousViewportWidth,
            previousViewportHeight);
    } else {
        device->getDefaultFramebuffer()->bind();
        device->getDefaultFramebuffer()->setViewport(
            previousViewportX, previousViewportY, previousViewportWidth,
            previousViewportHeight);
    }
    setViewportState(previousViewportX, previousViewportY,
                     previousViewportWidth, previousViewportHeight);
    currentRenderTarget = previousTarget;

    clipPlaneEnabled = clipBackup;
    clipPlaneEquation = clipEquationBackup;
    pipeline->enableClipDistance(0, clipBackup);

    pipeline->enableBlending(previousUseBlending);
    pipeline->enableDepthTest(previousUseDepth);
    pipeline->enableDepthWrite(previousWriteDepth);
    pipeline->setCullMode(previousCullMode);
    pipeline->setDepthCompareOp(previousDepthCompare);
    pipeline->bind();

    updatePipelineStateField(this->useBlending, previousUseBlending);
    updatePipelineStateField(this->useDepth, previousUseDepth);
    updatePipelineStateField(this->writeDepth, previousWriteDepth);
    updatePipelineStateField(this->cullMode, previousCullMode);
    updatePipelineStateField(this->depthCompareOp, previousDepthCompare);

    this->camera = cameraBackup;
}

void Window::captureFluidRefraction(
    Fluid &fluid, std::shared_ptr<opal::CommandBuffer> commandBuffer) {
    if (!fluid.refractionTarget) {
        return;
    }

    if (commandBuffer == nullptr) {
        commandBuffer = this->activeCommandBuffer;
    }
    if (commandBuffer == nullptr) {
        return;
    }

    RenderTarget &target = *fluid.refractionTarget;

    glm::vec3 planePoint = fluid.calculatePlanePoint();
    glm::vec3 planeNormal = fluid.calculatePlaneNormal();

    const float clipBias = 0.02f;
    glm::vec4 plane =
        glm::vec4(planeNormal, -glm::dot(planeNormal, planePoint) - clipBias);

    bool clipBackup = clipPlaneEnabled;
    glm::vec4 clipEquationBackup = clipPlaneEquation;
    clipPlaneEnabled = true;
    clipPlaneEquation = plane;

    RenderTarget *previousTarget = currentRenderTarget;
    const int previousViewportX = this->viewportX;
    const int previousViewportY = this->viewportY;
    const int previousViewportWidth = this->viewportWidth;
    const int previousViewportHeight = this->viewportHeight;

    target.bind();
    auto pipeline = opal::Pipeline::create();
    pipeline->enableClipDistance(0, true);

    target.getFramebuffer()->setViewport(0, 0, target.getWidth(),
                                         target.getHeight());
    setViewportState(0, 0, target.getWidth(), target.getHeight());
    target.getFramebuffer()->setDrawBuffers(2);

    const bool previousUseDepth = this->useDepth;
    const bool previousWriteDepth = this->writeDepth;
    const bool previousUseBlending = this->useBlending;
    const opal::CullMode previousCullMode = this->cullMode;
    const opal::CompareOp previousDepthCompare = this->depthCompareOp;

    pipeline->enableBlending(false);
    pipeline->enableDepthTest(true);
    pipeline->enableDepthWrite(true);
    pipeline->setCullMode(opal::CullMode::Back);
    pipeline->setDepthCompareOp(opal::CompareOp::Less);
    pipeline->bind();

    updatePipelineStateField(this->useBlending, false);
    updatePipelineStateField(this->useDepth, true);
    updatePipelineStateField(this->writeDepth, true);
    updatePipelineStateField(this->cullMode, opal::CullMode::Back);
    updatePipelineStateField(this->depthCompareOp, opal::CompareOp::Less);

    commandBuffer->clear(this->clearColor.r, this->clearColor.g,
                         this->clearColor.b, this->clearColor.a, 1.0f);

    currentRenderTarget = &target;

    glm::mat4 view = this->camera->calculateViewMatrix();
    glm::mat4 projection = calculateProjectionMatrix();

    auto renderQueue = [&](const std::vector<Renderable *> &queue,
                           bool skipLate) {
        for (auto *obj : queue) {
            if (obj == nullptr) {
                continue;
            }
            if (skipLate && obj->renderLateForward) {
                continue;
            }
            if (dynamic_cast<Fluid *>(obj) == &fluid) {
                continue;
            }
            if (obj && obj->editorOnly && !this->areEditorControlsEnabled())
                continue;
            obj->setViewMatrix(view);
            obj->setProjectionMatrix(projection);
            obj->render(getDeltaTime(), commandBuffer,
                        shouldRefreshPipeline(obj));
        }
    };

    renderQueue(firstRenderables, false);
    renderQueue(renderables, true);

    if (previousTarget && previousTarget->getFramebuffer()) {
        previousTarget->bind();
        previousTarget->getFramebuffer()->setViewport(
            previousViewportX, previousViewportY, previousViewportWidth,
            previousViewportHeight);
    } else {
        device->getDefaultFramebuffer()->bind();
        device->getDefaultFramebuffer()->setViewport(
            previousViewportX, previousViewportY, previousViewportWidth,
            previousViewportHeight);
    }
    setViewportState(previousViewportX, previousViewportY,
                     previousViewportWidth, previousViewportHeight);
    currentRenderTarget = previousTarget;

    clipPlaneEnabled = clipBackup;
    clipPlaneEquation = clipEquationBackup;
    pipeline->enableClipDistance(0, clipBackup);

    pipeline->enableBlending(previousUseBlending);
    pipeline->enableDepthTest(previousUseDepth);
    pipeline->enableDepthWrite(previousWriteDepth);
    pipeline->setCullMode(previousCullMode);
    pipeline->setDepthCompareOp(previousDepthCompare);
    pipeline->bind();

    updatePipelineStateField(this->useBlending, previousUseBlending);
    updatePipelineStateField(this->useDepth, previousUseDepth);
    updatePipelineStateField(this->writeDepth, previousWriteDepth);
    updatePipelineStateField(this->cullMode, previousCullMode);
    updatePipelineStateField(this->depthCompareOp, previousDepthCompare);
}

void Window::markPipelineStateDirty() { ++pipelineStateVersion; }

bool Window::shouldRefreshPipeline(Renderable *renderable) {
    if (renderable == nullptr) {
        return false;
    }
    auto &version = renderablePipelineVersions[renderable];
    if (version != pipelineStateVersion) {
        version = pipelineStateVersion;
        return true;
    }
    return false;
}

void Window::setViewportState(int x, int y, int newViewportWidth,
                              int newViewportHeight) {
    updatePipelineStateField(this->viewportX, x);
    updatePipelineStateField(this->viewportY, y);
    updatePipelineStateField(this->viewportWidth, newViewportWidth);
    updatePipelineStateField(this->viewportHeight, newViewportHeight);
}

void Window::updateBackbufferTarget(int backbufferWidth, int backbufferHeight) {
    if (!this->screenRenderTarget) {
        this->screenRenderTarget = std::make_unique<RenderTarget>();
        this->screenRenderTarget->type = RenderTargetType::Scene;
    }

    RenderTarget &target = *this->screenRenderTarget;
    target.texture.creationData.width = backbufferWidth;
    target.texture.creationData.height = backbufferHeight;
    target.depthTexture.creationData.width = backbufferWidth;
    target.depthTexture.creationData.height = backbufferHeight;
    target.type = RenderTargetType::Scene;
}

BoundingBox Window::getSceneBoundingBox() {
    glm::vec3 worldMin(std::numeric_limits<float>::max());
    glm::vec3 worldMax(std::numeric_limits<float>::lowest());
    bool any = false;

    for (auto *obj : renderables) {
        auto *object = dynamic_cast<GameObject *>(obj);
        if (object == nullptr)
            continue;
        glm::vec3 objectMin;
        glm::vec3 objectMax;
        if (!objectBounds(object, objectMin, objectMax))
            continue;
        worldMin = any ? glm::min(worldMin, objectMin) : objectMin;
        worldMax = any ? glm::max(worldMax, objectMax) : objectMax;
        any = true;
    }

    if (!any)
        return {};

    return {Position3d::fromGlm(worldMin), Position3d::fromGlm(worldMax)};
}

bool Window::isActionTriggered(const std::string &actionName) {
    auto inputAction = getInputAction(actionName);
    if (inputAction) {
        if (inputAction->isAxis) {
            atlas_warning("Tried to get a boolean value for an action with an "
                          "axis value assigned to it.");
            return false;
        } else {
            for (const auto &trigger : inputAction->buttonTriggers) {
                if (isTriggerPressed(trigger)) {
                    return true;
                }
            }
        }
    } else {
        atlas_warning(
            "Tried to get the state of an action that doesn't exist: " +
            actionName);
    }
    return false;
}

bool Window::isActionCurrentlyActive(const std::string &actionName) {
    auto inputAction = getInputAction(actionName);
    if (inputAction) {
        if (inputAction->isAxis) {
            atlas_warning("Tried to get a boolean value for an action with an "
                          "axis value assigned to it.");
            return false;
        } else {
            for (const auto &trigger : inputAction->buttonTriggers) {
                if (isTriggerActive(trigger)) {
                    return true;
                }
            }
        }
    } else {
        atlas_warning(
            "Tried to get the state of an action that doesn't exist: " +
            actionName);
    }
    return false;
}

AxisPacket Window::getAxisActionValue(const std::string &actionName) {
    AxisPacket packet;
    auto inputAction = getInputAction(actionName);
    if (inputAction) {
        if (!inputAction->isAxis) {
            atlas_warning("Tried to get an axis value for an action with a "
                          "boolean value assigned to it.");
            return {};
        } else {
            float previousX = inputAction->axisX;
            float previousY = inputAction->axisY;
            float accumulatedValueX = 0.0f;
            float accumulatedValueY = 0.0f;
            float accumulatedDeltaX = 0.0f;
            float accumulatedDeltaY = 0.0f;
            bool hasValueInput = false;
            bool hasDeltaInput = false;
            bool usesPointerPosition = false;

            auto applyDeadzone = [&](float value) {
                if (std::abs(value) < inputAction->controllerDeadzone) {
                    return 0.0f;
                }
                return value;
            };

            for (const auto &axisTrigger : inputAction->axisTriggers) {
                if (axisTrigger.type == AxisTriggerType::KeyCustom) {
                    if (inputAction->isAxisSingle) {
                        float val = 0.0f;

                        if (isTriggerActive(axisTrigger.positiveX)) {
                            val += 1.0f;
                        }
                        if (isTriggerActive(axisTrigger.negativeX)) {
                            val -= 1.0f;
                        }
                        accumulatedValueX += val;
                        hasValueInput = true;
                    } else {
                        float x = 0.0f;
                        float y = 0.0f;

                        if (isTriggerActive(axisTrigger.positiveX)) {
                            x += 1.0f;
                        }
                        if (isTriggerActive(axisTrigger.negativeX)) {
                            x -= 1.0f;
                        }
                        if (isTriggerActive(axisTrigger.positiveY)) {
                            y += 1.0f;
                        }
                        if (isTriggerActive(axisTrigger.negativeY)) {
                            y -= 1.0f;
                        }

                        accumulatedValueX += x;
                        accumulatedValueY += y;
                        hasValueInput = true;
                    }
                } else if (axisTrigger.type == AxisTriggerType::MouseAxis) {
                    accumulatedDeltaX += this->relativeMousePos.x;
                    accumulatedDeltaY += this->relativeMousePos.y;
                    hasDeltaInput = true;
                    usesPointerPosition = true;
                } else if (axisTrigger.type ==
                               AxisTriggerType::ControllerAxis &&
                           axisTrigger.controllerAxisSingle) {
                    float val = getControllerAxisValue(axisTrigger.controllerID,
                                                       axisTrigger.axisIndex);
                    val = applyDeadzone(val);
                    if (inputAction->invertControllerY &&
                        atlasIsControllerYAxis(axisTrigger.axisIndex)) {
                        val = -val;
                    }
                    accumulatedValueX += val;
                    hasValueInput = true;
                } else if (axisTrigger.type ==
                           AxisTriggerType::ControllerAxis) {
                    auto pair = this->getControllerAxisPairValue(
                        axisTrigger.controllerID, axisTrigger.axisIndex,
                        axisTrigger.axisIndexY);
                    float x = applyDeadzone(pair.first);
                    float y = applyDeadzone(pair.second);
                    if (inputAction->invertControllerY) {
                        y = -y;
                    }
                    accumulatedValueX += x;
                    accumulatedValueY += y;
                    hasValueInput = true;
                }
            }

            if (hasValueInput) {
                float axisX = accumulatedValueX * inputAction->axisScaleX;
                float axisY = accumulatedValueY * inputAction->axisScaleY;

                if (inputAction->isAxisSingle) {
                    axisY = axisX;
                }

                if (inputAction->normalize2D && !inputAction->isAxisSingle) {
                    float magnitude = std::sqrt(axisX * axisX + axisY * axisY);
                    if (magnitude > 1.0f) {
                        axisX /= magnitude;
                        axisY /= magnitude;
                    }
                }

                if (inputAction->clampAxis) {
                    axisX = std::clamp(axisX, inputAction->axisClampMin,
                                       inputAction->axisClampMax);
                    axisY = std::clamp(axisY, inputAction->axisClampMin,
                                       inputAction->axisClampMax);
                }

                inputAction->axisX = axisX;
                inputAction->axisY = axisY;
            } else if (hasDeltaInput) {
                inputAction->axisX = this->lastMouseX;
                inputAction->axisY = this->lastMouseY;
            } else {
                inputAction->axisX = 0.0f;
                inputAction->axisY = 0.0f;
            }

            if (hasDeltaInput && !hasValueInput) {
                inputAction->axisDeltaX = accumulatedDeltaX;
                inputAction->axisDeltaY = accumulatedDeltaY;
                if (!usesPointerPosition) {
                    inputAction->axisX = accumulatedDeltaX;
                    inputAction->axisY = accumulatedDeltaY;
                }
            } else {
                float valueDeltaX = inputAction->axisX - previousX;
                float valueDeltaY = inputAction->axisY - previousY;
                inputAction->axisDeltaX = valueDeltaX;
                inputAction->axisDeltaY = valueDeltaY;
            }

            packet.deltaX = inputAction->axisDeltaX;
            packet.deltaY = inputAction->axisDeltaY;
            packet.x = inputAction->axisX;
            packet.y = inputAction->axisY;
            packet.valueX = hasValueInput ? inputAction->axisX : 0.0f;
            packet.valueY = hasValueInput ? inputAction->axisY : 0.0f;
            packet.inputDeltaX = hasDeltaInput ? accumulatedDeltaX : 0.0f;
            packet.inputDeltaY = hasDeltaInput ? accumulatedDeltaY : 0.0f;
            packet.hasValueInput = hasValueInput;
            packet.hasDeltaInput = hasDeltaInput;
        }
    } else {
        atlas_warning("Tried to get an axis value for an action that doesn't "
                      "exist: " +
                      actionName);
        return {};
    }
    return packet;
}

bool Window::isTriggerActive(const Trigger &trigger) {
    if (trigger.type == TriggerType::Key) {
        return isKeyActive(trigger.key);
    } else if (trigger.type == TriggerType::MouseButton) {
        return isMouseButtonActive(trigger.mouseButton);
    } else if (trigger.type == TriggerType::ControllerButton) {
        return isControllerButtonPressed(trigger.controllerButton.controllerID,
                                         trigger.controllerButton.buttonIndex);
    } else {
        return false;
    }
}

bool Window::isTriggerPressed(const Trigger &trigger) {
    if (trigger.type == TriggerType::Key) {
        return isKeyPressed(trigger.key);
    } else if (trigger.type == TriggerType::MouseButton) {
        return isMouseButtonPressed(trigger.mouseButton);
    } else if (trigger.type == TriggerType::ControllerButton) {
        return isControllerButtonPressed(trigger.controllerButton.controllerID,
                                         trigger.controllerButton.buttonIndex);
    } else {
        return false;
    }
}

std::vector<ControllerID> Window::getControllers() const {
    std::vector<ControllerID> controllers;
    const auto joystickIds = getConnectedJoystickIds();
    controllers.reserve(joystickIds.size());
    for (SDL_JoystickID joystickID : joystickIds) {
        ControllerID id;
        id.id = joystickID;
        id.isJoystick = !SDL_IsGamepad(joystickID);
        if (id.isJoystick) {
            SDL_Joystick *joystick = getOpenJoystick(joystickID);
            const char *name =
                joystick != nullptr ? SDL_GetJoystickName(joystick) : nullptr;
            id.name = name != nullptr ? std::string(name) : std::string();
        } else {
            SDL_Gamepad *gamepad = getOpenGamepad(joystickID);
            const char *name =
                gamepad != nullptr ? SDL_GetGamepadName(gamepad) : nullptr;
            id.name = name != nullptr ? std::string(name) : std::string();
        }
        controllers.push_back(id);
    }
    return controllers;
}

Controller Window::getController(const ControllerID &id) const {
    if (id.isJoystick) {
        atlas_warning(
            "Tried to get a controller that is actually a joystick: " +
            id.name);
        Controller controller;
        controller.connected = false;
        return controller;
    }
    Controller controller;
    controller.controllerID = id.id;
    controller.name = id.name;
    controller.connected = getOpenGamepad(id.id) != nullptr;
    return controller;
}

Joystick Window::getJoystick(const ControllerID &id) const {
    if (!id.isJoystick) {
        atlas_warning(
            "Tried to get a joystick that is actually a controller: " +
            id.name);
        Joystick joystick;
        joystick.connected = false;
        return joystick;
    }
    Joystick joystick;
    joystick.joystickID = id.id;
    joystick.name = id.name;
    joystick.connected = getOpenJoystick(id.id) != nullptr;
    return joystick;
}

bool Window::isControllerButtonPressed(int controllerID, int buttonIndex) {
    if (controllerID == CONTROLLER_UNDEFINED) {
        for (SDL_JoystickID joystickID : getConnectedJoystickIds()) {
            if (isControllerButtonPressed(joystickID, buttonIndex)) {
                return true;
            }
        }
        return false;
    }

    if (!SDL_IsGamepad(controllerID)) {
        SDL_Joystick *joystick = getOpenJoystick(controllerID);
        if (joystick == nullptr) {
            return false;
        }
        const int buttonCount = SDL_GetNumJoystickButtons(joystick);
        if (buttonIndex >= 0 && buttonIndex < buttonCount) {
            return SDL_GetJoystickButton(joystick, buttonIndex);
        }
        return false;
    }

    SDL_Gamepad *gamepad = getOpenGamepad(controllerID);
    if (gamepad == nullptr) {
        return false;
    }
    const SDL_GamepadButton button = toSDLGamepadButton(buttonIndex);
    if (button == SDL_GAMEPAD_BUTTON_INVALID) {
        return false;
    }
    return SDL_GetGamepadButton(gamepad, button);
}

float Window::getControllerAxisValue(int controllerID, int axisIndex) {
    if (controllerID == CONTROLLER_UNDEFINED) {
        float selected = 0.0f;
        bool foundAny = false;
        for (SDL_JoystickID joystickID : getConnectedJoystickIds()) {
            float val = getControllerAxisValue(joystickID, axisIndex);
            if (!foundAny || std::abs(val) > std::abs(selected)) {
                selected = val;
                foundAny = true;
            }
        }
        return foundAny ? selected : 0.0f;
    }
    return getControllerAxisValueForDevice(controllerID, axisIndex);
}

std::pair<float, float> Window::getControllerAxisPairValue(int controllerID,
                                                           int axisIndexX,
                                                           int axisIndexY) {
    return getControllerAxisPairValueForDevice(controllerID, axisIndexX,
                                               axisIndexY);
}

void Window::enablePathTracing() {
    pathTracingUnavailableError.clear();
    if (device == nullptr || !device->supportsRayTracing()) {
        pathTracingUnavailableError =
            "Path tracing is unavailable on the selected graphics device";
        pathTracer.reset();
        useDeferredRendering();
        return;
    }
    try {
        auto nextPathTracer = std::make_shared<photon::PathTracing>();
        nextPathTracer->init();
        pathTracer = std::move(nextPathTracer);
        usesDeferred = false;
        usePathTracing = true;
    } catch (const std::exception &error) {
        pathTracingUnavailableError =
            "Path tracing initialization failed: " + std::string(error.what());
        pathTracer.reset();
        atlas_warning(pathTracingUnavailableError);
        useDeferredRendering();
    } catch (...) {
        pathTracingUnavailableError = "Path tracing initialization failed";
        pathTracer.reset();
        atlas_warning(pathTracingUnavailableError);
        useDeferredRendering();
    }
}

void Window::configurePathTracing(int samplesPerPixel, int bounceLimit,
                                  bool denoising, int accumulationFrames,
                                  uint32_t featureFlags, bool cinematicMode) {
    if (pathTracer == nullptr) {
        return;
    }
    pathTracer->configure(samplesPerPixel, bounceLimit, denoising,
                          accumulationFrames, featureFlags, cinematicMode);
}

void Window::resetPathTracingAccumulation() {
    if (pathTracer != nullptr) {
        pathTracer->resetAccumulation();
    }
}

bool Window::setEditorPathTracingPreview(bool enabled) {
    if (pathTracer == nullptr) {
        return false;
    }
    if (enabled) {
        if (gBuffer == nullptr) {
            useDeferredRendering();
        } else {
            usePathTracing = false;
            usesDeferred = true;
        }
    } else {
        usesDeferred = false;
        usePathTracing = true;
    }
    return true;
}

void Window::enableDLSSSuperResolution(bool enabled) {
    if (dlssEnabled == enabled) return;
    dlssEnabled = enabled;
    resetPathTracingAccumulation();
}

void Window::enableDLSSRayReconstruction(bool enabled) {
    if (dlssRayRequested == enabled) return;
    dlssRayRequested = enabled;
    resetPathTracingAccumulation();
}

void Window::enableDLSSFrameGeneration(bool enabled) {
    if (dlssFrameRequested == enabled) return;
    dlssFrameRequested = enabled;
    resetPathTracingAccumulation();
}

bool Window::isDLSSRayReconstructionActive() const {
    return usePathTracing && pathTracer && pathTracer->backend == opal::Reconstruction::DLSS &&
           pathTracer->superResolution.rayReconstructionActive();
}

bool Window::isDLSSFrameGenerationActive() const {
    return usePathTracing && pathTracer && pathTracer->generatedReady;
}

opal::Reconstruction Window::getActiveUpscaler() const {
#if defined(METAL) || defined(VULKAN)
    if (usePathTracing && pathTracer)
        return pathTracer->backend;
#endif
    return deferredUpscaler;
}

const std::string &Window::getPathTracingError() const {
    return pathTracer != nullptr ? pathTracer->getLastError()
                                 : pathTracingUnavailableError;
}
